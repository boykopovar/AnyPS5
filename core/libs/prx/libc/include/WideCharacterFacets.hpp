#pragma once

#include "prx/libc/include/GuestLocale.hpp"
#include "SceTypes.hpp"
#include <cstddef>
#include <cstdint>

inline constexpr std::size_t kWideCtypeVtableSlots = 18;
inline constexpr std::size_t kWideCodecvtVtableSlots = 13;
static_assert(kWideCtypeVtableSlots * sizeof(std::uintptr_t) == 2 * sizeof(std::uintptr_t) + sizeof(GuestLocale::WideCtypeVtable));
static_assert(kWideCodecvtVtableSlots * sizeof(std::uintptr_t) == 2 * sizeof(std::uintptr_t) + sizeof(GuestLocale::CodecvtVtable));

extern "C" {

extern std::uintptr_t _ZTVSt5ctypeIwE_nid_postfix[kWideCtypeVtableSlots];
extern std::uintptr_t _ZTVSt7codecvtIwc9_MbstatetE_nid_postfix[kWideCodecvtVtableSlots];

bool APS5_VABI LibcWideCtypeIs_nid_no_patch(const GuestLocale::Facet* self, short mask, char16_t character);
const char16_t* APS5_VABI LibcWideCtypeIsRange_nid_no_patch(const GuestLocale::Facet* self, const char16_t* first, const char16_t* last, short* destination);
const char16_t* APS5_VABI LibcWideCtypeScanIs_nid_no_patch(const GuestLocale::Facet* self, short mask, const char16_t* first, const char16_t* last);
const char16_t* APS5_VABI LibcWideCtypeScanNot_nid_no_patch(const GuestLocale::Facet* self, short mask, const char16_t* first, const char16_t* last);
char16_t APS5_VABI LibcWideCtypeToupper_nid_no_patch(const GuestLocale::Facet* self, char16_t character);
const char16_t* APS5_VABI LibcWideCtypeToupperRange_nid_no_patch(const GuestLocale::Facet* self, char16_t* first, const char16_t* last);
std::uint16_t APS5_VABI LibcWideCtypeTolower_nid_no_patch(const GuestLocale::Facet* self, std::uint16_t character);
const std::uint16_t* APS5_VABI LibcWideCtypeTolowerRange_nid_no_patch(const GuestLocale::Facet* self, std::uint16_t* first, const std::uint16_t* last);
std::uint16_t APS5_VABI LibcWideCtypeWiden_nid_no_patch(const GuestLocale::Facet* self, char character);
const char* APS5_VABI LibcWideCtypeWidenRange_nid_no_patch(const GuestLocale::Facet* self, const char* first, const char* last, std::uint16_t* destination);
char APS5_VABI LibcWideCtypeNarrow_nid_no_patch(const GuestLocale::Facet* self, std::uint16_t character, char fallback);
const std::uint16_t* APS5_VABI LibcWideCtypeNarrowRange_nid_no_patch(const GuestLocale::Facet* self, const std::uint16_t* first, const std::uint16_t* last, char fallback, char* destination);
int APS5_VABI LibcWideCodecvtIn_nid_no_patch(const void* self, void* state, const char* first1, const char* last1, const char** next1, char16_t* first2, char16_t* last2, char16_t** next2);
int APS5_VABI LibcWideCodecvtOut_nid_no_patch(const void* self, void* state, const char16_t* first1, const char16_t* last1, const char16_t** next1, char* first2, char* last2, char** next2);
int APS5_VABI LibcWideCodecvtUnshift_nid_no_patch(const void* self, void* state, char* first2, char* last2, char** next2);
int APS5_VABI LibcWideCodecvtLength_nid_no_patch(const void* self, void* state, const char* first1, const char* last1, std::size_t count);

}
