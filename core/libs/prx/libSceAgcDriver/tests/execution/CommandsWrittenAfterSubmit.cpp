#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VideoOutput.hpp"
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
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
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <exception>
#include <initializer_list>
#include <iostream>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace AgcDriver::DriverDetail {

struct DriverTestAccess {
    static bool TitleHeld() {
        auto& driver = Driver::Get();
        std::lock_guard lock(driver.mutex);
        return driver.idleWaiters != 0;
    }
};

}

namespace {

constexpr std::size_t BlockBytes = 65536;
constexpr std::size_t GateOffset = 0;
constexpr std::size_t RootOffset = 0x4000;
constexpr std::size_t GraphicsGateOffset = 0x5000;
constexpr std::size_t GraphicsOffset = 0x6000;
constexpr std::size_t NestedOffset = 0x7000;
constexpr std::size_t LabelOffset = 0x8000;
constexpr std::size_t AwaitedOffset = 0x8100;
constexpr std::size_t ProceedOffset = 0x8200;
constexpr std::size_t StartedOffset = 0x8300;
constexpr std::uint32_t ComputeQueue = 0x20;
constexpr std::uint32_t RewrittenQueue = 0x21;
constexpr std::uint32_t RewindValid = 0x80000000u;
constexpr std::uint32_t Before = 1;
constexpr std::uint32_t After = 2;
constexpr std::uint32_t OutputHandle = 7;
constexpr std::uint32_t BusyOutputHandle = 8;

using Words = std::vector<std::uint32_t>;

struct Header {
    Shader shader{};
    ShaderUserData userData{};
};

struct StoreProgram {
    alignas(256) std::array<std::uint32_t, 20> code{};
    alignas(8) Header header{};
};

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(BlockBytes, 65536));
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, BlockBytes, PAGE_READWRITE, BlockBytes);
#else
        constexpr std::uintptr_t alignment = 65536;
        void* mapped = mmap(nullptr, BlockBytes + alignment, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            block = reinterpret_cast<std::uint8_t*>((reinterpret_cast<std::uintptr_t>(mapped) + alignment - 1) & ~(alignment - 1));
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, BlockBytes);
        }
#endif
        if (block == nullptr) throw std::runtime_error("cannot allocate a guest block");
        std::memset(block, 0, BlockBytes);
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    }

    void Unmap() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(block, BlockBytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, BlockBytes);
#else
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, BlockBytes);
        munmap(block, BlockBytes);
#endif
        block = nullptr;
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint64_t At(std::size_t offset) const { return reinterpret_cast<std::uintptr_t>(block + offset); }
    std::uint32_t* Dwords(std::size_t offset) const { return reinterpret_cast<std::uint32_t*>(block + offset); }
    void Put(std::size_t offset, const Words& words) const { std::memcpy(block + offset, words.data(), words.size() * sizeof(std::uint32_t)); }

private:
    std::uint8_t* block = nullptr;
};

std::uint32_t Low(std::uint64_t value) { return static_cast<std::uint32_t>(value); }
std::uint32_t High(std::uint64_t value) { return static_cast<std::uint32_t>(value >> 32u); }

void Append(Words& commands, std::uint32_t opcode, std::initializer_list<std::uint32_t> payload) {
    commands.push_back(0xc0000000u | (static_cast<std::uint32_t>(payload.size() - 1) << 16u) | (opcode << 8u));
    commands.insert(commands.end(), payload);
}

Words WriteWord(std::uint64_t address, std::uint32_t value) {
    Words words;
    Append(words, 0x37, {0x04100500u, Low(address), High(address), value});
    return words;
}

struct LabelStore {
    const char* name;
    Words packet;
};

LabelStore CopyWord(std::uint64_t address, std::uint32_t value) {
    LabelStore store{"COPY_DATA", {}};
    Append(store.packet, 0x40, {0x100205u, value, 0u, Low(address), High(address)});
    return store;
}

LabelStore FillWords(std::uint64_t address, std::uint32_t value) {
    LabelStore store{"128-byte DMA_DATA", {}};
    Append(store.packet, 0x50, {0x40000000u, value, 0u, Low(address), High(address), 128u});
    return store;
}

LabelStore WriteWords(std::uint64_t address, std::uint32_t value) {
    LabelStore store{"68-byte WRITE_DATA", {0xc0133700u, 0x04100500u, Low(address), High(address)}};
    store.packet.resize(21, value);
    return store;
}

Words Unwritten(Words packet) {
    packet[0] = (packet[0] & 0xffff00ffu) | 0x1000u;
    return packet;
}

void AppendWait(Words& commands, std::uint64_t address, std::uint32_t value) {
    Append(commands, 0x3c, {0x13u, Low(address), High(address), value, 0xffffffffu, 10u});
}

void BuildStore(StoreProgram& program, const std::array<std::uint32_t, 4>& words) {
    std::size_t at = 0;
    program.code[at++] = 0x7e1a0280u;
    for (std::uint32_t word = 0; word < 4; ++word) {
        program.code[at++] = 0x7e1802ffu;
        program.code[at++] = words[word];
        program.code[at++] = 0xdc708000u | (word * 4u);
        program.code[at++] = 0x00020c0du;
    }
    program.code[at++] = 0xbf810000u;
    auto& shader = program.header.shader;
    shader.file_header = 0x34333231u;
    shader.version = 0x18u;
    shader.header_size = sizeof(Header);
    shader.shader_size = sizeof(program.code);
    shader.code = program.code.data();
    AgcDriverRegisterShader_nid_postfix(&shader);
}

void SubmitGraphics(const std::uint32_t* words, std::size_t count) {
    Packet packet{const_cast<std::uint32_t*>(words), static_cast<std::uint32_t>(count), 0, {}};
    if (sceAgcDriverSubmitDcb(&packet) != 0) throw std::runtime_error("a graphics submission failed");
}

void SubmitCompute(std::uint32_t queue, const std::uint32_t* words, std::size_t count) {
    const Packet packet{const_cast<std::uint32_t*>(words), static_cast<std::uint32_t>(count), 0, {}};
    if (sceAgcDriverSubmitAcb(queue, &packet) != 0) throw std::runtime_error("a compute submission failed");
}

Words StoreFrom(const StoreProgram& program, std::uint64_t target) {
    const auto code = reinterpret_cast<std::uintptr_t>(program.code.data());
    Words compute;
    Append(compute, 0x76, {0x20c, Low(code >> 8u), High(code >> 8u)});
    Append(compute, 0x76, {0x207, 1u, 1u, 1u});
    Append(compute, 0x76, {0x213, 4u << 1u});
    Append(compute, 0x76, {0x240, 0u, 0u, Low(target), High(target)});
    Append(compute, 0x15, {1u, 1u, 1u, 0x8041u});
    return compute;
}

void SubmitStoreThenRelease(const StoreProgram& program, std::uint64_t target, std::uint64_t control) {
    auto compute = StoreFrom(program, target);
    Append(compute, 0x49, {0x528u, 0x20010000u, Low(control), High(control), RewindValid, 0u, 0u});
    SubmitCompute(ComputeQueue, compute.data(), compute.size());
}

std::uint32_t AwaitLabel(const std::uint32_t* label) {
    const std::atomic_ref<std::uint32_t> value(*const_cast<std::uint32_t*>(label));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (value.load() == 0 && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return value.load();
}

struct Case {
    const char* name;
    Words before;
    std::array<std::uint32_t, 4> stored;
    std::size_t storeOffset;
    bool ownQueue = false;
};

void Run(StoreProgram& program, const GuestBlock& memory, const Case& test) {
    const auto name = std::string(test.name);
    auto* gate = memory.Dwords(GateOffset);
    auto* root = memory.Dwords(RootOffset);
    auto* label = memory.Dwords(LabelOffset);
    std::atomic_ref<std::uint32_t>(*label).store(0);
    Words gated;
    Append(gated, 0x59, {0u});
    const auto target = memory.At(RootOffset) + test.storeOffset * sizeof(std::uint32_t);
    BuildStore(program, test.stored);
    const auto passed = test.ownQueue ? StoreFrom(program, target) : WriteWord(memory.At(LabelOffset + 16), Before);
    gated.insert(gated.end(), passed.begin(), passed.end());
    memory.Put(GateOffset, gated);
    memory.Put(RootOffset, test.before);

    SubmitGraphics(gate, gated.size());
    SubmitGraphics(root, test.before.size());

    if (test.ownQueue) std::atomic_ref<std::uint32_t>(gate[1]).store(RewindValid);
    else SubmitStoreThenRelease(program, target, memory.At(GateOffset) + sizeof(std::uint32_t));

    const auto seen = AwaitLabel(label);
    if (seen == 0) std::atomic_ref<std::uint32_t>(root[1]).store(RewindValid);
    AgcDriverWaitIdle_nid_postfix();
    if (seen != After) throw std::runtime_error(name + ": the label holds " + std::to_string(seen) + ", not " + std::to_string(After) + (seen == 0 ? " (queue 0 did not get past the copied commands)" : " (queue 0 ran the copied commands)"));
    std::printf("%s: correct\n", name.c_str());
}

void RunComputeWait(StoreProgram& program, const GuestBlock& memory) {
    const std::string name = "a compute wait a dispatch wrote after the submission";
    std::atomic_ref<std::uint32_t>(*memory.Dwords(LabelOffset)).store(0);
    std::atomic_ref<std::uint32_t>(*memory.Dwords(AwaitedOffset)).store(0);
    const auto awaited = memory.At(AwaitedOffset);
    Words gate;
    Append(gate, 0x59, {0u});
    memory.Put(GateOffset, gate);
    memory.Put(GraphicsGateOffset, gate);
    const auto graphics = WriteWord(awaited, 1u);
    memory.Put(GraphicsOffset, graphics);
    auto root = WriteWord(memory.At(GraphicsGateOffset) + sizeof(std::uint32_t), RewindValid);
    const auto waitAt = root.size();
    Append(root, 0x10, {0x13u, Low(awaited), High(awaited), 1u, 0xffffffffu, 10u});
    const auto after = WriteWord(memory.At(LabelOffset), After);
    root.insert(root.end(), after.begin(), after.end());
    memory.Put(RootOffset, root);
    BuildStore(program, {0xc0053c00u, root[waitAt + 1], root[waitAt + 2], root[waitAt + 3]});

    SubmitCompute(RewrittenQueue, memory.Dwords(GateOffset), gate.size());
    SubmitCompute(RewrittenQueue, memory.Dwords(RootOffset), root.size());
    SubmitGraphics(memory.Dwords(GraphicsGateOffset), gate.size());
    SubmitGraphics(memory.Dwords(GraphicsOffset), graphics.size());
    SubmitStoreThenRelease(program, memory.At(RootOffset) + waitAt * sizeof(std::uint32_t), memory.At(GateOffset) + sizeof(std::uint32_t));

    const auto seen = AwaitLabel(memory.Dwords(LabelOffset));
    if (seen == 0) std::atomic_ref<std::uint32_t>(*memory.Dwords(AwaitedOffset)).store(1u);
    AgcDriverWaitIdle_nid_postfix();
    if (seen != After) throw std::runtime_error(name + ": queue 0 stayed behind the compute queue that waits for it");
    std::printf("%s: correct\n", name.c_str());
}

enum class StoreIn { Submitted, BehindRewind, Rewritten, RewrittenCalled };

void RunLaterWait(StoreProgram* program, const GuestBlock& memory, StoreIn where, bool submittedLater, const LabelStore& labelStore) {
    constexpr std::array<const char*, 4> Places{"the commands of the submission before", "the commands behind a REWIND", "the rewritten commands", "a rewritten buffer that the commands call"};
    const auto name = std::string("a wait submitted ") + (submittedLater ? "while " : "before ") + Places.at(static_cast<std::size_t>(where)) + (submittedLater ? " still had to store its label with a " : " were read, which store its label with a ") + labelStore.name;
    const std::atomic_ref<std::uint32_t> passed(*memory.Dwords(LabelOffset));
    const std::atomic_ref<std::uint32_t> started(*memory.Dwords(StartedOffset));
    const std::atomic_ref<std::uint32_t> awaited(*memory.Dwords(AwaitedOffset));
    const std::atomic_ref<std::uint32_t> proceed(*memory.Dwords(ProceedOffset));
    passed.store(0);
    started.store(0);
    awaited.store(1);
    proceed.store(submittedLater ? 0u : 1u);
    Words gate;
    Append(gate, 0x59, {0u});
    memory.Put(GateOffset, gate);
    auto commands = where == StoreIn::BehindRewind ? gate : Words{};
    const auto start = WriteWord(memory.At(StartedOffset), 1u);
    commands.insert(commands.end(), start.begin(), start.end());
    AppendWait(commands, memory.At(ProceedOffset), 1u);
    const auto storeAt = commands.size();
    const auto& store = labelStore.packet;
    const auto submitted = program != nullptr ? Unwritten(store) : store;
    commands.insert(commands.end(), submitted.begin(), submitted.end());
    const auto commandsOffset = where == StoreIn::RewrittenCalled ? NestedOffset : RootOffset;
    memory.Put(commandsOffset, commands);
    auto root = commands;
    if (where == StoreIn::RewrittenCalled) {
        BuildStore(*program, {store[0], store[1], store[2], store[3]});
        root = StoreFrom(*program, memory.At(NestedOffset) + storeAt * sizeof(std::uint32_t));
        Append(root, 0x3f, {Low(memory.At(NestedOffset)), High(memory.At(NestedOffset)), static_cast<std::uint32_t>(commands.size())});
        memory.Put(RootOffset, root);
    }
    Words later;
    AppendWait(later, memory.At(AwaitedOffset), 1u);
    const auto after = WriteWord(memory.At(LabelOffset), After);
    later.insert(later.end(), after.begin(), after.end());
    memory.Put(GraphicsOffset, later);
    if (where == StoreIn::Rewritten) {
        BuildStore(*program, {store[0], store[1], store[2], store[3]});
        SubmitGraphics(memory.Dwords(GateOffset), gate.size());
    }
    SubmitGraphics(memory.Dwords(RootOffset), root.size());
    if (!submittedLater) SubmitGraphics(memory.Dwords(GraphicsOffset), later.size());
    if (where == StoreIn::Rewritten) SubmitStoreThenRelease(*program, memory.At(RootOffset) + storeAt * sizeof(std::uint32_t), memory.At(GateOffset) + sizeof(std::uint32_t));
    else if (where == StoreIn::BehindRewind) std::atomic_ref<std::uint32_t>(memory.Dwords(RootOffset)[1]).store(RewindValid);
    if (submittedLater) {
        const bool running = AwaitLabel(memory.Dwords(StartedOffset)) != 0;
        SubmitGraphics(memory.Dwords(GraphicsOffset), later.size());
        proceed.store(1u);
        if (!running) throw std::runtime_error(name + ": the commands did not start");
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    const auto stored = [&] {
        AgcDriver::GuestMemory::FlushGpuWrites(memory.At(AwaitedOffset), sizeof(std::uint32_t));
        return awaited.load() == 0;
    };
    while (!stored() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const bool ran = stored();
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    const bool early = passed.load() != 0;
    awaited.store(1u);
    const auto seen = AwaitLabel(memory.Dwords(LabelOffset));
    AgcDriverWaitIdle_nid_postfix();
    if (!ran) throw std::runtime_error(name + ": the store did not run");
    if (early) throw std::runtime_error(name + ": the wait passed on the value from before the store");
    if (seen != After) throw std::runtime_error(name + ": the wait never passed");
    std::printf("%s: correct\n", name.c_str());
}

void RunWaitWithoutStore(StoreProgram* removed, const GuestBlock& memory, const LabelStore& labelStore) {
    const auto name = removed == nullptr ? std::string("a wait behind a REWIND whose label a later submission stores with a ") + labelStore.name : std::string("a wait of rewritten commands whose copy stored its label with a ") + labelStore.name;
    const std::atomic_ref<std::uint32_t> awaited(*memory.Dwords(AwaitedOffset));
    const std::atomic_ref<std::uint32_t> proceed(*memory.Dwords(ProceedOffset));
    for (const auto offset : {LabelOffset, StartedOffset, ProceedOffset}) std::atomic_ref<std::uint32_t>(*memory.Dwords(offset)).store(0);
    awaited.store(1);
    Words gate;
    Append(gate, 0x59, {0u});
    memory.Put(GateOffset, gate);
    auto root = removed == nullptr ? gate : labelStore.packet;
    const auto start = WriteWord(memory.At(StartedOffset), 1u);
    root.insert(root.end(), start.begin(), start.end());
    AppendWait(root, memory.At(ProceedOffset), 1u);
    AppendWait(root, memory.At(AwaitedOffset), 1u);
    const auto after = WriteWord(memory.At(LabelOffset), After);
    root.insert(root.end(), after.begin(), after.end());
    memory.Put(RootOffset, root);
    memory.Put(GraphicsOffset, labelStore.packet);
    if (removed != nullptr) {
        const auto unwritten = Unwritten(labelStore.packet);
        BuildStore(*removed, {unwritten[0], unwritten[1], unwritten[2], unwritten[3]});
        SubmitGraphics(memory.Dwords(GateOffset), gate.size());
        SubmitGraphics(memory.Dwords(RootOffset), root.size());
        SubmitStoreThenRelease(*removed, memory.At(RootOffset), memory.At(GateOffset) + sizeof(std::uint32_t));
    } else {
        SubmitGraphics(memory.Dwords(RootOffset), root.size());
        SubmitGraphics(memory.Dwords(GraphicsOffset), labelStore.packet.size());
        std::atomic_ref<std::uint32_t>(memory.Dwords(RootOffset)[1]).store(RewindValid);
    }
    const bool running = AwaitLabel(memory.Dwords(StartedOffset)) != 0;
    awaited.store(0);
    proceed.store(1u);
    const auto seen = AwaitLabel(memory.Dwords(LabelOffset));
    awaited.store(1u);
    AgcDriverWaitIdle_nid_postfix();
    if (!running) throw std::runtime_error(name + ": the commands did not start");
    if (seen != After) throw std::runtime_error(name + ": the wait was satisfied when its commands were read but did not pass, as that store counted");
    std::printf("%s: correct\n", name.c_str());
}

enum class FinishedStore { BeforeRewind, RewrittenBeforeRewind, RewrittenNested };

void RunWaitAfterFinished(StoreProgram* program, const GuestBlock& memory, FinishedStore kind, const LabelStore& labelStore, std::uint32_t queue = 0) {
    const auto submit = [&](std::size_t offset, std::size_t count) { queue == 0 ? SubmitGraphics(memory.Dwords(offset), count) : SubmitCompute(queue, memory.Dwords(offset), count); };
    const std::string name = std::string(queue == 0 ? "" : "compute ") + labelStore.name + ": " + (kind == FinishedStore::BeforeRewind ? "a wait after a finished store ahead of a REWIND"
        : kind == FinishedStore::RewrittenBeforeRewind ? "a wait after a finished store of rewritten commands ahead of a REWIND"
                                                       : "a wait after a finished store of a changed buffer inside rewritten commands");
    const std::atomic_ref<std::uint32_t> passed(*memory.Dwords(LabelOffset));
    const std::atomic_ref<std::uint32_t> awaited(*memory.Dwords(AwaitedOffset));
    const std::atomic_ref<std::uint32_t> control(memory.Dwords(GateOffset)[1]);
    passed.store(0);
    awaited.store(0);
    Words gate;
    Append(gate, 0x59, {0u});
    memory.Put(GateOffset, gate);
    const auto& store = labelStore.packet;
    Words root;
    std::size_t storeAt = 0;
    auto stored = store;
    if (kind == FinishedStore::RewrittenNested) {
        memory.Put(NestedOffset, Unwritten(store));
        root = WriteWord(memory.At(NestedOffset), store[0]);
        storeAt = root.size();
        stored = WriteWord(memory.At(LabelOffset + 32), 1u);
        const auto changed = Unwritten(stored);
        root.insert(root.end(), changed.begin(), changed.end());
        Append(root, 0x3f, {Low(memory.At(NestedOffset)), High(memory.At(NestedOffset)), static_cast<std::uint32_t>(store.size())});
    } else {
        root = kind == FinishedStore::BeforeRewind ? store : Unwritten(store);
        Append(root, 0x59, {RewindValid});
    }
    const auto after = WriteWord(memory.At(LabelOffset), After);
    root.insert(root.end(), after.begin(), after.end());
    memory.Put(RootOffset, root);
    if (program == nullptr) {
        submit(RootOffset, root.size());
    } else {
        BuildStore(*program, {stored[0], stored[1], stored[2], stored[3]});
        submit(GateOffset, gate.size());
        submit(RootOffset, root.size());
        SubmitStoreThenRelease(*program, memory.At(RootOffset) + storeAt * sizeof(std::uint32_t), memory.At(GateOffset) + sizeof(std::uint32_t));
    }
    const bool finished = AwaitLabel(memory.Dwords(LabelOffset)) == After;
    AgcDriverWaitIdle_nid_postfix();
    AgcDriver::GuestMemory::FlushGpuWrites(memory.At(AwaitedOffset), sizeof(std::uint32_t));
    if (!finished || awaited.load() != 1u) throw std::runtime_error(name + ": the store did not run");

    passed.store(0);
    control.store(0);
    Words later;
    Append(later, 0x3c, {0x13u, Low(memory.At(AwaitedOffset)), High(memory.At(AwaitedOffset)), 1u, 0xffffffffu, 10u});
    later.insert(later.end(), after.begin(), after.end());
    memory.Put(GraphicsOffset, later);
    submit(GateOffset, gate.size());
    submit(GraphicsOffset, later.size());
    awaited.store(0);
    control.store(RewindValid);
    const auto seen = AwaitLabel(memory.Dwords(LabelOffset));
    awaited.store(1u);
    AgcDriverWaitIdle_nid_postfix();
    if (seen != After) throw std::runtime_error(name + ": the wait was satisfied at its submission but did not pass, as the finished store still counted");
    std::printf("%s: correct\n", name.c_str());
}

void RunStoreBeforeCall(const GuestBlock& memory, std::uint32_t queue) {
    const std::string name = queue == 0 ? "a buffer a store changed right before its call" : "a buffer a store of a compute queue changed right before its call";
    const std::atomic_ref<std::uint32_t> stored(*memory.Dwords(AwaitedOffset));
    std::atomic_ref<std::uint32_t>(*memory.Dwords(LabelOffset)).store(0);
    stored.store(0);
    auto nested = WriteWord(memory.At(AwaitedOffset), 1u);
    auto root = WriteWord(memory.At(NestedOffset), nested[0]);
    nested[0] = 0xc0031000u;
    memory.Put(NestedOffset, nested);
    Append(root, 0x3f, {Low(memory.At(NestedOffset)), High(memory.At(NestedOffset)), static_cast<std::uint32_t>(nested.size())});
    const auto after = WriteWord(memory.At(LabelOffset), After);
    root.insert(root.end(), after.begin(), after.end());
    memory.Put(RootOffset, root);
    if (queue == 0) SubmitGraphics(memory.Dwords(RootOffset), root.size());
    else SubmitCompute(queue, memory.Dwords(RootOffset), root.size());
    const auto seen = AwaitLabel(memory.Dwords(LabelOffset));
    AgcDriverWaitIdle_nid_postfix();
    if (seen != After) throw std::runtime_error(name + ": the commands behind the call did not run");
    if (stored.load() != 1u) throw std::runtime_error(name + ": the call ran the copied buffer");
    std::printf("%s: correct\n", name.c_str());
}

void RunStoreOfSubmissionBefore(const GuestBlock& memory, bool parses) {
    const std::string name = parses ? "commands a store of the submission before changed" : "commands no packet starts before a store of the submission before wrote them";
    const std::atomic_ref<std::uint32_t> stored(*memory.Dwords(AwaitedOffset));
    std::atomic_ref<std::uint32_t>(*memory.Dwords(LabelOffset)).store(0);
    stored.store(0);
    auto root = WriteWord(memory.At(AwaitedOffset), 1u);
    Words gate;
    Append(gate, 0x59, {0u});
    const auto change = WriteWord(memory.At(RootOffset), root[0]);
    gate.insert(gate.end(), change.begin(), change.end());
    root[0] = parses ? 0xc0031000u : 0x0304a4d8u;
    const auto after = WriteWord(memory.At(LabelOffset), After);
    root.insert(root.end(), after.begin(), after.end());
    memory.Put(GateOffset, gate);
    memory.Put(RootOffset, root);
    SubmitGraphics(memory.Dwords(GateOffset), gate.size());
    SubmitGraphics(memory.Dwords(RootOffset), root.size());
    std::atomic_ref<std::uint32_t>(memory.Dwords(GateOffset)[1]).store(RewindValid);
    const auto seen = AwaitLabel(memory.Dwords(LabelOffset));
    AgcDriverWaitIdle_nid_postfix();
    if (seen != After) throw std::runtime_error(name + ": the commands did not run");
    if (stored.load() != 1u) throw std::runtime_error(name + ": the copied commands ran");
    std::printf("%s: correct\n", name.c_str());
}

struct Tickets {
    std::mutex mutex;
    std::condition_variable changed;
    std::array<std::uint64_t, 16> issued{};
    std::array<std::set<std::uint64_t>, 16> completed{};
    std::vector<std::uint64_t> waited;
    int timedOut = 0;
    std::uint32_t* storedByFlip = nullptr;
    std::vector<std::uint32_t> storedWhenReached;
};

class TicketWait final : public AgcDriver::IRenderingWait {
public:
    TicketWait(std::shared_ptr<Tickets> tickets, std::uint32_t index, std::uint64_t ticket) : tickets(std::move(tickets)), index(index), ticket(ticket) {}
    void Wait() override {
        std::unique_lock lock(tickets->mutex);
        tickets->waited.push_back(ticket);
        if (!tickets->changed.wait_for(lock, std::chrono::seconds(3), [&] { return static_cast<std::uint64_t>(std::distance(tickets->completed[index].begin(), tickets->completed[index].upper_bound(ticket))) == ticket; })) ++tickets->timedOut;
    }

private:
    std::shared_ptr<Tickets> tickets;
    std::uint32_t index;
    std::uint64_t ticket;
};

class ReachedFlipsWait final : public AgcDriver::IRenderingWait {
public:
    ReachedFlipsWait(std::shared_ptr<Tickets> tickets, std::uint32_t index) : tickets(std::move(tickets)), index(index) {}
    void Wait() override {
        std::lock_guard lock(tickets->mutex);
        tickets->waited.push_back(tickets->completed[index].empty() ? 0u : *tickets->completed[index].rbegin());
    }

private:
    std::shared_ptr<Tickets> tickets;
    std::uint32_t index;
};

class TicketFlip final : public AgcDriver::IFlipRequest {
public:
    TicketFlip(std::shared_ptr<Tickets> tickets, std::uint32_t index, std::uint64_t ticket) : tickets(std::move(tickets)), index(index), ticket(ticket) {}
    void GpuReached() override {
        std::lock_guard lock(tickets->mutex);
        if (tickets->storedByFlip != nullptr) tickets->storedWhenReached.push_back(std::atomic_ref<std::uint32_t>(*tickets->storedByFlip).load());
    }
    void GpuReady(const std::shared_ptr<AgcDriver::FrameTiming>&) override {
        {
            std::lock_guard lock(tickets->mutex);
            tickets->completed[index].insert(ticket);
        }
        tickets->changed.notify_all();
    }
    void Fail(std::exception_ptr) noexcept override {}

private:
    std::shared_ptr<Tickets> tickets;
    std::uint32_t index;
    std::uint64_t ticket;
};

class TicketOutput final : public AgcDriver::IVideoOutput {
public:
    std::shared_ptr<Tickets> tickets = std::make_shared<Tickets>();
    std::shared_ptr<AgcDriver::IRenderingWait> CaptureRenderingWait(std::uint32_t index) override {
        std::lock_guard lock(tickets->mutex);
        return std::make_shared<TicketWait>(tickets, index, tickets->issued.at(index));
    }
    std::shared_ptr<AgcDriver::IRenderingWait> CaptureReachedFlipsWait(std::uint32_t index) override { return std::make_shared<ReachedFlipsWait>(tickets, index); }
    std::shared_ptr<AgcDriver::IFlipRequest> Reserve(const AgcDriver::FlipInfo& info) override {
        std::lock_guard lock(tickets->mutex);
        return std::make_shared<TicketFlip>(tickets, info.index, ++tickets->issued.at(info.index));
    }
    void Fail(std::exception_ptr) noexcept override {}
};

struct WaitCase {
    const char* name;
    std::uint32_t buffer;
    bool waitInCopy;
    bool parses;
    bool flippedLater;
    std::vector<std::uint64_t> expected;
};

void SubmitRenderingWait(StoreProgram& program, const GuestBlock& memory, const WaitCase& test, const Words& eopFlip = {}) {
    const std::array<std::uint32_t, 4> wait{AgcDriver::RenderingWaitPacketHeader, OutputHandle, test.buffer, 0u};
    const Words flip = eopFlip.empty() ? Words{AgcDriver::FlipPacketHeader, OutputHandle, test.buffer, 1u, 0u, 0u} : eopFlip;
    std::atomic_ref<std::uint32_t>(*memory.Dwords(LabelOffset)).store(0);
    Words gate;
    Append(gate, 0x59, {0u});
    memory.Put(GateOffset, gate);
    const auto after = WriteWord(memory.At(LabelOffset), After);
    Words root(4, 0x80000000u);
    if (test.waitInCopy) root.assign(wait.begin(), wait.end());
    if (!test.parses) root[0] = 0x0304a4d8u;
    const std::size_t storeAt = test.waitInCopy ? root.size() : 0;
    root.insert(root.end(), after.begin(), after.end());
    if (test.waitInCopy) {
        root[storeAt] = 0xc0031000u;
        BuildStore(program, {after[0], after[1], after[2], after[3]});
    } else {
        BuildStore(program, wait);
    }
    memory.Put(RootOffset, root);
    memory.Put(GraphicsOffset, flip);
    SubmitGraphics(memory.Dwords(GateOffset), gate.size());
    SubmitGraphics(memory.Dwords(RootOffset), root.size());
    if (test.flippedLater) SubmitGraphics(memory.Dwords(GraphicsOffset), flip.size());
    SubmitStoreThenRelease(program, memory.At(RootOffset) + storeAt * sizeof(std::uint32_t), memory.At(GateOffset) + sizeof(std::uint32_t));
}

void RunSubmittedWait(const GuestBlock& memory, const std::shared_ptr<TicketOutput>& output, const WaitCase& test, const std::function<void()>& submit) {
    const auto name = std::string(test.name);
    {
        std::lock_guard lock(output->tickets->mutex);
        output->tickets->waited.clear();
        output->tickets->timedOut = 0;
    }
    submit();
    const auto seen = AwaitLabel(memory.Dwords(LabelOffset));
    AgcDriverWaitIdle_nid_postfix();
    std::lock_guard lock(output->tickets->mutex);
    if (output->tickets->timedOut != 0) throw std::runtime_error(name + ": the wait's queue waited for a flip behind the wait");
    if (seen != After) throw std::runtime_error(name + ": the commands behind the wait did not run");
    if (output->tickets->waited != test.expected) throw std::runtime_error(name + ": " + std::to_string(output->tickets->waited.size()) + " waits ran, the last for flip " + (output->tickets->waited.empty() ? "none" : std::to_string(output->tickets->waited.back())));
    std::printf("%s: correct\n", name.c_str());
}

void RunRenderingWait(StoreProgram& program, const GuestBlock& memory, const std::shared_ptr<TicketOutput>& output, const WaitCase& test) {
    RunSubmittedWait(memory, output, test, [&] { SubmitRenderingWait(program, memory, test); });
}

Words FlipOf(std::uint32_t buffer) {
    return {AgcDriver::FlipPacketHeader, OutputHandle, buffer, 1u, 0u, 0u};
}

Words WaitThenLabel(const GuestBlock& memory, std::uint32_t buffer) {
    Words commands{AgcDriver::RenderingWaitPacketHeader, OutputHandle, buffer, 0u};
    const auto after = WriteWord(memory.At(LabelOffset), After);
    commands.insert(commands.end(), after.begin(), after.end());
    return commands;
}

void RunWaitBehindRewind(const GuestBlock& memory, const std::shared_ptr<TicketOutput>& output, bool behindOwnFlip) {
    const WaitCase test{behindOwnFlip ? "a rendering wait behind a REWIND and a flip, for a buffer a later submission flips again" : "a rendering wait behind a REWIND for a buffer a later submission flips", behindOwnFlip ? 5u : 4u, true, true, true, {behindOwnFlip ? 2u : 0u}};
    RunSubmittedWait(memory, output, test, [&] {
        std::atomic_ref<std::uint32_t>(*memory.Dwords(LabelOffset)).store(0);
        Words root;
        Append(root, 0x59, {0u});
        const auto flip = FlipOf(test.buffer);
        if (behindOwnFlip) root.insert(root.end(), flip.begin(), flip.end());
        const auto wait = WaitThenLabel(memory, test.buffer);
        root.insert(root.end(), wait.begin(), wait.end());
        memory.Put(RootOffset, root);
        memory.Put(GraphicsOffset, flip);
        SubmitGraphics(memory.Dwords(RootOffset), root.size());
        SubmitGraphics(memory.Dwords(GraphicsOffset), flip.size());
        std::atomic_ref<std::uint32_t>(memory.Dwords(RootOffset)[1]).store(RewindValid);
    });
}

void RunWaitBeforeFlipOfOtherQueue(const GuestBlock& memory, const std::shared_ptr<TicketOutput>& output) {
    const WaitCase test{"a rendering wait behind a REWIND of a compute queue for a buffer the graphics queue flips after it", 6, true, true, true, {0}};
    RunSubmittedWait(memory, output, test, [&] {
        std::atomic_ref<std::uint32_t>(*memory.Dwords(LabelOffset)).store(0);
        Words root;
        Append(root, 0x59, {0u});
        const auto wait = WaitThenLabel(memory, test.buffer);
        root.insert(root.end(), wait.begin(), wait.end());
        Words graphics;
        Append(graphics, 0x3c, {0x13u, Low(memory.At(LabelOffset)), High(memory.At(LabelOffset)), After, 0xffffffffu, 10u});
        const auto flip = FlipOf(test.buffer);
        graphics.insert(graphics.end(), flip.begin(), flip.end());
        memory.Put(RootOffset, root);
        memory.Put(GraphicsOffset, graphics);
        SubmitCompute(RewrittenQueue, memory.Dwords(RootOffset), root.size());
        SubmitGraphics(memory.Dwords(GraphicsOffset), graphics.size());
        std::atomic_ref<std::uint32_t>(memory.Dwords(RootOffset)[1]).store(RewindValid);
    });
}

Words EopFlipOf(const GuestBlock& memory, std::uint32_t buffer) {
    const auto token = AgcDriverReserveEopFlip_nid_postfix({OutputHandle, static_cast<std::int32_t>(buffer), 1u, 0});
    return {0xc0064900u, 0x06200504u, 0x42010000u, Low(memory.At(AwaitedOffset)), High(memory.At(AwaitedOffset)), 1u, 0u, token};
}

void RunWaitBeforeEopFlip(StoreProgram& program, const GuestBlock& memory, const std::shared_ptr<TicketOutput>& output) {
    const WaitCase test{"a first rendering wait a dispatch wrote for a buffer an EOP flip of a later submission shows", 7, false, false, true, {0}};
    std::atomic_ref<std::uint32_t>(*memory.Dwords(AwaitedOffset)).store(0);
    {
        std::lock_guard lock(output->tickets->mutex);
        output->tickets->storedByFlip = memory.Dwords(AwaitedOffset);
    }
    RunSubmittedWait(memory, output, test, [&] { SubmitRenderingWait(program, memory, test, EopFlipOf(memory, test.buffer)); });
    std::lock_guard lock(output->tickets->mutex);
    output->tickets->storedByFlip = nullptr;
    if (output->tickets->storedWhenReached != std::vector<std::uint32_t>{0u}) throw std::runtime_error("an EOP flip was not reached before its label was stored");
}

void WaitOnce(const GuestBlock& memory, std::uint32_t buffer) {
    std::atomic_ref<std::uint32_t>(*memory.Dwords(LabelOffset)).store(0);
    const auto commands = WaitThenLabel(memory, buffer);
    memory.Put(GraphicsOffset, commands);
    SubmitGraphics(memory.Dwords(GraphicsOffset), commands.size());
    AgcDriverWaitIdle_nid_postfix();
}

void RunWaitBeforeOwnEopFlip(StoreProgram& program, const GuestBlock& memory, const std::shared_ptr<TicketOutput>& output) {
    const WaitCase test{"a rendering wait a dispatch wrote before an EOP flip of its buffer in the same commands", 9, false, true, false, {0}};
    WaitOnce(memory, test.buffer);
    RunSubmittedWait(memory, output, test, [&] {
        std::atomic_ref<std::uint32_t>(*memory.Dwords(LabelOffset)).store(0);
        const auto flip = EopFlipOf(memory, test.buffer);
        Words gate;
        Append(gate, 0x59, {0u});
        memory.Put(GateOffset, gate);
        Words root(4 + flip.size(), 0x80000000u);
        const auto after = WriteWord(memory.At(LabelOffset), After);
        root.insert(root.end(), after.begin(), after.end());
        memory.Put(RootOffset, root);
        BuildStore(program, {AgcDriver::RenderingWaitPacketHeader, OutputHandle, test.buffer, 0u});
        SubmitGraphics(memory.Dwords(GateOffset), gate.size());
        SubmitGraphics(memory.Dwords(RootOffset), root.size());
        memory.Put(RootOffset + 4 * sizeof(std::uint32_t), flip);
        SubmitStoreThenRelease(program, memory.At(RootOffset), memory.At(GateOffset) + sizeof(std::uint32_t));
    });
}

void RunWaitBehindHeldFlip(StoreProgram& program, const GuestBlock& memory, const std::shared_ptr<TicketOutput>& output) {
    const WaitCase test{"a rendering wait rewritten commands kept behind a flip an earlier REWIND held", 10, true, true, false, {1}};
    WaitOnce(memory, test.buffer);
    RunSubmittedWait(memory, output, test, [&] {
        std::atomic_ref<std::uint32_t>(*memory.Dwords(LabelOffset)).store(0);
        Words gate;
        Append(gate, 0x59, {0u});
        const auto flip = FlipOf(test.buffer);
        gate.insert(gate.end(), flip.begin(), flip.end());
        memory.Put(GateOffset, gate);
        auto root = WaitThenLabel(memory, test.buffer);
        BuildStore(program, {root[4], root[5], root[6], root[7]});
        root[4] = 0xc0031000u;
        memory.Put(RootOffset, root);
        SubmitGraphics(memory.Dwords(GateOffset), gate.size());
        SubmitGraphics(memory.Dwords(RootOffset), root.size());
        SubmitStoreThenRelease(program, memory.At(RootOffset) + 4 * sizeof(std::uint32_t), memory.At(GateOffset) + sizeof(std::uint32_t));
    });
}

void RunWaitBehindWrittenFlip(StoreProgram& program, const GuestBlock& memory, const std::shared_ptr<TicketOutput>& output) {
    const WaitCase test{"a rendering wait behind a flip of its buffer a dispatch wrote", 8, true, true, false, {1}};
    RunSubmittedWait(memory, output, test, [&] {
        std::atomic_ref<std::uint32_t>(*memory.Dwords(LabelOffset)).store(0);
        Words gate;
        Append(gate, 0x59, {0u});
        memory.Put(GateOffset, gate);
        const auto flip = FlipOf(test.buffer);
        auto root = flip;
        root[0] = 0xc0041000u;
        const auto wait = WaitThenLabel(memory, test.buffer);
        root.insert(root.end(), wait.begin(), wait.end());
        memory.Put(RootOffset, root);
        BuildStore(program, {flip[0], flip[1], flip[2], flip[3]});
        SubmitGraphics(memory.Dwords(GateOffset), gate.size());
        SubmitGraphics(memory.Dwords(RootOffset), root.size());
        SubmitStoreThenRelease(program, memory.At(RootOffset), memory.At(GateOffset) + sizeof(std::uint32_t));
    });
}

void RunStoreForWaitingGraphics(const GuestBlock& memory, const std::shared_ptr<TicketOutput>& output, const LabelStore& labelStore) {
    const auto name = std::string("a compute submission that ends the wait of queue 0 with a ") + labelStore.name + " while another queue waits for the flip behind that wait";
    const WaitCase test{name.c_str(), 11, true, true, true, {1}};
    RunSubmittedWait(memory, output, test, [&] {
        for (const auto offset : {LabelOffset, AwaitedOffset}) std::atomic_ref<std::uint32_t>(*memory.Dwords(offset)).store(0);
        {
            std::lock_guard lock(output->tickets->mutex);
            output->tickets->issued.at(test.buffer) = 0;
            output->tickets->completed.at(test.buffer).clear();
        }
        Words graphics;
        AppendWait(graphics, memory.At(AwaitedOffset), 1u);
        const auto flip = FlipOf(test.buffer);
        graphics.insert(graphics.end(), flip.begin(), flip.end());
        const auto wait = WaitThenLabel(memory, test.buffer);
        memory.Put(GraphicsOffset, graphics);
        memory.Put(RootOffset, wait);
        memory.Put(NestedOffset, labelStore.packet);
        SubmitGraphics(memory.Dwords(GraphicsOffset), graphics.size());
        SubmitCompute(RewrittenQueue, memory.Dwords(RootOffset), wait.size());
        SubmitCompute(ComputeQueue, memory.Dwords(NestedOffset), labelStore.packet.size());
    });
}

std::string FailureOf(const std::function<void()>& call) {
    try {
        call();
    } catch (const std::exception& error) {
        return error.what();
    }
    return {};
}

enum class Closed { AfterSubmission, WhileHeld, Reopened };

void RunWaitOfClosedOutput(StoreProgram& program, const GuestBlock& memory, const std::shared_ptr<TicketOutput>& output, Closed closed) {
    const bool whileHeld = closed == Closed::WhileHeld;
    const std::string name = whileHeld ? "a rendering wait of an output closed while its submission was held" : closed == Closed::Reopened ? "a rewritten rendering wait of an output closed and opened again" : "a rewritten rendering wait of an output closed after its submission";
    const auto reopened = std::make_shared<TicketOutput>();
    const auto busyOutput = std::make_shared<TicketOutput>();
    busyOutput->tickets->issued.at(0) = 1;
    AgcDriverRegisterVideoOutput_nid_postfix(BusyOutputHandle, busyOutput);
    {
        std::lock_guard lock(output->tickets->mutex);
        output->tickets->waited.clear();
        output->tickets->timedOut = 0;
    }
    std::atomic_ref<std::uint32_t>(*memory.Dwords(LabelOffset)).store(0);
    Words gate;
    Append(gate, 0x59, {0u});
    memory.Put(GateOffset, gate);
    const Words busy{AgcDriver::RenderingWaitPacketHeader, BusyOutputHandle, 0u, 0u};
    memory.Put(GraphicsGateOffset, busy);
    const Words empty{0xc0001000u, 0u};
    memory.Put(GraphicsOffset, empty);
    const auto after = WriteWord(memory.At(LabelOffset), After);
    Words root{AgcDriver::RenderingWaitPacketHeader, OutputHandle, 0u, 0u};
    const auto storeAt = root.size();
    root.insert(root.end(), after.begin(), after.end());
    root[storeAt] = 0xc0031000u;
    BuildStore(program, {after[0], after[1], after[2], after[3]});
    memory.Put(RootOffset, root);
    std::string failure;
    std::thread title([&] {
        failure = FailureOf([&] {
            if (whileHeld) SubmitGraphics(memory.Dwords(GraphicsGateOffset), busy.size());
            SubmitGraphics(memory.Dwords(GateOffset), gate.size());
            for (int submission = 0; whileHeld && submission < 11; ++submission) SubmitGraphics(memory.Dwords(GraphicsOffset), empty.size());
            SubmitGraphics(memory.Dwords(RootOffset), root.size());
        });
    });
    bool held = !whileHeld;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!held && std::chrono::steady_clock::now() < deadline) {
        held = AgcDriver::DriverDetail::DriverTestAccess::TitleHeld();
        std::this_thread::yield();
    }
    if (!whileHeld) title.join();
    AgcDriverUnregisterVideoOutput_nid_postfix(OutputHandle, output);
    if (closed == Closed::Reopened) AgcDriverRegisterVideoOutput_nid_postfix(OutputHandle, reopened);
    {
        std::lock_guard lock(busyOutput->tickets->mutex);
        busyOutput->tickets->completed.at(0).insert(1);
    }
    busyOutput->tickets->changed.notify_all();
    if (whileHeld) title.join();
    SubmitStoreThenRelease(program, memory.At(RootOffset) + storeAt * sizeof(std::uint32_t), memory.At(GateOffset) + sizeof(std::uint32_t));
    const auto seen = failure.empty() ? AwaitLabel(memory.Dwords(LabelOffset)) : 0u;
    AgcDriverWaitIdle_nid_postfix();
    AgcDriverUnregisterVideoOutput_nid_postfix(BusyOutputHandle, busyOutput);
    if (closed == Closed::Reopened) AgcDriverUnregisterVideoOutput_nid_postfix(OutputHandle, reopened);
    AgcDriverRegisterVideoOutput_nid_postfix(OutputHandle, output);
    if (!failure.empty()) throw std::runtime_error(name + ": the submission failed: " + failure);
    if (!held) throw std::runtime_error(name + ": the submission was not held");
    std::lock_guard lock(output->tickets->mutex);
    if (seen != After) throw std::runtime_error(name + ": the rewritten commands behind the wait did not run");
    if (!output->tickets->waited.empty() || !reopened->tickets->waited.empty()) throw std::runtime_error(name + ": " + std::to_string(output->tickets->waited.size()) + " waits ran for it and " + std::to_string(reopened->tickets->waited.size()) + " for the output opened later");
    std::printf("%s: correct\n", name.c_str());
}

void RunFlipOfClosedOutput(const GuestBlock& memory, const std::shared_ptr<TicketOutput>& output) {
    const std::string name = "a flip and a rendering wait behind a REWIND of an output closed meanwhile";
    std::atomic_ref<std::uint32_t>(*memory.Dwords(LabelOffset)).store(0);
    Words root;
    Append(root, 0x59, {0u});
    const auto flip = FlipOf(0);
    root.insert(root.end(), flip.begin(), flip.end());
    const auto wait = WaitThenLabel(memory, 0);
    root.insert(root.end(), wait.begin(), wait.end());
    memory.Put(RootOffset, root);
    SubmitGraphics(memory.Dwords(RootOffset), root.size());
    AgcDriverUnregisterVideoOutput_nid_postfix(OutputHandle, output);
    std::atomic_ref<std::uint32_t>(memory.Dwords(RootOffset)[1]).store(RewindValid);
    const auto seen = AwaitLabel(memory.Dwords(LabelOffset));
    const auto failure = FailureOf([] { AgcDriverWaitIdle_nid_postfix(); });
    if (!failure.empty() || seen != After) throw std::runtime_error(name + ": the commands behind them did not run: " + failure);
    AgcDriverRegisterVideoOutput_nid_postfix(OutputHandle, output);
    std::printf("%s: correct\n", name.c_str());
}

void RunRewrittenFlip(StoreProgram& program, const GuestBlock& memory, const std::shared_ptr<TicketOutput>& output, bool truncated) {
    const std::string name = truncated ? "a truncated rendering wait a dispatch wrote behind a flip" : "a rendering wait for an unregistered buffer a dispatch wrote behind a flip";
    constexpr std::uint32_t buffer = 3;
    constexpr std::uint32_t unregistered = 99;
    std::atomic_ref<std::uint32_t>(*memory.Dwords(LabelOffset)).store(0);
    std::uint64_t flipped = 0;
    {
        std::lock_guard lock(output->tickets->mutex);
        output->tickets->waited.clear();
        flipped = output->tickets->completed.at(buffer).size();
    }
    Words gate;
    Append(gate, 0x59, {0u});
    memory.Put(GateOffset, gate);
    Words root{AgcDriver::FlipPacketHeader, OutputHandle, buffer, 1u, 0u, 0u};
    const auto after = WriteWord(memory.At(LabelOffset), After);
    root.insert(root.end(), after.begin(), after.end());
    const auto storeAt = root.size();
    root.resize(root.size() + 4, 0x80000000u);
    memory.Put(RootOffset, root);
    if (truncated) BuildStore(program, {0x80000000u, 0x80000000u, 0x80000000u, AgcDriver::RenderingWaitPacketHeader});
    else BuildStore(program, {AgcDriver::RenderingWaitPacketHeader, OutputHandle, unregistered, 0u});
    SubmitGraphics(memory.Dwords(GateOffset), gate.size());
    SubmitGraphics(memory.Dwords(RootOffset), root.size());
    SubmitStoreThenRelease(program, memory.At(RootOffset) + storeAt * sizeof(std::uint32_t), memory.At(GateOffset) + sizeof(std::uint32_t));
    const auto seen = AwaitLabel(memory.Dwords(LabelOffset));
    AgcDriverWaitIdle_nid_postfix();
    std::lock_guard lock(output->tickets->mutex);
    if (seen != After || output->tickets->completed.at(buffer).size() != flipped + 1) throw std::runtime_error(name + ": the copied commands did not run");
    if (!output->tickets->waited.empty()) throw std::runtime_error(name + ": the wait ran");
    std::printf("%s: correct\n", name.c_str());
}

void RunUnmappedRoot(const GuestBlock& memory, std::string& failure) {
    const std::string name = "commands unmapped before their queue read them";
    Words gate;
    Append(gate, 0x59, {0u});
    memory.Put(GateOffset, gate);
    GuestBlock unmapped;
    const Words root{0x0304a4d8u, 0x80000000u, 0x80000000u, 0x80000000u};
    unmapped.Put(RootOffset, root);
    SubmitGraphics(memory.Dwords(GateOffset), gate.size());
    SubmitGraphics(unmapped.Dwords(RootOffset), root.size());
    unmapped.Unmap();
    std::atomic_ref<std::uint32_t>(memory.Dwords(GateOffset)[1]).store(RewindValid);
    failure = FailureOf([] { AgcDriverWaitIdle_nid_postfix(); });
    if (failure.find("guest memory is not readable") == std::string::npos) throw std::runtime_error(name + ": the driver reported '" + failure + "'");
    std::printf("%s: correct\n", name.c_str());
}

int RunTruncatedWait(std::string& failure) {
    if (!OpenVulkanTestDevice()) return VulkanTestSkipped;
    const GuestBlock memory;
    static StoreProgram program;
    const std::string name = "a truncated rendering wait a dispatch wrote";
    AgcDriverRegisterVideoOutput_nid_postfix(OutputHandle, std::make_shared<TicketOutput>());
    Words gate;
    Append(gate, 0x59, {0u});
    memory.Put(GateOffset, gate);
    const Words root(4, 0x80000000u);
    memory.Put(RootOffset, root);
    BuildStore(program, {0x80000000u, 0x80000000u, 0x80000000u, AgcDriver::RenderingWaitPacketHeader});
    SubmitGraphics(memory.Dwords(GateOffset), gate.size());
    SubmitGraphics(memory.Dwords(RootOffset), root.size());
    SubmitStoreThenRelease(program, memory.At(RootOffset), memory.At(GateOffset) + sizeof(std::uint32_t));
    failure = FailureOf([] { AgcDriverWaitIdle_nid_postfix(); });
    if (failure.find("truncated PM4 packet") == std::string::npos) throw std::runtime_error(name + ": the driver reported '" + failure + "'");
    std::printf("%s: correct\n", name.c_str());
    return 0;
}

int RunAll(std::string& failure) {
    if (!OpenVulkanTestDevice()) return VulkanTestSkipped;
    const GuestBlock memory;
    static std::array<StoreProgram, 28> programs;
    const auto label = memory.At(LabelOffset);
    const auto before = WriteWord(label, Before);
    const auto after = WriteWord(label, After);
    const Words filler(4, 0x80000000u);
    const auto join = [](Words first, const Words& second) {
        first.insert(first.end(), second.begin(), second.end());
        return first;
    };
    auto unreadable = join(filler, after);
    unreadable[0] = 0x0304a4d8u;
    const std::array<Case, 4> cases{{
        {"commands a dispatch rewrote after the submission", join(before, filler), {after[2], after[3], after[4], filler[0]}, 2},
        {"a stale REWIND a dispatch replaced after the submission", join({0xc0005900u, 0u, 0x80000000u, 0x80000000u}, after), {0xc0021000u, 0u, 0x80000000u, 0x80000000u}, 0},
        {"commands no packet starts before the dispatch wrote them", unreadable, {filler[0], filler[1], filler[2], filler[3]}, 0},
        {"commands no packet starts before a dispatch of their own queue wrote them", unreadable, {filler[0], filler[1], filler[2], filler[3]}, 0, true},
    }};
    int failed = 0;
    for (std::size_t index = 0; index < cases.size(); ++index) {
        try {
            Run(programs[index], memory, cases[index]);
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            ++failed;
            std::atomic_ref<std::uint32_t>(memory.Dwords(GateOffset)[1]).store(RewindValid);
            AgcDriverWaitIdle_nid_postfix();
        }
    }
    const auto output = std::make_shared<TicketOutput>();
    AgcDriverRegisterVideoOutput_nid_postfix(OutputHandle, output);
    const std::array<WaitCase, 7> renderingWaits{{
        {"a rendering wait rewritten commands kept", 0, true, true, true, {0}},
        {"a rendering wait a dispatch wrote", 0, false, true, true, {1}},
        {"a rendering wait a dispatch wrote into unread commands", 0, false, false, true, {2}},
        {"a first rendering wait a dispatch wrote", 1, false, true, false, {0}},
        {"a first rendering wait a dispatch wrote for a buffer a later submission flips", 2, false, true, true, {0}},
        {"the next rendering wait a dispatch wrote for that buffer", 2, false, true, true, {1}},
        {"a first rendering wait a dispatch wrote into unread commands for a buffer a later submission flips", 3, false, false, true, {0}},
    }};
    const auto awaited = memory.At(AwaitedOffset);
    const LabelStore cleared{"WRITE_DATA", WriteWord(awaited, 0u)};
    const LabelStore set{"WRITE_DATA", WriteWord(awaited, 1u)};
    const std::array<std::function<void()>, 48> waits{
        [&] { RunComputeWait(programs[cases.size()], memory); },
        [&] { RunLaterWait(&programs[cases.size() + 1], memory, StoreIn::Rewritten, false, cleared); },
        [&] { RunLaterWait(&programs[cases.size() + 2], memory, StoreIn::Rewritten, true, cleared); },
        [&] { RunLaterWait(nullptr, memory, StoreIn::BehindRewind, false, cleared); },
        [&] { RunLaterWait(nullptr, memory, StoreIn::BehindRewind, true, cleared); },
        [&] { RunLaterWait(nullptr, memory, StoreIn::Submitted, true, cleared); },
        [&] { RunLaterWait(nullptr, memory, StoreIn::Submitted, true, CopyWord(awaited, 0u)); },
        [&] { RunLaterWait(nullptr, memory, StoreIn::Submitted, true, FillWords(awaited, 0u)); },
        [&] { RunLaterWait(nullptr, memory, StoreIn::Submitted, true, WriteWords(awaited, 0u)); },
        [&] { RunLaterWait(nullptr, memory, StoreIn::BehindRewind, true, CopyWord(awaited, 0u)); },
        [&] { RunLaterWait(&programs[cases.size() + 21], memory, StoreIn::Rewritten, true, CopyWord(awaited, 0u)); },
        [&] { RunLaterWait(&programs[cases.size() + 22], memory, StoreIn::RewrittenCalled, true, CopyWord(awaited, 0u)); },
        [&] { RunWaitWithoutStore(nullptr, memory, cleared); },
        [&] { RunWaitWithoutStore(nullptr, memory, CopyWord(awaited, 0u)); },
        [&] { RunWaitWithoutStore(&programs[cases.size() + 23], memory, CopyWord(awaited, 0u)); },
        [&] { RunWaitAfterFinished(nullptr, memory, FinishedStore::BeforeRewind, CopyWord(awaited, 1u), RewrittenQueue); },
        [&] { RunWaitAfterFinished(nullptr, memory, FinishedStore::BeforeRewind, CopyWord(awaited, 1u)); },
        [&] { RunWaitAfterFinished(nullptr, memory, FinishedStore::BeforeRewind, FillWords(awaited, 1u)); },
        [&] { RunStoreForWaitingGraphics(memory, output, set); },
        [&] { RunStoreForWaitingGraphics(memory, output, CopyWord(awaited, 1u)); },
        [&] { RunWaitAfterFinished(nullptr, memory, FinishedStore::BeforeRewind, set); },
        [&] { RunWaitAfterFinished(&programs[cases.size() + 3], memory, FinishedStore::RewrittenBeforeRewind, set); },
        [&] { RunWaitAfterFinished(&programs[cases.size() + 4], memory, FinishedStore::RewrittenNested, set); },
        [&] { RunStoreBeforeCall(memory, 0); },
        [&] { RunStoreBeforeCall(memory, RewrittenQueue); },
        [&] { RunStoreOfSubmissionBefore(memory, true); },
        [&] { RunRenderingWait(programs[cases.size() + 5], memory, output, renderingWaits[0]); },
        [&] { RunRenderingWait(programs[cases.size() + 6], memory, output, renderingWaits[1]); },
        [&] { RunRenderingWait(programs[cases.size() + 7], memory, output, renderingWaits[2]); },
        [&] { RunRenderingWait(programs[cases.size() + 8], memory, output, renderingWaits[3]); },
        [&] { RunRenderingWait(programs[cases.size() + 9], memory, output, renderingWaits[4]); },
        [&] { RunRenderingWait(programs[cases.size() + 10], memory, output, renderingWaits[5]); },
        [&] { RunWaitBehindRewind(memory, output, false); },
        [&] { RunWaitBehindRewind(memory, output, true); },
        [&] { RunWaitBeforeFlipOfOtherQueue(memory, output); },
        [&] { RunWaitBehindWrittenFlip(programs[cases.size() + 17], memory, output); },
        [&] { RunRenderingWait(programs[cases.size() + 15], memory, output, renderingWaits[6]); },
        [&] { RunWaitBehindHeldFlip(programs[cases.size() + 18], memory, output); },
        [&] { RunWaitBeforeEopFlip(programs[cases.size() + 16], memory, output); },
        [&] { RunWaitBeforeOwnEopFlip(programs[cases.size() + 19], memory, output); },
        [&] { RunWaitOfClosedOutput(programs[cases.size() + 13], memory, output, Closed::AfterSubmission); },
        [&] { RunWaitOfClosedOutput(programs[cases.size() + 20], memory, output, Closed::Reopened); },
        [&] { RunWaitOfClosedOutput(programs[cases.size() + 14], memory, output, Closed::WhileHeld); },
        [&] { RunRewrittenFlip(programs[cases.size() + 11], memory, output, true); },
        [&] { RunRewrittenFlip(programs[cases.size() + 12], memory, output, false); },
        [&] { RunStoreOfSubmissionBefore(memory, false); },
        [&] { RunFlipOfClosedOutput(memory, output); },
        [&] { RunUnmappedRoot(memory, failure); },
    };
    for (const auto& run : waits) {
        try {
            run();
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            ++failed;
        }
    }
    if (failed == 0) std::puts("commands written after submit tests passed");
    return failed == 0 ? 0 : 1;
}

}

int main(int argc, char** argv) {
    try {
        std::string failure;
        const std::string mode = argc > 1 ? argv[1] : "";
        const auto result = mode == "truncated-wait" ? RunTruncatedWait(failure) : RunAll(failure);
        const auto shutdown = FailureOf([] { AgcDriverShutdown_nid_postfix(); });
        if (shutdown != failure) throw std::runtime_error("the shutdown reported '" + shutdown + "', not '" + failure + "'");
        return result;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
