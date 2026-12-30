// Derived from Source/WebCore/platform/MIMETypeRegistry.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/platform/playstation/MIMETypeRegistryPlayStation.cpp@e12a212a531aeddc11259e8515671cf5188e038d
/*
 * Copyright (C) 2006-2021 Apple Inc. All rights reserved.
 * Copyright (C) 2008, 2009 Torch Mobile Inc. All rights reserved. (http://www.torchmobile.com/)
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * Copyright (C) 2018 Sony Interactive Entertainment Inc.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */

// Derived from WebKit/WebKit/Source/WebCore/platform/LegacySchemeRegistry.cpp@7dba47c0816064cba98c0aae6bb92ffd683eac85
/*
 * Copyright (C) 2010 Apple Inc. All Rights Reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE, INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 */

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/MimeExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/MimeTypeSets.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/SecurityOriginAbi.hpp"
#include "prx/libSceNKWebKit/src/ProgramBuiltBefore.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

char16_t GetChar(const NKWebKit::WtfAbi::StringImpl* impl, unsigned index) {
    if (!impl || index >= impl->length) return 0;
    if (impl->hashAndFlags & 4) {
        return static_cast<const unsigned char*>(impl->data)[index];
    }
    return static_cast<const char16_t*>(impl->data)[index];
}

char16_t GetChar(const NKWebKit::WtfAbi::StringView& view, unsigned index) {
    if (!view.data || index >= view.length) return 0;
    if (view.is8Bit) {
        return static_cast<const unsigned char*>(view.data)[index];
    }
    return static_cast<const char16_t*>(view.data)[index];
}

char16_t ToASCIILower(char16_t c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char16_t>(c | 0x20) : c;
}

bool EqualIgnoringASCIICase(const NKWebKit::WtfAbi::StringImpl* impl, std::string_view s) {
    if (!impl) return s.empty();
    if (impl->length != s.length()) return false;
    for (unsigned i = 0; i < impl->length; ++i) {
        char16_t c1 = GetChar(impl, i);
        char c2 = s[i];
        if (ToASCIILower(c1) != ToASCIILower(static_cast<char16_t>(static_cast<unsigned char>(c2)))) {
            return false;
        }
    }
    return true;
}

bool StartsWithLettersIgnoringASCIICase(const NKWebKit::WtfAbi::StringImpl* impl, std::string_view lowercaseLetters) {
    unsigned length = impl ? impl->length : 0;
    if (length < lowercaseLetters.length()) return false;
    for (unsigned i = 0; i < lowercaseLetters.length(); ++i) {
        if ((GetChar(impl, i) | 0x20) != static_cast<char16_t>(lowercaseLetters[i])) {
            return false;
        }
    }
    return true;
}

bool EqualLettersIgnoringASCIICase(const NKWebKit::WtfAbi::StringImpl* impl, std::string_view lowercaseLetters) {
    unsigned length = impl ? impl->length : 0;
    return length == lowercaseLetters.length() && StartsWithLettersIgnoringASCIICase(impl, lowercaseLetters);
}

bool EqualLettersIgnoringASCIICase(const NKWebKit::WtfAbi::StringView& view, std::string_view lowercaseLetters) {
    if (view.length != lowercaseLetters.length()) return false;
    for (unsigned i = 0; i < view.length; ++i) {
        if ((GetChar(view, i) | 0x20) != static_cast<char16_t>(lowercaseLetters[i])) return false;
    }
    return true;
}

bool EqualIgnoringASCIICase(std::string_view a, std::string_view b) {
    if (a.length() != b.length()) return false;
    for (std::size_t i = 0; i < a.length(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

bool EndsWithIgnoringASCIICase(const NKWebKit::WtfAbi::StringImpl* impl, std::string_view suffix) {
    if (!impl) return suffix.empty();
    if (impl->length < suffix.length()) return false;
    unsigned offset = impl->length - static_cast<unsigned>(suffix.length());
    for (unsigned i = 0; i < suffix.length(); ++i) {
        char16_t c1 = GetChar(impl, offset + i);
        char c2 = suffix[i];
        if (ToASCIILower(c1) != ToASCIILower(static_cast<char16_t>(static_cast<unsigned char>(c2)))) {
            return false;
        }
    }
    return true;
}

std::string ToString(const NKWebKit::WtfAbi::StringImpl* impl, unsigned start = 0) {
    if (!impl || start >= impl->length) return {};
    std::string res;
    res.reserve(impl->length - start);
    for (unsigned i = start; i < impl->length; ++i) {
        char16_t c = GetChar(impl, i);
        res.push_back(c < 128 ? static_cast<char>(c) : '?');
    }
    return res;
}

std::string ToStdStringLower(const NKWebKit::WtfAbi::StringImpl* impl) {
    if (!impl) return {};
    std::string res;
    res.reserve(impl->length);
    for (unsigned i = 0; i < impl->length; ++i) {
        char16_t c = GetChar(impl, i);
        res.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c < 128 ? c : '?'))));
    }
    return res;
}

NKWebKit::WtfAbi::String MakeString(const char* data, unsigned length) {
    NKWebKit::WtfAbi::String res;
    _ZN3WTF6StringC1EPKcj(&res, data, length);
    return res;
}

NKWebKit::WtfAbi::String MakeString(std::string_view s) {
    return MakeString(s.data(), static_cast<unsigned>(s.length()));
}

NKWebKit::WtfAbi::String MakeStringNull() {
    return NKWebKit::WtfAbi::String(nullptr);
}

NKWebKit::WtfAbi::FixedVector<NKWebKit::WtfAbi::ASCIILiteral> MakeFixedVector(std::initializer_list<const char*> items) {
    NKWebKit::WtfAbi::FixedVector<NKWebKit::WtfAbi::ASCIILiteral> res(static_cast<unsigned>(items.size()));
    unsigned idx = 0;
    for (const char* it : items) {
        res[idx++] = NKWebKit::WtfAbi::ASCIILiteral(it);
    }
    return res;
}

const void* ReturnMimeTypes(void* result, const NKWebKit::WtfAbi::CaseInsensitiveStringSet& (*set)(), std::initializer_list<const char*> items) {
    if (NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610) return &set();
    if (!result) throw std::invalid_argument("null result of a MIME type list");
    return std::construct_at(static_cast<NKWebKit::WtfAbi::FixedVector<NKWebKit::WtfAbi::ASCIILiteral>*>(result), MakeFixedVector(items));
}

std::mutex g_schemeMutex;
std::vector<std::string> g_localSchemes = {"file"};
std::vector<std::string> g_secureSchemes = {"https", "about", "data", "wss"};
std::vector<std::string> g_noAccessSchemes = {"about", "javascript", "data"};
std::vector<std::string> g_corsSchemes = {"http", "https"};
std::vector<std::string> g_emptyDocSchemes = {"about"};
std::vector<std::string> g_displayIsolatedSchemes;
std::vector<std::string> g_cachePartitionedSchemes;
std::vector<std::string> g_canDisplayOnlySchemes = {"blob"};
std::vector<std::string> g_alwaysRevalidatedSchemes;
std::vector<std::string> g_domainRelaxationForbiddenSchemes;
std::vector<std::string> g_cspBypassingSchemes;
std::vector<std::string> g_databaseAccessSchemes;

void AddScheme(std::vector<std::string>& vec, const NKWebKit::WtfAbi::StringImpl* impl) {
    if (!impl) return;
    std::string s = ToStdStringLower(impl);
    if (s.empty()) return;
    if (std::find(vec.begin(), vec.end(), s) == vec.end()) {
        vec.push_back(std::move(s));
    }
}

void RemoveScheme(std::vector<std::string>& vec, const NKWebKit::WtfAbi::StringImpl* impl) {
    if (!impl) return;
    std::string s = ToStdStringLower(impl);
    auto it = std::find(vec.begin(), vec.end(), s);
    if (it != vec.end()) {
        vec.erase(it);
    }
}

bool HasScheme(const std::vector<std::string>& vec, const NKWebKit::WtfAbi::StringImpl* impl) {
    if (!impl) return false;
    std::string s = ToStdStringLower(impl);
    return std::find(vec.begin(), vec.end(), s) != vec.end();
}

bool IsBuiltinScheme(const NKWebKit::WtfAbi::StringImpl* impl) {
    if (!impl) return false;
    static const char* const builtins[] = {
        "ftp", "file", "http", "https", "ws", "wss",
        "about", "data", "javascript", "blob", "webkit-fake-url"
    };
    for (const char* b : builtins) {
        if (EqualIgnoringASCIICase(impl, b)) {
            return true;
        }
    }
    return false;
}

constexpr std::initializer_list<const char*> kJavaScriptTypes = {
    "application/ecmascript",
    "application/javascript",
    "application/x-ecmascript",
    "application/x-javascript",
    "text/ecmascript",
    "text/javascript",
    "text/javascript1.0",
    "text/javascript1.1",
    "text/javascript1.2",
    "text/javascript1.3",
    "text/javascript1.4",
    "text/javascript1.5",
    "text/jscript",
    "text/livescript",
    "text/x-ecmascript",
    "text/x-javascript"
};

bool EqualsListedType(const NKWebKit::WtfAbi::StringImpl* impl, std::string_view type) {
    return NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610 ? EqualIgnoringASCIICase(impl, type) : EqualLettersIgnoringASCIICase(impl, type);
}

bool HasJavaScriptTypeLetters(const NKWebKit::WtfAbi::StringImpl* impl) {
    if (!impl) return false;
    for (const char* t : kJavaScriptTypes) {
        if (EqualLettersIgnoringASCIICase(impl, t)) return true;
    }
    return false;
}

bool IsSupportedJavaScriptMIMEType(const NKWebKit::WtfAbi::StringImpl* impl) {
    if (!impl) return false;
    for (const char* t : kJavaScriptTypes) {
        if (EqualsListedType(impl, t)) return true;
    }
    return false;
}

constexpr std::initializer_list<const char*> kNonImageTypes = {
    "text/html",
    "text/xml",
    "text/xsl",
    "text/plain",
    "text/",
    "application/xml",
    "application/xhtml+xml",
    "application/vnd.wap.xhtml+xml",
    "application/rss+xml",
    "application/atom+xml",
    "application/json",
    "image/svg+xml",
    "multipart/x-mixed-replace"
};

NKWebKit::WtfAbi::CaseInsensitiveStringSet& NonImageMimeTypes() {
    const auto version = NKWebKit::ProgramWebKitVersion();
    if (version == NKWebKit::WebKitVersion::V610) {
        static constexpr std::initializer_list<const char*> scripts = {
            "text/javascript", "text/ecmascript", "application/javascript", "application/ecmascript",
            "application/x-javascript", "application/x-ecmascript", "text/javascript1.0", "text/javascript1.1",
            "text/javascript1.2", "text/javascript1.3", "text/javascript1.4", "text/javascript1.5",
            "text/jscript", "text/livescript", "text/x-javascript", "text/x-ecmascript"
        };
        if (NKWebKit::ProgramBuiltBefore(0x03000000)) {
            static auto legacy = NKWebKit::WebCoreAbi::MakeMimeTypeSet608(kNonImageTypes, scripts);
            return legacy.keys;
        }
        static auto types = NKWebKit::WebCoreAbi::MakeMimeTypeSet(kNonImageTypes, scripts);
        return types;
    }
    if (version == NKWebKit::WebKitVersion::V616) {
        static auto types = NKWebKit::WebCoreAbi::MakeMimeTypeSet(kNonImageTypes, kJavaScriptTypes);
        return types;
    }
    static auto types = NKWebKit::WebCoreAbi::MakeMimeTypeSet(kNonImageTypes, kJavaScriptTypes);
    return types;
}

bool IsSupportedNonImageMIMEType(const NKWebKit::WtfAbi::StringImpl* impl) {
    return impl && impl->length != 0 && NKWebKit::WebCoreAbi::ContainsMimeType(NonImageMimeTypes(), *impl);
}

bool ProgramHasWebP() {
    constexpr std::uint32_t firstSdkVersionWithWebP = 0x05000000;
    return !NKWebKit::ProgramBuiltBefore(firstSdkVersionWithWebP);
}

static const char* const kImageTypes[] = {
    "image/apng",
    "image/bmp",
    "image/gif",
    "image/jpeg",
    "image/png",
    "image/vnd.microsoft.icon",
    "image/x-icon",
    "image/x-xbitmap"
};

const char* NormalizeImageMIMEType(const NKWebKit::WtfAbi::StringImpl* impl) {
    if (!impl) return "";
    if (EqualIgnoringASCIICase(impl, "application/ico")) return "image/vnd.microsoft.icon";
    if (EqualIgnoringASCIICase(impl, "image/ico")) return "image/vnd.microsoft.icon";
    if (EqualIgnoringASCIICase(impl, "image/icon")) return "image/vnd.microsoft.icon";
    if (EqualIgnoringASCIICase(impl, "image/jpg")) return "image/jpeg";
    if (EqualIgnoringASCIICase(impl, "image/pjpeg")) return "image/jpeg";
    if (EqualIgnoringASCIICase(impl, "image/vnd.rim.png")) return "image/png";
    if (EqualIgnoringASCIICase(impl, "image/x-bitmap")) return "image/bmp";
    if (EqualIgnoringASCIICase(impl, "image/x-bmp")) return "image/bmp";
    if (EqualIgnoringASCIICase(impl, "image/x-icon")) return "image/vnd.microsoft.icon";
    if (EqualIgnoringASCIICase(impl, "image/x-ms-bitmap")) return "image/bmp";
    if (EqualIgnoringASCIICase(impl, "image/x-ms-bmp")) return "image/bmp";
    if (EqualIgnoringASCIICase(impl, "image/x-png")) return "image/png";
    if (EqualIgnoringASCIICase(impl, "image/x-windows-bmp")) return "image/bmp";
    if (EqualIgnoringASCIICase(impl, "text/ico")) return "image/vnd.microsoft.icon";
    return "";
}

bool IsSupportedImageMIMEType(const NKWebKit::WtfAbi::StringImpl* impl) {
    if (!impl || impl->length == 0) return false;
    const char* norm = NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V613 ? "" : NormalizeImageMIMEType(impl);
    if (norm[0] != '\0') {
        for (const char* t : kImageTypes) {
            if (std::strcmp(norm, t) == 0) return true;
        }
    }
    for (const char* t : kImageTypes) {
        if (EqualIgnoringASCIICase(impl, t)) return true;
    }
    return ProgramHasWebP() && EqualIgnoringASCIICase(impl, "image/webp");
}

static const char* const kUnsupportedTextTypes[] = {
    "text/calendar",
    "text/directory",
    "text/ldif",
    "text/qif",
    "text/rtf",
    "text/vcalendar",
    "text/vcard",
    "text/x-calendar",
    "text/x-csv",
    "text/x-qif",
    "text/x-vcalendar",
    "text/x-vcard",
    "text/x-vcf"
};

bool IsUnsupportedTextMIMEType(const NKWebKit::WtfAbi::StringImpl* impl) {
    if (!impl) return false;
    for (const char* t : kUnsupportedTextTypes) {
        if (EqualsListedType(impl, t)) return true;
    }
    return false;
}

bool IsPostScriptMIMEType(const NKWebKit::WtfAbi::StringImpl* impl) {
    constexpr std::string_view type = "application/postscript";
    if (NKWebKit::ProgramWebKitVersion() != NKWebKit::WebKitVersion::V610) return EqualLettersIgnoringASCIICase(impl, type);
    return _ZN3WTF5equalEPKNS_10StringImplEPKhj(impl, reinterpret_cast<const unsigned char*>(type.data()), static_cast<unsigned>(type.length()));
}

bool IsSupportedJSONMIMEType(const NKWebKit::WtfAbi::StringImpl* impl) {
    if (!impl || impl->length == 0) return false;
    if (EqualLettersIgnoringASCIICase(impl, "application/json")) return true;
    if (EqualLettersIgnoringASCIICase(impl, "text/json")) return NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V616;
    if (EndsWithIgnoringASCIICase(impl, "+json") && impl->length >= 8) {
        int slashPos = -1;
        for (unsigned i = 0; i < impl->length; ++i) {
            if (GetChar(impl, i) == '/') {
                slashPos = static_cast<int>(i);
                break;
            }
        }
        if (slashPos > 0 && static_cast<unsigned>(slashPos) <= impl->length - 6) {
            return true;
        }
    }
    return false;
}

bool IsXMLMIMEType(const NKWebKit::WtfAbi::StringImpl* impl) {
    if (!impl) return false;
    if (EqualLettersIgnoringASCIICase(impl, "text/xml") || EqualLettersIgnoringASCIICase(impl, "application/xml")) {
        return true;
    }
    if (EqualLettersIgnoringASCIICase(impl, "text/xsl")) return NKWebKit::ProgramWebKitVersion() != NKWebKit::WebKitVersion::V616;
    if (!EndsWithIgnoringASCIICase(impl, "+xml")) {
        return false;
    }
    int slashPos = -1;
    for (unsigned i = 0; i < impl->length; ++i) {
        if (GetChar(impl, i) == '/') {
            slashPos = static_cast<int>(i);
            break;
        }
    }
    if (slashPos <= 0 || static_cast<unsigned>(slashPos) == impl->length - 5) {
        return false;
    }
    auto isValidXMLChar = [](char16_t c) {
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) return true;
        switch (c) {
        case '!': case '#': case '$': case '%': case '&': case '\'': case '*': case '+':
        case '-': case '.': case '^': case '_': case '`': case '{': case '|': case '}': case '~':
            return true;
        default:
            return false;
        }
    };
    for (unsigned i = 0; i < impl->length - 4; ++i) {
        char16_t c = GetChar(impl, i);
        if (!isValidXMLChar(c) && static_cast<int>(i) != slashPos) {
            return false;
        }
    }
    return true;
}

struct TypeExtensionPair {
    const char* type;
    const char* extension;
};

static const TypeExtensionPair kPlatformMediaTypes[] = {
    { "image/bmp", "bmp" },
    { "text/css", "css" },
    { "image/gif", "gif" },
    { "text/html", "htm" },
    { "text/html", "html" },
    { "image/x-icon", "ico" },
    { "image/jpeg", "jpeg" },
    { "image/jpeg", "jpg" },
    { "application/x-javascript", "js" },
    { "application/x-javascript", "mjs" },
    { "video/mp4", "mp4" },
    { "application/pdf", "pdf" },
    { "image/png", "png" },
    { "application/rss+xml", "rss" },
    { "image/svg+xml", "svg" },
    { "application/x-shockwave-flash", "swf" },
    { "text/plain", "text" },
    { "text/plain", "txt" },
    { "text/vnd.wap.wml", "wml" },
    { "application/vnd.wap.wmlc", "wmlc" },
    { "image/x-xbitmap", "xbm" },
    { "application/xhtml+xml", "xhtml" },
    { "text/xml", "xml" },
    { "text/xsl", "xsl" }
};

const char* PreferredExtensionForMIMEType(const NKWebKit::WtfAbi::StringImpl* impl) {
    if (!impl) return "";
    for (const auto& entry : kPlatformMediaTypes) {
        if (EqualIgnoringASCIICase(impl, entry.type)) {
            return entry.extension;
        }
    }
    if (ProgramHasWebP() && EqualIgnoringASCIICase(impl, "image/webp")) return "webp";
    return "";
}

const char* MimeTypeForExtension(std::string_view ext) {
    for (const auto& entry : kPlatformMediaTypes) {
        if (EqualIgnoringASCIICase(ext, entry.extension)) return entry.type;
    }
    if (ProgramHasWebP() && EqualIgnoringASCIICase(ext, "webp")) return "image/webp";
    return "";
}

static const TypeExtensionPair kCommonMediaTypes[] = {
    { "application/ogg", "ogx" },
    { "audio/ogg", "ogg" },
    { "audio/ogg", "oga" },
    { "video/ogg", "ogv" },
    { "application/annodex", "anx" },
    { "audio/annodex", "axa" },
    { "video/annodex", "axv" },
    { "audio/speex", "spx" },
    { "video/webm", "webm" },
    { "audio/webm", "webm" },
    { "audio/mpeg", "m1a" },
    { "audio/mpeg", "m2a" },
    { "audio/mpeg", "m1s" },
    { "audio/mpeg", "mpa" },
    { "video/mpeg", "mpg" },
    { "video/mpeg", "m15" },
    { "video/mpeg", "m1s" },
    { "video/mpeg", "m1v" },
    { "video/mpeg", "m75" },
    { "video/mpeg", "mpa" },
    { "video/mpeg", "mpeg" },
    { "video/mpeg", "mpm" },
    { "video/mpeg", "mpv" },
    { "application/vnd.apple.mpegurl", "m3u8" },
    { "application/mpegurl", "m3u8" },
    { "application/x-mpegurl", "m3u8" },
    { "audio/mpegurl", "m3url" },
    { "audio/x-mpegurl", "m3url" },
    { "audio/mpegurl", "m3u" },
    { "audio/x-mpegurl", "m3u" },
    { "video/x-m4v", "m4v" },
    { "audio/x-m4a", "m4a" },
    { "audio/x-m4b", "m4b" },
    { "audio/x-m4p", "m4p" },
    { "audio/mp4", "m4a" },
    { "audio/mp3", "mp3" },
    { "audio/x-mp3", "mp3" },
    { "audio/x-mpeg", "mp3" },
    { "video/x-mpeg2", "mp2" },
    { "video/mpeg2", "vob" },
    { "video/mpeg2", "mod" },
    { "video/m2ts", "m2ts" },
    { "video/x-m2ts", "m2t" },
    { "video/x-m2ts", "ts" },
    { "audio/3gpp", "3gpp" },
    { "audio/3gpp2", "3g2" },
    { "application/x-mpeg", "amc" },
    { "audio/aac", "aac" },
    { "audio/aac", "adts" },
    { "audio/x-aac", "m4r" },
    { "audio/x-caf", "caf" },
    { "audio/x-gsm", "gsm" },
    { "audio/x-wav", "wav" },
    { "audio/vnd.wave", "wav" }
};

const char* MediaMIMETypeForExtension(std::string_view ext) {
    const char* systemType = MimeTypeForExtension(ext);
    if (systemType[0] != '\0') return systemType;
    for (const auto& entry : kCommonMediaTypes) {
        if (EqualIgnoringASCIICase(ext, entry.extension)) return entry.type;
    }
    return "";
}

constexpr auto kUsdzMimeType = "model/vnd.usdz+zip";
constexpr auto kUsdMimeType = "model/usd";
constexpr auto kPixarUsdMimeType = "model/vnd.pixar.usd";
constexpr auto kRealityMimeType = "model/vnd.reality";

bool IsSystemPreviewMIMEType(const NKWebKit::WtfAbi::StringImpl* impl) {
    return EqualsListedType(impl, kUsdzMimeType)
        || EqualsListedType(impl, kUsdMimeType)
        || EqualsListedType(impl, kPixarUsdMimeType)
        || (!NKWebKit::ProgramBuiltBefore(0x03000000) && EqualsListedType(impl, kRealityMimeType));
}

void AppendIfNotContains(NKWebKit::WtfAbi::Vector<NKWebKit::WtfAbi::String>& vector, const NKWebKit::WtfAbi::String& value) {
    for (unsigned i = 0; i < vector.size; ++i) {
        if (_ZN3WTF5equalEPKNS_10StringImplES2_(vector.buffer[i].impl, value.impl)) return;
    }
    vector.append(value);
}

NKWebKit::WtfAbi::String TrimmedExtension(const NKWebKit::WtfAbi::String& extension) {
    if (extension.impl && _ZNK3WTF10StringImpl10startsWithEDs(extension.impl, u'.')) {
        return _ZN3WTF10StringImpl9substringEjj(extension.impl, 1, extension.impl->length - 1);
    }
    return extension;
}

}  // namespace

extern "C" {

bool APS5_VABI _ZN7WebCore20LegacySchemeRegistry15isBuiltinSchemeERKN3WTF6StringE(const NKWebKit::WtfAbi::String& scheme) {
    std::lock_guard lock(g_schemeMutex);
    return IsBuiltinScheme(scheme.impl);
}

void APS5_VABI _ZN7WebCore20LegacySchemeRegistry24registerURLSchemeAsLocalERKN3WTF6StringE(const NKWebKit::WtfAbi::String& scheme) {
    std::lock_guard lock(g_schemeMutex);
    AddScheme(g_localSchemes, scheme.impl);
}

void APS5_VABI _ZN7WebCore20LegacySchemeRegistry25registerURLSchemeAsSecureERKN3WTF6StringE(const NKWebKit::WtfAbi::String& scheme) {
    std::lock_guard lock(g_schemeMutex);
    AddScheme(g_secureSchemes, scheme.impl);
}

void APS5_VABI _ZN7WebCore20LegacySchemeRegistry27registerURLSchemeAsNoAccessERKN3WTF6StringE(const NKWebKit::WtfAbi::String& scheme) {
    std::lock_guard lock(g_schemeMutex);
    AddScheme(g_noAccessSchemes, scheme.impl);
}

bool APS5_VABI _ZN7WebCore20LegacySchemeRegistry27shouldTreatURLSchemeAsLocalERKN3WTF6StringE(const NKWebKit::WtfAbi::String& scheme) {
    std::lock_guard lock(g_schemeMutex);
    return HasScheme(g_localSchemes, scheme.impl);
}

void APS5_VABI _ZN7WebCore20LegacySchemeRegistry30registerURLSchemeAsCORSEnabledERKN3WTF6StringE(const NKWebKit::WtfAbi::String& scheme) {
    std::lock_guard lock(g_schemeMutex);
    AddScheme(g_corsSchemes, scheme.impl);
}

void APS5_VABI _ZN7WebCore20LegacySchemeRegistry32registerURLSchemeAsEmptyDocumentERKN3WTF6StringE(const NKWebKit::WtfAbi::String& scheme) {
    std::lock_guard lock(g_schemeMutex);
    AddScheme(g_emptyDocSchemes, scheme.impl);
}

bool APS5_VABI _ZN7WebCore20LegacySchemeRegistry33shouldTreatURLSchemeAsCORSEnabledERKN3WTF6StringE(const NKWebKit::WtfAbi::String& scheme) {
    std::lock_guard lock(g_schemeMutex);
    return HasScheme(g_corsSchemes, scheme.impl);
}

bool APS5_VABI _ZN7WebCore20LegacySchemeRegistry34shouldLoadURLSchemeAsEmptyDocumentERKN3WTF6StringE(const NKWebKit::WtfAbi::String& scheme) {
    std::lock_guard lock(g_schemeMutex);
    return HasScheme(g_emptyDocSchemes, scheme.impl);
}

void APS5_VABI _ZN7WebCore20LegacySchemeRegistry34registerURLSchemeAsDisplayIsolatedERKN3WTF6StringE(const NKWebKit::WtfAbi::String& scheme) {
    std::lock_guard lock(g_schemeMutex);
    AddScheme(g_displayIsolatedSchemes, scheme.impl);
}

void APS5_VABI _ZN7WebCore20LegacySchemeRegistry35registerURLSchemeAsCachePartitionedERKN3WTF6StringE(const NKWebKit::WtfAbi::String& scheme) {
    std::lock_guard lock(g_schemeMutex);
    AddScheme(g_cachePartitionedSchemes, scheme.impl);
}

NKWebKit::WtfAbi::Vector<NKWebKit::WtfAbi::String> APS5_VABI _ZN7WebCore20LegacySchemeRegistry36allURLSchemesRegisteredAsCORSEnabledEv() {
    std::lock_guard lock(g_schemeMutex);
    NKWebKit::WtfAbi::Vector<NKWebKit::WtfAbi::String> result(static_cast<unsigned>(g_corsSchemes.size()));
    for (const auto& s : g_corsSchemes) {
        result.append(MakeString(s));
    }
    return result;
}

void APS5_VABI _ZN7WebCore20LegacySchemeRegistry36registerAsCanDisplayOnlyIfCanRequestERKN3WTF6StringE(const NKWebKit::WtfAbi::String& scheme) {
    std::lock_guard lock(g_schemeMutex);
    AddScheme(g_canDisplayOnlySchemes, scheme.impl);
}

void APS5_VABI _ZN7WebCore20LegacySchemeRegistry36registerURLSchemeAsAlwaysRevalidatedERKN3WTF6StringE(const NKWebKit::WtfAbi::String& scheme) {
    std::lock_guard lock(g_schemeMutex);
    AddScheme(g_alwaysRevalidatedSchemes, scheme.impl);
}

void APS5_VABI _ZN7WebCore20LegacySchemeRegistry40setDomainRelaxationForbiddenForURLSchemeEbRKN3WTF6StringE(bool forbidden, const NKWebKit::WtfAbi::String& scheme) {
    std::lock_guard lock(g_schemeMutex);
    if (forbidden) {
        AddScheme(g_domainRelaxationForbiddenSchemes, scheme.impl);
    } else {
        RemoveScheme(g_domainRelaxationForbiddenSchemes, scheme.impl);
    }
}

void APS5_VABI _ZN7WebCore20LegacySchemeRegistry49registerURLSchemeAsBypassingContentSecurityPolicyERKN3WTF6StringE(const NKWebKit::WtfAbi::String& scheme) {
    std::lock_guard lock(g_schemeMutex);
    AddScheme(g_cspBypassingSchemes, scheme.impl);
}

void APS5_VABI _ZN7WebCore20LegacySchemeRegistry57removeURLSchemeRegisteredAsBypassingContentSecurityPolicyERKN3WTF6StringE(const NKWebKit::WtfAbi::String& scheme) {
    std::lock_guard lock(g_schemeMutex);
    RemoveScheme(g_cspBypassingSchemes, scheme.impl);
}

void APS5_VABI _ZN7WebCore20LegacySchemeRegistry58registerURLSchemeAsAllowingDatabaseAccessInPrivateBrowsingERKN3WTF6StringE(const NKWebKit::WtfAbi::String& scheme) {
    std::lock_guard lock(g_schemeMutex);
    AddScheme(g_databaseAccessSchemes, scheme.impl);
}

const void* APS5_VABI _ZN7WebCore16MIMETypeRegistry12pdfMIMETypesEv(void* result) {
    return ReturnMimeTypes(result, NKWebKit::WebCoreAbi::PdfMimeTypeSet, {"application/pdf", "text/pdf"});
}

bool APS5_VABI _ZN7WebCore16MIMETypeRegistry13isXMLMIMETypeERKN3WTF6StringE(const NKWebKit::WtfAbi::String& mimeType) {
    return IsXMLMIMEType(mimeType.impl);
}

bool APS5_VABI _ZN7WebCore16MIMETypeRegistry14isTextMIMETypeERKN3WTF6StringE(const NKWebKit::WtfAbi::String& mimeType) {
    if (!mimeType.impl) return false;
    if (IsSupportedJavaScriptMIMEType(mimeType.impl)) return true;
    if (IsSupportedJSONMIMEType(mimeType.impl)) return true;
    if (StartsWithLettersIgnoringASCIICase(mimeType.impl, "text/")) {
        if (!EqualLettersIgnoringASCIICase(mimeType.impl, "text/html")
            && !EqualLettersIgnoringASCIICase(mimeType.impl, "text/xml")
            && !EqualLettersIgnoringASCIICase(mimeType.impl, "text/xsl")) {
            return true;
        }
    }
    return false;
}

NKWebKit::WtfAbi::Vector<NKWebKit::WtfAbi::String> APS5_VABI _ZN7WebCore16MIMETypeRegistry16allowedMIMETypesERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEES8_(
    const NKWebKit::WtfAbi::Vector<NKWebKit::WtfAbi::String>& mimeTypes,
    const NKWebKit::WtfAbi::Vector<NKWebKit::WtfAbi::String>& extensions) {
    NKWebKit::WtfAbi::Vector<NKWebKit::WtfAbi::String> result(mimeTypes.size + extensions.size);
    const auto appendIfNotContains = [&result](const NKWebKit::WtfAbi::String& candidate) {
        for (unsigned i = 0; i < result.size; ++i) {
            const auto* present = result.buffer[i].impl;
            if (!present || !candidate.impl) {
                if (present == candidate.impl) return;
                continue;
            }
            if (present->length != candidate.impl->length) continue;
            unsigned index = 0;
            while (index < present->length && GetChar(present, index) == GetChar(candidate.impl, index)) ++index;
            if (index == present->length) return;
        }
        result.append(candidate);
    };
    for (unsigned i = 0; i < mimeTypes.size; ++i) {
        const auto& mimeType = mimeTypes.buffer[i];
        appendIfNotContains(mimeType.impl ? _ZNK3WTF6String23convertToASCIILowercaseEv(&mimeType) : MakeStringNull());
    }
    for (unsigned i = 0; i < extensions.size; ++i) {
        if (extensions.buffer[i].impl) {
            std::string ext = ToString(extensions.buffer[i].impl);
            std::string_view view = ext;
            if (!view.empty() && view.front() == '.') {
                view.remove_prefix(1);
            }
            const char* mime = MimeTypeForExtension(view);
            if (mime[0] != '\0') {
                std::string s;
                for (std::size_t j = 0; mime[j] != '\0'; ++j) {
                    s.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(mime[j]))));
                }
                appendIfNotContains(MakeString(s));
            }
        }
    }
    return result;
}

bool APS5_VABI _ZN7WebCore16MIMETypeRegistry19isXMLEntityMIMETypeEN3WTF10StringViewE(NKWebKit::WtfAbi::StringView mimeType) {
    return EqualLettersIgnoringASCIICase(mimeType, "text/xml-external-parsed-entity")
        || EqualLettersIgnoringASCIICase(mimeType, "application/xml-external-parsed-entity");
}

bool APS5_VABI _ZN7WebCore16MIMETypeRegistry23isSupportedJSONMIMETypeERKN3WTF6StringE(const NKWebKit::WtfAbi::String& mimeType) {
    return IsSupportedJSONMIMEType(mimeType.impl);
}

const void* APS5_VABI _ZN7WebCore16MIMETypeRegistry23supportedImageMIMETypesEv(void* result) {
    if (NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V616)
        return ReturnMimeTypes(result, NKWebKit::WebCoreAbi::SupportedImageMimeTypeSet, {
            "image/apng",
            "image/bmp",
            "image/gif",
            "image/jpeg",
            "image/jpg",
            "image/png",
            "image/vnd.microsoft.icon",
            "image/webp",
            "image/x-icon",
            "image/x-xbitmap"
        });
    return ReturnMimeTypes(result, NKWebKit::WebCoreAbi::SupportedImageMimeTypeSet, {
        "image/apng",
        "image/bmp",
        "image/gif",
        "image/jpeg",
        "image/png",
        "image/vnd.microsoft.icon",
        "image/webp",
        "image/x-icon",
        "image/x-xbitmap"
    });
}

bool APS5_VABI _ZN7WebCore16MIMETypeRegistry24isSupportedImageMIMETypeERKN3WTF6StringE(const NKWebKit::WtfAbi::String& mimeType) {
    return IsSupportedImageMIMEType(mimeType.impl);
}

const void* APS5_VABI _ZN7WebCore16MIMETypeRegistry24unsupportedTextMIMETypesEv(void* result) {
    return ReturnMimeTypes(result, NKWebKit::WebCoreAbi::UnsupportedTextMimeTypeSet, {
        "text/calendar",
        "text/directory",
        "text/ldif",
        "text/qif",
        "text/rtf",
        "text/vcalendar",
        "text/vcard",
        "text/x-calendar",
        "text/x-csv",
        "text/x-qif",
        "text/x-vcalendar",
        "text/x-vcard",
        "text/x-vcf"
    });
}

bool APS5_VABI _ZN7WebCore16MIMETypeRegistry25isPDFOrPostScriptMIMETypeERKN3WTF6StringE(const NKWebKit::WtfAbi::String& mimeType) {
    if (!mimeType.impl) return false;
    return EqualsListedType(mimeType.impl, "application/pdf")
        || EqualsListedType(mimeType.impl, "text/pdf")
        || IsPostScriptMIMEType(mimeType.impl);
}

NKWebKit::WtfAbi::CaseInsensitiveStringSet* APS5_VABI _ZN7WebCore16MIMETypeRegistry26supportedNonImageMIMETypesEv() {
    return &NonImageMimeTypes();
}

bool APS5_VABI _ZN7WebCore16MIMETypeRegistry27isSupportedNonImageMIMETypeERKN3WTF6StringE(const NKWebKit::WtfAbi::String& mimeType) {
    NKWebKit::WebCoreAbi::MimeTypeInput input;
    return IsSupportedNonImageMIMEType(input.Read(mimeType));
}

bool APS5_VABI _ZN7WebCore16MIMETypeRegistry28isSupportedTextTrackMIMETypeERKN3WTF6StringE(const NKWebKit::WtfAbi::String& mimeType) {
    if (!mimeType.impl) return false;
    return EqualLettersIgnoringASCIICase(mimeType.impl, "text/vtt");
}

bool APS5_VABI _ZN7WebCore16MIMETypeRegistry29isSupportedJavaScriptMIMETypeERKN3WTF6StringE(const NKWebKit::WtfAbi::String& mimeType) {
    return IsSupportedJavaScriptMIMEType(mimeType.impl);
}

NKWebKit::WtfAbi::String APS5_VABI _ZN7WebCore16MIMETypeRegistry29preferredExtensionForMIMETypeERKN3WTF6StringE(const NKWebKit::WtfAbi::String& type) {
    const char* ext = PreferredExtensionForMIMEType(type.impl);
    if (ext[0] == '\0') {
        return MakeString("", 0);
    }
    return MakeString(ext);
}

NKWebKit::WtfAbi::String APS5_VABI _ZN7WebCore16MIMETypeRegistry30appendFileExtensionIfNecessaryERKN3WTF6StringES4_(
    const NKWebKit::WtfAbi::String& filename,
    const NKWebKit::WtfAbi::String& mimeType) {
    if (!filename.impl || filename.impl->length == 0) {
        return filename;
    }
    for (unsigned i = 0; i < filename.impl->length; ++i) {
        if (GetChar(filename.impl, i) == '.') {
            return filename;
        }
    }
    if (EqualIgnoringASCIICase(mimeType.impl, "application/octet-stream")) {
        return filename;
    }
    const char* ext = PreferredExtensionForMIMEType(mimeType.impl);
    if (ext[0] == '\0') {
        return filename;
    }
    const std::string_view extension(ext);
    const unsigned length = filename.impl->length;
    if (filename.impl->hashAndFlags & 4) {
        const auto* characters = static_cast<const unsigned char*>(filename.impl->data);
        std::vector<unsigned char> name(characters, characters + length);
        name.push_back('.');
        name.insert(name.end(), extension.begin(), extension.end());
        return _ZN3WTF10StringImpl6createEPKhj(name.data(), static_cast<unsigned>(name.size()));
    }
    const auto* characters = static_cast<const char16_t*>(filename.impl->data);
    std::u16string name(characters, characters + length);
    name.push_back(u'.');
    name.insert(name.end(), extension.begin(), extension.end());
    return _ZN3WTF10StringImpl6createEPKDsj(name.data(), static_cast<unsigned>(name.size()));
}

bool APS5_VABI _ZN7WebCore16MIMETypeRegistry32containsImageMIMETypeForEncodingERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEES8_(
    const NKWebKit::WtfAbi::Vector<NKWebKit::WtfAbi::String>& mimeTypes,
    const NKWebKit::WtfAbi::Vector<NKWebKit::WtfAbi::String>& extensions) {
    auto preferred = _ZN7WebCore16MIMETypeRegistry33preferredImageMIMETypeForEncodingERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEES8_(mimeTypes, extensions);
    return preferred.impl != nullptr;
}

NKWebKit::WtfAbi::String APS5_VABI _ZN7WebCore16MIMETypeRegistry33preferredImageMIMETypeForEncodingERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEES8_(
    const NKWebKit::WtfAbi::Vector<NKWebKit::WtfAbi::String>& mimeTypes,
    const NKWebKit::WtfAbi::Vector<NKWebKit::WtfAbi::String>& extensions) {
    auto allowed = _ZN7WebCore16MIMETypeRegistry16allowedMIMETypesERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEES8_(mimeTypes, extensions);
    for (unsigned i = 0; i < allowed.size; ++i) {
        if (allowed.buffer[i].impl && EqualIgnoringASCIICase(allowed.buffer[i].impl, "image/png")) {
            return NKWebKit::WtfAbi::String(allowed.buffer[i]);
        }
    }
    return MakeStringNull();
}

bool APS5_VABI _ZN7WebCore16MIMETypeRegistry34isSupportedImageVideoOrSVGMIMETypeERKN3WTF6StringE(const NKWebKit::WtfAbi::String& mimeType) {
    if (!mimeType.impl) return false;
    return IsSupportedImageMIMEType(mimeType.impl) || EqualLettersIgnoringASCIICase(mimeType.impl, "image/svg+xml");
}

NKWebKit::WtfAbi::String APS5_VABI _ZN7WebCore16MIMETypeRegistry15mimeTypeForPathERKN3WTF6StringE(const NKWebKit::WtfAbi::String& path) {
    const NKWebKit::WtfAbi::StringImpl* impl = path.impl;
    for (unsigned i = impl ? impl->length : 0; i > 0; --i) {
        if (GetChar(impl, i - 1) == '.') {
            const char* type = MimeTypeForExtension(ToString(impl, i));
            if (type[0] != '\0') return MakeString(type);
            break;
        }
    }
    return _ZN7WebCore15defaultMIMETypeEv();
}

bool APS5_VABI _ZN7WebCore16MIMETypeRegistry20isJavaAppletMIMETypeERKN3WTF6StringE(const NKWebKit::WtfAbi::String& mimeType) {
    return StartsWithLettersIgnoringASCIICase(mimeType.impl, "application/x-java-applet")
        || StartsWithLettersIgnoringASCIICase(mimeType.impl, "application/x-java-bean")
        || StartsWithLettersIgnoringASCIICase(mimeType.impl, "application/x-java-vm");
}

NKWebKit::WtfAbi::String APS5_VABI _ZN7WebCore16MIMETypeRegistry20mimeTypeForExtensionERKN3WTF6StringE(const NKWebKit::WtfAbi::String& extension) {
    return MakeString(MimeTypeForExtension(ToString(extension.impl)));
}

const NKWebKit::WtfAbi::CaseInsensitiveStringSet* APS5_VABI _ZN7WebCore16MIMETypeRegistry22systemPreviewMIMETypesEv() {
    if (!NKWebKit::ProgramBuiltBefore(0x06000000)) NotImplemented_nid_no_patch(__func__);
    if (NKWebKit::ProgramBuiltBefore(0x03000000)) {
        static const auto set = NKWebKit::WebCoreAbi::MakeMimeTypeSet608({kUsdzMimeType, kUsdMimeType, kPixarUsdMimeType});
        return &set.keys;
    }
    static const auto set = NKWebKit::WebCoreAbi::MakeMimeTypeSet({kUsdzMimeType, kUsdMimeType, kPixarUsdMimeType, kRealityMimeType});
    return &set;
}

bool APS5_VABI _ZN7WebCore16MIMETypeRegistry23isSystemPreviewMIMETypeERKN3WTF6StringE(const NKWebKit::WtfAbi::String& mimeType) {
    return IsSystemPreviewMIMEType(mimeType.impl);
}

NKWebKit::WtfAbi::String APS5_VABI _ZN7WebCore16MIMETypeRegistry25mediaMIMETypeForExtensionERKN3WTF6StringE(const NKWebKit::WtfAbi::String& extension) {
    return MakeString(MediaMIMETypeForExtension(ToString(extension.impl)));
}

bool APS5_VABI _ZN7WebCore16MIMETypeRegistry15canShowMIMETypeERKN3WTF6StringE(const NKWebKit::WtfAbi::String& mimeType) {
    NKWebKit::WebCoreAbi::MimeTypeInput input;
    const auto* impl = input.Read(mimeType);
    if (!impl) return false;
    if (IsSupportedImageMIMEType(impl)) return true;
    if (IsSupportedNonImageMIMEType(impl)) return true;
    if (HasJavaScriptTypeLetters(impl)) return IsSupportedJavaScriptMIMEType(impl) || StartsWithLettersIgnoringASCIICase(impl, "text/");
    if (IsSupportedJSONMIMEType(impl)) return true;
    if (StartsWithLettersIgnoringASCIICase(impl, "text/")) return !IsUnsupportedTextMIMEType(impl);
    if (NormalizeImageMIMEType(impl)[0] != '\0' || EqualIgnoringASCIICase(impl, "image/webp")) return false;
    NotImplemented_nid_no_patch(__func__);
}

NKWebKit::WtfAbi::Vector<NKWebKit::WtfAbi::String> APS5_VABI _ZN7WebCore16MIMETypeRegistry21extensionsForMIMETypeERKN3WTF6StringE(const NKWebKit::WtfAbi::String&) {
    return {};
}

NKWebKit::WtfAbi::Vector<NKWebKit::WtfAbi::String> APS5_VABI _ZN7WebCore16MIMETypeRegistry21allowedFileExtensionsERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEES8_(
    const NKWebKit::WtfAbi::Vector<NKWebKit::WtfAbi::String>& mimeTypes,
    const NKWebKit::WtfAbi::Vector<NKWebKit::WtfAbi::String>& extensions) {
    NKWebKit::WtfAbi::Vector<NKWebKit::WtfAbi::String> result;
    for (unsigned i = 0; i < mimeTypes.size; ++i) {
        auto perType = _ZN7WebCore16MIMETypeRegistry21extensionsForMIMETypeERKN3WTF6StringE(mimeTypes.buffer[i]);
        for (unsigned j = 0; j < perType.size; ++j) {
            AppendIfNotContains(result, perType.buffer[j]);
        }
    }
    for (unsigned i = 0; i < extensions.size; ++i) {
        auto trimmed = TrimmedExtension(extensions.buffer[i]);
        AppendIfNotContains(result, trimmed);
    }
    return result;
}

bool APS5_VABI _ZN7WebCore16MIMETypeRegistry24isSupportedMediaMIMETypeERKN3WTF6StringE(const NKWebKit::WtfAbi::String& mimeType) {
    if (!mimeType.impl || mimeType.impl->length == 0) return false;
    NotImplemented_nid_no_patch(__func__);
}

}

namespace NKWebKit::WebCoreAbi {

bool ShouldTreatURLSchemeAsNoAccess(const WtfAbi::StringImpl* scheme) {
    std::lock_guard lock(g_schemeMutex);
    return HasScheme(g_noAccessSchemes, scheme);
}

bool ShouldTreatURLSchemeAsSecure(const WtfAbi::StringImpl* scheme) {
    std::lock_guard lock(g_schemeMutex);
    return HasScheme(g_secureSchemes, scheme);
}

bool ShouldPartitionCacheForURLScheme(const WtfAbi::StringImpl* scheme) {
    std::lock_guard lock(g_schemeMutex);
    return HasScheme(g_cachePartitionedSchemes, scheme);
}

bool CanDisplayOnlyIfCanRequest(const WtfAbi::StringImpl* scheme) {
    std::lock_guard lock(g_schemeMutex);
    return HasScheme(g_canDisplayOnlySchemes, scheme);
}

bool ShouldTreatURLSchemeAsDisplayIsolated(const WtfAbi::StringImpl* scheme) {
    std::lock_guard lock(g_schemeMutex);
    return HasScheme(g_displayIsolatedSchemes, scheme);
}

}  // namespace NKWebKit::WebCoreAbi
