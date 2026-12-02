#include "strata/core/angle.h"

namespace strata::core {

float wrap_angle(float radians) noexcept {
    float wrapped = radians;
    if (wrapped >= -pi && wrapped < pi) {
        return wrapped;
    }
    wrapped = wrapped - tau * math::floor(wrapped / tau + 0.5F);
    if (wrapped >= pi) {
        wrapped -= tau;
    }
    if (wrapped < -pi) {
        wrapped += tau;
    }
    return wrapped;
}

float angle_difference(float from, float to) noexcept { return wrap_angle(to - from); }

}
