#!/usr/bin/env python3
from __future__ import annotations

import argparse
import copy
import hashlib
import json
import math
import os
import sys
import textwrap
import warnings
from dataclasses import dataclass, field
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
warnings.filterwarnings("ignore", message=".*deprecated - use.*")

import matplotlib.pyplot as plt
import numpy as np
import pandas as pd
from matplotlib.lines import Line2D
from matplotlib.ticker import FuncFormatter

REPO_ROOT = Path(__file__).resolve().parent.parent
BOOTSTRAP_SEED = 20260101
BOOTSTRAP_RESAMPLES = 1000
BOOTSTRAP_MIN_RUNS = 5
CONFIDENCE_LOW = 2.5
CONFIDENCE_HIGH = 97.5
FIGURE_DPI = 150
ARCH_ORDER = ["oop", "entt", "strata"]
ARCH_LABEL = {"oop": "OOP", "entt": "EnTT", "strata": "Strata"}
ARCH_COLOR = {"oop": "#d95f02", "entt": "#7570b3", "strata": "#1b9e77"}
ARCH_MARKER = {"oop": "s", "entt": "^", "strata": "o"}
CONFIG_COLUMNS = ["workload", "arch", "entities", "threads"]
PROTOCOL_KEYS = ["warmup", "ticks", "runs", "seed"]
AGGREGATE_COLUMNS = [
    "workload",
    "arch",
    "entities",
    "threads",
    "runs",
    "warmup",
    "ticks",
    "seed",
    "samples",
    "median_ms",
    "p95_ms",
    "p99_ms",
    "max_ms",
    "ci95_low_ms",
    "ci95_high_ms",
    "ns_per_entity",
    "bytes_per_entity",
    "fill_ratio",
    "containers",
    "reserved_bytes",
    "source",
]


@dataclass
class BenchFile:
    path: Path
    bench: dict
    storage: dict
    info: dict
    samples: np.ndarray
    run_ids: np.ndarray
    sha256: str


@dataclass
class SnapshotFile:
    path: Path
    settings: dict
    pool: dict
    info: dict
    frame: pd.DataFrame
    sha256: str


@dataclass
class RollbackFile:
    path: Path
    settings: dict
    result: dict
    info: dict
    sha256: str


@dataclass
class Dataset:
    mode: str
    raw_dir: Path
    files: dict = field(default_factory=dict)
    aggregate: pd.DataFrame = None
    info: dict = field(default_factory=dict)
    protocols: dict = field(default_factory=dict)
    unordered: dict = field(default_factory=dict)
    pairorder: dict = field(default_factory=dict)
    snapshots: dict = field(default_factory=dict)
    rollbacks: dict = field(default_factory=dict)
    tables: dict = field(default_factory=dict)


@dataclass
class FigureRecord:
    figure_id: str
    file: str
    title: str
    sources: list
    aggregate: str = "aggregate"


def relative_to_root(path: Path) -> str:
    return os.path.relpath(Path(path).resolve(), REPO_ROOT)


def file_sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with open(path, "rb") as stream:
        for block in iter(lambda: stream.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def read_header(path: Path, prefixes: list) -> tuple:
    found = {}
    info_lines = []
    inside_info = False
    with open(path, "r", encoding="utf-8") as stream:
        for line in stream:
            if not line.startswith("# "):
                break
            body = line[2:].rstrip("\n")
            if body == "info-json-begin":
                inside_info = True
            elif body == "info-json-end":
                inside_info = False
            elif inside_info:
                info_lines.append(body)
            else:
                for prefix in prefixes:
                    if body.startswith(prefix + ": "):
                        found[prefix] = json.loads(body[len(prefix) + 2:])
    missing = [prefix for prefix in prefixes if prefix not in found]
    if missing or not info_lines:
        raise ValueError(f"{path}: missing {', '.join(missing + ([] if info_lines else ['info block']))}")
    return found, json.loads("\n".join(info_lines))


def parse_header(path: Path) -> tuple:
    found, info = read_header(path, ["bench-json", "storage-json"])
    return found["bench-json"], found["storage-json"], info


def parse_bench_csv(path: Path) -> BenchFile:
    path = Path(path)
    bench, storage, info = parse_header(path)
    frame = pd.read_csv(path, comment="#")
    expected = ["run", "tick", "entities", "tick_ms"]
    if list(frame.columns) != expected:
        raise ValueError(f"{path}: columns {list(frame.columns)} differ from {expected}")
    if len(frame) == 0:
        raise ValueError(f"{path}: no samples")
    expected_rows = int(bench["runs"]) * int(bench["ticks"])
    if len(frame) != expected_rows:
        raise ValueError(f"{path}: {len(frame)} sample rows, but the header promises {bench['runs']} runs of "
                         f"{bench['ticks']} ticks = {expected_rows}; the file is truncated or was not written by one run")
    return BenchFile(path, bench, storage, info, frame["tick_ms"].to_numpy(dtype=float),
                     frame["run"].to_numpy(dtype=np.int64), file_sha256(path))


def median_of(values: np.ndarray) -> float:
    return float(np.median(values))


def nearest_rank_percentile(values: np.ndarray, fraction: float) -> float:
    ordered = np.sort(values)
    rank = math.ceil(fraction * len(ordered))
    index = max(rank, 1) - 1
    return float(ordered[min(index, len(ordered) - 1)])


def samples_by_run(values: np.ndarray, run_ids: np.ndarray) -> list:
    if len(values) != len(run_ids):
        raise ValueError(f"{len(values)} samples carry {len(run_ids)} run labels")
    return [values[run_ids == run] for run in np.unique(run_ids)]


def interval_rule(run_count: int) -> str:
    if run_count >= BOOTSTRAP_MIN_RUNS:
        return "bootstrap_over_runs"
    if run_count >= 2:
        return "range_of_run_medians"
    return "none"


def run_level_median_interval(values: np.ndarray, run_ids: np.ndarray, seed: int = BOOTSTRAP_SEED) -> tuple:
    groups = samples_by_run(values, run_ids)
    rule = interval_rule(len(groups))
    if rule == "none":
        return float("nan"), float("nan")
    if rule == "range_of_run_medians":
        run_medians = [median_of(group) for group in groups]
        return float(min(run_medians)), float(max(run_medians))
    generator = np.random.default_rng(seed)
    medians = np.empty(BOOTSTRAP_RESAMPLES)
    for resample in range(BOOTSTRAP_RESAMPLES):
        chosen = generator.integers(0, len(groups), size=len(groups))
        medians[resample] = np.median(np.concatenate([groups[index] for index in chosen]))
    low, high = np.percentile(medians, [CONFIDENCE_LOW, CONFIDENCE_HIGH])
    return float(low), float(high)


def summarize_samples(values: np.ndarray, run_ids: np.ndarray, entities: int, seed: int = BOOTSTRAP_SEED) -> dict:
    low, high = run_level_median_interval(values, run_ids, seed)
    median = median_of(values)
    return {
        "samples": int(len(values)),
        "median_ms": median,
        "p95_ms": nearest_rank_percentile(values, 0.95),
        "p99_ms": nearest_rank_percentile(values, 0.99),
        "max_ms": float(np.max(values)),
        "ci95_low_ms": low,
        "ci95_high_ms": high,
        "ns_per_entity": median * 1.0e6 / entities,
    }


def aggregate_row(bench_file: BenchFile, seed: int) -> dict:
    bench = bench_file.bench
    row = {
        "workload": bench["workload"],
        "arch": bench["arch"],
        "entities": int(bench["entities"]),
        "threads": int(bench["threads"]),
        "runs": int(bench["runs"]),
        "warmup": int(bench["warmup"]),
        "ticks": int(bench["ticks"]),
        "seed": int(bench["seed"]),
    }
    row.update(summarize_samples(bench_file.samples, bench_file.run_ids, row["entities"], seed))
    row["bytes_per_entity"] = float(bench_file.storage["bytes_per_entity"])
    row["fill_ratio"] = float(bench_file.storage["fill_ratio"])
    row["containers"] = int(bench_file.storage["containers"])
    row["reserved_bytes"] = int(bench_file.storage["reserved_bytes"])
    row["source"] = relative_to_root(bench_file.path)
    return row


def config_key(bench: dict) -> tuple:
    return (bench["workload"], bench["arch"], int(bench["entities"]), int(bench["threads"]))


def protocol_of(bench: dict) -> dict:
    return {key: bench[key] for key in PROTOCOL_KEYS}


def load_directory(raw_dir: Path) -> dict:
    paths = sorted(Path(raw_dir).glob("*.csv"))
    if not paths:
        raise ValueError(f"no CSV files in {raw_dir}")
    files = {}
    for path in paths:
        parsed = parse_bench_csv(path)
        key = config_key(parsed.bench)
        if key in files:
            raise ValueError(f"{path} and {files[key].path} describe the same configuration {key}")
        files[key] = parsed
    return files


def register_protocol(registry: dict, entities: int, protocol: dict, path, scope: str) -> None:
    known = registry.setdefault(entities, (protocol, path))
    if known[0] != protocol:
        raise ValueError(f"{path} and {known[1]}: measurement protocols differ at {entities} entities {scope}")


def require_consistent(files: dict) -> tuple:
    ordered = [files[key] for key in sorted(files)]
    first = ordered[0]
    registry = {}
    for other in ordered:
        if other.info != first.info:
            raise ValueError(f"info blocks differ: {first.path} and {other.path}")
        register_protocol(registry, int(other.bench["entities"]), protocol_of(other.bench), other.path,
                          "across the benchmark results")
    return first.info, {entities: item[0] for entities, item in registry.items()}


def tier_runs(protocols: dict) -> list:
    runs = []
    for entities in sorted(protocols):
        if runs and runs[-1][0] == protocols[entities]:
            runs[-1][1].append(entities)
        else:
            runs.append((protocols[entities], [entities]))
    return runs


def tier_boundaries(protocols: dict) -> list:
    runs = tier_runs(protocols)
    return [math.sqrt(before[1][-1] * after[1][0]) for before, after in zip(runs, runs[1:])]


def protocols_from_frame(frame: pd.DataFrame) -> dict:
    registry = {}
    for row in frame.to_dict("records"):
        register_protocol(registry, int(row["entities"]), {key: int(row[key]) for key in PROTOCOL_KEYS},
                          row.get("source", "aggregate"), "in the aggregate")
    return {entities: item[0] for entities, item in registry.items()}


def counted(count: int, noun: str) -> str:
    return f"{count} {noun}" if int(count) == 1 else f"{count} {noun}s"


def describe_one_protocol(protocol: dict) -> str:
    return (f"{protocol['warmup']} warm-up ticks, {protocol['ticks']} measured ticks, "
            f"{counted(protocol['runs'], 'run')}")


def describe_protocol(protocols: dict) -> str:
    runs = tier_runs(protocols)
    text = describe_one_protocol
    if len(runs) == 1:
        return text(runs[0][0])
    parts = []
    for index, (protocol, counts) in enumerate(runs):
        if index == 0:
            scope = f"up to {counts[-1]} entities"
        elif index == len(runs) - 1:
            scope = f"above {runs[index - 1][1][-1]} entities"
        else:
            scope = f"above {runs[index - 1][1][-1]} and up to {counts[-1]} entities"
        parts.append(f"{scope}: {text(protocol)}")
    return "; ".join(parts)


def protocol_manifest(protocols: dict):
    runs = tier_runs(protocols)
    if len(runs) == 1:
        return runs[0][0]
    return {
        "tiered": True,
        "description": describe_protocol(protocols),
        "tiers": [{"entities": counts, **protocol} for protocol, counts in runs],
    }


def mark_tier_boundaries(axes, protocols: dict, label_height: float = 0.03, label_alignment: str = "bottom") -> None:
    for position in tier_boundaries(protocols):
        axes.axvline(position, color="#555555", linestyle="--", linewidth=0.8, zorder=1)
        axes.annotate("protocol tier", xy=(position, label_height), xycoords=("data", "axes fraction"), rotation=90,
                      ha="left", va=label_alignment, fontsize=7, color="#555555",
                      xytext=(3, 0), textcoords="offset points")


ORDERING_DIRECTORY = "unordered"
PAIR_ORDER_DIRECTORY = "pairorder"
SNAPSHOT_DIRECTORY = "snapshot"
ROLLBACK_DIRECTORY = "rollback"
FRAME_BUDGET_MS = 1000.0 / 60.0
OVER_BUDGET_SHARE_LIMIT = 0.001
MAX_ROLLBACK_WINDOW = 12
ORDERING_OVERHEAD_TARGET = 0.15
SNAPSHOT_COLUMNS = [
    "run",
    "tick",
    "entities",
    "step_ms",
    "snapshot_ms",
    "copied_bytes",
    "copied_table_bytes",
    "referenced_bytes",
    "slot_bytes",
    "copied_columns",
    "referenced_columns",
    "chunks",
    "dirty_chunks",
    "dirty_chunk_ratio",
    "restore_ms",
    "resimulate_ms",
    "rollback_ms",
]
SNAPSHOT_KEYS = ["workload", "entities", "threads", "mode", "changed_percent", "window"]
SNAPSHOT_AGGREGATE_COLUMNS = [
    "workload",
    "entities",
    "threads",
    "mode",
    "changed_percent",
    "window",
    "runs",
    "warmup",
    "ticks",
    "seed",
    "samples",
    "snapshot_median_ms",
    "snapshot_ci95_low_ms",
    "snapshot_ci95_high_ms",
    "copied_bytes_median",
    "slot_bytes_median",
    "dirty_chunk_ratio_median",
    "step_median_ms",
    "rollback_median_ms",
    "frame_median_ms",
    "frame_ci95_low_ms",
    "frame_ci95_high_ms",
    "frame_over_budget_share",
    "source",
]
DETERMINISM_COLUMNS = [
    "workload",
    "entities",
    "threads",
    "ordered_median_ms",
    "ordered_ci95_low_ms",
    "ordered_ci95_high_ms",
    "unordered_median_ms",
    "unordered_ci95_low_ms",
    "unordered_ci95_high_ms",
    "overhead",
    "overhead_low",
    "overhead_high",
    "ordered_source",
    "unordered_source",
    "pairorder_median_ms",
    "pairorder_ci95_low_ms",
    "pairorder_ci95_high_ms",
    "pairorder_overhead",
    "pairorder_overhead_low",
    "pairorder_overhead_high",
    "pairorder_source",
]
ROLLBACK_WINDOW_COLUMNS = [
    "workload",
    "entities",
    "threads",
    "mode",
    "changed_percent",
    "max_window",
    "max_window_in_999_of_frames",
    "largest_window_measured",
    "windows_measured",
    "sources",
]


ROLLBACK_FRAME_COLUMNS = ["frame", "peer", "tick", "confirmed_tick", "remote_frontier", "resimulated", "rollbacks",
                          "stalled"]
ROLLBACK_PROTOCOL_KEYS = ["scene", "ticks", "jitter_ms", "reorder", "input_delay", "rollback_window", "hash_interval",
                          "max_inputs_per_packet", "snapshot_mode"]
ROLLBACK_SWEEP_COLUMNS = [
    "latency_ms",
    "loss",
    "seeds",
    "converged",
    "rollbacks_median",
    "rollbacks_min",
    "rollbacks_max",
    "mean_resimulated_median",
    "mean_resimulated_min",
    "mean_resimulated_max",
    "max_resimulated_median",
    "max_resimulated_max",
    "stalls_median",
    "sources",
]


def ordering_flag(info: dict):
    build = info.get("build")
    if isinstance(build, dict):
        return build.get("ordered_merge")
    return None


def info_without_ordering(info: dict) -> dict:
    stripped = copy.deepcopy(info)
    build = stripped.get("build")
    if isinstance(build, dict):
        build.pop("ordered_merge", None)
    return stripped


def contact_order_of(info: dict) -> str:
    build = info.get("build")
    if isinstance(build, dict):
        return build.get("contact_order", "cell")
    return "cell"


def info_without_contact_order(info: dict) -> dict:
    stripped = copy.deepcopy(info)
    build = stripped.get("build")
    if isinstance(build, dict):
        build.pop("contact_order", None)
    return stripped


def load_pairorder_directory(directory: Path, ordered_files: dict, unordered_files: dict, ordered_info: dict,
                             protocols: dict) -> dict:
    if contact_order_of(ordered_info) != "cell" or ordering_flag(ordered_info) is not True:
        raise ValueError("the main result set must come from the ordered default (cell-order) build to be compared "
                         "with pair-order results")
    reference = info_without_contact_order(ordered_info)
    files = {}
    for path in sorted(Path(directory).glob("*.csv")):
        parsed = parse_bench_csv(path)
        key = config_key(parsed.bench)
        if parsed.bench.get("merge") != "ordered" or parsed.bench.get("contact_order") != "pair":
            raise ValueError(f"{path}: not a pair-order result (merge must say ordered and contact_order pair)")
        if contact_order_of(parsed.info) != "pair" or ordering_flag(parsed.info) is not True:
            raise ValueError(f"{path}: build.contact_order must be pair and build.ordered_merge true")
        if info_without_contact_order(parsed.info) != reference:
            raise ValueError(f"{path}: info block differs from the ordered results in more than build.contact_order")
        if protocols.get(int(parsed.bench["entities"])) != protocol_of(parsed.bench):
            raise ValueError(f"{path}: measurement protocol differs from the ordered results")
        if parsed.bench["arch"] != "strata":
            raise ValueError(f"{path}: only the strata architecture has a pair-order variant")
        if key in files:
            raise ValueError(f"{path} and {files[key].path} describe the same configuration {key}")
        if key not in ordered_files or key not in unordered_files:
            raise ValueError(f"{path}: no ordered and unordered results for configuration {key}")
        files[key] = parsed
    return files


def load_unordered_directory(directory: Path, ordered_files: dict, ordered_info: dict, protocols: dict) -> dict:
    if ordering_flag(ordered_info) is not True:
        raise ValueError("the main result set must come from the ordered build (build.ordered_merge true) "
                         "to be compared with unordered results")
    reference = info_without_ordering(ordered_info)
    files = {}
    for path in sorted(Path(directory).glob("*.csv")):
        parsed = parse_bench_csv(path)
        key = config_key(parsed.bench)
        if parsed.bench.get("merge") != "unordered" or ordering_flag(parsed.info) is not False:
            raise ValueError(f"{path}: not an unordered result (merge field and build.ordered_merge must say unordered)")
        if info_without_ordering(parsed.info) != reference:
            raise ValueError(f"{path}: info block differs from the ordered results in more than build.ordered_merge")
        if protocols.get(int(parsed.bench["entities"])) != protocol_of(parsed.bench):
            raise ValueError(f"{path}: measurement protocol differs from the ordered results")
        if parsed.bench["arch"] != "strata":
            raise ValueError(f"{path}: only the strata architecture has an unordered variant")
        if key in files:
            raise ValueError(f"{path} and {files[key].path} describe the same configuration {key}")
        if key not in ordered_files:
            raise ValueError(f"{path}: no ordered result for configuration {key}")
        files[key] = parsed
    return files


def parse_snapshot_csv(path: Path) -> SnapshotFile:
    path = Path(path)
    found, info = read_header(path, ["snapshot-json", "pool-json"])
    frame = pd.read_csv(path, comment="#")
    if list(frame.columns) != SNAPSHOT_COLUMNS:
        raise ValueError(f"{path}: columns {list(frame.columns)} differ from {SNAPSHOT_COLUMNS}")
    if len(frame) == 0:
        raise ValueError(f"{path}: no samples")
    return SnapshotFile(path, found["snapshot-json"], found["pool-json"], info, frame, file_sha256(path))


def parse_rollback_csv(path: Path) -> RollbackFile:
    path = Path(path)
    found, info = read_header(path, ["rollback-json", "result-json"])
    columns = list(pd.read_csv(path, comment="#", nrows=0).columns)
    if columns != ROLLBACK_FRAME_COLUMNS:
        raise ValueError(f"{path}: columns {columns} differ from {ROLLBACK_FRAME_COLUMNS}")
    return RollbackFile(path, found["rollback-json"], found["result-json"], info, file_sha256(path))


def rollback_key(settings: dict) -> tuple:
    return (int(settings["latency_ms"]), round(float(settings["loss"]), 6), int(settings["seed"]))


def load_rollback_directory(directory: Path, ordered_info: dict) -> dict:
    files = {}
    protocol = None
    for path in sorted(Path(directory).glob("*.csv")):
        parsed = parse_rollback_csv(path)
        if parsed.info != ordered_info:
            raise ValueError(f"{path}: info block differs from the benchmark results")
        key = rollback_key(parsed.settings)
        if key in files:
            raise ValueError(f"{path} and {files[key].path} describe the same configuration {key}")
        current = {name: parsed.settings[name] for name in ROLLBACK_PROTOCOL_KEYS}
        if protocol is None:
            protocol = (current, path)
        elif protocol[0] != current:
            raise ValueError(f"{path} and {protocol[1]}: rollback sweep protocols differ")
        files[key] = parsed
    return files


def compute_rollback_sweep(files: dict) -> pd.DataFrame:
    rows = []
    groups = {}
    for (latency, loss, _seed), parsed in files.items():
        groups.setdefault((latency, loss), []).append(parsed)
    for (latency, loss), group in sorted(groups.items()):
        results = [item.result for item in group]
        rollbacks = np.array([item["rollbacks"] for item in results], dtype=float)
        means = np.array([item["mean_resimulated"] for item in results], dtype=float)
        maxima = np.array([item["max_resimulated"] for item in results], dtype=float)
        stalls = np.array([item["stalls"] for item in results], dtype=float)
        rows.append(
            {
                "latency_ms": latency,
                "loss": loss,
                "seeds": len(group),
                "converged": sum(1 for item in results if item["status"] == "converged"),
                "rollbacks_median": median_of(rollbacks),
                "rollbacks_min": float(rollbacks.min()),
                "rollbacks_max": float(rollbacks.max()),
                "mean_resimulated_median": median_of(means),
                "mean_resimulated_min": float(means.min()),
                "mean_resimulated_max": float(means.max()),
                "max_resimulated_median": median_of(maxima),
                "max_resimulated_max": float(maxima.max()),
                "stalls_median": median_of(stalls),
                "sources": ";".join(sorted(relative_to_root(item.path) for item in group)),
            }
        )
    return pd.DataFrame(rows, columns=ROLLBACK_SWEEP_COLUMNS)


def snapshot_key(settings: dict) -> tuple:
    return tuple(settings[name] if name in ("workload", "mode") else int(settings[name]) for name in SNAPSHOT_KEYS)


def load_snapshot_directory(directory: Path, ordered_info: dict) -> dict:
    files = {}
    protocols = {}
    for path in sorted(Path(directory).glob("*.csv")):
        parsed = parse_snapshot_csv(path)
        settings = parsed.settings
        if parsed.info != ordered_info:
            raise ValueError(f"{path}: info block differs from the benchmark results")
        if settings.get("merge", "ordered") != "ordered" or settings.get("arch", "strata") != "strata":
            raise ValueError(f"{path}: snapshot results must come from the ordered strata build")
        key = snapshot_key(settings)
        if key in files:
            raise ValueError(f"{path} and {files[key].path} describe the same configuration {key}")
        group = "rollback" if key[-1] > 0 else "snapshot"
        register_protocol(protocols.setdefault(group, {}), int(settings["entities"]), protocol_of(settings), path,
                          f"within the {group} sweep")
        files[key] = parsed
    return files


def snapshot_row(parsed: SnapshotFile, seed: int) -> dict:
    settings = parsed.settings
    frame = parsed.frame
    snapshot_ms = frame["snapshot_ms"].to_numpy(dtype=float)
    frame_ms = (frame["step_ms"] + frame["snapshot_ms"] + frame["rollback_ms"]).to_numpy(dtype=float)
    run_ids = frame["run"].to_numpy(dtype=np.int64)
    snapshot_low, snapshot_high = run_level_median_interval(snapshot_ms, run_ids, seed)
    frame_low, frame_high = run_level_median_interval(frame_ms, run_ids, seed)
    row = {name: settings[name] if name in ("workload", "mode") else int(settings[name]) for name in SNAPSHOT_KEYS}
    row.update({name: int(settings[name]) for name in PROTOCOL_KEYS + ["runs"] if name not in row})
    row.update(
        {
            "samples": int(len(frame)),
            "snapshot_median_ms": median_of(snapshot_ms),
            "snapshot_ci95_low_ms": snapshot_low,
            "snapshot_ci95_high_ms": snapshot_high,
            "copied_bytes_median": median_of(frame["copied_bytes"].to_numpy(dtype=float)),
            "slot_bytes_median": median_of(frame["slot_bytes"].to_numpy(dtype=float)),
            "dirty_chunk_ratio_median": median_of(frame["dirty_chunk_ratio"].to_numpy(dtype=float)),
            "step_median_ms": median_of(frame["step_ms"].to_numpy(dtype=float)),
            "rollback_median_ms": median_of(frame["rollback_ms"].to_numpy(dtype=float)),
            "frame_median_ms": median_of(frame_ms),
            "frame_ci95_low_ms": frame_low,
            "frame_ci95_high_ms": frame_high,
            "frame_over_budget_share": float(np.mean(frame_ms > FRAME_BUDGET_MS)),
            "source": relative_to_root(parsed.path),
        }
    )
    return row


def snapshot_table(snapshots: dict, seed: int) -> pd.DataFrame:
    rows = [snapshot_row(snapshots[key], seed) for key in sorted(snapshots)]
    return pd.DataFrame(rows, columns=SNAPSHOT_AGGREGATE_COLUMNS)


def compute_determinism_overhead(ordered_files: dict, unordered_files: dict, seed: int = BOOTSTRAP_SEED,
                                 pairorder_files: dict = None) -> pd.DataFrame:
    rows = []
    pairorder_files = pairorder_files or {}
    for key in sorted(unordered_files):
        ordered = summarize_samples(ordered_files[key].samples, ordered_files[key].run_ids, key[2], seed)
        unordered = summarize_samples(unordered_files[key].samples, unordered_files[key].run_ids, key[2], seed)
        cell = {
            "pairorder_median_ms": float("nan"),
            "pairorder_ci95_low_ms": float("nan"),
            "pairorder_ci95_high_ms": float("nan"),
            "pairorder_overhead": float("nan"),
            "pairorder_overhead_low": float("nan"),
            "pairorder_overhead_high": float("nan"),
            "pairorder_source": "",
        }
        if key in pairorder_files:
            summary = summarize_samples(pairorder_files[key].samples, pairorder_files[key].run_ids, key[2], seed)
            cell = {
                "pairorder_median_ms": summary["median_ms"],
                "pairorder_ci95_low_ms": summary["ci95_low_ms"],
                "pairorder_ci95_high_ms": summary["ci95_high_ms"],
                "pairorder_overhead": summary["median_ms"] / unordered["median_ms"] - 1.0,
                "pairorder_overhead_low": summary["ci95_low_ms"] / unordered["ci95_high_ms"] - 1.0,
                "pairorder_overhead_high": summary["ci95_high_ms"] / unordered["ci95_low_ms"] - 1.0,
                "pairorder_source": relative_to_root(pairorder_files[key].path),
            }
        rows.append(
            {
                **cell,
                "workload": key[0],
                "entities": key[2],
                "threads": key[3],
                "ordered_median_ms": ordered["median_ms"],
                "ordered_ci95_low_ms": ordered["ci95_low_ms"],
                "ordered_ci95_high_ms": ordered["ci95_high_ms"],
                "unordered_median_ms": unordered["median_ms"],
                "unordered_ci95_low_ms": unordered["ci95_low_ms"],
                "unordered_ci95_high_ms": unordered["ci95_high_ms"],
                "overhead": ordered["median_ms"] / unordered["median_ms"] - 1.0,
                "overhead_low": ordered["ci95_low_ms"] / unordered["ci95_high_ms"] - 1.0,
                "overhead_high": ordered["ci95_high_ms"] / unordered["ci95_low_ms"] - 1.0,
                "ordered_source": relative_to_root(ordered_files[key].path),
                "unordered_source": relative_to_root(unordered_files[key].path),
            }
        )
    frame = pd.DataFrame(rows, columns=DETERMINISM_COLUMNS)
    return frame.sort_values(["workload", "threads", "entities"]).reset_index(drop=True)


def largest_contiguous_window(group: pd.DataFrame, fits) -> int:
    by_window = {int(row["window"]): row for row in group.to_dict("records")}
    window = 0
    while window + 1 in by_window and fits(by_window[window + 1]):
        window += 1
    return window


def median_frame_fits(row: dict) -> bool:
    return row["frame_median_ms"] <= FRAME_BUDGET_MS


def nearly_every_frame_fits(row: dict) -> bool:
    return row["frame_over_budget_share"] < OVER_BUDGET_SHARE_LIMIT


def compute_rollback_windows(table: pd.DataFrame) -> pd.DataFrame:
    rows = []
    windowed = table[table["window"] > 0]
    group_columns = ["workload", "entities", "threads", "mode", "changed_percent"]
    for key, group in windowed.groupby(group_columns):
        rows.append(
            {
                "workload": key[0],
                "entities": int(key[1]),
                "threads": int(key[2]),
                "mode": key[3],
                "changed_percent": int(key[4]),
                "max_window": largest_contiguous_window(group, median_frame_fits),
                "max_window_in_999_of_frames": largest_contiguous_window(group, nearly_every_frame_fits),
                "largest_window_measured": int(group["window"].max()),
                "windows_measured": int(group["window"].nunique()),
                "sources": ";".join(sorted(group["source"])),
            }
        )
    frame = pd.DataFrame(rows, columns=ROLLBACK_WINDOW_COLUMNS)
    return frame.sort_values(["workload", "mode", "threads", "entities"]).reset_index(drop=True)


def build_tables(dataset: Dataset, seed: int) -> dict:
    tables = {}
    if dataset.unordered:
        tables["determinism_overhead"] = compute_determinism_overhead(dataset.files, dataset.unordered, seed,
                                                                      dataset.pairorder)
    if dataset.snapshots:
        snapshots = snapshot_table(dataset.snapshots, seed)
        tables["snapshot_aggregate"] = snapshots
        windows = compute_rollback_windows(snapshots)
        if len(windows):
            tables["rollback_window"] = windows
    if dataset.rollbacks:
        tables["rollback_sweep"] = compute_rollback_sweep(dataset.rollbacks)
    return tables


def has_csv(directory: Path) -> bool:
    return Path(directory).is_dir() and any(Path(directory).glob("*.csv"))


COMPLETED_LIST = "completed.txt"


def completed_entry_path(raw_dir: Path, entry: str) -> Path:
    listed = Path(entry)
    if listed.is_absolute():
        return listed
    parts = listed.parts
    raw_name = Path(raw_dir).resolve().name
    if raw_name in parts[:-1]:
        return Path(raw_dir).joinpath(*parts[parts.index(raw_name) + 1:])
    return Path(raw_dir) / listed


def require_completed_files(raw_dir: Path) -> None:
    listing = Path(raw_dir) / COMPLETED_LIST
    if not listing.is_file():
        return
    entries = [line.strip() for line in listing.read_text(encoding="utf-8").splitlines() if line.strip()]
    missing = sorted({entry for entry in entries if not completed_entry_path(raw_dir, entry).is_file()})
    if missing:
        shown = ", ".join(missing[:5]) + (f" and {len(missing) - 5} more" if len(missing) > 5 else "")
        raise ValueError(f"{listing} lists {len(missing)} result file(s) that do not exist: {shown}")


def build_dataset(raw_dir: Path, mode: str, seed: int = BOOTSTRAP_SEED) -> Dataset:
    require_completed_files(raw_dir)
    files = load_directory(raw_dir)
    info, protocols = require_consistent(files)
    rows = [aggregate_row(files[key], seed) for key in sorted(files)]
    frame = pd.DataFrame(rows, columns=AGGREGATE_COLUMNS)
    frame["arch_rank"] = frame["arch"].map({name: index for index, name in enumerate(ARCH_ORDER)})
    frame = frame.sort_values(["workload", "arch_rank", "threads", "entities"]).drop(columns="arch_rank")
    dataset = Dataset(mode, Path(raw_dir), files, frame.reset_index(drop=True), info, protocols)
    ordering_dir = Path(raw_dir) / ORDERING_DIRECTORY
    if has_csv(ordering_dir):
        dataset.unordered = load_unordered_directory(ordering_dir, files, info, protocols)
    pairorder_dir = Path(raw_dir) / PAIR_ORDER_DIRECTORY
    if has_csv(pairorder_dir):
        dataset.pairorder = load_pairorder_directory(pairorder_dir, files, dataset.unordered, info, protocols)
    snapshot_dir = Path(raw_dir) / SNAPSHOT_DIRECTORY
    if has_csv(snapshot_dir):
        dataset.snapshots = load_snapshot_directory(snapshot_dir, info)
    rollback_dir = Path(raw_dir) / ROLLBACK_DIRECTORY
    if has_csv(rollback_dir):
        dataset.rollbacks = load_rollback_directory(rollback_dir, info)
    dataset.tables = build_tables(dataset, seed)
    return dataset


def write_aggregate(dataset: Dataset, path: Path) -> None:
    dataset.aggregate.to_csv(path, index=False, float_format="%.9g")


def compact_count(value: float) -> str:
    value = int(round(value))
    if value >= 1_000_000 and value % 1_000_000 == 0:
        return f"{value // 1_000_000}M"
    if value >= 1000 and value % 1000 == 0:
        return f"{value // 1000}k"
    return str(value)


def mode_note(dataset: Dataset) -> str:
    if dataset.mode == "quick":
        return "quick mode: short runs, indicative only"
    return describe_protocol(dataset.protocols)


def snapshot_note(dataset: Dataset, rows: pd.DataFrame) -> str:
    if dataset.mode == "quick":
        return "quick mode: short runs, indicative only"
    return describe_protocol(protocols_from_frame(rows))


def arch_label(arch: str) -> str:
    return ARCH_LABEL.get(arch, arch)


def present_workloads(frame: pd.DataFrame) -> list:
    return sorted(frame["workload"].unique())


def present_architectures(frame: pd.DataFrame) -> list:
    return [arch for arch in ARCH_ORDER if arch in set(frame["arch"])] + sorted(
        set(frame["arch"]) - set(ARCH_ORDER)
    )


def single_thread_rows(frame: pd.DataFrame) -> pd.DataFrame:
    return frame[frame["threads"] == 1]


def common_entities(frame: pd.DataFrame, workload: str) -> set:
    rows = single_thread_rows(frame[frame["workload"] == workload])
    archs = present_architectures(rows)
    common = None
    for arch in archs:
        counts = set(int(count) for count in rows[rows["arch"] == arch]["entities"])
        common = counts if common is None else common & counts
    return common or set()


def comparison_entities(frame: pd.DataFrame, workload: str):
    common = common_entities(frame, workload)
    if H1_ENTITY_COUNT in common:
        return H1_ENTITY_COUNT
    return max(common) if common else None


def sources_for(dataset: Dataset, selection: pd.DataFrame) -> list:
    return sorted(set(selection["source"]))


def save_figure(figure, directory: Path, name: str) -> str:
    directory.mkdir(parents=True, exist_ok=True)
    path = directory / name
    figure.savefig(path, dpi=FIGURE_DPI)
    plt.close(figure)
    return name


def style_axes(axes) -> None:
    axes.grid(True, which="major", color="#d0d0d0", linewidth=0.6)
    axes.grid(True, which="minor", color="#ececec", linewidth=0.4)
    axes.set_axisbelow(True)


def figure_tick_time_vs_entities(dataset: Dataset, directory: Path):
    frame = single_thread_rows(dataset.aggregate)
    workloads = present_workloads(frame)
    if not workloads:
        return None
    figure, axes_row = plt.subplots(1, len(workloads), figsize=(5.2 * len(workloads), 4.6), squeeze=False,
                                     layout="constrained")
    for axes, workload in zip(axes_row[0], workloads):
        rows = frame[frame["workload"] == workload]
        for arch in present_architectures(rows):
            series = rows[rows["arch"] == arch].sort_values("entities")
            color = ARCH_COLOR.get(arch)
            axes.plot(series["entities"], series["median_ms"], marker=ARCH_MARKER.get(arch, "o"), color=color,
                      label=arch_label(arch), linewidth=1.6, markersize=5)
            axes.fill_between(series["entities"], series["ci95_low_ms"], series["ci95_high_ms"], color=color,
                              alpha=0.25, linewidth=0)
        axes.set_xscale("log")
        axes.set_yscale("log")
        entity_ticks = sorted(set(rows["entities"]))
        axes.set_xticks(entity_ticks)
        axes.xaxis.set_major_formatter(FuncFormatter(lambda value, _: compact_count(value)))
        axes.minorticks_off()
        axes.set_xlabel("Entities (initial count)")
        axes.set_ylabel("Median tick time (ms)")
        axes.set_title(workload)
        style_axes(axes)
        mark_tier_boundaries(axes, protocols_from_frame(rows))
    axes_row[0][0].legend(title="Architecture", loc="upper left")
    figure.suptitle(f"Tick time versus entity count, 1 thread, band is the run-level interval of the median\n"
                    f"({mode_note(dataset)})", fontsize=11)
    name = save_figure(figure, directory, "fig1_tick_time_vs_entities.png")
    return FigureRecord("fig1", name, "Tick time versus entity count", sources_for(dataset, frame))


def grouped_bar_panel(axes, rows_by_workload: dict, value_column: str, value_format="{:.3g}", ylabel=""):
    workloads = list(rows_by_workload)
    archs = present_architectures(pd.concat(list(rows_by_workload.values())))
    width = 0.8 / max(len(archs), 1)
    for position, arch in enumerate(archs):
        xs, heights = [], []
        for index, workload in enumerate(workloads):
            row = rows_by_workload[workload]
            row = row[row["arch"] == arch]
            if len(row) == 0:
                continue
            xs.append(index - 0.4 + width * (position + 0.5))
            heights.append(float(row.iloc[0][value_column]))
        bars = axes.bar(xs, heights, width=width * 0.92, color=ARCH_COLOR.get(arch), label=arch_label(arch))
        for bar, height in zip(bars, heights):
            axes.annotate(value_format.format(height), (bar.get_x() + bar.get_width() / 2, height),
                          xytext=(0, 3), textcoords="offset points", ha="center", va="bottom", fontsize=7)
    axes.set_ylabel(ylabel)
    axes.set_axisbelow(True)
    axes.grid(True, axis="y", color="#d0d0d0", linewidth=0.6)


def workload_selection(dataset: Dataset) -> dict:
    selection = {}
    for workload in present_workloads(dataset.aggregate):
        count = comparison_entities(dataset.aggregate, workload)
        if count is None:
            continue
        rows = single_thread_rows(dataset.aggregate)
        selection[workload] = rows[(rows["workload"] == workload) & (rows["entities"] == count)]
    return selection


def selection_counts(selection: dict) -> list:
    return sorted({int(rows["entities"].iloc[0]) for rows in selection.values()})


def selection_note(dataset: Dataset, selection: dict) -> str:
    if dataset.mode == "quick":
        return "quick mode: short runs, indicative only"
    parts = []
    for count in selection_counts(selection):
        protocol = dataset.protocols.get(count)
        described = describe_one_protocol(protocol) if protocol else "protocol unknown"
        parts.append(f"{count} entities: {described}")
    return "; ".join(parts)


def selection_heading(selection: dict) -> str:
    counts = selection_counts(selection)
    if counts == [H1_ENTITY_COUNT]:
        return f"at {H1_ENTITY_COUNT} entities, the count of H1"
    if len(counts) == 1:
        return f"at {counts[0]} entities, the largest count every architecture completed"
    return "at the entity count of each panel"


def workload_tick_labels(selection: dict) -> list:
    return [f"{workload}\n{compact_count(int(rows['entities'].iloc[0]))} entities" for workload, rows in selection.items()]


def selection_sources(dataset: Dataset, selection: dict) -> list:
    return sorted(set().union(*[set(rows["source"]) for rows in selection.values()])) if selection else []


def interval_whiskers(values: np.ndarray, lows: np.ndarray, highs: np.ndarray) -> tuple:
    present = ~(np.isnan(lows) | np.isnan(highs))
    below = np.maximum(values[present] - lows[present], 0.0)
    above = np.maximum(highs[present] - values[present], 0.0)
    return present, below, above


def architecture_bar_panel(axes, rows: pd.DataFrame, value_column: str, scale_column: str = None,
                           value_format: str = "{:.3g}") -> None:
    archs = present_architectures(rows)
    positions = np.arange(len(archs))
    values = np.array([float(rows[rows["arch"] == arch].iloc[0][value_column]) for arch in archs])
    axes.bar(positions, values, width=0.7, color=[ARCH_COLOR.get(arch) for arch in archs])
    if scale_column is not None:
        scale = np.array([1.0e6 / float(rows[rows["arch"] == arch].iloc[0]["entities"]) for arch in archs])
        lows = np.array([float(rows[rows["arch"] == arch].iloc[0]["ci95_low_ms"]) for arch in archs]) * scale
        highs = np.array([float(rows[rows["arch"] == arch].iloc[0]["ci95_high_ms"]) for arch in archs]) * scale
        present, below, above = interval_whiskers(values, lows, highs)
        if present.any():
            axes.errorbar(positions[present], values[present], yerr=[below, above], fmt="none", ecolor="#333333",
                          capsize=3, linewidth=1.0)
    for position, value in zip(positions, values):
        axes.annotate(value_format.format(value), (position, value), xytext=(0, 3), textcoords="offset points",
                      ha="center", va="bottom", fontsize=8)
    axes.set_xticks(positions)
    axes.set_xticklabels([arch_label(arch) for arch in archs])
    axes.set_ylim(0, max(values) * 1.18 if len(values) and max(values) > 0 else 1.0)
    axes.set_axisbelow(True)
    axes.grid(True, axis="y", color="#d0d0d0", linewidth=0.6)


def figure_ns_per_entity(dataset: Dataset, directory: Path):
    selection = workload_selection(dataset)
    if not selection:
        return None
    figure, axes_row = plt.subplots(1, len(selection), figsize=(3.2 * len(selection) + 1.0, 4.6), squeeze=False,
                                     layout="constrained")
    for axes, (workload, rows) in zip(axes_row[0], selection.items()):
        architecture_bar_panel(axes, rows, "ns_per_entity", scale_column="entities")
        axes.set_title(f"{workload}, {compact_count(int(rows['entities'].iloc[0]))} entities", fontsize=10)
    axes_row[0][0].set_ylabel("Median time per entity per tick (ns)")
    note = textwrap.fill(f"({selection_note(dataset, selection)})", width=120)
    figure.suptitle(f"Nanoseconds per entity per tick {selection_heading(selection)}, 1 thread;\n"
                    f"each panel has its own linear axis; error bars are the run-level interval of the median\n{note}",
                    fontsize=10)
    name = save_figure(figure, directory, "fig2_ns_per_entity.png")
    return FigureRecord("fig2", name, "Nanoseconds per entity per tick", selection_sources(dataset, selection))


SCALING_MIN_THREAD_COUNTS = 3
EFFICIENCY_TARGET = 0.6
H1_ENTITY_COUNT = 100000
SCALING_LINE_STYLES = [("-", "o", 1.0), ("--", "s", 0.55)]


def performance_core_count(info: dict):
    value = info.get("cores", {}).get("hw.perflevel0.physicalcpu")
    return int(value) if value else None


def logical_core_count(info: dict):
    value = info.get("cores", {}).get("logical")
    return int(value) if value else None


def scaling_entity_count(frame: pd.DataFrame, workload: str):
    rows = frame[(frame["workload"] == workload) & (frame["arch"] == "strata")]
    best = None
    for entities, group in rows.groupby("entities"):
        if 1 in set(group["threads"]) and group["threads"].nunique() >= SCALING_MIN_THREAD_COUNTS:
            best = int(entities) if best is None else max(best, int(entities))
    return best


def scaling_entity_counts(frame: pd.DataFrame, workload: str) -> list:
    largest = scaling_entity_count(frame, workload)
    if largest is None:
        return []
    rows = frame[(frame["workload"] == workload) & (frame["arch"] == "strata") & (frame["entities"] == H1_ENTITY_COUNT)]
    if 1 in set(rows["threads"]) and rows["threads"].nunique() >= SCALING_MIN_THREAD_COUNTS:
        return sorted({H1_ENTITY_COUNT, largest})
    return [largest]


def compute_scaling(frame: pd.DataFrame, workload: str, entities: int) -> pd.DataFrame:
    rows = frame[(frame["workload"] == workload) & (frame["arch"] == "strata") & (frame["entities"] == entities)]
    rows = rows.sort_values("threads").reset_index(drop=True)
    base = rows[rows["threads"] == 1]
    if len(base) != 1:
        raise ValueError(f"scaling of {workload} at {entities} entities needs exactly one 1-thread row")
    base = base.iloc[0]
    result = pd.DataFrame(
        {
            "threads": rows["threads"],
            "median_ms": rows["median_ms"],
            "speedup": base["median_ms"] / rows["median_ms"],
            "speedup_low": base["ci95_low_ms"] / rows["ci95_high_ms"],
            "speedup_high": base["ci95_high_ms"] / rows["ci95_low_ms"],
            "source": rows["source"],
        }
    )
    result["efficiency"] = result["speedup"] / result["threads"]
    result["efficiency_low"] = result["speedup_low"] / result["threads"]
    result["efficiency_high"] = result["speedup_high"] / result["threads"]
    return result


def mark_core_boundary(axes, performance_cores, logical_cores, label: bool) -> None:
    if performance_cores is None:
        return
    axes.axvline(performance_cores, color="#b2182b", linestyle="--", linewidth=1.2, zorder=1)
    if logical_cores is not None and logical_cores > performance_cores:
        axes.axvspan(performance_cores, logical_cores + 0.5, color="#b2182b", alpha=0.06, linewidth=0, zorder=0)
    if label:
        axes.annotate(f"{performance_cores} performance cores", (performance_cores, 1.0),
                      xycoords=("data", "axes fraction"), xytext=(-4, -4), textcoords="offset points",
                      ha="right", va="top", fontsize=7, color="#b2182b")


def scaling_series_label(entities: int, protocols: dict) -> str:
    protocol = protocols.get(entities)
    if protocol is None:
        return f"{compact_count(entities)} entities"
    return f"{compact_count(entities)} entities, {counted(protocol['runs'], 'run')}"


def figure_thread_scaling(dataset: Dataset, directory: Path):
    frame = dataset.aggregate
    selections = []
    for workload in present_workloads(frame):
        tables = [(entities, compute_scaling(frame, workload, entities))
                  for entities in scaling_entity_counts(frame, workload)]
        if tables:
            selections.append((workload, tables))
    if not selections:
        return None
    performance_cores = performance_core_count(dataset.info)
    logical_cores = logical_core_count(dataset.info)
    protocols = protocols_from_frame(frame)
    figure, axes_grid = plt.subplots(2, len(selections), figsize=(4.8 * len(selections), 7.8), squeeze=False,
                                      layout="constrained")
    color = ARCH_COLOR["strata"]
    sources = set()
    for column, (workload, tables) in enumerate(selections):
        speed_axes, efficiency_axes = axes_grid[0][column], axes_grid[1][column]
        all_threads = sorted(set().union(*[set(table["threads"]) for _, table in tables]))
        top = float(max(max(all_threads), max(table["speedup_high"].max() for _, table in tables)))
        efficiency_top = max(1.15, max(float(table["efficiency_high"].max()) for _, table in tables) * 1.05)
        speed_axes.plot([1, max(all_threads)], [1, max(all_threads)], color="#777777", linestyle=":", linewidth=1.1,
                        label="ideal (speedup = threads)")
        efficiency_axes.axhline(1.0, color="#777777", linestyle=":", linewidth=1.1, label="ideal (100%)")
        efficiency_axes.axhline(EFFICIENCY_TARGET, color="#e08214", linestyle="-.", linewidth=1.1,
                                label=f"H1 target ({EFFICIENCY_TARGET:.0%})")
        for index, (entities, table) in enumerate(tables):
            style, marker, alpha = SCALING_LINE_STYLES[min(index, len(SCALING_LINE_STYLES) - 1)]
            sources.update(table["source"])
            threads = table["threads"].to_numpy()
            label = scaling_series_label(entities, protocols)
            speed_axes.plot(threads, table["speedup"], marker=marker, linestyle=style, color=color, alpha=max(alpha, 0.7),
                            linewidth=1.6, markersize=5, label=label)
            speed_axes.fill_between(threads, table["speedup_low"], table["speedup_high"], color=color,
                                    alpha=0.2 * alpha, linewidth=0)
            efficiency_axes.plot(threads, table["efficiency"], marker=marker, linestyle=style, color=color,
                                 alpha=max(alpha, 0.7), linewidth=1.6, markersize=5, label=label)
            efficiency_axes.fill_between(threads, table["efficiency_low"], table["efficiency_high"], color=color,
                                         alpha=0.2 * alpha, linewidth=0)
        for axes in (speed_axes, efficiency_axes):
            mark_core_boundary(axes, performance_cores, logical_cores, True)
            axes.set_xticks(all_threads)
            axes.set_xlim(0.5, max(max(all_threads), logical_cores or 0) + 0.5)
            axes.set_xlabel("Threads (execution contexts, caller included)")
            style_axes(axes)
        speed_axes.set_ylim(0, top * 1.12)
        speed_axes.set_ylabel("Speedup over 1 thread (ratio of median tick times)")
        speed_axes.set_title(workload)
        efficiency_axes.set_ylim(0, efficiency_top)
        efficiency_axes.yaxis.set_major_formatter(FuncFormatter(lambda value, _: f"{value:.0%}"))
        efficiency_axes.set_ylabel("Parallel efficiency (speedup / threads)")
    axes_grid[0][0].legend(loc="lower right", fontsize=8)
    axes_grid[1][0].legend(loc="lower left", fontsize=8)
    boundary = ("dashed vertical line: last performance core, shaded: efficiency cores"
                if performance_cores is not None else "core layout missing from the info block")
    note = textwrap.fill(f"({mode_note(dataset)})", width=150)
    figure.suptitle(f"Thread scaling of the Strata architecture; band is the ratio of the run-level interval bounds; "
                    f"{boundary}\n{note}", fontsize=10)
    name = save_figure(figure, directory, "fig3_thread_scaling.png")
    return FigureRecord("fig3", name, "Speedup and parallel efficiency versus threads", sorted(sources))


def figure_tick_distribution(dataset: Dataset, directory: Path):
    selection = workload_selection(dataset)
    if not selection:
        return None
    figure, axes_row = plt.subplots(1, len(selection), figsize=(4.6 * len(selection), 4.6), squeeze=False,
                                     layout="constrained")
    for axes, (workload, rows) in zip(axes_row[0], selection.items()):
        archs = present_architectures(rows)
        data = []
        for arch in archs:
            entities = int(rows[rows["arch"] == arch].iloc[0]["entities"])
            data.append(dataset.files[(workload, arch, entities, 1)].samples)
        boxes = axes.boxplot(data, whis=(1, 99), showfliers=False, patch_artist=True, widths=0.55,
                             medianprops={"color": "black", "linewidth": 1.4})
        for patch, arch in zip(boxes["boxes"], archs):
            patch.set_facecolor(ARCH_COLOR.get(arch))
            patch.set_alpha(0.75)
        axes.set_yscale("log")
        axes.yaxis.set_major_formatter(FuncFormatter(lambda value, _: f"{value:g}"))
        axes.yaxis.set_minor_formatter(FuncFormatter(lambda value, _: f"{value:g}"))
        axes.set_xticks(range(1, len(archs) + 1))
        axes.set_xticklabels([arch_label(arch) for arch in archs])
        axes.set_xlabel("Architecture")
        axes.set_ylabel("Tick time (ms, log scale)")
        axes.set_title(f"{workload}, {compact_count(int(rows['entities'].iloc[0]))} entities")
        style_axes(axes)
    note = textwrap.fill(f"({selection_note(dataset, selection)})", width=120)
    figure.suptitle(f"Tick-time distribution {selection_heading(selection)}, 1 thread;\n"
                    f"box is p25 to p75, line is the median, whiskers are p1 and p99\n{note}", fontsize=10)
    name = save_figure(figure, directory, "fig4_tick_time_distribution.png")
    return FigureRecord("fig4", name, "Tick-time distribution", selection_sources(dataset, selection))


def figure_memory_layout(dataset: Dataset, directory: Path):
    selection = workload_selection(dataset)
    if not selection:
        return None
    figure, (left, right) = plt.subplots(1, 2, figsize=(6.0 + 2.6 * len(selection), 4.8), layout="constrained")
    grouped_bar_panel(left, selection, "bytes_per_entity", value_format="{:.0f}", ylabel="Payload bytes per entity")
    grouped_bar_panel(right, selection, "fill_ratio", value_format="{:.2f}", ylabel="Fill ratio (payload / reserved)")
    right.set_ylim(0, 1.15)
    for axes in (left, right):
        axes.set_xticks(range(len(selection)))
        axes.set_xticklabels(workload_tick_labels(selection))
        axes.set_xlabel("Workload and entity count")
    left.set_title("Bytes per entity")
    right.set_title("Chunk and container fill ratio")
    handles, labels = right.get_legend_handles_labels()
    figure.legend(handles, labels, title="Architecture", loc="outside lower center", ncol=len(labels))
    left.set_ylim(0, left.get_ylim()[1] * 1.1)
    note = textwrap.fill(f"({selection_note(dataset, selection)})", width=120)
    figure.suptitle(f"Memory layout statistics {selection_heading(selection)}, 1 thread\n{note}", fontsize=10)
    name = save_figure(figure, directory, "fig5_bytes_per_entity_and_fill_ratio.png")
    return FigureRecord("fig5", name, "Bytes per entity and fill ratio", selection_sources(dataset, selection))


WORKLOAD_COLOR = {"W1": "#0072b2", "W2": "#e69f00", "W3": "#009e73", "W4": "#cc79a7"}
ORDERING_COLOR = {"ordered": "#1b9e77", "unordered": "#9a9a9a", "pairorder": "#7570b3"}
ORDERING_LABEL = {"ordered": "ordered (default, cell-order contacts)", "unordered": "unordered",
                  "pairorder": "ordered, entity-pair contacts (variant)"}
SNAPSHOT_SERIES = [
    ("full", 100, "--", "full snapshot"),
    ("dirty", 100, "-", "dirty snapshot, 100% of chunks changed"),
    ("dirty", 25, ":", "dirty snapshot, 25% of chunks changed"),
]
MODE_STYLE = {"full": "--", "dirty": "-"}


def workload_color(workload: str) -> str:
    return WORKLOAD_COLOR.get(workload, "#555555")


CONTROL_WORKLOADS = {"W2", "W4"}
DIFFERENT_WORK_ROWS = {("W3", 1000000, 10), ("W3", 1000000, 14)}
OVERHEAD_SERIES = [("overhead", "ordered"), ("pairorder_overhead", "pairorder")]
OVERHEAD_MARKER = {"ordered": "o", "pairorder": "s"}


def overhead_panel_title(workload: str, entities: int, protocols: dict, full_runs) -> str:
    protocol = protocols.get(int(entities))
    if protocol is None:
        return f"{workload}, {compact_count(entities)} entities"
    tier = "reduced tier, " if full_runs is not None and protocol["runs"] < full_runs else ""
    return f"{workload}, {compact_count(entities)} entities\n{tier}{counted(protocol['runs'], 'run')}"


def draw_overhead_series(axes, rows: pd.DataFrame, column: str, name: str, offset: float) -> None:
    present = rows[column].notna().to_numpy()
    if not present.any():
        return
    positions = np.arange(len(rows))[present] + offset
    values = rows[column].to_numpy()[present] * 100.0
    lows = rows[f"{column}_low"].to_numpy()[present] * 100.0
    highs = rows[f"{column}_high"].to_numpy()[present] * 100.0
    shown, below, above = interval_whiskers(values, lows, highs)
    if shown.any():
        axes.errorbar(positions[shown], values[shown], yerr=[below, above], fmt="none", ecolor="#333333", capsize=3,
                      linewidth=1.0, zorder=2)
    keys = [(row.workload, int(row.entities), int(row.threads)) for row in rows[present].itertuples()]
    for position, value, key in zip(positions, values, keys):
        different = key in DIFFERENT_WORK_ROWS and name == "ordered"
        axes.scatter([position], [value], marker=OVERHEAD_MARKER[name], s=34, zorder=3,
                     facecolors="white" if different else ORDERING_COLOR[name], edgecolors=ORDERING_COLOR[name],
                     linewidths=1.4)
        axes.annotate(f"{value:+.1f}", (position, value), xytext=(5, 0), textcoords="offset points", ha="left",
                      va="center", fontsize=7)


def figure_determinism_overhead(dataset: Dataset, directory: Path):
    table = dataset.tables.get("determinism_overhead")
    if table is None or table.empty:
        return None
    workloads = sorted(table["workload"].unique())
    counts = sorted(int(count) for count in table["entities"].unique())
    protocols = protocols_from_frame(dataset.aggregate)
    full_runs = max(protocol["runs"] for protocol in protocols.values()) if protocols else None
    has_pair = bool(table["pairorder_overhead"].notna().any())
    series = OVERHEAD_SERIES if has_pair else OVERHEAD_SERIES[:1]
    figure, grid = plt.subplots(len(workloads), len(counts), figsize=(2.8 * len(counts) + 0.8, 2.3 * len(workloads) + 1.6),
                                squeeze=False, sharey="row", layout="constrained")
    for row_index, workload in enumerate(workloads):
        for column_index, entities in enumerate(counts):
            axes = grid[row_index][column_index]
            rows = table[(table["workload"] == workload) & (table["entities"] == entities)].sort_values("threads")
            active = [(column, name) for column, name in series if rows[column].notna().any()]
            for index, (column, name) in enumerate(active):
                draw_overhead_series(axes, rows, column, name, (index - (len(active) - 1) / 2) * 0.3)
            axes.axhline(ORDERING_OVERHEAD_TARGET * 100.0, color="#e08214", linestyle="-.", linewidth=1.1)
            axes.axhline(0.0, color="#555555", linewidth=0.8)
            axes.set_xticks(np.arange(len(rows)))
            axes.set_xticklabels([str(int(threads)) for threads in rows["threads"]])
            axes.set_xlim(-0.6, len(rows) - 0.1)
            axes.set_title(overhead_panel_title(workload, entities, protocols, full_runs), fontsize=8)
            axes.tick_params(labelsize=8)
            axes.set_axisbelow(True)
            axes.grid(True, axis="y", color="#d0d0d0", linewidth=0.6)
            if row_index == len(workloads) - 1:
                axes.set_xlabel("Threads", fontsize=8)
            if column_index == 0:
                role = " (control)" if workload in CONTROL_WORKLOADS else ""
                axes.set_ylabel(f"{workload}{role}\noverhead (%)", fontsize=8)
    handles = [Line2D([0], [0], marker=OVERHEAD_MARKER[name], linestyle="none", markerfacecolor=ORDERING_COLOR[name],
                      markeredgecolor=ORDERING_COLOR[name], label=f"{ORDERING_LABEL[name]} over unordered")
               for _, name in series]
    handles.append(Line2D([0], [0], marker="o", linestyle="none", markerfacecolor="white",
                          markeredgecolor=ORDERING_COLOR["ordered"],
                          label="the two builds reach different piles (not the same work)"))
    handles.append(Line2D([0], [0], color="#e08214", linestyle="-.", linewidth=1.1,
                          label=f"H2 limit ({ORDERING_OVERHEAD_TARGET:.0%})"))
    figure.legend(handles=handles, loc="outside lower center", ncol=2, fontsize=8)
    note = textwrap.fill(f"({mode_note(dataset)})", width=110)
    figure.suptitle("Determinism overhead of the Strata architecture: median over the unordered median, minus one;\n"
                    "whiskers are the ratio of the run-level interval bounds (none with 1 run); W2 and W4 run the same "
                    f"code in both builds\n{note}", fontsize=9)
    name = save_figure(figure, directory, "fig6_determinism_overhead.png")
    sources = sorted((set(table["ordered_source"]) | set(table["unordered_source"]) |
                      set(table["pairorder_source"].fillna(""))) - {""})
    return FigureRecord("fig6", name, "Determinism overhead", sources, "determinism_overhead")


def workload_legend_handles(workloads: list) -> list:
    return [Line2D([0], [0], color=workload_color(workload), linewidth=2.2, label=workload) for workload in workloads]


def percent_sweep_entities(rows: pd.DataFrame, workload: str):
    subset = rows[rows["workload"] == workload]
    best, best_count = None, 0
    for entities, group in subset.groupby("entities"):
        distinct = group["changed_percent"].nunique()
        if distinct >= 3 and (distinct > best_count or (distinct == best_count and entities > best)):
            best, best_count = int(entities), distinct
    return best


def figure_snapshot_cost(dataset: Dataset, directory: Path):
    table = dataset.tables.get("snapshot_aggregate")
    if table is None:
        return None
    rows = table[table["window"] == 0]
    if rows.empty:
        return None
    workloads = present_workloads(rows)
    figure, axes_grid = plt.subplots(2, 2, figsize=(11.5, 9.0), layout="constrained")
    time_axes, bytes_axes = axes_grid[0]
    percent_time_axes, percent_bytes_axes = axes_grid[1]
    sources = set()
    for workload in workloads:
        color = workload_color(workload)
        for mode, percent, style, _ in SNAPSHOT_SERIES:
            series = rows[(rows["workload"] == workload) & (rows["mode"] == mode)
                          & (rows["changed_percent"] == percent)].sort_values("entities")
            if series.empty:
                continue
            sources.update(series["source"])
            time_axes.plot(series["entities"], series["snapshot_median_ms"], linestyle=style, marker="o", color=color,
                           linewidth=1.5, markersize=4)
            time_axes.fill_between(series["entities"], series["snapshot_ci95_low_ms"],
                                   series["snapshot_ci95_high_ms"], color=color, alpha=0.18, linewidth=0)
            bytes_axes.plot(series["entities"], series["copied_bytes_median"], linestyle=style, marker="o",
                            color=color, linewidth=1.5, markersize=4)
        entities = percent_sweep_entities(rows, workload)
        if entities is None:
            continue
        for mode in ("full", "dirty"):
            series = rows[(rows["workload"] == workload) & (rows["entities"] == entities)
                          & (rows["mode"] == mode)].sort_values("changed_percent")
            if series.empty:
                continue
            sources.update(series["source"])
            percent_time_axes.plot(series["changed_percent"], series["snapshot_median_ms"],
                                   linestyle=MODE_STYLE[mode], marker="o", color=color, linewidth=1.5, markersize=4)
            percent_time_axes.fill_between(series["changed_percent"], series["snapshot_ci95_low_ms"],
                                           series["snapshot_ci95_high_ms"], color=color, alpha=0.18, linewidth=0)
            percent_bytes_axes.plot(series["changed_percent"], series["copied_bytes_median"],
                                    linestyle=MODE_STYLE[mode], marker="o", color=color, linewidth=1.5, markersize=4)
    for axes in (time_axes, bytes_axes):
        axes.set_xscale("log")
        axes.set_yscale("log")
        axes.set_xticks(sorted(set(rows["entities"])))
        axes.xaxis.set_major_formatter(FuncFormatter(lambda value, _: compact_count(value)))
        axes.minorticks_off()
        axes.set_xlabel("Entities")
        style_axes(axes)
        mark_tier_boundaries(axes, protocols_from_frame(rows))
    for axes in (percent_time_axes, percent_bytes_axes):
        axes.set_yscale("log")
        axes.set_xlabel("Changed-chunk percent (requested)")
        axes.set_xticks(sorted(set(rows["changed_percent"])))
        style_axes(axes)
    time_axes.set_ylabel("Median snapshot time (ms, log scale)")
    bytes_axes.set_ylabel("Median bytes copied per snapshot (log scale)")
    percent_time_axes.set_ylabel("Median snapshot time (ms, log scale)")
    percent_bytes_axes.set_ylabel("Median bytes copied per snapshot (log scale)")
    time_axes.set_title("Snapshot time against entity count")
    bytes_axes.set_title("Snapshot size against entity count")
    percent_time_axes.set_title("Snapshot time against changed-chunk percent")
    percent_bytes_axes.set_title("Snapshot size against changed-chunk percent")
    style_handles = [Line2D([0], [0], color="#333333", linestyle=style, linewidth=1.6, label=label)
                     for _, _, style, label in SNAPSHOT_SERIES]
    time_axes.legend(handles=workload_legend_handles(workloads) + style_handles, fontsize=7, loc="upper left")
    percent_handles = [Line2D([0], [0], color="#333333", linestyle=MODE_STYLE[mode], linewidth=1.6, label=mode)
                       for mode in ("full", "dirty")]
    percent_time_axes.legend(handles=workload_legend_handles(workloads) + percent_handles, fontsize=7,
                             loc="lower right")
    sweeps = ", ".join(f"{workload} at {compact_count(percent_sweep_entities(rows, workload))}"
                       for workload in workloads if percent_sweep_entities(rows, workload) is not None)
    figure.suptitle(f"Snapshot cost, window 0; bottom row at {sweeps}; band is the run-level interval of the median\n"
                    f"({snapshot_note(dataset, rows)})", fontsize=10)
    name = save_figure(figure, directory, "fig7_snapshot_cost.png")
    return FigureRecord("fig7", name, "Snapshot time and size", sorted(sources), "snapshot_aggregate")


def figure_rollback_window(dataset: Dataset, directory: Path):
    table = dataset.tables.get("rollback_window")
    if table is None or table.empty:
        return None
    figure, axes = plt.subplots(figsize=(7.6, 5.2), layout="constrained")
    sources = set()
    for text in table["sources"]:
        sources.update(text.split(";"))
    for (workload, threads, percent), group in table.groupby(["workload", "threads", "changed_percent"]):
        rank = sorted(WORKLOAD_COLOR).index(workload) if workload in WORKLOAD_COLOR else 0
        marker = ("o", "s", "^", "D")[rank % 4]
        by_mode = {mode: series.sort_values("entities") for mode, series in group.groupby("mode")}
        curves = [(mode, series[["entities", "max_window"]].to_numpy().tolist()) for mode, series in by_mode.items()]
        identical = len(curves) > 1 and all(points == curves[0][1] for _, points in curves)
        for mode, series in by_mode.items():
            if identical and mode != sorted(by_mode)[0]:
                continue
            label_mode = " and ".join(sorted(by_mode)) if identical else mode
            hollow = mode == "full" and not identical
            axes.plot(series["entities"], series["max_window"], linestyle=MODE_STYLE.get(mode, "-"), marker=marker,
                      color=workload_color(workload), linewidth=1.6, markersize=10 - 2 * rank,
                      markerfacecolor="white" if hollow else workload_color(workload),
                      label=f"{workload}, {label_mode}, {threads} threads")
    axes.axhline(8, color="#e08214", linestyle="-.", linewidth=1.1, label="H3 target window (8 ticks)")
    axes.set_xscale("log")
    axes.set_xticks(sorted(set(table["entities"])))
    axes.xaxis.set_major_formatter(FuncFormatter(lambda value, _: compact_count(value)))
    axes.minorticks_off()
    axes.set_ylim(-0.5, MAX_ROLLBACK_WINDOW + 0.8)
    axes.set_yticks(range(0, MAX_ROLLBACK_WINDOW + 1))
    axes.set_xlabel("Entities")
    axes.set_ylabel(f"Largest window (ticks) with median frame <= {FRAME_BUDGET_MS:.2f} ms")
    axes.legend(fontsize=8, loc="lower left")
    style_axes(axes)
    window_rows = dataset.tables["snapshot_aggregate"]
    window_rows = window_rows[window_rows["window"] > 0]
    mark_tier_boundaries(axes, protocols_from_frame(window_rows), 0.72, "center")
    note = textwrap.fill(f"({snapshot_note(dataset, window_rows)})", width=78)
    axes.set_title(f"Maximum sustainable rollback window at 60 Hz\n0: even a 1-tick window exceeds the budget; "
                   f"{MAX_ROLLBACK_WINDOW}: the largest window measured\n{note}", fontsize=9)
    name = save_figure(figure, directory, "fig8_rollback_window.png")
    return FigureRecord("fig8", name, "Maximum sustainable rollback window", sorted(sources), "rollback_window")


LOSS_COLORS = ["#1b9e77", "#7570b3", "#e6ab02", "#d95f02", "#e7298a", "#666666"]


def loss_label(loss: float) -> str:
    return f"loss {loss * 100:g}%"


def figure_rollback_sweep(dataset: Dataset, directory: Path):
    table = dataset.tables.get("rollback_sweep")
    if table is None or table.empty:
        return None
    first = next(iter(dataset.rollbacks.values()))
    window = int(first.settings["rollback_window"])
    figure, (top, bottom) = plt.subplots(2, 1, figsize=(7.6, 7.0), sharex=True, layout="constrained")
    sources = set()
    losses = sorted(set(table["loss"]))
    for index, loss in enumerate(losses):
        series = table[table["loss"] == loss].sort_values("latency_ms")
        for text in series["sources"]:
            sources.update(text.split(";"))
        color = LOSS_COLORS[index % len(LOSS_COLORS)]
        latency = series["latency_ms"]
        top.plot(latency, series["rollbacks_median"], color=color, marker="o", markersize=4, linewidth=1.5)
        top.fill_between(latency, series["rollbacks_min"], series["rollbacks_max"], color=color, alpha=0.18,
                         linewidth=0)
        bottom.plot(latency, series["mean_resimulated_median"], color=color, marker="o", markersize=4,
                    linewidth=1.5, linestyle="-")
        bottom.plot(latency, series["max_resimulated_max"], color=color, marker="^", markersize=4, linewidth=1.2,
                    linestyle="--")
    bottom.axhline(window, color="#888888", linestyle=":", linewidth=1.1)
    bottom.text(latency.min(), window, " rollback window", va="bottom", fontsize=8, color="#666666")
    top.set_ylabel("Rollbacks, both peers (median over seeds)")
    bottom.set_ylabel("Resimulated ticks per rollback")
    bottom.set_xlabel("Simulated one-way latency (ms)")
    handles = [Line2D([0], [0], color=LOSS_COLORS[index % len(LOSS_COLORS)], linewidth=2, label=loss_label(loss))
               for index, loss in enumerate(losses)]
    top.legend(handles=handles, fontsize=8, loc="lower right", ncol=2)
    depth_handles = [
        Line2D([0], [0], color="#333333", marker="o", markersize=4, linestyle="-", label="mean (median over seeds)"),
        Line2D([0], [0], color="#333333", marker="^", markersize=4, linestyle="--", label="maximum (worst seed)"),
    ]
    bottom.legend(handles=depth_handles, fontsize=8, loc="lower right")
    style_axes(top)
    style_axes(bottom)
    seeds = int(table["seeds"].max())
    settings = first.settings
    figure.suptitle(
        f"Rollback cost against network conditions, scene {settings['scene']}, {settings['ticks']} ticks, "
        f"jitter {settings['jitter_ms']} ms, input delay {settings['input_delay']}\n"
        f"band: minimum to maximum over {seeds} seed(s); maximum curve: worst seed ({'quick mode: short runs, indicative only' if dataset.mode == 'quick' else 'full sweep'})",
        fontsize=9,
    )
    name = save_figure(figure, directory, "fig9_rollback_sweep.png")
    return FigureRecord("fig9", name, "Rollbacks and resimulated ticks against latency and loss", sorted(sources),
                        "rollback_sweep")


FIGURES = [
    figure_tick_time_vs_entities,
    figure_ns_per_entity,
    figure_thread_scaling,
    figure_tick_distribution,
    figure_memory_layout,
    figure_determinism_overhead,
    figure_snapshot_cost,
    figure_rollback_window,
    figure_rollback_sweep,
]


def remove_stale_figures(directory: Path) -> None:
    if directory.is_dir():
        for stale in directory.glob("fig*.png"):
            stale.unlink()
        manifest = directory / "manifest.json"
        if manifest.exists():
            manifest.unlink()


def render_figures(dataset: Dataset, directory: Path) -> list:
    remove_stale_figures(directory)
    records = []
    for builder in FIGURES:
        record = builder(dataset, directory)
        if record is not None:
            records.append(record)
    return records


def write_manifest(dataset: Dataset, records: list, aggregate_path: Path, directory: Path,
                   table_paths: dict = None) -> Path:
    table_paths = table_paths or {}
    every_file = (list(dataset.files.values()) + list(dataset.unordered.values()) + list(dataset.pairorder.values()) +
                  list(dataset.snapshots.values()) + list(dataset.rollbacks.values()))
    inputs = [
        {"path": relative_to_root(item.path), "sha256": item.sha256}
        for item in sorted(every_file, key=lambda item: relative_to_root(item.path))
    ]
    input_hash = {entry["path"]: entry["sha256"] for entry in inputs}
    aggregate_paths = {"aggregate": aggregate_path, **table_paths}
    manifest = {
        "mode": dataset.mode,
        "generator": "scripts/plot.py",
        "bootstrap": {"seed": BOOTSTRAP_SEED, "resamples": BOOTSTRAP_RESAMPLES, "minimum_runs": BOOTSTRAP_MIN_RUNS,
                      "interval": "whole runs are resampled with replacement and their ticks pooled; "
                                  "percentile 2.5 to 97.5 of the pooled median",
                      "below_minimum_runs": "smallest and largest per-run median; with one run no interval"},
        "protocol": protocol_manifest(dataset.protocols),
        "info": dataset.info,
        "aggregate": {"path": relative_to_root(aggregate_path), "sha256": file_sha256(aggregate_path)},
        "tables": [
            {"path": relative_to_root(path), "sha256": file_sha256(path)} for path in table_paths.values()
        ],
        "inputs": inputs,
        "figures": [
            {
                "id": record.figure_id,
                "file": relative_to_root(directory / record.file),
                "title": record.title,
                "aggregate": relative_to_root(aggregate_paths[record.aggregate]),
                "sources": [{"path": source, "sha256": input_hash[source]} for source in record.sources],
            }
            for record in records
        ],
    }
    path = directory / "manifest.json"
    with open(path, "w", encoding="utf-8") as stream:
        json.dump(manifest, stream, indent=2, sort_keys=False)
        stream.write("\n")
    return path


def write_tables(dataset: Dataset, out_dir: Path) -> dict:
    for stale in ("determinism_overhead", "snapshot_aggregate", "rollback_window", "rollback_sweep"):
        stale_path = out_dir / f"{stale}.csv"
        if stale_path.exists():
            stale_path.unlink()
    paths = {}
    for name, table in dataset.tables.items():
        paths[name] = out_dir / f"{name}.csv"
        table.to_csv(paths[name], index=False, float_format="%.9g")
    return paths


def run(raw_dir: Path, out_dir: Path, mode: str) -> list:
    dataset = build_dataset(raw_dir, mode)
    out_dir.mkdir(parents=True, exist_ok=True)
    aggregate_path = out_dir / "aggregate.csv"
    write_aggregate(dataset, aggregate_path)
    table_paths = write_tables(dataset, out_dir)
    figure_dir = out_dir / "figures"
    records = render_figures(dataset, figure_dir)
    write_manifest(dataset, records, aggregate_path, figure_dir, table_paths)
    return records


def main(argv: list) -> int:
    parser = argparse.ArgumentParser(description="Aggregate strata bench CSV files and draw the evaluation figures")
    parser.add_argument("--raw", required=True, type=Path)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--mode", choices=["quick", "full"], default="full")
    arguments = parser.parse_args(argv)
    try:
        records = run(arguments.raw, arguments.out, arguments.mode)
    except ValueError as error:
        print(f"plot.py: {error}", file=sys.stderr)
        return 1
    for record in records:
        print(f"{record.figure_id} {record.file}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
