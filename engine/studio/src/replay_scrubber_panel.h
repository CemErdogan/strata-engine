#pragma once

#include <cstdint>

#include "editor_model.h"

namespace strata::studio {

class ReplayScrubberPanel {
public:
    void draw(bool* open, EditorModel& model);

private:
    void draw_transport(EditorModel& model, const ReplayView& view);
    void draw_timeline(EditorModel& model, const ReplayView& view);
    void draw_summary(const EditorModel& model, const ReplayView& view);
    void draw_recording(EditorModel& model);

    std::uint64_t jump_target_ = 0;
    bool editing_jump_ = false;
};

}
