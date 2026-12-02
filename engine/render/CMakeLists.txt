strata_add_module(render SOURCES src/module_name.cpp src/frame_target.cpp src/png_writer.cpp src/camera.cpp
                  src/scene_renderer.cpp src/entity_picking.cpp src/debug_overlay.cpp src/atlas.cpp
                  src/sprite_geometry.cpp src/world_grid.cpp src/interpolation.cpp src/draw_history.cpp
    PUBLIC_DEPS strata::net PRIVATE_DEPS SFML::Graphics stb::image_write)
target_compile_definitions(strata_render PRIVATE GL_SILENCE_DEPRECATION)
