#include "prx/libSceAgcDriver/Execution/include/CompileBudget.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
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
#include <memory>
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
constexpr std::uint32_t SplitTargets = 2048;

constexpr std::size_t ShiftedCalleeOffset = 0x1f800;
constexpr std::uint32_t FirstTargets = 40;
constexpr std::uint32_t DisjointTargets = 60;

enum class Mode { Loop, TwoSites, TwoSitesFar, TwoSitesScc, Wide, StraightOver, StraightAt, MisalignedCallee, LongCallees, TableSequence, TargetsAt, TargetsOver, WrittenBefore };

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

void AppendDispatch(std::vector<std::uint32_t>& packet, std::uint64_t code, const std::vector<std::uint32_t>& userData) {
    SetRegister(packet, 0x20c, static_cast<std::uint32_t>(code >> 8u));
    SetRegister(packet, 0x20d, static_cast<std::uint32_t>(code >> 40u) & 0xffu);
    SetRegister(packet, 0x212, 13u);
    SetRegister(packet, 0x207, Lanes);
    SetRegister(packet, 0x208, 1u);
    SetRegister(packet, 0x209, 1u);
    SetRegister(packet, 0x213, (static_cast<std::uint32_t>(userData.size()) << 1u) | (1u << 7u));
    for (std::uint32_t i = 0; i < userData.size(); ++i) SetRegister(packet, 0x240 + i, userData[i]);
    packet.insert(packet.end(), {0xc0000000u | (3u << 16u) | (DispatchDirect << 8u), Groups, 1u, 1u, 0x41u});
}

void AppendWrite(std::vector<std::uint32_t>& packet, std::uint64_t address, std::uint64_t value) {
    packet.insert(packet.end(), {0xc0000000u | (4u << 16u) | (WriteData << 8u), 5u << 8u, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), static_cast<std::uint32_t>(value), static_cast<std::uint32_t>(value >> 32u)});
}

void SubmitPacket(std::vector<std::uint32_t>& packet) {
    Packet submission{packet.data(), static_cast<std::uint32_t>(packet.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&submission) == 0, "split table call driver: the dispatch submission failed");
}

void Submit(std::vector<std::uint32_t>& packet) {
    SubmitPacket(packet);
    AgcDriverWaitIdle_nid_postfix();
    packet.clear();
}

void SubmitBehindHeldCommitter(std::vector<std::uint32_t>& packet, std::uint64_t* table, std::uint64_t target) {
    using AgcDriver::DriverDetail::DrawPipeline;
    const auto released = std::make_shared<std::atomic<bool>>(false);
    struct Release {
        std::shared_ptr<std::atomic<bool>> flag;
        ~Release() { flag->store(true, std::memory_order_release); }
    } release{released};
    const auto drainsBefore = DrawPipeline::DrainRequestsByOpcode(DispatchDirect);
    const auto tableAddress = Address(table);
    DrawPipeline::Queue0().Enqueue([released, table, target] {
        while (!released->load(std::memory_order_acquire)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        for (std::uint32_t entry = 2; entry < Lanes; entry += 3u) table[entry * 2u] = target;
    }, {{tableAddress, tableAddress + Lanes * 16u}});
    SubmitPacket(packet);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (DrawPipeline::DrainRequestsByOpcode(DispatchDirect) == drainsBefore && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const bool drained = DrawPipeline::DrainRequestsByOpcode(DispatchDirect) != drainsBefore;
    released->store(true, std::memory_order_release);
    AgcDriverWaitIdle_nid_postfix();
    packet.clear();
    Require(drained, "split table call driver: the split dispatch recorded without draining the draw pipeline queued ahead of it");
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
        case Mode::TargetsAt: {
            loopEntries(targets);
            auto* code = NewBlock();
            const std::vector<std::uint32_t> words(SplitTargets - 3u, 0xbe80200eu);
            std::memcpy(code, words.data(), words.size() * sizeof(std::uint32_t));
            for (std::uint32_t index = 0; index < words.size(); ++index) entries.push_back(Address(code) + index * sizeof(std::uint32_t));
            break;
        }
        case Mode::TargetsOver: {
            loopEntries(targets);
            const auto code = Address(NewBlock());
            for (std::uint32_t index = 0; index < SplitTargets - 2u; ++index) entries.push_back(code + 2u + index * sizeof(std::uint32_t));
            break;
        }
    }
    return {entries};
}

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
};

QueuedCall PlaceQueuedCall(const std::array<Callee, 3>& callees) {
    auto* block = NewBlock();
    const auto caller = LoopCaller(true);
    std::memcpy(block + CallerOffset, caller.data(), caller.size() * sizeof(std::uint32_t));
    auto* table = reinterpret_cast<std::uint64_t*>(NewBlock());
    for (std::size_t index = 0; index < callees.size(); ++index) {
        auto* code = block + CalleeOffset + index * 0x100u;
        std::memcpy(code, callees[index].code.data(), callees[index].code.size() * sizeof(std::uint32_t));
        for (std::size_t entry = index; entry < Lanes; entry += callees.size()) table[entry * 2u] = Address(code);
    }
    QueuedCall call{reinterpret_cast<std::array<std::uint32_t, Lanes * Groups>*>(block + InputOffset), reinterpret_cast<std::array<std::uint32_t, Lanes * Groups>*>(block + OutputOffset), reinterpret_cast<volatile std::uint32_t*>(block + LabelOffset), {}};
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
    return call;
}

void SubmitQueued(std::uint32_t queue, const QueuedCall& call, std::uint32_t label) {
    auto words = call.dispatch;
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(call.label));
    words.insert(words.end(), {0xc0000000u | (3u << 16u) | (WriteData << 8u), 0x00100200u, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), label});
    Packet submission{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitAcb(queue, &submission) == 0, "split table call driver: the compute submission failed");
}

void CheckQueued(std::uint32_t queue, const QueuedCall& call, std::uint32_t (*served)(std::uint32_t, std::uint32_t)) {
    AgcDriver::GuestMemory::Read(Address(call.output), std::as_writable_bytes(std::span(*call.output)));
    for (std::uint32_t index = 0; index < Lanes * Groups; ++index) {
        auto wanted = (*call.input)[index];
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

struct BuildHold {
    BuildHold() { AgcDriver::VulkanDevice::SetComputeCreateHookForTest(&HoldBuild); }
    ~BuildHold() {
        AgcDriver::VulkanDevice::SetComputeCreateHookForTest(nullptr);
        releasedBuilds.store(std::numeric_limits<std::uint32_t>::max());
    }
};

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

}

int main(int argc, char** argv) {
    try {
        Mode mode = Mode::Loop;
        bool cpuRounds = false;
        bool queued = false;
        bool holdBackground = false;
        bool twoQueues = false;
        for (int index = 1; index < argc; ++index) {
            const std::string_view argument(argv[index]);
            if (argument == "--cpu-rounds") cpuRounds = true;
            else if (argument == "--queued") queued = true;
            else if (argument == "--held-background") holdBackground = true;
            else if (argument == "--two-queues") twoQueues = true;
            else if (argument == "--two-sites") mode = Mode::TwoSites;
            else if (argument == "--two-sites-far") mode = Mode::TwoSitesFar;
            else if (argument == "--two-sites-scc") mode = Mode::TwoSitesScc;
            else if (argument == "--wide-table") mode = Mode::Wide;
            else if (argument == "--straight-over") mode = Mode::StraightOver;
            else if (argument == "--straight-at") mode = Mode::StraightAt;
            else if (argument == "--misaligned-callee") mode = Mode::MisalignedCallee;
            else if (argument == "--long-callees") mode = Mode::LongCallees;
            else if (argument == "--table-sequence") mode = Mode::TableSequence;
            else if (argument == "--targets-at") mode = Mode::TargetsAt;
            else if (argument == "--targets-over") mode = Mode::TargetsOver;
            else if (argument == "--written-before") mode = Mode::WrittenBefore;
            else throw std::runtime_error("usage: [--cpu-rounds] [--queued] [--two-sites | --two-sites-far | --two-sites-scc | --wide-table | --straight-over | --straight-at | --misaligned-callee | --long-callees | --table-sequence | --targets-at | --targets-over | --written-before]");
        }
        const bool loops = mode != Mode::StraightOver && mode != Mode::StraightAt;
        setenv("APS5_SPLIT_TABLE_CALLS", "1", 1);
        if (cpuRounds) setenv("APS5_SPLIT_CPU_ROUNDS", "1", 1);
        if (queued) {
            Require(mode == Mode::Loop, "split table call driver: --queued runs only the loop table");
            setenv("APS5_PIPELINED_DRAWS", "1", 1);
            for (const char* name : {"APS5_NO_PIPELINE_DISPATCH", "APS5_DRAW_DRAIN", "APS5_DRAIN_ALL", "APS5_LOCKED_DRAW_PREPARE"}) unsetenv(name);
        }
        VkDriverId driver = VK_DRIVER_ID_MAX_ENUM;
        {
            const auto probe = OpenVulkanTestDevice();
            if (!probe) return VulkanTestSkipped;
            driver = probe->DriverId();
        }
        if (queued) {
            Require(AgcDriver::DriverDetail::DrawPipeline::Depth() != 0, "split table call driver: the draw pipeline is off");
            Require(!AgcDriver::Graphics::RuntimeSwitches::Set(AgcDriver::Graphics::RuntimeSwitch::NoPipelineDispatch), "split table call driver: pipelined dispatch is off");
        }
        if (twoQueues) {
            RunTwoQueues();
            AgcDriverShutdown_nid_postfix();
            std::puts("split table call driver test passed");
            return 0;
        }
        auto* block = NewBlock();
        const auto caller = mode == Mode::TwoSites ? TwoSiteCaller() : mode == Mode::TwoSitesFar ? TwoSiteFarCaller() : mode == Mode::TwoSitesScc ? TwoSiteSccCaller() : LoopCaller(loops);
        const auto callerBytes = caller.size() * sizeof(std::uint32_t);
        auto* callerBlock = callerBytes > WriterOffset ? NewBlock((callerBytes + BlockBytes - 1u) / BlockBytes * BlockBytes) : block + CallerOffset;
        std::memcpy(callerBlock, caller.data(), callerBytes);
        std::array<std::uint64_t, 3> targets{};
        const std::array<std::uint32_t, 2> staleCode{0x4a020290u, 0xbe80200eu};
        std::memcpy(block + CalleeOffset + Callees().size() * 0x100u, staleCode.data(), sizeof(staleCode));
        const auto stale = Address(block + CalleeOffset + Callees().size() * 0x100u);
        for (std::size_t index = 0; index < Callees().size(); ++index) {
            const auto offset = CalleeOffset + index * 0x100u;
            std::memcpy(block + offset, Callees()[index].code.data(), Callees()[index].code.size() * sizeof(std::uint32_t));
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
        const auto outputDescriptor = BufferDescriptor(Address(output), Lanes * Groups * 4u);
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
            for (std::size_t entry = 0; entry < entries.size(); ++entry) words[entry * 2u] = queued && entry % 3u == 2u ? stale : entries[entry];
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
            AppendDispatch(packet, Address(callerBlock), userData);
            if (queued) SubmitBehindHeldCommitter(packet, table, targets[2]);
            else Submit(packet);
            Require(!held || !held->Expired(), "the active split dispatch waited for a background compile slot");
            AgcDriver::GuestMemory::Read(Address(output), std::as_writable_bytes(std::span(output, Lanes * Groups)));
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
                const auto wanted = mode == Mode::TwoSites || mode == Mode::TwoSitesFar || mode == Mode::TwoSitesScc ? Served(Served(input[index], 0u), 1u) : Expected(input[index], index, loops);
                if (output[index] != wanted) {
                    char text[192];
                    std::snprintf(text, sizeof(text), "split table call driver: table %zu of %zu: invocation %u holds 0x%08x, expected 0x%08x", stage + 1u, stages.size(), index, output[index], wanted);
                    throw std::runtime_error(text);
                }
            }
        }
        AgcDriverShutdown_nid_postfix();
        std::puts("split table call driver test passed");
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
