#include "strata/core/mat3.h"

namespace strata::core {

std::optional<Mat3> mat3_inverse(const Mat3& a) noexcept {
    const float determinant = mat3_determinant(a);
    if (determinant == 0.0F) {
        return std::nullopt;
    }
    const float inverse_determinant = 1.0F / determinant;
    Mat3 result;
    result.m[0][0] = (a.m[1][1] * a.m[2][2] - a.m[1][2] * a.m[2][1]) * inverse_determinant;
    result.m[0][1] = (a.m[0][2] * a.m[2][1] - a.m[0][1] * a.m[2][2]) * inverse_determinant;
    result.m[0][2] = (a.m[0][1] * a.m[1][2] - a.m[0][2] * a.m[1][1]) * inverse_determinant;
    result.m[1][0] = (a.m[1][2] * a.m[2][0] - a.m[1][0] * a.m[2][2]) * inverse_determinant;
    result.m[1][1] = (a.m[0][0] * a.m[2][2] - a.m[0][2] * a.m[2][0]) * inverse_determinant;
    result.m[1][2] = (a.m[0][2] * a.m[1][0] - a.m[0][0] * a.m[1][2]) * inverse_determinant;
    result.m[2][0] = (a.m[1][0] * a.m[2][1] - a.m[1][1] * a.m[2][0]) * inverse_determinant;
    result.m[2][1] = (a.m[0][1] * a.m[2][0] - a.m[0][0] * a.m[2][1]) * inverse_determinant;
    result.m[2][2] = (a.m[0][0] * a.m[1][1] - a.m[0][1] * a.m[1][0]) * inverse_determinant;
    return result;
}

}
