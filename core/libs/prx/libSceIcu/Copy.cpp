#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libc/include/General.hpp"
#include <cstddef>
#include <cstdint>
#include <string>

namespace {

std::u16string Terminated(const char16_t* source, std::size_t limit, const char* function) {
    Icu::GuestUnitReader text(source, function);
    std::u16string units;
    while (units.size() < limit) {
        units.push_back(text[units.size()]);
        if (units.back() == 0) break;
    }
    return units;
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
    const auto units = Terminated(source, std::u16string::npos, __func__);
    Icu::StoreGuestUnits(destination, units.data(), units.size(), __func__);
    return destination;
}

char16_t* APS5_VABI u_strncpy_nid_postfix(char16_t* destination, const char16_t* source, std::int32_t count) {
    if (count <= 0) return destination;
    const auto units = Terminated(source, static_cast<std::size_t>(count), __func__);
    Icu::StoreGuestUnits(destination, units.data(), units.size(), __func__);
    return destination;
}

char16_t* APS5_VABI u_strcat_nid_postfix(char16_t* destination, const char16_t* source) {
    const auto end = End(destination, __func__);
    const auto units = Terminated(source, std::u16string::npos, __func__);
    Icu::StoreGuestUnits(destination + end, units.data(), units.size(), __func__);
    return destination;
}

char16_t* APS5_VABI u_strncat_nid_postfix(char16_t* destination, const char16_t* source, std::int32_t count) {
    if (count <= 0) return destination;
    const auto end = End(destination, __func__);
    auto units = Terminated(source, static_cast<std::size_t>(count), __func__);
    if (units.back() != 0) units.push_back(0);
    Icu::StoreGuestUnits(destination + end, units.data(), units.size(), __func__);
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
