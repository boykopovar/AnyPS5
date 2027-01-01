#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "PipelineSpecialization.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Lanes = 32;
constexpr std::uint32_t Fill = 0xdeadbeefu;
constexpr std::size_t BlockBytes = 65536;
constexpr std::size_t InputOffset = 0;
constexpr std::size_t InputBytes = 8192;
constexpr std::size_t OutputOffset = 16384;
constexpr std::size_t OutputBytes = Lanes * 16u;
constexpr std::size_t TargetOffset = 24576;
constexpr std::size_t TargetBytes = 8192;
constexpr std::size_t SourceOffset = 40960;
constexpr std::size_t SourceBytes = Lanes * 16u;
constexpr std::uint32_t Formats = static_cast<std::uint32_t>(ShaderRecompiler::IrBufferFormat::Format32_32_32_32Float);
constexpr std::uint32_t RawFormat = 20u;
constexpr std::uint32_t SoffsetUserWord = 8u;
constexpr std::uint32_t LaneMaskUserWord = 9u;
constexpr std::uint32_t AllLanes = 0xffffffffu;
constexpr std::uint32_t MubufIndexOffset = 0x3000u;
constexpr std::array<std::uint32_t, 6> SelectorValues{4u, 5u, 6u, 7u, 0u, 1u};

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "buffer descriptor differential: cannot allocate the guest block");
        std::memset(block, 0, BlockBytes);
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        VirtualFree(block, 0, MEM_RELEASE);
#else
        std::free(block);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint8_t* At(std::size_t offset) const { return block + offset; }
    std::uint64_t Address(std::size_t offset) const { return reinterpret_cast<std::uintptr_t>(block + offset); }

private:
    std::uint8_t* block = nullptr;
};

constexpr std::array<std::uint32_t, 8> Prologue{0x2c020082u, 0x36040083u, 0x34040482u, 0x34060084u, 0x7e080281u, 0x7e0a0282u, 0x7e0c0283u, 0x7e0e0284u};

constexpr std::array<std::uint32_t, 14> LoadProgram(std::uint32_t opcode) {
    std::array<std::uint32_t, 14> code{};
    for (std::size_t index = 0; index < Prologue.size(); ++index) code[index] = Prologue[index];
    code[8] = opcode | MubufIndexOffset;
    code[9] = (SoffsetUserWord << 24u) | 0x0401u;
    code[10] = 0xbf8c3f70u;
    code[11] = 0xe0781000u;
    code[12] = 0x80010403u;
    code[13] = 0xbf810000u;
    return code;
}

constexpr std::array<std::uint32_t, 15> StoreProgram(std::uint32_t opcode) {
    std::array<std::uint32_t, 15> code{};
    for (std::size_t index = 0; index < Prologue.size(); ++index) code[index] = Prologue[index];
    code[8] = 0xe0381000u;
    code[9] = 0x80010403u;
    code[10] = 0xbf8c3f70u;
    code[11] = 0x877e007eu | (LaneMaskUserWord << 8u);
    code[12] = opcode | MubufIndexOffset;
    code[13] = (SoffsetUserWord << 24u) | 0x0401u;
    code[14] = 0xbf810000u;
    return code;
}

alignas(256) constexpr std::array<std::uint32_t, 14> LoadFormatXyzw = LoadProgram(0xe00c0000u);
alignas(256) constexpr std::array<std::uint32_t, 14> LoadFormatD16Xyzw = LoadProgram(0xe20c0000u);
alignas(256) constexpr std::array<std::uint32_t, 14> LoadDwordx4 = LoadProgram(0xe0380000u);
alignas(256) constexpr std::array<std::uint32_t, 15> StoreFormatXyzw = StoreProgram(0xe01c0000u);
alignas(256) constexpr std::array<std::uint32_t, 15> StoreFormatD16Xyzw = StoreProgram(0xe21c0000u);
alignas(256) constexpr std::array<std::uint32_t, 15> StoreDwordx4 = StoreProgram(0xe0780000u);

struct NamedProgram {
    const char* name;
    std::span<const std::uint32_t> code;
    bool store;
    bool formatted;
};

const std::array<NamedProgram, 6> Programs{{
    {"buffer_load_format_xyzw", LoadFormatXyzw, false, true},
    {"buffer_load_format_d16_xyzw", LoadFormatD16Xyzw, false, true},
    {"buffer_load_dwordx4", LoadDwordx4, false, false},
    {"buffer_store_format_xyzw", StoreFormatXyzw, true, true},
    {"buffer_store_format_d16_xyzw", StoreFormatD16Xyzw, true, true},
    {"buffer_store_dwordx4", StoreDwordx4, true, false},
}};

std::string Hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08x", value);
    return text;
}

struct Descriptor {
    std::uint64_t base = 0;
    std::uint32_t stride = 0;
    bool swizzle = false;
    std::uint32_t records = 0;
    std::uint32_t selectors = 0xfacu;
    std::uint32_t format = RawFormat;
    std::uint32_t indexStride = 0;
    std::uint32_t outOfBounds = 0;
    std::uint32_t type = 0;

    std::array<std::uint32_t, 4> Words() const {
        return {static_cast<std::uint32_t>(base), static_cast<std::uint32_t>((base >> 32u) & 0xffffu) | (stride << 16u) | (swizzle ? 1u << 31u : 0u), records,
                selectors | (format << 12u) | (indexStride << 21u) | (1u << 24u) | (outOfBounds << 28u) | (type << 30u)};
    }
};

std::uint32_t Selectors(std::uint32_t rotation) {
    std::uint32_t word = 0;
    for (std::uint32_t component = 0; component < 4u; ++component) word |= SelectorValues[(rotation + component) % SelectorValues.size()] << (component * 3u);
    return word;
}

std::array<std::uint32_t, 4> RawDescriptor(std::uint64_t address, std::uint32_t bytes) {
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31000facu | (RawFormat << 12u)};
}

std::uint32_t WordAt(const std::vector<std::uint8_t>& bytes, std::size_t word) {
    std::uint32_t value = 0;
    std::memcpy(&value, bytes.data() + word * 4u, 4u);
    return value;
}

std::uint64_t ComponentByte(const Descriptor& descriptor, std::uint32_t soffset, std::uint32_t lane, std::uint32_t component) {
    const auto index = lane >> 2u;
    const auto offset = (lane & 3u) * 4u;
    const auto tail = component * 4u;
    const auto indices = 8u << descriptor.indexStride;
    const std::uint64_t byte = descriptor.swizzle && descriptor.stride != 0u ? std::uint64_t{(index / indices) * descriptor.stride + (offset & ~3u)} * indices + (index % indices) * 4u + (offset & 3u) : std::uint64_t{index} * descriptor.stride + offset;
    return byte + tail + soffset;
}

std::vector<std::uint32_t> StoreLaneGroups(const Descriptor& descriptor, std::uint32_t soffset) {
    std::vector<std::uint32_t> groups;
    std::vector<std::set<std::uint64_t>> written;
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
        std::set<std::uint64_t> words;
        for (std::uint32_t component = 0; component < 4u; ++component) words.insert(ComponentByte(descriptor, soffset, lane, component) / 4u);
        std::size_t group = 0;
        while (group < groups.size() && std::any_of(words.begin(), words.end(), [&](std::uint64_t word) { return written[group].contains(word); })) ++group;
        if (group == groups.size()) {
            groups.push_back(0u);
            written.emplace_back();
        }
        groups[group] |= 1u << lane;
        written[group].insert(words.begin(), words.end());
    }
    return groups;
}

std::string Describe(const Descriptor& descriptor, std::uint32_t soffset) {
    const auto words = descriptor.Words();
    return std::string(descriptor.base != 0u ? "V# base" : "V# 0") + " " + Hex(words[1] & 0xffff0000u) + " " + Hex(words[2]) + " " + Hex(words[3]) + ", soffset " + std::to_string(soffset);
}

struct Outcome {
    bool failed = false;
    std::string error;
    std::vector<std::uint8_t> bytes;
};

enum SideKind : std::size_t { Specialized, Runtime, SideCount };

constexpr std::array<const char*, SideCount> SideNames{"specialized", "run-time"};

enum class Expect { Equal, EqualInsideBinding, BaselineRefuses, LoadsZero, Preserved };

struct Side {
    std::shared_ptr<const ShaderRecompiler::SourceHandle> handle;
    ShaderRecompiler::RecompileRequest request;
    std::set<ShaderRecompiler::PipelineIdentity> modules;
};

class Differential {
public:
    Differential(AgcDriver::VulkanDevice& device, GuestBlock& guest) : device(device), guest(guest) {}

    void Program(const NamedProgram& program) {
        const auto address = reinterpret_cast<std::uintptr_t>(program.code.data());
        memory = {{{address, std::as_bytes(program.code)}}};
        current = &program;
        userData.fill(0u);
        runtimePipelines = 0;
        const ShaderRecompiler::ShaderComputeStageInfo compute{{Lanes, 1, 1}, 0u, {false, false, false}, false, 1};
        for (std::size_t index = 0; index < sides.size(); ++index) {
            auto target = device.ComputeTarget(Lanes);
            target.runtimeBufferDescriptors = index == Runtime;
            sides[index].request = {
                {ShaderStage::Compute, address, program.code, 0, {}},
                {Lanes, 0, userData, compute, std::nullopt, std::nullopt, memory},
                target,
                {0, 0, 0, 128}
            };
            sides[index].handle = ShaderRecompiler::PrepareShader(sides[index].request);
            sides[index].modules.clear();
        }
    }

    void Run(const std::string& group, const Descriptor& descriptor, std::uint32_t soffset, Expect expect = Expect::Equal) {
        const auto outcomes = dispatchAll(descriptor, soffset);
        ++cases;
        const auto where = std::string(current->name) + ", " + group + ", " + Describe(descriptor, soffset);
        Require(runtimePipelines <= 1u && sides[Runtime].modules.size() <= 1u, "buffer descriptor differential: the run-time side built " + std::to_string(sides[Runtime].modules.size()) + " modules and " + std::to_string(runtimePipelines) + " compute pipelines (" + where + ")");
        const auto& runtime = outcomes[Runtime];
        const auto untouched = [](const Outcome& outcome) {
            for (std::size_t word = 0; word < outcome.bytes.size() / 4u; ++word) {
                if (WordAt(outcome.bytes, word) != Fill) return false;
            }
            return true;
        };
        const auto& expected = outcomes[Specialized];
        const auto label = where + ", " + SideNames[Specialized] + " against run-time";
        if (runtime.failed) {
            note(label + ": run-time failed: " + runtime.error);
            return;
        }
        if (expect == Expect::BaselineRefuses) {
            if (!expected.failed || !untouched(runtime)) note(label + ": expected " + SideNames[Specialized] + " to refuse the V# and the run-time side to stop before its store; " + SideNames[Specialized] + " " + (expected.failed ? "refused" : "ran") + ", run-time " + (untouched(runtime) ? "stopped" : "stored"));
            else ++refusals;
            return;
        }
        if (expected.failed) {
            note(label + ": " + SideNames[Specialized] + " failed: " + expected.error);
            return;
        }
        if (expect == Expect::LoadsZero) {
            const bool d16 = current->code.data() == LoadFormatD16Xyzw.data();
            const auto zero = [&](const Outcome& outcome) {
                for (std::size_t word = 0; word < outcome.bytes.size() / 4u; ++word) {
                    const auto component = static_cast<std::uint32_t>(word % 4u);
                    if (WordAt(outcome.bytes, word) != (d16 && component >= 2u ? component + 1u : 0u)) return false;
                }
                return true;
            };
            if (!zero(expected) || !zero(runtime)) note(label + ": expected both sides to load zero; " + SideNames[Specialized] + (zero(expected) ? " did" : " did not") + ", run-time " + (zero(runtime) ? "did" : untouched(runtime) ? "stopped before its store" : "did not"));
            else ++zeroLoads;
            return;
        }
        if (expect == Expect::Preserved) {
            for (std::size_t word = 0; word < expected.bytes.size() / 4u; ++word) {
                const auto previous = static_cast<std::uint32_t>(word % 4u) + 1u;
                const auto left = WordAt(expected.bytes, word);
                const auto right = WordAt(runtime.bytes, word);
                if (left == previous && right == previous) continue;
                note(label + ": lane " + std::to_string(word / 4u) + " component " + std::to_string(word % 4u) + " is " + Hex(left) + " and " + Hex(right) + ", expected the previous register value " + Hex(previous));
                break;
            }
            return;
        }
        bool clamped = false;
        for (std::size_t word = 0; word < expected.bytes.size() / 4u; ++word) {
            const auto left = WordAt(expected.bytes, word);
            const auto right = WordAt(runtime.bytes, word);
            if (left != Fill) ++written;
            if (left == right) continue;
            if (expect == Expect::EqualInsideBinding && left == (current->store ? Fill : 0u) && beyondBinding(descriptor, soffset, word, right)) {
                clamped = true;
                continue;
            }
            note(label + ": " + (current->store ? "target word " + std::to_string(word) : "lane " + std::to_string(word / 4u) + " component " + std::to_string(word % 4u)) + " is " + Hex(left) + " and " + Hex(right));
            break;
        }
        if (clamped) ++clampedCases;
    }

    void RequireSpecialized() {
        const bool runtimeWords = ShaderRecompiler::PipelineSpecialization::RuntimeBufferStride(true) && ShaderRecompiler::PipelineSpecialization::RuntimeBufferFormat(true, current->formatted, current->formatted, !current->store);
        const bool runtimeAlignment = ShaderRecompiler::PipelineSpecialization::RuntimeBufferAlignment(true, !current->store);
        const auto modules = sides[Specialized].modules.size();
        if (!runtimeWords) Require(modules > 1u, std::string("buffer descriptor differential: every V# of ") + current->name + " compiled to one specialized module, although the specialized side folds V# dword 1 or dword 3 into specialization constants, so the specialized side did not specialize");
        if (runtimeWords && runtimeAlignment) Require(modules == 1u, std::string("buffer descriptor differential: the specialized side reads every V# field of ") + current->name + " at run time, yet built " + std::to_string(modules) + " modules");
        if (runtimeWords) ++runtimeFieldPrograms;
    }

    std::uint64_t Cases() const { return cases; }
    std::uint64_t RuntimeFieldPrograms() const { return runtimeFieldPrograms; }
    std::uint64_t Clamped() const { return clampedCases; }
    std::uint64_t Refusals() const { return refusals; }
    std::uint64_t ZeroLoads() const { return zeroLoads; }
    std::uint64_t Written() const { return written; }
    const std::vector<std::string>& Differences() const { return differences; }
    std::uint64_t DifferenceCount() const { return differenceCount; }

private:
    std::array<Outcome, SideCount> dispatchAll(const Descriptor& descriptor, std::uint32_t soffset) {
        const auto words = descriptor.Words();
        std::copy(words.begin(), words.end(), userData.begin());
        const auto aux = current->store ? RawDescriptor(guest.Address(SourceOffset), SourceBytes) : RawDescriptor(guest.Address(OutputOffset), OutputBytes);
        std::copy(aux.begin(), aux.end(), userData.begin() + 4);
        userData[SoffsetUserWord] = soffset;
        const auto groups = current->store ? StoreLaneGroups(descriptor, soffset) : std::vector<std::uint32_t>{AllLanes};
        std::array<Outcome, SideCount> outcomes;
        for (std::size_t index = 0; index < sides.size(); ++index) {
            const auto before = device.ComputePipelinesCreated();
            outcomes[index] = dispatch(index, groups);
            if (index == Runtime) runtimePipelines += device.ComputePipelinesCreated() - before;
        }
        return outcomes;
    }

    bool beyondBinding(const Descriptor& descriptor, std::uint32_t soffset, std::size_t word, std::uint32_t runtimeValue) const {
        const std::uint64_t bound = descriptor.stride != 0u ? std::uint64_t{descriptor.stride} * descriptor.records : descriptor.records;
        if (current->store) {
            if (std::uint64_t{word} * 4u + 4u <= bound) return false;
            for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
                for (std::uint32_t component = 0; component < 4u; ++component) {
                    if (ComponentByte(descriptor, soffset, lane, component) != std::uint64_t{word} * 4u) continue;
                    std::uint32_t stored = 0;
                    std::memcpy(&stored, guest.At(SourceOffset + (lane * 4u + component) * 4u), 4u);
                    if (runtimeValue == stored) return true;
                }
            }
            return false;
        }
        const auto byte = ComponentByte(descriptor, soffset, static_cast<std::uint32_t>(word / 4u), static_cast<std::uint32_t>(word % 4u));
        if (byte + 4u <= bound || byte + 4u > InputBytes) return false;
        std::uint32_t memoryWord = 0;
        std::memcpy(&memoryWord, guest.At(InputOffset + byte), 4u);
        return runtimeValue == memoryWord;
    }

    Outcome dispatch(std::size_t index, const std::vector<std::uint32_t>& groups) {
        auto& side = sides[index];
        Outcome outcome;
        const auto region = current->store ? guest.At(TargetOffset) : guest.At(OutputOffset);
        const auto bytes = current->store ? TargetBytes : OutputBytes;
        for (std::size_t word = 0; word < bytes / 4u; ++word) std::memcpy(region + word * 4u, &Fill, 4u);
        try {
            for (const auto group : groups) {
                userData[LaneMaskUserWord] = group;
                ShaderRecompiler::SrtRuntime runtime{};
                runtime.userData = userData;
                const auto capture = ShaderRecompiler::CaptureResources(side.request, runtime, *side.handle);
                const auto result = ShaderRecompiler::MaterializeShader(side.request, *capture, *side.handle);
                side.modules.insert(result->Identity());
                device.Dispatch(*result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(current->code.data()));
                device.WaitIdle();
            }
        } catch (const std::runtime_error& error) {
            outcome.failed = true;
            outcome.error = error.what();
        }
        outcome.bytes.assign(region, region + bytes);
        return outcome;
    }

    void note(const std::string& detail) {
        ++differenceCount;
        if (differences.size() < 64u) differences.push_back(detail);
    }

    AgcDriver::VulkanDevice& device;
    GuestBlock& guest;
    const NamedProgram* current = nullptr;
    std::array<ShaderRecompiler::MemoryRegion, 1> memory{};
    std::array<std::uint32_t, 10> userData{};
    std::array<Side, SideCount> sides;
    std::uint64_t runtimePipelines = 0;
    std::uint64_t cases = 0;
    std::uint64_t runtimeFieldPrograms = 0;
    std::uint64_t clampedCases = 0;
    std::uint64_t refusals = 0;
    std::uint64_t zeroLoads = 0;
    std::uint64_t written = 0;
    std::uint64_t differenceCount = 0;
    std::vector<std::string> differences;
};

struct Addressing {
    std::uint32_t stride;
    bool swizzle;
    std::uint32_t indexStride;
};

constexpr std::array<Addressing, 5> Addressings{{
    {0u, false, 0u},
    {12u, false, 0u},
    {16u, false, 0u},
    {16u, true, 0u},
    {12u, true, 1u},
}};

std::vector<std::uint32_t> RecordEdges(const Addressing& addressing, std::uint32_t soffset) {
    std::set<std::uint32_t> edges;
    for (std::uint32_t index = 0; index <= 9u; ++index) edges.insert(index);
    const auto indices = 8u << addressing.indexStride;
    std::array<std::uint32_t, 4> lowest{~0u, ~0u, ~0u, ~0u};
    std::array<std::uint32_t, 4> highest{};
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
        const auto index = lane >> 2u;
        for (std::uint32_t component = 0; component < 4u; ++component) {
            const auto offset = (lane & 3u) * 4u + component * 4u;
            const auto linear = index * addressing.stride + offset;
            const auto swizzled = ((index / indices) * addressing.stride + (offset & ~3u)) * indices + (index % indices) * 4u + (offset & 3u);
            const auto contiguous = ((index / indices) * addressing.stride + (lane & 3u) * 4u) * indices + (index % indices) * 4u + component * 4u;
            const std::array<std::uint32_t, 4> ends{offset + 4u, linear + 4u, swizzled + 4u, contiguous + 4u};
            for (std::size_t kind = 0; kind < ends.size(); ++kind) {
                lowest[kind] = std::min(lowest[kind], ends[kind]);
                highest[kind] = std::max(highest[kind], ends[kind]);
            }
        }
    }
    for (std::size_t kind = 0; kind < lowest.size(); ++kind) {
        for (const auto end : {lowest[kind], highest[kind], lowest[kind] + soffset, highest[kind] + soffset}) {
            edges.insert(end - 1u);
            edges.insert(end);
            edges.insert(end + 1u);
        }
    }
    edges.insert(soffset);
    edges.insert(soffset + 1u);
    return {edges.begin(), edges.end()};
}

void FormatMatrix(Differential& differential, const GuestBlock& guest, std::span<const NamedProgram> programs) {
    for (const auto& program : programs) {
        if (!program.formatted) continue;
        differential.Program(program);
        const auto rotations = program.store ? 2u : static_cast<std::uint32_t>(SelectorValues.size());
        for (std::uint32_t format = 1; format <= Formats; ++format) {
            for (std::uint32_t rotation = 0; rotation < rotations; ++rotation) {
                Descriptor descriptor;
                descriptor.base = guest.Address(program.store ? TargetOffset : InputOffset);
                descriptor.stride = 16u;
                descriptor.records = 6u;
                descriptor.format = format;
                descriptor.selectors = Selectors(rotation * (program.store ? 3u : 1u));
                differential.Run("format " + std::to_string(format), descriptor, 0u);
            }
        }
        differential.RequireSpecialized();
    }
}

void BoundsMatrix(Differential& differential, const GuestBlock& guest, std::span<const NamedProgram> programs) {
    for (const auto& program : programs) {
        if (program.code.data() == LoadFormatD16Xyzw.data() || program.code.data() == StoreFormatD16Xyzw.data()) continue;
        differential.Program(program);
        for (std::uint32_t outOfBounds = 0; outOfBounds < 4u; ++outOfBounds) {
            for (const auto& addressing : Addressings) {
                for (const auto soffset : {0u, 20u}) {
                    for (const auto records : RecordEdges(addressing, soffset)) {
                        Descriptor descriptor;
                        descriptor.base = guest.Address(program.store ? TargetOffset : InputOffset);
                        descriptor.stride = addressing.stride;
                        descriptor.swizzle = addressing.swizzle;
                        descriptor.indexStride = addressing.indexStride;
                        descriptor.records = records;
                        descriptor.format = program.formatted ? Formats : RawFormat;
                        descriptor.outOfBounds = outOfBounds;
                        differential.Run("OOB_SELECT " + std::to_string(outOfBounds) + (addressing.swizzle ? " swizzled" : " linear"), descriptor, soffset, Expect::EqualInsideBinding);
                    }
                }
            }
        }
        differential.RequireSpecialized();
    }
}

void NullMatrix(Differential& differential, const GuestBlock& guest, std::span<const NamedProgram> programs) {
    for (const auto& program : programs) {
        differential.Program(program);
        const auto base = guest.Address(program.store ? TargetOffset : InputOffset);
        const auto format = program.formatted ? Formats : RawFormat;
        std::vector<Descriptor> descriptors;
        descriptors.push_back(Descriptor{0u, 0u, false, 0u, 0u, 0u, 0u, 0u, 0u});
        descriptors.push_back(Descriptor{0u, 16u, false, 64u, 0xfacu, format, 0u, 0u, 0u});
        descriptors.push_back(Descriptor{0u, 0u, false, 1024u, 0xfacu, format, 0u, 3u, 0u});
        descriptors.push_back(Descriptor{base, 16u, false, 0u, 0xfacu, format, 0u, 0u, 0u});
        descriptors.push_back(Descriptor{base, 0u, false, 0u, 0xfacu, format, 0u, 3u, 0u});
        for (const auto& descriptor : descriptors) differential.Run("null or empty V#", descriptor, 0u);
        differential.Run("FORMAT 0", Descriptor{base, 16u, false, 64u, 0xfacu, 0u, 0u, 0u, 0u}, 0u, program.formatted && !program.store ? Expect::LoadsZero : Expect::Equal);
    }
}

void TypeMatrix(Differential& differential, const GuestBlock& guest, std::span<const NamedProgram> programs) {
    for (const auto& program : programs) {
        differential.Program(program);
        for (std::uint32_t type = 1; type < 4u; ++type) {
            Descriptor descriptor;
            descriptor.base = guest.Address(program.store ? TargetOffset : InputOffset);
            descriptor.stride = 16u;
            descriptor.records = 64u;
            descriptor.format = program.formatted ? Formats : RawFormat;
            descriptor.type = type;
            differential.Run("TYPE " + std::to_string(type), descriptor, 0u, type == 1u || (type == 3u && !program.store) ? Expect::BaselineRefuses : program.store ? Expect::Equal : Expect::Preserved);
        }
    }
}

void ReservedSelectorMatrix(Differential& differential, const GuestBlock& guest, std::span<const NamedProgram> programs) {
    for (const auto& program : programs) {
        if (!program.formatted || program.store) continue;
        differential.Program(program);
        for (const auto selector : {2u, 3u}) {
            Descriptor descriptor;
            descriptor.base = guest.Address(InputOffset);
            descriptor.stride = 16u;
            descriptor.records = 64u;
            descriptor.format = Formats;
            descriptor.selectors = (0xfacu & ~7u) | selector;
            differential.Run("dst_sel " + std::to_string(selector), descriptor, 0u, selector == 2u ? Expect::Equal : Expect::BaselineRefuses);
        }
    }
}

alignas(256) constexpr std::array<std::uint32_t, 7> VertexCode{0xbe822100u, 0x34020a84u, 0xe0781000u, 0x80010801u, 0xf80008cfu, 0x0b0a0908u, 0xbf810000u};

void VertexAttributeRefusal(AgcDriver::VulkanDevice& device, const GuestBlock& guest) {
    std::array<std::uint32_t, 12> userData{};
    userData[0] = 0x10000000u;
    userData[1] = 0x00000001u;
    const auto output = RawDescriptor(guest.Address(OutputOffset), OutputBytes);
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    ShaderRecompiler::ShaderVertexStageInfo info{};
    info.resourcesNum = 1;
    info.resources[0].fields = Descriptor{guest.Address(InputOffset), 16u, false, 4u, 0xfacu, Formats, 0u, 0u, 0u}.Words();
    info.resourcesDst[0] = {8, 4, 0, 0};
    info.fetchAttribReg = 8;
    info.fetchBufferReg = 10;
    info.fetchEmbedded = true;
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(VertexCode.data()), std::as_bytes(std::span(VertexCode))}}};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(VertexCode.data()), VertexCode, 0, {}},
        {64u, 0, userData, std::nullopt, std::nullopt, info, memory},
        device.Target(),
        {0, 0, 0, 64}
    };
    request.useCache = false;
    Require(ShaderRecompiler::Recompile(request).vertexAttributes.size() == 1u, "buffer descriptor differential: the vertex fetch did not become a vertex attribute");
    request.target.runtimeBufferDescriptors = true;
    try {
        static_cast<void>(ShaderRecompiler::Recompile(request));
    } catch (const std::runtime_error& error) {
        Require(std::string(error.what()).find("a vertex attribute is fetched through the host vertex input state") != std::string::npos, std::string("buffer descriptor differential: a vertex attribute was refused for another reason: ") + error.what());
        return;
    }
    throw std::runtime_error("buffer descriptor differential: run-time buffer descriptors accepted a program whose vertex attribute the host fetches through its V#");
}

}

int main(int argc, char** argv) {
    try {
        std::string only = argc > 1 ? argv[1] : "";
        std::span<const NamedProgram> programs(Programs);
        const auto named = std::ranges::find_if(Programs, [&only](const NamedProgram& program) { return only == program.name; });
        const bool oneProgram = named != Programs.end();
        if (oneProgram) {
            programs = std::span<const NamedProgram>(&*named, 1u);
            only.clear();
        }
        constexpr std::array<std::string_view, 6> sections{"formats", "bounds", "null", "type", "reserved", "vertex"};
        Require(only.empty() || std::ranges::find(sections, only) != sections.end(), "buffer descriptor differential: unknown section or program " + only);
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        device->WaitForPipelineJournalReplay();
        GuestBlock guest;
        std::uint32_t state = 0x2545f491u;
        const auto next = [&state] {
            state ^= state << 13u;
            state ^= state >> 17u;
            state ^= state << 5u;
            return state;
        };
        for (std::size_t word = 0; word < InputBytes / 4u; ++word) {
            const auto value = next();
            std::memcpy(guest.At(InputOffset + word * 4u), &value, 4u);
        }
        constexpr std::array<std::uint32_t, 8> specials{0x7fc00001u, 0xff800000u, 0x00000001u, 0x80000000u, 0x7c01fc00u, 0x80017fffu, 0x0001ffffu, 0x807f7f80u};
        std::memcpy(guest.At(InputOffset), specials.data(), sizeof(specials));
        for (std::size_t word = 0; word < SourceBytes / 4u; ++word) {
            const auto value = next();
            std::memcpy(guest.At(SourceOffset + word * 4u), &value, 4u);
        }
        std::memcpy(guest.At(SourceOffset), specials.data(), sizeof(specials));
        Differential differential(*device, guest);
        if (only.empty() || only == "formats") FormatMatrix(differential, guest, programs);
        if (only.empty() || only == "bounds") BoundsMatrix(differential, guest, programs);
        if (only.empty() || only == "null") NullMatrix(differential, guest, programs);
        if (only.empty() || only == "type") TypeMatrix(differential, guest, programs);
        if (only.empty() || only == "reserved") ReservedSelectorMatrix(differential, guest, programs);
        if ((only.empty() && !oneProgram) || only == "vertex") VertexAttributeRefusal(*device, guest);
        std::printf("buffer descriptor differential: %llu cases, %llu words written by the specialized side; against the specialized side, %llu comparisons clamped to the specialized binding, %llu refused by the specialized side and stopped at run time, %llu FORMAT 0 loads read zero on both sides; %llu program matrices whose specialized side reads V# dwords 1 and 3 at run time; %llu differ\n", static_cast<unsigned long long>(differential.Cases()), static_cast<unsigned long long>(differential.Written()), static_cast<unsigned long long>(differential.Clamped()), static_cast<unsigned long long>(differential.Refusals()), static_cast<unsigned long long>(differential.ZeroLoads()), static_cast<unsigned long long>(differential.RuntimeFieldPrograms()), static_cast<unsigned long long>(differential.DifferenceCount()));
        for (const auto& difference : differential.Differences()) std::printf("difference: %s\n", difference.c_str());
        return differential.DifferenceCount() == 0u ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
