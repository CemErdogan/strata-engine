#include "commands.h"

#include "strata/samples/scenes.h"
#include "strata/sim/scene_registry.h"

namespace strata::app {

sim::SceneCatalog make_scene_catalog() {
    sim::SceneCatalog catalog(sim::builtin_scenes());
    catalog.append(samples::scenes());
    return catalog;
}

}
