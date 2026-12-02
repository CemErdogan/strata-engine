#pragma once

#include <cstddef>
#include <cstdint>

#include "editor_model.h"
#include "timeline_model.h"

namespace strata::studio {

class JobTimelinePanel {
public:
    void draw(bool* open, EditorModel& model);
    bool wants_capture() const noexcept { return shown_ || recording_; }

private:
    void draw_controls(const EditorModel& model, std::size_t frame_count);
    void draw_canvas(const EditorModel& model, const TimelineFrame& frame);
    void fit_view(const TimelineFrame& frame);

    bool shown_ = false;
    bool recording_ = false;
    bool follow_latest_ = true;
    int picked_ = 0;
    bool fit_requested_ = true;
    double view_begin_ns_ = 0.0;
    double view_span_ns_ = 1.0;
};

}
