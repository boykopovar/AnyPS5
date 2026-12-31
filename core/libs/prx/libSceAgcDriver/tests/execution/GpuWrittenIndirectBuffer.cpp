#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VideoOutput.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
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
#include <initializer_list>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;

constexpr std::array<std::uint32_t, 12> Code{0x7e000204u, 0x7e020205u, 0x7e040206u, 0x7e060207u, 0x7e080208u, 0x7e0a0280u, 0xe0781000u, 0x80000005u, 0xe0701010u, 0x80000405u, 0xbf8c3f70u, 0xbf810000u};
constexpr std::size_t CommandsOffset = 4096;
constexpr std::uint32_t CommandWords = 64;
constexpr std::size_t MarkerOffset = 8192;
constexpr std::size_t LabelOffset = 8196;
constexpr std::size_t GateOffset = 8200;
constexpr std::size_t ChildOffset = CommandsOffset + CommandWords * 4;
constexpr std::size_t BranchOffset = ChildOffset + CommandWords * 4;
constexpr std::size_t BlockBytes = 65536;
constexpr std::uint32_t Filler = 0xffff1000u;

class GuestBlock {
public:
    explicit GuestBlock(std::size_t bytes = BlockBytes) {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, 65536));
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, bytes);
#else
        void* mapped = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            block = static_cast<std::uint8_t*>(mapped);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
        }
#endif
        Require(block != nullptr, "GPU-written indirect buffer: cannot allocate the guest block");
        GuestAllocations::Mutation().Add(block, bytes, true, true, true);
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint64_t At(std::size_t offset) const { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(block + offset)); }
    std::uint8_t* Bytes(std::size_t offset) const { return block + offset; }

private:
    std::uint8_t* block = nullptr;
};

std::vector<std::uint32_t> Pm4(std::uint32_t opcode, std::initializer_list<std::uint32_t> body) {
    std::vector<std::uint32_t> words{0xc0000000u | (static_cast<std::uint32_t>(body.size() - 1) << 16u) | (opcode << 8u)};
    words.insert(words.end(), body);
    return words;
}

std::uint32_t Low(std::uint64_t address) { return static_cast<std::uint32_t>(address); }
std::uint32_t High(std::uint64_t address) { return static_cast<std::uint32_t>(address >> 32u); }

std::vector<std::uint32_t> Dispatching(const GuestBlock& block, const std::vector<std::uint32_t>& writeData, std::size_t destination = CommandsOffset) {
    const auto kernel = block.At(0);
    const auto commands = block.At(destination);
    std::vector<std::uint32_t> words;
    for (const auto& packet : {
             Pm4(0x76, {0x20c, static_cast<std::uint32_t>(kernel >> 8u)}),
             Pm4(0x76, {0x20d, static_cast<std::uint32_t>(kernel >> 40u) & 0xffu}),
             Pm4(0x76, {0x207, 1}), Pm4(0x76, {0x208, 1}), Pm4(0x76, {0x209, 1}),
             Pm4(0x76, {0x213, 9u << 1u}),
             Pm4(0x76, {0x240, Low(commands), High(commands) & 0xffffu, CommandWords * 4u, 0x31016facu, writeData[0], writeData[1], writeData[2], writeData[3], writeData[4]}),
             Pm4(0x15, {1, 1, 1, 0x41}),
             Pm4(0x46, {0x407}),
         }) {
        words.insert(words.end(), packet.begin(), packet.end());
    }
    return words;
}

std::uint32_t Load(const GuestBlock& block, std::size_t offset) {
    return std::atomic_ref<std::uint32_t>(*reinterpret_cast<std::uint32_t*>(block.Bytes(offset))).load();
}

void Store(const GuestBlock& block, std::size_t offset, std::uint32_t value) {
    std::atomic_ref<std::uint32_t>(*reinterpret_cast<std::uint32_t*>(block.Bytes(offset))).store(value);
}

std::vector<std::uint32_t> CalledBranch(const GuestBlock& block) {
    const auto commands = block.At(CommandsOffset);
    const auto branch = Pm4(0x3f, {1, 0, 0, 0, 0, 0, 0, Low(commands), High(commands) & 0xffffu, CommandWords, 0, 0, 0});
    std::memcpy(block.Bytes(BranchOffset), branch.data(), branch.size() * sizeof(std::uint32_t));
    const auto wrapper = block.At(BranchOffset);
    return Pm4(0x3f, {Low(wrapper), High(wrapper) & 0xffffu, static_cast<std::uint32_t>(branch.size())});
}

void HeldWaitAfterRewrite(const GuestBlock& block, const std::string& store, const std::vector<std::uint32_t>& written, bool sameSubmission) {
    const std::string name = "a " + store + " that a dispatch wrote into an indirect buffer" + (sameSubmission ? " of the same submission" : "");
    std::array<std::uint32_t, CommandWords> copied{};
    copied.fill(Filler);
    std::copy(written.begin(), written.end(), copied.begin());
    copied[0] = 0xc0001000u | (static_cast<std::uint32_t>(written.size() - 2) << 16u);
    std::memcpy(block.Bytes(CommandsOffset), copied.data(), sizeof(copied));
    Store(block, MarkerOffset, 0);
    Store(block, LabelOffset, 1);
    Store(block, GateOffset, 0);
    const auto commands = block.At(CommandsOffset);
    const auto label = block.At(LabelOffset);
    const auto gate = block.At(GateOffset);
    const auto marker = block.At(MarkerOffset);
    auto first = Pm4(0x3c, {0x13, Low(gate), High(gate), 1, 0xffffffffu, 0x19});
    const auto dispatch = Dispatching(block, written);
    first.insert(first.end(), dispatch.begin(), dispatch.end());
    const auto branch = sameSubmission ? Pm4(0x3f, {Low(commands), High(commands) & 0xffffu, CommandWords}) : Pm4(0x3f, {1, 0, 0, 0, 0, 0, 0, Low(commands), High(commands) & 0xffffu, CommandWords, 0, 0, 0});
    first.insert(first.end(), branch.begin(), branch.end());
    auto second = Pm4(0x3c, {0x13, Low(label), High(label), 1, 0xffffffffu, 0x19});
    const auto done = Pm4(0x37, {0x500u, Low(marker), High(marker), 1});
    second.insert(second.end(), done.begin(), done.end());
    if (sameSubmission) first.insert(first.end(), second.begin(), second.end());
    Packet firstDcb{first.data(), static_cast<std::uint32_t>(first.size()), 0, {}};
    Packet secondDcb{second.data(), static_cast<std::uint32_t>(second.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&firstDcb) == 0 && (sameSubmission || sceAgcDriverSubmitDcb(&secondDcb) == 0), "GPU-written indirect buffer: the label submissions failed");
    Store(block, GateOffset, 1);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    bool blocked = false;
    std::uint32_t early = 0;
    while (!blocked && early == 0 && std::chrono::steady_clock::now() < deadline) {
        std::array<AgcDriver::AwaitedWait, 8> waits{};
        const auto count = AgcDriverAwaitedWaits_nid_postfix(waits.data(), waits.size());
        blocked = std::any_of(waits.begin(), waits.begin() + static_cast<std::ptrdiff_t>(count), [&](const AgcDriver::AwaitedWait& wait) { return wait.address == label && wait.reference == 1; });
        AgcDriver::GuestMemory::FlushGpuWrites(marker, sizeof(std::uint32_t));
        early = Load(block, MarkerOffset);
        if (!blocked && early == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    AgcDriver::GuestMemory::FlushGpuWrites(label, sizeof(std::uint32_t));
    const auto rewritten = Load(block, LabelOffset);
    Store(block, LabelOffset, 1);
    AgcDriverWaitIdle_nid_postfix();
    AgcDriver::GuestMemory::FlushGpuWrites(marker, sizeof(std::uint32_t));
    Require(early == 0, "a wait on a label that " + name + " sets to 0 passed on the value 1 it held at submission");
    Require(blocked, "the wait after " + name + " did not block on the label within 10 s");
    Require(rewritten == 0, "the wait after " + name + " blocked before the store set the label to 0: the label is " + std::to_string(rewritten));
    Require(Load(block, MarkerOffset) == 1, "the wait after " + name + " did not pass once the label was 1 again");
}

void HeldWaitAfterRewrites(const GuestBlock& block) {
    const auto label = block.At(LabelOffset);
    for (const bool sameSubmission : {false, true}) {
        HeldWaitAfterRewrite(block, "WRITE_DATA", Pm4(0x37, {0x500u, Low(label), High(label), 0}), sameSubmission);
        HeldWaitAfterRewrite(block, "COPY_DATA", Pm4(0x40, {0x100205u, 0, 0, Low(label), High(label)}), sameSubmission);
        HeldWaitAfterRewrite(block, "DMA_DATA", Pm4(0x50, {0x40000000u, 0, 0, Low(label), High(label), 4}), sameSubmission);
        HeldWaitAfterRewrite(block, "ATOMIC_MEM", Pm4(0x1e, {0x07u, Low(label), High(label), 0, 0, 0, 0, 0}), sameSubmission);
    }
}

void HeldWaitAfterPacketStore(const GuestBlock& block, const std::string& name, const std::vector<std::uint32_t>& store) {
    Store(block, MarkerOffset, 0);
    Store(block, LabelOffset, 1);
    const auto label = block.At(LabelOffset);
    const auto marker = block.At(MarkerOffset);
    auto words = store;
    const auto wait = Pm4(0x3c, {0x13, Low(label), High(label), 1, 0xffffffffu, 0x19});
    words.insert(words.end(), wait.begin(), wait.end());
    const auto done = Pm4(0x37, {0x500u, Low(marker), High(marker), 1});
    words.insert(words.end(), done.begin(), done.end());
    Packet dcb{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&dcb) == 0, "the submission with a wait after a " + name + " failed");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    bool blocked = false;
    std::uint32_t early = 0;
    while (!blocked && early == 0 && std::chrono::steady_clock::now() < deadline) {
        std::array<AgcDriver::AwaitedWait, 8> waits{};
        const auto count = AgcDriverAwaitedWaits_nid_postfix(waits.data(), waits.size());
        blocked = std::any_of(waits.begin(), waits.begin() + static_cast<std::ptrdiff_t>(count), [&](const AgcDriver::AwaitedWait& awaited) { return awaited.address == label && awaited.reference == 1; });
        AgcDriver::GuestMemory::FlushGpuWrites(marker, sizeof(std::uint32_t));
        early = Load(block, MarkerOffset);
        if (!blocked && early == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    AgcDriver::GuestMemory::FlushGpuWrites(label, sizeof(std::uint32_t));
    const auto stored = Load(block, LabelOffset);
    Store(block, LabelOffset, 1);
    AgcDriverWaitIdle_nid_postfix();
    AgcDriver::GuestMemory::FlushGpuWrites(marker, sizeof(std::uint32_t));
    Require(early == 0, "a wait on a label that a " + name + " before it sets to 0 passed on the value 1 it held at submission");
    Require(blocked, "the wait after a " + name + " did not block on the label within 10 s");
    Require(stored == 0, "the wait after a " + name + " blocked before the store set the label to 0: the label is " + std::to_string(stored));
    Require(Load(block, MarkerOffset) == 1, "the wait after a " + name + " did not pass once the label was 1 again");
}

void HeldWaitAfterPacketStores(const GuestBlock& block) {
    const auto label = block.At(LabelOffset);
    HeldWaitAfterPacketStore(block, "COPY_DATA", Pm4(0x40, {0x100205u, 0, 0, Low(label), High(label)}));
    HeldWaitAfterPacketStore(block, "DMA_DATA", Pm4(0x50, {0x40000000u, 0, 0, Low(label), High(label), 4}));
    HeldWaitAfterPacketStore(block, "ATOMIC_MEM", Pm4(0x1e, {0x07u, Low(label), High(label), 0, 0, 0, 0, 0}));
    HeldWaitAfterPacketStore(block, "68-byte WRITE_DATA", Pm4(0x37, {0x500u, Low(label), High(label), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}));
}

void NestedRewrite(const GuestBlock& block, std::uint32_t marker, const std::vector<std::uint32_t>& after = {}) {
    std::array<std::uint32_t, CommandWords> fillers{};
    fillers.fill(Filler);
    std::memcpy(block.Bytes(CommandsOffset), fillers.data(), sizeof(fillers));
    std::memcpy(block.Bytes(ChildOffset), fillers.data(), sizeof(fillers));
    Store(block, MarkerOffset, 0);
    const auto parent = block.At(CommandsOffset);
    const auto child = block.At(ChildOffset);
    const auto target = block.At(MarkerOffset);
    auto call = Pm4(0x3f, {Low(child), High(child) & 0xffffu, CommandWords});
    call.push_back(Filler);
    auto words = Dispatching(block, call, CommandsOffset);
    const auto writeChild = Dispatching(block, Pm4(0x37, {0x500u, Low(target), High(target), marker}), ChildOffset);
    words.insert(words.end(), writeChild.begin(), writeChild.end());
    const auto run = after.empty() ? Pm4(0x3f, {1, 0, 0, 0, 0, 0, 0, Low(parent), High(parent) & 0xffffu, CommandWords, 0, 0, 0}) : CalledBranch(block);
    words.insert(words.end(), run.begin(), run.end());
    words.insert(words.end(), after.begin(), after.end());
    Packet dcb{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&dcb) == 0, "GPU-written indirect buffer: the nested submission failed");
    AgcDriverWaitIdle_nid_postfix();
    AgcDriver::GuestMemory::FlushGpuWrites(target, sizeof(std::uint32_t));
    const auto seen = Load(block, MarkerOffset);
    Require(seen == marker, "an indirect buffer called from a COND_INDIRECT_BUFFER a dispatch wrote ran as it was copied, not as the dispatch before it wrote it: the marker is " + std::to_string(seen) + ", expected " + std::to_string(marker));
}

void InvalidRewrite(const GuestBlock& block) {
    std::array<std::uint32_t, CommandWords> fillers{};
    fillers.fill(Filler);
    std::memcpy(block.Bytes(CommandsOffset), fillers.data(), sizeof(fillers));
    Store(block, MarkerOffset, 0);
    Store(block, LabelOffset, 0);
    const auto marker = block.At(MarkerOffset);
    const auto label = block.At(LabelOffset);
    auto words = Dispatching(block, {0x00000000u, 0x00002000u, 0xc0033700u, Low(marker), High(marker)});
    const auto run = CalledBranch(block);
    words.insert(words.end(), run.begin(), run.end());
    const auto after = Pm4(0x37, {0x500u, Low(label), High(label), 1});
    words.insert(words.end(), after.begin(), after.end());
    Packet dcb{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&dcb) == 0, "GPU-written indirect buffer: the submission of the invalid rewrite failed");
    try {
        AgcDriverWaitIdle_nid_postfix();
    } catch (const std::exception& error) {
        throw std::runtime_error(std::string("a COND_INDIRECT_BUFFER rewritten after its submission with contents that do not validate failed the queue instead of running as it was copied: ") + error.what());
    }
    AgcDriver::GuestMemory::FlushGpuWrites(label, sizeof(std::uint32_t));
    AgcDriver::GuestMemory::FlushGpuWrites(marker, sizeof(std::uint32_t));
    Require(Load(block, LabelOffset) == 1, "the packet after a rewritten COND_INDIRECT_BUFFER whose contents do not validate did not run");
    Require(Load(block, MarkerOffset) == 0, "a rewritten COND_INDIRECT_BUFFER whose contents do not validate ran part of them instead of running as it was copied");
}

void CpuRewriteAfterSubmit(const GuestBlock& block, bool conditional) {
    std::array<std::uint32_t, CommandWords> fillers{};
    fillers.fill(Filler);
    std::memcpy(block.Bytes(CommandsOffset), fillers.data(), sizeof(fillers));
    Store(block, MarkerOffset, 0);
    Store(block, LabelOffset, 0);
    Store(block, GateOffset, 0);
    const auto commands = block.At(CommandsOffset);
    const auto marker = block.At(MarkerOffset);
    const auto label = block.At(LabelOffset);
    const auto gate = block.At(GateOffset);
    auto words = Pm4(0x3c, {0x13, Low(gate), High(gate), 1, 0xffffffffu, 0x19});
    const auto run = conditional ? CalledBranch(block) : Pm4(0x3f, {Low(commands), High(commands) & 0xffffu, CommandWords});
    words.insert(words.end(), run.begin(), run.end());
    const auto after = Pm4(0x37, {0x500u, Low(label), High(label), 1});
    words.insert(words.end(), after.begin(), after.end());
    Packet dcb{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&dcb) == 0, "GPU-written indirect buffer: the submission of the CPU rewrite failed");
    const auto store = Pm4(0x37, {0x500u, Low(marker), High(marker), 1});
    std::memcpy(block.Bytes(CommandsOffset), store.data(), store.size() * sizeof(std::uint32_t));
    Store(block, GateOffset, 1);
    AgcDriverWaitIdle_nid_postfix();
    AgcDriver::GuestMemory::FlushGpuWrites(label, sizeof(std::uint32_t));
    AgcDriver::GuestMemory::FlushGpuWrites(marker, sizeof(std::uint32_t));
    const std::string kind = conditional ? "a COND_INDIRECT_BUFFER" : "an INDIRECT_BUFFER";
    Require(Load(block, LabelOffset) == 1, "the packet after " + kind + " the CPU rewrote after its submission did not run");
    const bool tracked = AgcDriver::GuestMemory::WriteWatched() && AgcDriver::GuestMemory::Watched(commands, CommandWords * sizeof(std::uint32_t));
    std::fprintf(stderr, "GPU-written indirect buffer: the command buffer is %s the write watch\n", tracked ? "in" : "outside");
    if (tracked) {
        Require(Load(block, MarkerOffset) == 0, kind + " the CPU rewrote after its submission, with no GPU work before it writing the buffer, ran the rewritten commands instead of running as it was copied");
    } else {
        Require(Load(block, MarkerOffset) == 1, kind + " the CPU rewrote after its submission ran as it was copied outside the write watch, where the driver cannot tell the rewrite from a GPU write and runs what memory holds");
    }
}

void LandedWriteBeforeRun(const GuestBlock& block, std::uint32_t marker, bool conditional) {
    std::array<std::uint32_t, CommandWords> fillers{};
    fillers.fill(Filler);
    std::memcpy(block.Bytes(CommandsOffset), fillers.data(), sizeof(fillers));
    Store(block, MarkerOffset, 0);
    Store(block, GateOffset, 0);
    const auto commands = block.At(CommandsOffset);
    const auto target = block.At(MarkerOffset);
    const auto gate = block.At(GateOffset);
    const auto writeData = Pm4(0x37, {0x500u, Low(target), High(target), marker});
    auto words = Dispatching(block, writeData);
    const auto wait = Pm4(0x3c, {0x13, Low(gate), High(gate), 1, 0xffffffffu, 0x19});
    words.insert(words.end(), wait.begin(), wait.end());
    const auto run = conditional ? Pm4(0x3f, {1, 0, 0, 0, 0, 0, 0, Low(commands), High(commands) & 0xffffu, CommandWords, 0, 0, 0}) : Pm4(0x3f, {Low(commands), High(commands) & 0xffffu, CommandWords});
    words.insert(words.end(), run.begin(), run.end());
    Packet dcb{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&dcb) == 0, "GPU-written indirect buffer: the submission of the landed write failed");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    for (;;) {
        AgcDriver::GuestMemory::FlushGpuWrites(commands, CommandWords * sizeof(std::uint32_t));
        if (std::memcmp(block.Bytes(CommandsOffset), writeData.data(), writeData.size() * sizeof(std::uint32_t)) == 0) break;
        Require(std::chrono::steady_clock::now() < deadline, "GPU-written indirect buffer: the dispatch's write into the command buffer did not land within 10 s while the queue waited");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    Store(block, GateOffset, 1);
    AgcDriverWaitIdle_nid_postfix();
    AgcDriver::GuestMemory::FlushGpuWrites(target, sizeof(std::uint32_t));
    const auto seen = Load(block, MarkerOffset);
    const std::string kind = conditional ? "a COND_INDIRECT_BUFFER" : "an INDIRECT_BUFFER";
    Require(seen == marker, kind + " whose command buffer a dispatch before it wrote, with the write landed before the queue reached it, ran the buffer as it was at submission: the marker is " + std::to_string(seen) + ", the WRITE_DATA the dispatch wrote stores " + std::to_string(marker));
}

void WriteBeforeCopyLandedBeforeRun(const GuestBlock& block, std::uint32_t marker) {
    std::array<std::uint32_t, CommandWords> fillers{};
    fillers.fill(Filler);
    std::memcpy(block.Bytes(CommandsOffset), fillers.data(), sizeof(fillers));
    Store(block, MarkerOffset, 0);
    Store(block, GateOffset, 0);
    const auto commands = block.At(CommandsOffset);
    const auto target = block.At(MarkerOffset);
    const auto gate = block.At(GateOffset);
    const auto writeData = Pm4(0x37, {0x500u, Low(target), High(target), marker});
    auto first = Dispatching(block, writeData);
    const auto wait = Pm4(0x3c, {0x13, Low(gate), High(gate), 1, 0xffffffffu, 0x19});
    first.insert(first.end(), wait.begin(), wait.end());
    Packet firstDcb{first.data(), static_cast<std::uint32_t>(first.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&firstDcb) == 0, "GPU-written indirect buffer: the submission of the dispatch before the copy failed");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    for (bool blocked = false; !blocked;) {
        std::array<AgcDriver::AwaitedWait, 8> waits{};
        const auto count = AgcDriverAwaitedWaits_nid_postfix(waits.data(), waits.size());
        blocked = std::any_of(waits.begin(), waits.begin() + static_cast<std::ptrdiff_t>(count), [&](const AgcDriver::AwaitedWait& awaited) { return awaited.address == gate && awaited.reference == 1; });
        Require(blocked || std::chrono::steady_clock::now() < deadline, "GPU-written indirect buffer: the queue did not block on the gate after the dispatch within 10 s");
        if (!blocked) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    auto second = Pm4(0x3f, {Low(commands), High(commands) & 0xffffu, CommandWords});
    Packet secondDcb{second.data(), static_cast<std::uint32_t>(second.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&secondDcb) == 0, "GPU-written indirect buffer: the submission copied while the dispatch's write was recorded failed");
    for (;;) {
        AgcDriver::GuestMemory::FlushGpuWrites(commands, CommandWords * sizeof(std::uint32_t));
        if (std::memcmp(block.Bytes(CommandsOffset), writeData.data(), writeData.size() * sizeof(std::uint32_t)) == 0) break;
        Require(std::chrono::steady_clock::now() < deadline, "GPU-written indirect buffer: the dispatch's write into the command buffer did not land within 10 s while the queue waited");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    Store(block, GateOffset, 1);
    AgcDriverWaitIdle_nid_postfix();
    AgcDriver::GuestMemory::FlushGpuWrites(target, sizeof(std::uint32_t));
    const auto seen = Load(block, MarkerOffset);
    Require(seen == marker, "an INDIRECT_BUFFER copied while a recorded dispatch was still to write it, with the write landed before the queue reached it, ran the buffer as it was copied: the marker is " + std::to_string(seen) + ", the WRITE_DATA the dispatch wrote stores " + std::to_string(marker));
}

void Run(const GuestBlock& block, std::uint32_t marker, bool conditional) {
    std::array<std::uint32_t, CommandWords> fillers{};
    fillers.fill(Filler);
    std::memcpy(block.Bytes(CommandsOffset), fillers.data(), sizeof(fillers));
    std::memset(block.Bytes(MarkerOffset), 0, sizeof(std::uint32_t));
    const auto commands = block.At(CommandsOffset);
    const auto target = block.At(MarkerOffset);
    const auto writeData = Pm4(0x37, {0x500u, Low(target), High(target), marker});
    auto words = Dispatching(block, writeData);
    const auto run = conditional ? Pm4(0x3f, {1, 0, 0, 0, 0, 0, 0, Low(commands), High(commands) & 0xffffu, CommandWords, 0, 0, 0}) : Pm4(0x3f, {Low(commands), High(commands) & 0xffffu, CommandWords});
    words.insert(words.end(), run.begin(), run.end());
    Packet dcb{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&dcb) == 0, "GPU-written indirect buffer: the submission failed");
    AgcDriverWaitIdle_nid_postfix();
    AgcDriver::GuestMemory::FlushGpuWrites(commands, CommandWords * sizeof(std::uint32_t));
    AgcDriver::GuestMemory::FlushGpuWrites(target, sizeof(std::uint32_t));
    std::array<std::uint32_t, 5> written{};
    std::memcpy(written.data(), block.Bytes(CommandsOffset), sizeof(written));
    Require(std::equal(written.begin(), written.end(), writeData.begin()), "GPU-written indirect buffer: the dispatch did not write its WRITE_DATA packet into the command buffer");
    std::uint32_t seen = 0;
    std::memcpy(&seen, block.Bytes(MarkerOffset), sizeof(seen));
    const std::string kind = conditional ? "a COND_INDIRECT_BUFFER" : "an INDIRECT_BUFFER";
    Require(seen == marker, kind + " ran the command buffer as it was at submission, not as the dispatch before it wrote it: the marker is " + std::to_string(seen) + ", the WRITE_DATA the dispatch wrote stores " + std::to_string(marker));
}

}

struct Tickets {
    std::mutex mutex;
    std::condition_variable changed;
    std::array<std::uint64_t, 16> issued{};
    std::array<std::uint64_t, 16> completed{};
    std::vector<std::uint64_t> waited;
    int timedOut = 0;
    int ready = 0;
};

class TicketWait final : public AgcDriver::IRenderingWait {
public:
    TicketWait(std::shared_ptr<Tickets> tickets, std::uint32_t index, std::uint64_t ticket) : tickets(std::move(tickets)), index(index), ticket(ticket) {}
    void Wait() override {
        std::unique_lock lock(tickets->mutex);
        tickets->waited.push_back(ticket);
        if (!tickets->changed.wait_for(lock, std::chrono::seconds(3), [&] { return tickets->completed[index] >= ticket; })) ++tickets->timedOut;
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
        tickets->waited.push_back(tickets->completed[index]);
    }
private:
    std::shared_ptr<Tickets> tickets;
    std::uint32_t index;
};

class TicketFlip final : public AgcDriver::IFlipRequest {
public:
    TicketFlip(std::shared_ptr<Tickets> tickets, std::uint32_t index, std::uint64_t ticket) : tickets(std::move(tickets)), index(index), ticket(ticket) {}
    void GpuReady(const std::shared_ptr<AgcDriver::FrameTiming>&) override {
        {
            std::lock_guard lock(tickets->mutex);
            tickets->completed[index] = std::max(tickets->completed[index], ticket);
            ++tickets->ready;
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

void RewrittenWaitBeforeOwnFlip(const GuestBlock& block) {
    constexpr std::uint32_t Handle = 7;
    const std::array<std::uint32_t, 4> renderingWait{0xc0021018u, Handle, 0, 0};
    const std::array<std::uint32_t, 6> flip{0xc004105cu, Handle, 0, 1, 0, 0};
    auto output = std::make_shared<TicketOutput>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);
    std::vector<std::uint32_t> first(renderingWait.begin(), renderingWait.end());
    first.insert(first.end(), flip.begin(), flip.end());
    Packet firstDcb{first.data(), static_cast<std::uint32_t>(first.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&firstDcb) == 0, "GPU-written indirect buffer: the first flip submission failed");
    AgcDriverWaitIdle_nid_postfix();
    std::array<std::uint32_t, CommandWords> fillers{};
    fillers.fill(Filler);
    std::memcpy(block.Bytes(CommandsOffset), fillers.data(), sizeof(fillers));
    auto second = Dispatching(block, {renderingWait[0], renderingWait[1], renderingWait[2], renderingWait[3], Filler});
    const auto branch = CalledBranch(block);
    second.insert(second.end(), branch.begin(), branch.end());
    second.insert(second.end(), flip.begin(), flip.end());
    Packet secondDcb{second.data(), static_cast<std::uint32_t>(second.size()), 0, {}};
    const auto opened = std::chrono::steady_clock::now();
    Require(sceAgcDriverSubmitDcb(&secondDcb) == 0, "GPU-written indirect buffer: the second flip submission failed");
    AgcDriverWaitIdle_nid_postfix();
    const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - opened).count();
    int timedOut = 0;
    int ready = 0;
    std::vector<std::uint64_t> waited;
    {
        std::lock_guard lock(output->tickets->mutex);
        timedOut = output->tickets->timedOut;
        ready = output->tickets->ready;
        waited = output->tickets->waited;
    }
    AgcDriverUnregisterVideoOutput_nid_postfix(Handle, output);
    Require(timedOut == 0, "a rendering wait a dispatch wrote into an indirect buffer waited for the flip after that buffer in the same submission (" + std::to_string(took) + " ms, timed out after 3 s)");
    Require(ready == 2, "the two flips did not complete: " + std::to_string(ready) + " completed");
    std::string tickets;
    for (const auto ticket : waited) tickets += (tickets.empty() ? "" : ", ") + std::to_string(ticket);
    Require(waited == std::vector<std::uint64_t>{0, 1}, "the rendering waits did not wait for the first submission's ticket 0 and then the rewritten wait's ticket 1 of the first flip; they waited for {" + tickets + "}");
}

enum class FlippedBy { Nobody, SameSubmission, NextSubmission, SameSubmissionTwice };

void RewrittenFirstWait(const GuestBlock& block, FlippedBy flippedBy) {
    constexpr std::uint32_t Handle = 9;
    const auto buffer = static_cast<std::uint32_t>(flippedBy);
    constexpr std::array<const char*, 4> Flips{"nothing flips", "its own submission flips behind it", "the next submission flips", "its own submission flips before and behind it"};
    const std::string name = std::string("a rendering wait a dispatch wrote on a buffer that none waited for before and ") + Flips.at(buffer);
    std::vector<std::uint32_t> flip{0xc004105cu, Handle, buffer, 1, 0, 0};
    auto output = std::make_shared<TicketOutput>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);
    std::array<std::uint32_t, CommandWords> fillers{};
    fillers.fill(Filler);
    std::memcpy(block.Bytes(CommandsOffset), fillers.data(), sizeof(fillers));
    Store(block, GateOffset, 0);
    auto words = Pm4(0x3c, {0x13, Low(block.At(GateOffset)), High(block.At(GateOffset)), 1, 0xffffffffu, 0x19});
    if (flippedBy == FlippedBy::SameSubmissionTwice) words.insert(words.begin(), flip.begin(), flip.end());
    const auto dispatch = Dispatching(block, {0xc0021018u, Handle, buffer, 0, Filler});
    words.insert(words.end(), dispatch.begin(), dispatch.end());
    const auto branch = CalledBranch(block);
    words.insert(words.end(), branch.begin(), branch.end());
    if (flippedBy == FlippedBy::SameSubmission || flippedBy == FlippedBy::SameSubmissionTwice) words.insert(words.end(), flip.begin(), flip.end());
    Packet dcb{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Packet next{flip.data(), static_cast<std::uint32_t>(flip.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&dcb) == 0 && (flippedBy != FlippedBy::NextSubmission || sceAgcDriverSubmitDcb(&next) == 0), "GPU-written indirect buffer: the submissions of " + name + " failed");
    Store(block, GateOffset, 1);
    AgcDriverWaitIdle_nid_postfix();
    int timedOut = 0;
    int ready = 0;
    std::vector<std::uint64_t> waited;
    {
        std::lock_guard lock(output->tickets->mutex);
        timedOut = output->tickets->timedOut;
        ready = output->tickets->ready;
        waited = output->tickets->waited;
    }
    AgcDriverUnregisterVideoOutput_nid_postfix(Handle, output);
    Require(timedOut == 0, name + ": it waited for that flip");
    Require(ready == (flippedBy == FlippedBy::Nobody ? 0 : flippedBy == FlippedBy::SameSubmissionTwice ? 2 : 1), name + ": " + std::to_string(ready) + " flips completed");
    Require(waited == std::vector<std::uint64_t>{flippedBy == FlippedBy::SameSubmissionTwice ? 1u : 0u}, name + ": it ran " + std::to_string(waited.size()) + " times, or not for the flips before it");
}

void NestedRewriteBeforeFlip(const GuestBlock& block, std::uint32_t marker) {
    constexpr std::uint32_t Handle = 8;
    auto output = std::make_shared<TicketOutput>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);
    try {
        NestedRewrite(block, marker, {0xc004105cu, Handle, 0, 1, 0, 0});
    } catch (const std::exception& error) {
        throw std::runtime_error(std::string("a flip after an indirect buffer that grew when a dispatch wrote a nested call into it failed the queue: ") + error.what());
    }
    int ready = 0;
    {
        std::lock_guard lock(output->tickets->mutex);
        ready = output->tickets->ready;
    }
    AgcDriverUnregisterVideoOutput_nid_postfix(Handle, output);
    Require(ready == 1, "the flip after an indirect buffer that grew when a dispatch wrote a nested call into it completed " + std::to_string(ready) + " times, expected 1");
}

enum class Reached { CallsAnother, Chained, ChainedInCalled, JumpsBack };

void RunReached(const GuestBlock& block, std::uint32_t marker, Reached reached) {
    constexpr std::uint32_t Chain = 1u << 20u;
    std::array<std::uint32_t, CommandWords> fillers{};
    fillers.fill(Filler);
    for (const auto offset : {CommandsOffset, ChildOffset, BranchOffset}) std::memcpy(block.Bytes(offset), fillers.data(), sizeof(fillers));
    Store(block, MarkerOffset, 0);
    const auto call = [&](std::size_t offset, std::uint32_t flags = 0) { return Pm4(0x3f, {Low(block.At(offset)), High(block.At(offset)) & 0xffffu, CommandWords | flags}); };
    const auto place = [&](std::size_t offset, const std::vector<std::uint32_t>& packet) { std::memcpy(block.Bytes(offset), packet.data(), packet.size() * sizeof(std::uint32_t)); };
    const auto target = block.At(MarkerOffset);
    const auto writeData = Pm4(0x37, {0x500u, Low(target), High(target), marker});
    auto written = writeData;
    auto run = call(CommandsOffset, Chain);
    std::string kind = "a chained INDIRECT_BUFFER";
    if (reached == Reached::CallsAnother) {
        place(CommandsOffset + 32 * sizeof(std::uint32_t), call(ChildOffset));
        run = call(CommandsOffset);
        kind = "an INDIRECT_BUFFER that calls another one";
    } else if (reached == Reached::ChainedInCalled) {
        place(BranchOffset, run);
        run = call(BranchOffset);
        kind = "a chained INDIRECT_BUFFER in a called buffer";
    } else if (reached == Reached::JumpsBack) {
        place(ChildOffset, writeData);
        written = call(ChildOffset, Chain);
        written.push_back(Filler);
        kind = "a chained INDIRECT_BUFFER whose written commands chain to the rest of the frame";
    }
    auto words = Dispatching(block, written);
    words.insert(words.end(), run.begin(), run.end());
    Packet dcb{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&dcb) == 0, "GPU-written indirect buffer: the submission of " + kind + " failed");
    AgcDriverWaitIdle_nid_postfix();
    AgcDriver::GuestMemory::FlushGpuWrites(target, sizeof(std::uint32_t));
    const auto seen = Load(block, MarkerOffset);
    Require(seen == marker, kind + " ran as it was at submission, not as the dispatch before it wrote it: the marker is " + std::to_string(seen) + ", expected " + std::to_string(marker));
}

void AwaitBlockedOn(std::uint64_t address, const std::string& name) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    for (;;) {
        std::array<AgcDriver::AwaitedWait, 8> waits{};
        const auto count = AgcDriverAwaitedWaits_nid_postfix(waits.data(), waits.size());
        if (std::any_of(waits.begin(), waits.begin() + static_cast<std::ptrdiff_t>(count), [&](const AgcDriver::AwaitedWait& awaited) { return awaited.address == address; })) return;
        Require(std::chrono::steady_clock::now() < deadline, name + ": no queue ran the wait that the dispatch wrote within 10 s");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void CpuRewriteBehindGpuRewrite(const GuestBlock& block, bool nested) {
    constexpr std::uint32_t Chain = 1u << 20u;
    constexpr std::size_t InnerGateOffset = GateOffset + sizeof(std::uint32_t);
    const std::string name = std::string(nested ? "an INDIRECT_BUFFER called from" : "a chained INDIRECT_BUFFER behind") + " one a dispatch wrote, which only the CPU rewrote";
    const GuestBlock other(32 * BlockBytes);
    std::array<std::uint32_t, CommandWords> fillers{};
    fillers.fill(Filler);
    std::memcpy(block.Bytes(CommandsOffset), fillers.data(), sizeof(fillers));
    std::memcpy(other.Bytes(CommandsOffset), fillers.data(), sizeof(fillers));
    for (const auto offset : {MarkerOffset, LabelOffset, GateOffset, InnerGateOffset}) Store(block, offset, 0);
    const auto call = [](std::uint64_t address, std::uint32_t flags) { return Pm4(0x3f, {Low(address), High(address) & 0xffffu, CommandWords | flags}); };
    const auto waitFor = [&](std::size_t offset) { return Pm4(0x3c, {0x13, Low(block.At(offset)), High(block.At(offset)), 1, 0xffffffffu, 0x19}); };
    const auto marker = block.At(MarkerOffset);
    const auto label = block.At(LabelOffset);
    const auto written = Pm4(0x37, {0x500u, Low(label), High(label), 1});
    if (nested) {
        auto rest = waitFor(InnerGateOffset);
        const auto inner = call(other.At(CommandsOffset), 0);
        rest.insert(rest.end(), inner.begin(), inner.end());
        std::memcpy(block.Bytes(CommandsOffset + written.size() * sizeof(std::uint32_t)), rest.data(), rest.size() * sizeof(std::uint32_t));
    }
    auto words = waitFor(GateOffset);
    for (const auto& packets : {Dispatching(block, written), call(block.At(CommandsOffset), 0), nested ? std::vector<std::uint32_t>{} : call(other.At(CommandsOffset), Chain)}) words.insert(words.end(), packets.begin(), packets.end());
    Packet dcb{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&dcb) == 0, name + ": the submission failed");
    if (nested) {
        Store(block, GateOffset, 1);
        AwaitBlockedOn(block.At(InnerGateOffset), name);
    }
    const auto store = Pm4(0x37, {0x500u, Low(marker), High(marker), 1});
    std::memcpy(other.Bytes(CommandsOffset), store.data(), store.size() * sizeof(std::uint32_t));
    Store(block, GateOffset, 1);
    Store(block, InnerGateOffset, 1);
    AgcDriverWaitIdle_nid_postfix();
    for (const auto address : {marker, label}) AgcDriver::GuestMemory::FlushGpuWrites(address, sizeof(std::uint32_t));
    Require(Load(block, LabelOffset) == 1, name + ": the commands the dispatch wrote did not run");
    const bool tracked = AgcDriver::GuestMemory::WriteWatched() && AgcDriver::GuestMemory::Watched(other.At(CommandsOffset), CommandWords * sizeof(std::uint32_t));
    std::fprintf(stderr, "GPU-written indirect buffer: the CPU-written buffer is %s the write watch\n", tracked ? "in" : "outside");
    if (tracked) Require(Load(block, MarkerOffset) == 0, name + ", ran the rewritten commands instead of running as it was copied");
}

void WaitWrittenIntoComputeQueue(const GuestBlock& block, bool chained) {
    constexpr std::uint32_t Chain = 1u << 20u;
    constexpr std::uint32_t ComputeQueue = 0x20;
    const std::string name = std::string(chained ? "a chained" : "a called") + " INDIRECT_BUFFER of a compute queue that a dispatch rewrote into a wait for queue 0";
    std::array<std::uint32_t, CommandWords> fillers{};
    fillers.fill(Filler);
    for (const auto offset : {CommandsOffset, ChildOffset}) std::memcpy(block.Bytes(offset), fillers.data(), sizeof(fillers));
    const auto label = block.At(LabelOffset);
    const auto child = block.At(ChildOffset);
    const auto commands = block.At(CommandsOffset);
    const auto wait = Pm4(0x3c, {0x13, Low(label), High(label), 1, 0xffffffffu, 0x19});
    std::memcpy(block.Bytes(ChildOffset), wait.data(), wait.size() * sizeof(std::uint32_t));
    Store(block, LabelOffset, 0);
    auto written = Pm4(0x3f, {Low(child), High(child) & 0xffffu, CommandWords});
    written.push_back(Filler);
    auto words = Dispatching(block, written);
    const auto run = Pm4(0x3f, {Low(commands), High(commands) & 0xffffu, CommandWords | (chained ? Chain : 0u)});
    words.insert(words.end(), run.begin(), run.end());
    Packet acb{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitAcb(ComputeQueue, &acb) == 0, name + ": the compute submission failed");
    auto store = Pm4(0x37, {0x500u, Low(label), High(label), 1});
    Packet dcb{store.data(), static_cast<std::uint32_t>(store.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&dcb) == 0, name + ": the submission of queue 0 failed");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    bool stored = false;
    while (!stored && std::chrono::steady_clock::now() < deadline) {
        AgcDriver::GuestMemory::FlushGpuWrites(label, sizeof(std::uint32_t));
        stored = Load(block, LabelOffset) == 1;
        if (!stored) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (!stored) Store(block, LabelOffset, 1);
    AgcDriverWaitIdle_nid_postfix();
    Require(stored, name + ": queue 0 held its store until the compute queue's wait for it ended");
}

void WaitWrittenBeforeReopen(const GuestBlock& block, bool sameLabel) {
    constexpr std::uint32_t Chain = 1u << 20u;
    constexpr std::uint32_t Handle = 9;
    const std::string name = std::string("a chained INDIRECT_BUFFER that a dispatch pointed from another wait to one for ") + (sameLabel ? "another value of the same label" : "a label of a closed output");
    const auto call = [&](std::size_t offset, std::uint32_t words) { return Pm4(0x3f, {Low(block.At(offset)), High(block.At(offset)) & 0xffffu, words | Chain}); };
    const auto waitFor = [&](std::uint64_t address, std::uint32_t value = 1) { return Pm4(0x3c, {0x13, Low(address), High(address), value, 0xffffffffu, 0x19}); };
    const auto place = [&](std::size_t offset, const std::vector<std::uint32_t>& packet) { std::memcpy(block.Bytes(offset), packet.data(), packet.size() * sizeof(std::uint32_t)); };
    const auto label = block.At(LabelOffset);
    const auto gate = block.At(GateOffset);
    const auto heldOffset = sameLabel ? MarkerOffset : LabelOffset;
    const std::uint32_t heldValue = sameLabel ? 2u : 1u;
    const auto held = waitFor(block.At(heldOffset), heldValue);
    for (const auto offset : {MarkerOffset, LabelOffset, GateOffset}) Store(block, offset, 0);
    place(ChildOffset, waitFor(block.At(MarkerOffset)));
    place(BranchOffset, held);
    place(CommandsOffset, call(ChildOffset, static_cast<std::uint32_t>(held.size())));
    auto first = waitFor(gate);
    auto written = call(BranchOffset, static_cast<std::uint32_t>(held.size()));
    written.push_back(Filler);
    const auto dispatch = Dispatching(block, written);
    first.insert(first.end(), dispatch.begin(), dispatch.end());
    auto second = call(CommandsOffset, 4);
    Packet firstDcb{first.data(), static_cast<std::uint32_t>(first.size()), 0, {}};
    Packet secondDcb{second.data(), static_cast<std::uint32_t>(second.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&firstDcb) == 0 && sceAgcDriverSubmitDcb(&secondDcb) == 0, name + ": the submissions failed");
    Store(block, GateOffset, 1);
    AwaitBlockedOn(block.At(heldOffset), name);
    std::atomic<bool> entered{false};
    std::atomic<bool> reopened{false};
    std::thread reopen([&] {
        entered.store(true);
        entered.notify_one();
        AgcDriverWaitForVideoOutReopen_nid_no_patch(Handle, label, sizeof(std::uint32_t));
        reopened.store(true);
    });
    entered.wait(false);
    const auto deadline = std::chrono::steady_clock::now() + (sameLabel ? std::chrono::milliseconds(10000) : std::chrono::milliseconds(50));
    while (!reopened.load() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const bool early = reopened.load();
    Store(block, heldOffset, heldValue);
    reopen.join();
    AgcDriverWaitIdle_nid_postfix();
    if (sameLabel) Require(early, name + ": the output did not open again until the queue's wait for the unrelated label ended");
    else Require(!early, name + ": the output opened again while the queue still waited for the label");
}

void WaitWrittenAfterReopen(const GuestBlock& block) {
    constexpr std::uint32_t Chain = 1u << 20u;
    constexpr std::uint32_t Handle = 9;
    constexpr std::uint32_t ComputeQueue = 0x20;
    const std::string name = "a chained INDIRECT_BUFFER that a dispatch pointed to a wait for a label of an output that had reopened past it";
    const auto call = [&](std::size_t offset, std::uint32_t words) { return Pm4(0x3f, {Low(block.At(offset)), High(block.At(offset)) & 0xffffu, words | Chain}); };
    const auto waitFor = [&](std::size_t offset) { return Pm4(0x3c, {0x13, Low(block.At(offset)), High(block.At(offset)), 1, 0xffffffffu, 0x19}); };
    const auto place = [&](std::size_t offset, const std::vector<std::uint32_t>& packet) { std::memcpy(block.Bytes(offset), packet.data(), packet.size() * sizeof(std::uint32_t)); };
    for (const auto offset : {MarkerOffset, LabelOffset, GateOffset}) Store(block, offset, 0);
    place(ChildOffset, waitFor(MarkerOffset));
    place(BranchOffset, waitFor(LabelOffset));
    place(CommandsOffset, call(ChildOffset, 7));
    auto first = waitFor(GateOffset);
    auto second = call(CommandsOffset, 4);
    Packet firstDcb{first.data(), static_cast<std::uint32_t>(first.size()), 0, {}};
    Packet secondDcb{second.data(), static_cast<std::uint32_t>(second.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&firstDcb) == 0 && sceAgcDriverSubmitDcb(&secondDcb) == 0, name + ": the submissions failed");
    AgcDriverWaitForVideoOutReopen_nid_no_patch(Handle, block.At(LabelOffset), sizeof(std::uint32_t));
    auto written = call(BranchOffset, 7);
    written.push_back(Filler);
    auto dispatch = Dispatching(block, written);
    Packet acb{dispatch.data(), static_cast<std::uint32_t>(dispatch.size()), 0, {}};
    Require(sceAgcDriverSubmitAcb(ComputeQueue, &acb) == 0, name + ": the compute submission failed");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (Load(block, CommandsOffset + sizeof(std::uint32_t)) != written[1]) {
        Require(std::chrono::steady_clock::now() < deadline, name + ": the dispatch's write did not land within 10 s");
        AgcDriver::GuestMemory::FlushGpuWrites(block.At(CommandsOffset), sizeof(std::uint32_t) * 5);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    Store(block, GateOffset, 1);
    const auto awaits = [&](std::size_t offset) {
        std::array<AgcDriver::AwaitedWait, 8> waits{};
        const auto count = AgcDriverAwaitedWaits_nid_postfix(waits.data(), waits.size());
        return std::any_of(waits.begin(), waits.begin() + static_cast<std::ptrdiff_t>(count), [&](const AgcDriver::AwaitedWait& awaited) { return awaited.address == block.At(offset); });
    };
    bool label = false;
    bool copied = false;
    while (!label && !copied && std::chrono::steady_clock::now() < deadline) {
        label = awaits(LabelOffset);
        copied = awaits(MarkerOffset);
        if (!label && !copied) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    Store(block, LabelOffset, 1);
    Store(block, MarkerOffset, 1);
    AgcDriverWaitIdle_nid_postfix();
    Require(!label, name + ": the queue waited for the label the output was closed with");
    Require(copied, name + ": the queue did not wait as it was copied");
}

int main() {
    try {
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        GuestBlock block;
        std::memcpy(block.Bytes(0), Code.data(), sizeof(Code));
        Run(block, 0x5eed0001u, true);
        Run(block, 0x5eed0002u, false);
        HeldWaitAfterRewrites(block);
        HeldWaitAfterPacketStores(block);
        NestedRewrite(block, 0x5eed0003u);
        InvalidRewrite(block);
        CpuRewriteAfterSubmit(block, true);
        CpuRewriteAfterSubmit(block, false);
        for (const bool nested : {false, true}) CpuRewriteBehindGpuRewrite(block, nested);
        LandedWriteBeforeRun(block, 0x5eed0004u, true);
        LandedWriteBeforeRun(block, 0x5eed0005u, false);
        WriteBeforeCopyLandedBeforeRun(block, 0x5eed0006u);
        for (const auto flippedBy : {FlippedBy::NextSubmission, FlippedBy::SameSubmission, FlippedBy::Nobody, FlippedBy::SameSubmissionTwice}) RewrittenFirstWait(block, flippedBy);
        RewrittenWaitBeforeOwnFlip(block);
        NestedRewriteBeforeFlip(block, 0x5eed0007u);
        RunReached(block, 0x5eed0008u, Reached::CallsAnother);
        RunReached(block, 0x5eed0009u, Reached::Chained);
        RunReached(block, 0x5eed000au, Reached::ChainedInCalled);
        RunReached(block, 0x5eed000bu, Reached::JumpsBack);
        for (const bool chained : {false, true}) WaitWrittenIntoComputeQueue(block, chained);
        for (const bool sameLabel : {false, true}) WaitWrittenBeforeReopen(block, sameLabel);
        WaitWrittenAfterReopen(block);
        AgcDriverShutdown_nid_postfix();
        std::puts("GPU-written indirect buffer: indirect buffers run what the dispatch before them wrote");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try { AgcDriverShutdown_nid_postfix(); } catch (...) {}
        return 1;
    }
}
