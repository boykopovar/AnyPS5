#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <initializer_list>
#include <iostream>
#include <mutex>
#include <stdexcept>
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
alignas(256) std::array<std::byte, 1024> ColorMemory{};
constexpr std::uint32_t Labels = 8;
constexpr std::uint32_t Seals = 3;
alignas(256) std::array<std::uint32_t, Labels> LabelMemory{};

struct Header {
    Shader shader{};
    ShaderUserData userData{};
};

alignas(8) Header VertexHeader{};
alignas(8) Header PixelHeader{};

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

std::vector<std::uint32_t> Setup() {
    const auto color = reinterpret_cast<std::uintptr_t>(ColorMemory.data());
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
        {0x3b8, 0x9000000}, {0x1e0, 0},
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

void WriteLabel(std::vector<std::uint32_t>& commands, std::uint32_t index, std::uint32_t value) {
    const auto address = reinterpret_cast<std::uintptr_t>(&LabelMemory[index]);
    commands.insert(commands.end(), {0xc0033700u, 0x00100200u, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), value});
}

void WaitLabel(std::vector<std::uint32_t>& commands, std::uint32_t index, std::uint32_t value) {
    const auto address = reinterpret_cast<std::uintptr_t>(&LabelMemory[index]);
    commands.insert(commands.end(), {0xc0053c00u, 0x13u, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), value, 0xffffffffu, 0x19u});
}

}

int main() {
    try {
        bool libraries = false;
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            libraries = device->GraphicsPipelineLibraries();
        }
        if (!libraries && std::getenv("APS5_NO_GPL") == nullptr) return VulkanTestSkipped;
        using AgcDriver::DriverDetail::DrawFinisher;
        const bool finisher = DrawFinisher::Enabled() && DrawFinisher::Overlap();
        Registered(VertexHeader, VertexCode.data(), sizeof(VertexCode), 2);
        Registered(PixelHeader, PixelCode.data(), sizeof(PixelCode), 1);
        PixelConstant[0] = 0.25f;
        static_cast<void>(DrawFinisher::DrainText());
        auto commands = Setup();
        for (std::uint32_t index = 0; index < Labels; ++index) {
            Append(commands, 0x2d, {3, 2});
            switch (index % Seals) {
                case 0: Append(commands, 0x46, {0x407}); break;
                case 1: Append(commands, 0x46, {0x410}); break;
                default: Append(commands, 0x58, {0x02007fc0, 0, 0, 0, 0, 10, 0x200}); break;
            }
            WriteLabel(commands, index, 0x100u + index);
            WaitLabel(commands, index, 0x100u + index);
        }
        Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
        Require(sceAgcDriverSubmitDcb(&packet) == 0, "the draw submission failed");
        AgcDriverWaitIdle_nid_postfix();
        const auto drains = DrawFinisher::DrainText();
        AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(LabelMemory.data()), sizeof(LabelMemory));
        AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(ColorMemory.data()), ColorMemory.size());
        for (std::uint32_t index = 0; index < Labels; ++index) {
            Require(LabelMemory[index] == 0x100u + index, "label " + std::to_string(index) + " is " + std::to_string(LabelMemory[index]) + " after the draw and the seal before it, expected " + std::to_string(0x100u + index));
        }
        unsigned brightest = 0;
        for (const auto value : ColorMemory) brightest = std::max(brightest, static_cast<unsigned>(std::to_integer<std::uint8_t>(value)));
        Require(brightest + 2 >= 128 && brightest <= 130, "the draws before the seals wrote " + std::to_string(brightest) + ", expected 128");
        if (finisher) Require(drains.find(" commit 0/") != std::string::npos, "a write-only seal after a draw handed to the finisher made the worker wait for the finisher:" + drains);
        if (finisher) Require(drains.find(" 0x46 x") == std::string::npos && drains.find(" 0x58 x") == std::string::npos, "a seal packet drained the finisher before it ran:" + drains);
        {
            auto& rob = DrawFinisher::Get();
            std::atomic<bool> slotACommitted{false};
            std::atomic<bool> slotBSawA{false};
            std::mutex orderMutex;
            std::vector<int> order;
            DrawFinisher::Pending heldA{};
            heldA.unknown = false;
            DrawFinisher::Pending heldB{};
            heldB.unknown = false;
            rob.EnqueueParallel([&] {
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
                DrawFinisher::DeferCommit([&] {
                    std::lock_guard lock(orderMutex);
                    order.push_back(1);
                    slotACommitted.store(true, std::memory_order_release);
                });
            }, heldA);
            rob.EnqueueParallel([&] {
                DrawFinisher::WaitTurn();
                slotBSawA.store(slotACommitted.load(std::memory_order_acquire), std::memory_order_release);
                std::lock_guard lock(orderMutex);
                order.push_back(2);
            }, heldB);
            rob.Drain();
            Require(slotBSawA.load(std::memory_order_acquire), "WaitTurn returned before the earlier ROB slot retired");
            Require(order.size() == 2u && order[0] == 1 && order[1] == 2, "ROB WaitTurn did not preserve sequence order");
            std::atomic<bool> ranBeforeThrow{false};
            std::atomic<bool> ranAfterThrow{false};
            DrawFinisher::Pending held0{};
            held0.unknown = false;
            DrawFinisher::Pending held1{};
            held1.unknown = false;
            DrawFinisher::Pending held2{};
            held2.unknown = false;
            rob.EnqueueParallel([&] {
                ranBeforeThrow.store(true, std::memory_order_release);
            }, held0);
            rob.EnqueueParallel([&] {
                throw std::runtime_error("finisher rob injected slot failure");
            }, held1);
            rob.EnqueueParallel([&] {
                ranAfterThrow.store(true, std::memory_order_release);
            }, held2);
            bool caught = false;
            try {
                rob.Drain();
            } catch (const std::runtime_error& error) {
                caught = std::string(error.what()).find("finisher rob injected slot failure") != std::string::npos;
            }
            Require(caught, "throwing ROB slot did not propagate its exception on Drain");
            Require(ranBeforeThrow.load(std::memory_order_acquire), "slot before throwing ROB slot did not run");
            static_cast<void>(ranAfterThrow.load(std::memory_order_acquire));
            std::atomic<bool> recovered{false};
            rob.Enqueue([&] {
                recovered.store(true, std::memory_order_release);
            });
            rob.Drain();
            Require(recovered.load(std::memory_order_acquire), "DrawFinisher did not recover after a throwing slot");
        }
        AgcDriverShutdown_nid_postfix();
        std::cout << "seals after finisher draws " << (finisher ? "queued through the finisher" : "run in order") << "\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
