# Architecture

Strata is a set of static libraries with one executable on top. This page says what each part does and why I built it that way. For the details, read the code.

## Modules

Each module is a static library under `engine/<name>`, `baseline`, `samples` or `app`. A module may only depend on the modules above it in this table.

| Module | What it holds |
|--------|---------------|
| `core` | Math, allocators, containers, the `Pcg32` random generator, hashing, logging, assertions |
| `jobs` | The work-stealing thread pool, `parallel_for`, task groups |
| `ecs` | Entities, archetypes, chunks, queries, command buffers, the scheduler, the state hash, snapshots |
| `sim` | The fixed-step loop, scenes, the spatial grid, 2D physics, recording and replay, the benchmark workloads |
| `net` | The rollback session and the virtual network |
| `render` | The batched 2D renderer, the camera, frame capture to PNG |
| `studio` | Strata Studio, the editor |
| `baseline` | The benchmark workloads again, on an object-oriented design and on EnTT |
| `samples` | The four sample scenes |
| `app` | The `strata` executable with all its commands |

`scripts/check_layering.py` checks the dependency direction on every test run. It also checks that only `render` and `studio` include SFML, and that only `studio` includes ImGui and ImPlot. So the benchmarks and the determinism checks run without a window.

The engine modules keep no global mutable state. A `ThreadPool` and a `World` are values. The caller owns them and passes them on.

## One tick

The simulation runs in fixed steps and has no access to a clock. `sim::step_scene_tick` is the one stepping path for scenes. `strata run`, the editor, recording and replay all use it. One tick does this:

1. It takes the pending `InputFrame` and stamps it with the tick number.
2. The scheduler runs every system. Systems in the same stage run in parallel.
3. The command buffers are applied. The entities that systems asked to create or destroy change here, after the last stage.

The renderer keeps the draw lists of the last two ticks and interpolates between them. The simulation never sees the frame rate.

## Core

- Math. Every `sin`, `cos`, `sqrt` and similar call goes through `strata::core::math`. The layering script fails on a direct call anywhere else. This keeps floating-point results in one place.
- Allocators. A linear arena, a scratch arena per worker, a fixed-size pool, and a chunk allocator that hands out 16 KiB chunks from slabs.
- Containers. `FixedVector`, `SlotMap` and a `HashMap` that keeps its entries in a dense vector in insertion order. Its iteration order depends only on the sequence of operations, never on addresses.
- Random numbers. `Pcg32` is PCG-XSH-RR 64/32. `Pcg32::for_entity(seed, system_id, entity_id)` gives each entity its own stream, so the result does not depend on which thread draws first.
- Hashing is XXH3 64-bit.
- Assertions are active in every build type, release included.

## Jobs

`ThreadPool(n)` means n threads doing work in total. The calling thread is one of them, so `n = 1` starts no thread and runs everything inline.

`parallel_for(range, grain, body)` splits the range recursively. The split points depend only on the range and the grain, never on the thread count or on timing. Which worker runs a leaf is not deterministic, but the leaf boundaries and the leaf indices are. Any result that must be deterministic is written to a slot per leaf and combined in leaf order on one thread. The determinism rules build on this ([DETERMINISM.md](DETERMINISM.md)).

Each worker has a Chase-Lev deque, in the form Lê, Pop, Cohen and Zappa Nardelli published in 2013 for weak memory models. I replaced the standalone fences with sequentially consistent operations at the same points. On arm64 that costs nothing, and ThreadSanitizer can check every ordering.

A thread with nothing to do pops its own deque, then tries to steal, then spins for a short time and then parks. The parking protocol is an event count: either the pusher sees the sleeper or the sleeper sees the task, so no wake-up is lost. A thread that waits for a join runs other tasks while it waits. So nested `parallel_for` calls can't deadlock.

There are no detached tasks. A `TaskGroup` waits in its destructor.

The stress tests run under ThreadSanitizer with 1, 2, 8 and 14 threads. For the overhead, I summed 2^20 floats with a grain of 1024 on my machine: 421 microseconds on 1 thread, 60 on 10 and 57 on 14.

## ECS

### Storage

An entity is a 32-bit index and a 32-bit generation. Freed indices are reused last in, first out, so the indices an entity gets depend only on the order of creates and destroys.

A component is plain data. It gets a numeric id in registration order, never from an address or from `typeid`. The state hash and the snapshots read component bytes directly, so a component must not have padding bytes or pointers. A concept checks this at compile time and rejects such a type.

An archetype is the set of entities with the same component types. Its storage is a list of 16 KiB chunks. Each chunk is a structure of arrays: one column for the entity ids and one column per component. Only the last chunk of an archetype can be partly full. Removing a row moves the last row into the hole.

Every chunk column records the version of its last write. A query can ask for the chunks that changed, and the dirty-chunk snapshots use the same numbers.

### Queries and systems

A query lists what it reads and writes, for example `Query<Write<Velocity>, Without<Resting>>`. Reading a component that the query did not declare, or writing one declared as `Read`, is a compile error.

A system is a function with queries and resources as parameters. The scheduler reads those declarations and builds stages. Two systems conflict when one writes a component or a resource that the other reads or writes. A system goes one stage after the last earlier system it conflicts with. So conflicting systems always run in registration order, and the result is the same as running all systems one after another. The stage layout depends only on registration order and the declarations.

Inside a system a loop over the chunks can run in parallel. `reduce_chunks` stores one partial result per chunk and folds them in chunk order. `collect_chunks` keeps one output list per chunk and appends them in chunk order. So a sum of floats or a list of spawned items comes out the same with any thread count.

### Structural changes

Creating and destroying entities, and adding and removing components, go through command buffers. Each thread has its own buffer. Every command carries a key: system index, loop number, archetype, chunk and row. At the end of the tick all commands are sorted by that key and applied. New entity indices are allocated only then, so they follow the key order and not the order in which the threads recorded them.

### State hash

`World::state_hash()` is XXH3 over the seed, the tick, the entity table, the live bytes of every chunk column in archetype creation order, and the resources. No pointer, capacity or change version goes into it. Every determinism check compares this value.

### Snapshots

`SnapshotRing` holds the last N snapshots of a world. All its memory is allocated when the ring is built.

- A full snapshot copies every chunk column.
- A dirty snapshot copies only the columns whose version changed since the previous snapshot. For the rest it references the block that the previous snapshot already holds. Blocks are immutable and reference counted.

A restore copies the columns, the entity table and the resources back. It also removes the archetypes that were created after the snapshot and restores the scheduler's run versions. After a restore the state hash equals the hash recorded at that tick, and stepping forward gives the original hash stream again at any thread count.

On W2 with 50,000 entities and one thread, a full snapshot copies 3.0 MB in a median of 0.081 ms. A dirty snapshot copies 1.4 MB in 0.039 ms even when every chunk changes, because some columns never change. The full numbers are in [EVALUATION.md](EVALUATION.md).

## Physics

Bodies are circles and axis-aligned boxes. They don't rotate. One tick has four systems:

1. Gather. Dynamic bodies are copied in parallel into dense arrays, gravity is added, and the uniform grid is built with a stable counting sort.
2. Contacts. The items of each grid cell are ordered by a stable id. The narrow phase runs in parallel over the cells and tests each pair exactly once. The per-leaf buffers are joined in cell order, so the contact list is the same with any thread count and the whole list is never sorted.
3. Solve. This step is sequential: warm start, 8 sequential-impulse iterations, semi-implicit Euler integration, then 3 position iterations.
4. Write back, in parallel.

The warm-start impulses are stored in a component. So the hash, the snapshots and a restore cover the solver state without any physics-specific code.

The object-oriented and EnTT baselines call the same physics kernels on the same arrays. The three architectures differ only in how they store and iterate bodies.

## Rollback session

A session runs two peers in one process. Each peer has its own world, scheduler and snapshot ring.

- Each peer keeps one input queue per player. For a tick with no confirmed remote input it predicts the last known one.
- When a remote input arrives and differs from the prediction, the peer restores the snapshot of the earliest wrong tick and simulates forward again with the corrected inputs. That is at most one rollback per frame.
- The ring holds one snapshot more than the rollback window. By default a peer stalls before it would run further ahead than the window.
- The peers exchange state hashes at checkpoint ticks. A difference is reported as a desync.

The transport is an interface with three calls. The implementation in the project is a virtual network inside the process, with latency, jitter, loss and reordering. Each link has its own seeded `Pcg32`, and the network time is the frame counter. So a whole session is reproducible from its settings and seed, and `strata rollback-test` runs it without a window. A real UDP transport is not implemented.

## Renderer and editor

All drawing goes through one path on the main thread: a draw list and a camera become a sprite batch, and the batch is submitted to an SFML render target. The editor viewport, the headless frame dump and the UI capture tests use the same code.

The texture atlas is generated from code, so the project ships no third-party art. Sprites are batched per layer, and the layers have a fixed drawing order, so nothing is sorted per frame. A scene is one draw call, or at most three when it has additive glow items.

In headless mode the scene is rendered into an off-screen texture and written to a PNG. Commands that don't draw never create an OpenGL context, and a test checks that.

Strata Studio is a docked Dear ImGui editor. Its panels are Viewport, Console, Statistics, Scene Launcher, Entity Inspector, Archetype Browser, Benchmark Runner, Schedule Graph, Job Timeline, Replay Scrubber, Determinism Monitor, Snapshot Inspector, Physics Debug and Network Simulator. `strata capture-ui` renders the editor to a PNG without a window, and the tests compare each panel against a stored image.
