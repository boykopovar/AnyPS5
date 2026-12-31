#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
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
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Record = 16;
constexpr std::uint32_t Forms = 4;
constexpr std::size_t BlockBytes = 65536;
constexpr std::uint64_t NodeBytes = 64;
constexpr std::uint32_t LastNode = 6;
constexpr std::uint32_t Invalid = 0xffffffffu;
constexpr std::uint32_t BoxSort = 0x80000000u;
constexpr std::uint32_t BvhType = 8;
constexpr std::uint32_t TriangleId = 0x00abc123u;
constexpr std::array<std::uint32_t, 4> Box32Children{0x1000u, 0x1001u, 0x1002u, 0x1003u};
constexpr std::array<std::uint32_t, 4> Box16Children{0x2000u, 0x2001u, 0x2002u, 0x2003u};
constexpr std::array<std::uint32_t, 4> PastEndChildren{0x3000u, 0x3001u, 0x3002u, 0x3003u};
constexpr std::array<const char*, Forms> FormNames{"image_bvh64_intersect_ray", "image_bvh_intersect_ray", "image_bvh64_intersect_ray a16", "image_bvh_intersect_ray a16"};

alignas(256) std::array<std::uint32_t, Threads * Record> Input{};
alignas(256) std::array<std::uint32_t, Threads * Record> Output{};

constexpr std::array<std::uint32_t, 82> MakeCode() {
    std::array<std::uint32_t, 82> code{};
    std::size_t at = 0;
    code[at++] = 0x34020086u;
    for (std::uint32_t dword = 0; dword < Record; ++dword) {
        code[at++] = 0xe0301000u | (dword * 4u);
        code[at++] = 0x80000001u | ((4u + dword) << 8u);
    }
    code[at++] = 0xbf8c3f70u;
    code[at++] = 0xf19c9f01u;
    code[at++] = 0x00031405u;
    code[at++] = 0xf1989f07u;
    code[at++] = 0x00021804u;
    code[at++] = 0x0a090807u;
    code[at++] = 0x0e0d0c0bu;
    code[at++] = 0x0000100fu;
    code[at++] = 0xf19c9f05u;
    code[at++] = 0x40031c05u;
    code[at++] = 0x09080706u;
    code[at++] = 0x1312110au;
    code[at++] = 0xf1989f05u;
    code[at++] = 0x40022004u;
    code[at++] = 0x0a090807u;
    code[at++] = 0x00131211u;
    for (std::uint32_t dword = 0; dword < Record; ++dword) {
        code[at++] = 0xe0701000u | (dword * 4u);
        code[at++] = 0x80010001u | ((20u + dword) << 8u);
    }
    code[at++] = 0xbf810000u;
    return code;
}

alignas(256) constexpr std::array<std::uint32_t, 82> Code = MakeCode();

alignas(256) constexpr std::array<std::uint32_t, 83> FaultCode = [] {
    std::array<std::uint32_t, 83> code{};
    std::copy_n(Code.begin(), 49, code.begin());
    code[49] = 0xbf8a0000u;
    std::copy(Code.begin() + 49, Code.end(), code.begin() + 50);
    return code;
}();

struct Ray {
    float extent;
    std::array<float, 3> origin;
    std::array<float, 3> direction;
    std::array<float, 3> inverse;
};

struct Case {
    std::uint32_t node;
    Ray ray;
    std::array<std::uint32_t, 4> expected;
    std::array<std::uint32_t, 4> barycentric;
};

constexpr float Infinity = std::numeric_limits<float>::infinity();
constexpr std::array<float, 3> Diagonal{0.25f, 0.5f, 1.0f};
constexpr std::array<float, 3> DiagonalInverse{4.0f, 2.0f, 1.0f};
constexpr Ray Long{100.0f, {0.0f, 0.0f, 0.0f}, Diagonal, DiagonalInverse};
constexpr Ray Short{2.0f, {0.0f, 0.0f, 0.0f}, Diagonal, DiagonalInverse};
constexpr Ray Forward{100.0f, {0.25f, 0.25f, 0.0f}, {0.0f, 0.0f, 1.0f}, {Infinity, Infinity, 1.0f}};

constexpr std::uint32_t Pointer(std::uint32_t node, std::uint32_t type) {
    return (node << 3u) | type;
}

constexpr std::array<std::uint32_t, 4> Missed{Invalid, Invalid, Invalid, Invalid};
constexpr std::array<std::uint32_t, 4> PastEndTriangle{0x7f800000u, 0x3f800000u, Invalid, 0u};
constexpr std::array<std::uint32_t, 4> PastEndBarycentrics{0x7f800000u, 0x3f800000u, 0u, 0u};

constexpr std::array<Case, 16> Cases{{
    {Pointer(2, 5), Long, {Box32Children[2], Box32Children[0], Invalid, Invalid}, {Box32Children[2], Box32Children[0], Invalid, Invalid}},
    {Pointer(4, 4), Long, {Box16Children[2], Box16Children[0], Invalid, Invalid}, {Box16Children[2], Box16Children[0], Invalid, Invalid}},
    {Pointer(1, 0), Forward, {0xc0a00000u, 0xbf800000u, TriangleId, 1u}, {0xc0a00000u, 0xbf800000u, 0xbf000000u, 0xbf000000u}},
    {Pointer(1, 1), Forward, {0x7f800000u, 0x3f800000u, TriangleId + 1u, 0u}, {0xff800000u, 0xbf800000u, 0x3f000000u, 0xbf400000u}},
    {Pointer(1, 7), Long, Missed, Missed},
    {Pointer(6, 5), Long, Missed, Missed},
    {Pointer(7, 0), Forward, PastEndTriangle, PastEndBarycentrics},
    {Pointer(2, 5), Short, {Box32Children[2], Invalid, Invalid, Invalid}, {Box32Children[2], Invalid, Invalid, Invalid}},
    {Pointer(1, 2), Forward, {0x7f800000u, 0x3f800000u, TriangleId + 2u, 0u}, {0x7f800000u, 0x3f800000u, 0x3fc00000u, 0x3f400000u}},
    {Pointer(1, 3), Forward, {0x41200000u, 0x40000000u, TriangleId + 3u, 1u}, {0x41200000u, 0x40000000u, 0x3f000000u, 0x3f000000u}},
    {Pointer(7, 1), Forward, PastEndTriangle, PastEndBarycentrics},
    {Pointer(7, 3), Long, PastEndTriangle, PastEndBarycentrics},
    {Pointer(0x100000, 2), Forward, PastEndTriangle, PastEndBarycentrics},
    {Pointer(7, 4), Long, Missed, Missed},
    {Pointer(7, 5), Long, Missed, Missed},
    {Pointer(7, 6), Long, Missed, Missed},
}};

constexpr std::array<std::array<float, 6>, 4> Boxes{{
    {1.0f, 2.0f, 4.0f, 2.0f, 4.0f, 8.0f},
    {10.0f, 0.0f, 0.0f, 11.0f, 1.0f, 1.0f},
    {0.25f, 0.5f, 1.0f, 0.5f, 1.0f, 2.0f},
    {-2.0f, -4.0f, -8.0f, -1.0f, -2.0f, -4.0f},
}};

constexpr std::array<float, 15> TriangleVertices{0.0f, 0.0f, 5.0f, 1.0f, 0.0f, 5.0f, 0.0f, 1.0f, 5.0f, 1.0f, 1.0f, 5.0f, 2.0f, 0.0f, 5.0f};

std::uint32_t Bits(float value) {
    return std::bit_cast<std::uint32_t>(value);
}

std::uint32_t Half(float value) {
    const auto bits = Bits(value);
    const auto sign = (bits >> 16u) & 0x8000u;
    const auto exponent = (bits >> 23u) & 0xffu;
    const auto mantissa = bits & 0x7fffffu;
    if (exponent == 0u && mantissa == 0u) return sign;
    if (exponent == 0xffu && mantissa == 0u) return sign | 0x7c00u;
    Require(exponent >= 113u && exponent <= 142u && (mantissa & 0x1fffu) == 0u, "bvh64 intersect ray: a test value is not a float16");
    return sign | ((exponent - 112u) << 10u) | (mantissa >> 13u);
}

class GuestBlock {
public:
    explicit GuestBlock(bool writable = false) {
        constexpr std::uintptr_t hint = std::uintptr_t{1} << 40u;
#ifdef _WIN32
        for (std::uintptr_t attempt = 0; block == nullptr && attempt < 16u; ++attempt) {
            block = static_cast<std::uint8_t*>(VirtualAlloc(reinterpret_cast<void*>(hint + (attempt << 32u)), BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        }
        if (block == nullptr) block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        void* mapped = mmap(reinterpret_cast<void*>(hint), BlockBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        block = mapped == MAP_FAILED ? nullptr : static_cast<std::uint8_t*>(mapped);
#endif
        Require(block != nullptr, "bvh64 intersect ray: cannot allocate the guest block");
        std::memset(block, 0, BlockBytes);
        GuestAllocations::Mutation().Add(block, BlockBytes, true, writable, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        VirtualFree(block, 0, MEM_RELEASE);
#else
        munmap(block, BlockBytes);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint64_t Address() const { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(block)); }
    std::uint8_t* Data() const { return block; }

    void Write(std::uint32_t node, std::uint32_t dword, std::uint32_t value) {
        std::memcpy(block + node * NodeBytes + dword * 4u, &value, sizeof(value));
    }

private:
    std::uint8_t* block = nullptr;
};

void WriteBox32(GuestBlock& guest, std::uint32_t node, const std::array<std::uint32_t, 4>& children) {
    for (std::uint32_t child = 0; child < 4u; ++child) {
        guest.Write(node, child, children[child]);
        for (std::uint32_t index = 0; index < 6u; ++index) guest.Write(node, 4u + child * 6u + index, Bits(Boxes[child][index]));
    }
}

void WriteBox16(GuestBlock& guest, std::uint32_t node, const std::array<std::uint32_t, 4>& children) {
    for (std::uint32_t child = 0; child < 4u; ++child) {
        guest.Write(node, child, children[child]);
        for (std::uint32_t index = 0; index < 6u; index += 2u) {
            const auto position = child * 6u + index;
            guest.Write(node, 4u + position / 2u, Half(Boxes[child][index]) | (Half(Boxes[child][index + 1u]) << 16u));
        }
    }
}

void WriteTriangles(GuestBlock& guest, std::uint32_t node) {
    for (std::uint32_t index = 0; index < TriangleVertices.size(); ++index) guest.Write(node, index, Bits(TriangleVertices[index]));
    guest.Write(node, 15u, TriangleId);
}

void FillNodes(GuestBlock& guest) {
    WriteTriangles(guest, 1u);
    WriteBox32(guest, 2u, Box32Children);
    WriteBox16(guest, 4u, Box16Children);
    WriteBox32(guest, 6u, PastEndChildren);
    WriteTriangles(guest, 7u);
}

void FillInput(std::uint64_t nodeBias, bool trianglesOnly = false) {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto& test = trianglesOnly ? Cases[2] : Cases[tid % Cases.size()];
        const auto& ray = test.ray;
        const std::uint64_t node64 = nodeBias + test.node;
        auto* words = &Input[tid * Record];
        words[0] = test.node;
        words[1] = static_cast<std::uint32_t>(node64);
        words[2] = static_cast<std::uint32_t>(node64 >> 32u);
        words[3] = Bits(ray.extent);
        for (std::uint32_t axis = 0; axis < 3u; ++axis) {
            words[4u + axis] = Bits(ray.origin[axis]);
            words[7u + axis] = Bits(ray.direction[axis]);
            words[10u + axis] = Bits(ray.inverse[axis]);
        }
        words[13] = Half(ray.direction[0]) | (Half(ray.direction[1]) << 16u);
        words[14] = Half(ray.direction[2]) | (Half(ray.inverse[0]) << 16u);
        words[15] = Half(ray.inverse[1]) | (Half(ray.inverse[2]) << 16u);
    }
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::array<std::uint32_t, 4> BvhDescriptor(std::uint64_t base, std::uint64_t lastNode, bool barycentric, std::uint32_t type) {
    return {static_cast<std::uint32_t>(base >> 8u), static_cast<std::uint32_t>((base >> 40u) & 0xffu) | BoxSort, static_cast<std::uint32_t>(lastNode), static_cast<std::uint32_t>((lastNode >> 32u) & 0x3ffu) | (barycentric ? 1u << 24u : 0u) | (type << 28u)};
}

void Run(AgcDriver::VulkanDevice& device, std::uint64_t address, bool addressInPointer, bool barycentric, std::uint32_t type) {
    FillInput(addressInPointer ? address >> 3u : 0u);
    Output.fill(0xdeadbeefu);
    std::vector<std::uint32_t> userData(16, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size() * 4u));
    const auto narrow = BvhDescriptor(address, LastNode, barycentric, type);
    const auto wide = addressInPointer ? BvhDescriptor(0u, address / NodeBytes + LastNode, barycentric, type) : narrow;
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    std::copy(narrow.begin(), narrow.end(), userData.begin() + 8);
    std::copy(wide.begin(), wide.end(), userData.begin() + 12);
    const std::span<const std::uint32_t> code(Code);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

class StderrCapture {
public:
    StderrCapture() {
        std::fflush(stderr);
        file = TemporaryFile::Open();
        Require(file != nullptr, "bvh64 intersect ray: cannot capture the fault report");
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

bool RunFault(AgcDriver::VulkanDevice& device, GuestBlock& guest, std::uint32_t waveSize, const ShaderRecompiler::SpirvTarget& target, const std::string& name) {
    GuestBlock output(true);
    auto* results = reinterpret_cast<std::uint32_t*>(output.Data());
    std::fill_n(results, Threads * Record, 0xdeadbeefu);
    if (AgcDriver::Graphics::HostImportFor(device.graphicsContext(), output.Address(), Threads * Record * 4u) == nullptr) {
        std::printf("skipped, %s: the fault control needs the output block host-imported in place, copied backing skips the faulted write-back\n", name.c_str());
        return false;
    }
    const auto fault = std::max(guest.Address(), output.Address()) + BlockBytes;
    Require(!GuestAllocations::Mutation().Overlaps(reinterpret_cast<const void*>(fault), NodeBytes * (LastNode + 2u)), "bvh64 intersect ray: the fault node is registered");
    FillInput(fault >> 3u, true);
    std::vector<std::uint32_t> userData(16, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u));
    const auto outputDescriptor = BufferDescriptor(results, static_cast<std::uint32_t>(Threads * Record * 4u));
    const auto narrow = BvhDescriptor(fault, LastNode, false, BvhType);
    const auto wide = BvhDescriptor(0u, fault / NodeBytes + LastNode, false, BvhType);
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(outputDescriptor.begin(), outputDescriptor.end(), userData.begin() + 4);
    std::copy(narrow.begin(), narrow.end(), userData.begin() + 8);
    std::copy(wide.begin(), wide.end(), userData.begin() + 12);
    const std::span<const std::uint32_t> code(FaultCode);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {waveSize, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    Require(std::ranges::any_of(result.bindings, [](const auto& binding) { return binding.role == ShaderRecompiler::DescriptorRole::BdaPagetable; }), "bvh64 intersect ray: the fault control has no BDA table");
    std::string failure;
    StderrCapture log;
    try {
        device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
        device.WaitIdle();
    } catch (const std::exception& error) {
        failure = error.what();
    }
    const auto deferred = log.Finish();
    if (failure.empty()) failure = deferred;
    Require(failure.find("BDA access failed:") != std::string::npos && failure.find("reason=1") != std::string::npos, "bvh64 intersect ray: no unmapped node fault report: " + failure);
    std::uint32_t changed = 0u;
    for (std::size_t index = 0; index < Threads * Record; ++index) changed += results[index] != 0xdeadbeefu;
    std::printf("BVH fault mask %s changed=%u\n", name.c_str(), changed);
    return changed != 0u;
}

void Check(bool addressInPointer, bool barycentric, std::uint32_t type) {
    const std::string mode = std::string(addressInPointer ? "address in the node pointer" : "base in the descriptor") + (barycentric ? ", barycentrics" : ", triangle ids") + ", descriptor type " + std::to_string(type);
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto& test = Cases[tid % Cases.size()];
        const auto expected = type < BvhType ? std::array<std::uint32_t, 4>{} : barycentric ? test.barycentric : test.expected;
        for (std::uint32_t form = 0; form < Forms; ++form) {
            for (std::uint32_t dword = 0; dword < 4u; ++dword) {
                const auto actual = Output[tid * Record + form * 4u + dword];
                Require(actual == expected[dword], std::string(FormNames[form]) + ", " + mode + ": thread " + std::to_string(tid) + " dword " + std::to_string(dword) + " is " + std::to_string(actual) + ", expected " + std::to_string(expected[dword]));
            }
        }
    }
}

}

int main() {
    try {
        if (ShaderRecompiler::RayTracingStrict() || ShaderRecompiler::RayTracingMiss()) {
            std::puts("skipped, APS5_RAYTRACING replaces the node test");
            return VulkanTestSkipped;
        }
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        GuestBlock guest;
        Require((guest.Address() >> 35u) != 0u, "bvh64 intersect ray: the guest block is not above 32 GiB, the node pointer would fit 32 bits");
        FillNodes(guest);
        for (const bool barycentric : {false, true}) {
            for (const bool addressInPointer : {true, false}) {
                for (const std::uint32_t type : {8u, 15u, 7u, 0u}) {
                    Run(*device, guest.Address(), addressInPointer, barycentric, type);
                    Check(addressInPointer, barycentric, type);
                }
            }
        }
        Run(*device, 0u, false, false, 0u);
        Check(false, false, 0u);
        const auto unmapped = guest.Address() + BlockBytes;
        Require(!GuestAllocations::Mutation().Overlaps(reinterpret_cast<const void*>(unmapped), NodeBytes * (LastNode + 2u)), "bvh64 intersect ray: the unmapped nodes are registered");
        for (const bool addressInPointer : {true, false}) {
            Run(*device, unmapped, addressInPointer, false, 0u);
            Check(addressInPointer, false, 0u);
        }
        const auto native = device->Target();
        const auto split = device->ComputeTarget(32);
        std::uint32_t faultingWrites = 0u;
        faultingWrites += RunFault(*device, guest, 32, native, "wave32") ? 1u : 0u;
        faultingWrites += RunFault(*device, guest, 64, native, "wave64") ? 1u : 0u;
        if (split.subgroupSize != native.subgroupSize) faultingWrites += RunFault(*device, guest, 64, split, "wave64-split") ? 1u : 0u;
        Require(faultingWrites == 0u, "bvh64 intersect ray: " + std::to_string(faultingWrites) + " faulting programs still stored results");
        std::puts("bvh64 intersect ray tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
