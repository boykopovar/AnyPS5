#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/ShaderMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Pipeline.hpp"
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
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using Counters = AgcDriver::Graphics::HandoverPipelineCounters;
using namespace std::chrono_literals;

constexpr std::size_t Variants = 41;
constexpr std::size_t TargetCount = Variants * 2;
constexpr std::size_t TiledBytes = 65536;
constexpr std::size_t LinearBytes = 65536;
constexpr std::uint32_t Float32x4Info = 0x28000u | (14u << 2u) | (7u << 8u);
constexpr std::uint32_t RenderTargetTileMode = 0x1b;

struct alignas(256) Code {
    std::array<std::uint32_t, 16> words;
};

constexpr Code VertexCode{{0x7e000d05u, 0x080200f4u, 0x10020300u, 0x100202f4u, 0x060202f3u, 0x060400f3u, 0x10040500u, 0x060404f3u, 0x7e060280u, 0x7e0802f2u, 0xf80008cfu, 0x04030201u, 0xbf810000u}};
std::array<Code, Variants> PixelCodes{};
struct alignas(256) LinearTarget {
    std::array<std::byte, LinearBytes> bytes;
};
std::array<LinearTarget, TargetCount> LinearTargets{};
std::array<std::byte*, TargetCount> TiledTargets{};
bool Linear = false;
alignas(16) std::array<std::array<float, 4>, TargetCount> Sources{};

std::size_t TargetBytes() {
    return Linear ? LinearBytes : TiledBytes;
}

std::byte* TargetAt(std::size_t index) {
    return Linear ? LinearTargets[index].bytes.data() : TiledTargets[index];
}

void AllocateTiledTargets() {
    for (auto& target : TiledTargets) {
#ifdef _WIN32
        target = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(TiledBytes, TiledBytes));
        if (target != nullptr) GuestArena::GuestArenaCommit_nid_postfix(target, TiledBytes, PAGE_READWRITE, TiledBytes);
#else
        void* mapped = mmap(nullptr, TiledBytes * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + TiledBytes - 1) & ~(TiledBytes - 1);
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned != begin + TiledBytes) munmap(reinterpret_cast<void*>(aligned + TiledBytes), begin + TiledBytes - aligned);
            target = reinterpret_cast<std::byte*>(aligned);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(target, TiledBytes);
        }
#endif
        Require(target != nullptr, "cannot allocate a tiled color target");
        std::memset(target, 0, TiledBytes);
        GuestAllocations::Mutation().Add(target, TiledBytes, true, true, true);
    }
}

struct Header {
    Shader shader{};
    ShaderUserData userData{};
};

alignas(8) Header VertexHeader{};
alignas(8) std::array<Header, Variants> PixelHeaders{};

struct Gate {
    std::mutex mutex;
    std::condition_variable changed;
    bool open = false;
    std::atomic<bool> entered{false};

    void Pass() {
        entered.store(true, std::memory_order_release);
        std::unique_lock lock(mutex);
        changed.wait(lock, [&] { return open; });
    }
    void Open() {
        {
            std::lock_guard lock(mutex);
            open = true;
        }
        changed.notify_all();
    }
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

std::uint32_t Low(const void* pointer, unsigned shift) {
    return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(pointer) >> shift);
}

struct DrawOf {
    std::size_t variant;
    std::size_t target;
};

std::vector<std::uint32_t> Draws(const std::vector<DrawOf>& draws) {
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> context{
        {0x2d5, 0x2000},
        {0x1b6, 0}, {0x207, 0}, {0x200, 0}, {0x203, 0x800},
        {0x2dc, 0xaa00}, {0x2f8, 0}, {0x292, 2}, {0x293, 0},
        {0x80, 0}, {0x8d, 0}, {0x83, 0xffff}, {0x8c, 0xa},
        {0x2f9, 0x2d}, {0x313, 0x6000}, {0x30e, 0xffffffff}, {0x30f, 0xffffffff},
        {0x206, 0x43f}, {0x204, 0x80000}, {0x205, 0x240},
        {0x8e, 0xf}, {0x8f, 0xf}, {0x202, 0xcc0010},
        {0x1c4, 0}, {0x1c5, 9}, {0x1c3, 4}, {0x31c, Float32x4Info},
        {0x31b, 0}, {0x31d, 0}, {0x3b0, (63u << 14u) | 3u},
        {0x3b8, Linear ? 0x9000000u : 0x9000000u | (RenderTargetTileMode << 14u)}, {0x1e0, 0},
        {0xc, 0}, {0xd, 0x40040},
        {0x81, 0x80000000}, {0x82, 0x40040},
        {0x90, 0x80000000}, {0x91, 0x40040},
        {0x94, 0x80000000}, {0x95, 0x40040},
        {0x10f, std::bit_cast<std::uint32_t>(32.0f)}, {0x110, std::bit_cast<std::uint32_t>(32.0f)},
        {0x111, std::bit_cast<std::uint32_t>(-2.0f)}, {0x112, std::bit_cast<std::uint32_t>(2.0f)},
        {0x113, std::bit_cast<std::uint32_t>(1.0f)}, {0x114, 0},
        {0xb4, 0}, {0xb5, std::bit_cast<std::uint32_t>(1.0f)},
        {0x2fe, 0}, {0x302, 0}, {0x306, 0}, {0x30a, 0},
    };
    std::vector<std::uint32_t> commands;
    Append(commands, 0x79, {0x242, 4});
    for (const auto& [offset, value] : context) Append(commands, 0x69, {offset, value});
    Append(commands, 0x76, {0xc8, Low(VertexCode.words.data(), 8)});
    Append(commands, 0x76, {0xc9, Low(VertexCode.words.data(), 40)});
    Append(commands, 0x76, {0x8b, 0});
    Append(commands, 0x76, {0x8c, 0});
    Append(commands, 0x76, {0x00b, 2u << 1u});
    for (const auto& draw : draws) {
        const auto* code = PixelCodes[draw.variant].words.data();
        const auto* color = TargetAt(draw.target);
        Append(commands, 0x69, {0x318, Low(color, 8)});
        Append(commands, 0x69, {0x390, Low(color, 40)});
        Append(commands, 0x76, {0x008, Low(code, 8)});
        Append(commands, 0x76, {0x009, Low(code, 40)});
        Append(commands, 0x76, {0x00c, Low(Sources[draw.target].data(), 0)});
        Append(commands, 0x76, {0x00d, Low(Sources[draw.target].data(), 32)});
        Append(commands, 0x2d, {3, 2});
    }
    return commands;
}

void Submit(std::vector<std::uint32_t>& commands) {
    Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&packet) == 0, "the draw submission failed");
}

void WaitFor(const std::function<bool()>& done, const std::function<std::string()>& what) {
    const auto end = std::chrono::steady_clock::now() + 20s;
    while (!done()) {
        if (std::chrono::steady_clock::now() >= end) Require(false, what());
        std::this_thread::sleep_for(1ms);
    }
}

Counters Since(const Counters& before) {
    auto now = AgcDriver::Graphics::HandoverPipelineTotals();
    for (const auto field : {&Counters::requested, &Counters::inFlight, &Counters::saturated, &Counters::prebuilt, &Counters::dropped, &Counters::failed, &Counters::joined, &Counters::takenOver, &Counters::createdAtUse, &Counters::createdLocked, &Counters::constructed, &Counters::constructedForRequests}) now.*field -= before.*field;
    return now;
}

std::string Describe(const Counters& counters) {
    return "requested " + std::to_string(counters.requested) + ", prebuilt " + std::to_string(counters.prebuilt) + ", in flight " + std::to_string(counters.inFlight) + ", joined " + std::to_string(counters.joined) + ", taken over " + std::to_string(counters.takenOver) + ", saturated " + std::to_string(counters.saturated) + ", dropped " + std::to_string(counters.dropped) + ", failed " + std::to_string(counters.failed) + ", created at use " + std::to_string(counters.createdAtUse) + " (" + std::to_string(counters.createdLocked) + " under the GPU mutex), constructed " + std::to_string(counters.constructed) + " (" + std::to_string(counters.constructedForRequests) + " for hand-over requests)";
}

float VariantGreen(std::size_t variant) {
    return static_cast<float>(variant + 1) * 0.25f;
}

std::uint64_t CheckPixels(const std::vector<DrawOf>& draws) {
    std::uint64_t hash = 0xcbf29ce484222325ull;
    for (const auto& draw : draws) {
        const auto* bytes = TargetAt(draw.target);
        AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(bytes), TargetBytes());
        const auto red = Sources[draw.target][0];
        const std::array<float, 4> expected{red, VariantGreen(draw.variant), VariantGreen(draw.variant), red};
        std::size_t covered = 0;
        for (std::size_t pixel = 0; pixel < TargetBytes(); pixel += sizeof(expected)) {
            std::array<float, 4> rgba{};
            std::memcpy(rgba.data(), bytes + pixel, sizeof(rgba));
            for (const auto channel : rgba) hash = (hash ^ std::bit_cast<std::uint32_t>(channel)) * 0x100000001b3ull;
            if (rgba == std::array<float, 4>{}) continue;
            ++covered;
            Require(std::memcmp(rgba.data(), expected.data(), sizeof(rgba)) == 0, "target " + std::to_string(draw.target) + " pixel " + std::to_string(pixel / sizeof(rgba)) + " holds " + std::to_string(rgba[0]) + ", " + std::to_string(rgba[1]) + ", " + std::to_string(rgba[2]) + ", " + std::to_string(rgba[3]) + ", expected the source " + std::to_string(red) + " in red and alpha and the pixel shader's " + std::to_string(expected[1]) + " in green and blue");
        }
        Require(covered != 0, "the draw into target " + std::to_string(draw.target) + " wrote no pixel");
    }
    return hash;
}

void Setup() {
    if (!Linear) AllocateTiledTargets();
    Registered(VertexHeader, VertexCode.words.data(), sizeof(VertexCode.words), 2);
    for (std::size_t variant = 0; variant < Variants; ++variant) {
        PixelCodes[variant].words = {0xf4000080u, 0xfa000000u, 0xbf8cc07fu, 0x7e000202u, 0x7e0202ffu, std::bit_cast<std::uint32_t>(VariantGreen(variant)), 0xf800180fu, 0x00010100u, 0xbf810000u};
        Registered(PixelHeaders[variant], PixelCodes[variant].words.data(), sizeof(PixelCodes[variant].words), 1);
    }
    for (std::size_t target = 0; target < Sources.size(); ++target) Sources[target] = {static_cast<float>(target + 1) / static_cast<float>(Sources.size() + 1), 0.0f, 0.0f, 1.0f};
    std::vector<DrawOf> warm{{Variants - 1, TargetCount - 1}};
    auto commands = Draws(warm);
    Submit(commands);
    AgcDriverWaitIdle_nid_postfix();
}

std::vector<DrawOf> Combinations(std::size_t count, std::size_t repeats) {
    std::vector<DrawOf> draws;
    for (std::size_t repeat = 0; repeat < repeats; ++repeat) {
        for (std::size_t variant = 0; variant < count; ++variant) draws.push_back({variant, repeat * count + variant});
    }
    return draws;
}

struct Held {
    std::shared_ptr<Gate> pool = std::make_shared<Gate>();
    std::shared_ptr<Gate> committer = std::make_shared<Gate>();

    Held() {
        AgcDriver::DriverDetail::SubmitComputePrebuild([gate = pool] { gate->Pass(); });
        WaitFor([&] { return pool->entered.load(std::memory_order_acquire); }, [&] { return std::string("the prebuild pool did not start the task that holds it"); });
        AgcDriver::DriverDetail::DrawPipeline::Queue0().Enqueue([gate = committer] { gate->Pass(); }, {});
        WaitFor([&] { return committer->entered.load(std::memory_order_acquire); }, [&] { return std::string("the committer did not start the item that holds it"); });
    }
    ~Held() {
        pool->Open();
        committer->Open();
    }
};

std::uint64_t HandedOverOnce() {
    constexpr std::size_t Count = 8;
    const auto draws = Combinations(Count, 2);
    const auto before = AgcDriver::Graphics::HandoverPipelineTotals();
    {
        Held held;
        auto commands = Draws(draws);
        Submit(commands);
        WaitFor([&] { return Since(before).requested >= Count; }, [&] { return std::string("the worker did not hand over " + std::to_string(Count) + " new pipelines while the prebuild pool was held; the hand-over must not wait for the build: " + Describe(Since(before))); });
        held.pool->Open();
        WaitFor([&] { return Since(before).prebuilt >= Count; }, [&] { return std::string("the prebuild pool did not build the handed-over pipelines while the committer was held: " + Describe(Since(before))); });
        const auto built = Since(before);
        Require(built.constructed == Count && built.constructedForRequests == Count, "with the committer held, " + std::to_string(Count) + " pipelines were expected to be constructed by hand-over requests: " + Describe(built));
        held.committer->Open();
        AgcDriverWaitIdle_nid_postfix();
    }
    const auto after = Since(before);
    std::cout << Describe(after) << '\n';
    Require(after.requested == Count && after.prebuilt == Count && after.failed == 0, "each new combination must be requested and prebuilt once: " + Describe(after));
    Require(after.constructed == Count && after.constructedForRequests == Count && after.createdAtUse == 0 && after.createdLocked == 0, "a pipeline was constructed outside the prebuild pool: " + Describe(after));
    return CheckPixels(draws);
}

std::uint64_t BuiltAtUse() {
    constexpr std::size_t Count = 8;
    const auto draws = Combinations(Count, 2);
    const auto before = AgcDriver::Graphics::HandoverPipelineTotals();
    auto commands = Draws(draws);
    Submit(commands);
    AgcDriverWaitIdle_nid_postfix();
    const auto after = Since(before);
    std::cout << Describe(after) << '\n';
    Require(after.requested == 0 && after.constructedForRequests == 0 && after.createdAtUse == Count, "with the hand-over switched off each pipeline is built at use: " + Describe(after));
    return CheckPixels(draws);
}

std::uint64_t LinearTargetDraws() {
    constexpr std::size_t Count = 8;
    const auto draws = Combinations(Count, 1);
    const auto before = AgcDriver::Graphics::HandoverPipelineTotals();
    auto commands = Draws(draws);
    Submit(commands);
    AgcDriverWaitIdle_nid_postfix();
    WaitFor([&] { const auto now = Since(before); return now.prebuilt + now.failed + now.dropped >= Count; }, [&] { return std::string("the pool did not finish the requests: " + Describe(Since(before))); });
    const auto after = Since(before);
    std::cout << Describe(after) << '\n';
    Require(after.requested == Count && after.prebuilt + after.takenOver == Count && after.failed == 0, "each new combination must be requested and either prebuilt or taken over by the committer once: " + Describe(after));
    Require(after.createdAtUse == after.takenOver || (after.createdAtUse == Count && after.joined == 0 && after.takenOver == 0), "a draw whose attachment layout was predicted wrong at hand-over must build its own pipeline, and a predicted one must use the prebuilt unless the committer took its request over: " + Describe(after));
    return CheckPixels(draws);
}

std::uint64_t StalledPool() {
    constexpr std::size_t Count = 40;
    constexpr std::size_t Queued = 32;
    const auto draws = Combinations(Count, 1);
    const auto before = AgcDriver::Graphics::HandoverPipelineTotals();
    {
        Held held;
        auto commands = Draws(draws);
        Submit(commands);
        WaitFor([&] { const auto now = Since(before); return now.requested + now.saturated >= Count; }, [&] { return std::string("the worker did not hand over every draw while the prebuild pool was held: " + Describe(Since(before))); });
        const auto handed = Since(before);
        Require(handed.requested == Queued && handed.saturated == Count - Queued, "a held pool must take " + std::to_string(Queued) + " requests and refuse the rest: " + Describe(handed));
        held.committer->Open();
        AgcDriverWaitIdle_nid_postfix();
        const auto committed = Since(before);
        Require(committed.takenOver == Queued && committed.createdAtUse == Count && committed.prebuilt == 0, "the committer must take over the queued requests and build the refused ones: " + Describe(committed));
    }
    WaitFor([&] { return Since(before).dropped >= Queued; }, [&] { return std::string("the pool did not drop the requests the committer took over: " + Describe(Since(before))); });
    const auto after = Since(before);
    std::cout << Describe(after) << '\n';
    Require(after.constructed == Count && after.constructedForRequests == 0, "each combination must be built exactly once: " + Describe(after));
    return CheckPixels(draws);
}

std::uint64_t RacedRelease() {
    constexpr std::size_t Count = 8;
    const auto draws = Combinations(Count, 2);
    const auto before = AgcDriver::Graphics::HandoverPipelineTotals();
    {
        Held held;
        auto commands = Draws(draws);
        Submit(commands);
        WaitFor([&] { return Since(before).requested >= Count; }, [&] { return std::string("the worker did not hand over the new pipelines: " + Describe(Since(before))); });
        held.committer->Open();
        held.pool->Open();
        AgcDriverWaitIdle_nid_postfix();
    }
    WaitFor([&] { const auto now = Since(before); return now.prebuilt + now.dropped >= Count; }, [&] { return std::string("the pool did not finish or drop every request: " + Describe(Since(before))); });
    const auto after = Since(before);
    std::cout << Describe(after) << '\n';
    Require(after.requested == Count && after.constructed == Count && after.prebuilt + after.takenOver == Count && after.prebuilt + after.dropped == Count, "each combination must be built exactly once whichever thread gets it first: " + Describe(after));
    return CheckPixels(draws);
}

}

int main(int argc, char** argv) {
    const std::string mode = argc > 1 ? argv[1] : "";
    try {
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        Linear = mode == "--linear-targets";
        Setup();
        std::uint64_t pixels = 0;
        if (mode == "--off") pixels = BuiltAtUse();
        else if (Linear) pixels = LinearTargetDraws();
        else if (mode == "--stalled") pixels = StalledPool();
        else if (mode == "--race") pixels = RacedRelease();
        else pixels = HandedOverOnce();
        AgcDriverShutdown_nid_postfix();
        std::cout << "hand-over pipeline test passed, pixels 0x" << std::hex << pixels << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
