strata_add_module(samples ENGINE SOURCES src/module_name.cpp src/scenes.cpp src/swarm_garden.cpp src/rubble_towers.cpp src/echo_arena.cpp src/block_city.cpp src/block_flow.cpp src/block_script.cpp src/block_draw.cpp src/last_block.cpp PUBLIC_DEPS strata::sim strata::net)
add_subdirectory(presentation)
