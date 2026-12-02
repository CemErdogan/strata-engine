#pragma once

#include <cstdint>

#include "editor_model.h"
#include "strata/ecs/reflection.h"

namespace strata::studio {

class EntityInspectorPanel {
public:
    void draw(bool* open, EditorModel& model);

private:
    void draw_selection_picker(EditorModel& model);
    void draw_components(EditorModel& model);
    void draw_component(EditorModel& model, ecs::ComponentId component, const ecs::ComponentReflection& reflection);

    std::uint32_t index_field_ = 0;
};

}
