// Derived from icu4c/source/common/locresdata.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2): uloc_getLineOrientation below.
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/locresdata.cpp
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1997-2012, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/include/InventoryExports.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceIcu/DefaultLocaleName.hpp"
#include "loclikelysubtags.h"
#include "ulocimp.h"
#include "unicode/uchar.h"
#include "unicode/uloc.h"
#include "unicode/uscript.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif !defined(__EMSCRIPTEN__)
#include <unistd.h>
#endif

namespace {

constexpr std::string_view LanguageDirections = "root-en-es-pt-zh-ja-ko-de-fr-it-ar+he+fa+ru-nl-pl-th-tr-";
constexpr std::array<std::pair<std::string_view, std::string_view>, 17> DirectionAliases{{
    {"ara", "ar"}, {"deu", "de"}, {"eng", "en"}, {"fas", "fa"}, {"fra", "fr"}, {"heb", "he"},
    {"ita", "it"}, {"jpn", "ja"}, {"kor", "ko"}, {"nld", "nl"}, {"pol", "pl"}, {"por", "pt"},
    {"rus", "ru"}, {"spa", "es"}, {"tha", "th"}, {"tur", "tr"}, {"zho", "zh"}
}};
constexpr std::array<std::string_view, 28> RtlLanguages{{
    "ar", "ara",
    "fa", "fas", "per",
    "he", "iw", "heb",
    "ur", "urd",
    "ps", "pus",
    "sd", "snd",
    "ug", "uig",
    "ckb",
    "ks", "kas",
    "yi", "ji", "yid",
    "dv", "div",
    "syr",
    "nqo",
    "lrc",
    "mzn"
}};
constexpr std::size_t LanguageLimit = 11;
constexpr std::size_t ScriptLength = 4;

char Lower(char value) {
    return value >= 'A' && value <= 'Z' ? static_cast<char>(value + ('a' - 'A')) : value;
}

char Upper(char value) {
    return value >= 'a' && value <= 'z' ? static_cast<char>(value - ('a' - 'A')) : value;
}

bool Letter(char value) {
    const char lower = Lower(value);
    return lower >= 'a' && lower <= 'z';
}

bool Separator(char value) {
    return value == '_' || value == '-';
}

bool Terminator(char value) {
    return value == '.' || value == '@';
}

std::string Lowered(std::string_view value) {
    std::string result(value);
    for (char& part : result) part = Lower(part);
    return result;
}

bool SameIgnoringCase(std::string_view left, std::string_view right) {
    return left.size() == right.size() && Lowered(left) == Lowered(right);
}

bool IsRightToLeftLanguage(std::string_view language) {
    for (const auto& rtl : RtlLanguages) {
        if (language == rtl) return true;
    }
    return false;
}

struct Subtags {
    std::string language;
    std::string script;
    bool failed = false;
};

Subtags LanguageAndScript(std::string_view locale) {
    Subtags subtags;
    if (locale.size() == 4 && SameIgnoringCase(locale, "root")) locale.remove_prefix(4);
    std::size_t length = locale.size() >= 2 && (Lower(locale[0]) == 'x' || Lower(locale[0]) == 'i') &&
                         Separator(locale[1]) ? 2 : 0;
    while (length < locale.size() && !Terminator(locale[length]) && !Separator(locale[length])) {
        if (length == LanguageLimit) {
            subtags.failed = true;
            return subtags;
        }
        ++length;
    }
    subtags.language = Lowered(locale.substr(0, length));
    if (length >= 2 && Separator(locale[1])) subtags.language[1] = '-';
    for (const auto& [code, alias] : DirectionAliases) {
        if (subtags.language == code) subtags.language = alias;
    }
    locale.remove_prefix(length);
    if (locale.empty() || !Separator(locale.front())) return subtags;
    locale.remove_prefix(1);
    std::size_t letters = 0;
    while (letters < locale.size() && !Terminator(locale[letters]) && !Separator(locale[letters]) &&
           Letter(locale[letters])) {
        if (letters == ScriptLength) return subtags;
        ++letters;
    }
    if (letters != ScriptLength) return subtags;
    subtags.script = Lowered(locale.substr(0, ScriptLength));
    subtags.script.front() = Upper(subtags.script.front());
    return subtags;
}

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

std::size_t HostPageSize() {
    static const std::size_t pageSize = [] {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        return info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : std::size_t{4096};
#elif !defined(__EMSCRIPTEN__)
        const long size = sysconf(_SC_PAGESIZE);
        return size > 0 ? static_cast<std::size_t>(size) : std::size_t{4096};
#else
        return std::size_t{4096};
#endif
    }();
    return pageSize;
}

bool ValidSpan(const void* pointer, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!pointer) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return bytes - 1 <= std::numeric_limits<std::uintptr_t>::max() - address;
}

bool CopyInBytes(void* destination, const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(source, bytes)) return false;
    const ErrnoGuard savedErrno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
    return GuestReadable_nid_no_patch(source, bytes) &&
        GuestCopyIn_nid_no_patch(destination, source, bytes);
}

template <typename T>
bool CopyIn(const void* source, T& out) {
    return CopyInBytes(&out, source, sizeof(T));
}

bool CopyInCString(const char* source, std::string& out) {
    out.clear();
    if (!source) return true;
    const auto base = reinterpret_cast<std::uintptr_t>(source);
    const std::size_t pageSize = HostPageSize();
    std::array<char, 4096> chunk{};
    std::size_t offset = 0;
    while (true) {
        if (offset > std::numeric_limits<std::uintptr_t>::max() - base) return false;
        const auto current = base + offset;
        const std::size_t pageRemaining = pageSize - (current % pageSize);
        const std::size_t toRead = std::min(pageRemaining, chunk.size());
        if (!CopyInBytes(chunk.data(), reinterpret_cast<const void*>(current), toRead)) return false;
        if (const void* terminator = std::memchr(chunk.data(), '\0', toRead)) {
            out.append(chunk.data(), static_cast<const char*>(terminator) - chunk.data());
            return true;
        }
        out.append(chunk.data(), toRead);
        if (offset > std::numeric_limits<std::size_t>::max() - toRead) return false;
        offset += toRead;
    }
}

}

#undef uloc_getCharacterOrientation

extern "C" {

std::int8_t APS5_VABI uloc_isRightToLeft_nid_postfix(const char* locale) {
    std::string copiedLocale;
    if (locale && !CopyInCString(locale, copiedLocale))
        throw std::invalid_argument("uloc_isRightToLeft: unreadable locale");
    const char* safeLocale = locale ? copiedLocale.c_str() : Icu::DefaultLocaleName();
    const Subtags subtags = LanguageAndScript(safeLocale);
    if (subtags.failed || subtags.script.empty()) {
        const auto found = subtags.language.empty() ? std::string_view::npos : LanguageDirections.find(subtags.language);
        const std::size_t next = found + subtags.language.size();
        if (found != std::string_view::npos && next < LanguageDirections.size()) {
            if (LanguageDirections[next] == '-') return 0;
            if (LanguageDirections[next] == '+') return 1;
        }
        UErrorCode status = U_ZERO_ERROR;
        if (!icu::LikelySubtags::getSingleton(status)) {
            NotImplemented_nid_no_patch("uloc_isRightToLeft needs the ICU likely subtags data");
        }
        return uloc_isRightToLeft(safeLocale);
    }
    const auto script = static_cast<UScriptCode>(u_getPropertyValueEnum(UCHAR_SCRIPT, subtags.script.c_str()));
    return uscript_isRightToLeft(script) ? 1 : 0;
}

std::int32_t APS5_VABI uloc_getCharacterOrientation(const char* localeId, std::int32_t* status) {
    if (!status) return ULOC_LAYOUT_UNKNOWN;
    std::int32_t currentStatus = 0;
    if (!CopyIn(status, currentStatus))
        throw std::invalid_argument("uloc_getCharacterOrientation: unreadable status");
    if (currentStatus > 0) return ULOC_LAYOUT_UNKNOWN;
    std::string copiedLocale;
    if (localeId && !CopyInCString(localeId, copiedLocale))
        throw std::invalid_argument("uloc_getCharacterOrientation: unreadable locale");
    const char* safeLocale = localeId ? copiedLocale.c_str() : Icu::DefaultLocaleName();
    const Subtags subtags = LanguageAndScript(safeLocale);
    if (subtags.failed) return ULOC_LAYOUT_UNKNOWN;
    if (!subtags.script.empty()) {
        const auto script = static_cast<UScriptCode>(u_getPropertyValueEnum(UCHAR_SCRIPT, subtags.script.c_str()));
        return uscript_isRightToLeft(script) ? ULOC_LAYOUT_RTL : ULOC_LAYOUT_LTR;
    }
    UErrorCode likelyStatus = U_ZERO_ERROR;
    if (icu::LikelySubtags::getSingleton(likelyStatus)) {
        return uloc_isRightToLeft(safeLocale) ? ULOC_LAYOUT_RTL : ULOC_LAYOUT_LTR;
    }
    return IsRightToLeftLanguage(subtags.language) ? ULOC_LAYOUT_RTL : ULOC_LAYOUT_LTR;
}

std::int32_t APS5_VABI uloc_getLineOrientation_nid_postfix(const char* localeId, std::int32_t* status) {
    std::int32_t incoming = 0;
    if (!status || !CopyIn(status, incoming)) GuestFault_nid_no_patch(__func__);
    if (incoming > 0) return ULOC_LAYOUT_UNKNOWN;
    std::string copiedLocale;
    if (localeId && !CopyInCString(localeId, copiedLocale)) GuestFault_nid_no_patch(__func__);
    UErrorCode local = static_cast<UErrorCode>(incoming);
    std::int32_t result = ULOC_LAYOUT_UNKNOWN;
    std::int32_t resolveStatus = incoming;
    const std::string requested = localeId ? Icu::ResolveDefaultLocaleId(copiedLocale.c_str(), &resolveStatus)
                                           : std::string(Icu::DefaultLocaleName());
    if (resolveStatus > 0) local = static_cast<UErrorCode>(resolveStatus);
    std::array<char, ULOC_FULLNAME_CAPACITY + 1> canonical{};
    if (U_SUCCESS(local)) uloc_canonicalize(requested.c_str(), canonical.data(), ULOC_FULLNAME_CAPACITY, &local);
    if (U_SUCCESS(local)) {
        std::int32_t length = 0;
        const UChar* value = uloc_getTableStringWithFallback(nullptr, canonical.data(), "layout", nullptr, "lines", &length, &local);
        if (U_SUCCESS(local) && length != 0) {
            switch (value[0]) {
            case u'b': result = ULOC_LAYOUT_BTT; break;
            case u'l': result = ULOC_LAYOUT_LTR; break;
            case u'r': result = ULOC_LAYOUT_RTL; break;
            case u't': result = ULOC_LAYOUT_TTB; break;
            default: local = U_INTERNAL_PROGRAM_ERROR; break;
            }
        }
    }
    const auto outgoing = static_cast<std::int32_t>(local);
    if (outgoing != incoming && !GuestCopyOut_nid_no_patch(status, &outgoing, sizeof(outgoing))) GuestFault_nid_no_patch(__func__);
    return result;
}

}
