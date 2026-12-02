#pragma once

#include <vector>

#include "editor_model.h"

namespace strata::studio {

class StatisticsPanel {
public:
    void draw(bool* open, const EditorModel& model);

private:
    void draw_readouts(const EditorModel& model);
    void draw_series(const char* id, const char* title, const core::SampleWindow& window, float height);

    std::vector<float> scratch_;
};

}
