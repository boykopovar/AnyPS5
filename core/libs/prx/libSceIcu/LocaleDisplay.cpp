#include "prx/libSceIcu/DataName.hpp"
#include "prx/libSceIcu/DefaultLocaleName.hpp"
#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "prx/libc/include/General.hpp"
#include "unicode/uloc.h"
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>

namespace {

std::int32_t ReadStatus(const std::int32_t* status, const char* caller) {
    if (!status) throw std::invalid_argument(std::string(caller) + ": invalid argument");
    std::int32_t value = 0;
    const int savedErrno = errno;
    const bool readable = GuestCopyIn_nid_no_patch(&value, status, sizeof(value));
    errno = savedErrno;
    if (!readable) throw std::invalid_argument(std::string(caller) + ": unreadable status");
    return value;
}

void WriteStatus(std::int32_t* status, std::int32_t incoming, std::int32_t outgoing, const char* caller) {
    if (outgoing == incoming) return;
    const int savedErrno = errno;
    const bool writable = GuestCopyOut_nid_no_patch(status, &outgoing, sizeof(outgoing));
    errno = savedErrno;
    if (!writable) throw std::invalid_argument(std::string(caller) + ": unwritable status");
}

bool CopyIn(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return copied;
}

bool CopyOut(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return copied;
}

std::string ReadText(const char* source, const char* caller, const char* name) {
    std::string text;
    while (text.size() < ULOC_FULLNAME_CAPACITY) {
        char chunk[0x1000];
        const auto address = reinterpret_cast<std::uintptr_t>(source) + text.size();
        const std::size_t count = (std::min)(
            sizeof(chunk) - address % sizeof(chunk), ULOC_FULLNAME_CAPACITY - text.size());
        const auto* current = reinterpret_cast<const char*>(address);
        if (!CopyIn(chunk, current, count))
            throw std::invalid_argument(std::string(caller) + ": unreadable " + name);
        const auto* end = static_cast<const char*>(std::memchr(chunk, 0, count));
        text.append(chunk, end ? static_cast<std::size_t>(end - chunk) : count);
        if (end) return text;
    }
    throw std::invalid_argument(std::string(caller) + ": oversized " + name);
}

using DisplayFunction = std::int32_t (*)(const char*, const char*, char16_t*, std::int32_t, UErrorCode*);

enum class DisplayInput { BoundedLocale, LocaleName, Locale, Keyword };

std::int32_t Display(
    const char* locale,
    const char* displayLocale,
    char16_t* output,
    std::int32_t outputCapacity,
    std::int32_t* status,
    DisplayFunction display,
    const char* caller,
    DisplayInput input = DisplayInput::BoundedLocale) {
    const auto incoming = ReadStatus(status, caller);
    if (incoming > 0) return 0;
    if (outputCapacity < 0 || (!output && outputCapacity > 0)) {
        auto local = static_cast<UErrorCode>(incoming);
        const auto length = display(
            Icu::DefaultLocaleName(), Icu::DefaultLocaleName(), nullptr, outputCapacity, &local);
        WriteStatus(status, incoming, local, caller);
        return length;
    }
    if (input == DisplayInput::Keyword && !locale) GuestFault_nid_no_patch(caller);
    auto local = static_cast<UErrorCode>(incoming);
    const auto read = [&](const char* value, const char* name) -> std::string {
        if (!value) return Icu::DefaultLocaleName();
        if (input == DisplayInput::BoundedLocale) return ReadText(value, caller, name);
        std::string text;
        Icu::CopyDataName(value, text, local, caller);
        return text;
    };
    const std::string localeText = read(locale, "locale");
    const std::string displayText = read(displayLocale, "display locale");
    if (U_FAILURE(local)) {
        WriteStatus(status, incoming, local, caller);
        return 0;
    }
    if (outputCapacity == 0) {
        const auto length = display(localeText.c_str(), displayText.c_str(), nullptr, outputCapacity, &local);
        WriteStatus(status, incoming, local, caller);
        return length;
    }
    auto preflight = static_cast<UErrorCode>(incoming);
    const auto required = display(localeText.c_str(), displayText.c_str(), nullptr, 0, &preflight);
    if (U_FAILURE(preflight) && preflight != U_BUFFER_OVERFLOW_ERROR) {
        WriteStatus(status, incoming, preflight, caller);
        return required;
    }
    const auto maximum = required >= 0 && required < (std::numeric_limits<std::int32_t>::max)()
        ? required + 1
        : outputCapacity;
    const auto prefixCapacity = (std::min)(outputCapacity, maximum);
    const auto hostCapacity = input == DisplayInput::LocaleName ? outputCapacity : prefixCapacity;
    std::unique_ptr<char16_t[]> host(new (std::nothrow) char16_t[static_cast<std::size_t>(hostCapacity)]);
    if (!host) {
        WriteStatus(status, incoming, U_MEMORY_ALLOCATION_ERROR, caller);
        return 0;
    }
    std::fill_n(host.get(), prefixCapacity, char16_t{});
    local = static_cast<UErrorCode>(incoming);
    const auto length = display(localeText.c_str(), displayText.c_str(), host.get(), hostCapacity, &local);
    if (U_SUCCESS(local) || local == U_BUFFER_OVERFLOW_ERROR) {
        const auto copied = length >= hostCapacity ? hostCapacity : (std::max)(length + 1, 0);
        if (copied > 0 && !CopyOut(output, host.get(), static_cast<std::size_t>(copied) * sizeof(char16_t)))
            throw std::invalid_argument(std::string(caller) + ": unwritable output");
    }
    WriteStatus(status, incoming, local, caller);
    return length;
}

}

extern "C" {

std::int32_t APS5_VABI uloc_getDisplayName_nid_postfix(
    const char* locale, const char* displayLocale, char16_t* output, std::int32_t capacity, std::int32_t* status) {
    if (!status) return 0;
    return Display(locale, displayLocale, output, capacity, status, uloc_getDisplayName, __func__, DisplayInput::LocaleName);
}

std::int32_t APS5_VABI uloc_getDisplayLanguage_nid_postfix(
    const char* locale, const char* displayLocale, char16_t* output, std::int32_t capacity, std::int32_t* status) {
    if (!status) GuestFault_nid_no_patch(__func__);
    return Display(locale, displayLocale, output, capacity, status, uloc_getDisplayLanguage, __func__, DisplayInput::Locale);
}

std::int32_t APS5_VABI uloc_getDisplayKeyword_nid_postfix(
    const char* keyword, const char* displayLocale, char16_t* output, std::int32_t capacity, std::int32_t* status) {
    if (!status) return 0;
    return Display(keyword, displayLocale, output, capacity, status, uloc_getDisplayKeyword, __func__, DisplayInput::Keyword);
}

std::int32_t APS5_VABI uloc_getDisplayScript_nid_postfix(
    const char* locale,
    const char* displayLocale,
    char16_t* script,
    std::int32_t scriptCapacity,
    std::int32_t* status) {
    return Display(locale, displayLocale, script, scriptCapacity, status, uloc_getDisplayScript, __func__);
}

std::int32_t APS5_VABI uloc_getDisplayCountry_nid_postfix(
    const char* locale,
    const char* displayLocale,
    char16_t* country,
    std::int32_t countryCapacity,
    std::int32_t* status) {
    return Display(locale, displayLocale, country, countryCapacity, status, uloc_getDisplayCountry, __func__);
}

std::int32_t APS5_VABI uloc_getDisplayVariant_nid_postfix(
    const char* locale,
    const char* displayLocale,
    char16_t* variant,
    std::int32_t variantCapacity,
    std::int32_t* status) {
    return Display(locale, displayLocale, variant, variantCapacity, status, uloc_getDisplayVariant, __func__);
}

}
