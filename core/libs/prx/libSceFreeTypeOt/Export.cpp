#include "prx/libSceFreeTypeOt/libSceFreeTypeOt.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include <cerrno>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include "SceTypes.hpp"
#include "prx/libSceFreeTypeOt/include/Calc.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libSceFreeTypeOt/libSceFreeTypeOt.hpp"

namespace {

std::uint64_t Magnitude(std::int64_t value) {
    return value < 0 ? 0 - static_cast<std::uint64_t>(value) : static_cast<std::uint64_t>(value);
}

std::int64_t CheckedMulDiv(std::int64_t a, std::int64_t b, std::int64_t c, bool rounded, const char* function) {
    const std::uint64_t x = Magnitude(a);
    const std::uint64_t y = Magnitude(b);
    const std::uint64_t z = Magnitude(c);
    if (x > 0x7FFFFFFF || y > 0x7FFFFFFF || z > 0x7FFFFFFF || (z == 0 && (x == 0 || y == 0))) {
        NotImplemented_nid_no_patch(function);
    }
    const std::uint64_t quotient = z == 0 ? 0x7FFFFFFF : (x * y + (rounded ? z >> 1 : 0)) / z;
    if (quotient > 0xFFFFFFFF) {
        NotImplemented_nid_no_patch(function);
    }
    const auto result = static_cast<std::int64_t>(quotient);
    return ((a < 0) != (b < 0)) != (c < 0) ? -result : result;
}

std::int64_t ScaledDivisor(std::int64_t scaling, const char* function) {
    if (scaling > std::numeric_limits<std::int64_t>::max() / 0x10000 || scaling < std::numeric_limits<std::int64_t>::min() / 0x10000) {
        NotImplemented_nid_no_patch(function);
    }
    return scaling * 0x10000;
}

std::int64_t ScaledSum(std::int64_t a, std::int64_t b, std::int64_t c, std::int64_t d, std::int64_t divisor, const char* function) {
    return CheckedMulDiv(a, b, divisor, true, function) + CheckedMulDiv(c, d, divisor, true, function);
}

std::int32_t IntegerSqrt(std::uint64_t value) {
    std::uint64_t low = 0;
    std::uint64_t high = 0xFFFFFFFF;
    while (low < high) {
        const std::uint64_t mid = (low + high + 1) >> 1;
        if (mid * mid <= value) {
            low = mid;
        } else {
            high = mid - 1;
        }
    }
    return static_cast<std::int32_t>(low);
}

template <typename T>
void ReadGuestValue(T& destination, const T* source) {
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(&destination, source, sizeof(destination));
    errno = savedErrno;
    if (!ok) APS5_INVALID_ARG_EX;
}

std::string ReadGuestCString(const char* source) {
    if (!source) APS5_INVALID_ARG_EX;
    std::string result;
    const auto base = reinterpret_cast<std::uintptr_t>(source);
    std::size_t offset = 0;
    for (;;) {
        if (offset > std::numeric_limits<std::uintptr_t>::max() - base) APS5_INVALID_ARG_EX;
        const auto current = base + offset;
        const std::size_t toPageEnd = 4096u - (current % 4096u);
        const std::size_t chunk = toPageEnd < 256u ? toPageEnd : 256u;
        char buffer[256];
        const int savedErrno = errno;
        const bool ok = GuestCopyIn_nid_no_patch(buffer, reinterpret_cast<const void*>(current), chunk);
        errno = savedErrno;
        if (!ok) APS5_INVALID_ARG_EX;
        if (const auto* end = static_cast<const char*>(std::memchr(buffer, '\0', chunk))) {
            result.append(buffer, static_cast<std::size_t>(end - buffer));
            return result;
        }
        result.append(buffer, chunk);
        offset += chunk;
    }
}

}

extern "C" {

int APS5_VABI sceFreeTypeOtUnknown_UD7IFu7ML2U_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("UD7IFu7ML2U", sceFreeTypeOtUnknown_UD7IFu7ML2U_nid_no_patch);

int APS5_VABI sceFreeTypeOtUnknown_2T7lbS_CSzA_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("2T7lbS+CSzA", sceFreeTypeOtUnknown_2T7lbS_CSzA_nid_no_patch);

int APS5_VABI sceFreeTypeOtUnknown_MGEIQsujKaY_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("MGEIQsujKaY", sceFreeTypeOtUnknown_MGEIQsujKaY_nid_no_patch);

int APS5_VABI sceFreeTypeOtUnknown_mkmgcRnAJog_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("mkmgcRnAJog", sceFreeTypeOtUnknown_mkmgcRnAJog_nid_no_patch);

int APS5_VABI sceFreeTypeOtUnknown_m18bTUNF_0g_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("m18bTUNF-0g", sceFreeTypeOtUnknown_m18bTUNF_0g_nid_no_patch);

int APS5_VABI sceFreeTypeOtUnknown_vTZ34rw1sfg_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("vTZ34rw1sfg", sceFreeTypeOtUnknown_vTZ34rw1sfg_nid_no_patch);

int APS5_VABI sceFreeTypeOtUnknown_PvCNusrp9xQ_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("PvCNusrp9xQ", sceFreeTypeOtUnknown_PvCNusrp9xQ_nid_no_patch);

int APS5_VABI sceFreeTypeOtUnknown_dlM4ASZdcjk_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("dlM4ASZdcjk", sceFreeTypeOtUnknown_dlM4ASZdcjk_nid_no_patch);

int APS5_VABI sceFreeTypeOtUnknown_Ev3BqJ_U1Fg_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("Ev3BqJ-U1Fg", sceFreeTypeOtUnknown_Ev3BqJ_U1Fg_nid_no_patch);

int APS5_VABI sceFreeTypeOtUnknown_ZhtAXOoLNyo_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("ZhtAXOoLNyo", sceFreeTypeOtUnknown_ZhtAXOoLNyo_nid_no_patch);

void APS5_VABI sceFreeTypeOtGlyphGetCBox_nid_no_patch(FreeType::GuestGlyphRec* glyph, std::uint32_t mode, FreeType::GuestBBox* box) {
    FreeTypeGlyphGetCBox_nid_no_patch(glyph, mode, box);
}
APS5_EXPORT("avLzN0tTxLI", sceFreeTypeOtGlyphGetCBox_nid_no_patch);

int APS5_VABI FT_Glyph_Stroke_nid_postfix(FreeType::GuestGlyphRec** glyph, void* stroker, std::uint8_t destroy) {
    return FreeType::FreeTypeGlyphMutationStrokeHost_nid_no_patch(glyph, stroker, destroy, __func__);
}

int APS5_VABI sceFreeTypeOtGlyphStrokeBorder_nid_no_patch(FreeType::GuestGlyphRec** glyph, void* stroker, std::uint8_t inside, std::uint8_t destroy) {
    return FreeType::FreeTypeGlyphMutationStrokeBorderHost_nid_no_patch(glyph, stroker, inside, destroy, __func__);
}
APS5_EXPORT("BBRhYfYBDgU", sceFreeTypeOtGlyphStrokeBorder_nid_no_patch);

int APS5_VABI sceFreeTypeOtGlyphToBitmap_nid_no_patch(FreeType::GuestGlyphRec** glyph, std::int32_t renderMode, const FreeType::GuestVector* origin,
                                                       std::uint8_t destroy) {
    return FreeType::FreeTypeGlyphMutationToBitmapHost_nid_no_patch(glyph, renderMode, origin, destroy, __func__);
}
APS5_EXPORT("c1nbr8oSWlg", sceFreeTypeOtGlyphToBitmap_nid_no_patch);

int APS5_VABI sceFreeTypeOtGlyphTransform_nid_no_patch(FreeType::GuestGlyphRec* glyph, const FreeType::GuestMatrix* matrix,
                                                       const FreeType::GuestVector* delta) {
    return FreeType::FreeTypeGlyphMutationTransformHost_nid_no_patch(glyph, matrix, delta, __func__);
}
APS5_EXPORT("AVEEb57HhUw", sceFreeTypeOtGlyphTransform_nid_no_patch);

int APS5_VABI sceFreeTypeOtLibrarySetLcdFilter_nid_no_patch() {
    return 7;
}
APS5_EXPORT("VW4GD-TaIUc", sceFreeTypeOtLibrarySetLcdFilter_nid_no_patch);

int APS5_VABI sceFreeTypeOtLibrarySetLcdFilterWeights_nid_no_patch() {
    return 7;
}
APS5_EXPORT("GiuNQjoj4fs", sceFreeTypeOtLibrarySetLcdFilterWeights_nid_no_patch);

int APS5_VABI sceFreeTypeOtUnknown_4LY5pyZ5IQk_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("4LY5pyZ5IQk", sceFreeTypeOtUnknown_4LY5pyZ5IQk_nid_no_patch);

int APS5_VABI sceFreeTypeOtNewLibrary_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("yrtsLmTfa48", sceFreeTypeOtNewLibrary_nid_no_patch);

int APS5_VABI sceFreeTypeOtUnknown_C_PpdS5zris_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("C-PpdS5zris", sceFreeTypeOtUnknown_C_PpdS5zris_nid_no_patch);

int APS5_VABI sceFreeTypeOtUnknown_g8eLxL9VAhU_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("g8eLxL9VAhU", sceFreeTypeOtUnknown_g8eLxL9VAhU_nid_no_patch);

int APS5_VABI sceFreeTypeOtOutlineGetBitmap_nid_no_patch(FreeType::GuestLibrary* library, FreeType::GuestOutline* outline,
                                                       const FreeType::GuestBitmap* bitmap) {
    return FreeTypeOutlineGetBitmap_nid_no_patch(library, outline, bitmap);
}
APS5_EXPORT("4RRjK-Wd1lU", sceFreeTypeOtOutlineGetBitmap_nid_no_patch);

int APS5_VABI sceFreeTypeOtUnknown_qAPXM5DN62Q_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("qAPXM5DN62Q", sceFreeTypeOtUnknown_qAPXM5DN62Q_nid_no_patch);

int APS5_VABI FT_Render_Glyph_Internal_nid_postfix(FreeType::GuestLibrary* library, FreeType::GuestGlyphSlotRec* slot, std::int32_t renderMode) {
    if (!library || !slot) NotImplemented_nid_no_patch(__func__);
    const auto libraryAddress = reinterpret_cast<std::uintptr_t>(library);
    if (libraryAddress % alignof(FreeType::GuestLibrary) != 0 ||
        sizeof(FreeType::GuestLibrary) > std::numeric_limits<std::uintptr_t>::max() - libraryAddress) {
        NotImplemented_nid_no_patch(__func__);
    }
    FreeType::GuestGlyphSlotRec guestSlot{};
    FT_Library hostLibrary = nullptr;
    {
        const int savedErrno = errno;
        const bool copiedSlot = GuestCopyIn_nid_no_patch(&guestSlot, slot, sizeof(guestSlot));
        const bool copiedLib = GuestCopyIn_nid_no_patch(&hostLibrary, &library->host, sizeof(hostLibrary));
        errno = savedErrno;
        if (!copiedSlot || !copiedLib) NotImplemented_nid_no_patch(__func__);
    }
    if (!hostLibrary || !guestSlot.face || guestSlot.library != library) NotImplemented_nid_no_patch(__func__);
    bool owned = false;
    for (const auto& face : library->faces) owned = owned || &face->slot == slot;
    if (!owned) NotImplemented_nid_no_patch(__func__);
    return FT_Render_Glyph_nid_postfix(slot, renderMode);
}

int APS5_VABI FT_Set_Debug_Hook_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceFreeTypeOtSetMMBlendCoordinates_nid_no_patch(FreeType::GuestFaceRec* face, std::uint32_t count, const std::int64_t* coordinates) {
    return FreeTypeSetMMBlendCoordinates_nid_no_patch(face, count, coordinates);
}
APS5_EXPORT("zetC8Tp1S8w", sceFreeTypeOtSetMMBlendCoordinates_nid_no_patch);

int APS5_VABI sceFreeTypeOtSetMMDesignCoordinates_nid_no_patch(FreeType::GuestFaceRec* face, std::uint32_t count, const std::int64_t* coordinates) {
    return FreeTypeSetMMDesignCoordinates_nid_no_patch(face, count, coordinates);
}
APS5_EXPORT("DAmwG6U7YIc", sceFreeTypeOtSetMMDesignCoordinates_nid_no_patch);

int APS5_VABI sceFreeTypeOtSetRenderer_nid_no_patch(FreeType::GuestLibrary* library, void* renderer, std::uint32_t count,
                                                   const FreeType::GuestParameter* parameters) {
    return FreeTypeSetRenderer_nid_no_patch(library, renderer, count, parameters);
}
APS5_EXPORT("Yu9oXRVmTTo", sceFreeTypeOtSetRenderer_nid_no_patch);

int APS5_VABI sceFreeTypeOtSetVarBlendCoordinates_nid_no_patch(FreeType::GuestFaceRec* face, std::uint32_t count, const std::int64_t* coordinates) {
    return FreeTypeSetVarBlendCoordinates_nid_no_patch(face, count, coordinates);
}
APS5_EXPORT("ihIHD8BTNxI", sceFreeTypeOtSetVarBlendCoordinates_nid_no_patch);

int APS5_VABI sceFreeTypeOtSetVarDesignCoordinates_nid_no_patch(FreeType::GuestFaceRec* face, std::uint32_t count, const std::int64_t* coordinates) {
    return FreeTypeSetVarDesignCoordinates_nid_no_patch(face, count, coordinates);
}
APS5_EXPORT("yCEJIsjIOO8", sceFreeTypeOtSetVarDesignCoordinates_nid_no_patch);

void APS5_VABI FT_Stroker_ExportForward_nid_no_patch(void* stroker, FreeType::GuestOutline* outline) {
    StrokerExport_nid_no_patch(stroker, outline);
}
APS5_EXPORT("2rcvKZfm5rI", FT_Stroker_ExportForward_nid_no_patch);

int APS5_VABI FT_Trace_Get_Count_nid_no_patch() {
    return 0;
}
APS5_EXPORT("08-mhD-AAds", FT_Trace_Get_Count_nid_no_patch);

const char* APS5_VABI FT_Trace_Get_Name_nid_no_patch(int idx) {
    static_cast<void>(idx);
    return nullptr;
}
APS5_EXPORT("64XMq6sDxUo", FT_Trace_Get_Name_nid_no_patch);

int APS5_VABI sceFreeTypeOtUnknown_4xG87W9dTSg_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("4xG87W9dTSg", sceFreeTypeOtUnknown_4xG87W9dTSg_nid_no_patch);

int APS5_VABI sceFreeTypeOtUnknown_4_SScYDT5Pg_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("4+SScYDT5Pg", sceFreeTypeOtUnknown_4_SScYDT5Pg_nid_no_patch);

int APS5_VABI ft_corner_is_flat_nid_postfix(std::int64_t in_x, std::int64_t in_y, std::int64_t out_x, std::int64_t out_y) {
    const __int128 ax = static_cast<__int128>(in_x) + static_cast<__int128>(out_x);
    const __int128 ay = static_cast<__int128>(in_y) + static_cast<__int128>(out_y);
    const auto hypot = [](__int128 x, __int128 y) -> unsigned __int128 {
        const auto ux = static_cast<unsigned __int128>(x < 0 ? -x : x);
        const auto uy = static_cast<unsigned __int128>(y < 0 ? -y : y);
        return ux > uy ? ux + ((3 * uy) >> 3) : uy + ((3 * ux) >> 3);
    };
    const auto inDist = hypot(in_x, in_y);
    const auto outDist = hypot(out_x, out_y);
    const auto hypotDist = hypot(ax, ay);
    const auto sumDist = inDist + outDist;
    if (sumDist < hypotDist) {
        return 1;
    }
    return (sumDist - hypotDist) < (hypotDist >> 4) ? 1 : 0;
}

int APS5_VABI ft_corner_orientation_nid_postfix(std::int64_t in_x, std::int64_t in_y, std::int64_t out_x, std::int64_t out_y) {
    const auto negate = [](std::int64_t value) { return static_cast<std::int64_t>(0 - static_cast<std::uint64_t>(value)); };
    if (in_y == 0) return static_cast<int>(in_x >= 0 ? out_y : negate(out_y));
    if (in_x == 0) return static_cast<int>(in_y >= 0 ? negate(out_x) : out_x);
    if (out_y == 0) return static_cast<int>(out_x >= 0 ? in_y : negate(in_y));
    if (out_x == 0) return static_cast<int>(out_y >= 0 ? negate(in_x) : in_x);
    const auto delta = static_cast<std::int64_t>(
        static_cast<std::uint64_t>(in_x) * static_cast<std::uint64_t>(out_y) -
        static_cast<std::uint64_t>(in_y) * static_cast<std::uint64_t>(out_x)
    );
    return (delta > 0) - (delta < 0);
}

std::int64_t APS5_VABI FT_MulDiv_No_Round_nid_postfix(std::int64_t a, std::int64_t b, std::int64_t c) {
    return CheckedMulDiv(a, b, c, false, __func__);
}

void APS5_VABI FT_Matrix_Multiply_Scaled_nid_postfix(const FreeType::GuestMatrix* a, FreeType::GuestMatrix* b, std::int64_t scaling) {
    const std::int64_t divisor = ScaledDivisor(scaling, __func__);
    if (!a || !b) {
        return;
    }
    FreeType::GuestMatrix left{};
    FreeType::GuestMatrix right{};
    const int savedErrno = errno;
    const bool readable = GuestCopyIn_nid_no_patch(&left, a, sizeof(left)) &&
                          GuestCopyIn_nid_no_patch(&right, b, sizeof(right));
    errno = savedErrno;
    if (!readable) APS5_INVALID_ARG_EX;
    const FreeType::GuestMatrix product{
        ScaledSum(left.xx, right.xx, left.xy, right.yx, divisor, __func__),
        ScaledSum(left.xx, right.xy, left.xy, right.yy, divisor, __func__),
        ScaledSum(left.yx, right.xx, left.yy, right.yx, divisor, __func__),
        ScaledSum(left.yx, right.xy, left.yy, right.yy, divisor, __func__),
    };
    const int savedWriteErrno = errno;
    const bool written = GuestCopyOut_nid_no_patch(b, &product, sizeof(product));
    errno = savedWriteErrno;
    if (!written) APS5_INVALID_ARG_EX;
}

void APS5_VABI FT_Vector_Transform_Scaled_nid_postfix(FreeType::GuestVector* vector, const FreeType::GuestMatrix* matrix, std::int64_t scaling) {
    const std::int64_t divisor = ScaledDivisor(scaling, __func__);
    if (!vector || !matrix) {
        return;
    }
    FreeType::GuestVector guestVector{};
    FreeType::GuestMatrix guestMatrix{};
    const int readErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&guestVector, vector, sizeof(guestVector)) &&
                        GuestCopyIn_nid_no_patch(&guestMatrix, matrix, sizeof(guestMatrix));
    errno = readErrno;
    if (!copied) {
        return;
    }
    const FreeType::GuestVector transformed{
        ScaledSum(guestVector.x, guestMatrix.xx, guestVector.y, guestMatrix.xy, divisor, __func__),
        ScaledSum(guestVector.x, guestMatrix.yx, guestVector.y, guestMatrix.yy, divisor, __func__),
    };
    const int writeErrno = errno;
    GuestCopyOut_nid_no_patch(vector, &transformed, sizeof(transformed));
    errno = writeErrno;
}

[[noreturn]] void APS5_VABI ft_validator_error_nid_postfix(void* validator, std::int32_t error) {
    constexpr std::uintptr_t ErrorOffset = 20;
    constexpr std::uintptr_t JumpBufferOffset = 24;
    std::uint64_t jumpBuffer[12];
    const auto address = reinterpret_cast<std::uintptr_t>(validator);
    if (!validator || address > std::numeric_limits<std::uintptr_t>::max() - (JumpBufferOffset + sizeof(jumpBuffer) - 1))
        NotImplemented_nid_no_patch(__func__);

    const auto* guestBuffer = reinterpret_cast<const void*>(address + JumpBufferOffset);
    auto* guestError = reinterpret_cast<void*>(address + ErrorOffset);
    if (!GuestCopyIn_nid_no_patch(jumpBuffer, guestBuffer, sizeof(jumpBuffer)) ||
        !GuestCopyOut_nid_no_patch(guestError, &error, sizeof(error))) NotImplemented_nid_no_patch(__func__);
    longjmp_nid_postfix(jumpBuffer, 1);
}

std::int32_t APS5_VABI FT_SqrtFixed_nid_postfix(std::int32_t x) {
    return x > 0 ? IntegerSqrt(static_cast<std::uint64_t>(x) << 16) : 0;
}

std::int32_t APS5_VABI FT_Sqrt32_nid_postfix(std::int32_t x) {
    return IntegerSqrt(static_cast<std::uint32_t>(x));
}

std::uint32_t APS5_VABI ft_highpow2_nid_postfix(std::uint32_t value) {
    return std::bit_floor(value);
}

void APS5_VABI ft_synthesize_vertical_metrics_nid_postfix(FreeType::GuestGlyphMetrics* metrics, std::int64_t advance) {
    if (!metrics) {
        return;
    }
    FreeType::GuestGlyphMetrics guestMetrics{};
    const int readErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&guestMetrics, metrics, sizeof(guestMetrics));
    errno = readErrno;
    if (!copied) {
        return;
    }
    std::int64_t height = guestMetrics.height;
    if (guestMetrics.horiBearingY < 0) {
        if (height < guestMetrics.horiBearingY) {
            height = guestMetrics.horiBearingY;
        }
    } else if (guestMetrics.horiBearingY > 0) {
        height -= guestMetrics.horiBearingY;
    }
    if (!advance) {
        advance = height * 12 / 10;
    }
    guestMetrics.vertBearingX = guestMetrics.horiBearingX - guestMetrics.horiAdvance / 2;
    guestMetrics.vertBearingY = (advance - height) / 2;
    guestMetrics.vertAdvance = advance;
    const int writeErrno = errno;
    GuestCopyOut_nid_no_patch(metrics, &guestMetrics, sizeof(guestMetrics));
    errno = writeErrno;
}

void* APS5_VABI ft_service_list_lookup_nid_postfix(const GuestServiceDesc* descriptors, const char* service_id) {
    if (!descriptors || !service_id) {
        return nullptr;
    }
    const std::string targetId = ReadGuestCString(service_id);
    const auto base = reinterpret_cast<std::uintptr_t>(descriptors);
    for (std::size_t index = 0;; ++index) {
        if (index > (std::numeric_limits<std::uintptr_t>::max() - base) / sizeof(GuestServiceDesc)) APS5_INVALID_ARG_EX;
        GuestServiceDesc entry{};
        ReadGuestValue(entry, reinterpret_cast<const GuestServiceDesc*>(base + index * sizeof(GuestServiceDesc)));
        if (!entry.serv_id) {
            return nullptr;
        }
        if (ReadGuestCString(entry.serv_id) == targetId) {
            return entry.serv_data;
        }
    }
}

void APS5_VABI ft_validator_init_nid_postfix(void* validator, const std::uint8_t* base,
                                           const std::uint8_t* limit, std::int32_t level) {
    struct Fields {
        const std::uint8_t* base;
        const std::uint8_t* limit;
        std::int32_t level;
        std::int32_t error;
    };
    static_assert(sizeof(Fields) == 24 && offsetof(Fields, level) == 16 && offsetof(Fields, error) == 20);
    const Fields fields{base, limit, level, 0};
    if (!GuestCopyOut_nid_no_patch(validator, &fields, sizeof(fields))) NotImplemented_nid_no_patch(__func__);
}

}
