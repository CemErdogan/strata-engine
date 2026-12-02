# Determinism

The same scene with the same seed gives the same state hash on every tick, with 1, 2, 4, 8 or 14 threads. I claim this for the same binary on the same machine with the same operating system.

The operating system is part of the claim because of `sin` and `cos`. The math wrapper calls the system math library for them, so their results come from the operating system and not from the binary. Three scenes use them in simulation code: `arena`, `echo-arena` and `swarm-garden`. An operating system update could change the hashes of those three. The workloads W1 to W4 and the scenes `swarm`, `rubble` and `particles` don't call the math library, so their hashes don't depend on it.

## The nine rules

| Rule | Statement |
|------|-----------|
| 1 | Fixed timestep only. Simulation code has no access to a clock. |
| 2 | No iteration over containers ordered by pointer value or by hash of a pointer. |
| 3 | Parallel reductions write per-chunk partial results combined in chunk order on one thread. |
| 4 | Parallel producers of variable-length output write per-chunk buffers concatenated in chunk order. |
| 5 | Entity creation and destruction are deferred and applied in canonical order. |
| 6 | Random numbers come from streams keyed by system id and entity id, never from a shared generator. |
| 7 | The spatial grid is built with a stable counting sort keyed by cell then entity index. |
| 8 | Contacts are solved in cell order: cells in grid order, contacts within a cell in a fixed order that does not depend on thread count, each pair emitted exactly once; no sort. |
| 9 | Floating-point contraction is disabled and all math goes through the wrapper layer. |

## How each rule is enforced

Some rules are enforced by the design, some by a test, and some by `scripts/check_layering.py`, a script that reads the source and runs with the tests.

1. No clock. The fixed-step loop takes no clock, and a system only gets the tick number. The logger has no timestamp. The script rejects clock headers and clock calls in the simulation modules, apart from the bench runner and the scheduler timing.
2. No pointer order. Archetypes, chunks, systems and query matches live in vectors in creation order. The hash maps in the ECS are used for lookup only and are never iterated. Component ids follow registration order. The script fails on `std::unordered_map` and `std::unordered_set`, and on a `std::map` or `std::set` keyed by a pointer.
3. Ordered reductions. `Query::reduce_chunks` stores one partial result per chunk and folds them in chunk order on one thread. A test sums floats over 20000 entities and gets the same bits with 1 to 14 threads.
4. Ordered output. `Query::collect_chunks` keeps one list per chunk and appends the lists in chunk order. A buffer per worker is allowed only when the merge sorts by a key that does not depend on the worker.
5. Deferred changes. Commands are sorted by their key and then applied, so new entities get their indices in key order and not in the order the threads recorded them. The scheduler asserts that no key was recorded into two buffers.
6. Random streams. A stream is keyed by seed, tick, system and entity, and no generator is shared between threads. The script rejects `<random>`, `rand` and the standard distribution classes in the simulation modules.
7. Grid build. The grid is a stable counting sort. A test checks that the parallel build equals the sequential one bit for bit at every thread count, and that the neighbour sets equal a brute-force scan.
8. Contact order. The items of each cell are ordered by `LogicalId`, a stable id per body. Pairs are scanned so that each pair appears once, and the buffers are joined in cell order. A test with 1505 random bodies compares the contact set with an O(n^2) scan.
9. No contraction. A test reads the compile commands of the build and requires `-ffp-contract=off` and no fast-math flag for every file. A second test uses inputs where a fused multiply-add gives a non-zero result and two rounded operations give exactly 0, and checks that the engine code gives 0. The script flags any direct call to a math function outside the wrapper.

## Why a parallel run equals a sequential one

- Systems that conflict always run in registration order. Systems in the same stage write different columns and resources, so nobody can see in which order they ran.
- Change versions are given out per system index on the driving thread, not by execution order.
- Inside a system each chunk is visited by exactly one leaf of the parallel loop. The work for one entity does not depend on which thread runs it.
- Results that cross chunks (counters, sums, lists) are combined in chunk order on one thread. These are rules 3 and 4.
- Structural changes are applied in key order. This is rule 5.

All of this rests on one property of `parallel_for` ([ARCHITECTURE.md](ARCHITECTURE.md), Jobs). For a given range and grain, the leaves and their boundaries are the same for every thread count and every run. Only two things vary: which thread runs a leaf, and when. So anything indexed by leaf or by chunk is deterministic, and anything indexed by worker is not, unless it is merged later by a key that does not depend on the worker. A grain must never be derived from the thread count.

## How it is checked

Every check compares `World::state_hash()`. Values are hashed bitwise, so one changed byte changes the hash, and `0.0f` and `-0.0f` hash differently. A hash stream is the list of hashes after tick 0, 1, 2 and so on.

`strata verify-determinism <scene> --ticks N --seeds K --threads LIST` records the hash stream at the first thread count in the list. Then it runs the scene again at every other count and compares every tick. It prints one line per seed and exits with 0 when everything is identical and with 4 when not:

```
seed=1 ticks=3600 threads=1,2,4,8,14 result=identical final_hash=...
seed=2 ticks=3600 threads=1,2,4,8,14 result=diverged diverging_threads=8 first_diverging_tick=1234 expected=... actual=...
```

I ran it on the scenes `rubble`, `arena`, `swarm-garden`, `rubble-towers`, `echo-arena` and `last-block` for 3600 ticks with 10 seeds at 1, 2, 4, 8 and 14 threads, and every hash was identical.

`strata run <scene> --headless --ticks N --record FILE` writes the inputs and the hash of every tick to a file, and `strata run --replay FILE` runs it again and stops at the first tick whose hash differs. The thread count is not recorded on purpose, so any recording replays at any thread count. An edit made in the editor's inspector is part of the input, so it is recorded and replayed as well.

Golden hashes in `tests/golden/` store the state hash of every scene after fixed tick counts. The short tests check them at 1, 2, 8 and 14 threads, and the long tests at 1, 8 and 14. `test_parallel_determinism` runs `particles` and the workloads W1 to W4 at 1, 2, 4, 8 and 14 threads and compares the hash of every tick with the one-thread run.

## The unordered build

`STRATA_ORDERED_MERGE` is a CMake option that is ON by default. The preset `release-unordered` turns it off. It exists only to measure what deterministic ordering costs. With the option off:

- A reduction uses one accumulator per thread. This is the usual per-thread reduction.
- A collected list is one list per thread, and the lists are joined in thread order.
- The W1 snapshot gives each chunk its slots from an atomic counter, so the item order follows the order in which the threads finish.
- The contact search writes one buffer per thread and orders nothing, so the solver visits the contacts in the order the threads produced them.

Rules 5, 6 and 7 are the same in both builds.

With the option off, the result depends on which thread ran which chunk and when. The state hash can differ between thread counts, and between two runs with the same thread count. With one thread the unordered build gives the same result as the ordered build. `particles` stays identical too, because its only reductions are integer counters.

I ran the unordered binary on my machine. `verify-determinism swarm` diverged at tick 1 with 2 threads for every seed. `verify-determinism rubble` over 300 ticks and 3 seeds did the same. `verify-determinism particles` was still identical. No test requires a divergence, because which interleaving happens is not deterministic.

A recording or a golden hash from one build is not valid for the other.

## Contact order

`STRATA_CONTACT_ORDER` is `cell` by default and `pair` in the preset `release-pairorder`. It changes only the physics contact order, so it affects W3 and `rubble`.

At first rule 8 sorted the contacts by entity pair. In my first measurements that cost 23 to 50 percent of the W3 tick time over the unordered build, and in the full evaluation 22 to 65 percent. Both are above the 15 percent limit of my second hypothesis. Replacing the comparison sort with a radix sort did not fix it. A split of the tick time showed why: most of the cost was the solver's memory access pattern in pair order, and the sort was the smaller part. So I added cell order, measured it inside the limit and made it the default. Pair order is still in the project as a measured variant.

Cell order is a function of the world state only, for three reasons:

- The contact list is one buffer per leaf of 256 cells, joined in leaf order. Leaf boundaries depend only on the cell count and the grain, so the list is in ascending cell order.
- A body's cell is the grid cell of its position. Inside a cell the items are ordered by `LogicalId`, which is unique per body.
- Each pair appears exactly once. A pair is tested only from the cell of the item that comes first: against the later items of the same cell, and then against the east, south-west, south and south-east cells.

Cell order gives up one thing that pair order had: independence from the grid. The order depends on the cell size and the world extent, so changing the grid settings changes the results even when the contact set is the same.

## Snapshots and restore

After a restore to tick t, the state hash equals the hash recorded at tick t. Stepping forward gives the same hash stream again, at any thread count, whatever was created or destroyed after tick t. Four things make this hold:

- Taking a snapshot never changes a hash. It only raises the world change version, and that version is not hashed.
- Everything that influences the next tick is restored: the entity table with its free list and generations, every chunk column with its change version, the resources, the world change version and each system's last run version.
- Archetypes created after the snapshot are removed, not left empty. The state hash counts archetypes, and archetype indices order the command keys, so a left-over archetype would change both.
- A restore drops every newer snapshot. So every snapshot in the ring is an ancestor of the current world, and the dirty-chunk comparison stays valid after going back in time. Full and dirty snapshots restore identical worlds.

## Rollback sessions

A two-peer rollback session is reproducible from its settings and seed. The same seed gives the same rollback count, the same number of resimulated ticks, the same network statistics and the same final hash, on every run and at every thread count.

- The virtual network has no clock. Its time is the session frame counter.
- Each link has its own `Pcg32`, and packets are delivered sorted by due time and then by send order.
- The two peers are stepped one after the other on one thread, in a fixed order: send, receive and reconcile, advance.
- The scripted input of a tick depends on seed, player and tick, never on the network. So a session that converged ends in the same state as an offline run with the same inputs, whatever the latency, jitter or loss was.

The peers compare the hashes of confirmed checkpoint ticks. Two peers that applied the same confirmed inputs from the same start must have the same hash, so any difference is a real error and is reported as a desync.
