#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Recompiler.hpp"
#include "BatchHold.hpp"
#include "VulkanTestDevice.hpp"
#include "../WatchedBlock.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace AgcDriver::DriverDetail {

struct DriverTestAccess {
    static void UseDevice(std::shared_ptr<VulkanDevice> device) {
        Driver::Get().device = std::move(device);
    }

    static void CommitIndexedDraw(const std::shared_ptr<VulkanDevice>& device, const Graphics::State& state, const Pm4::DrawParameters& draw, std::span<const Graphics::CompiledShader> shaders) {
        Driver::Get().commitDraw(device, 0, state, draw, shaders, {}, {}, {}, 0, {}, {}, 0, nullptr, std::nullopt, true);
    }
};

}

namespace {

using AgcDriver::DriverDetail::DrawPipeline;
using AgcDriver::DriverDetail::DriverTestAccess;
using AgcDriver::GuestMemory::GpuMutex;

using AgcDriver::Graphics::IndexBehindWriter;
using AgcDriver::Graphics::Require;
using AgcDriver::Graphics::RuntimeSwitch;
using ShaderRecompiler::ShaderStage;
namespace RuntimeSwitches = AgcDriver::Graphics::RuntimeSwitches;

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 32;
constexpr std::uint32_t Records = 16;
constexpr std::uint32_t Stride = 32;
constexpr std::uint32_t Format = 77;
constexpr auto FormatBytes = static_cast<std::uint32_t>(4u * sizeof(float));
constexpr std::uint32_t Unwritten = 0xdeadbeefu;
constexpr std::size_t BlockBytes = 65536;
constexpr std::size_t IndexOffset = 4096;
constexpr std::uint32_t DrawnIndices = 6;

alignas(256) std::array<std::byte, Width * Height * 4> Pixels{};
alignas(256) std::array<std::uint32_t, Records * 4u> Output{};
alignas(256) std::array<std::array<float, Stride / 4u>, Records> Elements{};

alignas(256) constexpr std::array<std::uint32_t, 7> VertexCode{
    0xbe822100, 0x34020a84, 0xe0781000, 0x80010801, 0xf80008cf, 0x0b0a0908, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 4> PixelCode{
    0x7e0e02f2, 0xf800180f, 0x07070707, 0xbf810000,
};

constexpr std::array<std::uint16_t, 8> StaleIndices{0, 1, 2, 0, 2, 1, 0, 1};
constexpr std::array<std::uint16_t, 8> GpuIndices{0, 9, 15, 3, 12, 7, 0, 9};

std::array<std::uint32_t, 4> Pattern(const std::array<std::uint16_t, 8>& indices) {
    std::array<std::uint32_t, 4> pattern{};
    std::memcpy(pattern.data(), indices.data(), sizeof(pattern));
    return pattern;
}

std::array<std::uint32_t, 4> VertexBufferDescriptor(std::uint32_t select, std::uint32_t records) {
    const auto address = reinterpret_cast<std::uintptr_t>(Elements.front().data());
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (Stride << 16u), records, (0x0104dfacu & ~0x7ffffu) | (Format << 12u) | 0xfacu | (select << 28u)};
}

std::array<std::uint32_t, 4> OutputDescriptor() {
    const auto address = reinterpret_cast<std::uintptr_t>(Output.data());
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), static_cast<std::uint32_t>(sizeof(Output)), 0x31016facu};
}

struct Program {
    ShaderRecompiler::RecompileResult vertex;
    ShaderRecompiler::RecompileResult pixel;
    std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{};
};

std::unique_ptr<Program> Compile(AgcDriver::VulkanDevice& device, std::uint32_t select, std::uint32_t records) {
    std::vector<std::uint32_t> userData(12, 0u);
    userData[0] = 0x10000000u;
    userData[1] = 0x00000001u;
    const auto output = OutputDescriptor();
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    ShaderRecompiler::ShaderVertexStageInfo info{};
    info.resourcesNum = 1;
    info.resources[0].fields = VertexBufferDescriptor(select, records);
    info.resourcesDst[0] = {8, 4, 0, 0};
    info.fetchAttribReg = 8;
    info.fetchBufferReg = 10;
    info.fetchEmbedded = true;
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(VertexCode.data()), std::as_bytes(std::span(VertexCode))}}};
    ShaderRecompiler::RecompileRequest vertexRequest{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(VertexCode.data()), VertexCode, 0, {}},
        {64u, 0, userData, std::nullopt, std::nullopt, info, vertexMemory},
        device.Target(),
        {0, 0, 0, 64}
    };
    vertexRequest.useCache = false;
    auto program = std::make_unique<Program>();
    program->vertex = ShaderRecompiler::Recompile(vertexRequest);
    Require(program->vertex.vertexAttributes.size() == 1u, "the vertex fetch did not become a fixed vertex attribute");
    const auto vertexPush = static_cast<std::uint32_t>(program->vertex.pushConstants.size());
    ShaderRecompiler::ShaderPixelStageInfo pixel{};
    pixel.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionX) | ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionY);
    pixel.posX = true;
    pixel.posY = true;
    pixel.targetOutputMode[0] = 9;
    pixel.targetExportMapping.fill(0xe4u);
    const std::vector<std::uint32_t> pixelUserData(8, 0u);
    const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{reinterpret_cast<std::uintptr_t>(PixelCode.data()), std::as_bytes(std::span(PixelCode))}}};
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(PixelCode.data()), PixelCode, 0, {}},
        {64u, 0, pixelUserData, std::nullopt, pixel, std::nullopt, pixelMemory},
        device.Target(),
        PixelPushLayout(vertexPush, device.Target())
    };
    fragment.useCache = false;
    program->pixel = ShaderRecompiler::Recompile(fragment);
    program->shaders = {{{ShaderStage::Vertex, &program->vertex, 0}, {ShaderStage::Fragment, &program->pixel, PixelPushOffset(vertexPush, device.Target())}}};
    return program;
}

AgcDriver::Graphics::State DrawState() {
    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, 64u, 64u, std::nullopt, std::nullopt};
    state.color = {reinterpret_cast<std::uintptr_t>(Pixels.data()), {Width, Height}, VK_FORMAT_R8G8B8A8_UNORM, Pixels.size(), 0xe4u};
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.renderExtent = {Width, Height};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(Height), static_cast<float>(Width), -static_cast<float>(Height), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {Width, Height}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    return state;
}

std::array<std::uint32_t, Records * 4u> Expected() {
    std::array<std::uint32_t, Records * 4u> expected{};
    expected.fill(Unwritten);
    for (std::uint32_t i = 0; i < DrawnIndices; ++i) {
        const auto vertex = GpuIndices[i];
        for (std::uint32_t component = 0; component < 4u; ++component) expected[vertex * 4u + component] = std::bit_cast<std::uint32_t>(Elements[vertex][component]);
    }
    return expected;
}

void CommitBehindHeldIndexWriter(const std::shared_ptr<AgcDriver::VulkanDevice>& device, const AgcDriver::Graphics::State& state, const AgcDriver::Pm4::DrawParameters& draw, const Program& program, std::span<const std::uint32_t, 4> pattern) {
    const auto context = device->graphicsContext();
    auto& recorder = *context.recorder;
    BatchHold hold(context.device);
    DriverTestAccess::UseDevice(device);
    struct ResetDevice {
        ~ResetDevice() { DriverTestAccess::UseDevice({}); }
    } resetDevice;
    std::uint64_t initialSubmissions;
    {
        std::lock_guard gpu(GpuMutex());
        Require(device->FillBuffer(draw.indexAddress, sizeof(GpuIndices), pattern), "the index producer was not recorded on the GPU");
        Require(device->OpenWriteOverlaps(draw.indexAddress, sizeof(GpuIndices)), "the index producer was not pending in the open batch");
        initialSubmissions = recorder.Submissions();
        hold.Arm(recorder);
    }

    auto& pipeline = DrawPipeline::Queue0();
    pipeline.Enqueue(DrawPipeline::CommitKind::Draw, [&] {
        DriverTestAccess::CommitIndexedDraw(device, state, draw, program.shaders);
    }, {}, 0, {}, {{draw.indexAddress, draw.indexAddress + sizeof(GpuIndices)}}, true);

    bool acquiredDuringWait = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < deadline) {
        {
            std::unique_lock gpu(GpuMutex(), std::try_to_lock);
            if (gpu && recorder.Submissions() > initialSubmissions && recorder.SubmitHeld()) {
                acquiredDuringWait = true;
                break;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const auto release = hold.Release();
    pipeline.Drain(DrawPipeline::DrainReason::Packet);
    device->WaitIdle();
    Require(release == VK_SUCCESS, "could not release the held index producer");
    Require(acquiredDuringWait, "the draw committer held the GPU mutex while the index producer was blocked");
    Require(AgcDriver::Graphics::Recorder::Active() == &recorder, "the indexed draw did not retain its recorder");
}

std::array<std::uint32_t, Records * 4u> Run(const std::shared_ptr<AgcDriver::VulkanDevice>& device, const Program& program, std::uint64_t indices, bool requestInPlace, bool expectInPlace, const std::string& what, bool resume = false) {
    RuntimeSwitches::Assign(RuntimeSwitch::IndexInPlaceBehindWriter, requestInPlace);
    std::memcpy(reinterpret_cast<void*>(indices), StaleIndices.data(), sizeof(StaleIndices));
    Pixels.fill(std::byte{0x40});
    Output.fill(Unwritten);
    const auto pattern = Pattern(GpuIndices);
    const auto state = DrawState();
    const AgcDriver::Pm4::DrawParameters draw{indices, DrawnIndices, 2, 1, 0, true, 0, 0};
    const auto before = AgcDriver::Graphics::IndexBehindWriterCounts();
    if (resume) {
        CommitBehindHeldIndexWriter(device, state, draw, program, pattern);
    } else {
        std::lock_guard gpu(GpuMutex());
        Require(device->FillBuffer(indices, sizeof(GpuIndices), pattern), what + ": the fill of the index range was not recorded on the GPU");
        Require(device->OpenWriteOverlaps(indices, sizeof(GpuIndices)), what + ": the fill of the index range is not a pending write in the open batch");
        device->Draw(state, draw, program.shaders);
    }
    const auto after = AgcDriver::Graphics::IndexBehindWriterCounts();
    device->WaitIdle();
    for (std::size_t outcome = 0; outcome < after.size(); ++outcome) {
        const auto expected = expectInPlace && outcome == static_cast<std::size_t>(IndexBehindWriter::Taken) ? 1u : 0u;
        Require(after[outcome] - before[outcome] == expected, what + ": index behind writer outcome " + std::to_string(outcome) + " counted " + std::to_string(after[outcome] - before[outcome]) + ", expected " + std::to_string(expected));
    }
    Require(std::memcmp(reinterpret_cast<const void*>(indices), GpuIndices.data(), sizeof(GpuIndices)) == 0, what + ": guest memory does not hold the indices the GPU wrote");
    const auto expected = Expected();
    for (std::uint32_t vertex = 0; vertex < Records; ++vertex) {
        for (std::uint32_t component = 0; component < 4u; ++component) {
            const auto slot = vertex * 4u + component;
            Require(Output[slot] == expected[slot], what + ": vertex " + std::to_string(vertex) + " v" + std::to_string(8u + component) + " is " + std::to_string(Output[slot]) + ", expected " + std::to_string(expected[slot]));
        }
    }
    return Output;
}

int Test(const std::shared_ptr<AgcDriver::VulkanDevice>& device, bool resume) {
    const auto context = device->graphicsContext();
    if (resume && (context.recorder == nullptr || !context.recorder->HasTimeline())) {
        std::puts("skipped, unlocked indexed draw requires Vulkan timeline semaphores");
        return VulkanTestSkipped;
    }
    if (context.hostImportAlignment == 0) {
        std::puts("skipped, host imports are unavailable: indices behind a pending GPU writer are read in place from one");
        return VulkanTestSkipped;
    }
    if (!resume && context.limits.maxDrawIndexedIndexValue != std::numeric_limits<std::uint32_t>::max()) {
        std::puts("skipped, the device limits indexed draws: indices behind a pending GPU writer need the full index range");
        return VulkanTestSkipped;
    }
    void* block = AllocateWatched(BlockBytes, BlockBytes);
    if (block == nullptr) {
        std::puts("skipped, guest write watching is unavailable");
        return VulkanTestSkipped;
    }
    struct Release {
        void* block;
        ~Release() { ReleaseWatched(block, BlockBytes); }
    } release{block};
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(block, BlockBytes, true, true, true);
    }
    struct Unregister {
        AgcDriver::VulkanDevice& device;
        void* block;
        ~Unregister() {
            device.WaitIdle();
            {
                GuestAllocations::Mutation mutation;
                mutation.Remove(block);
            }
            AgcDriver::Graphics::HostImportFor(device.graphicsContext(), reinterpret_cast<std::uint64_t>(block), BlockBytes);
        }
    } unregister{*device, block};
    const bool configured = RuntimeSwitches::Set(RuntimeSwitch::IndexInPlaceBehindWriter);
    struct Restore {
        bool configured;
        ~Restore() { RuntimeSwitches::Assign(RuntimeSwitch::IndexInPlaceBehindWriter, configured); }
    } restore{configured};
    for (std::uint32_t record = 0; record < Records; ++record) {
        const auto value = static_cast<float>(record);
        Elements[record] = {value * 0.125f - 1.0f, 0.75f - value * 0.0625f, 0.5f, 1.0f + value, 0.0f, 0.0f, 0.0f, 0.0f};
    }
    const auto indices = reinterpret_cast<std::uint64_t>(block) + IndexOffset;
    if (resume) {
        const auto program = Compile(*device, 0, Records);
        Run(device, *program, indices, false, false, "indexed draw resumed after the unlocked wait", true);
        return 0;
    }
    struct Case {
        std::uint32_t select;
        std::uint32_t records;
        bool expectInPlace;
    };
    for (const auto& test : {Case{0, Records, true}, Case{2, 1, false}, Case{3, FormatBytes, false}}) {
        const auto program = Compile(*device, test.select, test.records);
        const auto name = "OOB_SELECT " + std::to_string(test.select);
        const auto behind = Run(device, *program, indices, true, test.expectInPlace, name + ", index in-place enabled");
        const auto copied = Run(device, *program, indices, false, false, name + ", index in-place disabled");
        Require(behind == copied, name + ": the in-place switch changed fetched vertex attributes");
    }
    return 0;
}

}

int main(int argc, char** argv) {
    try {
        const bool resume = argc == 2 && std::string_view(argv[1]) == "--wait-resume";
        Require(argc == 1 || resume, "unknown indexed draw test case");
        const std::shared_ptr<AgcDriver::VulkanDevice> device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto result = Test(device, resume);
        if (result == 0) std::puts(resume ? "indexed draw resumed and recorded after its unlocked wait" : "index behind writer vertex attribute tests passed");
        return result;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
