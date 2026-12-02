#pragma once

#include <string>

#include "asset_paths.h"
#include "strata/studio/editor_look.h"

namespace strata::studio {

bool configure_imgui(const char* ini_path, EditorLook look = default_editor_look);
void destroy_plot_context();

}
