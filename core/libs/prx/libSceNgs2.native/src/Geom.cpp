#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

#include "prx/libc/include/General.hpp"
#include "Ngs2Internal.hpp"

static constexpr float DEFAULT_SOUND_SPEED = 340.29f;

namespace {

using Vector = std::array<double, 3>;

Vector ReadVector(const Ngs2GeomVector& value) {
    if (!std::isfinite(value.x) || !std::isfinite(value.y) || !std::isfinite(value.z)) APS5_INVALID_ARG_EX;
    return {value.x, value.y, value.z};
}

double Dot(const Vector& left, const Vector& right) {
    return left[0] * right[0] + left[1] * right[1] + left[2] * right[2];
}

Vector Cross(const Vector& left, const Vector& right) {
    return {left[1] * right[2] - left[2] * right[1], left[2] * right[0] - left[0] * right[2], left[0] * right[1] - left[1] * right[0]};
}

Vector Unit(Vector value) {
    const double length = std::hypot(value[0], value[1], value[2]);
    if (!(length > 0.0)) APS5_INVALID_ARG_EX;
    for (auto& component : value) component /= length;
    return value;
}

Vector PerpendicularHint(const Vector& front) {
    return std::abs(front[1]) < 0.9 ? Vector{0.0, 1.0, 0.0} : Vector{1.0, 0.0, 0.0};
}

}

int Ngs2GeomCalcListener(const Ngs2GeomListenerParam* param, Ngs2GeomListenerWork* outWork, std::uint32_t flags) {
    if (param == nullptr) return SCE_NGS2_ERROR_INVALID_GEOM_LISTENER_ADDRESS;
    if (outWork == nullptr) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    if (flags > 1) return SCE_NGS2_ERROR_INVALID_GEOM_FLAG;
    Ngs2GeomListenerParam localParam{};
    if (!ReadGuest(param, localParam)) GuestFault_nid_no_patch(__func__);
    if (!std::isfinite(localParam.sound_speed) || localParam.sound_speed <= 0.0f) APS5_INVALID_ARG_EX;
    const Vector position = ReadVector(localParam.position);
    ReadVector(localParam.velocity);
    const Vector front = Unit(ReadVector(localParam.orient_front));
    Vector up = Unit(ReadVector(localParam.orient_up));
    Vector right = Cross(up, front);
    if (!(std::hypot(right[0], right[1], right[2]) > 0.0)) {
        up = Unit(PerpendicularHint(front));
        right = Cross(up, front);
    }
    right = Unit(right);
    up = Cross(front, right);
    if (flags == 1) for (auto& component : right) component = -component;
    const std::array<Vector, 3> axes{right, up, front};
    Ngs2GeomListenerWork work{};
    for (std::size_t row = 0; row < axes.size(); row++) {
        for (std::size_t column = 0; column < 3; column++) work.matrix[row][column] = static_cast<float>(axes[row][column]);
        const double translation = -Dot(axes[row], position);
        if (std::abs(translation) > std::numeric_limits<float>::max()) APS5_INVALID_ARG_EX;
        work.matrix[row][3] = static_cast<float>(translation);
    }
    work.matrix[3][3] = 1.0f;
    work.velocity = localParam.velocity;
    work.sound_speed = localParam.sound_speed;
    work.coordinate = flags;
    if (!WriteGuest(outWork, work)) GuestFault_nid_no_patch(__func__);
    return SCE_NGS2_OK;
}

int Ngs2GeomResetListenerParam(Ngs2GeomListenerParam* out_listener_param) {
    if (out_listener_param == nullptr) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    Ngs2GeomListenerParam param{};
    param.orient_front = {0.0f, 0.0f, -1.0f};
    param.orient_up = {0.0f, 1.0f, 0.0f};
    param.sound_speed = DEFAULT_SOUND_SPEED;
    if (!GuestCopyOut_nid_no_patch(out_listener_param, &param, offsetof(Ngs2GeomListenerParam, reserved))) GuestFault_nid_no_patch(__func__);
    return SCE_NGS2_OK;
}

int Ngs2GeomResetSourceParam(Ngs2GeomSourceParam* out_source_param) {
    if (out_source_param == nullptr) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    Ngs2GeomSourceParam param{};
    param.cone = {1.0f, 30.0f, 0.2f, 60.0f};
    param.rolloff = {5, 100.0f, 1.0f, 1.0f};
    param.doppler_factor = 1.0f;
    param.fbw_level = 1.0f;
    param.max_level = 1.0f;
    param.radius = 1.0f;
    param.num_speakers = 7;
    param.matrix_format = 8;
    if (!GuestCopyOut_nid_no_patch(out_source_param, &param, offsetof(Ngs2GeomSourceParam, reserved))) GuestFault_nid_no_patch(__func__);
    return SCE_NGS2_OK;
}

int Ngs2GeomApply(const Ngs2GeomListenerWork* listener, const Ngs2GeomSourceParam* source, Ngs2GeomAttribute* out_attrib, std::uint32_t flags) {
    if (listener == nullptr || source == nullptr) APS5_INVALID_ARG_EX;
    if (out_attrib == nullptr) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    (void)flags;
    Ngs2GeomSourceParam localSource{};
    if (!ReadGuest(source, localSource)) GuestFault_nid_no_patch(__func__);
    Ngs2GeomAttribute attrib{};
    attrib.pitch_ratio = 1.0f;
    attrib.a3d_attrib.position = localSource.position;
    attrib.a3d_attrib.volume = std::max(localSource.min_level, localSource.max_level);
    const std::uint32_t channels = std::min(localSource.matrix_format == 0u ? 2u : localSource.matrix_format, 8u);
    const float level = localSource.max_level > 0.0f ? localSource.max_level : 1.0f;
    for (std::uint32_t channel = 0; channel < channels; channel++) {
        attrib.level[static_cast<std::size_t>(channel) * 8 + channel] = level;
    }
    if (!WriteGuest(out_attrib, attrib)) GuestFault_nid_no_patch(__func__);
    return SCE_NGS2_OK;
}
