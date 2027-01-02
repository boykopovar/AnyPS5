// Derived from Source/JavaScriptCore/yarr/RegularExpression.cpp@c55364d53f971f63a709976f168d932d558b8909
/*
 * Copyright (C) 2004, 2008, 2009 Apple Inc. All rights reserved.
 * Copyright (C) 2008 Collabora Ltd.
 * Copyright (C) 2011 Peter Varga (pvarga@webkit.org), University of Szeged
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

#include "prx/libSceJsc/include/YarrRegularExpressionExports.hpp"
#include "prx/libSceJsc/include/WtfSha1Exports.hpp"
#include "prx/libSceJsc/src/YarrRegExpEngine.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

extern "C" {
#include "libregexp.h"
}

namespace {

using Jsc::WtfAbi::StringImpl;
using Jsc::WtfAbi::StringImplFlag8Bit;
using EngineState = Jsc::YarrEngine::State;
using Jsc::YarrAbi::RegularExpression;
using Jsc::YarrAbi::RegularExpressionPrivate;
using Jsc::YarrAbi::StringReference;

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

bool ValidSpan(const void* pointer, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!pointer) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return bytes - 1 <= std::numeric_limits<std::uintptr_t>::max() - address;
}

bool CheckReadable(const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(source, bytes)) return false;
    const ErrnoGuard savedErrno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
    return GuestReadable_nid_no_patch(source, bytes);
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

bool Writable(void* destination, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(destination, bytes)) return false;
    const ErrnoGuard savedErrno;
    const GuestArena::HostWrite write(destination, bytes);
    return write.Open() && GuestWritable_nid_no_patch(destination, bytes);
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

template <typename T>
bool CopyOutAtOffset(void* base, std::size_t offset, const T& value) {
    if (!base) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    if (offset > std::numeric_limits<std::uintptr_t>::max() - address) return false;
    return CopyOut(reinterpret_cast<void*>(address + offset), value);
}

struct PrivateRegistry {
    std::mutex lock;
    std::unordered_map<const RegularExpressionPrivate*, const void*> entries;
};

PrivateRegistry& Registry() {
    static auto* instance = new PrivateRegistry;
    return *instance;
}

struct CopiedUnits {
    std::vector<std::uint8_t> bytes;
    unsigned length = 0;
    bool is8Bit = true;

    char16_t At(unsigned index) const {
        if (is8Bit) return bytes[index];
        char16_t unit = 0;
        std::memcpy(&unit, bytes.data() + static_cast<std::size_t>(index) * 2u, sizeof(unit));
        return unit;
    }

    const std::uint8_t* DataOrEmpty() const {
        static const std::uint8_t empty[2] = {};
        return bytes.empty() ? empty : bytes.data();
    }
};

struct GuestUnits {
    const std::uint8_t* data = nullptr;
    unsigned length = 0;
    bool is8Bit = true;

    const std::uint8_t* DataOrEmpty() const {
        static const std::uint8_t empty[2] = {};
        return data ? data : empty;
    }
};

GuestUnits CheckedUnits(const StringImpl* impl, const char* message) {
    if (!impl) return {};
    StringImpl header{};
    if (!CopyIn(impl, header)) throw std::invalid_argument(message);
    if (header.length && !header.data) throw std::invalid_argument(message);
    const bool is8Bit = (header.hashAndFlags & StringImplFlag8Bit) != 0;
    const std::size_t unitSize = is8Bit ? 1u : 2u;
    if (header.length > std::numeric_limits<std::size_t>::max() / unitSize)
        throw std::invalid_argument(message);
    const std::size_t byteLength = static_cast<std::size_t>(header.length) * unitSize;
    if (byteLength && (!ValidSpan(header.data, byteLength) || !CheckReadable(header.data, byteLength)))
        throw std::invalid_argument(message);
    return {byteLength ? static_cast<const std::uint8_t*>(static_cast<const void*>(header.data)) : nullptr, header.length, is8Bit};
}

CopiedUnits CopyUnits(const StringImpl* impl, const char* message) {
    const GuestUnits guest = CheckedUnits(impl, message);
    CopiedUnits units{{}, guest.length, guest.is8Bit};
    const std::size_t byteLength = static_cast<std::size_t>(guest.length) * (guest.is8Bit ? 1u : 2u);
    if (byteLength) {
        units.bytes.resize(byteLength);
        if (!CopyInBytes(units.bytes.data(), guest.data, byteLength))
            throw std::invalid_argument(message);
    }
    return units;
}

int HexValue(char16_t unit) {
    if (unit >= u'0' && unit <= u'9') return unit - u'0';
    if (unit >= u'a' && unit <= u'f') return unit - u'a' + 10;
    if (unit >= u'A' && unit <= u'F') return unit - u'A' + 10;
    return -1;
}

bool ReadEscape(const CopiedUnits& pattern, unsigned& index, unsigned end, char32_t& codePoint) {
    if (index + 1 >= end || pattern.At(index) != u'\\' || pattern.At(index + 1) != u'u') return false;
    unsigned cursor = index + 2;
    char32_t value = 0;
    if (cursor < end && pattern.At(cursor) == u'{') {
        unsigned digits = 0;
        for (++cursor; cursor < end && pattern.At(cursor) != u'}'; ++cursor, ++digits) {
            const int digit = HexValue(pattern.At(cursor));
            if (digit < 0) return false;
            value = value * 16 + static_cast<char32_t>(digit);
            if (value > 0x10FFFF) return false;
        }
        if (!digits || cursor >= end) return false;
        ++cursor;
    } else {
        if (cursor + 4 > end) return false;
        for (unsigned digits = 0; digits < 4; ++digits, ++cursor) {
            const int digit = HexValue(pattern.At(cursor));
            if (digit < 0) return false;
            value = value * 16 + static_cast<char32_t>(digit);
        }
    }
    index = cursor;
    codePoint = value;
    return true;
}

std::u32string GroupName(const CopiedUnits& pattern, unsigned begin, unsigned end) {
    std::u32string name;
    unsigned index = begin;
    while (index < end) {
        char32_t codePoint = 0;
        if (!ReadEscape(pattern, index, end, codePoint)) codePoint = pattern.At(index++);
        if (codePoint >= 0xDC00 && codePoint <= 0xDFFF && !name.empty() && name.back() >= 0xD800 && name.back() <= 0xDBFF) {
            name.back() = 0x10000 + ((name.back() - 0xD800) << 10) + (codePoint - 0xDC00);
            continue;
        }
        name.push_back(codePoint);
    }
    return name;
}

bool RejectedByYarr(const CopiedUnits& pattern) {
    std::vector<std::u32string> names;
    bool inClass = false;
    for (unsigned index = 0; index < pattern.length; ++index) {
        const char16_t unit = pattern.At(index);
        if (unit == u'\\') {
            ++index;
            continue;
        }
        if (inClass) {
            if (unit == u']') inClass = false;
            continue;
        }
        if (unit == u'[') {
            inClass = true;
            continue;
        }
        if (unit != u'(' || index + 2 >= pattern.length || pattern.At(index + 1) != u'?') continue;
        const char16_t kind = pattern.At(index + 2);
        if (kind == u':' || kind == u'=' || kind == u'!') continue;
        if (kind != u'<') return true;
        if (index + 3 < pattern.length && (pattern.At(index + 3) == u'=' || pattern.At(index + 3) == u'!')) return true;
        unsigned end = index + 3;
        while (end < pattern.length && pattern.At(end) != u'>') ++end;
        if (end == pattern.length) continue;
        std::u32string name = GroupName(pattern, index + 3, end);
        for (const std::u32string& seen : names) {
            if (seen == name) return true;
        }
        names.push_back(std::move(name));
    }
    return false;
}

void AppendUtf8(std::string& out, std::uint32_t codePoint) {
    if (codePoint < 0x80) {
        out.push_back(static_cast<char>(codePoint));
    } else if (codePoint < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (codePoint >> 6)));
        out.push_back(static_cast<char>(0x80 | (codePoint & 63)));
    } else if (codePoint < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (codePoint >> 12)));
        out.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 63)));
        out.push_back(static_cast<char>(0x80 | (codePoint & 63)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (codePoint >> 18)));
        out.push_back(static_cast<char>(0x80 | ((codePoint >> 12) & 63)));
        out.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 63)));
        out.push_back(static_cast<char>(0x80 | (codePoint & 63)));
    }
}

std::string EncodePattern(const CopiedUnits& pattern, bool unicode) {
    std::string out;
    for (unsigned index = 0; index < pattern.length; ++index) {
        std::uint32_t codePoint = pattern.At(index);
        if (unicode && codePoint >= 0xD800 && codePoint <= 0xDBFF && index + 1 < pattern.length) {
            const std::uint32_t next = pattern.At(index + 1);
            if (next >= 0xDC00 && next <= 0xDFFF) {
                codePoint = 0x10000 + ((codePoint - 0xD800) << 10) + (next - 0xDC00);
                ++index;
            }
        }
        AppendUtf8(out, codePoint);
    }
    return out;
}

bool IsEngineLimit(std::string_view message) {
    for (const std::string_view limit : {"too many captures", "too many named groups", "too many ranges", "too many imbricated quantifiers", "stack overflow"}) {
        if (message == limit) return true;
    }
    return false;
}

std::uint8_t* Compile(const CopiedUnits& pattern, int flags) {
    if (RejectedByYarr(pattern)) return nullptr;
    const std::string encoded = EncodePattern(pattern, (flags & LRE_FLAG_UNICODE) != 0);
    EngineState state{static_cast<const char*>(__builtin_frame_address(0)), 0};
    char message[128] = "";
    int length = 0;
    std::uint8_t* bytecode = lre_compile(&length, message, sizeof(message), encoded.c_str(), encoded.size(), flags, &state);
    if (bytecode) return bytecode;
    if (std::string_view(message) == "out of memory") throw std::bad_alloc();
    if (IsEngineLimit(message)) throw std::logic_error(std::string("JSC::Yarr::RegularExpression: pattern beyond a libregexp limit: ") + message);
    return nullptr;
}

void CheckedPrivate(const RegularExpression* self, RegularExpressionPrivate*& outPtr,
                    RegularExpressionPrivate& outState, const char* message) {
    RegularExpression expr{};
    if (!self || !CopyIn(self, expr) || !expr.d || !CopyIn(expr.d, outState))
        throw std::invalid_argument(message);
    {
        auto& registry = Registry();
        std::lock_guard lock(registry.lock);
        const auto found = registry.entries.find(expr.d);
        if (found == registry.entries.end() || found->second != outState.regExpByteCode)
            throw std::invalid_argument(message);
    }
    outPtr = expr.d;
}

bool IsInsideSurrogatePair(const std::uint8_t* buffer, unsigned length, int index) {
    if (index <= 0 || static_cast<unsigned>(index) >= length) return false;
    char16_t pair[2];
    std::memcpy(pair, buffer + static_cast<std::size_t>(index - 1) * 2, sizeof(pair));
    return pair[0] >= 0xD800 && pair[0] <= 0xDBFF && pair[1] >= 0xDC00 && pair[1] <= 0xDFFF;
}

int MatchBuffer(RegularExpressionPrivate& d, const std::uint8_t* buffer, unsigned length, bool is8Bit,
                int startFrom, int* matchLength, std::vector<char16_t>& split) {
    if (!d.regExpByteCode) return -1;
    const auto* bytecode = static_cast<const std::uint8_t*>(d.regExpByteCode);
    bool matched = false;
    std::uint8_t* captures[2 * 255] = {};
    if (length <= static_cast<unsigned>(INT_MAX) && static_cast<unsigned>(startFrom) <= length) {
        EngineState state{static_cast<const char*>(__builtin_frame_address(0)), 0};
        const int type = is8Bit ? 0 : 1;
        char16_t* replaced = nullptr;
        char16_t original = 0;
        if (!is8Bit && (lre_get_flags(bytecode) & LRE_FLAG_UNICODE) && IsInsideSurrogatePair(buffer, length, startFrom)) {
            if (split.empty()) {
                split.resize(length);
                std::memcpy(split.data(), buffer, std::size_t{length} * 2);
            }
            replaced = &split[static_cast<std::size_t>(startFrom - 1)];
            original = *replaced;
            *replaced = u'\uFFFD';
            buffer = reinterpret_cast<const std::uint8_t*>(split.data());
        }
        const int result = lre_exec(captures, bytecode, buffer, startFrom, static_cast<int>(length), type, &state);
        if (replaced) *replaced = original;
        if (result == LRE_RET_MEMORY_ERROR) throw std::bad_alloc();
        if (result == 1) matched = true;
        else if (result != 0 && result != LRE_RET_TIMEOUT) throw std::logic_error("JSC::Yarr::RegularExpression: unknown libregexp result " + std::to_string(result));
    }
    if (!matched) {
        d.lastMatchLength = -1;
        return -1;
    }
    const unsigned shift = is8Bit ? 0 : 1;
    const int begin = static_cast<int>((captures[0] - buffer) >> shift);
    const int end = static_cast<int>((captures[1] - buffer) >> shift);
    d.lastMatchLength = end - begin;
    if (matchLength) *matchLength = d.lastMatchLength;
    return begin;
}

int Match(RegularExpressionPrivate* dPtr, RegularExpressionPrivate& dState, const StringReference* string,
          int startFrom, int* matchLength) {
    StringReference stringRef{};
    if (!string || !CopyIn(string, stringRef))
        throw std::invalid_argument("JSC::Yarr::RegularExpression: null string reference");
    if (matchLength && !Writable(matchLength, sizeof(*matchLength)))
        throw std::invalid_argument("JSC::Yarr::RegularExpression: unwritable match length");
    if (!Writable(dPtr, sizeof(*dPtr)))
        throw std::invalid_argument("JSC::Yarr::RegularExpression: unwritable private state");
    if (!dState.regExpByteCode) return -1;
    if (!stringRef.impl) return -1;
    const GuestUnits input = CheckedUnits(stringRef.impl, "JSC::Yarr::RegularExpression: string with null characters and a nonzero length");
    int matchedLength = 0;
    std::vector<char16_t> split;
    const int begin = MatchBuffer(dState, input.DataOrEmpty(), input.length, input.is8Bit, startFrom, &matchedLength, split);
    if (!CopyOutAtOffset(dPtr, offsetof(RegularExpressionPrivate, lastMatchLength), dState.lastMatchLength))
        throw std::invalid_argument("JSC::Yarr::RegularExpression: unwritable private state");
    if (begin >= 0 && matchLength && !CopyOut(matchLength, matchedLength))
        throw std::invalid_argument("JSC::Yarr::RegularExpression: unwritable match length");
    return begin;
}

void Construct(RegularExpression* self, const StringReference* pattern, int caseSensitivity, int multilineMode, int unicodeMode) {
    if (!self || !Writable(self, sizeof(*self)))
        throw std::invalid_argument("JSC::Yarr::RegularExpression: null this");
    StringReference patternRef{};
    if (!pattern || !CopyIn(pattern, patternRef))
        throw std::invalid_argument("JSC::Yarr::RegularExpression: null pattern reference");
    const CopiedUnits units = CopyUnits(patternRef.impl, "JSC::Yarr::RegularExpression: pattern with null characters and a nonzero length");
    int flags = 0;
    if (caseSensitivity == Jsc::YarrAbi::TextCaseInsensitive) flags |= LRE_FLAG_IGNORECASE;
    if (multilineMode == Jsc::YarrAbi::MultilineEnabled) flags |= LRE_FLAG_MULTILINE;
    if (unicodeMode == Jsc::YarrAbi::UnicodeAwareMode) flags |= LRE_FLAG_UNICODE;
    std::uint8_t* bytecode = Compile(units, flags);
    struct BytecodeGuard {
        std::uint8_t* ptr;
        ~BytecodeGuard() noexcept { std::free(ptr); }
    } bytecodeGuard{bytecode};
    auto* d = static_cast<RegularExpressionPrivate*>(malloc_nid_postfix(sizeof(RegularExpressionPrivate)));
    if (!d) throw std::bad_alloc();
    struct PrivateGuard {
        RegularExpressionPrivate* ptr;
        ~PrivateGuard() noexcept { if (ptr) free_nid_postfix(ptr); }
    } privateGuard{d};
    RegularExpressionPrivate state{};
    state.refCount = 1;
    state.lastMatchLength = -1;
    state.numSubpatterns = bytecode ? static_cast<std::uint32_t>(lre_get_capture_count(bytecode) - 1) : 0;
    state.regExpByteCode = bytecode;
    if (!CopyOut(d, state))
        throw std::invalid_argument("JSC::Yarr::RegularExpression: unwritable private storage");
    {
        auto& registry = Registry();
        std::lock_guard lock(registry.lock);
        registry.entries[d] = bytecode;
    }
    struct RegistryGuard {
        const RegularExpressionPrivate* ptr;
        ~RegistryGuard() noexcept {
            if (!ptr) return;
            auto& registry = Registry();
            std::lock_guard lock(registry.lock);
            registry.entries.erase(ptr);
        }
    } registryGuard{d};
    const RegularExpression published{d};
    if (!CopyOut(self, published))
        throw std::invalid_argument("JSC::Yarr::RegularExpression: unwritable this");
    registryGuard.ptr = nullptr;
    privateGuard.ptr = nullptr;
    bytecodeGuard.ptr = nullptr;
}

const Jsc::WtfAbi::PersistenceAllocator* RequireAllocator() {
    const auto* allocator = RegisteredPersistenceAllocator_nid_no_patch();
    if (!allocator || !allocator->allocate || !allocator->deallocate)
        throw std::runtime_error("JSC::Yarr::replace: the string requires libSceNKWebKit fastMalloc");
    return allocator;
}

StringImpl* AllocateString(const Jsc::WtfAbi::PersistenceAllocator* allocator, const std::vector<char16_t>& units, bool is8Bit) {
    if (units.size() > std::numeric_limits<unsigned>::max()) throw std::length_error("JSC::Yarr::replace: result length above UINT_MAX");
    constexpr auto charactersOffset = offsetof(StringImpl, hashAndFlags) + sizeof(StringImpl::hashAndFlags);
    const std::size_t byteLength = units.size() * (is8Bit ? 1u : 2u);
    void* storage = allocator->allocate(std::max<std::size_t>(sizeof(StringImpl), charactersOffset + byteLength));
    if (!storage) throw std::bad_alloc();
    auto* characters = static_cast<std::uint8_t*>(storage) + charactersOffset;
    auto* impl = new (storage) StringImpl{2u, static_cast<unsigned>(units.size()), characters, is8Bit ? StringImplFlag8Bit : 0u};
    if (is8Bit) {
        for (std::size_t index = 0; index < units.size(); ++index) characters[index] = static_cast<std::uint8_t>(units[index]);
    } else if (byteLength) {
        std::memcpy(characters, units.data(), byteLength);
    }
    return impl;
}

void Replace(StringReference* string, const RegularExpression* target, const StringReference* replacement) {
    StringReference stringRef{};
    if (!string || !CopyIn(string, stringRef) || !Writable(string, sizeof(*string)))
        throw std::invalid_argument("JSC::Yarr::replace: null string reference");
    RegularExpressionPrivate* dPtr = nullptr;
    RegularExpressionPrivate dState{};
    CheckedPrivate(target, dPtr, dState, "JSC::Yarr::replace: null regular expression");
    if (!Writable(dPtr, sizeof(*dPtr)))
        throw std::invalid_argument("JSC::Yarr::replace: unwritable regular expression");
    StringReference replacementRef{};
    if (!replacement || !CopyIn(replacement, replacementRef))
        throw std::invalid_argument("JSC::Yarr::replace: null replacement reference");
    if (!stringRef.impl) return;
    const CopiedUnits input = CopyUnits(stringRef.impl, "JSC::Yarr::replace: string with null characters and a nonzero length");
    if (input.length > static_cast<unsigned>(INT_MAX)) return;
    const CopiedUnits replacementUnits = CopyUnits(replacementRef.impl, "JSC::Yarr::replace: replacement with null characters and a nonzero length");
    std::vector<char16_t> text;
    text.reserve(input.length);
    for (unsigned at = 0; at < input.length; ++at) text.push_back(input.At(at));
    std::vector<char16_t> rebuilt;
    unsigned index = 0;
    bool changed = false;
    std::vector<char16_t> split;
    while (index < text.size()) {
        int matchLength = 0;
        const int begin = MatchBuffer(dState, reinterpret_cast<const std::uint8_t*>(text.data()),
                                      static_cast<unsigned>(text.size()), false, static_cast<int>(index), &matchLength, split);
        if (begin < 0) break;
        const unsigned start = static_cast<unsigned>(begin);
        const unsigned removed = static_cast<unsigned>(matchLength);
        if (!removed && !replacementUnits.length) break;
        rebuilt.assign(text.begin(), text.begin() + start);
        for (unsigned at = 0; at < replacementUnits.length; ++at) rebuilt.push_back(replacementUnits.At(at));
        rebuilt.insert(rebuilt.end(), text.begin() + start + removed, text.end());
        text.swap(rebuilt);
        split.clear();
        index = start + replacementUnits.length;
        changed = true;
        if (!removed) break;
    }
    if (!CopyOutAtOffset(dPtr, offsetof(RegularExpressionPrivate, lastMatchLength), dState.lastMatchLength))
        throw std::invalid_argument("JSC::Yarr::replace: unwritable regular expression");
    if (!changed) return;
    StringImpl originalImpl{};
    if (!CopyIn(stringRef.impl, originalImpl) || !Writable(stringRef.impl, sizeof(StringImpl)))
        throw std::invalid_argument("JSC::Yarr::replace: unwritable source string");
    const auto* allocator = RequireAllocator();
    StringImpl* next = AllocateString(allocator, text, input.is8Bit && replacementUnits.is8Bit);
    struct NextStringGuard {
        const Jsc::WtfAbi::PersistenceAllocator* allocator;
        StringImpl* ptr;
        ~NextStringGuard() noexcept { if (ptr) allocator->deallocate(ptr); }
    } nextGuard{allocator, next};
    const bool isLastReference = originalImpl.refCount == 2;
    const std::uint32_t updatedRefCount = originalImpl.refCount > 2 ? originalImpl.refCount - 2 : 0;
    if (!isLastReference && !CopyOutAtOffset(stringRef.impl, offsetof(StringImpl, refCount), updatedRefCount))
        throw std::invalid_argument("JSC::Yarr::replace: unwritable source string");
    const StringReference updatedRef{next};
    if (!CopyOut(string, updatedRef)) {
        if (!isLastReference) (void)CopyOutAtOffset(stringRef.impl, offsetof(StringImpl, refCount), originalImpl.refCount);
        throw std::invalid_argument("JSC::Yarr::replace: unwritable string reference");
    }
    nextGuard.ptr = nullptr;
    if (isLastReference) static_cast<void>(Jsc::WtfAbi::String(stringRef.impl));
}

}

extern "C" {

void APS5_VABI _ZN3JSC4Yarr7replaceERN3WTF6StringERKNS0_17RegularExpressionERKS2_(StringReference* string, const RegularExpression* target, const StringReference* replacement) {
    Replace(string, target, replacement);
}

void APS5_VABI _ZN3JSC4Yarr17RegularExpressionC1ERKN3WTF6StringENS0_19TextCaseSensitivityENS0_13MultilineModeENS0_11UnicodeModeE(RegularExpression* self, const StringReference* pattern, int caseSensitivity, int multilineMode, int unicodeMode) {
    Construct(self, pattern, caseSensitivity, multilineMode, unicodeMode);
}

void APS5_VABI _ZN3JSC4Yarr17RegularExpressionC2ERKN3WTF6StringENS0_19TextCaseSensitivityENS0_13MultilineModeENS0_11UnicodeModeE(RegularExpression* self, const StringReference* pattern, int caseSensitivity, int multilineMode, int unicodeMode) {
    Construct(self, pattern, caseSensitivity, multilineMode, unicodeMode);
}

int APS5_VABI _ZNK3JSC4Yarr17RegularExpression5matchERKN3WTF6StringEiPi(const RegularExpression* self, const StringReference* string, int startFrom, int* matchLength) {
    RegularExpressionPrivate* dPtr = nullptr;
    RegularExpressionPrivate dState{};
    CheckedPrivate(self, dPtr, dState, "JSC::Yarr::RegularExpression::match: null this");
    return Match(dPtr, dState, string, startFrom, matchLength);
}

int APS5_VABI _ZNK3JSC4Yarr17RegularExpression9searchRevERKN3WTF6StringE(const RegularExpression* self, const StringReference* string) {
    RegularExpressionPrivate* dPtr = nullptr;
    RegularExpressionPrivate dState{};
    CheckedPrivate(self, dPtr, dState, "JSC::Yarr::RegularExpression::searchRev: null this");
    if (!Writable(dPtr, sizeof(*dPtr)))
        throw std::invalid_argument("JSC::Yarr::RegularExpression::searchRev: unwritable private state");
    StringReference stringRef{};
    if (!string || !CopyIn(string, stringRef))
        throw std::invalid_argument("JSC::Yarr::RegularExpression: null string reference");
    int lastPos = -1;
    int lastMatchLength = -1;
    if (dState.regExpByteCode && stringRef.impl) {
        const GuestUnits input = CheckedUnits(stringRef.impl, "JSC::Yarr::RegularExpression: string with null characters and a nonzero length");
        int start = 0;
        int pos = -1;
        std::vector<char16_t> split;
        do {
            int matchLength = 0;
            pos = MatchBuffer(dState, input.DataOrEmpty(), input.length, input.is8Bit, start, &matchLength, split);
            if (pos >= 0) {
                if (pos + matchLength > lastPos + lastMatchLength) {
                    lastPos = pos;
                    lastMatchLength = matchLength;
                }
                start = pos + 1;
            }
        } while (pos != -1);
    }
    if (!CopyOutAtOffset(dPtr, offsetof(RegularExpressionPrivate, lastMatchLength), lastMatchLength))
        throw std::invalid_argument("JSC::Yarr::RegularExpression::searchRev: unwritable private state");
    return lastPos;
}

bool APS5_VABI _ZNK3JSC4Yarr17RegularExpression7isValidEv(const RegularExpression* self) {
    RegularExpressionPrivate* dPtr = nullptr;
    RegularExpressionPrivate dState{};
    CheckedPrivate(self, dPtr, dState, "JSC::Yarr::RegularExpression::isValid: null this");
    return dState.regExpByteCode != nullptr;
}

void APS5_VABI JscRegularExpressionConstruct_nid_no_patch(RegularExpression* self, const StringReference* pattern, int caseSensitivity, int multilineMode, int unicodeMode) {
    Construct(self, pattern, caseSensitivity, multilineMode, unicodeMode);
}

int APS5_VABI JscRegularExpressionMatch_nid_no_patch(const RegularExpression* self, const StringReference* string, int startFrom, int* matchLength) {
    return _ZNK3JSC4Yarr17RegularExpression5matchERKN3WTF6StringEiPi(self, string, startFrom, matchLength);
}

bool APS5_VABI JscRegularExpressionValidate_nid_no_patch(RegularExpressionPrivate* d) {
    if (!d) return true;
    RegularExpressionPrivate state{};
    if (!CopyIn(d, state) || !Writable(d, sizeof(*d)) || state.refCount == 0) return false;
    auto& registry = Registry();
    std::lock_guard lock(registry.lock);
    const auto found = registry.entries.find(d);
    return found != registry.entries.end() && found->second == state.regExpByteCode;
}

void APS5_VABI JscRegularExpressionRelease_nid_no_patch(RegularExpressionPrivate* d) {
    if (!d) return;
    RegularExpressionPrivate state{};
    if (!CopyIn(d, state) || !Writable(d, sizeof(*d)) || state.refCount == 0)
        throw std::invalid_argument("JSC::Yarr::RegularExpression: invalid private state");
    {
        auto& registry = Registry();
        std::lock_guard lock(registry.lock);
        const auto found = registry.entries.find(d);
        if (found == registry.entries.end() || found->second != state.regExpByteCode)
            throw std::invalid_argument("JSC::Yarr::RegularExpression: unowned private state");
        if (state.refCount == 1) registry.entries.erase(found);
    }
    if (state.refCount != 1) {
        const std::uint32_t nextRefCount = state.refCount - 1;
        if (!CopyOutAtOffset(d, offsetof(RegularExpressionPrivate, refCount), nextRefCount))
            throw std::invalid_argument("JSC::Yarr::RegularExpression: unwritable private state");
        return;
    }
    std::free(state.regExpByteCode);
    free_nid_postfix(d);
}

}
