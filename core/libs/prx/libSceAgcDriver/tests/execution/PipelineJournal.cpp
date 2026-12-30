#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "../../tools/PipelineInputsCheck.hpp"
#include "ControlFlow/RequestSerializer.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineInputs.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DescriptorHeap.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Pipeline.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineInputs.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineCache.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderInputState.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Shaders.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "ShaderCacheDirectory.hpp"
#include "BindlessImageAbi.hpp"
#include "ShaderDiskCache.hpp"
#include "../NarrowConstantStoreFixture.hpp"
#include "BindlessImageAbi.hpp"
#include "Recompiler.hpp"
#include "RuntimeAbi.hpp"
#include "ShaderDiskCache.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "VulkanTestDevice.hpp"
#include "tests/TemporaryFile.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#include <io.h>
#else
#include <dlfcn.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <unistd.h>
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <utility>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <iterator>
#include <map>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace {

using AgcDriver::Graphics::ColorTargetLayout;
using AgcDriver::Graphics::ColorTileMode;
using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 32;
constexpr std::size_t BlockBytes = 65536;
constexpr std::uint32_t Color1555Info = 0x8044u;
constexpr std::uint32_t LinearAttrib3 = 0x09000000u;
constexpr std::uint32_t Float32Export = 9;

alignas(256) constexpr std::array<std::uint32_t, 6> VertexCode{
    0xe0382000, 0x80000005, 0xbf8c3f70, 0xf80008cf, 0x03020100, 0xbf810000,
};

constexpr std::array<std::array<float, 4>, 3> Triangle{{
    {-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}
}};

alignas(256) std::array<std::uint32_t, 64> PixelProgram{};
std::size_t pixelProgramWords = 0;

std::span<const std::uint32_t> Program(const std::array<float, 4>& color) {
    std::size_t at = 0;
    for (std::uint32_t channel = 0; channel < 4; ++channel) {
        PixelProgram[at++] = 0x7e0002ffu | ((4u + channel) << 17u);
        PixelProgram[at++] = std::bit_cast<std::uint32_t>(color[channel]);
    }
    PixelProgram[at++] = 0xf800180fu;
    PixelProgram[at++] = 0x07060504u;
    PixelProgram[at++] = 0xbf810000u;
    pixelProgramWords = at;
    return std::span<const std::uint32_t>(PixelProgram.data(), at);
}

class Block {
public:
    explicit Block(std::size_t bytes) : bytes(bytes), watched(AgcDriver::GuestMemory::WriteWatched()) {
#ifdef _WIN32
        if (watched) {
            data = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, BlockBytes));
            GuestArena::GuestArenaCommit_nid_postfix(data, bytes, PAGE_READWRITE, bytes);
        } else {
            data = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        }
#else
        if (watched) {
            void* raw = mmap(nullptr, bytes + BlockBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            Require(raw != MAP_FAILED, "cannot map the guest block");
            const auto begin = reinterpret_cast<std::uintptr_t>(raw);
            const auto aligned = (begin + BlockBytes - 1) & ~(static_cast<std::uintptr_t>(BlockBytes) - 1);
            if (aligned != begin) munmap(raw, aligned - begin);
            if (aligned + bytes != begin + bytes + BlockBytes) munmap(reinterpret_cast<void*>(aligned + bytes), begin + BlockBytes - aligned);
            data = reinterpret_cast<std::uint8_t*>(aligned);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(data, bytes);
        } else {
            data = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, bytes));
        }
#endif
        Require(data != nullptr, "cannot allocate the guest block");
        GuestAllocations::Mutation mutation;
        mutation.Add(data, bytes, true, true, true);
    }

    ~Block() {
        AgcDriver::Graphics::StorageTexture::FlushPending(Address(), bytes, nullptr, "test release");
        {
            GuestAllocations::Mutation mutation;
            mutation.Remove(data);
        }
#ifdef _WIN32
        if (watched) {
            GuestArena::GuestArenaReset_nid_postfix(data, bytes);
            GuestArena::GuestArenaRelease_nid_postfix(data, bytes);
        } else {
            VirtualFree(data, 0, MEM_RELEASE);
        }
#else
        if (watched) {
            munmap(data, bytes);
            GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(data, bytes);
        } else {
            std::free(data);
        }
#endif
    }

    Block(const Block&) = delete;
    Block& operator=(const Block&) = delete;
    std::uint64_t Address() const { return reinterpret_cast<std::uintptr_t>(data); }
    std::size_t bytes;
    bool watched;
    std::uint8_t* data = nullptr;
};

AgcDriver::Graphics::ColorTarget DecodeTarget(const Block& block) {
    AgcDriver::Registers cx;
    cx[0x318] = static_cast<std::uint32_t>(block.Address() >> 8u);
    cx[0x31b] = 0;
    cx[0x31c] = Color1555Info;
    cx[0x31d] = 0;
    cx[0x3b0] = ((Width - 1u) << 14u) | (Height - 1u);
    cx[0x3b8] = LinearAttrib3;
    cx[0x390] = static_cast<std::uint32_t>(block.Address() >> 40u);
    auto color = AgcDriver::Graphics::DecodeColorBuffer(cx, 0);
    Require(color.format == VK_FORMAT_A1R5G5B5_UNORM_PACK16 && color.bytes == block.bytes, "the test target did not decode as an A1R5G5B5 surface");
    return color;
}

void Draw(AgcDriver::VulkanDevice& device, const AgcDriver::Graphics::ColorTarget& color, std::span<const std::uint32_t> pixelCode,
          bool blended = false, bool recordInputs = false, std::uint32_t inputTag = 0, bool probeRecordingQueue = false,
          bool retryStageInputs = false, bool expectDeferredInputs = false, bool probeChangedOutput = false, bool heap = false,
          bool copiedStage = false) {
    const auto target = device.Target();
    constexpr std::uint32_t waveSize = 64;
    std::vector<std::uint32_t> vertexUserData(4, 0u);
    const auto address = reinterpret_cast<std::uintptr_t>(Triangle.data());
    const std::array<std::uint32_t, 4> vertexBuffer{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (16u << 16u), static_cast<std::uint32_t>(Triangle.size()), 0x01016facu};
    std::copy(vertexBuffer.begin(), vertexBuffer.end(), vertexUserData.begin());
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(VertexCode.data()), std::as_bytes(std::span(VertexCode))}}};
    ShaderRecompiler::RecompileRequest vertex{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(VertexCode.data()), VertexCode, 0, {}},
        {waveSize, 0, vertexUserData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory},
        target,
        {0, 0, 0, 64}
    };
    vertex.useCache = false;
    auto vertexResult = std::make_shared<const ShaderRecompiler::RecompileResult>(ShaderRecompiler::Recompile(vertex));
    if (retryStageInputs) {
        using namespace AgcDriver::Graphics;
        const auto path = PipelineInputsPath();
        std::filesystem::create_directories(path.parent_path());
        auto header = EncodePipelineInputsHeader();
        header.front() ^= std::byte{1};
        std::ofstream out(path, std::ios::binary);
        out.write(reinterpret_cast<const char*>(header.data()), static_cast<std::streamsize>(header.size()));
        out.close();
        Require(static_cast<bool>(out), "could not seed an incompatible input store");
    }
    if (recordInputs) {
        const auto source = vertexResult;
        vertexResult = AgcDriver::Graphics::RecordGraphicsPipelineStageInput(vertex, vertexMemory, source, nullptr);
        Require(vertexResult != source && AgcDriver::Graphics::RecordGraphicsPipelineStageInput(vertex, vertexMemory, source, nullptr) == vertexResult,
                "a stage result captured again with the same input did not reuse its captured copy");
    }
    const auto vertexPush = static_cast<std::uint32_t>(vertexResult->pushConstants.size());

    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, waveSize, waveSize, std::nullopt, std::nullopt};
    state.colors = {color};
    state.color = color;
    state.hasColorTarget = true;
    state.renderExtent = {Width, Height};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(Height), static_cast<float>(Width), -static_cast<float>(Height), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {Width, Height}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    VkPipelineColorBlendAttachmentState blend{};
    blend.colorWriteMask = 0xf;
    if (blended) {
        blend.blendEnable = VK_TRUE;
        blend.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        blend.dstColorBlendFactor = VK_BLEND_FACTOR_ZERO;
        blend.colorBlendOp = VK_BLEND_OP_ADD;
        blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        blend.alphaBlendOp = VK_BLEND_OP_ADD;
    }
    state.blends = {blend};
    state.blend = blend;
    state.blendConstants = {};

    const auto codeAddress = reinterpret_cast<std::uintptr_t>(pixelCode.data());
    const AgcDriver::Registers context{{0x1b6, 0x8000}, {0x1b3, 0}, {0x1b4, 0}, {0x203, 0}, {0x1c5, Float32Export}};
    const std::array<ShaderRecompiler::MemoryRegion, 2> taggedMemory{{
        {codeAddress, std::as_bytes(pixelCode)},
        {reinterpret_cast<std::uintptr_t>(&inputTag), std::as_bytes(std::span(&inputTag, 1))},
    }};
    const auto pixelMemory = std::span(taggedMemory).first(recordInputs ? 2 : 1);
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, codeAddress, pixelCode, 0, {}},
        {waveSize, 0, {}, std::nullopt, AgcDriver::Graphics::DecodePixelStageInfo(context, {}), std::nullopt, pixelMemory},
        target,
        PixelPushLayout(vertexPush, target)
    };
    const auto handle = ShaderRecompiler::PrepareShader(fragment);
    AgcDriver::DriverDetail::ShaderSnapshot snapshot{codeAddress, 0, 1, {pixelCode.begin(), pixelCode.end()}, {}};
    snapshot.prepared->entries.push_back({0, handle});
    fragment.shader.code = snapshot.code;
    fragment.context.pixel = AgcDriver::Graphics::DecodePixelStageInfo(context, AgcDriver::Graphics::ExportMappings(state));
    const ShaderRecompiler::SrtRuntime runtime{};
    const auto invocation = AgcDriver::DriverDetail::InvocationFor(snapshot, 0, fragment);
    const auto capture = invocation.Capture(runtime);
    auto pixelResult = invocation.Materialize(*capture);
    if (heap) {
        auto drawnPixel = std::make_shared<ShaderRecompiler::RecompileResult>(*pixelResult);
        drawnPixel->bindlessHeap = true;
        pixelResult = std::move(drawnPixel);
    }
    if (recordInputs) pixelResult = AgcDriver::Graphics::RecordGraphicsPipelineStageInput(invocation.Request(), pixelMemory, pixelResult, capture.get());
    if (copiedStage) {
        auto copy = std::make_shared<const ShaderRecompiler::RecompileResult>(*pixelResult);
        pixelResult = AgcDriver::Graphics::RecordCopiedGraphicsPipelineStage(*pixelResult, std::move(copy));
    }
    if (expectDeferredInputs) {
        using namespace AgcDriver::Graphics;
        FlushPipelineInputs();
        Require(!ReadPipelineInputs(PipelineInputsPath()).present, "a stage-only write used space before its graphics recipe");
        std::vector<std::byte> pressure(std::size_t{9} << 20u);
        const std::array<ShaderRecompiler::MemoryRegion, 2> extraMemory{{
            vertexMemory.front(), {reinterpret_cast<std::uintptr_t>(pressure.data()), pressure}
        }};
        for (const auto marker : {std::byte{1}, std::byte{2}}) {
            pressure.front() = marker;
            static_cast<void>(RecordGraphicsPipelineStageInput(vertex, extraMemory, vertexResult, nullptr));
        }
    }
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{
        {ShaderStage::Vertex, vertexResult.get(), 0},
        {ShaderStage::Fragment, pixelResult.get(), PixelPushOffset(vertexPush, target)}
    }};
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(Triangle.size()), 0, 1, 0, false};
    device.Draw(state, draw, shaders);
    if (retryStageInputs) {
        using namespace AgcDriver::Graphics;
        FlushPipelineInputs();
        const auto seeded = ReadPipelineInputs(PipelineInputsPath());
        Require(seeded.present && !seeded.headerValid && seeded.requests.empty() && seeded.graphics.empty(), "the first graphics input write replaced or appended to the incompatible input store");
        Require(std::filesystem::remove(PipelineInputsPath()), "could not remove the incompatible input store");
        device.Draw(state, draw, shaders);
    }
    if (probeRecordingQueue) {
        using namespace AgcDriver::Graphics;
        FlushPipelineInputs();
        auto entered = std::make_shared<std::promise<void>>();
        auto started = entered->get_future();
        std::promise<void> release;
        Require(RunOnPipelineJournalWriter([entered = std::move(entered), released = release.get_future().share()] {
            entered->set_value();
            released.wait();
        }, 0), "could not pause the journal writer");
        started.get();
        constexpr std::size_t queueBytes = std::size_t{64} << 20u;
        constexpr std::size_t reserve = std::size_t{1} << 20u;
        Require(RunOnPipelineJournalWriter([] {}, queueBytes - reserve), "could not reserve the input queue");
        device.Draw(state, draw, shaders);
        const bool kept = RunOnPipelineJournalWriter([] {}, reserve);
        release.set_value();
        FlushPipelineInputs();
        Require(kept, "a repeated draw queued a duplicate graphics recipe");
    }
    if (probeChangedOutput) {
        using namespace AgcDriver::Graphics;
        auto alternate = std::make_shared<ShaderRecompiler::RecompileResult>(*pixelResult);
        alternate->spirv[2] ^= 1u;
        Require(alternate->Identity() != pixelResult->Identity(), "the alternate shader has the original output identity");
        const auto recorded = RecordGraphicsPipelineStageInput(invocation.Request(), pixelMemory, alternate, capture.get());
        auto differentShaders = shaders;
        differentShaders.back().program = recorded.get();
        device.Draw(state, draw, differentShaders);
    }
}

void ExpectTexel(AgcDriver::VulkanDevice& device, const Block& block, std::uint16_t texel, const char* what) {
    AgcDriver::Graphics::StorageTexture::FlushPending(block.Address(), block.bytes, nullptr, "test read-back");
    device.WaitIdle();
    std::vector<std::uint16_t> stored(block.bytes / 2u);
    AgcDriver::GuestMemory::Read(block.Address(), std::as_writable_bytes(std::span(stored)), 1);
    const ColorTargetLayout layout(Width, Height, ColorTileMode::Linear, 2);
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            const auto index = layout.Offset(x, y) / 2u;
            if (stored[index] == texel) continue;
            char detail[160];
            std::snprintf(detail, sizeof(detail), ": pixel (%u, %u) holds 0x%04x, expected 0x%04x", x, y, stored[index], texel);
            throw std::runtime_error(std::string(what) + detail);
        }
    }
}

// The constant-store compute program with its two stored literals replaced: `salt` 0 is the
// fixture's program, every other value a program of its own with its own module.
std::vector<std::uint32_t> ComputeCode(std::uint32_t salt) {
    std::vector<std::uint32_t> code(NarrowConstantStoreFixture::Code.begin(), NarrowConstantStoreFixture::Code.end());
    if (salt != 0) {
        code[3] = 0x00a10200u ^ (salt * 0x01010101u);
        code[5] = 0x0000fec3u ^ (salt * 0x00010001u);
    }
    return code;
}

constexpr std::uint32_t ReplayedFirstSalt = 8;
constexpr std::uint32_t ReplayedPrograms = 16;

std::vector<std::vector<std::uint32_t>> ReplayedCodes() {
    std::vector<std::vector<std::uint32_t>> codes;
    for (std::uint32_t salt = ReplayedFirstSalt; salt < ReplayedFirstSalt + ReplayedPrograms; ++salt) codes.push_back(ComputeCode(salt));
    return codes;
}

ShaderRecompiler::RecompileResult CompileCompute(AgcDriver::VulkanDevice& device, const std::vector<std::uint32_t>& code, std::span<const std::uint32_t> userData, std::uint32_t waveSize, std::string* serialized = nullptr, bool recordInput = false) {
    using namespace ShaderRecompiler;
    const std::span<const std::uint32_t> words(code);
    const std::array<MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(words.data()), std::as_bytes(words)}}};
    const ShaderComputeStageInfo compute{{NarrowConstantStoreFixture::Threads, 1, 1}, 0, {false, false, false}, false, 1, {}};
    RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(words.data()), words, 0, {}},
        {waveSize, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(), {0, 0, 0, 128}, std::nullopt, false,
    };
    if (serialized != nullptr) *serialized = RequestSerializer{}.Serialize(request);
    auto result = Recompile(request);
    if (recordInput) {
        request.context.memory = {};
        AgcDriver::Graphics::RecordComputePipelineInput(request, memory, result, nullptr);
    }
    return result;
}

std::atomic<bool> backgroundCreateEntered{false};
std::atomic<bool> cancelBackgroundCreate{false};
std::uint64_t joinsBeforeBackgroundCreate = 0;
std::chrono::steady_clock::time_point backgroundCreateDeadline;

struct InjectedBackgroundCreateFailure : std::runtime_error {
    InjectedBackgroundCreateFailure() : std::runtime_error("injected background pipeline creation failure") {}
};

void FailJoinedBackgroundCreate(bool background) {
    if (!background) return;
    backgroundCreateEntered.store(true, std::memory_order_release);
    while (AgcDriver::VulkanDevice::ComputePipelineCounts().joined == joinsBeforeBackgroundCreate) {
        if (cancelBackgroundCreate.load(std::memory_order_acquire)) throw std::runtime_error("the background creation fixture was cancelled");
        if (std::chrono::steady_clock::now() >= backgroundCreateDeadline) throw std::runtime_error("the foreground dispatch did not join before the coordination deadline");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    throw InjectedBackgroundCreateFailure{};
}

void ExpectConstantStore(const Block& block, const char* what) {
    using namespace NarrowConstantStoreFixture;
    for (std::size_t offset = 0; offset < Threads * LaneBytes; ++offset) {
        const auto expected = ExpectedLane[offset % LaneBytes];
        Require(block.data[offset] == expected, std::string(what) + ": byte " + std::to_string(offset) + " is " + std::to_string(block.data[offset]) + ", expected " + std::to_string(expected));
    }
}

std::array<std::uint32_t, 2> AddressWords(const Block& block) {
    const auto address = block.Address();
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u)};
}

void CompileReserveTest(AgcDriver::VulkanDevice& device) {
    device.WaitForPipelineJournalReplay();
    Block output(BlockBytes);
    std::memset(output.data, NarrowConstantStoreFixture::Fill, output.bytes);
    const auto code = ComputeCode(0);
    const auto shader = CompileCompute(device, code, AddressWords(output), 32);
    const auto address = reinterpret_cast<std::uintptr_t>(code.data());
    Require(device.ComputePipelineAhead(shader) == AgcDriver::VulkanDevice::PipelineAhead::Start, "the first compute prebuild was not queued");
    device.PrebuildComputePipeline(shader, address);
    Require(!device.HasComputePipeline(shader), "a background pipeline was built without enough host memory to leave the configured reserve");
    Require(device.ComputePipelineAhead(shader) == AgcDriver::VulkanDevice::PipelineAhead::Unavailable, "the refused background pipeline was queued again instead of falling back to first use");
    device.Dispatch(shader, 1, 1, 1, {}, address);
    device.WaitIdle();
    Require(device.HasComputePipeline(shader), "the configured background reserve held up a foreground build");
    ExpectConstantStore(output, "the foreground pipeline did not run");
    AgcDriver::Graphics::FlushPipelineJournal();
}

void BackgroundCreateFallback(AgcDriver::VulkanDevice& device) {
    using AgcDriver::VulkanDevice;
    Block output(BlockBytes);
    std::memset(output.data, NarrowConstantStoreFixture::Fill, output.bytes);
    const auto code = ComputeCode(0);
    const auto shader = CompileCompute(device, code, AddressWords(output), 32);
    const auto address = reinterpret_cast<std::uintptr_t>(code.data());
    const auto before = VulkanDevice::ComputePipelineCounts();
    joinsBeforeBackgroundCreate = before.joined;
    backgroundCreateDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    backgroundCreateEntered.store(false, std::memory_order_relaxed);
    cancelBackgroundCreate.store(false, std::memory_order_relaxed);
    std::future<bool> prebuild;
    struct ResetHook {
        ~ResetHook() {
            cancelBackgroundCreate.store(true, std::memory_order_release);
            VulkanDevice::SetComputeCreateHookForTest(nullptr);
        }
    } reset;
    VulkanDevice::SetComputeCreateHookForTest(&FailJoinedBackgroundCreate);
    prebuild = std::async(std::launch::async, [&] {
        try {
            device.PrebuildComputePipeline(shader, address);
        } catch (const InjectedBackgroundCreateFailure&) {
            return true;
        }
        return false;
    });
    while (!backgroundCreateEntered.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < backgroundCreateDeadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    Require(backgroundCreateEntered.load(std::memory_order_acquire), "the background pipeline did not reach creation");
    const auto inFlight = device.ComputeBuildsInFlight();
    Require(inFlight.size() == 1, "the device listed " + std::to_string(inFlight.size()) + " compute pipeline builds in flight instead of the blocked one");
    Require(inFlight[0].words == shader.spirv.size() && inFlight[0].program == address && inFlight[0].ahead && inFlight[0].started <= std::chrono::steady_clock::now(),
            "the compute pipeline build in flight does not name the blocked build's SPIR-V size, program and origin");
    device.Dispatch(shader, 1, 1, 1, {}, address);
    device.WaitIdle();
    Require(prebuild.get(), "the background pipeline did not report the injected failure");
    ExpectConstantStore(output, "the dispatch after the background create failed");
    const auto after = VulkanDevice::ComputePipelineCounts();
    Require(after.joined == before.joined + 1 && after.backgroundFallbacks == before.backgroundFallbacks + 1 && after.created == before.created + 1 && after.ahead == before.ahead, "the dispatch did not join the background build and create exactly one foreground pipeline");
    Require(device.ComputeBuildsInFlight().empty(), "a compute pipeline build was still listed in flight after the dispatch created its pipeline");
}

void KeepVulkanDriversLoaded() {
#if defined(__GLIBC__)
    static const VkInstance instance = [] {
        VkInstance created = VK_NULL_HANDLE;
        void* loader = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
        if (loader == nullptr) return created;
        const auto instanceProc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(loader, "vkGetInstanceProcAddr"));
        const auto create = instanceProc != nullptr ? reinterpret_cast<PFN_vkCreateInstance>(instanceProc(VK_NULL_HANDLE, "vkCreateInstance")) : nullptr;
        if (create == nullptr) return created;
        VkApplicationInfo application{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        application.apiVersion = VK_API_VERSION_1_1;
        VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        info.pApplicationInfo = &application;
        if (create(&info, nullptr, &created) != VK_SUCCESS) created = VK_NULL_HANDLE;
        return created;
    }();
    static_cast<void>(instance);
#endif
}

void SetEnvironment(const char* name, const std::string& value) {
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}

struct Totals {
    AgcDriver::Graphics::PipelineJournalCounters journal;
    AgcDriver::Graphics::PipelineStoreCounters store;
};

Totals Snapshot() {
    return {AgcDriver::Graphics::PipelineJournalTotals(), AgcDriver::Graphics::PipelineStoreTotals()};
}

void DeviceFingerprintTests() {
    VkPhysicalDeviceProperties properties{};
    properties.vendorID = 0x10deu;
    properties.deviceID = 0x2684u;
    properties.driverVersion = 0x12345678u;
    properties.pipelineCacheUUID[0] = 0x12u;
    properties.pipelineCacheUUID[VK_UUID_SIZE - 1u] = 0x9cu;
    const auto fingerprint = AgcDriver::Graphics::PipelineJournalDeviceFingerprint(properties);
    for (std::uint32_t byte = 0; byte < VK_UUID_SIZE; ++byte) {
        auto otherUuid = properties;
        otherUuid.pipelineCacheUUID[byte] ^= 0xffu;
        Require(AgcDriver::Graphics::PipelineJournalDeviceFingerprint(otherUuid) == fingerprint, "the journal fingerprint changed with the pipeline cache UUID");
    }
    auto otherVendor = properties;
    otherVendor.vendorID ^= 1u;
    Require(AgcDriver::Graphics::PipelineJournalDeviceFingerprint(otherVendor) != fingerprint, "the journal fingerprint did not change with the vendor ID");
    auto otherDevice = properties;
    otherDevice.deviceID ^= 1u;
    Require(AgcDriver::Graphics::PipelineJournalDeviceFingerprint(otherDevice) != fingerprint, "the journal fingerprint did not change with the device ID");
    auto otherDriver = properties;
    otherDriver.driverVersion ^= 1u;
    Require(AgcDriver::Graphics::PipelineJournalDeviceFingerprint(otherDriver) != fingerprint, "the journal fingerprint did not change with the driver version");
}

void JournalTests() {
    using namespace NarrowConstantStoreFixture;
    Require(AgcDriver::Graphics::PipelineJournalEnabled(), "the pipeline journal is disabled although the shader cache directory is set");
    const auto journalPath = AgcDriver::Graphics::PipelineJournalPath();
    Block compute(BlockBytes);
    Block target(ColorTargetLayout(Width, Height, ColorTileMode::Linear, 2).Bytes());
    const auto computeCode = ComputeCode(0);
    const std::array<float, 4> red{1.0f, 0.0f, 0.0f, 1.0f};
    constexpr std::uint16_t redTexel = 0x801f;
    {
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the first device is required once the second opened");
        device->WaitForPipelineJournalReplay();
        const auto before = Snapshot();
        Require(before.journal.loadedRecipes == 0 && before.journal.replayedGraphics == 0 && before.journal.replayedCompute == 0, "an empty journal replayed pipelines");
        std::memset(compute.data, Fill, compute.bytes);
        const auto words = AddressWords(compute);
        const auto result = CompileCompute(*device, computeCode, words, 32);
        device->Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(computeCode.data()));
        device->WaitIdle();
        ExpectConstantStore(compute, "first run: the constant store dispatch");
        std::memset(target.data, 0, target.bytes);
        Draw(*device, DecodeTarget(target), Program(red));
        ExpectTexel(*device, target, redTexel, "first run: the draw");
        Require(device->ComputePipelinesCreated() == 1, "the first run did not build exactly one compute pipeline");
        AgcDriver::Graphics::FlushPipelineJournal();
        const auto after = Snapshot();
        Require(after.store.misses == before.store.misses + 1 && after.store.hits == before.store.hits, "the first draw did not miss the pipeline store exactly once");
        Require(after.journal.recordedGraphics == 1 && after.journal.recordedCompute == 1 && after.journal.recordedModules == 3 && after.journal.writeFailures == 0, "the first run did not record one graphics and one compute pipeline with three modules");
        Draw(*device, DecodeTarget(target), Program(red));
        device->WaitIdle();
        AgcDriver::Graphics::FlushPipelineJournal();
        const auto repeated = Snapshot();
        Require(repeated.store.hits == after.store.hits + 1 && repeated.store.misses == after.store.misses, "a repeated draw did not hit the pipeline store");
        Require(repeated.journal.recordedGraphics == 1 && repeated.journal.recordedModules == 3, "a repeated draw recorded its pipeline again");
    }
    Require(std::filesystem::exists(journalPath) && std::filesystem::file_size(journalPath) > 0, "the journal file was not written");
    {
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the second device could not be opened");
        device->WaitForPipelineJournalReplay();
        const auto replayed = Snapshot();
        Require(replayed.journal.loadedRecipes == 2 && replayed.journal.loadedModules == 3 && replayed.journal.droppedRecords == 0, "the second run did not load the two recorded pipelines and their three modules");
        Require(replayed.journal.replayedGraphics == 1 && replayed.journal.replayedCompute == 1 && replayed.journal.replayRejected == 0 && replayed.journal.replayFailed == 0 && replayed.journal.replayPresent == 0, "the replay did not build one graphics and one compute pipeline");
        Require(device->ComputePipelinesCreated() == 1, "the replay did not build the compute pipeline on the new device");
        std::memset(compute.data, Fill, compute.bytes);
        const auto words = AddressWords(compute);
        const auto result = CompileCompute(*device, computeCode, words, 32);
        device->Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(computeCode.data()));
        device->WaitIdle();
        ExpectConstantStore(compute, "second run: the constant store dispatch");
        Require(device->ComputePipelinesCreated() == 1, "the second run's dispatch built a compute pipeline the replay had built");
        std::memset(target.data, 0, target.bytes);
        Draw(*device, DecodeTarget(target), Program(red));
        ExpectTexel(*device, target, redTexel, "second run: the draw through the replayed pipeline");
        const auto drawn = Snapshot();
        Require(drawn.store.hits == replayed.store.hits + 1 && drawn.store.misses == replayed.store.misses, "the second run's draw did not find the replayed pipeline");
        AgcDriver::Graphics::FlushPipelineJournal();
        const auto final = Snapshot();
        Require(final.journal.recordedGraphics == 1 && final.journal.recordedCompute == 1 && final.journal.recordedModules == 3, "the second run recorded pipelines the journal already held");
    }
    constexpr std::array<std::pair<const char*, const char*>, 3> limits{{{"1", ""}, {"1", "0"}, {"0", "1"}}};
    for (const auto& [graphicsLimit, computeLimit] : limits) {
        SetEnvironment("APS5_PIPELINE_JOURNAL_ENTRIES", graphicsLimit);
        SetEnvironment("APS5_PIPELINE_JOURNAL_COMPUTE_ENTRIES", computeLimit);
        const auto before = Snapshot();
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "a bounded replay's device could not be opened");
        device->WaitForPipelineJournalReplay();
        const auto bounded = Snapshot();
        const auto graphics = bounded.journal.replayedGraphics - before.journal.replayedGraphics;
        const auto compute = bounded.journal.replayedCompute - before.journal.replayedCompute;
        const auto wantGraphics = std::string(graphicsLimit) == "0" ? 0u : 1u;
        const auto wantCompute = std::string(computeLimit) == "0" ? 0u : 1u;
        Require(graphics == wantGraphics && compute == wantCompute && device->ComputePipelinesCreated() == wantCompute, "a replay bounded to " + std::string(graphicsLimit) + " graphics and " + (*computeLimit == '\0' ? std::string("the default") : std::string(computeLimit)) + " compute entries replayed " + std::to_string(graphics) + " graphics and " + std::to_string(compute) + " compute pipelines");
    }
    SetEnvironment("APS5_PIPELINE_JOURNAL_ENTRIES", "");
    SetEnvironment("APS5_PIPELINE_JOURNAL_COMPUTE_ENTRIES", "");
}

void HeldModuleTests() {
    using namespace NarrowConstantStoreFixture;
    constexpr std::uint32_t programs = ReplayedPrograms;
    Block compute(BlockBytes);
    const auto words = AddressWords(compute);
    const auto codes = ReplayedCodes();
    {
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "no device to record the compute programs");
        device->WaitForPipelineJournalReplay();
        std::vector<ShaderRecompiler::RecompileResult> results;
        for (const auto& code : codes) results.push_back(CompileCompute(*device, code, words, 32));
        for (std::size_t index = 0; index < results.size(); ++index) device->Dispatch(results[index], 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(codes[index].data()));
        device->WaitIdle();
        AgcDriver::Graphics::FlushPipelineJournal();
        std::uint64_t encoded = 0;
        for (const auto& result : results) {
            std::vector<std::byte> bytes;
            ShaderRecompiler::ShaderDiskCache::EncodeResult(result, bytes);
            encoded += bytes.size();
        }
        const auto journalBytes = std::filesystem::file_size(AgcDriver::Graphics::PipelineJournalPath());
        Require(journalBytes < encoded, "the journal is " + std::to_string(journalBytes) + " bytes with 16 of its modules alone encoding to " + std::to_string(encoded) + " bytes, so it does not store them compressed");
    }
    SetEnvironment("APS5_PIPELINE_JOURNAL_THREADS", "1");
    const auto before = Snapshot();
    const auto device = OpenVulkanTestDevice();
    Require(device != nullptr, "no device to replay the compute programs");
    device->WaitForPipelineJournalReplay();
    const auto replayed = Snapshot();
    SetEnvironment("APS5_PIPELINE_JOURNAL_THREADS", "2");
    Require(replayed.journal.loadedRecipes == programs + 2 && replayed.journal.loadedModules == programs + 3 && replayed.journal.droppedRecords == 0, "the journal does not hold the 16 compute programs beside the first two pipelines");
    Require(replayed.journal.replayedCompute - before.journal.replayedCompute == programs + 1 && replayed.journal.replayedGraphics - before.journal.replayedGraphics == 1 && replayed.journal.replayRejected == before.journal.replayRejected && replayed.journal.replayFailed == before.journal.replayFailed, "the one-thread replay did not build every recorded pipeline");
    const auto held = replayed.journal.replayHeldPeakBytes;
    Require(held > 0 && held * 4 < replayed.journal.loadedBytes, "the one-thread replay held " + std::to_string(held) + " bytes of modules at once from a " + std::to_string(replayed.journal.loadedBytes) + "-byte journal");
}

// --benchmark [count]: `count` distinct compute programs, dispatched for the first time on three
// devices in turn. The first device starts without the driver's pipeline cache file (a driver with
// an on-disk shader cache of its own, lavapipe's Mesa cache here, still serves from it unless that
// is disabled too, MESA_SHADER_CACHE_DISABLE=true, where the driver's compile dominates); it leaves
// the driver's cache and the journal warm. The second replays the journal before its dispatches.
// The third dispatches with the driver's cache warm but the journal file removed: what a warm run
// pays at each first use without the journal. Wall times only; no pass threshold.
void Benchmark(std::uint32_t count) {
    using namespace NarrowConstantStoreFixture;
    Require(AgcDriver::Graphics::PipelineJournalEnabled(), "the pipeline journal is disabled");
    Block compute(BlockBytes);
    const auto words = AddressWords(compute);
    std::vector<std::vector<std::uint32_t>> codes;
    for (std::uint32_t salt = 1; salt <= count; ++salt) codes.push_back(ComputeCode(salt));
    struct Run {
        double openMs = 0;
        double dispatchMs = 0;
        std::uint64_t created = 0;
        AgcDriver::Graphics::PipelineJournalCounters journal;
    };
    const auto run = [&](const char* what) {
        Run measured;
        const auto openedAt = std::chrono::steady_clock::now();
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, std::string("no device for the benchmark's ") + what);
        device->WaitForPipelineJournalReplay();
        measured.openMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - openedAt).count();
        measured.journal = AgcDriver::Graphics::PipelineJournalTotals();
        std::vector<ShaderRecompiler::RecompileResult> results;
        for (const auto& code : codes) results.push_back(CompileCompute(*device, code, words, 32));
        const auto createdBefore = device->ComputePipelinesCreated();
        const auto started = std::chrono::steady_clock::now();
        for (std::size_t index = 0; index < results.size(); ++index) device->Dispatch(results[index], 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(codes[index].data()));
        device->WaitIdle();
        measured.dispatchMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
        measured.created = device->ComputePipelinesCreated() - createdBefore;
        AgcDriver::Graphics::FlushPipelineJournal();
        return measured;
    };
    const auto cold = run("cold run");
    const auto replayed = run("replayed run");
    std::error_code error;
    std::filesystem::remove(AgcDriver::Graphics::PipelineJournalPath(), error);
    Require(!error, "cannot remove the journal for the benchmark's last run");
    const auto warm = run("warm run without the journal");
    std::printf("pipeline journal benchmark: %u compute programs, %u replay threads\n", count, replayed.journal.replayThreads);
    std::printf("  cold driver cache, no journal:  %llu pipelines built at their dispatches, %u dispatches in %.1f ms (%.2f ms each)\n", static_cast<unsigned long long>(cold.created), count, cold.dispatchMs, cold.dispatchMs / count);
    std::printf("  warm driver cache, no journal:  %llu pipelines built at their dispatches, %u dispatches in %.1f ms (%.2f ms each)\n", static_cast<unsigned long long>(warm.created), count, warm.dispatchMs, warm.dispatchMs / count);
    std::printf("  warm driver cache, journal:     %llu pipelines built by the replay in %.1f ms of replay work (%.1f ms from the device opening), then %llu built at their dispatches, %u dispatches in %.1f ms (%.2f ms each)\n", static_cast<unsigned long long>(replayed.journal.replayedCompute), replayed.journal.replayMs, replayed.openMs, static_cast<unsigned long long>(replayed.created), count, replayed.dispatchMs, replayed.dispatchMs / count);
}

struct JournalRecordHeader {
    std::uint32_t kind;
    std::uint32_t reserved;
    std::uint64_t payloadBytes;
    std::uint64_t payloadHash;
};
static_assert(sizeof(JournalRecordHeader) == 24);

constexpr std::uint32_t JournalModuleRecord = 1u;
constexpr std::uint32_t JournalGraphicsRecord = 2u;
constexpr std::uint32_t JournalComputeRecord = 3u;
constexpr std::uint32_t JournalHeaderBytes = 32u;
constexpr std::size_t JournalModuleHeaderBytes = 32u;
constexpr std::size_t JournalModuleFrontOffset = 24u;
constexpr std::size_t JournalComputeBytes = 25u;

std::vector<std::byte> JournalModulePayload(std::uint64_t low, std::size_t fillerBytes) {
    std::vector<std::byte> module(JournalModuleHeaderBytes + fillerBytes, std::byte{0x5a});
    const std::uint64_t high = 0u;
    const auto front = ShaderRecompiler::ShaderDiskCache::FrontVersion();
    std::memcpy(module.data(), &low, sizeof(low));
    std::memcpy(module.data() + 8, &high, sizeof(high));
    std::memcpy(module.data() + JournalModuleFrontOffset, &front, sizeof(front));
    return module;
}

std::vector<std::byte> JournalComputePayload(std::uint64_t low, std::size_t fillerBytes) {
    std::vector<std::byte> compute(JournalComputeBytes + fillerBytes, std::byte{0});
    const auto front = ShaderRecompiler::ShaderDiskCache::FrontVersion();
    std::memcpy(compute.data(), &low, sizeof(low));
    std::memcpy(compute.data() + compute.size() - sizeof(front), &front, sizeof(front));
    return compute;
}

std::uint64_t JournalRecordBytes(std::uint64_t payloadBytes) {
    return (sizeof(JournalRecordHeader) + payloadBytes + 7u) / 8u * 8u;
}

void AppendJournalRecord(std::vector<std::byte>& file, std::uint32_t kind, const std::vector<std::byte>& payload) {
    const JournalRecordHeader header{kind, 0u, payload.size(), ShaderRecompiler::HashBytes(payload)};
    const auto offset = file.size();
    file.resize(offset + sizeof(header) + payload.size());
    std::memcpy(file.data() + offset, &header, sizeof(header));
    std::memcpy(file.data() + offset + sizeof(header), payload.data(), payload.size());
    while ((file.size() - offset - sizeof(header)) % 8u != 0) file.push_back(std::byte{0});
}

std::vector<ShaderRecompiler::PipelineIdentity> ReadJournalComputeIdentities(const std::filesystem::path& path) {
    std::vector<std::byte> file;
    std::ifstream input(path, std::ios::binary);
    const std::vector<char> bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    file.reserve(bytes.size());
    for (const auto byte : bytes) file.push_back(static_cast<std::byte>(byte));
    std::vector<ShaderRecompiler::PipelineIdentity> identities;
    std::size_t cursor = JournalHeaderBytes;
    while (cursor + sizeof(JournalRecordHeader) <= file.size()) {
        JournalRecordHeader header{};
        std::memcpy(&header, file.data() + cursor, sizeof(header));
        const auto payload = cursor + sizeof(header);
        if (header.payloadBytes > file.size() - payload) break;
        if (header.kind == JournalComputeRecord && header.payloadBytes >= JournalComputeBytes) {
            ShaderRecompiler::PipelineIdentity identity;
            std::memcpy(&identity.low, file.data() + payload, sizeof(identity.low));
            std::memcpy(&identity.high, file.data() + payload + 8, sizeof(identity.high));
            identities.push_back(identity);
        }
        cursor = payload + header.payloadBytes;
        while (cursor % 8u != 0) ++cursor;
    }
    return identities;
}

int BindlessSwitchTests() {
    using namespace NarrowConstantStoreFixture;
    Block compute(BlockBytes);
    Block target(ColorTargetLayout(Width, Height, ColorTileMode::Linear, 2).Bytes());
    const auto code = ComputeCode(0);
    SetEnvironment("APS5_BINDLESS_IMAGES", "1");
    {
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device recording heap pipelines could not be opened");
        if (device->BindlessService() == nullptr) {
            const auto& reason = device->BindlessUnsupportedReason();
            Require(!reason.empty(), "a device that supports the bindless image heap did not initialize it");
            std::printf("pipeline journal bindless switch skipped, the device lacks %s\n", reason.c_str());
            return VulkanTestSkipped;
        }
        device->WaitForPipelineJournalReplay();
        std::memset(compute.data, Fill, compute.bytes);
        auto result = CompileCompute(*device, code, AddressWords(compute), 32);
        result.bindlessHeap = true;
        device->Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
        device->WaitIdle();
        ExpectConstantStore(compute, "heap on: the recorded dispatch");
        const auto unregisteredCode = ComputeCode(1);
        auto unregistered = CompileCompute(*device, unregisteredCode, AddressWords(compute), 32);
        unregistered.bindlessHeap = true;
        namespace Heap = ShaderRecompiler::BindlessImageAbi;
        const auto base = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(compute.data));
        unregistered.bindlessTables.push_back({base, 1u, 32u,
            Heap::TableUses(std::vector<Heap::TableUse>{{0x121e17e51ull, Heap::NoSamplerClass, {}}}), 8u});
        const std::array<AgcDriver::Graphics::CompiledShader, 1> unregisteredStages{{{ShaderRecompiler::ShaderStage::Compute, &unregistered, 0}}};
        AgcDriver::Graphics::RecordComputePipeline(unregistered, AgcDriver::Graphics::PushConstantStages(unregisteredStages) != 0u);
        std::memset(target.data, 0, target.bytes);
        Draw(*device, DecodeTarget(target), Program(std::array<float, 4>{1.0f, 0.0f, 0.0f, 1.0f}), false, false, 0, false, false, false, false, true);
        device->WaitIdle();
        AgcDriver::Graphics::FlushPipelineJournal();
        const auto recorded = Snapshot();
        Require(recorded.journal.recordedCompute == 2 && recorded.journal.recordedGraphics == 1, "the heap pipelines were not recorded");
    }
    const auto replay = [&](const char* heap, std::uint64_t computeBuilt, std::uint64_t graphicsBuilt, std::uint64_t rejected) {
        SetEnvironment("APS5_PIPELINE_JOURNAL_ENTRIES", "1");
        SetEnvironment("APS5_PIPELINE_JOURNAL_COMPUTE_ENTRIES", "2");
        SetEnvironment("APS5_BINDLESS_IMAGES", heap);
        const auto before = Snapshot();
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device replaying heap pipelines could not be opened");
        device->WaitForPipelineJournalReplay();
        const auto after = Snapshot();
        const auto what = "a replay of heap pipelines with APS5_BINDLESS_IMAGES=" + std::string(heap);
        Require(after.journal.replayFailed == before.journal.replayFailed, what + " failed " + std::to_string(after.journal.replayFailed - before.journal.replayFailed) + " pipelines");
        Require(after.journal.replayRejected - before.journal.replayRejected == rejected, what + " did not reject " + std::to_string(rejected) + " pipelines");
        Require(after.journal.replayedCompute - before.journal.replayedCompute == computeBuilt && after.journal.replayedGraphics - before.journal.replayedGraphics == graphicsBuilt, what + " built " + std::to_string(after.journal.replayedCompute - before.journal.replayedCompute) + " compute and " + std::to_string(after.journal.replayedGraphics - before.journal.replayedGraphics) + " graphics pipelines, expected " + std::to_string(computeBuilt) + " and " + std::to_string(graphicsBuilt));
        Require(device->ComputePipelinesCreated() == computeBuilt, what + " created " + std::to_string(device->ComputePipelinesCreated()) + " compute pipelines, expected " + std::to_string(computeBuilt));
        if (computeBuilt == 0u) return;
        std::memset(compute.data, Fill, compute.bytes);
        auto eligible = CompileCompute(*device, code, AddressWords(compute), 32);
        eligible.bindlessHeap = true;
        device->Dispatch(eligible, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
        device->WaitIdle();
        ExpectConstantStore(compute, (what + ": the dispatch after replay").c_str());
        Require(device->ComputePipelinesCreated() == computeBuilt, what + " did not build the recorded heap compute pipeline: its dispatch created another");
    };
    replay("0", 0, 0, 3);
    replay("1", 2, 1, 0);
    std::puts("pipeline journal bindless switch passed");
    return 0;
}

void ReplayRacesDispatchTests() {
    using namespace NarrowConstantStoreFixture;
    Block compute(BlockBytes);
    const auto words = AddressWords(compute);
    const auto codes = ReplayedCodes();
    const auto path = AgcDriver::Graphics::PipelineJournalPath();
    const std::filesystem::path aside = path.string() + ".aside";
    AgcDriver::Graphics::FlushPipelineJournal();
    std::error_code error;
    std::filesystem::rename(path, aside, error);
    Require(!error, "cannot set the journal aside before recording the raced pipelines");
    std::vector<ShaderRecompiler::PipelineIdentity> raced;
    {
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device recording the raced pipelines could not be opened");
        device->WaitForPipelineJournalReplay();
        for (const auto& code : codes) {
            const auto result = CompileCompute(*device, code, words, 32);
            raced.push_back(result.Identity());
            device->Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
        }
        device->WaitIdle();
        AgcDriver::Graphics::FlushPipelineJournal();
    }
    const auto journaled = ReadJournalComputeIdentities(path);
    const auto held = std::ranges::count_if(raced, [&](const ShaderRecompiler::PipelineIdentity& identity) { return std::ranges::find(journaled, identity) != journaled.end(); });
    Require(held == ReplayedPrograms, "the journal holds " + std::to_string(held) + " of the " + std::to_string(ReplayedPrograms) + " raced compute pipelines under its cap, so the replay cannot race the others");
    const auto before = Snapshot();
    {
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device racing the replay could not be opened");
        std::vector<ShaderRecompiler::RecompileResult> shaders;
        for (const auto& code : codes) shaders.push_back(CompileCompute(*device, code, words, 32));
        for (std::size_t index = 0; index < shaders.size(); ++index) device->Dispatch(shaders[index], 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(codes[index].data()));
        device->WaitIdle();
        device->WaitForPipelineJournalReplay();
        const auto after = Snapshot();
        Require(after.journal.replayRejected == before.journal.replayRejected && after.journal.replayFailed == before.journal.replayFailed, "the raced replay rejected or failed a compute pipeline");
        const auto visited = (after.journal.replayedCompute - before.journal.replayedCompute) + (after.journal.replayPresent - before.journal.replayPresent);
        Require(device->ComputePipelinesCreated() == visited, "a dispatch and the replay both built a compute pipeline: " + std::to_string(device->ComputePipelinesCreated()) + " built for " + std::to_string(visited) + " replayed");
    }
    AgcDriver::Graphics::FlushPipelineJournal();
    std::filesystem::remove(path, error);
    Require(!error, "cannot remove the raced pipelines' journal");
    std::filesystem::rename(aside, path, error);
    Require(!error, "cannot put the journal back after the raced pipelines");
}

std::vector<std::byte> ReadJournal(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    Require(static_cast<bool>(input), "cannot open the journal " + path.string());
    const std::vector<char> bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    std::vector<std::byte> file(bytes.size());
    std::memcpy(file.data(), bytes.data(), bytes.size());
    Require(file.size() > JournalHeaderBytes, "the journal holds no records");
    return file;
}

void WriteJournal(const std::filesystem::path& path, std::span<const std::byte> file) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(file.data()), static_cast<std::streamsize>(file.size()));
    out.close();
    Require(out.good(), "cannot write the journal");
}

std::size_t ForgeJournal(std::vector<std::byte>& file, std::uint64_t front) {
    std::size_t cursor = JournalHeaderBytes;
    std::size_t last = cursor;
    while (cursor + sizeof(JournalRecordHeader) <= file.size()) {
        JournalRecordHeader header{};
        std::memcpy(&header, file.data() + cursor, sizeof(header));
        const auto payload = cursor + sizeof(header);
        Require(header.payloadBytes <= file.size() - payload, "the journal has a torn record");
        const auto bytes = std::span<std::byte>(file.data() + payload, static_cast<std::size_t>(header.payloadBytes));
        if (header.kind == JournalModuleRecord) {
            std::memcpy(bytes.data() + JournalModuleFrontOffset, &front, sizeof(front));
        } else {
            std::memcpy(bytes.data() + bytes.size() - sizeof(front), &front, sizeof(front));
        }
        header.payloadHash = ShaderRecompiler::HashBytes(std::span<const std::byte>(bytes));
        std::memcpy(file.data() + cursor, &header, sizeof(header));
        last = cursor;
        cursor = static_cast<std::size_t>(JournalRecordBytes(header.payloadBytes)) + cursor;
    }
    return last;
}

void DispatchProgram(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> words, const std::vector<std::uint32_t>& code) {
    device.Dispatch(CompileCompute(device, code, words, 32), 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
}

void DispatchCode(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> words, std::uint32_t salt) {
    DispatchProgram(device, words, ComputeCode(salt));
}

void FrontEndChangeTests() {
    using namespace NarrowConstantStoreFixture;
    Block compute(BlockBytes);
    Block target(ColorTargetLayout(Width, Height, ColorTileMode::Linear, 2).Bytes());
    const auto words = AddressWords(compute);
    const std::array<float, 4> red{1.0f, 0.0f, 0.0f, 1.0f};
    constexpr std::uint16_t redTexel = 0x801f;
    const auto path = AgcDriver::Graphics::PipelineJournalPath();
    const std::filesystem::path aside = path.string() + ".front-aside";
    AgcDriver::Graphics::FlushPipelineJournal();
    std::error_code error;
    std::filesystem::copy_file(path, aside, std::filesystem::copy_options::overwrite_existing, error);
    Require(!error, "cannot set the journal aside before the front-end change test");
    std::filesystem::resize_file(path, JournalHeaderBytes, error);
    Require(!error, "cannot empty the journal before the front-end change test");
    const auto otherFront = ShaderRecompiler::ShaderDiskCache::FrontVersion() ^ 0x5a5a5a5a00000001ull;
    auto program = ComputeCode(16);
    {
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device recording under the old front end could not be opened");
        device->WaitForPipelineJournalReplay();
        DispatchCode(*device, words, 30);
        device->WaitIdle();
        AgcDriver::Graphics::FlushPipelineJournal();
        DispatchCode(*device, words, 13);
        DispatchProgram(*device, words, program);
        DispatchCode(*device, words, 0);
        std::memset(target.data, 0, target.bytes);
        Draw(*device, DecodeTarget(target), Program(red));
        DispatchCode(*device, words, 12);
        device->WaitIdle();
        AgcDriver::Graphics::FlushPipelineJournal();
    }
    {
        auto file = ReadJournal(path);
        file.resize(ForgeJournal(file, otherFront));
        WriteJournal(path, file);
    }
    const auto forgedBytes = std::filesystem::file_size(path);
    {
        const auto before = Snapshot();
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device after the front-end change could not be opened");
        device->WaitForPipelineJournalReplay();
        const auto replayed = Snapshot();
        Require(replayed.journal.loadedRecipes == 5 && replayed.journal.carriedRecipes == 5 && replayed.journal.loadedModules == 7 && replayed.journal.droppedRecords == 0, "a journal written under another front end was not loaded whole: " + std::to_string(replayed.journal.loadedRecipes) + " pipelines (" + std::to_string(replayed.journal.carriedRecipes) + " carried), " + std::to_string(replayed.journal.loadedModules) + " modules");
        Require(replayed.journal.replayedGraphics == before.journal.replayedGraphics + 1 && replayed.journal.replayedCompute == before.journal.replayedCompute + 4 && replayed.journal.replayRejected == before.journal.replayRejected && replayed.journal.replayFailed == before.journal.replayFailed, "a journal written under another front end was not replayed");
        DispatchCode(*device, words, 31);
        device->WaitIdle();
        AgcDriver::Graphics::FlushPipelineJournal();
        const auto reindexed = Snapshot();
        const auto created = device->ComputePipelinesCreated();
        std::memset(compute.data, Fill, compute.bytes);
        DispatchCode(*device, words, 0);
        device->WaitIdle();
        ExpectConstantStore(compute, "after a front-end change: the dispatch through the carried pipeline");
        Require(device->ComputePipelinesCreated() == created, "a dispatch whose module the front-end change kept built its pipeline again");
        std::memset(target.data, 0, target.bytes);
        Draw(*device, DecodeTarget(target), Program(red));
        ExpectTexel(*device, target, redTexel, "after a front-end change: the draw through the carried pipeline");
        const auto drawn = Snapshot();
        Require(drawn.store.hits == replayed.store.hits + 1 && drawn.store.misses == replayed.store.misses, "a draw whose modules the front-end change kept did not find the carried pipeline");
        const auto stale = CompileCompute(*device, program, words, 32);
        const auto changed = ComputeCode(17);
        std::ranges::copy(changed, program.begin());
        const auto current = CompileCompute(*device, program, words, 32);
        Require(!(AgcDriver::Graphics::DescribedPipelineIdentity(current) == AgcDriver::Graphics::DescribedPipelineIdentity(stale)), "the changed program kept its identity");
        device->Dispatch(current, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(program.data()));
        device->WaitIdle();
        Require(device->ComputePipelinesCreated() == created + 1, "a program whose module changed since the journal was written used the carried pipeline of its old module");
        AgcDriver::Graphics::FlushPipelineJournal();
        const auto confirmed = Snapshot();
        Require(confirmed.journal.recordedGraphics == reindexed.journal.recordedGraphics + 1 && confirmed.journal.recordedCompute == reindexed.journal.recordedCompute + 2 && confirmed.journal.recordedModules == reindexed.journal.recordedModules + 1 && confirmed.journal.writeFailures == reindexed.journal.writeFailures, "the carried pipelines in use were not recorded again under this front end, or their modules were: " + std::to_string(confirmed.journal.recordedGraphics - reindexed.journal.recordedGraphics) + " graphics, " + std::to_string(confirmed.journal.recordedCompute - reindexed.journal.recordedCompute) + " compute, " + std::to_string(confirmed.journal.recordedModules - reindexed.journal.recordedModules) + " modules recorded");
        Require(std::filesystem::file_size(path) > forgedBytes, "the journal written under another front end was started over");
    }
    SetEnvironment("APS5_PIPELINE_JOURNAL_COMPUTE_ENTRIES", "2");
    {
        const auto before = Snapshot();
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device after the confirmation could not be opened");
        device->WaitForPipelineJournalReplay();
        const auto replayed = Snapshot();
        Require(replayed.journal.loadedRecipes == 7 && replayed.journal.carriedRecipes == 3, "the confirmed pipelines did not replace their carried copies: " + std::to_string(replayed.journal.loadedRecipes) + " pipelines, " + std::to_string(replayed.journal.carriedRecipes) + " carried");
        Require(replayed.journal.replayedCompute == before.journal.replayedCompute + 2 && replayed.journal.replayedGraphics == before.journal.replayedGraphics + 1, "the bounded replay did not build the two newest compute pipelines and the graphics one");
        const auto created = device->ComputePipelinesCreated();
        DispatchCode(*device, words, 0);
        DispatchProgram(*device, words, program);
        device->WaitIdle();
        Require(device->ComputePipelinesCreated() == created, "a confirmed pipeline was cut by the replay limit");
        DispatchCode(*device, words, 13);
        device->WaitIdle();
        Require(device->ComputePipelinesCreated() == created + 1, "a pipeline unused since the front-end change outranked a confirmed one under the replay limit");
        AgcDriver::Graphics::FlushPipelineJournal();
    }
    SetEnvironment("APS5_PIPELINE_JOURNAL_COMPUTE_ENTRIES", "");
    {
        const std::array<std::uint32_t, 5> salts{0, 13, 16, 17, 30};
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device for the stage codec check could not be opened");
        device->WaitForPipelineJournalReplay();
        for (const auto salt : salts) {
            const auto full = CompileCompute(*device, ComputeCode(salt), words, 32);
            ShaderRecompiler::RecompileResult stored;
            Require(AgcDriver::Graphics::DecodePipelineJournalStage(AgcDriver::Graphics::EncodePipelineJournalStage(full), stored), "a compiled compute result's journal stage does not decode");
            const std::array<AgcDriver::Graphics::CompiledShader, 1> fullStage{{{ShaderStage::Compute, &full, 0}}};
            const std::array<AgcDriver::Graphics::CompiledShader, 1> storedStage{{{ShaderStage::Compute, &stored, 0}}};
            Require(stored.Identity() == full.Identity() && AgcDriver::Graphics::DescribedPipelineIdentity(stored) == AgcDriver::Graphics::DescribedPipelineIdentity(full) && stored.spirv == full.spirv && AgcDriver::Graphics::PushConstantStages(storedStage) == AgcDriver::Graphics::PushConstantStages(fullStage), "the journal stage of a compiled compute result keys its pipeline differently from the result");
        }
    }
    AgcDriver::Graphics::FlushPipelineJournal();
    std::filesystem::remove(path, error);
    Require(!error, "cannot remove the front-end change test's journal");
    std::filesystem::rename(aside, path, error);
    Require(!error, "cannot put the journal back after the front-end change test");
}

void IdentityLogTests() {
    using namespace NarrowConstantStoreFixture;
    Block compute(BlockBytes);
    const auto words = AddressWords(compute);
    const auto skipped = ComputeCode(11);
    const auto replayed = ComputeCode(12);
    const auto dispatch = [&](AgcDriver::VulkanDevice& device, const std::vector<std::uint32_t>& code) {
        const auto result = CompileCompute(device, code, words, 32);
        device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
        device.WaitIdle();
    };
    {
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device for the identity log recording could not be opened");
        device->WaitForPipelineJournalReplay();
        dispatch(*device, skipped);
        dispatch(*device, replayed);
        AgcDriver::Graphics::FlushPipelineJournal();
    }
    AgcDriver::ProfilePrint_nid_no_patch("[identity-log] replay\n");
    SetEnvironment("APS5_PIPELINE_JOURNAL_ENTRIES", "0");
    SetEnvironment("APS5_PIPELINE_JOURNAL_COMPUTE_ENTRIES", "1");
    {
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device for the identity log replay could not be opened");
        device->WaitForPipelineJournalReplay();
        const auto created = device->ComputePipelinesCreated();
        dispatch(*device, replayed);
        Require(device->ComputePipelinesCreated() == created, "the newest pipeline was not built by the replay");
        dispatch(*device, skipped);
        Require(device->ComputePipelinesCreated() == created + 1, "the capped pipeline was not built at its first use");
        const auto aheadCode = ComputeCode(14);
        const auto ahead = CompileCompute(*device, aheadCode, words, 32);
        AgcDriver::ProfilePrint_nid_no_patch("[identity-log] ahead\n");
        Require(device->ComputePipelineAhead(ahead) == AgcDriver::VulkanDevice::PipelineAhead::Start, "a new compute pipeline was not handed out for a build ahead");
        device->PrebuildComputePipeline(ahead, reinterpret_cast<std::uintptr_t>(aheadCode.data()));
        Require(device->AwaitComputePipelineAhead(ahead, std::chrono::steady_clock::now() + std::chrono::seconds(10)), "the build ahead did not settle");
        dispatch(*device, aheadCode);
        const auto stagedCode = ComputeCode(15);
        const auto staged = CompileCompute(*device, stagedCode, words, 32);
        AgcDriver::ProfilePrint_nid_no_patch("[identity-log] speculative\n");
        Require(device->ComputePipelineAhead(staged, AgcDriver::VulkanDevice::AheadDemand::Speculative) == AgcDriver::VulkanDevice::PipelineAhead::Start, "a new compute pipeline was not handed out for a speculative build");
        device->PrebuildComputePipeline(staged, reinterpret_cast<std::uintptr_t>(stagedCode.data()));
        Require(device->AwaitComputePipelineAhead(staged, std::chrono::steady_clock::now() + std::chrono::seconds(10)), "the speculative build did not settle");
        dispatch(*device, stagedCode);
        AgcDriver::ProfilePrint_nid_no_patch("[identity-log] end\n");
    }
    AgcDriver::ProfileOutput_nid_no_patch().Flush();
}

void NewestEntriesTests() {
    using namespace NarrowConstantStoreFixture;
    Block compute(BlockBytes);
    const auto words = AddressWords(compute);
    const auto recorded = Snapshot();
    {
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device for the newest entries test could not be opened");
        device->WaitForPipelineJournalReplay();
        for (std::uint32_t salt = 1; salt <= 3; ++salt) {
            const auto code = ComputeCode(salt);
            const auto result = CompileCompute(*device, code, words, 32);
            device->Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
        }
        device->WaitIdle();
        AgcDriver::Graphics::FlushPipelineJournal();
        const auto after = Snapshot();
        Require(after.journal.recordedCompute == recorded.journal.recordedCompute + 3, "the three compute pipelines were not recorded");
    }
    SetEnvironment("APS5_PIPELINE_JOURNAL_ENTRIES", "0");
    SetEnvironment("APS5_PIPELINE_JOURNAL_COMPUTE_ENTRIES", "2");
    const auto before = Snapshot();
    {
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device for the newest entries replay could not be opened");
        device->WaitForPipelineJournalReplay();
        const auto replayed = Snapshot();
        Require(replayed.journal.replayedCompute == before.journal.replayedCompute + 2, "the replay did not build the two newest entries: built " + std::to_string(replayed.journal.replayedCompute - before.journal.replayedCompute) + " compute and " + std::to_string(replayed.journal.replayedGraphics - before.journal.replayedGraphics) + " graphics, " + std::to_string(replayed.journal.replayRejected - before.journal.replayRejected) + " rejected, " + std::to_string(replayed.journal.replayPresent - before.journal.replayPresent) + " present, " + std::to_string(replayed.journal.replaySkipped - before.journal.replaySkipped) + " skipped");
        Require(replayed.journal.replayedGraphics == before.journal.replayedGraphics, "the replay built an entry that is not among the newest");
        const auto created = device->ComputePipelinesCreated();
        const auto newest = ComputeCode(3);
        const auto result = CompileCompute(*device, newest, words, 32);
        device->Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(newest.data()));
        device->WaitIdle();
        Require(device->ComputePipelinesCreated() == created, "the newest pipeline was not built by the replay");
        const auto oldest = ComputeCode(0);
        const auto old = CompileCompute(*device, oldest, words, 32);
        device->Dispatch(old, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(oldest.data()));
        device->WaitIdle();
        Require(device->ComputePipelinesCreated() == created + 1, "the oldest pipeline was built by the replay");
    }
    SetEnvironment("APS5_PIPELINE_JOURNAL_ENTRIES", "1024");
    SetEnvironment("APS5_PIPELINE_JOURNAL_COMPUTE_ENTRIES", "");
}

void EvictionTests() {
    using namespace NarrowConstantStoreFixture;
    const auto path = AgcDriver::Graphics::PipelineJournalPath();
    AgcDriver::Graphics::FlushPipelineJournal();
    constexpr std::size_t Modules = 24;
    constexpr std::size_t ModuleBytes = 64u * 1024u;
    std::vector<std::byte> file;
    for (std::size_t index = 0; index < Modules; ++index) {
        const std::uint64_t low = index + 1u;
        AppendJournalRecord(file, JournalModuleRecord, JournalModulePayload(low, ModuleBytes));
        AppendJournalRecord(file, JournalComputeRecord, JournalComputePayload(low, 0u));
    }
    {
        std::ofstream out(path, std::ios::binary | std::ios::app);
        Require(static_cast<bool>(out), "the synthetic journal records could not be written");
        out.write(reinterpret_cast<const char*>(file.data()), static_cast<std::streamsize>(file.size()));
        out.flush();
        Require(!out.fail(), "the synthetic journal records could not be written");
    }
    Require(std::filesystem::file_size(path) > 1024u * 1024u, "the journal is smaller than the cap");
    const auto before = Snapshot();
    {
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device for the eviction test could not be opened");
        device->WaitForPipelineJournalReplay();
        Block compute(BlockBytes);
        Block target(ColorTargetLayout(Width, Height, ColorTileMode::Linear, 2).Bytes());
        const auto words = AddressWords(compute);
        const auto code = ComputeCode(7);
        const auto result = CompileCompute(*device, code, words, 32);
        device->Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
        device->WaitIdle();
        std::memset(target.data, 0, target.bytes);
        Draw(*device, DecodeTarget(target), Program(std::array<float, 4>{1.0f, 0.0f, 0.0f, 1.0f}));
        device->WaitIdle();
        AgcDriver::Graphics::FlushPipelineJournal();
    }
    const auto after = Snapshot();
    Require(after.journal.evictedRecords > before.journal.evictedRecords, "the journal was not rewritten when it reached its cap: " + std::to_string(after.journal.evictedRecords) + " records evicted, " + std::to_string(after.journal.writeFailures - before.journal.writeFailures) + " write failures");
    const auto size = std::filesystem::file_size(path);
    Require(size <= 1024u * 1024u + 64u * 1024u, "the rewritten journal is larger than the cap");
    const auto identities = ReadJournalComputeIdentities(path);
    Require(!identities.empty(), "the rewritten journal holds no compute pipeline");
    bool newest = false;
    for (const auto& identity : identities) {
        if (identity.low == Modules) newest = true;
        Require(identity.low != 1u, "the oldest pipeline survived the rewrite");
    }
    Require(newest, "the newest pipeline did not survive the rewrite");
}

void EvictionWatermarkTests() {
    using namespace NarrowConstantStoreFixture;
    constexpr std::uint64_t JournalCap = 1024u * 1024u;
    constexpr std::uint64_t RewriteTarget = JournalCap - JournalCap / 4u;
    constexpr std::uint64_t RecordShare = (JournalCap - RewriteTarget) / 4u;
    const auto path = AgcDriver::Graphics::PipelineJournalPath();
    const auto before = Snapshot();
    Block compute(BlockBytes);
    const auto words = AddressWords(compute);
    {
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device for the eviction watermark test could not be opened");
        device->WaitForPipelineJournalReplay();
        for (std::uint32_t salt = 8; salt <= 10; ++salt) {
            auto result = CompileCompute(*device, ComputeCode(salt), words, 32);
            result.stencilReferences.clear();
            const auto module = AgcDriver::Graphics::EncodePipelineJournalStage(result);
            const auto recordBytes = [&](std::uint64_t userWords) { return JournalRecordBytes(JournalModuleHeaderBytes + module.size() + userWords * sizeof(std::uint32_t)) + JournalRecordBytes(JournalComputeBytes); };
            Require(recordBytes(0) <= RecordShare, "the fixture's compute module alone takes " + std::to_string(recordBytes(0)) + " journal bytes, more than the " + std::to_string(RecordShare) + " each record may take after a rewrite");
            auto userWords = (RecordShare - recordBytes(0)) / sizeof(std::uint32_t);
            while (recordBytes(userWords) > RecordShare) --userWords;
            result.stencilReferences.assign(static_cast<std::size_t>(userWords), salt);
            AgcDriver::Graphics::RecordComputePipeline(result, true);
        }
        AgcDriver::Graphics::FlushPipelineJournal();
    }
    const auto after = Snapshot();
    Require(after.journal.recordedCompute == before.journal.recordedCompute + 3, "the records after the rewrite were not recorded");
    Require(after.journal.writeFailures == before.journal.writeFailures, "the records after the rewrite failed to write");
    Require(after.journal.evictedRecords == before.journal.evictedRecords, "three consecutive records after a rewrite triggered another rewrite");
    Require(std::filesystem::file_size(path) <= 1024u * 1024u, "the journal exceeded its cap after the consecutive records");
}

void EvictionKeepsPendingModules() {
    using namespace NarrowConstantStoreFixture;
    const auto path = AgcDriver::Graphics::PipelineJournalPath();
    Block target(ColorTargetLayout(Width, Height, ColorTileMode::Linear, 2).Bytes());
    const auto color = DecodeTarget(target);
    const std::array<float, 4> red{1.0f, 0.0f, 0.0f, 1.0f};
    {
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device for the pending module test could not be opened");
        device->WaitForPipelineJournalReplay();
        std::memset(target.data, 0, target.bytes);
        Draw(*device, color, Program(red));
        device->WaitIdle();
        AgcDriver::Graphics::FlushPipelineJournal();
    }
    constexpr std::size_t FillerBytes = 600u * 1024u;
    {
        std::vector<std::byte> file;
        AppendJournalRecord(file, JournalModuleRecord, JournalModulePayload(0x5a5au, FillerBytes));
        AppendJournalRecord(file, JournalComputeRecord, JournalComputePayload(0x5a5au, FillerBytes));
        std::ofstream out(path, std::ios::binary | std::ios::app);
        Require(static_cast<bool>(out), "the filler records could not be written");
        out.write(reinterpret_cast<const char*>(file.data()), static_cast<std::streamsize>(file.size()));
        out.flush();
        Require(!out.fail(), "the filler records could not be written");
    }
    Require(std::filesystem::file_size(path) > 1024u * 1024u, "the journal is smaller than the cap");
    {
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device for the pending module test could not be opened");
        device->WaitForPipelineJournalReplay();
        std::memset(target.data, 0, target.bytes);
        Draw(*device, color, Program(red), true);
        device->WaitIdle();
        AgcDriver::Graphics::FlushPipelineJournal();
    }
    const auto before = Snapshot();
    {
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device for the pending module replay could not be opened");
        device->WaitForPipelineJournalReplay();
        const auto replayed = Snapshot();
        Require(replayed.journal.replayedGraphics == before.journal.replayedGraphics + 1, "the record written after the eviction was not replayed: " + std::to_string(replayed.journal.replayedGraphics - before.journal.replayedGraphics) + " graphics built, " + std::to_string(replayed.journal.replayRejected - before.journal.replayRejected) + " rejected");
        Require(replayed.journal.replayRejected == before.journal.replayRejected, "the record written after the eviction was rejected: the eviction dropped a module it needed");
    }
}

void OversizedRecordKeepsTheJournal() {
    using namespace NarrowConstantStoreFixture;
    const auto path = AgcDriver::Graphics::PipelineJournalPath();
    Block compute(BlockBytes);
    const auto words = AddressWords(compute);
    {
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device for the oversized record test could not be opened");
        device->WaitForPipelineJournalReplay();
        const auto code = ComputeCode(0);
        const auto result = CompileCompute(*device, code, words, 32);
        device->Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
        device->WaitIdle();
        AgcDriver::Graphics::FlushPipelineJournal();
    }
    const auto before = Snapshot();
    const auto sizeBefore = std::filesystem::file_size(path);
    {
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device for the oversized record test could not be opened");
        device->WaitForPipelineJournalReplay();
        const auto code = ComputeCode(2);
        auto result = CompileCompute(*device, code, words, 32);
        auto inflated = result.spirv.Copy();
        std::uint32_t noise = 0x9e3779b9u;
        for (std::size_t index = 0; index < 400000u; ++index) inflated.push_back(noise = noise * 1664525u + 1013904223u);
        result.spirv = std::move(inflated);
        AgcDriver::Graphics::RecordComputePipeline(result, false);
        AgcDriver::Graphics::FlushPipelineJournal();
    }
    const auto after = Snapshot();
    Require(after.journal.writeFailures == before.journal.writeFailures + 1, "the oversized record was not counted as a write failure");
    Require(std::filesystem::file_size(path) == sizeBefore, "the oversized record emptied the journal: " + std::to_string(sizeBefore) + " bytes became " + std::to_string(std::filesystem::file_size(path)));
    const auto before2 = Snapshot();
    {
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device for the oversized record replay could not be opened");
        device->WaitForPipelineJournalReplay();
        const auto replayed = Snapshot();
        Require(replayed.journal.replayedCompute == before2.journal.replayedCompute + 1, "the record that was in the journal did not survive the oversized one");
    }
}

bool StartedOverUnderHeader(std::span<const std::byte> file, std::span<const std::byte> header) {
    constexpr std::size_t GenerationOffset = 12;
    constexpr std::size_t SourceVersionOffset = 16;
    if (file.size() < JournalHeaderBytes || header.size() != JournalHeaderBytes) return false;
    const auto same = [&](std::size_t begin, std::size_t end) { return std::ranges::equal(file.subspan(begin, end - begin), header.subspan(begin, end - begin)); };
    return same(0, GenerationOffset) && !same(GenerationOffset, SourceVersionOffset) && same(SourceVersionOffset, JournalHeaderBytes);
}

void ReplacedJournalAtTheCapStartsOver() {
    using namespace NarrowConstantStoreFixture;
    constexpr std::size_t SourceVersionOffset = 16;
    const auto path = AgcDriver::Graphics::PipelineJournalPath();
    Block compute(BlockBytes);
    const auto words = AddressWords(compute);
    const auto device = OpenVulkanTestDevice();
    Require(device != nullptr, "the device for the replaced journal test could not be opened");
    device->WaitForPipelineJournalReplay();
    AgcDriver::Graphics::FlushPipelineJournal();
    auto file = ReadJournal(path);
    Require(file.size() >= JournalHeaderBytes, "the journal has no header before it is replaced");
    const std::vector<std::byte> ownHeader(file.begin(), file.begin() + JournalHeaderBytes);
    for (std::size_t index = 0; index < 24u; ++index) {
        const std::uint64_t low = 1000u + index;
        AppendJournalRecord(file, JournalModuleRecord, JournalModulePayload(low, 64u * 1024u));
        AppendJournalRecord(file, JournalComputeRecord, JournalComputePayload(low, 0u));
    }
    std::uint64_t sourceVersion = 0;
    std::memcpy(&sourceVersion, file.data() + SourceVersionOffset, sizeof(sourceVersion));
    sourceVersion ^= 1u;
    std::memcpy(file.data() + SourceVersionOffset, &sourceVersion, sizeof(sourceVersion));
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(file.data()), static_cast<std::streamsize>(file.size()));
        out.flush();
        Require(!out.fail(), "the journal of another build could not be written");
    }
    Require(std::filesystem::file_size(path) > 1024u * 1024u, "the journal of another build is smaller than the cap");
    const auto before = Snapshot();
    const auto code = ComputeCode(40);
    const auto result = CompileCompute(*device, code, words, 32);
    device->Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device->WaitIdle();
    AgcDriver::Graphics::FlushPipelineJournal();
    const auto after = Snapshot();
    Require(after.journal.writeFailures == before.journal.writeFailures, "a journal replaced by another build at the cap dropped a record: " + std::to_string(after.journal.writeFailures - before.journal.writeFailures) + " write failures");
    const auto rewritten = ReadJournal(path);
    Require(StartedOverUnderHeader(rewritten, ownHeader) && rewritten.size() < 1024u * 1024u, "a journal replaced by another build was not started over under this build's header");
    const auto identities = ReadJournalComputeIdentities(path);
    Require(std::ranges::find(identities, AgcDriver::Graphics::DescribedPipelineIdentity(result)) != identities.end(), "the journal started over does not hold the new pipeline");
    for (const auto& identity : identities) Require(identity.low < 1000u || identity.low >= 1024u, "a record of the replaced journal survived the start over");
}

struct JournalRecordCopy {
    std::uint32_t kind;
    std::vector<std::byte> payload;
};

std::vector<JournalRecordCopy> ReadJournalRecords(std::span<const std::byte> file) {
    std::vector<JournalRecordCopy> records;
    std::size_t cursor = JournalHeaderBytes;
    while (cursor + sizeof(JournalRecordHeader) <= file.size()) {
        JournalRecordHeader header{};
        std::memcpy(&header, file.data() + cursor, sizeof(header));
        const auto payload = cursor + sizeof(header);
        Require(header.payloadBytes <= file.size() - payload, "the journal has a torn record");
        records.push_back({header.kind, std::vector<std::byte>(file.begin() + static_cast<std::ptrdiff_t>(payload), file.begin() + static_cast<std::ptrdiff_t>(payload + header.payloadBytes))});
        cursor = static_cast<std::size_t>(JournalRecordBytes(header.payloadBytes)) + cursor;
    }
    return records;
}

bool HoldsComputeRecord(const JournalRecordCopy& record, const ShaderRecompiler::PipelineIdentity& identity) {
    if (record.kind != JournalComputeRecord || record.payload.size() < JournalComputeBytes) return false;
    ShaderRecompiler::PipelineIdentity held;
    std::memcpy(&held.low, record.payload.data(), sizeof(held.low));
    std::memcpy(&held.high, record.payload.data() + 8, sizeof(held.high));
    return held == identity;
}

void FrontEndReturnKeepsRecency() {
    using namespace NarrowConstantStoreFixture;
    Block compute(BlockBytes);
    const auto words = AddressWords(compute);
    const auto path = AgcDriver::Graphics::PipelineJournalPath();
    const auto otherFront = ShaderRecompiler::ShaderDiskCache::FrontVersion() ^ 0x5a5a5a5a00000001ull;
    ShaderRecompiler::PipelineIdentity returning;
    {
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device recording before the front-end return could not be opened");
        device->WaitForPipelineJournalReplay();
        returning = AgcDriver::Graphics::DescribedPipelineIdentity(CompileCompute(*device, ComputeCode(50), words, 32));
        DispatchCode(*device, words, 50);
        device->WaitIdle();
        AgcDriver::Graphics::FlushPipelineJournal();
        DispatchCode(*device, words, 51);
        device->WaitIdle();
        AgcDriver::Graphics::FlushPipelineJournal();
    }
    {
        const auto file = ReadJournal(path);
        std::vector<std::byte> forged(file.begin(), file.begin() + JournalHeaderBytes);
        bool copied = false;
        for (auto& record : ReadJournalRecords(file)) {
            const bool own = HoldsComputeRecord(record, returning);
            AppendJournalRecord(forged, record.kind, record.payload);
            if (!own) continue;
            std::memcpy(record.payload.data() + record.payload.size() - sizeof(otherFront), &otherFront, sizeof(otherFront));
            AppendJournalRecord(forged, record.kind, record.payload);
            copied = true;
        }
        Require(copied, "the pipeline used before the front-end return was not recorded");
        WriteJournal(path, forged);
    }
    {
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device back on the earlier front end could not be opened");
        device->WaitForPipelineJournalReplay();
        const auto replayed = Snapshot();
        Require(replayed.journal.loadedRecipes == 2 && replayed.journal.carriedRecipes == 1, "a recipe last recorded under another front end was not loaded as carried: " + std::to_string(replayed.journal.loadedRecipes) + " pipelines, " + std::to_string(replayed.journal.carriedRecipes) + " carried");
        DispatchCode(*device, words, 50);
        device->WaitIdle();
        AgcDriver::Graphics::FlushPipelineJournal();
        const auto confirmed = Snapshot();
        Require(confirmed.journal.recordedCompute == replayed.journal.recordedCompute + 1, "a pipeline used again under an earlier front end was not recorded after the other front end's copy");
        const auto records = ReadJournalRecords(ReadJournal(path));
        Require(!records.empty() && HoldsComputeRecord(records.back(), returning), "the pipeline used again under an earlier front end is not the newest record");
    }
    SetEnvironment("APS5_PIPELINE_JOURNAL_COMPUTE_ENTRIES", "1");
    {
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device after the front-end return could not be opened");
        device->WaitForPipelineJournalReplay();
        const auto replayed = Snapshot();
        Require(replayed.journal.carriedRecipes == 0, "the copy recorded on returning to an earlier front end did not replace the other front end's copy: " + std::to_string(replayed.journal.carriedRecipes) + " carried");
        const auto created = device->ComputePipelinesCreated();
        DispatchCode(*device, words, 50);
        device->WaitIdle();
        Require(device->ComputePipelinesCreated() == created, "the replay limit cut the pipeline used last, on returning to an earlier front end");
        AgcDriver::Graphics::FlushPipelineJournal();
    }
    SetEnvironment("APS5_PIPELINE_JOURNAL_COMPUTE_ENTRIES", "");
}

void FrontEndReturnRefreshesUnchangedRecipes() {
    using namespace NarrowConstantStoreFixture;
    Block compute(BlockBytes);
    const auto words = AddressWords(compute);
    const auto path = AgcDriver::Graphics::PipelineJournalPath();
    const auto front = ShaderRecompiler::ShaderDiskCache::FrontVersion();
    const auto otherFront = front ^ 0x5a5a5a5a00000001ull;
    ShaderRecompiler::PipelineIdentity returning;
    ShaderRecompiler::PipelineIdentity other;
    {
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device recording two pipelines before the front-end return could not be opened");
        device->WaitForPipelineJournalReplay();
        returning = AgcDriver::Graphics::DescribedPipelineIdentity(CompileCompute(*device, ComputeCode(50), words, 32));
        other = AgcDriver::Graphics::DescribedPipelineIdentity(CompileCompute(*device, ComputeCode(51), words, 32));
        DispatchCode(*device, words, 50);
        DispatchCode(*device, words, 51);
        device->WaitIdle();
        AgcDriver::Graphics::FlushPipelineJournal();
    }
    {
        const auto file = ReadJournal(path);
        std::vector<std::byte> forged(file.begin(), file.begin() + JournalHeaderBytes);
        std::vector<std::byte> returningPayload;
        std::vector<std::byte> otherPayload;
        for (const auto& record : ReadJournalRecords(file)) {
            if (record.kind == JournalModuleRecord) AppendJournalRecord(forged, record.kind, record.payload);
            if (HoldsComputeRecord(record, returning)) returningPayload = record.payload;
            if (HoldsComputeRecord(record, other)) otherPayload = record.payload;
        }
        Require(!returningPayload.empty() && !otherPayload.empty(), "the two pipelines before the front-end return were not recorded");
        const auto tagged = [](std::vector<std::byte> payload, std::uint64_t version) {
            std::memcpy(payload.data() + payload.size() - sizeof(version), &version, sizeof(version));
            return payload;
        };
        AppendJournalRecord(forged, JournalComputeRecord, tagged(returningPayload, front));
        AppendJournalRecord(forged, JournalComputeRecord, tagged(otherPayload, front));
        AppendJournalRecord(forged, JournalComputeRecord, tagged(otherPayload, otherFront));
        WriteJournal(path, forged);
    }
    {
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device using one pipeline after the front-end return could not be opened");
        device->WaitForPipelineJournalReplay();
        const auto replayed = Snapshot();
        DispatchCode(*device, words, 50);
        device->WaitIdle();
        AgcDriver::Graphics::FlushPipelineJournal();
        Require(Snapshot().journal.recordedCompute == replayed.journal.recordedCompute + 1, "a pipeline used after returning to an earlier front end kept its place before a pipeline only the other front end used");
        const auto records = ReadJournalRecords(ReadJournal(path));
        Require(!records.empty() && HoldsComputeRecord(records.back(), returning), "the pipeline used after the front-end return is not the newest record");
        const auto again = CompileCompute(*device, ComputeCode(50), words, 32);
        const std::array<AgcDriver::Graphics::CompiledShader, 1> stages{{{ShaderRecompiler::ShaderStage::Compute, &again, 0}}};
        AgcDriver::Graphics::RecordComputePipeline(again, AgcDriver::Graphics::PushConstantStages(stages) != 0);
        AgcDriver::Graphics::FlushPipelineJournal();
        Require(ReadJournalRecords(ReadJournal(path)).size() == records.size(), "a pipeline already recorded after the front-end return was recorded again");
    }
    SetEnvironment("APS5_PIPELINE_JOURNAL_COMPUTE_ENTRIES", "1");
    {
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device replaying one pipeline after the front-end return could not be opened");
        device->WaitForPipelineJournalReplay();
        const auto created = device->ComputePipelinesCreated();
        DispatchCode(*device, words, 50);
        device->WaitIdle();
        Require(device->ComputePipelinesCreated() == created, "the replay limit kept a pipeline only the other front end used over the one used last");
        AgcDriver::Graphics::FlushPipelineJournal();
    }
    SetEnvironment("APS5_PIPELINE_JOURNAL_COMPUTE_ENTRIES", "");
}

void DeletedJournalStartsOverWithItsModules() {
    using namespace NarrowConstantStoreFixture;
    Block compute(BlockBytes);
    const auto words = AddressWords(compute);
    const auto path = AgcDriver::Graphics::PipelineJournalPath();
    const auto device = OpenVulkanTestDevice();
    Require(device != nullptr, "the device for the deleted journal test could not be opened");
    device->WaitForPipelineJournalReplay();
    const auto result = CompileCompute(*device, ComputeCode(58), words, 32);
    AgcDriver::Graphics::RecordComputePipeline(result, false);
    AgcDriver::Graphics::FlushPipelineJournal();
    Require(std::filesystem::exists(path), "no journal was written before it is deleted");
    std::error_code error;
    Require(std::filesystem::remove(path, error) && !error, "cannot delete the journal");
    AgcDriver::Graphics::RecordComputePipeline(result, true);
    AgcDriver::Graphics::FlushPipelineJournal();
    const auto records = ReadJournalRecords(ReadJournal(path));
    Require(std::ranges::count_if(records, [](const auto& record) { return record.kind == JournalComputeRecord; }) == 1, "the pipeline recorded after the journal was deleted is missing");
    Require(std::ranges::count_if(records, [](const auto& record) { return record.kind == JournalModuleRecord; }) == 1, "a journal started after the old one was deleted lacks the module its pipeline needs");
}

void FailedAppendIsRetried() {
    using namespace NarrowConstantStoreFixture;
    Block compute(BlockBytes);
    const auto words = AddressWords(compute);
    const auto path = AgcDriver::Graphics::PipelineJournalPath();
    const std::filesystem::path lock = path.string() + ".lock";
    const auto device = OpenVulkanTestDevice();
    Require(device != nullptr, "the device for the failed append test could not be opened");
    device->WaitForPipelineJournalReplay();
    AgcDriver::Graphics::FlushPipelineJournal();
    const auto failed = AgcDriver::Graphics::DescribedPipelineIdentity(CompileCompute(*device, ComputeCode(52), words, 32));
    const auto later = AgcDriver::Graphics::DescribedPipelineIdentity(CompileCompute(*device, ComputeCode(53), words, 32));
    std::error_code error;
    std::filesystem::remove(lock, error);
    Require(std::filesystem::create_directory(lock, error) && !error, "cannot put a directory where the journal lock goes");
    const auto before = Snapshot();
    DispatchCode(*device, words, 52);
    device->WaitIdle();
    AgcDriver::Graphics::FlushPipelineJournal();
    Require(Snapshot().journal.writeFailures > before.journal.writeFailures, "an append while the journal could not be locked was not reported as failed");
    const auto locked = ReadJournalComputeIdentities(path);
    Require(std::ranges::find(locked, failed) == locked.end(), "a pipeline was recorded while the journal could not be locked");
    std::filesystem::remove(lock, error);
    Require(!error, "cannot remove the directory at the journal lock");
    DispatchCode(*device, words, 53);
    device->WaitIdle();
    AgcDriver::Graphics::FlushPipelineJournal();
    const auto identities = ReadJournalComputeIdentities(path);
    Require(std::ranges::find(identities, later) != identities.end(), "the pipeline recorded after the journal could be locked again is missing");
    Require(std::ranges::find(identities, failed) != identities.end(), "a pipeline whose append failed while the journal could not be locked was not recorded once it could be");
    Require(std::ranges::find(identities, failed) < std::ranges::find(identities, later), "a retried record was written after a pipeline used later");
}

struct ParkedRecord {
    std::filesystem::path lock = AgcDriver::Graphics::PipelineJournalPath().string() + ".lock";
    ShaderRecompiler::PipelineIdentity identity;

    ParkedRecord(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> words, std::uint32_t salt) {
        AgcDriver::Graphics::FlushPipelineJournal();
        identity = AgcDriver::Graphics::DescribedPipelineIdentity(CompileCompute(device, ComputeCode(salt), words, 32));
        std::error_code error;
        std::filesystem::remove(lock, error);
        Require(std::filesystem::create_directory(lock, error) && !error, "cannot put a directory where the journal lock goes");
        const auto before = Snapshot();
        DispatchCode(device, words, salt);
        device.WaitIdle();
        AgcDriver::Graphics::FlushPipelineJournal();
        Require(Snapshot().journal.writeFailures > before.journal.writeFailures, "an append while the journal could not be locked was not reported as failed");
    }

    void Unlock() const {
        std::error_code error;
        std::filesystem::remove(lock, error);
        Require(!error, "cannot remove the directory at the journal lock");
    }
};

void FlushWritesParkedRecords() {
    using namespace NarrowConstantStoreFixture;
    Block compute(BlockBytes);
    const auto words = AddressWords(compute);
    const auto device = OpenVulkanTestDevice();
    Require(device != nullptr, "the device for the flushed retry test could not be opened");
    device->WaitForPipelineJournalReplay();
    const ParkedRecord parked(*device, words, 60);
    parked.Unlock();
    AgcDriver::Graphics::FlushPipelineJournal();
    const auto identities = ReadJournalComputeIdentities(AgcDriver::Graphics::PipelineJournalPath());
    Require(std::ranges::find(identities, parked.identity) != identities.end(), "flushing the journal left a record whose append had failed unwritten");
}

void InputTrafficKeepsRetrying() {
    using namespace NarrowConstantStoreFixture;
    Block compute(BlockBytes);
    const auto words = AddressWords(compute);
    const auto device = OpenVulkanTestDevice();
    Require(device != nullptr, "the device for the input traffic test could not be opened");
    device->WaitForPipelineJournalReplay();
    const ParkedRecord parked(*device, words, 61);
    const auto before = Snapshot();
    parked.Unlock();
    const auto done = std::make_shared<std::atomic<std::uint64_t>>(0);
    std::uint64_t submitted = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    while (Snapshot().journal.recordedCompute == before.journal.recordedCompute && std::chrono::steady_clock::now() < deadline) {
        while (submitted - done->load() < 8u) {
            Require(AgcDriver::Graphics::RunOnPipelineJournalWriter([done] {
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                done->fetch_add(1);
            }, 1u), "the journal writer refused an input job");
            ++submitted;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    Require(Snapshot().journal.recordedCompute == before.journal.recordedCompute + 1, "a record whose append had failed was not retried while input jobs kept arriving");
    AgcDriver::Graphics::FlushPipelineJournal();
    const auto identities = ReadJournalComputeIdentities(AgcDriver::Graphics::PipelineJournalPath());
    Require(std::ranges::find(identities, parked.identity) != identities.end(), "the record retried between input jobs is missing from the journal");
}

void RetryKeepsAnotherRunsJournal(std::size_t headerOffset, const std::string& owner, std::uint32_t salt) {
    using namespace NarrowConstantStoreFixture;
    Block compute(BlockBytes);
    const auto words = AddressWords(compute);
    const auto path = AgcDriver::Graphics::PipelineJournalPath();
    const auto device = OpenVulkanTestDevice();
    Require(device != nullptr, "the device for the foreign journal retry test could not be opened");
    device->WaitForPipelineJournalReplay();
    DispatchCode(*device, words, salt);
    device->WaitIdle();
    AgcDriver::Graphics::FlushPipelineJournal();
    const ParkedRecord parked(*device, words, salt + 1u);
    auto file = ReadJournal(path);
    std::uint64_t field = 0;
    std::memcpy(&field, file.data() + headerOffset, sizeof(field));
    field ^= 1u;
    std::memcpy(file.data() + headerOffset, &field, sizeof(field));
    AppendJournalRecord(file, JournalModuleRecord, JournalModulePayload(4000u, 1024u));
    AppendJournalRecord(file, JournalComputeRecord, JournalComputePayload(4000u, 0u));
    WriteJournal(path, file);
    parked.Unlock();
    AgcDriver::Graphics::FlushPipelineJournal();
    Require(ReadJournal(path) == file, "retrying a failed append replaced the journal of " + owner);
    const auto live = AgcDriver::Graphics::DescribedPipelineIdentity(CompileCompute(*device, ComputeCode(salt + 2u), words, 32));
    DispatchCode(*device, words, salt + 2u);
    device->WaitIdle();
    AgcDriver::Graphics::FlushPipelineJournal();
    const auto identities = ReadJournalComputeIdentities(path);
    Require(std::ranges::find(identities, live) != identities.end(), "a new pipeline did not start the journal of " + owner + " over");
    Require(std::ranges::find(identities, parked.identity) == identities.end(), "a record dropped for the journal of " + owner + " was written later");
}

void ForeignDeviceHeaderStartsOver() {
    using namespace NarrowConstantStoreFixture;
    constexpr std::size_t DeviceOffset = 24;
    Block compute(BlockBytes);
    const auto words = AddressWords(compute);
    const auto path = AgcDriver::Graphics::PipelineJournalPath();
    const auto device = OpenVulkanTestDevice();
    Require(device != nullptr, "the device for the foreign header test could not be opened");
    device->WaitForPipelineJournalReplay();
    DispatchCode(*device, words, 54);
    device->WaitIdle();
    AgcDriver::Graphics::FlushPipelineJournal();
    auto file = ReadJournal(path);
    Require(file.size() >= JournalHeaderBytes, "the journal has no header before another run starts it over");
    const std::vector<std::byte> ownHeader(file.begin(), file.begin() + JournalHeaderBytes);
    const auto indexedBytes = file.size();
    std::uint64_t fingerprint = 0;
    std::memcpy(&fingerprint, file.data() + DeviceOffset, sizeof(fingerprint));
    fingerprint ^= 1u;
    std::memcpy(file.data() + DeviceOffset, &fingerprint, sizeof(fingerprint));
    file.resize(JournalHeaderBytes);
    for (std::uint64_t low = 2000u; file.size() < indexedBytes + 4096u; ++low) {
        AppendJournalRecord(file, JournalModuleRecord, JournalModulePayload(low, 1024u));
        AppendJournalRecord(file, JournalComputeRecord, JournalComputePayload(low, 0u));
    }
    WriteJournal(path, file);
    const auto added = AgcDriver::Graphics::DescribedPipelineIdentity(CompileCompute(*device, ComputeCode(55), words, 32));
    const auto before = Snapshot();
    DispatchCode(*device, words, 55);
    device->WaitIdle();
    AgcDriver::Graphics::FlushPipelineJournal();
    Require(Snapshot().journal.writeFailures == before.journal.writeFailures, "a journal started over by a run on another device configuration dropped this run's record");
    const auto rewritten = ReadJournal(path);
    Require(StartedOverUnderHeader(rewritten, ownHeader), "a record was appended under the header of a run on another device configuration");
    const auto identities = ReadJournalComputeIdentities(path);
    Require(std::ranges::find(identities, added) != identities.end(), "the journal started over does not hold this run's new pipeline");
    for (const auto& identity : identities) Require(identity.low < 2000u || identity.low >= 3000u, "a record of the other configuration's journal survived the start over");
}

std::string ReadFileBytes(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    Require(input.is_open(), "could not open " + path.string());
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

std::map<std::filesystem::path, std::string> PipelineBlobs(const std::filesystem::path& directory) {
    std::map<std::filesystem::path, std::string> blobs;
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        const auto name = entry.path().filename().string();
        if (name.starts_with("vk-pipelines-") && name.ends_with(".bin")) blobs.emplace(entry.path().filename(), ReadFileBytes(entry.path()));
    }
    return blobs;
}

std::size_t DriverCacheBytes(const AgcDriver::VulkanDevice& device) {
    const auto context = device.graphicsContext();
    Require(context.pipelineCache != VK_NULL_HANDLE, "the recording device has no pipeline cache");
    const auto getData = context.Function<PFN_vkGetPipelineCacheData>("vkGetPipelineCacheData");
    std::size_t bytes = 0;
    Require(getData(context.device, context.pipelineCache, &bytes, nullptr) == VK_SUCCESS, "the driver did not name the size of its pipeline cache");
    std::vector<std::byte> data(bytes);
    Require(getData(context.device, context.pipelineCache, &bytes, data.data()) >= VK_SUCCESS, "the driver did not return its pipeline cache");
    return bytes;
}

void CompileOnlyReplayTests() {
    using namespace NarrowConstantStoreFixture;
    using CompileOnly = AgcDriver::VulkanDevice::CompileOnly;
    const auto journalPath = AgcDriver::Graphics::PipelineJournalPath();
    Block compute(BlockBytes);
    Block target(ColorTargetLayout(Width, Height, ColorTileMode::Linear, 2).Bytes());
    const std::array<float, 4> red{1.0f, 0.0f, 0.0f, 1.0f};
    std::optional<ShaderRecompiler::DescriptorTargetLimits> recordedLimits;
    bool driverHasCache = false;
    {
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the journal recording device could not be opened");
        device->WaitForPipelineJournalReplay();
        recordedLimits = device->Target().descriptorLimits;
        Require(recordedLimits.has_value() == ShaderRecompiler::PipelineSpecialization::RuntimeDescriptorFields(true), "the recording device's descriptor limits do not follow APS5_RUNTIME_DESCRIPTOR_FIELDS");
        const auto code = ComputeCode(0);
        device->Dispatch(CompileCompute(*device, code, AddressWords(compute), 32), 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
        Draw(*device, DecodeTarget(target), Program(red));
        device->WaitIdle();
        AgcDriver::Graphics::FlushPipelineJournal();
        driverHasCache = DriverCacheBytes(*device) >= sizeof(VkPipelineCacheHeaderVersionOne);
    }
    const auto directory = journalPath.parent_path();
    for (const auto& [name, bytes] : PipelineBlobs(directory)) std::filesystem::remove(directory / name);
    if (!driverHasCache) std::puts("the driver returns no pipeline cache with a whole header: the compile-only device's file is not checked");
    const auto journalBytes = ReadFileBytes(journalPath);
    const auto before = Snapshot();
    {
        AgcDriver::VulkanDevice warm(CompileOnly{CompileOnly::Warm::Build});
        Require(warm.Target().descriptorLimits == recordedLimits, "a compile-only device describes other descriptor limits than the recording device");
        const auto totals = warm.WarmPipelineJournal();
        Require(totals.needed == 1 && totals.created == 1 && totals.skipped == 0 && totals.refused == 0, "the compile-only device did not create its one compute pipeline");
        const auto after = Snapshot();
        Require(after.journal.replaySkipped == before.journal.replaySkipped + 1 && after.journal.replayFailed == before.journal.replayFailed && after.journal.replayRejected == before.journal.replayRejected, "compile-only replay did not skip exactly the graphics record");
        Require(warm.ComputePipelinesCreated() == 1, "the compile-only device did not count its compute pipeline");
        const auto code = ComputeCode(0);
        const auto shader = CompileCompute(warm, code, AddressWords(compute), 32);
        const std::array<AgcDriver::Graphics::CompiledShader, 1> stages{{{ShaderRecompiler::ShaderStage::Compute, &shader, 0}}};
        const bool push = AgcDriver::Graphics::PushConstantStages(stages) != 0;
        Require(warm.ReplayComputePipeline(shader, push) == AgcDriver::Graphics::ComputePipelineReplayStatus::Built &&
                warm.HasComputePipeline(shader), "compile-only replay did not retain the compute pipeline for teardown");
    }
    Require(ReadFileBytes(journalPath) == journalBytes, "compile-only build changed the journal");
    const auto blobs = PipelineBlobs(directory);
    Require(!driverHasCache || std::ranges::any_of(blobs, [](const auto& blob) { return !blob.second.empty(); }), "the compile-only device did not save its pipeline cache");
    {
        AgcDriver::VulkanDevice dryRun(CompileOnly{CompileOnly::Warm::DryRun});
        const auto totals = dryRun.WarmPipelineJournal();
        Require(totals.needed == 1 && totals.created == 0 && totals.unprobed == 1, "the dry run did not list its one compute pipeline without creating it");
        Require(dryRun.ComputePipelinesCreated() == 0, "the dry run counted a created pipeline");
    }
    Require(ReadFileBytes(journalPath) == journalBytes, "dry-run changed the journal");
    Require(PipelineBlobs(directory) == blobs, "dry-run changed the pipeline cache");
    {
        AgcDriver::VulkanDevice probe(CompileOnly{CompileOnly::Warm::DryRun, true});
        const auto totals = probe.WarmPipelineJournal();
        Require(totals.needed == 1 && totals.created == 0, "the probe did not list its one compute pipeline without compilation");
        if (probe.ProbesPipelineCompiles()) Require(totals.resident + totals.wouldCompile == 1, "the probe did not classify the warmed pipeline");
        else Require(totals.unprobed == 1, "the probe did not report unknown residency");
        Require(probe.ComputePipelinesCreated() == 0, "the probe counted a created pipeline");
    }
    Require(ReadFileBytes(journalPath) == journalBytes, "probe changed the journal");
    Require(PipelineBlobs(directory) == blobs, "probe changed the pipeline cache");
    SetEnvironment("APS5_BINDLESS_IMAGES", "1");
    {
        const auto runtime = OpenVulkanTestDevice();
        Require(runtime != nullptr, "the runtime device requesting the bindless heap could not be opened");
        runtime->WaitForPipelineJournalReplay();
        AgcDriver::VulkanDevice heap(CompileOnly{CompileOnly::Warm::Build});
        Require(heap.Target().descriptorLimits == runtime->Target().descriptorLimits, "a compile-only device requesting the bindless heap describes other descriptor limits than the runtime device");
        Require(heap.BindlessUnsupportedReason() == runtime->BindlessUnsupportedReason() && heap.Target().bindlessImages == runtime->Target().bindlessImages,
                "a compile-only device requesting the bindless heap decided differently from the runtime device: '" + heap.BindlessUnsupportedReason() + "' and '" + runtime->BindlessUnsupportedReason() + "'");
    }
    SetEnvironment("APS5_BINDLESS_IMAGES", "");
}

void ComputeInputIdentityTests() {
    using namespace NarrowConstantStoreFixture;
    namespace Inputs = AgcDriver::Graphics;
    const auto device = OpenVulkanTestDevice();
    Require(device != nullptr, "the journal recording device could not be opened");
    device->WaitForPipelineJournalReplay();
    Block compute(BlockBytes);
    const auto code = ComputeCode(0);
    Inputs::PipelineInputRequest request;
    const auto result = CompileCompute(*device, code, AddressWords(compute), 32, &request.request);
    device->Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device->WaitIdle();
    Inputs::FlushPipelineJournal();
    const auto journalPath = Inputs::PipelineJournalPath();
    const auto journal = Inputs::ReadJournalPipelineRecipes(journalPath);
    Require(journal && journal->compute.size() == 1, "the journal reader did not find the one recorded compute recipe");
    const auto identity = journal->compute.front().identity;
    const bool pushConstants = journal->compute.front().pushConstants;
    Require(journal->compute.front().buildVersions == std::vector{ShaderRecompiler::ShaderDiskCache::BuildVersion()}, "the journal reader did not name the build that recorded the compute recipe");
    Require(identity == Inputs::DescribedPipelineIdentity(result), "the journal reader changed the compute pipeline identity");

    const auto decoded = ShaderRecompiler::RequestSerializer{}.Deserialize(request.request);
    request.target = Inputs::PipelineInputTargetFields(decoded.request.target);
    request.context = Inputs::PipelineInputContextFields(decoded.request.context);
    request.sourceVersion = ShaderRecompiler::ShaderDiskCache::BuildVersion();
    request.output = identity;
    request.id = Inputs::PipelineRequestInputId(request);
    Inputs::PipelineInputCompute recipe{Inputs::ComputePipelineInputId(request.id), request.id, pushConstants, identity};
    const auto inputsPath = journalPath.parent_path() / "compute.inputs";
    const auto writeStore = [&](bool includeRequest, bool duplicateRecipe = false) {
        std::ofstream out(inputsPath, std::ios::binary | std::ios::trunc);
        const auto write = [&](const std::vector<std::byte>& bytes) {
            out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        };
        write(Inputs::EncodePipelineInputsHeader());
        if (includeRequest) write(Inputs::EncodePipelineInputRequest(request));
        write(Inputs::EncodePipelineInputCompute(recipe));
        if (duplicateRecipe) write(Inputs::EncodePipelineInputCompute(recipe));
        out.flush();
        Require(static_cast<bool>(out), "the input store fixture could not be written");
    };
    const auto check = [&] { return AgcDriver::Tools::CheckPipelineInputs({inputsPath, journalPath}); };
    writeStore(true);
    const auto matched = check();
    Require(matched.readable && matched.compute == 1 && matched.matched == 1, "the recorded compute input did not match its journal recipe");
    {
        std::ofstream out(inputsPath, std::ios::binary | std::ios::app);
        auto unrelated = request;
        unrelated.stage = ShaderRecompiler::ShaderStage::Vertex;
        unrelated.request.assign(std::size_t{64} << 20u, 'A');
        for (char marker = '0'; marker < '9'; ++marker) {
            unrelated.request.back() = marker;
            unrelated.id = Inputs::PipelineRequestInputId(unrelated);
            const auto bytes = Inputs::EncodePipelineInputRequest(unrelated);
            out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        }
        out.close();
        Require(static_cast<bool>(out), "the large decoded input fixture could not be written");
    }
    const auto streamed = check();
    Require(streamed.readable && streamed.matched == 1, "unrelated decoded requests hid a matching compute input");
    writeStore(true);
    {
        const std::array portableCode{0xbf810000u};
        const std::vector<std::byte> portableMemory(64u * 1024u);
        const std::array regions{ShaderRecompiler::MemoryRegion{0x70000, portableMemory}};
        ShaderRecompiler::RecompileRequest portable{};
        portable.shader = {ShaderRecompiler::ShaderStage::Compute, 0x3000, portableCode, 0, {}};
        portable.context.waveSize = 64;
        portable.context.compute.emplace();
        portable.context.memory = regions;
        Require(Inputs::AppendPortableComputeInput(inputsPath, Inputs::MakePortableComputeInput(portable, portable.shader, {}, false, false)),
                "the portable record fixture could not be appended");
    }
    const auto withPortable = check();
    Require(withPortable.readable && withPortable.matched == 1 && withPortable.portable == 1, "a portable record hid a matching compute input or was not reported");
    Inputs::SetPipelineInputsReadLimitForTest(4096u);
    const auto displacedPortable = check();
    Inputs::SetPipelineInputsReadLimitForTest(std::size_t{512} << 20u);
    Require(displacedPortable.readable && displacedPortable.matched == 1 && displacedPortable.portable == 1,
            "a portable record above the read limit made the store unreadable or was not reported");
    writeStore(true, true);
    Require(check().matched == 1, "a repeated compute record hid its matching request");
    const auto otherFront = ShaderRecompiler::ShaderDiskCache::FrontVersion() ^ 0x5a5a5a5a00000001ull;
    request.sourceVersion = ShaderRecompiler::ShaderDiskCache::BuildVersionFor(ShaderRecompiler::ShaderDiskCache::SourceVersion(), otherFront);
    writeStore(true);
    const auto otherBuild = check();
    Require(otherBuild.readable && otherBuild.compute == 1 && otherBuild.matched == 0, "an input recorded under another front end matched a recipe that front end did not record");
    {
        const auto original = ReadJournal(journalPath);
        auto carried = original;
        for (auto& record : ReadJournalRecords(original)) {
            if (record.kind != JournalComputeRecord) continue;
            std::memcpy(record.payload.data() + record.payload.size() - sizeof(otherFront), &otherFront, sizeof(otherFront));
            AppendJournalRecord(carried, record.kind, record.payload);
        }
        WriteJournal(journalPath, carried);
        const auto bothBuilds = check();
        Require(bothBuilds.readable && bothBuilds.compute == 1 && bothBuilds.matched == 1, "an input did not match the recipe its own front end recorded");
        WriteJournal(journalPath, original);
    }
    request.sourceVersion = ShaderRecompiler::ShaderDiskCache::BuildVersion();
    recipe.pushConstants = !pushConstants;
    writeStore(true);
    const auto mismatchedPush = check();
    Require(mismatchedPush.readable && mismatchedPush.compute == 1 && mismatchedPush.matched == 0, "an input with different push constants matched the journal or was not read");
    recipe.pushConstants = pushConstants;
    writeStore(false);
    const auto missingRequest = check();
    Require(missingRequest.readable && missingRequest.compute == 1 && missingRequest.matched == 0, "a compute input without its request matched the journal or was not read");
    writeStore(true);
    const auto journalSize = std::filesystem::file_size(journalPath);
    {
        std::ofstream torn(journalPath, std::ios::binary | std::ios::app);
        torn.put('x');
        torn.close();
        Require(static_cast<bool>(torn), "the torn journal fixture could not be written");
    }
    Require(!check().readable, "a torn journal was accepted as complete");
    std::filesystem::resize_file(journalPath, journalSize);
    {
        std::ofstream torn(inputsPath, std::ios::binary | std::ios::app);
        torn.put('x');
    }
    Require(!check().readable, "a torn input store was accepted as complete");
}

std::uint64_t PeakResidentBytes() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS counters{};
    counters.cb = sizeof(counters);
    Require(K32GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)) != 0, "the process memory counters could not be read");
    return static_cast<std::uint64_t>(counters.PeakWorkingSetSize);
#else
    rusage usage{};
    Require(getrusage(RUSAGE_SELF, &usage) == 0, "the process resource usage could not be read");
#ifdef __APPLE__
    return static_cast<std::uint64_t>(usage.ru_maxrss);
#else
    return static_cast<std::uint64_t>(usage.ru_maxrss) * 1024u;
#endif
#endif
}

void ComputeBenchTests() {
    using namespace NarrowConstantStoreFixture;
    Block compute(BlockBytes);
    const auto words = AddressWords(compute);
    const auto path = AgcDriver::Graphics::PipelineJournalPath();
    const auto code = ComputeCode(5);
    ShaderRecompiler::RecompileResult recorded;
    {
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device recording the benchmarked compute pipeline could not be opened");
        device->WaitForPipelineJournalReplay();
        recorded = CompileCompute(*device, code, words, 32);
        device->Dispatch(recorded, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
        device->WaitIdle();
        AgcDriver::Graphics::FlushPipelineJournal();
    }
    const auto entries = AgcDriver::Graphics::ReadJournalComputePipelines(path);
    Require(entries.size() == 1u && entries.front().identity == AgcDriver::Graphics::DescribedPipelineIdentity(recorded), "the journal reader did not find exactly the recorded compute pipeline: " + std::to_string(entries.size()) + " found");
    const auto module = AgcDriver::Graphics::ReadJournalComputeModule(path, entries.front());
    Require(module->spirv.Copy() == recorded.spirv.Copy() && module->specialization.size() == recorded.specialization.size() && module->bindings.size() == recorded.bindings.size(), "the journal reader's module differs from the recorded one");
    AgcDriver::VulkanDevice device(AgcDriver::VulkanDevice::CompileOnly{});
    const auto capture = device.DescribeComputePipeline(*module, entries.front().pushConstants);
    Require(capture.spirv == recorded.spirv.Copy() && capture.pushConstants.size() == (entries.front().pushConstants ? 1u : 0u) && capture.specialization.size() == recorded.specialization.size(), "the described pipeline does not carry the module, push constants and specialization");
    Require(!capture.sets.empty() && !capture.sets.front().bindings.empty(), "the described pipeline has no resource bindings");
    capture.Validate();
    const auto replay = device.ReplayComputePipeline(capture, {}, false, false);
    Require(replay.pipelineMilliseconds >= 0.0 && replay.totalMilliseconds >= replay.pipelineMilliseconds && replay.cache.empty(), "the described pipeline did not build without exporting its cache");
    Require(entries.front().device == device.JournalDeviceFingerprint(), "the journal reader does not report the device that wrote the journal");
    auto heapModule = *module;
    heapModule.bindlessHeap = true;
    SetEnvironment("APS5_BINDLESS_IMAGES", "1");
    AgcDriver::VulkanDevice heapDevice(AgcDriver::VulkanDevice::CompileOnly{});
    SetEnvironment("APS5_BINDLESS_IMAGES", "");
    if (heapDevice.BindlessUnsupportedReason().empty()) {
        const auto heap = AgcDriver::ComputePipelineCapture::Decode(heapDevice.DescribeComputePipeline(heapModule, entries.front().pushConstants).Encode());
        constexpr auto heapSet = ShaderRecompiler::BindlessImageAbi::HeapDescriptorSet;
        Require(heap.sets.size() == heapSet + 1u && heap.sets.back().flags == AgcDriver::Graphics::DescriptorHeap::LayoutFlags, "the described heap pipeline does not carry the descriptor heap's set: " + std::to_string(heap.sets.size()) + " sets");
        for (std::size_t set = 1; set < heapSet; ++set) Require(heap.sets[set].bindings.empty(), "the described heap pipeline fills a set below the heap");
        const auto expected = AgcDriver::Graphics::DescriptorHeap::Bindings({2u, 2u, 2u}, VK_SHADER_STAGE_COMPUTE_BIT);
        Require(heap.sets.back().bindings.size() == expected.size(), "the described heap set does not list every heap binding");
        for (std::size_t index = 0; index < expected.size(); ++index) {
            const auto& binding = heap.sets.back().bindings[index];
            Require(binding.binding == expected[index].binding.binding && binding.type == expected[index].binding.descriptorType && binding.flags == expected[index].flags && binding.stages == VK_SHADER_STAGE_COMPUTE_BIT && binding.count >= expected[index].binding.descriptorCount, "the described heap set differs from the heap's layout at binding " + std::to_string(index));
        }
        const auto heapReplay = heapDevice.ReplayComputePipeline(heap, {}, false, false);
        Require(heapReplay.totalMilliseconds >= heapReplay.pipelineMilliseconds, "the described heap pipeline did not build");
    } else {
        std::printf("pipeline journal compute bench heap capture skipped: %s\n", heapDevice.BindlessUnsupportedReason().c_str());
    }
    const auto copy = path.parent_path() / "incomplete-compute.journal";
    std::filesystem::copy_file(path, copy);
    {
        std::ofstream out(copy, std::ios::binary | std::ios::app);
        out.put('x');
        out.close();
        Require(static_cast<bool>(out), "could not write an incomplete journal fixture");
    }
    bool incompleteRejected = false;
    try {
        static_cast<void>(AgcDriver::Graphics::ReadJournalComputePipelines(copy));
    } catch (const std::exception&) {
        incompleteRejected = true;
    }
    Require(incompleteRejected, "the benchmark accepted an incomplete journal as a complete listing");
}

void UndecodableModuleIsNotExpanded() {
    using namespace NarrowConstantStoreFixture;
    const auto path = AgcDriver::Graphics::PipelineJournalPath();
    Block compute(BlockBytes);
    const auto words = AddressWords(compute);
    {
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device recording the journal could not be opened");
        device->WaitForPipelineJournalReplay();
        const auto code = ComputeCode(0);
        device->Dispatch(CompileCompute(*device, code, words, 32), 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
        device->WaitIdle();
        AgcDriver::Graphics::FlushPipelineJournal();
    }
    constexpr std::uint32_t ClaimedBytes = 1u << 30u;
    auto module = JournalModulePayload(0x5a5au, 64u);
    std::memcpy(module.data() + 20, &ClaimedBytes, sizeof(ClaimedBytes));
    {
        std::vector<std::byte> file;
        AppendJournalRecord(file, JournalModuleRecord, module);
        std::ofstream out(path, std::ios::binary | std::ios::app);
        Require(static_cast<bool>(out), "the undecodable module record could not be written");
        out.write(reinterpret_cast<const char*>(file.data()), static_cast<std::streamsize>(file.size()));
        out.flush();
        Require(!out.fail(), "the undecodable module record could not be written");
    }
    const auto peak = PeakResidentBytes();
    {
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device loading the undecodable module record could not be opened");
        device->WaitForPipelineJournalReplay();
        const auto loaded = Snapshot();
        Require(loaded.journal.loadedModules == 1 && loaded.journal.droppedRecords == 1, "the load did not keep the recorded module and drop the undecodable one: " + std::to_string(loaded.journal.loadedModules) + " modules loaded, " + std::to_string(loaded.journal.droppedRecords) + " records dropped");
    }
    const auto grown = PeakResidentBytes() - peak;
    Require(grown < ClaimedBytes / 2u, "loading a module record whose 64-byte frame claims a 1 GiB module raised the peak resident memory by " + std::to_string(grown >> 20u) + " MiB");
}

void RecordComputeProgram(AgcDriver::VulkanDevice& device, std::uint32_t salt) {
    using namespace NarrowConstantStoreFixture;
    Block compute(BlockBytes);
    const auto code = ComputeCode(salt);
    device.Dispatch(CompileCompute(device, code, AddressWords(compute), 32), 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
    AgcDriver::Graphics::FlushPipelineJournal();
}

void SharedStartTests(const std::string& program, bool foreign) {
    const auto path = AgcDriver::Graphics::PipelineJournalPath();
    const auto device = OpenVulkanTestDevice();
    Require(device != nullptr, "the device sharing the journal could not be opened");
    device->WaitForPipelineJournalReplay();
    Require(!std::filesystem::exists(path), "the journal exists before the other process starts it");
    Require(std::system(("\"" + program + "\" --shared-start-peer").c_str()) == 0, "the other process did not record its pipeline");
    const auto shared = ReadJournalComputeIdentities(path);
    Require(shared.size() == 1, "the other process did not write one compute pipeline");
    if (foreign) {
        std::fstream file(path, std::ios::binary | std::ios::in | std::ios::out);
        file.seekg(JournalHeaderBytes - 1u);
        const auto last = file.get();
        file.seekp(JournalHeaderBytes - 1u);
        file.put(static_cast<char>(last ^ 0xff));
        file.close();
        Require(!file.fail(), "the journal header could not be changed to another device");
    }
    const auto before = Snapshot();
    RecordComputeProgram(*device, 1);
    const auto after = Snapshot();
    Require(after.journal.recordedCompute == before.journal.recordedCompute + 1 && after.journal.writeFailures == before.journal.writeFailures, "the pipeline was not recorded into the journal the other process started");
    const auto identities = ReadJournalComputeIdentities(path);
    const bool kept = std::ranges::find(identities, shared.front()) != identities.end();
    Require(kept == !foreign, foreign ? "the journal of another device was not replaced" : "the pipeline the other process recorded was deleted");
    Require(identities.size() == (foreign ? 1u : 2u), "the journal holds " + std::to_string(identities.size()) + " compute pipelines after the shared start");
}

}

std::filesystem::path PipelineCacheFile() {
    std::vector<std::filesystem::path> found;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(ShaderRecompiler::ShaderCacheDirectory())) {
        if (entry.is_regular_file() && entry.path().extension() == ".bin" && entry.path().filename().string().starts_with("vk-pipelines-")) found.push_back(entry.path());
    }
    Require(found.size() == 1, "the shader cache directory holds " + std::to_string(found.size()) + " pipeline cache files instead of one");
    return found.front();
}

std::vector<char> FileBytes(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    Require(static_cast<bool>(file), "cannot read " + path.string());
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

void DispatchProgram(AgcDriver::VulkanDevice& device, std::uint32_t salt, const std::string& what) {
    using namespace NarrowConstantStoreFixture;
    Block compute(BlockBytes);
    std::memset(compute.data, Fill, compute.bytes);
    const auto code = ComputeCode(salt);
    const auto words = AddressWords(compute);
    const auto result = CompileCompute(device, code, words, 32);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
    if (salt == 0) {
        ExpectConstantStore(compute, what.c_str());
        return;
    }
    const auto* bytes = compute.data;
    Require(std::any_of(bytes, bytes + Threads * LaneBytes, [](auto value) { return value != Fill; }), what + ": the dispatch stored nothing");
}

class StderrCapture {
public:
    StderrCapture() {
        std::fflush(stderr);
        file = TemporaryFile::Open();
        Require(file != nullptr, "cannot open a temporary file for stderr");
#ifdef _WIN32
        saved = _dup(_fileno(stderr));
        const bool redirected = saved >= 0 && _dup2(_fileno(file), _fileno(stderr)) == 0;
        if (!redirected && saved >= 0) _close(saved);
#else
        saved = dup(fileno(stderr));
        const bool redirected = saved >= 0 && dup2(fileno(file), fileno(stderr)) >= 0;
        if (!redirected && saved >= 0) close(saved);
#endif
        if (!redirected) {
            std::fclose(file);
            finished = true;
        }
        Require(redirected, "cannot redirect stderr to a temporary file");
    }
    StderrCapture(const StderrCapture&) = delete;
    StderrCapture& operator=(const StderrCapture&) = delete;
    ~StderrCapture() {
        if (!finished) Finish();
    }
    std::string Finish() {
        finished = true;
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
    bool finished = false;
};

int PipelineCacheSwitchTests() {
    using AgcDriver::Graphics::PipelineCache;
    Block target(ColorTargetLayout(Width, Height, ColorTileMode::Linear, 2).Bytes());
    const std::array<float, 4> red{1.0f, 0.0f, 0.0f, 1.0f};
    constexpr std::uint16_t redTexel = 0x801f;
    constexpr std::size_t FileHeaderBytes = 24;
    constexpr std::size_t VulkanHeaderBytes = 32;
    std::string recordingReport;
    {
        StderrCapture capture;
        auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the recording device could not be opened");
        device->WaitForPipelineJournalReplay();
        DispatchProgram(*device, 0, "recording run: the dispatch");
        std::memset(target.data, 0, target.bytes);
        Draw(*device, DecodeTarget(target), Program(red));
        ExpectTexel(*device, target, redTexel, "recording run: the draw");
        AgcDriver::Graphics::FlushPipelineJournal();
        device.reset();
        recordingReport = capture.Finish();
    }
    if (recordingReport.find("no Vulkan header") != std::string::npos) {
        for (const auto& entry : std::filesystem::recursive_directory_iterator(ShaderRecompiler::ShaderCacheDirectory())) {
            Require(!(entry.is_regular_file() && entry.path().extension() == ".bin" && entry.path().filename().string().starts_with("vk-pipelines-")), "a pipeline cache without a valid Vulkan header was persisted");
        }
        std::puts("pipeline cache load and save switches skipped, the device does not return a pipeline cache with a valid Vulkan header, so nothing is saved");
        return VulkanTestSkipped;
    }
    const auto file = PipelineCacheFile();
    const auto recorded = FileBytes(file);
    if (recorded.size() == FileHeaderBytes + VulkanHeaderBytes) {
        std::printf("pipeline cache load and save switches skipped, the device has no pipeline data in its pipeline cache: the saved file holds only its %zu header bytes\n", recorded.size());
        return VulkanTestSkipped;
    }
    Require(recorded.size() > FileHeaderBytes + VulkanHeaderBytes, "the recording run saved a pipeline cache of " + std::to_string(recorded.size()) + " bytes, which holds no pipeline");
    const auto payloadBytes = recorded.size() - FileHeaderBytes;
    SetEnvironment("APS5_PIPELINE_CACHE_NO_LOAD", "1");
    {
        const auto loaded = PipelineCache::LoadedBytes();
        const auto before = Snapshot();
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device without the cache file could not be opened");
        Require(PipelineCache::LoadedBytes() == loaded, "APS5_PIPELINE_CACHE_NO_LOAD=1 loaded " + std::to_string(PipelineCache::LoadedBytes() - loaded) + " bytes of the pipeline cache file");
        device->WaitForPipelineJournalReplay();
        const auto replayed = Snapshot();
        Require(replayed.journal.replayedGraphics - before.journal.replayedGraphics == 1 && replayed.journal.replayedCompute - before.journal.replayedCompute == 1 && replayed.journal.replayRejected == before.journal.replayRejected && replayed.journal.replayFailed == before.journal.replayFailed, "the journal replay with an empty pipeline cache did not build one graphics and one compute pipeline");
        Require(device->ComputePipelinesCreated() == 1, "the journal replay with an empty pipeline cache did not create the compute pipeline");
        DispatchProgram(*device, 0, "empty cache: the replayed dispatch");
        Require(device->ComputePipelinesCreated() == 1, "the dispatch with an empty pipeline cache built a compute pipeline the replay had built");
        std::memset(target.data, 0, target.bytes);
        Draw(*device, DecodeTarget(target), Program(red));
        ExpectTexel(*device, target, redTexel, "empty cache: the draw through the replayed pipeline");
        const auto drawn = Snapshot();
        Require(drawn.store.hits == replayed.store.hits + 1 && drawn.store.misses == replayed.store.misses, "the draw with an empty pipeline cache did not find the replayed pipeline");
        DispatchProgram(*device, 1, "empty cache: a new dispatch");
        device->SavePipelineCache();
        Require(FileBytes(file) == recorded, "a requested save with APS5_PIPELINE_CACHE_NO_LOAD=1 changed the pipeline cache file");
    }
    Require(FileBytes(file) == recorded, "teardown with APS5_PIPELINE_CACHE_NO_LOAD=1 changed the pipeline cache file");
    SetEnvironment("APS5_PIPELINE_CACHE_NO_LOAD", "");
    SetEnvironment("APS5_PIPELINE_CACHE_NO_SAVE", "1");
    {
        const auto loaded = PipelineCache::LoadedBytes();
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device that does not save could not be opened");
        Require(PipelineCache::LoadedBytes() - loaded == payloadBytes, "APS5_PIPELINE_CACHE_NO_SAVE=1 loaded " + std::to_string(PipelineCache::LoadedBytes() - loaded) + " of the " + std::to_string(payloadBytes) + " bytes of the pipeline cache file");
        device->WaitForPipelineJournalReplay();
        DispatchProgram(*device, 2, "no save: a new dispatch");
        device->SavePipelineCache();
        Require(FileBytes(file) == recorded, "a requested save with APS5_PIPELINE_CACHE_NO_SAVE=1 changed the pipeline cache file");
    }
    Require(FileBytes(file) == recorded, "teardown with APS5_PIPELINE_CACHE_NO_SAVE=1 changed the pipeline cache file");
    SetEnvironment("APS5_PIPELINE_CACHE_NO_LOAD", "0");
    SetEnvironment("APS5_PIPELINE_CACHE_NO_SAVE", "0");
    {
        const auto loaded = PipelineCache::LoadedBytes();
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr, "the device with both switches at 0 could not be opened");
        Require(PipelineCache::LoadedBytes() - loaded == payloadBytes, "with both switches at 0 the device loaded " + std::to_string(PipelineCache::LoadedBytes() - loaded) + " of the " + std::to_string(payloadBytes) + " bytes of the pipeline cache file");
        device->WaitForPipelineJournalReplay();
        DispatchProgram(*device, 3, "both switches at 0: a new dispatch");
    }
    Require(FileBytes(file) != recorded, "with both switches at 0 teardown did not save the pipelines built since the file was written");
    SetEnvironment("APS5_PIPELINE_CACHE_NO_LOAD", "");
    SetEnvironment("APS5_PIPELINE_CACHE_NO_SAVE", "");
    std::puts("pipeline cache load and save switches passed");
    return 0;
}

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "--recipe-codec") {
            using namespace AgcDriver::Graphics;
            GraphicsPipelineRecipe recipe{};
            recipe.stages.push_back({ShaderStage::Vertex, {}, 0u, false});
            recipe.vertexInput.bindings.push_back({0u, 16u, VK_VERTEX_INPUT_RATE_VERTEX});
            recipe.vertexInput.attributes.push_back({0u, 0u, VK_FORMAT_R32G32B32A32_SFLOAT, 0u});
            const auto bytes = EncodeGraphicsPipelineRecipe(recipe);
            GraphicsPipelineRecipe decoded;
            Require(DecodeGraphicsPipelineRecipe(bytes, decoded) && EncodeGraphicsPipelineRecipe(decoded) == bytes, "a valid graphics recipe does not round trip");
            recipe.vertexInput.bindings.front().inputRate = VK_VERTEX_INPUT_RATE_MAX_ENUM;
            Require(!DecodeGraphicsPipelineRecipe(EncodeGraphicsPipelineRecipe(recipe), decoded), "a graphics recipe with an unsupported vertex input rate decodes");
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--fingerprint") {
            DeviceFingerprintTests();
            std::puts("pipeline journal device fingerprint passed");
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--background-fallback") {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            BackgroundCreateFallback(*device);
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--pipeline-clock") {
            const auto before = KernelGuestClockPausedNanos_nid_no_patch();
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            Require(KernelGuestClockPauseEnabled_nid_no_patch(), "the test needs pipeline clock holds enabled");
            Require(KernelGuestClockPausedNanos_nid_no_patch() == before, "opening a device paused guest time during probes");
            Block output(BlockBytes);
            std::memset(output.data, NarrowConstantStoreFixture::Fill, output.bytes);
            const auto code = ComputeCode(0);
            const auto words = AddressWords(output);
            const auto address = reinterpret_cast<std::uintptr_t>(code.data());
            AgcDriver::DriverDetail::ShaderSnapshot snapshot{address, 0, 0, {code.begin(), code.end()}, {}};
            const std::span<const std::uint32_t> snapshotCode(snapshot.code);
            const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{address, std::as_bytes(snapshotCode)}}};
            const ShaderRecompiler::ShaderComputeStageInfo compute{{NarrowConstantStoreFixture::Threads, 1, 1}, 0, {false, false, false}, false, 1, {}};
            const ShaderRecompiler::RecompileRequest request{
                {ShaderStage::Compute, address, snapshotCode, 0, {}},
                {32, 0, words, compute, std::nullopt, std::nullopt, memory},
                device->Target(), {0, 0, 0, 128}, std::nullopt, false,
            };
            AgcDriver::DriverDetail::InvocationFor(snapshot, 0, request, false, nullptr, true);
            const auto afterPreparation = KernelGuestClockPausedNanos_nid_no_patch();
            Require(afterPreparation > before, "first-use shader preparation missed its guest clock hold");
            AgcDriver::DriverDetail::InvocationFor(snapshot, 0, request, false, nullptr, true);
            Require(KernelGuestClockPausedNanos_nid_no_patch() == afterPreparation, "a prepared shader hit paused guest time");
            snapshot.prepared->deferredAbis.emplace_back();
            AgcDriver::DriverDetail::InvocationFor(snapshot, 0, request, false, nullptr, true);
            const auto afterDeferred = KernelGuestClockPausedNanos_nid_no_patch();
            Require(snapshot.prepared->deferredAbis.empty() && afterDeferred > afterPreparation, "deferred ABI processing missed its guest clock hold");
            const auto shader = CompileCompute(*device, code, words, 32);
            device->Dispatch(shader, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
            device->WaitIdle();
            Require(KernelGuestClockPausedNanos_nid_no_patch() > afterDeferred, "the first queue pipeline missed its guest clock hold");
            ExpectConstantStore(output, "pipeline clock test");
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--shared-start-peer") {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            device->WaitForPipelineJournalReplay();
            RecordComputeProgram(*device, 0);
            return 0;
        }
        const auto directory = std::filesystem::temp_directory_path() / ("aps5-pipeline-journal-test-" + std::to_string(std::random_device{}()));
        std::filesystem::create_directories(directory);
        SetEnvironment("ANYPS5_NO_SHADER_CACHE", "0");
        SetEnvironment("ANYPS5_SHADER_CACHE_DIR", directory.string());
        SetEnvironment("APS5_NO_PIPELINE_JOURNAL", "0");
        SetEnvironment("APS5_VERIFY_SET_LAYOUTS", "1");
        SetEnvironment("APS5_PIPELINE_JOURNAL_THREADS", "2");
        SetEnvironment("APS5_PIPELINE_JOURNAL_MAX_MIB", "1");
        const bool recoverInputHeader = argc == 2 && std::string_view(argv[1]) == "--compute-input-recover-header";
        const bool computeInput = recoverInputHeader || (argc == 2 && std::string_view(argv[1]) == "--compute-input");
        const bool stageRetry = argc == 2 && std::string_view(argv[1]) == "--graphics-input-stage-retry";
        const bool graphicsInput = stageRetry || (argc == 2 && std::string_view(argv[1]) == "--graphics-input");
        const bool graphicsAdmission = argc == 2 && std::string_view(argv[1]) == "--graphics-input-admission";
        const bool graphicsStoreChange = argc == 2 && std::string_view(argv[1]) == "--graphics-input-store-change";
        if (computeInput || graphicsInput || graphicsAdmission || graphicsStoreChange) {
            SetEnvironment("APS5_PIPELINE_INPUTS", "1");
            SetEnvironment("APS5_PIPELINE_INPUTS_MAX_MIB", "4");
        }
        const bool cacheSwitches = argc >= 2 && std::string(argv[1]) == "--cache-switches";
        if (cacheSwitches) SetEnvironment("APS5_HEADLESS_PIPELINE_CACHE", "1");
        if (graphicsAdmission) SetEnvironment("APS5_PIPELINE_INPUTS_PER_MODULE", "2");
        struct Cleanup {
            std::filesystem::path directory;
            ~Cleanup() {
                std::error_code error;
                std::filesystem::remove_all(directory, error);
            }
        } cleanup{directory};
        KeepVulkanDriversLoaded();
        if (argc == 2 && std::string(argv[1]) == "--compile-reserve") {
            {
                const auto device = OpenVulkanTestDevice();
                if (!device) return VulkanTestSkipped;
                CompileReserveTest(*device);
            }
            const auto before = Snapshot().journal;
            const auto replayDevice = OpenVulkanTestDevice();
            Require(replayDevice != nullptr, "the replay device could not be opened");
            replayDevice->WaitForPipelineJournalReplay();
            const auto after = Snapshot().journal;
            Require(after.replayMemoryRefused == before.replayMemoryRefused + 1, "the journal did not count the replay refused for host memory");
            Require(after.replayPresent == before.replayPresent && after.replayedCompute == before.replayedCompute, "the refused replay counted as present or built");
            std::puts("pipeline compile reserve and replay totals passed");
            return 0;
        }
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            if (graphicsAdmission) {
                using namespace AgcDriver::Graphics;
                Block target(ColorTargetLayout(Width, Height, ColorTileMode::Linear, 2).Bytes());
                const std::array<float, 4> red{1.0f, 0.0f, 0.0f, 1.0f};
                const auto code = Program(red);
                const auto color = DecodeTarget(target);
                for (std::uint32_t input = 0; input < 3; ++input) {
                    Draw(*device, color, code, false, true, input, input == 2, false, input == 0);
                    FlushPipelineInputs();
                }
                const auto limited = ReadPipelineInputs(PipelineInputsPath());
                Require(limited.graphics.size() == 2 && limited.requests.size() == 3,
                        "the same pipeline did not stop at two distinct inputs");
                Require(PipelineInputLostDraws() == 1, "the refused draw was not counted");
                ExpectTexel(*device, target, 0x801f, "the capped draws of the graphics admission fixture");
                std::memset(target.data, 0, target.bytes);
                Draw(*device, color, code, true, true, 2);
                ExpectTexel(*device, target, 0x801f, "the new pipeline of the graphics admission fixture");
                FlushPipelineInputs();
                const auto extended = ReadPipelineInputs(PipelineInputsPath());
                Require(extended.graphics.size() == 3 && extended.requests.size() == 4,
                        "the already capped module lost the first exact input of a new pipeline");
                const auto thirdInput = std::ranges::find_if(extended.requests, [&](const PipelineInputRequest& request) {
                    return std::ranges::none_of(limited.requests, [&](const PipelineInputRequest& earlier) { return earlier.id == request.id; });
                });
                const auto newPipeline = std::ranges::find_if(extended.graphics, [&](const PipelineInputGraphics& graphics) {
                    return std::ranges::none_of(limited.graphics, [&](const PipelineInputGraphics& earlier) {
                        return earlier.id == graphics.id && earlier.recipe == graphics.recipe;
                    });
                });
                Require(thirdInput != extended.requests.end() && thirdInput->stage == ShaderStage::Fragment && newPipeline != extended.graphics.end() &&
                        std::ranges::any_of(newPipeline->stages, [&](const PipelineInputStage& stage) {
                            return stage.stage == ShaderStage::Fragment && stage.request == thirdInput->id;
                        }), "the new pipeline does not use the third input variant");
                Draw(*device, color, code, true, true, 3, true);
                FlushPipelineInputs();
                Require(PipelineInputLostDraws() == 2, "the module cap should refuse only the first draw of the new input");
                const auto refused = ReadPipelineInputs(PipelineInputsPath());
                Require(refused.graphics.size() == extended.graphics.size() && refused.requests.size() == extended.requests.size(),
                        "the module cap admitted a second input for the blended pipeline");
                return 0;
            }
            if (graphicsStoreChange) {
                using namespace AgcDriver::Graphics;
                Block target(ColorTargetLayout(Width, Height, ColorTileMode::Linear, 2).Bytes());
                const std::array<float, 4> red{1.0f, 0.0f, 0.0f, 1.0f};
                const auto code = Program(red);
                const auto color = DecodeTarget(target);
                Draw(*device, color, code, false, true);
                FlushPipelineInputs();
                const auto first = PipelineInputDrawRecordsForTest();
                Draw(*device, color, code, true, true);
                FlushPipelineInputs();
                const auto both = PipelineInputDrawRecordsForTest();
                Require(first != 0 && both > first, "the two pipelines did not keep their draw records");
                Require(std::filesystem::remove(PipelineInputsPath()), "could not remove the input store");
                std::this_thread::sleep_for(std::chrono::milliseconds(300));
                Draw(*device, color, code, true, true);
                FlushPipelineInputs();
                Require(PipelineInputDrawRecordsForTest() == both - first,
                        "a pipeline that was not drawn again kept its stale draw records after the input store changed");
                Require(ReadPipelineInputs(PipelineInputsPath()).graphics.size() == 1, "the redrawn pipeline did not record its inputs in the new store");
                ExpectTexel(*device, target, 0x801f, "the store change fixture");
                return 0;
            }
            if (graphicsInput) {
                using namespace AgcDriver::Graphics;
                const ShaderRecompiler::RecompileResult synthetic{};
                const std::array<CompiledShader, 4> barycentricStages{{
                    {ShaderStage::Vertex, &synthetic, 0},
                    {ShaderStage::TessellationControl, &synthetic, 0},
                    {ShaderStage::TessellationEvaluation, &synthetic, 0},
                    {ShaderStage::Fragment, &synthetic, 0},
                }};
                State barycentricState{};
                barycentricState.stages.path = ShaderPath::Vertex;
                const auto barycentric = MakeGraphicsPipelineRecipe(barycentricState, {}, {}, barycentricStages,
                    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
                Require(!barycentric.stages[0].generated && barycentric.stages[1].generated &&
                        barycentric.stages[2].generated && !barycentric.stages[3].generated,
                        "the graphics recipe did not distinguish generated barycentric stages from guest stages");
                Block target(ColorTargetLayout(Width, Height, ColorTileMode::Linear, 2).Bytes());
                const std::array<float, 4> red{1.0f, 0.0f, 0.0f, 1.0f};
                Draw(*device, DecodeTarget(target), Program(red), false, true, 0, !stageRetry, stageRetry, false, !stageRetry);
                ExpectTexel(*device, target, 0x801f, "the graphics input fixture");
                FlushPipelineInputs();
                const auto contents = ReadPipelineInputs(PipelineInputsPath());
                Require(contents.headerValid && contents.requests.size() == (stageRetry ? 2u : 3u) &&
                        contents.graphics.size() == (stageRetry ? 1u : 2u), "the input store did not record every stage output");
                const auto& graphics = contents.graphics.front();
                if (!stageRetry) {
                    const auto& changedStage = contents.graphics.back().stages.back();
                    const auto& originalStage = graphics.stages.back();
                    Require(contents.graphics.back().id == graphics.id && changedStage.request == originalStage.request &&
                            changedStage.output != originalStage.output, "the changed output did not retain the original input identity");
                    Require(std::ranges::any_of(contents.requests, [&](const auto& request) {
                        return request.id == changedStage.request && request.output == changedStage.output;
                    }), "the changed graphics record did not keep its exact stage output");
                }
                {
                    std::ifstream headerFile(PipelineJournalPath(), std::ios::binary);
                    std::array<std::uint32_t, 2> journalHeader{};
                    headerFile.read(reinterpret_cast<char*>(journalHeader.data()), sizeof(journalHeader));
                    Require(headerFile && graphics.recipeFormat == PipelineRecipeFormat && journalHeader[1] == PipelineJournalFileFormat, "the graphics recipe version differs from the journal codec");
                }
                for (const auto& request : contents.requests) Require(request.sourceVersion == ShaderRecompiler::ShaderDiskCache::BuildVersion(), "a recorded stage input does not name the front end that translated it");
                GraphicsPipelineRecipe recipe;
                Require(graphics.stages.size() == 2 && DecodeGraphicsPipelineRecipe(graphics.recipe, recipe) && recipe.stages.size() == 2,
                        "the recorded graphics recipe did not decode with both stages");
                for (std::size_t index = 0; index < graphics.stages.size(); ++index) {
                    const auto& stage = graphics.stages[index];
                    const auto request = std::ranges::find(contents.requests, stage.request, &PipelineInputRequest::id);
                    Require(request != contents.requests.end() && request->stage == stage.stage && request->output == stage.output && stage.output == recipe.stages[index].identity,
                            "the graphics recipe lost its recorded stage input identity");
                }
                {
                    auto contradictory = graphics;
                    auto flagged = recipe;
                    flagged.stages.front().generated = true;
                    contradictory.recipe = EncodeGraphicsPipelineRecipe(flagged);
                    for (auto& stage : flagged.stages) stage.identity = {};
                    contradictory.id = GraphicsPipelineInputId(contradictory.stages, EncodeGraphicsPipelineRecipe(flagged));
                    const auto path = PipelineInputsPath().parent_path() / "contradictory.inputs";
                    std::ofstream store(path, std::ios::binary);
                    const auto write = [&](const std::vector<std::byte>& bytes) { store.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())); };
                    write(EncodePipelineInputsHeader());
                    for (const auto& request : contents.requests) write(EncodePipelineInputRequest(request));
                    write(EncodePipelineInputGraphics(contradictory));
                    store.close();
                    Require(store.good(), "could not write the contradictory graphics record");
                    const auto read = ReadPipelineInputs(path);
                    Require(read.headerValid && read.requests.size() == contents.requests.size() && read.graphics.empty(),
                            "a graphics record whose stage disagrees with its recipe on being generated was accepted");
                }
                const auto journal = PipelineJournalPath();
                const auto inputs = PipelineInputsPath();
                const auto check = [&] { return AgcDriver::Tools::CheckPipelineInputs({inputs, journal}); };
                const auto strict = check();
                Require(strict.readable && strict.graphics == contents.graphics.size() && strict.graphicsMatched == contents.graphics.size() && strict.graphicsSubstituted == 0,
                        "the recorded graphics pipeline was not verified");
                {
                    const auto otherFront = ShaderRecompiler::ShaderDiskCache::FrontVersion() ^ 0x5a5a5a5a00000001ull;
                    const auto otherBuild = ShaderRecompiler::ShaderDiskCache::BuildVersionFor(ShaderRecompiler::ShaderDiskCache::SourceVersion(), otherFront);
                    const auto writeRequestsFrom = [&](const auto& fromOtherBuild) {
                        std::ofstream out(inputs, std::ios::binary | std::ios::trunc);
                        const auto write = [&](const std::vector<std::byte>& bytes) {
                            out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
                        };
                        write(EncodePipelineInputsHeader());
                        for (auto request : contents.requests) {
                            if (fromOtherBuild(request)) request.sourceVersion = otherBuild;
                            write(EncodePipelineInputRequest(request));
                        }
                        for (const auto& recorded : contents.graphics) write(EncodePipelineInputGraphics(recorded));
                        out.close();
                        Require(out.good(), "could not write the other front end's input store");
                    };
                    const auto everyRequest = [](const PipelineInputRequest&) { return true; };
                    writeRequestsFrom(everyRequest);
                    const auto otherOnly = check();
                    Require(otherOnly.readable && otherOnly.graphics == contents.graphics.size() && otherOnly.graphicsMatched == 0 && otherOnly.graphicsSubstituted == 0,
                            "graphics inputs recorded under another front end matched recipes that front end did not record");
                    const auto original = ReadJournal(journal);
                    auto carried = original;
                    for (auto& record : ReadJournalRecords(original)) {
                        if (record.kind != JournalGraphicsRecord) continue;
                        std::memcpy(record.payload.data() + record.payload.size() - sizeof(otherFront), &otherFront, sizeof(otherFront));
                        AppendJournalRecord(carried, record.kind, record.payload);
                    }
                    WriteJournal(journal, carried);
                    const auto bothBuilds = check();
                    Require(bothBuilds.readable && bothBuilds.graphics == contents.graphics.size() && bothBuilds.graphicsMatched == contents.graphics.size(),
                            "graphics inputs did not match the recipes their own front end recorded");
                    writeRequestsFrom([](const PipelineInputRequest& request) { return request.stage == ShaderStage::Vertex; });
                    const auto mixedBuilds = check();
                    Require(mixedBuilds.readable && mixedBuilds.graphics == contents.graphics.size() && mixedBuilds.graphicsMatched == 0 && mixedBuilds.graphicsSubstituted == 0,
                            "a graphics recipe matched stage inputs recorded under two front ends");
                    WriteJournal(journal, original);
                }
                {
                    auto older = graphics;
                    ++older.recipeFormat;
                    std::ofstream out(inputs, std::ios::binary | std::ios::trunc);
                    const auto write = [&](const std::vector<std::byte>& bytes) {
                        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
                    };
                    write(EncodePipelineInputsHeader());
                    for (const auto& request : contents.requests) write(EncodePipelineInputRequest(request));
                    write(EncodePipelineInputGraphics(older));
                    for (const auto& recorded : contents.graphics) write(EncodePipelineInputGraphics(recorded));
                    out.close();
                    Require(out.good(), "could not write the older recipe coverage fixture");
                    const auto mixed = check();
                    Require(mixed.readable && mixed.graphicsMatched == strict.graphicsMatched,
                            "a graphics record with another recipe format made the store unusable for coverage");
                }
                {
                    auto legacyRecipe = recipe;
                    legacyRecipe.state.depth.emplace();
                    legacyRecipe.state.depthBias = true;
                    legacyRecipe.state.depthBiasClamp = 2.0f;
                    auto barycentric = graphics;
                    const std::array<ShaderStage, 2> generated{ShaderStage::TessellationControl, ShaderStage::TessellationEvaluation};
                    for (std::size_t index = 0; index < generated.size(); ++index) {
                        PipelineInputStage stage;
                        stage.stage = generated[index];
                        stage.output = {17u + index, 21u + index};
                        stage.generator = PipelineInputGenerator::BarycentricTessellation;
                        stage.parameters.resize(static_cast<std::size_t>(PipelineInputGeneratorParameter::Count));
                        barycentric.stages.insert(barycentric.stages.begin() + 1 + index, stage);
                        legacyRecipe.stages.insert(legacyRecipe.stages.begin() + 1 + index, {stage.stage, stage.output, 0, false});
                    }
                    const auto previous = directory / "legacy-pipelines.journal";
                    std::vector<std::byte> file;
                    {
                        std::ifstream source(journal, std::ios::binary);
                        const std::vector<char> bytes((std::istreambuf_iterator<char>(source)), std::istreambuf_iterator<char>());
                        Require(bytes.size() >= JournalHeaderBytes, "could not read the journal for the coverage fixture");
                        const auto* data = reinterpret_cast<const std::byte*>(bytes.data());
                        file.assign(data, data + JournalHeaderBytes);
                        for (std::size_t cursor = JournalHeaderBytes; bytes.size() - cursor >= sizeof(JournalRecordHeader);) {
                            JournalRecordHeader record{};
                            std::memcpy(&record, data + cursor, sizeof(record));
                            const auto recordBytes = JournalRecordBytes(record.payloadBytes);
                            Require(recordBytes <= bytes.size() - cursor, "the journal for the coverage fixture ends inside a record");
                            if (record.kind == JournalModuleRecord) file.insert(file.end(), data + cursor, data + cursor + recordBytes);
                            cursor += recordBytes;
                        }
                    }
                    for (std::size_t index = 0; index < generated.size(); ++index) {
                        std::vector<std::byte> module(32u);
                        const std::array<std::uint64_t, 2> identity{17u + index, 21u + index};
                        const std::array<std::uint32_t, 2> stageBytes{static_cast<std::uint32_t>(generated[index]), 8u};
                        std::memcpy(module.data(), identity.data(), sizeof(identity));
                        std::memcpy(module.data() + sizeof(identity), stageBytes.data(), sizeof(stageBytes));
                        AppendJournalRecord(file, JournalModuleRecord, module);
                    }
                    const auto withoutGraphics = file;
                    const auto graphicsRecord = [&] {
                        auto payload = EncodeGraphicsPipelineRecipe(legacyRecipe);
                        const auto front = ShaderRecompiler::ShaderDiskCache::FrontVersion();
                        const auto bytes = std::as_bytes(std::span(&front, 1));
                        payload.insert(payload.end(), bytes.begin(), bytes.end());
                        return payload;
                    };
                    AppendJournalRecord(file, JournalGraphicsRecord, graphicsRecord());
                    const auto writeJournal = [&](const std::vector<std::byte>& bytes) {
                        std::ofstream out(previous, std::ios::binary | std::ios::trunc);
                        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
                        out.close();
                        Require(out.good(), "could not write the legacy barycentric journal");
                    };
                    {
                        auto missing = withoutGraphics;
                        missing.resize(missing.size() - JournalRecordBytes(32u));
                        AppendJournalRecord(missing, JournalGraphicsRecord, graphicsRecord());
                        writeJournal(missing);
                        Require(!ReadJournalPipelineRecipes(previous), "a graphics recipe without its stage modules was reported as journaled");
                    }
                    writeJournal(file);
                    for (std::size_t index = 1; index <= generated.size(); ++index) legacyRecipe.stages[index].generated = true;
                    legacyRecipe.state.depthBiasClamp = 1.0f;
                    barycentric.recipe = EncodeGraphicsPipelineRecipe(legacyRecipe);
                    for (auto& stage : legacyRecipe.stages) stage.identity = {};
                    barycentric.id = GraphicsPipelineInputId(barycentric.stages, EncodeGraphicsPipelineRecipe(legacyRecipe));
                    const auto capture = directory / "barycentric.inputs";
                    std::ofstream store(capture, std::ios::binary);
                    const auto write = [&](const std::vector<std::byte>& bytes) {
                        store.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
                    };
                    write(EncodePipelineInputsHeader());
                    for (const auto& request : contents.requests) write(EncodePipelineInputRequest(request));
                    write(EncodePipelineInputGraphics(barycentric));
                    store.close();
                    Require(store.good(), "could not write the barycentric coverage fixture");
                    const auto checked = AgcDriver::Tools::CheckPipelineInputs({capture, previous});
                    Require(checked.readable && checked.graphics == 1 && checked.graphicsMatched == 1,
                            "format-20 coverage missed equivalent depth clamps or a legacy barycentric pair");
                }
                auto substituted = graphics;
                substituted.stages.front().substitution = PipelineInputSubstitution::StandIn;
                for (auto& stage : recipe.stages) stage.identity = {};
                substituted.id = GraphicsPipelineInputId(substituted.stages, EncodeGraphicsPipelineRecipe(recipe));
                const auto writeStore = [&](std::size_t requests) {
                    std::ofstream out(inputs, std::ios::binary | std::ios::trunc);
                    const auto write = [&](const std::vector<std::byte>& bytes) {
                        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
                    };
                    write(EncodePipelineInputsHeader());
                    for (std::size_t index = 0; index < requests; ++index) write(EncodePipelineInputRequest(contents.requests[index]));
                    write(EncodePipelineInputGraphics(substituted));
                    out.close();
                    Require(out.good(), "the graphics input fixture could not write the input store");
                };
                writeStore(contents.requests.size());
                const auto standIn = check();
                Require(standIn.readable && standIn.graphics == contents.graphics.size() && standIn.graphicsMatched == 0 && standIn.graphicsSubstituted == 1,
                        "a substituted graphics input was mistaken for a matching capture");
                writeStore(0);
                const auto missing = check();
                Require(missing.readable && missing.graphics == contents.graphics.size() && missing.graphicsMatched == 0 && missing.graphicsSubstituted == 0,
                        "the checker accepted graphics stages with missing requests");
                FlushPipelineInputs();
                Require(std::filesystem::remove(inputs), "could not reset the input store before the copied-stage draw");
                Draw(*device, DecodeTarget(target), Program(red), false, true, 0, false, false, false, false, false, true);
                FlushPipelineInputs();
                const auto copied = ReadPipelineInputs(inputs);
                Require(copied.graphics.size() == 1 && std::ranges::any_of(copied.graphics.front().stages, [](const PipelineInputStage& stage) {
                    return stage.stage == ShaderStage::Fragment && stage.substitution == PipelineInputSubstitution::Copied;
                }), "a draw through a copied stage was not recorded as a copied stage");
                const auto copiedCheck = check();
                Require(copiedCheck.readable && copiedCheck.graphicsMatched == 0 && copiedCheck.graphicsSubstituted == 1,
                        "a draw through a copied stage was not reported as substituted");
                return 0;
            }
            if (computeInput) {
                using namespace AgcDriver::Graphics;
                if (recoverInputHeader) {
                    const auto path = PipelineInputsPath();
                    std::filesystem::create_directories(path.parent_path());
                    std::ofstream partialHeader(path, std::ios::binary);
                    const auto header = EncodePipelineInputsHeader();
                    partialHeader.put(static_cast<char>(header.front()));
                    partialHeader.close();
                    Require(static_cast<bool>(partialHeader) && std::filesystem::file_size(path) == 1,
                            "could not seed the incomplete input store header");
                }
                Block block(BlockBytes);
                const auto words = AddressWords(block);
                const auto code = ComputeCode(0);
                const auto shader = CompileCompute(*device, code, words, 32, nullptr, true);
                FlushPipelineInputs();
                const auto contents = ReadPipelineInputs(PipelineInputsPath());
                Require(contents.headerValid && contents.requests.size() == 1 && contents.compute.size() == 1, "the input store did not record the compute pipeline");
                const auto& input = contents.requests.front();
                const auto decoded = ShaderRecompiler::RequestSerializer{}.Deserialize(input.request);
                Require(contents.compute.front().output == DescribedPipelineIdentity(shader) && contents.compute.front().request == input.id,
                        "the compute pipeline lost its recorded input identity");
                Require(decoded.request.context.memory.size() == 1 && std::ranges::equal(decoded.request.context.memory.front().bytes, std::as_bytes(std::span(code))),
                        "the recorded request omitted the materialized memory");
                const auto path = PipelineInputsPath();
                {
                    std::ofstream torn(path, std::ios::binary | std::ios::app);
                    torn.put('x');
                    torn.close();
                    Require(torn.good(), "could not append an incomplete pipeline input record");
                }
                static_cast<void>(CompileCompute(*device, code, words, 32, nullptr, true));
                FlushPipelineInputs();
                const auto recovered = ReadPipelineInputs(path);
                Require(recovered.headerValid && recovered.bytes == contents.bytes && recovered.bytes == recovered.validBytes &&
                        recovered.requests.size() == 1 && recovered.compute.size() == 1,
                        "an identical compute input did not repair the incomplete tail");
                {
                    auto foreign = input;
                    ++foreign.sourceVersion;
                    const auto writerStamp = std::filesystem::last_write_time(path);
                    std::ofstream rewritten(path, std::ios::binary | std::ios::trunc);
                    for (const auto& bytes : {EncodePipelineInputsHeader(), EncodePipelineInputRequest(foreign), EncodePipelineInputCompute(contents.compute.front())}) {
                        rewritten.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
                    }
                    rewritten.close();
                    Require(rewritten.good(), "could not rewrite the input store with another source version's request");
                    Require(std::filesystem::file_size(path) == recovered.bytes, "the rewritten input store does not keep the size the writer last saw");
                    std::filesystem::last_write_time(path, writerStamp + std::chrono::seconds(1));
                }
                static_cast<void>(CompileCompute(*device, code, words, 32, nullptr, true));
                FlushPipelineInputs();
                const auto current = ReadPipelineInputs(path);
                Require(current.headerValid && current.requests.size() == 2 && current.compute.size() == 1 &&
                        std::ranges::count(current.requests, input.sourceVersion, &PipelineInputRequest::sourceVersion) == 1,
                        "a compute pipeline already in the store did not record its current source version's request");
                Require(!RunOnPipelineJournalWriter({}, 0), "the journal writer accepted an empty input callback");
                device->Dispatch(shader, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
                device->WaitIdle();
                FlushPipelineJournal();
                std::ifstream journal(PipelineJournalPath(), std::ios::binary);
                std::array<std::uint64_t, 4> journalHeader{};
                journal.read(reinterpret_cast<char*>(journalHeader.data()), sizeof(journalHeader));
                Require(static_cast<bool>(journal), "could not read the device that wrote the journal");
                std::promise<void> release;
                auto active = std::make_shared<std::promise<void>>();
                auto started = active->get_future();
                auto finished = std::make_shared<std::atomic<bool>>(false);
                Require(RunOnPipelineJournalWriter([active = std::move(active), wait = release.get_future().share(), finished] {
                    active->set_value();
                    wait.wait();
                    finished->store(true);
                }, 1u), "could not pause the journal writer before mismatching the device");
                started.get();
                const bool mismatched = StartPipelineJournalReplay({}, journalHeader[3] ^ 1u, {}) == nullptr;
                auto flush = std::async(std::launch::async, [] { FlushPipelineInputs(); });
                const bool early = flush.wait_for(std::chrono::milliseconds(100)) == std::future_status::ready;
                release.set_value();
                flush.get();
                Require(mismatched && !early && finished->load(), "flushing the inputs skipped an accepted callback after a device mismatch");
                const auto matched = AgcDriver::Tools::CheckPipelineInputs({path, PipelineJournalPath()});
                Require(matched.readable && matched.compute == 1 && matched.matched == (device->Target().bindlessImages ? 0u : 1u), "the recorded compute input does not match the journal this build wrote, or one that needs bindless images was matched");
                return 0;
            }
        }
        if (argc >= 2 && std::string(argv[1]) == "--benchmark") {
            Benchmark(argc >= 3 ? static_cast<std::uint32_t>(std::strtoul(argv[2], nullptr, 10)) : 24u);
            return 0;
        }
        if (argc >= 2 && std::string(argv[1]) == "--identity-log") {
            IdentityLogTests();
            std::puts("pipeline journal identity log passed");
            return 0;
        }
        if (argc >= 2 && std::string(argv[1]) == "--compile-only") {
            CompileOnlyReplayTests();
            return 0;
        }
        if (argc >= 2 && std::string(argv[1]) == "--verify-compute-inputs") {
            ComputeInputIdentityTests();
            return 0;
        }
        if (argc >= 2 && std::string(argv[1]) == "--compute-bench") {
            ComputeBenchTests();
            std::puts("pipeline journal compute bench passed");
            return 0;
        }
        if (argc >= 2 && std::string(argv[1]) == "--bindless-switch") return BindlessSwitchTests();
        if (cacheSwitches) return PipelineCacheSwitchTests();
        if (argc >= 2 && std::string(argv[1]) == "--front-end-return") {
            FrontEndReturnKeepsRecency();
            FrontEndReturnRefreshesUnchangedRecipes();
            std::puts("pipeline journal front-end return passed");
            return 0;
        }
        if (argc >= 2 && std::string(argv[1]) == "--append-retry") {
            DeletedJournalStartsOverWithItsModules();
            FailedAppendIsRetried();
            FlushWritesParkedRecords();
            std::puts("pipeline journal append retry passed");
            return 0;
        }
        if (argc >= 2 && std::string(argv[1]) == "--append-retry-input-traffic") {
            InputTrafficKeepsRetrying();
            std::puts("pipeline journal append retry between input jobs passed");
            return 0;
        }
        if (argc >= 2 && std::string(argv[1]) == "--append-retry-foreign") {
            RetryKeepsAnotherRunsJournal(24u, "another device", 62u);
            RetryKeepsAnotherRunsJournal(16u, "another build", 66u);
            std::puts("pipeline journal append retry against another journal passed");
            return 0;
        }
        if (argc >= 2 && std::string(argv[1]) == "--foreign-device") {
            ForeignDeviceHeaderStartsOver();
            std::puts("pipeline journal foreign device header passed");
            return 0;
        }
        if (argc >= 2 && std::string(argv[1]) == "--undecodable-module") {
            UndecodableModuleIsNotExpanded();
            std::puts("pipeline journal undecodable module passed");
            return 0;
        }
        if (argc == 2 && (std::string_view(argv[1]) == "--shared-start" || std::string_view(argv[1]) == "--foreign-start")) {
            SharedStartTests(argv[0], std::string_view(argv[1]) == "--foreign-start");
            std::puts("pipeline journal shared start passed");
            return 0;
        }
        JournalTests();
        ReplayRacesDispatchTests();
        FrontEndChangeTests();
        NewestEntriesTests();
        EvictionTests();
        EvictionWatermarkTests();
        EvictionKeepsPendingModules();
        OversizedRecordKeepsTheJournal();
        HeldModuleTests();
        ReplacedJournalAtTheCapStartsOver();
        std::puts("pipeline journal record and replay passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
