strata_add_module(ecs ENGINE
    SOURCES src/module_name.cpp src/type_registry.cpp src/entity_table.cpp src/resource_store.cpp
            src/command_buffer.cpp src/reflection.cpp src/archetype.cpp src/world.cpp src/world_hash.cpp src/scheduler.cpp src/schedule_layout.cpp src/tick_timing.cpp src/snapshot_block_pool.cpp src/snapshot_ring.cpp
    PUBLIC_DEPS strata::jobs)
