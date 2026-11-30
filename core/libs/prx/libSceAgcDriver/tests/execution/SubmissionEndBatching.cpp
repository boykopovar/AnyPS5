#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <iostream>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;

alignas(256) constexpr std::array<std::uint32_t, 16> VertexCode{
    0x7e000d05u, 0x080200f4u, 0x10020300u, 0x100202f4u, 0x060202f3u, 0x060400f3u, 0x10040500u, 0x060404f3u,
    0x7e060280u, 0x7e0802f2u, 0xf80008cfu, 0x04030201u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 10> PixelCode{0xf4000100u, 0xfa000000u, 0xbf8cc07fu, 0x7e000204u, 0x06000002u, 0x7e020280u, 0xf800180fu, 0x00010100u, 0xbf810000u, 0xbf810000u};
alignas(256) std::array<float, 4> PixelConstant{};
alignas(256) std::array<std::byte, 1024> WarmColor{};
constexpr std::size_t BlockBytes = 65536;
constexpr std::size_t ColorOffset = 4096;
constexpr std::size_t ColorBytes = 8192;
constexpr std::uint32_t LinearAttrib3 = 0x9000000u;
constexpr std::uint32_t TiledAttrib3 = 0x9000000u | (5u << 14u);
constexpr std::uint32_t Submissions = 8;
constexpr std::uint32_t MiddleSubmission = 3;
constexpr std::uint32_t MiddleValue = 0x105u;
constexpr std::uint32_t LastValue = 0x1ffu;

struct Header {
    Shader shader{};
    ShaderUserData userData{};
};

alignas(8) Header VertexHeader{};
alignas(8) Header PixelHeader{};

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "submission end batching: cannot allocate the guest block");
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

    volatile std::uint32_t* Labels() { return reinterpret_cast<volatile std::uint32_t*>(block); }
    std::byte* Color() { return reinterpret_cast<std::byte*>(block + ColorOffset); }

private:
    std::uint8_t* block = nullptr;
};

void Registered(Header& header, const std::uint32_t* code, std::size_t bytes, std::uint8_t type) {
    header.shader.file_header = 0x34333231u;
    header.shader.version = 0x18u;
    header.shader.header_size = sizeof(Header);
    header.shader.shader_size = static_cast<std::uint32_t>(bytes);
    header.shader.code = code;
    header.shader.type = type;
    header.shader.user_data = &header.userData;
    AgcDriverRegisterShader_nid_postfix(&header.shader);
}

void Append(std::vector<std::uint32_t>& commands, std::uint32_t opcode, std::initializer_list<std::uint32_t> payload) {
    commands.push_back(0xc0000000u | (static_cast<std::uint32_t>(payload.size() - 1) << 16u) | (opcode << 8u));
    commands.insert(commands.end(), payload);
}

std::vector<std::uint32_t> Setup(const std::byte* colorMemory, std::uint32_t attrib3) {
    const auto color = reinterpret_cast<std::uintptr_t>(colorMemory);
    const auto vertex = reinterpret_cast<std::uintptr_t>(VertexCode.data());
    const auto pixel = reinterpret_cast<std::uintptr_t>(PixelCode.data());
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> context{
        {0x2d5, 0x2000},
        {0x1b6, 0}, {0x207, 0}, {0x200, 0}, {0x203, 0x800},
        {0x2dc, 0xaa00}, {0x2f8, 0}, {0x292, 2}, {0x293, 0},
        {0x80, 0}, {0x8d, 0}, {0x83, 0xffff}, {0x8c, 0xa},
        {0x2f9, 0x2d}, {0x313, 0x6000}, {0x30e, 0xffffffff}, {0x30f, 0xffffffff},
        {0x206, 0x43f}, {0x204, 0x80000}, {0x205, 0x240},
        {0x8e, 0xf}, {0x8f, 0xf}, {0x202, 0xcc0010},
        {0x1c4, 0}, {0x1c5, 9}, {0x1c3, 4}, {0x31c, 0x28028},
        {0x31b, 0}, {0x31d, 0}, {0x3b0, (63u << 14u) | 3u},
        {0x3b8, attrib3}, {0x1e0, 0},
        {0xc, 0}, {0xd, 0x40040},
        {0x81, 0x80000000}, {0x82, 0x40040},
        {0x90, 0x80000000}, {0x91, 0x40040},
        {0x94, 0x80000000}, {0x95, 0x40040},
        {0x318, static_cast<std::uint32_t>(color >> 8u)}, {0x390, static_cast<std::uint32_t>(color >> 40u)},
        {0x10f, std::bit_cast<std::uint32_t>(32.0f)}, {0x110, std::bit_cast<std::uint32_t>(32.0f)},
        {0x111, std::bit_cast<std::uint32_t>(-2.0f)}, {0x112, std::bit_cast<std::uint32_t>(2.0f)},
        {0x113, std::bit_cast<std::uint32_t>(1.0f)}, {0x114, 0},
        {0xb4, 0}, {0xb5, std::bit_cast<std::uint32_t>(1.0f)},
        {0x2fe, 0}, {0x302, 0}, {0x306, 0}, {0x30a, 0},
    };
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> shader{
        {0xc8, static_cast<std::uint32_t>(vertex >> 8u)}, {0xc9, static_cast<std::uint32_t>(vertex >> 40u)}, {0x8b, 0}, {0x8c, 0},
        {0x008, static_cast<std::uint32_t>(pixel >> 8u)}, {0x009, static_cast<std::uint32_t>(pixel >> 40u)}, {0x00b, 3u << 1u},
    };
    std::vector<std::uint32_t> commands;
    Append(commands, 0x79, {0x242, 4});
    for (const auto& [offset, value] : context) Append(commands, 0x69, {offset, value});
    for (const auto& [offset, value] : shader) Append(commands, 0x76, {offset, value});
    const auto table = reinterpret_cast<std::uintptr_t>(PixelConstant.data());
    Append(commands, 0x76, {0x00c, static_cast<std::uint32_t>(table)});
    Append(commands, 0x76, {0x00d, static_cast<std::uint32_t>(table >> 32u)});
    Append(commands, 0x76, {0x00e, std::bit_cast<std::uint32_t>(0.25f)});
    return commands;
}

void WriteLabel(std::vector<std::uint32_t>& commands, volatile std::uint32_t* label, std::uint32_t value) {
    const auto address = reinterpret_cast<std::uintptr_t>(label);
    commands.insert(commands.end(), {0xc0033700u, 0x00100200u, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), value});
}

void Submit(std::vector<std::uint32_t>& commands) {
    Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&packet) == 0, "a draw submission failed");
}

}

int main() {
    try {
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        using AgcDriver::DriverDetail::DrawPipeline;
        Registered(VertexHeader, VertexCode.data(), sizeof(VertexCode), 2);
        Registered(PixelHeader, PixelCode.data(), sizeof(PixelCode), 1);
        PixelConstant[0] = 0.25f;
        auto warm = Setup(WarmColor.data(), LinearAttrib3);
        Append(warm, 0x2d, {3, 2});
        Submit(warm);
        AgcDriverWaitIdle_nid_postfix();
        auto* recorder = AgcDriver::Graphics::Recorder::Active();
        Require(recorder != nullptr, "no recorder after the first draw");
        GuestBlock block;
        auto* labels = block.Labels();
        auto resident = Setup(block.Color(), TiledAttrib3);
        Append(resident, 0x2d, {3, 2});
        Submit(resident);
        AgcDriverWaitIdle_nid_postfix();
        std::size_t queued = 0;
        std::uint64_t before = 0;
        {
            std::unique_lock gpuLock(AgcDriver::GuestMemory::GpuMutex());
            before = recorder->Submissions();
            for (std::uint32_t index = 0; index < Submissions; ++index) {
                auto commands = Setup(block.Color(), TiledAttrib3);
                Append(commands, 0x2d, {3, 2});
                Append(commands, 0x2d, {3, 2});
                if (index == MiddleSubmission) WriteLabel(commands, &labels[0], MiddleValue);
                if (index + 1 == Submissions) WriteLabel(commands, &labels[1], LastValue);
                Submit(commands);
            }
            const auto settle = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
            while (std::chrono::steady_clock::now() < settle) {
                queued = std::max(queued, DrawPipeline::QueuedItems());
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }
        const auto released = std::chrono::steady_clock::now();
        const auto deadline = released + std::chrono::seconds(10);
        while (labels[1] != LastValue && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        const auto visibleUs = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - released).count();
        Require(labels[1] == LastValue, "the last submission's label never became visible to the CPU without a further driver call");
        Require(labels[0] == MiddleValue, "the middle submission's label is not visible after the last one");
        std::uint64_t submits = 0;
        {
            std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
            submits = recorder->Submissions() - before;
        }
        AgcDriverWaitIdle_nid_postfix();
        AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(block.Color()), ColorBytes);
        unsigned brightest = 0;
        for (const auto value : std::span<const std::byte>(block.Color(), ColorBytes)) brightest = std::max(brightest, static_cast<unsigned>(std::to_integer<std::uint8_t>(value)));
        Require(brightest + 2 >= 128 && brightest <= 130, "the batched draws wrote " + std::to_string(brightest) + ", expected 128");
        const bool committed = DrawPipeline::Committers() != 0;
        std::cout << "submission ends " << Submissions << ", recorder submits " << submits << ", committer queue peak " << queued << ", last label visible " << visibleUs << " us after release" << (committed ? "" : " (no draw committer)") << '\n';
        if (committed && queued > Submissions) Require(submits <= 3, "the committer submitted " + std::to_string(submits) + " batches for " + std::to_string(Submissions) + " queued submissions without labels in between");
        if (committed) {
            {
                std::unique_lock gpuLock(AgcDriver::GuestMemory::GpuMutex());
                for (std::uint32_t index = 0; index < 3; ++index) {
                    auto commands = Setup(block.Color(), TiledAttrib3);
                    Append(commands, 0x2d, {3, 2});
                    Submit(commands);
                }
                const auto settle = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
                while (std::chrono::steady_clock::now() < settle) std::this_thread::sleep_for(std::chrono::milliseconds(10));
                DrawPipeline::Queue0().Enqueue(DrawPipeline::CommitKind::Other, [] { std::this_thread::sleep_for(std::chrono::milliseconds(20)); }, {});
            }
            const auto drained = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while ((DrawPipeline::QueuedItems() != 0 || AgcDriver::Graphics::Recorder::RecordedWorkSinceSubmit() != 0) && std::chrono::steady_clock::now() < drained) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            Require(AgcDriver::Graphics::Recorder::RecordedWorkSinceSubmit() == 0, "draws recorded before a submission end that left the batch open for queued committer items stayed unsubmitted after the queue drained");
            Require(DrawPipeline::QueuedItems() == 0, "the committer queue did not drain behind the last submission end");
        }
        AgcDriverShutdown_nid_postfix();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
