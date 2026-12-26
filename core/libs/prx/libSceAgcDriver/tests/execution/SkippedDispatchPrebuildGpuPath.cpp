#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Dispatch/SkippedPrebuildBudget.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <initializer_list>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

constexpr std::size_t ProgramWords = 64;
constexpr std::size_t ProgramCount = 65;

alignas(256) std::array<std::uint32_t, 9> WriterCode{0xf4080200u, 0xfa000000u, 0xbf8cc07fu, 0x7e000202u, 0x7e020203u, 0x7e040204u, 0xe07c0000u, 0x80020000u, 0xbf810000u};
alignas(256) std::array<std::array<std::uint32_t, ProgramWords>, ProgramCount> Programs{};
alignas(256) std::array<std::uint32_t, 4> Arguments{};
alignas(256) std::array<std::uint32_t, 4> ArgumentsDescriptor{};
alignas(256) std::array<std::uint32_t, 4> Counter{};
alignas(256) std::array<std::uint32_t, 4> CounterDescriptor{};
alignas(256) volatile std::uint32_t Done = 0;

constexpr std::uint32_t GroupCounts = 0x8041u;
constexpr std::uint32_t ThreadDimensions = GroupCounts | 0x20u;
constexpr std::uint32_t Compute = 0x20u;
constexpr std::array<std::uint32_t, 3> Empty{0u, 3u, 4u};
constexpr std::array<std::uint32_t, 3> Counted{2u, 3u, 4u};

std::uint32_t Low(const volatile void* pointer) {
    return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(pointer));
}

std::uint32_t High(const volatile void* pointer) {
    return static_cast<std::uint32_t>(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer)) >> 32u);
}

std::array<std::uint32_t, 4> Descriptor(const void* pointer, std::uint32_t bytes) {
    return {Low(pointer), High(pointer) & 0xffffu, bytes, 0x31016facu};
}

std::uint32_t Increment(std::size_t slot) {
    return 100u + static_cast<std::uint32_t>(slot);
}

void BindProgram(std::vector<std::uint32_t>& words, const void* code, std::initializer_list<std::uint32_t> userData) {
    const auto set = [&](std::uint32_t offset, std::uint32_t value) { words.insert(words.end(), {0xc0017600u, offset, value}); };
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(code));
    set(0x20c, static_cast<std::uint32_t>(address >> 8u));
    set(0x20d, static_cast<std::uint32_t>(address >> 40u) & 0xffu);
    for (const std::uint32_t offset : {0x207u, 0x208u, 0x209u}) set(offset, 1);
    set(0x212, 0);
    set(0x213, static_cast<std::uint32_t>(userData.size()) << 1u);
    std::uint32_t offset = 0x240;
    for (const auto value : userData) set(offset++, value);
}

void WriteArguments(std::vector<std::uint32_t>& words, const std::array<std::uint32_t, 3>& values) {
    BindProgram(words, WriterCode.data(), {Low(ArgumentsDescriptor.data()), High(ArgumentsDescriptor.data()), values[0], values[1], values[2]});
    words.insert(words.end(), {0xc0031500u, 1, 1, 1, GroupCounts});
}

void Submit(std::vector<std::uint32_t>& words, const std::string& what) {
    static std::uint32_t serial = 0;
    const auto value = ++serial;
    words.insert(words.end(), {0xc0033700u, 0x00100200u, Low(&Done), High(&Done), value});
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitAcb(Compute, &packet) == 0, what + ": submit failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(Done == value, what + ": the submission did not finish");
}

void Setup() {
    ArgumentsDescriptor = Descriptor(Arguments.data(), sizeof(Arguments));
    CounterDescriptor = Descriptor(Counter.data(), sizeof(Counter));
    for (std::size_t slot = 0; slot < ProgramCount; ++slot) {
        const std::array<std::uint32_t, 8> words{0xf4080200u, 0xfa000000u, 0xbf8cc07fu, 0x7e0002ffu, Increment(slot), 0xe0c80000u, 0x80020000u, 0xbf810000u};
        std::copy(words.begin(), words.end(), Programs[slot].begin());
    }
    std::vector<std::uint32_t> words;
    WriteArguments(words, Counted);
    Submit(words, "the warm-up writer");
}

void RunIndirect(std::size_t slot, const std::array<std::uint32_t, 3>& counts, const std::string& what, std::uint32_t initiator = GroupCounts) {
    Arguments = {7u, 7u, 7u, 0u};
    Counter = {};
    std::vector<std::uint32_t> words;
    WriteArguments(words, counts);
    BindProgram(words, Programs[slot].data(), {Low(CounterDescriptor.data()), High(CounterDescriptor.data())});
    words.insert(words.end(), {0xc0021102u, 1u, Low(Arguments.data()), High(Arguments.data())});
    words.insert(words.end(), {0xc0011600u, 0u, initiator});
    Submit(words, what);
    Require(Arguments[0] == counts[0] && Arguments[1] == counts[1] && Arguments[2] == counts[2], what + ": the writer before the indirect dispatch did not write its arguments");
    const auto expected = counts[0] * counts[1] * counts[2] * Increment(slot);
    Require(Counter[0] == expected, what + ": the indirect dispatch counted " + std::to_string(Counter[0]) + ", expected " + std::to_string(expected));
}

AgcDriver::SkippedDispatchPrebuilds Prebuilds() {
    AgcDriver::SkippedDispatchPrebuilds counts;
    AgcDriverSkippedDispatchPrebuilds_nid_postfix(&counts);
    return counts;
}

std::string Describe(const AgcDriver::SkippedDispatchPrebuilds& counts) {
    return std::to_string(counts.items) + " admitted / " + std::to_string(counts.bytes) + " bytes, over budget " + std::to_string(counts.overBudget);
}

void AwaitPrebuilds() {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (AgcDriver::DriverDetail::RegistrationPreparationsPending() != std::optional<std::size_t>{0}) {
        Require(std::chrono::steady_clock::now() < deadline, "the prebuild pool did not settle: " + Describe(Prebuilds()));
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void CheckSkip(std::size_t slot, std::uint32_t initiator, const std::string& form, bool off) {
    const auto admitted = Prebuilds().items;
    const auto before = AgcDriver::VulkanDevice::ComputePipelineCounts();
    RunIndirect(slot, Empty, "an empty indirect dispatch in " + form, initiator);
    AwaitPrebuilds();
    const auto skipped = AgcDriver::VulkanDevice::ComputePipelineCounts();
    const auto counts = Prebuilds();
    const std::uint64_t expected = off ? 0u : 1u;
    Require(counts.items == admitted + expected && counts.overBudget == 0, "the empty dispatch in " + form + " did not admit " + std::to_string(expected) + " prebuilds: " + Describe(counts));
    Require(skipped.created == before.created + expected && skipped.ahead == before.ahead + expected, "the empty dispatch in " + form + " created " + std::to_string(skipped.created - before.created) + " compute pipelines, " + std::to_string(skipped.ahead - before.ahead) + " ahead, expected " + std::to_string(expected) + " ahead");
    RunIndirect(slot, Counted, "the counted indirect dispatch in " + form, initiator);
    const auto counted = AgcDriver::VulkanDevice::ComputePipelineCounts();
    Require(counted.created == skipped.created + 1u - expected, "the counted dispatch in " + form + " created " + std::to_string(counted.created - skipped.created) + " compute pipelines, expected " + std::to_string(1u - expected));
}

void CheckFirstUse() {
    const auto before = AgcDriver::VulkanDevice::ComputePipelineCounts();
    AgcDriver::ProfilePrint_nid_no_patch("[skipped-first-use] skip\n");
    RunIndirect(0, Empty, "the empty dispatch before the first use");
    AwaitPrebuilds();
    const auto skipped = AgcDriver::VulkanDevice::ComputePipelineCounts();
    Require(skipped.created == before.created + 1u && skipped.ahead == before.ahead + 1u, "the empty dispatch did not build its pipeline ahead");
    AgcDriver::ProfilePrint_nid_no_patch("[skipped-first-use] counted\n");
    for (int run = 0; run < 2; ++run) RunIndirect(0, Counted, "a counted dispatch of the prebuilt pipeline");
    AgcDriver::ProfilePrint_nid_no_patch("[skipped-first-use] end\n");
    AgcDriver::ProfileOutput_nid_no_patch().Flush();
}

void CheckBudget() {
    using Budget = AgcDriver::DriverDetail::SkippedPrebuildBudget;
    Budget budget(3, 100);
    Require(budget.Admit({1, 0}, 60) == Budget::Admission::Admitted, "an empty budget refused a pipeline");
    Require(budget.Admit({1, 0}, 60) == Budget::Admission::Known && budget.Counts().bytes == 60, "a pipeline was charged twice");
    Require(budget.Admit({2, 0}, 41) == Budget::Admission::Full, "the byte limit admitted a pipeline past it");
    Require(budget.Admit({3, 0}, 30) == Budget::Admission::Admitted && budget.Admit({4, 0}, 10) == Budget::Admission::Admitted, "a pipeline within the byte limit was refused");
    Require(budget.Admit({5, 0}, 0) == Budget::Admission::Full, "the item limit admitted a pipeline past it");
    const auto counts = budget.Counts();
    Require(counts.items == 3 && counts.bytes == 100 && counts.overBudget == 2, "the budget counted wrong: " + Describe(counts));
}

void CheckSessionLimit() {
    CheckBudget();
    const auto limit = static_cast<std::size_t>(Prebuilds().itemLimit);
    Require(limit != 0 && limit < ProgramCount, "the test has too few programs to reach " + std::to_string(limit) + " prebuilds");
    const auto before = AgcDriver::VulkanDevice::ComputePipelineCounts();
    for (std::size_t slot = 0; slot < limit; ++slot) RunIndirect(slot, Empty, "empty dispatch " + std::to_string(slot));
    AwaitPrebuilds();
    const auto built = AgcDriver::VulkanDevice::ComputePipelineCounts();
    Require(built.created == before.created + limit && built.ahead == before.ahead + limit && Prebuilds().items == limit && Prebuilds().overBudget == 0, "the session limit was not reached by " + std::to_string(limit) + " prebuilds: " + Describe(Prebuilds()));
    RunIndirect(limit, Empty, "an empty dispatch past the session limit");
    AwaitPrebuilds();
    Require(AgcDriver::VulkanDevice::ComputePipelineCounts().created == built.created && Prebuilds().overBudget == 1, "an empty dispatch past the session limit still built its pipeline after every prebuild had finished: " + Describe(Prebuilds()));
    RunIndirect(limit, Counted, "the counted dispatch past the session limit");
    const auto demanded = AgcDriver::VulkanDevice::ComputePipelineCounts();
    Require(demanded.created == built.created + 1u && demanded.ahead == built.ahead, "the counted dispatch past the session limit did not build its pipeline on demand");
}

struct Builds {
    std::mutex mutex;
    std::condition_variable changed;
    std::string order;
    unsigned blocked = 0;
    bool poolOpen = false;
    bool skipsOpen = false;
};

Builds& Recorded() {
    static auto* builds = new Builds();
    return *builds;
}

void RecordCreate(bool background) {
    if (!background) return;
    auto& builds = Recorded();
    std::unique_lock lock(builds.mutex);
    builds.order += 'S';
    builds.changed.notify_all();
    builds.changed.wait(lock, [&] { return builds.skipsOpen; });
}

void SubmitLookahead() {
    AgcDriver::DriverDetail::SubmitComputePrebuild([] {
        auto& builds = Recorded();
        std::lock_guard lock(builds.mutex);
        builds.order += 'L';
        builds.changed.notify_all();
    });
}

void CheckPriority() {
    constexpr unsigned Threads = 4;
    auto& builds = Recorded();
    struct Release {
        ~Release() {
            auto& builds = Recorded();
            {
                std::lock_guard lock(builds.mutex);
                builds.poolOpen = builds.skipsOpen = true;
            }
            builds.changed.notify_all();
        }
    };
    const auto before = AgcDriver::VulkanDevice::ComputePipelineCounts();
    const Release release;
    AgcDriver::VulkanDevice::SetComputeCreateHookForTest(&RecordCreate);
    for (unsigned thread = 0; thread < Threads; ++thread) {
        AgcDriver::DriverDetail::SubmitLibraryPrebuild([] {
            auto& builds = Recorded();
            std::unique_lock lock(builds.mutex);
            ++builds.blocked;
            builds.changed.notify_all();
            builds.changed.wait(lock, [&] { return builds.poolOpen; });
        });
    }
    const auto await = [&](const std::string& what, auto done) {
        std::unique_lock lock(builds.mutex);
        const bool arrived = builds.changed.wait_for(lock, std::chrono::seconds(10), done);
        Require(arrived, what + " (builds in order: " + builds.order + ")");
    };
    await("the prebuild pool did not block", [&] { return builds.blocked == Threads; });
    for (const std::size_t slot : {0, 1, 2, 0}) RunIndirect(slot, Empty, "a queued empty dispatch");
    Require(Prebuilds().items == 3, "three skipped pipelines were not admitted once each: " + Describe(Prebuilds()));
    RunIndirect(2, Counted, "the counted dispatch of a queued skip");
    const auto demanded = AgcDriver::VulkanDevice::ComputePipelineCounts();
    Require(demanded.created == before.created + 1u && demanded.ahead == before.ahead, "the counted dispatch did not build the pipeline of its queued skip on demand");
    SubmitLookahead();
    {
        std::lock_guard lock(builds.mutex);
        builds.poolOpen = true;
    }
    builds.changed.notify_all();
    await("a look-ahead build did not overtake the queued skips", [&] { return builds.order.size() >= 2 && builds.order.starts_with("LS"); });
    SubmitLookahead();
    await("a look-ahead build waited for a running skip", [&] { return builds.order.find('L', 1) != std::string::npos; });
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    {
        std::lock_guard lock(builds.mutex);
        Require(builds.order == "LSL", "the skips did not build one at a time (builds in order: " + builds.order + ")");
        builds.skipsOpen = true;
    }
    builds.changed.notify_all();
    AwaitPrebuilds();
    AgcDriver::VulkanDevice::SetComputeCreateHookForTest(nullptr);
    const auto settled = AgcDriver::VulkanDevice::ComputePipelineCounts();
    Require(settled.created == demanded.created + 2u && settled.ahead == before.ahead + 2u, "the queued skips built " + std::to_string(settled.created - demanded.created) + " pipelines, expected the 2 that were still missing");
}

}

int main(int argc, char** argv) {
    int status = 0;
    try {
        const auto mode = argc > 1 ? std::string_view(argv[1]) : std::string_view{};
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        Setup();
        if (mode == "--session-limit") CheckSessionLimit();
        else if (mode == "--priority") CheckPriority();
        else if (mode == "--first-use") CheckFirstUse();
        else {
            CheckSkip(0, GroupCounts, "group counts", mode == "--off");
            CheckSkip(1, ThreadDimensions, "thread dimensions", mode == "--off");
        }
        std::cout << "skipped dispatch prebuild test passed on the GPU argument path: " << Describe(Prebuilds()) << '\n';
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        status = 1;
    }
    try {
        AgcDriverShutdown_nid_postfix();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        status = 1;
    }
    return status;
}
