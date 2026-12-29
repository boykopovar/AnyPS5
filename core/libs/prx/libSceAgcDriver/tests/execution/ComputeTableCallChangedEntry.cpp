#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/ShaderMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "Recompiler.hpp"
#include "SceShaders.hpp"
#include "VulkanTestDevice.hpp"
#include "tests/TemporaryFile.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace {

using AgcDriver::Graphics::Require;
using namespace AgcDriver::DriverDetail;

constexpr std::uint32_t Threads = 64;
constexpr std::uint32_t Untouched = 0xcafebabeu;
constexpr std::size_t BlockBytes = 65536;

alignas(256) constexpr std::array<std::uint32_t, 64> Caller{
    0x7e020280u, 0xf4080400u, 0xfa000000u, 0x8f148402u, 0xbf8cc07fu, 0xf4280208u, 0x28000000u, 0xbf8cc07fu,
    0xbe8e0308u, 0xbe8f0309u, 0xbf068103u, 0xbe8e210eu, 0x34040082u, 0xe0701000u, 0x80010102u, 0xbf810000u,
    0xbf9f0000u, 0x30306c73u, 0x00000040u, 0x00000008u};
alignas(256) constexpr std::array<std::uint32_t, 3> SelectSixteen{0x85159091u, 0x7e020215u, 0xbe80200eu};
alignas(256) constexpr std::array<std::uint32_t, 3> SelectThirtyTwo{0x8515a0a1u, 0x7e020215u, 0xbe80200eu};
alignas(256) constexpr std::array<std::uint32_t, 3> SelectEight{0x85159080u, 0x7e020215u, 0xbe80200eu};

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "changed table entry: cannot allocate the guest block");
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

    std::uint32_t* Table() { return reinterpret_cast<std::uint32_t*>(block); }
    std::uint32_t* Descriptors() { return reinterpret_cast<std::uint32_t*>(block + 256); }
    std::uint32_t* Output() { return reinterpret_cast<std::uint32_t*>(block + 1024); }

private:
    std::uint8_t* block = nullptr;
};

class StderrCapture {
public:
    StderrCapture() {
        std::fflush(stderr);
        file = TemporaryFile::Open();
        Require(file != nullptr, "cannot open a temporary file for stderr");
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
        char buffer[4096];
        for (std::size_t read = 0; (read = std::fread(buffer, 1, sizeof(buffer), file)) != 0;) text.append(buffer, read);
        std::fclose(file);
        std::fwrite(text.data(), 1, text.size(), stderr);
        return text;
    }

private:
    std::FILE* file = nullptr;
    int saved = -1;
};

std::string Run(AgcDriver::VulkanDevice& device, GuestBlock& guest, bool changeEntry, std::uint32_t& firstLane) {
    const auto first = reinterpret_cast<std::uintptr_t>(SelectSixteen.data());
    const auto second = reinterpret_cast<std::uintptr_t>(SelectThirtyTwo.data());
    auto* table = guest.Table();
    table[0] = static_cast<std::uint32_t>(first);
    table[1] = static_cast<std::uint32_t>(first >> 32u);
    table[2] = 0u;
    table[3] = 0u;
    table[4] = static_cast<std::uint32_t>(second);
    table[5] = static_cast<std::uint32_t>(second >> 32u);
    table[6] = 0u;
    table[7] = 0u;
    const auto tableAddress = reinterpret_cast<std::uintptr_t>(table);
    auto* descriptors = guest.Descriptors();
    const std::array<std::uint32_t, 4> descriptor{static_cast<std::uint32_t>(tableAddress), static_cast<std::uint32_t>((tableAddress >> 32u) & 0xffffu) | (16u << 16u), 2u, 0x31016facu};
    std::fill(descriptors, descriptors + 12, 0u);
    std::copy(descriptor.begin(), descriptor.end(), descriptors);
    std::copy(descriptor.begin(), descriptor.end(), descriptors + 8);
    auto* output = guest.Output();
    std::fill(output, output + Threads, Untouched);
    const auto descriptorAddress = reinterpret_cast<std::uintptr_t>(descriptors);
    const auto outputAddress = reinterpret_cast<std::uintptr_t>(output);
    const std::array<std::uint32_t, 8> users{static_cast<std::uint32_t>(descriptorAddress), static_cast<std::uint32_t>(descriptorAddress >> 32u), 0u, 0u,
        static_cast<std::uint32_t>(outputAddress), static_cast<std::uint32_t>((outputAddress >> 32u) & 0xffffu), static_cast<std::uint32_t>(Threads * sizeof(std::uint32_t)), 0x31016facu};
    auto shader = std::make_shared<ShaderSnapshot>(ShaderSnapshot{reinterpret_cast<std::uintptr_t>(Caller.data()), 0, 0, {Caller.begin(), Caller.end()}, {}});
    const std::array<ShaderRecompiler::MemoryRegion, 1> initial{{{shader->codeAddress, std::as_bytes(std::span(shader->code))}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1u, 1u}, 0u, {false, false, false}, false, 1u};
    ShaderRecompiler::RecompileRequest request{{ShaderRecompiler::ShaderStage::Compute, shader->codeAddress, shader->code, 0, {}}, {32u, 0u, std::span(users), compute, std::nullopt, std::nullopt, initial}, device.Target(), {0u, 0u, 0u, 128u}};
    request.useCache = false;
    auto memory = std::make_shared<AgcDriver::ShaderMemory>(request.context.memory);
    std::shared_ptr<const PreparedShaderState::UserDataLink> linking;
    auto invocation = InvocationFor(*shader, 0, request, false, &linking);
    const auto capture = CaptureInvocation(*memory, *shader, 0, request, invocation, &linking);
    Require(capture != nullptr && linking != nullptr && !linking->dependencies.empty(), "changed table entry: the table call was not linked");
    const auto result = invocation.Materialize(*capture);
    if (changeEntry) {
        const auto other = reinterpret_cast<std::uintptr_t>(SelectEight.data());
        table[0] = static_cast<std::uint32_t>(other);
        table[1] = static_cast<std::uint32_t>(other >> 32u);
    }
    StderrCapture log;
    std::string failure;
    try {
        device.Dispatch(*result, 1, 1, 1, {}, shader->codeAddress);
        device.WaitIdle();
    } catch (const std::exception& error) {
        failure = error.what();
    }
    firstLane = output[0];
    for (std::uint32_t lane = 1; lane < Threads; ++lane) Require(output[lane] == output[0], "changed table entry: the lanes disagree");
    return log.Finish() + failure;
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        GuestBlock guest;
        std::uint32_t lane = 0;
        const auto unchanged = Run(*device, guest, false, lane);
        Require(lane == 16u && unchanged.find("no linked callee") == std::string::npos, "changed table entry: an unchanged table did not run the first callee: " + unchanged);
        const auto changed = Run(*device, guest, true, lane);
        Require(changed.find("which no linked callee of that call matches") != std::string::npos, "changed table entry: a table entry changed after the capture did not report an unlinked call: " + changed);
        Require(lane == Untouched, "changed table entry: the lanes stored after the entry changed: " + std::to_string(lane));
        std::puts("changed table entry tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
