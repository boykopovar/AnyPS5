#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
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
constexpr std::size_t ProgramCount = 80;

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
    return "submitted " + std::to_string(counts.submitted) + ", over budget " + std::to_string(counts.overBudget) + ", in flight " + std::to_string(counts.items) + " items / " + std::to_string(counts.bytes) + " bytes";
}

void AwaitPrebuilds() {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (Prebuilds().items != 0 && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const auto counts = Prebuilds();
    Require(counts.items == 0 && counts.bytes == 0, "the skipped dispatch prebuilds did not settle: " + Describe(counts));
}

struct PoolGate {
    struct State {
        std::mutex mutex;
        std::condition_variable changed;
        bool running = false;
        bool open = false;
    };
    std::shared_ptr<State> state = std::make_shared<State>();

    PoolGate() {
        AgcDriver::DriverDetail::SubmitComputePrebuild([state = state] {
            std::unique_lock lock(state->mutex);
            state->running = true;
            state->changed.notify_all();
            state->changed.wait(lock, [&] { return state->open; });
        });
        std::unique_lock lock(state->mutex);
        Require(state->changed.wait_for(lock, std::chrono::seconds(10), [&] { return state->running; }), "the prebuild pool did not start the gate");
    }
    ~PoolGate() { Open(); }
    PoolGate(const PoolGate&) = delete;
    PoolGate& operator=(const PoolGate&) = delete;
    void Open() {
        {
            std::lock_guard lock(state->mutex);
            state->open = true;
        }
        state->changed.notify_all();
    }
};

void CheckSkip(std::size_t slot, std::uint32_t initiator, const std::string& form, bool off) {
    const auto submitted = Prebuilds().submitted;
    const auto before = AgcDriver::VulkanDevice::ComputePipelineCounts();
    RunIndirect(slot, Empty, "an empty indirect dispatch in " + form, initiator);
    AwaitPrebuilds();
    const auto skipped = AgcDriver::VulkanDevice::ComputePipelineCounts();
    const auto counts = Prebuilds();
    const std::uint64_t expected = off ? 0u : 1u;
    Require(counts.submitted == submitted + expected && counts.overBudget == 0, "the empty dispatch in " + form + " did not submit " + std::to_string(expected) + " prebuilds: " + Describe(counts));
    Require(skipped.created == before.created + expected && skipped.ahead == before.ahead + expected, "the empty dispatch in " + form + " created " + std::to_string(skipped.created - before.created) + " compute pipelines, " + std::to_string(skipped.ahead - before.ahead) + " ahead, expected " + std::to_string(expected) + " ahead");
    RunIndirect(slot, Counted, "the counted indirect dispatch in " + form, initiator);
    const auto counted = AgcDriver::VulkanDevice::ComputePipelineCounts();
    Require(counted.created == skipped.created + 1u - expected, "the counted dispatch in " + form + " created " + std::to_string(counted.created - skipped.created) + " compute pipelines, expected " + std::to_string(1u - expected));
}

void CheckFullBudget() {
    const auto limit = static_cast<std::size_t>(Prebuilds().itemLimit);
    Require(limit != 0 && limit + 1u < ProgramCount, "the test has too few programs to fill " + std::to_string(limit) + " prebuilds");
    const auto dropped = limit;
    const auto later = limit + 1u;
    const auto before = AgcDriver::VulkanDevice::ComputePipelineCounts();
    PoolGate gate;
    for (std::size_t slot = 0; slot < limit; ++slot) RunIndirect(slot, Empty, "empty dispatch " + std::to_string(slot));
    const auto full = Prebuilds();
    Require(full.submitted == limit && full.items == limit && full.overBudget == 0 && full.bytes != 0 && full.bytes <= full.byteLimit, "the empty dispatches did not fill the budget: " + Describe(full));
    RunIndirect(dropped, Empty, "an empty dispatch past the full budget");
    const auto refused = Prebuilds();
    Require(refused.submitted == limit && refused.items == limit && refused.bytes == full.bytes && refused.overBudget == 1, "an empty dispatch past the full budget was not dropped: " + Describe(refused));
    Require(AgcDriver::VulkanDevice::ComputePipelineCounts().created == before.created, "a compute pipeline was built while the prebuild pool was blocked");
    RunIndirect(dropped, Counted, "the counted dispatch past the full budget");
    const auto demanded = AgcDriver::VulkanDevice::ComputePipelineCounts();
    Require(demanded.created == before.created + 1u && demanded.ahead == before.ahead, "the dropped pipeline was not built on demand by its counted dispatch");
    gate.Open();
    AwaitPrebuilds();
    const auto built = AgcDriver::VulkanDevice::ComputePipelineCounts();
    Require(built.created == demanded.created + limit && built.ahead == before.ahead + limit, "the released pool created " + std::to_string(built.created - demanded.created) + " compute pipelines, " + std::to_string(built.ahead - before.ahead) + " ahead, expected " + std::to_string(limit));
    RunIndirect(0, Counted, "the counted dispatch of a prebuilt pipeline");
    Require(AgcDriver::VulkanDevice::ComputePipelineCounts().created == built.created, "the counted dispatch did not reuse its prebuilt pipeline");
    RunIndirect(later, Empty, "an empty dispatch after the budget was released");
    AwaitPrebuilds();
    Require(Prebuilds().submitted == limit + 1u && AgcDriver::VulkanDevice::ComputePipelineCounts().ahead == built.ahead + 1u, "the released budget did not admit another prebuild: " + Describe(Prebuilds()));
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
        if (mode == "--full") CheckFullBudget();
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
