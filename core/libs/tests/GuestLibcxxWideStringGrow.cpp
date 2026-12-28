#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace {

using Character = std::uint16_t;
using Representation = std::array<Character, 12>;

std::uintptr_t replacementWrite = 0;

struct LongString {
    std::size_t taggedAllocation;
    std::size_t size;
    Character* data;
};

static_assert(sizeof(LongString) == sizeof(Representation));

void Require(bool condition) {
    if (!condition)
        std::abort();
}

LongString ReadLong(const Representation& storage) {
    LongString result{};
    std::memcpy(&result, storage.data(), sizeof(result));
    return result;
}

void RecordReplacementWrite(std::uintptr_t address, std::size_t bytes) {
    if (bytes == 24 * sizeof(Character))
        replacementWrite = address;
}

std::uintptr_t descriptorAddress = 0;
bool descriptorHookFired = false;

void ThrowingDescriptorWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == descriptorAddress && bytes == sizeof(Representation) && !descriptorHookFired) {
        descriptorHookFired = true;
        throw std::runtime_error("descriptor write hook");
    }
}

void TestReadOnlyDescriptor() {
    alignas(8) static constexpr Representation readOnly{2, 0x41};
    auto* const descriptor = const_cast<Character*>(readOnly.data());
    Require(!GuestWritable_nid_no_patch(descriptor, sizeof(readOnly)));
    replacementWrite = 0;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(RecordReplacementWrite);
    bool rejected = false;
    try {
        _ZNSt3__112basic_stringIwNS_11char_traitsIwEENS_9allocatorIwEEE9__grow_byEmmmmmm_nid_postfix(
            descriptor, 10, 13, 1, 1, 0, 12);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    Require(rejected && replacementWrite == 0);
}

void TestGrowth() {
    constexpr std::array<Character, 10> initial{0x41, 0, 0x20ac, 0x61, 0x62, 0xd834, 0xdd1e, 0xfd, 0x2d, 0x5a};
    alignas(8) Representation storage{};
    storage[0] = 2 * initial.size();
    std::copy(initial.begin(), initial.end(), storage.begin() + 1);
    std::size_t preservedWord{};
    std::memcpy(&preservedWord, storage.data() + 4, sizeof(preservedWord));

    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(RecordReplacementWrite);
    _ZNSt3__112basic_stringIwNS_11char_traitsIwEENS_9allocatorIwEEE9__grow_byEmmmmmm_nid_postfix(storage.data(), 10, 13, 10, 3, 2, 12);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    auto large = ReadLong(storage);
    Require(large.taggedAllocation == 25 && large.size == preservedWord && large.data != nullptr);
    Require(replacementWrite == reinterpret_cast<std::uintptr_t>(large.data));
    Require(std::equal(initial.begin(), initial.begin() + 3, large.data));
    Require(std::equal(initial.begin() + 5, initial.end(), large.data + 15));

    std::array<Character, 20> extended{};
    std::copy(initial.begin(), initial.begin() + 3, extended.begin());
    std::fill(extended.begin() + 3, extended.begin() + 15, 0x7acf);
    std::copy(initial.begin() + 5, initial.end(), extended.begin() + 15);
    std::copy(extended.begin(), extended.end(), large.data);
    large.data[extended.size()] = 0;
    large.size = extended.size();
    std::memcpy(storage.data(), &large, sizeof(large));

    const auto grow = _ZNSt3__112basic_stringIwNS_11char_traitsIwEENS_9allocatorIwEEE9__grow_byEmmmmmm_nid_postfix;
    const auto before = storage;
    {
        const auto pin = GuestAllocations::GuestAllocationsLookup_nid_postfix(
            reinterpret_cast<std::uintptr_t>(large.data), false);
        Require(pin != nullptr);
        bool rejected = false;
        try {
            grow(storage.data(), 23, 32, extended.size(), 0, 5, 30);
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        Require(rejected && storage == before);
        Require(std::equal(extended.begin(), extended.end(), large.data));
    }

    grow(storage.data(), 23, 32, extended.size(), 0, 5, 30);
    large = ReadLong(storage);
    Require(large.taggedAllocation == 57 && large.size == extended.size() && large.data != nullptr);
    Require(std::equal(extended.begin() + 5, extended.end(), large.data + 30));
    _ZdlPv_nid_postfix(large.data);
}

void TestPublicationFailure() {
    alignas(8) Representation storage{};
    auto* const characters = static_cast<Character*>(_Znwm_nid_postfix(24 * sizeof(Character)));
    for (std::size_t index = 0; index < 24; ++index) characters[index] = static_cast<Character>(0x100 + index);
    const LongString before{25, 20, characters};
    std::memcpy(storage.data(), &before, sizeof(before));
    const auto previousStorage = storage;
    descriptorAddress = reinterpret_cast<std::uintptr_t>(storage.data());
    descriptorHookFired = false;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ThrowingDescriptorWriteHook);
    bool rejected = false;
    try {
        _ZNSt3__112basic_stringIwNS_11char_traitsIwEENS_9allocatorIwEEE9__grow_byEmmmmmm_nid_postfix(
            storage.data(), 23, 30, 20, 0, 0, 4);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    Require(rejected && storage == previousStorage);
    Require(GuestAllocations::GuestAllocationsLookup_nid_postfix(reinterpret_cast<std::uintptr_t>(characters), false) != nullptr);
    for (std::size_t index = 0; index < 24; ++index) Require(characters[index] == static_cast<Character>(0x100 + index));
    _ZdlPv_nid_postfix(characters);
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    TestReadOnlyDescriptor();
    TestGrowth();
    TestPublicationFailure();
    return 0;
}
