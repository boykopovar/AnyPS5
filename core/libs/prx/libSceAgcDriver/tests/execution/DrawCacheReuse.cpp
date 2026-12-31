#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineLibrary.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Pipeline.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "VulkanTestDevice.hpp"
#include "ControlFlow/RequestSerializer.hpp"
#include "Recompiler.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <sstream>
#include <string_view>
#include <initializer_list>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using AgcDriver::DriverDetail::DrawMiss;
using AgcDriver::DriverDetail::DrawKeySightings;

constexpr std::uint32_t TriangleList = 4u;
constexpr std::uint32_t TriangleStrip = 6u;

alignas(256) constexpr std::array<std::uint32_t, 8> VertexCode{0x7e000208u, 0x7e020280u, 0x7e040280u, 0x7e0602f2u, 0xf80008cfu, 0x03020100u, 0xbf810000u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 16> TriangleVertexCode{
    0x7e000d05u, 0x080200f4u, 0x10020300u, 0x100202f4u, 0x060202f3u, 0x060400f3u, 0x10040500u, 0x060404f3u,
    0x7e060280u, 0x7e0802f2u, 0xf80008cfu, 0x04030201u, 0xbf810000u,
};
alignas(256) constexpr auto FullPushTriangleVertexCode = [] {
    std::array<std::uint32_t, TriangleVertexCode.size() + 32> code{};
    std::copy_n(TriangleVertexCode.begin(), 8, code.begin());
    for (std::uint32_t word = 0; word < 32; ++word) code[8 + word] = 0x06020208u + word;
    std::copy(TriangleVertexCode.begin() + 8, TriangleVertexCode.end(), code.begin() + 40);
    return code;
}();
alignas(256) constexpr std::array<std::uint32_t, 16> OffsetTriangleVertexCode{
    0x7e000d05u, 0x080200f4u, 0x10020300u, 0x100202f4u, 0x060202f3u, 0x060400f3u, 0x10040500u, 0x060404f3u,
    0x7e0c0c08u, 0x06020306u, 0x7e060280u, 0x7e0802f2u, 0xf80008cfu, 0x04030201u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 8> PixelCode{0x7e000200u, 0x7e020280u, 0xf800180fu, 0x00010100u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 8> ConstantPixelCode{0xf4000080u, 0xfa000000u, 0xbf8cc07fu, 0x7e000202u, 0x7e020280u, 0xf800180fu, 0x00010100u, 0xbf810000u};
alignas(256) std::array<std::byte, 1024> ColorMemory{};
alignas(256) std::array<float, 4> PixelConstant{};

struct Header {
    Shader shader{};
    ShaderUserData userData{};
};

alignas(8) Header VertexHeader{};
alignas(8) Header PixelHeader{};
alignas(8) Header TriangleVertexHeader{};
alignas(8) Header FullPushTriangleVertexHeader{};
alignas(8) Header ConstantPixelHeader{};
alignas(8) Header OffsetTriangleVertexHeader{};
alignas(256) std::array<std::uint32_t, 4> IndirectRecord{3, 1, 0, 0};
alignas(256) std::array<std::uint32_t, 8> OffsetRecords{3, 1, 4, 0, 3, 1, 0, 0};
alignas(256) std::array<std::uint32_t, 4> OffsetRecord{3, 1, 0, 0};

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

std::vector<std::uint32_t> Draws(float scale, const std::uint32_t* vertexCode, std::uint32_t vertexUserSgprs, const std::uint32_t* pixelCode, std::uint32_t pixelUserSgprs, const std::vector<std::vector<std::uint32_t>>& pixelWords, std::uint32_t primitive = TriangleList) {
    const auto color = reinterpret_cast<std::uintptr_t>(ColorMemory.data());
    const auto vertex = reinterpret_cast<std::uintptr_t>(vertexCode);
    const auto pixel = reinterpret_cast<std::uintptr_t>(pixelCode);
    const auto resources = [](std::uint32_t count) { return ((count & 0x1fu) << 1u) | ((count & 0x20u) << 22u); };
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
        {0x10f, std::bit_cast<std::uint32_t>(scale)}, {0x110, std::bit_cast<std::uint32_t>(scale)},
        {0x111, std::bit_cast<std::uint32_t>(-2.0f)}, {0x112, std::bit_cast<std::uint32_t>(2.0f)},
        {0x113, std::bit_cast<std::uint32_t>(1.0f)}, {0x114, 0},
        {0xb4, 0}, {0xb5, std::bit_cast<std::uint32_t>(1.0f)},
        {0x2fe, 0}, {0x302, 0}, {0x306, 0}, {0x30a, 0},
    };
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> shader{
        {0xc8, static_cast<std::uint32_t>(vertex >> 8u)}, {0xc9, static_cast<std::uint32_t>(vertex >> 40u)}, {0x8b, resources(vertexUserSgprs)}, {0x8c, 0},
        {0x008, static_cast<std::uint32_t>(pixel >> 8u)}, {0x009, static_cast<std::uint32_t>(pixel >> 40u)}, {0x00b, resources(pixelUserSgprs)},
    };
    std::vector<std::uint32_t> commands;
    Append(commands, 0x79, {0x242, primitive});
    for (const auto& [offset, value] : context) Append(commands, 0x69, {offset, value});
    for (const auto& [offset, value] : shader) Append(commands, 0x76, {offset, value});
    for (const auto& words : pixelWords) {
        for (std::uint32_t k = 0; k < words.size(); ++k) Append(commands, 0x76, {0x00c + k, words[k]});
        Append(commands, 0x2d, {3, 2});
    }
    return commands;
}

AgcDriver::DriverDetail::DrawEntryCounters Submit(std::vector<std::uint32_t> commands) {
    Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&packet) == 0, "the draw submission failed");
    AgcDriverWaitIdle_nid_postfix();
    return AgcDriver::DriverDetail::Driver::Get().DrawCacheCounters();
}

AgcDriver::DriverDetail::DrawEntryCounters Submit(float scale, std::initializer_list<float> pixelWords) {
    std::vector<std::vector<std::uint32_t>> words;
    for (const auto word : pixelWords) words.push_back({std::bit_cast<std::uint32_t>(word)});
    return Submit(Draws(scale, VertexCode.data(), 1, PixelCode.data(), 1, words));
}

AgcDriver::DriverDetail::DrawEntryCounters SubmitConstantDraws(std::size_t draws, std::uint32_t primitive = TriangleList) {
    const auto constant = reinterpret_cast<std::uintptr_t>(PixelConstant.data());
    const std::vector<std::vector<std::uint32_t>> words(draws, {static_cast<std::uint32_t>(constant), static_cast<std::uint32_t>(constant >> 32u)});
    return Submit(Draws(32.0f, TriangleVertexCode.data(), 0, ConstantPixelCode.data(), 2, words, primitive));
}

unsigned BrightestColorByte() {
    AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(ColorMemory.data()), ColorMemory.size());
    unsigned brightest = 0;
    for (const auto value : ColorMemory) brightest = std::max(brightest, static_cast<unsigned>(value));
    return brightest;
}

void GraphicsPipelineClockTests(bool enabled) {
    Require(KernelGuestClockPauseEnabled_nid_no_patch() == enabled, "unexpected clock setting for the graphics pipeline test");
    Registered(TriangleVertexHeader, TriangleVertexCode.data(), sizeof(TriangleVertexCode), 2);
    Registered(ConstantPixelHeader, ConstantPixelCode.data(), sizeof(ConstantPixelCode), 1);
    ColorMemory.fill(std::byte{0});
    PixelConstant[0] = 0.125f;
    SubmitConstantDraws(1, TriangleStrip);
    Require(BrightestColorByte() == 32, "the shader warmup produced the wrong pixel");
    PixelConstant[0] = 0.25f;
    const auto before = AgcDriver::Graphics::PipelineStoreTotals();
    const auto initial = KernelGuestClockPauseGeneration_nid_no_patch();
    SubmitConstantDraws(1);
    const auto cold = KernelGuestClockPauseGeneration_nid_no_patch();
    const auto built = AgcDriver::Graphics::PipelineStoreTotals();
    Require(built.misses == before.misses + 1, "the triangle list did not build a graphics pipeline");
    Require(BrightestColorByte() == 64, "the first triangle list draw produced the wrong pixel");
    PixelConstant[0] = 1.0f;
    SubmitConstantDraws(1);
    const auto warm = KernelGuestClockPauseGeneration_nid_no_patch();
    const auto hit = AgcDriver::Graphics::PipelineStoreTotals();
    Require(hit.misses == built.misses && hit.hits > built.hits, "the repeated triangle list missed the graphics pipeline store");
    Require(BrightestColorByte() == 255, "the repeated triangle list did not refresh the pixel");
    Require(warm == cold, "a graphics pipeline hit held the guest clock");
    std::cout << "Graphics clock holds on miss " << cold - initial << ", on hit " << warm - cold << '\n';
    Require(enabled ? cold == initial + 1 : cold == initial, "unexpected guest clock hold count on a graphics pipeline miss");
    if (enabled) {
        KernelPauseGuestClock_nid_no_patch();
        KernelResumeGuestClock_nid_no_patch();
        Require(KernelGuestClockPauseGeneration_nid_no_patch() == warm + 1, "graphics pipeline creation left the clock paused");
    }
}

void ThirdDrawHitsTheCache(bool libraries) {
    Registered(VertexHeader, VertexCode.data(), sizeof(VertexCode), 2);
    Registered(PixelHeader, PixelCode.data(), sizeof(PixelCode), 1);
    const auto counters = Submit(32.0f, {1.0f, 1.0f, 1.0f});
    const auto mode = std::string(libraries ? "with" : "without") + " graphics pipeline libraries";
    const auto layout = counters.misses[static_cast<std::size_t>(DrawMiss::Layout)];
    Require(counters.lookups == 3 && counters.absent == 2, mode + ": the three draws made " + std::to_string(counters.lookups) + " draw-cache lookups (" + std::to_string(counters.absent) + " without an entry), expected 3 lookups with 2 absent");
    Require(counters.inserts == 1, mode + ": the three draws inserted " + std::to_string(counters.inserts) + " draw entries, expected 1: a key is cached the second time it is seen");
    Require(layout == 0, mode + ": the repeated draw missed the draw cache on its push offset (" + std::to_string(layout) + " layout misses)");
    Require(counters.hits == 1, mode + ": the repeated draw did not reuse the cached draw (" + std::to_string(counters.hits) + " hits)");
}

void UserDataDrawsReuseTheirShape(bool libraries) {
    const auto mode = std::string(libraries ? "with" : "without") + " graphics pipeline libraries";
    const bool verify = std::getenv("APS5_VERIFY_DRAW_DATA_HITS") != nullptr;
    const auto before = AgcDriver::DriverDetail::Driver::Get().DrawCacheCounters();
    const auto known = Submit(32.0f, {2.0f, 3.0f, 4.0f});
    Require(known.lookups - before.lookups == 3 && known.absent - before.absent == 3, mode + ": three draws with new user words did not miss the draw key three times");
    Require(known.dataHits - before.dataHits == 3, mode + ": " + std::to_string(known.dataHits - before.dataHits) + " of three draws that differ from a cached draw only in user words reused its decode, expected 3");
    Require(known.inserts == before.inserts, mode + ": a new key of a shape that has an entry was cached at its first sight");
    const auto stages = known.dataStagesReused + known.dataStagesCompiled - before.dataStagesReused - before.dataStagesCompiled;
    Require(stages == 6, mode + ": the three data-only hits accounted " + std::to_string(stages) + " stages, expected 6");
    Require(verify ? known.dataVerified - before.dataVerified == 3 : known.dataStagesReused - before.dataStagesReused == 3, mode + ": the data-only hits reused " + std::to_string(known.dataStagesReused - before.dataStagesReused) + " stages and verified " + std::to_string(known.dataVerified - before.dataVerified) + ", expected the 3 vertex stages, whose user words did not change");
    const auto fresh = Submit(16.0f, {5.0f, 6.0f, 7.0f});
    Require(fresh.inserts - known.inserts == 1, mode + ": three keys of a new shape inserted " + std::to_string(fresh.inserts - known.inserts) + " draw entries, expected 1: the shape's second key");
    Require(fresh.dataHits - known.dataHits == 1, mode + ": the third key of a new shape made " + std::to_string(fresh.dataHits - known.dataHits) + " data-only hits, expected 1");
}

void StageDataHitsRefreshTheirWords(bool libraries) {
    const auto mode = std::string(libraries ? "with" : "without") + " graphics pipeline libraries";
    const bool verify = std::getenv("APS5_VERIFY_DRAW_DATA_HITS") != nullptr;
    const bool enabled = std::getenv("APS5_NO_DRAW_STAGE_DATA_HITS") == nullptr;
    Registered(TriangleVertexHeader, TriangleVertexCode.data(), sizeof(TriangleVertexCode), 2);
    Registered(ConstantPixelHeader, ConstantPixelCode.data(), sizeof(ConstantPixelCode), 1);
    ColorMemory.fill(std::byte{0});
    PixelConstant[0] = 0.25f;
    const auto before = AgcDriver::DriverDetail::Driver::Get().DrawCacheCounters();
    const auto cached = SubmitConstantDraws(3);
    Require(cached.inserts - before.inserts == 1 && cached.hits - before.hits == 1, mode + ": three draws of a pixel shader reading a constant through its user words did not insert once and hit once");
    Require(!enabled || cached.stageDataInserts - before.stageDataInserts == 1, mode + ": the inserted draw recorded " + std::to_string(cached.stageDataInserts - before.stageDataInserts) + " stages with data positions, expected the fragment stage");
    Require(BrightestColorByte() == 64, mode + ": the draws of constant 0.25 wrote " + std::to_string(BrightestColorByte()) + ", expected 64");
    PixelConstant[0] = 1.0f;
    const auto refreshed = SubmitConstantDraws(1);
    const auto fragmentMisses = refreshed.misses[static_cast<std::size_t>(DrawMiss::FragmentDiffering)] - cached.misses[static_cast<std::size_t>(DrawMiss::FragmentDiffering)];
    if (!enabled) {
        Require(fragmentMisses == 1, mode + ": with stage data hits off, a changed constant did not miss on the fragment stage");
    } else if (verify) {
        Require(refreshed.stageDataVerified - cached.stageDataVerified == 1, mode + ": the stage data hit was verified " + std::to_string(refreshed.stageDataVerified - cached.stageDataVerified) + " times, expected once");
    } else {
        Require(refreshed.hits - cached.hits == 1 && fragmentMisses == 0, mode + ": a draw whose constant changed missed the cached draw");
        Require(refreshed.stageDataHits - cached.stageDataHits == 1 && refreshed.stageDataWords - cached.stageDataWords == 1, mode + ": the hit refreshed " + std::to_string(refreshed.stageDataWords - cached.stageDataWords) + " words in " + std::to_string(refreshed.stageDataHits - cached.stageDataHits) + " stages, expected 1 word in the fragment stage");
        Require(refreshed.inserts == cached.inserts, mode + ": a stage data hit inserted a draw entry");
    }
    Require(BrightestColorByte() == 255, mode + ": the draw of constant 1.0 wrote " + std::to_string(BrightestColorByte()) + ", expected 255");
}

void OversizedEntriesAreNotInserted() {
    using AgcDriver::DriverDetail::Driver;
    constexpr std::uint64_t MiB = std::uint64_t{1} << 20u;
    Require(Driver::DrawCacheEntryLimit(256 * MiB, nullptr) == 0 && Driver::DrawCacheEntryLimit(256 * MiB, "") == 0, "a draw-cache entry was limited without APS5_DRAW_CACHE_ENTRY_BYTES");
    Require(Driver::DrawCacheEntryLimit(256 * MiB, "1048576") == MiB && Driver::DrawCacheEntryLimit(256 * MiB, "0") == 0, "APS5_DRAW_CACHE_ENTRY_BYTES did not set the draw-cache entry limit, with 0 for none");
    Registered(TriangleVertexHeader, TriangleVertexCode.data(), sizeof(TriangleVertexCode), 2);
    Registered(ConstantPixelHeader, ConstantPixelCode.data(), sizeof(ConstantPixelCode), 1);
    ColorMemory.fill(std::byte{0});
    PixelConstant[0] = 0.25f;
    const auto limit = AgcDriver::DriverDetail::Driver::DrawCacheEntryBytes();
    Require(limit != 0, "the entry limit run did not set APS5_DRAW_CACHE_ENTRY_BYTES");
    const auto before = AgcDriver::DriverDetail::Driver::Get().DrawCacheCounters();
    const auto rejected = SubmitConstantDraws(3);
    const auto counts = std::to_string(rejected.lookups - before.lookups) + " lookups, " + std::to_string(rejected.inserts - before.inserts) + " inserts, " + std::to_string(rejected.hits - before.hits) + " hits, " + std::to_string(rejected.oversized - before.oversized) + " entries over the limit";
    Require(rejected.lookups - before.lookups == 3 && rejected.oversized - before.oversized == 2, "three draws under a " + std::to_string(limit) + " byte entry limit made " + counts + ", expected 3 lookups and the two insert attempts over the limit");
    Require(rejected.oversizedBytes - before.oversizedBytes > 2 * limit, "the two entries over the limit were counted as " + std::to_string(rejected.oversizedBytes - before.oversizedBytes) + " bytes, expected more than the limit each");
    Require(rejected.inserts == before.inserts && rejected.hits == before.hits && AgcDriver::DriverDetail::Driver::Get().DrawCacheSize().entries == 0, "an entry over the limit was cached: " + counts);
    Require(rejected.stageDataInserts == before.stageDataInserts && rejected.stageDataPositions == before.stageDataPositions, "entries over the limit were counted as " + std::to_string(rejected.stageDataInserts - before.stageDataInserts) + " stage inserts with " + std::to_string(rejected.stageDataPositions - before.stageDataPositions) + " data positions, expected none");
    Require(BrightestColorByte() == 64, "the draws of constant 0.25 whose entries were not kept wrote " + std::to_string(BrightestColorByte()) + ", expected 64");
    PixelConstant[0] = 1.0f;
    const auto next = SubmitConstantDraws(1);
    Require(next.hits == rejected.hits && next.oversized - rejected.oversized == 1, "a draw after its entry was refused hit the cache or was not refused again");
    Require(BrightestColorByte() == 255, "the draw of constant 1.0 after its entry was refused wrote " + std::to_string(BrightestColorByte()) + ", expected 255");
}

void RefreshedStageDataVerifies() {
    Registered(TriangleVertexHeader, TriangleVertexCode.data(), sizeof(TriangleVertexCode), 2);
    Registered(ConstantPixelHeader, ConstantPixelCode.data(), sizeof(ConstantPixelCode), 1);
    ColorMemory.fill(std::byte{0});
    PixelConstant[0] = 0.25f;
    const auto cached = SubmitConstantDraws(3);
    Require(BrightestColorByte() == 64, "draw-entry verification: the initial constant did not render");
    PixelConstant[0] = 1.0f;
    const auto refreshed = SubmitConstantDraws(1);
    Require(refreshed.verifyHits - cached.verifyHits == 1 && refreshed.stageDataHits - cached.stageDataHits == 1, "draw-entry verification: the refreshed constant did not exercise a verified stage data hit");
    Require(refreshed.verifyMismatches == cached.verifyMismatches, "draw-entry verification: refreshed stage data differed from a fresh capture");
    Require(BrightestColorByte() == 255, "draw-entry verification: the refreshed constant did not render");
}

void RetainedPixelCacheTransitions() {
    auto commands = Draws(32.0f, VertexCode.data(), 1, PixelCode.data(), 1, {});
    Append(commands, 0x76, {0x00c, std::bit_cast<std::uint32_t>(1.0f)});
    const auto draw = [&] {
        for (unsigned i = 0; i < 3; ++i) Append(commands, 0x2d, {3, 2});
    };
    const auto skipped = [&] {
        Append(commands, 0x69, {0x8e, 0, 0});
        Append(commands, 0x69, {0x203, 0});
        Append(commands, 0x69, {0x2dc, 0xaa00});
        draw();
    };
    Append(commands, 0x69, {0x1c4, 1});
    skipped();
    Append(commands, 0x69, {0x8e, 0xf, 0xf});
    draw();
    skipped();
    Append(commands, 0x69, {0x203, 0x400});
    draw();
    skipped();
    Append(commands, 0x69, {0x8e, 0xf, 0xf});
    Append(commands, 0x69, {0x2dc, 0xaa01});
    draw();
    skipped();
    const auto before = AgcDriver::DriverDetail::Driver::Get().DrawCacheCounters();
    Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&packet) == 0, "retained pixel cache transitions failed to submit");
    AgcDriverWaitIdle_nid_postfix();
    const auto after = AgcDriver::DriverDetail::Driver::Get().DrawCacheCounters();
    Require(after.lookups - before.lookups == 21 && after.absent - before.absent == 8 && after.inserts - before.inserts == 4 && after.hits - before.hits == 13, "color, execution or alpha-to-coverage transitions reused the wrong cached draw");
    if (std::getenv("APS5_VERIFY_DRAW_RECIPE") != nullptr) Require(after.verifyDecodes > before.verifyDecodes, "pixel cache transitions did not verify any cached decode");
    Require(after.verifyDecodeMismatches == before.verifyDecodeMismatches && after.facadeMismatches == before.facadeMismatches, "cached pixel transitions disagreed with fresh decoding");
}

void CpuPathIndirectDrawsAreCachedWhenAsked(bool libraries) {
    const auto mode = std::string(libraries ? "with" : "without") + " graphics pipeline libraries";
    const bool cached = std::getenv("APS5_DRAW_CACHE_INDIRECT") != nullptr;
    auto commands = Draws(8.0f, VertexCode.data(), 1, PixelCode.data(), 1, {});
    Append(commands, 0x76, {0x00c, std::bit_cast<std::uint32_t>(1.0f)});
    Append(commands, 0x79, {0x24a, 0});
    const auto records = reinterpret_cast<std::uintptr_t>(IndirectRecord.data());
    Append(commands, 0x11, {1, static_cast<std::uint32_t>(records), static_cast<std::uint32_t>(records >> 32u)});
    for (unsigned i = 0; i < 3; ++i) Append(commands, 0x24, {0, 0x8c, 0, 2});
    const auto notFolded = static_cast<std::size_t>(AgcDriver::Graphics::IndirectDrawPath::NotFolded);
    const auto pathsBefore = AgcDriver::Graphics::IndirectDrawCounts();
    const auto before = AgcDriver::DriverDetail::Driver::Get().DrawCacheCounters();
    const auto after = Submit(commands);
    const auto pathsAfter = AgcDriver::Graphics::IndirectDrawCounts();
    if (std::getenv("APS5_PROFILE_DRAW") != nullptr) Require(pathsAfter[notFolded] - pathsBefore[notFolded] == 3, mode + ": " + std::to_string(pathsAfter[notFolded] - pathsBefore[notFolded]) + " of three indirect draws whose packet patches a user word the vertex program reads as a value took the CPU path for an unfolded SGPR, expected 3");
    Require(after.lookups - before.lookups == 3, mode + ": three CPU-path indirect draws made " + std::to_string(after.lookups - before.lookups) + " draw-cache lookups, expected 3");
    if (cached) {
        Require(after.inserts - before.inserts == 1 && after.absent - before.absent == 2, mode + ": with APS5_DRAW_CACHE_INDIRECT, three CPU-path indirect draws inserted " + std::to_string(after.inserts - before.inserts) + " draw entries with " + std::to_string(after.absent - before.absent) + " lookups absent, expected 1 and 2");
        Require(after.hits - before.hits == 1, mode + ": with APS5_DRAW_CACHE_INDIRECT, the third CPU-path indirect draw did not reuse the cached draw (" + std::to_string(after.hits - before.hits) + " hits)");
    } else {
        Require(after.inserts == before.inserts && after.hits == before.hits && after.absent - before.absent == 3, mode + ": without APS5_DRAW_CACHE_INDIRECT, CPU-path indirect draws inserted " + std::to_string(after.inserts - before.inserts) + " draw entries and hit " + std::to_string(after.hits - before.hits) + " times, expected none");
    }
}

void RecordsKeepThePacketsFragmentWord(bool libraries) {
    const auto mode = std::string(libraries ? "with" : "without") + " graphics pipeline libraries";
    const bool cached = std::getenv("APS5_DRAW_CACHE_INDIRECT") != nullptr;
    Registered(OffsetTriangleVertexHeader, OffsetTriangleVertexCode.data(), sizeof(OffsetTriangleVertexCode), 2);
    const auto submitRecords = [&](float fragmentWord) {
        ColorMemory.fill(std::byte{0});
        auto commands = Draws(32.0f, OffsetTriangleVertexCode.data(), 1, PixelCode.data(), 1, {});
        Append(commands, 0x76, {0x00c, std::bit_cast<std::uint32_t>(fragmentWord)});
        Append(commands, 0x79, {0x24a, 0});
        const auto records = reinterpret_cast<std::uintptr_t>(OffsetRecords.data());
        Append(commands, 0x11, {1, static_cast<std::uint32_t>(records), static_cast<std::uint32_t>(records >> 32u)});
        Append(commands, 0x2c, {0, 0x8c, 0, 0, 2, 0, 0, 16, 2});
        return Submit(commands);
    };
    const auto wrote = [&](unsigned expected, const std::string& what) {
        const auto brightest = BrightestColorByte();
        Require(brightest == expected, mode + ": " + what + " wrote " + std::to_string(brightest) + ", expected " + std::to_string(expected));
    };
    const auto before = AgcDriver::DriverDetail::Driver::Get().DrawCacheCounters();
    submitRecords(0.75f);
    wrote(191, "two records of a CPU-path indirect draw, the first moving the triangle off screen through the vertex word the packet names, with the fragment stage reading its own word 0 of 0.75 as its color,");
    submitRecords(0.75f);
    const auto seen = submitRecords(0.75f);
    wrote(191, "the same two records on a cached draw");
    const auto changed = submitRecords(0.25f);
    wrote(64, "the same two records with the fragment stage's word changed to 0.25");
    submitRecords(0.25f);
    const auto second = submitRecords(0.25f);
    wrote(64, "the same two records on the cached draw with the fragment word 0.25");
    const auto after = submitRecords(0.75f);
    wrote(191, "the same two records back on the cached draw with the fragment word 0.75");
    Require(after.lookups - before.lookups == 7, mode + ": seven CPU-path indirect draws made " + std::to_string(after.lookups - before.lookups) + " draw-cache lookups, expected 7");
    if (cached) {
        Require(seen.inserts - before.inserts == 1 && seen.hits - before.hits == 1, mode + ": with APS5_DRAW_CACHE_INDIRECT, three CPU-path indirect draws inserted " + std::to_string(seen.inserts - before.inserts) + " entries and hit " + std::to_string(seen.hits - before.hits) + " times, expected 1 and 1");
        Require(changed.hits == seen.hits, mode + ": a CPU-path indirect draw whose fragment word changed reused the cached draw (" + std::to_string(changed.hits - seen.hits) + " hits)");
        Require(second.inserts - seen.inserts == 1 && second.hits - changed.hits == 1, mode + ": with APS5_DRAW_CACHE_INDIRECT, the draws with the fragment word 0.25 inserted " + std::to_string(second.inserts - seen.inserts) + " entries and hit " + std::to_string(second.hits - changed.hits) + " times, expected 1 and 1");
        Require(after.hits - second.hits == 1 && after.inserts == second.inserts, mode + ": with APS5_DRAW_CACHE_INDIRECT, the draw back with the fragment word 0.75 hit " + std::to_string(after.hits - second.hits) + " times and inserted " + std::to_string(after.inserts - second.inserts) + " entries, expected 1 and 0");
    } else {
        Require(after.inserts == before.inserts && after.hits == before.hits, mode + ": without APS5_DRAW_CACHE_INDIRECT, CPU-path indirect draws inserted " + std::to_string(after.inserts - before.inserts) + " draw entries and hit " + std::to_string(after.hits - before.hits) + " times, expected none");
    }
}

void SubmitUniformPair(std::vector<std::uint32_t> commands, bool indexed, std::uint64_t expectedRebuilds, const std::string& caseName) {
    alignas(256) static const std::array<std::uint32_t, 10> indexedRecords{3, 1, 0, 0, 0, 3, 1, 3, 0, 0};
    alignas(256) static const std::array<std::uint32_t, 8> autoRecords{3, 1, 0, 0, 3, 1, 0, 0};
    const auto records = reinterpret_cast<std::uintptr_t>(indexed ? indexedRecords.data() : autoRecords.data());
    Append(commands, 0x11, {1, static_cast<std::uint32_t>(records), static_cast<std::uint32_t>(records >> 32u)});
    Append(commands, indexed ? 0x38u : 0x2cu, {0, 0x8c, 0x280, 0x280, 2, 0, 0, indexed ? 20u : 16u, indexed ? 0u : 2u});
    const auto before = AgcDriver::DriverDetail::Driver::Get().DrawCacheCounters();
    AgcDriver::Graphics::TakeVkDrawCounts();
    const auto after = Submit(commands);
    const auto emitted = AgcDriver::Graphics::TakeVkDrawCounts();
    Require((indexed ? emitted.indexed : emitted.direct) == 2, caseName + ": both records must draw");
    const auto rebuilt = after.recordStagesRecompiled - before.recordStagesRecompiled;
    Require(rebuilt == expectedRebuilds, caseName + ": expected " + std::to_string(expectedRebuilds) + " per-record stage rebuilds, got " + std::to_string(rebuilt));
}

void CheckIndirectPixelLds() {
    alignas(256) static constexpr std::array<std::uint32_t, 13> pixel{
        0x7e2202ffu, 32000u, 0x7e2402f2u, 0xd8340000u, 0x00001211u, 0xbf8cc07fu,
        0xd8d80000u, 0x05000011u, 0xbf8cc07fu, 0x7e0c0280u, 0xf800180fu, 0x05060605u, 0xbf810000u,
    };
    static Header header{};
    Registered(header, pixel.data(), sizeof(pixel), 1);
    ColorMemory.fill(std::byte{0});
    auto commands = Draws(32.0f, OffsetTriangleVertexCode.data(), 1, pixel.data(), 0, {});
    SubmitUniformPair(std::move(commands), false, 2, "buffer-backed pixel function LDS");
    Require(BrightestColorByte() != 0, "the pixel function LDS read did not reach the color target");
}

void CheckUnusedIndexTail() {
    struct alignas(256) Memory {
        std::array<std::uint16_t, 128> indices{0, 1, 2, 0, 1, 2};
        std::array<std::byte, 1024> color{};
    };
    static Memory memory;
    const auto indices = reinterpret_cast<std::uintptr_t>(memory.indices.data());
    const auto color = reinterpret_cast<std::uintptr_t>(memory.color.data());
    auto commands = Draws(32.0f, OffsetTriangleVertexCode.data(), 1, PixelCode.data(), 1, {});
    Append(commands, 0x69, {0x318, static_cast<std::uint32_t>(color >> 8u)});
    Append(commands, 0x69, {0x390, static_cast<std::uint32_t>(color >> 40u)});
    Append(commands, 0x76, {0x00c, std::bit_cast<std::uint32_t>(1.0f)});
    Append(commands, 0x2a, {0});
    Append(commands, 0x26, {static_cast<std::uint32_t>(indices), static_cast<std::uint32_t>(indices >> 32u)});
    Append(commands, 0x13, {static_cast<std::uint32_t>(memory.indices.size() + 1u)});
    SubmitUniformPair(std::move(commands), true, 2, "unused index tail overlapping the color target");
    AgcDriver::GuestMemory::FlushGpuWrites(color, memory.color.size());
    Require(std::ranges::any_of(memory.color, [](std::byte value) { return value != std::byte{0}; }), "the indexed draws did not update the color target");
}

void CheckIndirectColorFeedback(bool enabled) {
    alignas(256) static constexpr std::array<std::uint32_t, 9> loadColor{
        0x7e060280u, 0x7e080280u, 0xf0001108u, 0x00000503u, 0xbf8c3f70u,
        0x7e0c0280u, 0xf800180fu, 0x05060605u, 0xbf810000u,
    };
    static Header header{};
    Registered(header, loadColor.data(), sizeof(loadColor), 1);
    alignas(256) static std::array<std::byte, 1024> other{};
    other.fill(std::byte{0x80});
    for (bool feedback : {false, true}) {
        ColorMemory.fill(std::byte{0x80});
        const auto image = reinterpret_cast<std::uintptr_t>((feedback ? ColorMemory : other).data());
        const std::array<std::uint32_t, 8> descriptor{
            static_cast<std::uint32_t>(image >> 8u), static_cast<std::uint32_t>(image >> 40u) | (56u << 20u) | (3u << 30u),
            15u | (3u << 14u), 0xfacu | (9u << 28u), 0, 0, 0, 0,
        };
        auto commands = Draws(32.0f, OffsetTriangleVertexCode.data(), 1, loadColor.data(), 8, {});
        for (std::uint32_t word = 0; word < descriptor.size(); ++word) Append(commands, 0x76, {0x00cu + word, descriptor[word]});
        SubmitUniformPair(std::move(commands), false, enabled && !feedback ? 0u : 2u, feedback ? "sampling the bound color target" : "sampling an independent texture");
        AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(ColorMemory.data()), ColorMemory.size());
        Require(std::ranges::any_of(ColorMemory, [](std::byte value) { return value == std::byte{0}; }), "indirect color sampling did not change the color target");
    }
}

void CheckUniformIndirectRecords(bool bufferBackedPixelLds) {
    Registered(OffsetTriangleVertexHeader, OffsetTriangleVertexCode.data(), sizeof(OffsetTriangleVertexCode), 2);
    alignas(256) static std::array<std::uint32_t, 10> records{};
    alignas(256) static const std::array<std::uint16_t, 6> indices{0, 1, 2, 0, 1, 2};
    const bool enabled = std::getenv("APS5_UNIFORM_INDIRECT_RECORDS") != nullptr;
    for (const bool indexed : {false, true}) {
        const auto check = [&](std::uint32_t initial, std::uint32_t first, std::uint32_t second, bool visible, bool eligible) {
            ColorMemory.fill(std::byte{0});
            records = indexed ? std::array<std::uint32_t, 10>{3, 1, 0, first, 0, 3, 1, 3, second, 0}
                              : std::array<std::uint32_t, 10>{3, 1, first, 0, 3, 1, second, 0};
            auto commands = Draws(32.0f, OffsetTriangleVertexCode.data(), 1, PixelCode.data(), 1, {});
            Append(commands, 0x76, {0x08c, initial});
            Append(commands, 0x76, {0x00c, std::bit_cast<std::uint32_t>(1.0f)});
            Append(commands, 0x79, {0x24a, 0});
            const auto arguments = reinterpret_cast<std::uintptr_t>(records.data());
            Append(commands, 0x11, {1, static_cast<std::uint32_t>(arguments), static_cast<std::uint32_t>(arguments >> 32u)});
            if (indexed) {
                const auto indexBase = reinterpret_cast<std::uintptr_t>(indices.data());
                Append(commands, 0x2a, {0});
                Append(commands, 0x26, {static_cast<std::uint32_t>(indexBase), static_cast<std::uint32_t>(indexBase >> 32u)});
                Append(commands, 0x13, {static_cast<std::uint32_t>(indices.size())});
            }
            Append(commands, indexed ? 0x38u : 0x2cu, {0, 0x8c, 0x280, 0x280, 2, 0, 0, indexed ? 20u : 16u, indexed ? 0u : 2u});
            const auto before = AgcDriver::DriverDetail::Driver::Get().DrawCacheCounters();
            AgcDriver::Graphics::TakeVkDrawCounts();
            const auto after = Submit(commands);
            const auto emitted = AgcDriver::Graphics::TakeVkDrawCounts();
            Require((indexed ? emitted.indexed : emitted.direct) == 2u, "uniform indirect records: both records must emit a draw");
            Require((BrightestColorByte() != 0) == visible, "uniform indirect records: a patch to the vertex shader produced the wrong pixels");
            const auto rebuilt = after.recordStagesRecompiled - before.recordStagesRecompiled;
            Require(rebuilt == (enabled && eligible ? 0u : 2u), "uniform indirect records: unexpected number of per-record stage rebuilds: " + std::to_string(rebuilt));
        };
        check(0, 0, 0, true, true);
        check(4, 4, 4, false, true);
        check(4, 0, 0, true, false);
        check(4, 4, 0, true, false);
    }
    CheckIndirectColorFeedback(enabled);
    CheckUnusedIndexTail();
    if (bufferBackedPixelLds) CheckIndirectPixelLds();
}

void CheckMultiDrawStartIndices() {
    Registered(OffsetTriangleVertexHeader, OffsetTriangleVertexCode.data(), sizeof(OffsetTriangleVertexCode), 2);
    alignas(256) static std::array<std::uint32_t, 10> records{};
    alignas(256) static const std::array<std::uint16_t, 8> indices{0, 0, 1, 2, 0, 1, 2, 0};
    const auto check = [&](std::uint32_t first, std::uint32_t second, bool named, std::uint32_t leftmost, const std::string& what) {
        ColorMemory.fill(std::byte{0});
        records = {3, 1, first, 0, 0, 3, 1, second, 0, 0};
        auto commands = Draws(32.0f, OffsetTriangleVertexCode.data(), 1, PixelCode.data(), 1, {});
        Append(commands, 0x76, {0x08c, 0});
        Append(commands, 0x76, {0x00c, std::bit_cast<std::uint32_t>(1.0f)});
        Append(commands, 0x79, {0x24a, 0});
        const auto arguments = reinterpret_cast<std::uintptr_t>(records.data());
        const auto indexBase = reinterpret_cast<std::uintptr_t>(indices.data());
        Append(commands, 0x11, {1, static_cast<std::uint32_t>(arguments), static_cast<std::uint32_t>(arguments >> 32u)});
        Append(commands, 0x2a, {0});
        Append(commands, 0x26, {static_cast<std::uint32_t>(indexBase), static_cast<std::uint32_t>(indexBase >> 32u)});
        Append(commands, 0x13, {static_cast<std::uint32_t>(indices.size())});
        Append(commands, 0x38, {0, named ? 0x008c0280u : 0x280u, 0x280, named ? 0x10000280u : 0x280u, 2, 0, 0, 20, 0});
        constexpr auto startIndex = static_cast<std::size_t>(AgcDriver::Graphics::IndirectDrawPath::StartIndex);
        const auto before = AgcDriver::Graphics::IndirectDrawCounts();
        Submit(commands);
        const auto after = AgcDriver::Graphics::IndirectDrawCounts();
        Require(after[startIndex] - before[startIndex] == (named ? 1u : 0u), what + ": the draw did not take the expected path");
        AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(ColorMemory.data()), ColorMemory.size());
        for (std::uint32_t pixel = 0; pixel < ColorMemory.size() / 4; ++pixel) {
            const bool drawn = ColorMemory[pixel * 4] != std::byte{0};
            const auto column = pixel % 64u;
            const auto row = pixel / 64u;
            Require(drawn == (column >= leftmost && column < leftmost + 16u * row + 8u), what + ": pixel " + std::to_string(column) + "," + std::to_string(row) + (drawn ? " was drawn" : " was not drawn"));
        }
    };
    check(1, 4, true, 32, "start index 1 in the first record");
    check(4, 1, true, 32, "start index 1 in the second record");
    check(4, 4, true, 64, "start index 4 in both records");
    check(1, 4, false, 0, "no start-index register");
}

void RecordWordsReachTheShader(bool libraries) {
    const auto mode = std::string(libraries ? "with" : "without") + " graphics pipeline libraries";
    const bool cached = std::getenv("APS5_DRAW_CACHE_INDIRECT") != nullptr;
    const bool forwarded = std::getenv("APS5_DRAW_CACHE_PUSH_WORD") != nullptr;
    const bool verify = forwarded && std::getenv("APS5_VERIFY_DRAW_PUSH_WORD") != nullptr;
    Registered(OffsetTriangleVertexHeader, OffsetTriangleVertexCode.data(), sizeof(OffsetTriangleVertexCode), 2);
    ColorMemory.fill(std::byte{0});
    const auto submitRecord = [&](std::uint32_t firstVertex) {
        OffsetRecord[2] = firstVertex;
        auto commands = Draws(32.0f, OffsetTriangleVertexCode.data(), 1, PixelCode.data(), 1, {});
        Append(commands, 0x76, {0x00c, std::bit_cast<std::uint32_t>(1.0f)});
        Append(commands, 0x79, {0x24a, 0});
        const auto records = reinterpret_cast<std::uintptr_t>(OffsetRecord.data());
        Append(commands, 0x11, {1, static_cast<std::uint32_t>(records), static_cast<std::uint32_t>(records >> 32u)});
        Append(commands, 0x24, {0, 0x8c, 0, 2});
        return Submit(commands);
    };
    const auto before = AgcDriver::DriverDetail::Driver::Get().DrawCacheCounters();
    submitRecord(4);
    Require(BrightestColorByte() == 0, mode + ": a CPU-path indirect draw whose record moves the triangle off screen through the patched user word wrote " + std::to_string(BrightestColorByte()) + ", expected nothing");
    submitRecord(4);
    const auto seen = submitRecord(4);
    Require(BrightestColorByte() == 0, mode + ": a repeated CPU-path indirect draw whose record moves the triangle off screen wrote " + std::to_string(BrightestColorByte()) + ", expected nothing: the record's word must reach the shader, not the packet's");
    const auto after = submitRecord(0);
    Require(BrightestColorByte() == 255, mode + ": a CPU-path indirect draw whose record puts the triangle on screen wrote " + std::to_string(BrightestColorByte()) + ", expected 255");
    Require(after.lookups - before.lookups == 4, mode + ": four CPU-path indirect draws made " + std::to_string(after.lookups - before.lookups) + " draw-cache lookups, expected 4");
    if (cached) Require(after.inserts - before.inserts == 1 && seen.hits - before.hits == 1 && after.hits - before.hits == 2, mode + ": with APS5_DRAW_CACHE_INDIRECT, four CPU-path indirect draws inserted " + std::to_string(after.inserts - before.inserts) + " entries and hit " + std::to_string(after.hits - before.hits) + " times, expected 1 and 2");
    else Require(after.inserts == before.inserts && after.hits == before.hits, mode + ": without APS5_DRAW_CACHE_INDIRECT, CPU-path indirect draws were cached");
    const auto wordsForwarded = after.recordWordsForwarded - before.recordWordsForwarded;
    const auto stagesRecompiled = after.recordStagesRecompiled - before.recordStagesRecompiled;
    const auto refused = after.recordWordsRefused - before.recordWordsRefused;
    const auto verified = after.recordWordsVerified - before.recordWordsVerified;
    if (forwarded) Require(wordsForwarded == 4 && stagesRecompiled == 0 && refused == 0, mode + ": with APS5_DRAW_CACHE_PUSH_WORD, four records forwarded " + std::to_string(wordsForwarded) + " patched words as push data, re-materialized " + std::to_string(stagesRecompiled) + " stages and refused " + std::to_string(refused) + " words, expected 4, 0 and 0");
    else Require(wordsForwarded == 0 && stagesRecompiled == 4, mode + ": without APS5_DRAW_CACHE_PUSH_WORD, four records forwarded " + std::to_string(wordsForwarded) + " words and re-materialized " + std::to_string(stagesRecompiled) + " stages, expected 0 and 4");
    Require(verified == (verify ? 4u : 0u), mode + ": " + std::to_string(verified) + " forwarded words were verified against a full build, expected " + std::to_string(verify ? 4 : 0));
}

void IndirectPointsKeepTheirPointSize(bool libraries) {
    const auto mode = std::string(libraries ? "with" : "without") + " graphics pipeline libraries";
    Registered(OffsetTriangleVertexHeader, OffsetTriangleVertexCode.data(), sizeof(OffsetTriangleVertexCode), 2);
    Registered(PixelHeader, PixelCode.data(), sizeof(PixelCode), 1);
    const auto points = [&](bool indirect) {
        ColorMemory.fill(std::byte{0});
        auto commands = Draws(32.0f, OffsetTriangleVertexCode.data(), 1, PixelCode.data(), 1, {});
        Append(commands, 0x79, {0x242, 1});
        Append(commands, 0x69, {0x280, (64u << 16u) | 64u});
        Append(commands, 0x69, {0x281, 0xffff0000u});
        Append(commands, 0x76, {0x00c, std::bit_cast<std::uint32_t>(1.0f)});
        Append(commands, 0x79, {0x24a, 0});
        if (indirect) {
            OffsetRecord = {3, 1, 0, 0};
            const auto records = reinterpret_cast<std::uintptr_t>(OffsetRecord.data());
            Append(commands, 0x11, {1, static_cast<std::uint32_t>(records), static_cast<std::uint32_t>(records >> 32u)});
            Append(commands, 0x24, {0, 0x8c, 0, 2});
        } else {
            Append(commands, 0x2d, {3, 2});
        }
        Submit(commands);
        AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(ColorMemory.data()), ColorMemory.size());
        return ColorMemory;
    };
    const auto covered = [](const std::array<std::byte, 1024>& memory) {
        std::size_t pixels = 0;
        for (std::size_t pixel = 0; pixel < memory.size(); pixel += 4) pixels += std::any_of(memory.begin() + static_cast<std::ptrdiff_t>(pixel), memory.begin() + static_cast<std::ptrdiff_t>(pixel + 4), [](std::byte value) { return value != std::byte{0}; }) ? 1u : 0u;
        return pixels;
    };
    const auto direct = points(false);
    const auto indirect = points(true);
    const auto directPixels = covered(direct);
    Require(directPixels > 3, mode + ": a direct draw of three 8-pixel points covered " + std::to_string(directPixels) + " pixels, expected more than one per point");
    Require(indirect == direct, mode + ": a CPU-path indirect draw of the same three 8-pixel points covered " + std::to_string(covered(indirect)) + " pixels, the direct draw " + std::to_string(directPixels));
}

void GraphicsRequestDumps(std::string_view mode) {
    const auto directory = std::filesystem::temp_directory_path() / ("agc_graphics_dump-" + std::to_string(std::random_device{}()));
    const auto previous = std::filesystem::current_path();
    std::filesystem::create_directories(directory);
    std::filesystem::current_path(directory);
    try {
        const auto name = [](const void* code) {
            std::ostringstream address;
            address << std::hex << reinterpret_cast<std::uintptr_t>(code);
            return "shader_" + address.str() + ".req";
        };
        if (mode == "--dump-filtered") {
            std::ostringstream address;
            address << std::hex << reinterpret_cast<std::uintptr_t>(PixelCode.data());
#ifdef _WIN32
            Require(_putenv_s("APS5_DUMP_SHADERS", address.str().c_str()) == 0, "cannot select the pixel shader");
#else
            Require(setenv("APS5_DUMP_SHADERS", address.str().c_str(), 1) == 0, "cannot select the pixel shader");
#endif
        }
        Registered(TriangleVertexHeader, TriangleVertexCode.data(), sizeof(TriangleVertexCode), 2);
        Registered(PixelHeader, PixelCode.data(), sizeof(PixelCode), 1);
        const auto draw = [&] { return Submit(Draws(32.0f, TriangleVertexCode.data(), 0, PixelCode.data(), 1, {{std::bit_cast<std::uint32_t>(1.0f)}})); };
        for (int repeat = 0; repeat < 3; ++repeat) draw();
        Require(BrightestColorByte() > 0, "shader dumping prevented the draw from writing its target");
        const auto vertex = directory / name(TriangleVertexCode.data());
        const auto pixel = directory / name(PixelCode.data());
        Require(std::filesystem::exists(vertex) == (mode == "--dump-graphics"), "the vertex request dump did not respect the graphics switch or address filter");
        Require(std::filesystem::exists(pixel) == (mode != "--dump-disabled"), "the pixel request dump did not respect the graphics switch");
        for (const auto& path : {vertex, pixel}) {
            if (!std::filesystem::exists(path)) continue;
            std::ifstream file(path, std::ios::binary);
            const std::string text{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
            const auto replay = ShaderRecompiler::RequestSerializer{}.Deserialize(text);
            const auto expected = path == vertex ? ShaderRecompiler::ShaderStage::Vertex : ShaderRecompiler::ShaderStage::Fragment;
            Require(replay.request.shader.stage == expected, "a graphics request lost its shader stage");
            static_cast<void>(ShaderRecompiler::Recompile(replay.request));
            file.close();
            std::filesystem::last_write_time(path, std::filesystem::file_time_type::clock::now() - std::chrono::seconds(60));
            const auto stamp = std::filesystem::last_write_time(path);
            Require(stamp < std::filesystem::file_time_type::clock::now() - std::chrono::seconds(30), "a captured request could not be backdated");
            draw();
            Require(std::filesystem::last_write_time(path) == stamp, "a repeated draw rewrote a captured request");
        }
        AgcDriverShutdown_nid_postfix();
        std::filesystem::current_path(previous);
        std::filesystem::remove_all(directory);
    } catch (...) {
        std::filesystem::current_path(previous);
        throw;
    }
}

void SightingsKeepCollidingKeys() {
    DrawKeySightings sightings(DrawKeySightings::Ways);
    Require(!sightings.SeenBefore(0) && sightings.SeenBefore(0), "draw key 0 was not admitted at its second sight");
    Require(!sightings.SeenBefore(11) && !sightings.SeenBefore(12), "an unseen draw key was admitted");
    Require(sightings.SeenBefore(11) && sightings.SeenBefore(12) && sightings.SeenBefore(11), "two keys in one bucket, drawn in turn, were not admitted at their second sight");
    Require(!sightings.SeenBefore(13) && !sightings.SeenBefore(14), "an unseen draw key was admitted");
    Require(!sightings.SeenBefore(0), "the oldest key of a full bucket was kept over the newest");
    Require(sightings.SeenBefore(12) && sightings.SeenBefore(13) && sightings.SeenBefore(14), "a full bucket lost a key newer than the one it replaced");
}

void FullVertexPushDataLeavesRoomForTheFragment(bool libraries) {
    const auto mode = std::string(libraries ? "with" : "without") + " graphics pipeline libraries";
    const bool verify = std::getenv("APS5_VERIFY_DRAW_DATA_HITS") != nullptr;
    Registered(FullPushTriangleVertexHeader, FullPushTriangleVertexCode.data(), sizeof(FullPushTriangleVertexCode), 2);
    const auto submit = [](std::size_t count, float fragmentWord) {
        auto commands = Draws(32.0f, FullPushTriangleVertexCode.data(), 32, PixelCode.data(), 1, {});
        for (std::uint32_t word = 0; word < 32; ++word) Append(commands, 0x76, {0x8c + word, 0});
        for (std::size_t draw = 0; draw < count; ++draw) {
            Append(commands, 0x76, {0x00c, std::bit_cast<std::uint32_t>(fragmentWord)});
            Append(commands, 0x2d, {3, 2});
        }
        return Submit(commands);
    };
    ColorMemory.fill(std::byte{0});
    const auto before = AgcDriver::DriverDetail::Driver::Get().DrawCacheCounters();
    const auto cached = submit(3, 0.25f);
    Require(cached.inserts - before.inserts == 1 && cached.hits - before.hits == 1, mode + ": three draws with 32 vertex user words and one fragment word did not insert once and hit once");
    Require(cached.misses[static_cast<std::size_t>(DrawMiss::Layout)] == before.misses[static_cast<std::size_t>(DrawMiss::Layout)], mode + ": a repeated draw at the push block boundary missed its layout");
    Require(BrightestColorByte() == 64, mode + ": the fragment word after 32 vertex user words did not draw 0.25");
    const auto changed = submit(1, 0.75f);
    Require(changed.dataHits - cached.dataHits == 1, mode + ": changing only the fragment word at the push block boundary did not reuse the draw shape");
    Require(verify ? changed.dataVerified - cached.dataVerified == 1 : changed.dataStagesReused - cached.dataStagesReused == 1, mode + ": changing the fragment word did not reuse or verify the vertex stage at the push block boundary");
    Require(BrightestColorByte() == 191, mode + ": the changed fragment word after 32 vertex user words did not draw 0.75");
}

}

void PlansCameFromTheFinisher(const char* arm, bool on, bool onlyHandedOff = false) {
    const auto counts = AgcDriver::Graphics::TakePreparedDrawCounts();
    const auto text = std::string(arm) + ": the finisher prepared " + std::to_string(counts.prepared) + " handed-off draws and planned " + std::to_string(counts.planned) + " of them (" + std::to_string(counts.failed) + " refused), the committer took " + std::to_string(counts.used) + " plans (" + std::to_string(counts.otherDevice) + " for another device) and planned " + std::to_string(counts.inlinePlans) + " draws itself";
    std::cout << text << '\n';
    Require(counts.failed == 0 && counts.otherDevice == 0, text + ", expected no refused plan and none for another device");
    if (on && onlyHandedOff) Require(counts.inlinePlans == 0 && counts.prepared == counts.planned, text + ", expected the finisher to plan every one of these handed-off draws and the committer none");
    if (!on && onlyHandedOff) Require(counts.prepared != 0 && counts.inlinePlans == counts.prepared, text + ", expected every one of these draws to be handed off and then planned by the committer");
    if (on) Require(counts.planned != 0 && counts.used == counts.planned, text + ", expected the committer to take every plan the finisher made");
    else Require(counts.planned == 0 && counts.used == 0 && counts.inlinePlans != 0, text + ", expected the committer to plan every draw itself");
}

int main(int argc, char** argv) {
#ifdef _WIN32
    _putenv_s("APS5_NO_GPU_UNFOLDED_INDIRECT", "1");
    _putenv_s("APS5_NO_DRAW_RELOCATION", "1");
#else
    setenv("APS5_NO_GPU_UNFOLDED_INDIRECT", "1", 1);
    setenv("APS5_NO_DRAW_RELOCATION", "1", 1);
#endif
    try {
        SightingsKeepCollidingKeys();
        bool libraries = false;
        bool bufferBackedPixelLds = false;
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            libraries = device->GraphicsPipelineLibraries();
            bufferBackedPixelLds = device->Target().largePixelFunctionLdsBuffer;
        }
        if (argc == 2 && (std::string_view(argv[1]) == "--graphics-clock" || std::string_view(argv[1]) == "--graphics-clock-off")) {
            GraphicsPipelineClockTests(std::string_view(argv[1]) == "--graphics-clock");
            AgcDriverShutdown_nid_postfix();
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "uniform-records") {
            CheckUniformIndirectRecords(bufferBackedPixelLds);
            AgcDriverShutdown_nid_postfix();
            std::cout << "uniform indirect record tests passed\n";
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "start-indices") {
            CheckMultiDrawStartIndices();
            AgcDriverShutdown_nid_postfix();
            std::cout << "multi draw start index tests passed\n";
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]).starts_with("--dump-")) {
            GraphicsRequestDumps(argv[1]);
            std::cout << "graphics shader request dumps passed\n";
            return 0;
        }
        if (!libraries && std::getenv("APS5_NO_GPL") == nullptr) return VulkanTestSkipped;
        if (std::getenv("APS5_VERIFY_DRAW_ENTRIES") != nullptr) {
            RefreshedStageDataVerifies();
        } else if (argc == 2 && std::string_view(argv[1]) == "--entry-limit") {
            OversizedEntriesAreNotInserted();
        } else if (argc == 2 && std::string_view(argv[1]) == "--finisher-prepare-switch") {
            using AgcDriver::Graphics::RuntimeSwitch;
            namespace Switches = AgcDriver::Graphics::RuntimeSwitches;
            Require(Switches::Set(RuntimeSwitch::NoFinisherPrepare), "the run did not start with APS5_NO_FINISHER_PREPARE set");
            static_cast<void>(AgcDriver::Graphics::TakePreparedDrawCounts());
            ThirdDrawHitsTheCache(libraries);
            UserDataDrawsReuseTheirShape(libraries);
            PlansCameFromTheFinisher("with APS5_NO_FINISHER_PREPARE set", false);
            Switches::Assign(RuntimeSwitch::NoFinisherPrepare, false);
            StageDataHitsRefreshTheirWords(libraries);
            RetainedPixelCacheTransitions();
            PlansCameFromTheFinisher("after APS5_NO_FINISHER_PREPARE was cleared mid-run", true, true);
            Switches::Assign(RuntimeSwitch::NoFinisherPrepare, true);
            FullVertexPushDataLeavesRoomForTheFragment(libraries);
            PlansCameFromTheFinisher("after APS5_NO_FINISHER_PREPARE was set again mid-run", false, true);
        } else {
            const std::string_view arm = argc == 2 ? std::string_view(argv[1]) : std::string_view{};
            Require(arm.empty() || arm == "--finisher-prepare" || arm == "--no-finisher-prepare", "unknown draw cache reuse argument");
            static_cast<void>(AgcDriver::Graphics::TakePreparedDrawCounts());
            ThirdDrawHitsTheCache(libraries);
            UserDataDrawsReuseTheirShape(libraries);
            StageDataHitsRefreshTheirWords(libraries);
            RetainedPixelCacheTransitions();
            CpuPathIndirectDrawsAreCachedWhenAsked(libraries);
            RecordsKeepThePacketsFragmentWord(libraries);
            FullVertexPushDataLeavesRoomForTheFragment(libraries);
            RecordWordsReachTheShader(libraries);
            IndirectPointsKeepTheirPointSize(libraries);
            if (arm == "--finisher-prepare") PlansCameFromTheFinisher("by default", true);
            if (arm == "--no-finisher-prepare") PlansCameFromTheFinisher("with APS5_NO_FINISHER_PREPARE set", false);
        }
        AgcDriverShutdown_nid_postfix();
        Require(AgcDriver::Graphics::PipelineLibraryWorkers() == 0, "the driver's shutdown left the pipeline library worker running");
        std::cout << "A repeated draw reused the cached draw " << (libraries ? "with" : "without") << " graphics pipeline libraries\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
