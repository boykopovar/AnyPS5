// Derived from icu4c/source/common/uscript.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uscript.cpp
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1997-2014, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/ScriptCode.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "charstr.h"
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
#include <initializer_list>
#include <limits>
#include <stdexcept>
#include <string>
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

constexpr std::int32_t Icu68ScriptCodeLimit = 193;
constexpr std::int32_t SubtagCapacity = 8;

struct ScriptCodes {
    std::array<std::int32_t, 3> codes{};
    std::int32_t length = 0;
};

ScriptCodes Codes(std::initializer_list<UScriptCode> scripts) {
    ScriptCodes result;
    for (const auto script : scripts) result.codes[result.length++] = script;
    return result;
}

UScriptCode Icu68ScriptForName(const char* name) {
    const auto script = u_getPropertyValueEnum(UCHAR_SCRIPT, name);
    return script >= 0 && script < Icu68ScriptCodeLimit ? static_cast<UScriptCode>(script) : USCRIPT_INVALID_CODE;
}

ScriptCodes CodesFromLocale(const char* locale) {
    UErrorCode status = U_ZERO_ERROR;
    std::array<char, SubtagCapacity> language{};
    uloc_getLanguage(locale, language.data(), SubtagCapacity, &status);
    if (U_FAILURE(status) || status == U_STRING_NOT_TERMINATED_WARNING) return {};
    if (std::strcmp(language.data(), "ja") == 0) return Codes({USCRIPT_KATAKANA, USCRIPT_HIRAGANA, USCRIPT_HAN});
    if (std::strcmp(language.data(), "ko") == 0) return Codes({USCRIPT_HANGUL, USCRIPT_HAN});
    std::array<char, SubtagCapacity> script{};
    const auto scriptLength = uloc_getScript(locale, script.data(), SubtagCapacity, &status);
    if (U_FAILURE(status) || status == U_STRING_NOT_TERMINATED_WARNING) return {};
    if (std::strcmp(language.data(), "zh") == 0 && std::strcmp(script.data(), "Hant") == 0) {
        return Codes({USCRIPT_HAN, USCRIPT_BOPOMOFO});
    }
    if (scriptLength == 0) return {};
    const auto code = Icu68ScriptForName(script.data());
    if (code == USCRIPT_INVALID_CODE) return {};
    if (code == USCRIPT_SIMPLIFIED_HAN || code == USCRIPT_TRADITIONAL_HAN) return Codes({USCRIPT_HAN});
    return Codes({code});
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

bool CopyOutBytes(void* destination, const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(destination, bytes)) return false;
    const ErrnoGuard savedErrno;
    const GuestArena::HostWrite write(destination, bytes);
    return write.Open() && GuestWritable_nid_no_patch(destination, bytes) &&
        GuestCopyOut_nid_no_patch(destination, source, bytes);
}

template <typename T>
bool CopyOut(void* destination, const T& value) {
    return CopyOutBytes(destination, &value, sizeof(T));
}

bool CopyInCString(const char* source, std::string& out) {
    out.clear();
    if (!source) return false;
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

extern "C" {

std::int32_t APS5_VABI uscript_getCode_nid_postfix(const char* nameOrAbbrOrLocale, std::int32_t* fillIn, std::int32_t capacity,
                                                   std::int32_t* error) {
    if (!error) APS5_INVALID_ARG_EX;
    std::int32_t previous = 0;
    if (!CopyIn(error, previous))
        throw std::invalid_argument("uscript_getCode: unreadable error pointer");
    if (previous > U_ZERO_ERROR) return 0;
    UErrorCode status = U_ZERO_ERROR;
    ScriptCodes found;
    if (!nameOrAbbrOrLocale || (fillIn ? capacity < 0 : capacity != 0)) {
        status = U_ILLEGAL_ARGUMENT_ERROR;
    } else {
        std::string name;
        if (!CopyInCString(nameOrAbbrOrLocale, name))
            throw std::invalid_argument("uscript_getCode: unreadable name or locale");
        const bool triedCode = !std::strchr(name.c_str(), '-') && !std::strchr(name.c_str(), '_');
        if (triedCode) {
            const auto code = Icu68ScriptForName(name.c_str());
            if (code != USCRIPT_INVALID_CODE) found = Codes({code});
        }
        if (found.length == 0) found = CodesFromLocale(name.c_str());
        if (found.length == 0) {
            UErrorCode likelyStatus = U_ZERO_ERROR;
            const icu::CharString likely = ulocimp_addLikelySubtags(name.c_str(), likelyStatus);
            if (U_SUCCESS(likelyStatus) && likelyStatus != U_STRING_NOT_TERMINATED_WARNING) found = CodesFromLocale(likely.data());
        }
        if (found.length == 0 && !triedCode) {
            const auto code = Icu68ScriptForName(name.c_str());
            if (code != USCRIPT_INVALID_CODE) found = Codes({code});
        }
        if (found.length > capacity) {
            status = U_BUFFER_OVERFLOW_ERROR;
        } else if (!CopyOutBytes(fillIn, found.codes.data(), static_cast<std::size_t>(found.length) * sizeof(found.codes[0]))) {
            throw std::invalid_argument("uscript_getCode: unwritable output buffer");
        }
    }
    if (status != U_ZERO_ERROR) {
        const std::int32_t updated = status;
        if (!CopyOut(error, updated))
            throw std::invalid_argument("uscript_getCode: unwritable error pointer");
    }
    return status == U_ILLEGAL_ARGUMENT_ERROR ? 0 : found.length;
}

}
