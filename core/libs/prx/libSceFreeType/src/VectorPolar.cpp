#include "prx/libSceFreeType/include/GuestFreeType.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_TRIGONOMETRY_H

#include <cerrno>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>

using namespace FreeType;

namespace {

FT_Fixed HostValue(std::int64_t value, const char* function) {
    if (value < std::numeric_limits<FT_Fixed>::min() || value > std::numeric_limits<FT_Fixed>::max()) {
        throw std::runtime_error(std::string(function) + ": a value outside the host FT_Fixed range is not implemented");
    }
    return static_cast<FT_Fixed>(value);
}

FT_Angle HostAngle(std::int64_t angle) {
    const auto normalized = NormalizeAngle_nid_no_patch(angle);
    return normalized == 0 && angle != 0 ? FT_ANGLE_2PI : normalized;
}

std::int64_t WideAtan2(std::int64_t x, std::int64_t y) {
    if (y == 0) return x < 0 ? 180ll << 16 : 0ll;
    if (x == 0) return y > 0 ? 90ll << 16 : -(90ll << 16);
    constexpr double radiansPerTurn = 6.283185307179586476925286766559;
    const double angle = std::atan2(static_cast<double>(y), static_cast<double>(x));
    return static_cast<std::int64_t>(std::llround(angle * (360.0 * 65536.0 / radiansPerTurn)));
}

FT_Vector LoadVector(const GuestVector* vector, const char* function) {
    GuestVector value{};
    if (!GuestCopyIn_nid_no_patch(&value, vector, sizeof(value))) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    return {HostValue(value.x, function), HostValue(value.y, function)};
}

void StoreVector(GuestVector* vector, const FT_Vector& value, const char* function) {
    const GuestVector guest{value.x, value.y};
    if (!GuestCopyOut_nid_no_patch(vector, &guest, sizeof(guest))) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
}

bool IsGuestWritable(void* address, std::size_t size) {
    const int saved = errno;
    const GuestArena::HostWrite guard(address, size);
    const bool ok = guard.Open() && GuestWritable_nid_no_patch(address, size);
    errno = saved;
    return ok;
}

}

extern "C" {

std::int64_t APS5_VABI FT_Atan2_nid_postfix(std::int64_t x, std::int64_t y) {
    if (x < std::numeric_limits<std::int32_t>::min() || x > std::numeric_limits<std::int32_t>::max()
        || y < std::numeric_limits<std::int32_t>::min() || y > std::numeric_limits<std::int32_t>::max()) {
        return WideAtan2(x, y);
    }
    const FT_Angle angle = FT_Atan2(static_cast<FT_Fixed>(x), static_cast<FT_Fixed>(y));
    return x < 0 && y == 0 ? FT_ANGLE_PI : angle;
}

std::int64_t APS5_VABI FT_Vector_Length_nid_postfix(const GuestVector* vector) {
    if (!vector) return FT_Vector_Length(nullptr);
    FT_Vector native = LoadVector(vector, __func__);
    return FT_Vector_Length(&native);
}

void APS5_VABI FT_Vector_Rotate_nid_postfix(GuestVector* vector, std::int64_t angle) {
    if (!vector) return;
    FT_Vector native = LoadVector(vector, __func__);
    FT_Vector_Rotate(&native, HostAngle(angle));
    StoreVector(vector, native, __func__);
}

void APS5_VABI FT_Vector_Polarize_nid_postfix(const GuestVector* vector, std::int64_t* length, std::int64_t* angle) {
    if (!vector || !length || !angle) return;
    FT_Vector native = LoadVector(vector, __func__);
    if (native.x == 0 && native.y == 0) return;
    FT_Fixed nativeLength = 0;
    FT_Angle nativeAngle = 0;
    FT_Vector_Polarize(&native, &nativeLength, &nativeAngle);
    const std::int64_t guestLength = nativeLength;
    const std::int64_t guestAngle = nativeAngle;
    if (!IsGuestWritable(length, sizeof(guestLength)) || !IsGuestWritable(angle, sizeof(guestAngle))) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    if (!GuestCopyOut_nid_no_patch(length, &guestLength, sizeof(guestLength)) || !GuestCopyOut_nid_no_patch(angle, &guestAngle, sizeof(guestAngle))) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
}

void APS5_VABI FT_Vector_From_Polar_nid_postfix(GuestVector* vector, std::int64_t length, std::int64_t angle) {
    if (!vector) return;
    FT_Vector native{};
    FT_Vector_From_Polar(&native, HostValue(length, __func__), HostAngle(angle));
    StoreVector(vector, native, __func__);
}

}
