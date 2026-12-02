#pragma once

#include "editor_model.h"

namespace strata::studio {

class ArchetypeBrowserPanel {
public:
    void draw(bool* open, const EditorModel& model);
};

}
