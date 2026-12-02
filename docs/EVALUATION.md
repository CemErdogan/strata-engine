# Evaluation

This page reports what I measured and what the numbers say about my three hypotheses. I measured everything on one machine, an Apple M4 Max with 10 performance and 4 efficiency cores. `scripts/run_eval.sh --full` runs all of it again, and `scripts/plot.py` draws the figures in `results/figures/`.

## What I set out to test

I fixed the statement, the questions and the hypotheses before I measured anything.

The statement is that a game simulation built on a chunked archetype ECS and a work-stealing job system can be made bit-deterministic for any worker-thread count at a small, measurable cost, and that determinism makes whole-world snapshot, replay and rollback cheap enough to run inside a 60 Hz frame budget at entity counts far beyond what a conventional object-oriented architecture can simulate.

| ID | Question | Primary metric |
|----|----------|----------------|
| RQ1 | How much simulation throughput does a data-oriented archetype ECS gain over an object-oriented architecture and over an established sparse-set ECS, and how does it scale with worker threads? | ns per entity per tick, speedup, parallel efficiency |
| RQ2 | Can a multi-threaded simulation be bit-identical across thread counts, and what does enforcing that ordering cost compared to an unordered parallel variant? | state-hash equality, overhead percentage |
| RQ3 | What is the cost of world snapshot and rollback as entity count grows, and how much do dirty-chunk snapshots save over full snapshots? | snapshot ms, snapshot bytes, resimulated ticks per frame |

- H1: at 100k or more entities the archetype ECS is at least 5x faster single-threaded than the object-oriented baseline on iteration-dominated workloads, and reaches at least 60 percent parallel efficiency on the performance cores.
- H2: the simulation produces identical 64-bit state hashes for every tick across all tested thread counts and seeds, and deterministic ordering costs less than 15 percent of tick time versus the unordered variant.
- H3: dirty-chunk snapshots reduce snapshot cost by at least 50 percent on workloads where less than half of the chunks change per tick, and this makes an 8-tick rollback window at 60 Hz possible for 50k entities.

## What is compared

| Label | `--arch` | What it is |
|-------|----------|------------|
| OOP | `oop` | A `std::vector` of `std::unique_ptr` to heap-allocated polymorphic objects. Each object has a virtual `update` and holds its components as members. |
| EnTT | `entt` | The EnTT registry (v4.0.0), with one view per phase. Structural changes are collected during iteration and applied after the last phase. Single-threaded. |
| Strata | `strata` | This engine. `--threads N` counts the calling thread, so `--threads 1` runs everything inline. |

All three are compiled with the same flags. They call the same inline kernels and the same random streams, so the comparison is about storage layout, iteration and how structural changes are handled. I wrote the object-oriented and EnTT versions the way a competent user of that style would write them.

| ID | What a tick does | What it stresses |
|----|------------------|------------------|
| W1 | Flocking. Rebuild the spatial grid, steer every boid from its neighbours within a radius, integrate. | Neighbour lookup plus iteration |
| W2 | Particles. Accelerate with drag, integrate with a wall bounce, spin, heat from speed. One archetype. | Pure iteration and memory layout |
| W3 | Rigid-body pile. Find contacts in parallel over the grid cells, solve with 8 sequential-impulse iterations and warm starting, integrate. Circles and boxes fall into a container and settle into a pile. | Broad phase, narrow phase, solver |
| W4 | Structural churn. Spawn and destroy entities, add and remove a component and a tag. About five percent of the entities change archetype every tick. | Archetype migration, the expected weak spot of archetype storage |

A fifth workload, a mixed scene, was planned and is not implemented. The entity count is the count at the start of a run. In W1 the world grows with the entity count, 100 area units per entity, so the density stays the same.

### The three architectures do the same work

Tests run the same seed on all three architectures on one thread and compare the position of every entity by its `LogicalId`, an id given at spawn.

| Workload | Compared over | Result |
|----------|---------------|--------|
| W2 | 600 ticks, 2000 entities | bit-identical |
| W3 | 300 ticks, 2000 bodies | bit-identical, at every Strata thread count too |
| W4 | 120 ticks, 3000 entities | same entity count at every tick, positions bit-identical |
| W1 | 120 ticks, 3000 entities | relative difference of 1.0e-6 between EnTT and the other two, with a tolerance of 1e-3 |

W1 differs because EnTT iterates its pools in reverse insertion order. The neighbours are then summed in another order, and the floats round differently.

## How it was measured

- The full run took about 21 hours and wrote 1049 result files, all from one binary. The machine was on mains power, the display was kept awake and Strata Studio was not running. I can't exclude other light use of the machine during that time.
- The bench sweeps use seed 1.
- `scripts/tables.py` generates the result tables below from the CSV files in `results/`. A test fails when a table row on this page differs from those files. A number in the text that is not in a table comes from the raw per-tick files, which are not in the repository.
- A median is the median of all measured ticks of a configuration. Thread counts include the calling thread.

I planned 300 warm-up ticks, 3000 measured ticks and 10 runs for every configuration. That sweep would have taken 60 to 70 hours, mostly because the W3 pile gets slower as it settles. So the large sizes got a smaller protocol:

| Sweep | Boundary (entities) | Up to and including the boundary | Above the boundary |
|-------|--------------------:|----------------------------------|--------------------|
| `strata bench` (ordered, unordered and pair-order builds alike) | 100000 | 300 warm-up, 3000 ticks, 10 runs | 300 warm-up, 1000 ticks, 3 runs |
| Rollback-window snapshot sweeps (window 1 to 12) | 50000 | 300 warm-up, 600 ticks, 3 runs | 300 warm-up, 100 ticks, 1 run |

The rollback-window sweeps have the lower boundary because W3 at 100000 bodies already costs 29.1 ms per tick on 10 threads, above the 16.667 ms budget before any rollback. The other snapshot sweeps use 300 warm-up ticks, 1000 ticks and 3 runs. The rollback-test sweep is 220 runs of 3600 ticks. H1 is tested at 100000 entities and H3 at 50000, so both fall under the full protocol.

The interval of a median is taken over runs. With 5 or more runs, whole runs are resampled 1000 times, and the interval is percentiles 2.5 and 97.5 of the resampled median. With 2 to 4 runs it is the smallest and largest run median, which is only a range. With 1 run there is no interval.

## Results

### Single-thread throughput (RQ1)

The table gives the median tick time per architecture and the ratio of each baseline to Strata. Above 1 means Strata is faster.

| Workload | Entities | Runs | Strata (ms) | OOP (ms) | EnTT (ms) | OOP over Strata | EnTT over Strata |
|----------|---------:|-----:|------------:|---------:|----------:|----------------:|-----------------:|
| W1 | 1000 | 10 | 0.2878 | 0.2982 | 0.2957 | 1.04 | 1.03 |
| W1 | 10000 | 10 | 2.462 | 2.581 | 2.552 | 1.05 | 1.04 |
| W1 | 50000 | 10 | 11.76 | 11.96 | 12.09 | 1.02 | 1.03 |
| W1 | 100000 | 10 | 23.6 | 24.14 | 24.32 | 1.02 | 1.03 |
| W1 | 250000 | 3 | 61.11 | 61.78 | 62.14 | 1.01 | 1.02 |
| W1 | 500000 | 3 | 126 | 124.1 | 127 | 0.98 | 1.01 |
| W1 | 1000000 | 3 | 275.3 | 276.4 | 279.6 | 1.00 | 1.02 |
| W2 | 1000 | 10 | 0.003291 | 0.005416 | 0.008708 | 1.65 | 2.65 |
| W2 | 10000 | 10 | 0.033 | 0.05412 | 0.08954 | 1.64 | 2.71 |
| W2 | 50000 | 10 | 0.1623 | 0.2709 | 0.4463 | 1.67 | 2.75 |
| W2 | 100000 | 10 | 0.3258 | 0.5435 | 0.897 | 1.67 | 2.75 |
| W2 | 250000 | 3 | 0.8337 | 1.367 | 2.249 | 1.64 | 2.70 |
| W2 | 500000 | 3 | 1.9 | 2.75 | 4.48 | 1.45 | 2.36 |
| W2 | 1000000 | 3 | 4.604 | 5.518 | 9.314 | 1.20 | 2.02 |
| W3 | 1000 | 10 | 0.1502 | 0.15 | 0.155 | 1.00 | 1.03 |
| W3 | 10000 | 10 | 2.46 | 2.502 | 2.513 | 1.02 | 1.02 |
| W3 | 50000 | 10 | 17.28 | 17.2 | 17.46 | 1.00 | 1.01 |
| W3 | 100000 | 10 | 38.68 | 38.4 | 38.88 | 0.99 | 1.01 |
| W3 | 250000 | 3 | 111 | 109 | 111.5 | 0.98 | 1.00 |
| W3 | 500000 | 3 | 227.7 | 226.7 | 231.1 | 1.00 | 1.01 |
| W3 | 1000000 | 3 | 467.3 | 466.5 | 474.1 | 1.00 | 1.01 |
| W4 | 1000 | 10 | 0.01017 | 0.01162 | 0.01367 | 1.14 | 1.34 |
| W4 | 10000 | 10 | 0.1005 | 0.1378 | 0.153 | 1.37 | 1.52 |
| W4 | 50000 | 10 | 0.4875 | 0.7184 | 0.8368 | 1.47 | 1.72 |
| W4 | 100000 | 10 | 0.9837 | 1.486 | 1.755 | 1.51 | 1.78 |
| W4 | 250000 | 3 | 2.619 | 3.937 | 4.804 | 1.50 | 1.83 |
| W4 | 500000 | 3 | 6.713 | 11.48 | 11.13 | 1.71 | 1.66 |
| W4 | 1000000 | 3 | 16.65 | 34.98 | 25.38 | 2.10 | 1.52 |

At 100000 entities the intervals of these ratios are narrow:

| Workload | OOP over Strata | EnTT over Strata |
|----------|----------------:|-----------------:|
| W1 | 1.012 to 1.027 | 1.028 to 1.032 |
| W2 | 1.666 to 1.670 | 2.747 to 2.758 |
| W3 | 0.984 to 1.002 | 0.999 to 1.012 |
| W4 | 1.509 to 1.513 | 1.779 to 1.788 |

These intervals only say that the measurement repeats inside one process. The same W2 ratio measured later with a newer build was 1.717, outside the interval of 1.666 to 1.670. I treat about 3 percent as the resolution of these ratios at 100000 entities.

The first half of H1 asks for at least 5 times the object-oriented baseline at 100000 entities or more. The data does not support it. The best case at 100000 entities is W2 with 1.67 times over the object-oriented baseline and 2.75 times over EnTT, then W4 with 1.51 and 1.78. No workload reaches 5 times at any size. At 100000 entities W1 and W3 are within 3.0 percent of both baselines, because all three architectures run the same kernels there.

The object-oriented baseline allocates its objects one after another, so the heap order equals the iteration order. That is the best case for it. A follow-up measurement below scatters the objects over the heap.

### Thread scaling (RQ1)

Speedup is Strata on one thread over Strata on N threads, and efficiency is the speedup divided by the thread count. The machine has 10 performance cores, so 14 threads use the efficiency cores too.

| Workload | Entities | 1 thread (ms) | Speedup at 10 | Efficiency at 10 | Speedup at 14 | Efficiency at 14 |
|----------|---------:|--------------:|--------------:|-----------------:|--------------:|-----------------:|
| W1 | 100000 | 23.6 | 8.32 | 83.2% | 8.65 | 61.8% |
| W2 | 100000 | 0.3258 | 4.67 | 46.7% | 4.22 | 30.1% |
| W3 | 100000 | 38.68 | 1.33 | 13.3% | 1.30 | 9.3% |
| W4 | 100000 | 0.9837 | 1.61 | 16.1% | 1.52 | 10.8% |
| W1 | 1000000 | 275.3 | 8.33 | 83.3% | 7.39 | 52.8% |
| W2 | 1000000 | 4.604 | 8.38 | 83.8% | 8.58 | 61.3% |
| W3 | 1000000 | 467.3 | 1.32 | 13.2% | 1.31 | 9.4% |
| W4 | 1000000 | 16.65 | 1.65 | 16.5% | 1.57 | 11.2% |

The second half of H1 asks for at least 60 percent efficiency on the performance cores.

- W1 reaches it, with 83.2 percent at 100000 entities and 83.3 percent at 1000000.
- W2 does not reach it at 100000 entities (46.7 percent). It gets to 83.8 percent at 1000000.
- W3 does not reach it (13.3 percent), because the solver is sequential.
- W4 does not reach it (16.1 percent), because structural changes are applied on one thread.

At 14 threads W1 drops to 61.8 percent at 100000 entities, because the four extra threads run on efficiency cores.

### Tail latency

This is Strata at 100000 entities, over 10 runs of 3000 ticks. The last column is the slowest tick over the median.

| Workload | Threads | Median (ms) | p95 (ms) | p99 (ms) | Maximum (ms) | Maximum over median |
|----------|--------:|------------:|---------:|---------:|-------------:|--------------------:|
| W1 | 1 | 23.6 | 23.94 | 24.58 | 30.54 | 1.29 |
| W1 | 10 | 2.837 | 3.21 | 3.665 | 11.23 | 3.96 |
| W1 | 14 | 2.73 | 4.107 | 5.172 | 18.76 | 6.87 |
| W2 | 1 | 0.3258 | 0.3499 | 0.4674 | 0.5733 | 1.76 |
| W2 | 10 | 0.06979 | 0.07529 | 0.0875 | 0.1585 | 2.27 |
| W2 | 14 | 0.07721 | 0.1587 | 0.7554 | 2.137 | 27.67 |
| W3 | 1 | 38.68 | 39.55 | 44.27 | 46.54 | 1.20 |
| W3 | 10 | 29.13 | 29.74 | 33.62 | 35.88 | 1.23 |
| W3 | 14 | 29.67 | 31.33 | 34.24 | 42.01 | 1.42 |
| W4 | 1 | 0.9837 | 1.015 | 1.037 | 1.2 | 1.22 |
| W4 | 10 | 0.6107 | 0.6492 | 0.665 | 1.104 | 1.81 |
| W4 | 14 | 0.6477 | 1.147 | 1.513 | 3.316 | 5.12 |

On one thread the slowest tick is at most 1.76 times the median. On 10 threads the p99 stays within 30 percent of the median for every workload, but single ticks are much slower: W1 has a median of 2.837 ms and a slowest tick of 11.23 ms. The speedups above are ratios of medians and say nothing about these tails.

### The cost of deterministic ordering (RQ2)

The first half of H2, identical hashes, is not part of this sweep. `strata verify-determinism` and the golden-hash tests check it ([DETERMINISM.md](DETERMINISM.md)). I ran the command for 3600 ticks with 10 seeds at 1, 2, 4, 8 and 14 threads on the scenes `rubble`, `arena`, `swarm-garden`, `rubble-towers`, `echo-arena` and `last-block`. Every hash was identical, so the data supports this half.

For the cost I built the engine twice: the normal build, and a build that merges parallel results in the order the threads finish. The overhead is the ordered median over the unordered median, minus one. A negative value means the ordered build was faster. The last two columns are for the entity-pair contact order, which was my first contact order.

| Workload | Entities | Threads | Ordered (ms) | Unordered (ms) | Overhead of ordered | Pair-order (ms) | Overhead of pair order |
|----------|---------:|--------:|-------------:|---------------:|--------------------:|----------------:|-----------------------:|
| W1 | 10000 | 1 | 2.462 | 2.547 | -3.3% |  |  |
| W1 | 10000 | 10 | 0.363 | 0.3648 | -0.5% |  |  |
| W1 | 10000 | 14 | 0.3703 | 0.378 | -2.0% |  |  |
| W1 | 100000 | 1 | 23.6 | 24.1 | -2.1% |  |  |
| W1 | 100000 | 10 | 2.837 | 2.801 | +1.3% |  |  |
| W1 | 100000 | 14 | 2.73 | 2.678 | +1.9% |  |  |
| W1 | 1000000 | 1 | 275.3 | 277.8 | -0.9% |  |  |
| W1 | 1000000 | 10 | 33.06 | 31.18 | +6.0% |  |  |
| W1 | 1000000 | 14 | 37.23 | 36.74 | +1.3% |  |  |
| W2 | 10000 | 1 | 0.033 | 0.03221 | +2.5% |  |  |
| W2 | 10000 | 10 | 0.01854 | 0.01858 | -0.2% |  |  |
| W2 | 10000 | 14 | 0.02271 | 0.02538 | -10.5% |  |  |
| W2 | 100000 | 1 | 0.3258 | 0.3195 | +2.0% |  |  |
| W2 | 100000 | 10 | 0.06979 | 0.07317 | -4.6% |  |  |
| W2 | 100000 | 14 | 0.07721 | 0.07696 | +0.3% |  |  |
| W2 | 1000000 | 1 | 4.604 | 4.554 | +1.1% |  |  |
| W2 | 1000000 | 10 | 0.5495 | 0.5585 | -1.6% |  |  |
| W2 | 1000000 | 14 | 0.5365 | 0.5644 | -4.9% |  |  |
| W3 | 10000 | 1 | 2.46 | 2.52 | -2.4% | 3.085 | +22.4% |
| W3 | 10000 | 10 | 2.04 | 2.102 | -3.0% | 2.621 | +24.7% |
| W3 | 10000 | 14 | 2.214 | 2.301 | -3.8% | 2.809 | +22.1% |
| W3 | 100000 | 1 | 38.68 | 38.07 | +1.6% | 58.33 | +53.2% |
| W3 | 100000 | 10 | 29.13 | 29.7 | -1.9% | 49 | +65.0% |
| W3 | 100000 | 14 | 29.67 | 30.11 | -1.5% | 49.65 | +64.9% |
| W3 | 1000000 | 1 | 467.3 | 465.1 | +0.5% | 729.3 | +56.8% |
| W3 | 1000000 | 10 | 354 | 483.4 | -26.8% | 610.3 | +26.3% |
| W3 | 1000000 | 14 | 355.7 | 526.4 | -32.4% | 611.2 | +16.1% |
| W4 | 10000 | 1 | 0.1005 | 0.1011 | -0.6% |  |  |
| W4 | 10000 | 10 | 0.07558 | 0.07521 | +0.5% |  |  |
| W4 | 10000 | 14 | 0.08417 | 0.08633 | -2.5% |  |  |
| W4 | 100000 | 1 | 0.9837 | 0.9871 | -0.3% |  |  |
| W4 | 100000 | 10 | 0.6107 | 0.612 | -0.2% |  |  |
| W4 | 100000 | 14 | 0.6477 | 0.6467 | +0.1% |  |  |
| W4 | 1000000 | 1 | 16.65 | 16.54 | +0.6% |  |  |
| W4 | 1000000 | 10 | 10.06 | 10.06 | -0.0% |  |  |
| W4 | 1000000 | 14 | 10.63 | 10.63 | +0.0% |  |  |

W2 and W4 have no code that differs between the two builds, so their rows compare the same code. I use them as controls. At 10000 and 100000 entities the controls spread from -10.5 to +2.5 percent. That is the noise between two builds in this measurement, and I did not find its cause. The two builds were measured 8.2 to 11.7 hours apart, so anything that changed on the machine in between is in these numbers.

Only W1 and W3 have code that differs. Their rows at 10000 and 100000 entities lie between -3.8 and +1.9 percent, inside that noise.

| Quantity | Value | Workload | Entities | Threads |
|----------|------:|----------|---------:|--------:|
| rows | 24 |
| lowest overhead | -10.5% | W2 | 10000 | 14 |
| highest overhead | +2.5% | W2 | 10000 | 1 |
| control rows (W2, W4), spread of the overhead | -10.5% to +2.5% |
| control rows whose run-level interval excludes zero | 9 of 12 |
| ordering rows (W1, W3), spread of the overhead | -3.8% to +1.9% |

H2 asks for a cost below 15 percent. For the default contact order and up to 100000 entities the data supports that, but only roughly. This measurement cannot resolve the cost to better than about ±10 percent, so the cost is under the limit with a margin of about 5 points.

At 1000000 entities, where there are only 3 runs, the overhead is between -4.9 and +6.0 percent for W1, W2 and W4.

Entity-pair order costs 22.1 to 65.0 percent on W3 at 10000 and 100000 bodies. Every row is above the limit, so I replaced it with cell order.

One result needs an explanation. On W3 with 1000000 bodies on 10 and 14 threads, the unordered build takes 36.6 and 48.0 percent longer than the ordered one. The two builds do not simulate the same pile there, so I make no claim about the cost of ordering from those rows. A follow-up measurement below shows what happens.

### Dirty-chunk snapshots (RQ3)

The table compares dirty-chunk and full snapshots at 100000 entities on one thread. The requested percentage is a target for how many chunks change, and the dirty-chunk ratio is what the snapshot really copied. The saving is one minus the dirty median over the full median.

| Workload | Changed (requested) | Dirty-chunk ratio (measured) | Dirty (ms) | Full (ms) | Time saving | Bytes saving |
|----------|--------------------:|-----------------------------:|-----------:|----------:|------------:|-------------:|
| W1 | 5% | 0.052 | 0.0059 | 0.1229 | 95.2% | 98.2% |
| W1 | 10% | 0.105 | 0.0083 | 0.1248 | 93.4% | 96.4% |
| W1 | 25% | 0.250 | 0.0172 | 0.1295 | 86.7% | 90.9% |
| W1 | 50% | 0.500 | 0.0335 | 0.1322 | 74.7% | 81.8% |
| W1 | 75% | 0.750 | 0.0483 | 0.1328 | 63.6% | 72.7% |
| W1 | 100% | 1.000 | 0.0625 | 0.1236 | 49.5% | 63.6% |
| W2 | 5% | 0.052 | 0.0118 | 0.1869 | 93.7% | 97.7% |
| W2 | 10% | 0.100 | 0.0154 | 0.1904 | 91.9% | 95.3% |
| W2 | 25% | 0.252 | 0.0259 | 0.1821 | 85.8% | 88.3% |
| W2 | 50% | 0.500 | 0.0492 | 0.1860 | 73.5% | 76.7% |
| W2 | 75% | 0.748 | 0.0844 | 0.1838 | 54.1% | 65.0% |
| W2 | 100% | 1.000 | 0.1178 | 0.1891 | 37.7% | 53.3% |
| W3 | 5% | 0.155 | 0.0286 | 0.2689 | 89.4% | 91.1% |
| W3 | 10% | 0.280 | 0.0510 | 0.3036 | 83.2% | 83.6% |
| W3 | 25% | 0.537 | 0.1196 | 0.3931 | 69.6% | 66.7% |
| W3 | 50% | 0.776 | 0.2336 | 0.5056 | 53.8% | 49.1% |
| W3 | 75% | 0.912 | 0.3455 | 0.6173 | 44.0% | 38.3% |
| W3 | 100% | 0.999 | 0.4516 | 0.6917 | 34.7% | 31.0% |
| W4 | 5% | 0.063 | 0.0293 | 0.1377 | 78.7% | 66.3% |
| W4 | 10% | 0.112 | 0.0339 | 0.1413 | 76.0% | 62.1% |
| W4 | 25% | 0.267 | 0.0516 | 0.1437 | 64.1% | 51.5% |
| W4 | 50% | 0.515 | 0.0968 | 0.1578 | 38.6% | 34.1% |
| W4 | 75% | 0.760 | 0.1356 | 0.1647 | 17.7% | 16.9% |
| W4 | 100% | 1.000 | 0.1654 | 0.1621 | -2.0% | 0.0% |

The first half of H3 asks for a saving of at least 50 percent where fewer than half of the chunks change. All 11 rows with a dirty-chunk ratio below 0.5 save 64.1 percent or more.

But I produced that condition on purpose. The entities that do not change sit in their own archetype, so the unchanged data fills whole chunks. In a real scene the changing entities are scattered, and a few changed rows in every chunk make every chunk dirty. When every entity changes, which is the normal case for these workloads, the saving at 100000 entities is 49.5, 37.7, 34.7 and -2.0 percent for W1 to W4. All four are below 50. The next table gives that saving for every entity count:

| Workload | 1000 | 10000 | 50000 | 100000 | 250000 | 500000 | 1000000 |
|---|---:|---:|---:|---:|---:|---:|---:|
| W1 | 50.1% | 53.3% | 53.0% | 49.5% | 61.0% | - | - |
| W2 | 46.4% | 40.5% | 54.6% | 37.7% | 32.8% | 37.6% | 32.6% |
| W3 | 24.7% | 32.0% | 35.0% | 34.7% | 32.8% | - | - |
| W4 | 0.0% | 1.2% | -0.8% | -2.0% | -0.1% | -0.0% | -0.1% |

### Rollback window at 60 Hz (RQ3)

The window is the number of ticks a peer can go back. A window fits when the median frame is at most 16.667 ms. A frame here is one step, one snapshot and the resimulated ticks of a session that mispredicts on every frame. Rendering, input and the network are not in it, so a real session has less time. The table is for 50000 entities on 10 threads with all chunks changing. Its last column uses a stricter test: fewer than 0.1 percent of the frames over the budget.

| Workload | Mode | Largest window that fits | Step (ms) | Snapshot, largest over windows (ms) | Frame at window 8 (ms) | Range of the 3 run medians (ms) | Frames over budget at window 8 | Largest window in 99.9% of frames |
|----------|------|-------------------------:|----------:|------------------------------------:|-----------------------:|---------------------------:|---:|---:|
| W1 | dirty | 8 | 1.795 | 0.040 | 16.47 | 16.45 to 16.66 | 34.1% | 7 |
| W1 | full | 8 | 1.687 | 0.081 | 16.12 | 16.11 to 16.12 | 2.3% | 7 |
| W2 | dirty | 12 | 0.045 | 0.048 | 0.85 | 0.85 to 0.85 | 0.0% | 12 |
| W2 | full | 12 | 0.045 | 0.115 | 1.19 | 1.19 to 1.19 | 0.0% | 12 |
| W3 | dirty | 0 | 12.920 | 0.231 | 118.76 | 117.89 to 119.83 | 100.0% | 0 |
| W3 | full | 0 | 12.931 | 0.368 | 120.02 | 119.83 to 120.31 | 100.0% | 0 |
| W4 | dirty | 12 | 0.318 | 0.106 | 3.66 | 3.65 to 3.67 | 0.0% | 12 |
| W4 | full | 12 | 0.319 | 0.105 | 3.66 | 3.66 to 3.66 | 0.0% | 12 |

The second half of H3 asks for an 8-tick window at 60 Hz with 50000 entities.

- W2 and W4 reach it. Both fit a window of 12, the largest I measured.
- W1 reaches it by the median only. The median frame is 16.47 ms in dirty mode, and 34.1 percent of the frames at window 8 are over the budget. A window of 7 fits in more than 99.9 percent of the frames. The dirty mode is not faster than the full mode here, and I did not find the cause.
- W3 does not reach it. One resimulated step alone takes 12.9 ms, and a window of 8 costs 118.8 ms.

Resimulation sets the limit. The snapshot is at most 0.37 ms in every row. The next two tables give the largest window per entity count, first by the median frame and then by the 99.9 percent test:

| Workload | 1000 | 10000 | 50000 | 100000 | 250000 |
|---|---:|---:|---:|---:|---:|
| W1 | 12 | 12 | 8 | 3 | 0 |
| W2 | 12 | 12 | 12 | 12 | 12 |
| W3 | 12 | 7 | 0 | 0 | 0 |
| W4 | 12 | 12 | 12 | 12 | 6 |

| Workload | 1000 | 10000 | 50000 | 100000 | 250000 |
|---|---:|---:|---:|---:|---:|
| W1 | 12 | 12 | 7 | 3 | 0 |
| W2 | 12 | 12 | 12 | 12 | 12 |
| W3 | 12 | 4 dirty, 6 full | 0 | 0 | 0 |
| W4 | 12 | 12 | 12 | 12 | 5 |

Above 50000 entities these values come from one run of 100 ticks. The W3 window of 7 at 10000 bodies holds by the median only: 34.1 percent of the frames at window 7 are over the budget in dirty mode and 42.7 percent in full mode.

### Rollback under latency and loss

`strata rollback-test` ran the `arena` scene with 30 ms of jitter for 3600 ticks, with 5 seeds per setting and 220 runs in total. All of them converged: both peers ended on the same hash, with no stall and no desync. From 90 ms of latency there are 720 rollbacks per run. The mean number of resimulated ticks per rollback grows with latency by about one tick per 16.7 ms, from 5.43 at 120 ms to 16.24 at 300 ms. Packet loss adds little to the mean and raises the maximum.

| Latency (ms) | Rollbacks (median, loss 0) | Mean resimulated, loss 0 | loss 5% | loss 10% | loss 20% | Maximum resimulated (worst seed), loss 0 | loss 20% |
|---:|---:|---:|---:|---:|---:|---:|---:|
| 0 | 0 | 0.00 | 1.00 | 1.18 | 1.30 | 0 | 5 |
| 30 | 234 | 1.14 | 1.20 | 1.26 | 1.40 | 2 | 6 |
| 60 | 681 | 1.94 | 2.01 | 2.10 | 2.25 | 4 | 8 |
| 90 | 720 | 3.62 | 3.68 | 3.77 | 3.92 | 6 | 10 |
| 120 | 720 | 5.43 | 5.49 | 5.57 | 5.75 | 7 | 12 |
| 150 | 720 | 7.25 | 7.34 | 7.42 | 7.59 | 9 | 14 |
| 180 | 720 | 9.10 | 9.16 | 9.25 | 9.41 | 11 | 15 |
| 210 | 720 | 10.85 | 10.90 | 10.99 | 11.16 | 13 | 17 |
| 240 | 720 | 12.62 | 12.67 | 12.75 | 12.91 | 15 | 19 |
| 270 | 720 | 14.42 | 14.47 | 14.56 | 14.73 | 16 | 21 |
| 300 | 720 | 16.24 | 16.32 | 16.41 | 16.58 | 18 | 23 |

## Follow-up measurements

After the full run I made three more measurements on 2026-12-02 with a newer build. Each command ran alone, on mains power and without Strata Studio. Absolute times differ from the full run: Strata on W2 at 1000000 entities took 3.991 ms here and 4.604 ms there. So compare these ratios only with each other.

### Object-oriented baseline with a shuffled heap

`strata bench --arch oop --heap shuffled` allocates the objects in a seeded random order. The iteration order and the results stay the same, and only the addresses differ: neighbours in the vector are far apart on the heap. This is the worst case for the object-oriented layout. The normal baseline is the best case, and a real heap lies between them.

```
strata bench W2 --arch strata --entities 100000 --threads 1 --warmup 300 --ticks 3000 --runs 10 --out W2_strata.csv
strata bench W2 --arch oop --entities 100000 --threads 1 --warmup 300 --ticks 3000 --runs 10 --out W2_oop.csv
strata bench W2 --arch oop --heap shuffled --entities 100000 --threads 1 --warmup 300 --ticks 3000 --runs 10 --out W2_oopshuffled.csv
```

Ratios are baseline over Strata on one thread, with the interval in brackets.

| Workload | Entities | Strata (ms) | OOP (ms) | OOP shuffled (ms) | OOP over Strata | OOP shuffled over Strata |
|----------|---------:|------------:|---------:|------------------:|----------------:|-------------------------:|
| W2 | 10000 | 0.03196 | 0.05404 | 0.05604 | 1.69 (1.69 to 1.69) | 1.75 (1.75 to 1.75) |
| W2 | 100000 | 0.3148 | 0.5404 | 0.5728 | 1.72 (1.71 to 1.72) | 1.82 (1.82 to 1.82) |
| W2 | 1000000 | 3.991 | 5.448 | 13.2 | 1.37 (1.34 to 1.42) | 3.31 (3.25 to 3.39) |
| W4 | 10000 | 0.1001 | 0.1363 | 0.1362 | 1.36 (1.36 to 1.37) | 1.36 (1.36 to 1.36) |
| W4 | 100000 | 0.9637 | 1.447 | 1.448 | 1.50 (1.50 to 1.50) | 1.50 (1.50 to 1.50) |
| W4 | 1000000 | 14.8 | 28.83 | 28.67 | 1.95 (1.81 to 2.04) | 1.94 (1.81 to 1.97) |

- On W2 at 100000 entities the shuffled heap costs the baseline 6 percent (1.82 against 1.72). At 1000000 entities it costs a factor of 2.4, and Strata is 3.31 times faster. I did not measure why the two sizes differ. The objects are 48 bytes, so 100000 of them are 4.8 MB and 1000000 are 48 MB. My reading is that the smaller set fits in the cache.
- W4 shows no difference. Its objects live 60 to 180 ticks, so every first object is replaced before the 300 warm-up ticks end. Both variants measure a heap that the workload has churned itself.
- H1 is still not supported. Against the worst-case heap the ratio is 1.82 at 100000 entities and 3.31 at 1000000, below 5.

### The slow unordered build at 1000000 bodies

In the full run the unordered build was 36.6 and 48.0 percent slower than the ordered build on W3 with 1000000 bodies. There are two possible causes: the merge itself, or a different pile. `bench/bench_contact_merge.cpp` separates them. It settles the pile for 800 ticks, then loads that one state again before every measured step, and times the contact search and the solve with both merges.

| Pile settled with | Contacts | Threads | Merge in the measured step | Contact search (ms) | Solve (ms) |
|-------------------|---------:|--------:|----------------------------|--------------------:|-----------:|
| ordered merge | 3219547 | 1 | ordered | 136.0 | 382.6 |
| ordered merge | 3219547 | 1 | unordered | 132.9 | 381.5 |
| ordered merge | 3219547 | 10 | ordered | 18.1 | 382.7 |
| ordered merge | 3219547 | 10 | unordered | 18.3 | 386.4 |
| unordered merge | 4276645 | 1 | ordered | 167.2 | 569.5 |
| unordered merge | 4276645 | 1 | unordered | 164.3 | 568.7 |
| unordered merge | 4276645 | 10 | ordered | 22.9 | 568.9 |
| unordered merge | 4276645 | 10 | unordered | 23.1 | 573.2 |

```
cmake --build build/release --target bench_contact_merge
build/release/bench/bench_contact_merge 1000000 800 30 10 0
build/release/bench/bench_contact_merge 1000000 800 30 10 1
```

- On one state the merge order changes the solve by about 1 percent on 10 threads and by nothing I can measure on 1 thread. Inside one step the merge order costs almost nothing.
- Over many steps the merge order changes the pile. The pile settled with the unordered merge has 33 percent more contacts after 800 ticks (4276645 against 3219547), and its solve takes 49 percent longer whichever merge the measured step uses. That is the size of the gap in the full run.
- So at 1000000 bodies the two builds were not doing the same work, and that comparison says nothing about the cost of ordering.
- I did not find out why the unordered pile gets more contacts.
- At 10000 and 100000 bodies the two piles stay alike: 16659 contacts against 16565, and 213571 against 213593. So the W3 rows that the H2 verdict uses do compare nearly the same work.

### W2 with the same loop shape

The default W2 rows compare three different loop shapes. The object-oriented baseline runs the four kernels in one pass per object. Strata runs four systems, so four passes over the chunks. EnTT runs four passes over multi-component views, which is not its fastest path. So I added two variants. `--iteration group` puts the EnTT components in one owning group. `--iteration fused` runs the four Strata kernels in one system, one pass per chunk. Both give the same positions as the default, bit for bit.

I measured at 100000 entities with 300 warm-up ticks, 3000 ticks and 10 runs, and ran the whole set twice, about 90 seconds apart.

```
strata bench W2 --arch strata --iteration fused --entities 100000 --threads 1 --warmup 300 --ticks 3000 --runs 10 --out W2_strata_fused_t1_a.csv
strata bench W2 --arch entt --iteration group --entities 100000 --threads 1 --warmup 300 --ticks 3000 --runs 10 --out W2_entt_group_t1_a.csv
```

Median tick time in ms, with the smallest and largest run median in brackets:

| Configuration | Threads | First invocation | Second invocation |
|---------------|--------:|-----------------:|------------------:|
| Strata, split (default) | 1 | 0.3117 (0.3101 to 0.3124) | 0.3191 (0.3179 to 0.3211) |
| Strata, fused | 1 | 0.2632 (0.2630 to 0.2633) | 0.2634 (0.2630 to 0.2653) |
| EnTT, views (default) | 1 | 0.8842 (0.8744 to 0.8865) | 0.8955 (0.8877 to 0.9009) |
| EnTT, owning group | 1 | 0.6749 (0.6681 to 0.6831) | 0.6877 (0.6823 to 0.6892) |
| OOP | 1 | 0.5434 (0.5415 to 0.5482) | 0.5436 (0.5427 to 0.5443) |
| Strata, split (default) | 10 | 0.0745 (0.0740 to 0.0766) | 0.0737 (0.0733 to 0.0742) |
| Strata, fused | 10 | 0.0383 (0.0381 to 0.0386) | 0.0382 (0.0381 to 0.0383) |

Ratios of the medians:

| Ratio | First | Second |
|-------|------:|-------:|
| OOP over Strata split | 1.74 | 1.70 |
| OOP over Strata fused | 2.07 | 2.06 |
| EnTT views over Strata split | 2.84 | 2.81 |
| EnTT group over Strata split | 2.17 | 2.16 |
| EnTT group over Strata fused | 2.56 | 2.61 |
| EnTT views over EnTT group | 1.31 | 1.30 |
| Strata split over Strata fused, 1 thread | 1.18 | 1.21 |
| Strata split over Strata fused, 10 threads | 1.94 | 1.93 |
| Strata split, 1 thread over 10 threads | 4.19 | 4.33 |
| Strata fused, 1 thread over 10 threads | 6.87 | 6.89 |

- The owning group makes EnTT 1.3 times faster on W2. It is still slower than the object-oriented baseline (0.675 against 0.543 ms). So the default EnTT rows of the full run overstate the gap to EnTT by about that factor, and the order of the three architectures does not change.
- One fused pass makes Strata 1.2 times faster on one thread. With the same loop shape on both sides, Strata is 2.06 times faster than the object-oriented baseline, against 1.70 to 1.74 with four passes.
- On 10 threads the fused pass is 1.9 times faster than four systems. A tick is only 0.04 to 0.07 ms at this size, so the fixed cost of starting four parallel loops is a large part of it. I did not measure that cost by itself. The 46.7 percent efficiency of W2 in the full run comes partly from this, and the job system is not its only cause.
- H1 is still not supported. The best single-thread ratio here is 2.06.
- The two invocations differ by up to 2.4 percent in the median. That is more than the spread of the runs inside one invocation.

## Threats to validity

- One machine and one binary, and one seed for the bench sweeps. I did not control the display or other use of the machine beyond mains power and keeping it awake.
- The 10 runs of a configuration are a loop inside one process, with the same heap and the same seed. So an interval only says how well the measurement repeats inside one process. Between two processes the W2 ratio at 100000 entities moved by 2.9 percent (1.668 against 1.717), and at 1000000 entities by 13.9 percent. The later measurement used a newer build, so the build is part of that shift.
- The ordered and the unordered build were measured hours apart, because the script ran the whole main sweep first. I changed the script to run them back to back, but I have not repeated the sweep in that order.
- Object-oriented objects are allocated one after another, so the heap order matches the iteration order. This favours the object-oriented layout. The shuffled-heap measurement gives the other extreme.
- W1 and W3 mostly measure shared code. All three architectures copy their data into the same dense arrays and run the same kernels on them. On W3 their single-thread times are within 1.2 percent of each other. So these two workloads say little about storage layout.
- The W3 solver is sequential, so the solve limits how W3 scales with threads.
- The baselines are single-threaded, so every speedup is Strata over itself.
- Above 10 threads the extra threads run on efficiency cores, which are slower. macOS does not allow pinning threads, so I can't separate the effect of the cores from the engine there.
- The W3 pile is still settling after the warm-up, so W3 medians lean towards the early, faster state. I make no W3 claim above 100000 bodies.
- With its first settings W1 was not stationary: the flock collapsed into one dense ball. I changed the steering settings, and with them the tick time is flat within about 6 percent at 10000 entities and within 0.2 percent at 100000.
- The storage numbers of the two baselines are estimates. They ignore allocator overhead.

## Limits of the claims

- The statement ends with "at entity counts far beyond what a conventional object-oriented architecture can simulate". The data does not support that part. On one thread the object-oriented baseline is within a factor of 1.0 to 2.1 of Strata at every size up to 1000000 entities, and within 3.31 against the worst-case heap.
- W1 and W3 do not test RQ1, because they compare shared code. Only W2 and W4 compare storage layouts.
- Half of the rows behind the H2 verdict are controls. Only W1 and W3 measure ordering, and their -3.8 to +1.9 percent lies inside the noise of the controls, -10.5 to +2.5 percent. I can't give a tighter bound than about ±10 percent.
- H2 covers the merge order only. Both builds share the sequential solver and the single-threaded command apply, and those two limit how W3 and W4 scale (13.3 and 16.1 percent efficiency on 10 threads). What it costs to keep those steps sequential is not in the H2 number.
- For H3 the dirty-chunk snapshot works as predicted, but it is not what limits rollback. The snapshot is at most 0.37 ms of a 16.667 ms frame, and resimulation sets the window.
- The first half of H3 is met on a layout that I made to fit it.
- The rollback budget is given entirely to simulation. The measured frame has no rendering, input or network in it.

## Not built

I planned these and did not build them.

| Item | Effect on the results |
|------|-----------------------|
| GLSL instanced renderer backend | None. No claim depends on it. |
| Real UDP transport | The rollback results come from the in-process virtual network only. |
| Graph-coloured parallel solver | The W3 solve is sequential, which limits W3 thread scaling. |
| Oriented boxes | Bodies are circles and axis-aligned boxes without rotation. |
| Audio | None. |
| Workload W5, a mixed scene | How the scheduler behaves with a realistic mix of systems is not measured. |
