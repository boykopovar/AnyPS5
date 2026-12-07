#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>

namespace {

constexpr std::size_t Unbounded = std::numeric_limits<std::size_t>::max();

struct SourceSpan {
    std::size_t units;
    bool terminated;
};

// GuestUnitReader fills its window from one 4 KiB page at a time, so a page is the unit of guest access here.
constexpr std::uintptr_t PageBytes = 0x1000;

std::size_t UnitsLeftInPage(const char16_t* base, std::size_t index) {
    const auto offset = (reinterpret_cast<std::uintptr_t>(base) + index * sizeof(char16_t)) % PageBytes;
    return (std::max)(std::size_t{1}, static_cast<std::size_t>((PageBytes - offset) / sizeof(char16_t)));
}

// ICU copies one unit at a time: it reads a source unit, stores it, then reads the next. Each run below stays inside
// one source page and one destination page, where access is all allowed or all refused, so reading the run before
// storing it faults on the same access ICU faults on. The copy stops after the terminator or after limit units.
SourceSpan CopyString(char16_t* destination, const char16_t* source, std::size_t limit, const char* function) {
    Icu::GuestUnitReader text(source, function);
    char16_t run[Icu::GuestChunkUnits];
    std::size_t done = 0;
    while (done < limit) {
        const auto units = (std::min)({limit - done, Icu::GuestChunkUnits, UnitsLeftInPage(source, done),
                                       UnitsLeftInPage(destination, done)});
        std::size_t read = 0;
        bool terminated = false;
        while (read < units && !terminated) {
            run[read] = text[done + read];
            terminated = run[read++] == 0;
        }
        Icu::StoreGuestUnits(destination + done, run, read, function);
        done += read;
        if (terminated) return {done, true};
    }
    return {done, false};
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
    CopyString(destination, source, Unbounded, __func__);
    return destination;
}

char16_t* APS5_VABI u_strncpy_nid_postfix(char16_t* destination, const char16_t* source, std::int32_t count) {
    if (count <= 0) return destination;
    CopyString(destination, source, static_cast<std::size_t>(count), __func__);
    return destination;
}

char16_t* APS5_VABI u_strcat_nid_postfix(char16_t* destination, const char16_t* source) {
    const auto end = End(destination, __func__);
    CopyString(destination + end, source, Unbounded, __func__);
    return destination;
}

char16_t* APS5_VABI u_strncat_nid_postfix(char16_t* destination, const char16_t* source, std::int32_t count) {
    if (count <= 0) return destination;
    const auto end = End(destination, __func__);
    const auto span = CopyString(destination + end, source, static_cast<std::size_t>(count), __func__);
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
