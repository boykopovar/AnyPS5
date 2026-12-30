/*
 * Copyright (C) 2003, 2006 Apple Inc.  All rights reserved.
 * Copyright (C) 2009, 2012 Google Inc. All rights reserved.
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

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceNKWebKit/include/FormDataExports.hpp"
#include "prx/libSceNKWebKit/include/HttpHeaderMapExports.hpp"
#include "prx/libSceNKWebKit/include/ResourceRequestExports.hpp"
#include "prx/libSceNKWebKit/include/ResourceResponseExports.hpp"
#include "prx/libSceNKWebKit/include/SecurityOriginExports.hpp"
#include "prx/libSceNKWebKit/include/SecurityOriginFromStringExports.hpp"
#include "prx/libSceNKWebKit/include/SecurityPolicyExports.hpp"
#include "prx/libSceNKWebKit/include/UrlParserExports.hpp"
#include "prx/libSceNKWebKit/include/InventoryExports.hpp"
#include "prx/libSceNKWebKit/include/PublicSuffixExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfValueExports.hpp"
#include "prx/libSceNKWebKit/src/LongReferrer.hpp"
#include "prx/libSceNKWebKit/src/NetworkLayout.hpp"
#include "prx/libSceNKWebKit/src/NetworkValueAbi.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/WtfVector.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <initializer_list>
#include <limits>
#include <map>
#include <memory>
#include <new>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <utility>

namespace NKWebKit::WebCoreAbi {

FormDataRefPtr::~FormDataRefPtr() { }

}

namespace {
using NKWebKit::OriginOfLongReferrer_nid_no_patch;
using NKWebKit::WebCoreAbi::LegacyResourceRequestBase;
using NKWebKit::WebCoreAbi::ResourceRequestBase;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::URL;

double defaultTimeoutInterval = 0;

void RequireReadableGuestBytes(const void* pointer, std::size_t bytes, const char* function) {
    if (!bytes) return;
    if (!pointer) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(pointer, bytes);
    if (!GuestReadable_nid_no_patch(pointer, bytes)) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
}

void CopyInGuest(void* destination, const void* source, std::size_t bytes, const char* function) {
    if (!bytes) return;
    RequireReadableGuestBytes(source, bytes, function);
    if (!GuestCopyIn_nid_no_patch(destination, source, bytes)) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
}

class GuestWriteScope {
public:
    GuestWriteScope(void* pointer, std::size_t bytes, const char* function, const char* nullMessage, bool requireReadable = true)
        : guard(pointer ? pointer : nullptr, pointer ? bytes : 0) {
        if (!pointer) throw std::invalid_argument(nullMessage);
        if (!bytes) return;
        if (requireReadable) RequireReadableGuestBytes(pointer, bytes, function);
        if (!guard.Open() || !GuestWritable_nid_no_patch(pointer, bytes))
            NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    }
    GuestWriteScope(const GuestWriteScope&) = delete;
    GuestWriteScope& operator=(const GuestWriteScope&) = delete;

private:
    GuestArena::HostWrite guard;
};

template<typename T>
class GuestWriteRef : private GuestWriteScope {
public:
    GuestWriteRef(T* pointer, const char* function, const char* nullMessage, bool requireReadable = true)
        : GuestWriteScope(pointer, sizeof(T), function, nullMessage, requireReadable), ptr(pointer) {}
    T& Ref() const { return *ptr; }

private:
    T* ptr;
};

void ValidateGuestStringImpl(const NKWebKit::WtfAbi::StringImpl* impl, const char* function) {
    if (!impl) return;
    NKWebKit::WtfAbi::StringImpl header{};
    CopyInGuest(&header, impl, sizeof(header), function);
    if (!header.length) return;
    const bool is8Bit = (header.hashAndFlags & 4) != 0;
    const std::size_t unitSize = is8Bit ? 1 : sizeof(char16_t);
    if (header.length > std::numeric_limits<std::size_t>::max() / unitSize)
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    RequireReadableGuestBytes(header.data, static_cast<std::size_t>(header.length) * unitSize, function);
}

class StringScopes {
public:
    explicit StringScopes(const char* name) : function(name) {}

    void OpenBytes(void* pointer, std::size_t bytes, const char* nullMessage) { scopes.emplace_back(pointer, bytes, function, nullMessage); }

    void OpenReference(NKWebKit::WtfAbi::StringImpl* impl) {
        if (!impl) return;
        ValidateGuestStringImpl(impl, function);
        OpenBytes(impl, sizeof(*impl), "null WTF::StringImpl");
    }

    void OpenRelease(NKWebKit::WtfAbi::StringImpl* impl) {
        while (impl) {
            OpenBytes(impl, sizeof(*impl), "null WTF::StringImpl");
            releases[impl] += 2;
            if (impl->refCount != releases[impl] || (impl->hashAndFlags & 3) != 2) return;
            NKWebKit::WtfAbi::StringImpl* owner = nullptr;
            CopyInGuest(&owner, reinterpret_cast<const unsigned char*>(impl) + sizeof(*impl), sizeof(owner), function);
            impl = owner;
        }
    }

private:
    const char* function;
    std::deque<GuestWriteScope> scopes;
    std::map<const NKWebKit::WtfAbi::StringImpl*, unsigned> releases;
};

static_assert(sizeof(NKWebKit::WtfAbi::StringImpl) == 24);

template<typename Request>
GuestWriteRef<Request> CheckedWrite(Request* self, const char* function) {
    return GuestWriteRef<Request>(self, function, "null WebCore::ResourceRequestBase");
}

template<typename Request>
const Request& CheckedRead(const Request* self, const char* function) {
    if (!self) throw std::invalid_argument("null WebCore::ResourceRequestBase");
    RequireReadableGuestBytes(self, sizeof(*self), function);
    return *self;
}

const URL& CheckedRead(const URL* url, const char* function) {
    if (!url) throw std::invalid_argument("null WTF::URL");
    URL copy{};
    CopyInGuest(&copy, url, sizeof(copy), function);
    ValidateGuestStringImpl(copy.impl, function);
    return *url;
}

const String& CheckedRead(const String* string, const char* function) {
    if (!string) throw std::invalid_argument("null WTF::String");
    NKWebKit::WtfAbi::StringImpl* impl = nullptr;
    CopyInGuest(&impl, string, sizeof(impl), function);
    ValidateGuestStringImpl(impl, function);
    return *string;
}

template<typename Request>
void UpdateResourceRequest(const Request& request, const char* function) {
    if (request.resourceRequestUpdated) return;
    const auto access = CheckedWrite(const_cast<Request*>(&request), function);
    request.resourceRequestUpdated = true;
}

template<typename Request>
void UpdateResourceRequestBody(const Request& request, const char* function) {
    if (request.resourceRequestBodyUpdated) return;
    const auto access = CheckedWrite(const_cast<Request*>(&request), function);
    request.resourceRequestBodyUpdated = true;
}

template<typename Self, typename Operation>
decltype(auto) WithRequest(Self* self, const char* function, Operation operation) {
    return NKWebKit::WithProgramLayout<LegacyResourceRequestBase, LegacyResourceRequestBase, ResourceRequestBase>([&]<typename Request>(std::type_identity<Request>) -> decltype(auto) {
        if constexpr (std::is_const_v<Self>) {
            return operation(CheckedRead(static_cast<const Request*>(self), function));
        } else {
            const auto access = CheckedWrite(static_cast<Request*>(self), function);
            return operation(access.Ref());
        }
    });
}

template<typename Operation>
decltype(auto) WithUpdatedRequest(const void* self, const char* function, Operation operation) {
    return WithRequest(self, function, [&](const auto& request) -> decltype(auto) {
        UpdateResourceRequest(request, function);
        return operation(request);
    });
}

template<typename Operation>
void ChangeRequest(void* self, const char* function, Operation operation) {
    WithRequest(self, function, [&](auto& request) {
        UpdateResourceRequest(request, function);
        operation(request);
    });
}

void Assign(String& target, const String& source, const char* function = "WebCore::ResourceRequestBase") {
    std::optional<GuestWriteScope> sourceWrite;
    if (source.impl)
        sourceWrite.emplace(source.impl, sizeof(*source.impl), function, "null WTF::StringImpl");
    StringScopes targetWrite(function);
    if (target.impl != source.impl) targetWrite.OpenRelease(target.impl);
    String copy(source);
    std::swap(target.impl, copy.impl);
}

void Assign(URL& target, const URL& source, const char* function = "WebCore::ResourceRequestBase") {
    std::optional<GuestWriteScope> sourceWrite;
    if (source.impl)
        sourceWrite.emplace(source.impl, sizeof(*source.impl), function, "null WTF::StringImpl");
    StringScopes targetWrite(function);
    if (target.impl != source.impl) targetWrite.OpenRelease(target.impl);
    String copy(source.impl);
    if (copy.impl) copy.impl->refCount += 2;
    std::swap(target.impl, copy.impl);
    target.bits = source.bits;
    target.userStart = source.userStart;
    target.userEnd = source.userEnd;
    target.passwordEnd = source.passwordEnd;
    target.hostEnd = source.hostEnd;
    target.pathAfterLastSlash = source.pathAfterLastSlash;
    target.pathEnd = source.pathEnd;
    target.queryEnd = source.queryEnd;
}

bool Equal(const URL& a, const URL& b) {
    return _ZN3WTF5equalEPKNS_10StringImplES2_(a.impl, b.impl);
}

bool Equal(const String& a, const String& b) {
    return _ZN3WTF5equalEPKNS_10StringImplES2_(a.impl, b.impl);
}

using HTTPHeaderName = NKWebKit::HttpAbi::ProgramHeaderName;

static_assert(sizeof(NKWebKit::WebCoreAbi::HTTPHeaderMap) == sizeof(NKWebKit::HttpAbi::HTTPHeaderMap));
static_assert(alignof(NKWebKit::WebCoreAbi::HTTPHeaderMap) == alignof(NKWebKit::HttpAbi::HTTPHeaderMap));

NKWebKit::HttpAbi::HTTPHeaderMap& HeaderFields(auto& request) {
    return *reinterpret_cast<NKWebKit::HttpAbi::HTTPHeaderMap*>(&request.httpHeaderFields);
}

const NKWebKit::HttpAbi::HTTPHeaderMap& HeaderFields(const auto& request) {
    return *reinterpret_cast<const NKWebKit::HttpAbi::HTTPHeaderMap*>(&request.httpHeaderFields);
}

constexpr std::initializer_list<NKWebKit::HttpAbi::HTTPHeaderName> ConditionalHeaders = {
    HTTPHeaderName::IfMatch, HTTPHeaderName::IfModifiedSince, HTTPHeaderName::IfNoneMatch, HTTPHeaderName::IfRange, HTTPHeaderName::IfUnmodifiedSince,
};

String DefaultHTTPMethod() {
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>("GET"), 3);
}

String IsolatedString(const String& source) {
    return _ZNKR3WTF6String12isolatedCopyEv(&source);
}

String IsolatedString(const URL& source) {
    return _ZNKR3WTF6String12isolatedCopyEv(reinterpret_cast<const String*>(&source));
}

void AssignIsolatedString(String& target, String& isolated) {
    String copy(isolated);
    std::swap(target.impl, copy.impl);
}

void AssignIsolatedURL(URL& target, String& isolated, const URL& source) {
    String copy(isolated);
    std::swap(target.impl, copy.impl);
    target.bits = source.bits;
    target.userStart = source.userStart;
    target.userEnd = source.userEnd;
    target.passwordEnd = source.passwordEnd;
    target.hostEnd = source.hostEnd;
    target.pathAfterLastSlash = source.pathAfterLastSlash;
    target.pathEnd = source.pathEnd;
    target.queryEnd = source.queryEnd;
}

template<class TVector>
void ValidateVector(const TVector& vector, const char* function = "WebCore::ResourceRequestBase") {
    if (vector.size > vector.capacity) throw std::invalid_argument("invalid vector size");
    if (vector.size && !vector.buffer) throw std::invalid_argument("null vector storage");
    if (vector.size) {
        using RawEntry = std::remove_pointer_t<decltype(vector.buffer)>;
        constexpr std::size_t entrySize = std::is_void_v<RawEntry> ? sizeof(String) : sizeof(std::conditional_t<std::is_void_v<RawEntry>, char, RawEntry>);
        if (vector.size > std::numeric_limits<std::size_t>::max() / entrySize)
            NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
        RequireReadableGuestBytes(vector.buffer, static_cast<std::size_t>(vector.size) * entrySize, function);
    }
}

void OpenStringRelease(NKWebKit::WtfAbi::StringImpl* impl, StringScopes& scopes, const char* function) {
    ValidateGuestStringImpl(impl, function);
    scopes.OpenRelease(impl);
}

void OpenHeaderMapRelease(const NKWebKit::HttpAbi::HTTPHeaderMap& map, StringScopes& scopes, const char* function) {
    ValidateVector(map.common, function);
    ValidateVector(map.uncommon, function);
    for (unsigned i = 0; i < map.common.size; ++i) OpenStringRelease(map.common.buffer[i].value.impl, scopes, function);
    for (unsigned i = 0; i < map.uncommon.size; ++i) {
        OpenStringRelease(map.uncommon.buffer[i].key.impl, scopes, function);
        OpenStringRelease(map.uncommon.buffer[i].value.impl, scopes, function);
    }
}

void ReleaseHeaderMap(NKWebKit::HttpAbi::HTTPHeaderMap& map, const char* function = "WebCore::ResourceRequestBase") {
    StringScopes scopes(function);
    OpenHeaderMapRelease(map, scopes, function);
    for (unsigned i = 0; i < map.common.size; ++i) NKWebKit::WtfAbi::Release(map.common.buffer[i].value.impl);
    for (unsigned i = 0; i < map.uncommon.size; ++i) {
        NKWebKit::WtfAbi::Release(map.uncommon.buffer[i].key.impl);
        NKWebKit::WtfAbi::Release(map.uncommon.buffer[i].value.impl);
    }
    _ZN3WTF8fastFreeEPv(map.common.buffer);
    _ZN3WTF8fastFreeEPv(map.uncommon.buffer);
    map.common = {};
    map.uncommon = {};
}

void AssignIsolatedHeaderMap(NKWebKit::HttpAbi::HTTPHeaderMap& target, const NKWebKit::HttpAbi::HTTPHeaderMap& source, const char* function) {
    ValidateVector(source.common, function);
    ValidateVector(source.uncommon, function);
    for (unsigned i = 0; i < source.common.size; ++i) ValidateGuestStringImpl(source.common.buffer[i].value.impl, function);
    for (unsigned i = 0; i < source.uncommon.size; ++i) {
        ValidateGuestStringImpl(source.uncommon.buffer[i].key.impl, function);
        ValidateGuestStringImpl(source.uncommon.buffer[i].value.impl, function);
    }
    StringScopes targetScopes(function);
    OpenHeaderMapRelease(target, targetScopes, function);
    NKWebKit::HttpAbi::HTTPHeaderMap copy{};
    copy.common.buffer = static_cast<NKWebKit::HttpAbi::CommonHeader*>(source.common.size ? _ZN3WTF10fastMallocEm(source.common.size * sizeof(NKWebKit::HttpAbi::CommonHeader)) : nullptr);
    copy.common.capacity = source.common.size;
    for (unsigned i = 0; i < source.common.size; ++i) {
        String value = IsolatedString(source.common.buffer[i].value);
        String retained(value);
        std::construct_at(copy.common.buffer + i, NKWebKit::HttpAbi::CommonHeader{source.common.buffer[i].key, std::move(retained)});
        ++copy.common.size;
    }
    copy.uncommon.buffer = static_cast<NKWebKit::HttpAbi::UncommonHeader*>(source.uncommon.size ? _ZN3WTF10fastMallocEm(source.uncommon.size * sizeof(NKWebKit::HttpAbi::UncommonHeader)) : nullptr);
    copy.uncommon.capacity = source.uncommon.size;
    for (unsigned i = 0; i < source.uncommon.size; ++i) {
        String key = IsolatedString(source.uncommon.buffer[i].key);
        String value = IsolatedString(source.uncommon.buffer[i].value);
        String retainedKey(key);
        String retainedValue(value);
        std::construct_at(copy.uncommon.buffer + i, NKWebKit::HttpAbi::UncommonHeader{std::move(retainedKey), std::move(retainedValue)});
        ++copy.uncommon.size;
    }
    ReleaseHeaderMap(target, function);
    target.common = copy.common;
    target.uncommon = copy.uncommon;
    copy.common = {};
    copy.uncommon = {};
}

void SetFallbackArray(auto& request, const String* first, const String* second, const String* third, const char* function) {
    if (!first || !second || !third) throw std::invalid_argument("null WTF::String");
    const auto& firstValue = CheckedRead(first, function);
    const auto& secondValue = CheckedRead(second, function);
    const auto& thirdValue = CheckedRead(third, function);
    auto& vector = *reinterpret_cast<NKWebKit::WtfAbi::Vector<String>*>(&request.responseContentDispositionEncodingFallbackArray);
    if (vector.size > vector.capacity || (vector.size && !vector.buffer)) throw std::invalid_argument("invalid fallback array storage");
    if (vector.size) RequireReadableGuestBytes(vector.buffer, static_cast<std::size_t>(vector.size) * sizeof(String), function);
    StringScopes scopes(function);
    for (unsigned i = 0; i < vector.size; ++i) OpenStringRelease(vector.buffer[i].impl, scopes, function);
    scopes.OpenReference(firstValue.impl);
    scopes.OpenReference(secondValue.impl);
    scopes.OpenReference(thirdValue.impl);
    UpdateResourceRequest(request, function);
    vector.clear();
    const unsigned count = (firstValue.impl != nullptr) + (secondValue.impl != nullptr) + (thirdValue.impl != nullptr);
    if (count) {
        vector.buffer = static_cast<String*>(_ZN3WTF10fastMallocEm(count * sizeof(String)));
        vector.capacity = count;
        vector.size = 0;
    }
    for (const String* text : {&firstValue, &secondValue, &thirdValue}) {
        if (!text->impl) continue;
        std::construct_at(vector.buffer + vector.size, *text);
        ++vector.size;
    }
    request.platformRequestUpdated = false;
}

char16_t ToASCIILower(char16_t unit) {
    return (unit >= u'A' && unit <= u'Z') ? static_cast<char16_t>(unit + (u'a' - u'A')) : unit;
}

bool EqualIgnoringASCIICase(const NKWebKit::WtfAbi::StringImpl* left, const NKWebKit::WtfAbi::StringImpl* right) {
    if (left == right) return true;
    if (!left || !right || left->length != right->length) return false;
    const auto leftView = NKWebKit::WtfAbi::ViewOf(left);
    const auto rightView = NKWebKit::WtfAbi::ViewOf(right);
    for (unsigned i = 0; i < leftView.length; ++i) {
        if (ToASCIILower(NKWebKit::WtfAbi::CodeUnitAt(leftView, i)) != ToASCIILower(NKWebKit::WtfAbi::CodeUnitAt(rightView, i)))
            return false;
    }
    return true;
}

unsigned FindHeader(const NKWebKit::HttpAbi::HTTPHeaderMap& map, HTTPHeaderName name, const char* function) {
    ValidateVector(map.common, function);
    unsigned index = 0;
    while (index < map.common.size && !(map.common.buffer[index].key == name)) ++index;
    return index;
}

unsigned FindHeader(const NKWebKit::HttpAbi::HTTPHeaderMap& map, const String& name, const char* function) {
    ValidateVector(map.uncommon, function);
    for (unsigned index = 0; index < map.uncommon.size; ++index) {
        const auto* key = map.uncommon.buffer[index].key.impl;
        ValidateGuestStringImpl(key, function);
        if (EqualIgnoringASCIICase(key, name.impl)) return index;
    }
    return map.uncommon.size;
}

template<class TVector>
void OpenHeaderEntries(TVector& vector, unsigned first, unsigned count, StringScopes& scopes) {
    if (!count) return;
    auto* entries = vector.buffer ? vector.buffer + first : nullptr;
    scopes.OpenBytes(entries, std::size_t{count} * sizeof(*entries), "null header vector storage");
}

template<class TVector>
void OpenHeaderUpdate(TVector& vector, unsigned index, const String* key, const String& value, bool add, StringScopes& scopes, const char* function) {
    if (index == vector.size) {
        if (key) scopes.OpenReference(key->impl);
        scopes.OpenReference(value.impl);
        if (vector.size == vector.capacity) OpenHeaderEntries(vector, 0, vector.size, scopes);
        else OpenHeaderEntries(vector, vector.size, 1, scopes);
        return;
    }
    OpenHeaderEntries(vector, index, 1, scopes);
    auto* previous = vector.buffer[index].value.impl;
    if (add) ValidateGuestStringImpl(previous, function);
    else scopes.OpenReference(value.impl);
    if (add || previous != value.impl) scopes.OpenRelease(previous);
}

String GetHeader(const NKWebKit::HttpAbi::HTTPHeaderMap& map, HTTPHeaderName name, const char* function) {
    const auto index = FindHeader(map, name, function);
    if (index == map.common.size) return String();
    StringScopes scopes(function);
    scopes.OpenReference(map.common.buffer[index].value.impl);
    return String(map.common.buffer[index].value);
}

String GetHeader(const NKWebKit::HttpAbi::HTTPHeaderMap& map, const String& name, const char* function) {
    if (const auto known = NKWebKit::HttpAbi::FindHeaderName_nid_no_patch(name)) return GetHeader(map, *known, function);
    const auto index = FindHeader(map, name, function);
    if (index == map.uncommon.size) return String();
    StringScopes scopes(function);
    scopes.OpenReference(map.uncommon.buffer[index].value.impl);
    return String(map.uncommon.buffer[index].value);
}

void UpdateHeader(NKWebKit::HttpAbi::HTTPHeaderMap& map, HTTPHeaderName name, const String& value, bool add, const char* function) {
    StringScopes scopes(function);
    OpenHeaderUpdate(map.common, FindHeader(map, name, function), nullptr, value, add, scopes, function);
    NKWebKit::HttpAbi::UpdateCommonHeader_nid_no_patch(map, name, value, add);
}

void UpdateHeader(NKWebKit::HttpAbi::HTTPHeaderMap& map, const String& name, const String& value, bool add, const char* function) {
    if (const auto known = NKWebKit::HttpAbi::FindHeaderName_nid_no_patch(name)) return UpdateHeader(map, *known, value, add, function);
    StringScopes scopes(function);
    OpenHeaderUpdate(map.uncommon, FindHeader(map, name, function), &name, value, add, scopes, function);
    if (add) _ZN7WebCore13HTTPHeaderMap3addERKN3WTF6StringES4_(&map, name, value);
    else _ZN7WebCore13HTTPHeaderMap3setERKN3WTF6StringES4_(&map, name, value);
}

bool RemoveHeaders(NKWebKit::HttpAbi::HTTPHeaderMap& map, std::initializer_list<NKWebKit::HttpAbi::HTTPHeaderName> names, const char* function) {
    StringScopes scopes(function);
    for (const auto name : names) {
        const auto index = FindHeader(map, name, function);
        if (index == map.common.size) continue;
        OpenHeaderEntries(map.common, index, map.common.size - index, scopes);
        scopes.OpenRelease(map.common.buffer[index].value.impl);
    }
    bool removed = false;
    for (const auto name : names) removed |= _ZN7WebCore13HTTPHeaderMap6removeENS_14HTTPHeaderNameE(&map, name);
    return removed;
}

String HeaderField(const void* self, HTTPHeaderName name, const char* function) {
    return WithUpdatedRequest(self, function, [&](const auto& request) { return GetHeader(HeaderFields(request), name, function); });
}

void SetHeaderField(void* self, HTTPHeaderName name, const String* value, bool add, const char* function) {
    WithRequest(self, function, [&](auto& request) {
        const auto& text = CheckedRead(value, function);
        UpdateResourceRequest(request, function);
        UpdateHeader(HeaderFields(request), name, text, add, function);
        request.platformRequestUpdated = false;
    });
}

void SetHeaderField(void* self, const String* name, const String* value, bool add, const char* function) {
    WithRequest(self, function, [&](auto& request) {
        const auto& key = CheckedRead(name, function);
        const auto& text = CheckedRead(value, function);
        UpdateResourceRequest(request, function);
        UpdateHeader(HeaderFields(request), key, text, add, function);
        request.platformRequestUpdated = false;
    });
}

bool EqualHeaderMaps(const NKWebKit::HttpAbi::HTTPHeaderMap& left, const NKWebKit::HttpAbi::HTTPHeaderMap& right, const char* function) {
    ValidateVector(left.common, function);
    ValidateVector(left.uncommon, function);
    ValidateVector(right.common, function);
    ValidateVector(right.uncommon, function);
    if (left.common.size != right.common.size || left.uncommon.size != right.uncommon.size) return false;
    for (unsigned j = 0; j < right.common.size; ++j)
        ValidateGuestStringImpl(right.common.buffer[j].value.impl, function);
    for (unsigned j = 0; j < right.uncommon.size; ++j) {
        ValidateGuestStringImpl(right.uncommon.buffer[j].key.impl, function);
        ValidateGuestStringImpl(right.uncommon.buffer[j].value.impl, function);
    }
    for (unsigned i = 0; i < left.common.size; ++i) {
        ValidateGuestStringImpl(left.common.buffer[i].value.impl, function);
        std::optional<GuestWriteScope> rightValueWrite;
        for (unsigned j = 0; j < right.common.size; ++j) {
            if (right.common.buffer[j].key == left.common.buffer[i].key) {
                if (auto* impl = right.common.buffer[j].value.impl)
                    rightValueWrite.emplace(impl, sizeof(*impl), function, "null WTF::StringImpl", false);
                break;
            }
        }
        String value = _ZNK7WebCore13HTTPHeaderMap3getENS_14HTTPHeaderNameE(&right, left.common.buffer[i].key);
        if (!_ZN3WTF5equalEPKNS_10StringImplES2_(value.impl, left.common.buffer[i].value.impl)) return false;
    }
    for (unsigned i = 0; i < left.uncommon.size; ++i) {
        ValidateGuestStringImpl(left.uncommon.buffer[i].key.impl, function);
        ValidateGuestStringImpl(left.uncommon.buffer[i].value.impl, function);
        std::optional<GuestWriteScope> rightValueWrite;
        for (unsigned j = 0; j < right.uncommon.size; ++j) {
            if (EqualIgnoringASCIICase(right.uncommon.buffer[j].key.impl, left.uncommon.buffer[i].key.impl)) {
                if (auto* impl = right.uncommon.buffer[j].value.impl)
                    rightValueWrite.emplace(impl, sizeof(*impl), function, "null WTF::StringImpl", false);
                break;
            }
        }
        String value = _ZNK7WebCore13HTTPHeaderMap17getUncommonHeaderERKN3WTF6StringE(&right, left.uncommon.buffer[i].key);
        if (!_ZN3WTF5equalEPKNS_10StringImplES2_(value.impl, left.uncommon.buffer[i].value.impl)) return false;
    }
    return true;
}

constexpr std::uint8_t kBytesElement = 0;
constexpr std::uint8_t kFileElement = 1;
constexpr std::uint8_t kBlobElement = 2;
constexpr std::uint8_t kValuelessElement = 0xFF;

std::size_t SizeOfFormData() {
    return NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610 ? sizeof(NKWebKit::WebCoreAbi::LegacyFormData) : sizeof(NKWebKit::WebCoreAbi::FormData);
}

void OpenReleasedBody(NKWebKit::WebCoreAbi::FormData* body, StringScopes& scopes, const char* function) {
    if (!body) return;
    scopes.OpenBytes(body, SizeOfFormData(), "null WebCore::FormData");
    if (body->refCount != 1) return;
    ValidateVector(body->elements, function);
    for (unsigned i = 0; i < body->elements.size; ++i) {
        const auto& element = body->elements.buffer[i];
        const auto kind = static_cast<std::uint8_t>(element.index & 0xFF);
        auto* impl = kind == kFileElement ? element.storage.file.filename
            : kind == kBlobElement ? element.storage.blob.url.impl : nullptr;
        OpenStringRelease(impl, scopes, function);
    }
}

void SetHTTPBody(auto& request, NKWebKit::WebCoreAbi::FormData* adopted, const char* function) {
    UpdateResourceRequest(request, function);
    auto* previous = static_cast<NKWebKit::WebCoreAbi::FormData*>(request.httpBody);
    StringScopes releaseAccess(function);
    OpenReleasedBody(previous, releaseAccess, function);
    request.httpBody = adopted;
    if (previous) previous->deref();
    request.resourceRequestBodyUpdated = true;
    request.platformRequestBodyUpdated = false;
}

bool EqualBodyBytes(const NKWebKit::WebCoreAbi::FormDataByteVector& left, const NKWebKit::WebCoreAbi::FormDataByteVector& right) {
    if (left.size != right.size) return false;
    if (!left.size) return true;
    if (!left.buffer || !right.buffer) throw std::invalid_argument("null WebCore::FormData byte storage");
    RequireReadableGuestBytes(left.buffer, left.size, __func__);
    RequireReadableGuestBytes(right.buffer, right.size, __func__);
    return std::memcmp(left.buffer, right.buffer, left.size) == 0;
}

const NKWebKit::WebCoreAbi::FormData* CheckedFormData(const void* pointer, const char* function) {
    if (!pointer) return nullptr;
    RequireReadableGuestBytes(pointer, SizeOfFormData(), function);
    return static_cast<const NKWebKit::WebCoreAbi::FormData*>(pointer);
}

void ValidateFormDataForIsolatedCopy(const NKWebKit::WebCoreAbi::FormData& formData, const char* function) {
    ValidateVector(formData.elements, function);
    for (unsigned i = 0; i < formData.elements.size; ++i) {
        const auto& element = formData.elements.buffer[i];
        const auto kind = static_cast<std::uint8_t>(element.index & 0xFF);
        if (kind == kBytesElement) {
            ValidateVector(element.storage.bytes, function);
        } else if (kind == kFileElement) {
            ValidateGuestStringImpl(element.storage.file.filename, function);
        } else if (kind == kBlobElement) {
            ValidateGuestStringImpl(element.storage.blob.url.impl, function);
        }
    }
}

bool HasSameModificationTime(const auto& first, const auto& second) {
    if ((first.hasExpectedFileModificationTime != 0) != (second.hasExpectedFileModificationTime != 0)) return false;
    return first.hasExpectedFileModificationTime == 0 || first.expectedFileModificationTime == second.expectedFileModificationTime;
}

bool FormDataElementsEqual(const NKWebKit::WebCoreAbi::FormData& left, const NKWebKit::WebCoreAbi::FormData& right, const char* function) {
    ValidateVector(left.elements, function);
    ValidateVector(right.elements, function);
    if (left.elements.size != right.elements.size) return false;
    for (unsigned i = 0; i < left.elements.size; ++i) {
        const auto& first = left.elements.buffer[i];
        const auto& second = right.elements.buffer[i];
        const auto kind = static_cast<std::uint8_t>(first.index & 0xFF);
        const auto otherKind = static_cast<std::uint8_t>(second.index & 0xFF);
        if (kind != otherKind) return false;
        if (kind == kBytesElement) {
            if (!EqualBodyBytes(first.storage.bytes, second.storage.bytes)) return false;
        } else if (kind == kFileElement) {
            ValidateGuestStringImpl(first.storage.file.filename, function);
            ValidateGuestStringImpl(second.storage.file.filename, function);
            if (!_ZN3WTF5equalEPKNS_10StringImplES2_(first.storage.file.filename, second.storage.file.filename)) return false;
            if (first.storage.file.fileStart != second.storage.file.fileStart || first.storage.file.fileLength != second.storage.file.fileLength) return false;
            const bool isSameTime = NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610
                ? HasSameModificationTime(first.storage.legacyFile, second.storage.legacyFile)
                : HasSameModificationTime(first.storage.file, second.storage.file);
            if (!isSameTime) return false;
        } else if (kind == kBlobElement) {
            ValidateGuestStringImpl(first.storage.blob.url.impl, function);
            ValidateGuestStringImpl(second.storage.blob.url.impl, function);
            if (!Equal(first.storage.blob.url, second.storage.blob.url)) return false;
        } else if (kind == kValuelessElement) {
            continue;
        } else {
            throw std::invalid_argument("invalid WebCore::FormDataElement index");
        }
    }
    return true;
}

template<typename Request>
bool EqualRequests(const Request& first, const Request& second, const char* function) {
    UpdateResourceRequest(first, function);
    UpdateResourceRequest(second, function);
    ValidateGuestStringImpl(first.url.impl, function);
    ValidateGuestStringImpl(second.url.impl, function);
    if (!_ZN3WTF5equalEPKNS_10StringImplES2_(first.url.impl, second.url.impl)) return false;
    if (first.cachePolicy != second.cachePolicy) return false;
    if (first.timeoutInterval != second.timeoutInterval) return false;
    ValidateGuestStringImpl(first.firstPartyForCookies.impl, function);
    ValidateGuestStringImpl(second.firstPartyForCookies.impl, function);
    if (!_ZN3WTF5equalEPKNS_10StringImplES2_(first.firstPartyForCookies.impl, second.firstPartyForCookies.impl)) return false;
    if ((first.sameSiteDisposition == NKWebKit::WebCoreAbi::SameSite) != (second.sameSiteDisposition == NKWebKit::WebCoreAbi::SameSite)) return false;
    if (first.isTopSite != second.isTopSite) return false;
    ValidateGuestStringImpl(first.httpMethod.impl, function);
    ValidateGuestStringImpl(second.httpMethod.impl, function);
    if (!_ZN3WTF5equalEPKNS_10StringImplES2_(first.httpMethod.impl, second.httpMethod.impl)) return false;
    if (first.allowCookies != second.allowCookies) return false;
    if (first.priority != second.priority) return false;
    if (first.requester != second.requester) return false;
    UpdateResourceRequestBody(first, function);
    UpdateResourceRequestBody(second, function);
    if (first.httpBody != second.httpBody) {
        if (!first.httpBody || !second.httpBody) return false;
        const auto* leftBody = CheckedFormData(first.httpBody, function);
        const auto* rightBody = CheckedFormData(second.httpBody, function);
        if (!FormDataElementsEqual(*leftBody, *rightBody, function)) return false;
    }
    return EqualHeaderMaps(HeaderFields(first), HeaderFields(second), function);
}

bool HasNodeIdentifier(const std::optional<int>& identifier) {
    return identifier.has_value();
}

bool HasNodeIdentifier(const NKWebKit::WebCoreAbi::LegacyOptionalInt32& identifier) {
    const unsigned engagedByte = NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610 ? 0 : 4;
    return identifier.bytes[engagedByte];
}

bool HasAppInitiatedFlag() {
    return NKWebKit::ProgramWebKitVersion() != NKWebKit::WebKitVersion::V610;
}

template<typename Request>
void SetIsolatedCopy(Request& to, const Request& from, const char* function) {
    UpdateResourceRequest(from, function);
    ValidateGuestStringImpl(from.url.impl, function);
    ValidateGuestStringImpl(from.firstPartyForCookies.impl, function);
    ValidateGuestStringImpl(from.httpMethod.impl, function);
    ValidateGuestStringImpl(from.initiatorIdentifier.impl, function);

    String url = IsolatedString(from.url);
    String firstParty = IsolatedString(from.firstPartyForCookies);
    String method = IsolatedString(from.httpMethod);
    String initiator = IsolatedString(from.initiatorIdentifier);

    UpdateResourceRequest(to, function);
    ValidateGuestStringImpl(to.firstPartyForCookies.impl, function);
    ValidateGuestStringImpl(to.httpMethod.impl, function);
    const bool replaceFirstParty = !_ZN3WTF5equalEPKNS_10StringImplES2_(to.firstPartyForCookies.impl, from.firstPartyForCookies.impl);
    const bool replaceMethod = !_ZN3WTF5equalEPKNS_10StringImplES2_(to.httpMethod.impl, from.httpMethod.impl);
    StringScopes targetScopes(function);
    OpenStringRelease(to.url.impl, targetScopes, function);
    if (replaceFirstParty) OpenStringRelease(to.firstPartyForCookies.impl, targetScopes, function);
    if (replaceMethod) OpenStringRelease(to.httpMethod.impl, targetScopes, function);
    OpenStringRelease(to.initiatorIdentifier.impl, targetScopes, function);
    OpenHeaderMapRelease(HeaderFields(to), targetScopes, function);
    AssignIsolatedURL(to.url, url, from.url);
    to.platformRequestUpdated = false;
    if (to.cachePolicy != from.cachePolicy) {
        to.cachePolicy = from.cachePolicy;
        to.platformRequestUpdated = false;
    }
    if (to.timeoutInterval != from.timeoutInterval) {
        to.timeoutInterval = from.timeoutInterval;
        to.platformRequestUpdated = false;
    }
    if (replaceFirstParty) {
        AssignIsolatedURL(to.firstPartyForCookies, firstParty, from.firstPartyForCookies);
        to.platformRequestUpdated = false;
    }
    if (replaceMethod) {
        AssignIsolatedString(to.httpMethod, method);
        to.platformRequestUpdated = false;
    }
    if (to.priority != from.priority) {
        to.priority = from.priority;
        to.platformRequestUpdated = false;
    }
    to.requester = from.requester;
    AssignIsolatedString(to.initiatorIdentifier, initiator);
    if (HasNodeIdentifier(from.inspectorInitiatorNodeIdentifier)) to.inspectorInitiatorNodeIdentifier = from.inspectorInitiatorNodeIdentifier;
    if (from.sameSiteDisposition != static_cast<std::uint8_t>(NKWebKit::WebCoreAbi::Unspecified) && to.sameSiteDisposition != from.sameSiteDisposition) {
        to.sameSiteDisposition = from.sameSiteDisposition;
        to.platformRequestUpdated = false;
    }
    if (to.isTopSite != from.isTopSite) {
        to.isTopSite = from.isTopSite;
        to.platformRequestUpdated = false;
    }
    AssignIsolatedHeaderMap(HeaderFields(to), HeaderFields(from), function);
    const auto& source = *reinterpret_cast<const NKWebKit::WtfAbi::Vector<String>*>(&from.responseContentDispositionEncodingFallbackArray);
    if (source.size > 0) {
        if (source.size > source.capacity || !source.buffer) throw std::invalid_argument("invalid fallback array storage");
        RequireReadableGuestBytes(source.buffer, static_cast<std::size_t>(source.size) * sizeof(String), function);
        ValidateGuestStringImpl(source.buffer[0].impl, function);
        String first = IsolatedString(source.buffer[0]);
        String second;
        String third;
        if (source.size > 1) {
            ValidateGuestStringImpl(source.buffer[1].impl, function);
            second = IsolatedString(source.buffer[1]);
            if (source.size > 2) {
                ValidateGuestStringImpl(source.buffer[2].impl, function);
                third = IsolatedString(source.buffer[2]);
            }
        }
        SetFallbackArray(to, &first, &second, &third, function);
    }
    if (from.httpBody) {
        auto* body = CheckedFormData(from.httpBody, function);
        ValidateFormDataForIsolatedCopy(*body, function);
        auto isolated = _ZNK7WebCore8FormData12isolatedCopyEv(body);
        SetHTTPBody(to, isolated.m_ptr, function);
        isolated.m_ptr = nullptr;
    }
    if (to.allowCookies != from.allowCookies) {
        to.allowCookies = from.allowCookies;
        to.platformRequestUpdated = false;
    }
    if (HasAppInitiatedFlag() && to.isAppInitiated != from.isAppInitiated) {
        to.isAppInitiated = from.isAppInitiated;
        to.platformRequestUpdated = false;
    }
    if constexpr (requires { to.privacyProxyFailClosedForUnreachableNonMainHosts; }) {
        if (to.privacyProxyFailClosedForUnreachableNonMainHosts != from.privacyProxyFailClosedForUnreachableNonMainHosts) {
            to.privacyProxyFailClosedForUnreachableNonMainHosts = from.privacyProxyFailClosedForUnreachableNonMainHosts;
            to.platformRequestUpdated = false;
        }
        if (to.useAdvancedPrivacyProtections != from.useAdvancedPrivacyProtections) {
            to.useAdvancedPrivacyProtections = from.useAdvancedPrivacyProtections;
            to.platformRequestUpdated = false;
        }
    }
}

}

namespace NKWebKit {

std::optional<WtfAbi::String> OriginOfLongReferrer_nid_no_patch(const WtfAbi::String& referrer) {
    const auto securityOrigin = _ZN7WebCore14SecurityOrigin16createFromStringERKN3WTF6StringE(&referrer);
    WtfAbi::String origin = _ZNK7WebCore14SecurityOrigin8toStringEv(securityOrigin.get());
    if (ProgramWebKitVersion() != WebKitVersion::V610) {
        const WtfAbi::URL base{};
        WtfAbi::URL url{};
        _ZN3WTF3URLC2ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&url, &base, &origin, nullptr);
        origin = WtfAbi::String(url.impl);
    }
    if (origin.impl && origin.impl->length > kMaxReferrerLength) return std::nullopt;
    return origin;
}

}  // namespace NKWebKit

extern "C" {

const URL& APS5_VABI _ZNK7WebCore19ResourceRequestBase3urlEv(const void* self) {
    return WithUpdatedRequest(self, __func__, [](const auto& request) -> const URL& { return request.url; });
}

void APS5_VABI _ZN7WebCore19ResourceRequestBase6setURLERKN3WTF3URLE(void* self, const URL* url) {
    WithRequest(self, __func__, [&, function = __func__](auto& request) {
        const auto& value = CheckedRead(url, function);
        UpdateResourceRequest(request, function);
        Assign(request.url, value, function);
        request.platformRequestUpdated = false;
    });
}

bool APS5_VABI _ZNK7WebCore19ResourceRequestBase6isNullEv(const void* self) {
    return WithUpdatedRequest(self, __func__, [](const auto& request) { return !request.url.impl; });
}

bool APS5_VABI _ZNK7WebCore19ResourceRequestBase7isEmptyEv(const void* self) {
    return WithUpdatedRequest(self, __func__, [function = __func__](const auto& request) {
        ValidateGuestStringImpl(request.url.impl, function);
        return !request.url.impl || !request.url.impl->length;
    });
}

const URL& APS5_VABI _ZNK7WebCore19ResourceRequestBase20firstPartyForCookiesEv(const void* self) {
    return WithUpdatedRequest(self, __func__, [](const auto& request) -> const URL& { return request.firstPartyForCookies; });
}

void APS5_VABI _ZN7WebCore19ResourceRequestBase23setFirstPartyForCookiesERKN3WTF3URLE(void* self, const URL* url) {
    WithRequest(self, __func__, [&, function = __func__](auto& request) {
        const auto& value = CheckedRead(url, function);
        UpdateResourceRequest(request, function);
        ValidateGuestStringImpl(request.firstPartyForCookies.impl, function);
        if (Equal(request.firstPartyForCookies, value)) return;
        Assign(request.firstPartyForCookies, value, function);
        request.platformRequestUpdated = false;
    });
}

const String& APS5_VABI _ZNK7WebCore19ResourceRequestBase10httpMethodEv(const void* self) {
    return WithUpdatedRequest(self, __func__, [](const auto& request) -> const String& { return request.httpMethod; });
}

void APS5_VABI _ZN7WebCore19ResourceRequestBase13setHTTPMethodERKN3WTF6StringE(void* self, const String* method) {
    WithRequest(self, __func__, [&, function = __func__](auto& request) {
        const auto& value = CheckedRead(method, function);
        UpdateResourceRequest(request, function);
        ValidateGuestStringImpl(request.httpMethod.impl, function);
        if (Equal(request.httpMethod, value)) return;
        Assign(request.httpMethod, value, function);
        request.platformRequestUpdated = false;
    });
}

String APS5_VABI _ZNK7WebCore19ResourceRequestBase15httpHeaderFieldENS_14HTTPHeaderNameE(const void* self, HTTPHeaderName name) {
    return HeaderField(self, name, __func__);
}

bool APS5_VABI _ZNK7WebCore19ResourceRequestBase18hasHTTPHeaderFieldENS_14HTTPHeaderNameE(const void* self, HTTPHeaderName name) {
    return WithRequest(self, __func__, [&, function = __func__](const auto& request) {
        const auto& headers = HeaderFields(request);
        return FindHeader(headers, name, function) != headers.common.size;
    });
}

String APS5_VABI _ZNK7WebCore19ResourceRequestBase12httpReferrerEv(const void* self) {
    return HeaderField(self, HTTPHeaderName::Referer, __func__);
}

String APS5_VABI _ZNK7WebCore19ResourceRequestBase15httpContentTypeEv(const void* self) {
    return HeaderField(self, HTTPHeaderName::ContentType, __func__);
}

String APS5_VABI _ZNK7WebCore19ResourceRequestBase13httpUserAgentEv(const void* self) {
    return HeaderField(self, HTTPHeaderName::UserAgent, __func__);
}

String APS5_VABI _ZNK7WebCore19ResourceRequestBase10httpOriginEv(const void* self) {
    return HeaderField(self, HTTPHeaderName::Origin, __func__);
}

void APS5_VABI _ZN7WebCore19ResourceRequestBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(void* self, HTTPHeaderName name, const String* value) {
    SetHeaderField(self, name, value, false, __func__);
}

void APS5_VABI _ZN7WebCore19ResourceRequestBase18setHTTPHeaderFieldERKN3WTF6StringES4_(void* self, const String* name, const String* value) {
    SetHeaderField(self, name, value, false, __func__);
}

void APS5_VABI _ZN7WebCore19ResourceRequestBase18addHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(void* self, HTTPHeaderName name, const String* value) {
    SetHeaderField(self, name, value, true, __func__);
}

void APS5_VABI _ZN7WebCore19ResourceRequestBase18addHTTPHeaderFieldERKN3WTF6StringES4_(void* self, const String* name, const String* value) {
    SetHeaderField(self, name, value, true, __func__);
}

void APS5_VABI _ZN7WebCore19ResourceRequestBase30addHTTPHeaderFieldIfNotPresentENS_14HTTPHeaderNameERKN3WTF6StringE(void* self, HTTPHeaderName name, const String* value) {
    WithRequest(self, __func__, [&, function = __func__](auto& request) {
        const auto& text = CheckedRead(value, function);
        UpdateResourceRequest(request, function);
        auto& headers = HeaderFields(request);
        if (FindHeader(headers, name, function) != headers.common.size) return;
        UpdateHeader(headers, name, text, false, function);
        request.platformRequestUpdated = false;
    });
}

void APS5_VABI _ZN7WebCore19ResourceRequestBase15setHTTPReferrerERKN3WTF6StringE(void* self, const String* referrer) {
    WithRequest(static_cast<const void*>(self), __func__, [](const auto&) {});
    const auto& text = CheckedRead(referrer, __func__);
    if (!text.impl || text.impl->length <= NKWebKit::kMaxReferrerLength) return SetHeaderField(self, HTTPHeaderName::Referer, referrer, false, __func__);
    if (const auto origin = OriginOfLongReferrer_nid_no_patch(text)) SetHeaderField(self, HTTPHeaderName::Referer, &*origin, false, __func__);
}

void APS5_VABI _ZN7WebCore19ResourceRequestBase16setHTTPUserAgentERKN3WTF6StringE(void* self, const String* userAgent) {
    SetHeaderField(self, HTTPHeaderName::UserAgent, userAgent, false, __func__);
}

void APS5_VABI _ZN7WebCore19ResourceRequestBase18setHTTPContentTypeERKN3WTF6StringE(void* self, const String* contentType) {
    SetHeaderField(self, HTTPHeaderName::ContentType, contentType, false, __func__);
}

double APS5_VABI _ZNK7WebCore19ResourceRequestBase15timeoutIntervalEv(const void* self) {
    return WithUpdatedRequest(self, __func__, [](const auto& request) { return request.timeoutInterval; });
}

std::uint8_t APS5_VABI _ZNK7WebCore19ResourceRequestBase11cachePolicyEv(const void* self) {
    return WithUpdatedRequest(self, __func__, [](const auto& request) { return request.cachePolicy; });
}

void APS5_VABI _ZN7WebCore19ResourceRequestBase14setCachePolicyENS_26ResourceRequestCachePolicyE(void* self, std::uint8_t cachePolicy) {
    ChangeRequest(self, __func__, [&](auto& request) {
        if (request.cachePolicy == cachePolicy) return;
        request.cachePolicy = cachePolicy;
        request.platformRequestUpdated = false;
    });
}

std::uint8_t APS5_VABI _ZNK7WebCore19ResourceRequestBase8priorityEv(const void* self) {
    return WithUpdatedRequest(self, __func__, [](const auto& request) { return request.priority; });
}

void APS5_VABI _ZN7WebCore19ResourceRequestBase11setPriorityENS_20ResourceLoadPriorityE(void* self, std::uint8_t priority) {
    ChangeRequest(self, __func__, [&](auto& request) {
        if (request.priority == priority) return;
        request.priority = priority;
        request.platformRequestUpdated = false;
    });
}

bool APS5_VABI _ZNK7WebCore19ResourceRequestBase10isSameSiteEv(const void* self) {
    return WithUpdatedRequest(self, __func__, [](const auto& request) { return request.sameSiteDisposition == NKWebKit::WebCoreAbi::SameSite; });
}

void APS5_VABI _ZN7WebCore19ResourceRequestBase13setIsSameSiteEb(void* self, bool isSameSite) {
    ChangeRequest(self, __func__, [&](auto& request) {
        auto disposition = isSameSite ? NKWebKit::WebCoreAbi::SameSite : NKWebKit::WebCoreAbi::CrossSite;
        if (request.sameSiteDisposition == disposition) return;
        request.sameSiteDisposition = disposition;
        request.platformRequestUpdated = false;
    });
}

bool APS5_VABI _ZNK7WebCore19ResourceRequestBase9isTopSiteEv(const void* self) {
    return WithUpdatedRequest(self, __func__, [](const auto& request) -> bool { return request.isTopSite; });
}

void APS5_VABI _ZN7WebCore19ResourceRequestBase12setIsTopSiteEb(void* self, bool isTopSite) {
    ChangeRequest(self, __func__, [&](auto& request) {
        if (request.isTopSite == isTopSite) return;
        request.isTopSite = isTopSite;
        request.platformRequestUpdated = false;
    });
}

double APS5_VABI _ZN7WebCore19ResourceRequestBase22defaultTimeoutIntervalEv() {
    return defaultTimeoutInterval;
}

void APS5_VABI _ZN7WebCore19ResourceRequestBase25setDefaultTimeoutIntervalEd(double timeoutInterval) {
    defaultTimeoutInterval = timeoutInterval;
}

void APS5_VABI _ZN7WebCore19ResourceRequestBase20clearHTTPContentTypeEv(void* self) {
    ChangeRequest(self, __func__, [function = __func__](auto& request) {
        RemoveHeaders(HeaderFields(request), {HTTPHeaderName::ContentType}, function);
        request.platformRequestUpdated = false;
    });
}

void APS5_VABI _ZN7WebCore19ResourceRequestBase22clearHTTPAuthorizationEv(void* self) {
    ChangeRequest(self, __func__, [function = __func__](auto& request) {
        if (!RemoveHeaders(HeaderFields(request), {HTTPHeaderName::Authorization}, function)) return;
        request.platformRequestUpdated = false;
    });
}

void APS5_VABI _ZN7WebCore19ResourceRequestBase15clearHTTPOriginEv(void* self) {
    ChangeRequest(self, __func__, [function = __func__](auto& request) {
        RemoveHeaders(HeaderFields(request), {HTTPHeaderName::Origin}, function);
        request.platformRequestUpdated = false;
    });
}

bool APS5_VABI _ZNK7WebCore19ResourceRequestBase13isConditionalEv(const void* self) {
    return WithUpdatedRequest(self, __func__, [function = __func__](const auto& request) {
        const auto& headers = HeaderFields(request);
        return std::ranges::any_of(ConditionalHeaders, [&](HTTPHeaderName name) { return FindHeader(headers, name, function) != headers.common.size; });
    });
}

void APS5_VABI _ZN7WebCore19ResourceRequestBase17makeUnconditionalEv(void* self) {
    ChangeRequest(self, __func__, [function = __func__](auto& request) {
        RemoveHeaders(HeaderFields(request), ConditionalHeaders, function);
    });
}

void APS5_VABI WKURLRequestSetDefaultTimeoutInterval(double timeoutInterval) {
    _ZN7WebCore19ResourceRequestBase25setDefaultTimeoutIntervalEd(timeoutInterval);
}

void APS5_VABI _ZN7WebCore19ResourceRequestBase11setHTTPBodyEON3WTF6RefPtrINS_8FormDataENS1_13DumbPtrTraitsIS3_EEEE(LegacyResourceRequestBase* self, NKWebKit::WebCoreAbi::FormData** httpBody) {
    if (!self) throw std::invalid_argument("null WebCore::ResourceRequestBase");
    if (!httpBody) throw std::invalid_argument("null WTF::RefPtr");
    auto reqAccess = CheckedWrite(self, __func__);
    auto& request = reqAccess.Ref();
    GuestWriteScope bodyPtrAccess(httpBody, sizeof(*httpBody), __func__, "null WTF::RefPtr");
    NKWebKit::WebCoreAbi::FormData* adopted = nullptr;
    CopyInGuest(&adopted, httpBody, sizeof(adopted), __func__);
    UpdateResourceRequest(request, __func__);
    auto* previous = static_cast<NKWebKit::WebCoreAbi::FormData*>(request.httpBody);
    StringScopes previousAccess(__func__);
    OpenReleasedBody(previous, previousAccess, __func__);
    NKWebKit::WebCoreAbi::FormData* cleared = nullptr;
    if (!GuestCopyOut_nid_no_patch(httpBody, &cleared, sizeof(cleared)))
        NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    request.httpBody = adopted;
    if (previous) previous->deref();
    request.resourceRequestBodyUpdated = true;
    request.platformRequestBodyUpdated = false;
}

String APS5_VABI _ZNK7WebCore19ResourceRequestBase15httpHeaderFieldERKN3WTF6StringE(const LegacyResourceRequestBase* self, const String* name) {
    const auto& request = CheckedRead(self, __func__);
    const auto& key = CheckedRead(name, __func__);
    UpdateResourceRequest(request, __func__);
    return GetHeader(reinterpret_cast<const NKWebKit::HttpAbi::HTTPHeaderMap&>(request.httpHeaderFields), key, __func__);
}

void APS5_VABI _ZN7WebCore19ResourceRequestBase12clearPurposeEv(void* self) {
    ChangeRequest(self, __func__, [function = __func__](auto& request) {
        RemoveHeaders(HeaderFields(request), {HTTPHeaderName::Purpose}, function);
        request.platformRequestUpdated = false;
    });
}

String APS5_VABI _ZN7WebCore19ResourceRequestBase13partitionNameERKN3WTF6StringE(const String* domain) {
    if (!domain) throw std::invalid_argument("ResourceRequestBase::partitionName: null domain");
    NKWebKit::WtfAbi::StringImpl* impl = nullptr;
    CopyInGuest(&impl, domain, sizeof(impl), __func__);
    if (!impl) return String(NKWebKit::WtfAbi::EmptyStringImpl());
    ValidateGuestStringImpl(impl, __func__);
    String highLevel = _ZN7WebCore28topPrivatelyControlledDomainERKN3WTF6StringE(domain);
    if (!highLevel.impl) return String(NKWebKit::WtfAbi::EmptyStringImpl());
    return highLevel;
}

void APS5_VABI _ZN7WebCore19ResourceRequestBase17clearHTTPReferrerEv(void* self) {
    ChangeRequest(self, __func__, [function = __func__](auto& request) {
        RemoveHeaders(HeaderFields(request), {HTTPHeaderName::Referer}, function);
        request.platformRequestUpdated = false;
    });
}

void APS5_VABI _ZN7WebCore19ResourceRequestBase17removeCredentialsEv(void* self) {
    ChangeRequest(self, __func__, [](auto& request) {
        if (!(request.url.passwordEnd > request.url.userStart)) return;
        _ZN3WTF3URL17removeCredentialsEv(&request.url);
        request.platformRequestUpdated = false;
    });
}

void APS5_VABI _ZN7WebCore19ResourceRequestBase17setAsIsolatedCopyERKNS_15ResourceRequestE(void* self, const void* other) {
    WithRequest(self, __func__, [&, function = __func__]<typename Request>(Request& request) {
        SetIsolatedCopy(request, CheckedRead(static_cast<const Request*>(other), function), function);
    });
}

void APS5_VABI _ZN7WebCore19ResourceRequestBase17setCachePartitionERKN3WTF6StringE(void*, const String*) {
}

void APS5_VABI _ZN7WebCore19ResourceRequestBase19setHTTPHeaderFieldsENS_13HTTPHeaderMapE(void* self, NKWebKit::WebCoreAbi::HTTPHeaderMap* headerFields) {
    if (!self) throw std::invalid_argument("null WebCore::ResourceRequestBase");
    if (!headerFields) throw std::invalid_argument("null WebCore::HTTPHeaderMap");
    WithRequest(self, __func__, [&, function = __func__](auto& request) {
        GuestWriteRef<NKWebKit::HttpAbi::HTTPHeaderMap> sourceAccess(
            reinterpret_cast<NKWebKit::HttpAbi::HTTPHeaderMap*>(headerFields), function, "null WebCore::HTTPHeaderMap");
        auto& source = sourceAccess.Ref();
        ValidateVector(source.common, function);
        ValidateVector(source.uncommon, function);
        UpdateResourceRequest(request, function);
        ReleaseHeaderMap(HeaderFields(request), function);
        auto& map = HeaderFields(request);
        map.common = std::move(source.common);
        map.uncommon = std::move(source.uncommon);
        source.common = {};
        source.uncommon = {};
        request.platformRequestUpdated = false;
    });
}

void APS5_VABI _ZN7WebCore19ResourceRequestBase37setExistingHTTPReferrerToOriginStringEv(void* self) {
    WithRequest(self, __func__, [function = __func__](auto& request) {
        auto& headers = HeaderFields(request);
        if (FindHeader(headers, HTTPHeaderName::Referer, function) == headers.common.size) return;
        UpdateResourceRequest(request, function);
        const String referrer = GetHeader(headers, HTTPHeaderName::Referer, function);
        const String origin = NKWebKit::WebCoreAbi::SecurityPolicyReferrerToOriginString(referrer);
        UpdateHeader(headers, HTTPHeaderName::Referer, origin, false, function);
        request.platformRequestUpdated = false;
    });
}

void APS5_VABI _ZN7WebCore19ResourceRequestBase50setResponseContentDispositionEncodingFallbackArrayERKN3WTF6StringES4_S4_(void* self, const String* first, const String* second, const String* third) {
    WithRequest(self, __func__, [&, function = __func__](auto& request) { SetFallbackArray(request, first, second, third, function); });
}

bool APS5_VABI _ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(const void* left, const void* right) {
    return WithRequest(left, __func__, [&, function = __func__]<typename Request>(const Request& first) {
        return EqualRequests(first, CheckedRead(static_cast<const Request*>(right), function), function);
    });
}

void* APS5_VABI _ZNK7WebCore19ResourceRequestBase12isolatedCopyEv(void* result, const void* self) {
    WithRequest(self, __func__, [&, function = __func__]<typename Request>(const Request& source) {
        GuestWriteScope resultAccess(result, sizeof(Request), function, "null WebCore::ResourceRequest result");
        Request request{};
        request.timeoutInterval = defaultTimeoutInterval;
        request.priority = 1;
        request.allowCookies = true;
        request.isAppInitiated = HasAppInitiatedFlag();
        request.httpMethod = DefaultHTTPMethod();
        request.cachePartition.impl = NKWebKit::WtfAbi::EmptyStringImpl();
        request.resourceRequestUpdated = true;
        request.resourceRequestBodyUpdated = true;
        SetIsolatedCopy(request, source, function);
        new (result) Request(std::move(request));
    });
    return result;
}

const NKWebKit::WebCoreAbi::HTTPHeaderMap& APS5_VABI _ZNK7WebCore19ResourceRequestBase16httpHeaderFieldsEv(const void* self) {
    return WithUpdatedRequest(self, __func__, [](const auto& request) -> const NKWebKit::WebCoreAbi::HTTPHeaderMap& { return request.httpHeaderFields; });
}

void* APS5_VABI _ZNK7WebCore19ResourceRequestBase8httpBodyEv(void* first, const void* second) {
    const auto bodyOf = [function = __func__](const void* self) {
        return WithUpdatedRequest(self, function, [&](const auto& request) {
            UpdateResourceRequestBody(request, function);
            return static_cast<NKWebKit::WebCoreAbi::FormData*>(request.httpBody);
        });
    };
    if (NKWebKit::ProgramWebKitVersion() != NKWebKit::WebKitVersion::V616) return bodyOf(first);
    auto* const body = bodyOf(second);
    GuestWriteRef<NKWebKit::WebCoreAbi::FormDataRefPtr> resultAccess(static_cast<NKWebKit::WebCoreAbi::FormDataRefPtr*>(first), __func__, "null WTF::RefPtr");
    if (body) {
        GuestWriteScope bodyAccess(body, sizeof(*body), __func__, "null WebCore::FormData");
        body->ref();
    }
    resultAccess.Ref().ptr = body;
    return first;
}

bool APS5_VABI _ZNK7WebCore19ResourceRequestBase9hasUploadEv(const void* self) {
    return WithUpdatedRequest(self, __func__, [function = __func__](const auto& request) {
        UpdateResourceRequestBody(request, function);
        const auto* body = CheckedFormData(request.httpBody, function);
        if (!body) return false;
        ValidateVector(body->elements, function);
        for (unsigned i = 0; i < body->elements.size; ++i) {
            const auto kind = static_cast<std::uint8_t>(body->elements.buffer[i].index & 0xFF);
            if (kind == kFileElement || kind == kBlobElement) return true;
            if (kind != kBytesElement && kind != kValuelessElement) throw std::invalid_argument("invalid WebCore::FormDataElement index");
        }
        return false;
    });
}

}

namespace {

using NKWebKit::WebCoreAbi::ResourceResponseBase;

constexpr int kMovedPermanently = 301;
constexpr int kFound = 302;
constexpr int kSeeOther = 303;

std::int16_t CopyStatusCode(const ResourceResponseBase* response, const char* function) {
    using namespace NKWebKit::NetworkAbi;
    return WithNetworkLayout<LegacyResourceResponse, ResourceResponseSdk400, ResourceResponse, ResourceResponse616>([&]<typename Response>(std::type_identity<Response>) {
        RequireReadableGuestBytes(response, sizeof(Response), function);
        std::int16_t statusCode{};
        CopyInGuest(&statusCode, &reinterpret_cast<const Response*>(response)->tail.httpStatusCode, sizeof(statusCode), function);
        return statusCode;
    });
}

template<class TVector>
void ValidateCopySource(const TVector& source, const char* function = "WebCore::ResourceRequestBase") {
    if (source.size > source.capacity) throw std::invalid_argument("invalid WTF::Vector size in a WebCore::ResourceRequest");
    if (source.capacity && !source.buffer) throw std::invalid_argument("null WTF::Vector storage in a WebCore::ResourceRequest");
    if (source.capacity) {
        using RawEntry = std::remove_pointer_t<decltype(source.buffer)>;
        constexpr std::size_t entrySize = std::is_void_v<RawEntry> ? sizeof(String) : sizeof(std::conditional_t<std::is_void_v<RawEntry>, char, RawEntry>);
        if (source.capacity > std::numeric_limits<std::size_t>::max() / entrySize)
            NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
        RequireReadableGuestBytes(source.buffer, static_cast<std::size_t>(source.capacity) * entrySize, function);
    }
}

void OpenCopiedString(NKWebKit::WtfAbi::StringImpl* impl, std::deque<GuestWriteScope>& scopes, const char* function) {
    if (!impl) return;
    ValidateGuestStringImpl(impl, function);
    scopes.emplace_back(impl, sizeof(*impl), function, "null WTF::StringImpl");
}

template<class TEntry, class TVector>
void CopyVector(TVector& target, const TVector& source) {
    target = {};
    if (!source.capacity) return;
    auto* buffer = static_cast<TEntry*>(_ZN3WTF10fastMallocEm(std::size_t{source.capacity} * sizeof(TEntry)));
    const auto* entries = static_cast<const TEntry*>(source.buffer);
    for (unsigned index = 0; index < source.size; ++index) new (&buffer[index]) TEntry(entries[index]);
    target.buffer = buffer;
    target.capacity = source.capacity;
    target.size = source.size;
}

LegacyResourceRequestBase CopyRequest(
    const LegacyResourceRequestBase& source, std::deque<GuestWriteScope>& stringScopes, const char* function) {
    const auto& sourceHeaders = HeaderFields(source);
    ValidateCopySource(sourceHeaders.common, function);
    ValidateCopySource(sourceHeaders.uncommon, function);
    ValidateCopySource(source.responseContentDispositionEncodingFallbackArray, function);
    OpenCopiedString(source.firstPartyForCookies.impl, stringScopes, function);
    OpenCopiedString(source.httpMethod.impl, stringScopes, function);
    OpenCopiedString(source.initiatorIdentifier.impl, stringScopes, function);
    OpenCopiedString(source.cachePartition.impl, stringScopes, function);
    for (unsigned index = 0; index < sourceHeaders.common.size; ++index)
        OpenCopiedString(sourceHeaders.common.buffer[index].value.impl, stringScopes, function);
    for (unsigned index = 0; index < sourceHeaders.uncommon.size; ++index) {
        OpenCopiedString(sourceHeaders.uncommon.buffer[index].key.impl, stringScopes, function);
        OpenCopiedString(sourceHeaders.uncommon.buffer[index].value.impl, stringScopes, function);
    }
    const auto* fallbackEntries = static_cast<const String*>(source.responseContentDispositionEncodingFallbackArray.buffer);
    for (unsigned index = 0; index < source.responseContentDispositionEncodingFallbackArray.size; ++index)
        OpenCopiedString(fallbackEntries[index].impl, stringScopes, function);
    std::optional<GuestWriteScope> bodyAccess;
    if (source.httpBody)
        bodyAccess.emplace(source.httpBody, SizeOfFormData(), function, "null WebCore::FormData");
    LegacyResourceRequestBase copy{};
    copy.timeoutInterval = source.timeoutInterval;
    Assign(copy.firstPartyForCookies, source.firstPartyForCookies, function);
    copy.httpMethod = source.httpMethod;
    copy.initiatorIdentifier = source.initiatorIdentifier;
    copy.cachePartition = source.cachePartition;
    auto& headers = HeaderFields(copy);
    CopyVector<NKWebKit::HttpAbi::CommonHeader>(headers.common, sourceHeaders.common);
    CopyVector<NKWebKit::HttpAbi::UncommonHeader>(headers.uncommon, sourceHeaders.uncommon);
    CopyVector<String>(copy.responseContentDispositionEncodingFallbackArray, source.responseContentDispositionEncodingFallbackArray);
    copy.httpBody = source.httpBody;
    if (copy.httpBody) static_cast<NKWebKit::WebCoreAbi::FormData*>(copy.httpBody)->ref();
    copy.cachePolicy = source.cachePolicy;
    copy.sameSiteDisposition = source.sameSiteDisposition;
    copy.priority = source.priority;
    copy.requester = source.requester;
    copy.inspectorInitiatorNodeIdentifier = source.inspectorInitiatorNodeIdentifier;
    copy.allowCookies = source.allowCookies;
    copy.resourceRequestBodyUpdated = source.resourceRequestBodyUpdated;
    copy.platformRequestBodyUpdated = source.platformRequestBodyUpdated;
    copy.hiddenFromInspector = source.hiddenFromInspector;
    copy.isTopSite = source.isTopSite;
    copy.isAppInitiated = source.isAppInitiated;
    return copy;
}

bool EqualLettersIgnoringASCIICase(const String& string, std::string_view lowerCaseLetters) {
    if (!string.impl || string.impl->length != lowerCaseLetters.size()) return false;
    const auto view = NKWebKit::WtfAbi::ViewOf(string.impl);
    for (unsigned index = 0; index < view.length; ++index) {
        if ((NKWebKit::WtfAbi::CodeUnitAt(view, index) | 0x20) != static_cast<unsigned char>(lowerCaseLetters[index])) return false;
    }
    return true;
}

bool ShouldUseGet(const String& method, int statusCode) {
    if (EqualLettersIgnoringASCIICase(method, "get") || EqualLettersIgnoringASCIICase(method, "head")) return false;
    if (statusCode == kMovedPermanently || statusCode == kFound) return EqualLettersIgnoringASCIICase(method, "post");
    return statusCode == kSeeOther;
}

bool IsASCIIAlphaCaselessEqual(char16_t unit, char lowerCaseLetter) {
    return (unit | 0x20) == static_cast<unsigned char>(lowerCaseLetter);
}

bool ProtocolIs(const String& string, std::string_view protocol) {
    const auto view = NKWebKit::WtfAbi::ViewOf(string.impl);
    bool isLeading = true;
    std::size_t position = 0;
    for (unsigned index = 0; index < view.length; ++index) {
        const char16_t unit = NKWebKit::WtfAbi::CodeUnitAt(view, index);
        if (isLeading) {
            if (unit <= u' ') continue;
            isLeading = false;
        } else if (unit == u'\t' || unit == u'\r' || unit == u'\n') {
            continue;
        }
        if (position == protocol.size()) return unit == u':';
        if (!IsASCIIAlphaCaselessEqual(unit, protocol[position++])) return false;
    }
    return false;
}

}

extern "C" LegacyResourceRequestBase APS5_VABI _ZNK7WebCore19ResourceRequestBase17redirectedRequestERKNS_16ResourceResponseEb(
    const LegacyResourceRequestBase* self, const ResourceResponseBase* redirectResponse, bool shouldClearReferrerOnHTTPSToHTTPRedirect) {
    const auto& source = CheckedRead(self, __func__);
    if (!redirectResponse) throw std::invalid_argument("null WebCore::ResourceResponseBase");
    const auto statusCode = CopyStatusCode(redirectResponse, __func__);
    std::optional<GuestWriteScope> sourceWrite;
    if (!source.resourceRequestUpdated)
        sourceWrite.emplace(const_cast<LegacyResourceRequestBase*>(self), sizeof(*self), __func__, "null WebCore::ResourceRequestBase");
    const String location = _ZNK7WebCore20ResourceResponseBase15httpHeaderFieldENS_14HTTPHeaderNameE(redirectResponse, HTTPHeaderName::Location);
    const URL& responseURL = _ZNK7WebCore20ResourceResponseBase3urlEv(redirectResponse);
    URL target{};
    if (location.impl && location.impl->length) _ZN3WTF3URLC2ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&target, &responseURL, &location, nullptr);
    const String ownURL(std::exchange(target.impl, nullptr));
    target.impl = ownURL.impl;

    std::deque<GuestWriteScope> stringScopes;
    LegacyResourceRequestBase request = CopyRequest(source, stringScopes, __func__);
    auto& headers = HeaderFields(request);
    request.resourceRequestUpdated = true;
    Assign(request.url, target, __func__);
    if (ShouldUseGet(source.httpMethod, statusCode)) {
        request.httpMethod = DefaultHTTPMethod();
        if (auto* body = static_cast<NKWebKit::WebCoreAbi::FormData*>(std::exchange(request.httpBody, nullptr))) {
            StringScopes releaseBodyScopes(__func__);
            OpenReleasedBody(body, releaseBodyScopes, __func__);
            body->deref();
        }
        request.resourceRequestBodyUpdated = true;
        request.platformRequestBodyUpdated = false;
        for (const HTTPHeaderName name : {HTTPHeaderName::ContentLength, HTTPHeaderName::ContentLanguage, HTTPHeaderName::ContentEncoding,
                                          HTTPHeaderName::ContentLocation, HTTPHeaderName::ContentType})
            _ZN7WebCore13HTTPHeaderMap6removeENS_14HTTPHeaderNameE(&headers, name);
    }
    if (shouldClearReferrerOnHTTPSToHTTPRedirect && !_ZNK3WTF3URL10protocolIsEPKc(&request.url, "https")) {
        const String referrer = _ZNK7WebCore13HTTPHeaderMap3getENS_14HTTPHeaderNameE(&headers, HTTPHeaderName::Referer);
        if (ProtocolIs(referrer, "https")) _ZN7WebCore13HTTPHeaderMap6removeENS_14HTTPHeaderNameE(&headers, HTTPHeaderName::Referer);
    }
    if (!_ZN3WTF27protocolHostAndPortAreEqualERKNS_3URLES2_(&request.url, &responseURL))
        _ZN7WebCore13HTTPHeaderMap6removeENS_14HTTPHeaderNameE(&headers, HTTPHeaderName::Origin);
    _ZN7WebCore13HTTPHeaderMap6removeENS_14HTTPHeaderNameE(&headers, HTTPHeaderName::Authorization);
    _ZN7WebCore13HTTPHeaderMap6removeENS_14HTTPHeaderNameE(&headers, HTTPHeaderName::ProxyAuthorization);
    if (sourceWrite) source.resourceRequestUpdated = true;
    return request;
}
