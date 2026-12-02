#pragma once

#include "editor_model.h"

namespace strata::studio {

class SnapshotInspectorPanel {
public:
    void draw(bool* open, EditorModel& model);
};

}
