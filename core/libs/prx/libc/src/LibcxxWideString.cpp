//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
// https://github.com/llvm/llvm-project/blob/6009708b4367171ccdbf4b5905cb6a803753fe18/libcxx/include/string

#include "prx/libc/include/Api.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace {

using Character = std::uint16_t;
using Representation = std::array<Character, 12>;

struct LongString {
    std::uint64_t taggedAllocation;
    std::uint64_t size;
    std::uint64_t address;
};

static_assert(sizeof(LongString) == sizeof(Representation));

constexpr std::uint64_t LongFlag = 1;
constexpr std::uint64_t MinimumAllocation = (sizeof(LongString) - 1) / sizeof(Character);
constexpr std::uint64_t Alignment = 16;
constexpr std::uint64_t AlignedCharacters = Alignment / sizeof(Character);
constexpr std::uint64_t BlockSize = 2048;
constexpr std::uint64_t MaximumSize = UINT64_MAX / sizeof(Character) - Alignment;

struct WideString {
    Representation representation{};
    bool isLong = false;
    std::uint64_t size = 0;
    std::uint64_t capacity = MinimumAllocation - 1;
    Character* data = nullptr;
};

struct Payload {
    const Character* source;
    std::uint64_t count;
    Character value;
};

[[noreturn]] void Inaccessible() {
    _ZSt18_Xinvalid_argumentPKc_nid_postfix("basic_string: inaccessible string storage");
}

WideString ReadString(const void* string) {
    WideString result;
    if (!GuestCopyIn_nid_no_patch(result.representation.data(), string, sizeof(result.representation))) Inaccessible();
    result.data = reinterpret_cast<Character*>(const_cast<void*>(string)) + 1;
    result.isLong = (result.representation[0] & LongFlag) != 0;
    if (!result.isLong) {
        result.size = (result.representation[0] & 0xffu) >> 1u;
        if (result.size >= MinimumAllocation) _ZSt18_Xinvalid_argumentPKc_nid_postfix("basic_string: invalid short size");
        return result;
    }
    const auto fields = std::bit_cast<LongString>(result.representation);
    const auto allocation = fields.taggedAllocation & ~LongFlag;
    if (allocation <= fields.size || allocation > MaximumSize || fields.address == 0 || allocation > (UINT64_MAX - fields.address) / sizeof(Character))
        _ZSt18_Xinvalid_argumentPKc_nid_postfix("basic_string: invalid long representation");
    result.size = fields.size;
    result.capacity = allocation - 1;
    result.data = reinterpret_cast<Character*>(static_cast<std::uintptr_t>(fields.address));
    return result;
}

void Copy(Character* destination, const Character* source, std::uint64_t count) {
    std::array<Character, BlockSize> block{};
    for (std::uint64_t copied = 0; copied < count;) {
        const auto step = std::min<std::uint64_t>(block.size(), count - copied);
        if (!GuestCopyIn_nid_no_patch(block.data(), source + copied, step * sizeof(Character)) ||
            !GuestCopyOut_nid_no_patch(destination + copied, block.data(), step * sizeof(Character))) {
            Inaccessible();
        }
        copied += step;
    }
}

std::vector<Character> ReadText(const WideString& string) {
    std::vector<Character> text;
    std::array<Character, BlockSize> block{};
    while (text.size() < string.size) {
        const auto step = std::min<std::uint64_t>(block.size(), string.size - text.size());
        if (!GuestCopyIn_nid_no_patch(block.data(), string.data + text.size(), step * sizeof(Character))) Inaccessible();
        text.insert(text.end(), block.begin(), block.begin() + static_cast<std::ptrdiff_t>(step));
    }
    return text;
}

void WriteRepresentation(void* string, const WideString& current, const Representation& representation) {
    if (GuestCopyOut_nid_no_patch(string, representation.data(), sizeof(representation))) return;
    GuestCopyOut_nid_no_patch(string, current.representation.data(), sizeof(current.representation));
    Inaccessible();
}

void Fill(Character* destination, std::uint64_t count, Character value) {
    std::array<Character, BlockSize> block{};
    block.fill(value);
    for (std::uint64_t written = 0; written < count;) {
        const auto step = std::min<std::uint64_t>(block.size(), count - written);
        if (!GuestCopyOut_nid_no_patch(destination + written, block.data(), step * sizeof(Character))) Inaccessible();
        written += step;
    }
}

void SetSize(void* string, const WideString& current, std::uint64_t size) {
    Fill(current.data + size, 1, 0);
    const auto shortSize = static_cast<unsigned char>(size << 1u);
    const bool written = current.isLong
        ? GuestCopyOut_nid_no_patch(static_cast<std::byte*>(string) + offsetof(LongString, size), &size, sizeof(size))
        : GuestCopyOut_nid_no_patch(string, &shortSize, sizeof(shortSize));
    if (!written) Inaccessible();
}

template <typename TWrite>
void Rewrite(void* string, const WideString& current, std::uint64_t first, std::uint64_t size, TWrite&& write) {
    auto replaced = current;
    replaced.data += first;
    replaced.size = std::min(size, current.size) - first + 1;
    const auto text = ReadText(replaced);
    try {
        write();
        SetSize(string, current, size);
    } catch (...) {
        GuestCopyOut_nid_no_patch(string, current.representation.data(), sizeof(current.representation));
        for (std::uint64_t restored = 0; restored < text.size(); restored += BlockSize) {
            const auto step = std::min<std::uint64_t>(BlockSize, text.size() - restored);
            GuestCopyOut_nid_no_patch(replaced.data + restored, text.data() + restored, step * sizeof(Character));
        }
        throw;
    }
}

std::uint64_t Recommend(std::uint64_t size) {
    if (size < MinimumAllocation) return MinimumAllocation - 1;
    return ((size + AlignedCharacters) & ~(AlignedCharacters - 1)) - 1;
}

void Reallocate(void* string, const WideString& current, std::uint64_t capacity, std::uint64_t oldSize,
                std::uint64_t copied, std::uint64_t deleted, const Payload& payload) {
    const auto tail = oldSize - copied - deleted;
    const auto size = copied + payload.count + tail;
    std::unique_ptr<Character, decltype(&_ZdlPv_nid_postfix)> allocation{
        static_cast<Character*>(_Znwm_nid_postfix((capacity + 1) * sizeof(Character))), &_ZdlPv_nid_postfix};
    auto* const data = allocation.get();
    Copy(data, current.data, copied);
    if (payload.source != nullptr) Copy(data + copied, payload.source, payload.count);
    else Fill(data + copied, payload.count, payload.value);
    Copy(data + copied + payload.count, current.data + copied + deleted, tail);
    Fill(data + size, 1, 0);
    const LongString fields{(capacity + 1) | LongFlag, size, reinterpret_cast<std::uintptr_t>(data)};
    WriteRepresentation(string, current, std::bit_cast<Representation>(fields));
    allocation.release();
    if (current.isLong) _ZdlPv_nid_postfix(current.data);
}

std::uint64_t GrownCapacity(std::uint64_t capacity, std::uint64_t added) {
    return capacity < MaximumSize / 2 - Alignment ? Recommend(std::max(capacity + added, 2 * capacity)) : MaximumSize - 1;
}

void GrowAndReplace(void* string, const WideString& current, std::uint64_t added, std::uint64_t oldSize,
                    std::uint64_t copied, std::uint64_t deleted, const Payload& payload) {
    if (added > MaximumSize - current.capacity - 1) _ZSt14_Xlength_errorPKc_nid_postfix("basic_string");
    Reallocate(string, current, GrownCapacity(current.capacity, added), oldSize, copied, deleted, payload);
}

}

extern "C" {

void APS5_VABI _ZNSt3__112basic_stringIwNS_11char_traitsIwEENS_9allocatorIwEEE21__grow_by_and_replaceEmmmmmmPKw_nid_postfix(
    void* string, std::uint64_t oldCapacity, std::uint64_t deltaCapacity, std::uint64_t oldSize,
    std::uint64_t copied, std::uint64_t deleted, std::uint64_t added, const std::uint16_t* source) {
    const auto current = ReadString(string);
    if (oldCapacity != current.capacity || oldSize > oldCapacity || copied > oldSize || deleted > oldSize - copied)
        _ZSt18_Xinvalid_argumentPKc_nid_postfix("basic_string::__grow_by_and_replace: invalid arguments");
    if (deltaCapacity <= MaximumSize - oldCapacity - 1) {
        const auto capacity = GrownCapacity(oldCapacity, deltaCapacity);
        const auto kept = oldSize - deleted;
        if (kept > capacity || added > capacity - kept || (added != 0 && source == nullptr))
            _ZSt18_Xinvalid_argumentPKc_nid_postfix("basic_string::__grow_by_and_replace: invalid arguments");
    }
    GrowAndReplace(string, current, deltaCapacity, oldSize, copied, deleted, {source, added, 0});
}

void APS5_VABI _ZNSt3__112basic_stringIwNS_11char_traitsIwEENS_9allocatorIwEEE7reserveEm_nid_postfix(void* string, std::uint64_t requested) {
    if (requested > MaximumSize) _ZSt14_Xlength_errorPKc_nid_postfix("basic_string");
    const auto current = ReadString(string);
    if (requested <= current.capacity) return;
    Reallocate(string, current, Recommend(requested), current.size, current.size, 0, {nullptr, 0, 0});
}

void APS5_VABI _ZNSt3__112basic_stringIwNS_11char_traitsIwEENS_9allocatorIwEEE6resizeEmw_nid_postfix(void* string, std::uint64_t size, std::uint16_t value) {
    const auto current = ReadString(string);
    if (size <= current.capacity) {
        Rewrite(string, current, std::min(size, current.size), size, [&] {
            if (size > current.size) Fill(current.data + current.size, size - current.size, value);
        });
        return;
    }
    const auto added = size - current.capacity;
    if (added > MaximumSize - current.capacity) _ZSt14_Xlength_errorPKc_nid_postfix("basic_string");
    Reallocate(string, current, GrownCapacity(current.capacity, added), current.size, current.size, 0,
               {nullptr, size - current.size, value});
}

void* APS5_VABI _ZNSt3__112basic_stringIwNS_11char_traitsIwEENS_9allocatorIwEEEaSERKS5__nid_postfix(void* string, const void* source) {
    if (string == source) return string;
    const auto current = ReadString(string);
    const auto from = ReadString(source);
    if (!current.isLong && !from.isLong) {
        WriteRepresentation(string, current, from.representation);
    } else if (from.size <= current.capacity) {
        const auto text = ReadText(from);
        Rewrite(string, current, 0, from.size, [&] { Copy(current.data, text.data(), text.size()); });
    } else {
        GrowAndReplace(string, current, from.size - current.capacity, current.size, 0, current.size, {from.data, from.size, 0});
    }
    return string;
}

}
