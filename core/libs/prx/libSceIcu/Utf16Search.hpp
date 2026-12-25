#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstddef>
#include <cstdint>

namespace Icu {
inline constexpr std::size_t GuestChunkUnits = 0x800;
void MoveGuestUnits(char16_t* destination, const char16_t* source, std::size_t count, const char* function);
void StoreGuestUnits(char16_t* destination, const char16_t* units, std::size_t count, const char* function);

class GuestUnitReader {
public:
    GuestUnitReader(const char16_t* base, const char* function);
    char16_t operator[](std::size_t index);
    std::int32_t Length();

private:
    std::uintptr_t base;
    const char* function;
    std::uintptr_t first = 0;
    std::uintptr_t last = 0;
    std::size_t span = 0x40;
    unsigned char window[0x1000];
};
} // namespace Icu

extern "C" {
char16_t* APS5_VABI u_memmove_nid_postfix(char16_t*, const char16_t*, std::int32_t);
char16_t* APS5_VABI u_memset_nid_postfix(char16_t*, char16_t, std::int32_t);
char16_t* APS5_VABI u_memchr_nid_postfix(const char16_t*, char16_t, std::int32_t);
char16_t* APS5_VABI u_memrchr_nid_postfix(const char16_t*, char16_t, std::int32_t);
char16_t* APS5_VABI u_strchr_nid_postfix(const char16_t*, char16_t);
char16_t* APS5_VABI u_strrchr_nid_postfix(const char16_t*, char16_t);
char16_t* APS5_VABI u_strFindFirst_nid_postfix(const char16_t*, std::int32_t, const char16_t*, std::int32_t);
char16_t* APS5_VABI u_strFindLast_nid_postfix(const char16_t*, std::int32_t, const char16_t*, std::int32_t);
std::int32_t APS5_VABI u_strcmpCodePointOrder_nid_postfix(const char16_t*, const char16_t*);
std::int32_t APS5_VABI u_strncmpCodePointOrder_nid_postfix(const char16_t*, const char16_t*, std::int32_t);
}
