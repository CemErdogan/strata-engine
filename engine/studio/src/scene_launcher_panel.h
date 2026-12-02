#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "editor_model.h"

namespace strata::studio {

class SceneLauncherPanel {
public:
    void draw(bool* open, EditorModel& model);

private:
    void mirror_model(const EditorModel& model);
    void select_draft_scene(std::size_t index);
    void draw_scene_table();
    void draw_parameters();

    const sim::SceneCatalog* catalog_ = nullptr;
    std::size_t draft_scene_ = 0;
    std::uint64_t draft_seed_ = 0;
    std::uint32_t draft_entities_ = 0;
    std::vector<double> draft_parameters_;
    bool dirty_ = false;
};

}
