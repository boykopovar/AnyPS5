// Derived from Source/WebCore/loader/AdClickAttribution.cpp@c55364d53f971f63a709976f168d932d558b8909
/*
 * Copyright (C) 2019 Apple Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/include/AdClickAttributionExports.hpp"
#include "prx/libSceNKWebKit/include/UrlParserExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using NKWebKit::AdClickAbi::AdClickAttribution;
using NKWebKit::AdClickAbi::Conversion;
using NKWebKit::AdClickAbi::ExpectedConversion;
using NKWebKit::AdClickAbi::OptionalSeconds;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::StringView;
using NKWebKit::WtfAbi::URL;

constexpr std::uint32_t MaxEntropy = 63;
constexpr double SecondsPerDay = 24.0 * 60.0 * 60.0;
constexpr double MaxAge = SecondsPerDay * 7.0;
constexpr char PathPrefix[] = "/.well-known/ad-click-attribution/";

template<typename T> T ReadGuest(const T* source, const char* function) {
    T value{};
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(&value, source, sizeof(value));
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(function);
    return value;
}

template<typename T> void RequireWritable(T* destination, const char* function) {
    const int savedErrno = errno;
    const bool ok = GuestWritable_nid_no_patch(destination, sizeof(T));
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(function);
}

template<typename T> void WriteGuest(T* destination, const T& value, const char* function) {
    const int savedErrno = errno;
    const bool ok = GuestWritable_nid_no_patch(destination, sizeof(T)) && GuestCopyOut_nid_no_patch(destination, &value, sizeof(value));
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(function);
}

template<typename T> void AppendGuestElements(std::vector<T>& destination, const T* source, std::size_t count, const char* function) {
    if (count == 0) return;
    if (count > std::numeric_limits<std::size_t>::max() / sizeof(T)) GuestFault_nid_no_patch(function);
    const std::size_t totalBytes = count * sizeof(T);
    const auto base = reinterpret_cast<std::uintptr_t>(source);
    if (base == 0 || totalBytes - 1 > std::numeric_limits<std::uintptr_t>::max() - base) GuestFault_nid_no_patch(function);
    T chunk[4096 / sizeof(T)];
    for (std::size_t elements = 0; elements < count;) {
        const auto current = base + elements * sizeof(T);
        const std::size_t pageRemaining = std::size_t{4096} - current % std::size_t{4096};
        std::size_t step = pageRemaining / sizeof(T);
        if (step == 0) step = 1;
        step = std::min(step, std::min(std::size(chunk), count - elements));
        const int savedErrno = errno;
        const bool ok = GuestCopyIn_nid_no_patch(chunk, reinterpret_cast<const void*>(current), step * sizeof(T));
        errno = savedErrno;
        if (!ok) GuestFault_nid_no_patch(function);
        destination.insert(destination.end(), chunk, chunk + step);
        elements += step;
    }
}

struct OwnedString {
    bool present = false;
    bool is8Bit = true;
    std::vector<unsigned char> narrow;
    std::vector<char16_t> wide;
    StringImpl hostImpl{};

    StringView View() const {
        if (!present) return StringView{nullptr, 0, true};
        return {is8Bit ? static_cast<const void*>(narrow.data()) : static_cast<const void*>(wide.data()),
                static_cast<unsigned>(is8Bit ? narrow.size() : wide.size()), is8Bit};
    }

    StringImpl* HostImpl() {
        if (!present) return nullptr;
        hostImpl = StringImpl{2, static_cast<unsigned>(is8Bit ? narrow.size() : wide.size()),
                              is8Bit ? static_cast<const void*>(narrow.data()) : static_cast<const void*>(wide.data()),
                              is8Bit ? 4u : 0u};
        return &hostImpl;
    }
};

OwnedString CopyGuestString(const StringImpl* implPtr, const char* nullDataMessage, const char* function) {
    OwnedString owned;
    if (!implPtr) return owned;
    const StringImpl impl = ReadGuest(implPtr, function);
    owned.present = true;
    owned.is8Bit = (impl.hashAndFlags & 4u) != 0;
    if (!impl.length) return owned;
    if (!impl.data) throw std::invalid_argument(nullDataMessage);
    if (owned.is8Bit) AppendGuestElements(owned.narrow, static_cast<const unsigned char*>(impl.data), impl.length, function);
    else AppendGuestElements(owned.wide, static_cast<const char16_t*>(impl.data), impl.length, function);
    return owned;
}

struct Builder {
    std::u16string text;
    bool is8Bit = true;

    void Append(std::string_view literal) {
        for (const char unit : literal) text.push_back(static_cast<unsigned char>(unit));
    }

    void Append(StringView view) {
        if (view.length && !view.data) throw std::invalid_argument("WebCore::AdClickAttribution: string with null characters and a nonzero length");
        is8Bit = is8Bit && view.is8Bit;
        for (unsigned index = 0; index < view.length; ++index) text.push_back(NKWebKit::WtfAbi::CodeUnitAt(view, index));
    }

    void Append(const OwnedString& owned) {
        if (owned.present) Append(owned.View());
    }

    void AppendNumber(std::uint32_t number) {
        Append(std::to_string(number));
    }

    String ToString() const {
        if (text.size() > static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max())) throw std::length_error("WebCore::AdClickAttribution: string exceeds the maximum length");
        void* characters = nullptr;
        String result(NKWebKit::WtfAbi::CreateUninitialized(static_cast<unsigned>(text.size()), is8Bit, characters));
        for (std::size_t index = 0; index < text.size(); ++index) {
            if (is8Bit) static_cast<unsigned char*>(characters)[index] = static_cast<unsigned char>(text[index]);
            else static_cast<char16_t*>(characters)[index] = text[index];
        }
        return result;
    }
};

bool Equals(const OwnedString& owned, std::string_view literal) {
    if (!owned.present) return false;
    const StringView view = owned.View();
    if (view.length != literal.size()) return false;
    for (unsigned index = 0; index < view.length; ++index) {
        if (NKWebKit::WtfAbi::CodeUnitAt(view, index) != static_cast<unsigned char>(literal[index])) return false;
    }
    return true;
}

bool DomainIsEmpty(const OwnedString& domain) {
    return !domain.present || !domain.View().length || Equals(domain, "nullOrigin");
}

bool ConversionIsValid(const Conversion& conversion) {
    return conversion.data <= MaxEntropy && conversion.priority <= MaxEntropy;
}

bool IsValid(const AdClickAttribution& self, const OwnedString& source, const OwnedString& destination) {
    return self.conversion.engaged && ConversionIsValid(self.conversion.value) && self.campaignId <= MaxEntropy && !DomainIsEmpty(source) &&
           !DomainIsEmpty(destination) && self.earliestTimeToSend.engaged;
}

AdClickAttribution ReadAttribution(const AdClickAttribution* self, const char* function) {
    if (!self) throw std::invalid_argument("WebCore::AdClickAttribution: null this");
    return ReadGuest(self, function);
}

const Conversion& RequiredConversion(const AdClickAttribution& self) {
    if (!self.conversion.engaged) throw std::logic_error("WebCore::AdClickAttribution::urlForTesting: no conversion");
    return self.conversion.value;
}

URL Parse(const URL& base, const String& text) {
    URL url{};
    _ZN3WTF3URLC2ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&url, &base, &text, nullptr);
    return url;
}

URL ValidOrNull(URL url) {
    if (url.bits & 1) return url;
    NKWebKit::WtfAbi::Release(url.impl);
    return URL{};
}

double Now() {
    return _ZN3WTF8WallTime3nowEv().m_value;
}

double RandomNumber() {
    std::uint32_t bits = 0;
    _ZN3WTF29cryptographicallyRandomValuesEPvm(&bits, sizeof(bits));
    return static_cast<double>(bits) / (static_cast<double>(std::numeric_limits<std::uint32_t>::max()) + 1.0);
}

OwnedString CopyUrlString(const URL& url, const char* function) {
    return CopyGuestString(url.impl, "WebCore::AdClickAttribution: URL string with null characters and a nonzero length", function);
}

StringView Substring(const StringView& view, unsigned start, unsigned length) {
    if (start >= view.length) return StringView{nullptr, 0, true};
    const unsigned maxLength = view.length - start;
    if (length > maxLength) length = maxLength;
    const auto* bytes = static_cast<const unsigned char*>(view.data);
    return StringView{bytes + (view.is8Bit ? start : static_cast<std::size_t>(start) * 2u), length, view.is8Bit};
}

bool StartsWith(const StringView& view, std::string_view prefix) {
    if (view.length < prefix.size()) return false;
    for (unsigned index = 0; index < prefix.size(); ++index) {
        if (NKWebKit::WtfAbi::CodeUnitAt(view, index) != static_cast<unsigned char>(prefix[index])) return false;
    }
    return true;
}

bool ProtocolIsHttps(const URL& url, const StringView& whole) {
    constexpr std::string_view Protocol = "https";
    if (!(url.bits & 1)) return false;
    const unsigned schemeEnd = url.bits >> 6;
    for (unsigned index = 0; index < schemeEnd; ++index) {
        if (index >= Protocol.size() || index >= whole.length) return false;
        if ((NKWebKit::WtfAbi::CodeUnitAt(whole, index) | 0x20) != static_cast<unsigned char>(Protocol[index])) return false;
    }
    return schemeEnd == Protocol.size();
}

bool IsSpaceOrNewline(char16_t unit) {
    if (unit < 0x80) return unit == u' ' || (unit >= 0x9 && unit <= 0xD);
    return unit == 0x1680 || (unit >= 0x2000 && unit <= 0x200A) || unit == 0x2028 || unit == 0x205F || unit == 0x3000;
}

bool ToUInt64Strict(const StringView& view, std::uint64_t& value) {
    constexpr std::uint64_t Max = std::numeric_limits<std::uint64_t>::max();
    value = 0;
    if (!view.data) return false;
    unsigned index = 0;
    while (index < view.length && IsSpaceOrNewline(NKWebKit::WtfAbi::CodeUnitAt(view, index))) ++index;
    if (index < view.length && NKWebKit::WtfAbi::CodeUnitAt(view, index) == u'+') ++index;
    const auto isDigit = [&](unsigned at) {
        const char16_t unit = NKWebKit::WtfAbi::CodeUnitAt(view, at);
        return unit >= u'0' && unit <= u'9';
    };
    if (index >= view.length || !isDigit(index)) return false;
    std::uint64_t result = 0;
    while (index < view.length && isDigit(index)) {
        const std::uint64_t digit = NKWebKit::WtfAbi::CodeUnitAt(view, index) - u'0';
        if (result > Max / 10 || (result == Max / 10 && digit > Max % 10)) return false;
        result = 10 * result + digit;
        ++index;
    }
    while (index < view.length && IsSpaceOrNewline(NKWebKit::WtfAbi::CodeUnitAt(view, index))) ++index;
    if (index != view.length) return false;
    value = result;
    return true;
}

}

extern "C" {

ExpectedConversion* APS5_VABI _ZN7WebCore18AdClickAttribution22parseConversionRequestERKN3WTF3URLE(ExpectedConversion* result, const URL* redirectURL) {
    constexpr std::string_view Prefix = PathPrefix;
    constexpr unsigned DataSize = 2;
    constexpr unsigned PrioritySize = 2;
    if (!result) throw std::invalid_argument("WebCore::AdClickAttribution::parseConversionRequest: null result");
    if (!redirectURL) throw std::invalid_argument("WebCore::AdClickAttribution::parseConversionRequest: null URL");
    RequireWritable(result, __func__);
    const URL url = ReadGuest(redirectURL, __func__);
    const OwnedString ownedWhole = CopyUrlString(url, __func__);
    const StringView whole = ownedWhole.View();
    ExpectedConversion output{};
    std::memset(&output, 0, sizeof(output));
    const bool hasCredentials = url.passwordEnd > url.userStart;
    const bool hasQuery = url.queryEnd > url.pathEnd;
    const bool hasFragment = (url.bits & 1) && whole.length > url.queryEnd;
    if (!ProtocolIsHttps(url, whole) || hasCredentials || hasQuery || hasFragment) {
        WriteGuest(result, output, __func__);
        return result;
    }
    const unsigned pathStart = url.hostEnd + ((url.bits >> 3) & 7);
    const StringView path = Substring(whole, pathStart, url.pathEnd - pathStart);
    if (!path.length || !StartsWith(path, Prefix)) {
        WriteGuest(result, output, __func__);
        return result;
    }
    const unsigned prefixLength = static_cast<unsigned>(Prefix.size());
    std::uint64_t data = 0;
    if (path.length == prefixLength + DataSize) {
        if (ToUInt64Strict(Substring(path, prefixLength, DataSize), data) && data <= MaxEntropy) {
            output.value = Conversion{static_cast<std::uint32_t>(data), 0, false};
            output.has = true;
        }
        WriteGuest(result, output, __func__);
        return result;
    }
    if (path.length == prefixLength + DataSize + 1 + PrioritySize) {
        std::uint64_t priority = 0;
        if (ToUInt64Strict(Substring(path, prefixLength, DataSize), data) && data <= MaxEntropy &&
            ToUInt64Strict(Substring(path, prefixLength + DataSize + 1, PrioritySize), priority) && priority <= MaxEntropy) {
            output.value = Conversion{static_cast<std::uint32_t>(data), static_cast<std::uint32_t>(priority), false};
            output.has = true;
        }
        WriteGuest(result, output, __func__);
        return result;
    }
    WriteGuest(result, output, __func__);
    return result;
}

OptionalSeconds* APS5_VABI _ZN7WebCore18AdClickAttribution31convertAndGetEarliestTimeToSendEONS0_10ConversionE(OptionalSeconds* result, AdClickAttribution* self, const Conversion* conversion) {
    if (!result) throw std::invalid_argument("WebCore::AdClickAttribution::convertAndGetEarliestTimeToSend: null result");
    AdClickAttribution attribution = ReadAttribution(self, __func__);
    if (!conversion) throw std::invalid_argument("WebCore::AdClickAttribution::convertAndGetEarliestTimeToSend: null conversion");
    const Conversion incoming = ReadGuest(conversion, __func__);
    RequireWritable(result, __func__);
    OptionalSeconds output{};
    std::memset(&output, 0, sizeof(output));
    if (!ConversionIsValid(incoming) || (attribution.conversion.engaged && attribution.conversion.value.priority >= incoming.priority)) {
        WriteGuest(result, output, __func__);
        return result;
    }
    RequireWritable(self, __func__);
    attribution.conversion.value.data = incoming.data;
    attribution.conversion.value.priority = incoming.priority;
    attribution.conversion.value.wasSent = incoming.wasSent;
    attribution.conversion.engaged = true;
    const double seconds = SecondsPerDay + RandomNumber() * SecondsPerDay;
    attribution.earliestTimeToSend.value = Now() + seconds;
    attribution.earliestTimeToSend.engaged = true;
    output.value = seconds;
    output.engaged = true;
    WriteGuest(self, attribution, __func__);
    WriteGuest(result, output, __func__);
    return result;
}

bool APS5_VABI _ZNK7WebCore18AdClickAttribution21hasHigherPriorityThanERKS0_(const AdClickAttribution* self, const AdClickAttribution* other) {
    const AdClickAttribution attribution = ReadAttribution(self, __func__);
    if (!other) throw std::invalid_argument("WebCore::AdClickAttribution::hasHigherPriorityThan: null other");
    const AdClickAttribution target = ReadGuest(other, __func__);
    if (!target.conversion.engaged) return true;
    if (!attribution.conversion.engaged) return false;
    return attribution.conversion.value.priority > target.conversion.value.priority;
}

URL APS5_VABI _ZNK7WebCore18AdClickAttribution3urlEv(const AdClickAttribution* self) {
    const AdClickAttribution attribution = ReadAttribution(self, __func__);
    const OwnedString source = CopyGuestString(attribution.source, "WebCore::AdClickAttribution: string with null characters and a nonzero length", __func__);
    const OwnedString destination = CopyGuestString(attribution.destination, "WebCore::AdClickAttribution: string with null characters and a nonzero length", __func__);
    if (!IsValid(attribution, source, destination)) return URL{};
    Builder builder;
    builder.Append("https://");
    builder.Append(source);
    builder.Append(PathPrefix);
    builder.AppendNumber(attribution.conversion.value.data);
    builder.Append("/");
    builder.AppendNumber(attribution.campaignId);
    return ValidOrNull(Parse(URL{}, builder.ToString()));
}

URL APS5_VABI _ZNK7WebCore18AdClickAttribution13urlForTestingERKN3WTF3URLE(const AdClickAttribution* self, const URL* baseURL) {
    const AdClickAttribution attribution = ReadAttribution(self, __func__);
    if (!baseURL) throw std::invalid_argument("WebCore::AdClickAttribution::urlForTesting: null base URL");
    const URL base = ReadGuest(baseURL, __func__);
    OwnedString ownedBase = CopyUrlString(base, __func__);
    const OwnedString source = CopyGuestString(attribution.source, "WebCore::AdClickAttribution: string with null characters and a nonzero length", __func__);
    if (!Equals(source, "localhost") && !Equals(source, "127.0.0.1")) return URL{};
    const Conversion& conversion = RequiredConversion(attribution);
    Builder builder;
    builder.Append("?conversion=");
    builder.AppendNumber(conversion.data);
    builder.Append("&campaign=");
    builder.AppendNumber(attribution.campaignId);
    if (base.queryEnd > base.pathEnd) {
        builder.Append("&");
        builder.Append(Substring(ownedBase.View(), base.pathEnd + 1, base.queryEnd - (base.pathEnd + 1)));
    }
    URL safeBase = base;
    safeBase.impl = ownedBase.HostImpl();
    return Parse(safeBase, builder.ToString());
}

URL APS5_VABI _ZNK7WebCore18AdClickAttribution8referrerEv(const AdClickAttribution* self) {
    const AdClickAttribution attribution = ReadAttribution(self, __func__);
    const OwnedString source = CopyGuestString(attribution.source, "WebCore::AdClickAttribution: string with null characters and a nonzero length", __func__);
    const OwnedString destination = CopyGuestString(attribution.destination, "WebCore::AdClickAttribution: string with null characters and a nonzero length", __func__);
    if (!IsValid(attribution, source, destination)) return URL{};
    Builder builder;
    builder.Append("https://");
    builder.Append(destination);
    builder.Append("/");
    return ValidOrNull(Parse(URL{}, builder.ToString()));
}

void APS5_VABI _ZN7WebCore18AdClickAttribution13markAsExpiredEv(AdClickAttribution* self) {
    AdClickAttribution attribution = ReadAttribution(self, __func__);
    attribution.timeOfAdClick = 0.0;
    WriteGuest(self, attribution, __func__);
}

bool APS5_VABI _ZNK7WebCore18AdClickAttribution10hasExpiredEv(const AdClickAttribution* self) {
    return Now() > ReadAttribution(self, __func__).timeOfAdClick + MaxAge;
}

void APS5_VABI _ZN7WebCore18AdClickAttribution20markConversionAsSentEv(AdClickAttribution* self) {
    AdClickAttribution attribution = ReadAttribution(self, __func__);
    if (!attribution.conversion.engaged) return;
    attribution.conversion.value.wasSent = true;
    WriteGuest(self, attribution, __func__);
}

bool APS5_VABI _ZNK7WebCore18AdClickAttribution17wasConversionSentEv(const AdClickAttribution* self) {
    const AdClickAttribution attribution = ReadAttribution(self, __func__);
    return attribution.conversion.engaged && attribution.conversion.value.wasSent;
}

String APS5_VABI _ZNK7WebCore18AdClickAttribution8toStringEv(const AdClickAttribution* self) {
    const AdClickAttribution attribution = ReadAttribution(self, __func__);
    const OwnedString source = CopyGuestString(attribution.source, "WebCore::AdClickAttribution: string with null characters and a nonzero length", __func__);
    const OwnedString destination = CopyGuestString(attribution.destination, "WebCore::AdClickAttribution: string with null characters and a nonzero length", __func__);
    Builder builder;
    builder.Append("Source: ");
    builder.Append(source);
    builder.Append("\nDestination: ");
    builder.Append(destination);
    builder.Append("\nCampaign ID: ");
    builder.AppendNumber(attribution.campaignId);
    if (attribution.conversion.engaged) {
        builder.Append("\nConversion data: ");
        builder.AppendNumber(attribution.conversion.value.data);
        builder.Append("\nConversion priority: ");
        builder.AppendNumber(attribution.conversion.value.priority);
        builder.Append("\nConversion earliest time to send: ");
        if (!attribution.earliestTimeToSend.engaged) {
            builder.Append("Not set");
        } else {
            const double secondsUntilSend = attribution.earliestTimeToSend.value - Now();
            builder.Append(secondsUntilSend >= SecondsPerDay && secondsUntilSend <= 2.0 * SecondsPerDay ? "Within 24-48 hours" : "Outside 24-48 hours");
        }
        builder.Append("\nConversion request sent: ");
        builder.Append(attribution.conversion.value.wasSent ? "true" : "false");
    } else {
        builder.Append("\nNo conversion data.");
    }
    builder.Append("\n");
    return builder.ToString();
}

}
