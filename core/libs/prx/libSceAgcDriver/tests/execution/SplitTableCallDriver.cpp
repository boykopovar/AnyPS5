#include "prx/libSceAgcDriver/Execution/include/CompileBudget.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;

constexpr std::uint32_t Lanes = 64;
constexpr std::uint32_t Groups = 7;
constexpr std::uint32_t UserData = 14;
constexpr std::uint32_t TableOffset = 0x270;
constexpr std::uint32_t TextureOffset = 0x300;
constexpr std::uint32_t SamplerOffset = 0x320;
constexpr std::uint32_t TextureWidth = 64;
constexpr std::uint32_t SampledOne = 0x3f800000u;
constexpr std::uint32_t SampledRounds = 6;
constexpr std::uint32_t MaxCalls = 8;
constexpr std::uint32_t SetShReg = 0x76u;
constexpr std::uint32_t DispatchDirect = 0x15u;
constexpr std::uint32_t WriteData = 0x37u;
constexpr std::size_t BlockBytes = 131072;
constexpr std::size_t CallerOffset = 0x0000;
constexpr std::size_t WriterOffset = 0x1000;
constexpr std::size_t InputOffset = 0x2000;
constexpr std::size_t OutputOffset = 0x3000;
constexpr std::size_t WriterOutputOffset = 0x8000;
constexpr std::size_t UserBlockOffset = 0x5000;
constexpr std::size_t LabelOffset = 0xa000;
constexpr std::size_t ReturnOffset = 0x18000;
constexpr std::size_t ReturnStride = 16;
constexpr std::size_t CalleeOffset = 0x1f000;
constexpr std::uint32_t WideTargets = 1100;
constexpr std::uint32_t LinkedTargets = 64;
constexpr std::size_t LongCodeBytes = 2u << 20u;
constexpr std::uint32_t LongCalleeWords = (1u << 18u) - 64u;
constexpr std::uint32_t LongCallees = 65;
constexpr std::uint32_t SplitTargets = 5000;

constexpr std::size_t ShiftedCalleeOffset = 0x1f800;
constexpr std::uint32_t FirstTargets = 40;
constexpr std::uint32_t DisjointTargets = 60;

enum class Mode { Loop, TwoSites, TwoSitesFar, TwoSitesScc, Wide, StraightOver, StraightAt, MisalignedCallee, LongCallees, TableSequence, ManyTargets, WrittenBefore, StoreBefore, Async };

struct Callee {
    std::vector<std::uint32_t> code;
};

const std::array<Callee, 3>& Callees() {
    static const std::array<Callee, 3> callees{{
        {{0xbf068000u, 0x4a020285u, 0xbe80200eu}},
        {{0x4a0202c0u, 0xbe80200eu}},
        {{0x34020281u, 0xbe80200eu}},
    }};
    return callees;
}

std::vector<std::uint32_t> LoopCaller(bool loops) {
    std::vector<std::uint32_t> code{0x8f15860eu, 0x4a060015u, 0x34040682u, 0xe0301000u, 0x80000102u, 0xbf8c3f70u, 0xbeaa047eu, 0xbe960380u, 0x36080087u, 0x4a080881u};
    const auto loop = static_cast<std::int32_t>(code.size());
    code.insert(code.end(), {0x8f148416u, 0xf4080406u, 0xfa000270u, 0xbf8cc07fu, 0xf4280208u, 0x28000000u, 0xbf8cc07fu, 0xbe8e0308u, 0xbe8f0309u, 0xbe8e210eu, 0x80168116u, 0x7da20816u});
    if (loops) code.push_back(0xbf890000u | (static_cast<std::uint32_t>(loop - static_cast<std::int32_t>(code.size() + 1u)) & 0xffffu));
    code.insert(code.end(), {0xbefe042au, 0xe0701000u, 0x80010102u});
    if (!loops) code.push_back(0xbf8a0000u);
    code.push_back(0xbf810000u);
    return code;
}

std::vector<std::uint32_t> StoreBeforeCaller(bool wave32) {
    const auto wide = wave32 ? 0u : 0x100u;
    std::vector<std::uint32_t> code{
        0x8f15860eu, 0xbe97030eu, 0x4a060015u, 0x34040682u, 0xe0301000u, 0x80000102u, 0xbf8c3f70u, 0xbeaa037eu + wide, 0xbe960380u,
        0x36080087u, 0x36080817u, 0x4a080881u, 0x2c0a0085u, 0x4a080905u, 0x34160082u, 0xbefc03c1u,
        0xe0301000u | Lanes * Groups * 4u, 0x80011502u, 0xbf8c3f70u, 0x7e620515u,
        0xd7610014u, 0x00010004u, 0xd7610014u, 0x00010205u, 0xd7610014u, 0x00010406u, 0xd7610014u, 0x00010607u,
        0x7e140281u, 0xe0c81000u | Lanes * Groups * 4u, 0x80010a02u, 0xd8340000u, 0x0000010bu,
    };
    const auto loop = static_cast<std::int32_t>(code.size());
    code.insert(code.end(), {0xd7610014u, 0x00010a16u, 0x8f148416u, 0xf4080406u, 0xfa000270u, 0xbf8cc07fu, 0xf4280208u, 0x28000000u, 0xbf8cc07fu, 0xbe8e0308u, 0xbe8f0309u, 0xbe8e210eu, 0xd8000000u, 0x0000010bu, 0x80168116u, 0x7da20816u});
    code.push_back(0xbf890000u | (static_cast<std::uint32_t>(loop - static_cast<std::int32_t>(code.size() + 1u)) & 0xffffu));
    code.insert(code.end(), {0xbefe032au + wide, 0xd8d80000u, 0x0e00000bu, 0xbf8c0000u, 0x3a02030eu,
        0xd760002cu, 0x00010114u, 0xd760002du, 0x00010314u, 0xd760002eu, 0x00010514u, 0xd760002fu, 0x00010714u, 0xd7600030u, 0x00010b14u,
        0x4a020230u, 0x4a020231u, 0x4a020315u, 0xe0701000u, 0x800b0102u, 0xbf810000u});
    return code;
}

std::vector<std::uint32_t> SampledCaller() {
    auto caller = LoopCaller(true);
    caller.insert(std::find(caller.begin(), caller.end(), 0xbeaa047eu), {0xf40c0806u, 0xfa000000u | TextureOffset, 0xf4080b06u, 0xfa000000u | SamplerOffset, 0xbf8cc07fu, 0x7e280280u, 0x7e2a0280u, 0xf09c0f08u, 0x01681814u, 0xbf8c3f70u, 0x3a020318u});
    return caller;
}

std::vector<std::uint32_t> TwoSiteCaller() {
    return {0x8f15860eu, 0x4a060015u, 0x34040682u, 0xe0301000u, 0x80000102u, 0xbf8c3f70u, 0xbeaa047eu, 0xbe960380u, 0x8f148416u, 0xf4080406u, 0xfa000270u, 0xbf8cc07fu, 0xf4280208u, 0x28000000u, 0xbf8cc07fu, 0xbe8e0308u, 0xbe8f0309u, 0xbe8e210eu, 0x80168116u, 0x8f148416u, 0xf4080406u, 0xfa000270u, 0xbf8cc07fu, 0xf4280208u, 0x28000000u, 0xbf8cc07fu, 0xbe8e0308u, 0xbe8f0309u, 0xbe8e210eu, 0xbefe042au, 0xe0701000u, 0x80010102u, 0xbf810000u};
}

std::vector<std::uint32_t> TwoSiteFarCaller() {
    auto caller = TwoSiteCaller();
    caller.insert(std::find(caller.begin(), caller.end(), 0xbefe042au), 33000u, 0xbf800000u);
    return caller;
}

std::vector<std::uint32_t> TwoSiteSccCaller() {
    auto caller = TwoSiteCaller();
    caller.insert(std::find(caller.begin(), caller.end(), 0xbe8e210eu) + 1, 0xbf850000u);
    return caller;
}

std::uint32_t Served(std::uint32_t value, std::uint32_t callee) {
    switch (callee % 3u) {
        case 0: return value + 5u;
        case 1: return value + 64u;
        default: return value << 1u;
    }
}

std::uint32_t Expected(std::uint32_t input, std::uint32_t index, bool loops) {
    auto value = input;
    const auto calls = loops ? (index % Lanes & (MaxCalls - 1u)) + 1u : 1u;
    for (std::uint32_t call = 0; call < calls; ++call) value = Served(value, call);
    return value;
}

std::uint32_t ExpectedStoreBefore(std::uint32_t input, std::uint32_t index, std::uint32_t waveSize) {
    const auto callsOf = [](std::uint32_t at) { return (at % Lanes & 7u & at / Lanes) + (at % Lanes >> 5u) + 1u; };
    const auto calls = callsOf(index);
    const auto first = index - index % waveSize;
    std::uint32_t rounds = 0;
    for (std::uint32_t lane = 0; lane < waveSize; ++lane) rounds = std::max(rounds, callsOf(first + lane));
    auto value = input;
    auto shared = input;
    for (std::uint32_t call = 0; call < calls; ++call) {
        value = Served(value, call);
        shared += value;
    }
    return (value ^ shared) + rounds - 1u + 0x100u + first + 0x100u + index;
}

std::uint64_t Address(const void* data) { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data)); }

std::uint8_t* NewBlock(std::size_t bytes = BlockBytes) {
#ifdef _WIN32
    auto* block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
    auto* block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, bytes));
#endif
    Require(block != nullptr, "split table call driver: cannot allocate a guest block");
    std::memset(block, 0, bytes);
    GuestAllocations::Mutation().Add(block, bytes, true, true, true);
    return block;
}

std::uint64_t LongCode() {
    auto* block = NewBlock(LongCodeBytes);
    std::vector<std::uint32_t> code(LongCalleeWords, 0xbf800000u);
    code.push_back(0xbe80200eu);
    std::memcpy(block, code.data(), code.size() * sizeof(std::uint32_t));
    return Address(block);
}

std::array<std::uint32_t, 4> BufferDescriptor(std::uint64_t address, std::uint32_t bytes) {
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

void SetRegister(std::vector<std::uint32_t>& words, std::uint32_t offset, std::uint32_t value) {
    words.push_back(0xc0010000u | (SetShReg << 8u));
    words.push_back(offset);
    words.push_back(value);
}

const std::vector<std::uint32_t>& Writer() {
    static const std::vector<std::uint32_t> code{0x8f15860eu, 0x4a060015u, 0x34040682u, 0xe0301000u, 0x80000102u, 0xbf8c3f70u, 0x4a020285u, 0xe0701000u, 0x80010102u, 0xbf810000u};
    return code;
}

void AppendDispatch(std::vector<std::uint32_t>& packet, std::uint64_t code, const std::vector<std::uint32_t>& userData, std::uint32_t ldsGranules = 0u, bool wave32 = false) {
    SetRegister(packet, 0x20c, static_cast<std::uint32_t>(code >> 8u));
    SetRegister(packet, 0x20d, static_cast<std::uint32_t>(code >> 40u) & 0xffu);
    SetRegister(packet, 0x212, 13u);
    SetRegister(packet, 0x207, Lanes);
    SetRegister(packet, 0x208, 1u);
    SetRegister(packet, 0x209, 1u);
    SetRegister(packet, 0x213, (static_cast<std::uint32_t>(userData.size()) << 1u) | (1u << 7u) | (ldsGranules << 15u));
    for (std::uint32_t i = 0; i < userData.size(); ++i) SetRegister(packet, 0x240 + i, userData[i]);
    packet.insert(packet.end(), {0xc0000000u | (3u << 16u) | (DispatchDirect << 8u), Groups, 1u, 1u, wave32 ? 0x8041u : 0x41u});
}

void AppendWrite(std::vector<std::uint32_t>& packet, std::uint64_t address, std::uint64_t value) {
    packet.insert(packet.end(), {0xc0000000u | (4u << 16u) | (WriteData << 8u), 5u << 8u, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), static_cast<std::uint32_t>(value), static_cast<std::uint32_t>(value >> 32u)});
}

void Submit(std::vector<std::uint32_t>& packet) {
    Packet submission{packet.data(), static_cast<std::uint32_t>(packet.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&submission) == 0, "split table call driver: the dispatch submission failed");
    AgcDriverWaitIdle_nid_postfix();
    packet.clear();
}

std::vector<std::vector<std::uint64_t>> TableStages(Mode mode, const std::array<std::uint64_t, 3>& targets, const std::array<std::uint64_t, 3>& shifted, std::uint8_t* block) {
    std::vector<std::uint64_t> entries;
    const auto returns = [&](std::uint32_t count, std::uint32_t first = 0) {
        for (std::uint32_t index = first; index < first + count; ++index) {
            auto* callee = block + ReturnOffset + index * ReturnStride;
            const std::uint32_t word = 0xbe80200eu;
            std::memcpy(callee, &word, sizeof(word));
            entries.push_back(Address(callee));
        }
    };
    const auto loopEntries = [&](const std::array<std::uint64_t, 3>& served) {
        for (std::uint32_t entry = 0; entry < MaxCalls; ++entry) entries.push_back(served[entry % 3u]);
    };
    switch (mode) {
        case Mode::Loop:
        case Mode::TwoSites:
        case Mode::TwoSitesFar:
        case Mode::TwoSitesScc:
            for (std::uint32_t entry = 0; entry < Lanes; ++entry) entries.push_back(targets[entry % 3u]);
            break;
        case Mode::Wide:
            loopEntries(targets);
            returns(WideTargets - 3u);
            break;
        case Mode::StoreBefore:
            loopEntries(targets);
            returns(LinkedTargets);
            break;
        case Mode::StraightOver:
            entries.push_back(targets[0]);
            returns(LinkedTargets);
            break;
        case Mode::StraightAt:
            entries.push_back(targets[0]);
            returns(LinkedTargets - 1u);
            break;
        case Mode::MisalignedCallee:
        case Mode::WrittenBefore:
            for (std::uint32_t entry = 0; entry < Lanes; ++entry) entries.push_back(targets[entry % 3u]);
            entries.push_back(targets[0] + 2u);
            break;
        case Mode::LongCallees: {
            loopEntries(targets);
            const auto code = LongCode();
            for (std::uint32_t index = 0; index < LongCallees; ++index) entries.push_back(code + index * sizeof(std::uint32_t));
            break;
        }
        case Mode::TableSequence: {
            std::vector<std::vector<std::uint64_t>> stages;
            loopEntries(targets);
            returns(FirstTargets - 3u);
            stages.push_back(std::exchange(entries, {}));
            loopEntries(targets);
            returns(WideTargets - 3u);
            stages.push_back(std::exchange(entries, {}));
            loopEntries(shifted);
            returns(DisjointTargets - 3u, WideTargets);
            stages.push_back(std::exchange(entries, {}));
            return stages;
        }
        case Mode::Async: {
            std::vector<std::vector<std::uint64_t>> stages;
            for (std::uint32_t entry = 0; entry < Lanes; ++entry) entries.push_back(targets[entry % 3u]);
            stages.push_back(std::exchange(entries, {}));
            for (std::uint32_t entry = 0; entry < Lanes; ++entry) entries.push_back(shifted[entry % 3u]);
            stages.push_back(std::exchange(entries, {}));
            for (std::uint32_t entry = 0; entry < Lanes; ++entry) entries.push_back(entry % 3u == 0u ? targets[0] : shifted[entry % 3u]);
            stages.push_back(std::exchange(entries, {}));
            return stages;
        }
        case Mode::ManyTargets: {
            loopEntries(targets);
            auto* code = NewBlock();
            const std::vector<std::uint32_t> words(SplitTargets - 3u, 0xbe80200eu);
            std::memcpy(code, words.data(), words.size() * sizeof(std::uint32_t));
            for (std::uint32_t index = 0; index < words.size(); ++index) entries.push_back(Address(code) + index * sizeof(std::uint32_t));
            break;
        }
    }
    return {entries};
}

struct Reader {
    std::string name;
    std::uint64_t code;
    std::vector<std::uint32_t> userData;
    const std::uint32_t* output;
};

void WriteGuest(std::uint64_t address, std::span<const std::byte> bytes) {
    AgcDriver::GuestMemory::Write(address, bytes);
}

class HeldBackgroundSlot {
public:
    explicit HeldBackgroundSlot(VkDriverId driver) {
        std::jthread holder([this, driver](std::stop_token stop) {
            const AgcDriver::CompileBudget::Hold hold(AgcDriver::BackgroundCompileBudget(driver), 1);
            active.store(true);
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(12);
            while (!stop.stop_requested() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            expired.store(!stop.stop_requested());
        });
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (!active.load() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        Require(active.load(), "the test did not take the background compile slot");
        worker = std::move(holder);
    }

    bool Expired() const { return expired.load(); }

private:
    std::atomic<bool> active{false};
    std::atomic<bool> expired{false};
    std::jthread worker;
};

struct QueuedCall {
    std::array<std::uint32_t, Lanes * Groups>* input;
    std::array<std::uint32_t, Lanes * Groups>* output;
    volatile std::uint32_t* label;
    std::vector<std::uint32_t> dispatch;
    std::uint8_t* block;
    std::vector<std::uint32_t> userData;
};

QueuedCall PlaceQueuedCall(const std::array<Callee, 3>& callees, const std::vector<std::uint32_t>& caller = LoopCaller(true)) {
    auto* block = NewBlock();
    std::memcpy(block + CallerOffset, caller.data(), caller.size() * sizeof(std::uint32_t));
    auto* table = reinterpret_cast<std::uint64_t*>(NewBlock());
    for (std::size_t index = 0; index < callees.size(); ++index) {
        auto* code = block + CalleeOffset + index * 0x100u;
        std::memcpy(code, callees[index].code.data(), callees[index].code.size() * sizeof(std::uint32_t));
        for (std::size_t entry = index; entry < Lanes; entry += callees.size()) table[entry * 2u] = Address(code);
    }
    QueuedCall call{reinterpret_cast<std::array<std::uint32_t, Lanes * Groups>*>(block + InputOffset), reinterpret_cast<std::array<std::uint32_t, Lanes * Groups>*>(block + OutputOffset), reinterpret_cast<volatile std::uint32_t*>(block + LabelOffset), {}, block, {}};
    for (std::uint32_t index = 0; index < Lanes * Groups; ++index) (*call.input)[index] = 0x9e3779b9u * (index + 1u);
    call.output->fill(0xdeadbeefu);
    const auto tableDescriptor = BufferDescriptor(Address(table), Lanes * 16u);
    std::memcpy(block + UserBlockOffset + TableOffset, tableDescriptor.data(), sizeof(tableDescriptor));
    std::vector<std::uint32_t> userData(UserData, 0u);
    const auto inputDescriptor = BufferDescriptor(Address(call.input), sizeof(*call.input));
    const auto outputDescriptor = BufferDescriptor(Address(call.output), sizeof(*call.output));
    std::copy(inputDescriptor.begin(), inputDescriptor.end(), userData.begin());
    std::copy(outputDescriptor.begin(), outputDescriptor.end(), userData.begin() + 4);
    const auto userBlock = Address(block + UserBlockOffset);
    userData[12] = static_cast<std::uint32_t>(userBlock);
    userData[13] = static_cast<std::uint32_t>(userBlock >> 32u);
    AppendDispatch(call.dispatch, Address(block + CallerOffset), userData);
    call.userData = std::move(userData);
    return call;
}

void SubmitQueued(std::uint32_t queue, const QueuedCall& call, std::uint32_t label) {
    auto words = call.dispatch;
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(call.label));
    words.insert(words.end(), {0xc0000000u | (3u << 16u) | (WriteData << 8u), 0x00100200u, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), label});
    Packet submission{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitAcb(queue, &submission) == 0, "split table call driver: the compute submission failed");
}

void CheckQueued(std::uint32_t queue, const QueuedCall& call, std::uint32_t (*served)(std::uint32_t, std::uint32_t), std::uint32_t flipped = 0u) {
    AgcDriver::GuestMemory::Read(Address(call.output), std::as_writable_bytes(std::span(*call.output)));
    for (std::uint32_t index = 0; index < Lanes * Groups; ++index) {
        auto wanted = (*call.input)[index] ^ flipped;
        for (std::uint32_t round = 0; round <= (index % Lanes & (MaxCalls - 1u)); ++round) wanted = served(wanted, round);
        if ((*call.output)[index] == wanted) continue;
        char text[160];
        std::snprintf(text, sizeof(text), "split table call driver: queue 0x%x: invocation %u holds 0x%08x, expected 0x%08x", queue, index, (*call.output)[index], wanted);
        throw std::runtime_error(text);
    }
}

std::atomic<std::uint32_t> heldBuilds{0};
std::atomic<std::uint32_t> releasedBuilds{0};

void HoldBuild(bool background) {
    if (background) return;
    const auto build = heldBuilds.fetch_add(1) + 1u;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    while (releasedBuilds.load() < build && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

std::atomic<bool> backgroundHeld{false};

void HoldBackgroundBuild(bool background) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    while (background && backgroundHeld.load() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

struct BackgroundBuildHold {
    BackgroundBuildHold() {
        backgroundHeld.store(true);
        AgcDriver::VulkanDevice::SetComputeCreateHookForTest(&HoldBackgroundBuild);
    }
    ~BackgroundBuildHold() {
        backgroundHeld.store(false);
        AgcDriver::VulkanDevice::SetComputeCreateHookForTest(nullptr);
    }
};

struct BuildHold {
    BuildHold() { AgcDriver::VulkanDevice::SetComputeCreateHookForTest(&HoldBuild); }
    ~BuildHold() {
        AgcDriver::VulkanDevice::SetComputeCreateHookForTest(nullptr);
        releasedBuilds.store(std::numeric_limits<std::uint32_t>::max());
    }
};

std::array<std::uint32_t, 4> MovedDescriptor{};
std::uint64_t MovedDescriptorAddress = 0;

void MoveDescriptorOnce() {
    AgcDriver::DriverDetail::Driver::SetCaptureCheckHook(nullptr);
    WriteGuest(MovedDescriptorAddress, std::as_bytes(std::span(MovedDescriptor)));
}

void RunTwoQueues() {
    constexpr std::uint32_t heldQueue = 0x20;
    constexpr std::uint32_t otherQueue = 0x21;
    const auto other = PlaceQueuedCall(Callees());
    const auto held = PlaceQueuedCall({{{{0xbf068000u, 0x4a020287u, 0xbe80200eu}}, {{0x4a0202bfu, 0xbe80200eu}}, {{0x34020282u, 0xbe80200eu}}}});
    std::uint32_t runs = 1;
    SubmitQueued(otherQueue, other, runs);
    AgcDriverWaitIdle_nid_postfix();
    CheckQueued(otherQueue, other, &Served);
    const std::vector<std::uint32_t> cleared(Lanes * Groups, 0xdeadbeefu);
    WriteGuest(Address(other.output), std::as_bytes(std::span(cleared)));
    {
        const BuildHold hold;
        SubmitQueued(heldQueue, held, 1);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
        bool interleaves = true;
        while (*held.label != 1u && std::chrono::steady_clock::now() < deadline) {
            const auto build = heldBuilds.load();
            if (build != releasedBuilds.load()) {
                if (interleaves) {
                    SubmitQueued(otherQueue, other, ++runs);
                    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(4);
                    while (*other.label != runs && std::chrono::steady_clock::now() < limit) std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    interleaves = *other.label == runs;
                    Require(heldBuilds.load() == build, "split table call driver: the other queue built a pipeline while the held queue built one");
                }
                releasedBuilds.store(build);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    AgcDriverWaitIdle_nid_postfix();
    CheckQueued(heldQueue, held, [](std::uint32_t value, std::uint32_t callee) {
        return callee % 3u == 0u ? value + 7u : callee % 3u == 1u ? value + 63u : value << 2u;
    });
    CheckQueued(otherQueue, other, &Served);
    Require(heldBuilds.load() >= Callees().size(), "split table call driver: the held queue built fewer pipelines than its table has callees");
}

void RunSampledQueues() {
    constexpr std::uint32_t firstQueue = 0x20;
    constexpr std::uint32_t secondQueue = 0x21;
    auto* texels = NewBlock();
    std::memset(texels, 0xff, TextureWidth * sizeof(std::uint32_t));
    const auto address = Address(texels);
    const std::array<std::uint32_t, 8> texture{static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (30u << 20u) | (((TextureWidth - 1u) & 3u) << 30u), (TextureWidth - 1u) >> 2u, 0x3acu | (9u << 28u), 0u, 0u, 0u, 0u};
    constexpr std::array<std::uint32_t, 4> sampler{0x00000092u, 0x00fff000u, 0u, 0u};
    for (std::uint32_t round = 0; round < SampledRounds; ++round) {
        const auto first = PlaceQueuedCall(Callees(), SampledCaller());
        std::memcpy(first.block + UserBlockOffset + TextureOffset, texture.data(), sizeof(texture));
        std::memcpy(first.block + UserBlockOffset + SamplerOffset, sampler.data(), sizeof(sampler));
        auto second = first;
        auto* block = NewBlock();
        second.output = reinterpret_cast<std::array<std::uint32_t, Lanes * Groups>*>(block + OutputOffset);
        second.output->fill(0xdeadbeefu);
        second.label = reinterpret_cast<volatile std::uint32_t*>(block + LabelOffset);
        const auto descriptor = BufferDescriptor(Address(second.output), sizeof(*second.output));
        std::copy(descriptor.begin(), descriptor.end(), second.userData.begin() + 4);
        second.dispatch.clear();
        AppendDispatch(second.dispatch, Address(first.block + CallerOffset), second.userData);
        SubmitQueued(firstQueue, first, 1);
        SubmitQueued(secondQueue, second, 1);
        AgcDriverWaitIdle_nid_postfix();
        CheckQueued(firstQueue, first, &Served, SampledOne);
        CheckQueued(secondQueue, second, &Served, SampledOne);
    }
}

}

int main(int argc, char** argv) {
    try {
        bool sampledQueues = false;
        Mode mode = Mode::Loop;
        bool cpuRounds = false;
        bool shortParts = false;
        bool holdBackground = false;
        bool twoQueues = false;
        bool typedLoads = false;
        bool wave32 = false;
        for (int index = 1; index < argc; ++index) {
            const std::string_view argument(argv[index]);
            if (argument == "--cpu-rounds") cpuRounds = true;
            else if (argument == "--short-parts") shortParts = true;
            else if (argument == "--held-background") holdBackground = true;
            else if (argument == "--two-queues") twoQueues = true;
            else if (argument == "--typed-loads") typedLoads = true;
            else if (argument == "--two-sites") mode = Mode::TwoSites;
            else if (argument == "--two-sites-far") mode = Mode::TwoSitesFar;
            else if (argument == "--two-sites-scc") mode = Mode::TwoSitesScc;
            else if (argument == "--wide-table") mode = Mode::Wide;
            else if (argument == "--sampled-queues") sampledQueues = true;
            else if (argument == "--straight-over") mode = Mode::StraightOver;
            else if (argument == "--straight-at") mode = Mode::StraightAt;
            else if (argument == "--misaligned-callee") mode = Mode::MisalignedCallee;
            else if (argument == "--long-callees") mode = Mode::LongCallees;
            else if (argument == "--table-sequence") mode = Mode::TableSequence;
            else if (argument == "--many-targets") mode = Mode::ManyTargets;
            else if (argument == "--written-before") mode = Mode::WrittenBefore;
            else if (argument == "--store-before") mode = Mode::StoreBefore;
            else if (argument == "--wave32") wave32 = true;
            else if (argument == "--async") mode = Mode::Async;
            else throw std::runtime_error("usage: [--cpu-rounds] [--short-parts] [--typed-loads] [--two-sites | --two-sites-far | --two-sites-scc | --wide-table | --straight-over | --straight-at | --misaligned-callee | --long-callees | --table-sequence | --many-targets | --written-before | --store-before [--wave32] | --async]");
        }
        const bool loops = mode != Mode::StraightOver && mode != Mode::StraightAt;
        setenv("APS5_SPLIT_TABLE_CALLS", "1", 1);
        if (cpuRounds) setenv("APS5_SPLIT_CPU_ROUNDS", "1", 1);
        setenv("APS5_SPLIT_IDLE_SUBMIT_US", shortParts ? "60000000" : "0", 1);
        const bool asynchronous = mode == Mode::Async;
        if (asynchronous) {
            setenv("APS5_ASYNC_DRAW_COMPILE", "1", 1);
            setenv("APS5_ASYNC_COMPUTE_WORDS", "1", 1);
            setenv("APS5_ASYNC_COMPUTE_WAIT_MS", "0", 1);
        }
        VkDriverId driver = VK_DRIVER_ID_MAX_ENUM;
        {
            const auto probe = OpenVulkanTestDevice();
            if (!probe) return VulkanTestSkipped;
            driver = probe->DriverId();
            if (const auto lanes = probe->ComputeTarget(wave32 ? 32u : 64u).subgroupSize; mode == Mode::StoreBefore && lanes < 32u) {
                std::printf("skipped, a continued call that skips stores or keeps LDS needs subgroup size 32 or more, device reports %u\n", lanes);
                return VulkanTestSkipped;
            }
        }
        if (twoQueues || sampledQueues) {
            if (sampledQueues) RunSampledQueues();
            else RunTwoQueues();
            AgcDriverShutdown_nid_postfix();
            std::puts("split table call driver test passed");
            return 0;
        }
        auto* block = NewBlock();
        const auto caller = mode == Mode::TwoSites ? TwoSiteCaller() : mode == Mode::TwoSitesFar ? TwoSiteFarCaller() : mode == Mode::TwoSitesScc ? TwoSiteSccCaller() : mode == Mode::StoreBefore ? StoreBeforeCaller(wave32) : LoopCaller(loops);
        const auto callerBytes = caller.size() * sizeof(std::uint32_t);
        auto* callerBlock = callerBytes > WriterOffset ? NewBlock((callerBytes + BlockBytes - 1u) / BlockBytes * BlockBytes) : block + CallerOffset;
        std::memcpy(callerBlock, caller.data(), callerBytes);
        std::array<std::uint64_t, 3> targets{};
        for (std::size_t index = 0; index < Callees().size(); ++index) {
            const auto offset = CalleeOffset + index * 0x100u;
            auto code = Callees()[index].code;
            if (typedLoads && index < 2u) code.insert(code.begin(), {0xbe8303ffu, index == 0u ? 0x91016facu : 0xa1016facu, 0xe0301000u, 0x80000102u, 0xbf8c3f70u, 0xbe8303ffu, 0x31016facu});
            std::memcpy(block + offset, code.data(), code.size() * sizeof(std::uint32_t));
            targets[index] = Address(block + offset);
        }
        std::array<std::uint64_t, 3> shifted{};
        for (std::size_t index = 0; index < Callees().size(); ++index) {
            std::vector<std::uint32_t> code;
            if (index == 0u) code.push_back(0xbe9e0380u);
            code.insert(code.end(), Callees()[index].code.begin(), Callees()[index].code.end());
            const auto offset = ShiftedCalleeOffset + index * 0x100u;
            std::memcpy(block + offset, code.data(), code.size() * sizeof(std::uint32_t));
            shifted[index] = Address(block + offset);
        }
        auto* input = reinterpret_cast<std::uint32_t*>(block + InputOffset);
        auto* output = reinterpret_cast<std::uint32_t*>(block + OutputOffset);
        for (std::uint32_t index = 0; index < Lanes * Groups; ++index) {
            input[index] = 0x9e3779b9u * (index + 1u);
            output[index] = 0xdeadbeefu;
        }
        auto* table = reinterpret_cast<std::uint64_t*>(NewBlock());
        const auto stages = TableStages(mode, targets, shifted, block);
        std::vector<std::uint32_t> userData(UserData, 0u);
        const auto inputDescriptor = BufferDescriptor(Address(input), Lanes * Groups * 4u);
        const auto outputDescriptor = BufferDescriptor(Address(output), Lanes * Groups * (mode == Mode::StoreBefore ? 8u : 4u));
        for (std::uint32_t index = 0; mode == Mode::StoreBefore && index < Lanes * Groups; ++index) output[Lanes * Groups + index] = 0x100u + index;
        std::copy(inputDescriptor.begin(), inputDescriptor.end(), userData.begin());
        std::copy(outputDescriptor.begin(), outputDescriptor.end(), userData.begin() + 4);
        const auto userBlock = Address(block + UserBlockOffset);
        userData[12] = static_cast<std::uint32_t>(userBlock);
        userData[13] = static_cast<std::uint32_t>(userBlock >> 32u);
        std::optional<HeldBackgroundSlot> held;
        if (holdBackground) held.emplace(driver);
        for (std::size_t stage = 0; stage < stages.size(); ++stage) {
            const auto& entries = stages[stage];
            Require(entries.size() * 16u <= BlockBytes, "split table call driver: the call table does not fit its block");
            std::vector<std::uint64_t> words(entries.size() * 2u, 0u);
            for (std::size_t entry = 0; entry < entries.size(); ++entry) words[entry * 2u] = entries[entry];
            const auto tableDescriptor = BufferDescriptor(Address(table), static_cast<std::uint32_t>(entries.size() * 16u));
            const std::vector<std::uint32_t> cleared(Lanes * Groups, 0xdeadbeefu);
            if (stage == 0u) {
                std::memcpy(table, words.data(), words.size() * sizeof(std::uint64_t));
                std::memcpy(block + UserBlockOffset + TableOffset, tableDescriptor.data(), sizeof(tableDescriptor));
            } else {
                WriteGuest(Address(table), std::as_bytes(std::span(words)));
                WriteGuest(userBlock + TableOffset, std::as_bytes(std::span(tableDescriptor)));
                WriteGuest(Address(output), std::as_bytes(std::span(cleared)));
            }
            std::vector<std::uint32_t> packet;
            auto* writerOutput = reinterpret_cast<std::uint32_t*>(block + WriterOutputOffset);
            if (mode == Mode::WrittenBefore) {
                std::memcpy(block + WriterOffset, Writer().data(), Writer().size() * sizeof(std::uint32_t));
                for (std::uint32_t index = 0; index < Lanes * Groups; ++index) writerOutput[index] = 0xdeadbeefu;
                auto writerData = userData;
                const auto writerDescriptor = BufferDescriptor(Address(writerOutput), Lanes * Groups * 4u);
                std::copy(writerDescriptor.begin(), writerDescriptor.end(), writerData.begin() + 4);
                AppendDispatch(packet, Address(block + WriterOffset), writerData);
                Submit(packet);
                for (std::uint32_t index = 0; index < Lanes * Groups; ++index) writerOutput[index] = 0xdeadbeefu;
                AppendDispatch(packet, Address(block + WriterOffset), writerData);
                AppendWrite(packet, Address(table + (entries.size() - 1u) * 2u), targets[0]);
            }
            const auto untouched = [&] {
                for (std::uint32_t index = 0; index < Lanes * Groups; ++index) {
                    if (output[index] != 0xdeadbeefu) return false;
                }
                return true;
            };
            std::uint32_t skipped = 0;
            std::optional<BackgroundBuildHold> heldParts;
            if (asynchronous && stage == 0u) heldParts.emplace();
            const auto batches = AgcDriver::Graphics::Recorder::SubmittedBatches();
            for (std::uint32_t attempt = 0;; ++attempt) {
                const auto prepared = AgcDriver::DriverDetail::SplitTableCallPartsPrepared();
                AppendDispatch(packet, Address(callerBlock), userData, mode == Mode::StoreBefore ? 1u : 0u, wave32);
                Submit(packet);
                Require(!held || !held->Expired(), "the active split dispatch waited for a background compile slot");
                AgcDriver::GuestMemory::Read(Address(output), std::as_writable_bytes(std::span(output, Lanes * Groups)));
                if (!asynchronous || !untouched()) break;
                ++skipped;
                if (heldParts) {
                    const auto count = AgcDriver::DriverDetail::SplitTableCallPartsPrepared() - prepared;
                    Require(attempt == 0u ? count > 1u : count == 1u, "split table call driver: attempt " + std::to_string(attempt) + " prepared " + std::to_string(count) + " parts while the part pipelines were held");
                    if (attempt == 2u) heldParts.reset();
                }
                Require(attempt < 600u, "split table call driver: the dispatch was still skipped after 600 attempts");
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
            if (cpuRounds && mode == Mode::Loop) {
                const auto submitted = AgcDriver::Graphics::Recorder::SubmittedBatches() - batches;
                if (shortParts) Require(submitted <= MaxCalls + 1u, "split table call driver: " + std::to_string(submitted) + " batches were submitted over " + std::to_string(MaxCalls) + " rounds, so parts recorded within the idle submit time had submits of their own");
                else Require(submitted >= 2u * MaxCalls, "split table call driver: " + std::to_string(submitted) + " batches were submitted over " + std::to_string(MaxCalls) + " rounds, so the GPU idled while the parts were recorded");
            }
            if (asynchronous) {
                if (stage == 0u) Require(skipped != 0u, "split table call driver: the first dispatch ran before its part pipelines were built");
                else if (stage == 1u) Require(skipped != 0u, "split table call driver: a dispatch ran its entry part and then built the pipeline of a new callee part that its first round serves in the dispatch");
                else Require(skipped == 0u, "split table call driver: a new table whose entry, resume and callee part pipelines were all built had its dispatch skipped");
                std::printf("split table call driver: table %zu: %u dispatches skipped while the part pipelines built\n", stage + 1u, skipped);
            }
            if (mode == Mode::WrittenBefore) {
                AgcDriver::GuestMemory::Read(Address(writerOutput), std::as_writable_bytes(std::span(writerOutput, Lanes * Groups)));
                for (std::uint32_t index = 0; index < Lanes * Groups; ++index) {
                    if (writerOutput[index] != input[index] + 5u) {
                        char text[160];
                        std::snprintf(text, sizeof(text), "split table call driver: the writer's invocation %u holds 0x%08x, expected 0x%08x", index, writerOutput[index], input[index] + 5u);
                        throw std::runtime_error(text);
                    }
                }
            }
            for (std::uint32_t index = 0; index < Lanes * Groups; ++index) {
                const auto wanted = mode == Mode::TwoSites || mode == Mode::TwoSitesFar || mode == Mode::TwoSitesScc ? Served(Served(input[index], 0u), 1u) : mode == Mode::StoreBefore ? ExpectedStoreBefore(input[index], index, wave32 ? 32u : 64u) : Expected(input[index], index, loops);
                if (output[index] != wanted) {
                    char text[192];
                    std::snprintf(text, sizeof(text), "split table call driver: table %zu of %zu: invocation %u holds 0x%08x, expected 0x%08x", stage + 1u, stages.size(), index, output[index], wanted);
                    throw std::runtime_error(text);
                }
            }
        }
        if (mode == Mode::StoreBefore) {
            const auto slices = AgcDriver::DriverDetail::SplitTableCallSlicesRun();
            Require((slices > 1u) == (std::getenv("APS5_SPLIT_STATE_BYTES") != nullptr), "split table call driver: the dispatch ran in " + std::to_string(slices) + " slices");
            const auto* counters = output + Lanes * Groups;
            AgcDriver::GuestMemory::Read(Address(counters), std::as_writable_bytes(std::span(output + Lanes * Groups, Lanes * Groups)));
            for (std::uint32_t index = 0; index < Lanes * Groups; ++index) Require(counters[index] == 0x101u + index, "split table call driver: the store before the loop of invocation " + std::to_string(index) + " left " + std::to_string(counters[index]) + ", expected " + std::to_string(0x101u + index));
        }
        if (asynchronous) {
            auto* writerOutput = reinterpret_cast<std::uint32_t*>(block + WriterOutputOffset);
            const std::vector<std::uint32_t> cleared(Lanes * Groups, 0xdeadbeefu);
            std::memcpy(block + WriterOffset, Writer().data(), Writer().size() * sizeof(std::uint32_t));
            WriteGuest(Address(writerOutput), std::as_bytes(std::span(cleared)));
            WriteGuest(Address(output), std::as_bytes(std::span(cleared)));
            const auto writerDescriptor = BufferDescriptor(Address(writerOutput), Lanes * Groups * 4u);
            auto writerData = userData;
            std::copy(writerDescriptor.begin(), writerDescriptor.end(), writerData.begin() + 4);
            auto readerData = userData;
            std::copy(writerDescriptor.begin(), writerDescriptor.end(), readerData.begin());
            const auto result = [&](const std::uint32_t* words) {
                std::vector<std::uint32_t> values(Lanes * Groups);
                AgcDriver::GuestMemory::Read(Address(words), std::as_writable_bytes(std::span(values)));
                return values;
            };
            const auto warm = [&](const Reader& reader) {
                for (std::uint32_t attempt = 0; result(reader.output) == cleared; ++attempt) {
                    Require(attempt < 600u, "split table call driver: " + reader.name + " was still skipped after 600 attempts");
                    if (attempt != 0u) std::this_thread::sleep_for(std::chrono::milliseconds(50));
                    std::vector<std::uint32_t> packet;
                    AppendDispatch(packet, reader.code, reader.userData);
                    Submit(packet);
                }
                WriteGuest(Address(reader.output), std::as_bytes(std::span(cleared)));
            };
            const auto follow = [&](std::uint64_t writerCode, const std::vector<Reader>& readers) {
                std::uint32_t skipped = 0;
                for (bool written = false; !written; ++skipped) {
                    Require(skipped < 600u, "split table call driver: the writer was still skipped after 600 attempts");
                    if (skipped != 0u) std::this_thread::sleep_for(std::chrono::milliseconds(50));
                    std::vector<std::uint32_t> packet;
                    AppendDispatch(packet, writerCode, writerData);
                    for (const auto& reader : readers) AppendDispatch(packet, reader.code, reader.userData);
                    Submit(packet);
                    written = result(writerOutput) != cleared;
                    for (const auto& reader : readers) {
                        const bool read = result(reader.output) != cleared;
                        Require(written || !read, "split table call driver: " + reader.name + " read the output of a dispatch skipped while its pipeline builds");
                        Require(!written || read, "split table call driver: " + reader.name + " stayed skipped after the dispatch it reads ran");
                    }
                }
                Require(skipped > 1u, "split table call driver: the writer ran before its pipeline was built");
            };
            auto* chainedBlock = NewBlock();
            std::memcpy(chainedBlock, caller.data(), callerBytes);
            auto* chainedOutput = reinterpret_cast<std::uint32_t*>(NewBlock());
            WriteGuest(Address(chainedOutput), std::as_bytes(std::span(cleared)));
            const auto chainedDescriptor = BufferDescriptor(Address(chainedOutput), Lanes * Groups * 4u);
            Reader chained{"a split dispatch that reads a held split dispatch", Address(chainedBlock), userData, chainedOutput};
            std::copy(chainedDescriptor.begin(), chainedDescriptor.end(), chained.userData.begin() + 4);
            warm(chained);
            std::copy(outputDescriptor.begin(), outputDescriptor.end(), chained.userData.begin());
            follow(Address(block + WriterOffset), {{"a split dispatch", Address(callerBlock), readerData, output}, chained});
            const auto values = result(output);
            const auto chainedValues = result(chainedOutput);
            for (std::uint32_t index = 0; index < Lanes * Groups; ++index) {
                Require(values[index] == Expected(input[index] + 5u, index, loops), "split table call driver: a split dispatch released by its writer holds a wrong value");
                Require(chainedValues[index] == Expected(values[index], index, loops), "split table call driver: a split dispatch released by a held split dispatch holds a wrong value");
            }

            std::vector<std::uint32_t> loadingCallee;
            for (std::uint32_t word = 0; word < 4u; ++word) loadingCallee.insert(loadingCallee.end(), {0xbe9803ffu + (word << 16u), writerDescriptor[word]});
            loadingCallee.insert(loadingCallee.end(), {0xe0301000u, 0x80060102u, 0xbf8c3f70u});
            loadingCallee.insert(loadingCallee.end(), Callees()[0].code.begin(), Callees()[0].code.end());
            const auto loadingTarget = Address(block + ShiftedCalleeOffset + 0x300u);
            WriteGuest(loadingTarget, std::as_bytes(std::span(loadingCallee)));
            std::vector<std::uint64_t> words(Lanes * 2u, 0u);
            for (std::uint32_t entry = 0; entry < Lanes; ++entry) words[entry * 2u] = entry % 3u == 0u ? loadingTarget : targets[entry % 3u];
            WriteGuest(Address(table), std::as_bytes(std::span(words)));
            auto secondWriter = Writer();
            std::replace(secondWriter.begin(), secondWriter.end(), 0x4a020285u, 0x4a020286u);
            WriteGuest(Address(block + WriterOffset + 0x100u), std::as_bytes(std::span(secondWriter)));
            WriteGuest(Address(output), std::as_bytes(std::span(cleared)));
            const Reader calleeReader{"a split dispatch whose callee alone reads it", Address(callerBlock), userData, output};
            warm(calleeReader);
            WriteGuest(Address(writerOutput), std::as_bytes(std::span(cleared)));
            follow(Address(block + WriterOffset + 0x100u), {calleeReader});
            const auto calleeValues = result(output);
            for (std::uint32_t index = 0; index < Lanes * Groups; ++index) {
                auto wanted = input[index];
                for (std::uint32_t call = 0; call <= (index % Lanes & (MaxCalls - 1u)); ++call) wanted = Served(call % 3u == 0u ? input[index] + 6u : wanted, call);
                Require(calleeValues[index] == wanted, "split table call driver: a callee released by the writer it reads holds a wrong value");
            }

            auto slowCallees = Callees();
            slowCallees[0].code[1] = 0x4a020287u;
            const auto first = PlaceQueuedCall(slowCallees);
            auto second = PlaceQueuedCall(Callees());
            const auto firstCode = Address(first.block + CallerOffset);
            const auto secondCode = Address(second.block + CallerOffset);
            warm({"a split dispatch that shares a buffer with its writer", secondCode, second.userData, second.output->data()});
            const auto sharedDescriptor = BufferDescriptor(Address(first.output), sizeof(*first.output));
            std::copy(sharedDescriptor.begin(), sharedDescriptor.end(), second.userData.begin());
            std::copy(sharedDescriptor.begin(), sharedDescriptor.end(), second.userData.begin() + 4);
            std::uint32_t sharedSkips = 0;
            for (;; ++sharedSkips) {
                Require(sharedSkips < 600u, "split table call driver: a split dispatch was still held after 600 attempts by one that waits for it");
                if (sharedSkips != 0u) std::this_thread::sleep_for(std::chrono::milliseconds(50));
                std::vector<std::uint32_t> packet;
                AppendDispatch(packet, firstCode, first.userData);
                AppendDispatch(packet, secondCode, second.userData);
                Submit(packet);
                if (result(first.output->data()) != cleared) break;
            }
            Require(sharedSkips != 0u, "split table call driver: a split dispatch ran before the pipeline of its new callee part was built");
            const auto sharedValues = result(first.output->data());
            for (std::uint32_t index = 0; index < Lanes * Groups; ++index) {
                auto wanted = (*first.input)[index];
                for (std::uint32_t call = 0; call <= (index % Lanes & (MaxCalls - 1u)); ++call) wanted = call % 3u == 0u ? wanted + 7u : Served(wanted, call);
                Require(sharedValues[index] == Expected(wanted, index, loops), "split table call driver: two split dispatches that share a buffer did not run in order");
            }

            auto* movedBlock = NewBlock();
            auto movedWriter = Writer();
            std::replace(movedWriter.begin(), movedWriter.end(), 0x4a020285u, 0x4a020288u);
            movedWriter.insert(movedWriter.begin(), {0xf4080106u, 0xfa000000u, 0xbf8cc07fu});
            std::memcpy(movedBlock + WriterOffset, movedWriter.data(), movedWriter.size() * sizeof(std::uint32_t));
            auto* missedOutput = reinterpret_cast<std::uint32_t*>(movedBlock + OutputOffset);
            auto* movedOutput = reinterpret_cast<std::uint32_t*>(movedBlock + WriterOutputOffset);
            WriteGuest(Address(missedOutput), std::as_bytes(std::span(cleared)));
            WriteGuest(Address(movedOutput), std::as_bytes(std::span(cleared)));
            const auto missedDescriptor = BufferDescriptor(Address(missedOutput), Lanes * Groups * 4u);
            MovedDescriptor = BufferDescriptor(Address(movedOutput), Lanes * Groups * 4u);
            MovedDescriptorAddress = Address(movedBlock + UserBlockOffset);
            const auto place = [&](const std::array<std::uint32_t, 4>& descriptor) { WriteGuest(MovedDescriptorAddress, std::as_bytes(std::span(descriptor))); };
            auto movedData = userData;
            movedData[12] = static_cast<std::uint32_t>(MovedDescriptorAddress);
            movedData[13] = static_cast<std::uint32_t>(MovedDescriptorAddress >> 32u);
            auto missedReader = PlaceQueuedCall(Callees());
            const auto missedReaderCode = Address(missedReader.block + CallerOffset);
            warm({"a split dispatch that reads a moved dispatch", missedReaderCode, missedReader.userData, missedReader.output->data()});
            std::copy(missedDescriptor.begin(), missedDescriptor.end(), missedReader.userData.begin());
            const auto submitMoved = [&](bool read) {
                std::vector<std::uint32_t> packet;
                AppendDispatch(packet, Address(movedBlock + WriterOffset), movedData);
                if (read) AppendDispatch(packet, missedReaderCode, missedReader.userData);
                Submit(packet);
            };
            place(missedDescriptor);
            submitMoved(false);
            Require(result(missedOutput) == cleared, "split table call driver: a new dispatch ran before its pipeline was built");
            place(MovedDescriptor);
            for (std::uint32_t attempt = 0; result(movedOutput) == cleared; ++attempt) {
                Require(attempt < 600u, "split table call driver: a dispatch with a moved output was still skipped after 600 attempts");
                if (attempt != 0u) std::this_thread::sleep_for(std::chrono::milliseconds(50));
                submitMoved(false);
            }
            WriteGuest(Address(movedOutput), std::as_bytes(std::span(cleared)));
            place(missedDescriptor);
            AgcDriver::DriverDetail::Driver::SetCaptureCheckHook(&MoveDescriptorOnce);
            submitMoved(true);
            AgcDriver::DriverDetail::Driver::SetCaptureCheckHook(nullptr);
            Require(result(missedOutput) == cleared && result(movedOutput) != cleared, "split table call driver: a dispatch did not follow its output when it moved before the dispatch was recorded");
            Require(result(missedReader.output->data()) == cleared, "split table call driver: a split dispatch read an output its writer no longer stored when it was recorded again");
            place(missedDescriptor);
            submitMoved(true);
            const auto missedValues = result(missedReader.output->data());
            for (std::uint32_t index = 0; index < Lanes * Groups; ++index) Require(missedValues[index] == Expected(input[index] + 8u, index, loops), "split table call driver: a split dispatch released by a dispatch that wrote its missing output holds a wrong value");
        }
        AgcDriverShutdown_nid_postfix();
        std::puts(typedLoads ? "split table call driver typed-load test passed" : "split table call driver test passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try {
            AgcDriverShutdown_nid_postfix();
        } catch (const std::exception& failure) {
            std::cerr << failure.what() << '\n';
        }
        return 1;
    }
}
