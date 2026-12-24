#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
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
#include <algorithm>
#include <array>
#include <cstddef>
#include <chrono>
#include <thread>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Words = 64;
constexpr std::uint32_t Bytes = Words * 4u;
constexpr std::uint32_t Constant = 0x00010000u;
constexpr std::uint32_t Sentinel = 0xdeadbeefu;
constexpr std::size_t Piece = 65536;
constexpr std::size_t BlockBytes = 5 * Piece;

alignas(256) std::array<std::uint32_t, 8> Table{};

constexpr std::uint32_t Vop2(std::uint32_t opcode, std::uint32_t destination, std::uint32_t source0, std::uint32_t source1) {
    return (opcode << 25u) | (destination << 17u) | (source1 << 9u) | source0;
}

constexpr std::uint32_t BufferOperands = (0x80u << 24u) | (1u << 16u) | (2u << 8u) | 1u;

alignas(256) constexpr std::array<std::uint32_t, 15> Code{
    Vop2(0x1au, 1u, 0x82u, 0u),
    0xf4080100u, 0xfa000000u,
    0xbf8cc07fu,
    0xe0301000u, BufferOperands,
    0xbf8c3f70u,
    0xf4080100u, 0xfa000010u,
    0xbf8cc07fu,
    Vop2(0x25u, 2u, 0xffu, 2u), Constant,
    0xe0701000u, BufferOperands,
    0xbf810000u,
};

alignas(256) constexpr auto UnsignedShortCode = [] {
    auto code = Code;
    code[4] = 0xe0281000u;
    return code;
}();

alignas(256) constexpr std::array<std::uint32_t, 16> ScalarCode{
    Vop2(0x1au, 1u, 0x82u, 0u),
    0xf4080100u, 0xfa000000u,
    0xbf8cc07fu,
    0xf4200202u, 0xfa000000u,
    0xbf8cc07fu,
    0x7e040208u,
    0xf4080100u, 0xfa000010u,
    0xbf8cc07fu,
    Vop2(0x25u, 2u, 0xffu, 2u), Constant,
    0xe0701000u, BufferOperands,
    0xbf810000u,
};

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(BlockBytes, Piece));
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, BlockBytes, PAGE_READWRITE, BlockBytes);
#else
        constexpr std::uintptr_t alignment = Piece;
        void* mapped = mmap(nullptr, BlockBytes + alignment, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + alignment - 1) & ~(alignment - 1);
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned + BlockBytes != begin + BlockBytes + alignment) munmap(reinterpret_cast<void*>(aligned + BlockBytes), begin + alignment - aligned);
            block = reinterpret_cast<std::uint8_t*>(aligned);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, BlockBytes);
        }
#endif
        Require(block != nullptr, "dispatch move: cannot allocate the guest block");
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(block, BlockBytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, BlockBytes);
#else
        munmap(block, BlockBytes);
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, BlockBytes);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint32_t* InputA() const { return reinterpret_cast<std::uint32_t*>(block); }
    std::uint32_t* InputB() const { return reinterpret_cast<std::uint32_t*>(block + Piece + 12); }
    std::uint32_t* InputC() const { return reinterpret_cast<std::uint32_t*>(block + 2 * Piece + 32); }
    std::uint32_t* OutputO() const { return reinterpret_cast<std::uint32_t*>(block + 3 * Piece); }
    std::uint32_t* OutputP() const { return reinterpret_cast<std::uint32_t*>(block + 4 * Piece); }

private:
    std::uint8_t* block = nullptr;
};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::string Hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08x", value);
    return text;
}

void Fill(std::uint32_t* where, std::uint32_t first) {
    for (std::uint32_t index = 0; index < Words; ++index) where[index] = first + index;
}

void Reset(std::uint32_t* output) {
    std::fill(output, output + Words, Sentinel);
}

ShaderRecompiler::RecompileResult Compile(AgcDriver::VulkanDevice& device, const void* input, std::uint32_t inputBytes, const std::uint32_t* output, std::span<const std::uint32_t> code = Code) {
    const auto in = BufferDescriptor(input, inputBytes);
    const auto out = BufferDescriptor(output, Bytes);
    std::copy(in.begin(), in.end(), Table.begin());
    std::copy(out.begin(), out.end(), Table.begin() + 4);
    const auto table = reinterpret_cast<std::uintptr_t>(Table.data());
    const std::vector<std::uint32_t> userData{static_cast<std::uint32_t>(table), static_cast<std::uint32_t>(table >> 32u)};
    const std::span<const std::uint32_t> tableWords(Table);
    const std::array<ShaderRecompiler::MemoryRegion, 2> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}, {table, std::as_bytes(tableWords)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

ShaderRecompiler::RecompileResult Relocate(const ShaderRecompiler::RecompileResult& compiled, const void* input, std::uint32_t inputBytes, const std::uint32_t* output) {
    auto result = compiled;
    std::size_t elements = 0;
    std::size_t tables = 0;
    for (auto& binding : result.bindings) {
        if (binding.role == ShaderRecompiler::DescriptorRole::FlattenedSrt) {
            Require(binding.guestDescriptor.size() == Table.size(), "dispatch move: the program's table has another shape");
            const auto in = BufferDescriptor(input, inputBytes);
            const auto out = BufferDescriptor(output, Bytes);
            std::copy(in.begin(), in.end(), binding.guestDescriptor.begin());
            std::copy(out.begin(), out.end(), binding.guestDescriptor.begin() + 4);
            ++tables;
        }
        if (binding.role != ShaderRecompiler::DescriptorRole::GuestBuffers) continue;
        Require(binding.guestDescriptor.size() == static_cast<std::size_t>(binding.count) * 4u && binding.bufferWritten.size() == binding.count, "dispatch move: the program's buffer bindings have another shape");
        for (std::uint32_t element = 0; element < binding.count; ++element, ++elements) {
            const auto words = binding.bufferWritten[element] ? BufferDescriptor(output, Bytes) : BufferDescriptor(input, inputBytes);
            std::copy(words.begin(), words.end(), binding.guestDescriptor.begin() + static_cast<std::ptrdiff_t>(element) * 4);
        }
    }
    Require(elements == 2, "dispatch move: the program does not bind an input and an output");
    Require(tables == 1, "dispatch move: the program does not bind its table once");
    return result;
}

void Run(AgcDriver::VulkanDevice& device, const ShaderRecompiler::RecompileResult& compiled, const void* input, std::uint32_t inputBytes, const std::uint32_t* output, bool wait, std::shared_ptr<AgcDriver::PreparedDispatch> prepared = nullptr, std::span<const std::uint32_t> code = Code) {
    const auto result = Relocate(compiled, input, inputBytes, output);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()), std::move(prepared));
    if (wait) device.WaitIdle();
}

void Expect(const std::uint32_t* input, const std::uint32_t* output, std::uint32_t added, const std::string& what) {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto expected = input[tid] + added;
        Require(output[tid] == expected, "dispatch move: " + what + ": lane " + std::to_string(tid) + " is " + Hex(output[tid]) + ", expected " + Hex(expected));
    }
}

void ExpectAll(const std::uint32_t* output, std::uint32_t expected, const std::string& what) {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) Require(output[tid] == expected, "dispatch move: " + what + ": lane " + std::to_string(tid) + " is " + Hex(output[tid]) + ", expected " + Hex(expected));
}

void StoreOldInput(AgcDriver::VulkanDevice& device, std::uint32_t* target) {
    alignas(256) static constexpr std::array<std::uint32_t, 5> code{
        0x7e3c0300u, 0x7e3e0280u, 0xf0201108u, 0x0000001eu, 0xbf810000u,
    };
    const auto address = reinterpret_cast<std::uintptr_t>(target);
    const std::vector<std::uint32_t> userData{
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (20u << 20u) | (((Threads - 1u) & 3u) << 30u),
        (Threads - 1u) >> 2u, 0x900003acu, 0u, 0u, 0u, 0u,
    };
    const std::span<const std::uint32_t> words(code);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(words)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {true, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), words, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto compiled = ShaderRecompiler::Recompile(request);
    device.Dispatch(compiled, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

enum class Preparation { None, BeforeStore, AfterStore };

void ProbeOldInput(AgcDriver::VulkanDevice& device, GuestBlock& guest, Preparation preparation) {
    Fill(guest.InputA(), 0x1000u);
    Fill(guest.InputB(), 0x2000u);
    Reset(guest.OutputO());
    const auto compiled = Compile(device, guest.InputA(), Bytes, guest.OutputO());
    Run(device, compiled, guest.InputA(), Bytes, guest.OutputO(), true);
    Expect(guest.InputA(), guest.OutputO(), Constant, "old-input probe warmup");
    const auto relocated = Relocate(compiled, guest.InputB(), Bytes, guest.OutputO());
    const auto start = AgcDriver::VulkanDevice::DispatchMoveCounts();
    auto prepared = preparation == Preparation::BeforeStore ? device.PrepareDispatch(relocated, {}, Threads, reinterpret_cast<std::uintptr_t>(Code.data())) : nullptr;
    StoreOldInput(device, guest.InputA());
    if (preparation == Preparation::AfterStore) prepared = device.PrepareDispatch(relocated, {}, Threads, reinterpret_cast<std::uintptr_t>(Code.data()));
    Require(preparation == Preparation::None || prepared != nullptr, "old-input preparation did not exercise stage A");
    const auto address = reinterpret_cast<std::uintptr_t>(guest.InputA());
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> range{{{address, address + Bytes}}};
    Require(AgcDriver::Graphics::StorageTexture::AnyPendingOverlaps(range), "old-input probe has no pending storage result");
    const auto before = AgcDriver::VulkanDevice::DispatchMoveCounts();
    Run(device, compiled, guest.InputB(), Bytes, guest.OutputO(), true, std::move(prepared));
    Expect(guest.InputB(), guest.OutputO(), Constant, "old-input probe relocated input");
    const auto after = AgcDriver::VulkanDevice::DispatchMoveCounts();
    std::printf("old-input probe: pending after moved dispatch=%u moved=%llu exact=%llu refused=%llu\n",
        AgcDriver::Graphics::StorageTexture::AnyPendingOverlaps(range) ? 1u : 0u,
        static_cast<unsigned long long>(after.moved - before.moved),
        static_cast<unsigned long long>(after.exact - before.exact),
        static_cast<unsigned long long>(after.refused - before.refused));
    const bool retained = AgcDriver::Graphics::StorageTexture::AnyPendingOverlaps(range);
    Run(device, compiled, guest.InputB(), Bytes, guest.OutputO(), true);
    Expect(guest.InputB(), guest.OutputO(), Constant, "old-input repeated relocated input");
    const bool retainedOnRepeat = AgcDriver::Graphics::StorageTexture::AnyPendingOverlaps(range);
    Run(device, compiled, guest.InputA(), Bytes, guest.OutputO(), true);
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        Require(guest.OutputO()[tid] == tid + Constant, "old-input return read stale image values");
        Require(guest.InputA()[tid] == tid, "old-input storage result changed");
    }
    Require(!AgcDriver::Graphics::StorageTexture::AnyPendingOverlaps(range), "old-input return did not publish the required image");
    StoreOldInput(device, guest.InputA());
    Require(AgcDriver::Graphics::StorageTexture::AnyPendingOverlaps(range), "old-input alias has no pending storage result");
    Run(device, compiled, guest.InputA() + 1, (Threads - 1u) * sizeof(std::uint32_t), guest.OutputO(), true);
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto expected = (tid + 1u < Threads ? tid + 1u : 0u) + Constant;
        Require(guest.OutputO()[tid] == expected, "old-input live alias read stale image values");
    }
    Require(!AgcDriver::Graphics::StorageTexture::AnyPendingOverlaps(range), "old-input live alias did not publish the required image");
    Require(retained && retainedOnRepeat, "moved dispatch published an unused old input image");
    Require(after.moved == start.moved && after.refused + after.filtered == start.refused + start.filtered + 1, "old-input probe: the moved dispatch was not refused once");
}

void ProbeBoundedOldInput(AgcDriver::VulkanDevice& device, GuestBlock& guest) {
    constexpr std::uint32_t declared = Bytes + 64u;
    Fill(guest.InputA(), 0x5000u);
    Reset(guest.OutputO());
    auto compiled = Compile(device, guest.InputA(), declared, guest.OutputO());
    for (auto& binding : compiled.bindings) {
        if (binding.role != ShaderRecompiler::DescriptorRole::GuestBuffers) continue;
        binding.bufferReadBound.assign(binding.count, 0u);
        for (std::uint32_t element = 0; element < binding.count && element < binding.bufferWritten.size(); ++element) {
            if (!binding.bufferWritten[element]) binding.bufferReadBound[element] = Bytes;
        }
    }
    Run(device, compiled, guest.InputA(), declared, guest.OutputO(), true);
    Expect(guest.InputA(), guest.OutputO(), Constant, "bounded old-input warmup");
    StoreOldInput(device, guest.InputA());
    const auto address = reinterpret_cast<std::uintptr_t>(guest.InputA());
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> range{{{address, address + Bytes}}};
    Require(AgcDriver::Graphics::StorageTexture::AnyPendingOverlaps(range), "bounded old-input probe has no pending storage result");
    const auto before = AgcDriver::VulkanDevice::DispatchMoveCounts();
    Run(device, compiled, guest.InputA(), declared, guest.OutputO(), true);
    const auto after = AgcDriver::VulkanDevice::DispatchMoveCounts();
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        Require(guest.OutputO()[tid] == tid + Constant, "bounded old-input probe read stale image values");
    }
    std::printf("bounded old-input probe: checked=%llu refused=%llu filtered=%llu\n",
        static_cast<unsigned long long>(after.checked - before.checked),
        static_cast<unsigned long long>(after.refused - before.refused),
        static_cast<unsigned long long>(after.filtered - before.filtered));
    Require(after.refused == before.refused && after.filtered == before.filtered, "bounded old-input probe: an input bound up to its read bound at its own address was refused as moved");
}

void ProbeRegionNeighbour(AgcDriver::VulkanDevice& device, GuestBlock& guest) {
    auto* const input = guest.OutputP();
    auto* const output = input + Threads;
    auto* const neighbour = input + 2u * Threads;
    Fill(input, 0x3000u);
    Reset(output);
    Fill(guest.InputB(), 0x4000u);
    const auto compiled = Compile(device, input, Bytes, output);
    Run(device, compiled, input, Bytes, output, true);
    Expect(input, output, Constant, "region probe warmup");
    StoreOldInput(device, neighbour);
    const auto address = reinterpret_cast<std::uintptr_t>(input);
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> element{{{address, address + Bytes}}};
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> stored{{{address + Bytes, address + Bytes + Threads * 4u}}};
    Require(AgcDriver::Graphics::StorageTexture::AnyPendingOverlaps(stored), "region probe has no pending storage result");
    Require(!AgcDriver::Graphics::StorageTexture::AnyPendingOverlaps(element), "region probe stored into the moved input");
    const auto before = AgcDriver::VulkanDevice::DispatchMoveCounts();
    Run(device, compiled, guest.InputB(), Bytes, output, true);
    Expect(guest.InputB(), output, Constant, "region probe relocated input");
    const auto after = AgcDriver::VulkanDevice::DispatchMoveCounts();
    Require(after.moved == before.moved + 1 && after.refused == before.refused && after.filtered == before.filtered, "region probe: a pending result beside the moved input refused the move");
    AgcDriver::Graphics::StorageTexture::FlushPending(address + Bytes, Threads * 4u, nullptr, "probe cleanup");
    device.WaitIdle();
    for (std::uint32_t tid = 0; tid < Threads; ++tid) Require(neighbour[tid] == tid, "region probe storage result changed");
}

struct Step {
    std::uint64_t checked, exact, moved, refused, rebuilt, kept, served;
};

Step Since(const AgcDriver::VulkanDevice::DispatchMoveCount& before) {
    const auto now = AgcDriver::VulkanDevice::DispatchMoveCounts();
    return {now.checked - before.checked, now.exact - before.exact, now.moved - before.moved, now.refused - before.refused, now.rebuilt - before.rebuilt, now.kept - before.kept, now.served - before.served};
}

void Print(const char* what, const Step& step) {
    std::printf("dispatch move: %s: checked %llu, exact %llu, moved %llu, refused %llu\n", what, static_cast<unsigned long long>(step.checked), static_cast<unsigned long long>(step.exact), static_cast<unsigned long long>(step.moved), static_cast<unsigned long long>(step.refused));
}

void RunScalarTests(AgcDriver::VulkanDevice& device, const GuestBlock& guest, bool templates) {
    Fill(guest.InputB(), 0xb000u);
    Fill(guest.InputC(), 0xc000u);
    const auto* unaligned = reinterpret_cast<const std::uint8_t*>(guest.InputC()) + 2;
    const auto compiled = Compile(device, unaligned, Bytes - 4u, guest.OutputO(), ScalarCode);
    Reset(guest.OutputO());
    Run(device, compiled, unaligned, Bytes - 4u, guest.OutputO(), true, nullptr, ScalarCode);
    ExpectAll(guest.OutputO(), guest.InputC()[0] + Constant, "a scalar load through a V# two bytes past a DWORD");
    const auto start = AgcDriver::VulkanDevice::DispatchMoveCounts();
    Reset(guest.OutputO());
    Run(device, compiled, guest.InputB(), Bytes, guest.OutputO(), true, nullptr, ScalarCode);
    ExpectAll(guest.OutputO(), guest.InputB()[0] + Constant, "a scalar load after its buffer moved from a base two bytes past a DWORD to an aligned one");
    const auto moved = Since(start);
    Print("a scalar input moved to a base with other low bits", moved);
    if (templates) Require(moved.checked == 1 && moved.moved == 0 && moved.refused == 1, "dispatch move: the copy of a template onto a base with other low two bits was not refused");
}

void RunUnalignedVectorTests(AgcDriver::VulkanDevice& device, const GuestBlock& guest, bool templates) {
    for (std::uint32_t index = 0; index < Words; ++index) guest.InputC()[index] = 0x9e3779b9u * (index + 1u);
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(guest.InputC());
    const auto expect = [&](std::uint32_t shift, const std::string& what) {
        for (std::uint32_t tid = 0; tid < Threads; ++tid) {
            std::uint16_t value = 0;
            std::memcpy(&value, bytes + shift + tid * 4u, sizeof(value));
            Require(guest.OutputO()[tid] == value + Constant, "dispatch move: " + what + ": lane " + std::to_string(tid) + " is " + Hex(guest.OutputO()[tid]) + ", expected " + Hex(value + Constant));
        }
    };
    const auto compiled = Compile(device, bytes + 2, Bytes - 4u, guest.OutputO(), UnsignedShortCode);
    Reset(guest.OutputO());
    Run(device, compiled, bytes + 2, Bytes - 4u, guest.OutputO(), true, nullptr, UnsignedShortCode);
    expect(2, "a vector load through a V# two bytes past a DWORD");
    const auto start = AgcDriver::VulkanDevice::DispatchMoveCounts();
    Reset(guest.OutputO());
    Run(device, compiled, bytes + 1, Bytes - 4u, guest.OutputO(), true, nullptr, UnsignedShortCode);
    expect(1, "a vector load after its buffer moved from two bytes to one byte past a DWORD");
    const auto moved = Since(start);
    Print("a vector input moved between two unaligned bases", moved);
    if (templates) Require(moved.checked == 1 && moved.moved == 0 && moved.refused == 1, "dispatch move: the copy of a template from a base two bytes past a DWORD onto one a byte past it was not refused");
    Reset(guest.OutputO());
    Run(device, compiled, bytes + 2, Bytes - 4u, guest.OutputO(), true, nullptr, UnsignedShortCode);
    expect(2, "a vector load back at the base two bytes past a DWORD");
}

bool RunTests(AgcDriver::VulkanDevice& device, const GuestBlock& guest) {
    Fill(guest.InputA(), 0xa000u);
    Fill(guest.InputB(), 0xb000u);
    Fill(guest.InputC(), 0xc000u);

    const auto compiled = Compile(device, guest.InputA(), Bytes, guest.OutputO());
    Reset(guest.OutputO());
    Run(device, compiled, guest.InputA(), Bytes, guest.OutputO(), true);
    Expect(guest.InputA(), guest.OutputO(), Constant, "the first dispatch");
    const auto start = AgcDriver::VulkanDevice::DispatchMoveCounts();

    Reset(guest.OutputO());
    Run(device, compiled, guest.InputB(), Bytes, guest.OutputO(), true);
    Expect(guest.InputB(), guest.OutputO(), Constant, "an input moved to another block");
    Reset(guest.OutputO());
    Run(device, compiled, guest.InputA(), Bytes, guest.OutputO(), true);
    Expect(guest.InputA(), guest.OutputO(), Constant, "the input back where the template was built");
    Reset(guest.OutputO());
    Run(device, compiled, guest.InputC(), Bytes, guest.OutputO(), true);
    Expect(guest.InputC(), guest.OutputO(), Constant, "an input moved to a third block");
    const auto repeats = Since(start);
    Print("an exact repeat between two moved ones", repeats);
    const bool templates = repeats.checked != 0;
    if (templates) {
        Require(repeats.exact == 1 && repeats.moved == 2 && repeats.refused == 0, "dispatch move: the repeats were not served as one exact hit and two moved ones");
    } else {
        std::puts("dispatch move: the device kept no template (no host imports); the moved-buffer path is not exercised");
    }

    Reset(guest.OutputO());
    Run(device, compiled, guest.InputB(), 192, guest.OutputO(), true);
    Expect(guest.InputB(), guest.OutputO(), Constant, "an input moved and shortened");

    std::array<std::uint32_t, Words> changed{};
    for (std::uint32_t index = 0; index < Words; ++index) changed[index] = 0xd000u + index * 3u;
    AgcDriver::GuestMemory::Write(reinterpret_cast<std::uintptr_t>(guest.InputB()), std::as_bytes(std::span(changed)));
    Reset(guest.OutputO());
    Run(device, compiled, guest.InputB(), Bytes, guest.OutputO(), true);
    Expect(changed.data(), guest.OutputO(), Constant, "an input moved to a range the driver stored over");

    const auto refusals = AgcDriver::VulkanDevice::DispatchMoveCounts();
    for (std::uint32_t index = 0; index < Words; ++index) guest.OutputO()[index] = 0x7000u + index;
    Run(device, compiled, guest.OutputO() + Threads, Bytes / 2, guest.OutputO(), true);
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto expected = 0x7000u + Threads + tid + Constant;
        Require(guest.OutputO()[tid] == expected, "dispatch move: an input moved into the unwritten half of the dispatch's own output: lane " + std::to_string(tid) + " is " + Hex(guest.OutputO()[tid]) + ", expected " + Hex(expected));
    }

    Reset(guest.OutputO());
    Reset(guest.OutputP());
    Run(device, compiled, guest.InputA(), Bytes, guest.OutputP(), false);
    Run(device, compiled, guest.OutputP(), Bytes, guest.OutputO(), true);
    Expect(guest.InputA(), guest.OutputO(), 2u * Constant, "an input moved onto a range a recorded dispatch still writes");
    const auto refused = Since(refusals);
    Print("two inputs moved onto written ranges", refused);
    if (templates) {
        Require(refused.refused == 2, "dispatch move: the inputs moved onto written ranges were not both refused");
        Require(refused.rebuilt == 2 && refused.kept == 2 && refused.served == 0, "dispatch move: the two refusals were not two rebuilds inserted beside the template");
    }

    const auto afterRefusals = AgcDriver::VulkanDevice::DispatchMoveCounts();
    Reset(guest.OutputO());
    Run(device, compiled, guest.InputA(), Bytes, guest.OutputO(), true);
    Expect(guest.InputA(), guest.OutputO(), Constant, "the input moved back after the refusals");
    const auto back = Since(afterRefusals);
    Print("the input back after the refusals", back);
    if (templates) Require(back.checked == 1 && back.exact == 1 && back.moved == 0 && back.refused == 0 && back.rebuilt == 0, "dispatch move: the input back at the template's address was not an exact hit after the refusals");

    for (int round = 0; round < 2; ++round) {
        const auto alternating = AgcDriver::VulkanDevice::DispatchMoveCounts();
        Reset(guest.OutputO());
        Reset(guest.OutputP());
        Run(device, compiled, guest.InputA(), Bytes, guest.OutputP(), false);
        Run(device, compiled, guest.OutputP(), Bytes, guest.OutputO(), true);
        Expect(guest.InputA(), guest.OutputO(), 2u * Constant, "an input refused again while A alternates");
        Reset(guest.OutputO());
        Run(device, compiled, guest.InputA(), Bytes, guest.OutputO(), true);
        Expect(guest.InputA(), guest.OutputO(), Constant, "the input at A after the refused one");
        const auto step = Since(alternating);
        Print("A alternating with a refused input", step);
        if (templates) Require(step.refused == 1 && step.served == 1 && step.rebuilt == 0 && step.exact == 2 && step.moved == 0, "dispatch move: a refused input rebuilt, or evicted the template of A, while A alternated with it");
    }
    const auto total = AgcDriver::VulkanDevice::DispatchMoveCounts();
    std::printf("dispatch move: in total: checked %llu, exact %llu, moved %llu, refused %llu, dropped by stage A %llu\n", static_cast<unsigned long long>(total.checked), static_cast<unsigned long long>(total.exact), static_cast<unsigned long long>(total.moved), static_cast<unsigned long long>(total.refused), static_cast<unsigned long long>(total.filtered));
    RunScalarTests(device, guest, templates);
    RunUnalignedVectorTests(device, guest, templates);
    return templates;
}

}

int main(int argc, char** argv) {
    try {
        GuestBlock guest;
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (argc == 2 && (std::string(argv[1]) == "--old-input-storage" || std::string(argv[1]) == "--old-input-storage-prepared" || std::string(argv[1]) == "--old-input-storage-late-prepared")) {
            ProbeOldInput(*device, guest, std::string(argv[1]) == "--old-input-storage-prepared" ? Preparation::BeforeStore : std::string(argv[1]) == "--old-input-storage-late-prepared" ? Preparation::AfterStore : Preparation::None);
            if (std::getenv("APS5_CAPTURE_TRACE") != nullptr) std::this_thread::sleep_for(std::chrono::milliseconds(250));
            return 0;
        }
        if (!RunTests(*device, guest)) return VulkanTestSkipped;
        ProbeOldInput(*device, guest, Preparation::None);
        ProbeOldInput(*device, guest, Preparation::BeforeStore);
        ProbeOldInput(*device, guest, Preparation::AfterStore);
        ProbeRegionNeighbour(*device, guest);
        ProbeBoundedOldInput(*device, guest);
        std::puts("dispatch move tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
