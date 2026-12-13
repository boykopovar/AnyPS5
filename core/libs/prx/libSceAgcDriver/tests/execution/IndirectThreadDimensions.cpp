#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include <SDL_loadso.h>
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <iostream>
#include <mutex>
#include <new>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

alignas(256) std::array<std::uint32_t, 7> AddressWriterCode{0x7e000202u, 0x7e020203u, 0x7e040204u, 0x7e060280u, 0xdc7c8000u, 0x00000003u, 0xbf810000u};
alignas(256) std::array<std::uint32_t, 9> ArgumentBufferWriterCode{0xf4080200u, 0xfa000000u, 0xbf8cc07fu, 0x7e000202u, 0x7e020203u, 0x7e040204u, 0xe07c0000u, 0x80020000u, 0xbf810000u};
alignas(256) std::array<std::uint32_t, 7> CounterCode{0xf4080200u, 0xfa000000u, 0xbf8cc07fu, 0x7e000281u, 0xe0c80000u, 0x80020000u, 0xbf810000u};

void SetEnvironment(const char* name, const char* value) {
#ifdef _WIN32
    if (_putenv_s(name, value != nullptr ? value : "") != 0) throw std::runtime_error(std::string("cannot set ") + name);
#else
    if ((value == nullptr ? unsetenv(name) : setenv(name, value, 1)) != 0) throw std::runtime_error(std::string("cannot set ") + name);
#endif
}

class ScopedEnvironment {
public:
    ScopedEnvironment(const char* variable, const char* value) : name(variable) {
        if (const char* current = std::getenv(name)) {
            hadValue = true;
            previous = current;
        }
        SetEnvironment(name, value);
    }
    ScopedEnvironment(const ScopedEnvironment&) = delete;
    ScopedEnvironment& operator=(const ScopedEnvironment&) = delete;
    ~ScopedEnvironment() {
        try {
            SetEnvironment(name, hadValue ? previous.c_str() : nullptr);
        } catch (...) {
        }
    }

private:
    const char* name;
    bool hadValue = false;
    std::string previous;
};

constexpr std::uint32_t ThreadDimensions = 0x8061u;
constexpr std::uint32_t GroupCounts = 0x8041u;
constexpr std::uint32_t Compute = 0x20u;
constexpr std::size_t GuestBytes = 1u << 20u;

struct Slot {
    alignas(256) std::array<std::uint32_t, 4> arguments{};
    alignas(256) std::array<std::uint32_t, 4> argumentsDescriptor{};
    alignas(256) std::array<std::uint32_t, 4> counter{};
    alignas(256) std::array<std::uint32_t, 4> counterDescriptor{};
    alignas(256) std::uint32_t done = 0;
};

struct Shape {
    const char* name;
    std::array<std::uint32_t, 3> threads;
    std::array<std::uint32_t, 3> group;
};

constexpr std::array<Shape, 4> Shapes{{
    {"100x1x1 threads in groups of 64x1x1", {100u, 1u, 1u}, {64u, 1u, 1u}},
    {"5x3x2 threads in groups of 4x2x2", {5u, 3u, 2u}, {4u, 2u, 2u}},
    {"64x2x1 threads in groups of 32x1x1", {64u, 2u, 1u}, {32u, 1u, 1u}},
    {"0x7x1 threads in groups of 8x1x1", {0u, 7u, 1u}, {8u, 1u, 1u}},
}};

std::uint32_t Low(const volatile void* pointer) {
    return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(pointer));
}

std::uint32_t High(const volatile void* pointer) {
    return static_cast<std::uint32_t>(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer)) >> 32u);
}

std::array<std::uint32_t, 4> Descriptor(const void* pointer, std::uint32_t bytes) {
    return {Low(pointer), High(pointer) & 0xffffu, bytes, 0x31016facu};
}

std::uint32_t Load(const std::uint32_t& value) {
    return reinterpret_cast<const volatile std::uint32_t&>(value);
}

std::uint32_t Expected(const Shape& shape, std::uint32_t initiator = ThreadDimensions) {
    const auto base = shape.threads[0] * shape.threads[1] * shape.threads[2];
    if ((initiator & 0x20u) != 0) return base;
    return base * shape.group[0] * shape.group[1] * shape.group[2];
}

void SetShaderRegister(std::vector<std::uint32_t>& words, std::uint32_t offset, std::uint32_t value) {
    words.insert(words.end(), {0xc0017600u, offset, value});
}

void Program(std::vector<std::uint32_t>& words, const void* code, std::array<std::uint32_t, 3> group, std::initializer_list<std::uint32_t> userData) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(code));
    SetShaderRegister(words, 0x20c, static_cast<std::uint32_t>(address >> 8u));
    SetShaderRegister(words, 0x20d, static_cast<std::uint32_t>(address >> 40u) & 0xffu);
    for (std::uint32_t axis = 0; axis < 3; ++axis) SetShaderRegister(words, 0x207u + axis, group[axis]);
    SetShaderRegister(words, 0x212, 0);
    SetShaderRegister(words, 0x213, static_cast<std::uint32_t>(userData.size()) << 1u);
    std::uint32_t offset = 0x240;
    for (const auto value : userData) SetShaderRegister(words, offset++, value);
}

void Reset(Slot& slot, std::array<std::uint32_t, 3> initialArguments = {0xffffffffu, 0xffffffffu, 0xffffffffu}) {
    slot.arguments = {initialArguments[0], initialArguments[1], initialArguments[2], 0};
    slot.argumentsDescriptor = Descriptor(slot.arguments.data(), sizeof(slot.arguments));
    slot.counter = {};
    slot.counterDescriptor = Descriptor(slot.counter.data(), sizeof(slot.counter));
    slot.done = 0;
}

void Check(const Slot& slot, const Shape& shape, const std::string& name, std::uint32_t initiator = ThreadDimensions) {
    const auto start = std::chrono::steady_clock::now();
    while (Load(slot.done) == 0) {
        Require(std::chrono::steady_clock::now() - start < std::chrono::seconds(10), name + ": the completion label did not land");
        std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
    Require(Load(slot.counter[0]) == Expected(shape, initiator), name + ": " + std::to_string(Load(slot.counter[0])) + " threads ran, expected " + std::to_string(Expected(shape, initiator)));
}

void WarmAddressWriter(Slot& slot) {
    Reset(slot, {0u, 0u, 0u});
    std::vector<std::uint32_t> words;
    Program(words, AddressWriterCode.data(), {1u, 1u, 1u}, {Low(slot.arguments.data()), High(slot.arguments.data()), 1u, 1u, 1u});
    words.insert(words.end(), {0xc0031500u, 1, 1, 1, GroupCounts});
    words.insert(words.end(), {0xc0033700u, 0x00100200u, Low(&slot.done), High(&slot.done), 1u});
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitAcb(Compute, &packet) == 0, "address writer warmup submit failed");
    AgcDriverWaitIdle_nid_postfix();
    const auto start = std::chrono::steady_clock::now();
    while (Load(slot.done) == 0) {
        Require(std::chrono::steady_clock::now() - start < std::chrono::seconds(10), "address writer warmup completion label did not land");
        std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
    Require(Load(slot.arguments[0]) == 1u && Load(slot.arguments[1]) == 1u && Load(slot.arguments[2]) == 1u, "address writer warmup did not write expected arguments");
}

void RunSubmitted(Slot& slot, const Shape& shape, bool producedOnGpu, std::uint32_t initiator = ThreadDimensions, std::array<std::uint32_t, 3> initialArguments = {0xffffffffu, 0xffffffffu, 0xffffffffu}) {
    Reset(slot, initialArguments);
    if (!producedOnGpu) {
        for (std::size_t axis = 0; axis < 3; ++axis) slot.arguments[axis] = shape.threads[axis];
    }
    std::vector<std::uint32_t> words;
    if (producedOnGpu) {
        Program(words, AddressWriterCode.data(), {1u, 1u, 1u}, {Low(slot.arguments.data()), High(slot.arguments.data()), shape.threads[0], shape.threads[1], shape.threads[2]});
        words.insert(words.end(), {0xc0031500u, 1, 1, 1, GroupCounts});
    }
    Program(words, CounterCode.data(), shape.group, {Low(slot.counterDescriptor.data()), High(slot.counterDescriptor.data())});
    words.insert(words.end(), {0xc0021102u, 1u, Low(slot.arguments.data()), High(slot.arguments.data())});
    words.insert(words.end(), {0xc0011600u, 0u, initiator});
    words.insert(words.end(), {0xc0033700u, 0x00100200u, Low(&slot.done), High(&slot.done), 1u});
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitAcb(Compute, &packet) == 0, "compute submit failed");
    AgcDriverWaitIdle_nid_postfix();
    Check(slot, shape, std::string(shape.name) + (producedOnGpu ? ", arguments stored by the GPU" : ", arguments stored by the CPU"), initiator);
}

std::atomic<std::uint32_t*> activateBeforeAdoption{nullptr};

void ActivateIndirectBeforeAdoption() {
    if (auto* argument = activateBeforeAdoption.exchange(nullptr)) *argument = 2;
}

void RunEmptyAhead(Slot& first, Slot& last, bool activate) {
    Reset(first);
    Reset(last);
    first.arguments = {0, 1, 1, 0};

    std::vector<std::uint32_t> words;
    Program(words, CounterCode.data(), {1, 1, 1}, {Low(first.counterDescriptor.data()), High(first.counterDescriptor.data())});
    words.insert(words.end(), {0xc0031500u, 1, 1, 1, GroupCounts});
    words.insert(words.end(), {0xc0021102u, 1u, Low(first.arguments.data()), High(first.arguments.data())});
    words.insert(words.end(), {0xc0011600u, 0u, ThreadDimensions});
    Program(words, CounterCode.data(), {1, 1, 1}, {Low(last.counterDescriptor.data()), High(last.counterDescriptor.data())});
    words.insert(words.end(), {0xc0031500u, 1, 1, 1, GroupCounts});
    words.insert(words.end(), {0xc0033700u, 0x00100200u, Low(&last.done), High(&last.done), 1u});

    const auto adoptedBefore = AgcDriverDispatchesAdoptedAhead_nid_postfix();
    if (activate) activateBeforeAdoption.store(first.arguments.data());
    AgcDriverSetAheadAdoptHook_nid_postfix(&ActivateIndirectBeforeAdoption);
    struct ClearAdoptHook {
        ~ClearAdoptHook() {
            AgcDriverSetAheadAdoptHook_nid_postfix(nullptr);
            activateBeforeAdoption.store(nullptr);
        }
    } clearHook;

    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitAcb(Compute, &packet) == 0, "empty-ahead compute submit failed");
    AgcDriverWaitIdle_nid_postfix();
    Check(last, {"dispatch after the empty packet", {1, 1, 1}, {1, 1, 1}}, "empty-ahead completion");
    Require(Load(first.counter[0]) == (activate ? 3u : 1u), "the indirect packet did not use the live arguments");
    const auto adopted = AgcDriverDispatchesAdoptedAhead_nid_postfix() - adoptedBefore;
    if (activate) Require(adopted == 1, "an entry beyond the newly nonempty indirect dispatch was adopted");
    else Require(adopted == 2, "look-ahead did not continue past a stable empty indirect dispatch");
}

void WarmArgumentBufferWriter(Slot& slot) {
    Reset(slot, {0u, 0u, 0u});
    std::vector<std::uint32_t> words;
    Program(words, ArgumentBufferWriterCode.data(), {1u, 1u, 1u}, {Low(slot.argumentsDescriptor.data()), High(slot.argumentsDescriptor.data()), 1u, 1u, 1u});
    words.insert(words.end(), {0xc0031500u, 1, 1, 1, GroupCounts});
    words.insert(words.end(), {0xc0033700u, 0x00100200u, Low(&slot.done), High(&slot.done), 1u});
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitAcb(Compute, &packet) == 0, "argument buffer writer warmup submit failed");
    AgcDriverWaitIdle_nid_postfix();
    const auto start = std::chrono::steady_clock::now();
    while (Load(slot.done) == 0) {
        Require(std::chrono::steady_clock::now() - start < std::chrono::seconds(10), "argument buffer writer warmup completion label did not land");
        std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
    Require(Load(slot.arguments[0]) == 1u && Load(slot.arguments[1]) == 1u && Load(slot.arguments[2]) == 1u, "argument buffer writer warmup did not write expected arguments");
}

void RunSmallBelowDefaultThreshold(Slot& slot) {
    ScopedEnvironment defaultThreshold("APS5_COLD_INDIRECT_CHECK_WORDS", nullptr);
    WarmArgumentBufferWriter(slot);

    const Shape aheadEmpty{"small cold empty GPU indirect with look-ahead", {0u, 1u, 1u}, {2u, 1u, 1u}};
    Reset(slot);
    std::vector<std::uint32_t> aheadWords;
    Program(aheadWords, ArgumentBufferWriterCode.data(), {1u, 1u, 1u}, {Low(slot.argumentsDescriptor.data()), High(slot.argumentsDescriptor.data()), aheadEmpty.threads[0], aheadEmpty.threads[1], aheadEmpty.threads[2]});
    aheadWords.insert(aheadWords.end(), {0xc0031500u, 1, 1, 1, GroupCounts});
    Program(aheadWords, CounterCode.data(), aheadEmpty.group, {Low(slot.counterDescriptor.data()), High(slot.counterDescriptor.data())});
    aheadWords.insert(aheadWords.end(), {0xc0021102u, 1u, Low(slot.arguments.data()), High(slot.arguments.data())});
    aheadWords.insert(aheadWords.end(), {0xc0011600u, 0u, ThreadDimensions});
    aheadWords.insert(aheadWords.end(), {0xc0033700u, 0x00100200u, Low(&slot.done), High(&slot.done), 1u});
    const auto beforeAheadPipelines = AgcDriver::VulkanDevice::ComputePipelineCounts();
    const auto beforeAheadCold = AgcDriver::VulkanDevice::ColdIndirectCounts();
    const auto beforeAdopted = AgcDriverDispatchesAdoptedAhead_nid_postfix();
    {
        std::unique_lock gpuLock(AgcDriver::GuestMemory::GpuMutex());
        Packet packet{aheadWords.data(), static_cast<std::uint32_t>(aheadWords.size()), 0, {}};
        Require(sceAgcDriverSubmitAcb(Compute, &packet) == 0, "small cold look-ahead submit failed");
        const auto start = std::chrono::steady_clock::now();
        while (AgcDriver::VulkanDevice::ComputePipelineCounts().ahead == beforeAheadPipelines.ahead) {
            Require(std::chrono::steady_clock::now() - start < std::chrono::seconds(10), "small cold indirect dispatch below threshold did not prebuild its compute pipeline ahead");
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        Require(Load(slot.done) == 0, "small cold look-ahead submission finished while another thread held the GPU mutex");
    }
    AgcDriverWaitIdle_nid_postfix();
    Check(slot, aheadEmpty, aheadEmpty.name, ThreadDimensions);
    const auto afterAheadPipelines = AgcDriver::VulkanDevice::ComputePipelineCounts();
    const auto afterAheadCold = AgcDriver::VulkanDevice::ColdIndirectCounts();
    const auto adopted = AgcDriverDispatchesAdoptedAhead_nid_postfix() - beforeAdopted;
    Require(afterAheadPipelines.created - beforeAheadPipelines.created == 1u && afterAheadPipelines.ahead - beforeAheadPipelines.ahead == 1u, "small cold indirect look-ahead created " + std::to_string(afterAheadPipelines.created - beforeAheadPipelines.created) + " pipelines (" + std::to_string(afterAheadPipelines.ahead - beforeAheadPipelines.ahead) + " ahead), expected 1 ahead");
    Require(afterAheadCold.checked == beforeAheadCold.checked, "small cold indirect look-ahead ran " + std::to_string(afterAheadCold.checked - beforeAheadCold.checked) + " cold indirect checks below threshold");
    Require(adopted == 2u, "small cold indirect look-ahead adopted " + std::to_string(adopted) + " dispatches, expected 2");

    const auto beforeSmallPipelines = AgcDriver::VulkanDevice::ComputePipelineCounts().created;
    const auto beforeSmallCold = AgcDriver::VulkanDevice::ColdIndirectCounts();
    RunSubmitted(slot, Shape{"small cold empty GPU indirect below threshold", {0u, 1u, 1u}, {16u, 1u, 1u}}, true, ThreadDimensions, {0xffffffffu, 0xffffffffu, 0xffffffffu});
    const auto smallEmptyCreated = AgcDriver::VulkanDevice::ComputePipelineCounts().created - beforeSmallPipelines;
    const auto afterSmallEmptyCold = AgcDriver::VulkanDevice::ColdIndirectCounts();
    Require(smallEmptyCreated == 1u, "small cold empty GPU indirect below threshold created " + std::to_string(smallEmptyCreated) + " compute pipelines, expected 1");
    Require(afterSmallEmptyCold.checked == beforeSmallCold.checked && afterSmallEmptyCold.emptySkipped == beforeSmallCold.emptySkipped, "small cold empty GPU indirect below threshold ran the cold indirect check");

    RunSubmitted(slot, Shape{"small warm non-empty GPU indirect below threshold", {3u, 1u, 1u}, {16u, 1u, 1u}}, true, ThreadDimensions, {0u, 0u, 0u});
    Require(AgcDriver::VulkanDevice::ComputePipelineCounts().created - beforeSmallPipelines == 1u, "small warm non-empty GPU indirect below threshold created a second compute pipeline");
    std::cout << "small cold GPU indirect below default threshold: passed\n";
}

ShaderRecompiler::RecompileResult Recompile(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, std::span<const std::uint32_t> userData, std::span<const ShaderRecompiler::MemoryRegion> memory, std::array<std::uint32_t, 3> group, std::array<std::uint32_t, 3> partialThreads, std::uint32_t pushBytes) {
    const ShaderRecompiler::ShaderComputeStageInfo compute{group, 0, {false, false, false}, false, 1, partialThreads};
    ShaderRecompiler::RecompileRequest request{
        {ShaderRecompiler::ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.ComputeTarget(32),
        {0, 0, 0, pushBytes}
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

void RunCpuFallback(Slot& slot, const Shape& shape) {
    AgcDriverShutdown_nid_postfix();
    Reset(slot);
    const auto device = OpenVulkanTestDevice();
    Require(device != nullptr, "cannot open the CPU fallback test device");
    const std::array<std::uint32_t, 5> producerData{Low(slot.arguments.data()), High(slot.arguments.data()), shape.threads[0], shape.threads[1], shape.threads[2]};
    const std::array<ShaderRecompiler::MemoryRegion, 1> producerMemory{{{reinterpret_cast<std::uintptr_t>(AddressWriterCode.data()), std::as_bytes(std::span(AddressWriterCode))}}};
    const auto producer = Recompile(*device, AddressWriterCode, producerData, producerMemory, {1u, 1u, 1u}, {}, 128u);
    const std::array<std::uint32_t, 2> consumerData{Low(slot.counterDescriptor.data()), High(slot.counterDescriptor.data())};
    const std::array<ShaderRecompiler::MemoryRegion, 2> consumerMemory{{
        {reinterpret_cast<std::uintptr_t>(CounterCode.data()), std::as_bytes(std::span(CounterCode))},
        {reinterpret_cast<std::uintptr_t>(slot.counterDescriptor.data()), std::as_bytes(std::span(slot.counterDescriptor))},
    }};
    const auto consumer = Recompile(*device, CounterCode, consumerData, consumerMemory, shape.group, {~0u, ~0u, ~0u}, 0u);
    const auto preparedProducer = device->PrepareDispatch(producer, {}, 1, reinterpret_cast<std::uintptr_t>(AddressWriterCode.data()));
    const auto preparedConsumer = device->PrepareDispatch(consumer, {}, 0, reinterpret_cast<std::uintptr_t>(CounterCode.data()));
    std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
    auto* recorder = AgcDriver::Graphics::Recorder::Active();
    Require(recorder != nullptr, "the CPU fallback test has no active recorder");
    device->Dispatch(producer, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(AddressWriterCode.data()), preparedProducer);
    const auto labelAddress = reinterpret_cast<std::uintptr_t>(&slot.arguments[2]);
    Require(device->WriteLabelOnGpu(labelAddress, std::as_bytes(std::span(&shape.threads[2], 1)), 4, 1, Compute, false) == 0, "the argument label was not recorded on the GPU");
    const auto outcome = device->DispatchIndirect(consumer, reinterpret_cast<std::uintptr_t>(slot.arguments.data()), {}, reinterpret_cast<std::uintptr_t>(CounterCode.data()), preparedConsumer, nullptr, shape.group);
    Require(outcome.cpuReason == 2, std::string(shape.name) + ": the indirect dispatch did not take the pending-label CPU fallback (reason " + std::to_string(outcome.cpuReason) + ")");
    recorder->Sync();
    AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(slot.counter.data()), sizeof(slot.counter));
    slot.done = 1;
    Check(slot, shape, std::string(shape.name) + ", read on the CPU behind a pending argument label");
}

}

int main() {
    try {
        auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        device.reset();
#ifdef _WIN32
        auto* block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, GuestBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        auto* block = static_cast<std::uint8_t*>(std::aligned_alloc(GuestBytes, GuestBytes));
#endif
        Require(block != nullptr, "cannot allocate guest memory");
        GuestAllocations::Mutation().Add(block, GuestBytes, true, true, true);
        auto* slot = new (block) Slot{};
        const bool gpuThreadDimensions = std::getenv("APS5_NO_GPU_THREAD_DIMENSIONS") == nullptr;
        const bool gpuIndirect = std::getenv("APS5_NO_GPU_INDIRECT") == nullptr;
        if (!gpuThreadDimensions) {
            const auto before = AgcDriver::VulkanDevice::ComputePipelineCounts().created;
            for (std::size_t axis = 0; axis < 3; ++axis) {
                Shape empty{"empty indirect dispatch", {2u, 3u, 4u}, {1u, 1u, 1u}};
                empty.threads[axis] = 0;
                RunSubmitted(*slot, empty, false);
            }
            const auto created = AgcDriver::VulkanDevice::ComputePipelineCounts().created - before;
            Require(created == 0, "CPU-resolved empty indirect dispatches created " + std::to_string(created) + " compute pipelines");
        }
        for (const auto& shape : Shapes) {
            if (gpuThreadDimensions) RunSubmitted(*slot, shape, true);
            RunSubmitted(*slot, shape, false);
            std::cout << shape.name << ": passed\n";
        }
        if (gpuThreadDimensions) {
            if (gpuIndirect) {
                WarmAddressWriter(*slot);
                RunSmallBelowDefaultThreshold(*slot);
                ScopedEnvironment zeroThreshold("APS5_COLD_INDIRECT_CHECK_WORDS", "0");
                {
                    const Shape heldBack{"cold empty GPU indirect held back at zero threshold", {0u, 1u, 1u}, {12u, 1u, 1u}};
                    Reset(*slot);
                    std::vector<std::uint32_t> heldWords;
                    Program(heldWords, ArgumentBufferWriterCode.data(), {1u, 1u, 1u}, {Low(slot->argumentsDescriptor.data()), High(slot->argumentsDescriptor.data()), heldBack.threads[0], heldBack.threads[1], heldBack.threads[2]});
                    heldWords.insert(heldWords.end(), {0xc0031500u, 1, 1, 1, GroupCounts});
                    Program(heldWords, CounterCode.data(), heldBack.group, {Low(slot->counterDescriptor.data()), High(slot->counterDescriptor.data())});
                    heldWords.insert(heldWords.end(), {0xc0021102u, 1u, Low(slot->arguments.data()), High(slot->arguments.data())});
                    heldWords.insert(heldWords.end(), {0xc0011600u, 0u, ThreadDimensions});
                    heldWords.insert(heldWords.end(), {0xc0033700u, 0x00100200u, Low(&slot->done), High(&slot->done), 1u});
                    const auto beforeHeldPipelines = AgcDriver::VulkanDevice::ComputePipelineCounts();
                    const auto beforeHeldCold = AgcDriver::VulkanDevice::ColdIndirectCounts();
                    Packet heldPacket{heldWords.data(), static_cast<std::uint32_t>(heldWords.size()), 0, {}};
                    Require(sceAgcDriverSubmitAcb(Compute, &heldPacket) == 0, "zero-threshold look-ahead submit failed");
                    AgcDriverWaitIdle_nid_postfix();
                    Check(*slot, heldBack, heldBack.name, ThreadDimensions);
                    const auto afterHeldPipelines = AgcDriver::VulkanDevice::ComputePipelineCounts();
                    const auto afterHeldCold = AgcDriver::VulkanDevice::ColdIndirectCounts();
                    Require(afterHeldPipelines.created == beforeHeldPipelines.created && afterHeldPipelines.ahead == beforeHeldPipelines.ahead, "zero-threshold empty GPU indirect built a compute pipeline ahead");
                    Require(afterHeldCold.checked - beforeHeldCold.checked == 1u && afterHeldCold.emptySkipped - beforeHeldCold.emptySkipped == 1u, "zero-threshold empty GPU indirect did not skip at the cold check");
                }
                for (const auto initiator : {GroupCounts, ThreadDimensions}) {
                    const std::string mode = (initiator & 0x20u) != 0 ? "thread dimensions" : "group counts";
                    const auto beforeEmptyPipelines = AgcDriver::VulkanDevice::ComputePipelineCounts().created;
                    const auto beforeEmptyCold = AgcDriver::VulkanDevice::ColdIndirectCounts();
                    for (std::size_t axis = 0; axis < 3; ++axis) {
                        Shape empty{"cold empty GPU indirect", {1u, 1u, 1u}, {1u, 1u, 1u}};
                        empty.threads[axis] = 0;
                        RunSubmitted(*slot, empty, true, initiator, {0xffffffffu, 0xffffffffu, 0xffffffffu});
                    }
                    const auto emptyCreated = AgcDriver::VulkanDevice::ComputePipelineCounts().created - beforeEmptyPipelines;
                    const auto afterEmptyCold = AgcDriver::VulkanDevice::ColdIndirectCounts();
                    Require(emptyCreated == 0, "cold empty GPU indirect (" + mode + ") created " + std::to_string(emptyCreated) + " compute pipelines");
                    Require(afterEmptyCold.checked - beforeEmptyCold.checked == 3u, "cold empty GPU indirect (" + mode + ") checked " + std::to_string(afterEmptyCold.checked - beforeEmptyCold.checked) + " times, expected 3");
                    Require(afterEmptyCold.emptySkipped - beforeEmptyCold.emptySkipped == 3u, "cold empty GPU indirect (" + mode + ") skipped " + std::to_string(afterEmptyCold.emptySkipped - beforeEmptyCold.emptySkipped) + " times, expected 3");
                    Require(afterEmptyCold.nonEmpty == beforeEmptyCold.nonEmpty && afterEmptyCold.unreadable == beforeEmptyCold.unreadable, "cold empty GPU indirect (" + mode + ") had unexpected non-empty or unreadable outcomes");

                    const auto beforeNonEmptyPipelines = AgcDriver::VulkanDevice::ComputePipelineCounts().created;
                    const auto beforeNonEmptyCold = AgcDriver::VulkanDevice::ColdIndirectCounts();
                    RunSubmitted(*slot, Shape{"cold non-empty GPU indirect", {1u, 1u, 1u}, {1u, 1u, 1u}}, true, initiator, {0u, 0u, 0u});
                    const auto nonEmptyCreated = AgcDriver::VulkanDevice::ComputePipelineCounts().created - beforeNonEmptyPipelines;
                    const auto afterNonEmptyCold = AgcDriver::VulkanDevice::ColdIndirectCounts();
                    Require(nonEmptyCreated == 1u, "cold non-empty GPU indirect (" + mode + ") created " + std::to_string(nonEmptyCreated) + " compute pipelines, expected 1");
                    Require(afterNonEmptyCold.checked - beforeNonEmptyCold.checked == 1u, "cold non-empty GPU indirect (" + mode + ") checked " + std::to_string(afterNonEmptyCold.checked - beforeNonEmptyCold.checked) + " times, expected 1");
                    Require(afterNonEmptyCold.nonEmpty - beforeNonEmptyCold.nonEmpty == 1u, "cold non-empty GPU indirect (" + mode + ") nonEmpty count did not increment");
                    Require(afterNonEmptyCold.emptySkipped == beforeNonEmptyCold.emptySkipped && afterNonEmptyCold.unreadable == beforeNonEmptyCold.unreadable, "cold non-empty GPU indirect (" + mode + ") had unexpected skip or unreadable outcome");

                    const auto beforeWarmPipelines = AgcDriver::VulkanDevice::ComputePipelineCounts().created;
                    const auto beforeWarmCold = AgcDriver::VulkanDevice::ColdIndirectCounts();
                    RunSubmitted(*slot, Shape{"warm empty GPU indirect", {0u, 1u, 1u}, {1u, 1u, 1u}}, true, initiator, {0xffffffffu, 0xffffffffu, 0xffffffffu});
                    RunSubmitted(*slot, Shape{"warm non-empty GPU indirect", {2u, 1u, 1u}, {1u, 1u, 1u}}, true, initiator, {0u, 0u, 0u});
                    const auto warmCreated = AgcDriver::VulkanDevice::ComputePipelineCounts().created - beforeWarmPipelines;
                    const auto afterWarmCold = AgcDriver::VulkanDevice::ColdIndirectCounts();
                    Require(warmCreated == 0u, "warm GPU indirect (" + mode + ") created " + std::to_string(warmCreated) + " compute pipelines, expected 0");
                    Require(afterWarmCold.checked == beforeWarmCold.checked, "warm GPU indirect (" + mode + ") ran " + std::to_string(afterWarmCold.checked - beforeWarmCold.checked) + " cold checks, expected 0");
                    std::cout << "cold/warm GPU indirect (" << mode << "): passed\n";
                }
            }
            for (const auto& shape : Shapes) {
                RunCpuFallback(*slot, shape);
                std::cout << shape.name << ", CPU fallback: passed\n";
            }
        } else {
            auto* leading = new (block + sizeof(Slot)) Slot{};
            RunEmptyAhead(*leading, *slot, false);
            RunEmptyAhead(*leading, *slot, true);
            std::cout << "indirect look-ahead with stable and changing empty arguments: passed\n";
        }
        std::cout << "indirect thread dimension tests passed\n";
        AgcDriverShutdown_nid_postfix();
        return 0;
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
