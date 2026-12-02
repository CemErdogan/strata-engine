#!/usr/bin/env python3
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

import pandas as pd

WORKLOADS = ["W1", "W2", "W3", "W4"]
SKIP_EXIT_CODE = 77
FRAME_BUDGET_WINDOW = 8
HYPOTHESIS_ENTITIES = 100000
CONTROL_WORKLOADS = ["W2", "W4"]
WINDOW_ENTITIES = 50000
SCALING_ENTITIES = [100000, 1000000]
WINDOW_TABLE_ENTITIES = [1000, 10000, 50000, 100000, 250000]


def significant(value: float) -> str:
    return f"{value:.4g}"


def percent(value: float, digits: int = 1) -> str:
    return f"{value * 100:.{digits}f}%"


def signed_percent(value: float) -> str:
    return f"{value * 100:+.1f}%"


def markdown_row(cells: list) -> str:
    return "| " + " | ".join(cells) + " |"


def bench_rows(aggregate: pd.DataFrame, workload: str, arch: str, threads: int) -> pd.DataFrame:
    rows = aggregate[(aggregate.workload == workload) & (aggregate.arch == arch) & (aggregate.threads == threads)]
    return rows.set_index("entities")


def throughput_table(aggregate: pd.DataFrame, missing: list) -> list:
    lines = []
    for workload in WORKLOADS:
        strata = bench_rows(aggregate, workload, "strata", 1)
        oop = bench_rows(aggregate, workload, "oop", 1)
        entt = bench_rows(aggregate, workload, "entt", 1)
        for entities in sorted(strata.index):
            absent = [arch for arch, rows in (("oop", oop), ("entt", entt)) if entities not in rows.index]
            if absent:
                missing.append(f"throughput: {workload} at {entities} entities has no 1-thread row for "
                               f"{', '.join(absent)}")
                continue
            base = strata.loc[entities, "median_ms"]
            lines.append(markdown_row([
                workload,
                str(entities),
                str(strata.loc[entities, "runs"]),
                significant(base),
                significant(oop.loc[entities, "median_ms"]),
                significant(entt.loc[entities, "median_ms"]),
                f"{oop.loc[entities, 'median_ms'] / base:.2f}",
                f"{entt.loc[entities, 'median_ms'] / base:.2f}",
            ]))
    return lines


def ratio_interval(numerator: pd.Series, denominator: pd.Series) -> tuple:
    return (numerator["ci95_low_ms"] / denominator["ci95_high_ms"],
            numerator["ci95_high_ms"] / denominator["ci95_low_ms"])


def baseline_ratio_intervals(aggregate: pd.DataFrame) -> list:
    lines = []
    for workload in WORKLOADS:
        strata = bench_rows(aggregate, workload, "strata", 1).loc[HYPOTHESIS_ENTITIES]
        cells = [workload]
        for arch in ("oop", "entt"):
            low, high = ratio_interval(bench_rows(aggregate, workload, arch, 1).loc[HYPOTHESIS_ENTITIES], strata)
            cells.append(f"{low:.3f} to {high:.3f}")
        lines.append(markdown_row(cells))
    return lines


def tail_latency_table(aggregate: pd.DataFrame, performance_cores: int, logical_cores: int, missing: list) -> list:
    lines = []
    for workload in WORKLOADS:
        for threads in (1, performance_cores, logical_cores):
            rows = bench_rows(aggregate, workload, "strata", threads)
            if HYPOTHESIS_ENTITIES not in rows.index:
                missing.append(f"tail latency: {workload} strata at {HYPOTHESIS_ENTITIES} entities and {threads} "
                               "threads has no row")
                continue
            row = rows.loc[HYPOTHESIS_ENTITIES]
            lines.append(markdown_row([
                workload,
                str(threads),
                significant(row.median_ms),
                significant(row.p95_ms),
                significant(row.p99_ms),
                significant(row.max_ms),
                f"{row.max_ms / row.median_ms:.2f}",
            ]))
    return lines


def scaling_table(aggregate: pd.DataFrame, performance_cores: int, logical_cores: int) -> list:
    lines = []
    for entities in SCALING_ENTITIES:
        for workload in WORKLOADS:
            base = bench_rows(aggregate, workload, "strata", 1).loc[entities, "median_ms"]
            cells = [workload, str(entities), significant(base)]
            for threads in (performance_cores, logical_cores):
                speedup = base / bench_rows(aggregate, workload, "strata", threads).loc[entities, "median_ms"]
                cells += [f"{speedup:.2f}", percent(speedup / threads)]
            lines.append(markdown_row(cells))
    return lines


def overhead_table(overhead: pd.DataFrame) -> list:
    lines = []
    ordered = overhead.sort_values(["workload", "entities", "threads"])
    for row in ordered.itertuples():
        pair = pd.notna(row.pairorder_median_ms)
        lines.append(markdown_row([
            row.workload,
            str(row.entities),
            str(row.threads),
            significant(row.ordered_median_ms),
            significant(row.unordered_median_ms),
            signed_percent(row.overhead),
            significant(row.pairorder_median_ms) if pair else "",
            signed_percent(row.pairorder_overhead) if pair else "",
        ]))
    return lines


def spread(rows: pd.DataFrame) -> str:
    return f"{signed_percent(rows.overhead.min())} to {signed_percent(rows.overhead.max())}"


def overhead_bounds(overhead: pd.DataFrame) -> list:
    full_tier = overhead[overhead.entities <= HYPOTHESIS_ENTITIES]
    lowest = full_tier.loc[full_tier.overhead.idxmin()]
    highest = full_tier.loc[full_tier.overhead.idxmax()]
    controls = full_tier[full_tier.workload.isin(CONTROL_WORKLOADS)]
    ordering = full_tier[~full_tier.workload.isin(CONTROL_WORKLOADS)]
    excluding_zero = controls[(controls.overhead_low > 0) | (controls.overhead_high < 0)]
    return [
        markdown_row(["rows", str(len(full_tier))]),
        markdown_row(["lowest overhead", signed_percent(lowest.overhead), lowest.workload, str(lowest.entities),
                      str(lowest.threads)]),
        markdown_row(["highest overhead", signed_percent(highest.overhead), highest.workload, str(highest.entities),
                      str(highest.threads)]),
        markdown_row(["control rows (W2, W4), spread of the overhead", spread(controls)]),
        markdown_row(["control rows whose run-level interval excludes zero",
                      f"{len(excluding_zero)} of {len(controls)}"]),
        markdown_row(["ordering rows (W1, W3), spread of the overhead", spread(ordering)]),
    ]


def window_zero_rows(snapshots: pd.DataFrame, workload: str, entities: int) -> pd.DataFrame:
    rows = snapshots[(snapshots.workload == workload) & (snapshots.entities == entities) & (snapshots.threads == 1) &
                     (snapshots.window == 0)]
    return rows.set_index(["mode", "changed_percent"])


def changed_fraction_table(snapshots: pd.DataFrame, missing: list) -> list:
    lines = []
    for workload in WORKLOADS:
        rows = window_zero_rows(snapshots, workload, HYPOTHESIS_ENTITIES)
        for changed in sorted({key[1] for key in rows.index}):
            absent = [mode for mode in ("dirty", "full") if (mode, changed) not in rows.index]
            if absent:
                missing.append(f"changed fraction: {workload} at {changed}% has no {' or '.join(absent)} row")
                continue
            dirty = rows.loc[("dirty", changed)]
            full = rows.loc[("full", changed)]
            lines.append(markdown_row([
                workload,
                f"{changed}%",
                f"{dirty.dirty_chunk_ratio_median:.3f}",
                f"{dirty.snapshot_median_ms:.4f}",
                f"{full.snapshot_median_ms:.4f}",
                percent(1.0 - dirty.snapshot_median_ms / full.snapshot_median_ms),
                percent(1.0 - dirty.copied_bytes_median / full.copied_bytes_median),
            ]))
    return lines


def all_changed_saving_table(snapshots: pd.DataFrame) -> list:
    counts = sorted(snapshots[snapshots.window == 0].entities.unique())
    lines = []
    for workload in WORKLOADS:
        cells = [workload]
        for entities in counts:
            rows = window_zero_rows(snapshots, workload, entities)
            if ("dirty", 100) in rows.index and ("full", 100) in rows.index:
                saving = 1.0 - rows.loc[("dirty", 100)].snapshot_median_ms / rows.loc[("full", 100)].snapshot_median_ms
                cells.append(percent(saving))
            else:
                cells.append("-")
        lines.append(markdown_row(cells))
    return lines


def window_rows(snapshots: pd.DataFrame, workload: str, mode: str, entities: int, threads: int) -> pd.DataFrame:
    rows = snapshots[(snapshots.workload == workload) & (snapshots["mode"] == mode) & (snapshots.entities == entities) &
                     (snapshots.threads == threads) & (snapshots.changed_percent == 100) & (snapshots.window > 0)]
    return rows.set_index("window")


def window_table(snapshots: pd.DataFrame, windows: pd.DataFrame, threads: int) -> list:
    lines = []
    for workload in WORKLOADS:
        for mode in ("dirty", "full"):
            rows = window_rows(snapshots, workload, mode, WINDOW_ENTITIES, threads)
            fit = windows[(windows.workload == workload) & (windows["mode"] == mode) &
                          (windows.entities == WINDOW_ENTITIES) & (windows.threads == threads)]
            at_budget = rows.loc[FRAME_BUDGET_WINDOW]
            lines.append(markdown_row([
                workload,
                mode,
                str(int(fit.max_window.iloc[0])),
                f"{at_budget.step_median_ms:.3f}",
                f"{rows.snapshot_median_ms.max():.3f}",
                f"{at_budget.frame_median_ms:.2f}",
                f"{at_budget.frame_ci95_low_ms:.2f} to {at_budget.frame_ci95_high_ms:.2f}",
                percent(at_budget.frame_over_budget_share),
                str(int(fit.max_window_in_999_of_frames.iloc[0])),
            ]))
    return lines


def window_by_entities_table(windows: pd.DataFrame, threads: int, column: str = "max_window") -> list:
    lines = []
    selected = windows[windows.threads == threads]
    for workload in WORKLOADS:
        cells = [workload]
        for entities in WINDOW_TABLE_ENTITIES:
            values = {mode: int(selected[(selected.workload == workload) & (selected["mode"] == mode) &
                                         (selected.entities == entities)][column].iloc[0])
                      for mode in ("dirty", "full")}
            same = values["dirty"] == values["full"]
            cells.append(str(values["dirty"]) if same else f"{values['dirty']} dirty, {values['full']} full")
        lines.append(markdown_row(cells))
    return lines


def rollback_table(sweep: pd.DataFrame) -> list:
    lines = []
    losses = sorted(sweep.loss.unique())
    for latency in sorted(sweep.latency_ms.unique()):
        rows = sweep[sweep.latency_ms == latency].set_index("loss")
        cells = [str(int(latency)), str(int(rows.loc[losses[0], "rollbacks_median"]))]
        cells += [f"{rows.loc[loss, 'mean_resimulated_median']:.2f}" for loss in losses]
        cells += [str(int(rows.loc[losses[0], "max_resimulated_max"])), str(int(rows.loc[losses[-1], "max_resimulated_max"]))]
        lines.append(markdown_row(cells))
    return lines


def core_counts(aggregate: pd.DataFrame) -> tuple:
    threads = sorted(aggregate[aggregate.arch == "strata"].threads.unique())
    return int(threads[-2]), int(threads[-1])


def build_sections(results: Path, missing: list) -> list:
    aggregate = pd.read_csv(results / "aggregate.csv")
    overhead = pd.read_csv(results / "determinism_overhead.csv")
    snapshots = pd.read_csv(results / "snapshot_aggregate.csv")
    windows = pd.read_csv(results / "rollback_window.csv")
    sweep = pd.read_csv(results / "rollback_sweep.csv")
    performance_cores, logical_cores = core_counts(aggregate)
    return [
        ("RQ1 single-thread throughput", throughput_table(aggregate, missing)),
        ("RQ1 baseline over Strata, run-level interval of the ratio", baseline_ratio_intervals(aggregate)),
        ("RQ1 thread scaling", scaling_table(aggregate, performance_cores, logical_cores)),
        ("RQ1 tail latency of Strata", tail_latency_table(aggregate, performance_cores, logical_cores, missing)),
        ("RQ2 determinism overhead", overhead_table(overhead)),
        ("RQ2 overhead bounds in the full tier", overhead_bounds(overhead)),
        ("RQ3 changed-chunk fraction", changed_fraction_table(snapshots, missing)),
        ("RQ3 saving when all chunks change", all_changed_saving_table(snapshots)),
        ("RQ3 rollback window at 60 Hz", window_table(snapshots, windows, performance_cores)),
        ("RQ3 largest window against entity count", window_by_entities_table(windows, performance_cores)),
        ("RQ3 largest window in 99.9 percent of frames against entity count",
         window_by_entities_table(windows, performance_cores, "max_window_in_999_of_frames")),
        ("RQ3 rollback against latency and loss", rollback_table(sweep)),
    ]


def missing_rows(sections: list, document: Path) -> list:
    present = set(line.strip() for line in document.read_text().splitlines())
    return [(title, line) for title, lines in sections for line in lines if line not in present]


def results_mode(results: Path) -> str:
    manifest = results / "figures" / "manifest.json"
    if not manifest.exists():
        return "missing"
    return json.loads(manifest.read_text()).get("mode", "missing")


def main(argv: list) -> int:
    parser = argparse.ArgumentParser(description="Print the evaluation tables from the aggregated result files")
    parser.add_argument("--results", required=True, type=Path)
    parser.add_argument("--check", type=Path)
    parser.add_argument("--allow-missing", action="store_true")
    arguments = parser.parse_args(argv)
    mode = results_mode(arguments.results)
    if arguments.check is not None and mode != "full":
        print(f"SKIPPED: {arguments.results} holds {mode} results and the document reports the full run")
        return SKIP_EXIT_CODE
    missing = []
    sections = build_sections(arguments.results, missing)
    for description in missing:
        print(f"tables.py: missing result row: {description}", file=sys.stderr)
    if missing and not arguments.allow_missing:
        print("tables.py: rows are missing from the result files; pass --allow-missing to print the tables anyway",
              file=sys.stderr)
        return 1
    if arguments.check is None:
        for title, lines in sections:
            print(f"### {title}\n")
            print("\n".join(lines))
            print()
        return 0
    absent = missing_rows(sections, arguments.check)
    for title, line in absent:
        print(f"{arguments.check}: no row for [{title}] {line}", file=sys.stderr)
    return 1 if absent else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
