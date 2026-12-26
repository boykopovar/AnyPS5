#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/ShaderMemory.hpp"
#include "Optimization/SrtWalker.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineInputs.hpp"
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
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <memory>
#include <random>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace AgcDriver::DriverDetail {

struct DriverTestAccess {
    static void Account(DispatchVariant& variant, bool added) { Driver::Get().accountDrawVariant(variant, added); }
    static void Promote(std::shared_ptr<DrawEntry>& entry, std::span<const std::size_t> ranks) { Driver::Get().promoteDrawEntry(entry, ranks); }
    static bool Referenced(const ShaderRecompiler::RecompileResult* result) { return Driver::Get().drawCacheResultReferences.contains(result); }
    static std::uint64_t Variants() { return Driver::Get().drawCacheVariants; }
};

}

namespace {

using AgcDriver::Graphics::Require;
using AgcDriver::DriverDetail::DrawFinisher;
using AgcDriver::DriverDetail::DrawMiss;
using AgcDriver::DriverDetail::DrawPipeline;
using AgcDriver::DriverDetail::DriverTestAccess;

void PromotionKeepsOwnedVariants() {
    auto newer = std::make_shared<AgcDriver::DriverDetail::DispatchVariant>();
    newer->compiled = std::make_shared<const ShaderRecompiler::RecompileResult>();
    auto older = std::make_shared<AgcDriver::DriverDetail::DispatchVariant>();
    older->compiled = std::make_shared<const ShaderRecompiler::RecompileResult>();
    auto entry = std::make_shared<AgcDriver::DriverDetail::DrawEntry>();
    entry->stages.resize(1);
    entry->stages[0] = {newer, older};
    const auto base = DriverTestAccess::Variants();
    DriverTestAccess::Account(*newer, true);
    DriverTestAccess::Account(*older, true);
    const std::array<std::size_t, 1> ranks{1};
    DriverTestAccess::Promote(entry, ranks);
    Require(entry->stages[0].size() == 2 && entry->stages[0][0] == older && entry->stages[0][1] == newer, "promoting an older draw variant did not rotate the entry's own variants");
    Require(DriverTestAccess::Variants() == base + 2, "promoting an older draw variant changed the counted variant total");
    Require(DriverTestAccess::Referenced(newer->compiled.get()) && DriverTestAccess::Referenced(older->compiled.get()), "promoting an older draw variant changed the counted compiled results");
    DriverTestAccess::Account(*entry->stages[0][0], false);
    DriverTestAccess::Account(*entry->stages[0][1], false);
    Require(DriverTestAccess::Variants() == base, "evicting a promoted draw entry did not release exactly its own variants");
    Require(!DriverTestAccess::Referenced(newer->compiled.get()) && !DriverTestAccess::Referenced(older->compiled.get()), "evicting a promoted draw entry did not release its compiled results");
}

alignas(256) constexpr std::array<std::uint32_t, 8> VertexCode{0x7e000208u, 0x7e020280u, 0x7e040280u, 0x7e0602f2u, 0xf80008cfu, 0x03020100u, 0xbf810000u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 8> SecondVertexCode = VertexCode;
alignas(256) constexpr std::array<std::uint32_t, 8> RecipeVertexCode = VertexCode;
alignas(256) constexpr std::array<std::uint32_t, 8> PixelCode{0xf4000100u, 0xfa000000u, 0x7e000204u, 0x7e020280u, 0xf800180fu, 0x00010100u, 0xbf810000u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 16> TriangleVertexCode{
    0x7e000d05u, 0x080200f4u, 0x10020300u, 0x100202f4u, 0x060202f3u, 0x060400f3u, 0x10040500u, 0x060404f3u,
    0x7e060280u, 0x7e0802f2u, 0xf80008cfu, 0x04030201u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 16> ForwardedPixelCode{
    0xf4040080u, 0xfa000000u, 0xbf8cc07fu, 0xf4000101u, 0xfa000000u, 0xbf8cc07fu, 0x7e000204u, 0xd5480001u,
    0x02050800u, 0x7e020d01u, 0xf800180fu, 0x00010100u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 16> DataOnlyPixelCode = ForwardedPixelCode;
alignas(16) std::array<float, 4> Other{0.5f, 0.0f, 0.0f, 0.0f};
alignas(16) std::array<float, 4> ForwardedData{};
alignas(32) std::array<std::array<std::uint64_t, 4>, 6> AlignedTables{};
alignas(32) std::array<std::uint64_t, 4> OffsetTable{};
alignas(32) std::array<std::uint64_t, 4> SecondOffsetTable{};
alignas(256) std::array<std::byte, 1024> ColorMemory{};
constexpr std::uint32_t LinearAttrib3 = 0x9000000u;
constexpr std::uint32_t RenderTargetAttrib3 = LinearAttrib3 | (0x1bu << 14u);
constexpr std::size_t TiledTargetBytes = 65536;

struct Header {
    Shader shader{};
    ShaderUserData userData{};
};

alignas(8) Header VertexHeader{};
alignas(8) Header PixelHeader{};
alignas(8) Header SecondVertexHeader{};
alignas(8) Header RecipeVertexHeader{};
alignas(8) Header TriangleVertexHeader{};
alignas(8) Header ForwardedPixelHeader{};
alignas(8) Header DataOnlyPixelHeader{};

const Shader* Registered(Header& header, const std::uint32_t* code, std::size_t bytes, std::uint8_t type) {
    header.shader.file_header = 0x34333231u;
    header.shader.version = 0x18u;
    header.shader.header_size = sizeof(Header);
    header.shader.shader_size = static_cast<std::uint32_t>(bytes);
    header.shader.code = code;
    header.shader.type = type;
    header.shader.user_data = &header.userData;
    AgcDriverRegisterShader_nid_postfix(&header.shader);
    return &header.shader;
}

void Append(std::vector<std::uint32_t>& commands, std::uint32_t opcode, std::initializer_list<std::uint32_t> payload) {
    commands.push_back(0xc0000000u | (static_cast<std::uint32_t>(payload.size() - 1) << 16u) | (opcode << 8u));
    commands.insert(commands.end(), payload);
}

std::vector<std::uint32_t> DrawFrom(std::initializer_list<const void*> sources, const std::uint32_t* vertexCode = VertexCode.data(), const std::uint32_t* pixelCode = PixelCode.data(), const void* target = ColorMemory.data(), std::uint32_t attrib3 = LinearAttrib3) {
    const auto color = reinterpret_cast<std::uintptr_t>(target);
    const auto vertex = reinterpret_cast<std::uintptr_t>(vertexCode);
    const auto pixel = reinterpret_cast<std::uintptr_t>(pixelCode);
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
    };
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> shader{
        {0xc8, static_cast<std::uint32_t>(vertex >> 8u)}, {0xc9, static_cast<std::uint32_t>(vertex >> 40u)}, {0x8b, 1u << 1u}, {0x8c, 0},
        {0x008, static_cast<std::uint32_t>(pixel >> 8u)}, {0x009, static_cast<std::uint32_t>(pixel >> 40u)}, {0x00b, 2u << 1u},
    };
    std::vector<std::uint32_t> commands;
    Append(commands, 0x79, {0x242, 4});
    for (const auto& [offset, value] : context) Append(commands, 0x69, {offset, value});
    for (const auto& [offset, value] : shader) Append(commands, 0x76, {offset, value});
    for (const auto* source : sources) {
        const auto address = reinterpret_cast<std::uintptr_t>(source);
        Append(commands, 0x76, {0x00c, static_cast<std::uint32_t>(address)});
        Append(commands, 0x76, {0x00d, static_cast<std::uint32_t>(address >> 32u)});
        Append(commands, 0x2d, {3, 2});
    }
    return commands;
}

void MovedDataHitsTheCache(bool libraries) {
    Registered(VertexHeader, VertexCode.data(), sizeof(VertexCode), 2);
    Registered(PixelHeader, PixelCode.data(), sizeof(PixelCode), 1);
    const auto mode = std::string(libraries ? "with" : "without") + " graphics pipeline libraries";
    const auto draw = [&](std::initializer_list<const void*> sources) {
        auto commands = DrawFrom(sources);
        Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
        Require(sceAgcDriverSubmitDcb(&packet) == 0, "the draw submission failed");
        AgcDriverWaitIdle_nid_postfix();
        return AgcDriver::DriverDetail::Driver::Get().DrawCacheCounters();
    };
    static std::array<std::array<float, 4>, 8> same{};
    for (auto& entry : same) entry = {1.0f, 0.0f, 0.0f, 0.0f};
    AgcDriver::DriverDetail::DrawEntryCounters counters{};
    for (std::size_t i = 0; i < 4; ++i) counters = draw({same[i].data()});
    Require(counters.lookups == 4 && counters.hits == 0 && counters.inserts == 2, mode + ": the draws that teach the moved pointer and its contents made " + std::to_string(counters.hits) + " hits and " + std::to_string(counters.inserts) + " inserts, expected 0 and 2");
    for (std::size_t i = 4; i < same.size(); ++i) counters = draw({same[i].data()});
    Require(counters.lookups == 8 && counters.hits == 4 && counters.inserts == 2, mode + ": draws whose data moved again did not reuse the cached draw (" + std::to_string(counters.hits) + " hits in " + std::to_string(counters.lookups) + " lookups)");
    const auto other = draw({Other.data()});
    Require(other.lookups == 9 && other.hits == 4, mode + ": a draw whose moved data holds another value reused the cached draw");
    const auto again = draw({same[0].data()});
    Require(again.lookups == 10 && again.hits == 5, mode + ": a draw at an address seen before did not reuse the cached draw (" + std::to_string(again.hits) + " hits)");
}

std::atomic<bool> finisherHeld{false};
std::atomic<bool> finisherTimedOut{false};
std::atomic<std::uint64_t> finisherReleaseLookups{0};

void HoldFinisherUntilNextLookup() {
    if (!AgcDriver::DriverDetail::DrawFinisher::OnFinisherThread() || !finisherHeld.exchange(false)) return;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (AgcDriver::DriverDetail::Driver::Get().DrawCacheCounters().lookups < finisherReleaseLookups.load()) {
        if (std::chrono::steady_clock::now() >= deadline) {
            finisherTimedOut = true;
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void FinisherIsNotDrainedToLearnRelocations(bool libraries) {
    Require(AgcDriver::DriverDetail::DrawFinisher::Enabled(), "the draw finisher is off (run with APS5_DRAW_PIPELINE=1)");
    Registered(VertexHeader, VertexCode.data(), sizeof(VertexCode), 2);
    Registered(PixelHeader, PixelCode.data(), sizeof(PixelCode), 1);
    const auto mode = std::string(libraries ? "with" : "without") + " graphics pipeline libraries";
    const auto submit = [](std::initializer_list<const void*> sources) {
        auto commands = DrawFrom(sources);
        Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
        Require(sceAgcDriverSubmitDcb(&packet) == 0, "the draw submission failed");
        AgcDriverWaitIdle_nid_postfix();
        return AgcDriver::DriverDetail::Driver::Get().DrawCacheCounters();
    };
    static std::array<std::array<float, 4>, 6> same{};
    for (auto& entry : same) entry = {1.0f, 0.0f, 0.0f, 0.0f};
    AgcDriver::DriverDetail::DrawEntryCounters taught{};
    for (std::size_t i = 0; i < 4; ++i) taught = submit({same[i].data()});
    Require(taught.inserts == 2 && taught.hits == 0, mode + ": the draws that teach the moved pointer and its contents made " + std::to_string(taught.hits) + " hits and " + std::to_string(taught.inserts) + " inserts, expected 0 and 2");
    finisherReleaseLookups = taught.lookups + 2;
    finisherTimedOut = false;
    finisherHeld = true;
    AgcDriver::DriverDetail::Driver::SetCaptureCheckHook(&HoldFinisherUntilNextLookup);
    const auto packet = submit({Other.data(), same[4].data(), same[5].data()});
    AgcDriver::DriverDetail::Driver::SetCaptureCheckHook(nullptr);
    Require(!finisherHeld, mode + ": no draw of the packet was finished on the draw finisher (run with APS5_DRAW_PIPELINE=1 and APS5_PIPELINED_DRAWS)");
    Require(!finisherTimedOut, mode + ": the worker waited for the draw finisher to finish a missed draw before it looked up the next draw of the packet");
    Require(packet.lookups - taught.lookups == 3, mode + ": the packet of three draws made " + std::to_string(packet.lookups - taught.lookups) + " lookups");
    Require(packet.hits - taught.hits == 2, mode + ": the two draws of the packet whose data moved made " + std::to_string(packet.hits - taught.hits) + " hits behind a missed draw the finisher still held, expected 2");
    Require(packet.deferredLookups - taught.deferredLookups == 2, mode + ": the draw finisher validated " + std::to_string(packet.deferredLookups - taught.deferredLookups) + " of the packet's two relocated draws, expected both");
}

void FinisherValidatesBehindAQueuedStore(bool libraries) {
    Require(DrawFinisher::Enabled() && DrawPipeline::Depth() != 0, "the draw finisher is off (run with APS5_DRAW_PIPELINE=1)");
    Registered(TriangleVertexHeader, TriangleVertexCode.data(), sizeof(TriangleVertexCode), 2);
    Registered(ForwardedPixelHeader, ForwardedPixelCode.data(), sizeof(ForwardedPixelCode), 1);
    const auto mode = std::string(libraries ? "with" : "without") + " graphics pipeline libraries";
    const auto submit = [](const void* table) {
        ColorMemory.fill(std::byte{0x40});
        auto commands = DrawFrom({table}, TriangleVertexCode.data(), ForwardedPixelCode.data());
        Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
        Require(sceAgcDriverSubmitDcb(&packet) == 0, "the draw submission failed");
        AgcDriverWaitIdle_nid_postfix();
        AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(ColorMemory.data()), ColorMemory.size());
        return AgcDriver::DriverDetail::Driver::Get().DrawCacheCounters();
    };
    const auto drew = [](std::array<std::uint8_t, 4> expected) {
        for (std::size_t at = 0; at < ColorMemory.size(); at += 4) {
            std::array<std::uint8_t, 4> pixel{};
            std::memcpy(pixel.data(), ColorMemory.data() + at, pixel.size());
            if (pixel == expected) return true;
        }
        return false;
    };
    const auto data = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(ForwardedData.data()));
    for (auto& table : AlignedTables) table[0] = data;
    ForwardedData = {1.0f, 0.0f, 0.0f, 0.0f};
    AgcDriver::DriverDetail::DrawEntryCounters taught{};
    for (std::size_t i = 0; i + 1 < AlignedTables.size(); ++i) taught = submit(AlignedTables[i].data());
    Require(taught.hits != 0 && taught.deferredLookups != 0, mode + ": the teaching draws made " + std::to_string(taught.hits) + " hits and " + std::to_string(taught.deferredLookups) + " lookups on the draw finisher");
    Require(drew({255, 0, 0, 255}), mode + ": the teaching draws did not draw the data they read");
    constexpr float Stored = 0.25f;
    std::vector<std::byte> bytes(sizeof(Stored));
    std::memcpy(bytes.data(), &Stored, sizeof(Stored));
    DrawPipeline::Queue0().EnqueueStore([] {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (DrawPipeline::QueuedItems() < 2 && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        ForwardedData[0] = Stored;
    }, data, std::move(bytes));
    const auto counters = submit(AlignedTables.back().data());
    Require(counters.deferredLookups == taught.deferredLookups + 1, mode + ": the draw behind the queued store was not looked up on the draw finisher");
    Require(drew({64, 0, 0, 64}), mode + ": a relocated draw behind a queued store into the data it reads drew the data from before the store");
}

void EvictedEntriesServeNoRelocation(bool libraries) {
    Registered(VertexHeader, VertexCode.data(), sizeof(VertexCode), 2);
    Registered(PixelHeader, PixelCode.data(), sizeof(PixelCode), 1);
    Registered(SecondVertexHeader, SecondVertexCode.data(), sizeof(SecondVertexCode), 2);
    const auto mode = std::string(libraries ? "with" : "without") + " graphics pipeline libraries";
    const auto draw = [&](const float* source, const std::uint32_t* vertexCode) {
        auto commands = DrawFrom({source}, vertexCode);
        Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
        Require(sceAgcDriverSubmitDcb(&packet) == 0, "the draw submission failed");
        AgcDriverWaitIdle_nid_postfix();
        return AgcDriver::DriverDetail::Driver::Get().DrawCacheCounters();
    };
    static std::array<std::array<float, 4>, 6> same{};
    for (auto& entry : same) entry = {1.0f, 0.0f, 0.0f, 0.0f};
    alignas(16) static std::array<std::array<float, 4>, 3> others{};
    for (std::size_t i = 0; i < others.size(); ++i) others[i] = {0.25f + 0.03125f * static_cast<float>(i), 0.0f, 0.0f, 0.0f};
    AgcDriver::DriverDetail::DrawEntryCounters counters{};
    for (std::size_t i = 0; i < 4; ++i) counters = draw(same[i].data(), VertexCode.data());
    Require(counters.lookups == 4 && counters.hits == 0 && counters.inserts == 2, mode + ": the draws that teach the moved pointer and its contents made " + std::to_string(counters.hits) + " hits and " + std::to_string(counters.inserts) + " inserts, expected 0 and 2");
    const auto relocated = draw(same[4].data(), VertexCode.data());
    Require(relocated.hits == 1, mode + ": a draw whose data moved after the teaching draws did not reuse the cached draw (" + std::to_string(relocated.hits) + " hits)");
    auto evicted = relocated;
    for (const auto& entry : others) {
        draw(entry.data(), SecondVertexCode.data());
        evicted = draw(entry.data(), SecondVertexCode.data());
    }
    Require(evicted.evictions - relocated.evictions >= 2 && evicted.inserts - relocated.inserts >= 2, mode + ": draws of another vertex shader did not evict the two taught entries from the draw cache (" + std::to_string(evicted.inserts - relocated.inserts) + " inserts, " + std::to_string(evicted.evictions - relocated.evictions) + " evictions; run with APS5_DRAW_CACHE_ENTRIES=2)");
    const auto after = draw(same[5].data(), VertexCode.data());
    Require(after.lookups == evicted.lookups + 1 && after.hits == evicted.hits, mode + ": a draw whose data moved reused a draw the cache had evicted, through its relocation alias (" + std::to_string(after.hits - evicted.hits) + " hits)");
}

void RelocatingDrawsKeepTheirDonor(bool libraries) {
    Registered(VertexHeader, VertexCode.data(), sizeof(VertexCode), 2);
    Registered(PixelHeader, PixelCode.data(), sizeof(PixelCode), 1);
    Registered(SecondVertexHeader, SecondVertexCode.data(), sizeof(SecondVertexCode), 2);
    const auto mode = std::string(libraries ? "with" : "without") + " graphics pipeline libraries";
    const auto draw = [&](const float* source, const std::uint32_t* vertexCode) {
        auto commands = DrawFrom({source}, vertexCode);
        Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
        Require(sceAgcDriverSubmitDcb(&packet) == 0, "the draw submission failed");
        AgcDriverWaitIdle_nid_postfix();
        return AgcDriver::DriverDetail::Driver::Get().DrawCacheCounters();
    };
    constexpr std::size_t Rounds = 3;
    alignas(16) static std::array<std::array<float, 4>, Rounds> others{};
    for (std::size_t i = 0; i < others.size(); ++i) others[i] = {0.25f + 0.03125f * static_cast<float>(i), 0.0f, 0.0f, 0.0f};
    static std::array<std::array<float, 4>, 5 + Rounds> same{};
    for (auto& entry : same) entry = {1.0f, 0.0f, 0.0f, 0.0f};
    AgcDriver::DriverDetail::DrawEntryCounters counters{};
    for (std::size_t i = 0; i < 4; ++i) counters = draw(same[i].data(), VertexCode.data());
    Require(counters.lookups == 4 && counters.hits == 0 && counters.inserts == 2, mode + ": the draws that teach the moved pointer and its contents made " + std::to_string(counters.hits) + " hits and " + std::to_string(counters.inserts) + " inserts, expected 0 and 2");
    const auto start = draw(same[4].data(), VertexCode.data());
    Require(start.hits == 1, mode + ": a draw whose data moved after the teaching draws did not reuse the cached draw (" + std::to_string(start.hits) + " hits)");
    auto relocated = start;
    for (std::size_t i = 0; i < others.size(); ++i) {
        draw(others[i].data(), SecondVertexCode.data());
        const auto inserted = draw(others[i].data(), SecondVertexCode.data());
        relocated = draw(same[5 + i].data(), VertexCode.data());
        Require(relocated.hits == inserted.hits + 1, mode + ": a draw whose data moved again lost the cached draw it reused before each of " + std::to_string(i + 1) + " rounds of another vertex shader's draws (" + std::to_string(inserted.inserts - start.inserts) + " inserts, " + std::to_string(inserted.evictions - start.evictions) + " evictions)");
    }
    Require(relocated.evictions - start.evictions >= 2, mode + ": draws of another vertex shader evicted " + std::to_string(relocated.evictions - start.evictions) + " entries, expected at least 2 (run with APS5_DRAW_CACHE_ENTRIES=2)");
}

void SplitRunsNameTheirSharedWords() {
    alignas(16) static std::array<std::uint32_t, 4> data{1u, 2u, 3u, 4u};
    auto table = std::make_shared<ShaderRecompiler::SrtGuestWords>();
    table->words = {5u, 6u, 7u, 8u};
    const auto dataAddress = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data.data()));
    const auto tableAddress = dataAddress + 0x1000u;
    const std::array<ShaderRecompiler::MemoryRegion, 2> regions{{{dataAddress, std::as_bytes(std::span(data))}, {tableAddress, std::as_bytes(std::span(table->words))}}};
    ShaderRecompiler::SrtUserDataUse use;
    use.asBase = 0x3u;
    use.reads = {{dataAddress, 0}, {dataAddress + 8u, 1}};
    const std::array<std::shared_ptr<const ShaderRecompiler::SrtGuestWords>, 1> supplied{table};
    AgcDriver::DriverDetail::DispatchVariant variant;
    AgcDriver::DriverDetail::Driver::tagVariantRuns(variant, regions, use, true, 0, supplied);
    Require(variant.runs.size() > regions.size(), "two user-data bases into one region did not split it into several runs");
    Require(variant.shared.size() == 1u && variant.shared.front().regions == 1u, "the table region's words were not recorded as one shared run");
    const auto& shared = variant.shared.front();
    std::size_t first = 0;
    for (std::size_t run = 0; run < shared.region && run < variant.runs.size(); ++run) first += static_cast<std::size_t>((variant.runs[run].second - variant.runs[run].first) / sizeof(std::uint32_t));
    Require(shared.region < variant.runs.size() && variant.runs[shared.region].first == tableAddress && first == shared.first, "the shared words of a variant whose runs were split for relocation name run " + std::to_string(shared.region) + " of " + std::to_string(variant.runs.size()) + ", not the table's run " + std::to_string(variant.runs.size() - 1u));
}

class TiledTarget {
public:
    TiledTarget() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(TiledTargetBytes, TiledTargetBytes));
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, TiledTargetBytes, PAGE_READWRITE, TiledTargetBytes);
#else
        void* mapped = mmap(nullptr, TiledTargetBytes * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + TiledTargetBytes - 1) & ~(static_cast<std::uintptr_t>(TiledTargetBytes) - 1);
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned != begin + TiledTargetBytes) munmap(reinterpret_cast<void*>(aligned + TiledTargetBytes), begin + TiledTargetBytes - aligned);
            block = reinterpret_cast<std::uint8_t*>(aligned);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, TiledTargetBytes);
        }
#endif
        Require(block != nullptr, "cannot allocate the tiled color target");
        std::memset(block, 0, TiledTargetBytes);
        GuestAllocations::Mutation().Add(block, TiledTargetBytes, true, true, true);
    }

    TiledTarget(const TiledTarget&) = delete;
    TiledTarget& operator=(const TiledTarget&) = delete;

    const void* Data() const { return block; }

private:
    std::uint8_t* block = nullptr;
};

void RelocatedDrawsReuseTheirRecipe(bool libraries, bool retryInputs = false) {
    Registered(RecipeVertexHeader, RecipeVertexCode.data(), sizeof(RecipeVertexCode), 2);
    Registered(PixelHeader, PixelCode.data(), sizeof(PixelCode), 1);
    const auto mode = std::string(libraries ? "with" : "without") + " graphics pipeline libraries";
    static const TiledTarget target;
    const auto draw = [&](const float* source) {
        auto commands = DrawFrom({source}, RecipeVertexCode.data(), PixelCode.data(), target.Data(), RenderTargetAttrib3);
        Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
        Require(sceAgcDriverSubmitDcb(&packet) == 0, "the draw submission failed");
        AgcDriverWaitIdle_nid_postfix();
        return AgcDriver::DriverDetail::Driver::Get().DrawCacheCounters();
    };
    alignas(16) static std::array<std::array<float, 4>, 10> moved{};
    for (auto& entry : moved) entry = {0.75f, 0.0f, 0.0f, 0.0f};
    for (std::size_t i = 0; i < 4; ++i) draw(moved[retryInputs ? 0 : i].data());
    namespace Graphics = AgcDriver::Graphics;
    if (retryInputs) {
        Graphics::FlushPipelineInputs();
        const auto path = Graphics::PipelineInputsPath();
        const auto inputs = Graphics::ReadPipelineInputs(path);
        Require(inputs.headerValid && !inputs.graphics.empty(), "the initial draw never recorded its input recipe");
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        const auto write = [&](const std::vector<std::byte>& bytes) {
            out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        };
        write(Graphics::EncodePipelineInputsHeader());
        for (const auto& request : inputs.requests) write(Graphics::EncodePipelineInputRequest(request));
        out.close();
        Require(out.good(), "could not restore the stage inputs without the recipe");
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
    }
    const auto start = AgcDriver::DriverDetail::Driver::Get().DrawCacheCounters();
    const auto recipesBefore = AgcDriver::VulkanDevice::DrawRecipeHits();
    AgcDriver::DriverDetail::DrawEntryCounters counters = start;
    for (std::size_t i = 4; i < moved.size(); ++i) counters = draw(moved[retryInputs ? 0 : i].data());
    const auto recipeHits = AgcDriver::VulkanDevice::DrawRecipeHits() - recipesBefore;
    const auto hits = counters.hits - start.hits;
    Require(hits == moved.size() - 4, mode + ": draws whose data moved again made " + std::to_string(hits) + " draw-cache hits, expected " + std::to_string(moved.size() - 4));
    Require(recipeHits == hits, mode + ": " + std::to_string(recipeHits) + " of " + std::to_string(hits) + " draws served by a relocated entry were recorded from the cached draw's recipe, expected all");
    if (retryInputs) {
        Graphics::FlushPipelineInputs();
        const auto inputs = Graphics::ReadPipelineInputs(Graphics::PipelineInputsPath());
        Require(inputs.headerValid && !inputs.graphics.empty(), "cached draws did not restore their missing input recipe");
    }
}

void UnrelocatedAliasesStayOut(bool libraries) {
    Registered(SecondVertexHeader, SecondVertexCode.data(), sizeof(SecondVertexCode), 2);
    Registered(PixelHeader, PixelCode.data(), sizeof(PixelCode), 1);
    const auto mode = std::string(libraries ? "with" : "without") + " graphics pipeline libraries";
    const auto draw = [&](const float* source) {
        auto commands = DrawFrom({source}, SecondVertexCode.data());
        Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
        Require(sceAgcDriverSubmitDcb(&packet) == 0, "the draw submission failed");
        AgcDriverWaitIdle_nid_postfix();
        return AgcDriver::DriverDetail::Driver::Get().DrawCacheCounters();
    };
    alignas(16) static std::array<float, 4> repeated{1.0f, 0.0f, 0.0f, 0.0f};
    alignas(16) static std::array<std::array<std::array<float, 4>, 2>, 12> twice{};
    for (std::size_t i = 0; i < twice.size(); ++i) {
        for (auto& entry : twice[i]) entry = {0.25f + 0.03125f * static_cast<float>(i), 0.0f, 0.0f, 0.0f};
    }
    draw(repeated.data());
    const auto start = draw(repeated.data());
    AgcDriver::DriverDetail::DrawEntryCounters counters = start;
    for (const auto& pair : twice) {
        for (const auto& entry : pair) draw(entry.data());
        counters = draw(repeated.data());
    }
    const auto inserts = counters.inserts - start.inserts;
    Require(inserts <= AgcDriver::DriverDetail::DrawRelocationTrial::ProbationAdmissions, mode + ": draws whose alias repeats but never relocates were cached (" + std::to_string(inserts) + " inserts for " + std::to_string(twice.size()) + " aliases)");
    Require(counters.hits - start.hits == twice.size(), mode + ": the exact key of a repeated draw lost its hits next to draws whose alias never relocates (" + std::to_string(counters.hits - start.hits) + " hits in " + std::to_string(twice.size()) + " draws)");
}

std::atomic<bool> RestartArmed{false};
std::atomic<bool> RestartChecked{false};

void ChangeForwardedDataBeforeCheck() {
    if (!RestartArmed.exchange(false)) return;
    RestartChecked.store(DrawFinisher::OnFinisherThread());
    ForwardedData[0] = 0.25f;
}

void MovedForwardedWordReachesStageDataHit(bool libraries, bool inputs = false) {
    Registered(TriangleVertexHeader, TriangleVertexCode.data(), sizeof(TriangleVertexCode), 2);
    Registered(ForwardedPixelHeader, ForwardedPixelCode.data(), sizeof(ForwardedPixelCode), 1);
    const auto mode = std::string(libraries ? "with" : "without") + " graphics pipeline libraries";
    constexpr std::byte Kept{0x40};
    const auto draw = [&](const void* table) {
        ColorMemory.fill(Kept);
        auto commands = DrawFrom({table}, TriangleVertexCode.data(), ForwardedPixelCode.data());
        Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
        Require(sceAgcDriverSubmitDcb(&packet) == 0, "the draw submission failed");
        AgcDriverWaitIdle_nid_postfix();
        AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(ColorMemory.data()), ColorMemory.size());
        return AgcDriver::DriverDetail::Driver::Get().DrawCacheCounters();
    };
    const auto pixels = [&](std::array<std::uint8_t, 4> expected) {
        std::size_t drawn = 0;
        for (std::size_t at = 0; at < ColorMemory.size(); at += 4) {
            const std::array<std::uint8_t, 4> pixel{static_cast<std::uint8_t>(ColorMemory[at]), static_cast<std::uint8_t>(ColorMemory[at + 1]), static_cast<std::uint8_t>(ColorMemory[at + 2]), static_cast<std::uint8_t>(ColorMemory[at + 3])};
            if (pixel == std::array<std::uint8_t, 4>{0x40, 0x40, 0x40, 0x40}) continue;
            if (pixel != expected) return "pixel " + std::to_string(at / 4) + " is " + std::to_string(pixel[0]) + "," + std::to_string(pixel[1]) + "," + std::to_string(pixel[2]) + "," + std::to_string(pixel[3]) + ", expected " + std::to_string(expected[0]) + "," + std::to_string(expected[1]) + "," + std::to_string(expected[2]) + "," + std::to_string(expected[3]);
            ++drawn;
        }
        return drawn == 0 ? std::string("the draw wrote no pixel") : std::string();
    };
    const auto data = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(ForwardedData.data()));
    for (auto& table : AlignedTables) table[0] = data;
    OffsetTable[2] = data;
    ForwardedData = {1.0f, 0.0f, 0.0f, 0.0f};
    const auto start = AgcDriver::DriverDetail::Driver::Get().DrawCacheCounters();
    AgcDriver::DriverDetail::DrawEntryCounters counters{};
    for (const auto& table : AlignedTables) counters = draw(table.data());
    Require(counters.hits != start.hits, mode + ": draws whose pointer table moved to identical contents never reused the cached draw (" + std::to_string(counters.lookups - start.lookups) + " lookups, " + std::to_string(counters.inserts - start.inserts) + " inserts)");
    const auto taught = pixels({255, 0, 0, 255});
    Require(taught.empty(), mode + ": a draw through a pointer table with bit 4 of its address clear: " + taught);
    ForwardedData[0] = 0.25f;
    const auto before = counters;
    if (inputs) AgcDriver::Graphics::FlushPipelineInputs();
    const auto lostBefore = AgcDriver::Graphics::PipelineInputLostDraws();
    counters = draw(&OffsetTable[2]);
    Require(counters.lookups == before.lookups + 1 && counters.hits == before.hits + 1 && counters.stageDataHits == before.stageDataHits + 1, mode + ": a draw whose pointer table moved and whose data changed in place was not a relocated stage data hit (" + std::to_string(counters.hits - before.hits) + " hits, " + std::to_string(counters.stageDataHits - before.stageDataHits) + " stage data hits)");
    if (inputs) {
        AgcDriver::Graphics::FlushPipelineInputs();
        const auto lost = AgcDriver::Graphics::PipelineInputLostDraws() - lostBefore;
        Require(lost == 0, mode + ": a stage data hit lost its graphics input (" + std::to_string(lost) + " lost draws)");
    }
    const auto moved = pixels({64, 255, 255, 64});
    Require(moved.empty(), mode + ": a relocated stage data hit did not draw with the moved user word: " + moved);

    ForwardedData[0] = 1.0f;
    RestartChecked.store(false);
    RestartArmed.store(true);
    AgcDriver::DriverDetail::Driver::SetCaptureCheckHook(&ChangeForwardedDataBeforeCheck);
    const auto restartedCounters = draw(&OffsetTable[2]);
    AgcDriver::DriverDetail::Driver::SetCaptureCheckHook(nullptr);
    Require(!RestartArmed.load(), mode + ": the capture check did not run for the relocated draw");
    const bool pipelined = DrawFinisher::Enabled() && DrawPipeline::Depth() != 0;
    Require(!pipelined || RestartChecked.load(), mode + ": the pipelined relocated draw was checked on the queue worker, not the draw finisher, so its restart patch and skip count were not exercised");
    if (RestartChecked.load()) {
        const auto skipped = restartedCounters.restartPatchSkipped - counters.restartPatchSkipped;
        const auto expected = std::getenv("APS5_VERIFY_DRAW_RECIPE") != nullptr ? 1u : 0u;
        Require(skipped == expected, mode + ": the finisher restart re-patched a decode that the recipe verification had already replaced, or skipped a patch it needed (" + std::to_string(skipped) + " skips, expected " + std::to_string(expected) + ")");
    }
    std::printf("%s: relocated hit whose data changed before its capture check (checked on the %s): %llu hits, %llu inserts\n", mode.c_str(), RestartChecked.load() ? "draw finisher" : "queue worker", static_cast<unsigned long long>(restartedCounters.hits - counters.hits), static_cast<unsigned long long>(restartedCounters.inserts - counters.inserts));
    const auto restarted = pixels({64, 255, 255, 64});
    Require(restarted.empty(), mode + ": a relocated hit recaptured after its data changed did not draw with its own user word: " + restarted);
    const auto other = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Other.data()));
    for (auto& table : AlignedTables) table[0] = other;
    const auto again = draw(&OffsetTable[2]);
    std::printf("%s: the same draw again after the donor tables moved to other data: %llu hits, %llu inserts\n", mode.c_str(), static_cast<unsigned long long>(again.hits - restartedCounters.hits), static_cast<unsigned long long>(again.inserts - restartedCounters.inserts));
    const auto repeated = pixels({64, 255, 255, 64});
    Require(repeated.empty(), mode + ": a draw cached after its relocated hit was recaptured drew through the donor's user word: " + repeated);
    SecondOffsetTable[2] = data;
    const auto moved2 = draw(&SecondOffsetTable[2]);
    std::printf("%s: a draw through a second moved table at the same alignment: %llu lookups, %llu hits, %llu stage data hits, %llu inserts\n", mode.c_str(), static_cast<unsigned long long>(moved2.lookups - again.lookups), static_cast<unsigned long long>(moved2.hits - again.hits), static_cast<unsigned long long>(moved2.stageDataHits - again.stageDataHits), static_cast<unsigned long long>(moved2.inserts - again.inserts));
    Require(moved2.hits == again.hits + 1 && moved2.inserts == again.inserts, mode + ": a draw through a second moved table was not a relocated hit after its alias's entry was recaptured (" + std::to_string(moved2.hits - again.hits) + " hits, " + std::to_string(moved2.inserts - again.inserts) + " inserts)");
    const auto second = pixels({64, 255, 255, 64});
    Require(second.empty(), mode + ": a draw through a second moved table drew wrong pixels: " + second);
}

void DataOnlyMovedTableKeepsItsStage(bool libraries) {
    Registered(TriangleVertexHeader, TriangleVertexCode.data(), sizeof(TriangleVertexCode), 2);
    Registered(DataOnlyPixelHeader, DataOnlyPixelCode.data(), sizeof(DataOnlyPixelCode), 1);
    const auto mode = std::string(libraries ? "with" : "without") + " graphics pipeline libraries";
    constexpr std::byte Kept{0x40};
    const auto draw = [&](const void* table) {
        ColorMemory.fill(Kept);
        auto commands = DrawFrom({table}, TriangleVertexCode.data(), DataOnlyPixelCode.data(), ColorMemory.data(), LinearAttrib3);
        Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
        Require(sceAgcDriverSubmitDcb(&packet) == 0, "the draw submission failed");
        AgcDriverWaitIdle_nid_postfix();
        AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(ColorMemory.data()), ColorMemory.size());
        return AgcDriver::DriverDetail::Driver::Get().DrawCacheCounters();
    };
    const auto data = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(ForwardedData.data()));
    for (auto& table : AlignedTables) table[0] = data;
    ForwardedData = {1.0f, 0.0f, 0.0f, 0.0f};
    draw(AlignedTables[0].data());
    const auto before = draw(AlignedTables[0].data());
    ForwardedData[0] = 0.25f;
    const auto after = draw(AlignedTables[1].data());
    Require(after.lookups == before.lookups + 1, mode + ": the moved-table draw did not run exactly once");
    Require(after.dataHits == before.dataHits + 1, mode + ": a draw whose table pointer moved was not a data-only hit (" + std::to_string(after.dataHits - before.dataHits) + " data-only hits, " + std::to_string(after.dataStagesReused - before.dataStagesReused) + " stages reused, " + std::to_string(after.dataStagesCompiled - before.dataStagesCompiled) + " compiled)");
    Require(after.dataStagesCompiled == before.dataStagesCompiled, mode + ": a draw whose table pointer moved compiled a stage (" + std::to_string(after.dataStagesCompiled - before.dataStagesCompiled) + " compiled)");
    Require(after.dataStagesReused == before.dataStagesReused + 2, mode + ": a draw whose table pointer moved reused " + std::to_string(after.dataStagesReused - before.dataStagesReused) + " stages, expected both");
    std::size_t drawn = 0;
    for (std::size_t at = 0; at < ColorMemory.size(); at += 4u) {
        const std::array<std::uint8_t, 4> pixel{static_cast<std::uint8_t>(ColorMemory[at]), static_cast<std::uint8_t>(ColorMemory[at + 1]), static_cast<std::uint8_t>(ColorMemory[at + 2]), static_cast<std::uint8_t>(ColorMemory[at + 3])};
        if (pixel == std::array<std::uint8_t, 4>{0x40u, 0x40u, 0x40u, 0x40u}) continue;
        Require(pixel == std::array<std::uint8_t, 4>{64u, 0u, 0u, 64u}, mode + ": a data-only hit through the moved table drew a stale pixel " + std::to_string(at / 4u) + " = " + std::to_string(pixel[0]) + "," + std::to_string(pixel[1]) + "," + std::to_string(pixel[2]) + "," + std::to_string(pixel[3]));
        ++drawn;
    }
    Require(drawn != 0u, mode + ": a data-only hit through the moved table wrote no pixels");
}

}

int main(int argc, char** argv) {
    struct Cleanup {
        std::filesystem::path directory;
        ~Cleanup() {
            if (directory.empty()) return;
            std::error_code error;
            std::filesystem::remove_all(directory, error);
        }
    } cleanup;
    try {
        const bool retryInputs = argc == 2 && std::string(argv[1]) == "--retry-inputs";
        if (retryInputs) {
            cleanup.directory = std::filesystem::temp_directory_path() / ("anyps5-recipe-inputs-" + std::to_string(std::random_device{}()));
            Require(std::filesystem::create_directory(cleanup.directory), "could not create the draw recipe input fixture");
            Require(setenv("ANYPS5_SHADER_CACHE_DIR", cleanup.directory.string().c_str(), 1) == 0 &&
                    setenv("ANYPS5_NO_SHADER_CACHE", "0", 1) == 0 && setenv("APS5_NO_PIPELINE_JOURNAL", "0", 1) == 0 &&
                    setenv("APS5_PIPELINE_INPUTS", "1", 1) == 0, "could not enable pipeline input capture");
        }
        const bool evicted = argc == 2 && std::string(argv[1]) == "--evicted";
        const bool kept = argc == 2 && std::string(argv[1]) == "--kept";
        const bool finisher = argc == 2 && std::string(argv[1]) == "--finisher";
        const bool promoteOwn = argc == 2 && std::string(argv[1]) == "--promote-own";
        if (!evicted && !kept && !finisher && !promoteOwn) SplitRunsNameTheirSharedWords();
        bool libraries = false;
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            libraries = device->GraphicsPipelineLibraries();
        }
        if (!libraries && std::getenv("APS5_NO_GPL") == nullptr) return VulkanTestSkipped;
        if (promoteOwn) {
            PromotionKeepsOwnedVariants();
            AgcDriverShutdown_nid_postfix();
            std::cout << "A promoted draw variant kept the entry's own counted variants\n";
            return 0;
        }
        if (retryInputs) {
            RelocatedDrawsReuseTheirRecipe(libraries, true);
            MovedForwardedWordReachesStageDataHit(libraries);
            AgcDriverShutdown_nid_postfix();
            return 0;
        }
        if (evicted) {
            EvictedEntriesServeNoRelocation(libraries);
            AgcDriverShutdown_nid_postfix();
            std::cout << "An evicted draw served no relocation " << (libraries ? "with" : "without") << " graphics pipeline libraries\n";
            return 0;
        }
        if (finisher) {
            FinisherIsNotDrainedToLearnRelocations(libraries);
            FinisherValidatesBehindAQueuedStore(libraries);
            AgcDriverShutdown_nid_postfix();
            std::cout << "The draw finisher kept a missed draw while the next draw was looked up " << (libraries ? "with" : "without") << " graphics pipeline libraries\n";
            return 0;
        }
        if (kept) {
            RelocatingDrawsKeepTheirDonor(libraries);
            AgcDriverShutdown_nid_postfix();
            std::cout << "A draw relocated from a cached draw kept it cached " << (libraries ? "with" : "without") << " graphics pipeline libraries\n";
            return 0;
        }
        MovedDataHitsTheCache(libraries);
        RelocatedDrawsReuseTheirRecipe(libraries);
        UnrelocatedAliasesStayOut(libraries);
        MovedForwardedWordReachesStageDataHit(libraries);
        DataOnlyMovedTableKeepsItsStage(libraries);
        if (std::getenv("APS5_VERIFY_DRAW_RECIPE") != nullptr) {
            const auto counters = AgcDriver::DriverDetail::Driver::Get().DrawCacheCounters();
            Require(counters.verifyDecodeMismatches == 0, "the effective relocated draw decode differed from its full decode");
        }
        AgcDriverShutdown_nid_postfix();
        std::cout << "A draw whose data moved reused the cached draw " << (libraries ? "with" : "without") << " graphics pipeline libraries\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
