#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ResidentMirror.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#ifdef __APPLE__
#include <mach/mach.h>
#include <mach/mach_vm.h>
#endif
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

namespace Graphics {

struct GuestBufferReadbackTestAccess {
    static void AddReadback(GuestBufferMemory& memory, std::uint64_t start, std::shared_ptr<Buffer> buffer) {
        memory.heapReadbacks.emplace_back(start, std::move(buffer));
    }
    static std::size_t ReadbackCount(const GuestBufferMemory& memory) { return memory.heapReadbacks.size(); }
};

}

}

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 64;
constexpr std::uint64_t Block = 65536;
constexpr std::uint64_t HeapBytes = 8u << 20u;
constexpr std::uint64_t JoinedBytes = 16u << 20u;
constexpr std::uint64_t ThreadStride = 16384;
constexpr std::uint64_t StoreBlock = 3 * Block;
constexpr std::uint32_t LateThread = 5;
constexpr std::uint64_t ZeroedBlock = 2 * Block;

alignas(256) constexpr std::array<std::uint32_t, 10> Code{
    0x3404008e, 0xdc388000, 0x04000002, 0x34060082, 0xbf8c3f70, 0xe0701000, 0x80010403, 0xe0701000, 0x80020303, 0xbf810000,
};

constexpr std::uint32_t ImageSide = 256;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t TileR64KBX = 0x1b;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t Stored = 0x12345678u;
constexpr std::uint64_t UnreadBlock = 16 * Block;

alignas(256) constexpr std::array<std::uint32_t, 7> StoreCode{
    0x7e040300, 0x7e060280, 0x7e0202ff, Stored, 0xf0200108, 0x00020102, 0xbf810000,
};
// The same image store with a float texel, so a draw reads it back as a colour: 0.25 and 1.0.
constexpr std::uint32_t QuarterFloat = 0x3e800000u;
constexpr std::uint32_t OneFloat = 0x3f800000u;
alignas(256) constexpr std::array<std::uint32_t, 7> StoreQuarterCode{
    0x7e040300, 0x7e060280, 0x7e0202ff, QuarterFloat, 0xf0200108, 0x00020102, 0xbf810000,
};
alignas(256) constexpr std::array<std::uint32_t, 7> StoreOneCode{
    0x7e040300, 0x7e060280, 0x7e0202ff, OneFloat, 0xf0200108, 0x00020102, 0xbf810000,
};
alignas(256) constexpr std::array<std::uint32_t, 7> CopyCode{0x34060082, 0xe0301000, 0x80000403, 0xbf8c3f70, 0xe0701000, 0x80010403, 0xbf810000};

alignas(256) constexpr std::array<std::uint8_t, 256> FixedImageConstants = [] {
    std::array<std::uint8_t, 256> bytes{};
    for (std::size_t index = 0; index < bytes.size(); ++index) bytes[index] = static_cast<std::uint8_t>(index ^ 0x5cu);
    return bytes;
}();

class OutputBlock {
public:
    OutputBlock() {
#ifdef _WIN32
        block = static_cast<std::uint32_t*>(VirtualAlloc(nullptr, Block, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint32_t*>(std::aligned_alloc(Block, Block));
#endif
        Require(block != nullptr, "resident heap mirror: cannot allocate the output block");
        GuestAllocations::Mutation().Add(block, Block, true, true, true);
    }

    ~OutputBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        VirtualFree(block, 0, MEM_RELEASE);
#else
        std::free(block);
#endif
    }

    OutputBlock(const OutputBlock&) = delete;
    OutputBlock& operator=(const OutputBlock&) = delete;

    std::uint32_t* Data() const { return block; }

private:
    std::uint32_t* block = nullptr;
};

class GuestHeap {
public:
    explicit GuestHeap(bool writable, std::uint64_t ranges = 1, std::uint64_t rangeBytes = HeapBytes, void* at = nullptr, std::uint64_t commitBytes = 0) : ranges(ranges), rangeBytes(rangeBytes) {
        const auto bytes = rangeBytes * ranges;
        const auto commit = commitBytes == 0 ? bytes : commitBytes;
#ifdef _WIN32
        raw = at == nullptr ? GuestArena::GuestArenaAllocate_nid_postfix(bytes, Block)
                            : GuestArena::GuestArenaAllocateAtOrAbove_nid_postfix(reinterpret_cast<std::uintptr_t>(at), bytes, Block);
        Require(raw != nullptr && (at == nullptr || raw == at), "resident heap mirror: cannot allocate the guest heap");
        GuestArena::GuestArenaCommit_nid_postfix(raw, commit, PAGE_READWRITE, commitBytes == 0 ? bytes : Block);
        base = static_cast<std::uint8_t*>(raw);
#else
#ifdef __APPLE__
        mach_vm_address_t address = reinterpret_cast<mach_vm_address_t>(at);
        raw = at == nullptr ? mmap(nullptr, bytes + Block, commitBytes == 0 ? (PROT_READ | PROT_WRITE) : PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0)
                            : (mach_vm_allocate(mach_task_self(), &address, bytes + Block, VM_FLAGS_FIXED) == KERN_SUCCESS ? reinterpret_cast<void*>(address) : MAP_FAILED);
#else
        raw = mmap(at, bytes + Block, commitBytes == 0 ? (PROT_READ | PROT_WRITE) : PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | (at != nullptr ? MAP_FIXED_NOREPLACE : 0), -1, 0);
#endif
        Require(raw != MAP_FAILED && (at == nullptr || raw == at), "resident heap mirror: cannot map the guest heap");
        base = reinterpret_cast<std::uint8_t*>((reinterpret_cast<std::uintptr_t>(raw) + Block - 1) / Block * Block);
        if (commitBytes != 0) Require(mprotect(base, commit, PROT_READ | PROT_WRITE) == 0, "resident heap mirror: cannot commit the sparse guest heap");
#endif
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(base, bytes);
        GuestAllocations::Mutation mutation;
        for (std::uint64_t range = 0; range < ranges; ++range) mutation.Add(base + range * rangeBytes, rangeBytes, true, writable, true);
    }

    ~GuestHeap() {
        Unregister();
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(base, rangeBytes * ranges);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(raw, rangeBytes * ranges);
        GuestArena::GuestArenaRelease_nid_postfix(raw, rangeBytes * ranges);
#else
        munmap(raw, rangeBytes * ranges + Block);
#endif
    }

    GuestHeap(const GuestHeap&) = delete;
    GuestHeap& operator=(const GuestHeap&) = delete;

    std::uint8_t* Data() const { return base; }
    void* Raw() const { return raw; }
    std::uint64_t Address() const { return reinterpret_cast<std::uintptr_t>(base); }

    void Store(std::uint64_t offset, std::uint32_t value) const { std::memcpy(base + offset, &value, sizeof(value)); }

    void Register(bool writable) {
        if (registered) {
            SetWritable(writable);
            return;
        }
        GuestAllocations::Mutation mutation;
        for (std::uint64_t range = 0; range < ranges; ++range) mutation.Add(base + range * rangeBytes, rangeBytes, true, writable, true);
        registered = true;
    }

    void Unregister() {
        if (!registered) return;
        GuestAllocations::Mutation mutation;
        for (std::uint64_t range = 0; range < ranges; ++range) mutation.Remove(base + range * rangeBytes);
        registered = false;
    }

    void SetWritable(bool writable) const {
        GuestAllocations::Mutation mutation;
        for (std::uint64_t range = 0; range < ranges; ++range) {
            mutation.Remove(base + range * rangeBytes);
            mutation.Add(base + range * rangeBytes, rangeBytes, true, writable, true);
        }
    }

    std::uint32_t Load(std::uint64_t offset) const {
        std::uint32_t value = 0;
        std::memcpy(&value, base + offset, sizeof(value));
        return value;
    }

private:
    std::uint64_t ranges = 1;
    std::uint64_t rangeBytes = HeapBytes;
    void* raw = nullptr;
    std::uint8_t* base = nullptr;
    bool registered = true;
};

struct ImportBudget {
    explicit ImportBudget(std::uint64_t bytes) { AgcDriver::Graphics::SetHostImportBudget(bytes); }
    ~ImportBudget() { AgcDriver::Graphics::SetHostImportBudget(0); }
    ImportBudget(const ImportBudget&) = delete;
    ImportBudget& operator=(const ImportBudget&) = delete;
};

std::array<std::uint32_t, 4> BufferDescriptor(std::uint64_t address, std::uint32_t bytes) {
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::string Hex(std::uint64_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llx", static_cast<unsigned long long>(value));
    return text;
}

std::uint32_t Pattern(std::uint32_t thread) {
    return 0x5a000000u + thread * 0x00010203u + 1u;
}

void Run(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const std::vector<std::uint32_t>& userData, bool wait = true) {
    const std::array<ShaderRecompiler::MemoryRegion, 1> regions{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, regions},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    if (wait) device.WaitIdle();
}

void Dispatch(AgcDriver::VulkanDevice& device, std::uint64_t read, std::uint64_t written, const OutputBlock& output, bool wait = true) {
    std::fill(output.Data(), output.Data() + Threads, 0xdeadbeefu);
    std::vector<std::uint32_t> userData(12, 0u);
    userData[0] = static_cast<std::uint32_t>(read);
    userData[1] = static_cast<std::uint32_t>(read >> 32u);
    const auto out = BufferDescriptor(reinterpret_cast<std::uintptr_t>(output.Data()), static_cast<std::uint32_t>(Threads * sizeof(std::uint32_t)));
    const auto store = BufferDescriptor(written + StoreBlock, static_cast<std::uint32_t>(Threads * sizeof(std::uint32_t)));
    std::copy(out.begin(), out.end(), userData.begin() + 4);
    std::copy(store.begin(), store.end(), userData.begin() + 8);
    Run(device, Code, userData, wait);
}

void Dispatch(AgcDriver::VulkanDevice& device, const GuestHeap& read, const GuestHeap& written, const OutputBlock& output, bool wait = true) {
    Dispatch(device, read.Address(), written.Address(), output, wait);
}

void Copy(AgcDriver::VulkanDevice& device, std::uint64_t source, const OutputBlock& output) {
    std::fill(output.Data(), output.Data() + Threads, 0xdeadbeefu);
    std::vector<std::uint32_t> userData(8, 0u);
    const auto in = BufferDescriptor(source, static_cast<std::uint32_t>(Threads * sizeof(std::uint32_t)));
    const auto out = BufferDescriptor(reinterpret_cast<std::uintptr_t>(output.Data()), static_cast<std::uint32_t>(Threads * sizeof(std::uint32_t)));
    std::copy(in.begin(), in.end(), userData.begin());
    std::copy(out.begin(), out.end(), userData.begin() + 4);
    Run(device, CopyCode, userData);
}

void StoreImage(AgcDriver::VulkanDevice& device, std::uint64_t address, std::uint64_t keys = 0, std::span<const std::uint32_t> code = StoreCode, std::uint32_t side = ImageSide) {
    std::vector<std::uint32_t> userData(16, 0u);
    userData[8] = static_cast<std::uint32_t>(address >> 8u);
    userData[9] = static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32UInt << 20u) | (((side - 1u) & 3u) << 30u);
    userData[10] = ((side - 1u) >> 2u) | ((side - 1u) << 14u);
    userData[11] = 0xfacu | (TileR64KBX << 20u) | (Type2D << 28u);
    if (keys != 0) {
        userData[14] = (1u << 20u) | (1u << 21u) | (static_cast<std::uint32_t>((keys >> 8u) & 0xffu) << 24u);
        userData[15] = static_cast<std::uint32_t>(keys >> 16u);
    }
    Run(device, code, userData);
}

void CheckReads(const OutputBlock& output, const std::string& step, bool late) {
    for (std::uint32_t thread = 0; thread < Threads; ++thread) {
        const auto expected = thread * ThreadStride < Block ? Pattern(thread) : late && thread == LateThread ? Pattern(thread) : 0u;
        Require(output.Data()[thread] == expected, "resident heap mirror: " + step + ": thread " + std::to_string(thread) + " read " + Hex(output.Data()[thread]) + " at heap offset " + Hex(thread * ThreadStride) + ", expected " + Hex(expected));
    }
}

void CheckStores(const GuestHeap& written, const std::string& step) {
    for (std::uint32_t thread = 0; thread < Threads; ++thread) {
        const auto value = written.Load(StoreBlock + thread * sizeof(std::uint32_t));
        Require(value == thread * 4u, "resident heap mirror: " + step + ": the GPU store of thread " + std::to_string(thread) + " into a never-written heap block reached the guest as " + Hex(value) + ", expected " + Hex(thread * 4u));
    }
}

void CheckHeld(std::uint64_t before, std::uint64_t written, const std::string& step) {
    const auto held = AgcDriver::Graphics::MirrorCounters().heapBytes - before;
    Require(held == written, "resident heap mirror: " + step + ": the heap mirrors of two " + std::to_string(HeapBytes >> 10u) + " KiB heaps hold " + std::to_string(held >> 10u) + " KiB of device memory; the guest and the GPU wrote " + std::to_string(written >> 10u) + " KiB of them");
}

struct TransferRecording {
    TransferRecording() { AgcDriver::PerformanceTrace::SetOverlayTotals(true); }
    ~TransferRecording() { AgcDriver::PerformanceTrace::SetOverlayTotals(false); }
    TransferRecording(const TransferRecording&) = delete;
    TransferRecording& operator=(const TransferRecording&) = delete;
};

void CheckResidentBytes(const AgcDriver::TransferBytes& before, std::uint64_t expected, const std::string& step) {
#ifndef _WIN32
    expected = 0;
#endif
    const auto index = static_cast<std::size_t>(AgcDriver::TransferReason::ResidentMirror);
    const auto counted = AgcDriver::PerformanceTrace::TransferredBytes()[index] - before[index];
    Require(counted == expected, "resident heap mirror: " + step + ": resident_mirror counted " + std::to_string(counted) + " bytes, expected " + std::to_string(expected) + " (each refreshed block once, when it reaches the device)");
}

void ResidentTests(AgcDriver::VulkanDevice& device) {
    const TransferRecording recording;
    GuestHeap read(false);
    GuestHeap written(true);
    const OutputBlock output;
    for (std::uint32_t thread = 0; thread * ThreadStride < Block; ++thread) read.Store(thread * ThreadStride, Pattern(thread));
    written.Store(16, 0x77u);
    const ImportBudget budget(AgcDriver::Graphics::HostImportLiveBytes() + Block);
    const auto before = AgcDriver::Graphics::MirrorCounters();
    auto transfers = AgcDriver::PerformanceTrace::TransferredBytes();
    Dispatch(device, read, written, output);
    CheckResidentBytes(transfers, 3 * Block, "first dispatch");
    const auto made = AgcDriver::Graphics::MirrorCounters();
    Require(made.heapMirrors == before.heapMirrors + 2, "resident heap mirror: the two heaps were not heap mirrored (" + std::to_string(made.heapMirrors - before.heapMirrors) + " mirrors made)");
    CheckHeld(before.heapBytes, 3 * Block, "first dispatch");
    CheckReads(output, "first dispatch", false);
    CheckStores(written, "first dispatch");
    Require(written.Load(16) == 0x77u, "resident heap mirror: the written heap's guest bytes changed");
    read.Store(LateThread * ThreadStride, Pattern(LateThread));
    std::memset(read.Data() + ZeroedBlock, 0, Block);
    transfers = AgcDriver::PerformanceTrace::TransferredBytes();
    Dispatch(device, read, written, output);
    CheckResidentBytes(transfers, Block, "after a guest write into a never-written block and zeros written into another");
    CheckHeld(before.heapBytes, 4 * Block, "after a guest write into a never-written block and zeros written into another");
    CheckReads(output, "after a guest write into a never-written block", true);
    const auto steady = AgcDriver::Graphics::MirrorCounters();
    transfers = AgcDriver::PerformanceTrace::TransferredBytes();
    Dispatch(device, read, written, output);
    CheckResidentBytes(transfers, 0, "unchanged dispatch");
    const auto again = AgcDriver::Graphics::MirrorCounters();
    Require(again.rebuilds == steady.rebuilds && again.heapBytes == steady.heapBytes, "resident heap mirror: an unchanged dispatch rebuilt or grew the heap mirrors");
    CheckReads(output, "unchanged dispatch", true);
    CheckStores(written, "unchanged dispatch");
    const auto settled = AgcDriver::Graphics::MirrorCounters();
    AgcDriver::GuestMemory::MarkWritten(read.Address() + 8, 16);
    transfers = AgcDriver::PerformanceTrace::TransferredBytes();
    Dispatch(device, read, written, output);
    CheckResidentBytes(transfers, 0, "a stamped block that did not change");
    Require(AgcDriver::Graphics::MirrorCounters().blocksCopied == settled.blocksCopied, "resident heap mirror: a block stamped without a byte change was copied into its mirror again");
    CheckReads(output, "a stamped block that did not change", true);
    CheckStores(written, "a stamped block that did not change");
}

enum class HeapWriteBack { SeparateReadbacks, SharedReadback, DirectRead };

void DeclaredResidentWriteBack(AgcDriver::VulkanDevice& device, HeapWriteBack method) {
    using namespace AgcDriver::Graphics;
    constexpr std::uint64_t window = 128;
    constexpr std::size_t windowBytes = 768;
    constexpr std::uint64_t first = 256;
    constexpr std::size_t firstBytes = 64;
    constexpr std::uint64_t second = 704;
    constexpr std::size_t secondBytes = 32;
    constexpr std::uint32_t initial = 0x11111111u;
    constexpr std::uint32_t firstValue = 0x34567abcu;
    constexpr std::uint32_t secondValue = 0x76543210u;
    constexpr std::uint64_t guestWrite = 512;
    constexpr std::uint64_t undeclaredDeviceWrite = 544;
    constexpr std::uint32_t guestValue = 0xa6a6a6a6u;

    GuestHeap heap(true);
    std::memset(heap.Data(), 0x11, Block);
    const ImportBudget budget(HostImportLiveBytes() + Block);
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
    auto* recorder = Recorder::Active();
    Require(recorder != nullptr && recorder->Device() == context.device,
            "declared resident write-back needs the device recorder");
    GuestBufferMemory memory(context);
    memory.AllowAddressStores();
    memory.AcquireRegistered();
    memory.AddWritable(heap.Address() + first, firstBytes);
    memory.AddWritable(heap.Address() + second, secondBytes);
    memory.Upload(true);
    const auto held = HeapMirrorsWithin(heap.Address(), heap.Address() + HeapBytes);
    Require(held.mirrors == 1 && held.resident != 0, "declared write-back did not use a resident heap mirror");
    Require(memory.HasCopiedWrites(), "declared resident write-back was not deferred");

    std::uint32_t adjustment = 0;
    const auto view = memory.Descriptor(heap.Address() + window, windowBytes, adjustment);
    const auto fill = context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer");
    const auto offset = view.offset + adjustment;
    const auto recordWrites = [&](VkCommandBuffer commands) {
        fill(commands, view.buffer, offset, sizeof(std::uint32_t), 0xb4b4b4b4u);
        fill(commands, view.buffer, offset + first - window, firstBytes, firstValue);
        fill(commands, view.buffer, offset + undeclaredDeviceWrite - window, sizeof(std::uint32_t), 0x6c6c6c6cu);
        fill(commands, view.buffer, offset + second - window, secondBytes, secondValue);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                            VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    };
    std::size_t expectedReadbacks = 0;
    if (method == HeapWriteBack::SeparateReadbacks) {
        recordWrites(recorder->Commands());
        memory.RecordCopyBacks(*recorder);
        expectedReadbacks = 2;
    } else if (method == HeapWriteBack::SharedReadback) {
        const auto commands = recorder->Commands();
        recordWrites(commands);
        auto readback = std::make_shared<Buffer>(context, windowBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        CopyBuffer(context, commands, view.buffer, offset, readback->Handle(), 0, windowBytes);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                            VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        GuestBufferReadbackTestAccess::AddReadback(memory, heap.Address() + window, std::move(readback));
        expectedReadbacks = 1;
    } else {
        CommandBatch batch(context);
        recordWrites(batch.Handle());
        batch.SubmitAndWait();
    }
    Require(GuestBufferReadbackTestAccess::ReadbackCount(memory) == expectedReadbacks,
            "declared resident write-back did not use the expected readbacks");
    recorder->Sync();
    heap.Store(guestWrite, guestValue);
    memory.WriteBack();

    for (auto at = window - sizeof(std::uint32_t); at <= window + windowBytes; at += sizeof(std::uint32_t)) {
        auto expected = initial;
        if (at >= first && at < first + firstBytes) expected = firstValue;
        else if (at >= second && at < second + secondBytes) expected = secondValue;
        else if (at == guestWrite) expected = guestValue;
        const auto actual = heap.Load(at);
        Require(actual == expected, "declared resident write-back at +" + Hex(at)
                + " held " + Hex(actual) + " instead of " + Hex(expected)
                + " with " + std::to_string(expectedReadbacks) + " recorded readbacks");
    }
    std::cout << "declared resident write-back verified with " << expectedReadbacks << " recorded readbacks\n";
}

void DiscardedBatchTests(AgcDriver::VulkanDevice& device) {
    GuestHeap read(false);
    GuestHeap written(true);
    const OutputBlock output;
    for (std::uint32_t thread = 0; thread * ThreadStride < Block; ++thread) read.Store(thread * ThreadStride, Pattern(thread));
    const ImportBudget budget(AgcDriver::Graphics::HostImportLiveBytes() + Block);
    Dispatch(device, read, written, output);
    CheckReads(output, "before the discarded batch", false);
    Require(AgcDriver::Graphics::HeapMirrorsWithin(read.Address(), read.Address() + HeapBytes).resident != 0, "resident heap mirror: discarded batch: the read heap has no resident mirror");
    constexpr std::uint32_t Rewritten = 0x13572468u;
    read.Store(0, Rewritten);
    AgcDriver::Graphics::Recorder::FailNextSubmitsForTest(1u);
    Dispatch(device, read, written, output, false);
    bool discarded = false;
    try {
        device.WaitIdle();
    } catch (const std::exception& error) {
        discarded = std::string(error.what()).find("injected failure") != std::string::npos;
    }
    AgcDriver::Graphics::Recorder::FailNextSubmitsForTest(0u);
    Require(discarded, "resident heap mirror: discarded batch: the batch was not discarded");
    Dispatch(device, read, written, output);
    Require(output.Data()[0] == Rewritten, "resident heap mirror: after a discarded batch: thread 0 read " + Hex(output.Data()[0]) + " at heap offset 0x0, expected " + Hex(Rewritten));
}

void StagingChunkTests(AgcDriver::VulkanDevice& device) {
    constexpr std::uint64_t LargeBytes = 48u << 20u;
    constexpr std::uint64_t ChunkBoundary = 32u << 20u;
    constexpr std::uint64_t First = ChunkBoundary - Threads / 2 * ThreadStride;
    GuestHeap read(false, 1, LargeBytes);
    GuestHeap written(true);
    const OutputBlock output;
    for (std::uint64_t block = 0; block < LargeBytes; block += Block) read.Store(block + 8, 0x11u);
    for (std::uint32_t thread = 0; thread < Threads; ++thread) read.Store(First + thread * ThreadStride, Pattern(thread));
    const ImportBudget budget(AgcDriver::Graphics::HostImportLiveBytes() + Block);
    const auto before = AgcDriver::Graphics::MirrorCounters();
    Dispatch(device, read.Address() + First, written.Address(), output);
    const auto made = AgcDriver::Graphics::MirrorCounters();
    Require(made.heapBytes - before.heapBytes > First + Threads * ThreadStride, "resident heap mirror: a " + std::to_string(LargeBytes >> 20u) + " MiB heap mirror does not reach past the read range (" + std::to_string((made.heapBytes - before.heapBytes) >> 10u) + " KiB held)");
    for (std::uint32_t thread = 0; thread < Threads; ++thread) {
        Require(output.Data()[thread] == Pattern(thread), "resident heap mirror: an upload split into staging chunks: thread " + std::to_string(thread) + " read " + Hex(output.Data()[thread]) + " at heap offset " + Hex(First + thread * ThreadStride) + ", expected " + Hex(Pattern(thread)));
    }
}

struct DeviceHeapFull {
    DeviceHeapFull() { AgcDriver::Graphics::SetDeviceHeapFullForTests(true); }
    ~DeviceHeapFull() { AgcDriver::Graphics::SetDeviceHeapFullForTests(false); }
    DeviceHeapFull(const DeviceHeapFull&) = delete;
    DeviceHeapFull& operator=(const DeviceHeapFull&) = delete;
};

void FullDeviceHeapTests(AgcDriver::VulkanDevice& device) {
    constexpr std::uint64_t FilledBlocks = 300;
    GuestHeap read(false, 1, JoinedBytes * 2);
    GuestHeap written(true);
    const OutputBlock output;
    for (std::uint64_t block = 1; block < FilledBlocks; ++block) read.Store(block * Block + 8, 0x11u);
    for (std::uint32_t thread = 0; thread * ThreadStride < Block; ++thread) read.Store(thread * ThreadStride, Pattern(thread));
    const ImportBudget budget(AgcDriver::Graphics::HostImportLiveBytes() + Block);
    const DeviceHeapFull full;
    Dispatch(device, read, written, output);
    const auto held = AgcDriver::Graphics::HeapMirrorsWithin(read.Address(), read.Address() + JoinedBytes * 2);
    Require(held.mirrors == 1 && held.bytes == FilledBlocks * Block, "resident heap mirror: a device heap reported full refused the new slab of a heap mirror while the heap mirrors held far less than there is to evict (" + std::to_string(held.mirrors) + " mirrors holding " + std::to_string(held.bytes >> 10u) + " KiB, expected 1 holding " + std::to_string((FilledBlocks * Block) >> 10u) + " KiB)");
    CheckReads(output, "a device heap reported full", false);
}

struct HeapMirrorSlabReserve {
    explicit HeapMirrorSlabReserve(std::uint64_t bytes) { AgcDriver::Graphics::SetHeapMirrorSlabReserveForTests(bytes); }
    ~HeapMirrorSlabReserve() { AgcDriver::Graphics::SetHeapMirrorSlabReserveForTests(0); }
    HeapMirrorSlabReserve(const HeapMirrorSlabReserve&) = delete;
    HeapMirrorSlabReserve& operator=(const HeapMirrorSlabReserve&) = delete;
};

void FullDeviceHeapPastReserveTests(AgcDriver::VulkanDevice& device) {
    constexpr std::uint64_t FilledBlocks = 300;
    GuestHeap read(false, 1, JoinedBytes * 2);
    GuestHeap written(true);
    const OutputBlock output;
    for (std::uint64_t block = 1; block < FilledBlocks; ++block) read.Store(block * Block + 8, 0x22u);
    for (std::uint32_t thread = 0; thread * ThreadStride < Block; ++thread) read.Store(thread * ThreadStride, Pattern(thread));
    const ImportBudget budget(AgcDriver::Graphics::HostImportLiveBytes() + Block);
    const HeapMirrorSlabReserve reserve(1);
    const DeviceHeapFull full;
    Dispatch(device, read, written, output);
    const auto held = AgcDriver::Graphics::HeapMirrorsWithin(read.Address(), read.Address() + JoinedBytes * 2);
    Require(held.mirrors == 1 && held.bytes == FilledBlocks * Block, "resident heap mirror: a device heap reported full refused the new slab of a heap mirror while the live slabs were past the refusal gate and the heap mirrors held less than the shrink step (" + std::to_string(held.mirrors) + " mirrors holding " + std::to_string(held.bytes >> 10u) + " KiB, expected 1 holding " + std::to_string((FilledBlocks * Block) >> 10u) + " KiB)");
    CheckReads(output, "a device heap reported full past the slab refusal gate", false);
}

void StagingWaveTests(AgcDriver::VulkanDevice& device, std::uint64_t heldElsewhere) {
    constexpr std::uint64_t Chunk = 32u << 20u;
    constexpr std::uint64_t LargeBytes = 112u << 20u;
    constexpr std::uint64_t First = 3 * Chunk - Threads / 2 * ThreadStride;
    GuestHeap read(false, 1, LargeBytes);
    GuestHeap written(true);
    const OutputBlock output;
    for (std::uint64_t block = 0; block < LargeBytes; block += Block) read.Store(block + 8, 0x11u);
    for (std::uint32_t thread = 0; thread < Threads; ++thread) read.Store(First + thread * ThreadStride, Pattern(thread));
    const ImportBudget budget(AgcDriver::Graphics::HostImportLiveBytes() + Block);
    AgcDriver::Graphics::HoldHeapMirrorStagingForTests(heldElsewhere);
    AgcDriver::Graphics::SetHeapMirrorStagingWaveForTests(Chunk);
    Dispatch(device, read.Address() + First, written.Address(), output);
    const auto peak = AgcDriver::Graphics::HeapMirrorStagingPeak() - heldElsewhere;
    AgcDriver::Graphics::SetHeapMirrorStagingWaveForTests(0);
    AgcDriver::Graphics::HoldHeapMirrorStagingForTests(0);
    for (std::uint32_t thread = 0; thread < Threads; ++thread) {
        Require(output.Data()[thread] == Pattern(thread), "resident heap mirror: an upload split into staging waves: thread " + std::to_string(thread) + " read " + Hex(output.Data()[thread]) + " at heap offset " + Hex(First + thread * ThreadStride) + ", expected " + Hex(Pattern(thread)));
    }
    Require(peak <= Chunk, "resident heap mirror: the upload of a " + std::to_string(LargeBytes >> 20u) + " MiB heap mirror held " + std::to_string(peak >> 20u) + " MiB of staging buffers at once with a wave of " + std::to_string(Chunk >> 20u) + " MiB, beside " + std::to_string(heldElsewhere >> 20u) + " MiB counted as held by another recorder");
}

void StorageImageZeroStoreTests(AgcDriver::VulkanDevice& device) {
    GuestHeap heap(true);
    GuestHeap written(true);
    const OutputBlock output;
    const ImportBudget budget(AgcDriver::Graphics::HostImportLiveBytes() + Block);
    Dispatch(device, heap, written, output);
    StoreImage(device, heap.Address() + UnreadBlock);
    heap.Store(UnreadBlock, 0u);
    std::uint32_t texel = 1u;
    AgcDriver::GuestMemory::Read(heap.Address() + UnreadBlock, std::as_writable_bytes(std::span(&texel, 1)));
    Require(texel == 0u, "resident heap mirror: a CPU store of zero after an image store into a never-written block read " + Hex(texel));
}

constexpr std::uint32_t CpuWord = 0x0c0ffee0u;
constexpr std::uint32_t BlockThread = static_cast<std::uint32_t>(Block / ThreadStride);

std::uint32_t ReadGuest(const GuestHeap& heap, std::uint64_t offset) {
    std::uint32_t texel = 0;
    AgcDriver::GuestMemory::Read(heap.Address() + offset, std::as_writable_bytes(std::span(&texel, 1)));
    return texel;
}

void StorageImageTests(AgcDriver::VulkanDevice& device, bool published, bool copied) {
    using AgcDriver::Graphics::StorageTexture;
    const auto mode = std::string(published ? "published" : "stored") + " storage image: ";
    {
        GuestHeap heap(true);
        GuestHeap written(true);
        std::memset(heap.Data(), 0, HeapBytes);
        const OutputBlock output;
        const ImportBudget budget(AgcDriver::Graphics::HostImportLiveBytes() + Block);
        Dispatch(device, heap, written, output);
        Require(output.Data()[0] == 0u, mode + "the first texel read " + Hex(output.Data()[0]) + " before any image store");
        StoreImage(device, heap.Address());
        const auto before = StorageTexture::MirrorPublishTotals();
        Dispatch(device, heap, written, output);
        Require(output.Data()[0] == Stored, mode + "an address-based read after an image store inside the mirror read " + Hex(output.Data()[0]));
        if (copied && StorageTexture::MirrorPublishEnabled()) {
            const auto index = static_cast<std::size_t>(StorageTexture::MirrorFallback::Copied);
            Require(StorageTexture::MirrorPublishTotals().reasons[index] > before.reasons[index], mode + "a build over a copied heap mirror did not count the copied fallback");
        }
        if (published) {
            Require(heap.Load(0) == 0u, mode + "the address-based build stored the pending image to guest memory (raw guest word " + Hex(heap.Load(0)) + ") instead of publishing it into the heap mirror");
            Require(StorageTexture::AnyPending(), mode + "the address-based build left no storage results pending");
            Require(StorageTexture::MirrorPublishTotals().published > before.published, mode + "the address-based build published nothing into the heap mirror");
            const auto first = StorageTexture::MirrorPublishTotals();
            Dispatch(device, heap, written, output);
            const auto again = StorageTexture::MirrorPublishTotals();
            Require(output.Data()[0] == Stored, mode + "an unchanged second build read " + Hex(output.Data()[0]));
            Require(again.published == first.published && again.skipped > first.skipped, mode + "an unchanged second build published the image again (" + std::to_string(again.published - first.published) + " publishes, " + std::to_string(again.skipped - first.skipped) + " skips)");
            StoreImage(device, heap.Address());
            Dispatch(device, heap, written, output);
            const auto restored = StorageTexture::MirrorPublishTotals();
            Require(output.Data()[0] == Stored && restored.published > again.published, mode + "a build after a second image store did not publish the image again (" + std::to_string(restored.published - again.published) + " publishes, " + std::to_string(restored.skipped - again.skipped) + " skips)");
            heap.Store(Block, CpuWord);
            Dispatch(device, heap, written, output);
            Require(output.Data()[0] == Stored && output.Data()[BlockThread] == CpuWord, mode + "after a CPU write into another block of the image an address-based build read " + Hex(output.Data()[0]) + " and " + Hex(output.Data()[BlockThread]) + ", expected the texel and the CPU word");
        }
        Require(ReadGuest(heap, 0) == Stored, mode + "a CPU read through the hook after the address-based builds read " + Hex(ReadGuest(heap, 0)));
        StoreImage(device, heap.Address() + UnreadBlock);
        Require(ReadGuest(heap, UnreadBlock) == Stored, mode + "a CPU read after an image store inside the mirror read " + Hex(ReadGuest(heap, UnreadBlock)));
    }
    if (!published) return;
    {
        GuestHeap heap(true);
        GuestHeap written(true);
        std::memset(heap.Data(), 0, HeapBytes);
        const OutputBlock output;
        const ImportBudget budget(AgcDriver::Graphics::HostImportLiveBytes() + Block);
        Dispatch(device, heap, written, output);
        StoreImage(device, heap.Address());
        heap.Store(0, CpuWord);
        Dispatch(device, heap, written, output);
        Require(output.Data()[0] == CpuWord, mode + "a CPU write over the pending texel after the image store lost to the image: the address-based build read " + Hex(output.Data()[0]));
        Require(ReadGuest(heap, 0) == CpuWord, mode + "a CPU write over the pending texel lost to the image in guest memory: " + Hex(ReadGuest(heap, 0)));
    }
    {
        GuestHeap heap(true);
        std::memset(heap.Data(), 0, HeapBytes);
        const OutputBlock output;
        const ImportBudget budget(AgcDriver::Graphics::HostImportLiveBytes() + Block);
        Dispatch(device, heap, heap, output);
        StoreImage(device, heap.Address());
        const auto before = StorageTexture::MirrorPublishTotals();
        Dispatch(device, heap, heap, output);
        const auto after = StorageTexture::MirrorPublishTotals();
        const auto writtenReason = static_cast<std::size_t>(StorageTexture::MirrorFallback::Written);
        Require(after.reasons[writtenReason] > before.reasons[writtenReason], mode + "a build writing the image's range of a writable heap mirror did not fall back to storing the image for that reason (" + std::to_string(after.fallbacks - before.fallbacks) + " fallbacks of any reason)");
        Require(output.Data()[0] == Stored && heap.Load(0) == Stored, mode + "the writable-heap fallback read " + Hex(output.Data()[0]) + " and left " + Hex(heap.Load(0)) + " in guest memory, expected the texel in both");
        CheckStores(heap, "writable-heap fallback");
    }
    {
        constexpr std::uint64_t ImageOffset = 4 * Block;
        constexpr std::uint64_t KeysOffset = 8 * Block;
        constexpr std::uint32_t ImageThread = static_cast<std::uint32_t>(ImageOffset / ThreadStride);
        constexpr std::size_t ImageBytes = static_cast<std::size_t>(ImageSide) * ImageSide * sizeof(std::uint32_t);
        GuestHeap heap(true);
        GuestHeap written(true);
        std::memset(heap.Data(), 0, HeapBytes);
        std::memset(heap.Data() + KeysOffset, 0xff, ImageBytes / 256u);
        const OutputBlock output;
        const ImportBudget budget(AgcDriver::Graphics::HostImportLiveBytes() + Block);
        Dispatch(device, heap, written, output);
        StoreImage(device, heap.Address() + ImageOffset, heap.Address() + KeysOffset);
        const auto image = StorageTexture::FindPending(heap.Address() + ImageOffset, ImageBytes);
        Require(image != nullptr && image->Descriptor().dccAddress == heap.Address() + KeysOffset && image->UploadedKeys() == AgcDriver::Graphics::DccKeys::Uncompressed, mode + "the image store with uncompressed DCC keys left no pending DCC image uploaded under uncompressed keys (pending " + std::to_string(image != nullptr) + ", keys at " + Hex(image != nullptr ? image->Descriptor().dccAddress : 0u) + ", key state " + std::to_string(image != nullptr ? static_cast<int>(image->UploadedKeys()) : -1) + ")");
        const auto index = static_cast<std::size_t>(StorageTexture::MirrorFallback::DccKeys);
        const auto before = StorageTexture::MirrorPublishTotals();
        Dispatch(device, heap, written, output);
        const auto after = StorageTexture::MirrorPublishTotals();
        Require(output.Data()[ImageThread] == Stored, mode + "an address-based read after a DCC image store with uncompressed keys read " + Hex(output.Data()[ImageThread]));
        Require(after.published > before.published && after.reasons[index] == before.reasons[index] && heap.Load(ImageOffset) == 0u, mode + "a DCC image whose keys read uncompressed was not published into the heap mirror (" + std::to_string(after.published - before.published) + " publishes, " + std::to_string(after.reasons[index] - before.reasons[index]) + " DCC key fallbacks, raw guest word " + Hex(heap.Load(ImageOffset)) + ")");
        Require(ReadGuest(heap, ImageOffset) == Stored, mode + "a CPU read through the hook after the DCC image publish read " + Hex(ReadGuest(heap, ImageOffset)));
    }
}

void PublishedImageGuestStoreTests(AgcDriver::VulkanDevice& device) {
    const auto name = std::string("CPU store over a published storage image: ");
    GuestHeap heap(true);
    GuestHeap written(true);
    std::memset(heap.Data(), 0, HeapBytes);
    const OutputBlock output;
    const ImportBudget budget(AgcDriver::Graphics::HostImportLiveBytes() + Block);
    Dispatch(device, heap, written, output);
    StoreImage(device, heap.Address());
    Dispatch(device, heap, written, output);
    Require(output.Data()[0] == Stored && heap.Load(0) == 0u, name + "the image was not published into the heap mirror: the build read " + Hex(output.Data()[0]) + ", guest memory holds " + Hex(heap.Load(0)));
    heap.Store(0, 0u);
    Dispatch(device, heap, written, output);
    Require(output.Data()[0] == 0u, name + "the CPU stored the bytes that guest memory still held, and the next build read " + Hex(output.Data()[0]) + ", expected 0x0");
    Dispatch(device, heap, written, output);
    Require(output.Data()[0] == 0u, name + "the second build after the CPU store read " + Hex(output.Data()[0]) + ", expected 0x0");
    Require(ReadGuest(heap, 0) == 0u, name + "the image covered the CPU store in guest memory: " + Hex(ReadGuest(heap, 0)));
}

struct AddressSpaceLimit {
    explicit AddressSpaceLimit(std::uint64_t bytes) { AgcDriver::Graphics::SetResidentAddressSpaceLimit(bytes); }
    ~AddressSpaceLimit() { AgcDriver::Graphics::SetResidentAddressSpaceLimit(0); }
    AddressSpaceLimit(const AddressSpaceLimit&) = delete;
    AddressSpaceLimit& operator=(const AddressSpaceLimit&) = delete;
};

void CopiedTests(AgcDriver::VulkanDevice& device) {
    const AddressSpaceLimit limit(1);
    GuestHeap read(false);
    GuestHeap written(true);
    const OutputBlock output;
    for (std::uint32_t thread = 0; thread * ThreadStride < Block; ++thread) read.Store(thread * ThreadStride, Pattern(thread));
    written.Store(16, 0x77u);
    const ImportBudget budget(AgcDriver::Graphics::HostImportLiveBytes() + Block);
    const auto before = AgcDriver::Graphics::MirrorCounters();
    Dispatch(device, read, written, output);
    const auto made = AgcDriver::Graphics::MirrorCounters();
    Require(made.heapMirrors == before.heapMirrors + 2, "copied heap mirror: the two heaps were not heap mirrored without sparse address space (" + std::to_string(made.heapMirrors - before.heapMirrors) + " mirrors made)");
    Require(made.heapBytes - before.heapBytes == 2 * HeapBytes, "copied heap mirror: two " + std::to_string(HeapBytes >> 10u) + " KiB heaps without sparse address space hold " + std::to_string((made.heapBytes - before.heapBytes) >> 10u) + " KiB, expected whole copies");
    CheckReads(output, "copied, first dispatch", false);
    CheckStores(written, "copied, first dispatch");
    Require(written.Load(16) == 0x77u, "copied heap mirror: the written heap's guest bytes changed");
    read.Store(LateThread * ThreadStride, Pattern(LateThread));
    Dispatch(device, read, written, output);
    CheckReads(output, "copied, after a guest write", true);
    CheckStores(written, "copied, after a guest write");
}

struct ImportWindow {
    explicit ImportWindow(std::uint64_t bytes) { AgcDriver::Graphics::SetHostImportRangeWindow(bytes); }
    ~ImportWindow() { AgcDriver::Graphics::SetHostImportRangeWindow(std::uint64_t{64} << 20u); }
    ImportWindow(const ImportWindow&) = delete;
    ImportWindow& operator=(const ImportWindow&) = delete;
};

void PartialImportTests(AgcDriver::VulkanDevice& device, bool copied, bool readFirst) {
    const AddressSpaceLimit limit(copied ? 1 : 0);
    const ImportWindow window(2 * Block);
    GuestHeap first(!readFirst);
    GuestHeap second(readFirst);
    const auto& read = readFirst ? first : second;
    const auto& written = readFirst ? second : first;
    const OutputBlock output;
    const auto tail = HeapBytes - Block;
    for (std::uint32_t thread = 0; thread * ThreadStride < Block; ++thread) read.Store(thread * ThreadStride, Pattern(thread));
    for (std::uint32_t thread = 0; thread < Threads; ++thread) {
        read.Store(tail + thread * sizeof(std::uint32_t), Pattern(thread));
        written.Store(tail + thread * sizeof(std::uint32_t), Pattern(thread));
    }
    const ImportBudget budget(AgcDriver::Graphics::HostImportLiveBytes() + 3 * Block);
    Dispatch(device, read, written, output);
    CheckReads(output, "partial heap import", false);
    const auto& selected = read.Address() < written.Address() ? read : written;
    const auto* prefix = AgcDriver::Graphics::ExistingHostImportFor(device.graphicsContext(), selected.Address(), 2 * Block);
    Require(prefix != nullptr && prefix->base == selected.Address() && prefix->bytes == 2 * Block, "partial heap import: the first registered heap has no exact two-block imported prefix");
    const auto held = AgcDriver::Graphics::HeapMirrorsWithin(selected.Address(), selected.Address() + HeapBytes);
    const auto expected = copied ? HeapBytes - prefix->bytes : (selected.Address() == read.Address() ? Block : 2 * Block);
    Require(held.mirrors == 1 && held.bytes == expected, "partial heap import: its mirror holds " + std::to_string(held.bytes) + " bytes, expected " + std::to_string(expected));
    Copy(device, selected.Address() + tail, output);
    for (std::uint32_t thread = 0; thread < Threads; ++thread) Require(output.Data()[thread] == Pattern(thread), "partial heap import: GPU read of the mirrored tail lost its contents");
    selected.Store(tail + 2 * sizeof(std::uint32_t), 0x12345678u);
    Copy(device, selected.Address() + tail, output);
    for (std::uint32_t thread = 0; thread < Threads; ++thread) Require(output.Data()[thread] == (thread == 2 ? 0x12345678u : Pattern(thread)), "partial heap import: refresh lost a CPU write or its unchanged neighbors");
    const auto refreshed = AgcDriver::Graphics::HeapMirrorsWithin(selected.Address(), selected.Address() + HeapBytes);
    Require(refreshed.mirrors == 1 && refreshed.bytes == expected, "partial heap import: refreshing the selected tail changed its accounted extent");
}

void ReusedAddressTests(AgcDriver::VulkanDevice& device) {
    GuestHeap written(true);
    const OutputBlock output;
    const ImportBudget budget(AgcDriver::Graphics::HostImportLiveBytes() + Block);
    void* at = nullptr;
    std::uint64_t address = 0;
    {
        GuestHeap first(false);
        for (std::uint32_t thread = 0; thread * ThreadStride < Block; ++thread) first.Store(thread * ThreadStride, Pattern(thread));
        Dispatch(device, first, written, output);
        CheckReads(output, "the first heap", false);
        at = first.Raw();
        address = first.Address();
    }
    GuestHeap second(false, 1, HeapBytes, at);
    Require(second.Address() == address, "resident heap mirror: the second heap did not take the first heap's address");
    for (std::uint32_t thread = 0; thread * ThreadStride < Block; ++thread) second.Store(thread * ThreadStride, ~Pattern(thread));
    Dispatch(device, second, written, output);
    for (std::uint32_t thread = 0; thread < Threads; ++thread) {
        const auto expected = thread * ThreadStride < Block ? ~Pattern(thread) : 0u;
        Require(output.Data()[thread] == expected, "resident heap mirror: a heap mapped where a mirrored heap was freed: thread " + std::to_string(thread) + " read " + Hex(output.Data()[thread]) + ", expected " + Hex(expected));
    }
    const auto held = AgcDriver::Graphics::HeapMirrorsWithin(address, address + HeapBytes);
    Require(held.mirrors == 1 && held.bytes == Block, "resident heap mirror: a heap mapped where a mirrored heap was freed holds " + std::to_string(held.mirrors) + " live heap mirrors (" + std::to_string(held.bytes >> 10u) + " KiB), expected 1 (64 KiB)");
}

void JoinedImportTests(AgcDriver::VulkanDevice& device) {
    GuestHeap pair(true, 2, JoinedBytes);
    const OutputBlock output;
    const auto begin = pair.Address();
    const auto end = begin + 2 * JoinedBytes;
    for (std::uint32_t thread = 0; thread * ThreadStride < Block; ++thread) pair.Store(thread * ThreadStride, Pattern(thread));
    pair.Store(JoinedBytes - sizeof(std::uint32_t), 0x41u);
    pair.Store(JoinedBytes, 0x42u);
    const auto before = AgcDriver::Graphics::HeapMirrorsWithin(begin, end);
    {
        const ImportBudget budget(AgcDriver::Graphics::HostImportLiveBytes() + Block);
        Dispatch(device, begin, begin + JoinedBytes, output);
        CheckReads(output, "two adjacent heaps", false);
    }
    const auto mirrored = AgcDriver::Graphics::HeapMirrorsWithin(begin, end);
    Require(before.mirrors == 0 && mirrored.mirrors == 2 && mirrored.bytes == 4 * Block, "resident heap mirror: two adjacent heaps hold " + std::to_string(before.mirrors) + " heap mirrors before the first dispatch and " + std::to_string(mirrored.mirrors) + " (" + std::to_string(mirrored.bytes >> 10u) + " KiB) after it, expected 0 and 2 (256 KiB); " + std::to_string(AgcDriver::Graphics::HostImportLiveBytes() >> 10u) + " KiB host imports live");
    const auto live = AgcDriver::Graphics::HostImportLiveBytes();
    const auto beforeJoin = AgcDriver::Graphics::HostImportSetGeneration();
    Copy(device, begin + JoinedBytes - Threads * sizeof(std::uint32_t) / 2, output);
    Require(output.Data()[Threads / 2 - 1] == 0x41u && output.Data()[Threads / 2] == 0x42u, "resident heap mirror: a view across two adjacent heaps read " + Hex(output.Data()[Threads / 2 - 1]) + " " + Hex(output.Data()[Threads / 2]) + ", expected 0x41 0x42");
    const auto joined = AgcDriver::Graphics::HostImportLiveBytes() - live;
    Require(joined >= 2 * JoinedBytes, "resident heap mirror: a view across two adjacent heaps made no joined host import (" + std::to_string(joined >> 10u) + " KiB imported)");
    Require(AgcDriver::Graphics::HostImportSetGeneration() != beforeJoin, "resident heap mirror: creating a joined import did not move the import set generation");
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
        const auto* imported = AgcDriver::Graphics::HostImportFor(context, begin, 2 * JoinedBytes);
        Require(imported != nullptr, "resident heap mirror: the joined host import was not reusable");
        const auto generation = AgcDriver::Graphics::HostImportSetGeneration();
        const auto identity = AgcDriver::Graphics::HostImportsIdentity(context);
        for (unsigned hit = 0; hit < 3; ++hit) {
            Require(AgcDriver::Graphics::HostImportFor(context, begin, 2 * JoinedBytes) == imported, "resident heap mirror: a repeated joined lookup replaced the import");
            Require(AgcDriver::Graphics::HostImportSetGeneration() == generation, "resident heap mirror: a joined import cache hit moved the generation");
            Require(AgcDriver::Graphics::HostImportsIdentity(context).inserted == identity.inserted, "resident heap mirror: a joined import cache hit changed insertion bookkeeping");
        }
    }
    Dispatch(device, begin, begin + JoinedBytes, output);
    CheckReads(output, "after the joined import", false);
    const auto released = AgcDriver::Graphics::HeapMirrorsWithin(begin, end);
    Require(released.mirrors == 0 && released.bytes == 0, "resident heap mirror: a joined host import over two heap-mirrored heaps left " + std::to_string(released.mirrors) + " of their " + std::to_string(mirrored.mirrors) + " heap mirrors and " + std::to_string(released.bytes >> 10u) + " of " + std::to_string(mirrored.bytes >> 10u) + " KiB held");
}

struct HeapMirrorBudget {
    explicit HeapMirrorBudget(std::uint64_t bytes) : previous(current) {
        current = bytes;
        AgcDriver::Graphics::SetHeapMirrorBudget(bytes);
    }
    ~HeapMirrorBudget() {
        current = previous;
        AgcDriver::Graphics::SetHeapMirrorBudget(previous);
    }
    HeapMirrorBudget(const HeapMirrorBudget&) = delete;
    HeapMirrorBudget& operator=(const HeapMirrorBudget&) = delete;

private:
    static inline std::uint64_t current = 0;
    std::uint64_t previous = 0;
};

void BudgetEvictionTests(AgcDriver::VulkanDevice& device, bool sparse) {
    const auto mirrorUnit = sparse ? Block : HeapBytes;
    {
        GuestHeap written(true);
        written.Store(16, 0x77u);
        const OutputBlock output;
        const ImportBudget importBudget(AgcDriver::Graphics::HostImportLiveBytes() + Block);
        Dispatch(device, written, written, output);
        const auto baseline = AgcDriver::Graphics::MirrorCounters();

        GuestHeap first(false);
        for (std::uint32_t thread = 0; thread * ThreadStride < Block; ++thread) first.Store(thread * ThreadStride, Pattern(thread));
        const auto firstAddress = first.Address();
        const HeapMirrorBudget budget(baseline.heapBytes + mirrorUnit);
        Dispatch(device, first, written, output);
        CheckReads(output, "budget eviction: first dispatch", false);
        CheckStores(written, "budget eviction: first dispatch");
        Require(AgcDriver::Graphics::HeapMirrorsWithin(firstAddress, firstAddress + HeapBytes).mirrors == 1, "budget eviction: first heap mirror missing");

        auto hold = AgcDriver::Graphics::HoldHeapMirror(firstAddress);
        Require(hold != nullptr, "budget eviction: could not acquire mirror handle to test reference retention");
        auto holdWritten = AgcDriver::Graphics::HoldHeapMirror(written.Address());
        Require(holdWritten != nullptr, "budget eviction: could not acquire written mirror handle to test reference retention");
        bool heldThrew = false;
        try {
            GuestHeap blocked(false);
            for (std::uint32_t thread = 0; thread * ThreadStride < Block; ++thread) blocked.Store(thread * ThreadStride, ~Pattern(thread));
            Dispatch(device, blocked, written, output);
        } catch (const std::runtime_error& error) {
            heldThrew = std::string(error.what()).find("past the budget") != std::string::npos;
        }
        Require(heldThrew, "budget eviction: referenced mirror was evicted under budget constraint");
        Require(AgcDriver::Graphics::HeapMirrorsWithin(firstAddress, firstAddress + HeapBytes).mirrors == 1, "budget eviction: referenced mirror dropped prematurely");
        holdWritten.reset();
        hold.reset();

        const auto beforeEviction = AgcDriver::Graphics::MirrorCounters();
        GuestHeap second(false);
        for (std::uint32_t thread = 0; thread * ThreadStride < Block; ++thread) second.Store(thread * ThreadStride, ~Pattern(thread));
        Dispatch(device, second, written, output);
        for (std::uint32_t thread = 0; thread < Threads; ++thread) {
            const auto expected = thread * ThreadStride < Block ? ~Pattern(thread) : 0u;
            Require(output.Data()[thread] == expected, "budget eviction: second dispatch thread " + std::to_string(thread) + " mismatch");
        }
        Require(AgcDriver::Graphics::HeapMirrorsWithin(firstAddress, firstAddress + HeapBytes).mirrors == 0, "budget eviction: first heap mirror was not evicted");
        Require(AgcDriver::Graphics::HeapMirrorsWithin(second.Address(), second.Address() + HeapBytes).mirrors == 1, "budget eviction: second heap mirror missing");
        Require(AgcDriver::Graphics::MirrorCounters().evictions == beforeEviction.evictions + 1, "budget eviction: eviction counter was not incremented");

        Dispatch(device, first, written, output);
        CheckReads(output, "budget eviction: re-upload first dispatch", false);
        CheckStores(written, "budget eviction: re-upload first dispatch");
        Require(AgcDriver::Graphics::HeapMirrorsWithin(firstAddress, firstAddress + HeapBytes).mirrors == 1, "budget eviction: first heap mirror re-upload missing");
        Require(AgcDriver::Graphics::HeapMirrorsWithin(second.Address(), second.Address() + HeapBytes).mirrors == 0, "budget eviction: second heap mirror was not evicted on re-upload");
        Require(AgcDriver::Graphics::MirrorCounters().evictions == beforeEviction.evictions + 2, "budget eviction: re-upload eviction counter mismatch");
    }

    {
        const ImportBudget importBudget(AgcDriver::Graphics::HostImportLiveBytes() + Block);
        const HeapMirrorBudget buildBudget(mirrorUnit);
        GuestHeap heapA(false);
        GuestHeap heapB(false);
        const bool aIsLower = heapA.Address() < heapB.Address();
        auto& freshRead = aIsLower ? heapA : heapB;
        auto& freshWritten = aIsLower ? heapB : heapA;
        freshWritten.SetWritable(true);
        std::memset(freshRead.Data(), 0, HeapBytes);
        for (std::uint32_t thread = 0; thread * ThreadStride < Block; ++thread) freshRead.Store(thread * ThreadStride, Pattern(thread));
        std::memset(freshWritten.Data(), 0, HeapBytes);
        freshWritten.Store(StoreBlock + 512, 0x77u);
        const OutputBlock output;
        const auto beforeBuild = AgcDriver::Graphics::MirrorCounters();
        Dispatch(device, freshRead, freshWritten, output);
        CheckReads(output, "budget eviction: build-time eviction", false);
        CheckStores(freshWritten, "budget eviction: build-time eviction");
        Require(freshWritten.Load(StoreBlock + 512) == 0x77u, "budget eviction: build-time eviction: guest bytes changed");
        Require(AgcDriver::Graphics::HeapMirrorsWithin(freshRead.Address(), freshRead.Address() + HeapBytes).mirrors == 0, "budget eviction: build-time read-only mirror was not evicted");
        Require(AgcDriver::Graphics::HeapMirrorsWithin(freshWritten.Address(), freshWritten.Address() + HeapBytes).mirrors == 1, "budget eviction: build-time written mirror missing");
        Require(AgcDriver::Graphics::MirrorCounters().evictions >= beforeBuild.evictions + 1, "budget eviction: build-time eviction counter mismatch");
        const auto spaceHitsBefore = AgcDriver::Graphics::AddressSpaceCounters().hits;
        Dispatch(device, freshRead, freshWritten, output);
        CheckReads(output, "budget eviction: build-time eviction repeat", false);
        Require(AgcDriver::Graphics::AddressSpaceCounters().hits == spaceHitsBefore, "budget eviction: build-time eviction published a reusable address space");
    }

    {
        const ImportBudget importBudget(AgcDriver::Graphics::HostImportLiveBytes() + Block);
        const HeapMirrorBudget buildBudget(mirrorUnit);
        GuestHeap heapA(false);
        GuestHeap heapB(false);
        const bool aIsLower = heapA.Address() < heapB.Address();
        auto& freshRead = aIsLower ? heapA : heapB;
        auto& freshWritten = aIsLower ? heapB : heapA;
        freshWritten.SetWritable(true);
        std::memset(freshRead.Data(), 0, HeapBytes);
        for (std::uint32_t thread = 0; thread * ThreadStride < Block; ++thread) freshRead.Store(thread * ThreadStride, Pattern(thread));
        std::memset(freshWritten.Data(), 0, HeapBytes);
        freshWritten.Store(StoreBlock + 512, 0x77u);
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        AgcDriver::Graphics::GuestBufferMemory building(AgcDriver::VulkanDeviceTestAccess::ContextOf(device));
        building.AcquireRegistered();
        Require(building.WasEvicted(freshRead.Address()), "budget eviction: build-time eviction did not record the evicted range");
        Require(!building.WasEvicted(freshWritten.Address()), "budget eviction: build-time eviction recorded the surviving written range");
        building.Upload(true);
        Require(building.CopiedBytes() == HeapBytes, "budget eviction: EvictMirror did not fall back to copying the evicted read-only range (" + std::to_string(building.CopiedBytes()) + " copied bytes)");
        building.WriteBack();
    }

    {
        const ImportBudget importBudget(AgcDriver::Graphics::HostImportLiveBytes() + Block);
        const HeapMirrorBudget buildBudget(mirrorUnit);
        GuestHeap heapA(false);
        GuestHeap heapB(false);
        const bool aIsLower = heapA.Address() < heapB.Address();
        auto& lowerWritten = aIsLower ? heapA : heapB;
        auto& higherRead = aIsLower ? heapB : heapA;
        lowerWritten.SetWritable(true);
        std::memset(lowerWritten.Data(), 0, HeapBytes);
        lowerWritten.Store(16, 0x77u);
        std::memset(higherRead.Data(), 0, HeapBytes);
        for (std::uint32_t thread = 0; thread * ThreadStride < Block; ++thread) higherRead.Store(thread * ThreadStride, Pattern(thread));
        bool heldWritableThrew = false;
        try {
            const OutputBlock output;
            Dispatch(device, higherRead, lowerWritten, output);
        } catch (const std::runtime_error& error) {
            heldWritableThrew = std::string(error.what()).find("past the budget") != std::string::npos;
        }
        Require(heldWritableThrew, "budget eviction: held writable mirror was evicted mid-build");
    }

    {
        GuestHeap h0(false);
        GuestHeap h1(false);
        GuestHeap h2(false);
        GuestHeap h3(false);
        std::array<GuestHeap*, 4> ordered{&h0, &h1, &h2, &h3};
        std::sort(ordered.begin(), ordered.end(), [](const GuestHeap* left, const GuestHeap* right) { return left->Address() < right->Address(); });
        auto& written = *ordered[0];
        auto& trigger = *ordered[1];
        auto& newerRead = *ordered[2];
        auto& olderWritable = *ordered[3];
        for (auto* heap : ordered) std::memset(heap->Data(), 0, HeapBytes);
        written.SetWritable(true);
        written.Store(StoreBlock + 512, 0x77u);
        olderWritable.SetWritable(true);
        olderWritable.Store(16, 0x33u);
        for (std::uint32_t thread = 0; thread * ThreadStride < Block; ++thread) {
            newerRead.Store(thread * ThreadStride, Pattern(thread));
            trigger.Store(thread * ThreadStride, ~Pattern(thread));
        }
        trigger.Unregister();
        olderWritable.Unregister();

        const ImportBudget importBudget(AgcDriver::Graphics::HostImportLiveBytes() + Block);
        const OutputBlock output;
        Dispatch(device, newerRead, written, output);
        CheckReads(output, "budget eviction: distinct lastDispatch setup", false);

        olderWritable.Register(true);
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            AgcDriver::Graphics::GuestBufferMemory setup(AgcDriver::VulkanDeviceTestAccess::ContextOf(device));
            setup.AcquireRegistered();
        }
        Require(AgcDriver::Graphics::HeapMirrorsWithin(olderWritable.Address(), olderWritable.Address() + HeapBytes).mirrors == 1, "budget eviction: distinct lastDispatch setup mirror missing");

        const HeapMirrorBudget budget(3 * mirrorUnit);
        trigger.Register(false);
        const auto before = AgcDriver::Graphics::MirrorCounters();
        Dispatch(device, trigger, written, output);
        for (std::uint32_t thread = 0; thread < Threads; ++thread) {
            const auto expected = thread * ThreadStride < Block ? ~Pattern(thread) : 0u;
            Require(output.Data()[thread] == expected, "budget eviction: distinct lastDispatch thread " + std::to_string(thread) + " mismatch");
        }
        CheckStores(written, "budget eviction: distinct lastDispatch");
        Require(AgcDriver::Graphics::HeapMirrorsWithin(olderWritable.Address(), olderWritable.Address() + HeapBytes).mirrors == 0, "budget eviction: older dispatch mirror was not evicted first");
        Require(AgcDriver::Graphics::HeapMirrorsWithin(newerRead.Address(), newerRead.Address() + HeapBytes).mirrors == 1, "budget eviction: newer dispatch mirror was evicted instead");
        Require(AgcDriver::Graphics::HeapMirrorsWithin(written.Address(), written.Address() + HeapBytes).mirrors == 1, "budget eviction: distinct lastDispatch written mirror missing");
        Require(AgcDriver::Graphics::HeapMirrorsWithin(trigger.Address(), trigger.Address() + HeapBytes).mirrors == 1, "budget eviction: distinct lastDispatch trigger mirror missing");
        Require(AgcDriver::Graphics::MirrorCounters().evictions == before.evictions + 1, "budget eviction: distinct lastDispatch did not stop after freeing enough budget");
    }

    {
        GuestHeap h0(false);
        GuestHeap h1(false);
        GuestHeap h2(false);
        std::array<GuestHeap*, 3> ordered{&h0, &h1, &h2};
        std::sort(ordered.begin(), ordered.end(), [](const GuestHeap* left, const GuestHeap* right) { return left->Address() < right->Address(); });
        auto& trigger = *ordered[0];
        auto& candWritable = *ordered[1];
        auto& candRead = *ordered[2];
        for (auto* heap : ordered) std::memset(heap->Data(), 0, HeapBytes);
        candWritable.SetWritable(true);
        candWritable.Store(StoreBlock + 512, 0x77u);
        for (std::uint32_t thread = 0; thread * ThreadStride < Block; ++thread) {
            candRead.Store(thread * ThreadStride, Pattern(thread));
            trigger.Store(thread * ThreadStride, ~Pattern(thread));
        }
        trigger.Unregister();

        const ImportBudget importBudget(AgcDriver::Graphics::HostImportLiveBytes() + Block);
        const OutputBlock output;
        Dispatch(device, candRead, candWritable, output);
        CheckReads(output, "budget eviction: writable tie-breaker setup", false);
        CheckStores(candWritable, "budget eviction: writable tie-breaker setup");

        const HeapMirrorBudget budget(2 * mirrorUnit);
        {
            GuestAllocations::Mutation mutation;
            mutation.RegisterMainImage();
        }
        const auto rangeMirrorsInitial = AgcDriver::Graphics::MirrorCounters().rangeMirrors;
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            AgcDriver::Graphics::GuestBufferMemory fixedSetup(AgcDriver::VulkanDeviceTestAccess::ContextOf(device));
            fixedSetup.AddReadable(reinterpret_cast<std::uintptr_t>(FixedImageConstants.data()), FixedImageConstants.size());
            fixedSetup.Upload(false);
            fixedSetup.WriteBack();
        }
        const auto rangeMirrorsBefore = AgcDriver::Graphics::MirrorCounters().rangeMirrors;
        Require(rangeMirrorsBefore == (rangeMirrorsInitial == 0 ? 1u : rangeMirrorsInitial), "budget eviction: non-heap range mirror was not created before sweep");
        trigger.Register(false);
        const auto before = AgcDriver::Graphics::MirrorCounters();
        Dispatch(device, trigger, candWritable, output);
        for (std::uint32_t thread = 0; thread < Threads; ++thread) {
            const auto expected = thread * ThreadStride < Block ? ~Pattern(thread) : 0u;
            Require(output.Data()[thread] == expected, "budget eviction: writable tie-breaker thread " + std::to_string(thread) + " mismatch");
        }
        CheckStores(candWritable, "budget eviction: writable tie-breaker");
        Require(AgcDriver::Graphics::MirrorCounters().rangeMirrors == rangeMirrorsBefore, "budget eviction: non-heap range mirror was evicted");
        Require(AgcDriver::Graphics::HeapMirrorsWithin(candRead.Address(), candRead.Address() + HeapBytes).mirrors == 0, "budget eviction: read-only mirror was not evicted before writable mirror");
        Require(AgcDriver::Graphics::HeapMirrorsWithin(candWritable.Address(), candWritable.Address() + HeapBytes).mirrors == 1, "budget eviction: writable mirror was evicted before read-only mirror");
        Require(AgcDriver::Graphics::HeapMirrorsWithin(trigger.Address(), trigger.Address() + HeapBytes).mirrors == 1, "budget eviction: writable tie-breaker trigger mirror missing");
        Require(AgcDriver::Graphics::MirrorCounters().evictions == before.evictions + 1, "budget eviction: writable tie-breaker did not stop after freeing enough budget");
    }

    if (sparse) {
        constexpr std::uint64_t SparseReserved = 2 * Block;
#ifdef _WIN32
        void* const sparseAt = reinterpret_cast<void*>(GuestArena::GuestArenaHighestFree_nid_no_patch(SparseReserved, Block));
#else
        void* const sparseAt = nullptr;
#endif
        const ImportBudget importBudget(AgcDriver::Graphics::HostImportLiveBytes() + Block);
        const HeapMirrorBudget budget(2 * Block);
        GuestHeap read(false);
        std::memset(read.Data(), 0, HeapBytes);
        for (std::uint32_t thread = 0; thread * ThreadStride < Block; ++thread) read.Store(thread * ThreadStride, Pattern(thread));
        GuestHeap sparseWritten(true, 1, SparseReserved, sparseAt, Block);
        std::memset(sparseWritten.Data(), 0, Block);
        sparseWritten.Store(0, 0x11u);
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
            {
                AgcDriver::Graphics::GuestBufferMemory setup(context);
                setup.AcquireRegistered();
                setup.Upload(true);
                setup.WriteBack();
            }
            Require(AgcDriver::Graphics::HeapMirrorsWithin(read.Address(), read.Address() + HeapBytes).mirrors == 1, "budget eviction: growResident setup read-only mirror missing");
            Require(AgcDriver::Graphics::HeapMirrorsWithin(sparseWritten.Address(), sparseWritten.Address() + SparseReserved).mirrors == 1, "budget eviction: growResident setup sparse mirror missing");
            const auto evictionsBefore = AgcDriver::Graphics::MirrorCounters().evictions;
            AgcDriver::Graphics::GuestBufferMemory grow(context);
            grow.AddWritable(sparseWritten.Address(), SparseReserved);
            grow.Upload(false);
            grow.WriteBack();
            Require(AgcDriver::Graphics::MirrorCounters().evictions == evictionsBefore + 1, "budget eviction: growResident eviction count mismatch");
        }
        Require(AgcDriver::Graphics::HeapMirrorsWithin(read.Address(), read.Address() + HeapBytes).mirrors == 0, "budget eviction: growResident did not evict idle read-only mirror");
        Require(AgcDriver::Graphics::HeapMirrorsWithin(sparseWritten.Address(), sparseWritten.Address() + SparseReserved).mirrors == 1, "budget eviction: growResident evicted protected mirror");
    }

    {
        GuestHeap h0(false);
        GuestHeap h1(false);
        GuestHeap h2(false);
        GuestHeap h3(false);
        std::array<GuestHeap*, 4> ordered{&h0, &h1, &h2, &h3};
        std::sort(ordered.begin(), ordered.end(), [](const GuestHeap* left, const GuestHeap* right) { return left->Address() < right->Address(); });
        auto& written = *ordered[0];
        auto& trigger = *ordered[1];
        auto& lowRead = *ordered[2];
        auto& highRead = *ordered[3];
        for (auto* heap : ordered) std::memset(heap->Data(), 0, HeapBytes);
        written.SetWritable(true);
        written.Store(StoreBlock + 512, 0x77u);
        for (std::uint32_t thread = 0; thread * ThreadStride < Block; ++thread) {
            lowRead.Store(thread * ThreadStride, Pattern(thread));
            highRead.Store(thread * ThreadStride, Pattern(thread));
            trigger.Store(thread * ThreadStride, ~Pattern(thread));
        }
        trigger.Unregister();

        const ImportBudget importBudget(AgcDriver::Graphics::HostImportLiveBytes() + Block);
        const OutputBlock output;
        Dispatch(device, lowRead, written, output);
        CheckReads(output, "budget eviction: address tie-breaker setup", false);
        CheckStores(written, "budget eviction: address tie-breaker setup");

        const HeapMirrorBudget budget(3 * mirrorUnit);
        trigger.Register(false);
        const auto before = AgcDriver::Graphics::MirrorCounters();
        Dispatch(device, trigger, written, output);
        for (std::uint32_t thread = 0; thread < Threads; ++thread) {
            const auto expected = thread * ThreadStride < Block ? ~Pattern(thread) : 0u;
            Require(output.Data()[thread] == expected, "budget eviction: address tie-breaker thread " + std::to_string(thread) + " mismatch");
        }
        CheckStores(written, "budget eviction: address tie-breaker");
        Require(AgcDriver::Graphics::HeapMirrorsWithin(lowRead.Address(), lowRead.Address() + HeapBytes).mirrors == 0, "budget eviction: lower-address mirror was not evicted first");
        Require(AgcDriver::Graphics::HeapMirrorsWithin(highRead.Address(), highRead.Address() + HeapBytes).mirrors == 1, "budget eviction: higher-address mirror was evicted prematurely");
        Require(AgcDriver::Graphics::HeapMirrorsWithin(written.Address(), written.Address() + HeapBytes).mirrors == 1, "budget eviction: address tie-breaker written mirror missing");
        Require(AgcDriver::Graphics::HeapMirrorsWithin(trigger.Address(), trigger.Address() + HeapBytes).mirrors == 1, "budget eviction: address tie-breaker trigger mirror missing");
        Require(AgcDriver::Graphics::MirrorCounters().evictions == before.evictions + 1, "budget eviction: address tie-breaker evicted more candidates than needed");
    }

    bool threw = false;
    try {
        const ImportBudget importBudget(AgcDriver::Graphics::HostImportLiveBytes() + Block);
        const HeapMirrorBudget lowBudget(mirrorUnit / 2);
        GuestHeap fail(false);
        for (std::uint32_t thread = 0; thread * ThreadStride < Block; ++thread) fail.Store(thread * ThreadStride, Pattern(thread));
        GuestHeap failWritten(true);
        const OutputBlock output;
        Dispatch(device, fail, failWritten, output);
    } catch (const std::runtime_error& error) {
        threw = std::string(error.what()).find("past the budget") != std::string::npos;
    }
    Require(threw, "budget eviction negative control: dispatch under insufficient budget did not throw");
}

}

constexpr std::uint32_t DrawSide = 64;
constexpr std::size_t DrawVertexOffset = 0;
constexpr std::size_t DrawPixelOffset = 256;

alignas(256) constexpr std::array<std::uint32_t, 6> DrawVertexCode{
    0xe0382000u, 0x80000005u, 0xbf8c3f70u, 0xf80008cfu, 0x03020100u, 0xbf810000u,
};
// Loads the float at the address in the first two user data words and exports it to all four channels.
alignas(256) constexpr std::array<std::uint32_t, 7> DrawPixelCode{
    0x7e000280u, 0xdc308000u, 0x01000000u, 0xbf8c3f70u, 0xf800180fu, 0x01010101u, 0xbf810000u,
};
constexpr std::array<std::array<float, 4>, 3> DrawTriangle{{
    {-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}
}};

// A full-screen draw whose pixel shader reads one float through an address-based buffer: the draw takes the
// cached address space of an earlier identical draw (RetakeSpace) and the float is the first texel of the heap.
class ReadDraw {
public:
    ReadDraw(AgcDriver::VulkanDevice& device, std::uint64_t source) : device(device), pixels(true, 1, Block), vertices(false, 1, Block), code(false, 1, Block) {
        using AgcDriver::Graphics::ColorTileMode;
        std::memcpy(vertices.Data() + DrawVertexOffset, DrawTriangle.data(), sizeof(DrawTriangle));
        std::memcpy(code.Data(), DrawVertexCode.data(), sizeof(DrawVertexCode));
        std::memcpy(code.Data() + DrawPixelOffset, DrawPixelCode.data(), sizeof(DrawPixelCode));
        const auto layout = AgcDriver::Graphics::ColorTargetLayout(DrawSide, DrawSide, ColorTileMode::RenderTarget, 4);
        bytes = layout.Bytes();
        Require(bytes <= Block, "resident heap mirror: the draw target does not fit one block");
        const auto fetch = vertices.Address();
        const std::vector<std::uint32_t> fetchData{static_cast<std::uint32_t>(fetch), static_cast<std::uint32_t>((fetch >> 32u) & 0xffffu) | (16u << 16u), static_cast<std::uint32_t>(Block / 16u), 0x01016facu};
        const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{code.Address(), std::as_bytes(std::span(DrawVertexCode))}}};
        ShaderRecompiler::RecompileRequest vertex{
            {ShaderStage::Vertex, code.Address(), DrawVertexCode, 0, {}},
            {64, 0, fetchData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory},
            device.Target(),
            {0, 0, 0, 64}
        };
        vertex.useCache = false;
        vertexResult = ShaderRecompiler::Recompile(vertex);
        const auto vertexPush = static_cast<std::uint32_t>(vertexResult.pushConstants.size());
        const auto target = device.Target();
        ShaderRecompiler::ShaderPixelStageInfo pixel{};
        pixel.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionX) | ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionY);
        pixel.posX = true;
        pixel.posY = true;
        pixel.targetOutputMode[0] = 9;
        pixel.targetExportMapping.fill(0xe4u);
        const std::vector<std::uint32_t> pixelData{static_cast<std::uint32_t>(source), static_cast<std::uint32_t>(source >> 32u), 0u, 0u};
        const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{(code.Address() + DrawPixelOffset), std::as_bytes(std::span(DrawPixelCode))}}};
        ShaderRecompiler::RecompileRequest fragment{
            {ShaderStage::Fragment, (code.Address() + DrawPixelOffset), DrawPixelCode, 0, {}},
            {64, 0, pixelData, std::nullopt, pixel, std::nullopt, pixelMemory},
            target,
            PixelPushLayout(vertexPush, target)
        };
        fragment.useCache = true;
        pixelResult = ShaderRecompiler::Recompile(fragment);
        Require(std::any_of(pixelResult.bindings.begin(), pixelResult.bindings.end(), [](const auto& binding) { return binding.role == ShaderRecompiler::DescriptorRole::BdaPagetable; }), "resident heap mirror: the draw's pixel shader does not read through the address table");
        shaders[0] = {ShaderStage::Vertex, &vertexResult, 0};
        shaders[1] = {ShaderStage::Fragment, &pixelResult, PixelPushOffset(vertexPush, target)};
        snapshots = {
            {code.Address(), std::as_bytes(std::span(reinterpret_cast<const std::uint32_t*>(code.Data()), DrawVertexCode.size()))},
            {(code.Address() + DrawPixelOffset), std::as_bytes(std::span(reinterpret_cast<const std::uint32_t*>(code.Data() + DrawPixelOffset), DrawPixelCode.size()))},
        };
        state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, 64u, 64u, std::nullopt, std::nullopt};
        state.color = {pixels.Address(), {DrawSide, DrawSide}, VK_FORMAT_R8G8B8A8_UNORM, bytes, 0xe4u, ColorTileMode::RenderTarget};
        state.colors = {state.color};
        state.hasColorTarget = true;
        state.renderExtent = {DrawSide, DrawSide};
        state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        state.viewport = {0, static_cast<float>(DrawSide), static_cast<float>(DrawSide), -static_cast<float>(DrawSide), 0, 1};
        state.negativeOneToOne = false;
        state.scissor = {{0, 0}, {DrawSide, DrawSide}};
        state.cullMode = VK_CULL_MODE_NONE;
        state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        state.blend.colorWriteMask = 15;
        state.blends = {state.blend};
        state.blendConstants = {};
        layoutOffset = layout.Offset(0, 0);
    }

    // Draws, waits, and returns the colour of the first texel; every other texel must hold the same value.
    std::uint32_t Draw() {
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(DrawTriangle.size()), 0, 1, 0, false};
            device.Draw(state, draw, shaders, snapshots, nullptr);
            device.WaitIdle();
        }
        AgcDriver::Graphics::StorageTexture::FlushPending(pixels.Address(), bytes, nullptr, "test read-back");
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            device.WaitIdle();
        }
        std::vector<std::uint8_t> texels(bytes);
        AgcDriver::GuestMemory::Read(pixels.Address(), std::as_writable_bytes(std::span(texels)), 1);
        const auto first = texels[layoutOffset];
        for (std::size_t channel = 1; channel < 4; ++channel) Require(texels[layoutOffset + channel] == first, "resident heap mirror: the draw's channels differ");
        return first;
    }

private:
    AgcDriver::VulkanDevice& device;
    GuestHeap pixels;
    GuestHeap vertices;
    GuestHeap code;
    std::size_t bytes = 0;
    std::size_t layoutOffset = 0;
    ShaderRecompiler::RecompileResult vertexResult;
    ShaderRecompiler::RecompileResult pixelResult;
    std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{};
    std::vector<AgcDriver::Graphics::GuestMemorySnapshot> snapshots;
    AgcDriver::Graphics::State state{};
};

// A storage image deferred into a heap mirror reaches a later draw only through publishIntoMirrors(). A draw that
// takes the cached address space of an identical earlier draw (RetakeSpace) collects the deferred images while it
// refreshes the heap and drains them in RecordStagingCopies, so a lost drain leaves the mirror with the older
// texels and the draw reads them: the colour is the previous build's, with no other symptom.
void ReusedBuildPublishTests(AgcDriver::VulkanDevice& device) {
    using AgcDriver::Graphics::AddressDrawReuse;
    using AgcDriver::Graphics::AddressDrawReuseCounters;
    const auto name = std::string("reused build publish: ");
    GuestHeap heap(true);
    std::memset(heap.Data(), 0, HeapBytes);
    const ImportBudget budget(AgcDriver::Graphics::HostImportLiveBytes() + Block);
    ReadDraw draw(device, heap.Address());
    const auto reused = [] { return AddressDrawReuseCounters()[static_cast<std::size_t>(AddressDrawReuse::Reused)]; };
    const auto colour = [](float value) { return static_cast<std::uint32_t>(value * 255.0f + 0.5f); };
    const auto close = [](std::uint32_t actual, std::uint32_t expected) { return actual + 1u >= expected && actual <= expected + 1u; };

    const auto first = draw.Draw();
    Require(first == 0u, name + "the first draw over a zeroed heap read colour " + std::to_string(first));
    StoreImage(device, heap.Address(), 0, StoreQuarterCode);
    auto before = reused();
    const auto second = draw.Draw();
    Require(close(second, colour(0.25f)), name + "a draw after an image store (build 1: the image is deferred into the mirror) read colour " + std::to_string(second) + ", expected " + std::to_string(colour(0.25f)));
    const auto reuses = reused() - before;
    Require(reuses == 1, name + "the draw after the image store was not a reuse of the cached address space (" + std::to_string(reuses) + " reuses); this test needs build 2 to take RetakeSpace");

    StoreImage(device, heap.Address(), 0, StoreOneCode);
    before = reused();
    const auto third = draw.Draw();
    Require(reused() - before == 1, name + "the draw after the second image store was not a reuse of the cached address space");
    Require(close(third, colour(1.0f)), name + "a reused build (build 2: it takes the cached address space and writes new texels) read colour " + std::to_string(third) + " from the heap mirror, expected " + std::to_string(colour(1.0f)) + "; the previous build's colour is " + std::to_string(colour(0.25f)));
}

void PublishKeptBytesTests(AgcDriver::VulkanDevice& device) {
    using AgcDriver::Graphics::Recorder;
    using AgcDriver::Graphics::StorageTexture;
    const auto name = std::string("heap mirror publishes in one batch: ");
    constexpr std::uint64_t ImageBytes = static_cast<std::uint64_t>(ImageSide) * ImageSide * sizeof(std::uint32_t);
    constexpr std::uint64_t Ranges = HeapBytes / Block;
    const auto recorder = []() -> Recorder& {
        auto* active = Recorder::Active();
        Require(active != nullptr, "heap mirror publishes in one batch: no active recorder");
        return *active;
    };
    {
        GuestHeap heap(true, Ranges, Block);
        GuestHeap written(true);
        std::memset(heap.Data(), 0, HeapBytes);
        const OutputBlock output;
        const ImportBudget budget(AgcDriver::Graphics::HostImportLiveBytes() + 1);
        Dispatch(device, heap, written, output);
        device.WaitIdle();
        Dispatch(device, heap, written, output, false);
        const auto baseline = recorder().OpenKeptBytes();
        device.WaitIdle();
        StoreImage(device, heap.Address());
        const auto before = StorageTexture::MirrorPublishTotals();
        Dispatch(device, heap, written, output, false);
        Require(recorder().Recording(), name + "the publishing build was not left in the open batch");
        const auto kept = recorder().OpenKeptBytes();
        const auto published = StorageTexture::MirrorPublishTotals().published - before.published;
        device.WaitIdle();
        Require(output.Data()[0] == Stored, name + "an address-based read after the image store read " + Hex(output.Data()[0]));
        Require(published >= 2, name + "a " + std::to_string(ImageBytes >> 10u) + " KiB image over " + std::to_string(ImageBytes / Block) + " registered 64 KiB ranges was published into " + std::to_string(published) + " heap mirrors; the test needs at least two");
        const auto added = kept > baseline ? kept - baseline : 0;
        const auto bound = 2 * ImageBytes + published * Block;
        Require(added <= bound, name + "publishing one " + std::to_string(ImageBytes >> 10u) + " KiB image into " + std::to_string(published) + " heap mirrors kept " + std::to_string(added >> 10u) + " KiB more in its batch than the same build without a publish, expected at most " + std::to_string(bound >> 10u) + " KiB: one linear and one tiled scratch for the batch and the mirrors");
    }
}

void PublishSharedBlockLayerTests(AgcDriver::VulkanDevice& device) {
    using AgcDriver::Graphics::StorageTexture;
    const auto name = std::string("heap mirror publish of a block two array layers share: ");
    constexpr std::uint32_t Width = 128;
    constexpr std::uint32_t Height = 96;
    constexpr std::uint32_t Layers = 2;
    constexpr std::uint32_t TileS4KB = 0x05;
    constexpr std::uint32_t Type2DArray = 13;
    constexpr std::uint64_t LayerBytes = static_cast<std::uint64_t>(Width) * Height * sizeof(std::uint32_t);
    static_assert(LayerBytes < Block && LayerBytes % ThreadStride == 0 && (Layers * LayerBytes + Block - 1) / Block == Layers);
    alignas(256) static constexpr std::array<std::uint32_t, 8> StoreLayerCode{
        0x7e040300, 0x7e060280, 0x7e080281, 0x7e0202ff, Stored, 0xf0200128, 0x00020102, 0xbf810000,
    };
    GuestHeap heap(true, HeapBytes / Block, Block);
    GuestHeap written(true);
    std::memset(heap.Data(), 0, HeapBytes);
    const OutputBlock output;
    const ImportBudget budget(AgcDriver::Graphics::HostImportLiveBytes() + 1);
    Dispatch(device, heap, written, output);
    Require(output.Data()[LayerBytes / ThreadStride] == 0u, name + "the read before the image store returned " + Hex(output.Data()[LayerBytes / ThreadStride]) + " at heap offset " + Hex(LayerBytes) + ", expected 0x0");
    std::vector<std::uint32_t> userData(16, 0u);
    userData[8] = static_cast<std::uint32_t>(heap.Address() >> 8u);
    userData[9] = static_cast<std::uint32_t>((heap.Address() >> 40u) & 0xffu) | (Format32UInt << 20u) | (((Width - 1u) & 3u) << 30u);
    userData[10] = ((Width - 1u) >> 2u) | ((Height - 1u) << 14u);
    userData[11] = 0xfacu | (TileS4KB << 20u) | (Type2DArray << 28u);
    userData[12] = Layers - 1u;
    Run(device, StoreLayerCode, userData);
    const auto before = StorageTexture::MirrorPublishTotals().published;
    Dispatch(device, heap, written, output);
    const auto published = StorageTexture::MirrorPublishTotals().published - before;
    Require(published >= Layers, name + "the read after the image store published into " + std::to_string(published) + " heap mirrors, expected at least one for each of the " + std::to_string(Layers) + " registered 64 KiB blocks the image covers");
    Require(heap.Load(LayerBytes) == 0u, name + "the image store reached guest memory (" + Hex(heap.Load(LayerBytes)) + " at heap offset " + Hex(LayerBytes) + ") instead of only the heap mirrors");
    Require(output.Data()[LayerBytes / ThreadStride] == Stored, name + "an address-based read of array layer 1 texel 0,0 returned " + Hex(output.Data()[LayerBytes / ThreadStride]) + " at heap offset " + Hex(LayerBytes) + ", expected the stored " + Hex(Stored));
}

const GuestHeap* publishedHeap = nullptr;
std::uint32_t storesBesidePublish = 0;
constexpr std::uint64_t StoredBeforePick = 3 * Block;
constexpr std::uint64_t StoredAfterPick = Block;

void StoreBesidePublish(bool picked) {
    publishedHeap->Store(picked ? StoredAfterPick : StoredBeforePick, CpuWord);
    if (!picked) ++storesBesidePublish;
}

void PublishLateStoreTests(AgcDriver::VulkanDevice& device) {
    using AgcDriver::Graphics::StorageTexture;
    const auto name = std::string("CPU store beside a heap mirror publish: ");
    static_assert(StoredBeforePick < static_cast<std::uint64_t>(ImageSide) * ImageSide * sizeof(std::uint32_t));
    GuestHeap heap(true);
    GuestHeap written(true);
    std::memset(heap.Data(), 0, HeapBytes);
    const OutputBlock output;
    const ImportBudget budget(AgcDriver::Graphics::HostImportLiveBytes() + Block);
    Dispatch(device, heap, written, output);
    StoreImage(device, heap.Address());
    const auto before = StorageTexture::MirrorPublishTotals();
    publishedHeap = &heap;
    storesBesidePublish = 0;
    AgcDriver::Graphics::SetMirrorPublishHookForTests(&StoreBesidePublish);
    try {
        Dispatch(device, heap, written, output);
    } catch (...) {
        AgcDriver::Graphics::SetMirrorPublishHookForTests(nullptr);
        throw;
    }
    AgcDriver::Graphics::SetMirrorPublishHookForTests(nullptr);
    const auto after = StorageTexture::MirrorPublishTotals();
    Require(storesBesidePublish == 1, name + "the build picked blocks for " + std::to_string(storesBesidePublish) + " publishes, expected one");
    Require(after.published > before.published && after.refreshed > before.refreshed, name + "the build published " + std::to_string(after.published - before.published) + " times and refreshed the mirror " + std::to_string(after.refreshed - before.refreshed) + " times; the test needs both");
    const auto check = [&](const std::string& read) {
        for (const auto& [offset, expected] : {std::pair{std::uint64_t{0}, Stored}, std::pair{StoredBeforePick, CpuWord}, std::pair{StoredAfterPick, CpuWord}}) {
            const auto actual = output.Data()[offset / ThreadStride];
            Require(actual == expected, name + read + " returned " + Hex(actual) + " at heap offset " + Hex(offset) + ", expected " + Hex(expected));
        }
    };
    check("the address-based read of that build");
    Dispatch(device, heap, written, output);
    check("the next address-based read");
}

constexpr std::uint32_t LargeImageSide = 512;
constexpr std::uint32_t LargeImageBlocks = static_cast<std::uint32_t>(static_cast<std::uint64_t>(LargeImageSide) * LargeImageSide * sizeof(std::uint32_t) / Block);

void StoreAtEveryPick(bool) {
    const auto block = LargeImageBlocks - 1 - storesBesidePublish++ % (LargeImageBlocks - 1);
    publishedHeap->Store(block * Block, CpuWord + block);
}

void PublishUnsettledTests(AgcDriver::VulkanDevice& device) {
    using AgcDriver::Graphics::StorageTexture;
    const auto name = std::string("CPU stores at every pick of a heap mirror publish: ");
    static_assert(LargeImageBlocks * Block == Threads * ThreadStride);
    GuestHeap heap(true);
    GuestHeap written(true);
    std::memset(heap.Data(), 0, HeapBytes);
    const OutputBlock output;
    const ImportBudget budget(AgcDriver::Graphics::HostImportLiveBytes() + Block);
    Dispatch(device, heap, written, output);
    StoreImage(device, heap.Address(), 0, StoreCode, LargeImageSide);
    const auto before = StorageTexture::MirrorPublishTotals();
    publishedHeap = &heap;
    storesBesidePublish = 0;
    AgcDriver::Graphics::SetMirrorPublishHookForTests(&StoreAtEveryPick);
    try {
        Dispatch(device, heap, written, output);
    } catch (...) {
        AgcDriver::Graphics::SetMirrorPublishHookForTests(nullptr);
        throw;
    }
    AgcDriver::Graphics::SetMirrorPublishHookForTests(nullptr);
    const auto stores = storesBesidePublish;
    const auto after = StorageTexture::MirrorPublishTotals();
    const auto unsettled = static_cast<std::size_t>(StorageTexture::MirrorFallback::Unsettled);
    Require(after.reasons[unsettled] == before.reasons[unsettled] + 1 && after.published == before.published, name + "the build gave up on " + std::to_string(after.reasons[unsettled] - before.reasons[unsettled]) + " publishes and made " + std::to_string(after.published - before.published) + " after " + std::to_string(stores) + " stores, expected one and none");
    Require(stores < LargeImageBlocks - 1, name + "the build picked until the CPU had written every block but the first (" + std::to_string(stores) + " stores)");
    const auto check = [&](const std::string& read) {
        for (std::uint32_t block = 0; block < LargeImageBlocks; ++block) {
            const auto expected = block == 0 ? Stored : block + stores >= LargeImageBlocks ? CpuWord + block : 0u;
            const auto actual = output.Data()[block * Block / ThreadStride];
            Require(actual == expected, name + read + " returned " + Hex(actual) + " at heap offset " + Hex(block * Block) + ", expected " + Hex(expected));
        }
    };
    check("the address-based read of that build");
    Require(heap.Load(0) == Stored, name + "the build that gave up left " + Hex(heap.Load(0)) + " in guest memory, expected the stored " + Hex(Stored));
    Dispatch(device, heap, written, output);
    check("the next address-based read");
}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
#ifdef _WIN32
        const bool watched = GuestArena::GuestArenaWriteWatched_nid_postfix();
#else
        const bool watched = GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix();
#endif
        if (!watched) {
            std::puts("skipped, no guest write watch: heap mirrors need one");
            return VulkanTestSkipped;
        }
        const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
        const bool sparse = context.sparseBinding && context.sparseResidencyBuffer && context.sparseResidencyAliased;
        if (!sparse && std::getenv("ANYPS5_TEST_EXPECT_MIRROR_PUBLISH") != nullptr) {
            std::puts("skipped, the device has no sparse residency: the publish negative control needs resident heap mirrors");
            return VulkanTestSkipped;
        }
        if (sparse) {
            ResidentTests(*device);
            StagingChunkTests(*device);
            StagingWaveTests(*device, 0);
            StagingWaveTests(*device, 96u << 20u);
            ReusedAddressTests(*device);
            JoinedImportTests(*device);
        } else {
            std::puts("the device has no sparseBinding, sparseResidencyBuffer and sparseResidencyAliased, so every heap mirror is a whole copy; the resident heap mirror tests are skipped");
        }
        CopiedTests(*device);
        BudgetEvictionTests(*device, sparse);
        if (sparse) {
            const AddressSpaceLimit limit(1);
            BudgetEvictionTests(*device, false);
        }
        if (sparse) StorageImageTests(*device, AgcDriver::Graphics::StorageTexture::MirrorPublishEnabled() || std::getenv("ANYPS5_TEST_EXPECT_MIRROR_PUBLISH") != nullptr, false);
        if (sparse && AgcDriver::Graphics::StorageTexture::MirrorPublishEnabled()) {
            ReusedBuildPublishTests(*device);
            PublishKeptBytesTests(*device);
            PublishSharedBlockLayerTests(*device);
            PublishLateStoreTests(*device);
            PublishUnsettledTests(*device);
        }
        {
            const AddressSpaceLimit limit(1);
            StorageImageTests(*device, false, true);
        }
        StorageImageZeroStoreTests(*device);
        if (sparse && AgcDriver::Graphics::StorageTexture::MirrorPublishEnabled()) PublishedImageGuestStoreTests(*device);
        for (const bool copied : {false, true}) {
            if (!copied && !sparse) continue;
            for (const bool readFirst : {false, true}) PartialImportTests(*device, copied, readFirst);
        }
        if (sparse) FullDeviceHeapTests(*device);
        if (sparse) FullDeviceHeapPastReserveTests(*device);
        if (sparse) DiscardedBatchTests(*device);
        if (sparse) {
            for (const auto method : {HeapWriteBack::SeparateReadbacks, HeapWriteBack::SharedReadback, HeapWriteBack::DirectRead}) {
                DeclaredResidentWriteBack(*device, method);
            }
        }
        std::puts("resident heap mirror tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
