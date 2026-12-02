#pragma once

#include <cstdint>
#include <optional>

#include "editor_model.h"
#include "schedule_model.h"

namespace strata::studio {

class ScheduleGraphPanel {
public:
    void draw(bool* open, const EditorModel& model);

private:
    void draw_graph(const ScheduleView& view);
    void draw_conflict_table(const ScheduleView& view);

    std::optional<std::uint32_t> selected_;
};

}
