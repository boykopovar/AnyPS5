// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/MIMETypeCache.cpp
/*
 * Copyright (C) 2019-2021 Apple Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/include/MimeTypeCacheExports.hpp"
#include "prx/libSceNKWebKit/src/GuestValue.hpp"
#include "prx/libSceNKWebKit/src/RequiredWebKitVersion.hpp"
#include "prx/libSceNKWebKit/include/ContentTypeExports.hpp"
#include "prx/libSceNKWebKit/src/WtfHashMapStringAbi.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <cstring>
#include <new>
#include <string>
#include <string_view>
#include <vector>

using NKWebKit::WebCoreAbi::ContentType;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringView;

namespace NKWebKit::MimeTypeCacheAbi {
namespace {

constexpr std::u16string_view AsciiWhitespace = u" \t\n\f\r";

bool IsEmptyString(const String& string) {
    return !string.impl || !string.impl->length;
}

StringView ViewOf(const String& string) {
    return {string.impl->data, string.impl->length, (string.impl->hashAndFlags & 4) != 0};
}

std::u16string TextOf(const String& string) {
    if (!string.impl) return {};
    const StringView view = ViewOf(string);
    if (!view.is8Bit) return {static_cast<const char16_t*>(view.data), view.length};
    const auto* const characters = static_cast<const unsigned char*>(view.data);
    return {characters, characters + view.length};
}

std::vector<std::u16string> CodecsOf(const ContentType& contentType) {
    const std::u16string text = TextOf(_ZNK7WebCore11ContentType9parameterERKN3WTF6StringE(&contentType, &_ZN7WebCore11ContentType15codecsParameterEv()));
    std::vector<std::u16string> codecs;
    for (std::size_t start = 0; start < text.size();) {
        const std::size_t end = std::min(text.find(u',', start), text.size());
        if (end > start) {
            std::u16string codec = text.substr(start, end - start);
            const std::size_t first = codec.find_first_not_of(AsciiWhitespace);
            codecs.push_back(first == std::u16string::npos ? std::u16string() : codec.substr(first, codec.find_last_not_of(AsciiWhitespace) + 1 - first));
        }
        start = end + 1;
    }
    return codecs;
}

bool ShouldOverrideExtendedType(const String& containerType, const std::vector<std::u16string>& codecs) {
    constexpr std::u16string_view MpegAudio = u"audio/mpeg";
    const std::u16string type = TextOf(containerType);
    if (!std::ranges::equal(type, MpegAudio, {}, [](char16_t character) { return static_cast<char16_t>(character >= u'A' && character <= u'Z' ? character | 0x20 : character); })) return false;
    return codecs.size() == 1 && codecs[0] == u"mp3";
}

}  // namespace

unsigned HashIgnoringCase(const String& key) {
    const String lowercase = _ZN3WTF10StringImpl23convertToASCIILowercaseEv(key.impl);
    return WtfAbi::StringHashMapKeyHash(lowercase.impl);
}

unsigned BestTableSize(unsigned keyCount) {
    return WtfAbi::StringHashMapBestTableSize(keyCount);
}

unsigned char* AllocateTable(unsigned tableSize, std::size_t entrySize) {
    const std::size_t bytes = WtfAbi::StringHashMapMetadataSize + tableSize * entrySize;
    auto* const storage = static_cast<unsigned char*>(_ZN3WTF10fastMallocEm(bytes));
    std::memset(storage, 0, bytes);
    const unsigned metadata[] = {0, 0, tableSize - 1, tableSize};
    std::memcpy(storage, metadata, sizeof(metadata));
    return storage + sizeof(metadata);
}

TypeSet& MimeTypeCache::SupportedTypes() {
    if (!m_supportedTypes) {
        m_supportedTypes.emplace();
        try {
            InitializeCache(*m_supportedTypes);
        } catch (...) {
            m_supportedTypes.reset();
            throw;
        }
    }
    return *m_supportedTypes;
}

bool MimeTypeCache::SupportsContainerType(const String& containerType) {
    if (!IsAvailable() || IsEmptyString(containerType)) return false;
    if (IsUnsupportedContainerType(containerType)) return false;
    return IsStaticContainerType(ViewOf(containerType)) || SupportedTypes().Find(containerType);
}

SupportsType MimeTypeCache::CanDecodeType(const String& mimeType) {
    return Decode(CheckedGuest(&mimeType, "WebCore::MIMETypeCache::canDecodeType(WTF::String const&)"));
}

SupportsType MimeTypeCache::Decode(const String& mimeType) {
    if (IsEmptyString(mimeType)) return SupportsType::IsNotSupported;
    if (m_cachedResults) {
        if (const CachedResult* const cached = m_cachedResults->Find(mimeType)) return cached->value;
    }

    auto result = SupportsType::IsNotSupported;
    if (IsAvailable()) {
        const ContentType contentType{mimeType};
        const String containerType = _ZNK7WebCore11ContentType13containerTypeEv(&contentType);
        if (SupportsContainerType(containerType)) {
            const std::vector<std::u16string> codecs = CodecsOf(contentType);
            if (codecs.empty()) result = SupportsType::MayBeSupported;
            else if (ShouldOverrideExtendedType(containerType, codecs) || CanDecodeExtendedType(contentType)) result = SupportsType::IsSupported;
        }
    }

    if (!m_cachedResults) m_cachedResults.emplace();
    const auto added = m_cachedResults->Add(mimeType);
    if (added.isNewEntry) added.entry->value = result;
    return result;
}

void MimeTypeCache::AddSupportedTypes(std::span<const String> types) {
    if (!m_supportedTypes) m_supportedTypes.emplace();
    for (const String& type : types) {
        if (!type.impl) GuestFault_nid_no_patch("WebCore::MIMETypeCache::addSupportedTypes(WTF::Vector<WTF::String> const&)");
        m_supportedTypes->Add(type);
    }
}

}  // namespace NKWebKit::MimeTypeCacheAbi

using namespace NKWebKit::MimeTypeCacheAbi;

namespace {

template<typename TCache>
TCache& Checked(TCache* self, const char* function) {
    NKWebKit::RequireWebKitAfter610(function);
    return NKWebKit::CheckedGuest(self, function);
}

}  // namespace

extern "C" {

void APS5_VABI _ZN7WebCore13MIMETypeCacheC1Ev(NKWebKit::MimeTypeCacheAbi::MimeTypeCache* self) {
    new (&Checked(self, __func__)) MimeTypeCache;
}

void APS5_VABI _ZN7WebCore13MIMETypeCacheC1ERKS0_(NKWebKit::MimeTypeCacheAbi::MimeTypeCache* self, const NKWebKit::MimeTypeCacheAbi::MimeTypeCache& other) {
    new (&Checked(self, __func__)) MimeTypeCache(NKWebKit::CheckedGuest(&other, __func__));
}

void APS5_VABI _ZN7WebCore13MIMETypeCacheC2Ev(NKWebKit::MimeTypeCacheAbi::MimeTypeCache* self) {
    new (&Checked(self, __func__)) MimeTypeCache;
}

void APS5_VABI _ZN7WebCore13MIMETypeCacheC2ERKS0_(NKWebKit::MimeTypeCacheAbi::MimeTypeCache* self, const NKWebKit::MimeTypeCacheAbi::MimeTypeCache& other) {
    new (&Checked(self, __func__)) MimeTypeCache(NKWebKit::CheckedGuest(&other, __func__));
}

void APS5_VABI _ZN7WebCore13MIMETypeCacheD2Ev(NKWebKit::MimeTypeCacheAbi::MimeTypeCache* self) {
    Checked(self, __func__).MimeTypeCache::~MimeTypeCache();
}

void APS5_VABI _ZN7WebCore13MIMETypeCacheD0Ev(NKWebKit::MimeTypeCacheAbi::MimeTypeCache* self) {
    Checked(self, __func__).MimeTypeCache::~MimeTypeCache();
    MimeTypeCache::operator delete(self);
}

NKWebKit::MimeTypeCacheAbi::MimeTypeCache& APS5_VABI _ZN7WebCore13MIMETypeCacheaSERKS0_(NKWebKit::MimeTypeCacheAbi::MimeTypeCache* self, const NKWebKit::MimeTypeCacheAbi::MimeTypeCache& other) {
    MimeTypeCache& cache = Checked(self, __func__);
    return cache = NKWebKit::CheckedGuest(&other, __func__);
}

NKWebKit::MimeTypeCacheAbi::SupportsType APS5_VABI _ZN7WebCore13MIMETypeCache13canDecodeTypeERKN3WTF6StringE(NKWebKit::MimeTypeCacheAbi::MimeTypeCache* self, const NKWebKit::WtfAbi::String& mimeType) {
    MimeTypeCache& cache = Checked(self, __func__);
    return cache.Decode(NKWebKit::CheckedGuest(&mimeType, __func__));
}

NKWebKit::MimeTypeCacheAbi::TypeSet& APS5_VABI _ZN7WebCore13MIMETypeCache14supportedTypesEv(NKWebKit::MimeTypeCacheAbi::MimeTypeCache* self) {
    return Checked(self, __func__).MimeTypeCache::SupportedTypes();
}

void APS5_VABI _ZN7WebCore13MIMETypeCache17addSupportedTypesERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE(NKWebKit::MimeTypeCacheAbi::MimeTypeCache* self, const NKWebKit::WtfAbi::Vector<NKWebKit::WtfAbi::String>& newTypes) {
    MimeTypeCache& cache = Checked(self, __func__);
    const auto& types = NKWebKit::CheckedGuest(&newTypes, __func__);
    NKWebKit::RequireReadableGuest(types.buffer, types.size * sizeof(String), __func__);
    cache.AddSupportedTypes({types.buffer, types.size});
}

bool APS5_VABI _ZN7WebCore13MIMETypeCache21supportsContainerTypeERKN3WTF6StringE(NKWebKit::MimeTypeCacheAbi::MimeTypeCache* self, const NKWebKit::WtfAbi::String& containerType) {
    MimeTypeCache& cache = Checked(self, __func__);
    return cache.SupportsContainerType(NKWebKit::CheckedGuest(&containerType, __func__));
}

bool APS5_VABI _ZNK7WebCore13MIMETypeCache7isEmptyEv(const NKWebKit::MimeTypeCacheAbi::MimeTypeCache* self) {
    return Checked(self, __func__).IsEmpty();
}

}
