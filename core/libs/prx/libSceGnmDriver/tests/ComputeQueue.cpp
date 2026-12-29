#include "prx/libSceGnmDriver/libSceGnmDriver.hpp"
#include "prx/libSceAgcDriver/Eq/include/Event.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Equeue/Equeue.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "SceTypes.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <future>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

template<typename TAction>
std::string ExpectFailure(TAction action) {
    try { action(); }
    catch (const std::runtime_error& error) { return error.what(); }
    throw std::runtime_error("expected an exception");
}

constexpr std::uint32_t OpNop = 0x10;
constexpr std::uint32_t RingWords = 16;
constexpr std::size_t BlockBytes = 65536;

constexpr std::uint32_t Type3(std::uint32_t opcode, std::uint32_t bodyWords) {
    return 0xc0000000u | ((bodyWords - 1u) << 16u) | (opcode << 8u);
}

struct Memory {
    alignas(256) std::uint32_t ringA[RingWords];
    alignas(256) std::uint32_t ringB[RingWords];
    alignas(256) std::uint32_t called[8];
    alignas(256) std::uint32_t readA;
    alignas(256) std::uint32_t readB;
    alignas(256) volatile std::uint32_t gate;
    alignas(256) volatile std::uint32_t direct;
    alignas(256) volatile std::uint32_t indirect;
    alignas(256) volatile std::uint32_t wrapped;
    alignas(256) volatile std::uint32_t waiting;
    alignas(256) volatile std::uint32_t independent;
    alignas(256) std::uint32_t outer[32];
    alignas(256) std::uint32_t inner[16];
    alignas(256) std::uint32_t innermost[8];
    alignas(256) std::uint32_t levels[5][16];
    alignas(256) volatile std::uint32_t released;
    alignas(256) volatile std::uint64_t releasedWide;
    alignas(256) volatile std::uint32_t afterPrefetch;
    alignas(256) volatile std::uint32_t refused;
    alignas(256) volatile std::uint32_t predicated;
    alignas(256) volatile std::uint32_t workload;
};

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "cannot allocate the guest block");
        std::memset(block, 0, BlockBytes);
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        VirtualFree(block, 0, MEM_RELEASE);
#else
        std::free(block);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    Memory& Data() { return *reinterpret_cast<Memory*>(block); }

private:
    std::uint8_t* block = nullptr;
};

std::uint32_t Low(const volatile void* pointer) {
    return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(pointer));
}

std::uint32_t High(const volatile void* pointer) {
    return static_cast<std::uint32_t>(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer)) >> 32u);
}

void WriteData(std::vector<std::uint32_t>& words, volatile std::uint32_t* target, std::uint32_t value) {
    words.insert(words.end(), {0xc0033700u, 0x00100200u, Low(target), High(target), value});
}

void WaitEqual(std::vector<std::uint32_t>& words, volatile std::uint32_t* target, std::uint32_t value) {
    words.insert(words.end(), {0xc0053c00u, 0x13u, Low(target), High(target), value, 0xffffffffu, 0x19u});
}

std::uint32_t Put(std::uint32_t* ring, std::uint32_t offset, const std::vector<std::uint32_t>& words) {
    for (const auto word : words) {
        ring[offset] = word;
        offset = (offset + 1) % RingWords;
    }
    return offset;
}

bool WaitFor(const volatile std::uint32_t& label, std::uint32_t value) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (label != value) {
        if (std::chrono::steady_clock::now() > deadline) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

void TestComputeQueues() {
    GuestBlock block;
    auto& memory = block.Data();
    const int first = sceGnmMapComputeQueue(0, 0, memory.ringA, RingWords, &memory.readA);
    Require(first == 1, "sceGnmMapComputeQueue for pipe 0, queue 0 did not return 1");
    const int pipeSix = sceGnmMapComputeQueue(6, 0, memory.ringB, RingWords, &memory.readB);
    Require(pipeSix == 0x31, "sceGnmMapComputeQueue for pipe 6, queue 0 did not return 0x31");
    Require(sceGnmUnmapComputeQueue(pipeSix) == 1, "sceGnmUnmapComputeQueue did not return 1");
    const int queueSeven = sceGnmMapComputeQueue(0, 7, memory.ringB, RingWords, &memory.readB);
    Require(queueSeven == 8, "sceGnmMapComputeQueue for pipe 0, queue 7 did not return 8");
    Require(sceGnmUnmapComputeQueue(queueSeven) == 1, "sceGnmUnmapComputeQueue did not return 1");

    std::vector<std::uint32_t> words{Type3(OpNop, 2), 0x68750003u, 0u};
    WriteData(words, &memory.direct, 1);
    auto offset = Put(memory.ringA, 0, words);
    Require(sceGnmDingDong(first, offset) == 0, "sceGnmDingDong failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(memory.direct == 1, "a WRITE_DATA behind a marker NOP in the ring did not run");
    Require(memory.readA == offset, "the read offset was not moved to the ring offset sceGnmDingDong was given");

    words.clear();
    WriteData(words, &memory.indirect, 2);
    std::memcpy(memory.called, words.data(), words.size() * sizeof(std::uint32_t));
    offset = Put(memory.ringA, offset, {Type3(0x3f, 3), Low(memory.called), High(memory.called) & 0xffffu, static_cast<std::uint32_t>(words.size())});
    Require(sceGnmDingDong(first, offset) == 0, "sceGnmDingDong with an INDIRECT_BUFFER failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(memory.indirect == 2, "the command buffer an INDIRECT_BUFFER in the ring calls did not run");

    words.clear();
    WriteData(words, &memory.wrapped, 3);
    offset = Put(memory.ringA, offset, words);
    Require(offset < 5, "the third packet does not wrap past the end of the ring");
    Require(sceGnmDingDong(first, offset) == 0, "sceGnmDingDong across the end of the ring failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(memory.wrapped == 3, "a packet that wraps past the end of the ring did not run");
    Require(memory.readA == offset, "the read offset did not wrap");

    const int second = sceGnmMapComputeQueue(0, 1, memory.ringB, RingWords, &memory.readB);
    Require(second > 0 && second != first, "a second ring did not get its own queue id");
    words.clear();
    WaitEqual(words, &memory.gate, 1);
    WriteData(words, &memory.waiting, 4);
    const auto waitingOffset = Put(memory.ringB, 0, words);
    Require(sceGnmDingDong(second, waitingOffset) == 0, "sceGnmDingDong on the second ring failed");
    words.clear();
    WriteData(words, &memory.independent, 5);
    offset = Put(memory.ringA, offset, words);
    Require(sceGnmDingDong(first, offset) == 0, "sceGnmDingDong on the first ring while the second waits failed");
    const bool ran = WaitFor(memory.independent, 5);
    const bool waited = memory.waiting == 0;
    memory.gate = 1;
    AgcDriverWaitIdle_nid_postfix();
    Require(ran, "work on one ring waited for a WAIT_REG_MEM on another ring");
    Require(waited, "the WAIT_REG_MEM on the second ring did not wait");
    Require(memory.waiting == 4 && memory.readB == waitingOffset, "the second ring's work did not run after its wait");

    words.clear();
    WriteData(words, &memory.wrapped, 6);
    const auto packetEnd = Put(memory.ringA, offset, words);
    Require(sceGnmDingDong(first, (offset + 3) % RingWords) == 0, "an offset inside a packet failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(memory.wrapped == 3, "an offset inside a packet ran the packet");
    Require(sceGnmDingDong(first, packetEnd) == 0, "an offset completing a packet failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(memory.wrapped == 6 && memory.readA == packetEnd, "a packet completed by a later offset did not run");
    words.clear();
    WriteData(words, &memory.wrapped, 9);
    const auto beforeRewind = Put(memory.ringA, packetEnd, words);
    const auto rewindEnd = Put(memory.ringA, beforeRewind, {Type3(0x59, 1), 0u});
    Require(ExpectFailure([&] { sceGnmDingDong(first, rewindEnd); }).find("a REWIND packet in the ring") != std::string::npos,
        "a REWIND packet with its valid bit clear in the ring did not throw");
    AgcDriverWaitIdle_nid_postfix();
    Require(memory.readA == packetEnd && memory.wrapped == 6, "a ring with an unreleased REWIND packet was submitted in part");

    constexpr int Invalid = static_cast<int>(0x80d17000u);
    Require(sceGnmMapComputeQueue(0, 0, memory.ringB, RingWords, &memory.readB) == Invalid + 0xff,
        "mapping a pipe and queue twice did not return 0x80D170FF");
    Require(sceGnmMapComputeQueue(1, 0, memory.ringB, 12, &memory.readB) == Invalid + 2,
        "a ring size that is not a power of two did not return 0x80D17002");
    Require(sceGnmMapComputeQueue(1, 0, memory.ringB, 0x1001, &memory.readB) == Invalid + 2,
        "a ring size of 0x1001 did not return 0x80D17002");
    Require(ExpectFailure([&] { sceGnmMapComputeQueue(1, 0, nullptr, RingWords, &memory.readB); }).find("missing") != std::string::npos,
        "a null ring did not throw");
    Require(ExpectFailure([&] { sceGnmMapComputeQueue(1, 0, memory.ringB, 0, &memory.readB); }).find("zero") != std::string::npos,
        "a ring size of 0 did not throw");
    Require(ExpectFailure([&] { sceGnmMapComputeQueue(1, 0, memory.ringB, RingWords, nullptr); }).find("missing") != std::string::npos,
        "a null read offset did not throw");
    Require(sceGnmMapComputeQueue(7, 0, memory.ringB, RingWords, &memory.readB) == Invalid,
        "pipe 7 did not return 0x80D17000");
    Require(sceGnmMapComputeQueue(1, 8, memory.ringB, RingWords, &memory.readB) == Invalid + 1,
        "queue 8 did not return 0x80D17001");
    Require(sceGnmMapComputeQueue(1, 0, memory.ringB + 1, RingWords, &memory.readB) == Invalid + 3,
        "a ring that is not 256-byte aligned did not return 0x80D17003");
    Require(sceGnmMapComputeQueue(1, 0, reinterpret_cast<std::uint8_t*>(memory.ringB) + 64, RingWords, &memory.readB) == Invalid + 3,
        "a ring 64 bytes past 256-byte alignment did not return 0x80D17003");
    Require(sceGnmMapComputeQueue(1, 0, memory.ringB, RingWords, reinterpret_cast<std::uint8_t*>(&memory.readB) + 1) == Invalid + 4,
        "a read offset 1 byte past 4-byte alignment did not return 0x80D17004");
    Require(sceGnmMapComputeQueue(1, 0, memory.ringB, RingWords, reinterpret_cast<std::uint8_t*>(&memory.readB) + 2) == Invalid + 4,
        "a read offset that is not 4-byte aligned did not return 0x80D17004");
    const int last = sceGnmMapComputeQueue(6, 7, memory.ringB, RingWords, &memory.readB);
    Require(last > 0 && last != first && last != second, "pipe 6, queue 7 did not get its own queue id");
    Require(sceGnmUnmapComputeQueue(last) == 1, "sceGnmUnmapComputeQueue of pipe 6, queue 7 failed");
    Require(ExpectFailure([&] { sceGnmDingDong(0x7fffffffu, 0); }).find("not mapped") != std::string::npos, "an unknown queue id did not throw");
    Require(sceGnmUnmapComputeQueue(second) == 1, "sceGnmUnmapComputeQueue failed");
    Require(ExpectFailure([&] { sceGnmDingDong(second, 0); }).find("not mapped") != std::string::npos, "sceGnmDingDong after sceGnmUnmapComputeQueue did not throw");
    Require(ExpectFailure([&] { sceGnmUnmapComputeQueue(second); }).find("not mapped") != std::string::npos, "unmapping a queue twice did not throw");
    Require(sceGnmUnmapComputeQueue(first) == 1, "sceGnmUnmapComputeQueue of the first ring failed");
    for (std::size_t at = 0; at < RingWords; at += 2) {
        memory.ringA[at] = Type3(OpNop, 1);
        memory.ringA[at + 1] = 0;
    }
    memory.readA = 0;
    const int again = sceGnmMapComputeQueue(0, 0, memory.ringA, RingWords, &memory.readA);
    Require(again > 0, "a pipe and queue could not be mapped again after sceGnmUnmapComputeQueue");
    Require(sceGnmDingDong(again, RingWords) == 0, "an offset at the end of the ring failed");
    Require(memory.readA == RingWords, "an offset at the end of the ring did not leave the read offset at the ring size");
    Require(sceGnmUnmapComputeQueue(again) == 1, "sceGnmUnmapComputeQueue of the remapped ring failed");
}

void TestPriorityQueues() {
    constexpr int Invalid = static_cast<int>(0x80d17000u);
    GuestBlock block;
    auto& memory = block.Data();
    auto* misaligned = reinterpret_cast<std::uint8_t*>(&memory.readB) + 2;
    Require(sceGnmMapComputeQueueWithPriority_nid_disambig1(7, 8, memory.ringB + 1, 12, misaligned, 2) == Invalid, "pipe 7 was not refused with 0x80D17000 before the other checks");
    Require(sceGnmMapComputeQueueWithPriority_nid_disambig1(0, 8, memory.ringB + 1, 12, misaligned, 2) == Invalid + 1, "queue 8 was not refused with 0x80D17001 before the ring checks");
    Require(sceGnmMapComputeQueueWithPriority_nid_disambig1(0, 0, memory.ringB + 1, 12, misaligned, 2) == Invalid + 2, "a ring size that is not a power of two was not refused with 0x80D17002 before the alignment checks");
    Require(sceGnmMapComputeQueueWithPriority_nid_disambig1(0, 0, memory.ringB + 1, RingWords, misaligned, 2) == Invalid + 3, "a ring that is not 256-byte aligned was not refused with 0x80D17003");
    Require(sceGnmMapComputeQueueWithPriority_nid_disambig1(0, 0, memory.ringB, RingWords, misaligned, 0) == Invalid + 4, "a read offset that is not 4-byte aligned was not refused with 0x80D17004");
    Require(sceGnmMapComputeQueueWithPriority_nid_disambig1(0, 0, memory.ringB, RingWords, &memory.readB, 2) == Invalid + 4, "priority 2 was not refused with 0x80D17004");
    for (const std::uint32_t priority : {0u, 1u}) {
        const int queue = sceGnmMapComputeQueueWithPriority_nid_disambig1(6, 7, memory.ringA, RingWords, &memory.readA, priority);
        Require(queue > 0, "sceGnmMapComputeQueueWithPriority did not return a queue id for priority " + std::to_string(priority));
        std::vector<std::uint32_t> words;
        WriteData(words, &memory.direct, 10u + priority);
        const auto offset = Put(memory.ringA, 0, words);
        Require(sceGnmDingDong(queue, offset) == 0, "sceGnmDingDong on a queue mapped with a priority failed");
        AgcDriverWaitIdle_nid_postfix();
        Require(memory.direct == 10u + priority && memory.readA == offset, "a queue mapped with priority " + std::to_string(priority) + " did not run its ring's packets");
        Require(sceGnmMapComputeQueueWithPriority_nid_disambig1(6, 7, memory.ringB, RingWords, &memory.readB, priority) == Invalid + 0xff,
            "mapping a pipe and queue twice with a priority did not return 0x80D170FF as sceGnmMapComputeQueue does");
        Require(sceGnmUnmapComputeQueue(queue) == 1, "sceGnmUnmapComputeQueue of a queue mapped with a priority failed");
        memory.readA = 0;
    }
    Require(ExpectFailure([&] { sceGnmMapComputeQueueWithPriority_nid_disambig1(0, 0, nullptr, RingWords, &memory.readB, 0); }).find("missing") != std::string::npos, "a null ring did not throw as sceGnmMapComputeQueue does");
}

void TestWorkloadDingDong() {
    GuestBlock block;
    auto& memory = block.Data();
    const int queue = sceGnmMapComputeQueue(0, 0, memory.ringA, RingWords, &memory.readA);
    Require(queue > 0, "sceGnmMapComputeQueue did not return a queue id");
    std::vector<std::uint32_t> words;
    WriteData(words, &memory.workload, 3);
    const auto offset = Put(memory.ringA, 0, words);
    Require(sceGnmDingDongForWorkload_nid_disambig1(0, offset, 1) == 0, "sceGnmDingDongForWorkload for queue 0 failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(memory.workload == 0 && memory.readA == 0, "sceGnmDingDongForWorkload for queue 0 rang a queue");
    Require(sceGnmDingDongForWorkload_nid_disambig1(static_cast<std::uint32_t>(queue), offset, 1) == 0, "sceGnmDingDongForWorkload failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(memory.workload == 3 && memory.readA == offset, "sceGnmDingDongForWorkload did not run the ring's new packets and move its read offset");
    Require(ExpectFailure([&] { sceGnmDingDongForWorkload_nid_disambig1(0x7fffffffu, 0, 1); }).find("not mapped") != std::string::npos, "sceGnmDingDongForWorkload for an unknown queue id did not throw as sceGnmDingDong does");
    Require(sceGnmUnmapComputeQueue(queue) == 1, "sceGnmUnmapComputeQueue failed");
}

std::vector<std::uint32_t> Call(const std::uint32_t* target, std::size_t words) {
    return {Type3(0x3f, 3), Low(target), High(target) & 0xffffu, static_cast<std::uint32_t>(words)};
}

template<std::size_t Count>
std::size_t Fill(std::uint32_t (&target)[Count], const std::vector<std::uint32_t>& words) {
    Require(words.size() <= Count, "a test command buffer does not fit");
    std::memcpy(target, words.data(), words.size() * sizeof(std::uint32_t));
    return words.size();
}

void TestCalledBuffers() {
    GuestBlock block;
    auto& memory = block.Data();
    int queue = sceGnmMapComputeQueue(0, 0, memory.ringA, RingWords, &memory.readA);
    Require(queue > 0, "sceGnmMapComputeQueue did not return a queue id");

    const auto innerWords = Fill(memory.inner, {Type3(0x49, 6) | 2u, 0x62fu, 0x43000000u, Low(&memory.releasedWide), High(&memory.releasedWide), 9u, 1u});
    std::vector<std::uint32_t> words{Type3(0x49, 6) | 2u, 0x62fu, 0x23000000u, Low(&memory.released), High(&memory.released), 7u, 0u};
    words.insert(words.end(), {Type3(0x50, 6), 0x60000000u, Low(memory.called), High(memory.called), 0xc08bu * 4u, 0u, 0x2820006cu});
    WriteData(words, &memory.afterPrefetch, 8);
    const auto call = Call(memory.inner, innerWords);
    words.insert(words.end(), call.begin(), call.end());
    const auto outerWords = Fill(memory.outer, words);
    auto offset = Put(memory.ringA, 0, Call(memory.outer, outerWords));
    Require(sceGnmDingDong(queue, offset) == 0, "sceGnmDingDong with a called buffer of PS4 packets failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(memory.released == 7, "a PS4 RELEASE_MEM in a command buffer the ring calls did not store its 32-bit value");
    Require(memory.afterPrefetch == 8, "the packet after a tag prefetch DMA_DATA in a called command buffer did not run");
    Require(memory.releasedWide == 0x100000009ull, "a PS4 RELEASE_MEM two levels below the ring did not store its 64-bit value");
    Require(memory.readA == offset, "the read offset was not moved past the call");

    words.clear();
    WriteData(words, &memory.refused, 1);
    const auto fifthWords = Fill(memory.levels[4], words);
    Fill(memory.levels[3], Call(memory.levels[4], fifthWords));
    Fill(memory.levels[2], Call(memory.levels[3], 4));
    Fill(memory.levels[1], Call(memory.levels[2], 4));
    Fill(memory.levels[0], Call(memory.levels[1], 4));
    const auto deep = Put(memory.ringA, offset, Call(memory.levels[0], 4));
    Require(ExpectFailure([&] { sceGnmDingDong(queue, deep); }).find("more than four levels") != std::string::npos, "a call five levels below the ring did not throw");
    Require(sceGnmUnmapComputeQueue(queue) == 1, "sceGnmUnmapComputeQueue failed");

    queue = sceGnmMapComputeQueue(0, 0, memory.ringA, RingWords, &memory.readA);
    Require(queue > 0, "the ring could not be mapped again");
    Fill(memory.outer, {Type3(0x49, 6) | 2u, 0x62fu, 0x23010000u, Low(&memory.refused), High(&memory.refused), 2u, 0u});
    offset = Put(memory.ringA, 0, Call(memory.outer, 7));
    Require(ExpectFailure([&] { sceGnmDingDong(queue, offset); }).find("destination other than memory") != std::string::npos, "a PS4 RELEASE_MEM to a cache destination did not throw");
    Fill(memory.outer, {Type3(0x49, 7) | 2u, 0x62fu, 0x23000000u, Low(&memory.refused), High(&memory.refused), 3u, 0u, 0u});
    offset = Put(memory.ringA, 0, Call(memory.outer, 8));
    Require(ExpectFailure([&] { sceGnmDingDong(queue, offset); }).find("invalid RELEASE_MEM size") != std::string::npos, "a RELEASE_MEM of eight dwords in a PS4 command buffer did not throw");
    Fill(memory.outer, {Type3(0x59, 1), 0u});
    offset = Put(memory.ringA, 0, Call(memory.outer, 2));
    Require(ExpectFailure([&] { sceGnmDingDong(queue, offset); }).find("a REWIND packet in a command buffer a compute ring calls") != std::string::npos, "a REWIND packet in a called command buffer did not throw");
    const auto* unmapped = reinterpret_cast<const std::uint32_t*>(std::uintptr_t{0x1000u});
    offset = Put(memory.ringA, 0, Call(unmapped, 4));
    Require(ExpectFailure([&] { sceGnmDingDong(queue, offset); }).find("not readable") != std::string::npos, "an unreadable called command buffer did not throw");
    AgcDriverWaitIdle_nid_postfix();
    Require(memory.refused == 0, "a refused submission ran in part");

    const auto nopWords = Fill(memory.inner, {Type3(OpNop, 2), 0u, 0u});
    auto predicatedCall = Call(memory.inner, nopWords);
    predicatedCall[0] |= 1u;
    std::vector<std::uint32_t> ring(predicatedCall);
    WriteData(ring, &memory.predicated, 4);
    offset = Put(memory.ringA, 0, ring);
    Require(sceGnmDingDong(queue, offset) == 0, "a predicated indirect buffer call failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(memory.predicated == 4, "the packet after a predicated indirect buffer call did not run");
    Require(memory.readA == offset, "the read offset was not moved past the predicated call");
    Require(sceGnmUnmapComputeQueue(queue) == 1, "sceGnmUnmapComputeQueue failed");
}

void TestComputeEvents() {
    GuestBlock block;
    auto& memory = block.Data();
    KernelEqueue eq = 0;
    Require(sceKernelCreateEqueue(&eq, "GnmDriver compute events") == 0, "event queue creation failed");
    int tag = 0;
    Require(sceGnmAddEqEvent(eq, 4, &tag) == 0, "the release event of compute pipe 4 was not registered");
    auto owner = EqueuePin_nid_postfix(eq);
    std::array<KernelEvent, 2> events{};
    const int other = sceGnmMapComputeQueue(3, 0, memory.ringA, RingWords, &memory.readA);
    const int own = sceGnmMapComputeQueue(4, 6, memory.ringB, RingWords, &memory.readB);
    Require(other > 0 && own > 0, "the rings of pipes 3 and 4 were not mapped");
    auto offset = Put(memory.ringA, 0, {Type3(0x49, 6) | 2u, 0x62fu, 0x22000000u, Low(&memory.released), High(&memory.released), 11u, 0u});
    Require(sceGnmDingDong(other, offset) == 0, "sceGnmDingDong on pipe 3 failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(memory.released == 11, "the interrupting release on pipe 3 did not store its value");
    Require(owner->GetTriggeredEvents(events.data(), 2) == 0, "an interrupting release on pipe 3 raised the event of pipe 4");
    offset = Put(memory.ringB, 0, {Type3(0x49, 6) | 2u, 0x62fu, 0x23000000u, Low(&memory.released), High(&memory.released), 12u, 0u});
    Require(sceGnmDingDong(own, offset) == 0, "sceGnmDingDong on pipe 4 failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(memory.released == 12, "the release on pipe 4 without an interrupt did not store its value");
    Require(owner->GetTriggeredEvents(events.data(), 2) == 0, "a release without an interrupt raised the event of pipe 4");
    offset = Put(memory.ringB, offset, {Type3(0x49, 6) | 2u, 0x62fu, 0x22000000u, Low(&memory.released), High(&memory.released), 13u, 0u});
    Require(sceGnmDingDong(own, offset) == 0, "sceGnmDingDong on pipe 4 with an interrupting release failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(memory.released == 13, "the interrupting release on pipe 4 did not store its value");
    Require(owner->GetTriggeredEvents(events.data(), 2) == 1 && events[0].ident == 4 && events[0].filter == -14 && events[0].udata == &tag && events[0].data == 4,
        "an interrupting release on queue 6 of pipe 4 did not raise the pipe's event with its id");
    Require(owner->GetTriggeredEvents(events.data(), 2) == 0, "the compute release event was not cleared");
    Require(sceGnmDeleteEqEvent(eq, 4) == 0, "the release event of compute pipe 4 was not deleted");
    offset = Put(memory.ringB, offset, {Type3(0x49, 6) | 2u, 0x62fu, 0x22000000u, Low(&memory.released), High(&memory.released), 14u, 0u});
    Require(sceGnmDingDong(own, offset) == 0, "sceGnmDingDong on pipe 4 after the deletion failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(memory.released == 14 && owner->GetTriggeredEvents(events.data(), 2) == 0, "a deleted compute release event was raised");
    Require(sceGnmUnmapComputeQueue(own) == 1 && sceGnmUnmapComputeQueue(other) == 1, "the rings of pipes 3 and 4 were not unmapped");
    owner.reset();
    Require(sceKernelDeleteEqueue(eq) == 0, "the event queue was not deleted");
}

void TestComputeEventsOfEveryPipe() {
    GuestBlock block;
    auto& memory = block.Data();
    KernelEqueue eq = 0;
    Require(sceKernelCreateEqueue(&eq, "GnmDriver pipe events") == 0, "event queue creation failed");
    std::array<int, 7> tags{};
    for (std::uint32_t pipe = 0; pipe < tags.size(); ++pipe)
        Require(sceGnmAddEqEvent(eq, pipe, &tags[pipe]) == 0, "the release event of compute pipe " + std::to_string(pipe) + " was not registered");
    Require(ExpectFailure([&] { sceGnmAddEqEvent(eq, 7, nullptr); }).find("seven compute pipes") != std::string::npos, "event id 7 did not throw");
    auto owner = EqueuePin_nid_postfix(eq);
    std::array<KernelEvent, 7> events{};
    std::uint32_t value = 20;
    for (std::uint32_t pipe = 0; pipe < tags.size(); ++pipe) {
        for (const std::uint32_t queue : {0u, 7u}) {
            const auto where = "queue " + std::to_string(queue) + " of pipe " + std::to_string(pipe);
            const int ring = sceGnmMapComputeQueue(pipe, queue, memory.ringA, RingWords, &memory.readA);
            Require(ring > 0, where + " was not mapped");
            const auto offset = Put(memory.ringA, 0, {Type3(0x49, 6) | 2u, 0x62fu, 0x22000000u, Low(&memory.released), High(&memory.released), ++value, 0u});
            Require(sceGnmDingDong(ring, offset) == 0, "sceGnmDingDong on " + where + " failed");
            AgcDriverWaitIdle_nid_postfix();
            Require(memory.released == value, "the interrupting release on " + where + " did not store its value");
            Require(owner->GetTriggeredEvents(events.data(), static_cast<int>(events.size())) == 1 && events[0].ident == pipe && events[0].filter == -14
                    && events[0].udata == &tags[pipe] && events[0].data == pipe,
                "an interrupting release on " + where + " did not raise the event of that pipe alone");
            Require(sceGnmUnmapComputeQueue(ring) == 1, where + " was not unmapped");
        }
    }
    for (std::uint32_t pipe = 0; pipe < tags.size(); ++pipe)
        Require(sceGnmDeleteEqEvent(eq, pipe) == 0, "the release event of compute pipe " + std::to_string(pipe) + " was not deleted");
    owner.reset();
    Require(sceKernelDeleteEqueue(eq) == 0, "the event queue was not deleted");
}

void TestComputeEventAddedAgain() {
    GuestBlock block;
    auto& memory = block.Data();
    KernelEqueue eq = 0;
    Require(sceKernelCreateEqueue(&eq, "GnmDriver event added again") == 0, "event queue creation failed");
    int queueTag = 0;
    int pipeTag = 0;
    Require(sceAgcDriverAddEqEvent(eq, 3, &queueTag) == 0, "the event of queue 3 was not registered");
    Require(sceGnmAddEqEvent(eq, 3, &pipeTag) == 0, "the release event of compute pipe 3 was not registered over the event of queue 3");
    auto owner = EqueuePin_nid_postfix(eq);
    std::array<KernelEvent, 2> events{};
    const int ring = sceGnmMapComputeQueue(3, 0, memory.ringA, RingWords, &memory.readA);
    Require(ring > 0, "queue 0 of pipe 3 was not mapped");
    auto offset = Put(memory.ringA, 0, {Type3(0x49, 6) | 2u, 0x62fu, 0x22000000u, Low(&memory.released), High(&memory.released), 41u, 0u});
    Require(sceGnmDingDong(ring, offset) == 0, "sceGnmDingDong on pipe 3 failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(memory.released == 41, "the interrupting release on pipe 3 did not store its value");
    Require(owner->GetTriggeredEvents(events.data(), 2) == 1 && events[0].ident == 3 && events[0].filter == -14 && events[0].udata == &pipeTag && events[0].data == 3,
        "an interrupting release on pipe 3 did not raise event 3 added again for that pipe");
    Require(sceAgcDriverAddEqEvent(eq, 3, &queueTag) == 0, "the event of queue 3 was not registered over the release event of compute pipe 3");
    offset = Put(memory.ringA, offset, {Type3(0x49, 6) | 2u, 0x62fu, 0x22000000u, Low(&memory.released), High(&memory.released), 42u, 0u});
    Require(sceGnmDingDong(ring, offset) == 0, "sceGnmDingDong on pipe 3 after event 3 was added again for queue 3 failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(memory.released == 42 && owner->GetTriggeredEvents(events.data(), 2) == 0, "an interrupting release on pipe 3 raised event 3 added again for queue 3");
    Require(sceAgcDriverDeleteEqEvent(eq, 3) == 0, "event 3 was not deleted");
    Require(sceGnmUnmapComputeQueue(ring) == 1, "queue 0 of pipe 3 was not unmapped");
    owner.reset();
    Require(sceKernelDeleteEqueue(eq) == 0, "the event queue was not deleted");
}

int Submit(const std::vector<std::uint32_t>& words) {
    auto* buffer = const_cast<std::uint32_t*>(words.data());
    const std::uint32_t bytes = static_cast<std::uint32_t>(words.size() * sizeof(std::uint32_t));
    return sceGnmSubmitCommandBuffers(1, &buffer, &bytes, nullptr, nullptr);
}

void TestGraphicsEvent() {
    GuestBlock block;
    auto& memory = block.Data();
    KernelEqueue eq = 0;
    Require(sceKernelCreateEqueue(&eq, "GnmDriver graphics event") == 0, "event queue creation failed");
    int tag = 0;
    Require(sceGnmAddEqEvent(eq, 0x40, &tag) == 0, "the graphics end-of-pipe event was not registered");
    auto owner = EqueuePin_nid_postfix(eq);
    std::array<KernelEvent, 2> events{};
    const auto endOfPipe = [&](std::uint32_t interrupt, std::uint32_t value) {
        Require(Submit({Type3(0x47, 5), 0x528u, Low(&memory.released), 0x20000000u | (interrupt << 24u) | High(&memory.released), value, 0u}) == 0, "Submit EVENT_WRITE_EOP failed");
        AgcDriverWaitIdle_nid_postfix();
        Require(memory.released == value, "EVENT_WRITE_EOP did not store its value");
    };
    endOfPipe(0, 51);
    Require(owner->GetTriggeredEvents(events.data(), 2) == 0, "an EVENT_WRITE_EOP without an interrupt raised the graphics end-of-pipe event");
    for (const std::uint32_t value : {52u, 53u}) {
        endOfPipe(2, value);
        Require(owner->GetTriggeredEvents(events.data(), 2) == 1 && events[0].ident == 0x40 && events[0].filter == -14 && events[0].udata == &tag && events[0].data == 0x40,
            "an interrupting EVENT_WRITE_EOP did not raise the graphics end-of-pipe event with its id as data");
    }
    Require(sceGnmDeleteEqEvent(eq, 0x40) == 0, "the graphics end-of-pipe event was not deleted");
    owner.reset();
    Require(sceKernelDeleteEqueue(eq) == 0, "the event queue was not deleted");
}

void TestOrderedGdsWithGraphics() {
    GuestBlock block;
    auto& memory = block.Data();
    memory.gate = 0;
    const int queue = sceGnmMapComputeQueue(0, 0, memory.ringA, RingWords, &memory.readA);
    Require(queue > 0, "sceGnmMapComputeQueue did not return a queue id");

    std::vector<std::uint32_t> gfxWords;
    WaitEqual(gfxWords, &memory.gate, 1);
    gfxWords.insert(gfxWords.end(), {Type3(0x50, 6), 0x40100000u, 0x12345678u, 0u, 0x40u, 0u, 4u});
    Require(Submit(gfxWords) == 0, "Submit graphics DMA_DATA failed");

    std::vector<std::uint32_t> computeWords{Type3(0x50, 6), 0x20000000u, 0x40u, 0u, Low(&memory.direct), High(&memory.direct), 4u};
    const auto offset1 = Put(memory.ringA, 0, computeWords);
    auto pending = std::async(std::launch::async, [&] { return sceGnmDingDong(queue, offset1); });
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    memory.gate = 1;
    Require(pending.get() == 0, "sceGnmDingDong failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(memory.direct == 0x12345678u, "compute queue did not observe GDS value written by graphics");

    std::vector<std::uint32_t> computeWords2{Type3(0x50, 6), 0x40100000u, 0x87654321u, 0u, 0x40u, 0u, 4u};
    const auto offset2 = Put(memory.ringA, offset1, computeWords2);
    Require(sceGnmDingDong(queue, offset2) == 0, "sceGnmDingDong failed");

    std::vector<std::uint32_t> gfxWords2{Type3(0x50, 6), 0x20000000u, 0x40u, 0u, Low(&memory.indirect), High(&memory.indirect), 4u};
    Require(Submit(gfxWords2) == 0, "Submit graphics DMA_DATA failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(memory.indirect == 0x87654321u, "graphics did not observe GDS value written by compute queue");

    Require(sceGnmUnmapComputeQueue(queue) == 1, "sceGnmUnmapComputeQueue failed");
}

void TestDingDongOffsetsRewindAndDepth() {
    GuestBlock block;
    auto& memory = block.Data();

    std::memset(memory.ringA, 0, sizeof(memory.ringA));
    memory.readA = 0;
    memory.direct = 0;
    int queue = sceGnmMapComputeQueue(0, 0, memory.ringA, RingWords, &memory.readA);
    Require(queue > 0, "sceGnmMapComputeQueue did not return a queue id");
    for (std::size_t at = 0; at < RingWords; at += 2) {
        memory.ringA[at] = Type3(OpNop, 1);
        memory.ringA[at + 1] = 0;
    }
    Require(sceGnmDingDong(queue, RingWords) == 0, "sceGnmDingDong at the end of the ring failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(memory.readA == RingWords, "sceGnmDingDong at the end of the ring did not leave the read offset at the ring size");
    std::vector<std::uint32_t> words;
    WriteData(words, &memory.direct, 7);
    std::memcpy(memory.ringA, words.data(), words.size() * sizeof(std::uint32_t));
    Require(sceGnmDingDong(queue, RingWords + 1) == 0, "sceGnmDingDong past the end of the ring failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(memory.direct == 0, "sceGnmDingDong past the end of the ring wrapped and ran a packet");
    Require(memory.readA == RingWords, "sceGnmDingDong past the end of the ring did not leave the read offset at the ring size");
    Require(sceGnmUnmapComputeQueue(queue) == 1, "sceGnmUnmapComputeQueue failed");

    std::memset(memory.ringA, 0, sizeof(memory.ringA));
    memory.readA = 0;
    memory.direct = 0;
    queue = sceGnmMapComputeQueue(0, 0, memory.ringA, RingWords, &memory.readA);
    Require(queue > 0, "sceGnmMapComputeQueue did not return a queue id");
    words.clear();
    WriteData(words, &memory.direct, 8);
    const auto packetEnd = Put(memory.ringA, 0, words);
    Require(sceGnmDingDong(queue, 1) == 0, "sceGnmDingDong inside a packet failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(memory.direct == 0, "an offset inside a packet ran the packet");
    Require(sceGnmDingDong(queue, packetEnd) == 0, "sceGnmDingDong completing a packet failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(memory.direct == 8 && memory.readA == packetEnd, "a packet completed by a later offset did not run");
    Require(sceGnmUnmapComputeQueue(queue) == 1, "sceGnmUnmapComputeQueue failed");

    std::memset(memory.ringA, 0, sizeof(memory.ringA));
    memory.readA = 0;
    memory.direct = 0;
    memory.indirect = 0;
    queue = sceGnmMapComputeQueue(0, 0, memory.ringA, RingWords, &memory.readA);
    Require(queue > 0, "sceGnmMapComputeQueue did not return a queue id");
    words.clear();
    WriteData(words, &memory.direct, 1);
    words.insert(words.end(), {Type3(0x59, 1), 0x80000000u});
    WriteData(words, &memory.indirect, 2);
    const auto ringOffset = Put(memory.ringA, 0, words);
    Require(sceGnmDingDong(queue, ringOffset) == 0, "sceGnmDingDong with a REWIND whose valid bit is set in the ring failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(memory.direct == 1, "the packet before a REWIND in the ring did not run");
    Require(memory.indirect == 2, "the packet after a REWIND in the ring did not run");
    Require(memory.readA == ringOffset, "the read offset was not moved past a REWIND in the ring");
    Require(sceGnmUnmapComputeQueue(queue) == 1, "sceGnmUnmapComputeQueue failed");

    std::memset(memory.ringA, 0, sizeof(memory.ringA));
    memory.readA = 0;
    memory.direct = 0;
    memory.indirect = 0;
    memory.wrapped = 0;
    queue = sceGnmMapComputeQueue(0, 0, memory.ringA, RingWords, &memory.readA);
    Require(queue > 0, "sceGnmMapComputeQueue did not return a queue id");
    words.clear();
    WriteData(words, &memory.direct, 3);
    words.insert(words.end(), {Type3(0x59, 1), 0x80000000u});
    WriteData(words, &memory.indirect, 4);
    const auto calledWords = Fill(memory.outer, words);
    words = Call(memory.outer, calledWords);
    WriteData(words, &memory.wrapped, 5);
    const auto calledOffset = Put(memory.ringA, 0, words);
    Require(sceGnmDingDong(queue, calledOffset) == 0, "sceGnmDingDong with a REWIND whose valid bit is set in a called buffer failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(memory.direct == 3, "the packet before a REWIND in a called buffer did not run");
    Require(memory.indirect == 4, "the packet after a REWIND in a called buffer did not run");
    Require(memory.wrapped == 5, "the ring packet after a call to a buffer with a REWIND did not run");
    Require(memory.readA == calledOffset, "the read offset was not moved past a call to a buffer with a REWIND");
    Require(sceGnmUnmapComputeQueue(queue) == 1, "sceGnmUnmapComputeQueue failed");

    std::memset(memory.ringA, 0, sizeof(memory.ringA));
    memory.readA = 0;
    memory.direct = 0;
    memory.indirect = 0;
    memory.wrapped = 0;
    memory.independent = 0;
    queue = sceGnmMapComputeQueue(0, 0, memory.ringA, RingWords, &memory.readA);
    Require(queue > 0, "sceGnmMapComputeQueue did not return a queue id");
    words.clear();
    WriteData(words, &memory.independent, 4);
    const auto fourthWords = Fill(memory.levels[3], words);
    words.clear();
    WriteData(words, &memory.wrapped, 3);
    const auto thirdCall = Call(memory.levels[3], fourthWords);
    words.insert(words.end(), thirdCall.begin(), thirdCall.end());
    const auto thirdWords = Fill(memory.levels[2], words);
    words.clear();
    WriteData(words, &memory.indirect, 2);
    const auto secondCall = Call(memory.levels[2], thirdWords);
    words.insert(words.end(), secondCall.begin(), secondCall.end());
    const auto secondWords = Fill(memory.levels[1], words);
    words.clear();
    WriteData(words, &memory.direct, 1);
    const auto firstCall = Call(memory.levels[1], secondWords);
    words.insert(words.end(), firstCall.begin(), firstCall.end());
    const auto firstWords = Fill(memory.levels[0], words);
    const auto chainOffset = Put(memory.ringA, 0, Call(memory.levels[0], firstWords));
    Require(sceGnmDingDong(queue, chainOffset) == 0, "sceGnmDingDong with a command buffer four levels below the ring failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(memory.direct == 1, "a packet at the first level below the ring did not run");
    Require(memory.indirect == 2, "a packet at the second level below the ring did not run");
    Require(memory.wrapped == 3, "a packet at the third level below the ring did not run");
    Require(memory.independent == 4, "a write at the fourth level below the ring did not run");
    Require(memory.readA == chainOffset, "the read offset was not moved past a call four levels below the ring");
    Require(sceGnmUnmapComputeQueue(queue) == 1, "sceGnmUnmapComputeQueue failed");
}
}

int main(int argc, char** argv) {
    try {
        auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        device.reset();
        if (argc == 2 && std::string(argv[1]) == "--ordered") {
            TestOrderedGdsWithGraphics();
            std::puts("GnmDriver compute queue ordered tests passed");
            return 0;
        }
        TestComputeQueues();
        TestCalledBuffers();
        TestDingDongOffsetsRewindAndDepth();
        TestPriorityQueues();
        TestWorkloadDingDong();
        TestComputeEvents();
        TestComputeEventsOfEveryPipe();
        TestComputeEventAddedAgain();
        TestGraphicsEvent();
        std::puts("GnmDriver compute queue tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
