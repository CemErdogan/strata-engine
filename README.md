# Strata Engine

Strata is a 2D [game engine](https://en.wikipedia.org/wiki/Game_engine) that I wrote from scratch in C++23. It keeps game objects in an archetype [entity component system](https://en.wikipedia.org/wiki/Entity_component_system) (ECS) and runs its systems on a [work-stealing](https://en.wikipedia.org/wiki/Work_stealing) job system. The simulation is [deterministic](https://en.wikipedia.org/wiki/Deterministic_algorithm). The same binary on the same machine and operating system gives the same state hash on every tick, with 1 thread or with 14 (three scenes use the system's `sin` and `cos`, so an OS update can change their hashes). So the engine can snapshot the whole world, replay a recording and roll back several ticks within the simulation budget of one 60 Hz frame. That holds for W2 and W4 at 50,000 entities, for flocking (W1) only by the median frame, and not for the rigid-body pile above 10,000 bodies.

This is my rewrite of "A Lightweight 2D Game Framework", my 2026 master's term project at İzmir Kâtip Çelebi University, Department of Computer Engineering (advisor: Prof. Dr. Ayşegül Alaybeyoğlu). The original is an object-oriented framework in C++20 on SFML 3, with a Breakout game on top. I didn't reuse any of its code. I started again with a data-oriented, parallel design and one question: what does determinism cost in a parallel engine, and what do you get for it?

![Rubble Towers](docs/images/rubble.gif)

## What is in it

- An archetype ECS with 16 KiB [structure-of-arrays](https://en.wikipedia.org/wiki/AoS_and_SoA) chunks and compile-time queries.
- A job system with one work-stealing deque per worker. Systems say what they read and write, and the scheduler finds which of them can run at the same time.
- A simulation that is bit-identical with 1, 2, 4, 8 and 14 threads. A 64-bit hash of the world state checks this on every tick.
- Snapshot, replay and [rollback](https://en.wikipedia.org/wiki/Netcode#Rollback). Dirty-chunk snapshots copy only the columns that changed since the last snapshot.
- 2D physics with a uniform grid for the [broad phase](https://en.wikipedia.org/wiki/Collision_detection#Broad_phase) and a sequential-impulse solver.
- Strata Studio, a docked editor to run and measure all of this.
- Two baselines: the same workloads on an [object-oriented](https://en.wikipedia.org/wiki/Object-oriented_programming) design and on [EnTT](https://github.com/skypjack/entt).

## Results

I measured everything on an Apple M4 Max (10 performance and 4 efficiency cores). The full evaluation is in [docs/EVALUATION.md](docs/EVALUATION.md). I wrote three hypotheses before I measured. The data supports each of them only in part.

- On pure iteration (W2) at 100,000 entities and one thread, the ECS is 1.67 times faster than the object-oriented baseline. I expected at least 5 times, so this half of the first hypothesis failed. Later I scattered the baseline's objects over the heap, the worst case for it. That moved the ratio from 1.72 to 1.82 at 100,000 entities and from 1.37 to 3.31 at 1,000,000. I also gave both sides the same loop shape. The baseline updates an object in one pass, and the ECS made four passes. With one fused pass the ECS is 2.06 times faster, still far from 5.
- Flocking (W1) reaches a [speedup](https://en.wikipedia.org/wiki/Speedup) of 8.3 on the 10 performance cores at 100,000 entities (83% efficiency). W2 reaches 4.7 there (47%) and 8.4 at 1,000,000 entities. The rigid-body pile (W3) and structural churn (W4) stay below 1.7. The W3 solver is sequential.
- The hashes are identical for every tick, seed and thread count I tested. With the default contact order, I could not tell the cost of deterministic ordering from zero at 10,000 and 100,000 entities. On W1 and W3, the only two workloads where ordering matters, it measured -3.8% to +1.9%. Two builds that run the same code differed by -10.5% to +2.5% in the same sweep, so my resolution is about ±10%. That is still under my limit of 15%, but not by much. The first contact order I tried (sorted by entity pair) cost 22.1% to 65.0% on W3 at 10,000 and 100,000 bodies, so I replaced it. It is still in the project as a measured variant.
- Where fewer than half of the chunks change, a dirty-chunk snapshot costs at least 64% less than a full one. I made that case on purpose by putting the unchanged entities in chunks of their own. When everything changes, it saves 35% to 50% on W1 to W3 at 100,000 entities (25% to 61% over all sizes) and nothing on W4.
- An 8-tick rollback window at 60 Hz fits for 50,000 entities on W2 and W4. On W1 it fits by the median frame only: a third of the frames run over, and 7 ticks fit in more than 99.9% of frames. On W3 it doesn't fit, because resimulating the physics takes too long.

![Speedup and parallel efficiency against thread count](results/figures/fig3_thread_scaling.png)

![Snapshot time and size for full and dirty modes](results/figures/fig7_snapshot_cost.png)

## Strata Studio

![Strata Studio with the Determinism Monitor comparing 1 and 8 threads](docs/images/studio.png)

The Determinism Monitor runs a second world with another thread count next to the live one. It compares the two state hashes on every tick.

## Sample scenes

I designed all four scenes myself. Each has a scripted headless run with a stored hash that the tests check.

Rubble Towers (the GIF at the top) has 4,000 blocks in nine generated towers. Click to fire, right click to lob. Left and Right scrub the history, Q rewinds two seconds and E runs the collapse again from the recorded shots.

```bash
build/release/app/strata studio rubble-towers
```

![Swarm Garden](docs/images/swarm_garden.gif)

Swarm Garden has 200,000 [flocking](https://en.wikipedia.org/wiki/Boids) creatures in four species, three prey and one hunter. In the editor you drag an attractor with the left mouse button and a repulsor with the right one, and Ctrl+T changes the thread count while the scene runs.

```bash
build/release/app/strata studio swarm-garden --threads 10
```

![Last Block](docs/images/last_block.gif)

Last Block is the defence of a walled colony. Hordes appear on a half circle in the field to the west and walk to the one entrance. Inside, they follow a shared flow field through the streets to the Core. You bar the entrance with wood and brick walls, place gunners and rocketeers and press start. The colony always falls in the end, and the score is how long it took. Z calls more hordes, holding Left rewinds and V opens the benchmark table. You can also pick a horde of 200,000 to 1,000,000 walkers. The two largest sizes have no rewind, and a million runs slower than real time on my machine.

```bash
build/release/app/strata studio last-block --threads 10
```

![Echo Arena: two machines mid-duel, each showing a "rolled back 6 ticks" label](docs/images/echo_arena.png)

Echo Arena is a two-player duel between two machines over a simulated network. Move with WASD or the arrows, X fires, C dashes and Z locks on. The sliders under the arenas add latency, jitter and packet loss. A wrong guess about the other player's input causes a rollback. Both machines stay on the same state hash.

```bash
build/release/app/strata studio echo-arena
```

## Running

You need macOS on Apple silicon, the Xcode Command Line Tools, CMake and Ninja.

```bash
brew install cmake ninja
```

Build:

```bash
cmake --preset release
```

```bash
cmake --build --preset release
```

Open the editor:

```bash
build/release/app/strata studio swarm
```

Run a scene without a window and print its state hash:

```bash
build/release/app/strata run rubble --headless --ticks 600 --seed 1 --print-hash
```

Check determinism across thread counts:

```bash
build/release/app/strata verify-determinism swarm --ticks 3600 --seeds 10 --threads 1,2,4,8,14
```

Benchmark a workload (`--arch` is `strata`, `oop` or `entt`, and `--heap shuffled` scatters the `oop` objects over the heap):

```bash
build/release/app/strata bench W2 --arch strata --entities 100000 --threads 8 --warmup 300 --ticks 1000 --runs 3 --out w2.csv
```

Run the tests:

```bash
scripts/check.sh --quick
```

Run the whole evaluation again and redraw the figures. This takes about 21 hours. `--quick` is a one-minute smoke test, and it overwrites `results/` with rough numbers.

```bash
scripts/run_eval.sh --full
```

The scenes are `blank`, `particles`, `swarm`, `rubble`, `arena` and the four samples `swarm-garden`, `rubble-towers`, `echo-arena` and `last-block`. Run `build/release/app/strata` with no arguments to list every command.

## Documentation

- [Architecture](docs/ARCHITECTURE.md)
- [Determinism rules](docs/DETERMINISM.md)
- [Evaluation](docs/EVALUATION.md)
- [Dependencies](docs/DEPENDENCIES.md)

## Work this builds on

All the algorithms in Strata are known ones. What I add is the measurement of what determinism costs.

- [Chase and Lev (2005)](https://doi.org/10.1145/1073970.1073974), "Dynamic Circular Work-Stealing Deque". Each worker thread in the job system has one of these deques.
- [Reynolds (1987)](https://doi.org/10.1145/37401.37406), "Flocks, Herds, and Schools: A Distributed Behavioral Model". The flocking in W1 and Swarm Garden follows this model.
- [Catto (2006)](https://box2d.org/files/ErinCatto_SequentialImpulses_GDC2006.pdf), "Fast and Simple Physics using Sequential Impulses". The contact solver uses sequential impulses with warm starting.
- [O'Neill (2014)](https://www.pcg-random.org/paper.html), "PCG: A Family of Simple Fast Space-Efficient Statistically Good Algorithms for Random Number Generation". All random numbers in the simulation come from a [PCG](https://en.wikipedia.org/wiki/Permuted_congruential_generator) generator with 32-bit output.
- [Fiedler (2004)](https://gafferongames.com/post/fix_your_timestep/), "Fix Your Timestep!". The main loop runs the simulation in fixed steps and the renderer interpolates between the last two states.
- [EnTT](https://github.com/skypjack/entt) by Michele Caini. It is the sparse-set ECS that the benchmarks compare against.

## Third-party software

CMake fetches every dependency and pins it by commit hash.

| Library | Used for | Licence |
|---------|----------|---------|
| [SFML](https://github.com/SFML/SFML) 3.1.0 | Window, input, 2D rendering | zlib/libpng |
| [Dear ImGui](https://github.com/ocornut/imgui) 1.93.1 (docking) | Editor interface | MIT |
| [ImGui-SFML](https://github.com/SFML/imgui-sfml) | ImGui backend for SFML | MIT |
| [ImPlot](https://github.com/epezent/implot) 1.1 | Live charts | MIT |
| [EnTT](https://github.com/skypjack/entt) 4.0.0 | Reference ECS in the baseline | MIT |
| [xxHash](https://github.com/Cyan4973/xxHash) 0.8.4 | State hashing | BSD 2-Clause |
| [nlohmann/json](https://github.com/nlohmann/json) 3.12.0 | Scene and result data | MIT |
| [stb](https://github.com/nothings/stb) | PNG output | MIT / public domain |
| [Catch2](https://github.com/catchorg/Catch2) 3.16.1 | Tests | BSL 1.0 |
| [Google Benchmark](https://github.com/google/benchmark) 1.10.0 | Micro-benchmarks | Apache 2.0 |
| Roboto font | Font of the optional `--look strata` editor theme. The default look uses the font embedded in Dear ImGui | Apache 2.0 |

SFML fetches FreeType (FreeType License), HarfBuzz (Old MIT) and SheenBidi (Apache 2.0) for text rendering. I make the plots in Python with matplotlib and pandas.

## Licence

My code is under the [MIT licence](LICENSE). The libraries in the table above keep their own licences, and the bundled Roboto font is under the Apache License 2.0 ([assets/fonts/LICENSE.md](assets/fonts/LICENSE.md)).

## AI assistance

I built this rewrite with an AI coding assistant ([Claude Code](https://claude.com/claude-code)).

## Author

Cem Erdoğan
İzmir Kâtip Çelebi University, Department of Computer Engineering, 2026
Advisor: Prof. Dr. Ayşegül Alaybeyoğlu
