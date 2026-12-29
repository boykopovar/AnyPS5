#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include "SceShaders.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <initializer_list>
#include <iostream>
#include <mutex>
#include <random>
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
constexpr std::size_t FloodPrograms = 4200;
constexpr std::size_t FloodKeys = 5000;

alignas(256) std::array<std::uint32_t, 9> WriterCode{0xf4080200u, 0xfa000000u, 0xbf8cc07fu, 0x7e000202u, 0x7e020203u, 0x7e040204u, 0xe07c0000u, 0x80020000u, 0xbf810000u};
constexpr std::array<std::uint32_t, 7> CounterWords{0xf4080200u, 0xfa000000u, 0xbf8cc07fu, 0x7e000281u, 0xe0c80000u, 0x80020000u, 0xbf810000u};
constexpr std::array<std::uint32_t, 12> LoadedIncrementWords{0xf4080200u, 0xfa000000u, 0xf4080302u, 0xfa000000u, 0xbf8cc07fu, 0xf4200406u, 0x04000000u, 0xbf8cc07fu, 0x7e000210u, 0xe0c80000u, 0x80020000u, 0xbf810000u};
constexpr std::size_t LoadOffsetWord = 6;
alignas(256) std::array<std::array<std::uint32_t, ProgramWords>, FloodPrograms + 32> Programs{};

alignas(256) std::array<std::uint32_t, 4> Arguments{};
alignas(256) std::array<std::uint32_t, 4> ArgumentsDescriptor{};
alignas(256) std::array<std::uint32_t, 4> Counter{};
alignas(256) std::array<std::uint32_t, 4> CounterDescriptor{};
alignas(256) std::array<std::uint32_t, 4> OtherCounter{};
alignas(256) std::array<std::uint32_t, 4> Increments{1u, 2u, 3u, 4u};
alignas(256) std::array<std::uint32_t, 4> IncrementsDescriptor{};
alignas(256) std::array<std::uint32_t, 4> WriteDescriptor{};
alignas(256) volatile std::uint32_t Done = 0;

constexpr std::uint32_t GroupCounts = 0x8041u;
constexpr std::uint32_t ThreadDimensions = 0x20u;
constexpr std::uint32_t Compute = 0x20u;
constexpr std::array<std::uint32_t, 3> Empty{0u, 3u, 4u};
constexpr std::array<std::uint32_t, 3> Counted{2u, 3u, 4u};
constexpr std::uint32_t CountedThreads = 24;
constexpr std::chrono::milliseconds Settle{5000};
std::uint32_t Serial = 0;

enum Slot : std::size_t { Main = FloodPrograms, Held, HeldSrt, Stale, Unchanged, UnchangedQueued, Failing, AdmissionSlot, IdentitySlot, SecondProgram, Flooded, Close0, Close1, Close2, Close3, Registered, LiftedFirst, LiftedSecond, LiftedThird };

std::uint32_t Low(const volatile void* pointer) {
    return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(pointer));
}

std::uint32_t High(const volatile void* pointer) {
    return static_cast<std::uint32_t>(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer)) >> 32u);
}

std::array<std::uint32_t, 4> Descriptor(const void* pointer, std::uint32_t bytes) {
    return {Low(pointer), High(pointer) & 0xffffu, bytes, 0x31016facu};
}

const std::uint32_t* CounterProgram(std::size_t slot, std::uint32_t increment = 1) {
    auto& words = Programs[slot];
    if (words[0] == 0) {
        std::copy(CounterWords.begin(), CounterWords.end(), words.begin());
        words[3] = 0x7e000280u + increment;
    }
    return words.data();
}

const std::uint32_t* LoadedIncrementProgram(std::size_t slot, std::uint32_t index) {
    auto& words = Programs[slot];
    std::copy(LoadedIncrementWords.begin(), LoadedIncrementWords.end(), words.begin());
    words[LoadOffsetWord] += index * sizeof(std::uint32_t);
    return words.data();
}

void SetShaderRegister(std::vector<std::uint32_t>& words, std::uint32_t offset, std::uint32_t value) {
    words.insert(words.end(), {0xc0017600u, offset, value});
}

void Program(std::vector<std::uint32_t>& words, const void* code, std::initializer_list<std::uint32_t> userData) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(code));
    SetShaderRegister(words, 0x20c, static_cast<std::uint32_t>(address >> 8u));
    SetShaderRegister(words, 0x20d, static_cast<std::uint32_t>(address >> 40u) & 0xffu);
    for (const std::uint32_t offset : {0x207u, 0x208u, 0x209u}) SetShaderRegister(words, offset, 1);
    SetShaderRegister(words, 0x212, 0);
    SetShaderRegister(words, 0x213, static_cast<std::uint32_t>(userData.size()) << 1u);
    std::uint32_t offset = 0x240;
    for (const auto value : userData) SetShaderRegister(words, offset++, value);
}

void Write(std::vector<std::uint32_t>& words, const std::array<std::uint32_t, 4>& descriptor, const std::array<std::uint32_t, 3>& values) {
    Program(words, WriterCode.data(), {Low(descriptor.data()), High(descriptor.data()), values[0], values[1], values[2]});
    words.insert(words.end(), {0xc0031500u, 1, 1, 1, GroupCounts});
}

void Indirect(std::vector<std::uint32_t>& words, const std::uint32_t* code, std::uint32_t initiator = GroupCounts, std::initializer_list<std::uint32_t> extra = {}) {
    std::vector<std::uint32_t> userData{Low(CounterDescriptor.data()), High(CounterDescriptor.data())};
    userData.insert(userData.end(), extra.begin(), extra.end());
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(code));
    SetShaderRegister(words, 0x20c, static_cast<std::uint32_t>(address >> 8u));
    SetShaderRegister(words, 0x20d, static_cast<std::uint32_t>(address >> 40u) & 0xffu);
    for (const std::uint32_t offset : {0x207u, 0x208u, 0x209u}) SetShaderRegister(words, offset, 1);
    SetShaderRegister(words, 0x212, 0);
    SetShaderRegister(words, 0x213, static_cast<std::uint32_t>(userData.size()) << 1u);
    std::uint32_t offset = 0x240;
    for (const auto value : userData) SetShaderRegister(words, offset++, value);
    words.insert(words.end(), {0xc0021102u, 1u, Low(Arguments.data()), High(Arguments.data())});
    words.insert(words.end(), {0xc0011600u, 0u, initiator});
}

void Submit(std::vector<std::uint32_t>& words, const std::string& what) {
    const auto value = ++Serial;
    words.insert(words.end(), {0xc0033700u, 0x00100200u, Low(&Done), High(&Done), value});
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitAcb(Compute, &packet) == 0, what + ": submit failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(Done == value, what + ": the submission did not finish");
}

void Setup() {
    ArgumentsDescriptor = Descriptor(Arguments.data(), sizeof(Arguments));
    CounterDescriptor = Descriptor(Counter.data(), sizeof(Counter));
    IncrementsDescriptor = Descriptor(Increments.data(), sizeof(Increments));
}

void WarmUp() {
    std::vector<std::uint32_t> words;
    Write(words, ArgumentsDescriptor, Counted);
    Submit(words, "the warm-up writer");
    Require(Arguments[0] == Counted[0] && Arguments[1] == Counted[1] && Arguments[2] == Counted[2], "the warm-up writer did not write the arguments");
}

void RunIndirect(const std::uint32_t* code, const std::array<std::uint32_t, 3>& counts, const std::string& what, std::uint32_t initiator = GroupCounts, std::initializer_list<std::uint32_t> extra = {}, std::uint32_t increment = 1) {
    Arguments = {7u, 7u, 7u, 0u};
    Counter = {};
    std::vector<std::uint32_t> words;
    Write(words, ArgumentsDescriptor, counts);
    Indirect(words, code, initiator, extra);
    Submit(words, what);
    Require(Arguments[0] == counts[0] && Arguments[1] == counts[1] && Arguments[2] == counts[2], what + ": the writer before the indirect dispatch did not write its arguments");
    const auto expected = counts[0] * counts[1] * counts[2] * increment;
    Require(Counter[0] == expected, what + ": the indirect dispatch ran " + std::to_string(Counter[0]) + " threads, expected " + std::to_string(expected));
}

AgcDriver::SkippedDispatchCaptures Prebuilds() {
    AgcDriver::SkippedDispatchCaptures counts;
    AgcDriverSkippedDispatchCaptures_nid_postfix(&counts);
    return counts;
}

std::string Describe(const AgcDriver::SkippedDispatchCaptures& counts) {
    return "submitted " + std::to_string(counts.submitted) + ", preparations " + std::to_string(counts.preparations) + ", prebuilt " + std::to_string(counts.prebuilt) + ", present " + std::to_string(counts.present) + ", refused " + std::to_string(counts.refused) + ", failed " + std::to_string(counts.failed) + ", abandoned " + std::to_string(counts.abandoned) + ", preparing " + std::to_string(counts.preparing) +
        ", pending writes " + std::to_string(counts.pendingGpuWrite) + ", would wait " + std::to_string(counts.wouldWait) + ", calls " + std::to_string(counts.calls) + ", before the device " + std::to_string(counts.noDevice) + ", over budget " + std::to_string(counts.overBudget) + ", past the program's keys " + std::to_string(counts.programKeyLimit) + ", retries exhausted " + std::to_string(counts.retriesExhausted) +
        ", waits on the skip " + std::to_string(counts.waitPointsOnSkip) + ", in flight " + std::to_string(counts.items) + " items / " + std::to_string(counts.bytes) + " bytes, peak " + std::to_string(counts.peakItems) + " items / " + std::to_string(counts.peakBytes) + " bytes";
}

void AwaitPrebuilds(const std::string& what) {
    Require(AgcDriverAwaitSkippedCaptures_nid_postfix(static_cast<std::uint32_t>(Settle.count())), what + ": the skipped dispatch prebuilds did not settle: " + Describe(Prebuilds()));
}

void SkipUntilPrebuilt(const std::uint32_t* code, std::initializer_list<std::uint32_t> extra = {}) {
    const auto before = Prebuilds();
    auto built = before;
    for (std::uint32_t attempt = 0; attempt < before.attemptsPerKey && built.submitted == before.submitted; ++attempt) {
        RunIndirect(code, Empty, "an empty indirect dispatch", GroupCounts, extra);
        AwaitPrebuilds("the skip");
        built = Prebuilds();
    }
    Require(built.preparations > before.preparations && built.submitted == before.submitted + 1 && built.prebuilt == before.prebuilt + 1 && built.failed == before.failed && built.waitPointsOnSkip == before.waitPointsOnSkip, "the skipped program did not prebuild its pipeline within its retry budget: " + Describe(built));
}

std::atomic<bool> captureInFlight{false};

void RefuseCapture(std::uint32_t stage) {
    constexpr std::uint32_t CaptureStarted = 3;
    if (stage != CaptureStarted) return;
    captureInFlight.store(!AgcDriverAwaitSkippedCaptures_nid_postfix(0));
    AgcDriver::GuestMemory::RefuseWait(AgcDriver::GuestMemory::WaitRefusal::Flush);
}

void CheckCaptureRefusal() {
    const auto before = Prebuilds();
    AgcDriverSetSkippedCaptureHook_nid_postfix(&RefuseCapture);
    struct ResetHook {
        ~ResetHook() { AgcDriverSetSkippedCaptureHook_nid_postfix(nullptr); }
    } reset;
    RunIndirect(CounterProgram(Held), Empty, "an empty dispatch whose capture is refused");
    AwaitPrebuilds("the refused capture");
    const auto after = Prebuilds();
    Require(captureInFlight.load(), "await reported idle during a synchronous capture");
    Require(after.refused == before.refused + 1 && after.wouldWait == before.wouldWait + 1, "the capture refusal was not counted once: " + Describe(after));
}

int PrebuildBeforeUse(bool off) {
    WarmUp();
    const auto* code = CounterProgram(Main);
    const auto before = AgcDriver::VulkanDevice::ComputePipelineCounts();
    if (off) {
        for (int run = 0; run < 3; ++run) RunIndirect(code, Empty, "an empty indirect dispatch with the prebuild off");
        Require(Prebuilds().submitted == 0 && Prebuilds().preparations == 0, "APS5_NO_SKIPPED_DISPATCH_PREBUILD=1 still prebuilt: " + Describe(Prebuilds()));
    } else {
        CheckCaptureRefusal();
        const auto beforeThreads = Prebuilds();
        RunIndirect(code, Empty, "an empty dispatch in thread dimensions", GroupCounts | 0x20u);
        AwaitPrebuilds("the skipped thread-dimension dispatch");
        const auto afterThreads = Prebuilds();
        Require(afterThreads.noPipeline == beforeThreads.noPipeline + 1 && afterThreads.preparations == beforeThreads.preparations && afterThreads.submitted == beforeThreads.submitted, "a count-dependent empty dispatch started a prebuild");
        SkipUntilPrebuilt(code);
    }
    const auto skipped = AgcDriver::VulkanDevice::ComputePipelineCounts();
    const auto counts = Prebuilds();
    if (off) {
        Require(skipped.created == before.created, "the skipped empty dispatches created " + std::to_string(skipped.created - before.created) + " compute pipelines with the prebuild off");
    } else {
        Require(counts.prebuilt == 1 && counts.failed == 0, "the skipped empty dispatch was not prebuilt exactly once: " + Describe(counts));
        Require(skipped.created == before.created + 1, "the skipped empty dispatches created " + std::to_string(skipped.created - before.created) + " compute pipelines before the counted dispatch, expected 1");
        Require(skipped.ahead == before.ahead + 1, "the pipeline of the skipped empty dispatch was not built ahead on a prebuild worker");
    }
    RunIndirect(code, Counted, "the counted indirect dispatch");
    const auto counted = AgcDriver::VulkanDevice::ComputePipelineCounts();
    if (off) Require(counted.created == skipped.created + 1, "the counted dispatch created " + std::to_string(counted.created - skipped.created) + " compute pipelines with the prebuild off, expected 1");
    else {
        Require(counted.created == skipped.created, "the counted dispatch created " + std::to_string(counted.created - skipped.created) + " compute pipelines after its skipped empty dispatch prebuilt one");
        Programs[Main][3] = 0x7e000282u;
        SkipUntilPrebuilt(code);
        const auto mutated = AgcDriver::VulkanDevice::ComputePipelineCounts();
        Require(mutated.created == counted.created + 1, "changed code at the same address did not prebuild a new pipeline");
        RunIndirect(code, Counted, "the counted indirect dispatch with changed code", GroupCounts, {}, 2);
        Require(AgcDriver::VulkanDevice::ComputePipelineCounts().created == mutated.created, "the counted dispatch did not reuse the prebuilt pipeline for the changed code");
    }
    std::cout << "skipped dispatch prebuild test passed (prebuild " << (off ? "off" : "on") << "): " << Describe(Prebuilds()) << '\n';
    return 0;
}

void Register(const std::uint32_t* code) {
    struct Header {
        Shader shader{};
        std::array<ShaderRegister, 7> registers{};
        ShaderSpecialRegs specials{};
    };
    alignas(8) static Header header{};
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(code));
    header.shader.file_header = 0x34333231u;
    header.shader.version = 0x18;
    header.shader.header_size = sizeof(Header);
    header.shader.shader_size = ProgramWords * sizeof(std::uint32_t);
    header.shader.code = code;
    header.shader.sh_registers = header.registers.data();
    header.shader.num_sh_registers = header.registers.size();
    header.shader.specials = &header.specials;
    header.specials.dispatch_modifier = GroupCounts & 0x8000u;
    header.registers = {{{0x20c, static_cast<std::uint32_t>(address >> 8u)}, {0x20d, static_cast<std::uint32_t>(address >> 40u) & 0xffu}, {0x207, 1}, {0x208, 1}, {0x209, 1}, {0x212, 0}, {0x213, 2u << 1u}}};
    AgcDriverRegisterShader_nid_postfix(&header.shader);
}

int FirstUse() {
    WarmUp();
    const auto* code = CounterProgram(Main);
    AgcDriver::ProfilePrint_nid_no_patch("[skipped-first-use] skip\n");
    SkipUntilPrebuilt(code);
    AgcDriver::ProfilePrint_nid_no_patch("[skipped-first-use] counted\n");
    for (int run = 0; run < 2; ++run) RunIndirect(code, Counted, "a counted dispatch of the prebuilt pipeline");
    AgcDriver::ProfilePrint_nid_no_patch("[skipped-first-use] end\n");
    AgcDriver::ProfileOutput_nid_no_patch().Flush();
    std::cout << "skipped dispatch prebuild test passed (first use): " << Describe(Prebuilds()) << '\n';
    return 0;
}

int RegisteredWithCachedPlan() {
    WarmUp();
    const auto* code = CounterProgram(Registered);
    Register(code);
    const auto before = AgcDriver::VulkanDevice::ComputePipelineCounts();
    SkipUntilPrebuilt(code);
    const auto skipped = AgcDriver::VulkanDevice::ComputePipelineCounts();
    const auto counts = Prebuilds();
    Require(counts.prebuilt == 1 && counts.failed == 0 && counts.retriesExhausted == 0, "the registered program was not prebuilt exactly once: " + Describe(counts));
    Require(skipped.created == before.created + 1 && skipped.ahead == before.ahead + 1, "the skipped dispatch of the registered program did not build its pipeline ahead");
    RunIndirect(code, Counted, "the counted dispatch of the registered program");
    Require(AgcDriver::VulkanDevice::ComputePipelineCounts().created == skipped.created, "the counted dispatch of the registered program did not reuse its prebuilt pipeline");
    std::cout << "skipped dispatch prebuild test passed (registered, shader cache on): " << Describe(Prebuilds()) << '\n';
    return 0;
}

int LiftedOffsets() {
    WarmUp();
    const std::initializer_list<std::uint32_t> userData{0u, 0u, Low(IncrementsDescriptor.data()), High(IncrementsDescriptor.data())};
    RunIndirect(LoadedIncrementProgram(LiftedFirst, 0), Counted, "the counted dispatch of the first copy", GroupCounts, userData, Increments[0]);
    const auto* code = LoadedIncrementProgram(LiftedSecond, 1);
    const auto before = AgcDriver::VulkanDevice::ComputePipelineCounts();
    SkipUntilPrebuilt(code, userData);
    const auto skipped = AgcDriver::VulkanDevice::ComputePipelineCounts();
    Require(skipped.created == before.created + 1 && skipped.ahead == before.ahead + 1, "the skipped dispatch of the second copy did not build its pipeline ahead");
    RunIndirect(code, Counted, "the counted dispatch of the second copy", GroupCounts, userData, Increments[1]);
    const auto counted = AgcDriver::VulkanDevice::ComputePipelineCounts();
    Require(counted.created == skipped.created, "the counted dispatch of the second copy created " + std::to_string(counted.created - skipped.created) + " compute pipelines after its skipped dispatch prebuilt one");
    RunIndirect(LoadedIncrementProgram(LiftedThird, 2), Counted, "the counted dispatch of the third copy", GroupCounts, userData, Increments[2]);
    Require(AgcDriver::VulkanDevice::ComputePipelineCounts().created == counted.created, "the third copy did not share the pipeline of the second, so its load offset was not lifted");
    std::cout << "skipped dispatch prebuild test passed (lifted offsets): " << Describe(Prebuilds()) << '\n';
    return 0;
}

int QueuedLabelRefusal() {
    using AgcDriver::Graphics::Recorder;
    using AgcDriver::GuestMemory::WaitRefusal;
    static std::uint32_t recorded = 0;
    Recorder::SetQueuedLabelRecorder([] { ++recorded; });
    struct Reset {
        ~Reset() {
            Recorder::ForgetQueuedLabels();
            Recorder::SetQueuedLabelRecorder(nullptr);
        }
    } reset;
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Counter.data()));
    const std::array<std::byte, 4> value{std::byte{1}, std::byte{0}, std::byte{0}, std::byte{0}};
    Recorder::NoteQueuedLabel(address, value, 1, AgcDriver::GuestMemory::GpuLockThreadTag());
    {
        const AgcDriver::GuestMemory::RefuseWaits refuse;
        auto reason = WaitRefusal::None;
        try {
            static_cast<void>(Recorder::RecordQueuedLabelsOver(address, sizeof(std::uint32_t)));
        } catch (const AgcDriver::GuestMemory::WouldWait& error) {
            reason = error.Reason();
        }
        Require(reason == WaitRefusal::PendingWrite && refuse.Refused() == WaitRefusal::PendingWrite, "a speculative read over a queued label was not refused as a pending write");
        Require(recorded == 0, "a speculative read recorded the queued label group, which leaves a batch to submit");
    }
    Require(Recorder::RecordQueuedLabelsOver(address, sizeof(std::uint32_t)) && recorded == 1, "an ordinary read over a queued label did not record its group");
    std::cout << "skipped dispatch prebuild test passed (queued label refusal)\n";
    return 0;
}

int BeforeDevice() {
    Arguments = {Empty[0], Empty[1], Empty[2], 0u};
    Counter = {};
    const auto* code = CounterProgram(Main);
    const auto before = AgcDriver::VulkanDevice::ComputePipelineCounts();
    std::vector<std::uint32_t> words;
    Indirect(words, code);
    Submit(words, "an empty indirect dispatch before the device");
    Require(Counter[0] == 0, "the empty indirect dispatch before the device ran");
    const auto counts = Prebuilds();
    const auto after = AgcDriver::VulkanDevice::ComputePipelineCounts();
    Require(counts.noDevice == 1 && counts.submitted == 0 && counts.preparations == 0, "an empty indirect dispatch skipped before the device was not counted as not determinable: " + Describe(counts));
    Require(after.created == before.created, "an empty indirect dispatch skipped before the device created " + std::to_string(after.created - before.created) + " compute pipelines");
    WarmUp();
    SkipUntilPrebuilt(code);
    Require(Prebuilds().prebuilt == 1, "the program skipped before the device was not prebuilt once the device existed: " + Describe(Prebuilds()));
    std::cout << "skipped dispatch prebuild test passed (before the device): " << Describe(Prebuilds()) << '\n';
    return 0;
}

int JournalRecord() {
    WarmUp();
    AgcDriverWaitForPipelineJournal_nid_postfix();
    AgcDriver::Graphics::FlushPipelineJournal();
    const auto before = AgcDriver::Graphics::PipelineJournalTotals();
    SkipUntilPrebuilt(CounterProgram(Main));
    Require(Prebuilds().prebuilt == 1, "the only skipped dispatch did not prebuild its pipeline: " + Describe(Prebuilds()));
    AgcDriver::Graphics::FlushPipelineJournal();
    const auto after = AgcDriver::Graphics::PipelineJournalTotals();
    Require(after.recordedCompute == before.recordedCompute + 1 && after.writeFailures == 0, "the skipped dispatch did not add its one compute pipeline to the journal");
    return 0;
}

int JournalReplay() {
    WarmUp();
    AgcDriverWaitForPipelineJournal_nid_postfix();
    const auto journal = AgcDriver::Graphics::PipelineJournalTotals();
    Require(journal.loadedRecipes != 0 && journal.replayedCompute + journal.replayPresent == journal.loadedRecipes
        && journal.replayFailed == 0 && journal.replayRejected == 0 && journal.replayMemoryRefused == 0,
        "the next device did not replay the warmed compute journal");
    const auto before = AgcDriver::VulkanDevice::ComputePipelineCounts();
    RunIndirect(CounterProgram(Main), Counted, "the first counted use of the skipped pipeline");
    const auto after = AgcDriver::VulkanDevice::ComputePipelineCounts();
    Require(after.created == before.created && Prebuilds().submitted == 0, "the first counted dispatch did not reuse the replayed pipeline");
    return 0;
}

}

int main(int argc, char** argv) {
    try {
        const auto mode = argc > 1 ? std::string_view(argv[1]) : std::string_view{};
        if (mode == "--queued-label-refusal") return QueuedLabelRefusal();
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        Setup();
        int status = 1;
        if (mode.empty() || mode == "--off") status = PrebuildBeforeUse(mode == "--off");
        else if (mode == "--before-device") status = BeforeDevice();
        else if (mode == "--registered") status = RegisteredWithCachedPlan();
        else if (mode == "--first-use") status = FirstUse();
        else if (mode == "--lifted-offsets") status = LiftedOffsets();
        else if (mode == "--journal-record") status = JournalRecord();
        else if (mode == "--journal-replay") status = JournalReplay();
        AgcDriverShutdown_nid_postfix();
        return status;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try {
            AgcDriverShutdown_nid_postfix();
        } catch (const std::exception& shutdownError) {
            std::cerr << shutdownError.what() << '\n';
        }
        return 1;
    }
}
