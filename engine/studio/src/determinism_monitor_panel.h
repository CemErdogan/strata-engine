#pragma once

#include "editor_model.h"

namespace strata::studio {

class DeterminismMonitorPanel {
public:
    void draw(bool* open, EditorModel& model);

private:
    void draw_controls(EditorModel& model);
    void draw_readout(const EditorModel& model);
    void draw_strip(const EditorModel& model);
    void draw_recent_table(const EditorModel& model);
};

}
