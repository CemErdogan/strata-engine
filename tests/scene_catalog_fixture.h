#pragma once

#include "strata/sim/scene_catalog.h"
#include "strata/sim/scene_registry.h"

namespace strata::tests {

inline const sim::SceneCatalog& builtin_catalog() {
    static const sim::SceneCatalog catalog(sim::builtin_scenes());
    return catalog;
}

}
