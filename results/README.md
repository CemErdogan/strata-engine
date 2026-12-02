# results

`scripts/run_eval.sh` and `scripts/plot.py` generate everything in this folder. [docs/EVALUATION.md](../docs/EVALUATION.md) explains the numbers.

- `aggregate.csv` has one row per configuration: median, p95, p99, maximum and the interval of the median.
- `determinism_overhead.csv`, `snapshot_aggregate.csv`, `rollback_window.csv` and `rollback_sweep.csv` are the tables behind figures 6, 7, 8 and 9. `snapshot_aggregate.csv` has the share of frames over the 60 Hz budget, and `rollback_window.csv` has the largest window by the median frame and by 99.9 percent of the frames. An interval cell is empty where a configuration has one run.
- `figures/` holds the figures. `figures/manifest.json` records the input files of each figure with their SHA-256.
- `raw/` holds the per-tick samples of every run. It is not in the repository, because git ignores it.
