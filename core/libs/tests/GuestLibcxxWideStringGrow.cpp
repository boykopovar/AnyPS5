#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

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

bool IsLive(void* pointer) {
    try {
        static_cast<void>(ApplicationHeapUsableSize_nid_no_patch(pointer));
        return true;
    } catch (const std::exception&) {
        return false;
    }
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
bool snapshotTaken = false;
std::uintptr_t snapshotDataAddress = 0;

void ThrowingDescriptorWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == descriptorAddress && bytes == sizeof(std::uintptr_t) && !descriptorHookFired) {
        descriptorHookFired = true;
        snapshotTaken = true;
        std::memcpy(&snapshotDataAddress, reinterpret_cast<const void*>(descriptorAddress + 16), sizeof(snapshotDataAddress));
        throw std::runtime_error("descriptor write hook");
    }
}

void* protectedPage = nullptr;
void* protectedPage2 = nullptr;
std::uintptr_t straddlingDescriptor = 0;
std::uintptr_t protectTrigger = 0;
bool straddlingProtected = false;

void ProtectPage(void* page) {
#ifdef _WIN32
    DWORD oldProtect = 0;
    VirtualProtect(page, 4096, PAGE_READONLY, &oldProtect);
#else
    mprotect(page, static_cast<std::size_t>(sysconf(_SC_PAGESIZE)), PROT_READ);
#endif
}

void ProtectingDescriptorWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (bytes > sizeof(Representation) && replacementWrite == 0) replacementWrite = address;
    if (address < straddlingDescriptor || address >= straddlingDescriptor + sizeof(Representation)) return;
    if (address == straddlingDescriptor && !snapshotTaken) {
        snapshotTaken = true;
        std::memcpy(&snapshotDataAddress, reinterpret_cast<const void*>(straddlingDescriptor + 16),
                    sizeof(snapshotDataAddress));
    }
    if (straddlingProtected || address != protectTrigger) return;
    straddlingProtected = true;
    ProtectPage(protectedPage);
    if (protectedPage2 != nullptr) ProtectPage(protectedPage2);
}

void UnblockPage(void* page) {
#ifdef _WIN32
    DWORD oldProtect = 0;
    VirtualProtect(page, 4096, PAGE_READWRITE, &oldProtect);
#else
    mprotect(page, static_cast<std::size_t>(sysconf(_SC_PAGESIZE)), PROT_READ | PROT_WRITE);
#endif
}

std::uintptr_t blockedFlagDescriptor = 0;
void* blockedFlagPage = nullptr;
bool blockedFlagProtected = false;

void UnreadableFlagWriteHook(std::uintptr_t address, std::size_t) {
    if (address != blockedFlagDescriptor) return;
    if (!snapshotTaken) {
        snapshotTaken = true;
        std::memcpy(&snapshotDataAddress, reinterpret_cast<const void*>(blockedFlagDescriptor + 16),
                    sizeof(snapshotDataAddress));
    }
    if (blockedFlagProtected) return;
    blockedFlagProtected = true;
#ifdef _WIN32
    DWORD oldProtect = 0;
    VirtualProtect(blockedFlagPage, 4096, PAGE_NOACCESS, &oldProtect);
#else
    mprotect(blockedFlagPage, static_cast<std::size_t>(sysconf(_SC_PAGESIZE)), PROT_NONE);
#endif
}

void BlockPage(void* page) {
#ifdef _WIN32
    DWORD oldProtect = 0;
    VirtualProtect(page, 4096, PAGE_NOACCESS, &oldProtect);
#else
    mprotect(page, static_cast<std::size_t>(sysconf(_SC_PAGESIZE)), PROT_NONE);
#endif
}

std::uintptr_t refusedRestoreDescriptor = 0;
void* refusedFlagPage = nullptr;
void* refusedPointerPage = nullptr;
bool refusedFlagDone = false;
bool refusedPointerSeen = false;
bool refusedPointerDone = false;

void RefusedRestoreHook(std::uintptr_t address, std::size_t) {
    if (address == refusedRestoreDescriptor + 16) {
        if (!refusedPointerSeen) {
            refusedPointerSeen = true;
            return;
        }
        if (refusedPointerDone) return;
        refusedPointerDone = true;
        ProtectPage(refusedPointerPage);
        return;
    }
    if (address != refusedRestoreDescriptor) return;
    if (!snapshotTaken) {
        snapshotTaken = true;
        std::memcpy(&snapshotDataAddress, reinterpret_cast<const void*>(refusedRestoreDescriptor + 16),
                    sizeof(snapshotDataAddress));
    }
    if (refusedFlagDone) return;
    refusedFlagDone = true;
    BlockPage(refusedFlagPage);
}

std::uintptr_t secondPointerDescriptor = 0;
void* secondPointerPage = nullptr;
bool secondPointerSeen = false;
bool secondPointerProtected = false;

void SecondPointerWriteHook(std::uintptr_t address, std::size_t) {
    if (address == secondPointerDescriptor && !snapshotTaken) {
        snapshotTaken = true;
        std::memcpy(&snapshotDataAddress, reinterpret_cast<const void*>(secondPointerDescriptor + 16),
                    sizeof(snapshotDataAddress));
        return;
    }
    if (address != secondPointerDescriptor + 16) return;
    if (!secondPointerSeen) {
        secondPointerSeen = true;
        return;
    }
    if (secondPointerProtected) return;
    secondPointerProtected = true;
    ProtectPage(secondPointerPage);
}

std::uintptr_t gapDescriptor = 0;
void* gapFlagPage = nullptr;
void* gapPointerPage = nullptr;
unsigned gapFlagWrites = 0;
unsigned gapPointerWrites = 0;
bool gapPointerProtected = false;

void GapWriteHook(std::uintptr_t address, std::size_t) {
    if (address == gapDescriptor + 16) {
        ++gapPointerWrites;
        if (gapPointerWrites == 2 && !gapPointerProtected) {
            gapPointerProtected = true;
            ProtectPage(gapPointerPage);
        }
        return;
    }
    if (address != gapDescriptor) return;
    ++gapFlagWrites;
    if (!snapshotTaken) {
        snapshotTaken = true;
        std::memcpy(&snapshotDataAddress, reinterpret_cast<const void*>(gapDescriptor + 16),
                    sizeof(snapshotDataAddress));
    }
    if (gapFlagWrites == 1) ProtectPage(gapFlagPage);
    else if (gapFlagWrites == 2) UnblockPage(gapFlagPage);
}

std::uintptr_t restoreFlagDescriptor = 0;
void* restoreFlagPage = nullptr;
unsigned restoreFlagWrites = 0;

void RestoreFlagWriteHook(std::uintptr_t address, std::size_t) {
    if (address != restoreFlagDescriptor) return;
    ++restoreFlagWrites;
    if (!snapshotTaken) {
        snapshotTaken = true;
        std::memcpy(&snapshotDataAddress, reinterpret_cast<const void*>(restoreFlagDescriptor + 16),
                    sizeof(snapshotDataAddress));
    }
    if (restoreFlagWrites == 2) ProtectPage(restoreFlagPage);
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
    snapshotTaken = false;
    snapshotDataAddress = 0;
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
    Require(snapshotTaken && !IsLive(reinterpret_cast<void*>(snapshotDataAddress)));
    Require(GuestAllocations::GuestAllocationsLookup_nid_postfix(reinterpret_cast<std::uintptr_t>(characters), false) != nullptr);
    for (std::size_t index = 0; index < 24; ++index) Require(characters[index] == static_cast<Character>(0x100 + index));
    _ZdlPv_nid_postfix(characters);
}

void TestPartialPublication() {
    const std::size_t pageSize =
#ifdef _WIN32
        4096;
#else
        static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#endif
    auto* const characters = static_cast<Character*>(_Znwm_nid_postfix(24 * sizeof(Character)));
    for (std::size_t index = 0; index < 24; ++index) characters[index] = static_cast<Character>(0x200 + index);
    const LongString before{25, 20, characters};
#ifdef _WIN32
    void* const pages = VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Require(pages != nullptr);
#else
    void* const mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED);
    void* const pages = mapped;
#endif
    auto* const bytes = static_cast<unsigned char*>(pages);
    auto* const descriptor = bytes + pageSize - 8;
    std::memcpy(descriptor, &before, sizeof(before));
    std::array<unsigned char, sizeof(Representation)> expected{};
    std::memcpy(expected.data(), descriptor, expected.size());
    protectedPage = bytes;
    straddlingDescriptor = reinterpret_cast<std::uintptr_t>(descriptor);
    protectTrigger = straddlingDescriptor;
    straddlingProtected = false;
    snapshotTaken = false;
    snapshotDataAddress = 0;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ProtectingDescriptorWriteHook);
    bool rejected = false;
    try {
        _ZNSt3__112basic_stringIwNS_11char_traitsIwEENS_9allocatorIwEEE9__grow_byEmmmmmm_nid_postfix(
            descriptor, 23, 30, 20, 0, 0, 4);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    Require(rejected);
    Require(snapshotTaken && snapshotDataAddress != reinterpret_cast<std::uintptr_t>(characters));
    std::array<unsigned char, sizeof(Representation)> after{};
    std::memcpy(after.data(), descriptor, after.size());
    Require(after == expected);
    Require(!IsLive(reinterpret_cast<void*>(snapshotDataAddress)));
    Require(GuestAllocations::GuestAllocationsLookup_nid_postfix(reinterpret_cast<std::uintptr_t>(characters), false) != nullptr);
    for (std::size_t index = 0; index < 24; ++index) Require(characters[index] == static_cast<Character>(0x200 + index));
#ifdef _WIN32
    VirtualFree(pages, 0, MEM_RELEASE);
#else
    munmap(pages, pageSize * 2);
#endif
    _ZdlPv_nid_postfix(characters);
}

void TestUnwritableDescriptorPage() {
    const std::size_t pageSize =
#ifdef _WIN32
        4096;
#else
        static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#endif
    auto* const characters = static_cast<Character*>(_Znwm_nid_postfix(24 * sizeof(Character)));
    for (std::size_t index = 0; index < 24; ++index) characters[index] = static_cast<Character>(0x300 + index);
    const LongString before{25, 20, characters};
#ifdef _WIN32
    void* const pages = VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Require(pages != nullptr);
#else
    void* const mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED);
    void* const pages = mapped;
#endif
    auto* const bytes = static_cast<unsigned char*>(pages);
    auto* const descriptor = bytes + pageSize - 8;
    std::memcpy(descriptor, &before, sizeof(before));
    std::array<unsigned char, sizeof(Representation)> expected{};
    std::memcpy(expected.data(), descriptor, expected.size());
    protectedPage = bytes + pageSize;
    straddlingDescriptor = reinterpret_cast<std::uintptr_t>(descriptor);
    protectTrigger = straddlingDescriptor + 16;
    straddlingProtected = false;
    snapshotTaken = false;
    replacementWrite = 0;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ProtectingDescriptorWriteHook);
    bool rejected = false;
    try {
        _ZNSt3__112basic_stringIwNS_11char_traitsIwEENS_9allocatorIwEEE9__grow_byEmmmmmm_nid_postfix(
            descriptor, 23, 30, 20, 0, 0, 4);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    Require(rejected);
    std::array<unsigned char, sizeof(Representation)> after{};
    std::memcpy(after.data(), descriptor, after.size());
    Require(after == expected);
    Require(replacementWrite != 0 && GuestAllocations::GuestAllocationsLookup_nid_postfix(replacementWrite, false) == nullptr);
    Require(GuestAllocations::GuestAllocationsLookup_nid_postfix(reinterpret_cast<std::uintptr_t>(characters), false) != nullptr);
    for (std::size_t index = 0; index < 24; ++index) Require(characters[index] == static_cast<Character>(0x300 + index));
#ifdef _WIN32
    VirtualFree(pages, 0, MEM_RELEASE);
#else
    munmap(pages, pageSize * 2);
#endif
    _ZdlPv_nid_postfix(characters);
}

void TestMisalignedDescriptor() {
    const std::size_t pageSize =
#ifdef _WIN32
        4096;
#else
        static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#endif
    Representation storage{};
    storage[0] = 20;
    storage[1] = 0x4142;
    storage[2] = 0x4344;
    storage[3] = 0x4546;
#ifdef _WIN32
    void* const pages = VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Require(pages != nullptr);
#else
    void* const mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED);
    void* const pages = mapped;
#endif
    auto* const bytes = static_cast<unsigned char*>(pages);
    auto* const descriptor = bytes + pageSize - 4;
    std::memcpy(descriptor, storage.data(), sizeof(storage));
    std::array<unsigned char, sizeof(Representation)> expected{};
    std::memcpy(expected.data(), descriptor, expected.size());
    bool rejected = false;
    try {
        _ZNSt3__112basic_stringIwNS_11char_traitsIwEENS_9allocatorIwEEE9__grow_byEmmmmmm_nid_postfix(
            descriptor, 10, 45, 10, 0, 0, 0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(rejected);
    std::array<unsigned char, sizeof(Representation)> after{};
    std::memcpy(after.data(), descriptor, after.size());
    Require(after == expected);
#ifdef _WIN32
    VirtualFree(pages, 0, MEM_RELEASE);
#else
    munmap(pages, pageSize * 2);
#endif
}

void TestProtectedShortString() {
    const std::size_t pageSize =
#ifdef _WIN32
        4096;
#else
        static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#endif
    Representation storage{};
    storage[0] = 20;
    storage[1] = 0x4142;
    storage[2] = 0x4344;
    storage[3] = 0x4546;
#ifdef _WIN32
    void* const pages = VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Require(pages != nullptr);
#else
    void* const mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED);
    void* const pages = mapped;
#endif
    auto* const bytes = static_cast<unsigned char*>(pages);
    auto* const descriptor = bytes + pageSize - 8;
    std::memcpy(descriptor, storage.data(), sizeof(storage));
    std::array<unsigned char, sizeof(Representation)> expected{};
    std::memcpy(expected.data(), descriptor, expected.size());
    protectedPage = bytes;
    protectedPage2 = bytes + pageSize;
    straddlingDescriptor = reinterpret_cast<std::uintptr_t>(descriptor);
    protectTrigger = straddlingDescriptor;
    straddlingProtected = false;
    snapshotTaken = false;
    snapshotDataAddress = 0;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ProtectingDescriptorWriteHook);
    bool rejected = false;
    try {
        _ZNSt3__112basic_stringIwNS_11char_traitsIwEENS_9allocatorIwEEE9__grow_byEmmmmmm_nid_postfix(
            descriptor, 10, 45, 10, 0, 0, 0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    protectedPage2 = nullptr;
    Require(rejected);
    Require(snapshotTaken && snapshotDataAddress != 0);
    Require(std::memcmp(descriptor, expected.data(), 8) == 0);
    std::uintptr_t pointerField = 0;
    std::memcpy(&pointerField, descriptor + 16, sizeof(pointerField));
    Require(pointerField == snapshotDataAddress);
    Require(!IsLive(reinterpret_cast<void*>(snapshotDataAddress)));
#ifdef _WIN32
    VirtualFree(pages, 0, MEM_RELEASE);
#else
    munmap(pages, pageSize * 2);
#endif
}

void TestUnreadableFlagString() {
    const std::size_t pageSize =
#ifdef _WIN32
        4096;
#else
        static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#endif
    Representation storage{};
    storage[0] = 20;
    storage[1] = 0x4142;
    storage[2] = 0x4344;
    storage[3] = 0x4546;
#ifdef _WIN32
    void* const pages = VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Require(pages != nullptr);
#else
    void* const mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED);
    void* const pages = mapped;
#endif
    auto* const bytes = static_cast<unsigned char*>(pages);
    auto* const descriptor = bytes + pageSize - 8;
    std::memcpy(descriptor, storage.data(), sizeof(storage));
    std::array<unsigned char, sizeof(Representation)> expected{};
    std::memcpy(expected.data(), descriptor, expected.size());
    blockedFlagDescriptor = reinterpret_cast<std::uintptr_t>(descriptor);
    blockedFlagPage = bytes;
    blockedFlagProtected = false;
    snapshotTaken = false;
    snapshotDataAddress = 0;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(UnreadableFlagWriteHook);
    bool rejected = false;
    try {
        _ZNSt3__112basic_stringIwNS_11char_traitsIwEENS_9allocatorIwEEE9__grow_byEmmmmmm_nid_postfix(
            descriptor, 10, 45, 10, 0, 0, 0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    UnblockPage(bytes);
    Require(rejected);
    Require(snapshotTaken && snapshotDataAddress != 0 && blockedFlagProtected);
    std::array<unsigned char, sizeof(Representation)> after{};
    std::memcpy(after.data(), descriptor, after.size());
    Require(after == expected);
    Require(!IsLive(reinterpret_cast<void*>(snapshotDataAddress)));
#ifdef _WIN32
    VirtualFree(pages, 0, MEM_RELEASE);
#else
    munmap(pages, pageSize * 2);
#endif
}

void TestPinRefusedPointerRestore() {
    const std::size_t pageSize =
#ifdef _WIN32
        4096;
#else
        static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#endif
    auto* const characters = static_cast<Character*>(_Znwm_nid_postfix(24 * sizeof(Character)));
    for (std::size_t index = 0; index < 24; ++index) characters[index] = static_cast<Character>(0x600 + index);
    const LongString before{25, 20, characters};
#ifdef _WIN32
    void* const pages = VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Require(pages != nullptr);
#else
    void* const mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED);
    void* const pages = mapped;
#endif
    auto* const bytes = static_cast<unsigned char*>(pages);
    auto* const descriptor = bytes + pageSize - 8;
    std::memcpy(descriptor, &before, sizeof(before));
    std::array<unsigned char, sizeof(Representation)> expected{};
    std::memcpy(expected.data(), descriptor, expected.size());
    secondPointerDescriptor = reinterpret_cast<std::uintptr_t>(descriptor);
    secondPointerPage = bytes + pageSize;
    secondPointerSeen = false;
    secondPointerProtected = false;
    snapshotTaken = false;
    snapshotDataAddress = 0;
    {
        const auto pin = GuestAllocations::GuestAllocationsLookup_nid_postfix(reinterpret_cast<std::uintptr_t>(characters), false);
        Require(pin != nullptr);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(SecondPointerWriteHook);
        bool rejected = false;
        try {
            _ZNSt3__112basic_stringIwNS_11char_traitsIwEENS_9allocatorIwEEE9__grow_byEmmmmmm_nid_postfix(
                descriptor, 23, 30, 20, 0, 0, 4);
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        Require(rejected);
    }
    Require(snapshotTaken && snapshotDataAddress != 0 && secondPointerProtected);
    std::uint64_t flag = 0;
    std::memcpy(&flag, descriptor, sizeof(flag));
    Require(flag == (56 | 1));
    std::uintptr_t pointerField = 0;
    std::memcpy(&pointerField, descriptor + 16, sizeof(pointerField));
    Require(pointerField == snapshotDataAddress);
    Require(IsLive(reinterpret_cast<void*>(snapshotDataAddress)));
    _ZdlPv_nid_postfix(reinterpret_cast<void*>(snapshotDataAddress));
    for (std::size_t index = 0; index < 24; ++index) Require(characters[index] == static_cast<Character>(0x600 + index));
#ifdef _WIN32
    VirtualFree(pages, 0, MEM_RELEASE);
#else
    munmap(pages, pageSize * 2);
#endif
    _ZdlPv_nid_postfix(characters);
}

void TestUnreadableFlagFreed() {
    const std::size_t pageSize =
#ifdef _WIN32
        4096;
#else
        static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#endif
    Representation storage{};
    storage[0] = 20;
    storage[1] = 0x4142;
    storage[2] = 0x4344;
    storage[3] = 0x4546;
#ifdef _WIN32
    void* const pages = VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Require(pages != nullptr);
#else
    void* const mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED);
    void* const pages = mapped;
#endif
    auto* const bytes = static_cast<unsigned char*>(pages);
    auto* const descriptor = bytes + pageSize - 8;
    std::memcpy(descriptor, storage.data(), sizeof(storage));
    std::array<unsigned char, sizeof(Representation)> expected{};
    std::memcpy(expected.data(), descriptor, expected.size());
    refusedRestoreDescriptor = reinterpret_cast<std::uintptr_t>(descriptor);
    refusedFlagPage = bytes;
    refusedPointerPage = bytes + pageSize;
    refusedFlagDone = false;
    refusedPointerSeen = false;
    refusedPointerDone = false;
    snapshotTaken = false;
    snapshotDataAddress = 0;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(RefusedRestoreHook);
    bool rejected = false;
    try {
        _ZNSt3__112basic_stringIwNS_11char_traitsIwEENS_9allocatorIwEEE9__grow_byEmmmmmm_nid_postfix(
            descriptor, 10, 45, 10, 0, 0, 0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    UnblockPage(bytes);
    UnblockPage(bytes + pageSize);
    Require(rejected);
    Require(snapshotTaken && snapshotDataAddress != 0 && refusedFlagDone && refusedPointerDone);
    Require(std::memcmp(descriptor, expected.data(), 8) == 0);
    std::uintptr_t pointerField = 0;
    std::memcpy(&pointerField, descriptor + 16, sizeof(pointerField));
    Require(pointerField == snapshotDataAddress);
    Require(!IsLive(reinterpret_cast<void*>(snapshotDataAddress)));
#ifdef _WIN32
    VirtualFree(pages, 0, MEM_RELEASE);
#else
    munmap(pages, pageSize * 2);
#endif
}

void TestShortPointerRestoreRefused() {
    const std::size_t pageSize =
#ifdef _WIN32
        4096;
#else
        static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#endif
    constexpr std::array<Character, 10> initial{0x41, 0, 0x20ac, 0x61, 0x62, 0xd834, 0xdd1e, 0xfd, 0x2d, 0x5a};
    Representation storage{};
    storage[0] = 20;
    std::copy(initial.begin(), initial.end(), storage.begin() + 1);
#ifdef _WIN32
    void* const pages = VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Require(pages != nullptr);
#else
    void* const mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED);
    void* const pages = mapped;
#endif
    auto* const bytes = static_cast<unsigned char*>(pages);
    auto* const descriptor = bytes + pageSize - 16;
    std::memcpy(descriptor, storage.data(), sizeof(storage));
    std::array<unsigned char, sizeof(Representation)> expected{};
    std::memcpy(expected.data(), descriptor, expected.size());
    gapDescriptor = reinterpret_cast<std::uintptr_t>(descriptor);
    gapFlagPage = bytes;
    gapPointerPage = bytes + pageSize;
    gapFlagWrites = 0;
    gapPointerWrites = 0;
    gapPointerProtected = false;
    snapshotTaken = false;
    snapshotDataAddress = 0;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(GapWriteHook);
    bool rejected = false;
    try {
        _ZNSt3__112basic_stringIwNS_11char_traitsIwEENS_9allocatorIwEEE9__grow_byEmmmmmm_nid_postfix(
            descriptor, 10, 45, 10, 0, 0, 0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    UnblockPage(bytes);
    UnblockPage(bytes + pageSize);
    Require(rejected);
    Require(snapshotTaken && snapshotDataAddress != 0 && gapPointerProtected && gapFlagWrites == 2);
    Require(std::memcmp(descriptor, expected.data(), 16) == 0);
    std::uintptr_t pointerField = 0;
    std::memcpy(&pointerField, descriptor + 16, sizeof(pointerField));
    Require(pointerField == snapshotDataAddress);
    Require(!IsLive(reinterpret_cast<void*>(snapshotDataAddress)));
#ifdef _WIN32
    VirtualFree(pages, 0, MEM_RELEASE);
#else
    munmap(pages, pageSize * 2);
#endif
}

void TestRefusedFlagRestore() {
    const std::size_t pageSize =
#ifdef _WIN32
        4096;
#else
        static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#endif
    auto* const characters = static_cast<Character*>(_Znwm_nid_postfix(24 * sizeof(Character)));
    for (std::size_t index = 0; index < 24; ++index) characters[index] = static_cast<Character>(0x700 + index);
    const LongString before{25, 20, characters};
#ifdef _WIN32
    void* const pages = VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Require(pages != nullptr);
#else
    void* const mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED);
    void* const pages = mapped;
#endif
    auto* const bytes = static_cast<unsigned char*>(pages);
    auto* const descriptor = bytes + pageSize - 8;
    std::memcpy(descriptor, &before, sizeof(before));
    restoreFlagDescriptor = reinterpret_cast<std::uintptr_t>(descriptor);
    restoreFlagPage = bytes;
    restoreFlagWrites = 0;
    snapshotTaken = false;
    snapshotDataAddress = 0;
    {
        const auto pin = GuestAllocations::GuestAllocationsLookup_nid_postfix(reinterpret_cast<std::uintptr_t>(characters), false);
        Require(pin != nullptr);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(RestoreFlagWriteHook);
        bool rejected = false;
        try {
            _ZNSt3__112basic_stringIwNS_11char_traitsIwEENS_9allocatorIwEEE9__grow_byEmmmmmm_nid_postfix(
                descriptor, 23, 30, 20, 0, 0, 4);
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        Require(rejected);
    }
    UnblockPage(bytes);
    Require(snapshotTaken && snapshotDataAddress != 0 && restoreFlagWrites == 2);
    std::uint64_t flag = 0;
    std::memcpy(&flag, descriptor, sizeof(flag));
    Require(flag == (56 | 1));
    std::uintptr_t pointerField = 0;
    std::memcpy(&pointerField, descriptor + 16, sizeof(pointerField));
    Require(pointerField == snapshotDataAddress);
    Require(IsLive(reinterpret_cast<void*>(snapshotDataAddress)));
    for (std::size_t index = 0; index < 24; ++index) Require(characters[index] == static_cast<Character>(0x700 + index));
#ifdef _WIN32
    VirtualFree(pages, 0, MEM_RELEASE);
#else
    munmap(pages, pageSize * 2);
#endif
    _ZdlPv_nid_postfix(characters);
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    TestReadOnlyDescriptor();
    TestGrowth();
    TestPublicationFailure();
    TestPartialPublication();
    TestUnwritableDescriptorPage();
    TestMisalignedDescriptor();
    TestProtectedShortString();
    TestUnreadableFlagString();
    TestPinRefusedPointerRestore();
    TestUnreadableFlagFreed();
    TestShortPointerRestoreRefused();
    TestRefusedFlagRestore();
    return 0;
}
