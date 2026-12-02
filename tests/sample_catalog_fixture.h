#pragma once

#include "scene_catalog_fixture.h"
#include "strata/samples/scenes.h"

namespace strata::tests {

inline const sim::SceneCatalog& full_catalog() {
    static const sim::SceneCatalog catalog = [] {
        sim::SceneCatalog combined(sim::builtin_scenes());
        combined.append(samples::scenes());
        return combined;
    }();
    return catalog;
}

}
