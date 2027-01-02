// © 2016 and later: Unicode, Inc. and others.
// License & terms of use: http://www.unicode.org/copyright.html
/*
******************************************************************************
* Copyright (C) 1999-2016, International Business Machines Corporation and
* others. All Rights Reserved.
******************************************************************************
*/
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unistr.cpp

#include "prx/libSceIcu/GuestUnicodeString.hpp"
#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <string>

namespace {

icu::UnicodeString ReadString(const void* object, const char* caller) {
    icu::UnicodeString text;
    Icu::ReadGuestUnicodeString_nid_no_patch(text, object, caller);
    return text;
}

std::u16string ReadPattern(const char16_t* pattern, std::int32_t offset, std::int32_t count, std::int32_t limit, const char* caller) {
    auto address = reinterpret_cast<std::uintptr_t>(pattern);
    const auto delta = static_cast<std::int64_t>(offset) * static_cast<std::int64_t>(sizeof(char16_t));
    if (!pattern || (delta < 0 ? address < static_cast<std::uintptr_t>(-delta) : address > UINTPTR_MAX - delta)) NotImplemented_nid_no_patch(caller);
    address += delta;
    const auto units = count < 0 ? static_cast<std::size_t>(limit) + 1 : static_cast<std::size_t>(count);
    std::u16string text;
    while (text.size() < units) {
        char16_t chunk[256];
        auto size = (std::min)(units - text.size(), std::size_t{256});
        if (count < 0) size = (std::min)(size, (std::max)(std::size_t{1}, (4096 - address % 4096) / sizeof(char16_t)));
        if (size > (UINTPTR_MAX - address) / sizeof(char16_t)) NotImplemented_nid_no_patch(caller);
        const auto saved = errno;
        const auto ok = GuestCopyIn_nid_no_patch(chunk, reinterpret_cast<const void*>(address), size * sizeof(char16_t));
        errno = saved;
        if (!ok) NotImplemented_nid_no_patch(caller);
        const auto* end = count < 0 ? std::find(chunk, chunk + size, u'\0') : chunk + size;
        text.append(chunk, end - chunk);
        if (end != chunk + size) break;
        address += size * sizeof(char16_t);
    }
    return text;
}

} // namespace

extern "C" {

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString7indexOfERKS0__nid_postfix(const void* self, const void* other) {
    return ReadString(self, __func__).indexOf(ReadString(other, __func__));
}

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString7indexOfERKS0_ii_nid_postfix(const void* self, const void* other, std::int32_t start, std::int32_t length) {
    return ReadString(self, __func__).indexOf(ReadString(other, __func__), start, length);
}

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString9doIndexOfEDsii_nid_postfix(const void* self, char16_t unit, std::int32_t start, std::int32_t length) {
    return ReadString(self, __func__).indexOf(unit, start, length);
}

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString9doIndexOfEiii_nid_postfix(const void* self, std::int32_t point, std::int32_t start, std::int32_t length) {
    return ReadString(self, __func__).indexOf(static_cast<UChar32>(point), start, length);
}

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString7indexOfEPKDsiiii_nid_postfix(const void* self, const char16_t* pattern, std::int32_t offset, std::int32_t count, std::int32_t start, std::int32_t length) {
    if (!pattern || offset < 0 || count == 0) return -1;
    const auto text = ReadString(self, __func__);
    if (text.isBogus() || count > text.length()) return -1;
    const auto needle = ReadPattern(pattern, offset, count < -1 ? 1 : count, text.length(), __func__);
    if (count == -1 && needle.size() > static_cast<std::size_t>(text.length())) return -1;
    return text.indexOf(needle.data(), 0, count, start, length);
}

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString8endsWithERKS0__nid_postfix(const void* self, const void* other) {
    return ReadString(self, __func__).endsWith(ReadString(other, __func__));
}

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString8endsWithEPKDsii_nid_postfix(const void* self, const char16_t* pattern, std::int32_t offset, std::int32_t count) {
    const auto text = ReadString(self, __func__);
    if (!pattern && count >= 0) return text.endsWith(nullptr, 0, count);
    if (count > text.length()) return false;
    const auto suffix = ReadPattern(pattern, offset, count, text.length(), __func__);
    if (suffix.size() > static_cast<std::size_t>(text.length())) return false;
    return text.endsWith(suffix.data(), 0, static_cast<std::int32_t>(suffix.size()));
}

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString7compareEiiRKS0_ii_nid_postfix(const void* self, std::int32_t start, std::int32_t length,
    const void* other, std::int32_t offset, std::int32_t count) {
    return ReadString(self, __func__).compare(start, length, ReadString(other, __func__), offset, count);
}

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString7compareEiiRKS0__nid_postfix(const void* self, std::int32_t start, std::int32_t length, const void* other) {
    return ReadString(self, __func__).compare(start, length, ReadString(other, __func__));
}

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString7compareENS_14ConstChar16PtrEi_nid_postfix(const void* self, const char16_t* const* source, std::int32_t count) {
    const auto text = ReadString(self, __func__);
    const char16_t* pointer = nullptr;
    if (!GuestCopyIn_nid_no_patch(&pointer, source, sizeof(pointer))) GuestFault_nid_no_patch(__func__);
    if (!pointer || count == 0 || text.isBogus()) return text.compare(pointer, count);
    const auto limit = text.length();
    const auto units = count < 0 ? -1 : (std::min)(count, limit + 1);
    const auto pattern = ReadPattern(pointer, 0, units, limit, __func__);
    return text.compare(pattern.data(), static_cast<std::int32_t>(pattern.size()));
}

}
