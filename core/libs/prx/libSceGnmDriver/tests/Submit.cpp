#include "prx/libSceGnmDriver/libSceGnmDriver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "SceTypes.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <future>
#include <span>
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
constexpr std::uint32_t OpCondExec = 0x22;
constexpr std::uint32_t OpIndirectBuffer = 0x3f;
constexpr std::uint32_t OpEventWriteEop = 0x47;
constexpr std::uint32_t OpRewind = 0x59;
constexpr std::uint32_t Type2Filler = 0x80000000u;
constexpr std::uint32_t Type1Header = 0x40000000u;

constexpr std::uint32_t Type3(std::uint32_t opcode, std::uint32_t bodyWords) {
    return 0xc0000000u | ((bodyWords - 1u) << 16u) | (opcode << 8u);
}

template<typename TWrite>
void CheckLongMarker(TWrite write, std::uint32_t kind, std::size_t colorBytes, const std::string& exportName) {
    struct Case {
        std::size_t payload;
        std::uint32_t size;
        std::uint32_t header;
    };
    const Case cases[] = {{32752, 16382, 0xfffc1000u}, {32756, 16385, 0xffff1000u}};
    for (const auto& [payload, size, header] : cases) {
        const std::string text(payload - colorBytes, 'x');
        std::vector<std::uint32_t> words(size + 1, 0xdeadbeefu);
        const auto what = " long " + exportName + " marker of size " + std::to_string(size);
        Require(write(words.data(), size, text.c_str()) == 0, "a" + what + " was refused");
        Require(words[0] == header, "a" + what + " has the wrong header");
        Require(words[1] == kind, "a" + what + " has the wrong kind");
        Require(words[size - 1] == 0, "a" + what + " did not write its whole buffer");
        Require(words[size] == 0xdeadbeefu, "a" + what + " wrote past its buffer");
        Require(std::memcmp(&words[2], text.c_str(), text.size() + 1) == 0, "a" + what + " has the wrong text");
        Require(GnmDriver::PacketAt(std::span<const std::uint32_t>(words.data(), size), 0, "long marker").size() == size, "a" + what + " is not walked as one packet");
    }
    const std::string text(32760 - colorBytes, 'x');
    std::vector<std::uint32_t> words(16387, 0xdeadbeefu);
    const auto unchanged = words;
    const auto refused = ExpectFailure([&] { write(words.data(), 16386, text.c_str()); });
    Require(refused.find(exportName) != std::string::npos, "the long " + exportName + " refusal did not name the export: " + refused);
    Require(words == unchanged, "the refused long " + exportName + " marker wrote its buffer");
}

void TestPackets() {
    using GnmDriver::MergeEngines;
    using GnmDriver::PacketAt;
    const std::vector<std::uint32_t> draw{Type2Filler, Type3(OpNop, 1), 0x12345678u, Type2Filler};
    Require(PacketAt(draw, 0, "draw command buffer").size() == 1, "a type-2 dword is not one packet");
    const std::vector<std::uint32_t> constant{Type2Filler, Type3(OpNop, 1), 0xabcdef01u};
    const std::vector<std::uint32_t> expected{Type3(OpNop, 1), 0x12345678u, Type3(OpNop, 1), 0xabcdef01u};
    Require(MergeEngines(draw, constant) == expected, "type-2 filler was not dropped from the draw and constant streams");
    const std::vector<std::uint32_t> typeOne{Type3(OpNop, 1), 0u, Type1Header, 0u};
    const auto message = ExpectFailure([&] { MergeEngines(typeOne, {}); });
    Require(message.find("type 1") != std::string::npos && message.find("0x40000000") != std::string::npos && message.find("dword 2 of 4") != std::string::npos, "a type-1 packet did not throw with its header and position: " + message);
    const std::vector<std::uint32_t> truncated{Type3(OpNop, 3), 0u};
    Require(ExpectFailure([&] { MergeEngines(truncated, {}); }).find("truncated") != std::string::npos, "a truncated type-3 packet did not throw");
    const std::vector<std::uint32_t> rewind{Type3(OpNop, 1), 0u, Type3(OpRewind, 1), 0u, Type3(OpNop, 1), 0u};
    Require(ExpectFailure([&] { MergeEngines(rewind, {}); }).find("a REWIND packet in a submitted draw command buffer") != std::string::npos, "a REWIND packet in a submitted draw command buffer did not throw");
    const std::vector<std::uint32_t> released{Type3(OpNop, 1), 0x11111111u, Type3(OpRewind, 1), 0x80000000u, Type3(OpNop, 1), 0x22222222u};
    const std::vector<std::uint32_t> afterRewind{Type3(OpNop, 1), 0x11111111u, Type3(OpNop, 1), 0x22222222u};
    Require(MergeEngines(released, {}) == afterRewind, "a set-bit REWIND did not let the packets after it run");
    const auto push = [](std::uint32_t* cmd, std::uint32_t size, const char* marker) { return sceGnmInsertPushMarker(cmd, size, marker); };
    const auto set = [](std::uint32_t* cmd, std::uint32_t size, const char* marker) { return sceGnmInsertSetMarker(cmd, size, marker); };
    const auto pushColor = [](std::uint32_t* cmd, std::uint32_t size, const char* marker) { return sceGnmInsertPushColorMarker(cmd, size, marker, 0x11223344u); };
    const auto setColor = [](std::uint32_t* cmd, std::uint32_t size, const char* marker) { return sceGnmInsertSetColorMarker(cmd, size, marker, 0x11223344u); };
    CheckLongMarker(push, 0x68750001u, 0, "sceGnmInsertPushMarker");
    CheckLongMarker(set, 0x68750003u, 0, "sceGnmInsertSetMarker");
    CheckLongMarker(pushColor, 0x6875000eu, sizeof(std::uint32_t), "sceGnmInsertPushColorMarker");
    CheckLongMarker(setColor, 0x6875000fu, sizeof(std::uint32_t), "sceGnmInsertSetColorMarker");
}

template <typename TFunction>
TFunction KernelFunction(const char* name) {
#ifdef _WIN32
    const HMODULE kernel = GetModuleHandleW(L"libkernel.prx");
    return kernel ? reinterpret_cast<TFunction>(GetProcAddress(kernel, name)) : nullptr;
#else
    return reinterpret_cast<TFunction>(dlsym(RTLD_DEFAULT, name));
#endif
}

void TestAddEqEvent() {
    const auto createEqueue = KernelFunction<decltype(&sceKernelCreateEqueue)>("sceKernelCreateEqueue");
    const auto deleteEqueue = KernelFunction<decltype(&sceKernelDeleteEqueue)>("sceKernelDeleteEqueue");
    Require(createEqueue != nullptr && deleteEqueue != nullptr, "the kernel equeue exports were not found");
    KernelEqueue eq = 0;
    Require(createEqueue(&eq, "GnmDriver event ids") == 0, "event queue creation failed");
    int tags[8]{};
    for (std::uint64_t id = 0; id < 7u; ++id)
        Require(sceGnmAddEqEvent(eq, id, &tags[id]) == 0, "compute pipe event " + std::to_string(id) + " was not registered");
    Require(sceGnmAddEqEvent(eq, 0x40, &tags[7]) == 0, "the graphics end-of-pipe event was not registered");
    for (const std::uint64_t id : {0x07ull, 0x09ull, 0x58ull, 0x80ull, 0x83ull, 0x85ull, 0x89ull, 0x100ull, 0x107ull, 0x109ull, 0x158ull, 0x180ull, 0x183ull, 0x185ull, 0x189ull, 0x1000ull, 0x10000ull, 0x10007ull, 0x10009ull, 0x10058ull, 0x10080ull, 0x10083ull, 0x10085ull, 0x10089ull, 0x100000000ull}) {
        const auto message = ExpectFailure([&] { sceGnmAddEqEvent(eq, id, nullptr); });
        Require(message.find("sceGnmAddEqEvent") != std::string::npos, "accepted event id " + std::to_string(id) + " did not throw naming the function: " + message);
    }
    for (const std::uint64_t id : {0x08ull, 0x84ull, 0x108ull, 0x184ull, 0x10008ull, 0x10084ull})
        Require(sceGnmAddEqEvent(eq, id, nullptr) == static_cast<int>(0x80020001u), "event id " + std::to_string(id) + " did not return 0x80020001");
    for (const std::uint64_t id : {0x59ull, 0x7full, 0x8aull, 0xffull, 0x159ull, 0x17full, 0x18aull, 0x1ffull, 0x10059ull, 0x1007full, 0x1008aull, 0x100ffull, 0xffffffffffffffffull})
        Require(sceGnmAddEqEvent(eq, id, nullptr) == static_cast<int>(0x80020016u), "event id " + std::to_string(id) + " did not return 0x80020016");
    const auto acceptedInvalid = ExpectFailure([] { sceGnmAddEqEvent(0, 0, nullptr); });
    const auto refusedInvalid = ExpectFailure([] { sceGnmAddEqEvent(0, 0x08, nullptr); });
    Require(acceptedInvalid == refusedInvalid && acceptedInvalid.find("invalid event queue") != std::string::npos,
        "a refused id with an invalid event queue answered differently from an accepted id: " + refusedInvalid);
    for (std::uint64_t id = 0; id < 7u; ++id)
        Require(sceGnmDeleteEqEvent(eq, id) == 0, "compute pipe event " + std::to_string(id) + " was not deleted");
    Require(sceGnmDeleteEqEvent(eq, 0x40) == 0, "the graphics end-of-pipe event was not deleted");
    for (const std::uint64_t id : {0x00ull, 0x06ull, 0x07ull, 0x08ull, 0x40ull, 0x59ull, 0x84ull, 0xffull, 0x1000ull, 0x100000000ull, 0xffffffffffffffffull})
        Require(sceGnmDeleteEqEvent(eq, id) == static_cast<int>(0x80020002u), "deleting unregistered event id " + std::to_string(id) + " did not return 0x80020002");
    Require(sceGnmAddEqEvent(eq, 3, &tags[3]) == 0, "compute pipe event 3 was not registered again");
    Require(sceGnmDeleteEqEvent(eq, 3) == 0, "compute pipe event 3 was not deleted again");
    Require(sceGnmDeleteEqEvent(eq, 3) == static_cast<int>(0x80020002u), "deleting compute pipe event 3 twice did not return 0x80020002");
    Require(deleteEqueue(eq) == 0, "event queue deletion failed");
}

void TestIndirectMultiDraws() {
    const auto lowersTo = [](std::vector<std::uint32_t> packet, std::vector<std::uint32_t> expected, const std::string& name) {
        for (const std::uint32_t predicate : {0u, 1u}) {
            packet[0] = (packet[0] & ~1u) | predicate;
            expected[0] = (expected[0] & ~1u) | predicate;
            Require(GnmDriver::MergeEngines(packet, {}) == expected, name + " is not submitted as the multi-draw packet AGC runs");
        }
    };
    lowersTo({Type3(0x2c, 6), 0x30, 0x4f, 0x50, 6, 0x10, 2}, {Type3(0x2c, 9), 0x30, 0x4f, 0x50, 0, 6, 0, 0, 0x10, 2}, "sceGnmDrawIndirectMulti");
    lowersTo({Type3(0x38, 6), 0x30, 0xcf, 0xd0, 6, 0x14, 0}, {Type3(0x38, 9), 0x30, 0xcf, 0xd0, 0, 6, 0, 0, 0x14, 0}, "sceGnmDrawIndexIndirectMulti");
    lowersTo({Type3(0x9c, 9), 0, 0x4d, 0x4d, 0x40000000u, 5, 0x40, 2, 0x10, 2}, {Type3(0x2c, 9), 0, 0x4d, 0x4d, 0x40000000u, 5, 0x40, 2, 0x10, 2}, "sceGnmDrawIndirectCountMulti");
    lowersTo({Type3(0x9d, 9), 0x14, 0x14c, 0x14d, 0, 3, 0, 0, 0x14, 0}, {Type3(0x38, 9), 0x14, 0x14c, 0x14d, 0, 3, 0, 0, 0x14, 0}, "sceGnmDrawIndexIndirectCountMulti");
}

void TestConditionalRanges() {
    const auto merge = [](std::vector<std::uint32_t> words) { return GnmDriver::MergeEngines(words, {}); };
    const std::vector<std::uint32_t> draws{
        Type3(OpCondExec, 4), 0x1000, 0, 0, 10, Type3(0x2c, 6), 0x30, 0x4f, 0x50, 6, 0x10, 2, Type2Filler, Type3(OpNop, 1), 0x11111111u, Type3(OpNop, 1), 0x22222222u};
    const std::vector<std::uint32_t> expected{
        Type3(OpCondExec, 4), 0x1000, 0, 0, 12, Type3(0x2c, 9), 0x30, 0x4f, 0x50, 0, 6, 0, 0, 0x10, 2, Type3(OpNop, 1), 0x11111111u, Type3(OpNop, 1), 0x22222222u};
    Require(merge(draws) == expected, "a conditional range does not end after the packets it held once a multi-draw in it grew");
    const std::vector<std::uint32_t> label{Type3(OpCondExec, 4), 0x1000, 0, 0, 6, Type3(OpEventWriteEop, 5), 0x504, 0x2000, 0x20000000u, 7, 0, Type3(OpNop, 1), 0x33333333u};
    const auto merged = merge(label);
    Require(merged.size() == 15 && merged[4] == 8 && merged[13] == Type3(OpNop, 1), "a conditional range does not end after the label write it held");
    const std::vector<std::uint32_t> unchanged{Type3(OpCondExec, 4), 0x1000, 0, 0, 2, Type3(OpNop, 1), 0x44444444u, Type3(OpNop, 1), 0x55555555u};
    Require(merge(unchanged) == unchanged, "a conditional range over packets that keep their size changed");
}

constexpr std::size_t BlockBytes = 65536;

struct Labels {
    alignas(256) volatile std::uint32_t gate = 0;
    alignas(256) volatile std::uint32_t first = 0;
    alignas(256) volatile std::uint32_t second = 0;
    alignas(256) volatile std::uint32_t workload = 0;
    alignas(256) std::uint32_t ring[16]{};
    alignas(256) std::uint32_t readOffset = 0;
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

    Labels& Data() { return *reinterpret_cast<Labels*>(block); }
    std::uint32_t* Words(std::size_t offset) { return reinterpret_cast<std::uint32_t*>(block + offset); }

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

int Submit(std::vector<std::uint32_t>& words) {
    std::uint32_t* const buffers[1] = {words.data()};
    const std::uint32_t bytes[1] = {static_cast<std::uint32_t>(words.size() * sizeof(std::uint32_t))};
    return sceGnmSubmitCommandBuffers(1, buffers, bytes, nullptr, nullptr);
}

void TestWaitFreeFrameBoundaryWait() {
    GuestBlock block;
    auto& labels = block.Data();
    std::vector<std::uint32_t> first;
    for (std::uint32_t i = 1; i <= 256; ++i) WriteData(first, &labels.first, i);
    Require(Submit(first) == 0, "the wait-free submission failed");
    Require(sceGnmSubmitDone() == 0, "sceGnmSubmitDone failed");
    std::vector<std::uint32_t> second;
    WriteData(second, &labels.second, 1);
    Require(Submit(second) == 0, "the next wait-free submission failed");
    const bool paced = labels.first == 256;
    AgcDriverWaitIdle_nid_postfix();
    Require(paced, "a wait-free submission was accepted before the preceding frame finished");
    Require(labels.second == 1, "the next wait-free submission did not finish");
}

void TestFrameBoundaryWait() {
    GuestBlock block;
    auto& labels = block.Data();
    std::vector<std::uint32_t> first;
    WaitEqual(first, &labels.gate, 1);
    WriteData(first, &labels.first, 0x1234);
    const auto* original = first.data();
    Require(Submit(first) == 0, "the first frame's submission failed");
    Require(sceGnmSubmitDone() == 0, "sceGnmSubmitDone failed");
    first.clear();
    WriteData(first, &labels.second, 0x5678);
    Require(first.data() == original, "the test did not reuse the command buffer");
    auto pending = std::async(std::launch::async, [&] { return Submit(first); });
    const bool accepted = pending.wait_for(std::chrono::seconds(2)) == std::future_status::ready;
    const bool held = labels.first == 0 && labels.second == 0;
    labels.gate = 1;
    Require(pending.get() == 0, "the second frame's submission failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(accepted, "the title could not submit while the first frame waited for its label");
    Require(held, "frame markers ran before the title released the label");
    Require(labels.first == 0x1234 && labels.second == 0x5678, "the two submissions did not preserve their command data");
    TestWaitFreeFrameBoundaryWait();
}

void TestWorkloadSubmit() {
    constexpr int InvalidArgument = static_cast<int>(0x80d11000u);
    GuestBlock block;
    auto& labels = block.Data();
    std::uint32_t stream = 0;
    std::uint64_t workload = 0;
    Require(sceGnmCreateWorkloadStream_nid_disambig1(0x6b726f77u, &stream) == 0 && sceGnmBeginWorkload_nid_disambig1(stream, &workload) == 0, "a workload could not be begun");
    std::vector<std::uint32_t> words;
    WriteData(words, &labels.workload, 7);
    std::uint32_t* const buffers[1] = {words.data()};
    const std::uint32_t bytes[1] = {static_cast<std::uint32_t>(words.size() * sizeof(std::uint32_t))};
    Require(sceGnmSubmitCommandBuffersForWorkload_nid_disambig1(workload, 1, buffers, bytes, nullptr, nullptr) == 0, "sceGnmSubmitCommandBuffersForWorkload failed");
    Require(sceGnmEndWorkload_nid_disambig1(workload) == 0, "the workload could not be ended");
    AgcDriverWaitIdle_nid_postfix();
    Require(labels.workload == 7, "the command buffer submitted for a workload did not run");
    const std::uint32_t empty[1] = {0u};
    Require(sceGnmSubmitCommandBuffersForWorkload_nid_disambig1(workload, 1, nullptr, bytes, nullptr, nullptr) == sceGnmSubmitCommandBuffers(1, nullptr, bytes, nullptr, nullptr), "a workload submission without draw buffers did not fail as sceGnmSubmitCommandBuffers fails");
    Require(sceGnmSubmitCommandBuffersForWorkload_nid_disambig1(workload, 1, buffers, empty, nullptr, nullptr) == sceGnmSubmitCommandBuffers(1, buffers, empty, nullptr, nullptr), "a workload submission of an empty draw buffer did not fail as sceGnmSubmitCommandBuffers fails");
    Require(sceGnmSubmitAndFlipCommandBuffersForWorkload_nid_disambig1(workload, 1, nullptr, bytes, nullptr, nullptr, 1, 0, 0, 0) == InvalidArgument, "a workload flip submission without draw buffers did not fail with the invalid-argument error");
    Require(sceGnmSubmitAndFlipCommandBuffersForWorkload_nid_disambig1(workload, 1, buffers, empty, nullptr, nullptr, 1, 0, 0, 0) == sceGnmSubmitAndFlipCommandBuffers(1, buffers, empty, nullptr, nullptr, 1, 0, 0, 0), "a workload flip submission of an empty draw buffer did not fail as sceGnmSubmitAndFlipCommandBuffers fails");
    Require(labels.workload == 7, "a refused workload submission ran");
}

void TestParkedComputeQueueWait() {
    GuestBlock block;
    auto& labels = block.Data();
    std::vector<std::uint32_t> initWords;
    WriteData(initWords, &labels.second, 1);
    Require(Submit(initWords) == 0, "Submit init failed");
    AgcDriverWaitIdle_nid_postfix();
    const int queue = sceGnmMapComputeQueue(0, 0, labels.ring, 16, &labels.readOffset);
    Require(queue > 0, "sceGnmMapComputeQueue failed");
    std::vector<std::uint32_t> computeWords;
    WaitEqual(computeWords, &labels.gate, 1);
    WriteData(computeWords, &labels.first, 1);
    for (std::size_t i = 0; i < computeWords.size(); ++i) labels.ring[i] = computeWords[i];
    Require(sceGnmDingDong(queue, static_cast<std::uint32_t>(computeWords.size())) == 0, "sceGnmDingDong failed");
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    std::vector<std::uint32_t> drawWords;
    WriteData(drawWords, &labels.second, 2);
    auto pending = std::async(std::launch::async, [&] { return Submit(drawWords); });
    const bool ready = pending.wait_for(std::chrono::seconds(2)) == std::future_status::ready;
    labels.gate = 1;
    Require(ready, "Submit hung while compute queue was parked on title");
    Require(pending.get() == 0, "Submit failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(labels.first == 1, "compute queue did not finish");
    Require(labels.second == 2, "submitted draw did not finish");
    Require(sceGnmUnmapComputeQueue(queue) == 1, "sceGnmUnmapComputeQueue did not return 1");
}

void EnableSubmitWaitIdle() {
#ifdef _WIN32
    _putenv_s("APS5_GNM_SUBMIT_WAIT_IDLE", "1");
#else
    setenv("APS5_GNM_SUBMIT_WAIT_IDLE", "1", 1);
#endif
}

void TestTopLevelRewind() {
    GuestBlock block;
    auto& labels = block.Data();
    std::vector<std::uint32_t> draw;
    WriteData(draw, &labels.first, 1);
    draw.insert(draw.end(), {Type3(OpRewind, 1), 0x80000000u});
    WriteData(draw, &labels.second, 2);
    Require(Submit(draw) == 0, "the submission with a top-level REWIND failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(labels.first == 1 && labels.second == 2, "the packets after a set-bit top-level REWIND did not run");
}

void TestCalledRewind() {
    GuestBlock block;
    auto& labels = block.Data();
    std::uint32_t* called = block.Words(0x2000);
    std::vector<std::uint32_t> after;
    WriteData(after, &labels.first, 1);
    called[0] = Type3(OpRewind, 1);
    called[1] = 0u;
    std::memcpy(called + 2, after.data(), after.size() * sizeof(std::uint32_t));
    std::vector<std::uint32_t> draw{Type3(OpIndirectBuffer, 3), Low(called) & ~3u, High(called) & 0xffffu, static_cast<std::uint32_t>(2u + after.size())};
    Require(Submit(draw) == 0, "the submission that calls a buffer with a REWIND failed");
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    Require(labels.first == 0, "the packets after a REWIND in a called buffer ran before the REWIND was released");
    std::atomic_ref<std::uint32_t>(called[1]).store(0x80000000u, std::memory_order_release);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (labels.first == 0 && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    Require(labels.first == 1, "the packets after a released REWIND in a called buffer did not run");
    AgcDriverWaitIdle_nid_postfix();
}

}

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "--packets") {
            TestPackets();
            TestAddEqEvent();
            TestIndirectMultiDraws();
            TestConditionalRanges();
            std::puts("GnmDriver packet tests passed");
            return 0;
        }
        auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        device.reset();
        EnableSubmitWaitIdle();
        TestTopLevelRewind();
        TestCalledRewind();
        TestFrameBoundaryWait();
        TestWorkloadSubmit();
        TestParkedComputeQueueWait();
        std::puts("GnmDriver submission wait and workload submission tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
