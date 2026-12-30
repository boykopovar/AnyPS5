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
#include "tests/TemporaryFile.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <io.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::GuestMirror;
using AgcDriver::Graphics::GuestMirrorWaits;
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

struct Skipped : std::runtime_error {
    using std::runtime_error::runtime_error;
};

alignas(256) constexpr std::array<std::uint32_t, 7> CopyCode{0x34060082, 0xe0301000, 0x80000403, 0xbf8c3f70, 0xe0701000, 0x80010403, 0xbf810000};
alignas(256) constexpr std::array<std::uint32_t, 7> StoreByAddressCode{0x34060082, 0xe0301000, 0x80000403, 0xbf8c3f70, 0xdc708000, 0x00040403, 0xbf810000};
alignas(256) constexpr std::array<std::uint32_t, 7> LoadCode{0x34020082, 0xdc308000, 0x03000001, 0xbf8c3f70, 0xe0701000, 0x80010301, 0xbf810000};
alignas(256) constexpr std::array<std::uint32_t, 6> StoreCode{0x34020082, 0x380402ff, 0x5a000000, 0xdc708000, 0x00000201, 0xbf810000};

alignas(256) constexpr std::array<std::uint32_t, 7> ViewToAddressCode{0x34060082, 0xe0301000, 0x80000403, 0xbf8c3f70, 0xdc708000, 0x00040403, 0xbf810000};

class StderrCapture {
public:
    StderrCapture() {
        std::fflush(stderr);
        file = TemporaryFile::Open();
        Require(file != nullptr, "guest mirror: cannot capture the fault report");
#ifdef _WIN32
        saved = _dup(_fileno(stderr));
        _dup2(_fileno(file), _fileno(stderr));
#else
        saved = dup(fileno(stderr));
        dup2(fileno(file), fileno(stderr));
#endif
    }
    std::string Finish() {
        std::fflush(stderr);
#ifdef _WIN32
        _dup2(saved, _fileno(stderr));
        _close(saved);
#else
        dup2(saved, fileno(stderr));
        close(saved);
#endif
        std::rewind(file);
        std::string text;
        std::array<char, 4096> buffer{};
        for (std::size_t read = 0; (read = std::fread(buffer.data(), 1, buffer.size(), file)) != 0;) text.append(buffer.data(), read);
        std::fclose(file);
        std::fwrite(text.data(), 1, text.size(), stderr);
        return text;
    }
private:
    std::FILE* file = nullptr;
    int saved = -1;
};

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
    std::uint64_t Address() const { return reinterpret_cast<std::uintptr_t>(block); }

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
        this->writable = writable;
        Register();
    }

    ~GuestHeap() {
        if (registered) Unregister();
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

    void Register() {
        GuestAllocations::Mutation().Add(base, HeapBytes, true, writable, true);
        registered = true;
    }

    void Unregister() {
        GuestAllocations::Mutation().Remove(base);
        registered = false;
    }

    void Remap(bool writableNow) {
        Unregister();
        writable = writableNow;
        Register();
    }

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
    bool writable = false;
    bool registered = false;
};

#ifdef _WIN32
class SharedViews {
public:
    static constexpr std::size_t Bytes = 4 * Block;

    SharedViews() {
        section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, static_cast<DWORD>(Bytes), nullptr);
        Require(section != nullptr, "guest mirror: cannot create the section behind two guest views");
        read = map();
        GuestAllocations::Mutation().Add(read, Bytes, true, false, true);
    }

    ~SharedViews() {
        for (auto* view : {read, written}) {
            if (view == nullptr) continue;
            GuestAllocations::Mutation().Remove(view);
            GuestArena::GuestArenaReset_nid_postfix(view, Bytes);
            GuestArena::GuestArenaRelease_nid_postfix(view, Bytes);
        }
        GuestArena::GuestArenaForgetSection_nid_postfix(section);
        CloseHandle(section);
    }

    SharedViews(const SharedViews&) = delete;
    SharedViews& operator=(const SharedViews&) = delete;

    void MapWritten() {
        written = map();
        GuestAllocations::Mutation().Add(written, Bytes, true, true, true);
    }

    void UnmapWritten() {
        auto* view = std::exchange(written, nullptr);
        GuestAllocations::Mutation().Remove(view);
        GuestArena::GuestArenaReset_nid_postfix(view, Bytes);
        GuestArena::GuestArenaRelease_nid_postfix(view, Bytes);
    }

    std::uint64_t Read() const { return reinterpret_cast<std::uintptr_t>(read) + ViewOffset; }
    std::uint64_t Written() const { return reinterpret_cast<std::uintptr_t>(written) + ViewOffset; }

    void Fill(std::uint32_t seed) const {
        for (std::uint32_t thread = 0; thread < Threads; ++thread) {
            const auto value = seed + thread;
            std::memcpy(read + ViewOffset + thread * sizeof(value), &value, sizeof(value));
        }
    }

private:
    std::uint8_t* map() const {
        auto* view = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(Bytes, Block));
        Require(view != nullptr, "guest mirror: cannot allocate a guest view");
        GuestArena::GuestArenaMap_nid_postfix(view, Bytes, section, 0, PAGE_READWRITE);
        return view;
    }

    HANDLE section = nullptr;
    std::uint8_t* read = nullptr;
    std::uint8_t* written = nullptr;
};
#endif

std::array<std::uint32_t, 4> BufferDescriptor(std::uint64_t address, std::uint32_t bytes) {
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::string Hex(std::uint64_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llx", static_cast<unsigned long long>(value));
    return text;
}

std::string StateName(State state) {
    static constexpr std::array<const char*, 9> names{"absent", "requested", "binding", "bound", "resident", "retiring", "unbinding", "waiting", "refused"};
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

void Pass(std::uint64_t milliseconds) {
    static std::uint64_t now = 1000000;
    now += milliseconds;
    GuestMirror::SetClockForTests(now);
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

void CopyBetween(AgcDriver::VulkanDevice& device, std::uint64_t source, std::uint64_t target) {
    std::vector<std::uint32_t> userData(8, 0u);
    const auto in = BufferDescriptor(source, static_cast<std::uint32_t>(Threads * sizeof(std::uint32_t)));
    const auto out = BufferDescriptor(target, static_cast<std::uint32_t>(Threads * sizeof(std::uint32_t)));
    std::copy(in.begin(), in.end(), userData.begin());
    std::copy(out.begin(), out.end(), userData.begin() + 4);
    Run(device, CopyCode, userData);
}

std::vector<std::uint32_t> StoreData(std::uint64_t source, std::uint64_t target) {
    std::vector<std::uint32_t> userData(8, 0u);
    const auto in = BufferDescriptor(source, static_cast<std::uint32_t>(Threads * sizeof(std::uint32_t)));
    std::copy(in.begin(), in.end(), userData.begin());
    userData[4] = static_cast<std::uint32_t>(target);
    userData[5] = static_cast<std::uint32_t>(target >> 32u);
    return userData;
}

void StoreAddress(AgcDriver::VulkanDevice& device, std::uint64_t source, std::uint64_t target) {
    Run(device, StoreByAddressCode, StoreData(source, target));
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

void RequireRefused(const Mirror& mirror, std::uint64_t address, const std::string& what) {
    Require(mirror.Get()->AnyRefused(address, address + 1u) && mirror.StateOf(address) != State::Resident, "guest mirror: " + what + " is " + StateName(mirror.StateOf(address)) + ", not refused");
}

void WindowLimitTests(AgcDriver::VulkanDevice& device) {
    constexpr std::uint64_t Limit = 8 * Block;
    auto context = device.graphicsContext();
    context.maxBufferSize = Limit;
    const std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
    const auto mirror = GuestMirror::For(context);
    Require(mirror != nullptr, "guest mirror: no mirror was made for a device whose buffers hold at most " + std::to_string(Limit) + " bytes");
    const auto bytes = mirror->Bytes();
    AgcDriver::Graphics::ClearGuestMirror(context.device);
    Require(bytes == Limit, "guest mirror: the window is a buffer of " + std::to_string(bytes) + " bytes on a device whose buffers hold at most " + std::to_string(Limit));
    Require(AgcDriver::Graphics::ResidentBuffer::Create(context, 16 * Limit, 2 * Limit, {}) == nullptr, "guest mirror: a heap mirror's sparse buffer was made past the device's largest buffer");
    std::cout << "the mirror's window and a heap mirror's sparse buffer stay within the device's largest buffer\n";
}

void GpuWriteTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const GuestHeap& written, const OutputBlock& output) {
    const Mirror mirror(device);
    const auto target = written.At(6);
    written.Fill(6, 0xc0000000u);
    UntilResident(mirror, target, [&] { CopyView(device, target, output); }, "a V# read of writable memory no GPU work wrote yet");
    RequireRead(output, 0xc0000000u, "a V# read of writable memory no GPU work wrote yet");
    heap.Fill(16, 0xc1000000u);
    CopyBetween(device, heap.At(16), target);
    CopyView(device, target, output);
    RequireRead(output, 0xc1000000u, "a V# read of a resident block after a GPU write into it");
    RequireRefused(mirror, target, "a resident block the GPU wrote");
    std::cout << "a GPU write into a resident block refuses it, and the next read sees the written bytes\n";
}

void MakeResident(AgcDriver::VulkanDevice& device, const GuestHeap& heap, std::uint64_t block, std::uint32_t seed, const OutputBlock& output) {
    const Mirror mirror(device);
    heap.Fill(block, seed);
    UntilResident(mirror, heap.At(block), [&] { CopyView(device, heap.At(block), output); }, "a V# read of block " + std::to_string(block));
}

void ReclaimBeforeRecordTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output) {
    MakeResident(device, heap, 17, 0xc2000000u, output);
    GuestMirror::SetBeforeRecordForTests([&] { static_cast<void>(GuestMirror::ReclaimForHeap(Slots * Block)); });
    CopyView(device, heap.At(17), output);
    RequireRead(output, 0xc2000000u, "a V# read whose block a heap mirror asked for between its build and its commands");
    std::cout << "a block a heap mirror asks for between a build and its commands is still bound when they read it\n";
}

void RefusalBeforeRecordTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output) {
    const Mirror mirror(device);
    MakeResident(device, heap, 18, 0xc3000000u, output);
    GuestMirror::SetBeforeRecordForTests([&] {
        heap.Fill(18, 0xc4000000u);
        mirror.Get()->NoteGpuWrite(heap.At(18), heap.At(18) + sizeof(std::uint32_t));
    });
    CopyView(device, heap.At(18), output);
    RequireRead(output, 0xc4000000u, "a V# read whose block was refused between its build and its commands");
    RequireRefused(mirror, heap.At(18), "a block refused between a build and its commands");
    CopyView(device, heap.At(18), output);
    RequireRead(output, 0xc4000000u, "a V# read of a block refused under an earlier build");
    std::cout << "a block refused between a build and its commands is current when they read it\n";
}

void FillBeforeRecordTests(AgcDriver::VulkanDevice& device, const GuestHeap& written, const OutputBlock& output) {
    const auto target = written.At(7);
    MakeResident(device, written, 7, 0xc5000000u, output);
    bool filled = false;
    GuestMirror::SetBeforeRecordForTests([&] {
        const std::array<std::uint32_t, 4> pattern{0xc6000000u, 0xc6000001u, 0xc6000002u, 0xc6000003u};
        filled = device.FillBuffer(target, Threads * sizeof(std::uint32_t), pattern);
    });
    CopyView(device, target, output);
    Require(filled, "guest mirror: the fill between a build and its commands was not recorded on the GPU");
    for (std::uint32_t thread = 0; thread < Threads; ++thread) {
        Require(output.Data()[thread] == 0xc6000000u + thread % 4u, "guest mirror: a V# read behind a GPU fill recorded after its build read " + Hex(output.Data()[thread]) + " for thread " + std::to_string(thread));
    }
    std::cout << "a GPU fill recorded between a build and its commands is what they read\n";
}

void DropMirror(AgcDriver::VulkanDevice& device) {
    AgcDriver::Graphics::FailResidentBindsForTests(0u, false);
    device.WaitIdle();
    const std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
    AgcDriver::Graphics::ClearGuestMirror(device.graphicsContext().device);
}

void RequireInside(const Mirror& mirror, std::uint64_t begin, std::uint64_t bytes, const std::string& what) {
    if (!mirror.Get()->Contains(begin, begin + bytes)) throw Skipped("skipped, " + what + " lies outside the mirror's window");
}

void RemakeMirrorOver(AgcDriver::VulkanDevice& device, const GuestHeap& heap, std::uint64_t begin, std::uint64_t bytes, const OutputBlock& output, const std::string& what) {
    DropMirror(device);
    MakeResident(device, heap, 0, 0xc6000000u, output);
    RequireInside(Mirror(device), begin, bytes, what);
}

#ifdef _WIN32
void AliasTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output) {
    const Mirror mirror(device);
    SharedViews views;
    RemakeMirrorOver(device, heap, views.Read(), Block, output, "the shared memory that gets a second view");
    views.Fill(0xc7000000u);
    UntilResident(mirror, views.Read(), [&] { CopyView(device, views.Read(), output); }, "a V# read of shared memory with one view");
    RequireRead(output, 0xc7000000u, "a V# read of shared memory with one view");
    views.MapWritten();
    for (const std::uint32_t seed : {0xc8000000u, 0xc9000000u}) {
        heap.Fill(16, seed);
        CopyBetween(device, heap.At(16), views.Written());
        CopyView(device, views.Read(), output);
        RequireRead(output, seed, "a V# read of a block the GPU wrote through a second view");
        LoadAddress(device, views.Read(), output);
        RequireRead(output, seed, "an address read of a block the GPU wrote through a second view");
        mirror.Settle();
    }
    RequireRefused(mirror, views.Read(), "a block with a second guest view");
    std::cout << "a block that gets a second guest view leaves the mirror, and its reads see GPU writes through that view\n";
}
#endif

void UnmapTests(AgcDriver::VulkanDevice& device, const GuestHeap& kept, const OutputBlock& output) {
    const Mirror mirror(device);
    GuestHeap heap(false);
    RemakeMirrorOver(device, kept, heap.Address(), HeapBytes, output, "the heap that is unmapped");
    const auto source = heap.At(3);
    heap.Fill(3, 0xca000000u);
    UntilResident(mirror, source, [&] { LoadAddress(device, source, output); }, "an address read before its memory was unmapped");
    RequireRead(output, 0xca000000u, "an address read before its memory was unmapped");
    heap.Unregister();
    std::string failure;
    StderrCapture log;
    try {
        LoadAddress(device, source, output);
    } catch (const std::exception& error) {
        failure = error.what();
    }
    failure += log.Finish();
    Require(failure.find("BDA access failed") != std::string::npos, "guest mirror: an address read of unmapped memory reported no fault (" + (failure.empty() ? std::string("it read ") + Hex(output.Data()[0]) : failure) + ")");
    Require(mirror.StateOf(source) != State::Resident, "guest mirror: an unmapped block stayed resident");
    heap.Fill(3, 0xcb000000u);
    heap.Register();
    UntilResident(mirror, source, [&] {
        LoadAddress(device, source, output);
        RequireRead(output, 0xcb000000u, "an address read of memory mapped again");
    }, "an address read of memory mapped again");
    std::cout << "an address read of an unmapped block faults although it was resident, and the block returns with its memory\n";
}

void HeapGrowthTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, GuestHeap& written, const OutputBlock& output) {
    const Mirror mirror(device);
    written.Unregister();
    const GuestHeap grown(true);
    AgcDriver::Graphics::SetHostImportBudget(AgcDriver::Graphics::HostImportLiveBytes() + Block);
    std::vector<std::uint32_t> userData(8, 0u);
    const auto store = [&](std::uint64_t block) {
        userData[0] = static_cast<std::uint32_t>(grown.At(block));
        userData[1] = static_cast<std::uint32_t>(grown.At(block) >> 32u);
        Run(device, StoreCode, userData);
        mirror.Settle();
    };
    const auto held = [&] { return AgcDriver::Graphics::HeapMirrorsWithin(grown.Address(), grown.Address() + HeapBytes).bytes; };
    for (std::uint64_t attempt = 0; attempt < Attempts && held() == 0; ++attempt) store(1);
    Require(held() != 0, "guest mirror: the growing heap got no heap mirror");
    for (std::uint64_t block = 3; held() < (Slots - 1) * Block && block < HeapBlocks; block += 2) store(block);
    Require(held() == (Slots - 1) * Block, "guest mirror: the growing heap mirror holds " + std::to_string(held()) + " bytes before the read");
    heap.Fill(19, 0xcc000000u);
    UntilResident(mirror, heap.At(19), [&] { CopyView(device, heap.At(19), output); }, "a V# read beside a growing heap mirror");
    const auto in = BufferDescriptor(heap.At(19), static_cast<std::uint32_t>(Threads * sizeof(std::uint32_t)));
    std::copy(in.begin(), in.end(), userData.begin());
    userData[4] = static_cast<std::uint32_t>(grown.At(30));
    userData[5] = static_cast<std::uint32_t>(grown.At(30) >> 32u);
    Run(device, ViewToAddressCode, userData);
    AgcDriver::Graphics::SetHostImportBudget(0);
    for (std::uint32_t thread = 0; thread < Threads; ++thread) {
        const auto value = grown.Load(30 * Block + ViewOffset + thread * sizeof(std::uint32_t));
        Require(value == 0xcc000000u + thread, "guest mirror: a dispatch that reads the mirror and grows a heap mirror past the budget wrote " + Hex(value) + " for thread " + std::to_string(thread));
    }
    Require(held() == Slots * Block, "guest mirror: the heap mirror did not grow for the dispatch that wrote it (" + std::to_string(held()) + " bytes)");
    for (int attempt = 0; attempt < Attempts && AgcDriver::Graphics::MirrorCounters().heapBytes + AgcDriver::Graphics::GuestMirrorHeldBytes() > Slots * Block; ++attempt) {
        CopyView(device, output.Address(), output);
        mirror.Settle();
    }
    Require(AgcDriver::Graphics::MirrorCounters().heapBytes + AgcDriver::Graphics::GuestMirrorHeldBytes() <= Slots * Block, "guest mirror: the heap and guest mirrors stayed past their budget after the dispatch that needed both");
    written.Register();
    std::cout << "a dispatch whose write grows a heap mirror past the budget keeps the mirror block it reads until its commands are recorded\n";
}

void DeviceReplacementTests(std::unique_ptr<AgcDriver::VulkanDevice>& device, const GuestHeap& heap, const OutputBlock& output) {
    auto kept = Mirror(*device).Get();
    {
        const std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        device.reset();
    }
    const bool alive = kept->Handle() != VK_NULL_HANDLE;
    const auto held = AgcDriver::Graphics::GuestMirrorHeldBytes();
    Require(!alive && held == 0, "guest mirror: a mirror something still holds kept its sparse buffer and " + std::to_string(held) + " bytes after its device was destroyed");
    {
        const std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        device = OpenVulkanTestDevice();
    }
    Require(device != nullptr, "guest mirror: the device was not made again");
    heap.Fill(21, 0xcd000000u);
    UntilResident(Mirror(*device), heap.At(21), [&] {
        CopyView(*device, heap.At(21), output);
        RequireRead(output, 0xcd000000u, "a V# read on the device that replaced the first");
    }, "a V# read on the device that replaced the first");
    kept.reset();
    CopyView(*device, heap.At(21), output);
    RequireRead(output, 0xcd000000u, "a V# read after the first device's mirror was dropped");
    std::cout << "a mirror gives its device objects and bytes up with its device, and the next device makes its own\n";
}

void RequireReturned(AgcDriver::VulkanDevice& device, const GuestHeap& heap, std::uint64_t block, std::uint32_t seed, const OutputBlock& output, const std::string& what) {
    const Mirror mirror(device);
    for (int attempt = 0; attempt < 40 && AgcDriver::Graphics::GuestMirrorHeldBytes() != 0; ++attempt) {
        CopyView(device, heap.At(block), output);
        RequireRead(output, seed, what);
        mirror.Settle();
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    Require(AgcDriver::Graphics::GuestMirrorHeldBytes() == 0, "guest mirror: after " + what + " its block is " + StateName(mirror.StateOf(heap.At(block))) + " and the mirror still holds " + std::to_string(AgcDriver::Graphics::GuestMirrorHeldBytes()) + " bytes");
}

void UnbindFailureTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output, bool afterSubmit) {
    const std::string what = afterSubmit ? "an unbind whose completion is unknown" : "an unbind that failed";
    DropMirror(device);
    MakeResident(device, heap, 0, 0xd0000000u, output);
    RequireRead(output, 0xd0000000u, "a V# read before " + what);
    AgcDriver::Graphics::FailResidentBindsForTests(1u, afterSubmit);
    Mirror(device).Get()->NoteGpuWrite(heap.At(0), heap.At(0) + sizeof(std::uint32_t));
    RequireReturned(device, heap, 0, 0xd0000000u, output, what);
    std::cout << "the memory of " << what << " is given back by a later unbind\n";
}

void BindFailureTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output) {
    const Mirror mirror(device);
    DropMirror(device);
    heap.Fill(1, 0xd1000000u);
    AgcDriver::Graphics::FailResidentBindsForTests(1u, true);
    CopyView(device, heap.At(1), output);
    RequireRead(output, 0xd1000000u, "a V# read during a failed bind");
    mirror.Settle();
    Require(AgcDriver::Graphics::GuestMirrorHeldBytes() == Block, "guest mirror: the memory of a bind whose completion is unknown was given back while it may be bound (" + std::to_string(AgcDriver::Graphics::GuestMirrorHeldBytes()) + " bytes held)");
    RequireReturned(device, heap, 1, 0xd1000000u, output, "a bind whose completion is unknown");
    std::cout << "a bind whose completion is unknown is unbound before its memory is reused\n";
}

void HeapMirrorBindFailureTests(AgcDriver::VulkanDevice& device, const GuestHeap& written) {
    using AgcDriver::Graphics::ResidentBuffer;
    const std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
    const auto context = device.graphicsContext();
    const auto make = [&] { return ResidentBuffer::Create(context, written.Address(), 4 * Block, {}); };
    const AgcDriver::Graphics::GuestRuns run{{written.Address(), written.Address() + Block}};
    const auto keeper = make();
    if (keeper == nullptr) throw Skipped("skipped the heap mirror bind whose completion is unknown: the device has no aliased sparse buffers");
    keeper->Bind(run);
    auto probe = make();
    probe->Bind(run);
    const auto* next = probe->Block(written.Address());
    probe.reset();
    const auto unknown = make();
    AgcDriver::Graphics::FailResidentBindsForTests(1u, true);
    bool failed = false;
    try {
        unknown->Bind(run);
    } catch (const std::exception&) {
        failed = true;
    }
    Require(failed, "guest mirror: a heap mirror bind whose completion is unknown reported no failure");
    const auto other = make();
    other->Bind(run);
    Require(other->Block(written.Address()) != next, "guest mirror: a heap mirror's memory went to another buffer while an earlier bind may still hold it");
    unknown->Bind(run);
    Require(unknown->Block(written.Address()) != nullptr && unknown->Block(written.Address()) != next && unknown->Block(written.Address()) != other->Block(written.Address()), "guest mirror: a heap mirror bound again after a bind whose completion is unknown reused that bind's memory");
    std::cout << "a heap mirror keeps the memory of a bind whose completion is unknown until its buffer is gone\n";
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

#ifdef _WIN32
class LoneBlock {
public:
    LoneBlock() {
        raw = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(3u * Block, Block));
        Require(raw != nullptr, "guest mirror: cannot allocate a block with unmapped neighbours");
        block = raw + Block;
        Map();
    }

    ~LoneBlock() {
        Unmap();
        GuestArena::GuestArenaRelease_nid_postfix(raw, 3u * Block);
    }

    LoneBlock(const LoneBlock&) = delete;
    LoneBlock& operator=(const LoneBlock&) = delete;

    void Map() {
        GuestArena::GuestArenaCommit_nid_postfix(block, Block, PAGE_READWRITE, Block);
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, Block);
        GuestAllocations::Mutation().Add(block, Block, true, false, true);
    }

    void Unmap() {
        GuestAllocations::Mutation().Remove(block);
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, Block);
        GuestArena::GuestArenaReset_nid_postfix(block, Block);
    }

    void Fill(std::uint32_t seed) const {
        for (std::uint32_t thread = 0; thread < Threads; ++thread) {
            const auto value = seed + thread;
            std::memcpy(block + ViewOffset + thread * sizeof(value), &value, sizeof(value));
        }
    }

    std::uintptr_t Base() const { return reinterpret_cast<std::uintptr_t>(block); }
    std::uint64_t Address() const { return Base() + ViewOffset; }
    bool ArmingHeld() const { return GuestArena::GuestArenaArmingHeld_nid_no_patch(Base(), Block); }

private:
    std::uint8_t* raw = nullptr;
    std::uint8_t* block = nullptr;
};

class ArmingHold {
public:
    explicit ArmingHold(const LoneBlock& block) : ArmingHold(block.Base()) {}
    explicit ArmingHold(std::uintptr_t block) : base(block) {
        GuestArena::GuestArenaHoldArming_nid_no_patch(base, Block);
    }
    ~ArmingHold() { Release(); }
    ArmingHold(const ArmingHold&) = delete;
    ArmingHold& operator=(const ArmingHold&) = delete;
    void Release() {
        if (const auto held = std::exchange(base, 0u); held != 0u) GuestArena::GuestArenaReleaseArming_nid_no_patch(held, Block);
    }

private:
    std::uintptr_t base = 0;
};

void HeldFirstMirrorTests(AgcDriver::VulkanDevice& device, const LoneBlock& block, const OutputBlock& output) {
    const auto existing = [&] { return GuestMirror::Existing(device.graphicsContext().device); };
    block.Fill(0xe0000000u);
    ArmingHold hold(block);
    for (int read = 0; read < 3; ++read) {
        LoadAddress(device, block.Address(), output);
        RequireRead(output, 0xe0000000u, "an address read while the only armable block may not be armed yet");
    }
    Require(existing() != nullptr && existing()->StateForTests(block.Address()) == State::Waiting, "guest mirror: the only armable block does not wait for its hold to end");
    Require(existing()->Counters().heldArms == 1u && AgcDriver::Graphics::GuestMirrorHeldBytes() == 0u, "guest mirror: a block under a hold was tried " + std::to_string(existing()->Counters().heldArms) + " times or holds device memory");
    hold.Release();
    int reads = 0;
    for (; reads < 3 * Attempts && (existing() == nullptr || existing()->StateForTests(block.Address()) != State::Resident); ++reads) {
        LoadAddress(device, block.Address(), output);
        RequireRead(output, 0xe0000000u, "an address read after its block may be armed");
        if (existing() != nullptr) existing()->WaitIdleForTests();
    }
    Require(existing() != nullptr, "guest mirror: no mirror was made after the only armable block's hold ended");
    Require(existing()->StateForTests(block.Address()) == State::Resident, "guest mirror: the only armable block is " + StateName(existing()->StateForTests(block.Address())) + " after its hold ended");
    std::cout << "a mirror whose only block was held serves it " << reads << " address reads after the hold ends\n";
}

int ReadsUntilResident(const Mirror& mirror, const LoneBlock& block, const std::function<void()>& read) {
    for (int reads = 1; reads <= 3 * Attempts; ++reads) {
        read();
        mirror.Settle();
        Pass(GuestMirrorWaits::FirstWait);
        Require(mirror.StateOf(block.Address()) != State::Refused, "guest mirror: a block under a new import was refused for good at read " + std::to_string(reads));
        if (mirror.StateOf(block.Address()) == State::Resident) return reads;
    }
    Require(false, "guest mirror: a block under a new import is " + StateName(mirror.StateOf(block.Address())) + " after " + std::to_string(3 * Attempts) + " reads");
    return 0;
}

void HeldImportTests(AgcDriver::VulkanDevice& device, LoneBlock& block, const OutputBlock& output, std::uint32_t mappings) {
    const Mirror mirror(device);
    const bool ownSettles = std::getenv("APS5_NO_DEFERRED_SETTLES") == nullptr;
    int mostLoads = 0;
    int mostViews = 0;
    std::uint64_t loads = 0;
    std::uint64_t views = 0;
    std::uint64_t held = 0;
    const auto before = mirror.Counters();
    const auto settles = AgcDriver::Graphics::HostImportSettles();
    for (std::uint32_t mapping = 0; mapping < mappings; ++mapping) {
        for (const bool byAddress : {true, false}) {
            block.Unmap();
            block.Map();
            const auto seed = 0xe1000000u + (mapping << 9u) + (byAddress ? 0u : 256u);
            block.Fill(seed);
            GuestMirror::SetBeforeRecordForTests([&] { held += block.ArmingHeld() ? 1u : 0u; });
            LoadAddress(device, block.Address(), output);
            RequireRead(output, seed, "an address read that imports its block");
            Require(mirror.StateOf(block.Address()) != State::Refused, "guest mirror: a block was refused for good by the read that imported it");
            const auto reads = ReadsUntilResident(mirror, block, [&] {
                if (byAddress) LoadAddress(device, block.Address(), output);
                else CopyView(device, block.Address(), output);
                RequireRead(output, seed, "a read of a block under a new import");
            });
            (byAddress ? loads : views) += static_cast<std::uint64_t>(reads);
            (byAddress ? mostLoads : mostViews) = std::max(byAddress ? mostLoads : mostViews, reads);
            const auto resident = mirror.Counters();
            block.Fill(seed + 0x80u);
            CopyView(device, block.Address(), output);
            RequireRead(output, seed + 0x80u, "a V# read after a title write into a block that joined late");
            Require(mirror.Counters().served > resident.served, "guest mirror: a block that joined late is not what its V# range reads");
        }
    }
    const auto after = AgcDriver::Graphics::HostImportSettles();
    Require(held != 0u, "guest mirror: no import held its block's arming, so nothing was tested");
    Require(mirror.Counters().heldArms > before.heldArms, "guest mirror: the mirror never met a block whose arming was held");
    Require(ownSettles || after.recorded > settles.recorded, "guest mirror: without the driver's own settle reads no first use was recorded");
    std::cout << "a block under a new import joins the mirror: " << 2u * mappings << " mappings, " << held << " held when the importing read is recorded, by address " << loads << " further reads (at most " << mostLoads << "), by V# " << views << " (at most " << mostViews << "), " << mirror.Counters().heldArms - before.heldArms << " arms held, " << after.recorded - settles.recorded << " first uses recorded\n";
}

void HeldResidentTests(AgcDriver::VulkanDevice& device, const LoneBlock& block, const OutputBlock& output) {
    const Mirror mirror(device);
    block.Fill(0xe8000000u);
    static_cast<void>(ReadsUntilResident(mirror, block, [&] { CopyView(device, block.Address(), output); }));
    RequireRead(output, 0xe8000000u, "a V# read of a resident block before its arming is held");
    ArmingHold hold(block);
    for (std::uint32_t round = 0; round < 3; ++round) {
        const auto seed = 0xe9000000u + (round << 12u);
        block.Fill(seed);
        CopyView(device, block.Address(), output);
        RequireRead(output, seed, "a V# read of a block that was resident when its arming was held");
        block.Fill(seed + 0x100u);
        LoadAddress(device, block.Address(), output);
        RequireRead(output, seed + 0x100u, "an address read of a block that was resident when its arming was held");
        mirror.Settle();
        const auto state = mirror.StateOf(block.Address());
        Require(state != State::Resident && state != State::Refused, "guest mirror: a resident block whose arming is held is " + StateName(state));
    }
    hold.Release();
    const auto reads = ReadsUntilResident(mirror, block, [&] { CopyView(device, block.Address(), output); });
    RequireRead(output, 0xe9002100u, "a V# read of a block resident again after its arming was held");
    std::cout << "a resident block whose arming is held leaves the mirror, reads see every title write, and it returns " << reads << " V# reads after the hold ends\n";
}
#endif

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

int ReadsUntilResidentAgain(const Mirror& mirror, std::uint64_t address, int most, const std::function<void()>& read, const std::string& what) {
    for (int reads = 1; reads <= most; ++reads) {
        read();
        mirror.Settle();
        Require(mirror.StateOf(address) != State::Refused, "guest mirror: " + what + " was refused for good at read " + std::to_string(reads));
        if (mirror.StateOf(address) == State::Resident) return reads;
    }
    Require(false, "guest mirror: " + what + " is " + StateName(mirror.StateOf(address)) + " after " + std::to_string(most) + " reads");
    return 0;
}

void ArmBlocks() {
    GuestArena::GuestArenaSetArmGate_nid_no_patch([] { return AgcDriver::Graphics::RuntimeSwitches::Set(AgcDriver::Graphics::RuntimeSwitch::ArmBlocks); });
}

std::unique_ptr<GuestArena::HostWrite> ReadFileInto(const GuestHeap& heap, std::uint64_t block) {
    return std::make_unique<GuestArena::HostWrite>(reinterpret_cast<void*>(static_cast<std::uintptr_t>(heap.Address() + block * Block + Block / 2u)), static_cast<std::size_t>(Block / 4u));
}

void ReadBothWays(AgcDriver::VulkanDevice& device, const GuestHeap& heap, std::uint64_t block, std::uint32_t seed, const OutputBlock& output, const std::string& what) {
    CopyView(device, heap.At(block), output);
    RequireRead(output, seed, "a V# read of " + what);
    LoadAddress(device, heap.At(block), output);
    RequireRead(output, seed, "an address read of " + what);
}

#ifdef _WIN32
void MirrorMadeAfterBuildTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const GuestHeap& written, const OutputBlock& output) {
    const auto existing = [&] { return GuestMirror::Existing(device.graphicsContext().device); };
    const auto target = written.At(3);
    heap.Fill(0, 0xd1000000u);
    GuestArena::GuestArenaSetArmGate_nid_no_patch(nullptr);
    bool madeByBuild = false;
    GuestMirror::SetBeforeRecordForTests([&] {
        madeByBuild = existing() != nullptr;
        ArmBlocks();
        static_cast<void>(GuestMirror::For(device.graphicsContext()));
    });
    StoreAddress(device, heap.At(0), target);
    Require(!madeByBuild && existing() != nullptr, "guest mirror: the mirror was not made between a build and its commands");
    RequireInside(Mirror(device), written.Address(), HeapBytes, "the writable heap");
    RequireRefused(Mirror(device), target, "a block stored by a build older than the mirror");
    CopyView(device, target, output);
    RequireRead(output, 0xd1000000u, "a V# read of a block stored by a build older than the mirror");
    std::cout << "a build older than the mirror refuses the blocks it stores into\n";
}

void FileReadFirstMirrorTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output) {
    const auto existing = [&] { return GuestMirror::Existing(device.graphicsContext().device); };
    heap.Fill(0, 0xd0000000u);
    auto file = ReadFileInto(heap, 0);
    for (int read = 0; read < 8; ++read) {
        LoadAddress(device, heap.At(0), output);
        RequireRead(output, 0xd0000000u, "an address read while a file read fills part of the first block");
    }
    Require(existing() != nullptr && existing()->StateForTests(heap.At(0)) == State::Waiting, "guest mirror: the first block does not wait for its file read to end");
    Require(existing()->Counters().postponedArms == 1u, "guest mirror: the first block was tried " + std::to_string(existing()->Counters().postponedArms) + " times during its file read");
    file.reset();
    const auto reads = ReadsUntilResidentAgain(Mirror(device), heap.At(0), Attempts, [&] { LoadAddress(device, heap.At(0), output); }, "the first block after its file read");
    std::cout << "a mirror whose first block a file read was filling joins it " << reads << " address reads after the file read ends\n";
}
#endif

void FileReadTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output) {
    const Mirror mirror(device);
    MakeResident(device, heap, 1, 0xd1000000u, output);
    for (const bool resident : {false, true}) {
        const std::uint64_t block = resident ? 1u : 2u;
        const std::string what = resident ? "a resident block a file read fills in part" : "a block a file read fills in part";
        const auto before = mirror.Counters();
        auto file = ReadFileInto(heap, block);
        int reads = 0;
        for (; reads < 40; ++reads) {
            const auto seed = 0xd2000000u + (resident ? 0x800000u : 0u) + (static_cast<std::uint32_t>(reads) << 8u);
            heap.Fill(block, seed);
            ReadBothWays(device, heap, block, seed, output, what);
            mirror.Settle();
            const auto state = mirror.StateOf(heap.At(block));
            Require(state != State::Resident && state != State::Refused, "guest mirror: " + what + " is " + StateName(state));
        }
        const auto during = mirror.Counters();
        const auto tries = during.postponedArms - before.postponedArms;
        Require(tries == 1u && mirror.StateOf(heap.At(block)) == State::Waiting, "guest mirror: " + what + " was tried " + std::to_string(tries) + " times over " + std::to_string(2 * reads) + " reads");
        Require(during.orderedBinds == before.orderedBinds && during.threadBinds == before.threadBinds, "guest mirror: " + what + " was given device memory");
        file.reset();
        heap.Fill(block, 0xd4000000u);
        const auto until = ReadsUntilResidentAgain(mirror, heap.At(block), Attempts, [&] { CopyView(device, heap.At(block), output); }, what);
        RequireRead(output, 0xd4000000u, "a V# read after the file read ended");
        heap.Fill(block, 0xd4000100u);
        ReadBothWays(device, heap, block, 0xd4000100u, output, "a block that joined after its file read");
        Require(mirror.Counters().served > during.served, "guest mirror: a block that joined after its file read is not what its V# range reads");
        std::cout << what << " is tried once over " << 2 * reads << " reads and joins " << until << " V# reads after the file read ends\n";
    }
}

void WritesWhileArmingTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output) {
    const Mirror mirror(device);
    struct Case {
        std::uint64_t block;
        int skipped;
        const char* where;
    };
    for (const auto& [block, skipped, where] : {Case{3, 0, "before its bind"}, Case{4, 1, "before its fill"}, Case{5, 0, "at a page upload"}}) {
        const std::string what = std::string("a block the title writes twice while it is armed ") + where;
        const auto seed = 0xd5000000u + static_cast<std::uint32_t>(block << 16u);
        const bool resident = block == 5u;
        if (resident) MakeResident(device, heap, block, seed + 0x100u, output);
        heap.Fill(block, seed);
        const auto before = mirror.Counters();
        int arms = 0;
        int writes = 0;
        GuestMirror::SetAfterArmForTests([&] {
            if (arms++ < skipped || writes == 2) return;
            heap.Store(block * Block + Block / 2u, static_cast<std::uint32_t>(++writes));
        });
        for (int read = 0; read < Attempts && writes < 2; ++read) {
            CopyView(device, heap.At(block), output);
            RequireRead(output, seed, "a V# read of " + what);
            mirror.Settle();
        }
        GuestMirror::SetAfterArmForTests(nullptr);
        Require(writes == 2 && mirror.Counters().postponedArms == before.postponedArms + 1u, "guest mirror: " + what + " was put off " + std::to_string(mirror.Counters().postponedArms - before.postponedArms) + " times by " + std::to_string(writes) + " writes");
        Require(mirror.StateOf(heap.At(block)) != State::Refused, "guest mirror: " + what + " was refused for good");
        const auto until = ReadsUntilResidentAgain(mirror, heap.At(block), Attempts, [&] {
            CopyView(device, heap.At(block), output);
            RequireRead(output, seed, "a V# read of " + what);
        }, what);
        ReadBothWays(device, heap, block, seed, output, what);
        std::cout << what << " joins the mirror " << until << " V# reads later\n";
    }
}

void RequireSilentWait(AgcDriver::VulkanDevice& device, const GuestHeap& heap, std::uint64_t block, std::uint32_t seed, const OutputBlock& output, const std::string& what) {
    const Mirror mirror(device);
    heap.Fill(block, seed);
    ReadBothWays(device, heap, block, seed, output, what);
    mirror.Settle();
    ReadBothWays(device, heap, block, seed, output, what);
    const auto before = mirror.Counters();
    for (std::uint32_t round = 1; round <= 40; ++round) {
        heap.Fill(block, seed + (round << 8u));
        ReadBothWays(device, heap, block, seed + (round << 8u), output, what);
        mirror.Settle();
        Pass(GuestMirrorWaits::FirstWait);
        Require(mirror.StateOf(heap.At(block)) == State::Waiting, "guest mirror: " + what + " is " + StateName(mirror.StateOf(heap.At(block))) + ", not waiting");
    }
    const auto after = mirror.Counters();
    Require(after.postponedArms == before.postponedArms && after.heldArms == before.heldArms && after.woken == before.woken, "guest mirror: " + what + " was tried again while its cause lasts");
    Require(after.deferredViews == before.deferredViews && after.missedViews == before.missedViews, "guest mirror: " + what + " delayed " + std::to_string(after.deferredViews - before.deferredViews) + " V# ranges and missed " + std::to_string(after.missedViews - before.missedViews));
    Require(after.shaderMisses == before.shaderMisses, "guest mirror: " + what + " reported " + std::to_string(after.shaderMisses - before.shaderMisses) + " shader misses");
    Require(after.orderedBinds == before.orderedBinds && after.threadBinds == before.threadBinds, "guest mirror: " + what + " was given device memory");
}

#ifdef _WIN32
void PinnedBlockTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output) {
    const Mirror mirror(device);
    const auto* stack = reinterpret_cast<const void*>(static_cast<std::uintptr_t>(heap.Address() + 6u * Block + Block / 2u));
    GuestArena::GuestArenaPinWritable_nid_postfix(stack, 4096u);
    RequireSilentWait(device, heap, 6, 0xd6000000u, output, "a block that holds a pinned stack");
    const RepeatedView reused(device, heap.At(6), output);
    for (int read = 0; read < 4; ++read) reused.Run();
    RequireRead(output, 0xd6002800u, "a reused V# read of a block that holds a pinned stack");
    const auto before = mirror.Counters();
    GuestArena::GuestArenaUnpinWritable_nid_postfix(stack, 4096u);
    const auto reads = ReadsUntilResidentAgain(mirror, heap.At(6), Attempts, [&] { reused.Run(); }, "a block whose stack is no longer pinned");
    reused.Run();
    Require(mirror.Counters().served > before.served, "guest mirror: a reused V# build was not rebuilt after its block joined");
    heap.Fill(6, 0xd6010000u);
    reused.Run();
    RequireRead(output, 0xd6010000u, "a reused V# read after its block joined");
    std::cout << "a block that holds a pinned stack costs no further tries, misses or delayed builds, and joins " << reads << " reused reads after the pin ends\n";
}

void HeldBeforeFillTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output) {
    const Mirror mirror(device);
    const auto base = static_cast<std::uintptr_t>(heap.Address() + 7u * Block);
    std::unique_ptr<ArmingHold> hold;
    int arms = 0;
    GuestMirror::SetAfterArmForTests([&] {
        if (arms++ == 1) hold = std::make_unique<ArmingHold>(base);
    });
    heap.Fill(7, 0xd7000000u);
    for (int read = 0; read < Attempts && hold == nullptr; ++read) {
        CopyView(device, heap.At(7), output);
        RequireRead(output, 0xd7000000u, "a V# read of a block held between its bind and its fill");
        mirror.Settle();
    }
    GuestMirror::SetAfterArmForTests(nullptr);
    Require(hold != nullptr, "guest mirror: no hold began before the block's fill");
    RequireSilentWait(device, heap, 7, 0xd7100000u, output, "a block held between its bind and its fill");
    for (int read = 0; read < Attempts && AgcDriver::Graphics::GuestMirrorHeldBytes() != mirror.Counters().residentBlocks * Block; ++read) {
        CopyView(device, heap.At(8), output);
        mirror.Settle();
    }
    Require(AgcDriver::Graphics::GuestMirrorHeldBytes() == mirror.Counters().residentBlocks * Block, "guest mirror: a block held before its fill keeps its device memory");
    hold.reset();
    const auto reads = ReadsUntilResidentAgain(mirror, heap.At(7), Attempts, [&] { CopyView(device, heap.At(7), output); }, "a block whose hold ended");
    RequireRead(output, 0xd7102800u, "a V# read of a block whose hold ended");
    std::cout << "a block held between its bind and its fill gives its device memory back and joins " << reads << " V# reads after the hold ends\n";
}

void SharedHoldTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output) {
    const Mirror mirror(device);
    SharedViews views;
    RemakeMirrorOver(device, heap, views.Read(), Block, output, "the shared memory that is held");
    views.Fill(0xda000000u);
    UntilResident(mirror, views.Read(), [&] { CopyView(device, views.Read(), output); }, "a V# read of shared memory before its hold");
    ArmingHold hold(static_cast<std::uintptr_t>(views.Read() - ViewOffset));
    for (std::uint32_t round = 1; round <= 3; ++round) {
        views.Fill(0xda000000u + (round << 8u));
        CopyView(device, views.Read(), output);
        RequireRead(output, 0xda000000u + (round << 8u), "a V# read of shared memory written under a hold");
        views.Fill(0xda010000u + (round << 8u));
        LoadAddress(device, views.Read(), output);
        RequireRead(output, 0xda010000u + (round << 8u), "an address read of shared memory written under a hold");
        mirror.Settle();
    }
    Require(mirror.StateOf(views.Read()) == State::Waiting, "guest mirror: shared memory written under a hold is " + StateName(mirror.StateOf(views.Read())));
    hold.Release();
    const auto reads = ReadsUntilResidentAgain(mirror, views.Read(), Attempts, [&] { CopyView(device, views.Read(), output); }, "shared memory whose hold ended");
    std::cout << "resident shared memory under a hold shows every title write and joins again " << reads << " V# reads after the hold ends\n";
}
#endif

void StreamedBlockTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output) {
    const Mirror mirror(device);
    MakeResident(device, heap, 9, 0xd8000000u, output);
    const auto before = mirror.Counters();
    constexpr std::uint32_t Reads = 96;
    for (std::uint32_t round = 1; round <= Reads; ++round) {
        auto file = ReadFileInto(heap, 9);
        const auto seed = 0xd8000000u + (round << 8u);
        heap.Fill(9, seed);
        ReadBothWays(device, heap, 9, seed, output, "a block file reads stream into");
        file.reset();
        for (int read = 0; read < 3; ++read) {
            CopyView(device, heap.At(9), output);
            RequireRead(output, seed, "a V# read between two file reads");
            mirror.Settle();
        }
        Pass(GuestMirrorWaits::FirstWait);
    }
    const auto fills = mirror.Counters().table.filled - before.table.filled;
    Require(fills != 0u && fills <= 8u, "guest mirror: a block " + std::to_string(Reads) + " file reads stream into was filled " + std::to_string(fills) + " times");
    Pass(2u * GuestMirrorWaits::LongestWait + GuestMirrorWaits::SettledAfter);
    const auto reads = ReadsUntilResidentAgain(mirror, heap.At(9), Attempts, [&] { CopyView(device, heap.At(9), output); }, "a block whose file reads stopped");
    std::cout << "a block " << Reads << " file reads stream into, one every 16 ms, is filled " << fills << " times and joins " << reads << " V# reads after they stop\n";
}

void ManyEndsTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output) {
    const Mirror mirror(device);
    auto file = ReadFileInto(heap, 10);
    RequireSilentWait(device, heap, 10, 0xd9000000u, output, "a block whose file read ends before many others");
    file.reset();
    for (int other = 0; other < 3000; ++other) static_cast<void>(ReadFileInto(heap, 11));
    const auto reads = ReadsUntilResidentAgain(mirror, heap.At(10), Attempts, [&] { CopyView(device, heap.At(10), output); }, "a block whose file read ended before 3000 others");
    std::cout << "a block whose file read ended before 3000 others joins " << reads << " V# reads later\n";
}

class EndSink {
public:
    explicit EndSink(GuestArena::ArmingEndSink sink) : replaced(GuestArena::GuestArenaSetArmingEndSink_nid_no_patch(sink)) {}
    ~EndSink() { GuestArena::GuestArenaSetArmingEndSink_nid_no_patch(replaced); }
    EndSink(const EndSink&) = delete;
    EndSink& operator=(const EndSink&) = delete;

private:
    GuestArena::ArmingEndSink replaced;
};

constexpr std::uint64_t CheckedBy = GuestMirrorWaits::LongestCheck + GuestMirrorWaits::LongestCheck / 2u;

void MissedEndTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output) {
    const Mirror mirror(device);
    auto file = ReadFileInto(heap, 12);
    RequireSilentWait(device, heap, 12, 0xdb000000u, output, "a block whose end is not reported");
    const auto before = mirror.Counters();
    {
        const EndSink silent(nullptr);
        file.reset();
    }
    for (int read = 0; read < Attempts; ++read) ReadBothWays(device, heap, 12, 0xdb002800u, output, "a block whose end was not reported");
    Require(mirror.StateOf(heap.At(12)) == State::Waiting, "guest mirror: a block was woken without a notice before its check is due");
    Pass(CheckedBy);
    const auto reads = ReadsUntilResidentAgain(mirror, heap.At(12), Attempts, [&] {
        CopyView(device, heap.At(12), output);
        Pass(GuestMirrorWaits::FirstWait);
    }, "a block whose end was not reported");
    Require(mirror.Counters().missedEnds == before.missedEnds + 1u, "guest mirror: a block woken without a notice was not counted once");
    std::cout << "a block whose end is not reported is found by the later check, counted, and joins " << reads << " V# reads after the check is due\n";
}

void WakeOnDemandTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output) {
    const Mirror mirror(device);
    constexpr std::uint64_t First = 13;
    constexpr std::uint64_t Last = 20;
    MakeResident(device, heap, 21, 0xdc000000u, output);
    std::vector<std::unique_ptr<GuestArena::HostWrite>> files;
    for (auto block = First; block <= Last; ++block) {
        files.push_back(ReadFileInto(heap, block));
        const auto seed = 0xdc000000u + static_cast<std::uint32_t>(block << 8u);
        heap.Fill(block, seed);
        for (int read = 0; read < 3; ++read) ReadBothWays(device, heap, block, seed, output, "one of many blocks file reads fill");
        mirror.Settle();
        Require(mirror.StateOf(heap.At(block)) == State::Waiting, "guest mirror: one of many blocks file reads fill is " + StateName(mirror.StateOf(heap.At(block))));
    }
    const auto before = mirror.Counters();
    files.clear();
    for (int read = 0; read < Attempts; ++read) {
        CopyView(device, heap.At(21), output);
        mirror.Settle();
        Pass(GuestMirrorWaits::FirstWait);
    }
    const auto woken = mirror.Counters();
    Require(woken.woken == before.woken + (Last - First + 1u) && woken.waitingBlocks == 0u, "guest mirror: " + std::to_string(woken.woken - before.woken) + " of 8 blocks were woken");
    Require(woken.table.requested == before.table.requested && woken.evicted == before.evicted, "guest mirror: blocks nothing reads were requested when they were woken");
    for (const bool byAddress : {false, true}) {
        const auto block = byAddress ? Last : First;
        static_cast<void>(ReadsUntilResidentAgain(mirror, heap.At(block), Attempts, [&] {
            if (byAddress) LoadAddress(device, heap.At(block), output);
            else CopyView(device, heap.At(block), output);
        }, "a woken block that is read again"));
    }
    Require(mirror.StateOf(heap.At(First + 1u)) == State::Absent, "guest mirror: a woken block nothing reads is " + StateName(mirror.StateOf(heap.At(First + 1u))));
    std::cout << "of 8 woken blocks only the 2 that are read again are requested\n";
}

void DiscardedWaitTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output) {
    const Mirror mirror(device);
    auto file = ReadFileInto(heap, 22);
    heap.Fill(22, 0xdd000000u);
    LoadAddress(device, heap.At(22), output);
    Require(mirror.StateOf(heap.At(22)) == State::Requested, "guest mirror: a block read by address once is " + StateName(mirror.StateOf(heap.At(22))));
    DiscardBatch([&] { LoadAddress(device, heap.At(22), output); });
    Require(mirror.StateOf(heap.At(22)) == State::Waiting, "guest mirror: a block put off in a discarded batch is " + StateName(mirror.StateOf(heap.At(22))));
    const auto before = mirror.Counters();
    for (int read = 0; read < 3; ++read) {
        LoadAddress(device, heap.At(22), output);
        RequireRead(output, 0xdd000000u, "an address read of a waiting block whose table entry was discarded");
    }
    Require(mirror.Counters().shaderMisses == before.shaderMisses, "guest mirror: the table entry of a waiting block was not recorded again after its batch was discarded");
    std::cout << "a discarded batch's entry for a waiting block is recorded again\n";
}

void EndWhilePutOffTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output) {
    const Mirror mirror(device);
    const auto before = mirror.Counters();
    const auto rejoin = [&](const std::string& what) {
        Pass(CheckedBy);
        static_cast<void>(ReadsUntilResidentAgain(mirror, heap.At(23), Attempts, [&] {
            CopyView(device, heap.At(23), output);
            Pass(GuestMirrorWaits::FirstWait);
        }, what));
    };
    auto file = ReadFileInto(heap, 23);
    heap.Fill(23, 0xde000000u);
    GuestMirror::SetAfterArmForTests([&] { file.reset(); });
    for (int read = 0; read < 3; ++read) CopyView(device, heap.At(23), output);
    GuestMirror::SetAfterArmForTests(nullptr);
    Require(file == nullptr, "guest mirror: no file read ended while its block was armed");
    rejoin("a block whose file read ended while it was armed");
    constexpr int Rounds = 64;
    for (int round = 0; round < Rounds; ++round) {
        auto racing = ReadFileInto(heap, 23);
        std::atomic<bool> started{false};
        std::thread end([&] {
            started.store(true);
            std::this_thread::sleep_for(std::chrono::microseconds(round * 40));
            racing.reset();
        });
        while (!started.load()) std::this_thread::yield();
        for (int read = 0; read < 2; ++read) {
            CopyView(device, heap.At(23), output);
            RequireRead(output, 0xde000000u, "a V# read of a block whose file read ends on another thread");
        }
        end.join();
        rejoin("a block whose file read ended on another thread in round " + std::to_string(round));
    }
    const auto after = mirror.Counters();
    Require(after.postponedArms > before.postponedArms + 1u, "guest mirror: no file read was open when its block was tried, so nothing was raced");
    Require(after.missedEnds == before.missedEnds, "guest mirror: " + std::to_string(after.missedEnds - before.missedEnds) + " ends on another thread were missed");
    std::cout << Rounds << " file reads end on another thread while their block is put off, and no end is missed\n";
}

#ifdef _WIN32
void KeptBuildTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output, std::uint64_t first, std::uint64_t count) {
    const Mirror mirror(device);
    const auto source = heap.At(first);
    ArmingHold hold(static_cast<std::uintptr_t>(source - ViewOffset));
    heap.Fill(first, 0xe0000000u);
    const auto othersAre = [&](State state, const std::string& when) {
        for (auto block = first + 1u; block < first + count; ++block) Require(mirror.StateOf(heap.At(block)) == state, "guest mirror: block " + std::to_string(block) + " of a kept build is " + StateName(mirror.StateOf(heap.At(block))) + " " + when);
    };
    for (int read = 0; read < 3; ++read) {
        CopyView(device, source, output);
        mirror.Settle();
    }
    Require(mirror.StateOf(source) == State::Waiting, "guest mirror: a held block is " + StateName(mirror.StateOf(source)) + ", not waiting");
    AgcDriver::Graphics::GuestBufferMemory build(device.graphicsContext());
    build.AddReadable(source, (count - 1u) * Block + Threads * sizeof(std::uint32_t));
    othersAre(State::Absent, "before it is made");
    const auto kept = [&] {
        bool current = false;
        DispatchLocked(device, [&] {
            auto* const recorder = AgcDriver::Graphics::Recorder::Active();
            Require(recorder != nullptr, "guest mirror: no recorder is active");
            if (build.ServicedMirror() == nullptr) build.Upload(false);
            GuestMirror::ServiceActive(*recorder);
            current = build.ServeMirrorRegions(*recorder);
        });
        mirror.Settle();
        return current;
    };
    for (int use = 0; use < 4; ++use) Require(kept(), "guest mirror: a build made while its block waits was given up before the block joined");
    othersAre(State::Absent, "while the range cannot join");
    hold.Release();
    Pass(GuestMirrorWaits::LongestWait);
    int uses = 0;
    while (uses < Attempts && kept()) ++uses;
    Require(uses < Attempts && mirror.StateOf(source) == State::Resident, "guest mirror: a build made while its block waited was kept for " + std::to_string(uses) + " uses after the wait ended, and its block is " + StateName(mirror.StateOf(source)));
    othersAre(State::Resident, "after the wait ended");
    std::cout << "a kept build over " << count << " blocks made while its first block waited asks for all of them and is given up once they join, after " << uses << " uses\n";
}

void PartlyWaitingRangeTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap) {
    const Mirror mirror(device);
    constexpr std::uint64_t First = 28;
    constexpr std::uint64_t Last = 31;
    const auto source = heap.At(First);
    const ArmingHold hold(static_cast<std::uintptr_t>(source - ViewOffset));
    AgcDriver::Graphics::GuestBufferMemory one(device.graphicsContext());
    AgcDriver::Graphics::GuestBufferMemory whole(device.graphicsContext());
    DispatchLocked(device, [&] {
        const AgcDriver::Graphics::GuestMirrorUse use;
        one.AddReadable(source, Threads * sizeof(std::uint32_t));
        whole.AddReadable(source, (Last - First) * Block + Threads * sizeof(std::uint32_t));
        one.Upload(false);
        Require(mirror.StateOf(source) == State::Waiting, "guest mirror: a held block is " + StateName(mirror.StateOf(source)) + " after a build tried to use it");
        whole.Upload(false);
        for (auto block = First + 1u; block <= Last; ++block) Require(mirror.StateOf(heap.At(block)) == State::Absent, "guest mirror: block " + std::to_string(block) + " of a range that cannot be served is " + StateName(mirror.StateOf(heap.At(block))));
    });
    std::cout << "a range whose first block waits asks for none of its other blocks\n";
}

void WaitingRemapTests(AgcDriver::VulkanDevice& device, GuestHeap& written, const OutputBlock& output) {
    const Mirror mirror(device);
    written.Remap(false);
    RequireInside(mirror, written.Address(), HeapBytes, "the writable heap");
    const auto target = written.At(24);
    ArmingHold hold(static_cast<std::uintptr_t>(target - ViewOffset));
    written.Fill(24, 0xdf000000u);
    const auto wait = [&](const std::string& what) {
        for (int read = 0; read < 3; ++read) {
            CopyView(device, target, output);
            RequireRead(output, 0xdf000000u, "a V# read of " + what);
            mirror.Settle();
            Pass(GuestMirrorWaits::LongestWait);
        }
        Require(mirror.StateOf(target) == State::Waiting && mirror.Counters().waitingBlocks == 1u, "guest mirror: " + what + " is " + StateName(mirror.StateOf(target)) + ", not waiting");
    };
    wait("a held block");
    const auto before = mirror.Counters();
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(static_cast<std::uintptr_t>(target - ViewOffset), static_cast<std::size_t>(Block));
    wait("a held block whose mapping changed");
    Require(mirror.Counters().heldArms > before.heldArms, "guest mirror: a waiting block whose mapping changed was not tried again");
    mirror.Get()->NoteGpuWrite(target, target + sizeof(std::uint32_t));
    CopyView(device, target, output);
    RequireRefused(mirror, target, "a waiting block the GPU stores into");
    Require(mirror.Counters().waitingBlocks == 0u, "guest mirror: a refused block still waits");
    hold.Release();
    for (int read = 0; read < 3; ++read) {
        CopyView(device, target, output);
        RequireRead(output, 0xdf000000u, "a V# read of a block that was refused while it waited");
    }
    RequireRefused(mirror, target, "a refused block whose hold ended");
    written.Remap(true);
    std::cout << "a waiting block is tried again when its mapping changes and stops waiting when the GPU stores into it\n";
}
#endif

void ClosedMirrorTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output) {
    static std::atomic<std::uint64_t> reported{0};
    auto file = ReadFileInto(heap, 25);
    std::uint64_t clears = 0;
    {
        const Mirror mirror(device);
        for (int read = 0; read < 3; ++read) CopyView(device, heap.At(25), output);
        Require(mirror.StateOf(heap.At(25)) == State::Waiting, "guest mirror: a block a file read fills is " + StateName(mirror.StateOf(heap.At(25))));
        clears = mirror.Get()->Clears();
    }
    {
        const EndSink counting(+[](std::uintptr_t, std::uintptr_t) noexcept { reported.fetch_add(1); });
        static_cast<void>(ReadFileInto(heap, 26));
        Require(reported.exchange(0) != 0u, "guest mirror: the end of a file read is not reported while a block waits");
        DropMirror(device);
        file.reset();
        Require(reported.load() == 0u, "guest mirror: a mirror that is gone still waits for the end of a file read");
    }
    MakeResident(device, heap, 25, 0xd9100000u, output);
    Require(Mirror(device).Get()->Clears() != clears, "guest mirror: a new mirror cannot be told from the one before it");
    std::cout << "a mirror that is gone waits for nothing, and a new one is told from it\n";
}

#ifdef _WIN32
void UnarmableBlockTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output) {
    const Mirror mirror(device);
    GuestArena::GuestArenaSetArmGate_nid_no_patch(nullptr);
    const auto before = mirror.Counters();
    const auto file = ReadFileInto(heap, 30);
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
    Require(after.postponedArms == before.postponedArms, "guest mirror: a block that can never be armed was put off instead of refused");
    ArmBlocks();
    std::cout << "a block that cannot be armed is refused before it gets device memory, and its reads see every title write\n";
}
#endif

void RemappedReadsTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, GuestHeap& written, const OutputBlock& output) {
    const Mirror mirror(device);
    for (const bool byAddress : {false, true}) {
        const std::uint64_t block = byAddress ? 3u : 2u;
        const std::string what = std::string("a block ") + (byAddress ? "an address-based store" : "a V# store") + " wrote before its memory was unmapped";
        const auto target = written.At(block);
        const auto seed = byAddress ? 0x21000000u : 0x20000000u;
        heap.Fill(16, seed);
        if (byAddress) StoreAddress(device, heap.At(16), target);
        else CopyBetween(device, heap.At(16), target);
        CopyView(device, target, output);
        RequireRead(output, seed, "a V# read of " + what);
        for (int read = 0; read < 3; ++read) CopyView(device, target, output);
        RequireRefused(mirror, target, what);
        const auto before = mirror.Counters();
        written.Remap(false);
        written.Fill(block, seed + 0x1000u);
        if (byAddress) DiscardBatch([&] { LoadAddress(device, target, output); });
        UntilResident(mirror, target, [&] {
            LoadAddress(device, target, output);
            RequireRead(output, seed + 0x1000u, "an address read of memory mapped again");
        }, "an address read of " + what);
        CopyView(device, target, output);
        RequireRead(output, seed + 0x1000u, "a V# read of memory mapped again");
        LoadAddress(device, target, output);
        const auto after = mirror.Counters();
        Require(after.table.allowed > before.table.allowed && after.served > before.served, "guest mirror: " + what + " is not served after its memory was mapped again");
        written.Fill(block, seed + 0x2000u);
        LoadAddress(device, target, output);
        RequireRead(output, seed + 0x2000u, "an address read after a title write into memory mapped again");
        Require(mirror.Counters().shaderMisses == after.shaderMisses, "guest mirror: an address read of a resident block mapped again missed the residency table");
        written.Remap(true);
    }
    std::cout << "a block the GPU wrote joins the mirror after its memory is unmapped and mapped again\n";
}

void RemappedWriteOrderTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, GuestHeap& written, const OutputBlock& output) {
    const Mirror mirror(device);
    for (std::uint32_t round = 0; round < 4; ++round) {
        const bool byAddress = round % 2u == 0u;
        const auto target = written.At(4u + round);
        const auto seed = 0x22000000u + (round << 16u);
        const auto store = [&](std::uint32_t value) {
            heap.Fill(16, value);
            if (byAddress) StoreAddress(device, heap.At(16), target);
            else CopyBetween(device, heap.At(16), target);
        };
        store(seed);
        CopyView(device, target, output);
        RequireRead(output, seed, "a V# read of a stored block");
        RequireRefused(mirror, target, "a stored block");
        const auto before = mirror.Counters();
        written.Remap(true);
        written.Fill(4u + round, seed + 0x1000u);
        store(seed + 0x2000u);
        Require(mirror.Counters().table.allowed > before.table.allowed, "guest mirror: the build after the memory was mapped again cleared no refusal");
        if (byAddress) RequireRefused(mirror, target, "a block stored by the build that clears its old refusal");
        for (int read = 0; read < 3; ++read) {
            CopyView(device, target, output);
            RequireRead(output, seed + 0x2000u, "a V# read behind the store of the build that clears the old refusal");
            mirror.Settle();
            RequireRefused(mirror, target, "a block stored by the build that clears its old refusal");
        }
    }
    std::cout << "a store in the first build after its memory is mapped again refuses its block again, and every read sees it\n";
}

void RemappedBeforeRecordTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, GuestHeap& written, const OutputBlock& output) {
    const Mirror mirror(device);
    const auto target = written.At(11);
    heap.Fill(16, 0x28000000u);
    StoreAddress(device, heap.At(16), target);
    RequireRefused(mirror, target, "a stored block");
    const auto before = mirror.Counters();
    GuestMirror::SetBeforeRecordForTests([&] {
        GuestAllocations::GuestAllocationsInvalidate_nid_postfix(static_cast<std::uintptr_t>(target / Block * Block), static_cast<std::size_t>(Block));
        mirror.Get()->AllowRemapped(*AgcDriver::Graphics::Recorder::Active());
    });
    heap.Fill(16, 0x28001000u);
    StoreAddress(device, heap.At(16), target);
    Require(mirror.Counters().table.allowed > before.table.allowed, "guest mirror: nothing was cleared between a build and its commands");
    RequireRefused(mirror, target, "a block whose refusal is cleared between a build that stores into it and its commands");
    CopyView(device, target, output);
    RequireRead(output, 0x28001000u, "a V# read of a block whose refusal was cleared between a build and its commands");
    std::cout << "a refusal cleared between a build and its commands refuses the blocks the build stores into again\n";
}

void RemappedInFlightTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, GuestHeap& written, const OutputBlock& output) {
    const Mirror mirror(device);
    for (const bool noted : {false, true}) {
        const auto target = written.At(noted ? 10u : 9u);
        heap.Fill(17, 0x27000000u);
        heap.Fill(16, 0x23000000u);
        StoreAddress(device, heap.At(16), target);
        CopyView(device, target, output);
        RequireRead(output, 0x23000000u, "a V# read of a stored block");
        RequireRefused(mirror, target, "a stored block");
        heap.Fill(16, 0x23001000u);
        const auto store = Compile(device, StoreByAddressCode, StoreData(heap.At(16), target));
        std::vector<std::uint32_t> userData(8, 0u);
        const auto in = BufferDescriptor(target, static_cast<std::uint32_t>(Threads * sizeof(std::uint32_t)));
        const auto out = BufferDescriptor(output.Address(), static_cast<std::uint32_t>(Threads * sizeof(std::uint32_t)));
        std::copy(in.begin(), in.end(), userData.begin());
        std::copy(out.begin(), out.end(), userData.begin() + 4);
        const auto copy = Compile(device, CopyCode, userData);
        const auto unrelated = BufferDescriptor(heap.At(17), static_cast<std::uint32_t>(Threads * sizeof(std::uint32_t)));
        std::copy(unrelated.begin(), unrelated.end(), userData.begin());
        const auto other = Compile(device, CopyCode, userData);
        const auto before = mirror.Counters();
        DispatchLocked(device, [&] {
            device.Dispatch(store, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(StoreByAddressCode.data()));
            if (noted) device.Dispatch(other, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(CopyCode.data()));
            GuestAllocations::GuestAllocationsInvalidate_nid_postfix(static_cast<std::uintptr_t>(target / Block * Block), static_cast<std::size_t>(Block));
            for (int read = 0; read < 2; ++read) device.Dispatch(copy, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(CopyCode.data()));
            Require(mirror.Counters().table.allowed > before.table.allowed, "guest mirror: a mapping change over a stored block cleared no refusal");
            Require(mirror.StateOf(target) != State::Resident, "guest mirror: a block was filled while the GPU still writes it by address");
        });
        RequireRead(output, 0x23001000u, "a V# read behind an address-based store that was in flight when the mapping changed");
        UntilResident(mirror, target, [&] {
            CopyView(device, target, output);
            RequireRead(output, 0x23001000u, "a V# read after the store finished");
        }, "a block whose store finished");
    }
    std::cout << "a block whose mapping changes while the GPU writes it by address is filled only after that work finishes\n";
}

#ifdef _WIN32
void RemappedAliasTests(AgcDriver::VulkanDevice& device, const GuestHeap& heap, const OutputBlock& output) {
    const Mirror mirror(device);
    {
        SharedViews views;
        RemakeMirrorOver(device, heap, views.Read(), Block, output, "the shared memory that had a second view");
        views.Fill(0x24000000u);
        views.MapWritten();
        for (int read = 0; read < 3; ++read) CopyView(device, views.Read(), output);
        RequireRead(output, 0x24000000u, "a V# read of a block with two views");
        RequireRefused(mirror, views.Read(), "a block with two views");
        views.UnmapWritten();
        for (std::uint32_t read = 0; read < 3; ++read) {
            views.Fill(0x24001000u + (read << 8u));
            CopyView(device, views.Read(), output);
            RequireRead(output, 0x24001000u + (read << 8u), "a V# read of a block whose second view is gone");
        }
        RequireRefused(mirror, views.Read(), "a block whose second view is gone");
    }
    std::cout << "a block that had a second view stays refused while its own mapping stays\n";
}

void RemappedUnarmableTests(AgcDriver::VulkanDevice& device, LoneBlock& block, const OutputBlock& output) {
    const Mirror mirror(device);
    GuestArena::GuestArenaSetArmGate_nid_no_patch(nullptr);
    block.Fill(0x25000000u);
    for (int read = 0; read < 3; ++read) CopyView(device, block.Address(), output);
    RequireRead(output, 0x25000000u, "a V# read of a block that cannot be armed");
    RequireRefused(mirror, block.Address(), "a block that cannot be armed");
    ArmBlocks();
    for (int read = 0; read < 3; ++read) CopyView(device, block.Address(), output);
    RequireRefused(mirror, block.Address(), "a block that could not be armed when it was first read");
    block.Unmap();
    block.Map();
    block.Fill(0x25001000u);
    const auto reads = ReadsUntilResident(mirror, block, [&] {
        CopyView(device, block.Address(), output);
        RequireRead(output, 0x25001000u, "a V# read of an address used again");
    });
    std::cout << "an address whose old memory could not be armed joins the mirror " << reads << " reads after new memory is mapped there\n";
}
#endif

}

int main(int argc, char** argv) {
    try {
        const bool binderThread = argc > 1 && std::string_view(argv[1]) == "--binder-thread";
        const bool unarmed = argc > 1 && std::string_view(argv[1]) == "--unarmed";
        const bool discardedFirst = argc > 1 && std::string_view(argv[1]) == "--discarded-first-batch";
        const bool graphicsQueue = argc > 1 && std::string_view(argv[1]) == "--graphics-queue-binds";
        const bool bindFailure = argc > 1 && std::string_view(argv[1]) == "--bind-failure";
        GuestMirror::SetGraphicsQueueBindsForTests(graphicsQueue || binderThread || bindFailure);
        if (!GuestMirror::Enabled()) {
            std::puts("skipped, the guest mirror is off: APS5_NO_GUEST_MIRROR is set or the system cannot arm guest pages");
            return VulkanTestSkipped;
        }
        const bool lateArming = argc > 1 && std::string_view(argv[1]) == "--late-arming";
        AgcDriver::Graphics::SetHeapMirrorBudget((lateArming ? 16u * Slots : Slots) * Block);
        std::unique_lock setup(AgcDriver::GuestMemory::GpuMutex());
        auto device = OpenVulkanTestDevice();
        setup.unlock();
        if (!device) return VulkanTestSkipped;
        bool sparseQueue = false;
        if (const auto context = device->graphicsContext(); context.sparseBinding && context.sparseResidencyBuffer && context.bufferDeviceAddress) {
            sparseQueue = context.sparseQueue != VK_NULL_HANDLE;
        } else {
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
        ArmBlocks();
        Pass(0);
        const OutputBlock output;
#ifdef _WIN32
        if (argc > 1 && std::string_view(argv[1]) == "--held-import") {
            LoneBlock block;
            HeldFirstMirrorTests(*device, block, output);
            HeldImportTests(*device, block, output, argc > 2 ? static_cast<std::uint32_t>(std::strtoul(argv[2], nullptr, 10)) : 16u);
            HeldResidentTests(*device, block, output);
            std::puts("guest mirror held import tests passed");
            return 0;
        }
#endif
        const GuestHeap heap(false);
        GuestHeap written(true);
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
#ifdef _WIN32
        if (argc > 1 && std::string_view(argv[1]) == "--made-after-build") {
            MirrorMadeAfterBuildTests(*device, heap, written, output);
            std::puts("guest mirror made after a build tests passed");
            return 0;
        }
#endif
        if (lateArming) {
#ifdef _WIN32
            FileReadFirstMirrorTests(*device, heap, output);
#endif
            FileReadTests(*device, heap, output);
            WritesWhileArmingTests(*device, heap, output);
            StreamedBlockTests(*device, heap, output);
            ManyEndsTests(*device, heap, output);
            MissedEndTests(*device, heap, output);
            WakeOnDemandTests(*device, heap, output);
            DiscardedWaitTests(*device, heap, output);
            EndWhilePutOffTests(*device, heap, output);
#ifdef _WIN32
            WaitingRemapTests(*device, written, output);
            KeptBuildTests(*device, heap, output, 27, 1);
            PartlyWaitingRangeTests(*device, heap);
            KeptBuildTests(*device, heap, output, 28, 4);
            PinnedBlockTests(*device, heap, output);
            HeldBeforeFillTests(*device, heap, output);
            SharedHoldTests(*device, heap, output);
#endif
            ClosedMirrorTests(*device, heap, output);
            std::puts("guest mirror late arming tests passed");
            return 0;
        }
        if (argc > 1 && std::string_view(argv[1]) == "--remapped") {
#ifdef _WIN32
            LoneBlock block;
#endif
            MakeResident(*device, heap, 0, 0x26000000u, output);
            RequireInside(Mirror(*device), written.Address(), HeapBytes, "the writable heap");
            RemappedReadsTests(*device, heap, written, output);
            RemappedWriteOrderTests(*device, heap, written, output);
            RemappedBeforeRecordTests(*device, heap, written, output);
            RemappedInFlightTests(*device, heap, written, output);
#ifdef _WIN32
            RequireInside(Mirror(*device), block.Base(), Block, "the lone block");
            RemappedUnarmableTests(*device, block, output);
            RemappedAliasTests(*device, heap, output);
#endif
            std::puts("guest mirror remapped memory tests passed");
            return 0;
        }
        if (bindFailure) {
            UnbindFailureTests(*device, heap, output, false);
            UnbindFailureTests(*device, heap, output, true);
            BindFailureTests(*device, heap, output);
            HeapMirrorBindFailureTests(*device, written);
            std::puts("guest mirror bind failure tests passed");
            return 0;
        }
        WindowLimitTests(*device);
        ViewAfterTitleWriteTests(*device, heap, output);
        RequireInside(Mirror(*device), heap.Address(), HeapBytes, "the test heap");
        RequireInside(Mirror(*device), written.Address(), HeapBytes, "the writable heap");
        GpuWriteTests(*device, heap, written, output);
        FillBeforeRecordTests(*device, written, output);
        ReclaimBeforeRecordTests(*device, heap, output);
        RefusalBeforeRecordTests(*device, heap, output);
        DiscardedPagesTests(*device, heap, output);
#ifdef _WIN32
        AliasTests(*device, heap, output);
#endif
        AddressReadTests(*device, heap, output);
        UnmapTests(*device, heap, output);
        EvictionTests(*device, heap, output);
        AgeTests(*device, heap, output);
        HeapRefusalTests(*device, heap, output);
        HeapGrowthTests(*device, heap, written, output);
        MissFallbackTests(*device, heap, written, output);
#ifdef _WIN32
        UnarmableBlockTests(*device, heap, output);
#endif
        const auto counts = Mirror(*device).Counters();
        const bool ownQueue = sparseQueue && !graphicsQueue;
        std::printf("guest mirror binds: %llu on the sparse queue, %llu on the graphics queue under the device lock\n", static_cast<unsigned long long>(counts.sparseQueueSubmits), static_cast<unsigned long long>(counts.graphicsQueueSubmits));
        Require(ownQueue ? counts.sparseQueueSubmits != 0 && counts.graphicsQueueSubmits == 0 : counts.graphicsQueueSubmits != 0 && counts.sparseQueueSubmits == 0, std::string("guest mirror: binds did not all go to the ") + (ownQueue ? "sparse queue" : "graphics queue"));
        DeviceReplacementTests(device, heap, output);
        std::puts("guest mirror tests passed");
        return 0;
    } catch (const Skipped& skipped) {
        std::puts(skipped.what());
        return VulkanTestSkipped;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
