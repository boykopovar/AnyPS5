// Derived from https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/graphics/iso/ISOBox.cpp
// Derived from https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/graphics/iso/ISOOriginalFormatBox.cpp
// Derived from https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/graphics/iso/ISOOriginalFormatBox.h
/*
 * Copyright (C) 2017 Apple Inc. All rights reserved.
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
// Derived from https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/graphics/iso/ISOBox.h
/*
 * Copyright (C) 2017 Apple Inc. All rights reserved.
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
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/iso/ISOVTTCue.cpp
/*
 * Copyright (C) 2014-2020 Apple Inc. All rights reserved.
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
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/iso/ISOVTTCue.h
/*
 * Copyright (C) 2014-2020 Apple Inc. All rights reserved.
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
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/IsoBoxExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/FastAllocated.hpp"
#include "prx/libSceNKWebKit/src/GuestValue.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <new>
#include <type_traits>
#include <utility>

namespace NKWebKit::IsoAbi {

namespace {

using JscAbi::BytesOf;
using JscAbi::DataBytes;
using JscAbi::DataView;
using JscAbi::ReadBigEndian;
using MediaAbi::MediaTime;
using WtfAbi::FastAllocated;
using WtfAbi::String;

constexpr std::uint32_t FourCC(const char (&name)[5]) {
    std::uint32_t code = 0;
    for (std::size_t i = 0; i < 4; ++i) code = code << 8 | static_cast<std::uint8_t>(name[i]);
    return code;
}

bool ReadSizeAndType(std::uint64_t& size, std::uint32_t& type, const DataBytes& view, std::uint32_t& offset) {
    const auto rest = static_cast<std::uint32_t>(view.byteLength - offset);
    std::uint32_t shortSize = 0;
    if (!ReadBigEndian(shortSize, view, offset)) return false;
    size = shortSize;
    if (!ReadBigEndian(type, view, offset)) return false;
    if (size == 1 && !ReadBigEndian(size, view, offset)) return false;
    if (ProgramWebKitVersion() == WebKitVersion::V616) size = !size || size > rest ? rest : size;
    else if (!size) size = view.byteLength;
    return true;
}

void Assign(ByteVector& target, const ByteVector& source) {
    if (&target == &source) return;
    if (source.size > target.capacity) {
        target.clear();
        ByteVector grown(source.size);
        target.swap(grown);
    }
    std::copy(source.begin(), source.end(), target.begin());
    target.size = source.size;
}

class IsoBox : public FastAllocated {
public:
    IsoBox() = default;
    IsoBox(const IsoBox&) = default;
    IsoBox& operator=(const IsoBox& other) {
        m_size = other.m_size;
        m_boxType = other.m_boxType;
        Assign(m_extendedType, other.m_extendedType);
        return *this;
    }
    APS5_VABI virtual ~IsoBox() noexcept(false) {}

    virtual bool APS5_VABI Parse(DataView& view, std::uint32_t& offset) {
        return ParseHeader(BytesOf(&view), CheckedGuest(&offset, "WebCore::ISOBox::parse(JSC::DataView&, unsigned int&)"));
    }

    bool Read(DataView& view, std::uint32_t& offset) {
        std::uint32_t localOffset = offset;
        if (!Parse(view, localOffset)) return false;
        offset += static_cast<std::uint32_t>(m_size);
        return true;
    }
    bool ParseHeader(const DataBytes& view, std::uint32_t& offset) {
        if (!ReadSizeAndType(m_size, m_boxType, view, offset)) return false;
        if (m_boxType != FourCC("uuid")) return true;
        std::array<std::uint8_t, 16> extendedType;
        if (JscAbi::ReadBytes(extendedType, view, offset)) GuestFault_nid_no_patch(__func__);
        return false;
    }

protected:
    std::uint64_t m_size{0};
    std::uint32_t m_boxType{0};
    ByteVector m_extendedType;
};

class IsoFullBox final : public IsoBox {
public:
    IsoFullBox() = default;
    IsoFullBox(const IsoFullBox&) = default;
    IsoFullBox& operator=(const IsoFullBox&) = default;
    APS5_VABI ~IsoFullBox() override = default;

    bool APS5_VABI Parse(DataView& view, std::uint32_t& offset) override {
        const DataBytes bytes = BytesOf(&view);
        RequireWritableGuest(&offset, sizeof(offset), "WebCore::ISOFullBox::parse(JSC::DataView&, unsigned int&)");
        std::uint32_t versionAndFlags = 0;
        if (!ParseHeader(bytes, offset) || !ReadBigEndian(versionAndFlags, bytes, offset)) return false;
        m_version = static_cast<std::uint8_t>(versionAndFlags >> 24);
        m_flags = versionAndFlags & 0xFFFFFF;
        return true;
    }

private:
    std::uint8_t m_version{0};
    std::uint32_t m_flags{0};
};

class IsoOriginalFormatBox final : public IsoBox {
public:
    IsoOriginalFormatBox() = default;
    IsoOriginalFormatBox(const IsoOriginalFormatBox&) = default;
    IsoOriginalFormatBox& operator=(const IsoOriginalFormatBox&) = default;
    APS5_VABI ~IsoOriginalFormatBox() override = default;

    bool APS5_VABI Parse(DataView& view, std::uint32_t& offset) override {
        RequireWritableGuest(this, sizeof(*this), __func__);
        const DataBytes bytes = BytesOf(&view);
        RequireWritableGuest(&offset, sizeof(offset), "WebCore::ISOOriginalFormatBox::parse(JSC::DataView&, unsigned int&)");
        return ParseHeader(bytes, offset) && ReadBigEndian(m_dataFormat, bytes, offset);
    }

private:
    std::uint32_t m_dataFormat{0};
};

class IsoStringBox final : public IsoBox {
public:
    APS5_VABI ~IsoStringBox() override = default;

    std::uint32_t BoxType() const { return m_boxType; }
    const String& Contents() const { return m_contents; }

    bool APS5_VABI Parse(DataView& view, std::uint32_t& offset) override {
        const DataBytes bytes = BytesOf(&view);
        std::uint32_t localOffset = offset;
        if (!ParseHeader(bytes, localOffset)) return false;
        const std::uint64_t characterCount = m_size - (localOffset - offset);
        if (!characterCount) {
            m_contents = String(WtfAbi::EmptyStringImpl());
            return true;
        }
        if (characterCount > std::numeric_limits<std::uint32_t>::max() && ProgramWebKitVersion() != WebKitVersion::V616) GuestFault_nid_no_patch(__func__);
        if (characterCount > bytes.byteLength - localOffset) return false;
        RequireReadableGuest(bytes.baseAddress + localOffset, characterCount, JscAbi::DataViewName);
        m_contents = _ZN3WTF6String8fromUTF8EPKhm(bytes.baseAddress + localOffset, characterCount);
        offset = JscAbi::CheckedOffset(localOffset + characterCount);
        return true;
    }

private:
    String m_contents;
};

class IsoWebVTTCue final : public IsoBox {
public:
    IsoWebVTTCue(const MediaTime& presentationTime, const MediaTime& duration) : m_presentationTime(presentationTime), m_duration(duration) {}
    IsoWebVTTCue(const MediaTime& presentationTime, const MediaTime& duration, String&& identifier, String&& cueText, String&& settings, String&& sourceID, String&& originalStartTime)
        : m_presentationTime(presentationTime)
        , m_duration(duration)
        , m_sourceID(std::move(sourceID))
        , m_identifier(std::move(identifier))
        , m_originalStartTime(std::move(originalStartTime))
        , m_settings(std::move(settings))
        , m_cueText(std::move(cueText)) {}
    IsoWebVTTCue(const IsoWebVTTCue&) = default;
    IsoWebVTTCue& operator=(const IsoWebVTTCue&) = default;
    APS5_VABI ~IsoWebVTTCue() override = default;

    bool APS5_VABI Parse(DataView& view, std::uint32_t& offset) override {
        RequireWritableGuest(&offset, sizeof(offset), "WebCore::ISOWebVTTCue::parse(JSC::DataView&, unsigned int&)");
        if (!ParseHeader(BytesOf(&view), offset)) return false;
        IsoStringBox stringBox;
        while (stringBox.Read(view, offset)) {
            if (String* const member = MemberFor(stringBox.BoxType())) *member = stringBox.Contents();
        }
        return true;
    }

private:
    String* MemberFor(std::uint32_t boxType) {
        switch (boxType) {
        case FourCC("vsid"):
            return &m_sourceID;
        case FourCC("iden"):
            return &m_identifier;
        case FourCC("ctim"):
            return &m_originalStartTime;
        case FourCC("sttg"):
            return &m_settings;
        case FourCC("payl"):
            return &m_cueText;
        default:
            return nullptr;
        }
    }

    MediaTime m_presentationTime;
    MediaTime m_duration;
    String m_sourceID;
    String m_identifier;
    String m_originalStartTime;
    String m_settings;
    String m_cueText;
};

struct LegacyPeekResult {
    bool engaged;
    alignas(8) std::uint32_t boxType;
    std::uint64_t size;
};

template<typename TResult>
void StorePeekResult(void* result, const DataBytes& view, std::uint32_t offset, const char* caller) {
    auto* const target = static_cast<TResult*>(result);
    TResult peeked{};
    peeked.engaged = ReadSizeAndType(peeked.size, peeked.boxType, view, offset);
    if (peeked.engaged) StoreGuest(target, peeked, caller);
    else CheckedGuest(target, caller).engaged = false;
}

void ConstructCue(WebVTTCue* self, const MediaTime* presentationTime, const MediaTime* duration, std::array<String*, 5> strings, const char* function) {
    RequireWritableGuest(self, sizeof(*self), function);
    const MediaTime times[] = {CheckedGuest(presentationTime, function), CheckedGuest(duration, function)};
    for (String* const string : strings) RequireWritableGuest(string, sizeof(*string), function);
    const auto construct = [&](String& identifier, String& cueText, String& settings, String& sourceID, String& originalStartTime) {
        new (self) IsoWebVTTCue(times[0], times[1], std::move(identifier), std::move(cueText), std::move(settings), std::move(sourceID), std::move(originalStartTime));
    };
    const auto [first, second, third, fourth, fifth] = strings;
    if (ProgramWebKitVersion() == WebKitVersion::V610) construct(*second, *fifth, *fourth, *first, *third);
    else construct(*first, *second, *third, *fourth, *fifth);
}

static_assert(offsetof(LegacyPeekResult, boxType) == 8);
static_assert(offsetof(LegacyPeekResult, size) == 16);
static_assert(sizeof(IsoBox) == sizeof(Box));
static_assert(sizeof(IsoFullBox) == sizeof(FullBox));
static_assert(sizeof(IsoOriginalFormatBox) == sizeof(OriginalFormatBox));
static_assert(alignof(IsoOriginalFormatBox) == alignof(OriginalFormatBox));
static_assert(sizeof(IsoWebVTTCue) == sizeof(WebVTTCue));

template<typename TBox, typename TRecord>
auto& As(TRecord* record, const char* function) {
    return CheckedGuest(reinterpret_cast<std::conditional_t<std::is_const_v<TRecord>, const TBox, TBox>*>(record), function);
}

}  // namespace

}  // namespace NKWebKit::IsoAbi

using namespace NKWebKit::IsoAbi;
using NKWebKit::JscAbi::DataView;
using NKWebKit::MediaAbi::MediaTime;
using NKWebKit::WtfAbi::String;

extern "C" {

void APS5_VABI _ZN7WebCore6ISOBoxC1Ev(Box* self) {
    new (&As<IsoBox>(self, __func__)) IsoBox;
}

void APS5_VABI _ZN7WebCore6ISOBoxC2Ev(Box* self) {
    new (&As<IsoBox>(self, __func__)) IsoBox;
}

void APS5_VABI _ZN7WebCore6ISOBoxC1ERKS0_(Box* self, const Box& other) {
    new (&As<IsoBox>(self, __func__)) IsoBox(As<IsoBox>(&other, __func__));
}

void APS5_VABI _ZN7WebCore6ISOBoxC2ERKS0_(Box* self, const Box& other) {
    new (&As<IsoBox>(self, __func__)) IsoBox(As<IsoBox>(&other, __func__));
}

void APS5_VABI _ZN7WebCore6ISOBoxD0Ev(Box* self) {
    As<IsoBox>(self, __func__).IsoBox::~IsoBox();
    _ZN3WTF8fastFreeEPv(self);
}

void APS5_VABI _ZN7WebCore6ISOBoxD1Ev(Box* self) {
    As<IsoBox>(self, __func__).IsoBox::~IsoBox();
}

void APS5_VABI _ZN7WebCore6ISOBoxD2Ev(Box* self) {
    As<IsoBox>(self, __func__).IsoBox::~IsoBox();
}

bool APS5_VABI _ZN7WebCore6ISOBox4readERN3JSC8DataViewE(Box* self, DataView& view) {
    std::uint32_t offset = 0;
    return As<IsoBox>(self, __func__).Parse(view, offset);
}

bool APS5_VABI _ZN7WebCore6ISOBox4readERN3JSC8DataViewERj(Box* self, DataView& view, std::uint32_t& offset) {
    return As<IsoBox>(self, __func__).Read(view, NKWebKit::CheckedGuest(&offset, __func__));
}

bool APS5_VABI _ZN7WebCore6ISOBox5parseERN3JSC8DataViewERj(Box* self, DataView& view, std::uint32_t& offset) {
    return As<IsoBox>(self, __func__).ParseHeader(BytesOf(&view), NKWebKit::CheckedGuest(&offset, __func__));
}

void* APS5_VABI _ZN7WebCore6ISOBox7peekBoxERN3JSC8DataViewEj(void* result, const DataView& view, std::uint32_t offset) {
    const bool isLegacy = NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610;
    (isLegacy ? StorePeekResult<LegacyPeekResult> : StorePeekResult<PeekResult>)(result, NKWebKit::JscAbi::BytesOf(&view), offset, __func__);
    return result;
}

void APS5_VABI _ZN7WebCore10ISOFullBoxC1Ev(FullBox* self) {
    new (&As<IsoFullBox>(self, __func__)) IsoFullBox;
}

void APS5_VABI _ZN7WebCore10ISOFullBoxC2Ev(FullBox* self) {
    new (&As<IsoFullBox>(self, __func__)) IsoFullBox;
}

void APS5_VABI _ZN7WebCore10ISOFullBoxC1ERKS0_(FullBox* self, const FullBox& other) {
    new (&As<IsoFullBox>(self, __func__)) IsoFullBox(As<IsoFullBox>(&other, __func__));
}

void APS5_VABI _ZN7WebCore10ISOFullBoxC2ERKS0_(FullBox* self, const FullBox& other) {
    new (&As<IsoFullBox>(self, __func__)) IsoFullBox(As<IsoFullBox>(&other, __func__));
}

FullBox& APS5_VABI _ZN7WebCore10ISOFullBoxaSERKS0_(FullBox* self, const FullBox& other) {
    As<IsoFullBox>(self, __func__) = As<IsoFullBox>(&other, __func__);
    return *self;
}

void APS5_VABI _ZN7WebCore10ISOFullBoxD0Ev(FullBox* self) {
    delete &As<IsoFullBox>(self, __func__);
}

void APS5_VABI _ZN7WebCore10ISOFullBoxD1Ev(FullBox* self) {
    As<IsoFullBox>(self, __func__).~IsoFullBox();
}

void APS5_VABI _ZN7WebCore10ISOFullBoxD2Ev(FullBox* self) {
    As<IsoFullBox>(self, __func__).~IsoFullBox();
}

bool APS5_VABI _ZN7WebCore10ISOFullBox5parseERN3JSC8DataViewERj(FullBox* self, DataView& view, std::uint32_t& offset) {
    return As<IsoFullBox>(self, __func__).IsoFullBox::Parse(view, offset);
}

void APS5_VABI _ZN7WebCore20ISOOriginalFormatBoxC1Ev(OriginalFormatBox* self) {
    new (&As<IsoOriginalFormatBox>(self, __func__)) IsoOriginalFormatBox;
}

void APS5_VABI _ZN7WebCore20ISOOriginalFormatBoxC2Ev(OriginalFormatBox* self) {
    new (&As<IsoOriginalFormatBox>(self, __func__)) IsoOriginalFormatBox;
}

void APS5_VABI _ZN7WebCore20ISOOriginalFormatBoxC1ERKS0_(OriginalFormatBox* self, const OriginalFormatBox& other) {
    new (&As<IsoOriginalFormatBox>(self, __func__)) IsoOriginalFormatBox(As<IsoOriginalFormatBox>(&other, __func__));
}

void APS5_VABI _ZN7WebCore20ISOOriginalFormatBoxC2ERKS0_(OriginalFormatBox* self, const OriginalFormatBox& other) {
    new (&As<IsoOriginalFormatBox>(self, __func__)) IsoOriginalFormatBox(As<IsoOriginalFormatBox>(&other, __func__));
}

OriginalFormatBox& APS5_VABI _ZN7WebCore20ISOOriginalFormatBoxaSERKS0_(OriginalFormatBox* self, const OriginalFormatBox& other) {
    As<IsoOriginalFormatBox>(self, __func__) = As<IsoOriginalFormatBox>(&other, __func__);
    return *self;
}

void APS5_VABI _ZN7WebCore20ISOOriginalFormatBoxD0Ev(OriginalFormatBox* self) {
    delete &As<IsoOriginalFormatBox>(self, __func__);
}

void APS5_VABI _ZN7WebCore20ISOOriginalFormatBoxD1Ev(OriginalFormatBox* self) {
    As<IsoOriginalFormatBox>(self, __func__).~IsoOriginalFormatBox();
}

void APS5_VABI _ZN7WebCore20ISOOriginalFormatBoxD2Ev(OriginalFormatBox* self) {
    As<IsoOriginalFormatBox>(self, __func__).~IsoOriginalFormatBox();
}

bool APS5_VABI _ZN7WebCore20ISOOriginalFormatBox5parseERN3JSC8DataViewERj(OriginalFormatBox* self, DataView& view, std::uint32_t& offset) {
    return As<IsoOriginalFormatBox>(self, __func__).IsoOriginalFormatBox::Parse(view, offset);
}

void APS5_VABI _ZN7WebCore12ISOWebVTTCueC1ERKN3WTF9MediaTimeES4_(WebVTTCue* self, const MediaTime& presentationTime, const MediaTime& duration) {
    new (&As<IsoWebVTTCue>(self, __func__)) IsoWebVTTCue(NKWebKit::CheckedGuest(&presentationTime, __func__), NKWebKit::CheckedGuest(&duration, __func__));
}

void APS5_VABI _ZN7WebCore12ISOWebVTTCueC2ERKN3WTF9MediaTimeES4_(WebVTTCue* self, const MediaTime& presentationTime, const MediaTime& duration) {
    new (&As<IsoWebVTTCue>(self, __func__)) IsoWebVTTCue(NKWebKit::CheckedGuest(&presentationTime, __func__), NKWebKit::CheckedGuest(&duration, __func__));
}

void APS5_VABI _ZN7WebCore12ISOWebVTTCueC1EON3WTF9MediaTimeES3_ONS1_6StringES5_S5_S5_S5_(WebVTTCue* self, MediaTime&& presentationTime, MediaTime&& duration, String&& first, String&& second, String&& third, String&& fourth, String&& fifth) {
    ConstructCue(self, &presentationTime, &duration, {&first, &second, &third, &fourth, &fifth}, __func__);
}

void APS5_VABI _ZN7WebCore12ISOWebVTTCueC2EON3WTF9MediaTimeES3_ONS1_6StringES5_S5_S5_S5_(WebVTTCue* self, MediaTime&& presentationTime, MediaTime&& duration, String&& first, String&& second, String&& third, String&& fourth, String&& fifth) {
    ConstructCue(self, &presentationTime, &duration, {&first, &second, &third, &fourth, &fifth}, __func__);
}

void APS5_VABI _ZN7WebCore12ISOWebVTTCueC1ERKS0_(WebVTTCue* self, const WebVTTCue& other) {
    new (&As<IsoWebVTTCue>(self, __func__)) IsoWebVTTCue(As<IsoWebVTTCue>(&other, __func__));
}

void APS5_VABI _ZN7WebCore12ISOWebVTTCueC2ERKS0_(WebVTTCue* self, const WebVTTCue& other) {
    new (&As<IsoWebVTTCue>(self, __func__)) IsoWebVTTCue(As<IsoWebVTTCue>(&other, __func__));
}

WebVTTCue& APS5_VABI _ZN7WebCore12ISOWebVTTCueaSERKS0_(WebVTTCue* self, const WebVTTCue& other) {
    As<IsoWebVTTCue>(self, __func__) = As<IsoWebVTTCue>(&other, __func__);
    return *self;
}

bool APS5_VABI _ZN7WebCore12ISOWebVTTCue5parseERN3JSC8DataViewERj(WebVTTCue* self, DataView& view, std::uint32_t& offset) {
    return As<IsoWebVTTCue>(self, __func__).IsoWebVTTCue::Parse(view, offset);
}

void APS5_VABI _ZN7WebCore12ISOWebVTTCueD0Ev(WebVTTCue* self) {
    delete &As<IsoWebVTTCue>(self, __func__);
}

void APS5_VABI _ZN7WebCore12ISOWebVTTCueD2Ev(WebVTTCue* self) {
    As<IsoWebVTTCue>(self, __func__).~IsoWebVTTCue();
}

}
