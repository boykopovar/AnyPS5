#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace {

constexpr std::size_t Unbounded = std::numeric_limits<std::size_t>::max();

struct SourceSpan {
    std::size_t units;
    bool terminated;
};

SourceSpan Measure(const char16_t* source, std::size_t limit, const char* function) {
    Icu::GuestUnitReader text(source, function);
    std::size_t units = 0;
    while (units < limit) {
        if (text[units++] == 0) return {units, true};
    }
    return {units, false};
}

void CopyUnits(char16_t* destination, const char16_t* source, std::size_t count, const char* function) {
    Icu::GuestUnitReader text(source, function);
    char16_t chunk[Icu::GuestChunkUnits];
    for (std::size_t done = 0; done < count;) {
        const auto units = (std::min)(count - done, Icu::GuestChunkUnits);
        for (std::size_t index = 0; index < units; ++index) chunk[index] = text[done + index];
        Icu::StoreGuestUnits(destination + done, chunk, units, function);
        done += units;
    }
}

std::size_t End(const char16_t* destination, const char* function) {
    Icu::GuestUnitReader text(destination, function);
    std::size_t end = 0;
    while (text[end] != 0) ++end;
    return end;
}

} // namespace

extern "C" {

char16_t* APS5_VABI u_strcpy_nid_postfix(char16_t* destination, const char16_t* source) {
    const auto span = Measure(source, Unbounded, __func__);
    CopyUnits(destination, source, span.units, __func__);
    return destination;
}

char16_t* APS5_VABI u_strncpy_nid_postfix(char16_t* destination, const char16_t* source, std::int32_t count) {
    if (count <= 0) return destination;
    const auto span = Measure(source, static_cast<std::size_t>(count), __func__);
    CopyUnits(destination, source, span.units, __func__);
    return destination;
}

char16_t* APS5_VABI u_strcat_nid_postfix(char16_t* destination, const char16_t* source) {
    const auto end = End(destination, __func__);
    const auto span = Measure(source, Unbounded, __func__);
    CopyUnits(destination + end, source, span.units, __func__);
    return destination;
}

char16_t* APS5_VABI u_strncat_nid_postfix(char16_t* destination, const char16_t* source, std::int32_t count) {
    if (count <= 0) return destination;
    const auto end = End(destination, __func__);
    const auto span = Measure(source, static_cast<std::size_t>(count), __func__);
    CopyUnits(destination + end, source, span.units, __func__);
    if (!span.terminated) {
        constexpr char16_t terminator = 0;
        Icu::StoreGuestUnits(destination + end + span.units, &terminator, 1, __func__);
    }
    return destination;
}

char16_t* APS5_VABI u_memcpy_nid_postfix(char16_t* destination, const char16_t* source, std::int32_t count) {
    if (count > 0) {
        if (!destination || !source) GuestFault_nid_no_patch(__func__);
        Icu::MoveGuestUnits(destination, source, static_cast<std::size_t>(count), __func__);
    }
    return destination;
}

}
