#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <iostream>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace AgcDriver::DriverDetail {

struct DriverTestAccess {
    static void SetPendingRelocation(std::uint64_t key, std::uint64_t alias, std::uint64_t identity, const std::shared_ptr<DrawEntry>& donor) {
        auto& pending = Driver::Get().drawRelocationsPending[key];
        pending = {};
        pending.key = key;
        pending.alias = alias;
        pending.identity = identity;
        pending.donor = donor;
    }
    static void LearnPendingRelocation(std::uint64_t key) { Driver::Get().learnPendingRelocation(key); }
    static std::shared_ptr<const ShaderRecompiler::RecompileResult> PatchDataWords(const DispatchVariant& variant, const std::vector<std::uint32_t>& words) { return Driver::patchDataWords(variant, words); }
    static std::shared_ptr<const DrawRelocation> Relocation(std::uint64_t identity) {
        const auto found = Driver::Get().drawRelocations.find(identity);
        return found == Driver::Get().drawRelocations.end() ? nullptr : found->second;
    }
    static void InsertDraw(std::uint64_t key, const std::shared_ptr<DrawEntry>& entry) { Driver::Get().drawCache.emplace(key, entry); }
    static std::uint64_t AliasedKey(std::uint64_t alias) {
        const auto found = Driver::Get().drawAliases.find(alias);
        return found == Driver::Get().drawAliases.end() ? 0u : found->second;
    }
    static std::shared_ptr<DrawEntry> Relocate(const std::shared_ptr<DrawEntry>& donor, std::span<const DrawUserPatch> patches) {
        std::uint64_t refused = 0;
        auto relocated = Driver::relocateDrawEntry(donor, patches, refused);
        return refused == 0 ? relocated : nullptr;
    }
    static void Forget(std::uint64_t key, std::uint64_t alias, std::uint64_t identity) {
        Driver::Get().drawCache.erase(key);
        Driver::Get().drawRelocations.erase(identity);
        Driver::Get().drawAliases.erase(alias);
    }
    static std::uint64_t DrawAliasKey(const QueueState& queue, const DrawRelocation& relocation) {
        const ShaderRegistry empty;
        std::uint64_t alias = 0;
        static_cast<void>(Driver::drawRegisterKey(queue, empty, 1u, nullptr, nullptr, &relocation, &alias));
        return alias;
    }
};

}

namespace {

using AgcDriver::Graphics::Require;
using AgcDriver::DriverDetail::DispatchVariant;
using AgcDriver::DriverDetail::DriverTestAccess;
using AgcDriver::DriverDetail::DrawDecode;
using AgcDriver::DriverDetail::DrawEntry;
using AgcDriver::DriverDetail::DrawProgram;
using AgcDriver::DriverDetail::Driver;
using AgcDriver::DriverDetail::RelocatableUserWord;
using ShaderRecompiler::RecompileResult;

alignas(256) constexpr std::array<std::uint32_t, 2> SwappcCode{0xbe822100u, 0xbf810000u};
alignas(256) std::array<std::uint32_t, 1024> FirstCallee{};
alignas(256) std::array<std::uint32_t, 1024> SecondCallee{};
alignas(256) std::array<std::uint32_t, 1024> OtherCallee{};
alignas(256) std::array<std::uint32_t, 64> Buffer{};

void Fill(std::array<std::uint32_t, 1024>& callee, std::uint32_t first) {
    callee.fill(0xbf810000u);
    callee[0] = first;
    callee[1] = 0xbe802002u;
}

std::uint32_t Low(const void* address) {
    return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(address));
}

std::uint32_t High(const void* address) {
    return static_cast<std::uint32_t>(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(address)) >> 32u);
}

DrawProgram VertexProgram(const void* callee) {
    DrawProgram program{};
    program.binary.stage = ShaderRecompiler::ShaderStage::Vertex;
    program.binary.code = SwappcCode;
    program.firstUserSgpr = 0;
    program.userData = {Low(callee), High(callee), 0u, 0u};
    return program;
}

std::shared_ptr<DispatchVariant> Variant(std::shared_ptr<const RecompileResult> compiled) {
    auto variant = std::make_shared<DispatchVariant>();
    variant->compiled = std::move(compiled);
    return variant;
}

ShaderRecompiler::DescriptorBinding GuestBuffer(std::vector<std::uint32_t> descriptor, bool written) {
    ShaderRecompiler::DescriptorBinding binding{ShaderRecompiler::DescriptorKind::StorageBuffer, ShaderRecompiler::DescriptorRole::GuestBuffers, 0, 0, 1, std::move(descriptor)};
    binding.bufferWritten = {written};
    binding.bufferAtomic = {false};
    binding.bufferRead = {true};
    return binding;
}

void CalleeWordsAreKeyedByTheirCode() {
    ShaderRecompiler::SetGcnGuestShaders(true);
    Fill(FirstCallee, 0x7e000280u);
    Fill(SecondCallee, 0x7e000280u);
    Fill(OtherCallee, 0x7e000281u);
    const auto program = VertexProgram(FirstCallee.data());
    const auto variant = Variant(std::make_shared<RecompileResult>());
    Driver::tagUserValueWords(*variant, program);
    Require(variant->calleeWords == 1u && variant->calleeReads.size() == 1u && variant->calleeReads[0].first == 0u, "the fetch subroutine pointer in s[0:1] was not tagged as a callee word (mask " + std::to_string(variant->calleeWords) + ")");
    Require(variant->calleeReads[0].second == 2u, "the callee was measured as " + std::to_string(variant->calleeReads[0].second) + " words, expected 2");
    const RelocatableUserWord word{0u, {{0, variant->calleeReads[0].second}}, false, High(FirstCallee.data())};
    bool readable = true;
    const auto first = Driver::relocatedContentKey(word, Low(FirstCallee.data()), word.high, readable);
    const auto second = Driver::relocatedContentKey(word, Low(SecondCallee.data()), word.high, readable);
    const auto other = Driver::relocatedContentKey(word, Low(OtherCallee.data()), word.high, readable);
    Require(readable, "a callee in mapped memory was reported unreadable");
    Require(first == second, "two copies of the same callee code at different addresses keyed differently");
    Require(first != other, "callees with different code keyed the same");

    auto bound = std::make_shared<RecompileResult>();
    bound->bindings.push_back(GuestBuffer({Low(FirstCallee.data()), 0u, 16u, 0u}, false));
    const auto boundVariant = Variant(bound);
    Driver::tagUserValueWords(*boundVariant, program);
    Require(boundVariant->calleeWords == 0u, "a call target that also feeds a bound descriptor was tagged as a callee word");

    ShaderRecompiler::SetGcnGuestShaders(false);
    const auto rdna = Variant(std::make_shared<RecompileResult>());
    Driver::tagUserValueWords(*rdna, program);
    Require(rdna->calleeWords == 0u, "a vertex program was tagged for GCN user-data callees outside GCN guest shaders");
}

void BufferValueWordsArePatchedInTheirBinding() {
    ShaderRecompiler::SetGcnGuestShaders(false);
    const std::vector<std::uint32_t> descriptor{Low(Buffer.data()), High(Buffer.data()) | (16u << 16u), 4u, 0x20077facu};
    DrawProgram program{};
    program.binary.stage = ShaderRecompiler::ShaderStage::Fragment;
    program.firstUserSgpr = 0;
    program.userData = {0u, 0u, 0u, 0u, descriptor[0], descriptor[1], descriptor[2], descriptor[3]};
    const auto result = [&](bool written) {
        auto compiled = std::make_shared<RecompileResult>();
        compiled->bindings.push_back(GuestBuffer(descriptor, written));
        return compiled;
    };

    const auto variant = Variant(result(false));
    Driver::tagUserValueWords(*variant, program);
    Require(variant->valueWords == ((1u << 4u) | (1u << 6u)), "the base and record words of a read-only V# in user data were not tagged (mask " + std::to_string(variant->valueWords) + ")");
    Require(variant->valueSlots.size() == 2u && variant->valueSlots[0] == std::array<std::uint32_t, 3>{4u, 0u, 0u} && variant->valueSlots[1] == std::array<std::uint32_t, 3>{6u, 0u, 2u}, "the tagged V# words do not name their binding words");
    variant->descriptorPatches = {{0u, 0u, descriptor[0] + 0x100u}, {0u, 2u, 7u}};
    Driver::applyShaderDataPatches(*variant);
    const auto& patched = variant->compiled->bindings[0].guestDescriptor;
    Require(patched[0] == descriptor[0] + 0x100u && patched[1] == descriptor[1] && patched[2] == 7u && patched[3] == descriptor[3], "the descriptor patches did not move the bound V# base and record count");
    Require(variant->descriptorPatches.empty(), "the descriptor patches were kept after they were applied");

    const auto written = Variant(result(true));
    Driver::tagUserValueWords(*written, program);
    Require(written->valueWords == 0u, "a V# the shader writes through was tagged as relocatable");

    auto pushedResult = result(false);
    pushedResult->pushConstants.resize(sizeof(std::uint32_t));
    std::memcpy(pushedResult->pushConstants.data(), &descriptor[0], sizeof(std::uint32_t));
    const auto pushed = Variant(pushedResult);
    Driver::tagUserValueWords(*pushed, program);
    Require((pushed->valueWords >> 4u & 1u) == 0u, "a V# base that is also a push constant word not forwarded from it was tagged");
    auto forwardedResult = std::make_shared<RecompileResult>(*pushedResult);
    forwardedResult->shaderDataUserWords = {4u};
    const auto forwarded = Variant(forwardedResult);
    Driver::tagUserValueWords(*forwarded, program);
    Require((forwarded->valueWords >> 4u & 1u) != 0u, "a V# base forwarded from its own user word as push data was not tagged");

    const auto captured = Variant(result(false));
    captured->runs = {{reinterpret_cast<std::uintptr_t>(Buffer.data()) + 16u, reinterpret_cast<std::uintptr_t>(Buffer.data()) + 32u}};
    Driver::tagUserValueWords(*captured, program);
    Require(captured->valueWords == 0u, "a V# whose memory the stage captured was tagged as relocatable");

    const auto pointer = Variant(result(false));
    pointer->relocatableWords = 1u << 4u;
    Driver::tagUserValueWords(*pointer, program);
    Require((pointer->valueWords >> 4u & 1u) == 0u, "a user word relocated as a pointer was also tagged as a V# value");

    const auto pointerUpperHalf = Variant(result(false));
    pointerUpperHalf->relocatableWords = 1u << 3u;
    Driver::tagUserValueWords(*pointerUpperHalf, program);
    Require(pointerUpperHalf->valueWords == 0u, "the user word after a relocated pointer word, the pointer's upper half, was tagged as a V# value (mask " + std::to_string(pointerUpperHalf->valueWords) + "), so a pointer that moved only its upper half would reuse the draw with the memory under the old upper half");

    const auto calleeUpperHalf = Variant(result(false));
    calleeUpperHalf->calleeWords = 1u << 3u;
    Driver::tagUserValueWords(*calleeUpperHalf, program);
    Require(calleeUpperHalf->valueWords == 0u, "the user word after a fetch subroutine pointer word, the pointer's upper half, was tagged as a V# value (mask " + std::to_string(calleeUpperHalf->valueWords) + "), so a call target that moved only its upper half would reuse the draw keyed by the code under the old upper half");

    const auto countUpperHalf = Variant(result(false));
    countUpperHalf->relocatableWords = 1u << 5u;
    Driver::tagUserValueWords(*countUpperHalf, program);
    Require(countUpperHalf->valueWords == (1u << 4u) && countUpperHalf->valueSlots.size() == 1u && countUpperHalf->valueSlots[0] == std::array<std::uint32_t, 3>{4u, 0u, 0u}, "a record count that is also the upper half of a relocated pointer was tagged as a V# value (mask " + std::to_string(countUpperHalf->valueWords) + ")");

    const auto shared = [&](std::uint32_t otherRecords) {
        auto compiled = result(false);
        compiled->bindings.push_back(GuestBuffer({Low(Buffer.data()) + 0x100u, descriptor[1], otherRecords, descriptor[3]}, false));
        compiled->bindings.back().binding = 1;
        const auto variant = Variant(compiled);
        Driver::tagUserValueWords(*variant, program);
        return variant;
    };
    const auto sharedCount = shared(descriptor[2]);
    Require((sharedCount->valueWords >> 4u & 1u) != 0u && (sharedCount->valueWords >> 6u & 1u) == 0u, "a record count that also builds a second descriptor was tagged (mask " + std::to_string(sharedCount->valueWords) + ")");
    Require(sharedCount->valueSlots.size() == 1u && sharedCount->valueSlots[0] == std::array<std::uint32_t, 3>{4u, 0u, 0u}, "a V# whose record count builds a second descriptor recorded a record-count patch");
    const auto ownCount = shared(descriptor[2] + 1u);
    Require((ownCount->valueWords >> 6u & 1u) != 0u, "a record count used by one descriptor only was not tagged next to an independent second descriptor");
}

alignas(256) constexpr std::array<std::uint32_t, 16> VertexCode{
    0x7e000d05u, 0x080200f4u, 0x10020300u, 0x100202f4u, 0x060202f3u, 0x060400f3u, 0x10040500u, 0x060404f3u,
    0x7e060280u, 0x7e0802f2u, 0xf80008cfu, 0x04030201u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 16> SharedCountPixelCode{
    0xbe880304u, 0xbe890305u, 0xbe8a0302u, 0xbe8b0307u, 0xf4200300u, 0xfa000000u, 0xf4200344u, 0xfa000004u,
    0xbf8cc07fu, 0x7e00020cu, 0x7e02020du, 0x7e040280u, 0x7e0602f2u, 0xf800180fu, 0x03020100u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 16> OwnCountPixelCode{
    0xbe880304u, 0xbe890305u, 0xbe8a0306u, 0xbe8b0307u, 0xf4200300u, 0xfa000000u, 0xf4200344u, 0xfa000004u,
    0xbf8cc07fu, 0x7e00020cu, 0x7e02020du, 0x7e040280u, 0x7e0602f2u, 0xf800180fu, 0x03020100u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 16> ForwardedPixelCode{
    0x7e000200u, 0x7e020201u, 0x7e040280u, 0x7e0602f2u, 0xf800180fu, 0x03020100u, 0xbf810000u,
};
alignas(256) std::array<std::byte, 1024> ColorMemory{};

struct Header {
    Shader shader{};
    ShaderUserData userData{};
};

alignas(8) Header VertexHeader{};
alignas(8) Header SharedCountHeader{};
alignas(8) Header OwnCountHeader{};
alignas(8) Header ForwardedHeader{};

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

std::array<std::uint8_t, 4> DrawWithUserData(const std::uint32_t* pixelCode, const std::array<std::uint32_t, 8>& userData) {
    constexpr std::byte Kept{0x40};
    ColorMemory.fill(Kept);
    const auto color = reinterpret_cast<std::uintptr_t>(ColorMemory.data());
    const auto vertex = reinterpret_cast<std::uintptr_t>(VertexCode.data());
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
    };
    std::vector<std::uint32_t> commands;
    Append(commands, 0x79, {0x242, 4});
    for (const auto& [offset, value] : context) Append(commands, 0x69, {offset, value});
    for (const auto& [offset, value] : std::initializer_list<std::pair<std::uint32_t, std::uint32_t>>{
             {0xc8, static_cast<std::uint32_t>(vertex >> 8u)}, {0xc9, static_cast<std::uint32_t>(vertex >> 40u)}, {0x8b, 1u << 1u}, {0x8c, 0},
             {0x008, static_cast<std::uint32_t>(pixel >> 8u)}, {0x009, static_cast<std::uint32_t>(pixel >> 40u)}, {0x00b, 8u << 1u}}) {
        Append(commands, 0x76, {offset, value});
    }
    for (std::uint32_t k = 0; k < userData.size(); ++k) Append(commands, 0x76, {0x00c + k, userData[k]});
    Append(commands, 0x2d, {3, 2});
    Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&packet) == 0, "the draw submission failed");
    AgcDriverWaitIdle_nid_postfix();
    AgcDriver::GuestMemory::FlushGpuWrites(color, ColorMemory.size());
    std::array<std::uint8_t, 4> drawn{0x40, 0x40, 0x40, 0x40};
    for (std::size_t at = 0; at < ColorMemory.size(); at += 4) {
        const std::array<std::uint8_t, 4> pixel{static_cast<std::uint8_t>(ColorMemory[at]), static_cast<std::uint8_t>(ColorMemory[at + 1]), static_cast<std::uint8_t>(ColorMemory[at + 2]), static_cast<std::uint8_t>(ColorMemory[at + 3])};
        if (pixel != std::array<std::uint8_t, 4>{0x40, 0x40, 0x40, 0x40}) drawn = pixel;
    }
    return drawn;
}

void MovedRecordCountsReachEveryDescriptor(bool sharedCount) {
    const auto* pixelCode = sharedCount ? SharedCountPixelCode.data() : OwnCountPixelCode.data();
    Registered(VertexHeader, VertexCode.data(), sizeof(VertexCode), 2);
    Registered(sharedCount ? SharedCountHeader : OwnCountHeader, pixelCode, sizeof(SharedCountPixelCode), 1);
    const std::string mode = sharedCount ? "one count SGPR for both descriptors" : "a count SGPR for each descriptor";
    alignas(16) static std::array<std::array<float, 4>, 8> first{};
    alignas(16) static std::array<std::array<float, 4>, 8> second{};
    for (auto& entry : first) entry = {1.0f, 0.0f, 0.0f, 0.0f};
    for (auto& entry : second) entry = {0.0f, 1.0f, 0.0f, 0.0f};
    const auto userData = [&](std::size_t i, std::uint32_t records) {
        return std::array<std::uint32_t, 8>{Low(first[i].data()), High(first[i].data()), sharedCount ? records : 12u, 0x20077facu, Low(second[i].data()), High(second[i].data()), sharedCount ? 4u : records, 0x20077facu};
    };
    const auto start = Driver::Get().DrawCacheCounters();
    for (std::size_t i = 0; i < 5; ++i) {
        const auto pixel = DrawWithUserData(pixelCode, userData(i, 4u));
        Require(pixel == std::array<std::uint8_t, 4>{255, 0, 0, 255}, mode + ": a draw whose second descriptor holds one dword drew " + std::to_string(pixel[0]) + "," + std::to_string(pixel[1]) + "," + std::to_string(pixel[2]) + "," + std::to_string(pixel[3]));
    }
    const auto taught = Driver::Get().DrawCacheCounters();
    Require(taught.hits > start.hits, mode + ": draws whose descriptors moved to equal contents never reused the cached draw (" + std::to_string(taught.lookups - start.lookups) + " lookups)");
    const auto pixel = DrawWithUserData(pixelCode, userData(5, 8u));
    Require(pixel == std::array<std::uint8_t, 4>{255, 255, 0, 255}, mode + ": after the record count grew to two dwords, the second descriptor's second dword drew " + std::to_string(pixel[1]) + " (a reused draw kept the earlier count)");
    if (!sharedCount) {
        const auto after = Driver::Get().DrawCacheCounters();
        Require(after.hits > taught.hits, mode + ": a draw that only moved its own record counts did not reuse the cached draw");
    }
}

void ForwardedWordsExcludeEveryInterpretedWord() {
    RecompileResult compiled{};
    compiled.userDataRegisterReads = 0b01110u;
    compiled.shaderDataUserWords = {1u, 3u};
    const auto words = AgcDriver::DriverDetail::ForwardedUserWords(compiled, 0b01001u);
    Require((words & 0b11111u) == 0b10010u, "of words 0 to 4 only word 1 (forwarded) and word 4 (never read) may move freely, got mask " + std::to_string(words & 0b11111u));
    Require(AgcDriver::DriverDetail::ForwardedUserWords(compiled, ~std::uint64_t{0}) == 0u, "a stage whose user-data use is unknown let a word move freely");
}

void ForwardedWordsReachTheReusedDraw() {
    Registered(VertexHeader, VertexCode.data(), sizeof(VertexCode), 2);
    Registered(ForwardedHeader, ForwardedPixelCode.data(), sizeof(ForwardedPixelCode), 1);
    const auto start = Driver::Get().DrawCacheCounters();
    for (std::uint32_t i = 0; i < 14; ++i) {
        const auto red = static_cast<std::uint8_t>(i * 17u);
        const auto green = static_cast<std::uint8_t>(255u - i * 17u);
        const auto pixel = DrawWithUserData(ForwardedPixelCode.data(), {std::bit_cast<std::uint32_t>(red / 255.0f), std::bit_cast<std::uint32_t>(green / 255.0f), 0u, 0u, 0u, 0u, 0u, 0u});
        Require(pixel == std::array<std::uint8_t, 4>{red, green, 0, 255}, "draw " + std::to_string(i) + " with its color in forwarded user words drew " + std::to_string(pixel[0]) + "," + std::to_string(pixel[1]) + "," + std::to_string(pixel[2]) + "," + std::to_string(pixel[3]) + " instead of " + std::to_string(red) + "," + std::to_string(green) + ",0,255");
    }
    const auto after = Driver::Get().DrawCacheCounters();
    Require(after.hits > start.hits, "draws that differ only in forwarded user words never reused the cached draw (" + std::to_string(after.lookups - start.lookups) + " lookups)");
}

void RelocatedStagesKeepTheirRegisteredViews() {
    alignas(4096) static std::array<std::byte, 8192> texels{};
    GuestAllocations::Mutation().Add(texels.data(), texels.size(), true, false, true);
    const auto address = reinterpret_cast<std::uintptr_t>(texels.data());
    ShaderRecompiler::RegisteredImageView view;
    {
        const auto range = GuestAllocations::GuestAllocationsLookup_nid_postfix(address, false);
        Require(range != nullptr, "the registered image range was not found");
        view.address = address;
        view.rangeAddress = range->address;
        view.rangeBytes = range->bytes;
        view.allocationAddress = range->allocationAddress;
        view.allocationBytes = range->allocationBytes;
        view.backingSerial = range->backingSerial;
        view.hasRange = true;
        view.readable = range->readable;
        view.writable = range->writable;
        view.gpu = range->gpu;
    }

    const auto variant = Variant(std::make_shared<RecompileResult>());
    variant->forwardedWords = 1u;
    variant->registeredViews = std::make_shared<const std::vector<ShaderRecompiler::RegisteredImageView>>(std::vector{view});
    auto decode = std::make_shared<DrawDecode>();
    decode->programs = {VertexProgram(SwappcCode.data())};
    auto donor = std::make_shared<DrawEntry>();
    donor->decode = decode;
    donor->stages = {{variant}};
    const std::array<AgcDriver::DriverDetail::DrawUserPatch, 1> patches{{{0u, 0u, decode->programs[0].userData[0] + 1u}}};
    const auto relocated = DriverTestAccess::Relocate(donor, patches);
    Require(relocated != nullptr && relocated->stages.size() == 1u && relocated->stages[0].size() == 1u && relocated->stages[0][0] != variant, "a forwarded word did not relocate the stage");
    const auto& views = relocated->stages[0][0]->registeredViews;
    Require(views != nullptr && views->size() == 1u, "the relocated stage lost its registered image views");
    Require(AgcDriver::DriverDetail::CaptureRegisteredViewsCurrent(*views), "the relocated stage's registered image views are not current");
    {
        GuestAllocations::Mutation mutation;
        mutation.Remove(texels.data());
        mutation.Add(texels.data(), texels.size() / 2, true, false, true);
    }
    Require(!AgcDriver::DriverDetail::CaptureRegisteredViewsCurrent(*views), "the relocated stage's registered image views stayed current after their range was resized");
    GuestAllocations::Mutation().Remove(texels.data());
}

void PatchedStagesShareTheBindingsTheyDoNotChange() {
    ShaderRecompiler::SetGcnGuestShaders(false);
    const std::vector<std::uint32_t> descriptor{Low(Buffer.data()), High(Buffer.data()) | (16u << 16u), 4u, 0x20077facu};
    auto donor = std::make_shared<RecompileResult>();
    donor->bindings.push_back(GuestBuffer(descriptor, false));
    donor->bindings.push_back(GuestBuffer({Low(Buffer.data()) + 0x100u, descriptor[1], 4u, descriptor[3]}, false));
    donor->bindings.back().binding = 1;
    donor->bindings.Share();
    const auto shares = std::getenv("APS5_NO_SHARED_RESULT_BINDINGS") == nullptr;

    const auto moved = Variant(donor);
    moved->descriptorPatches = {{0u, 0u, descriptor[0] + 0x200u}};
    Driver::applyShaderDataPatches(*moved);
    Require(moved->compiled != donor && !moved->compiled->bindings.SharesItem(donor->bindings, 0) && moved->compiled->bindings.SharesItem(donor->bindings, 1) == shares, "a stage patched with a moved descriptor did not keep the bindings the patches left alone");
    const RecompileResult again = *moved->compiled;
    Require(again.bindings.SharesItem(moved->compiled->bindings, 0) == shares && again.bindings.SharesItem(moved->compiled->bindings, 1) == shares, "a patched stage did not share its bindings with the stages made from it");
    Require(std::as_const(moved->compiled->bindings)[0].guestDescriptor[0] == descriptor[0] + 0x200u && std::as_const(donor->bindings)[0].guestDescriptor[0] == descriptor[0], "patching a stage changed the stage it was made from");

    const auto filled = Variant(donor);
    filled->flatBinding = 1;
    filled->dataPositions = {0u};
    filled->dataSlots = {2u};
    const auto patched = DriverTestAccess::PatchDataWords(*filled, {9u});
    Require(patched != donor && patched->bindings.SharesItem(donor->bindings, 0) == shares && !patched->bindings.SharesItem(donor->bindings, 1), "a stage with data words written did not keep the bindings it did not write");
    const RecompileResult next = *patched;
    Require(next.bindings.SharesItem(patched->bindings, 0) == shares && next.bindings.SharesItem(patched->bindings, 1) == shares, "a stage with data words written did not share its bindings with the stages made from it");
    Require(std::as_const(patched->bindings)[1].guestDescriptor[2] == 9u && std::as_const(donor->bindings)[1].guestDescriptor[2] == 4u, "writing data words changed the stage they were written for");
}

void BufferValueWordsKeyByNothing() {
    const RelocatableUserWord word{4u, {}, true, 0u};
    bool readable = true;
    const auto first = Driver::relocatedContentKey(word, 0x1000u, word.high, readable);
    const auto second = Driver::relocatedContentKey(word, 0x2002u, word.high, readable);
    Require(readable && first == second, "a V# value word changed the relocated content key");
}

void* ArenaBlock(std::size_t bytes) {
    void* block = nullptr;
#ifdef _WIN32
    block = GuestArena::GuestArenaAllocate_nid_postfix(bytes, bytes);
    if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, bytes);
#else
    void* mapped = mmap(nullptr, bytes * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mapped != MAP_FAILED) {
        const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
        const auto aligned = (begin + bytes - 1) & ~(static_cast<std::uintptr_t>(bytes) - 1);
        if (aligned != begin) munmap(mapped, aligned - begin);
        if (aligned != begin + bytes) munmap(reinterpret_cast<void*>(aligned + bytes), begin + bytes * 2 - aligned - bytes);
        block = reinterpret_cast<void*>(aligned);
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
    }
#endif
    Require(block != nullptr, "cannot reserve a guest block above 4 GiB");
    std::memset(block, 0, bytes);
    GuestAllocations::Mutation().Add(block, bytes, true, true, true);
    return block;
}

void HighCalleeWordsLearnDeltaOffsets() {
    ShaderRecompiler::SetGcnGuestShaders(true);
    constexpr std::size_t BlockBytes = 0x4000, Stride = 0x1000, RunOffset = 0x80, RunWords = 64;
    auto* const block = static_cast<std::uint32_t*>(ArenaBlock(BlockBytes));
    auto* const first = block + Stride / sizeof(std::uint32_t);
    auto* const second = block + 2 * Stride / sizeof(std::uint32_t);
    auto* const third = block + 3 * Stride / sizeof(std::uint32_t);
    Require(Low(first) != 0u, "the callee landed on a 4 GiB boundary, which relocatedContentKey keys as null");
    const auto high = High(first);
    Require(high != 0u && high == High(second) && high == High(third), "the arena placed the callees below 4 GiB or across its boundary");
    const auto seed = [&](std::uint32_t* code, std::uint32_t marker) {
        std::fill_n(code, Stride / sizeof(std::uint32_t), 0xbf810000u);
        code[0] = 0x7e000280u;
        code[1] = 0xbe802002u;
        for (std::size_t i = 0; i < RunWords; ++i) code[RunOffset / sizeof(std::uint32_t) + i] = marker + i;
    };
    seed(first, 0x11223344u);
    seed(second, 0x11223344u);
    seed(third, 0x55667788u);

    const auto program = VertexProgram(first);
    const auto variant = Variant(std::make_shared<RecompileResult>());
    Driver::tagUserValueWords(*variant, program);
    Require(variant->calleeWords == 1u && variant->calleeReads.size() == 1u && variant->calleeReads[0].first == 0u && variant->calleeReads[0].second == 2u, "the callee pointer above 4 GiB was not tagged (mask " + std::to_string(variant->calleeWords) + ")");
    const auto address = reinterpret_cast<std::uintptr_t>(first);
    variant->runs = {{address + RunOffset, address + RunOffset + RunWords * sizeof(std::uint32_t)}};
    variant->runBases = {0};
    auto decode = std::make_shared<DrawDecode>();
    decode->programs = {program};
    auto entry = std::make_shared<DrawEntry>();
    entry->decode = decode;
    entry->stages = {{variant}};

    constexpr std::uint64_t DonorKey = 0x48494748ull, DonorAlias = 0x444f4e4f52ull, DonorIdentity = 0x5348415045ull;
    DriverTestAccess::SetPendingRelocation(DonorKey, DonorAlias, DonorIdentity, entry);
    DriverTestAccess::LearnPendingRelocation(DonorKey);
    const auto learned = DriverTestAccess::Relocation(DonorIdentity);
    Require(learned != nullptr, "the data donor did not teach a relocation shape");
    const auto& words = learned->words;
    Require(words.size() == 1u && words[0].reg == 0u && !words[0].value && words[0].high == high, "the learned word lost the callee pointer's high dword");
    const std::vector<std::pair<std::int64_t, std::uint32_t>> expected{{0, 2}, {RunOffset, RunWords}};
    Require(words[0].reads == expected, "a run through a pointer above 4 GiB learned an absolute offset instead of its delta");

    constexpr std::uint64_t Keyed = 0x4b45594544ull, Aliased = 0x414c494153ull, Identity = 0x4944454e54ull;
    DriverTestAccess::InsertDraw(Keyed, entry);
    DriverTestAccess::SetPendingRelocation(Keyed, Aliased, Identity, {});
    DriverTestAccess::LearnPendingRelocation(Keyed);
    const auto keyed = DriverTestAccess::Relocation(Identity);
    Require(keyed != nullptr && keyed->words.size() == 1u && keyed->words[0].reads == expected, "the keyed entry learned different reads than the donor");
    Require(DriverTestAccess::AliasedKey(Aliased) == Keyed && DriverTestAccess::AliasedKey(DonorAlias) == DonorKey, "the learned aliases did not record their draw keys");

    bool readable = true;
    const auto donorKey = Driver::relocatedContentKey(words[0], Low(first), words[0].high, readable);
    const auto movedKey = Driver::relocatedContentKey(words[0], Low(second), words[0].high, readable);
    const auto changedKey = Driver::relocatedContentKey(words[0], Low(third), words[0].high, readable);
    Require(readable, "reads through a callee pointer moved above 4 GiB were reported unreadable");
    Require(donorKey == movedKey, "a callee moved above 4 GiB with identical contents keyed differently");
    Require(donorKey != changedKey, "changed contents behind a moved callee pointer keyed the same");

    DriverTestAccess::Forget(Keyed, Aliased, Identity);
    DriverTestAccess::Forget(DonorKey, DonorAlias, DonorIdentity);
    ShaderRecompiler::SetGcnGuestShaders(false);
}

}

void SrtPointerWordsTrackLiveHighSlice() {
    constexpr std::size_t BlockBytes = 0x4000, RunOffset = 0x20, RunWords = 8;
    constexpr std::uint32_t StrideBits = 0x00200000u, UserBase = 0xcu;
    auto* const block = static_cast<std::uint32_t*>(ArenaBlock(BlockBytes));
    auto* const first = block + 0x1000 / sizeof(std::uint32_t);
    Require(Low(first) != 0u, "the SRT block landed on a 4 GiB boundary");
    const auto firstHigh = High(first);
    Require(firstHigh != 0u && (firstHigh & 0xffff0000u) == 0u, "the SRT block high dword exceeded 16 bits");
    for (std::size_t i = 0; i < RunWords; ++i) first[RunOffset / sizeof(std::uint32_t) + i] = 0xa5a50000u + static_cast<std::uint32_t>(i);

    const auto makeCase = [&](std::uint32_t hiWord, std::uint32_t expectedMask, std::uint64_t key, std::uint64_t alias, std::uint64_t identity) {
        DrawProgram program;
        program.binary.stage = ShaderRecompiler::ShaderStage::Vertex;
        program.userDataBase = UserBase;
        program.userData = {Low(first), hiWord};
        auto variant = Variant(std::make_shared<RecompileResult>());
        variant->relocatableWords = 1u;
        const auto addr = reinterpret_cast<std::uintptr_t>(first);
        variant->runs = {{addr + RunOffset, addr + RunOffset + RunWords * sizeof(std::uint32_t)}};
        variant->runBases = {0};
        auto decode = std::make_shared<DrawDecode>();
        decode->programs = {program};
        auto entry = std::make_shared<DrawEntry>();
        entry->decode = decode;
        entry->stages = {{variant}};
        DriverTestAccess::SetPendingRelocation(key, alias, identity, entry);
        DriverTestAccess::LearnPendingRelocation(key);
        const auto learned = DriverTestAccess::Relocation(identity);
        Require(learned != nullptr && learned->words.size() == 1u, "the SRT pointer did not teach a relocation entry");
        const auto& word = learned->words[0];
        Require(word.reg == UserBase && !word.value && word.high == firstHigh && word.highMask == expectedMask, "the learned SRT word did not record the expected high dword and mask");
        const std::vector<std::pair<std::int64_t, std::uint32_t>> expectedReads{{RunOffset, RunWords}};
        Require(word.reads == expectedReads, "the learned SRT word baked the high dword into its read offset");

        bool readable = true;
        const auto keyFirst = Driver::relocatedContentKey(word, Low(first), firstHigh, readable);
        Require(readable, "the learned SRT word was unreadable at its own high slice");

        void* alt = nullptr;
        std::uintptr_t altHighCandidate = 0;
        std::uintptr_t pageBase = 0;
        std::size_t allocBytes = 0;
#ifdef _WIN32
        bool fromArena = false;
#endif
        for (std::uint32_t delta = 1u; delta <= 32u && alt == nullptr; ++delta) {
            const auto candidateHigh = static_cast<std::uintptr_t>(firstHigh + delta);
            if (candidateHigh == 0u || (candidateHigh & 0xffff0000u) != 0u) continue;
            const auto altAddr = (candidateHigh << 32u) | (reinterpret_cast<std::uintptr_t>(first) & 0xffffffffull);
#ifdef _WIN32
            const auto candidateBase = altAddr & ~std::uintptr_t{0xffff};
            const auto candidateBytes = static_cast<std::size_t>(((altAddr - candidateBase) + RunOffset + RunWords * sizeof(std::uint32_t) + 0xffffu) & ~std::size_t{0xffff});
            if (GuestArena::GuestArenaContains_nid_postfix(reinterpret_cast<const void*>(candidateBase), candidateBytes)) {
                if (GuestArena::GuestArenaOverlapsSystemReserved_nid_no_patch(candidateBase, candidateBytes)) continue;
                if (GuestArena::GuestArenaHostRegionOverlaps_nid_postfix(candidateBase, candidateBytes)) continue;
                std::uintptr_t usedStart = 0;
                std::uintptr_t usedEnd = 0;
                if (GuestArena::GuestArenaNextUsed_nid_no_patch(candidateBase, &usedStart, &usedEnd) && usedStart < candidateBase + candidateBytes) continue;
                GuestArena::GuestArenaMarkUsed_nid_postfix(reinterpret_cast<const void*>(candidateBase), candidateBytes);
                GuestArena::GuestArenaCommit_nid_postfix(reinterpret_cast<void*>(candidateBase), candidateBytes, PAGE_READWRITE, candidateBytes);
                alt = reinterpret_cast<void*>(altAddr);
                fromArena = true;
            } else if (VirtualAlloc(reinterpret_cast<void*>(candidateBase), candidateBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) != nullptr) {
                alt = reinterpret_cast<void*>(altAddr);
            }
#else
#ifdef MAP_FIXED_NOREPLACE
            constexpr int fixed = MAP_FIXED_NOREPLACE;
#else
            constexpr int fixed = 0;
#endif
            const auto candidateBase = altAddr & ~std::uintptr_t{0xfff};
            const auto candidateBytes = static_cast<std::size_t>((altAddr - candidateBase) + RunOffset + RunWords * sizeof(std::uint32_t) + 0x1000u);
            void* mapped = mmap(reinterpret_cast<void*>(candidateBase), candidateBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | fixed, -1, 0);
            if (mapped != MAP_FAILED) {
                if (mapped == reinterpret_cast<void*>(candidateBase)) alt = reinterpret_cast<void*>(altAddr);
                else munmap(mapped, candidateBytes);
            }
#endif
            if (alt != nullptr) {
                altHighCandidate = candidateHigh;
                pageBase = candidateBase;
                allocBytes = candidateBytes;
            }
        }
        Require(alt != nullptr, "cannot map an alternate 4 GiB slice for live high-word relocation test");
        struct AltGuard {
            std::uintptr_t base;
            std::size_t bytes;
#ifdef _WIN32
            bool arena;
#endif
            ~AltGuard() {
#ifdef _WIN32
                if (arena) {
                    GuestArena::GuestArenaReset_nid_postfix(reinterpret_cast<void*>(base), bytes);
                    GuestArena::GuestArenaRelease_nid_postfix(reinterpret_cast<const void*>(base), bytes);
                } else {
                    VirtualFree(reinterpret_cast<void*>(base), 0, MEM_RELEASE);
                }
#else
                munmap(reinterpret_cast<void*>(base), bytes);
#endif
            }
        } altGuard{
            pageBase,
            allocBytes,
#ifdef _WIN32
            fromArena,
#endif
        };

        std::memcpy(static_cast<std::uint8_t*>(alt) + RunOffset, static_cast<const std::uint8_t*>(static_cast<const void*>(first)) + RunOffset, RunWords * sizeof(std::uint32_t));
        const auto altHigh = static_cast<std::uint32_t>(altHighCandidate);
        readable = true;
        const auto keyAlt = Driver::relocatedContentKey(word, Low(first), altHigh, readable);
        Require(readable && keyAlt == keyFirst, "the SRT word failed to match identical bytes at a different 4 GiB slice");

        AgcDriver::QueueState queue;
        queue.shader[UserBase - 1u] = 2u << 1u;
        queue.shader[UserBase] = Low(first);
        queue.shader[UserBase + 1u] = (hiWord & ~expectedMask) | altHigh;
        const auto liveAlias = DriverTestAccess::DrawAliasKey(queue, *learned);
        auto* const altWord = reinterpret_cast<std::uint32_t*>(static_cast<std::uint8_t*>(alt) + RunOffset);
        *altWord ^= 0x12345678u;
        const auto mutatedAlias = DriverTestAccess::DrawAliasKey(queue, *learned);
        Require(liveAlias != 0u && mutatedAlias != 0u && liveAlias != mutatedAlias, "drawRegisterKey did not read content from the live alternate 4 GiB slice");

        DriverTestAccess::Forget(key, alias, identity);
    };

    makeCase(firstHigh, 0xffffffffu, 0x53525431ull, 0x414c5431ull, 0x49443131ull);
    makeCase(StrideBits | firstHigh, 0xffffu, 0x53525432ull, 0x414c5432ull, 0x49443232ull);
}

int main() {
    try {
        CalleeWordsAreKeyedByTheirCode();
        BufferValueWordsArePatchedInTheirBinding();
        PatchedStagesShareTheBindingsTheyDoNotChange();
        BufferValueWordsKeyByNothing();
        ForwardedWordsExcludeEveryInterpretedWord();
        RelocatedStagesKeepTheirRegisteredViews();
        HighCalleeWordsLearnDeltaOffsets();
        SrtPointerWordsTrackLiveHighSlice();
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        MovedRecordCountsReachEveryDescriptor(true);
        MovedRecordCountsReachEveryDescriptor(false);
        ForwardedWordsReachTheReusedDraw();
        AgcDriverShutdown_nid_postfix();
        std::cout << "User-data V# values and fetch subroutine pointers relocate\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
