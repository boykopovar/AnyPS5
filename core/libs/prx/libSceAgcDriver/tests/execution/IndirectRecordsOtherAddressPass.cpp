#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;
using Rule = AgcDriver::Pm4::DrawParameters::IndirectDraw::Rule;
using Words = std::array<std::uint32_t, 4>;

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 16;
constexpr std::uint32_t WaveSize = 64;
constexpr std::uint32_t NoLocation = 0x280u;
constexpr std::size_t Unit = 0x10000;
constexpr std::size_t RecordOffset = 0x3000;
constexpr std::size_t CountOffset = 0x3100;
constexpr std::size_t MarkOffset = 0x3800;
constexpr int CpuGpuReadWrite = 0x33;

constexpr Words Triangle{3u, 1u, 0u, 0u};
constexpr Words Empty{0u, 1u, 0u, 0u};
constexpr Words OneRecord{1u, 0u, 0u, 0u};
constexpr Words NoRecord{0u, 0u, 0u, 0u};
constexpr Words Mark{0x6d61726bu, 0u, 0u, 0u};

alignas(4096) std::array<std::byte, 65536> TargetPixels{};

alignas(256) constexpr std::array<std::uint32_t, 6> VertexCode{
    0xe0382000, 0x80000005, 0xbf8c3f70, 0xf80008cf, 0x03020100, 0xbf810000,
};
alignas(256) constexpr std::array<std::uint32_t, 11> PixelCode{
    0x7e0802ff, 0x3e4ccccd, 0x7e0a02ff, 0x3ecccccd, 0x7e0c02ff, 0x3f19999a, 0x7e0e02ff, 0x3f4ccccd,
    0xf800180f, 0x07060504, 0xbf810000,
};
alignas(256) constexpr std::array<std::uint32_t, 17> StoringPixelCode{
    0x7e000204, 0x7e020205, 0x7e040206, 0x7e060207, 0xe07c0000, 0x80000000,
    0x7e0802ff, 0x3e4ccccd, 0x7e0a02ff, 0x3ecccccd, 0x7e0c02ff, 0x3f19999a, 0x7e0e02ff, 0x3f4ccccd,
    0xf800180f, 0x07060504, 0xbf810000,
};

constexpr std::array<std::array<float, 4>, 3> Vertices{{
    {-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}
}};
alignas(256) std::array<std::array<float, 4>, 3> VertexStorage = Vertices;

enum class Stored { Records, Count };
enum class Written { AtTheDrawsAddress, AtTheOtherAddress };
enum class Writer { Draw, QueuedStore };

struct Case {
    const char* name;
    Writer writer;
    Stored stored;
    Written written;
};

constexpr std::array Cases{
    Case{"a draw stores the records at the indirect draw's address", Writer::Draw, Stored::Records, Written::AtTheDrawsAddress},
    Case{"a draw stores the records at another address", Writer::Draw, Stored::Records, Written::AtTheOtherAddress},
    Case{"a draw stores the count at the indirect draw's address", Writer::Draw, Stored::Count, Written::AtTheDrawsAddress},
    Case{"a draw stores the count at another address", Writer::Draw, Stored::Count, Written::AtTheOtherAddress},
    Case{"a queued store writes the records at the indirect draw's address", Writer::QueuedStore, Stored::Records, Written::AtTheDrawsAddress},
    Case{"a queued store writes the records at another address", Writer::QueuedStore, Stored::Records, Written::AtTheOtherAddress},
    Case{"a queued store writes the count at another address", Writer::QueuedStore, Stored::Count, Written::AtTheOtherAddress},
};

class Memory {
public:
    Memory() {
        Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, Unit, Unit, 0, &physical) == 0, "indirect records at another address in one pass: cannot allocate direct memory");
        Require(sceKernelMapDirectMemory(&first, Unit, CpuGpuReadWrite, 0, physical, Unit) == 0, "indirect records at another address in one pass: cannot map direct memory");
        Require(sceKernelMapDirectMemory(&second, Unit, CpuGpuReadWrite, 0, physical, 2 * Unit) == 0, "indirect records at another address in one pass: cannot map direct memory a second time");
    }
    ~Memory() {
        sceKernelMunmap(reinterpret_cast<std::uint64_t>(second), Unit);
        sceKernelMunmap(reinterpret_cast<std::uint64_t>(first), Unit);
        sceKernelReleaseDirectMemory(physical, Unit);
    }
    Memory(const Memory&) = delete;
    Memory& operator=(const Memory&) = delete;

    std::uint64_t Draws(std::size_t offset) const { return reinterpret_cast<std::uint64_t>(first) + offset; }
    std::uint64_t Other(std::size_t offset) const { return reinterpret_cast<std::uint64_t>(second) + offset; }

private:
    std::int64_t physical = 0;
    void* first = nullptr;
    void* second = nullptr;
};

std::array<std::uint32_t, 4> BufferDescriptor(std::uint64_t address, std::uint32_t stride, std::uint32_t count, std::uint32_t word3) {
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (stride << 16u), count, word3};
}

struct Shaders {
    ShaderRecompiler::RecompileResult vertex;
    ShaderRecompiler::RecompileResult pixel;
    ShaderRecompiler::RecompileResult storing;
    ShaderRecompiler::RecompileResult marking;
    std::uint32_t vertexPush = 0;
};

ShaderRecompiler::RecompileResult CompilePixel(const ShaderRecompiler::SpirvTarget& target, std::span<const std::uint32_t> code, const std::vector<std::uint32_t>& userData, std::uint32_t vertexPush) {
    ShaderRecompiler::ShaderPixelStageInfo pixel{};
    pixel.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionX) | ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionY);
    pixel.posX = true;
    pixel.posY = true;
    pixel.targetOutputMode[0] = 9;
    pixel.targetExportMapping.fill(0xe4u);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {WaveSize, 0, userData, std::nullopt, pixel, std::nullopt, memory},
        target,
        PixelPushLayout(vertexPush, target)
    };
    fragment.useCache = false;
    return ShaderRecompiler::Recompile(fragment);
}

std::vector<std::uint32_t> StoringUserData(std::uint64_t address, const Words& values) {
    const auto buffer = BufferDescriptor(address, 0u, 16u, 0x31016facu);
    std::vector<std::uint32_t> userData(buffer.begin(), buffer.end());
    userData.insert(userData.end(), values.begin(), values.end());
    return userData;
}

Shaders Compile(AgcDriver::VulkanDevice& device, std::uint64_t stored, const Words& values, std::uint64_t mark) {
    const auto target = device.Target();
    std::vector<std::uint32_t> vertexUserData(4, 0u);
    const auto vertexBuffer = BufferDescriptor(reinterpret_cast<std::uintptr_t>(VertexStorage.data()), 16u, static_cast<std::uint32_t>(VertexStorage.size()), 0x01016facu);
    std::copy(vertexBuffer.begin(), vertexBuffer.end(), vertexUserData.begin());
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(VertexCode.data()), std::as_bytes(std::span(VertexCode))}}};
    ShaderRecompiler::RecompileRequest vertex{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(VertexCode.data()), VertexCode, 0, {}},
        {WaveSize, 0, vertexUserData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory},
        target,
        {0, 0, 0, 64}
    };
    vertex.useCache = false;
    Shaders compiled;
    compiled.vertex = ShaderRecompiler::Recompile(vertex);
    compiled.vertexPush = static_cast<std::uint32_t>(compiled.vertex.pushConstants.size());
    compiled.pixel = CompilePixel(target, PixelCode, std::vector<std::uint32_t>(8, 0u), compiled.vertexPush);
    compiled.storing = CompilePixel(target, StoringPixelCode, StoringUserData(stored, values), compiled.vertexPush);
    compiled.marking = CompilePixel(target, StoringPixelCode, StoringUserData(mark, Mark), compiled.vertexPush);
    return compiled;
}

std::array<AgcDriver::Graphics::CompiledShader, 2> Stages(AgcDriver::VulkanDevice& device, const Shaders& compiled, const ShaderRecompiler::RecompileResult& pixel) {
    return {{
        {ShaderStage::Vertex, &compiled.vertex, 0},
        {ShaderStage::Fragment, &pixel, PixelPushOffset(compiled.vertexPush, device.Target())}
    }};
}

AgcDriver::Graphics::State TargetState() {
    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, WaveSize, WaveSize, std::nullopt, std::nullopt};
    state.color = {reinterpret_cast<std::uintptr_t>(TargetPixels.data()), {Width, Height}, VK_FORMAT_R8G8B8A8_UNORM, TargetPixels.size(), 0xe4u};
    state.color.surfaceAddress = state.color.address;
    state.color.tileMode = AgcDriver::Graphics::ColorTileMode::RenderTarget;
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.renderExtent = {Width, Height};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(Height), static_cast<float>(Width), -static_cast<float>(Height), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {Width, Height}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.blendEnable = VK_FALSE;
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    return state;
}

AgcDriver::Pm4::DrawParameters IndirectDraw(const Memory& memory, bool countIndirect) {
    AgcDriver::Pm4::DrawParameters draw{0, 0, 0, 0, 0, false, 0, 0};
    AgcDriver::Pm4::DrawParameters::IndirectDraw indirect{memory.Draws(RecordOffset), 0x24u, 16u, 16u, 1u, countIndirect, countIndirect ? memory.Draws(CountOffset) : 0u, NoLocation, NoLocation, NoLocation, false, 0u};
    indirect.vertexRule = Rule::InPlace;
    indirect.instanceRule = Rule::InPlace;
    draw.indirect = indirect;
    return draw;
}

struct Counts {
    AgcDriver::Graphics::DrawPassCounts passes;
    std::array<std::uint64_t, AgcDriver::Graphics::PassBreakCount> breaks;
};

Counts Snapshot() {
    return {AgcDriver::Graphics::DrawPassTotals()[0], AgcDriver::Graphics::DrawPassBreaks()};
}

std::string Describe(const Counts& before, const Counts& after) {
    using namespace AgcDriver::Graphics;
    std::string text = std::to_string(after.passes.passesBegun - before.passes.passesBegun) + " begun, " + std::to_string(after.passes.passesContinued - before.passes.passesContinued) + " continued";
    for (std::size_t index = 0; index < PassBreakCount; ++index) {
        if (after.breaks[index] != before.breaks[index]) text += ", " + std::string(PassBreakNames[index]) + " " + std::to_string(after.breaks[index] - before.breaks[index]);
    }
    return text;
}

bool ListsBothAddresses(const Memory& memory) {
    const auto views = AgcDriver::Graphics::GuestViewsOf(memory.Draws(RecordOffset), sizeof(Words));
    return views.size() == 2u;
}

Words Read(std::uint64_t address) {
    Words words{};
    std::memcpy(words.data(), reinterpret_cast<const void*>(address), sizeof(words));
    return words;
}

std::string Run(AgcDriver::VulkanDevice& device, const Memory& memory, const Case& test) {
    const bool count = test.stored == Stored::Count;
    const auto offset = count ? CountOffset : RecordOffset;
    const auto target = test.written == Written::AtTheOtherAddress ? memory.Other(offset) : memory.Draws(offset);
    const auto& before = count ? NoRecord : Empty;
    const auto& after = count ? OneRecord : Triangle;
    std::memcpy(reinterpret_cast<void*>(memory.Draws(RecordOffset)), (count ? Triangle : before).data(), sizeof(Words));
    std::memcpy(reinterpret_cast<void*>(memory.Draws(CountOffset)), (count ? before : NoRecord).data(), sizeof(Words));
    std::memcpy(reinterpret_cast<void*>(memory.Draws(MarkOffset)), NoRecord.data(), sizeof(Words));
    const auto compiled = Compile(device, target, after, memory.Draws(MarkOffset));
    const auto context = device.graphicsContext();
    const AgcDriver::Pm4::DrawParameters fullScreen{0, static_cast<std::uint32_t>(VertexStorage.size()), 0, 1, 0, false};
    device.WaitIdle();
    std::string failure;
    {
        const std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        AgcDriver::Graphics::Recorder recorder(context);
        recorder.Activate();
        if (test.writer == Writer::Draw) {
            AgcDriver::Graphics::Draw(context, TargetState(), fullScreen, Stages(device, compiled, compiled.storing));
        } else {
            AgcDriver::Graphics::Draw(context, TargetState(), fullScreen, Stages(device, compiled, compiled.pixel));
            const auto* import = AgcDriver::Graphics::HostImportFor(context, target, sizeof(Words));
            Require(import != nullptr, "indirect records at another address in one pass: cannot import the stored words");
            recorder.RecordStore(import->buffer, AgcDriver::Graphics::HostImportOffset(*import, target), std::as_bytes(std::span(after)), target);
            recorder.NoteLabel(target, std::as_bytes(std::span(after)), 0u, 0u);
            Require(recorder.QueuedStoreOverlaps(target, sizeof(Words)), "indirect records at another address in one pass: the store was not queued");
        }
        const auto passes = Snapshot();
        AgcDriver::Graphics::Draw(context, TargetState(), IndirectDraw(memory, count), Stages(device, compiled, compiled.marking));
        const auto drawn = Snapshot();
        if (test.writer == Writer::Draw) {
            const auto raw = static_cast<std::size_t>(AgcDriver::Graphics::PassBreak::ReadAfterWrite);
            if (drawn.passes.passesContinued != passes.passes.passesContinued || drawn.breaks[raw] != passes.breaks[raw] + 1u) failure = "the indirect draw did not end the storing draw's pass for a read after write: " + Describe(passes, drawn);
        } else if (recorder.QueuedStoreOverlaps(target, sizeof(Words))) {
            failure = "the store was still queued after the indirect draw: " + Describe(passes, drawn);
        }
        recorder.Submit();
        recorder.Sync();
    }
    const auto landed = Read(memory.Draws(offset));
    if (failure.empty() && landed != after) failure = "the store left " + std::to_string(landed[0]) + " in the first word, expected " + std::to_string(after[0]);
    if (failure.empty() && Read(memory.Draws(MarkOffset)) != Mark) failure = "the indirect draw drew nothing, so it did not use the stored words";
    return failure;
}

}

int main() {
#ifdef _WIN32
    _putenv_s("APS5_PROFILE_DRAW", "1");
    _putenv_s("APS5_NO_SETTLED_INDIRECT_READ", "1");
#else
    setenv("APS5_PROFILE_DRAW", "1", 1);
    setenv("APS5_NO_SETTLED_INDIRECT_READ", "1", 1);
    setenv("APS5_WRITE_WATCH_IMPORTS", "watch", 1);
#endif
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const bool countSupported = device->graphicsContext().drawIndirectCount;
        std::size_t failed = 0;
        std::size_t skipped = 0;
        {
            const Memory memory;
            for (const auto& test : Cases) {
                if (test.stored == Stored::Count && !countSupported) {
                    std::cout << test.name << ": skipped, the device has no count-indirect draws\n";
                    ++skipped;
                    continue;
                }
                const auto failure = Run(*device, memory, test);
                const bool listed = test.written == Written::AtTheDrawsAddress || ListsBothAddresses(memory);
                if (failure.empty()) std::cout << test.name << ": passed\n";
                else if (listed) std::cerr << test.name << ": " << failure << '\n';
                else std::cout << test.name << ": skipped, this host does not list the addresses of a mapped memory (" << failure << ")\n";
                failed += !failure.empty() && listed ? 1u : 0u;
                skipped += !failure.empty() && !listed ? 1u : 0u;
            }
        }
        if (failed != 0) return 1;
        if (skipped != 0) return VulkanTestSkipped;
        std::cout << "indirect records at another address in one pass tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
