#pragma once

#include <vector>

#include "editor_model.h"

namespace strata::studio {

class NetworkSimulatorPanel {
public:
    void draw(bool* open, EditorModel& model);

private:
    void draw_session_controls(EditorModel& model);
    void draw_conditions(EditorModel& model);
    void draw_input_controls(EditorModel& model);
    void draw_verdict(const NetworkReadout& readout);
    void draw_counters(const NetworkReadout& readout);
    void draw_peer_table(const NetworkReadout& readout);
    void draw_plots(const EditorModel& model, const NetworkReadout& readout);
    void read_keyboard(NetworkModel& network);

    std::vector<float> peer_series_[2];
    std::vector<float> frame_axis_;
};

}
