#pragma once

#include "strata/ecs/component.h"

namespace strata::ecs {

struct ComponentValue {
    ComponentId id = invalid_type_id;
    const void* bytes = nullptr;
};

}
