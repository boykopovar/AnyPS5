#include "prx/libSceAgc/Patch/include/Branch.hpp"
#include "prx/libSceAgc/Cb/include/Branch.hpp"
#include "prx/libSceAgc/Command/include/Packet.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

template <typename TAction>
void expectFailure(TAction action) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error("expected invalid input to fail");
}

const volatile std::uint64_t* compareAt(std::uint64_t address) {
    return reinterpret_cast<const volatile std::uint64_t*>(static_cast<std::uintptr_t>(address));
}

const volatile std::uint32_t* targetAt(std::uint64_t address) {
    return reinterpret_cast<const volatile std::uint32_t*>(static_cast<std::uintptr_t>(address));
}

struct Storage {
    std::array<std::uint32_t, 20> words{};
    CommandBuffer buffer{words.data(), words.data() + words.size(), words.data(), words.data() + words.size(), nullptr, nullptr, 0};
    std::uint32_t* packet = nullptr;

    Storage() {
        words.fill(0xabcdef01u);
        packet = sceAgcCbBranch(&buffer, 2, 3, compareAt(0x0000123456789ab8ull), 0x1122334455667788ull, 0x99aabbccddeeff00ull, 1, targetAt(0x0000002233445564ull), 0x123u, 2, targetAt(0x0000006677889900ull), 0x456u);
    }
};

void testWriter() {
    Storage storage;
    const std::array expected{0xc00c3f00u, 0x302u, 0x56789ab8u, 0x1234u, 0x55667788u, 0x11223344u, 0xddeeff00u, 0x99aabbccu, 0x33445564u, 0x22u, 0x10000123u, 0x77889900u, 0x66u, 0x20000456u};
    check(storage.packet == storage.words.data() && std::equal(expected.begin(), expected.end(), storage.packet), "incorrect branch packet");
    check(storage.buffer.cursor_up == storage.packet + expected.size() && sceAgcCbBranchGetSize() == expected.size() * sizeof(std::uint32_t), "branch size/cursor mismatch");
    check(storage.packet[expected.size()] == 0xabcdef01u, "branch command overwrote following word");
}

void testUnusedFields() {
    std::array<std::uint32_t, 64> words{};
    CommandBuffer buffer{words.data(), words.data() + words.size(), words.data(), words.data() + words.size(), nullptr, nullptr, 0};
    auto* packet = sceAgcCbBranch(&buffer, 1, 0, compareAt(0x0000001234567894ull), 0, 0, 0, targetAt(0x0000002233445564ull), 0x123u, 0, nullptr, 0);
    const std::array expected{0xc00c3f00u, 0x1u, 0x34567890u, 0x12u, 0u, 0u, 0u, 0u, 0x33445564u, 0x22u, 0x123u, 0u, 0u, 0u};
    check(std::equal(expected.begin(), expected.end(), packet), "an always-taken branch without an else target was not written");
    packet = sceAgcCbBranch(&buffer, 1, 0, nullptr, 0, 0, 0, nullptr, 0, 0, nullptr, 0);
    check(packet[1] == 1u && packet[2] == 0u && packet[8] == 0u && packet[10] == 0u, "an empty always-taken branch was not written");
    const auto cursor = buffer.cursor_up;
    expectFailure([&] { sceAgcCbBranch(&buffer, 1, 0, nullptr, 0, 0, 0, nullptr, 1, 0, nullptr, 0); });
    expectFailure([&] { sceAgcCbBranch(&buffer, 2, 0, nullptr, 0, 0, 0, targetAt(0x2000u), 1, 0, nullptr, 1); });
    expectFailure([&] { sceAgcCbBranch(&buffer, 1, 0, nullptr, 0, 0, 0, nullptr, 0x100000u, 0, nullptr, 0); });
    expectFailure([&] { sceAgcCbBranch(&buffer, 1, 0, nullptr, 0, 0, 0, nullptr, 0, 0, nullptr, 0x100000u); });
    check(buffer.cursor_up == cursor, "a rejected branch advanced the command buffer");
}

template <std::size_t Size>
void expectBranch(std::uint8_t mode, std::uint8_t compareFunction, std::uint64_t compareAddress, std::uint64_t mask, std::uint64_t reference, const std::array<std::uint32_t, Size>& head) {
    std::array<std::uint32_t, 16> words{};
    CommandBuffer buffer{words.data(), words.data() + words.size(), words.data(), words.data() + words.size(), nullptr, nullptr, 0};
    const auto* packet = sceAgcCbBranch(&buffer, mode, compareFunction, compareAt(compareAddress), mask, reference, 0, nullptr, 0, 0, nullptr, 0);
    check(packet == words.data() && std::equal(head.begin(), head.end(), packet), "console branch arguments were not encoded as the console does");
    check(buffer.cursor_up == packet + 14, "console branch cursor advance mismatch");
}

void testConsoleArguments() {
    expectBranch(0x11, 0x22, 0x33333333u, 0x44444444u, 0x55555555u, std::array{0xc00c3f00u, 0x201u, 0x33333330u, 0u, 0x44444444u, 0u, 0x55555555u, 0u});
    expectBranch(1, 2, 3, 4, 5, std::array{0xc00c3f00u, 0x201u, 0u, 0u, 4u, 0u, 5u, 0u});
    expectBranch(0x22, 0x44, 0, 0, 0, std::array{0xc00c3f00u, 0x402u, 0u, 0u, 0u, 0u, 0u, 0u});
    expectBranch(1, 3, 0x0000001234567894ull, 0, 0, std::array{0xc00c3f00u, 0x301u, 0x34567890u, 0x12u});
}

void testConsoleTargets() {
    struct Target { std::uint8_t cachePolicy; std::uint64_t address; std::uint32_t size; std::array<std::uint32_t, 3> words; };
    struct Case { Target first; Target second; };
    const std::array<Case, 2> cases{{
        {{1, 0x22334455667full, 0x12345u, {0x4455667cu, 0x2233u, 0x10012345u}}, {2, 0x33445566778full, 0x23456u, {0x5566778cu, 0x3344u, 0x20023456u}}},
        {{0xff, ~0ull, ~0u, {0xfffffffcu, 0xffffffffu, 0x300fffffu}}, {0xff, ~0ull, ~0u, {0xfffffffcu, 0xffffffffu, 0x300fffffu}}},
    }};
    for (const auto& item : cases) {
        std::array<std::uint32_t, 16> words{};
        CommandBuffer buffer{words.data(), words.data() + words.size(), words.data(), words.data() + words.size(), nullptr, nullptr, 0};
        const auto* packet = sceAgcCbBranch(&buffer, 1, 3, compareAt(0x112233445560ull), 0xa1a2a3a4a5a6a7a8ull, 0xb1b2b3b4b5b6b7b8ull, item.first.cachePolicy, targetAt(item.first.address), item.first.size, item.second.cachePolicy, targetAt(item.second.address), item.second.size);
        const std::array head{0xc00c3f00u, 0x301u, 0x33445560u, 0x1122u, 0xa5a6a7a8u, 0xa1a2a3a4u, 0xb5b6b7b8u, 0xb1b2b3b4u};
        check(packet == words.data() && std::equal(head.begin(), head.end(), packet), "console branch target arguments changed the comparison");
        check(std::equal(item.first.words.begin(), item.first.words.end(), packet + 8) && std::equal(item.second.words.begin(), item.second.words.end(), packet + 11), "console branch targets were not encoded as the console does");
        check(buffer.cursor_up == packet + 14, "console branch target cursor advance mismatch");
    }
}

void testLowAddressBits() {
    for (const std::uint32_t offset : {0u, 1u, 3u, 4u, 7u, 8u, 12u, 15u}) {
        const std::uint32_t low = offset < 8u ? 0x146c0u : 0x146c8u;
        for (const std::uint32_t function : {0u, 2u, 4u}) {
            expectBranch(1, static_cast<std::uint8_t>(function), 0x2000146c0ull + offset, 0x1111111111111111ull, 0x2222222222222222ull, std::array{0xc00c3f00u, 0x1u | (function << 8u), low, 2u, 0x11111111u, 0x11111111u, 0x22222222u, 0x22222222u});
        }
    }
}

void testCompareAddress() {
    Storage storage;
    auto expected = storage.words;
    expected[2] = 0xfedcba98u;
    expected[3] = 0x7654u;
    check(sceAgcBranchPatchSetCompareAddress(storage.packet, compareAt(0x00007654fedcba98ull)) == 0, "compare address setter failed");
    check(storage.words == expected, "compare address setter wrote the wrong words");
    expectFailure([&] { sceAgcBranchPatchSetCompareAddress(storage.packet, nullptr); });
    expectFailure([&] { sceAgcBranchPatchSetCompareAddress(storage.packet, compareAt(0x00007654fedcba9cull)); });
    expectFailure([&] { sceAgcBranchPatchSetCompareAddress(nullptr, compareAt(0x1000u)); });
    check(storage.words == expected, "invalid compare address modified the packet");
}

template <typename TSetter>
void testTarget(TSetter setter, std::size_t field, std::uint32_t cachePolicyBits, const char* name) {
    Storage storage;
    auto expected = storage.words;
    expected[field] = 0x89abcdecu;
    expected[field + 1] = 0x4567u;
    expected[field + 2] = cachePolicyBits | 0xfffffu;
    check(setter(storage.packet, targetAt(0x0000456789abcdecull), 0xfffffu) == 0, name);
    check(storage.words == expected, name);
    expected[field] = 0x1000u;
    expected[field + 1] = 0;
    expected[field + 2] = cachePolicyBits;
    check(setter(storage.packet, targetAt(0x1000u), 0) == 0, name);
    check(storage.words == expected, name);
    expectFailure([&] { setter(storage.packet, nullptr, 1); });
    expectFailure([&] { setter(storage.packet, targetAt(0x1002u), 1); });
    expectFailure([&] { setter(storage.packet, targetAt(0x2000u), 0x100000u); });
    expectFailure([&] { setter(nullptr, targetAt(0x2000u), 1); });
    check(storage.words == expected, name);
}

template <typename TSetter>
void testTargetWithCachePolicy(TSetter setter, std::size_t field, const char* name) {
    Storage storage;
    auto expected = storage.words;
    expected[field] = 0x89abcdecu;
    expected[field + 1] = 0x4567u;
    expected[field + 2] = 0x30000004u;
    check(setter(storage.packet, 3, targetAt(0x0000456789abcdecull), 4) == 0, name);
    check(storage.words == expected, name);
    expected[field] = 0x1000u;
    expected[field + 1] = 0;
    expected[field + 2] = 0xfffffu;
    check(setter(storage.packet, 0, targetAt(0x1000u), 0xfffffu) == 0, name);
    check(storage.words == expected, name);
    expectFailure([&] { setter(storage.packet, 4, targetAt(0x2000u), 1); });
    expectFailure([&] { setter(storage.packet, 1, nullptr, 1); });
    expectFailure([&] { setter(storage.packet, 1, targetAt(0x1002u), 1); });
    expectFailure([&] { setter(storage.packet, 1, targetAt(0x2000u), 0x100000u); });
    expectFailure([&] { setter(nullptr, 1, targetAt(0x2000u), 1); });
    storage.packet[0] = 0xc00b3f00u;
    expected[0] = 0xc00b3f00u;
    expectFailure([&] { setter(storage.packet, 1, targetAt(0x2000u), 1); });
    check(storage.words == expected, name);
}

void testMalformedPackets() {
    for (const auto header : {0xc0023f00u, 0xc00b3f00u, 0xc00c3f02u, 0xc00c2200u}) {
        Storage storage;
        storage.packet[0] = header;
        const auto malformed = storage.words;
        expectFailure([&] { sceAgcBranchPatchSetCompareAddress(storage.packet, compareAt(0x1000u)); });
        expectFailure([&] { sceAgcBranchPatchSetThenTarget(storage.packet, targetAt(0x2000u), 1); });
        expectFailure([&] { sceAgcBranchPatchSetElseTarget(storage.packet, targetAt(0x2000u), 1); });
        check(storage.words == malformed, "setter modified a packet that is not a branch");
    }
}

void testUnmappedAndReadOnlyTargetPackets() {
    Storage storage;
    static const std::array<std::uint32_t, 14> readOnly{0xc00c3f00u};
    check(storage.packet[0] == readOnly[0], "read-only branch fixture header differs from a branch packet");
    auto* unmapped = reinterpret_cast<std::uint32_t*>(std::uintptr_t{0x10});
    auto* readOnlyPacket = const_cast<std::uint32_t*>(readOnly.data());
    errno = 71;
    expectFailure([&] { sceAgcBranchPatchSetThenTarget(unmapped, targetAt(0x2000u), 1); });
    check(errno == 71, "unmapped then target patch mutated errno");
    expectFailure([&] { sceAgcBranchPatchSetThenTarget(readOnlyPacket, targetAt(0x2000u), 1); });
    check(errno == 71, "read-only then target patch mutated errno");
    expectFailure([&] { sceAgcBranchPatchSetElseTarget(unmapped, targetAt(0x2000u), 1); });
    check(errno == 71, "unmapped else target patch mutated errno");
    expectFailure([&] { sceAgcBranchPatchSetElseTarget(readOnlyPacket, targetAt(0x2000u), 1); });
    check(errno == 71, "read-only else target patch mutated errno");
    expectFailure([&] { sceAgcBranchPatchSetThenTarget_0300(unmapped, 1, targetAt(0x2000u), 1); });
    check(errno == 71, "unmapped 3.00 then target patch mutated errno");
    expectFailure([&] { sceAgcBranchPatchSetThenTarget_0300(readOnlyPacket, 1, targetAt(0x2000u), 1); });
    check(errno == 71, "read-only 3.00 then target patch mutated errno");
    expectFailure([&] { sceAgcBranchPatchSetElseTarget_0300(unmapped, 1, targetAt(0x2000u), 1); });
    check(errno == 71, "unmapped 3.00 else target patch mutated errno");
    expectFailure([&] { sceAgcBranchPatchSetElseTarget_0300(readOnlyPacket, 1, targetAt(0x2000u), 1); });
    check(errno == 71, "read-only 3.00 else target patch mutated errno");
    check(std::all_of(readOnly.begin() + 1, readOnly.end(), [](std::uint32_t word) { return word == 0u; }), "a target patch of a read-only packet changed it");
}

}

void testUnmappedCompareAddressPacket() {
    Storage storage;
    static const std::array<std::uint32_t, 14> readOnly{0xc00c3f00u};
    check(storage.packet[0] == readOnly[0], "read-only branch fixture header differs from a branch packet");
    auto* unmapped = reinterpret_cast<std::uint32_t*>(std::uintptr_t{0x10});
    expectFailure([&] { sceAgcBranchPatchSetCompareAddress(unmapped, compareAt(0x1000u)); });
    expectFailure([&] { sceAgcBranchPatchSetCompareAddress(const_cast<std::uint32_t*>(readOnly.data()), compareAt(0x1000u)); });
    check(readOnly[2] == 0 && readOnly[3] == 0, "a compare address patch of a read-only packet changed it");
}

class SplitPagePair {
public:
    SplitPagePair() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        memory = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 2 * pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        check(memory != nullptr, "VirtualAlloc failed");
#else
        const long size = sysconf(_SC_PAGESIZE);
        check(size > 0, "sysconf(_SC_PAGESIZE) failed");
        pageSize = static_cast<std::size_t>(size);
        void* mapped = mmap(nullptr, 2 * pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        check(mapped != MAP_FAILED, "mmap failed");
        memory = static_cast<std::uint8_t*>(mapped);
#endif
    }

    ~SplitPagePair() {
#ifdef _WIN32
        if (memory != nullptr) VirtualFree(memory, 0, MEM_RELEASE);
#else
        if (memory != nullptr) munmap(memory, 2 * pageSize);
#endif
    }

    SplitPagePair(const SplitPagePair&) = delete;
    SplitPagePair& operator=(const SplitPagePair&) = delete;

    std::uint32_t* PacketEndingWordsAfterBoundary(std::size_t wordsBeforeBoundary) const {
        return reinterpret_cast<std::uint32_t*>(memory + pageSize - wordsBeforeBoundary * sizeof(std::uint32_t));
    }

    void SetSecondPageReadOnly(bool readOnly) {
#ifdef _WIN32
        DWORD previous = 0;
        check(VirtualProtect(memory + pageSize, pageSize, readOnly ? PAGE_READONLY : PAGE_READWRITE, &previous) != 0, "VirtualProtect failed");
#else
        check(mprotect(memory + pageSize, pageSize, readOnly ? PROT_READ : (PROT_READ | PROT_WRITE)) == 0, "mprotect failed");
#endif
    }

private:
    std::uint8_t* memory = nullptr;
    std::size_t pageSize = 0;
};

void testCrossPageReadOnlyBoundary() {
    SplitPagePair pages;
    {
        auto* packet = pages.PacketEndingWordsAfterBoundary(3);
        Storage templateStorage;
        std::memcpy(packet, templateStorage.packet, 14 * sizeof(std::uint32_t));
        const std::uint32_t originalWord2 = packet[2];
        const std::uint32_t originalWord3 = packet[3];
        pages.SetSecondPageReadOnly(true);
        errno = 71;
        expectFailure([&] { sceAgcBranchPatchSetCompareAddress(packet, compareAt(0x00007654fedcba98ull)); });
        check(errno == 71, "cross-page compare address patch mutated errno");
        check(packet[2] == originalWord2 && packet[3] == originalWord3, "cross-page compare address patch modified packet before failing");
        pages.SetSecondPageReadOnly(false);
        check(sceAgcBranchPatchSetCompareAddress(packet, compareAt(0x00007654fedcba98ull)) == 0, "writable cross-page compare address patch failed");
        check(packet[2] == 0xfedcba98u && packet[3] == 0x7654u, "writable cross-page compare address patch wrote wrong words");
    }
    {
        auto* packet = pages.PacketEndingWordsAfterBoundary(9);
        Storage templateStorage;
        std::memcpy(packet, templateStorage.packet, 14 * sizeof(std::uint32_t));
        const std::uint32_t originalWord8 = packet[8];
        const std::uint32_t originalWord9 = packet[9];
        const std::uint32_t originalWord10 = packet[10];
        pages.SetSecondPageReadOnly(true);
        errno = 71;
        expectFailure([&] { sceAgcBranchPatchSetThenTarget(packet, targetAt(0x0000456789abcdecull), 0x123u); });
        check(errno == 71, "cross-page target patch mutated errno");
        check(packet[8] == originalWord8 && packet[9] == originalWord9 && packet[10] == originalWord10, "cross-page target patch modified packet before failing");
        pages.SetSecondPageReadOnly(false);
        check(sceAgcBranchPatchSetThenTarget(packet, targetAt(0x0000456789abcdecull), 0x123u) == 0, "writable cross-page target patch failed");
        check(packet[8] == 0x89abcdecu && packet[9] == 0x4567u && packet[10] == 0x10000123u, "writable cross-page target patch wrote wrong words");
    }
}

int main() {
    try {
        testWriter();
        testUnusedFields();
        testConsoleArguments();
        testConsoleTargets();
        testLowAddressBits();
        testCompareAddress();
        testUnmappedCompareAddressPacket();
        testUnmappedAndReadOnlyTargetPackets();
        testCrossPageReadOnlyBoundary();
        testTarget(sceAgcBranchPatchSetThenTarget, 8, 0x10000000u, "then target setter wrote the wrong words");
        testTarget(sceAgcBranchPatchSetElseTarget, 11, 0x20000000u, "else target setter wrote the wrong words");
        testTargetWithCachePolicy(sceAgcBranchPatchSetThenTarget_0300, 8, "3.00 then target setter wrote the wrong words");
        testTargetWithCachePolicy(sceAgcBranchPatchSetElseTarget_0300, 11, "3.00 else target setter wrote the wrong words");
        testMalformedPackets();
        std::puts("AGC branch patch tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
