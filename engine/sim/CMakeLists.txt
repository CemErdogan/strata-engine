strata_add_module(sim ENGINE
    SOURCES src/module_name.cpp src/scene.cpp src/scene_simulation.cpp src/scene_registry.cpp src/scene_catalog.cpp src/fixed_step_loop.cpp src/particles_scene.cpp
            src/spatial_grid.cpp src/workload.cpp src/strata_workloads.cpp src/flocking_systems.cpp src/swarm_scene.cpp src/recording.cpp src/scene_run.cpp src/bench_runner.cpp
            src/physics_frame.cpp src/physics_layouts.cpp src/physics_systems.cpp src/physics_debug.cpp src/rubble_scene.cpp
            src/player_input.cpp src/arena_scene.cpp src/result_file.cpp
    PUBLIC_DEPS strata::ecs)
