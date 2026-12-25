#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/PushChannel.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestMirror.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ResidentMirror.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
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
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <functional>
#include <mutex>
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

using AgcDriver::Graphics::GuestMirror;
using AgcDriver::Graphics::Require;
using State = AgcDriver::Graphics::GuestMirrorTable::State;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 64;
constexpr std::uint64_t Block = 65536;
constexpr std::uint64_t HeapBlocks = 32;
constexpr std::uint64_t HeapBytes = HeapBlocks * Block;
constexpr std::uint64_t Slots = 4;
constexpr std::uint64_t ViewOffset = 0x100;
constexpr int Attempts = 8;

alignas(256) constexpr std::array<std::uint32_t, 7> CopyCode{0x34060082, 0xe0301000, 0x80000403, 0xbf8c3f70, 0xe0701000, 0x80010403, 0xbf810000};
alignas(256) constexpr std::array<std::uint32_t, 7> LoadCode{0x34020082, 0xdc308000, 0x03000001, 0xbf8c3f70, 0xe0701000, 0x80010301, 0xbf810000};
alignas(256) constexpr std::array<std::uint32_t, 6> StoreCode{0x34020082, 0x380402ff, 0x5a000000, 0xdc708000, 0x00000201, 0xbf810000};

class OutputBlock {
public:
    OutputBlock() {
#ifdef _WIN32
        block = static_cast<std::uint32_t*>(VirtualAlloc(nullptr, Block, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint32_t*>(std::aligned_alloc(Block, Block));
#endif
        Require(block != nullptr, "guest mirror: cannot allocate the output block");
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
    explicit GuestHeap(bool writable) {
#ifdef _WIN32
        raw = GuestArena::GuestArenaAllocate_nid_postfix(HeapBytes, Block);
        Require(raw != nullptr, "guest mirror: cannot allocate the guest heap");
        base = static_cast<std::uint8_t*>(raw);
        GuestArena::GuestArenaCommit_nid_postfix(raw, HeapBytes, PAGE_READWRITE, HeapBytes);
#else
        raw = mmap(nullptr, HeapBytes + Block, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        Require(raw != MAP_FAILED, "guest mirror: cannot map the guest heap");
        base = reinterpret_cast<std::uint8_t*>((reinterpret_cast<std::uintptr_t>(raw) + Block - 1) / Block * Block);
#endif
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(base, HeapBytes);
        GuestAllocations::Mutation().Add(base, HeapBytes, true, writable, true);
    }

    ~GuestHeap() {
        GuestAllocations::Mutation().Remove(base);
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(base, HeapBytes);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(raw, HeapBytes);
        GuestArena::GuestArenaRelease_nid_postfix(raw, HeapBytes);
#else
        munmap(raw, HeapBytes + Block);
#endif
    }

    GuestHeap(const GuestHeap&) = delete;
    GuestHeap& operator=(const GuestHeap&) = delete;

    std::uint64_t Address() const { return reinterpret_cast<std::uintptr_t>(base); }
    std::uint64_t At(std::uint64_t block) const { return Address() + block * Block + ViewOffset; }

    void Fill(std::uint64_t block, std::uint32_t seed) const {
        for (std::uint32_t thread = 0; thread < Threads; ++thread) Store(block * Block + ViewOffset + thread * sizeof(std::uint32_t), seed + thread);
    }

    void Store(std::uint64_t offset, std::uint32_t value) const { std::memcpy(base + offset, &value, sizeof(value)); }

    std::uint32_t Load(std::uint64_t offset) const {
        std::uint32_t value = 0;
        std::memcpy(&value, base + offset, sizeof(value));
        return value;
    }

private:
    void* raw = nullptr;
    std::uint8_t* base = nullptr;
};

std::array<std::uint32_t, 4> BufferDescriptor(std::uint64_t address, std::uint32_t bytes) {
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::string Hex(std::uint64_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llx", static_cast<unsigned long long>(value));
    return text;
}

std::string StateName(State state) {
    static constexpr std::array<const char*, 8> names{"absent", "requested", "binding", "bound", "resident", "retiring", "unbinding", "refused"};
    return names[static_cast<std::size_t>(state)];
}

void DispatchLocked(AgcDriver::VulkanDevice& device, const std::function<void()>& dispatch) {
    const std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
    dispatch();
    device.WaitIdle();
}

ShaderRecompiler::RecompileResult Compile(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const std::vector<std::uint32_t>& userData) {
    const std::array<ShaderRecompiler::MemoryRegion, 1> regions{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, regions},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

void Run(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const std::vector<std::uint32_t>& userData) {
    const auto result = Compile(device, code, userData);
    DispatchLocked(device, [&] { device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data())); });
}

class Mirror {
public:
    explicit Mirror(AgcDriver::VulkanDevice& device) : device(device) {}

    std::shared_ptr<GuestMirror> Get() const {
        auto mirror = GuestMirror::Existing(device.graphicsContext().device);
        Require(mirror != nullptr, "guest mirror: no guest mirror was made for the device");
        return mirror;
    }

    State StateOf(std::uint64_t address) const {
        return Get()->StateForTests(address);
    }

    GuestMirror::Statistics Counters() const {
        return Get()->Counters();
    }

    void Settle() const {
        if (auto mirror = GuestMirror::Existing(device.graphicsContext().device); mirror != nullptr) mirror->WaitIdleForTests();
    }

private:
    AgcDriver::VulkanDevice& device;
};

void CopyView(AgcDriver::VulkanDevice& device, std::uint64_t source, const OutputBlock& output) {
    std::fill(output.Data(), output.Data() + Threads, 0xdeadbeefu);
    std::vector<std::uint32_t> userData(8, 0u);
    const auto in = BufferDescriptor(source, static_cast<std::uint32_t>(Threads * sizeof(std::uint32_t)));
    const auto out = BufferDescriptor(reinterpret_cast<std::uintptr_t>(output.Data()), static_cast<std::uint32_t>(Threads * sizeof(std::uint32_t)));
    std::copy(in.begin(), in.end(), userData.begin());
    std::copy(out.begin(), out.end(), userData.begin() + 4);
    Run(device, CopyCode, userData);
}

class RepeatedView {
public:
    RepeatedView(AgcDriver::VulkanDevice& device, std::uint64_t source, const OutputBlock& output) : device(device), output(output) {
        std::vector<std::uint32_t> userData(8, 0u);
        const auto in = BufferDescriptor(source, static_cast<std::uint32_t>(Threads * sizeof(std::uint32_t)));
        const auto out = BufferDescriptor(reinterpret_cast<std::uintptr_t>(output.Data()), static_cast<std::uint32_t>(Threads * sizeof(std::uint32_t)));
        std::copy(in.begin(), in.end(), userData.begin());
        std::copy(out.begin(), out.end(), userData.begin() + 4);
        result = Compile(device, CopyCode, userData);
    }

    void Run() const {
        std::fill(output.Data(), output.Data() + Threads, 0xdeadbeefu);
        DispatchLocked(device, [&] { device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(CopyCode.data())); });
    }

private:
    AgcDriver::VulkanDevice& device;
    const OutputBlock& output;
    ShaderRecompiler::RecompileResult result;
};

void CopyViewRepeated(AgcDriver::VulkanDevice& device, std::uint64_t source, const OutputBlock& output, int times, const std::function<void(int)>& after) {
    std::vector<std::uint32_t> userData(8, 0u);
    const auto in = BufferDescriptor(source, static_cast<std::uint32_t>(Threads * sizeof(std::uint32_t)));
    const auto out = BufferDescriptor(reinterpret_cast<std::uintptr_t>(output.Data()), static_cast<std::uint32_t>(Threads * sizeof(std::uint32_t)));
    std::copy(in.begin(), in.end(), userData.begin());
    std::copy(out.begin(), out.end(), userData.begin() + 4);
    const auto result = Compile(device, CopyCode, userData);
    for (int time = 0; time < times; ++time) {
        std::fill(output.Data(), output.Data() + Threads, 0xdeadbeefu);
        DispatchLocked(device, [&] { device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(CopyCode.data())); });
        after(time);
    }
}

void LoadAddress(AgcDriver::VulkanDevice& device, std::uint64_t source, const OutputBlock& output) {
    std::fill(output.Data(), output.Data() + Threads, 0xdeadbeefu);
    std::vector<std::uint32_t> userData(8, 0u);
    userData[0] = static_cast<std::uint32_t>(source);
    userData[1] = static_cast<std::uint32_t>(source >> 32u);
    const auto out = BufferDescriptor(reinterpret_cast<std::uintptr_t>(output.Data()), static_cast<std::uint32_t>(Threads * sizeof(std::uint32_t)));
    std::copy(out.begin(), out.end(), userData.begin() + 4);
    Run(device, LoadCode, userData);
}

void RequireRead(const OutputBlock& output, std::uint32_t seed, const std::string& what) {
    for (std::uint32_t thread = 0; thread < Threads; ++thread) {
        Require(output.Data()[thread] == seed + thread, "guest mirror: " + what + " read " + Hex(output.Data()[thread]) + " for thread " + std::to_string(thread) + ", expected " + Hex(seed + thread));
    }
}

void UntilResident(const Mirror& mirror, std::uint64_t address, const std::function<void()>& read, const std::string& what) {
    for (int attempt = 0; attempt < Attempts; ++attempt) {
        read();
        mirror.Settle();
        if (mirror.StateOf(address) == State::Resident) return;
    }
    Require(false, "guest mirror: " + what + " left its block " + StateName(mirror.StateOf(address)) + " after " + std::to_string(Attempts) + " reads");
}

void ViewAfterTitleWriteTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output) {
    const Mirror mirror(device);
    heap.Fill(0, 0x10000000u);
    CopyView(device, heap.At(0), output);
    RequireRead(output, 0x10000000u, "the first read of a V# range");
    const auto first = mirror.Counters();
    Require(mirror.StateOf(heap.At(0)) == State::Resident && first.firstUses == 1 && first.served == 1, "guest mirror: the first V# read of a block was not served from the mirror (" + StateName(mirror.StateOf(heap.At(0))) + ", " + std::to_string(first.firstUses) + " first uses, " + std::to_string(first.served) + " views served)");
    Require(first.orderedBinds != 0 && first.threadBinds == 0, "guest mirror: the first use bound its block on the binder thread, not in GPU order");
    const auto before = mirror.Counters();
    CopyView(device, heap.At(0), output);
    RequireRead(output, 0x10000000u, "a V# read of a resident block");
    const auto served = mirror.Counters();
    Require(served.served > before.served, "guest mirror: a V# range in a resident block was not bound to the mirror");
    heap.Fill(0, 0x20000000u);
    CopyView(device, heap.At(0), output);
    RequireRead(output, 0x20000000u, "a V# read of a resident block after a title write");
    const auto after = mirror.Counters();
    Require(after.pageUploads > served.pageUploads && after.served > served.served, "guest mirror: the title's write into a resident block was not pushed to the mirror as a dirty page (" + std::to_string(after.pageUploads - served.pageUploads) + " pages uploaded)");
    Require(after.table.filled == served.table.filled, "guest mirror: a title write refilled the whole block instead of pushing its page");
    const auto reuse = mirror.Counters();
    CopyViewRepeated(device, heap.At(0), output, 3, [&](int time) {
        RequireRead(output, time < 2 ? 0x20000000u : 0x21000000u, time < 2 ? "a repeated V# read of a resident block" : "a reused V# read of a resident block after a title write");
        if (time == 1) heap.Fill(0, 0x21000000u);
    });
    const auto reused = mirror.Counters();
    Require(reused.reused >= 2 && reused.served == reuse.served + 1, "guest mirror: a repeated dispatch whose V# range the mirror serves was uploaded again instead of reused (" + std::to_string(reused.reused - reuse.reused) + " reuses, " + std::to_string(reused.served - reuse.served) + " uploads)");
    std::cout << "a V# range in a resident block reads from the mirror, its dispatch is reused, and a title write reaches it as a dirty page\n";
}

void AddressReadTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output) {
    const Mirror mirror(device);
    heap.Fill(1, 0x30000000u);
    const auto before = mirror.Counters();
    LoadAddress(device, heap.At(1), output);
    RequireRead(output, 0x30000000u, "an address read that missed the residency table");
    const auto missed = mirror.Counters();
    Require(missed.shaderMisses > before.shaderMisses, "guest mirror: an address read of a block that was not resident recorded no miss");
    Require(mirror.StateOf(heap.At(1)) != State::Absent, "guest mirror: an address read's miss did not request its block");
    UntilResident(mirror, heap.At(1), [&] {
        LoadAddress(device, heap.At(1), output);
        RequireRead(output, 0x30000000u, "an address read while its block became resident");
    }, "an address read");
    const auto resident = mirror.Counters();
    LoadAddress(device, heap.At(1), output);
    RequireRead(output, 0x30000000u, "an address read of a resident block");
    const auto hit = mirror.Counters();
    Require(hit.shaderMisses == resident.shaderMisses, "guest mirror: an address read of a resident block recorded " + std::to_string(hit.shaderMisses - resident.shaderMisses) + " misses");
    heap.Fill(1, 0x40000000u);
    LoadAddress(device, heap.At(1), output);
    RequireRead(output, 0x40000000u, "an address read of a resident block after a title write");
    Require(mirror.Counters().shaderMisses == resident.shaderMisses, "guest mirror: an address read after a title write missed the residency table");
    std::cout << "an address read finds a resident block with one table load and sees the title's writes\n";
}

void EvictionTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output) {
    const Mirror mirror(device);
    constexpr std::uint64_t First = 4;
    for (std::uint64_t block = First; block < First + Slots + 1; ++block) {
        heap.Fill(block, 0x50000000u + static_cast<std::uint32_t>(block << 16u));
        UntilResident(mirror, heap.At(block), [&] {
            CopyView(device, heap.At(block), output);
            RequireRead(output, 0x50000000u + static_cast<std::uint32_t>(block << 16u), "a V# read of block " + std::to_string(block));
            const auto held = AgcDriver::Graphics::GuestMirrorHeldBytes();
            Require(held <= Slots * Block, "guest mirror: " + std::to_string(held) + " bytes were held against a budget of " + std::to_string(Slots * Block));
        }, "reading block " + std::to_string(block));
    }
    const auto counts = mirror.Counters();
    Require(counts.evicted != 0 && counts.residentBlocks <= Slots, "guest mirror: " + std::to_string(Slots + 1) + " resident blocks fit a budget of " + std::to_string(Slots) + " slots (" + std::to_string(counts.evicted) + " evicted)");
    std::uint64_t evicted = HeapBlocks;
    for (std::uint64_t block = 0; block < First + Slots; ++block) {
        if (mirror.StateOf(heap.At(block)) != State::Resident) evicted = std::min(evicted, block);
    }
    Require(evicted < First + Slots, "guest mirror: no earlier block left the mirror for the last one");
    heap.Fill(evicted, 0x60000000u);
    UntilResident(mirror, heap.At(evicted), [&] {
        CopyView(device, heap.At(evicted), output);
        RequireRead(output, 0x60000000u, "a V# read of an evicted block written by the title while it was out");
    }, "reading the evicted block again");
    const auto again = mirror.Counters();
    CopyView(device, heap.At(evicted), output);
    RequireRead(output, 0x60000000u, "a V# read of a block resident again after its eviction");
    Require(mirror.Counters().served > again.served, "guest mirror: a block resident again after its eviction was not served from the mirror");
    std::cout << "a block past the budget evicts the least recently used one, which becomes resident again with the title's writes\n";
}

void AgeTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output) {
    const Mirror mirror(device);
    constexpr std::uint64_t Address = 24;
    heap.Fill(Address, 0x71000000u);
    UntilResident(mirror, heap.At(Address), [&] {
        LoadAddress(device, heap.At(Address), output);
        RequireRead(output, 0x71000000u, "an address read of the block read only by address");
    }, "an address read of the block read only by address");
    const RepeatedView oldest(device, heap.At(Address + 1), output);
    for (std::uint64_t block = Address + 1; block < Address + Slots; ++block) {
        heap.Fill(block, 0x72000000u + static_cast<std::uint32_t>(block << 16u));
        UntilResident(mirror, heap.At(block), [&] {
            if (block == Address + 1) oldest.Run();
            else CopyView(device, heap.At(block), output);
            RequireRead(output, 0x72000000u + static_cast<std::uint32_t>(block << 16u), "a V# read of block " + std::to_string(block));
        }, "a V# read of block " + std::to_string(block));
    }
    Require(mirror.StateOf(heap.At(Address)) == State::Resident, "guest mirror: the block read only by address left the mirror before the V#-only blocks filled it");
    const auto before = mirror.Counters();
    LoadAddress(device, heap.At(Address), output);
    RequireRead(output, 0x71000000u, "an address read of a resident block");
    Require(mirror.Counters().shaderHits > before.shaderHits, "guest mirror: an address read of a resident block reported no hit");
    const auto last = Address + Slots;
    heap.Fill(last, 0x73000000u);
    UntilResident(mirror, heap.At(last), [&] {
        CopyView(device, heap.At(last), output);
        RequireRead(output, 0x73000000u, "a V# read past the budget");
    }, "a V# read past the budget");
    Require(mirror.StateOf(heap.At(Address)) == State::Resident, "guest mirror: the block read only by address was evicted before an older V#-only block");
    Require(mirror.StateOf(heap.At(Address + 1)) != State::Resident, "guest mirror: the oldest V#-only block survived the eviction");
    heap.Fill(Address + 1, 0x75000000u);
    const auto again = mirror.Counters();
    for (int attempt = 0; attempt < Attempts && mirror.Counters().served == again.served; ++attempt) {
        oldest.Run();
        RequireRead(output, 0x75000000u, "a cached V# dispatch whose block was evicted");
        mirror.Settle();
    }
    Require(mirror.Counters().served > again.served, "guest mirror: a cached V# dispatch whose block was evicted was not built again over the mirror");
    std::cout << "an address read refreshes its block's age, so a block read only by address outlives an older V#-only block\n";
}

void HeapRefusalTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output) {
    const Mirror mirror(device);
    for (std::uint64_t block = 8; AgcDriver::Graphics::GuestMirrorHeldBytes() < Slots * Block && block < 16; ++block) {
        heap.Fill(block, 0x74000000u);
        UntilResident(mirror, heap.At(block), [&] { CopyView(device, heap.At(block), output); }, "filling the budget");
    }
    Require(AgcDriver::Graphics::GuestMirrorHeldBytes() == Slots * Block, "guest mirror: the guest mirror does not hold the whole budget before a heap mirror asks for it");
    const GuestHeap mirrored(true);
    constexpr std::uint64_t Target = 3 * Block + 0x200;
    mirrored.Store(Target - sizeof(std::uint32_t), 0x11111111u);
    AgcDriver::Graphics::SetHostImportBudget(AgcDriver::Graphics::HostImportLiveBytes() + Block);
    const auto before = mirror.Counters();
    bool held = false;
    std::vector<std::uint32_t> userData(8, 0u);
    userData[0] = static_cast<std::uint32_t>(mirrored.Address() + Target);
    userData[1] = static_cast<std::uint32_t>((mirrored.Address() + Target) >> 32u);
    for (int attempt = 0; attempt < Attempts && !held; ++attempt) {
        Run(device, StoreCode, userData);
        for (std::uint32_t thread = 0; thread < Threads; ++thread) {
            Require(mirrored.Load(Target + thread * sizeof(std::uint32_t)) == (0x5a000000u | (thread * 4u)), "guest mirror: a store into a heap that waits for the guest mirror's bytes did not reach guest memory for thread " + std::to_string(thread));
        }
        Require(mirrored.Load(Target - sizeof(std::uint32_t)) == 0x11111111u, "guest mirror: a store into a heap that waits for the guest mirror's bytes changed a dword no thread stored to");
        mirror.Settle();
        held = AgcDriver::Graphics::HeapMirrorsWithin(mirrored.Address(), mirrored.Address() + HeapBytes).mirrors == 1;
        const auto total = AgcDriver::Graphics::MirrorCounters().heapBytes + AgcDriver::Graphics::GuestMirrorHeldBytes();
        Require(total <= Slots * Block, "guest mirror: heap and guest mirrors hold " + std::to_string(total) + " bytes against a budget of " + std::to_string(Slots * Block));
    }
    AgcDriver::Graphics::SetHostImportBudget(0);
    Require(held, "guest mirror: a heap mirror refused while guest mirror blocks held the budget was never made");
    const auto after = mirror.Counters();
    Require(after.evicted + after.reclaimed > before.evicted + before.reclaimed, "guest mirror: the guest mirror gave no block up for the heap mirror");
    std::cout << "a heap mirror that finds the budget held by guest mirror blocks gets it once the guest mirror gives blocks up, and the two stay within the budget\n";
}

void MissFallbackTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const GuestHeap& written, const OutputBlock& output) {
    const Mirror mirror(device);
    std::vector<std::uint32_t> userData(8, 0u);
    const auto target = written.At(2);
    userData[0] = static_cast<std::uint32_t>(target);
    userData[1] = static_cast<std::uint32_t>(target >> 32u);
    Run(device, StoreCode, userData);
    for (int attempt = 0; attempt < 3; ++attempt) {
        LoadAddress(device, target, output);
        for (std::uint32_t thread = 0; thread < Threads; ++thread) {
            Require(output.Data()[thread] == (0x5a000000u | (thread * 4u)), "guest mirror: an address read of a block the GPU wrote read " + Hex(output.Data()[thread]) + " for thread " + std::to_string(thread));
        }
        mirror.Settle();
    }
    const auto state = mirror.StateOf(target);
    Require(state == State::Refused, "guest mirror: a block the GPU wrote was left " + StateName(state) + ", not refused");
    heap.Fill(20, 0x70000000u);
    const auto before = mirror.Counters();
    LoadAddress(device, heap.At(20), output);
    RequireRead(output, 0x70000000u, "an address read that took the range table after a miss");
    Require(mirror.Counters().shaderMisses > before.shaderMisses, "guest mirror: a miss in the residency table set no fault bit");
    std::cout << "a miss and a block the GPU wrote both take the range table and read the guest's bytes\n";
}

void BinderThreadTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output) {
    const Mirror mirror(device);
    heap.Fill(0, 0x80000000u);
    {
        const std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        CopyView(device, heap.At(0), output);
        RequireRead(output, 0x80000000u, "a V# read whose bind waits on the binder thread");
        Require(mirror.StateOf(heap.At(0)) == State::Binding, "guest mirror: a block whose bind waits for the GPU lock is " + StateName(mirror.StateOf(heap.At(0))) + ", not binding");
        mirror.Get()->NoteGpuWrite(heap.At(0), heap.At(0) + sizeof(std::uint32_t));
        CopyView(device, heap.At(0), output);
        RequireRead(output, 0x80000000u, "a V# read of a block refused while it was binding");
    }
    for (int attempt = 0; attempt < Attempts && AgcDriver::Graphics::GuestMirrorHeldBytes() != 0; ++attempt) {
        mirror.Settle();
        CopyView(device, heap.At(0), output);
        RequireRead(output, 0x80000000u, "a V# read of a refused block");
        mirror.Settle();
    }
    Require(mirror.StateOf(heap.At(0)) == State::Refused && AgcDriver::Graphics::GuestMirrorHeldBytes() == 0, "guest mirror: a block refused while it was binding is " + StateName(mirror.StateOf(heap.At(0))) + " and the mirror still holds " + std::to_string(AgcDriver::Graphics::GuestMirrorHeldBytes()) + " bytes");
    heap.Fill(1, 0x81000000u);
    UntilResident(mirror, heap.At(1), [&] {
        CopyView(device, heap.At(1), output);
        RequireRead(output, 0x81000000u, "a V# read of a block bound on the binder thread");
    }, "a V# read bound on the binder thread");
    heap.Fill(1, 0x82000000u);
    CopyView(device, heap.At(1), output);
    RequireRead(output, 0x82000000u, "a V# read after a title write into a block bound on the binder thread");
    const auto counts = mirror.Counters();
    Require(counts.threadBinds != 0 && counts.orderedBinds == 0, "guest mirror: without timeline semaphores a block was not bound on the binder thread");
    std::cout << "a block refused while its bind waited on the binder thread gives its memory back\n";
}

void UnarmedTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output) {
    for (std::uint32_t round = 0; round < 3; ++round) {
        const auto view = 0x90000000u + (round << 20u);
        const auto load = 0xa0000000u + (round << 20u);
        heap.Fill(0, view);
        heap.Fill(1, load);
        CopyView(device, heap.At(0), output);
        RequireRead(output, view, "a V# read of memory no write trap covers");
        LoadAddress(device, heap.At(1), output);
        RequireRead(output, load, "an address read of memory no write trap covers");
    }
    Require(GuestMirror::Existing(device.graphicsContext().device) == nullptr && AgcDriver::Graphics::GuestMirrorHeldBytes() == 0, "guest mirror: a mirror was made although no guest page can be armed");
    Require(!AgcDriver::PushChannel::Live(), "guest mirror: the push channel has a subscriber although no guest page can be armed");
    std::cout << "with no guest page to arm there is no mirror and no push channel subscriber, and reads see every title write\n";
}

void DiscardBatch(const std::function<void()>& read) {
    AgcDriver::Graphics::Recorder::FailNextSubmitsForTest(1u);
    bool discarded = false;
    try {
        read();
    } catch (const std::exception& error) {
        discarded = std::string(error.what()).find("injected failure") != std::string::npos;
    }
    AgcDriver::Graphics::Recorder::FailNextSubmitsForTest(0u);
    Require(discarded, "guest mirror: the batch was not discarded");
}

void DiscardedFirstBatchTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output) {
    heap.Fill(0, 0xb0000000u);
    DiscardBatch([&] { CopyView(device, heap.At(0), output); });
    const Mirror mirror(device);
    Require(mirror.StateOf(heap.At(0)) == State::Resident, "guest mirror: the discarded batch did not fill the first block (" + StateName(mirror.StateOf(heap.At(0))) + ")");
    CopyView(device, heap.At(0), output);
    RequireRead(output, 0xb0000000u, "a V# read of a block whose fill was discarded");
    const auto before = mirror.Counters();
    LoadAddress(device, heap.At(0), output);
    RequireRead(output, 0xb0000000u, "an address read of a block whose table entry was discarded");
    Require(mirror.Counters().shaderMisses == before.shaderMisses, "guest mirror: an address read of a block whose table entry was discarded missed the residency table");
    heap.Fill(1, 0xb1000000u);
    LoadAddress(device, heap.At(1), output);
    RequireRead(output, 0xb1000000u, "an address read after the batch that cleared the residency table was discarded");
    Require(mirror.Counters().shaderMisses > before.shaderMisses, "guest mirror: the residency table was not cleared again after its batch was discarded");
    std::cout << "a discarded batch's table clear, block fill and table entry are recorded again\n";
}

void DiscardedPagesTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output) {
    const Mirror mirror(device);
    heap.Fill(0, 0xb2000000u);
    UntilResident(mirror, heap.At(0), [&] { CopyView(device, heap.At(0), output); }, "a V# read before the discarded batch");
    RequireRead(output, 0xb2000000u, "a V# read before the discarded batch");
    const auto before = mirror.Counters();
    heap.Fill(0, 0xb3000000u);
    DiscardBatch([&] { CopyView(device, heap.At(0), output); });
    Require(mirror.Counters().pageUploads > before.pageUploads, "guest mirror: the discarded batch uploaded no dirty page");
    CopyView(device, heap.At(0), output);
    RequireRead(output, 0xb3000000u, "a V# read of a block whose dirty pages were discarded");
    LoadAddress(device, heap.At(0), output);
    RequireRead(output, 0xb3000000u, "an address read of a block whose dirty pages were discarded");
    Require(mirror.Counters().table.filled == before.table.filled, "guest mirror: discarded dirty pages refilled the whole block");
    std::cout << "a discarded batch's dirty pages are uploaded again\n";
}

void UnarmableBlockTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output) {
    const Mirror mirror(device);
    GuestArena::GuestArenaSetArmGate_nid_no_patch(nullptr);
    const auto before = mirror.Counters();
    for (std::uint32_t round = 0; round < 3; ++round) {
        const auto view = 0x90000000u + (round << 20u);
        const auto load = 0xa0000000u + (round << 20u);
        heap.Fill(30, view);
        heap.Fill(31, load);
        CopyView(device, heap.At(30), output);
        RequireRead(output, view, "a V# read of a block that cannot be armed");
        LoadAddress(device, heap.At(31), output);
        RequireRead(output, load, "an address read of a block that cannot be armed");
        mirror.Settle();
    }
    const auto after = mirror.Counters();
    Require(mirror.StateOf(heap.At(30)) == State::Refused && mirror.StateOf(heap.At(31)) == State::Refused, "guest mirror: blocks that cannot be armed are " + StateName(mirror.StateOf(heap.At(30))) + " and " + StateName(mirror.StateOf(heap.At(31))) + ", not refused");
    Require(after.orderedBinds == before.orderedBinds && after.threadBinds == before.threadBinds && after.served == before.served, "guest mirror: a block that cannot be armed was given device memory");
    std::cout << "a block that cannot be armed is refused before it gets device memory, and its reads see every title write\n";
}

}

int main(int argc, char** argv) {
    try {
        const bool binderThread = argc > 1 && std::string_view(argv[1]) == "--binder-thread";
        const bool unarmed = argc > 1 && std::string_view(argv[1]) == "--unarmed";
        const bool discardedFirst = argc > 1 && std::string_view(argv[1]) == "--discarded-first-batch";
        const bool graphicsQueue = argc > 1 && std::string_view(argv[1]) == "--graphics-queue-binds";
        GuestMirror::SetGraphicsQueueBindsForTests(graphicsQueue || binderThread);
        if (!GuestMirror::Enabled()) {
            std::puts("skipped, the guest mirror is off: APS5_NO_GUEST_MIRROR is set or the system cannot arm guest pages");
            return VulkanTestSkipped;
        }
        AgcDriver::Graphics::SetHeapMirrorBudget(Slots * Block);
        std::unique_lock setup(AgcDriver::GuestMemory::GpuMutex());
        const auto device = OpenVulkanTestDevice();
        setup.unlock();
        if (!device) return VulkanTestSkipped;
        const auto context = device->graphicsContext();
        if (!context.sparseBinding || !context.sparseResidencyBuffer || !context.bufferDeviceAddress) {
            std::puts("skipped, the device has no sparse residency buffers or buffer device addresses: the guest mirror is not made");
            return VulkanTestSkipped;
        }
#ifdef _WIN32
        const bool watched = GuestArena::GuestArenaWriteWatched_nid_postfix();
#else
        const bool watched = GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix();
#endif
        if (!watched) {
            std::puts("skipped, no guest write watch: the guest mirror arms write traps");
            return VulkanTestSkipped;
        }
        GuestArena::GuestArenaSetArmGate_nid_no_patch([] { return AgcDriver::Graphics::RuntimeSwitches::Set(AgcDriver::Graphics::RuntimeSwitch::ArmBlocks); });
        const GuestHeap heap(false);
        const GuestHeap written(true);
        const OutputBlock output;
        if (binderThread) {
            BinderThreadTests(*device, heap, output);
            std::puts("guest mirror binder thread tests passed");
            return 0;
        }
        if (unarmed) {
            UnarmedTests(*device, heap, output);
            std::puts("guest mirror unarmed tests passed");
            return 0;
        }
        if (discardedFirst) {
            DiscardedFirstBatchTests(*device, heap, output);
            std::puts("guest mirror discarded first batch tests passed");
            return 0;
        }
        ViewAfterTitleWriteTests(*device, heap, output);
        DiscardedPagesTests(*device, heap, output);
        const auto window = Mirror(*device).Get();
        Require(window->Contains(heap.Address(), heap.Address() + HeapBytes), "guest mirror: the mirror's window " + Hex(window->Base()) + "+" + Hex(window->Bytes()) + " does not hold the test heap at " + Hex(heap.Address()));
        AddressReadTests(*device, heap, output);
        EvictionTests(*device, heap, output);
        AgeTests(*device, heap, output);
        HeapRefusalTests(*device, heap, output);
        if (window->Contains(written.Address(), written.Address() + HeapBytes)) MissFallbackTests(*device, heap, written, output);
        else std::puts("skipped the GPU-written block: the writable heap lies outside the mirror's window");
#ifdef _WIN32
        UnarmableBlockTests(*device, heap, output);
#endif
        const auto counts = Mirror(*device).Counters();
        const bool ownQueue = context.sparseQueue != VK_NULL_HANDLE && !graphicsQueue;
        std::printf("guest mirror binds: %llu on the sparse queue, %llu on the graphics queue under the device lock\n", static_cast<unsigned long long>(counts.sparseQueueSubmits), static_cast<unsigned long long>(counts.graphicsQueueSubmits));
        Require(ownQueue ? counts.sparseQueueSubmits != 0 && counts.graphicsQueueSubmits == 0 : counts.graphicsQueueSubmits != 0 && counts.sparseQueueSubmits == 0, std::string("guest mirror: binds did not all go to the ") + (ownQueue ? "sparse queue" : "graphics queue"));
        std::puts("guest mirror tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
