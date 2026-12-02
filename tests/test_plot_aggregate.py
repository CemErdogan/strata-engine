#!/usr/bin/env python3
import contextlib
import io
import json
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np
import pandas as pd

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "scripts"))

import plot
import tables

INFO = {"machine": {"model": "fixture"}, "git": {"commit": "0123456789abcdef", "dirty": False}}


def write_csv(directory, workload, arch, entities, threads, samples, info=None, runs=1, bytes_per_entity=44.0,
              merge=None, warmup=2, contact_order=None):
    bench = {
        "workload": workload,
        "arch": arch,
        "entities": entities,
        "threads": threads,
        "warmup": warmup,
        "ticks": len(samples) // runs,
        "runs": runs,
        "seed": 1,
    }
    if merge is not None:
        bench["merge"] = merge
    if contact_order is not None:
        bench["contact_order"] = contact_order
    storage = {
        "entities": entities,
        "payload_bytes": int(bytes_per_entity * entities),
        "reserved_bytes": int(bytes_per_entity * entities * 1.25),
        "containers": 1,
        "fill_ratio": 0.8,
        "bytes_per_entity": bytes_per_entity,
    }
    lines = ["# strata-bench-csv format=1", "# bench-json: " + json.dumps(bench, separators=(",", ":"))]
    lines.append("# storage-json: " + json.dumps(storage, separators=(",", ":")))
    lines.append("# info-json-begin")
    for text in json.dumps(info or INFO, indent=2).splitlines():
        lines.append("# " + text)
    lines.append("# info-json-end")
    lines.append("run,tick,entities,tick_ms")
    if len(samples) % runs:
        raise ValueError(f"{len(samples)} samples do not split into {runs} runs")
    ticks = len(samples) // runs
    for index, value in enumerate(samples):
        lines.append(f"{index // ticks},{index % ticks},{entities},{value:.6f}")
    path = Path(directory) / f"{workload}_{arch}_n{entities}_t{threads}.csv"
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return path


class StatisticsTest(unittest.TestCase):
    def test_nearest_rank_differs_from_interpolation(self):
        values = np.arange(1.0, 11.0)
        self.assertAlmostEqual(float(np.percentile(values, 95)), 9.55)
        self.assertEqual(plot.nearest_rank_percentile(values, 0.95), 10.0)
        self.assertEqual(plot.nearest_rank_percentile(values, 0.99), 10.0)
        self.assertEqual(plot.nearest_rank_percentile(values, 0.50), 5.0)
        self.assertEqual(plot.nearest_rank_percentile(np.array([4.0, 1.0, 3.0, 2.0]), 0.75), 3.0)

    def test_median_is_mean_of_middle_pair(self):
        self.assertEqual(plot.median_of(np.arange(1.0, 11.0)), 5.5)
        self.assertEqual(plot.median_of(np.array([3.0, 1.0, 2.0])), 2.0)

    def test_run_level_bootstrap_is_deterministic_and_brackets_the_median(self):
        generator = np.random.default_rng(3)
        run_ids = np.repeat(np.arange(6), 40)
        values = generator.normal(1.0, 0.05, size=240) + 0.1 * run_ids
        first = plot.run_level_median_interval(values, run_ids)
        second = plot.run_level_median_interval(values, run_ids)
        self.assertEqual(first, second)
        self.assertLessEqual(first[0], plot.median_of(values))
        self.assertGreaterEqual(first[1], plot.median_of(values))
        self.assertLess(first[0], first[1])

    def test_run_level_interval_is_wider_than_the_tick_noise_when_runs_differ(self):
        run_ids = np.repeat(np.arange(10), 200)
        generator = np.random.default_rng(5)
        values = 1.0 + 0.2 * (run_ids % 2) + generator.normal(0.0, 0.001, size=2000)
        low, high = plot.run_level_median_interval(values, run_ids)
        self.assertGreater(high - low, 0.05)

    def test_few_runs_give_the_range_of_run_medians(self):
        run_ids = np.repeat(np.arange(3), 3)
        values = np.array([1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0, 9.0])
        self.assertEqual(plot.interval_rule(3), "range_of_run_medians")
        self.assertEqual(plot.run_level_median_interval(values, run_ids), (2.0, 8.0))

    def test_one_run_gives_no_interval(self):
        values = np.array([1.0, 2.0, 6.0])
        self.assertEqual(plot.interval_rule(1), "none")
        low, high = plot.run_level_median_interval(values, np.zeros(3, dtype=np.int64))
        self.assertTrue(np.isnan(low) and np.isnan(high))

    def test_one_run_writes_empty_interval_cells(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory)
            write_csv(path, "W2", "strata", 1000, 1, [1.0, 2.0, 3.0])
            out = path / "out"
            plot.run(path, out, "quick")
            text = (out / "aggregate.csv").read_text().splitlines()
            header = text[0].split(",")
            cells = text[1].split(",")
            self.assertEqual(cells[header.index("ci95_low_ms")], "")
            self.assertEqual(cells[header.index("ci95_high_ms")], "")
            self.assertEqual(cells[header.index("median_ms")], "2")

    def test_whiskers_skip_missing_intervals(self):
        present, below, above = plot.interval_whiskers(np.array([1.0, 2.0]), np.array([np.nan, 1.5]),
                                                       np.array([np.nan, 2.5]))
        self.assertEqual(list(present), [False, True])
        self.assertEqual(list(below), [0.5])
        self.assertEqual(list(above), [0.5])

    def test_interval_rule_switches_to_the_bootstrap_at_the_minimum_run_count(self):
        self.assertEqual(plot.interval_rule(plot.BOOTSTRAP_MIN_RUNS - 1), "range_of_run_medians")
        self.assertEqual(plot.interval_rule(plot.BOOTSTRAP_MIN_RUNS), "bootstrap_over_runs")

    def test_run_labels_must_match_the_samples(self):
        with self.assertRaises(ValueError):
            plot.run_level_median_interval(np.array([1.0, 2.0]), np.array([0]))

    def test_summary_uses_requested_entities_for_ns_per_entity(self):
        values = np.arange(1.0, 11.0) * 0.001
        summary = plot.summarize_samples(values, np.zeros(len(values), dtype=np.int64), 1000)
        self.assertAlmostEqual(summary["median_ms"], 0.0055)
        self.assertAlmostEqual(summary["ns_per_entity"], 5.5)
        self.assertEqual(summary["samples"], 10)
        self.assertAlmostEqual(summary["max_ms"], 0.01)


INFO_WITH_CORES = {**INFO, "cores": {"hw.perflevel0.physicalcpu": 10, "hw.perflevel1.physicalcpu": 4, "logical": 14}}


class ScalingTest(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.path = Path(self.directory.name)

    def tearDown(self):
        self.directory.cleanup()

    def populate(self, info):
        constant = np.full(10, 1.0)
        for workload in ("W1", "W2"):
            write_csv(self.path, workload, "oop", 1000, 1, constant * 8.0, info=info, runs=2)
            for threads, median in ((1, 8.0), (2, 4.0), (4, 2.5), (10, 1.0), (14, 1.0)):
                write_csv(self.path, workload, "strata", 1000, threads, constant * median, info=info, runs=2)
            write_csv(self.path, workload, "strata", 100, 1, constant, info=info, runs=2)

    def test_speedup_and_efficiency_are_ratios_of_medians(self):
        self.populate(INFO_WITH_CORES)
        dataset = plot.build_dataset(self.path, "quick")
        self.assertEqual(plot.scaling_entity_count(dataset.aggregate, "W1"), 1000)
        table = plot.compute_scaling(dataset.aggregate, "W1", 1000)
        self.assertEqual(list(table["threads"]), [1, 2, 4, 10, 14])
        self.assertEqual(list(table["speedup"]), [1.0, 2.0, 3.2, 8.0, 8.0])
        self.assertAlmostEqual(table["efficiency"].iloc[2], 0.8)
        self.assertAlmostEqual(table["efficiency"].iloc[3], 0.8)
        self.assertAlmostEqual(table["efficiency"].iloc[4], 8.0 / 14.0)
        self.assertTrue(all(table["speedup_low"] <= table["speedup"]))
        self.assertTrue(all(table["speedup_high"] >= table["speedup"]))

    def test_scaling_counts_include_the_hypothesis_count_when_it_has_a_sweep(self):
        constant = np.full(10, 1.0)
        for entities in (100000, 1000000):
            for threads, median in ((1, 8.0), (2, 4.0), (4, 2.5)):
                write_csv(self.path, "W1", "strata", entities, threads, constant * median, info=INFO_WITH_CORES)
        write_csv(self.path, "W2", "strata", 1000000, 1, constant, info=INFO_WITH_CORES)
        for threads in (2, 4):
            write_csv(self.path, "W2", "strata", 1000000, threads, constant, info=INFO_WITH_CORES)
        dataset = plot.build_dataset(self.path, "quick")
        self.assertEqual(plot.scaling_entity_counts(dataset.aggregate, "W1"), [100000, 1000000])
        self.assertEqual(plot.scaling_entity_counts(dataset.aggregate, "W2"), [1000000])
        self.assertEqual(plot.scaling_entity_counts(dataset.aggregate, "W3"), [])

    def test_core_layout_is_read_from_the_info_block(self):
        self.assertEqual(plot.performance_core_count(INFO_WITH_CORES), 10)
        self.assertEqual(plot.logical_core_count(INFO_WITH_CORES), 14)
        self.assertIsNone(plot.performance_core_count(INFO))

    def test_no_sweep_means_no_scaling_figure(self):
        write_csv(self.path, "W2", "strata", 1000, 1, [1.0, 2.0])
        write_csv(self.path, "W2", "strata", 1000, 2, [1.0, 2.0])
        dataset = plot.build_dataset(self.path, "quick")
        self.assertIsNone(plot.scaling_entity_count(dataset.aggregate, "W2"))
        self.assertIsNone(plot.figure_thread_scaling(dataset, self.path / "figures"))

    def test_end_to_end_adds_the_scaling_figure_with_sources(self):
        self.populate(INFO_WITH_CORES)
        out = self.path / "out"
        records = plot.run(self.path, out, "quick")
        ids = [record.figure_id for record in records]
        self.assertIn("fig3", ids)
        self.assertEqual(ids, sorted(ids))
        scaling = next(record for record in records if record.figure_id == "fig3")
        self.assertEqual(len(scaling.sources), 10)
        self.assertTrue((out / "figures" / "fig3_thread_scaling.png").is_file())

    def test_scaling_figure_is_drawn_without_a_core_layout(self):
        self.populate(INFO)
        records = plot.run(self.path, self.path / "out", "quick")
        self.assertIn("fig3", [record.figure_id for record in records])


class AggregateTest(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.path = Path(self.directory.name)

    def tearDown(self):
        self.directory.cleanup()

    def populate(self):
        base = np.arange(1.0, 11.0) * 0.001
        for workload in ("W1", "W2"):
            for arch, factor in (("oop", 4.0), ("entt", 2.0), ("strata", 1.0)):
                for entities in (100, 1000):
                    write_csv(self.path, workload, arch, entities, 1, base * factor * entities / 100.0, runs=2)

    def test_header_and_columns_are_parsed(self):
        path = write_csv(self.path, "W2", "oop", 200, 4, [0.1, 0.2, 0.3, 0.4], runs=2)
        parsed = plot.parse_bench_csv(path)
        self.assertEqual(parsed.bench["arch"], "oop")
        self.assertEqual(parsed.bench["threads"], 4)
        self.assertEqual(parsed.storage["bytes_per_entity"], 44.0)
        self.assertEqual(parsed.info["git"]["commit"], "0123456789abcdef")
        self.assertEqual(list(parsed.samples), [0.1, 0.2, 0.3, 0.4])
        self.assertEqual(list(parsed.run_ids), [0, 0, 1, 1])

    def test_a_file_with_fewer_rows_than_runs_times_ticks_is_refused(self):
        path = write_csv(self.path, "W2", "oop", 200, 1, [0.1, 0.2, 0.3, 0.4], runs=2)
        lines = path.read_text().splitlines()
        path.write_text("\n".join(lines[:-1]) + "\n", encoding="utf-8")
        with self.assertRaises(ValueError) as caught:
            plot.parse_bench_csv(path)
        self.assertIn("2 runs of 2 ticks", str(caught.exception))

    def test_a_file_listed_as_completed_must_exist(self):
        write_csv(self.path, "W2", "oop", 100, 1, [0.1, 0.2])
        listed = [f"results/raw/{self.path.name}/W2_oop_n100_t1.csv",
                  f"results/raw/{self.path.name}/snapshot/W2_n100_dirty_c100_w0_t1.csv"]
        (self.path / "completed.txt").write_text(listed[0] + "\n", encoding="utf-8")
        self.assertEqual(len(plot.build_dataset(self.path, "quick").files), 1)
        (self.path / "completed.txt").write_text("\n".join(listed) + "\n", encoding="utf-8")
        with self.assertRaises(ValueError) as caught:
            plot.build_dataset(self.path, "quick")
        self.assertIn("W2_n100_dirty_c100_w0_t1.csv", str(caught.exception))
        self.assertEqual(plot.main(["--raw", str(self.path), "--out", str(self.path / "out"), "--mode", "quick"]), 1)

    def test_completed_entries_resolve_against_the_raw_directory(self):
        self.assertEqual(plot.completed_entry_path(self.path, f"results/raw/{self.path.name}/unordered/a.csv"),
                         self.path / "unordered" / "a.csv")
        self.assertEqual(plot.completed_entry_path(self.path, "/absolute/a.csv"), Path("/absolute/a.csv"))

    def test_aggregate_rows_match_the_hand_computed_statistics(self):
        self.populate()
        dataset = plot.build_dataset(self.path, "quick")
        self.assertEqual(list(dataset.aggregate.columns), plot.AGGREGATE_COLUMNS)
        self.assertEqual(len(dataset.aggregate), 12)
        row = dataset.aggregate[
            (dataset.aggregate.workload == "W1")
            & (dataset.aggregate.arch == "oop")
            & (dataset.aggregate.entities == 1000)
        ].iloc[0]
        self.assertAlmostEqual(row["median_ms"], 0.0055 * 4.0 * 10.0)
        self.assertAlmostEqual(row["p95_ms"], 0.01 * 4.0 * 10.0)
        self.assertAlmostEqual(row["p99_ms"], 0.01 * 4.0 * 10.0)
        self.assertAlmostEqual(row["max_ms"], 0.01 * 4.0 * 10.0)
        self.assertAlmostEqual(row["ns_per_entity"], 0.0055 * 4.0 * 10.0 * 1.0e6 / 1000)
        self.assertLessEqual(row["ci95_low_ms"], row["median_ms"])
        self.assertGreaterEqual(row["ci95_high_ms"], row["median_ms"])
        self.assertEqual(row["bytes_per_entity"], 44.0)

    def test_inconsistent_info_blocks_are_rejected(self):
        write_csv(self.path, "W2", "oop", 100, 1, [0.1, 0.2])
        other = dict(INFO)
        other["git"] = {"commit": "ffffffff", "dirty": False}
        write_csv(self.path, "W2", "entt", 100, 1, [0.1, 0.2], info=other)
        with self.assertRaises(ValueError):
            plot.build_dataset(self.path, "quick")

    def test_duplicate_configurations_are_rejected(self):
        original = write_csv(self.path, "W2", "oop", 100, 1, [0.1, 0.2])
        shutil.copy(original, self.path / "copy.csv")
        with self.assertRaises(ValueError):
            plot.build_dataset(self.path, "quick")

    def test_end_to_end_writes_aggregate_figures_and_a_traceable_manifest(self):
        self.populate()
        out = self.path / "out"
        records = plot.run(self.path, out, "quick")
        self.assertEqual([record.figure_id for record in records], ["fig1", "fig2", "fig4", "fig5"])
        self.assertTrue((out / "aggregate.csv").is_file())
        manifest = json.loads((out / "figures" / "manifest.json").read_text())
        self.assertEqual(manifest["mode"], "quick")
        self.assertEqual(manifest["info"]["git"]["commit"], "0123456789abcdef")
        self.assertEqual(len(manifest["inputs"]), 12)
        known = {entry["path"]: entry["sha256"] for entry in manifest["inputs"]}
        for figure in manifest["figures"]:
            self.assertTrue((out / "figures" / Path(figure["file"]).name).is_file())
            self.assertTrue(figure["sources"])
            for source in figure["sources"]:
                self.assertEqual(known[source["path"]], source["sha256"])


INFO_ORDERED = {**INFO, "build": {"type": "Release", "ordered_merge": True}}
INFO_UNORDERED = {**INFO, "build": {"type": "Release", "ordered_merge": False}}
INFO_PAIR = {**INFO, "build": {"type": "Release", "ordered_merge": True, "contact_order": "pair"}}


class DeterminismOverheadTest(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.path = Path(self.directory.name)
        self.unordered = self.path / "unordered"
        self.unordered.mkdir()

    def tearDown(self):
        self.directory.cleanup()

    def populate(self):
        for workload, ordered, unordered in (("W1", 1.15, 1.0), ("W2", 2.0, 2.5)):
            for threads in (1, 8):
                write_csv(self.path, workload, "strata", 1000, threads, np.full(10, ordered * threads),
                          info=INFO_ORDERED, merge="ordered", runs=2)
                write_csv(self.unordered, workload, "strata", 1000, threads, np.full(10, unordered * threads),
                          info=INFO_UNORDERED, merge="unordered", runs=2)

    def test_info_blocks_differing_only_in_the_ordering_flag_are_accepted(self):
        self.populate()
        dataset = plot.build_dataset(self.path, "quick")
        self.assertEqual(len(dataset.unordered), 4)
        self.assertEqual(len(dataset.files), 4)

    def test_overhead_is_the_ratio_of_medians_minus_one(self):
        self.populate()
        table = plot.build_dataset(self.path, "quick").tables["determinism_overhead"]
        self.assertEqual(list(table.columns), plot.DETERMINISM_COLUMNS)
        row = table[(table.workload == "W1") & (table.threads == 8)].iloc[0]
        self.assertAlmostEqual(row["ordered_median_ms"], 9.2)
        self.assertAlmostEqual(row["unordered_median_ms"], 8.0)
        self.assertAlmostEqual(row["overhead"], 0.15)
        self.assertAlmostEqual(row["overhead_low"], 0.15)
        self.assertAlmostEqual(row["overhead_high"], 0.15)
        faster = table[(table.workload == "W2") & (table.threads == 1)].iloc[0]
        self.assertAlmostEqual(faster["overhead"], -0.2)

    def write_pairorder(self, info=INFO_PAIR, merge="ordered", contact_order="pair", workload="W1"):
        pairorder = self.path / "pairorder"
        pairorder.mkdir(exist_ok=True)
        write_csv(pairorder, workload, "strata", 1000, 8, np.full(10, 8.4), info=info, merge=merge,
                  contact_order=contact_order, runs=2)

    def test_pair_order_results_form_a_third_series(self):
        self.populate()
        self.write_pairorder()
        dataset = plot.build_dataset(self.path, "quick")
        self.assertEqual(len(dataset.pairorder), 1)
        table = dataset.tables["determinism_overhead"]
        self.assertEqual(list(table.columns), plot.DETERMINISM_COLUMNS)
        row = table[(table.workload == "W1") & (table.threads == 8)].iloc[0]
        self.assertAlmostEqual(row["pairorder_median_ms"], 8.4)
        self.assertAlmostEqual(row["pairorder_overhead"], 0.05)
        other = table[(table.workload == "W1") & (table.threads == 1)].iloc[0]
        self.assertTrue(np.isnan(other["pairorder_median_ms"]))
        with tempfile.TemporaryDirectory() as figures:
            record = plot.figure_determinism_overhead(dataset, Path(figures))
            self.assertIn("pairorder", " ".join(record.sources))

    def test_pair_order_results_differing_in_more_than_the_contact_order_are_refused(self):
        self.populate()
        self.write_pairorder(info={**INFO_PAIR, "build": {"type": "Release", "ordered_merge": False,
                                                          "contact_order": "pair"}})
        with self.assertRaises(ValueError):
            plot.build_dataset(self.path, "quick")

    def test_pair_order_results_must_say_pair(self):
        self.populate()
        self.write_pairorder(contact_order="cell")
        with self.assertRaises(ValueError):
            plot.build_dataset(self.path, "quick")

    def test_any_other_info_difference_is_refused(self):
        self.populate()
        other = {**INFO_UNORDERED, "git": {"commit": "ffffffff", "dirty": False}}
        write_csv(self.unordered, "W1", "strata", 1000, 8, np.full(10, 1.0), info=other, merge="unordered", runs=2)
        with self.assertRaises(ValueError):
            plot.build_dataset(self.path, "quick")

    def test_a_different_build_type_is_refused(self):
        self.populate()
        other = {**INFO_UNORDERED, "build": {"type": "Debug", "ordered_merge": False}}
        write_csv(self.unordered, "W1", "strata", 1000, 8, np.full(10, 1.0), info=other, merge="unordered", runs=2)
        with self.assertRaises(ValueError):
            plot.build_dataset(self.path, "quick")

    def test_an_unordered_file_that_says_ordered_is_refused(self):
        self.populate()
        write_csv(self.unordered, "W1", "strata", 1000, 8, np.full(10, 1.0), info=INFO_UNORDERED, merge="ordered", runs=2)
        with self.assertRaises(ValueError):
            plot.build_dataset(self.path, "quick")
        write_csv(self.unordered, "W1", "strata", 1000, 8, np.full(10, 1.0), info=INFO_ORDERED, merge="unordered", runs=2)
        with self.assertRaises(ValueError):
            plot.build_dataset(self.path, "quick")

    def test_a_different_protocol_is_refused(self):
        self.populate()
        write_csv(self.unordered, "W1", "strata", 1000, 8, np.full(10, 1.0), info=INFO_UNORDERED, merge="unordered",
                  warmup=5)
        with self.assertRaises(ValueError):
            plot.build_dataset(self.path, "quick")

    def test_an_unordered_file_without_an_ordered_counterpart_is_refused(self):
        self.populate()
        write_csv(self.unordered, "W4", "strata", 1000, 8, np.full(10, 1.0), info=INFO_UNORDERED, merge="unordered", runs=2)
        with self.assertRaises(ValueError):
            plot.build_dataset(self.path, "quick")

    def test_duplicate_unordered_configurations_are_refused(self):
        self.populate()
        shutil.copy(self.unordered / "W1_strata_n1000_t8.csv", self.unordered / "copy.csv")
        with self.assertRaises(ValueError):
            plot.build_dataset(self.path, "quick")

    def test_the_main_set_must_be_ordered_to_be_compared(self):
        write_csv(self.path, "W1", "strata", 1000, 8, np.full(10, 1.0), info=INFO, merge="ordered")
        write_csv(self.unordered, "W1", "strata", 1000, 8, np.full(10, 1.0), info=INFO_UNORDERED, merge="unordered")
        with self.assertRaises(ValueError):
            plot.build_dataset(self.path, "quick")

    def test_an_unordered_file_in_the_main_directory_is_refused(self):
        self.populate()
        write_csv(self.path, "W4", "strata", 1000, 8, np.full(10, 1.0), info=INFO_UNORDERED, merge="unordered", runs=2)
        with self.assertRaises(ValueError):
            plot.build_dataset(self.path, "quick")

    def test_end_to_end_draws_figure_6_from_both_sets_and_records_every_input(self):
        self.populate()
        out = self.path / "out"
        records = plot.run(self.path, out, "quick")
        figure = next(record for record in records if record.figure_id == "fig6")
        self.assertEqual(len(figure.sources), 8)
        self.assertTrue((out / "figures" / "fig6_determinism_overhead.png").is_file())
        self.assertTrue((out / "determinism_overhead.csv").is_file())
        manifest = json.loads((out / "figures" / "manifest.json").read_text())
        known = {entry["path"]: entry["sha256"] for entry in manifest["inputs"]}
        self.assertEqual(len(known), 8)
        entry = next(item for item in manifest["figures"] if item["id"] == "fig6")
        self.assertTrue(entry["aggregate"].endswith("determinism_overhead.csv"))
        for source in entry["sources"]:
            self.assertEqual(known[source["path"]], source["sha256"])
        self.assertTrue(any(table["path"].endswith("determinism_overhead.csv") for table in manifest["tables"]))

    def test_without_unordered_results_there_is_no_figure_6(self):
        write_csv(self.path, "W1", "strata", 1000, 1, np.full(10, 1.0), info=INFO_ORDERED, merge="ordered")
        records = plot.run(self.path, self.path / "out", "quick")
        self.assertNotIn("fig6", [record.figure_id for record in records])


def write_snapshot_csv(directory, workload, entities, mode, percent, window, info=None, step=1.0, snapshot=0.5,
                       rollback=0.0, copied=1000, slot=2000, ticks=4, threads=1, warmup=20):
    settings = {
        "workload": workload,
        "arch": "strata",
        "entities": entities,
        "threads": threads,
        "warmup": warmup,
        "ticks": ticks,
        "runs": 1,
        "seed": 1,
        "mode": mode,
        "changed_percent": percent,
        "ring": 13,
        "window": window,
        "merge": "ordered",
        "label": "Strata-1",
    }
    pool = {"reserved_bytes": 1, "live_blocks": 1, "free_blocks": 0}
    lines = ["# strata-snapshot-csv format=1", "# snapshot-json: " + json.dumps(settings, separators=(",", ":"))]
    lines.append("# pool-json: " + json.dumps(pool, separators=(",", ":")))
    lines.append("# info-json-begin")
    for text in json.dumps(info or INFO_ORDERED, indent=2).splitlines():
        lines.append("# " + text)
    lines.append("# info-json-end")
    lines.append(",".join(plot.SNAPSHOT_COLUMNS))
    for tick in range(ticks):
        values = [0, tick, entities, step, snapshot, copied, 0, slot - copied, slot, 4, 4, 3, 3, 1.0, 0.1,
                  rollback - 0.1 if rollback else 0.0, rollback]
        lines.append(",".join(str(value) for value in values))
    name = f"{workload}_n{entities}_{mode}_c{percent}_w{window}_t{threads}.csv"
    path = Path(directory) / name
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return path


class SnapshotTablesTest(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.path = Path(self.directory.name)
        self.snapshots = self.path / "snapshot"
        self.snapshots.mkdir()
        write_csv(self.path, "W2", "strata", 1000, 1, np.full(10, 1.0), info=INFO_ORDERED, merge="ordered")

    def tearDown(self):
        self.directory.cleanup()

    def test_header_columns_and_pool_are_parsed(self):
        path = write_snapshot_csv(self.snapshots, "W2", 1000, "dirty", 25, 0)
        parsed = plot.parse_snapshot_csv(path)
        self.assertEqual(parsed.settings["mode"], "dirty")
        self.assertEqual(parsed.settings["changed_percent"], 25)
        self.assertEqual(parsed.pool["live_blocks"], 1)
        self.assertEqual(list(parsed.frame.columns), plot.SNAPSHOT_COLUMNS)
        self.assertEqual(len(parsed.frame), 4)

    def test_rows_are_hand_computed_medians_and_frame_time_is_step_plus_snapshot_plus_rollback(self):
        write_snapshot_csv(self.snapshots, "W2", 1000, "dirty", 25, 3, step=1.0, snapshot=0.5, rollback=6.0,
                           copied=700, slot=2000)
        table = plot.build_dataset(self.path, "quick").tables["snapshot_aggregate"]
        self.assertEqual(list(table.columns), plot.SNAPSHOT_AGGREGATE_COLUMNS)
        row = table.iloc[0]
        self.assertAlmostEqual(row["snapshot_median_ms"], 0.5)
        self.assertAlmostEqual(row["step_median_ms"], 1.0)
        self.assertAlmostEqual(row["rollback_median_ms"], 6.0)
        self.assertAlmostEqual(row["frame_median_ms"], 7.5)
        self.assertEqual(row["copied_bytes_median"], 700)
        self.assertEqual(row["slot_bytes_median"], 2000)
        self.assertEqual(row["window"], 3)

    def populate_windows(self, rollback_per_tick, mode="dirty"):
        for window in range(1, 13):
            write_snapshot_csv(self.snapshots, "W2", 1000, mode, 100, window, step=1.0, snapshot=0.5,
                               rollback=rollback_per_tick * window)

    def test_the_maximum_window_is_the_largest_one_that_fits_the_frame_budget(self):
        self.populate_windows(2.0)
        windows = plot.build_dataset(self.path, "quick").tables["rollback_window"]
        self.assertEqual(list(windows.columns), plot.ROLLBACK_WINDOW_COLUMNS)
        self.assertEqual(len(windows), 1)
        self.assertEqual(windows.iloc[0]["max_window"], 7)
        self.assertEqual(windows.iloc[0]["windows_measured"], 12)
        self.assertEqual(windows.iloc[0]["largest_window_measured"], 12)

    def test_the_budget_is_16_667_ms_inclusive(self):
        write_snapshot_csv(self.snapshots, "W2", 1000, "dirty", 100, 1, step=10.0, snapshot=1.0, rollback=5.1)
        write_snapshot_csv(self.snapshots, "W2", 1000, "dirty", 100, 2, step=10.0, snapshot=1.0, rollback=5.7)
        windows = plot.build_dataset(self.path, "quick").tables["rollback_window"]
        self.assertAlmostEqual(plot.FRAME_BUDGET_MS, 16.6667, places=3)
        self.assertEqual(windows.iloc[0]["max_window"], 1)

    def test_no_window_that_fits_gives_zero_and_all_fitting_gives_twelve(self):
        self.populate_windows(40.0)
        self.assertEqual(plot.build_dataset(self.path, "quick").tables["rollback_window"].iloc[0]["max_window"], 0)
        shutil.rmtree(self.snapshots)
        self.snapshots.mkdir()
        self.populate_windows(0.1)
        self.assertEqual(plot.build_dataset(self.path, "quick").tables["rollback_window"].iloc[0]["max_window"], 12)

    def test_files_without_a_window_do_not_enter_the_window_table(self):
        write_snapshot_csv(self.snapshots, "W2", 1000, "dirty", 25, 0)
        tables = plot.build_dataset(self.path, "quick").tables
        self.assertIn("snapshot_aggregate", tables)
        self.assertNotIn("rollback_window", tables)

    def test_a_different_info_block_is_refused(self):
        other = {**INFO_ORDERED, "git": {"commit": "ffffffff", "dirty": False}}
        write_snapshot_csv(self.snapshots, "W2", 1000, "dirty", 25, 0, info=other)
        with self.assertRaises(ValueError):
            plot.build_dataset(self.path, "quick")

    def test_duplicate_configurations_are_refused(self):
        original = write_snapshot_csv(self.snapshots, "W2", 1000, "dirty", 25, 0)
        shutil.copy(original, self.snapshots / "copy.csv")
        with self.assertRaises(ValueError):
            plot.build_dataset(self.path, "quick")

    def test_protocols_must_agree_within_a_sweep(self):
        write_snapshot_csv(self.snapshots, "W2", 1000, "dirty", 25, 0, warmup=20)
        write_snapshot_csv(self.snapshots, "W2", 1000, "dirty", 100, 0, warmup=30)
        with self.assertRaises(ValueError):
            plot.build_dataset(self.path, "quick")

    def test_snapshot_protocols_may_differ_between_entity_counts(self):
        write_snapshot_csv(self.snapshots, "W2", 1000, "dirty", 25, 0, warmup=20)
        write_snapshot_csv(self.snapshots, "W2", 2000, "dirty", 25, 0, warmup=30)
        table = plot.build_dataset(self.path, "quick").tables["snapshot_aggregate"]
        self.assertEqual(sorted(zip(table["entities"], table["warmup"])), [(1000, 20), (2000, 30)])

    def test_the_two_sweeps_may_use_different_protocols(self):
        write_snapshot_csv(self.snapshots, "W2", 1000, "dirty", 25, 0, warmup=20)
        write_snapshot_csv(self.snapshots, "W2", 1000, "dirty", 100, 4, warmup=30, rollback=1.0)
        self.assertEqual(len(plot.build_dataset(self.path, "quick").snapshots), 2)

    def test_wrong_columns_are_refused(self):
        path = write_snapshot_csv(self.snapshots, "W2", 1000, "dirty", 25, 0)
        path.write_text(path.read_text().replace("step_ms", "stepping_ms"), encoding="utf-8")
        with self.assertRaises(ValueError):
            plot.build_dataset(self.path, "quick")

    def test_end_to_end_draws_figures_7_and_8_with_traceable_sources(self):
        for entities in (1000, 10000):
            for mode, percent, copied in (("full", 100, 2000), ("dirty", 100, 1400), ("dirty", 25, 500)):
                write_snapshot_csv(self.snapshots, "W2", entities, mode, percent, 0, copied=copied)
            for window in range(1, 13):
                write_snapshot_csv(self.snapshots, "W2", entities, "dirty", 100, window, rollback=1.0 * window)
        for percent in (5, 50, 75):
            for mode in ("full", "dirty"):
                write_snapshot_csv(self.snapshots, "W2", 10000, mode, percent, 0)
        out = self.path / "out"
        records = plot.run(self.path, out, "quick")
        ids = [record.figure_id for record in records]
        self.assertIn("fig7", ids)
        self.assertIn("fig8", ids)
        manifest = json.loads((out / "figures" / "manifest.json").read_text())
        known = {entry["path"]: entry["sha256"] for entry in manifest["inputs"]}
        for identifier, table in (("fig7", "snapshot_aggregate.csv"), ("fig8", "rollback_window.csv")):
            entry = next(item for item in manifest["figures"] if item["id"] == identifier)
            self.assertTrue(entry["aggregate"].endswith(table))
            self.assertTrue(entry["sources"])
            for source in entry["sources"]:
                self.assertEqual(known[source["path"]], source["sha256"])
            self.assertTrue((out / "figures" / Path(entry["file"]).name).is_file())
        eight = next(item for item in manifest["figures"] if item["id"] == "fig8")
        self.assertEqual(len(eight["sources"]), 24)

    def test_the_percent_panel_uses_the_entity_count_with_the_most_changed_percents(self):
        write_snapshot_csv(self.snapshots, "W2", 1000, "dirty", 100, 0)
        for percent in (5, 25, 100):
            write_snapshot_csv(self.snapshots, "W2", 10000, "dirty", percent, 0)
        rows = plot.build_dataset(self.path, "quick").tables["snapshot_aggregate"]
        self.assertEqual(plot.percent_sweep_entities(rows, "W2"), 10000)
        self.assertIsNone(plot.percent_sweep_entities(rows[rows["entities"] == 1000], "W2"))


def write_rollback_csv(directory, latency, loss, seed, rollbacks, mean, maximum, stalls=0, status="converged",
                       info=None, window=32, ticks=600, jitter=30, columns=None):
    settings = {
        "scene": "arena",
        "seed": seed,
        "ticks": ticks,
        "threads": 1,
        "latency_ms": latency,
        "jitter_ms": jitter,
        "loss": loss,
        "reorder": 1.0,
        "input_delay": 2,
        "rollback_window": window,
        "hash_interval": 10,
        "max_inputs_per_packet": 64,
        "snapshot_mode": "dirty",
    }
    result = {
        "status": status,
        "frames": ticks + 5,
        "rollbacks": rollbacks,
        "resimulated_ticks": int(rollbacks * mean),
        "mean_resimulated": mean,
        "max_resimulated": maximum,
        "stalls": stalls,
        "hash_checks": 60,
    }
    lines = ["# strata-rollback-csv format=1", "# rollback-json: " + json.dumps(settings, separators=(",", ":"))]
    lines.append("# result-json: " + json.dumps(result, separators=(",", ":")))
    lines.append("# info-json-begin")
    for text in json.dumps(info or INFO, indent=2).splitlines():
        lines.append("# " + text)
    lines.append("# info-json-end")
    lines.append(",".join(columns or plot.ROLLBACK_FRAME_COLUMNS))
    lines.append("0,0,1,0,0,0,0,0")
    path = Path(directory) / f"rollback_l{latency}_j{jitter}_p{loss}_s{seed}.csv"
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return path


class RollbackSweepTest(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.path = Path(self.directory.name)
        self.rollbacks = self.path / "rollback"
        self.rollbacks.mkdir()
        write_csv(self.path, "W2", "strata", 1000, 1, np.full(10, 1.0))

    def tearDown(self):
        self.directory.cleanup()

    def populate(self):
        for latency in (0, 60, 120):
            for loss in (0.0, 0.1):
                for seed, extra in ((1, 0), (2, 2), (3, 4)):
                    write_rollback_csv(self.rollbacks, latency, loss, seed, 10 * (latency // 60) + extra,
                                       latency / 20.0 + extra, 2 + latency // 30 + extra)

    def test_header_and_result_are_parsed(self):
        path = write_rollback_csv(self.rollbacks, 120, 0.05, 7, 720, 5.5, 8)
        parsed = plot.parse_rollback_csv(path)
        self.assertEqual(parsed.settings["latency_ms"], 120)
        self.assertEqual(parsed.settings["loss"], 0.05)
        self.assertEqual(parsed.result["rollbacks"], 720)
        self.assertEqual(plot.rollback_key(parsed.settings), (120, 0.05, 7))

    def test_the_table_takes_medians_and_extremes_over_seeds(self):
        self.populate()
        table = plot.build_dataset(self.path, "quick").tables["rollback_sweep"]
        self.assertEqual(list(table.columns), plot.ROLLBACK_SWEEP_COLUMNS)
        self.assertEqual(len(table), 6)
        row = table[(table["latency_ms"] == 120) & (table["loss"] == 0.1)].iloc[0]
        self.assertEqual(row["seeds"], 3)
        self.assertEqual(row["converged"], 3)
        self.assertEqual(row["rollbacks_median"], 22.0)
        self.assertEqual(row["rollbacks_min"], 20.0)
        self.assertEqual(row["rollbacks_max"], 24.0)
        self.assertAlmostEqual(row["mean_resimulated_median"], 8.0)
        self.assertAlmostEqual(row["mean_resimulated_min"], 6.0)
        self.assertAlmostEqual(row["mean_resimulated_max"], 10.0)
        self.assertEqual(row["max_resimulated_median"], 8.0)
        self.assertEqual(row["max_resimulated_max"], 10.0)
        self.assertEqual(len(row["sources"].split(";")), 3)

    def test_runs_that_did_not_converge_are_counted_not_hidden(self):
        write_rollback_csv(self.rollbacks, 60, 0.0, 1, 10, 3.0, 4)
        write_rollback_csv(self.rollbacks, 60, 0.0, 2, 10, 3.0, 4, status="did_not_converge")
        row = plot.build_dataset(self.path, "quick").tables["rollback_sweep"].iloc[0]
        self.assertEqual(row["seeds"], 2)
        self.assertEqual(row["converged"], 1)

    def test_a_different_info_block_is_refused(self):
        write_rollback_csv(self.rollbacks, 60, 0.0, 1, 10, 3.0, 4, info={"machine": {"model": "other"}})
        with self.assertRaises(ValueError):
            plot.build_dataset(self.path, "quick")

    def test_duplicate_configurations_are_refused(self):
        original = write_rollback_csv(self.rollbacks, 60, 0.0, 1, 10, 3.0, 4)
        (self.rollbacks / "again.csv").write_text(original.read_text(), encoding="utf-8")
        with self.assertRaises(ValueError):
            plot.build_dataset(self.path, "quick")

    def test_protocols_must_agree_across_the_sweep(self):
        write_rollback_csv(self.rollbacks, 60, 0.0, 1, 10, 3.0, 4)
        write_rollback_csv(self.rollbacks, 120, 0.0, 1, 10, 3.0, 4, window=16)
        with self.assertRaises(ValueError):
            plot.build_dataset(self.path, "quick")

    def test_wrong_columns_are_refused(self):
        write_rollback_csv(self.rollbacks, 60, 0.0, 1, 10, 3.0, 4, columns=["frame", "peer"])
        with self.assertRaises(ValueError):
            plot.build_dataset(self.path, "quick")

    def test_without_rollback_results_there_is_no_figure_9(self):
        records = plot.run(self.path, self.path / "out", "quick")
        self.assertNotIn("fig9", [record.figure_id for record in records])
        self.assertFalse((self.path / "out" / "rollback_sweep.csv").exists())

    def test_end_to_end_draws_figure_9_from_traceable_inputs(self):
        self.populate()
        out = self.path / "out"
        records = plot.run(self.path, out, "quick")
        self.assertIn("fig9", [record.figure_id for record in records])
        manifest = json.loads((out / "figures" / "manifest.json").read_text())
        known = {entry["path"]: entry["sha256"] for entry in manifest["inputs"]}
        entry = next(item for item in manifest["figures"] if item["id"] == "fig9")
        self.assertTrue(entry["aggregate"].endswith("rollback_sweep.csv"))
        self.assertEqual(len(entry["sources"]), 18)
        for source in entry["sources"]:
            self.assertEqual(known[source["path"]], source["sha256"])
        self.assertTrue((out / "figures" / "fig9_rollback_sweep.png").is_file())
        self.assertTrue((out / "rollback_sweep.csv").is_file())
        self.assertTrue(any(item["path"].endswith("rollback_sweep.csv") for item in manifest["tables"]))


class TieredProtocolTest(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.path = Path(self.directory.name)
        self.unordered = self.path / "unordered"
        self.unordered.mkdir()

    def tearDown(self):
        self.directory.cleanup()

    def populate(self):
        for arch in ("oop", "strata"):
            for entities, ticks, runs in ((100, 10, 2), (1000, 10, 2), (5000, 4, 1), (10000, 4, 1)):
                write_csv(self.path, "W2", arch, entities, 1, np.arange(1.0, ticks + 1.0) * 0.01, runs=runs,
                          info=INFO_ORDERED, merge="ordered")

    def test_tiered_data_loads_and_each_row_carries_its_own_protocol(self):
        self.populate()
        dataset = plot.build_dataset(self.path, "full")
        rows = dataset.aggregate
        self.assertEqual(sorted(set(zip(rows["entities"], rows["ticks"], rows["runs"]))),
                         [(100, 5, 2), (1000, 5, 2), (5000, 4, 1), (10000, 4, 1)])
        self.assertEqual(plot.mode_note(dataset),
                         "up to 1000 entities: 2 warm-up ticks, 5 measured ticks, 2 runs; "
                         "above 1000 entities: 2 warm-up ticks, 4 measured ticks, 1 run")
        self.assertEqual(len(plot.tier_boundaries(dataset.protocols)), 1)

    def test_a_single_protocol_keeps_the_plain_description_and_draws_no_boundary(self):
        write_csv(self.path, "W2", "oop", 100, 1, np.full(10, 1.0))
        write_csv(self.path, "W2", "oop", 1000, 1, np.full(10, 1.0))
        dataset = plot.build_dataset(self.path, "full")
        self.assertEqual(plot.mode_note(dataset), "2 warm-up ticks, 10 measured ticks, 1 run")
        self.assertEqual(plot.tier_boundaries(dataset.protocols), [])
        self.assertEqual(plot.protocol_manifest(dataset.protocols)["ticks"], 10)

    def test_end_to_end_marks_the_boundary_and_the_manifest_lists_the_tiers(self):
        self.populate()
        out = self.path / "out"
        plot.run(self.path, out, "full")
        manifest = json.loads((out / "figures" / "manifest.json").read_text())
        self.assertTrue(manifest["protocol"]["tiered"])
        self.assertEqual([tier["entities"] for tier in manifest["protocol"]["tiers"]], [[100, 1000], [5000, 10000]])
        self.assertIn("above 1000 entities", manifest["protocol"]["description"])

    def test_unordered_results_follow_the_tier_of_their_entity_count(self):
        self.populate()
        write_csv(self.unordered, "W2", "strata", 1000, 8, np.full(10, 1.0), info=INFO_UNORDERED, merge="unordered",
                  runs=2)
        write_csv(self.path, "W2", "strata", 1000, 8, np.full(10, 1.0), info=INFO_ORDERED, merge="ordered", runs=2)
        write_csv(self.unordered, "W2", "strata", 5000, 8, np.full(4, 1.0), info=INFO_UNORDERED, merge="unordered")
        write_csv(self.path, "W2", "strata", 5000, 8, np.full(4, 1.0), info=INFO_ORDERED, merge="ordered")
        self.assertEqual(len(plot.build_dataset(self.path, "full").unordered), 2)
        write_csv(self.unordered, "W2", "strata", 5000, 8, np.full(10, 1.0), info=INFO_UNORDERED, merge="unordered",
                  runs=2)
        with self.assertRaises(ValueError):
            plot.build_dataset(self.path, "full")

    def test_two_protocols_at_one_entity_count_are_refused(self):
        write_csv(self.path, "W2", "oop", 100, 1, np.full(10, 1.0))
        write_csv(self.path, "W2", "strata", 100, 1, np.full(6, 1.0))
        with self.assertRaises(ValueError) as caught:
            plot.build_dataset(self.path, "full")
        self.assertIn("100 entities", str(caught.exception))

    def test_two_protocols_at_one_entity_count_across_thread_counts_are_refused(self):
        write_csv(self.path, "W2", "strata", 100, 1, np.full(10, 1.0))
        write_csv(self.path, "W2", "strata", 100, 8, np.full(10, 1.0), warmup=9)
        with self.assertRaises(ValueError):
            plot.build_dataset(self.path, "full")


class WindowRuleTest(unittest.TestCase):
    def frame(self, medians, shares):
        return pd.DataFrame({"window": list(range(1, len(medians) + 1)), "frame_median_ms": medians,
                             "frame_over_budget_share": shares})

    def test_the_window_is_the_largest_one_below_which_every_window_fits(self):
        group = self.frame([10.0, 20.0, 12.0], [0.0, 1.0, 0.0])
        self.assertEqual(plot.largest_contiguous_window(group, plot.median_frame_fits), 1)

    def test_the_frame_share_rule_needs_fewer_than_one_frame_in_a_thousand_over_budget(self):
        group = self.frame([10.0, 11.0, 12.0, 13.0], [0.0, 0.0006, 0.0083, 0.0])
        self.assertEqual(plot.largest_contiguous_window(group, plot.nearly_every_frame_fits), 2)
        self.assertEqual(plot.largest_contiguous_window(group, plot.median_frame_fits), 4)

    def test_the_share_over_budget_is_counted_per_frame(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory)
            (path / "snapshot").mkdir()
            write_csv(path, "W2", "strata", 1000, 1, np.full(10, 1.0), info=INFO_ORDERED, merge="ordered")
            write_snapshot_csv(path / "snapshot", "W2", 1000, "dirty", 100, 1, step=10.0, snapshot=1.0, rollback=6.0)
            table = plot.build_dataset(path, "quick").tables
            self.assertEqual(table["snapshot_aggregate"].iloc[0]["frame_over_budget_share"], 1.0)
            self.assertEqual(table["rollback_window"].iloc[0]["max_window_in_999_of_frames"], 0)


class SelectionTest(unittest.TestCase):
    def test_figures_2_4_and_5_use_the_hypothesis_count_when_every_architecture_has_it(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory)
            for arch in ("oop", "strata"):
                for entities in (plot.H1_ENTITY_COUNT, 1000000):
                    write_csv(path, "W2", arch, entities, 1, np.full(4, 1.0), runs=2)
            write_csv(path, "W4", "oop", 1000000, 1, np.full(4, 1.0), runs=2)
            write_csv(path, "W4", "strata", 1000000, 1, np.full(4, 1.0), runs=2)
            write_csv(path, "W4", "strata", plot.H1_ENTITY_COUNT, 1, np.full(4, 1.0), runs=2)
            dataset = plot.build_dataset(path, "full")
            selection = plot.workload_selection(dataset)
            self.assertEqual(set(selection["W2"]["entities"]), {plot.H1_ENTITY_COUNT})
            self.assertEqual(set(selection["W4"]["entities"]), {1000000})
            self.assertIn("each panel", plot.selection_heading(selection))


def aggregate_frame(rows):
    columns = ["workload", "arch", "entities", "threads", "runs", "median_ms"]
    return pd.DataFrame(rows, columns=columns)


class TablesTest(unittest.TestCase):
    def test_a_missing_baseline_row_is_reported_not_skipped(self):
        frame = aggregate_frame([("W2", "strata", 1000, 1, 10, 1.0), ("W2", "oop", 1000, 1, 10, 2.0)])
        missing = []
        self.assertEqual(tables.throughput_table(frame, missing), [])
        self.assertEqual(len(missing), 1)
        self.assertIn("entt", missing[0])

    def test_main_fails_on_missing_rows_unless_allowed(self):
        with tempfile.TemporaryDirectory() as directory:
            results = Path(directory)
            calls = []

            def sections(path, missing):
                missing.append("a row")
                calls.append(path)
                return [("title", ["| a |"])]

            original = tables.build_sections
            tables.build_sections = sections
            try:
                with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                    self.assertEqual(tables.main(["--results", str(results)]), 1)
                    self.assertEqual(tables.main(["--results", str(results), "--allow-missing"]), 0)
            finally:
                tables.build_sections = original
            self.assertEqual(len(calls), 2)

    def test_the_overhead_summary_counts_control_intervals_that_exclude_zero(self):
        rows = [("W1", 1000, 1, 0.01, -0.02, 0.05), ("W2", 1000, 1, 0.02, 0.01, 0.03),
                ("W4", 1000, 1, -0.01, -0.02, 0.01), ("W2", 1000000, 1, 0.5, 0.4, 0.6)]
        frame = pd.DataFrame(rows, columns=["workload", "entities", "threads", "overhead", "overhead_low",
                                            "overhead_high"])
        lines = tables.overhead_bounds(frame)
        self.assertIn("| control rows whose run-level interval excludes zero | 1 of 2 |", lines)
        self.assertIn("| control rows (W2, W4), spread of the overhead | -1.0% to +2.0% |", lines)
        self.assertIn("| ordering rows (W1, W3), spread of the overhead | +1.0% to +1.0% |", lines)


if __name__ == "__main__":
    unittest.main(warnings="ignore")
