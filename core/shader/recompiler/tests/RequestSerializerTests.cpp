#include "ControlFlow/RequestFields.hpp"
#include "ControlFlow/RequestSerializer.hpp"
#include "PipelineSpecialization.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <optional>
#include <vector>

namespace {

constexpr char kHistoricalVersion21[] =
    "NVNQQRUAAAAFAAADAAAAAAABAAAAAAAAAAAAgb8AAAAAAAAAAAAAAAAAAAAAQAAAAAgAAAADAAAAAAAAAN+bVxPgrGgk776t3gABAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAJAAAAAAAAAOQAAAAAAAAAAAAAAAAAAAAAAQEAAAEAAAAAAAAAAAAFAAAAAAAEAAAAAAAAABI0VngAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIAAAALAAAAEAAAAEAAAAAAAAF4VjQSAQEBOTAAAAA=";
constexpr char kVersion21WithF16Tail[] =
    "NVNQQRUAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQAAAAAAAAAAQA0DAAEB";

constexpr char kVersion22WithoutF16Tail[] =
    "NVNQQRYAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQAAAAAAAAAAQA0DAAE=";

constexpr char kLayerVersion23[] =
    "NVNQQRcAAAAFAAADAAAAAAABAAAAAAAAAAAAgb8AAAAAAAAAAAAAAAAAAAAAQAAAAAgAAAADAAAAAAAAAN+bVxPgrGgk776t3gAB"
    "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
    "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
    "AAAAAAAJAAAAAAAAAOQAAAAAAAAAAAAAAAAAAAAAAQEDAAEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
    "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
    "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
    "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
    "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
    "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
    "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
    "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
    "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
    "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
    "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
    "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
    "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
    "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
    "AAAAAAAAAAAAAAAAAAkAAAANAAAAAQUKBQABAAAAAAAAAAAABQAAAAAABAAAAAAAAAABAwUHAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
    "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAAAACwAAABAAAABAAAAAAQYAAAAAAAAAAAAAAAAAADTvzasAAAA5"
    "AAAABAAAAAkAAAAAAXhWNBIBAQE5MAAAAAA=";

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) throw std::runtime_error("RequestSerializerTests failed at line " + std::to_string(location.line()));
}

template <typename TRange>
concept AssignableMemory = requires(ShaderRecompiler::GuestContext& context, TRange&& range) {
    context.memory = std::forward<TRange>(range);
};

using Region = ShaderRecompiler::MemoryRegion;
using Regions = std::vector<Region>;
using RegionArray = std::array<Region, 1>;
using RegionView = ShaderRecompiler::MemoryRegionView;

static_assert(!AssignableMemory<Regions>);
static_assert(!AssignableMemory<const Regions>);
static_assert(!AssignableMemory<RegionArray>);
static_assert(!AssignableMemory<std::initializer_list<Region>>);
static_assert(AssignableMemory<Regions&> && AssignableMemory<const Regions&>);
static_assert(AssignableMemory<RegionArray&> && AssignableMemory<const RegionArray&>);
static_assert(AssignableMemory<std::span<const Region>> && AssignableMemory<RegionView>);
static_assert(sizeof(RegionView) == sizeof(std::span<const Region>));
static_assert(alignof(RegionView) == alignof(std::span<const Region>));
static_assert(std::is_trivially_copyable_v<RegionView>);
static_assert(std::is_nothrow_constructible_v<RegionView, std::span<const Region>>);
static_assert([] {
    const RegionArray owned{{{0x1000u, {}}}};
    const RegionView view{std::span<const Region>(owned)};
    return view.size() == 1u && view.front().guestAddress == 0x1000u;
}());

void VerifyMemoryView() {
    const std::array<std::byte, 4> bytes{std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}};
    Regions owned{{0x1000u, bytes}};
    const Regions frozen = owned;
    Region array[]{{0x2000u, bytes}};
    RegionArray standard{{{0x3000u, bytes}}};
    ShaderRecompiler::RecompileRequest request{};
    request.context.memory = owned;
    Require(request.context.memory.data() == owned.data());
    owned.front().guestAddress = 0x4000u;
    Require(request.context.memory.front().guestAddress == 0x4000u);
    request.context.memory = frozen;
    Require(request.context.memory.data() == frozen.data());
    request.context.memory = array;
    Require(request.context.memory.data() == array);
    request.context.memory = standard;
    Require(request.context.memory.data() == standard.data());
    request.context.memory = std::span<const Region>(owned).first(1);
    const auto copy = request;
    Require(copy.context.memory.data() == owned.data() && copy.context.memory.front().bytes.data() == bytes.data());
    request.context.memory = {owned.data(), owned.size()};
    const ShaderRecompiler::RequestSerializer serializer;
    const auto replay = serializer.Deserialize(serializer.Serialize(request));
    Require(replay.request.context.memory.size() == 1u && replay.request.context.memory.front().guestAddress == 0x4000u);
    Require(std::ranges::equal(replay.request.context.memory.front().bytes, bytes));
    request.context.memory = {};
    Require(request.context.memory.empty());
}

void InsertMeshBarycentricFlag(std::vector<std::uint8_t>& bytes) {
    constexpr std::array<std::uint8_t, 20> draw{0x00, 0x34, 0xef, 0xcd, 0xab, 0x00, 0x00, 0x00, 57u, 0u, 0u, 0u, 4u, 0u, 0u, 0u, 9u, 0u, 0u, 0u};
    const auto at = std::search(bytes.begin(), bytes.end(), draw.begin(), draw.end());
    Require(at != bytes.end());
    bytes.insert(at + static_cast<std::ptrdiff_t>(draw.size()), 0u);
}

// Pixel info bytes that follow the stencil operation value flag: the sample order (version 42),
// then the default color target merge (version 46; 55 bytes from version 55, samples = 1 at offset 5).
std::vector<std::uint8_t> PixelTailDefaults(bool sampleOrder, bool targetMerge) {
    std::vector<std::uint8_t> tail(sampleOrder ? 16u : 0u, 0u);
    if (targetMerge) {
        tail.resize(tail.size() + 55u, 0u);
        tail[tail.size() - 50u] = 1u;
    }
    return tail;
}

void EraseTargetMergeVersion55Fields(std::vector<std::uint8_t>& bytes, std::ptrdiff_t offset) {
    const auto at = bytes.begin() + offset + 40;
    Require(bytes.end() - at > 15 && std::all_of(at, at + 15, [](std::uint8_t value) { return value == 0u; }));
    bytes.erase(at, at + 15);
}

void EraseDefaultTargetMerge(std::vector<std::uint8_t>& bytes, std::ptrdiff_t offset) {
    const auto merge = PixelTailDefaults(false, true);
    const auto at = bytes.begin() + offset;
    Require(bytes.end() - at > static_cast<std::ptrdiff_t>(merge.size()) && std::equal(merge.begin(), merge.end(), at));
    bytes.erase(at, at + static_cast<std::ptrdiff_t>(merge.size()));
}

void InsertPixelDefaultsAfterFrontFace(std::vector<std::uint8_t>& bytes, bool sampleOrder = true, bool targetMerge = true) {
    bytes.insert(bytes.begin() + 261u, {0x0fu, 0xffu, 0xffu, 0u, 0u, 0xffu, 0xffu, 0u, 0u, 0xffu, 0xffu, 0u, 0u, 0xffu, 0xffu, 0u, 0u, 0u, 0u, 0u, 0u});
    bytes.insert(bytes.begin() + 282u, 35u, 0u);
    const auto tail = PixelTailDefaults(sampleOrder, targetMerge);
    bytes.insert(bytes.begin() + 317u, tail.begin(), tail.end());
}

void AppendVertexTail(std::vector<std::uint8_t>& bytes) {
    bytes.insert(bytes.end(), sizeof(std::uint64_t) + 1u + 5u + 1u + 1u, 0u);
    bytes.insert(bytes.end(), {0u, 0u, 0u, 0x80u, 0x3fu, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u});
}

std::vector<std::uint8_t> DecodeBase64(std::string_view text) {
    constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::vector<std::uint8_t> bytes;
    std::uint32_t chunk = 0;
    std::size_t bits = 0;
    for (const char symbol : text) {
        if (symbol == '=') break;
        const auto value = alphabet.find(symbol);
        Require(value != std::string_view::npos);
        chunk = ((chunk << 6u) | static_cast<std::uint32_t>(value)) & 0xffffffu;
        bits += 6u;
        if (bits >= 8u) {
            bits -= 8u;
            bytes.push_back(static_cast<std::uint8_t>((chunk >> bits) & 0xffu));
        }
    }
    return bytes;
}

std::string EncodeBase64(const std::vector<std::uint8_t>& bytes) {
    constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string text;
    for (std::size_t index = 0; index < bytes.size(); index += 3u) {
        const std::size_t count = std::min<std::size_t>(3u, bytes.size() - index);
        std::uint32_t chunk = static_cast<std::uint32_t>(bytes[index]) << 16u;
        if (count > 1u) chunk |= static_cast<std::uint32_t>(bytes[index + 1u]) << 8u;
        if (count > 2u) chunk |= bytes[index + 2u];
        for (std::size_t symbol = 0; symbol < 4u; ++symbol) {
            text.push_back(symbol <= count ? alphabet[(chunk >> (18u - 6u * symbol)) & 0x3fu] : '=');
        }
    }
    return text;
}

}

namespace {

void VerifyTessellationInstancePatches() {
    ShaderRecompiler::RecompileRequest request;
    request.graphics.emplace();
    request.graphics->draw.indexCount = 12u;
    request.graphics->draw.instanceCount = 2u;
    ShaderRecompiler::TessellationConfiguration configuration{};
    configuration.inputControlPoints = 0u;
    request.graphics->tessellation = configuration;
    Require(ShaderRecompiler::TessellationInstancePatches(request) == 0u);
    request.graphics->tessellation->inputControlPoints = 3u;
    Require(ShaderRecompiler::TessellationInstancePatches(request) == 4u);
}

}

std::vector<std::uint8_t> Version69Bytes(std::vector<std::uint8_t> bytes) {
    Require(bytes.size() > 4u && bytes[4] == 95u);
    const auto replay = ShaderRecompiler::RequestSerializer{}.Deserialize(EncodeBase64(bytes));
    const std::ptrdiff_t barycentrics = replay.request.graphics.has_value() && replay.request.graphics->emulateBarycentrics ? 1 : 0;
    bytes.erase(bytes.end() - 5 - barycentrics, bytes.end() - barycentrics);
    bytes[4] = 69u;
    return bytes;
}

std::vector<std::uint8_t> Version68Bytes(std::vector<std::uint8_t> bytes) {
    Require(bytes.size() > 4u && bytes[4] == 69u);
    const auto replay = ShaderRecompiler::RequestSerializer{}.Deserialize(EncodeBase64(bytes));
    const std::size_t barycentrics = replay.request.graphics.has_value() && replay.request.graphics->emulateBarycentrics ? 1u : 0u;
    bytes.erase(bytes.end() - static_cast<std::ptrdiff_t>(1u + barycentrics));
    bytes[4] = 68u;
    return bytes;
}

std::vector<std::uint8_t> Version67Bytes(std::vector<std::uint8_t> bytes) {
    Require(bytes.size() > 29u && bytes[4] == 68u);
    const auto replay = ShaderRecompiler::RequestSerializer{}.Deserialize(EncodeBase64(bytes));
    const std::size_t barycentrics = replay.request.graphics.has_value() && replay.request.graphics->emulateBarycentrics ? 1u : 0u;
    const auto at = bytes.end() - static_cast<std::ptrdiff_t>(1u + barycentrics);
    Require(*at == (replay.request.target.splitWaveGroups ? 1u : 0u));
    bytes.erase(at);
    bytes[4] = 67u;
    return bytes;
}

std::vector<std::uint8_t> Version66Bytes(std::vector<std::uint8_t> bytes) {
    if (bytes.size() > 4u && bytes[4] == 68u) bytes = Version67Bytes(std::move(bytes));
    Require(bytes.size() > 4u && bytes[4] == 67u);
    const auto replay = ShaderRecompiler::RequestSerializer{}.Deserialize(EncodeBase64(bytes));
    Require(!(replay.request.graphics.has_value() && replay.request.graphics->mesh.has_value()));
    bytes[4] = 66u;
    return bytes;
}

std::vector<std::uint8_t> Version65Bytes(std::vector<std::uint8_t> bytes) {
    if (bytes.size() > 4u && bytes[4] == 68u) bytes = Version67Bytes(std::move(bytes));
    if (bytes.size() > 4u && bytes[4] == 67u) bytes = Version66Bytes(std::move(bytes));
    Require(bytes.size() > 28u && bytes[4] == 66u);
    const auto replay = ShaderRecompiler::RequestSerializer{}.Deserialize(EncodeBase64(bytes));
    const std::size_t barycentrics = replay.request.graphics.has_value() && replay.request.graphics->emulateBarycentrics ? 1u : 0u;
    const auto end = bytes.end() - static_cast<std::ptrdiff_t>(barycentrics);
    bytes.erase(end - 11, end);
    bytes[4] = 65u;
    return bytes;
}

std::vector<std::uint8_t> Version64Bytes(std::vector<std::uint8_t> bytes) {
    if (bytes.size() > 4u && bytes[4] >= 66u) bytes = Version65Bytes(std::move(bytes));
    Require(bytes.size() > 17u && bytes[4] == 65u);
    const auto replay = ShaderRecompiler::RequestSerializer{}.Deserialize(EncodeBase64(bytes));
    const std::size_t barycentrics = replay.request.graphics.has_value() && replay.request.graphics->emulateBarycentrics ? 1u : 0u;
    const auto at = bytes.end() - static_cast<std::ptrdiff_t>(1u + barycentrics);
    Require(*at == (replay.request.target.windowSelects ? 1u : 0u));
    bytes.erase(at);
    bytes[4] = 64u;
    return bytes;
}

std::vector<std::uint8_t> Version63Bytes(std::vector<std::uint8_t> bytes) {
    bytes = Version64Bytes(std::move(bytes));
    Require(bytes.size() > 16u && bytes[4] == 64u);
    const auto replay = ShaderRecompiler::RequestSerializer{}.Deserialize(EncodeBase64(bytes));
    Require(replay.request.context.splitState.empty());
    const std::size_t barycentrics = replay.request.graphics.has_value() && replay.request.graphics->emulateBarycentrics ? 1u : 0u;
    const auto at = bytes.end() - static_cast<std::ptrdiff_t>(8u + barycentrics);
    Require(std::all_of(at, at + 8, [](std::uint8_t value) { return value == 0u; }));
    bytes.erase(at, at + 8);
    bytes[4] = 63u;
    return bytes;
}

void VerifyTexelOffsetLimits() {
    const ShaderRecompiler::RequestSerializer serializer;
    for (const auto gcn : {std::optional<bool>{}, std::optional<bool>{false}, std::optional<bool>{true}}) {
        for (const bool heap : {false, true}) {
            ShaderRecompiler::RecompileRequest request{};
            request.gcnGuestShaders = gcn;
            request.target.bindlessImages = heap;
            request.target.bindlessFragmentSubgroups = !heap;
            request.target.texelOffsetLimits = {-8, 7, -16, 15};
            request.target.sharedInt64Atomics = heap;
            request.target.coupledF16F64Denorms = gcn.has_value();
            if (heap && ShaderRecompiler::PipelineSpecialization::RuntimeDescriptorFields(true)) request.target.descriptorLimits.emplace().stageResources = 7u;
            const auto encoded = serializer.Serialize(request);
            const auto replay = serializer.Deserialize(encoded);
            Require(replay.request.target.texelOffsetLimits == request.target.texelOffsetLimits);
            Require(replay.request.gcnGuestShaders == gcn);
            Require(replay.request.target.descriptorLimits.has_value() == request.target.descriptorLimits.has_value());
            Require(replay.request.target.sharedInt64Atomics == heap && replay.request.target.coupledF16F64Denorms == gcn.has_value());
            Require(replay.request.target.bindlessImages == heap && replay.request.target.bindlessFragmentSubgroups == !heap);
            Require(serializer.Serialize(replay.request) == encoded);
        }
    }
    const std::vector<std::uint32_t> lifted{0x1e8cu, 0x1ea4u};
    for (const std::vector<std::uint32_t>& state : {std::vector<std::uint32_t>{}, std::vector<std::uint32_t>{3u, 7u, 11u}, std::vector<std::uint32_t>{3u, 7u, 11u, 13u, 17u, 19u, 23u, 29u}}) {
        for (const bool lift : {false, true}) {
            for (const bool all : {false, true}) {
                ShaderRecompiler::RecompileRequest request{};
                request.target.texelOffsetLimits = {-8, 7, -16, 15, 4.0f};
                request.context.splitState = state;
                if (lift) request.context.liftedOffsets = lifted;
                if (all) {
                    request.gcnGuestShaders = true;
                    request.target.bindlessImages = true;
                    request.target.sharedInt64Atomics = true;
                    request.target.coupledF16F64Denorms = true;
                    if (ShaderRecompiler::PipelineSpecialization::RuntimeDescriptorFields(true)) request.target.descriptorLimits.emplace().stageResources = 7u;
                    request.graphics.emplace().emulateBarycentrics = true;
                }
                const auto encoded = serializer.Serialize(request);
                const auto replay = serializer.Deserialize(encoded);
                Require(replay.request.target.texelOffsetLimits == request.target.texelOffsetLimits);
                Require(std::ranges::equal(replay.request.context.splitState, state));
                Require(std::ranges::equal(replay.request.context.liftedOffsets, request.context.liftedOffsets));
                Require(replay.request.gcnGuestShaders == request.gcnGuestShaders);
                Require(replay.request.target.bindlessImages == all && replay.request.target.sharedInt64Atomics == all && replay.request.target.coupledF16F64Denorms == all);
                Require(replay.request.target.descriptorLimits.has_value() == request.target.descriptorLimits.has_value());
                Require((replay.request.graphics.has_value() && replay.request.graphics->emulateBarycentrics) == all);
                Require(serializer.Serialize(replay.request) == encoded);
            }
        }
    }
    ShaderRecompiler::RecompileRequest fields{};
    fields.target.texelOffsetLimits = {-8, 7, -16, 15, 4.0f};
    const std::vector<std::uint32_t> wrappedState{3u, 7u, 11u};
    fields.context.splitState = wrappedState;
    fields.context.liftedOffsets = lifted;
    fields.graphics.emplace().specializedImageSelectors = true;
    const auto wrapped = serializer.Serialize(fields);
    const auto unwrapped = serializer.Deserialize(wrapped);
    Require(unwrapped.request.target.texelOffsetLimits == fields.target.texelOffsetLimits);
    Require(std::ranges::equal(unwrapped.request.context.splitState, fields.context.splitState));
    Require(std::ranges::equal(unwrapped.request.context.liftedOffsets, lifted));
    Require(serializer.Serialize(unwrapped.request) == wrapped);
    for (const auto& limits : {ShaderRecompiler::TexelOffsetLimits{7, -8, -8, 7}, ShaderRecompiler::TexelOffsetLimits{-8, 7, 7, -8}, ShaderRecompiler::TexelOffsetLimits{-8, 7, -8, 7, -1.0f},
            ShaderRecompiler::TexelOffsetLimits{-33, 7, -8, 7}, ShaderRecompiler::TexelOffsetLimits{-8, 32, -8, 7}, ShaderRecompiler::TexelOffsetLimits{-8, 7, -33, 7}, ShaderRecompiler::TexelOffsetLimits{-8, 7, -8, 32}}) {
        ShaderRecompiler::RecompileRequest request{};
        request.target.texelOffsetLimits = limits;
        const auto encoded = serializer.Serialize(request);
        bool rejected = false;
        try {
            static_cast<void>(serializer.Deserialize(encoded));
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        Require(rejected);
    }
}

void VerifySampleContexts() {
    const ShaderRecompiler::RequestSerializer serializer;
    for (const unsigned graphics : {0u, 1u, 2u}) {
        for (const unsigned mask : {1u, 2u, 3u, 0u}) {
            ShaderRecompiler::RecompileRequest request{};
            request.context.convertedSamples = (mask & 1u) != 0u;
            request.context.layerRowSamples = (mask & 2u) != 0u;
            if (graphics != 0u) {
                request.graphics.emplace();
                request.graphics->emulateBarycentrics = graphics == 2u;
            }
            const auto encoded = serializer.Serialize(request);
            const auto replay = serializer.Deserialize(encoded);
            if (replay.request.context.convertedSamples != request.context.convertedSamples) throw std::runtime_error("shader request lost convertedSamples");
            if (replay.request.context.layerRowSamples != request.context.layerRowSamples) throw std::runtime_error("shader request lost layerRowSamples");
            Require(serializer.Serialize(replay.request) == encoded);
            Require(replay.request.graphics.has_value() == request.graphics.has_value());
            if (graphics != 0u) Require(replay.request.graphics->emulateBarycentrics == (graphics == 2u));
            const auto replay67 = serializer.Deserialize(EncodeBase64(Version67Bytes(DecodeBase64(encoded))));
            Require(!replay67.request.target.splitWaveGroups);
            Require(serializer.Serialize(replay67.request) == encoded);
            const auto legacy = serializer.Deserialize(EncodeBase64(Version63Bytes(DecodeBase64(encoded))));
            Require(!legacy.request.context.convertedSamples && !legacy.request.context.layerRowSamples);
            if (graphics != 0u) Require(legacy.request.graphics->emulateBarycentrics == (graphics == 2u));
            const auto bytes = DecodeBase64(encoded);
            Require(bytes[4] == 68u);
            const auto tail = graphics == 2u ? 1u : 0u;
            auto trailing = bytes;
            trailing.push_back(0u);
            bool trailingRejected = false;
            try { static_cast<void>(serializer.Deserialize(EncodeBase64(trailing))); }
            catch (const std::runtime_error&) { trailingRejected = true; }
            Require(trailingRejected);
            auto truncated = bytes;
            truncated.resize(truncated.size() - tail - 1u);
            bool rejected = false;
            try { static_cast<void>(serializer.Deserialize(EncodeBase64(truncated))); }
            catch (const std::runtime_error&) { rejected = true; }
            Require(rejected);
        }
    }
}

void VerifyReplayOptions() {
    using namespace ShaderRecompiler;
    const RequestSerializer serializer;
    const std::array<bool SpirvTarget::*, 9> options{
        &SpirvTarget::robustBufferAccess2,
        &SpirvTarget::exactRobustLoads,
        &SpirvTarget::waveLdsMemoryBarriers,
        &SpirvTarget::deviceScopeLdsMemoryBarriers,
        &SpirvTarget::ldsLockFences,
        &SpirvTarget::deviceAtomicWorkgroupMemoryBarriers,
        &SpirvTarget::meshWindowBuffer,
        &SpirvTarget::float16HostNans,
        &SpirvTarget::meshInlineFunctions
    };
    for (const unsigned graphics : {0u, 1u, 2u}) {
        for (unsigned choice = 0; choice != options.size() + 2u; ++choice) {
            RecompileRequest request{};
            if (graphics != 0u) {
                request.graphics.emplace();
                request.graphics->emulateBarycentrics = graphics == 2u;
            }
            for (unsigned index = 0; index != options.size(); ++index) request.target.*options[index] = choice == index || choice == options.size();
            const auto encoded = serializer.Serialize(request);
            const auto replay = serializer.Deserialize(encoded);
            const auto replay67 = serializer.Deserialize(EncodeBase64(Version67Bytes(DecodeBase64(encoded))));
            Require(!replay67.request.target.splitWaveGroups);
            Require(serializer.Serialize(replay67.request) == encoded);
            const auto legacy = serializer.Deserialize(EncodeBase64(Version63Bytes(DecodeBase64(encoded))));
            for (const auto option : options) {
                Require(replay.request.target.*option == request.target.*option);
                Require(!(legacy.request.target.*option));
            }
            Require(serializer.Serialize(replay.request) == encoded);
            if (graphics != 0u) Require(replay.request.graphics->emulateBarycentrics == (graphics == 2u));
        }
    }
}

std::string SerializeVersion56(const ShaderRecompiler::RecompileRequest& request) {
    auto bytes = Version63Bytes(DecodeBase64(ShaderRecompiler::RequestSerializer{}.Serialize(request)));
    Require(bytes.size() > 14u && bytes[4] == 63u);
    bytes.resize(bytes.size() - 6u);
    bytes[4] = 56u;
    return EncodeBase64(bytes);
}

void VerifyTargetOptions() {
    const ShaderRecompiler::RequestSerializer serializer;
    for (const bool fixed : {true, false}) {
        for (const std::uint32_t layers : {4097u, 0u, 1u, 2048u, 0xffffffffu}) {
            for (const bool widen : {false, true}) {
                for (const bool narrow : {false, true}) {
                    ShaderRecompiler::RecompileRequest request{};
                    request.target.fixedPushSlots = fixed;
                    request.target.maxImageArrayLayers = layers;
                    request.target.float16WidenNans = widen;
                    request.target.float16NarrowNans = narrow;
                    const auto encoded = serializer.Serialize(request);
                    const auto replay = serializer.Deserialize(encoded);
                    if (replay.request.target.fixedPushSlots != fixed) throw std::runtime_error("shader request changed fixedPushSlots");
                    Require(replay.request.target.maxImageArrayLayers == layers);
                    Require(replay.request.target.float16WidenNans == widen && replay.request.target.float16NarrowNans == narrow);
                    Require(serializer.Serialize(replay.request) == encoded);
                    auto bytes = Version63Bytes(DecodeBase64(encoded));
                    Require(bytes[4] == 63u && bytes.back() == 0u);
                    for (std::size_t missing = 1u; missing <= 6u; ++missing) {
                        auto truncated = bytes;
                        truncated.resize(truncated.size() - missing);
                        bool rejected = false;
                        try {
                            static_cast<void>(serializer.Deserialize(EncodeBase64(truncated)));
                        } catch (const std::runtime_error& error) {
                            rejected = std::string_view(error.what()) == "RequestSerializer: truncated data";
                        }
                        Require(rejected);
                    }
                    auto legacy62Bytes = bytes;
                    legacy62Bytes[4] = 62u;
                    const auto legacy62 = serializer.Deserialize(EncodeBase64(legacy62Bytes));
                    Require(legacy62.request.target.fixedPushSlots == fixed && legacy62.request.target.maxImageArrayLayers == layers && !legacy62.request.graphics.has_value());
                    bytes.pop_back();
                    bytes[4] = 57u;
                    const auto legacy57 = serializer.Deserialize(EncodeBase64(bytes));
                    Require(legacy57.request.target.fixedPushSlots == fixed && legacy57.request.target.maxImageArrayLayers == layers && !legacy57.request.target.spannedAnySubgroup);
                    Require(legacy57.request.target.float16WidenNans == widen && legacy57.request.target.float16NarrowNans == narrow);
                    bytes.resize(bytes.size() - 5u);
                    bytes[4] = 56u;
                    const auto legacy56 = serializer.Deserialize(EncodeBase64(bytes));
                    Require(!legacy56.request.target.fixedPushSlots && legacy56.request.target.maxImageArrayLayers == 0u);
                    Require(legacy56.request.target.float16WidenNans == widen && legacy56.request.target.float16NarrowNans == narrow);
                    bytes[4] = 55u;
                    const auto legacy55 = serializer.Deserialize(EncodeBase64(bytes));
                    Require(!legacy55.request.target.fixedPushSlots && legacy55.request.target.maxImageArrayLayers == 0u);
                    Require(legacy55.request.target.float16WidenNans == widen && legacy55.request.target.float16NarrowNans == narrow);
                    bytes[4] = 54u;
                    const auto legacy54 = serializer.Deserialize(EncodeBase64(bytes));
                    Require(!legacy54.request.target.fixedPushSlots && legacy54.request.target.maxImageArrayLayers == 0u);
                    Require(legacy54.request.target.float16WidenNans == widen && legacy54.request.target.float16NarrowNans == narrow);
                    bytes.resize(bytes.size() - 2u);
                    bytes[4] = 53u;
                    const auto legacy53 = serializer.Deserialize(EncodeBase64(bytes));
                    Require(!legacy53.request.target.fixedPushSlots && legacy53.request.target.maxImageArrayLayers == 0u);
                    Require(!legacy53.request.target.float16WidenNans && !legacy53.request.target.float16NarrowNans);
                }
            }
        }
    }
    ShaderRecompiler::RecompileRequest emulated{};
    emulated.graphics = ShaderRecompiler::GraphicsCompileContext{};
    emulated.graphics->emulateBarycentrics = true;
    auto trailing = DecodeBase64(serializer.Serialize(emulated));
    Require(trailing.back() == 1u && serializer.Deserialize(EncodeBase64(trailing)).request.graphics->emulateBarycentrics);
    trailing.push_back(2u);
    bool rejected = false;
    try {
        static_cast<void>(serializer.Deserialize(EncodeBase64(trailing)));
    } catch (const std::runtime_error& error) {
        rejected = std::string_view(error.what()) == "RequestSerializer: unexpected trailing data";
    }
    Require(rejected);
}

int VerifyVersion56Compatibility() {
    VerifyMemoryView();
    VerifyTessellationInstancePatches();
    const ShaderRecompiler::RequestSerializer serializer;

    const auto historical = serializer.Deserialize(kHistoricalVersion21);
    Require(!historical.request.target.float16DenormPreserve);

    const auto version21WithTail = serializer.Deserialize(kVersion21WithF16Tail);
    Require(version21WithTail.request.target.float16DenormPreserve);

    bool rejectedTruncatedVersion22 = false;
    try {
        static_cast<void>(serializer.Deserialize(kVersion22WithoutF16Tail));
    } catch (const std::runtime_error& error) {
        rejectedTruncatedVersion22 = std::string_view(error.what()) == "RequestSerializer: truncated data";
    }
    Require(rejectedTruncatedVersion22);

    struct CanonicalMain22 {
        bool pixel;
        bool tessellation;
        std::string_view encoded;
    };
    constexpr std::array<CanonicalMain22, 4> canonicalMain22{{
        {true, false,
            "NVNQQRYAAAAFAAADAAAAAAABAAAAAAAAAAAAgb8AAAAAAAAAAAAAAAAAAAAAQAAAAAgAAAADAAAAAAAAAN+bVxPgrGgk776t3gAB"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAJAAAAAAAAAOQAAAAAAAAAAAAAAAAAAAAAAQEDAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAACQAAAA0AAAABBQoFAAEAAAAAAAAAAAAFAAAAAAAEAAAAAAAAAAEDBQcAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIAAAALAAAAEAAAAEAAAAABBgAAAAAAAAAAAAAAAAAANO/NqwAAADkA"
            "AAAEAAAACQAAAAABeFY0EgEBATkwAAAAAA=="
        },
        {true, true,
            "NVNQQRYAAAAFAAADAAAAAAABAAAAAAAAAAAAgb8AAAAAAAAAAAAAAAAAAAAAQAAAAAgAAAADAAAAAAAAAN+bVxPgrGgk776t3gAB"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAJAAAAAAAAAOQAAAAAAAAAAAAAAAAAAAAAAQEDAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAACQAAAA0AAAABBQoFAAEAAAAAAAAAAAAFAAAAAAAEAAAAAAAAAAEDBQcAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIAAAALAAAAEAAAAEAAAAABBgAAAAAAAAAAAAAAAAEEAAAABAAAAAIA"
            "AAACAAAAAwAAAD8AAAAANO/NqwAAADkAAAAEAAAACQAAAAABeFY0EgEBATkwAAAAAA=="
        },
        {false, false,
            "NVNQQRYAAAABAAADAAAAAAABAAAAAAAAAAAAgb8AAAAAAAAAAAAAAAAAAAAAQAAAAAgAAAADAAAAAAAAAN+bVxPgrGgk776t3gAA"
            "AQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACQAAAA0AAAABBQoFAAEAAAAAAAAA"
            "AAAFAAAAAAAEAAAAAAAAAAEDBQcAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAIAAAALAAAAEAAAAEAAAAABBgAAAAAAAAAAAAAAAAAANO/NqwAAADkAAAAEAAAACQAAAAABeFY0EgEBATkwAAAAAA=="
        },
        {false, true,
            "NVNQQRYAAAABAAADAAAAAAABAAAAAAAAAAAAgb8AAAAAAAAAAAAAAAAAAAAAQAAAAAgAAAADAAAAAAAAAN+bVxPgrGgk776t3gAA"
            "AQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACQAAAA0AAAABBQoFAAEAAAAAAAAA"
            "AAAFAAAAAAAEAAAAAAAAAAEDBQcAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAIAAAALAAAAEAAAAEAAAAABBgAAAAAAAAAAAAAAAAEEAAAABAAAAAIAAAACAAAAAwAAAD8AAAAANO/NqwAAADkAAAAEAAAACQAA"
            "AAABeFY0EgEBATkwAAAAAA=="
        },
    }};
    for (const auto& fixture : canonicalMain22) {
        for (const bool preserve : {false, true}) {
            auto bytes = DecodeBase64(fixture.encoded);
            bytes.back() = static_cast<std::uint8_t>(preserve);
            const auto replay = serializer.Deserialize(EncodeBase64(bytes));
            const auto& request = replay.request;
            Require(request.context.pixel.has_value() == fixture.pixel && request.context.vertex.has_value());
            Require(request.context.vertex->fetchAttribReg == 9u && request.context.vertex->fetchBufferReg == 13u && request.context.vertex->fetchEmbedded && request.context.vertex->paClVsOutCntl == 0x00050a05u);
            Require(!fixture.pixel || (request.context.pixel->rasterPrimitive == ShaderRecompiler::RasterPrimitive::Rectangle && request.context.pixel->alphaToCoverage && request.context.pixel->stencilRefExportEnable && request.context.pixel->targetOutputMode[0] == 9u && request.context.pixel->targetExportMapping[0] == 0xe4u && !request.context.pixel->layerExported && !request.context.pixel->ditheredAlphaToCoverage && request.context.pixel->reversedBlend == 0u));
            Require(request.graphics.has_value() && request.graphics->firstUserSgpr == 6u && request.graphics->tessellation.has_value() == fixture.tessellation);
            Require(!fixture.tessellation || (request.graphics->tessellation->patchesPerGroup == 63u && request.graphics->tessellation->domain == 2u && request.graphics->tessellation->outputTopology == 3u));
            Require(request.graphics->draw.indexAddress == 0xabcdef3400u && request.graphics->draw.indexCount == 57u && request.graphics->draw.indexElementBytes == 4u && request.graphics->draw.instanceCount == 9u);
            Require(request.target.float16DenormPreserve == preserve);
            auto upgraded = bytes;
            upgraded[4] = 56u;
            InsertMeshBarycentricFlag(upgraded);
            if (fixture.pixel) upgraded.insert(upgraded.begin() + 258u, {0u, 0u, 0u});
            if (fixture.pixel) InsertPixelDefaultsAfterFrontFace(upgraded);
            if (fixture.tessellation) upgraded.insert(upgraded.end() - 35u, 6u, 0u);
            AppendVertexTail(upgraded);
            upgraded.push_back(0u);
            upgraded.push_back(0u);
            upgraded.insert(upgraded.end(), {0u, 0x10u, 0u, 0u});
            upgraded.push_back(0u);
            upgraded.push_back(1u);
            upgraded.push_back(0u);
            upgraded.push_back(0u);
            upgraded.push_back(0u);
            upgraded.push_back(0u);
            Require(SerializeVersion56(request) == EncodeBase64(upgraded));
            auto truncated = bytes;
            truncated.pop_back();
            bool rejected = false;
            try {
                static_cast<void>(serializer.Deserialize(EncodeBase64(truncated)));
            } catch (const std::runtime_error& error) {
                rejected = std::string_view(error.what()) == "RequestSerializer: truncated data";
            }
            Require(rejected);
            if (!fixture.pixel) {
                auto vertex23 = bytes;
                vertex23[4] = 23u;
                const auto vertexReplay = serializer.Deserialize(EncodeBase64(vertex23));
                Require(SerializeVersion56(vertexReplay.request) == EncodeBase64(upgraded));
                continue;
            }
            for (const bool layer : {false, true}) {
                auto layered = bytes;
                layered[4] = 23u;
                layered.insert(layered.begin() + 258u, static_cast<std::uint8_t>(layer));
                const auto layerReplay = serializer.Deserialize(EncodeBase64(layered));
                Require(layerReplay.request.context.pixel->layerExported == layer && !layerReplay.request.context.pixel->ditheredAlphaToCoverage && layerReplay.request.context.pixel->reversedBlend == 0u);
                Require(layerReplay.request.target.float16DenormPreserve == preserve && layerReplay.request.graphics->tessellation.has_value() == fixture.tessellation);
                Require(!fixture.tessellation || layerReplay.request.graphics->tessellation->patchesPerGroup == 63u);
                auto truncatedLayer = layered;
                truncatedLayer.pop_back();
                bool layerRejected = false;
                try {
                    static_cast<void>(serializer.Deserialize(EncodeBase64(truncatedLayer)));
                } catch (const std::runtime_error& error) {
                    layerRejected = std::string_view(error.what()) == "RequestSerializer: truncated data";
                }
                Require(layerRejected);
                layered[4] = 56u;
                InsertMeshBarycentricFlag(layered);
                layered.insert(layered.begin() + 259u, {0u, 0u});
                InsertPixelDefaultsAfterFrontFace(layered);
                if (fixture.tessellation) layered.insert(layered.end() - 35u, 6u, 0u);
                AppendVertexTail(layered);
                layered.push_back(0u);
                layered.push_back(0u);
                layered.insert(layered.end(), {0u, 0x10u, 0u, 0u});
                layered.push_back(0u);
                layered.push_back(1u);
                layered.push_back(0u);
                layered.push_back(0u);
                layered.push_back(0u);
                layered.push_back(0u);
                Require(SerializeVersion56(layerReplay.request) == EncodeBase64(layered));
            }
        }
    }

    const auto layer23 = DecodeBase64(kLayerVersion23);
    Require(layer23.size() == 1451u);
    for (const bool layer : {false, true}) {
        for (const bool preserve : {false, true}) {
            auto bytes = layer23;
            bytes[258] = static_cast<std::uint8_t>(layer);
            bytes.back() = static_cast<std::uint8_t>(preserve);
            const auto encoded23 = EncodeBase64(bytes);
            const auto replay = serializer.Deserialize(encoded23);
            Require(replay.request.context.pixel.has_value() && replay.request.context.vertex.has_value());
            Require(replay.request.context.pixel->layerExported == layer);
            Require(!replay.request.context.pixel->ditheredAlphaToCoverage && replay.request.context.pixel->reversedBlend == 0u);
            Require(replay.request.context.pixel->rasterPrimitive == ShaderRecompiler::RasterPrimitive::Rectangle);
            Require(replay.request.context.vertex->paClVsOutCntl == 0x00050a05u);
            Require(replay.request.target.float16DenormPreserve == preserve);
            bytes[4] = 56u;
            InsertMeshBarycentricFlag(bytes);
            bytes.insert(bytes.begin() + 259u, {0u, 0u});
            InsertPixelDefaultsAfterFrontFace(bytes);
            AppendVertexTail(bytes);
            bytes.push_back(0u);
            bytes.push_back(0u);
            bytes.insert(bytes.end(), {0u, 0x10u, 0u, 0u});
            bytes.push_back(0u);
            bytes.push_back(1u);
            bytes.push_back(0u);
            bytes.push_back(0u);
            bytes.push_back(0u);
            bytes.push_back(0u);
            Require(SerializeVersion56(replay.request) == EncodeBase64(bytes));

            auto truncated23 = DecodeBase64(encoded23);
            truncated23.pop_back();
            bool rejected = false;
            try {
                static_cast<void>(serializer.Deserialize(EncodeBase64(truncated23)));
            } catch (const std::runtime_error& error) {
                rejected = std::string_view(error.what()) == "RequestSerializer: truncated data";
            }
            Require(rejected);
        }
    }

    struct Main24Fixture {
        bool pixel;
        bool tessellation;
        std::string_view encoded;
    };
    static constexpr std::array<Main24Fixture, 4> canonicalMain24{{
        {true, false,
            "NVNQQRgAAAAFAAADAAAAAAABAAAAAAAAAAAAgb8AAAAAAAAAAAAAAAAAAAAAQAAAAAgAAAADAAAAAAAAAN+bVxPgrGgk776t3gAB"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAJAAAAAAAAAOQAAAAAAAAAAAAAAAAAAAAAAQEDAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAkAAAANAAAAAQUKBQABAAAAAAAAAAAABQAAAAAABAAAAAAAAAABAwUHAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAAAACwAAABAAAABAAAAAAQYAAAAAAAAAAAAAAAAAADTvzasAAAA5"
            "AAAABAAAAAkAAAAAAXhWNBIBAQE5MAAAAAE="
        },
        {true, true,
            "NVNQQRgAAAAFAAADAAAAAAABAAAAAAAAAAAAgb8AAAAAAAAAAAAAAAAAAAAAQAAAAAgAAAADAAAAAAAAAN+bVxPgrGgk776t3gAB"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAJAAAAAAAAAOQAAAAAAAAAAAAAAAAAAAAAAQEDAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAkAAAANAAAAAQUKBQABAAAAAAAAAAAABQAAAAAABAAAAAAAAAABAwUHAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAAAACwAAABAAAABAAAAAAQYAAAAAAAAAAAAAAAABBAAAAAQAAAAC"
            "AAAAAgAAAAMAAAA/AAAAJQAAAAEANO/NqwAAADkAAAAEAAAACQAAAAABeFY0EgEBATkwAAAAAQ=="
        },
        {false, false,
            "NVNQQRgAAAABAAADAAAAAAABAAAAAAAAAAAAgb8AAAAAAAAAAAAAAAAAAAAAQAAAAAgAAAADAAAAAAAAAN+bVxPgrGgk776t3gAA"
            "AQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACQAAAA0AAAABBQoFAAEAAAAAAAAA"
            "AAAFAAAAAAAEAAAAAAAAAAEDBQcAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAIAAAALAAAAEAAAAEAAAAABBgAAAAAAAAAAAAAAAAAANO/NqwAAADkAAAAEAAAACQAAAAABeFY0EgEBATkwAAAAAQ=="
        },
        {false, true,
            "NVNQQRgAAAABAAADAAAAAAABAAAAAAAAAAAAgb8AAAAAAAAAAAAAAAAAAAAAQAAAAAgAAAADAAAAAAAAAN+bVxPgrGgk776t3gAA"
            "AQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACQAAAA0AAAABBQoFAAEAAAAAAAAA"
            "AAAFAAAAAAAEAAAAAAAAAAEDBQcAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
            "AAIAAAALAAAAEAAAAEAAAAABBgAAAAAAAAAAAAAAAAEEAAAABAAAAAIAAAACAAAAAwAAAD8AAAAlAAAAAQA0782rAAAAOQAAAAQA"
            "AAAJAAAAAAF4VjQSAQEBOTAAAAAB"
        },
    }};
    for (const auto& fixture : canonicalMain24) {
        for (const bool preserve : {false, true}) {
            for (const bool layer : {false, true}) {
                if (!fixture.pixel && layer) continue;
                auto bytes = DecodeBase64(fixture.encoded);
                bytes.back() = static_cast<std::uint8_t>(preserve);
                if (fixture.pixel) bytes[258] = static_cast<std::uint8_t>(layer);
                const auto replay = serializer.Deserialize(EncodeBase64(bytes));
                const auto& request = replay.request;
                Require(request.context.pixel.has_value() == fixture.pixel && request.context.vertex.has_value());
                Require(!fixture.pixel || (request.context.pixel->layerExported == layer && !request.context.pixel->ditheredAlphaToCoverage && request.context.pixel->reversedBlend == 0u));
                Require(request.graphics.has_value() && request.graphics->tessellation.has_value() == fixture.tessellation);
                Require(!fixture.tessellation || (request.graphics->tessellation->patchesPerGroup == 63u && request.graphics->tessellation->primitiveGroupSize == 37u && request.graphics->tessellation->breakAtInstance));
                Require(request.graphics->draw.indexAddress == 0xabcdef3400u && request.graphics->draw.indexCount == 57u && request.graphics->draw.indexElementBytes == 4u && request.graphics->draw.instanceCount == 9u);
                Require(request.target.float16DenormPreserve == preserve);
                auto main38 = bytes;
                main38[4] = 38u;
                InsertMeshBarycentricFlag(main38);
                if (fixture.pixel) main38.insert(main38.begin() + 259u, {0u, 0u});
                if (fixture.pixel) InsertPixelDefaultsAfterFrontFace(main38, false, false);
                auto upgraded = main38;
                upgraded[4] = 56u;
                if (fixture.pixel) {
                    const auto tail = PixelTailDefaults(true, true);
                    upgraded.insert(upgraded.begin() + 317u, tail.begin(), tail.end());
                }
                if (fixture.tessellation) upgraded.insert(upgraded.end() - 35u, 1u, 0u);
                main38.insert(main38.end(), sizeof(std::uint64_t) + 1u + 5u + 1u, 0u);
                AppendVertexTail(upgraded);
                upgraded.push_back(0u);
                upgraded.push_back(0u);
                upgraded.insert(upgraded.end(), {0u, 0x10u, 0u, 0u});
                upgraded.push_back(0u);
                upgraded.push_back(1u);
                upgraded.push_back(0u);
                upgraded.push_back(0u);
                upgraded.push_back(0u);
                upgraded.push_back(0u);
                Require(SerializeVersion56(request) == EncodeBase64(upgraded));
                const auto replay38 = serializer.Deserialize(EncodeBase64(main38));
                Require(replay38.request.graphics.has_value() && replay38.request.graphics->tessellation.has_value() == fixture.tessellation);
                Require(!fixture.tessellation || (!replay38.request.graphics->tessellation->mergedHull && replay38.request.graphics->tessellation->primitiveGroupSize == 37u && replay38.request.graphics->tessellation->breakAtInstance));
                Require(replay38.request.graphics->draw.indexAddress == 0xabcdef3400u && replay38.request.graphics->draw.indexCount == 57u && replay38.request.graphics->draw.indexElementBytes == 4u && replay38.request.graphics->draw.instanceCount == 9u);
                Require(replay38.request.target.float16DenormPreserve == preserve);
                Require(SerializeVersion56(replay38.request) == EncodeBase64(upgraded));
                if (fixture.tessellation) {
                    for (const bool merged : {false, true}) {
                        auto pointed = request;
                        pointed.graphics->tessellation->mergedHull = merged;
                        pointed.context.vertex->pointList = true;
                        pointed.context.vertex->pointSize = 3.0f;
                        pointed.context.vertex->pointSizeMin = 1.0f;
                        pointed.context.vertex->pointSizeMax = 8.0f;
                        const auto version56 = DecodeBase64(SerializeVersion56(pointed));
                        Require(version56.size() > 21u && version56[4] == 56u);
                        auto version55 = version56;
                        version55[4] = 55u;
                        Require(version55.size() > 21u && version55[4] == 55u && version55[version55.size() - 1u] == 0u && version55[version55.size() - 2u] == 0u && version55[version55.size() - 3u] == 0u && version55[version55.size() - 4u] == 0u);
                        const auto replay55 = serializer.Deserialize(EncodeBase64(version55));
                        Require(replay55.request.graphics->tessellation->mergedHull == merged && replay55.request.context.vertex->pointList && replay55.request.context.vertex->pointSize == 3.0f && replay55.request.context.vertex->pointSizeMin == 1.0f && replay55.request.context.vertex->pointSizeMax == 8.0f);
                        auto version54 = version55;
                        if (fixture.pixel) EraseTargetMergeVersion55Fields(version54, 333);
                        version54[4] = 54u;
                        const auto replay54 = serializer.Deserialize(EncodeBase64(version54));
                        Require(SerializeVersion56(replay54.request) == EncodeBase64(version56));
                        auto version53 = version54;
                        version53.resize(version53.size() - 2u);
                        version53[4] = 53u;
                        const auto replay53 = serializer.Deserialize(EncodeBase64(version53));
                        Require(replay53.request.graphics->tessellation->mergedHull == merged && replay53.request.context.vertex->pointList && !replay53.request.target.float16WidenNans && !replay53.request.target.float16NarrowNans);
                        Require(SerializeVersion56(replay53.request) == EncodeBase64(version56));
                        auto version52 = version53;
                        version52.pop_back();
                        version52[4] = 52u;
                        auto version51 = version52;
                        version51.pop_back();
                        version51[4] = 51u;
                        const auto replay51 = serializer.Deserialize(EncodeBase64(version51));
                        Require(SerializeVersion56(replay51.request) == EncodeBase64(version56));
                        auto version48 = version51;
                        version48.pop_back();
                        version48[4] = 48u;
                        auto version46 = version48;
                        version46.pop_back();
                        version46[4] = 46u;
                        const auto replay46 = serializer.Deserialize(EncodeBase64(version46));
                        Require(SerializeVersion56(replay46.request) == EncodeBase64(version56));
                        auto version45 = version55;
                        version45.resize(version45.size() - 6u);
                        if (fixture.pixel) EraseDefaultTargetMerge(version45, 333);
                        version45[4] = 45u;
                        auto version44 = version45;
                        version44.resize(version44.size() - 4u);
                        version44.pop_back();
                        version44[4] = 44u;
                        auto version43 = version44;
                        version43.pop_back();
                        version43[4] = 43u;
                        const auto replay43 = serializer.Deserialize(EncodeBase64(version43));
                        Require(SerializeVersion56(replay43.request) == EncodeBase64(version56));
                        Require(replay43.request.graphics->tessellation->mergedHull == merged && replay43.request.context.vertex->pointList && replay43.request.context.vertex->pointSize == 3.0f && replay43.request.context.vertex->pointSizeMin == 1.0f && replay43.request.context.vertex->pointSizeMax == 8.0f);
                        auto version42 = version43;
                        version42.resize(version42.size() - 13u);
                        version42[4] = 42u;
                        const auto replay42 = serializer.Deserialize(EncodeBase64(version42));
                        Require(replay42.request.graphics->tessellation->mergedHull == merged && !replay42.request.context.vertex->pointList && replay42.request.context.vertex->pointSize == 1.0f && replay42.request.context.vertex->pointSizeMin == 0.0f && replay42.request.context.vertex->pointSizeMax == 0.0f);
                        auto version41 = version42;
                        if (fixture.pixel) version41.erase(version41.begin() + 317u, version41.begin() + 333u);
                        version41[4] = 41u;
                        const auto replay41 = serializer.Deserialize(EncodeBase64(version41));
                        Require(replay41.request.graphics->tessellation->mergedHull == merged && !replay41.request.context.vertex->pointList && replay41.request.context.vertex->pointSize == 1.0f && replay41.request.context.vertex->pointSizeMin == 0.0f && replay41.request.context.vertex->pointSizeMax == 0.0f);
                        auto version39 = version41;
                        version39.pop_back();
                        version39[4] = 39u;
                        const auto replay39 = serializer.Deserialize(EncodeBase64(version39));
                        Require(replay39.request.graphics->tessellation->mergedHull == merged && !replay39.request.context.vertex->pointList && replay39.request.context.vertex->pointSize == 1.0f && replay39.request.context.vertex->pointSizeMin == 0.0f && replay39.request.context.vertex->pointSizeMax == 0.0f);
                    }
                }
                for (const bool dither : {false, true}) {
                    if (!fixture.pixel && dither) continue;
                    auto main25 = bytes;
                    main25[4] = 25u;
                    if (fixture.pixel) main25.insert(main25.begin() + 259u, static_cast<std::uint8_t>(dither));
                    const auto replay25 = serializer.Deserialize(EncodeBase64(main25));
                    Require(!fixture.pixel || (replay25.request.context.pixel->layerExported == layer && replay25.request.context.pixel->ditheredAlphaToCoverage == dither && replay25.request.context.pixel->reversedBlend == 0u));
                    Require(replay25.request.target.float16DenormPreserve == preserve && (!fixture.tessellation || replay25.request.graphics->tessellation->primitiveGroupSize == 37u));
                    main25[4] = 56u;
                    InsertMeshBarycentricFlag(main25);
                    if (fixture.pixel) {
                        main25.insert(main25.begin() + 260u, 0u);
                        InsertPixelDefaultsAfterFrontFace(main25);
                    }
                    if (fixture.tessellation) main25.insert(main25.end() - 35u, 1u, 0u);
                    AppendVertexTail(main25);
                    main25.push_back(0u);
                    main25.push_back(0u);
                    main25.insert(main25.end(), {0u, 0x10u, 0u, 0u});
                    main25.push_back(0u);
                    main25.push_back(1u);
                    main25.push_back(0u);
                    main25.push_back(0u);
                    main25.push_back(0u);
                    main25.push_back(0u);
                    Require(SerializeVersion56(replay25.request) == EncodeBase64(main25));
                }
            }
        }
    }

    ShaderRecompiler::RecompileRequest request{};
    for (const bool preserve : {false, true}) {
        request.target.float16DenormPreserve = preserve;
        request.target.float32FlushToZero = !preserve;
        request.target.float32DenormPreserve = preserve;
        request.target.largePixelFunctionLdsBuffer = !preserve;
        request.target.pixelFunctionStorageDwords = preserve ? 2048u : 4096u;
        const auto encoded = SerializeVersion56(request);
        const auto replay = serializer.Deserialize(encoded);
        Require(replay.request.target.float16DenormPreserve == preserve && replay.request.target.float32FlushToZero == !preserve && replay.request.target.float32DenormPreserve == preserve && replay.request.target.largePixelFunctionLdsBuffer == !preserve && replay.request.target.pixelFunctionStorageDwords == request.target.pixelFunctionStorageDwords);
        auto bytes = DecodeBase64(encoded);
        Require(bytes.size() >= 8u && bytes[4] == 56u && bytes[5] == 0u && bytes[6] == 0u && bytes[7] == 0u);
        auto version40 = bytes;
        version40.pop_back();
        version40.pop_back();
        version40.pop_back();
        version40.pop_back();
        version40.resize(version40.size() - sizeof(std::uint32_t));
        version40.pop_back();
        version40.pop_back();
        version40.pop_back();
        version40.pop_back();
        version40.pop_back();
        version40[4] = 40u;
        const auto replay40 = serializer.Deserialize(EncodeBase64(version40));
        Require(!replay40.request.target.float32DenormPreserve && replay40.request.target.float32FlushToZero == !preserve);
        for (const std::uint8_t unwritten : {58u, 59u, 60u, 61u, 70u, 71u, 72u, 73u, 75u, 76u, 77u, 78u, 79u, 80u, 81u, 84u, 91u, 94u, 109u, 110u, 111u}) {
            auto future = bytes;
            future[4] = unwritten;
            bool futureRejected = false;
            try {
                static_cast<void>(serializer.Deserialize(EncodeBase64(future)));
            } catch (const std::runtime_error& error) {
                futureRejected = std::string_view(error.what()) == "unsupported recompile request serialization version";
            }
            Require(futureRejected);
        }
        bytes.pop_back();
        bool rejected = false;
        try {
            static_cast<void>(serializer.Deserialize(EncodeBase64(bytes)));
        } catch (const std::runtime_error& error) {
            rejected = std::string_view(error.what()) == "RequestSerializer: truncated data";
        }
        Require(rejected);
    }

    {
        ShaderRecompiler::RecompileRequest compute{};
        compute.shader.stage = ShaderRecompiler::ShaderStage::Compute;
        compute.context.waveSize = 64;
        compute.context.compute = ShaderRecompiler::ShaderComputeStageInfo{};
        compute.context.compute->scratchDwords = 24u;
        compute.context.compute->granulatedVgprCount = 13u;
        compute.context.compute->sharedVgprBlocks = 2u;
        const auto encoded = serializer.Serialize(compute);
        const auto replay = serializer.Deserialize(encoded);
        Require(replay.request.context.compute.has_value() && replay.request.context.compute->granulatedVgprCount == 13u && replay.request.context.compute->sharedVgprBlocks == 2u);
        auto version55 = DecodeBase64(SerializeVersion56(compute));
        Require(version55.size() > 16u && version55[4] == 56u);
        version55.resize(version55.size() - 2u * sizeof(std::uint32_t));
        version55[4] = 55u;
        const auto replay55 = serializer.Deserialize(EncodeBase64(version55));
        Require(replay55.request.context.compute.has_value() && replay55.request.context.compute->scratchDwords == 24u && replay55.request.context.compute->granulatedVgprCount == 0u && replay55.request.context.compute->sharedVgprBlocks == 0u);
    }

    ShaderRecompiler::ShaderPixelStageInfo pixel{};
    pixel.iteratesSamples = true;
    pixel.positionLocation = ShaderRecompiler::PixelPositionLocation::UpperLeft;
    pixel.sampleLocations = {0xa5u, 0x5au, 0xc3u, 0x3cu};
    pixel.sampleLocations.back() = 0x77u;
    request.context.pixel = pixel;
    const auto pixelEncoded = SerializeVersion56(request);
    const auto pixelReplay = serializer.Deserialize(pixelEncoded);
    Require(pixelReplay.request.context.pixel.has_value() && pixelReplay.request.context.pixel->iteratesSamples && pixelReplay.request.context.pixel->positionLocation == ShaderRecompiler::PixelPositionLocation::UpperLeft && pixelReplay.request.context.pixel->sampleLocations == pixel.sampleLocations);
    auto pixelBytes = DecodeBase64(pixelEncoded);
    const auto marker = std::search(pixelBytes.begin(), pixelBytes.end(), pixel.sampleLocations.begin(), pixel.sampleLocations.begin() + 4);
    Require(marker != pixelBytes.end() && marker - pixelBytes.begin() >= 2 && *(marker - 1) == 3u && *(marker - 2) == 1u);
    *(marker - 1) = 4u;
    bool locationRejected = false;
    try {
        static_cast<void>(serializer.Deserialize(EncodeBase64(pixelBytes)));
    } catch (const std::runtime_error& error) {
        locationRejected = std::string_view(error.what()) == "RequestSerializer: invalid PixelPositionLocation value";
    }
    Require(locationRejected);
    pixel.sampleOrder = {0x76543210u, 0x01234567u, 0x10325476u, 0x67452301u};
    request.context.pixel = pixel;
    const auto orderEncoded = SerializeVersion56(request);
    Require(serializer.Deserialize(orderEncoded).request.context.pixel->sampleOrder == pixel.sampleOrder);
    auto version42 = DecodeBase64(orderEncoded);
    const auto orderOffset = std::search(version42.begin(), version42.end(), pixel.sampleLocations.begin(), pixel.sampleLocations.end()) - version42.begin() + static_cast<std::ptrdiff_t>(pixel.sampleLocations.size() + 1u);
    Require(version42.end() - version42.begin() > orderOffset + static_cast<std::ptrdiff_t>(sizeof(pixel.sampleOrder)) && version42[static_cast<std::size_t>(orderOffset)] == 0x10u);
    EraseDefaultTargetMerge(version42, orderOffset + static_cast<std::ptrdiff_t>(sizeof(pixel.sampleOrder)));
    version42.pop_back();
    version42.pop_back();
    version42.pop_back();
    version42.pop_back();
    version42.resize(version42.size() - 4u);
    version42.pop_back();
    version42.pop_back();
    version42.pop_back();
    version42.pop_back();
    version42[4] = 42u;
    const auto replay42 = serializer.Deserialize(EncodeBase64(version42));
    Require(replay42.request.context.pixel.has_value() && replay42.request.context.pixel->sampleOrder == pixel.sampleOrder && replay42.request.context.pixel->targetMerges.empty());
    auto upgraded42 = replay42.request;
    upgraded42.target = request.target;
    Require(SerializeVersion56(upgraded42) == orderEncoded);
    auto version41 = version42;
    version41.erase(version41.begin() + orderOffset, version41.begin() + orderOffset + static_cast<std::ptrdiff_t>(sizeof(pixel.sampleOrder)));
    version41[4] = 41u;
    const auto replay41 = serializer.Deserialize(EncodeBase64(version41));
    Require(replay41.request.context.pixel.has_value() && replay41.request.context.pixel->sampleLocations == pixel.sampleLocations && replay41.request.context.pixel->sampleOrder == std::array<std::uint32_t, 4>{});
    pixel.sampleOrder = {};
    request.context.pixel = pixel;
    for (const bool spanned : {false, true}) {
        request.target.spannedWaves = spanned;
        Require(serializer.Deserialize(SerializeVersion56(request)).request.target.spannedWaves == spanned);
        request.target.float32FlushToZero = true;
        auto version35 = DecodeBase64(SerializeVersion56(request));
        version35.pop_back();
        version35.pop_back();
        version35.pop_back();
        version35.pop_back();
        version35.resize(version35.size() - sizeof(std::uint32_t));
        version35.pop_back();
        version35.pop_back();
        version35.pop_back();
        const auto stencilOperationValue = std::search(version35.begin(), version35.end(), pixel.sampleLocations.begin(), pixel.sampleLocations.begin() + 4) + pixel.sampleLocations.size();
        const auto pixelTail = static_cast<std::ptrdiff_t>(1u + sizeof(pixel.sampleOrder));
        Require(version35.end() - stencilOperationValue > pixelTail && std::all_of(stencilOperationValue, stencilOperationValue + pixelTail, [](std::uint8_t value) { return value == 0u; }));
        EraseDefaultTargetMerge(version35, stencilOperationValue - version35.begin() + pixelTail);
        version35.erase(stencilOperationValue, stencilOperationValue + pixelTail);
        version35[4] = 35u;
        version35.pop_back();
        version35.pop_back();
        version35.pop_back();
        const auto replay35 = serializer.Deserialize(EncodeBase64(version35));
        Require(replay35.request.target.spannedWaves == spanned && !replay35.request.target.float32FlushToZero);
        request.target.spannedAnySubgroup = spanned;
        request.target.windowSelects = !spanned;
        request.target.splitWaveGroups = spanned;
        const auto version68 = DecodeBase64(serializer.Serialize(request));
        Require(version68[4] == 68u && version68.back() == (spanned ? 1u : 0u));
        const auto replay68 = serializer.Deserialize(EncodeBase64(version68));
        Require(replay68.request.target.spannedAnySubgroup == spanned && replay68.request.target.windowSelects == !spanned && replay68.request.target.splitWaveGroups == spanned);
        const auto version67 = Version67Bytes(version68);
        const auto replay67 = serializer.Deserialize(EncodeBase64(version67));
        Require(replay67.request.target.spannedAnySubgroup == spanned && replay67.request.target.windowSelects == !spanned && !replay67.request.target.splitWaveGroups);
        const auto replay66 = serializer.Deserialize(EncodeBase64(Version66Bytes(version67)));
        Require(replay66.request.target.spannedAnySubgroup == spanned && !replay66.request.target.splitWaveGroups && replay66.request.target.windowSelects == !spanned);
        const auto version65 = Version65Bytes(version68);
        Require(version65[4] == 65u && version65.back() == (spanned ? 0u : 1u) && version65[version65.size() - 10u] == (spanned ? 1u : 0u));
        const auto replay65 = serializer.Deserialize(EncodeBase64(version65));
        Require(replay65.request.target.spannedAnySubgroup == spanned && replay65.request.target.windowSelects == !spanned && !replay65.request.target.splitWaveGroups);
        const auto version64 = Version64Bytes(version68);
        const auto replay64 = serializer.Deserialize(EncodeBase64(version64));
        Require(replay64.request.target.spannedAnySubgroup == spanned && !replay64.request.target.windowSelects && !replay64.request.target.splitWaveGroups);
        auto version62 = Version63Bytes(version68);
        Require(version62[4] == 63u && version62.back() == (spanned ? 1u : 0u));
        const auto replay63 = serializer.Deserialize(EncodeBase64(version62));
        Require(replay63.request.target.spannedAnySubgroup == spanned && !replay63.request.target.windowSelects && !replay63.request.target.splitWaveGroups);
        version62[4] = 62u;
        const auto replay62 = serializer.Deserialize(EncodeBase64(version62));
        Require(replay62.request.target.spannedAnySubgroup == spanned && !replay62.request.target.windowSelects);
        request.target.windowSelects = false;
        request.target.splitWaveGroups = false;
        auto version57 = version62;
        version57[4] = 57u;
        version57.pop_back();
        const auto replay57 = serializer.Deserialize(EncodeBase64(version57));
        Require(replay57.request.target.float32FlushToZero && !replay57.request.target.spannedAnySubgroup);
        const auto replay56 = serializer.Deserialize(SerializeVersion56(request));
        Require(replay56.request.target.float32FlushToZero && !replay56.request.target.spannedAnySubgroup);
        request.target.spannedAnySubgroup = false;
    }
    ShaderRecompiler::RecompileRequest pointRequest{};
    pointRequest.context.vertex = ShaderRecompiler::ShaderVertexStageInfo{};
    pointRequest.context.vertex->paClVsOutCntl = 0x01210000u;
    pointRequest.context.vertex->pointList = true;
    pointRequest.context.vertex->pointSize = 4.0f;
    pointRequest.context.vertex->pointSizeMin = 0.5f;
    pointRequest.context.vertex->pointSizeMax = 8.0f;
    const auto pointEncoded = SerializeVersion56(pointRequest);
    const auto pointReplay = serializer.Deserialize(pointEncoded);
    Require(pointReplay.request.context.vertex.has_value() && pointReplay.request.context.vertex->paClVsOutCntl == 0x01210000u && pointReplay.request.context.vertex->pointList);
    Require(pointReplay.request.context.vertex->pointSize == 4.0f && pointReplay.request.context.vertex->pointSizeMin == 0.5f && pointReplay.request.context.vertex->pointSizeMax == 8.0f);
    Require(SerializeVersion56(pointReplay.request) == pointEncoded);
    auto pointBytes = DecodeBase64(pointEncoded);
    pointBytes.pop_back();
    pointBytes.pop_back();
    pointBytes.pop_back();
    bool pointRejected = false;
    try {
        static_cast<void>(serializer.Deserialize(EncodeBase64(pointBytes)));
    } catch (const std::runtime_error& error) {
        pointRejected = std::string_view(error.what()) == "RequestSerializer: truncated data";
    }
    Require(pointRejected);

    pointRequest.target.depthRangeRemap = true;
    pointRequest.target.float32FlushToZero = true;
    pointRequest.context.vertex->depthRemapMode = 2u;
    const auto remappedPoint = serializer.Deserialize(SerializeVersion56(pointRequest));
    Require(remappedPoint.request.target.depthRangeRemap && remappedPoint.request.context.vertex->depthRemapMode == 2u);
    Require(SerializeVersion56(remappedPoint.request) == SerializeVersion56(pointRequest));

    for (const bool spanned : {false, true}) {
        for (const std::uint8_t version : {32u, 33u, 34u, 35u, 36u, 37u, 38u}) {
            pointRequest.target.spannedWaves = spanned;
            auto legacy = DecodeBase64(SerializeVersion56(pointRequest));
            legacy.resize(legacy.size() - (version >= 36u ? 26u : version >= 35u ? 27u : 32u));
            legacy[4] = version;
            const auto replayLegacy = serializer.Deserialize(EncodeBase64(legacy));
            Require(replayLegacy.request.target.spannedWaves == spanned);
            Require(replayLegacy.request.target.float32FlushToZero == (version >= 36u));
            Require(replayLegacy.request.target.depthRangeRemap == (version >= 35u));
            Require(replayLegacy.request.context.vertex.has_value());
            Require(replayLegacy.request.context.vertex->depthRemapMode == (version >= 35u ? 2u : 0u));
            Require(replayLegacy.request.context.vertex->paClVsOutCntl == pointRequest.context.vertex->paClVsOutCntl);
            Require(!replayLegacy.request.context.vertex->pointList && replayLegacy.request.context.vertex->pointSize == 1.0f);
            Require(replayLegacy.request.context.vertex->pointSizeMin == 0.0f && replayLegacy.request.context.vertex->pointSizeMax == 0.0f);
            const auto upgradedLegacy = DecodeBase64(SerializeVersion56(replayLegacy.request));
            Require(upgradedLegacy[4] == 56u && upgradedLegacy.size() == legacy.size() + (version >= 36u ? 26u : version >= 35u ? 27u : 32u));
        }
    }

    pixel.sampleOrder = {0x76543210u, 0x01234567u, 0x10325476u, 0x67452301u};
    pointRequest.context.pixel = pixel;
    const auto sampledPoint = serializer.Deserialize(SerializeVersion56(pointRequest));
    Require(sampledPoint.request.context.vertex->pointList && sampledPoint.request.context.pixel->sampleOrder == pixel.sampleOrder);
    auto legacy43 = DecodeBase64(SerializeVersion56(pointRequest));
    const auto mergeOffset = std::search(legacy43.begin(), legacy43.end(), pixel.sampleLocations.begin(), pixel.sampleLocations.end()) - legacy43.begin() + static_cast<std::ptrdiff_t>(pixel.sampleLocations.size() + 1u + sizeof(pixel.sampleOrder));
    EraseDefaultTargetMerge(legacy43, mergeOffset);
    legacy43.pop_back();
    legacy43.pop_back();
    legacy43.pop_back();
    legacy43.pop_back();
    legacy43.resize(legacy43.size() - 4u);
    legacy43.pop_back();
    legacy43.pop_back();
    legacy43.pop_back();
    legacy43.pop_back();
    legacy43[4] = 43u;
    const auto pointReplay43 = serializer.Deserialize(EncodeBase64(legacy43));
    Require(pointReplay43.request.context.pixel->sampleOrder == pixel.sampleOrder && pointReplay43.request.context.vertex->pointList && pointReplay43.request.context.vertex->pointSize == 4.0f);
    Require(SerializeVersion56(pointReplay43.request) == SerializeVersion56(pointRequest));
    auto legacy42 = legacy43;
    legacy42.resize(legacy42.size() - 13u);
    legacy42[4] = 42u;
    const auto pointReplay42 = serializer.Deserialize(EncodeBase64(legacy42));
    Require(pointReplay42.request.context.pixel->sampleOrder == pixel.sampleOrder && !pointReplay42.request.context.vertex->pointList && pointReplay42.request.context.vertex->pointSize == 1.0f);
    pixel.sampleOrder = {};
    pointRequest.context.pixel = pixel;
    auto legacy34 = DecodeBase64(SerializeVersion56(pointRequest));
    legacy34.resize(legacy34.size() - 32u);
    const auto stencil34 = std::search(legacy34.begin(), legacy34.end(), pixel.sampleLocations.begin(), pixel.sampleLocations.begin() + 4) + pixel.sampleLocations.size();
    const auto legacyPixelTail = static_cast<std::ptrdiff_t>(1u + sizeof(pixel.sampleOrder));
    Require(legacy34.end() - stencil34 > legacyPixelTail && std::all_of(stencil34, stencil34 + legacyPixelTail, [](std::uint8_t value) { return value == 0u; }));
    EraseDefaultTargetMerge(legacy34, stencil34 - legacy34.begin() + legacyPixelTail);
    legacy34.erase(stencil34, stencil34 + legacyPixelTail);
    legacy34[4] = 34u;
    const auto replay34 = serializer.Deserialize(EncodeBase64(legacy34));
    Require(replay34.request.context.pixel.has_value() && replay34.request.context.pixel->iteratesSamples && replay34.request.context.pixel->positionLocation == pixel.positionLocation && replay34.request.context.pixel->sampleLocations == pixel.sampleLocations);
    Require(replay34.request.context.vertex.has_value() && !replay34.request.context.vertex->pointList && replay34.request.context.vertex->pointSize == 1.0f);

    for (const bool fused : {false, true}) {
        request.target.fusedExactArithmetic = fused;
        request.target.largePixelFunctionLdsBuffer = false;
        auto bytes = DecodeBase64(SerializeVersion56(request));
        Require(serializer.Deserialize(EncodeBase64(bytes)).request.target.fusedExactArithmetic == fused && bytes[bytes.size() - 12u] == (fused ? 1u : 0u) && bytes[bytes.size() - 11u] == 0u);
        bytes.pop_back();
        bytes.pop_back();
        bytes.pop_back();
        bytes.pop_back();
        bytes.pop_back();
        bytes.pop_back();
        const auto fusedMerge = std::search(bytes.begin(), bytes.end(), pixel.sampleLocations.begin(), pixel.sampleLocations.end()) - bytes.begin() + static_cast<std::ptrdiff_t>(pixel.sampleLocations.size() + 1u + sizeof(pixel.sampleOrder));
        EraseDefaultTargetMerge(bytes, fusedMerge);
        bytes.resize(bytes.size() - 4u);
        bytes.pop_back();
        bytes[4] = 44u;
        Require(serializer.Deserialize(EncodeBase64(bytes)).request.target.fusedExactArithmetic == fused);
        bytes[4] = 43u;
        bytes.pop_back();
        Require(!serializer.Deserialize(EncodeBase64(bytes)).request.target.fusedExactArithmetic);
    }

    Require(request.context.pixel.has_value());
    request.context.pixel->ditheredAlphaToCoverage = true;
    request.context.pixel->ditheredAlphaSamples = 2u;
    auto twoSample = DecodeBase64(SerializeVersion56(request));
    const auto twoReplay = serializer.Deserialize(EncodeBase64(twoSample));
    Require(twoReplay.request.context.pixel->ditheredAlphaToCoverage && twoReplay.request.context.pixel->ditheredAlphaSamples == 2u);
    request.context.pixel->ditheredAlphaSamples = 8u;
    const auto eightSample = DecodeBase64(SerializeVersion56(request));
    const auto eightReplay = serializer.Deserialize(EncodeBase64(eightSample));
    Require(eightReplay.request.context.pixel->ditheredAlphaToCoverage && eightReplay.request.context.pixel->ditheredAlphaSamples == 8u);
    Require(twoSample.size() == eightSample.size());
    std::size_t ditherByte = 0u;
    std::size_t differences = 0u;
    for (std::size_t index = 0; index < twoSample.size(); ++index) {
        if (twoSample[index] == eightSample[index]) continue;
        ditherByte = index;
        ++differences;
    }
    Require(differences == 1u && twoSample[ditherByte] == 2u && eightSample[ditherByte] == 1u);
    const auto rejectsDither = [&](std::vector<std::uint8_t> bytes) {
        try {
            static_cast<void>(serializer.Deserialize(EncodeBase64(bytes)));
        } catch (const std::runtime_error& error) {
            return std::string_view(error.what()) == "RequestSerializer: invalid alpha-to-coverage dither value";
        }
        return false;
    };
    auto version46Dither = twoSample;
    version46Dither.pop_back();
    const auto ditherMerge = std::search(version46Dither.begin(), version46Dither.end(), pixel.sampleLocations.begin(), pixel.sampleLocations.end()) - version46Dither.begin() + static_cast<std::ptrdiff_t>(pixel.sampleLocations.size() + 1u + sizeof(pixel.sampleOrder));
    Require(static_cast<std::size_t>(ditherMerge) > ditherByte);
    EraseTargetMergeVersion55Fields(version46Dither, ditherMerge);
    version46Dither.pop_back();
    version46Dither.pop_back();
    version46Dither.pop_back();
    version46Dither.pop_back();
    version46Dither.pop_back();
    version46Dither[4] = 46u;
    Require(rejectsDither(version46Dither));
    version46Dither[ditherByte] = 1u;
    Require(serializer.Deserialize(EncodeBase64(version46Dither)).request.context.pixel->ditheredAlphaSamples == 8u);
    auto unknownDither = twoSample;
    unknownDither[ditherByte] = 3u;
    Require(rejectsDither(unknownDither));

    ShaderRecompiler::RecompileRequest domain{};
    domain.shader.stage = ShaderRecompiler::ShaderStage::TessellationEvaluation;
    for (const bool subgroups : {false, true}) {
        domain.target.tessellationEvaluationSubgroups = subgroups;
        const auto encoded = SerializeVersion56(domain);
        auto bytes = DecodeBase64(encoded);
        Require(bytes.size() > 11u && bytes[4] == 56u && bytes[bytes.size() - 1u] == 0u && bytes[bytes.size() - 2u] == 0u && bytes[bytes.size() - 3u] == 0u && bytes[bytes.size() - 4u] == 0u && bytes[bytes.size() - 5u] == (subgroups ? 1u : 0u));
        Require(serializer.Deserialize(encoded).request.target.tessellationEvaluationSubgroups == subgroups);
        bytes.resize(bytes.size() - 2u);
        bytes.pop_back();
        bytes[4] = 52u;
        Require(serializer.Deserialize(EncodeBase64(bytes)).request.target.tessellationEvaluationSubgroups == subgroups);
        bytes.pop_back();
        bytes[4] = 51u;
        Require(serializer.Deserialize(EncodeBase64(bytes)).request.target.tessellationEvaluationSubgroups == subgroups);
        bytes.pop_back();
        bool truncatedRejected = false;
        try {
            static_cast<void>(serializer.Deserialize(EncodeBase64(bytes)));
        } catch (const std::runtime_error& error) {
            truncatedRejected = std::string_view(error.what()) == "RequestSerializer: truncated data";
        }
        Require(truncatedRejected);
        bytes[4] = 49u;
        const auto replay49 = serializer.Deserialize(EncodeBase64(bytes));
        Require(replay49.request.shader.stage == ShaderRecompiler::ShaderStage::TessellationEvaluation && replay49.request.target.tessellationEvaluationSubgroups);
        auto upgraded = bytes;
        upgraded[4] = 56u;
        upgraded.push_back(1u);
        upgraded.push_back(0u);
        upgraded.push_back(0u);
        upgraded.push_back(0u);
        upgraded.push_back(0u);
        Require(SerializeVersion56(replay49.request) == EncodeBase64(upgraded));
        for (auto skipped : {bytes, upgraded}) {
            skipped[4] = 50u;
            bool skippedRejected = false;
            try {
                static_cast<void>(serializer.Deserialize(EncodeBase64(skipped)));
            } catch (const std::runtime_error& error) {
                skippedRejected = std::string_view(error.what()) == "unsupported recompile request serialization version";
            }
            Require(skippedRejected);
        }
    }
    std::string hostFirstEncoded[2];
    for (const bool hostFirst : {false, true}) {
        request.target.hostInterpolationFirst = hostFirst;
        hostFirstEncoded[hostFirst] = SerializeVersion56(request);
        const auto replay = serializer.Deserialize(hostFirstEncoded[hostFirst]);
        Require(replay.request.target.hostInterpolationFirst == hostFirst && SerializeVersion56(replay.request) == hostFirstEncoded[hostFirst]);
        auto bytes = DecodeBase64(hostFirstEncoded[hostFirst]);
        Require(bytes[4] == 56u && bytes[bytes.size() - 3u] == 0u && bytes[bytes.size() - 4u] == (hostFirst ? 1u : 0u));
        EraseTargetMergeVersion55Fields(bytes, ditherMerge);
        bytes.resize(bytes.size() - 2u);
        bytes.pop_back();
        bytes[4] = 52u;
        Require(serializer.Deserialize(EncodeBase64(bytes)).request.target.hostInterpolationFirst == hostFirst);
        bytes.pop_back();
        bytes[4] = 51u;
        Require(!serializer.Deserialize(EncodeBase64(bytes)).request.target.hostInterpolationFirst);
    }
    Require(hostFirstEncoded[0] != hostFirstEncoded[1]);
    request.target.hostInterpolationFirst = false;
    for (const bool minLod : {false, true}) {
        request.target.shaderImageMinLod = minLod;
        auto bytes = DecodeBase64(SerializeVersion56(request));
        Require(serializer.Deserialize(EncodeBase64(bytes)).request.target.shaderImageMinLod == minLod && bytes[4] == 56u && bytes[bytes.size() - 3u] == (minLod ? 1u : 0u));
        EraseTargetMergeVersion55Fields(bytes, ditherMerge);
        bytes.resize(bytes.size() - 2u);
        bytes.pop_back();
        bytes[4] = 52u;
        Require(!serializer.Deserialize(EncodeBase64(bytes)).request.target.shaderImageMinLod);
    }
    request.target.shaderImageMinLod = false;
    request.target.fusedExactArithmetic = false;
    for (const bool widen : {false, true}) {
        for (const bool narrow : {false, true}) {
            request.target.float16WidenNans = widen;
            request.target.float16NarrowNans = narrow;
            const auto encoded = SerializeVersion56(request);
            const auto replay = serializer.Deserialize(encoded);
            Require(replay.request.target.float16WidenNans == widen && replay.request.target.float16NarrowNans == narrow);
            Require(SerializeVersion56(replay.request) == encoded);
            const auto bytes = DecodeBase64(encoded);
            Require(bytes[4] == 56u && bytes[bytes.size() - 2u] == (widen ? 1u : 0u) && bytes[bytes.size() - 1u] == (narrow ? 1u : 0u));
            auto version53 = bytes;
            EraseTargetMergeVersion55Fields(version53, ditherMerge);
            version53.resize(version53.size() - 2u);
            version53[4] = 53u;
            const auto replay53 = serializer.Deserialize(EncodeBase64(version53));
            Require(!replay53.request.target.float16WidenNans && !replay53.request.target.float16NarrowNans);
            auto truncated = bytes;
            truncated.pop_back();
            bool truncatedRejected = false;
            try {
                static_cast<void>(serializer.Deserialize(EncodeBase64(truncated)));
            } catch (const std::runtime_error& error) {
                truncatedRejected = std::string_view(error.what()) == "RequestSerializer: truncated data";
            }
            Require(truncatedRejected);
        }
    }
    request.target.float16WidenNans = false;
    request.target.float16NarrowNans = false;

    return 0;
}

void VerifyMeshLayerLocationField() {
    using namespace ShaderRecompiler;
    const RequestSerializer serializer;
    for (const auto [heap, gcn] : {std::pair{false, false}, std::pair{false, true}, std::pair{true, false}, std::pair{true, true}}) {
        for (const auto [atomics, coupled] : {std::pair{false, false}, std::pair{true, false}, std::pair{false, true}, std::pair{true, true}}) {
            for (const auto [barycentrics, split] : {std::pair{false, false}, std::pair{true, false}, std::pair{false, true}, std::pair{true, true}}) {
                for (const bool lifted : {false, true}) {
                    RecompileRequest request{};
                    static constexpr std::array<std::uint32_t, 6> state{1u, 2u, 3u, 4u, 5u, 6u};
                    static constexpr std::array<std::uint32_t, 2> liftedWords{7u, 9u};
                    if (split) request.context.splitState = state;
                    if (lifted) request.context.liftedOffsets = liftedWords;
                    request.target.bindlessImages = heap;
                    request.target.sharedInt64Atomics = atomics;
                    request.target.coupledF16F64Denorms = coupled;
                    request.graphics.emplace();
                    request.graphics->meshLayerLocation = 5u;
                    request.graphics->emulateBarycentrics = barycentrics;
                    if (gcn) request.gcnGuestShaders = true;
                    const auto encoded = serializer.Serialize(request);
                    Require(DecodeBase64(encoded)[4] == FieldListRequestVersion);
                    const auto replay = serializer.Deserialize(encoded);
                    Require(replay.request.graphics.has_value() && replay.request.graphics->meshLayerLocation == 5u && replay.request.graphics->emulateBarycentrics == barycentrics);
                    Require(replay.request.gcnGuestShaders == (gcn ? std::optional<bool>(true) : std::nullopt));
                    Require(replay.request.target.bindlessImages == heap && replay.request.target.sharedInt64Atomics == atomics && replay.request.target.coupledF16F64Denorms == coupled);
                    Require(std::ranges::equal(replay.splitState, request.context.splitState));
                    Require(std::ranges::equal(replay.liftedOffsets, request.context.liftedOffsets));
                    Require(serializer.Serialize(replay.request) == encoded);
                }
            }
        }
    }
    {
        RecompileRequest layered{};
        layered.graphics.emplace();
        layered.graphics->meshLayerLocation = 5u;
        const auto bytes = DecodeBase64(serializer.Serialize(layered));
        for (const std::uint8_t version : {84u, 85u, 96u}) {
            auto other = bytes;
            other[4] = version;
            bool rejected = false;
            try {
                static_cast<void>(serializer.Deserialize(EncodeBase64(other)));
            } catch (const std::runtime_error&) {
                rejected = true;
            }
            Require(rejected);
        }
    }
    RecompileRequest unset{};
    unset.graphics.emplace();
    const auto encoded = serializer.Serialize(unset);
    const auto replay = serializer.Deserialize(encoded);
    Require(DecodeBase64(encoded)[4] != FieldListRequestVersion && replay.request.graphics->meshLayerLocation == 0xffffffffu);
}

void VerifySingleSampleVersion63() {
    const ShaderRecompiler::RequestSerializer serializer;
    ShaderRecompiler::RecompileRequest request{};
    request.shader.stage = ShaderRecompiler::ShaderStage::Fragment;
    request.context.pixel.emplace();
    request.context.pixel->alphaToCoverage = true;
    request.context.pixel->ditheredAlphaToCoverage = true;
    request.target.maxImageArrayLayers = 4097u;
    request.target.fixedPushSlots = true;
    request.target.spannedAnySubgroup = true;
    std::vector<std::uint8_t> first;
    std::size_t ditherByte = 0u;
    for (const auto mode : {ShaderRecompiler::SingleSampleDither::E701, ShaderRecompiler::SingleSampleDither::Rounded18701}) {
        request.context.pixel->ditheredAlphaSamples = 1u;
        request.context.pixel->singleSampleDither = mode;
        const auto current = DecodeBase64(serializer.Serialize(request));
        const auto bytes = Version63Bytes(current);
        Require(bytes[4] == 63u);
        const auto replay = serializer.Deserialize(EncodeBase64(bytes));
        Require(replay.request.context.pixel->singleSampleDither == mode && replay.request.context.pixel->ditheredAlphaSamples == 1u);
        Require(replay.request.target.maxImageArrayLayers == 4097u && replay.request.target.fixedPushSlots && replay.request.target.spannedAnySubgroup);
        Require(serializer.Serialize(replay.request) == EncodeBase64(current));
        for (const auto version : {53u, 54u, 55u, 56u, 57u, 62u}) {
            auto previous = bytes;
            previous[4] = version;
            bool rejected = false;
            try {
                static_cast<void>(serializer.Deserialize(EncodeBase64(previous)));
            } catch (const std::runtime_error& error) {
                rejected = std::string_view(error.what()) == "RequestSerializer: invalid alpha-to-coverage dither value";
            }
            if (!rejected) throw std::runtime_error("a legacy request did not reject a single-sample dither code");
        }
        if (first.empty()) first = bytes;
        else {
            Require(first.size() == bytes.size());
            std::size_t differences = 0u;
            for (std::size_t index = 0u; index < bytes.size(); ++index) {
                if (first[index] == bytes[index]) continue;
                ditherByte = index;
                ++differences;
            }
            Require(differences == 1u && first[ditherByte] == 3u && bytes[ditherByte] == 4u);
        }
    }
    for (const auto version : {55u, 56u, 57u, 62u}) {
        for (const auto samples : {2u, 8u}) {
            request.context.pixel->ditheredAlphaSamples = samples;
            request.context.pixel->singleSampleDither = ShaderRecompiler::SingleSampleDither::None;
            auto legacy = Version63Bytes(DecodeBase64(serializer.Serialize(request)));
            legacy[4] = version;
            if (version < 57u) legacy.resize(legacy.size() - 6u);
            else if (version < 62u) legacy.pop_back();
            const auto replay = serializer.Deserialize(EncodeBase64(legacy));
            Require(replay.request.context.pixel->ditheredAlphaSamples == samples && replay.request.context.pixel->singleSampleDither == ShaderRecompiler::SingleSampleDither::None);
            Require(replay.request.target.maxImageArrayLayers == (version >= 57u ? 4097u : 0u) && replay.request.target.fixedPushSlots == (version >= 57u) && replay.request.target.spannedAnySubgroup == (version >= 62u));
        }
    }
    for (const auto [version, dither] : {std::pair{63u, 5u}, std::pair{70u, 3u}, std::pair{75u, 3u}, std::pair{84u, 3u}, std::pair{94u, 3u}}) {
        auto invalid = first;
        invalid[4] = version;
        invalid[ditherByte] = dither;
        bool rejected = false;
        try {
            static_cast<void>(serializer.Deserialize(EncodeBase64(invalid)));
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        Require(rejected);
    }
    request.target.bindlessImages = true;
    request.context.pixel->ditheredAlphaSamples = 1u;
    request.context.pixel->singleSampleDither = ShaderRecompiler::SingleSampleDither::E701;
    const auto bindless = DecodeBase64(serializer.Serialize(request));
    const auto replay = serializer.Deserialize(EncodeBase64(bindless));
    Require(bindless[4] == 74u && replay.request.target.bindlessImages && replay.runtimeGraphicsFields == ShaderRecompiler::RuntimeGraphicsFieldsOff);
    Require(bindless.at(ditherByte) == 3u && replay.request.context.pixel->singleSampleDither == ShaderRecompiler::SingleSampleDither::E701);
    for (auto invalid : {first, bindless}) {
        invalid[ditherByte] = 5u;
        bool rejected = false;
        try {
            static_cast<void>(serializer.Deserialize(EncodeBase64(invalid)));
        } catch (const std::runtime_error& error) {
            rejected = std::string_view(error.what()) == "RequestSerializer: invalid alpha-to-coverage dither value";
        }
        Require(rejected);
    }
}

void VerifyCoherentLoopLoadBarriers() {
    const ShaderRecompiler::RequestSerializer serializer;
    ShaderRecompiler::RecompileRequest request{};
    const auto without = serializer.Serialize(request);
    Require(!serializer.Deserialize(without).request.target.coherentLoopLoadBarriers);
    request.target.coherentLoopLoadBarriers = true;
    const auto encoded = serializer.Serialize(request);
    Require(encoded != without);
    const auto replay = serializer.Deserialize(encoded);
    Require(replay.request.target.coherentLoopLoadBarriers);
    Require(serializer.Serialize(replay.request) == encoded);
}

void VerifySplitState() {
    const ShaderRecompiler::RequestSerializer serializer;
    const std::vector<std::uint32_t> state{3u, 7u, 11u};
    ShaderRecompiler::RecompileRequest request{};
    request.context.splitState = state;
    request.target.meshInlineFunctions = true;
    const auto encoded = serializer.Serialize(request);
    auto bytes = DecodeBase64(encoded);
    Require(bytes[4] == 95u && bytes[bytes.size() - 6u] == 0u && bytes[bytes.size() - 5u] == 0u && bytes[bytes.size() - 4u] == 1u && bytes[bytes.size() - 3u] == 0u && bytes[bytes.size() - 2u] == 0u && bytes.back() == 0u);
    ShaderRecompiler::RecompileRequest fourWordHeader{};
    const std::vector<std::uint32_t> version64State{3u, 7u, 11u, 13u, 17u};
    fourWordHeader.context.splitState = version64State;
    const auto version69 = Version69Bytes(DecodeBase64(serializer.Serialize(fourWordHeader)));
    const auto version68 = Version68Bytes(version69);
    const auto version67 = Version67Bytes(version68);
    const auto version66 = Version66Bytes(version67);
    const std::vector<std::uint32_t> upgraded{3u, 7u, 11u, 13u, 0u, 0u, 17u};
    for (const auto& legacy : {Version64Bytes(version68), Version65Bytes(version68), version66, version67, version68, version69}) Require(std::ranges::equal(serializer.Deserialize(EncodeBase64(legacy)).request.context.splitState, upgraded));
    fourWordHeader.gcnGuestShaders = true;
    fourWordHeader.target.bindlessImages = true;
    const auto both = serializer.Serialize(fourWordHeader);
    const auto bothReplay = serializer.Deserialize(both);
    const auto bothBytes = DecodeBase64(both);
    Require(bothBytes[bothBytes.size() - 6u] == 2u && bothReplay.request.target.bindlessImages && bothReplay.request.gcnGuestShaders == true && std::ranges::equal(bothReplay.request.context.splitState, version64State));
    const auto replay = serializer.Deserialize(encoded);
    Require(std::ranges::equal(replay.request.context.splitState, state));
    Require(replay.request.target.meshInlineFunctions);
    const auto legacy = serializer.Deserialize(EncodeBase64(Version64Bytes(Version68Bytes(Version69Bytes(bytes)))));
    Require(std::ranges::equal(legacy.request.context.splitState, state));
    Require(!legacy.request.target.meshInlineFunctions);
    Require(serializer.Serialize(replay.request) == encoded);
    for (std::size_t missing = 1u; missing <= 4u * state.size() + 14u; ++missing) {
        auto truncated = bytes;
        truncated.resize(truncated.size() - missing);
        bool rejected = false;
        try {
            static_cast<void>(serializer.Deserialize(EncodeBase64(truncated)));
        } catch (const std::runtime_error& error) {
            rejected = std::string_view(error.what()) == "RequestSerializer: truncated data";
        }
        Require(rejected);
    }
    request.target.descriptorLimits = ShaderRecompiler::DescriptorTargetLimits{1u << 20u, 1u << 19u};
    const auto limited = serializer.Serialize(request);
    Require(ShaderRecompiler::RequestSerializer::Version(limited) == 95u && serializer.Deserialize(limited).request.target.descriptorLimits.has_value() == ShaderRecompiler::PipelineSpecialization::RuntimeDescriptorFields(true));
    Require(serializer.Serialize(serializer.Deserialize(limited).request) == limited);
    request.target.sharedInt64Atomics = true;
    const auto shared = serializer.Serialize(request);
    const auto sharedReplay = serializer.Deserialize(shared);
    Require(ShaderRecompiler::RequestSerializer::Version(shared) == 95u && sharedReplay.request.target.sharedInt64Atomics && std::ranges::equal(sharedReplay.request.context.splitState, state));
    Require(!serializer.Deserialize(limited).request.target.sharedInt64Atomics && serializer.Serialize(sharedReplay.request) == shared);
    for (const bool sharedAtomics : {false, true}) {
        request.target.sharedInt64Atomics = sharedAtomics;
        request.target.coupledF16F64Denorms = true;
        const auto coupled = serializer.Serialize(request);
        const auto coupledReplay = serializer.Deserialize(coupled);
        Require(ShaderRecompiler::RequestSerializer::Version(coupled) == 95u && coupledReplay.request.target.coupledF16F64Denorms && coupledReplay.request.target.sharedInt64Atomics == sharedAtomics && std::ranges::equal(coupledReplay.request.context.splitState, state));
        Require(serializer.Serialize(coupledReplay.request) == coupled);
    }
    Require(!sharedReplay.request.target.coupledF16F64Denorms);
    bytes.resize(bytes.size() - 27u - 4u * state.size());
    bytes[4] = 63u;
    Require(serializer.Deserialize(EncodeBase64(bytes)).request.context.splitState.empty());
}

void VerifyBindlessTargetFlags() {
    const ShaderRecompiler::RequestSerializer serializer;
    for (const bool heap : {false, true}) {
        for (const bool fragmentSubgroups : {false, true}) {
            ShaderRecompiler::RecompileRequest request{};
            request.shader.stage = ShaderRecompiler::ShaderStage::Fragment;
            request.context.convertedSamples = true;
            request.target.meshInlineFunctions = true;
            request.target.bindlessImages = heap;
            request.target.bindlessFragmentSubgroups = fragmentSubgroups;
            request.graphics.emplace();
            request.graphics->emulateBarycentrics = fragmentSubgroups;
            const auto encoded = serializer.Serialize(request);
            const auto bytes = DecodeBase64(encoded);
            Require(bytes[4] == ((heap || !fragmentSubgroups) ? 74u : 68u));
            const auto replay = serializer.Deserialize(encoded);
            Require(replay.request.context.convertedSamples && replay.request.target.meshInlineFunctions);
            Require(replay.request.target.bindlessImages == heap);
            Require(replay.request.target.bindlessFragmentSubgroups == fragmentSubgroups);
            Require(replay.request.graphics.has_value() && replay.request.graphics->emulateBarycentrics == fragmentSubgroups);
            Require(serializer.Serialize(replay.request) == encoded);
        }
    }
    ShaderRecompiler::RecompileRequest mesh{};
    mesh.shader.stage = ShaderRecompiler::ShaderStage::Mesh;
    mesh.target.bindlessImages = true;
    mesh.graphics.emplace();
    mesh.graphics->mesh = ShaderRecompiler::MeshConfiguration{4u, 21u, 63u, 64u, 21u, 64u, 256u, 0u, 12u, 3u, 5u};
    const auto encoded = serializer.Serialize(mesh);
    Require(DecodeBase64(encoded)[4] == 74u);
    const auto replay = serializer.Deserialize(encoded);
    Require(replay.request.target.bindlessImages && replay.request.graphics.has_value() && replay.request.graphics->mesh.has_value() && replay.request.graphics->mesh->verticesPerPrimitive == 5u);
    Require(serializer.Serialize(replay.request) == encoded);
}

void VerifyFmaFloatField() {
    using namespace ShaderRecompiler;
    const RequestSerializer serializer;
    for (const bool half : {false, true}) {
        for (const bool single : {false, true}) {
            for (const bool heap : {false, true}) {
                RecompileRequest request{};
                request.target.fmaFloat16 = half;
                request.target.fmaFloat32 = single;
                request.target.bindlessImages = heap;
                const auto encoded = serializer.Serialize(request);
                Require((DecodeBase64(encoded)[4] == FieldListRequestVersion) == (half || single));
                const auto replay = serializer.Deserialize(encoded);
                Require(replay.request.target.fmaFloat16 == half && replay.request.target.fmaFloat32 == single && replay.request.target.bindlessImages == heap);
                Require(serializer.Serialize(replay.request) == encoded);
            }
        }
    }
}

void VerifyGcnGuestShadersOption() {
    const ShaderRecompiler::RequestSerializer serializer;
    {
        ShaderRecompiler::RecompileRequest request{};
        const auto encoded = serializer.Serialize(request);
        const auto bytes = DecodeBase64(encoded);
        Require(bytes[4] == 68u);
        const auto replay = serializer.Deserialize(encoded);
        Require(!replay.request.gcnGuestShaders.has_value());
        Require(serializer.Serialize(replay.request) == encoded);
    }
    for (const bool value : {false, true}) {
        ShaderRecompiler::RecompileRequest request{};
        request.gcnGuestShaders = value;
        const auto encoded = serializer.Serialize(request);
        const auto bytes = DecodeBase64(encoded);
        Require(bytes[4] == 69u);
        Require(bytes.back() == (value ? 2u : 1u));
        const auto replay = serializer.Deserialize(encoded);
        Require(replay.request.gcnGuestShaders == value);
        Require(serializer.Serialize(replay.request) == encoded);
        auto v68 = bytes;
        v68.pop_back();
        v68[4] = 68u;
        const auto legacy = serializer.Deserialize(EncodeBase64(v68));
        Require(!legacy.request.gcnGuestShaders.has_value());
        auto absent = bytes;
        absent.back() = 0u;
        const auto replayAbsent = serializer.Deserialize(EncodeBase64(absent));
        Require(!replayAbsent.request.gcnGuestShaders.has_value());
        Require(DecodeBase64(serializer.Serialize(replayAbsent.request))[4] == 68u);
        auto invalid = bytes;
        invalid.back() = 3u;
        bool rejected = false;
        try {
            static_cast<void>(serializer.Deserialize(EncodeBase64(invalid)));
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        Require(rejected);
    }
    {
        ShaderRecompiler::RecompileRequest request{};
        request.graphics.emplace();
        request.graphics->emulateBarycentrics = true;
        request.gcnGuestShaders = true;
        const auto encoded = serializer.Serialize(request);
        const auto bytes = DecodeBase64(encoded);
        Require(bytes[4] == 69u && bytes[bytes.size() - 2u] == 2u && bytes.back() == 1u);
        const auto replay = serializer.Deserialize(encoded);
        Require(replay.request.gcnGuestShaders == true && replay.request.graphics.has_value() && replay.request.graphics->emulateBarycentrics);
        Require(serializer.Serialize(replay.request) == encoded);
    }
}

void VerifyLiftedOffsetsWithSplitState() {
    const ShaderRecompiler::RequestSerializer serializer;
    const std::vector<std::uint32_t> lifted{0x1e8cu, 0x1ea4u};
    for (const std::vector<std::uint32_t>& state : {std::vector<std::uint32_t>{3u, 7u, 11u}, std::vector<std::uint32_t>{3u, 7u, 11u, 13u}, std::vector<std::uint32_t>{3u, 7u, 11u, 13u, 17u, 19u, 23u, 29u}}) {
        for (const bool coupled : {false, true}) {
            for (const bool sharedAtomics : {false, true}) {
                ShaderRecompiler::RecompileRequest request{};
                request.context.splitState = state;
                request.context.liftedOffsets = lifted;
                request.target.coupledF16F64Denorms = coupled;
                request.target.sharedInt64Atomics = sharedAtomics;
                const auto encoded = serializer.Serialize(request);
                Require(ShaderRecompiler::RequestSerializer::Version(encoded) == ShaderRecompiler::LiftedOffsetsRequestVersion);
                const auto replay = serializer.Deserialize(encoded);
                Require(std::ranges::equal(replay.request.context.splitState, state));
                Require(std::ranges::equal(replay.request.context.liftedOffsets, lifted));
                Require(replay.request.target.coupledF16F64Denorms == coupled && replay.request.target.sharedInt64Atomics == sharedAtomics);
                Require(serializer.Serialize(replay.request) == encoded);
                request.context.liftedOffsets = {};
                Require(ShaderRecompiler::RequestSerializer::Version(serializer.Serialize(request)) == 95u);
            }
        }
    }
}

void VerifyLiftedOffsets() {
    using namespace ShaderRecompiler;
    const RequestSerializer serializer;
    const bool writesLimits = PipelineSpecialization::RuntimeDescriptorFields(true);
    constexpr std::size_t limitBytes = 24u * sizeof(std::uint32_t) + sizeof(std::uint64_t);
    const std::vector<std::uint32_t> lifted{0x1e8cu, 0x1ea4u, 0x1fe0u};
    const std::size_t span = 8u + 4u * lifted.size();
    const DescriptorTargetLimits limits{1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u, 12u, 13u, 14u, 15u, 16u, 17u, 18u, 19u, 20u, 21u, 22u, 23u, 24u, 0x00f0e0d0c0b0a090ull};
    for (std::uint32_t options = 0u; options < 8u; ++options) {
        const bool withLimits = (options & 1u) != 0u;
        const bool sharedAtomics = (options & 2u) != 0u;
        const bool coupled = (options & 4u) != 0u;
        for (const auto [heap, fragmentSubgroups] : {std::pair{false, true}, std::pair{true, true}, std::pair{true, false}, std::pair{false, false}}) {
            for (const auto gcn : {std::optional<bool>{}, std::optional<bool>{false}, std::optional<bool>{true}}) {
                RecompileRequest request{};
                request.target.bindlessImages = heap;
                request.target.bindlessFragmentSubgroups = fragmentSubgroups;
                if (withLimits) request.target.descriptorLimits = limits;
                request.target.sharedInt64Atomics = sharedAtomics;
                request.target.coupledF16F64Denorms = coupled;
                request.gcnGuestShaders = gcn;
                const auto unlifted = serializer.Serialize(request);
                Require(RequestSerializer::Version(unlifted) != LiftedOffsetsRequestVersion);
                request.context.liftedOffsets = lifted;
                const auto encoded = serializer.Serialize(request);
                const auto bytes = DecodeBase64(encoded);
                const bool present = withLimits && writesLimits;
                const std::size_t tail = 6u + (present ? limitBytes : 0u) + span;
                const auto option = bytes.size() - tail;
                Require(bytes[4] == LiftedOffsetsRequestVersion && RequestSerializer::Version(encoded) == LiftedOffsetsRequestVersion);
                Require(bytes[option] == (!gcn.has_value() ? 0u : *gcn ? 2u : 1u) && bytes[option + 1u] == (heap ? 1u : 0u) && bytes[option + 2u] == (fragmentSubgroups ? 1u : 0u) && bytes[option + 3u] == (present ? 1u : 0u));
                Require(bytes[bytes.size() - span - 2u] == (sharedAtomics ? 1u : 0u) && bytes[bytes.size() - span - 1u] == (coupled ? 1u : 0u));
                const auto replay = serializer.Deserialize(encoded);
                Require(std::ranges::equal(replay.request.context.liftedOffsets, lifted));
                Require(replay.request.gcnGuestShaders == gcn && replay.request.target.sharedInt64Atomics == sharedAtomics && replay.request.target.coupledF16F64Denorms == coupled);
                Require(replay.request.target.bindlessImages == heap && replay.request.target.bindlessFragmentSubgroups == fragmentSubgroups);
                Require(replay.request.target.descriptorLimits.has_value() == present && (!present || *replay.request.target.descriptorLimits == limits));
                Require(serializer.Serialize(replay.request) == encoded);
                for (std::size_t missing = 1u; missing <= tail; ++missing) {
                    auto truncated = bytes;
                    truncated.resize(truncated.size() - missing);
                    bool rejected = false;
                    try {
                        static_cast<void>(serializer.Deserialize(EncodeBase64(truncated)));
                    } catch (const std::runtime_error&) {
                        rejected = true;
                    }
                    Require(rejected);
                }
                for (const std::uint8_t unwritten : {70u, 93u, 94u, 97u}) {
                    auto other = bytes;
                    other[4] = unwritten;
                    bool rejected = false;
                    try {
                        static_cast<void>(serializer.Deserialize(EncodeBase64(other)));
                    } catch (const std::runtime_error&) {
                        rejected = true;
                    }
                    Require(rejected);
                }
                if (coupled) {
                    auto denorms = bytes;
                    denorms.resize(denorms.size() - span);
                    denorms[4] = CoupledDenormsRequestVersion;
                    Require(EncodeBase64(denorms) == unlifted);
                } else if (sharedAtomics) {
                    auto shared = bytes;
                    shared.resize(shared.size() - span - 1u);
                    shared[4] = SharedInt64AtomicsRequestVersion;
                    Require(EncodeBase64(shared) == unlifted);
                } else if (present) {
                    auto described = bytes;
                    described.resize(described.size() - span - 2u);
                    described.erase(described.begin() + static_cast<std::ptrdiff_t>(option + 3u));
                    described[4] = DescriptorLimitsRequestVersion;
                    Require(EncodeBase64(described) == unlifted);
                }
                request.graphics.emplace();
                const auto native = DecodeBase64(serializer.Serialize(request));
                request.graphics->emulateBarycentrics = true;
                const auto emulatedText = serializer.Serialize(request);
                const auto emulated = DecodeBase64(emulatedText);
                Require(emulated.size() == native.size() + 1u && emulated.back() == 1u && std::equal(native.begin(), native.end(), emulated.begin()));
                const auto emulatedReplay = serializer.Deserialize(emulatedText);
                Require(emulatedReplay.request.graphics.has_value() && emulatedReplay.request.graphics->emulateBarycentrics);
                Require(std::ranges::equal(emulatedReplay.request.context.liftedOffsets, lifted) && emulatedReplay.request.gcnGuestShaders == gcn && emulatedReplay.request.target.sharedInt64Atomics == sharedAtomics && emulatedReplay.request.target.coupledF16F64Denorms == coupled);
                Require(serializer.Serialize(emulatedReplay.request) == emulatedText);
            }
        }
    }
}

void VerifyCoupledF16F64Denorms() {
    using namespace ShaderRecompiler;
    const RequestSerializer serializer;
    const bool writesLimits = PipelineSpecialization::RuntimeDescriptorFields(true);
    constexpr std::size_t limitBytes = 24u * sizeof(std::uint32_t) + sizeof(std::uint64_t);
    const DescriptorTargetLimits limits{1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u, 12u, 13u, 14u, 15u, 16u, 17u, 18u, 19u, 20u, 21u, 22u, 23u, 24u, 0x00f0e0d0c0b0a090ull};
    const auto rejects = [&](const std::vector<std::uint8_t>& bytes, std::string_view message) {
        try {
            static_cast<void>(serializer.Deserialize(EncodeBase64(bytes)));
        } catch (const std::runtime_error& error) {
            return std::string_view(error.what()) == message;
        }
        return false;
    };
    for (std::uint32_t options = 0u; options < 32u; ++options) {
        for (const auto gcn : {std::optional<bool>{}, std::optional<bool>{false}, std::optional<bool>{true}}) {
            const bool heap = (options & 1u) != 0u;
            const bool fragmentSubgroups = (options & 2u) != 0u;
            const bool limited = (options & 4u) != 0u && writesLimits;
            const bool barycentrics = (options & 8u) != 0u;
            const bool shared = (options & 16u) != 0u;
            RecompileRequest request{};
            request.target.sharedInt64Atomics = shared;
            request.gcnGuestShaders = gcn;
            request.target.bindlessImages = heap;
            request.target.bindlessFragmentSubgroups = fragmentSubgroups;
            if ((options & 4u) != 0u) request.target.descriptorLimits = limits;
            if (barycentrics) request.graphics.emplace().emulateBarycentrics = true;
            const auto plain = DecodeBase64(serializer.Serialize(request));
            const bool heapOptions = heap || !fragmentSubgroups;
            Require(plain[4] == (shared ? SharedInt64AtomicsRequestVersion : limited ? DescriptorLimitsRequestVersion : heapOptions ? (gcn ? 82u : 74u) : (gcn ? 69u : 68u)));
            const std::size_t plainTail = (shared ? 5u + (limited ? limitBytes : 0u) : limited ? 3u + limitBytes : (gcn ? 1u : 0u) + (heapOptions ? 2u : 0u)) + (barycentrics ? 1u : 0u);
            request.target.coupledF16F64Denorms = true;
            const auto encoded = serializer.Serialize(request);
            const auto bytes = DecodeBase64(encoded);
            Require(RequestSerializer::Version(encoded) == CoupledDenormsRequestVersion);
            const std::size_t tail = plain.size() - plainTail;
            Require(bytes.size() == tail + 6u + (limited ? limitBytes : 0u) + (barycentrics ? 1u : 0u));
            Require(std::equal(bytes.begin() + 8, bytes.begin() + static_cast<std::ptrdiff_t>(tail), plain.begin() + 8));
            Require(bytes[tail] == (gcn ? (*gcn ? 2u : 1u) : 0u) && bytes[tail + 1u] == (heap ? 1u : 0u) && bytes[tail + 2u] == (fragmentSubgroups ? 1u : 0u) && bytes[tail + 3u] == (limited ? 1u : 0u));
            const std::size_t flag = tail + 5u + (limited ? limitBytes : 0u);
            Require(bytes[flag - 1u] == (shared ? 1u : 0u) && bytes[flag] == 1u);
            const auto replay = serializer.Deserialize(encoded);
            Require(replay.request.target.coupledF16F64Denorms && replay.request.target.sharedInt64Atomics == shared && replay.request.gcnGuestShaders == gcn);
            Require(replay.request.target.bindlessImages == heap && replay.request.target.bindlessFragmentSubgroups == fragmentSubgroups);
            Require(replay.request.target.descriptorLimits == (limited ? request.target.descriptorLimits : std::nullopt));
            Require((replay.request.graphics.has_value() && replay.request.graphics->emulateBarycentrics) == barycentrics);
            Require(serializer.Serialize(replay.request) == encoded);
            const auto uncoupled = serializer.Deserialize(EncodeBase64(plain));
            Require(!uncoupled.request.target.coupledF16F64Denorms && uncoupled.request.target.sharedInt64Atomics == shared);
            auto clear = bytes;
            clear[flag] = 0u;
            Require(rejects(clear, "RequestSerializer: a written coupled denormals flag is clear"));
            auto truncated = bytes;
            truncated.resize(flag);
            Require(rejects(truncated, "RequestSerializer: truncated data"));
        }
    }
}

void VerifyInstanceStepRateField() {
    using namespace ShaderRecompiler;
    const RequestSerializer serializer;
    for (const std::uint32_t rate : {1u, 2u, 7u, 0xffffffffu}) {
        for (const auto gcn : {std::optional<bool>{}, std::optional<bool>{false}, std::optional<bool>{true}}) {
            for (const bool barycentrics : {false, true}) {
                RecompileRequest request{};
                request.context.vertex = ShaderVertexStageInfo{};
                request.context.vertex->instanceStepRate = rate;
                request.gcnGuestShaders = gcn;
                if (barycentrics) {
                    request.graphics.emplace();
                    request.graphics->emulateBarycentrics = true;
                }
                const auto encoded = serializer.Serialize(request);
                const auto replay = serializer.Deserialize(encoded);
                Require(replay.request.context.vertex.has_value() && replay.request.context.vertex->instanceStepRate == rate);
                Require(replay.vertex.has_value() && replay.vertex->instanceStepRate == rate);
                Require(replay.request.gcnGuestShaders == gcn);
                Require((replay.request.graphics.has_value() && replay.request.graphics->emulateBarycentrics) == barycentrics);
                Require(serializer.Serialize(replay.request) == encoded);
                if (rate != 1u) Require(DecodeBase64(encoded)[4] == FieldListRequestVersion);
            }
        }
    }
}

void VerifySharedInt64AtomicsOption() {
    const ShaderRecompiler::RequestSerializer serializer;
    constexpr std::size_t limitBytes = 24u * sizeof(std::uint32_t) + sizeof(std::uint64_t);
    const ShaderRecompiler::DescriptorTargetLimits limits{1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u, 12u, 13u, 14u, 15u, 16u, 17u, 18u, 19u, 20u, 21u, 22u, 23u, 24u, 0x00f0e0d0c0b0a090ull};
    for (const bool withLimits : {false, true}) {
        const bool hasLimits = withLimits && ShaderRecompiler::PipelineSpecialization::RuntimeDescriptorFields(true);
        for (const bool emulated : {false, true}) {
            for (const int gcn : {-1, 0, 1}) {
                for (const auto [heap, fragmentSubgroups] : {std::pair{true, true}, std::pair{true, false}, std::pair{false, false}}) {
                    ShaderRecompiler::RecompileRequest request{};
                    if (emulated) {
                        request.graphics.emplace();
                        request.graphics->emulateBarycentrics = true;
                    }
                    if (gcn >= 0) request.gcnGuestShaders = gcn == 1;
                    request.target.bindlessImages = heap;
                    request.target.bindlessFragmentSubgroups = fragmentSubgroups;
                    if (withLimits) request.target.descriptorLimits = limits;
                    const auto unsetEncoded = serializer.Serialize(request);
                    const auto unsetBytes = DecodeBase64(unsetEncoded);
                    Require(unsetBytes[4] != ShaderRecompiler::SharedInt64AtomicsRequestVersion);
                    const auto unsetReplay = serializer.Deserialize(unsetEncoded);
                    Require(!unsetReplay.request.target.sharedInt64Atomics);
                    Require(unsetReplay.request.gcnGuestShaders == request.gcnGuestShaders);
                    Require(unsetReplay.request.target.bindlessImages == heap && unsetReplay.request.target.bindlessFragmentSubgroups == fragmentSubgroups);
                    if (emulated) Require(unsetReplay.request.graphics.has_value() && unsetReplay.request.graphics->emulateBarycentrics);

                    request.target.sharedInt64Atomics = true;
                    const auto setEncoded = serializer.Serialize(request);
                    const auto setBytes = DecodeBase64(setEncoded);
                    Require(setBytes[4] == ShaderRecompiler::SharedInt64AtomicsRequestVersion);
                    const std::size_t flagIndex = setBytes.size() - 1u - (emulated ? 1u : 0u);
                    Require(setBytes[flagIndex] == 1u);
                    const std::size_t presenceIndex = flagIndex - 1u - (hasLimits ? limitBytes : 0u);
                    Require(setBytes[presenceIndex] == (hasLimits ? 1u : 0u));
                    Require(setBytes[presenceIndex - 1u] == (fragmentSubgroups ? 1u : 0u));
                    Require(setBytes[presenceIndex - 2u] == (heap ? 1u : 0u));
                    Require(setBytes[presenceIndex - 3u] == (gcn < 0 ? 0u : (gcn == 1 ? 2u : 1u)));
                    const auto setReplay = serializer.Deserialize(setEncoded);
                    Require(setReplay.request.target.sharedInt64Atomics);
                    Require(hasLimits ? setReplay.request.target.descriptorLimits == limits : !setReplay.request.target.descriptorLimits.has_value());
                    Require(setReplay.request.gcnGuestShaders == request.gcnGuestShaders);
                    Require(setReplay.request.target.bindlessImages == heap && setReplay.request.target.bindlessFragmentSubgroups == fragmentSubgroups);
                    if (emulated) Require(setReplay.request.graphics.has_value() && setReplay.request.graphics->emulateBarycentrics);
                    Require(serializer.Serialize(setReplay.request) == setEncoded);

                    auto explicitFalse = setBytes;
                    explicitFalse[flagIndex] = 0u;
                    const auto explicitFalseReplay = serializer.Deserialize(EncodeBase64(explicitFalse));
                    Require(!explicitFalseReplay.request.target.sharedInt64Atomics);
                    Require(explicitFalseReplay.request.gcnGuestShaders == request.gcnGuestShaders);
                    if (emulated) Require(explicitFalseReplay.request.graphics.has_value() && explicitFalseReplay.request.graphics->emulateBarycentrics);

                    if (!emulated) {
                        auto truncated = setBytes;
                        truncated.pop_back();
                        bool rejected = false;
                        try {
                            static_cast<void>(serializer.Deserialize(EncodeBase64(truncated)));
                        } catch (const std::runtime_error& error) {
                            rejected = std::string_view(error.what()) == "RequestSerializer: truncated data";
                        }
                        Require(rejected);
                    }
                }
            }
        }
    }
}

void VerifyBindlessGcnGuestShaders() {
    const ShaderRecompiler::RequestSerializer serializer;
    for (const auto [heap, fragmentSubgroups] : {std::pair{true, true}, std::pair{true, false}, std::pair{false, false}}) {
        for (const bool barycentrics : {false, true}) {
            ShaderRecompiler::RecompileRequest request{};
            request.shader.stage = ShaderRecompiler::ShaderStage::Fragment;
            request.target.splitWaveGroups = true;
            request.target.bindlessImages = heap;
            request.target.bindlessFragmentSubgroups = fragmentSubgroups;
            request.graphics.emplace();
            request.graphics->emulateBarycentrics = barycentrics;
            const auto plain = DecodeBase64(serializer.Serialize(request));
            Require(plain[4] == 74u);
            for (const bool value : {false, true}) {
                request.gcnGuestShaders = value;
                const auto encoded = serializer.Serialize(request);
                const auto bytes = DecodeBase64(encoded);
                const auto option = bytes.size() - (barycentrics ? 4u : 3u);
                Require(bytes[4] == 82u && bytes.size() == plain.size() + 1u && bytes[option] == (value ? 2u : 1u));
                const auto replay = serializer.Deserialize(encoded);
                Require(replay.request.gcnGuestShaders == value);
                Require(replay.request.target.bindlessImages == heap && replay.request.target.bindlessFragmentSubgroups == fragmentSubgroups);
                Require(replay.request.target.splitWaveGroups && replay.request.graphics.has_value() && replay.request.graphics->emulateBarycentrics == barycentrics);
                Require(serializer.Serialize(replay.request) == encoded);
                auto old = bytes;
                old.erase(old.begin() + static_cast<std::ptrdiff_t>(option));
                old[4] = 74u;
                Require(old == plain);
                const auto withoutOption = serializer.Deserialize(EncodeBase64(old));
                Require(!withoutOption.request.gcnGuestShaders.has_value() && withoutOption.request.target.bindlessImages == heap && withoutOption.request.target.bindlessFragmentSubgroups == fragmentSubgroups);
                auto invalid = bytes;
                invalid[option] = 3u;
                bool rejected = false;
                try {
                    static_cast<void>(serializer.Deserialize(EncodeBase64(invalid)));
                } catch (const std::runtime_error& error) {
                    rejected = std::string_view(error.what()) == "RequestSerializer: invalid gcnGuestShaders value";
                }
                Require(rejected);
            }
        }
    }
}

void VerifyDescriptorLimits() {
    using namespace ShaderRecompiler;
    const RequestSerializer serializer;
    const bool writesLimits = PipelineSpecialization::RuntimeDescriptorFields(true);
    constexpr std::size_t limitBytes = 24u * sizeof(std::uint32_t) + sizeof(std::uint64_t);
    const DescriptorTargetLimits limits{1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u, 12u, 13u, 14u, 15u, 16u, 17u, 18u, 19u, 20u, 21u, 22u, 23u, 24u, 0x00f0e0d0c0b0a090ull};
    std::vector<std::uint8_t> limitTail;
    for (std::uint32_t value = 1u; value <= 24u; ++value) {
        for (std::uint32_t byte = 0u; byte < 4u; ++byte) limitTail.push_back(static_cast<std::uint8_t>(value >> (8u * byte)));
    }
    for (std::uint32_t byte = 0u; byte < 8u; ++byte) limitTail.push_back(static_cast<std::uint8_t>(limits.missingPlaceholderHeaps >> (8u * byte)));
    for (const bool heap : {false, true}) {
        for (const bool fragmentSubgroups : {false, true}) {
            for (const auto gcn : {std::optional<bool>{}, std::optional<bool>{false}, std::optional<bool>{true}}) {
                RecompileRequest request{};
                request.context.convertedSamples = true;
                request.target.windowSelects = true;
                request.target.splitWaveGroups = true;
                request.target.bindlessImages = heap;
                request.target.bindlessFragmentSubgroups = fragmentSubgroups;
                request.gcnGuestShaders = gcn;
                const bool heapOptions = heap || !fragmentSubgroups;
                const auto plain = serializer.Serialize(request);
                Require(RequestSerializer::Version(plain) == (heapOptions ? (gcn ? 82u : 74u) : (gcn ? 69u : 68u)));
                Require(!serializer.Deserialize(plain).request.target.descriptorLimits.has_value());
                request.target.descriptorLimits = limits;
                const auto captured = serializer.Serialize(request);
                Require(writesLimits ? RequestSerializer::Version(captured) == DescriptorLimitsRequestVersion : captured == plain);
                auto bytes = DecodeBase64(plain);
                if (heapOptions) bytes.resize(bytes.size() - 2u);
                if (gcn) bytes.pop_back();
                bytes[4] = DescriptorLimitsRequestVersion;
                bytes.push_back(gcn ? (*gcn ? 2u : 1u) : 0u);
                bytes.push_back(heap ? 1u : 0u);
                bytes.push_back(fragmentSubgroups ? 1u : 0u);
                bytes.insert(bytes.end(), limitTail.begin(), limitTail.end());
                if (writesLimits) Require(captured == EncodeBase64(bytes));
                const auto replay = serializer.Deserialize(EncodeBase64(bytes));
                Require(replay.request.target.descriptorLimits == request.target.descriptorLimits && replay.request.gcnGuestShaders == gcn);
                Require(replay.request.target.bindlessImages == heap && replay.request.target.bindlessFragmentSubgroups == fragmentSubgroups);
                Require(replay.request.context.convertedSamples && replay.request.target.windowSelects && replay.request.target.splitWaveGroups);
                Require(serializer.Serialize(replay.request) == captured);
                for (std::size_t missing = 1u; missing <= limitBytes; missing += 4u) {
                    auto truncated = bytes;
                    truncated.resize(truncated.size() - missing);
                    bool rejected = false;
                    try {
                        static_cast<void>(serializer.Deserialize(EncodeBase64(truncated)));
                    } catch (const std::runtime_error& error) {
                        rejected = std::string_view(error.what()) == "RequestSerializer: truncated data";
                    }
                    Require(rejected);
                }
            }
        }
    }
    RecompileRequest mesh{};
    mesh.shader.stage = ShaderStage::Mesh;
    mesh.target.descriptorLimits = limits;
    mesh.graphics.emplace();
    mesh.graphics->mesh = MeshConfiguration{4u, 21u, 63u, 64u, 21u, 64u, 256u, 0u, 12u, 3u, 5u};
    const auto encoded = serializer.Serialize(mesh);
    const auto replay = serializer.Deserialize(encoded);
    Require(replay.request.graphics.has_value() && replay.request.graphics->mesh.has_value() && replay.request.graphics->mesh->verticesPerPrimitive == 5u);
    Require(serializer.Serialize(replay.request) == encoded);
}

void VerifyGraphicsFields() {
    using namespace ShaderRecompiler;
    const RequestSerializer serializer;
    const DescriptorTargetLimits limits{.heapSampledImages = 1024u, .missingPlaceholderHeaps = 5u};
    for (const bool heap : {false, true}) {
        for (const bool fragmentSubgroups : {false, true}) {
            for (const bool withLimits : {false, true}) {
                for (const auto gcn : {std::optional<bool>{}, std::optional<bool>{false}, std::optional<bool>{true}}) {
                    RecompileRequest request{};
                    request.target.waveLdsMemoryBarriers = true;
                    request.target.splitWaveGroups = true;
                    request.target.bindlessImages = heap;
                    request.target.bindlessFragmentSubgroups = fragmentSubgroups;
                    request.gcnGuestShaders = gcn;
                    if (withLimits) request.target.descriptorLimits = limits;
                    request.graphics.emplace();
                    request.graphics->specializedImageSelectors = true;
                    request.graphics->emulateBarycentrics = true;
                    const auto encoded = serializer.Serialize(request);
                    Require(RequestSerializer::Version(encoded) == GraphicsFieldsRequestVersion);
                    const auto replay = serializer.Deserialize(encoded);
                    Require(replay.request.target.bindlessImages == heap && replay.request.target.bindlessFragmentSubgroups == fragmentSubgroups && replay.request.gcnGuestShaders == gcn);
                    Require(replay.request.target.waveLdsMemoryBarriers && replay.request.target.splitWaveGroups);
                    Require(replay.request.target.descriptorLimits == request.target.descriptorLimits);
                    Require(replay.request.graphics->specializedImageSelectors && replay.request.graphics->emulateBarycentrics);
                    Require(replay.runtimeGraphicsFields.has_value() && replay.runtimeDescriptorFields == PipelineSpecialization::RuntimeDescriptorFields(true));
                    Require(serializer.Serialize(replay.request) == encoded);
                    auto invalid = DecodeBase64(encoded);
                    invalid[invalid.size() - 7u] = 3u;
                    bool rejected = false;
                    try {
                        static_cast<void>(serializer.Deserialize(EncodeBase64(invalid)));
                    } catch (const std::runtime_error& error) {
                        rejected = std::string_view(error.what()) == "RequestSerializer: invalid run-time graphics fields mode";
                    }
                    Require(rejected);
                }
            }
        }
    }
    const std::vector<std::uint32_t> state{3u, 7u, 11u, 13u, 17u};
    RecompileRequest split{};
    split.context.splitState = state;
    split.graphics.emplace();
    split.graphics->specializedImageSelectors = true;
    const auto encoded = serializer.Serialize(split);
    const auto replay = serializer.Deserialize(encoded);
    Require(RequestSerializer::Version(encoded) == GraphicsFieldsRequestVersion && std::ranges::equal(replay.request.context.splitState, state));
    Require(serializer.Serialize(replay.request) == encoded);
    const std::vector<std::uint32_t> lifted{0x1e8cu, 0x1ea4u};
    split.context.liftedOffsets = lifted;
    split.graphics->emulateBarycentrics = true;
    const auto liftedText = serializer.Serialize(split);
    const auto liftedReplay = serializer.Deserialize(liftedText);
    Require(RequestSerializer::Version(liftedText) == GraphicsFieldsRequestVersion && std::ranges::equal(liftedReplay.request.context.splitState, state));
    Require(std::ranges::equal(liftedReplay.request.context.liftedOffsets, lifted) && liftedReplay.request.graphics->emulateBarycentrics);
    Require(serializer.Serialize(liftedReplay.request) == liftedText && replay.request.context.liftedOffsets.empty());
}

bool Refused(const std::vector<std::uint8_t>& bytes, std::string_view reason) {
    try {
        static_cast<void>(ShaderRecompiler::RequestSerializer{}.Deserialize(EncodeBase64(bytes)));
    } catch (const std::runtime_error& error) {
        return std::string_view(error.what()) == reason;
    }
    return false;
}

constexpr std::array WrittenVersions{74u, 82u, 83u, 89u, 92u, 93u, 95u, 106u, 112u};

void VerifyRequestLayouts() {
    using namespace ShaderRecompiler;
    const RequestSerializer serializer;
    const bool descriptorFields = PipelineSpecialization::RuntimeDescriptorFields(true);
    const auto mode = !PipelineSpecialization::RuntimeGraphicsFields(false) ? RuntimeGraphicsFieldsOff : PipelineSpecialization::RuntimeGraphicsFormats(false) ? RuntimeGraphicsFieldsAll : RuntimeGraphicsFieldsStride;
    DescriptorTargetLimits limits{1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u, 12u, 13u, 14u, 15u, 16u, 17u, 18u, 19u, 20u, 21u, 22u, 23u, 24u, 0x00f0e0d0c0b0a090ull};
    const auto append = [](std::vector<std::uint8_t>& bytes, std::uint64_t value, std::uint32_t count) {
        for (std::uint32_t byte = 0u; byte < count; ++byte) bytes.push_back(static_cast<std::uint8_t>(value >> (8u * byte)));
    };
    for (std::uint32_t options = 0u; options < 256u; ++options) {
        const bool shared = (options & 1u) != 0u;
        const bool withLimits = (options & 2u) != 0u;
        const bool heap = (options & 4u) != 0u;
        const bool fragmentSubgroups = (options & 8u) != 0u;
        const bool selectors = (options & 16u) != 0u;
        const bool barycentrics = (options & 32u) != 0u;
        const bool coupled = (options & 128u) != 0u;
        const auto stage = (options & 64u) != 0u ? ShaderStage::Compute : ShaderStage::Fragment;
        for (const auto gcn : {std::optional<bool>{}, std::optional<bool>{false}, std::optional<bool>{true}}) {
            RecompileRequest request{};
            request.shader.stage = stage;
            request.target.splitWaveGroups = true;
            request.graphics.emplace();
            auto expected = DecodeBase64(serializer.Serialize(request));
            if (mode != RuntimeGraphicsFieldsOff) expected.resize(expected.size() - 10u);
            request.target.sharedInt64Atomics = shared;
            request.target.coupledF16F64Denorms = coupled;
            if (withLimits) request.target.descriptorLimits = limits;
            request.target.bindlessImages = heap;
            request.target.bindlessFragmentSubgroups = fragmentSubgroups;
            request.graphics->specializedImageSelectors = selectors;
            request.graphics->emulateBarycentrics = barycentrics;
            request.gcnGuestShaders = gcn;
            const bool graphics = selectors || mode != RuntimeGraphicsFieldsOff;
            const bool writesLimits = withLimits && (graphics || descriptorFields);
            const bool heapOptions = heap || !fragmentSubgroups;
            const bool numbered = shared || coupled;
            const bool extended = graphics || numbered || writesLimits;
            expected[4] = static_cast<std::uint8_t>(graphics ? 93u : coupled ? 92u : shared ? 89u : writesLimits ? 83u : heapOptions ? (gcn ? 82u : 74u) : (gcn ? 69u : 68u));
            if (extended || gcn) expected.push_back(gcn ? (*gcn ? 2u : 1u) : 0u);
            if (extended || heapOptions) {
                expected.push_back(heap ? 1u : 0u);
                expected.push_back(fragmentSubgroups ? 1u : 0u);
            }
            if (graphics || numbered) expected.push_back(writesLimits ? 1u : 0u);
            if (writesLimits) {
                for (std::uint32_t value = 1u; value <= 24u; ++value) append(expected, value, 4u);
                append(expected, limits.missingPlaceholderHeaps, 8u);
            }
            const auto modeOffset = expected.size();
            if (graphics) {
                append(expected, mode | (shared ? 0x100u : 0u) | (coupled ? 0x200u : 0u), 4u);
                expected.push_back(descriptorFields ? 1u : 0u);
                expected.push_back(selectors ? 1u : 0u);
            } else if (numbered) {
                expected.push_back(shared ? 1u : 0u);
                if (coupled) expected.push_back(1u);
            }
            if (barycentrics) expected.push_back(1u);
            const auto encoded = serializer.Serialize(request);
            Require(DecodeBase64(encoded) == expected);
            const auto replay = serializer.Deserialize(encoded);
            Require(replay.request.target.sharedInt64Atomics == shared && replay.request.target.coupledF16F64Denorms == coupled);
            Require(replay.request.target.descriptorLimits == (writesLimits ? std::optional(limits) : std::nullopt));
            Require(replay.request.target.bindlessImages == heap && replay.request.target.bindlessFragmentSubgroups == fragmentSubgroups && replay.request.target.splitWaveGroups);
            Require(replay.request.gcnGuestShaders == gcn);
            Require(replay.request.graphics.has_value() && replay.request.graphics->specializedImageSelectors == selectors && replay.request.graphics->emulateBarycentrics == barycentrics);
            Require(replay.runtimeGraphicsFields == (graphics ? std::optional(mode) : heap && stage != ShaderStage::Compute ? std::optional(RuntimeGraphicsFieldsOff) : std::nullopt));
            Require(replay.runtimeDescriptorFields == (graphics ? std::optional(descriptorFields) : std::nullopt));
            Require(serializer.Serialize(replay.request) == encoded);
            for (std::uint32_t version = 70u; version <= 128u; ++version) {
                if (std::ranges::find(WrittenVersions, version) != WrittenVersions.end()) continue;
                auto unused = expected;
                unused[4] = static_cast<std::uint8_t>(version);
                Require(Refused(unused, "unsupported recompile request serialization version"));
            }
            if (!graphics) continue;
            for (std::uint32_t bit = 2u; bit < 31u; ++bit) {
                if (std::ranges::find(GraphicsFieldsTargetFlags, 1u << bit, &RequestTargetFlag::bit) != GraphicsFieldsTargetFlags.end()) continue;
                auto unknown = expected;
                unknown[modeOffset + bit / 8u] |= static_cast<std::uint8_t>(1u << (bit % 8u));
                Require(Refused(unknown, "RequestSerializer: invalid run-time graphics fields mode"));
            }
        }
    }
}

struct SpirvTargetBool {
    std::string_view name;
    bool ShaderRecompiler::SpirvTarget::*member;
};

constexpr std::array SpirvTargetBools{std::to_array<SpirvTargetBool>({
#include "SpirvTargetBools.inc"
})};

void VerifyGraphicsFieldsTarget() {
    using namespace ShaderRecompiler;
    if (PipelineSpecialization::RuntimeGraphicsFields(false)) return;
    const RequestSerializer serializer;
    std::size_t listed = 0u;
    for (const auto& [name, member] : SpirvTargetBools) {
        RecompileRequest request{};
        request.graphics.emplace();
        const bool value = !(request.target.*member);
        request.target.*member = value;
        const bool written = serializer.Deserialize(serializer.Serialize(request)).request.target.*member == value;
        const bool flag = std::ranges::find(GraphicsFieldsTargetFlags, member, &RequestTargetFlag::member) != GraphicsFieldsTargetFlags.end();
        if (flag) ++listed;
        if (!written && !flag) continue;
        request.graphics->specializedImageSelectors = true;
        bool kept = false;
        try {
            kept = written && serializer.Deserialize(serializer.Serialize(request)).request.target.*member == value;
        } catch (const std::runtime_error&) {
        }
        if (!kept) throw std::runtime_error("SpirvTarget::" + std::string(name) + " is not kept both with and without run-time graphics fields; GraphicsFieldsTargetFlags lists the flags version 93 adds");
    }
    Require(listed == GraphicsFieldsTargetFlags.size());
}

std::vector<std::uint8_t> FieldListBytes(bool graphics, std::uint32_t mode, bool selectors, const std::vector<std::pair<std::uint32_t, std::string>>& fields) {
    std::string bytes;
    ShaderRecompiler::RequestWriter writer(bytes);
    writer.WriteBool(graphics);
    if (graphics) {
        writer.WriteU32(mode);
        writer.WriteBool(ShaderRecompiler::PipelineSpecialization::RuntimeDescriptorFields(true));
        writer.WriteBool(selectors);
    }
    writer.WriteU32(static_cast<std::uint32_t>(fields.size()));
    for (const auto& [id, payload] : fields) {
        writer.WriteU32(id);
        writer.WriteString(payload);
    }
    return {bytes.begin(), bytes.end()};
}

void RequireTruncationsRefused(const std::vector<std::uint8_t>& bytes, std::size_t tail, bool barycentrics) {
    for (std::size_t missing = barycentrics ? 2u : 1u; missing <= tail; ++missing) {
        auto truncated = bytes;
        truncated.resize(truncated.size() - missing);
        bool rejected = false;
        try {
            static_cast<void>(ShaderRecompiler::RequestSerializer{}.Deserialize(EncodeBase64(truncated)));
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        Require(rejected);
    }
}

void VerifyOnChipTessellation() {
    using namespace ShaderRecompiler;
    const RequestSerializer serializer;
    const bool descriptorFields = PipelineSpecialization::RuntimeDescriptorFields(true);
    const auto mode = !PipelineSpecialization::RuntimeGraphicsFields(false) ? RuntimeGraphicsFieldsOff : PipelineSpecialization::RuntimeGraphicsFormats(false) ? RuntimeGraphicsFieldsAll : RuntimeGraphicsFieldsStride;
    constexpr std::size_t limitBytes = 24u * sizeof(std::uint32_t) + sizeof(std::uint64_t);
    const std::array<std::uint32_t, TessellationConstantWords> constants{128u, 128u, 15u, 0u, 96u, 1920u, 128u, 0x3f800000u, 7u};
    std::string constantBytes;
    RequestWriter constantWriter(constantBytes);
    for (const auto word : constants) constantWriter.WriteU32(word);
    const std::vector<std::uint32_t> lifted{0x1e8cu, 0x1ea4u};
    const std::vector<std::uint32_t> state{3u, 7u, 11u, 13u, 17u, 19u, 23u};
    const DescriptorTargetLimits limits{1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u, 12u, 13u, 14u, 15u, 16u, 17u, 18u, 19u, 20u, 21u, 22u, 23u, 24u, 0x00f0e0d0c0b0a090ull};
    for (std::uint32_t options = 0u; options < 512u; ++options) {
        const auto option = [&](std::uint32_t bit) { return (options >> bit & 1u) != 0u; };
        const bool heap = option(0u);
        const bool fragmentSubgroups = option(1u);
        const bool selectors = option(2u);
        const bool graphics = selectors || mode != RuntimeGraphicsFieldsOff;
        const bool limited = option(3u) && (descriptorFields || graphics);
        const bool shared = option(4u);
        const bool coupled = option(5u);
        const bool barycentrics = option(6u);
        for (const auto gcn : {std::optional<bool>{}, std::optional<bool>{false}, std::optional<bool>{true}}) {
            RecompileRequest request{};
            request.gcnGuestShaders = gcn;
            request.target.bindlessImages = heap;
            request.target.bindlessFragmentSubgroups = fragmentSubgroups;
            if (option(3u)) request.target.descriptorLimits = limits;
            request.target.sharedInt64Atomics = shared;
            request.target.coupledF16F64Denorms = coupled;
            request.target.splitWaveGroups = true;
            if (option(7u)) request.context.liftedOffsets = lifted;
            if (option(8u)) request.context.splitState = state;
            request.graphics.emplace().emulateBarycentrics = barycentrics;
            request.graphics->specializedImageSelectors = selectors;
            request.graphics->tessellation = TessellationConfiguration{3u, 3u, 1u, 0u, 2u};
            const auto verify = [&](const RecompileRequest& read, bool onChip, bool withConstants) {
                Require(read.graphics.has_value() && read.graphics->tessellation.has_value() && read.graphics->tessellation->onChip == onChip && read.graphics->tessellation->outputTopology == 2u && read.graphics->emulateBarycentrics == barycentrics && read.graphics->specializedImageSelectors == selectors);
                Require(read.graphics->tessellationConstants == (withConstants ? std::optional(constants) : std::nullopt));
                Require(read.gcnGuestShaders == gcn && read.target.bindlessImages == heap && read.target.bindlessFragmentSubgroups == fragmentSubgroups && read.target.splitWaveGroups);
                Require(read.target.descriptorLimits == (limited ? request.target.descriptorLimits : std::nullopt) && read.target.sharedInt64Atomics == shared && read.target.coupledF16F64Denorms == coupled);
                Require(std::ranges::equal(read.context.liftedOffsets, request.context.liftedOffsets) && std::ranges::equal(read.context.splitState, request.context.splitState));
            };
            const auto plain = serializer.Serialize(request);
            Require(RequestSerializer::Version(plain) != FieldListRequestVersion && (RequestSerializer::Version(plain) == GraphicsFieldsRequestVersion) == graphics);
            const auto unlisted = serializer.Deserialize(plain);
            verify(unlisted.request, false, false);
            Require(serializer.Serialize(unlisted.request) == plain);

            for (const auto [onChip, withConstants] : {std::pair{true, false}, std::pair{false, true}, std::pair{true, true}}) {
                request.graphics->tessellation->onChip = onChip;
                request.graphics->tessellationConstants = withConstants ? std::optional(constants) : std::nullopt;
                const auto encoded = serializer.Serialize(request);
                const auto bytes = DecodeBase64(encoded);
                Require(RequestSerializer::Version(encoded) == FieldListRequestVersion);
                std::vector<std::pair<std::uint32_t, std::string>> fields;
                if (onChip) fields.emplace_back(22251u, std::string(1u, '\1'));
                if (withConstants) fields.emplace_back(22328u, constantBytes);
                auto list = FieldListBytes(graphics, mode, selectors, fields);
                if (barycentrics) list.push_back(1u);
                const std::size_t span = sizeof(std::uint64_t) + sizeof(std::uint32_t) * request.context.liftedOffsets.size();
                const std::size_t tail = 6u + (limited ? limitBytes : 0u) + span + list.size();
                const std::size_t at = bytes.size() - tail;
                Require(std::equal(list.begin(), list.end(), bytes.end() - static_cast<std::ptrdiff_t>(list.size())));
                Require(bytes[at - 1u] == 1u && bytes[at] == (!gcn.has_value() ? 0u : *gcn ? 2u : 1u) && bytes[at + 1u] == (heap ? 1u : 0u) && bytes[at + 2u] == (fragmentSubgroups ? 1u : 0u) && bytes[at + 3u] == (limited ? 1u : 0u));
                const std::size_t atomics = at + 4u + (limited ? limitBytes : 0u);
                Require(bytes[atomics] == (shared ? 1u : 0u) && bytes[atomics + 1u] == (coupled ? 1u : 0u) && bytes[atomics + 2u] == request.context.liftedOffsets.size());
                const auto replay = serializer.Deserialize(encoded);
                verify(replay.request, onChip, withConstants);
                Require(replay.runtimeGraphicsFields == unlisted.runtimeGraphicsFields && replay.runtimeDescriptorFields == unlisted.runtimeDescriptorFields);
                Require(!graphics || (replay.runtimeGraphicsFields == mode && replay.runtimeDescriptorFields == descriptorFields));
                Require(serializer.Serialize(replay.request) == encoded);
                for (std::size_t byte = 0u; graphics && byte < sizeof(std::uint32_t); ++byte) {
                    auto unknown = bytes;
                    unknown[bytes.size() - list.size() + 1u + byte] = 3u;
                    Require(Refused(unknown, "RequestSerializer: invalid run-time graphics fields mode"));
                }
                if (heap && fragmentSubgroups && shared && coupled && gcn == true) RequireTruncationsRefused(bytes, tail, barycentrics);
                if (withConstants) continue;
                auto clear = bytes;
                clear[clear.size() - (barycentrics ? 2u : 1u)] = 0u;
                Require(Refused(clear, "RequestSerializer: a written on-chip tessellation flag is clear"));
            }
        }
    }
    if (mode != RuntimeGraphicsFieldsOff) return;
    RecompileRequest untessellated{};
    untessellated.context.liftedOffsets = lifted;
    for (const bool graphics : {false, true}) {
        if (graphics) untessellated.graphics.emplace();
        auto orphan = DecodeBase64(serializer.Serialize(untessellated));
        Require(orphan[4] == LiftedOffsetsRequestVersion);
        orphan[4] = FieldListRequestVersion;
        const auto refused = [&](std::uint32_t id, const std::string& payload, std::string_view reason) {
            auto bytes = orphan;
            const auto list = FieldListBytes(false, mode, false, {{id, payload}});
            bytes.insert(bytes.end(), list.begin(), list.end());
            return Refused(bytes, reason);
        };
        Require(refused(22251u, std::string(1u, '\1'), "RequestSerializer: on-chip tessellation without a tessellation configuration"));
        Require(graphics || refused(22328u, constantBytes, "RequestSerializer: tessellation constants without a graphics context"));
        Require(refused(22328u, constantBytes.substr(4u), graphics ? "RequestSerializer: truncated data" : "RequestSerializer: tessellation constants without a graphics context"));
        Require(!graphics || refused(22328u, constantBytes + '\0', "RequestSerializer: request field 22328 has unread data"));
    }
}

void VerifyGeometryRequests() {
    using namespace ShaderRecompiler;
    const RequestSerializer serializer;
    const bool descriptorFields = PipelineSpecialization::RuntimeDescriptorFields(true);
    const auto mode = !PipelineSpecialization::RuntimeGraphicsFields(false) ? RuntimeGraphicsFieldsOff : PipelineSpecialization::RuntimeGraphicsFormats(false) ? RuntimeGraphicsFieldsAll : RuntimeGraphicsFieldsStride;
    GeometryConfiguration geometry;
    geometry.inputVertices = 1u;
    geometry.outputTopology = 2u;
    geometry.maxVertices = 40u;
    geometry.instances = 3u;
    geometry.esgsItemDwords = 60u;
    geometry.vertexDwords = 12u;
    geometry.exports = {{0x0cu, 0xfu, 0u, {8u, 9u, 10u, 11u}, true}, {0x21u, 0xfu, 0xcu, {4u, 5u, 0u, 0x3f800000u}, false}};
    std::string geometryBytes;
    RequestWriter geometryWriter(geometryBytes);
    for (const auto value : {1u, 2u, 40u, 3u, 60u, 12u, 2u, 0u, 0x0cu, 0xfu, 0u, 8u, 9u, 10u, 11u}) geometryWriter.WriteU32(value);
    geometryWriter.WriteBool(true);
    for (const auto value : {0x21u, 0xfu, 0xcu, 4u, 5u, 0u, 0x3f800000u}) geometryWriter.WriteU32(value);
    geometryWriter.WriteBool(false);
    const std::array<std::uint32_t, TessellationConstantWords> constants{128u, 128u, 15u, 0u, 96u, 1920u, 128u, 0x3f800000u, 7u};
    std::string constantBytes;
    RequestWriter constantWriter(constantBytes);
    for (const auto word : constants) constantWriter.WriteU32(word);
    const std::vector<std::uint32_t> lifted{0x1e8cu, 0x1ea4u};
    const std::vector<std::uint32_t> state{3u, 7u, 11u, 13u, 17u, 19u, 23u};
    for (std::uint32_t options = 0u; options < 2048u; ++options) {
        const auto option = [&](std::uint32_t bit) { return (options >> bit & 1u) != 0u; };
        RecompileRequest request{};
        if (option(0u)) request.gcnGuestShaders = option(1u);
        request.target.bindlessImages = option(1u);
        request.target.bindlessFragmentSubgroups = option(2u);
        if (option(3u)) request.target.descriptorLimits.emplace().missingPlaceholderHeaps = 0x00f0e0d0c0b0a090ull;
        request.target.sharedInt64Atomics = option(4u);
        request.target.coupledF16F64Denorms = option(5u);
        if (option(6u)) request.context.liftedOffsets = lifted;
        if (option(7u)) request.context.splitState = state;
        request.graphics.emplace().emulateBarycentrics = option(8u);
        request.graphics->specializedImageSelectors = option(10u);
        if (option(9u)) {
            request.graphics->tessellation = TessellationConfiguration{3u, 3u, 1u, 0u, 2u};
            request.graphics->tessellation->onChip = true;
            request.graphics->tessellationConstants = constants;
        }
        const auto plain = serializer.Serialize(request);
        Require((RequestSerializer::Version(plain) == FieldListRequestVersion) == option(9u));
        request.graphics->geometry = geometry;
        const auto encoded = serializer.Serialize(request);
        Require(RequestSerializer::Version(encoded) == FieldListRequestVersion);
        const auto replay = serializer.Deserialize(encoded);
        const auto& read = replay.request;
        Require(read.graphics.has_value() && read.graphics->geometry == geometry && read.graphics->emulateBarycentrics == option(8u) && read.graphics->tessellation.has_value() == option(9u));
        Require(!option(9u) || (read.graphics->tessellation->onChip && read.graphics->tessellationConstants == constants));
        Require(read.gcnGuestShaders == request.gcnGuestShaders && read.target.bindlessImages == option(1u) && read.target.bindlessFragmentSubgroups == option(2u) && read.target.sharedInt64Atomics == option(4u) && read.target.coupledF16F64Denorms == option(5u));
        Require(std::ranges::equal(read.context.liftedOffsets, request.context.liftedOffsets) && std::ranges::equal(read.context.splitState, request.context.splitState));
        const bool graphics = option(10u) || mode != RuntimeGraphicsFieldsOff;
        const auto unlisted = serializer.Deserialize(plain);
        Require(read.graphics->specializedImageSelectors == option(10u) && replay.runtimeGraphicsFields == unlisted.runtimeGraphicsFields && replay.runtimeDescriptorFields == unlisted.runtimeDescriptorFields);
        Require(!graphics || (replay.runtimeGraphicsFields == mode && replay.runtimeDescriptorFields == descriptorFields));
        Require(read.target.descriptorLimits == (descriptorFields || graphics ? request.target.descriptorLimits : std::nullopt));
        Require(serializer.Serialize(read) == encoded);
        const auto bytes = DecodeBase64(encoded);
        std::vector<std::pair<std::uint32_t, std::string>> fields;
        if (option(9u)) fields = {{22251u, std::string(1u, '\1')}, {22328u, constantBytes}};
        auto withoutGeometry = FieldListBytes(graphics, mode, option(10u), fields);
        fields.emplace_back(22439u, geometryBytes);
        auto list = FieldListBytes(graphics, mode, option(10u), fields);
        if (option(8u)) {
            withoutGeometry.push_back(1u);
            list.push_back(1u);
        }
        const auto at = bytes.end() - static_cast<std::ptrdiff_t>(list.size());
        Require(std::equal(list.begin(), list.end(), at));
        if (option(0u) && option(1u) && option(2u) && option(4u) && option(5u)) RequireTruncationsRefused(bytes, list.size(), option(8u));
        if (option(9u)) {
            std::vector<std::uint8_t> tessellationOnly(bytes.begin(), at);
            tessellationOnly.insert(tessellationOnly.end(), withoutGeometry.begin(), withoutGeometry.end());
            Require(EncodeBase64(tessellationOnly) == plain);
        }
        auto cleared = replay.request;
        cleared.graphics->geometry.reset();
        Require(serializer.Serialize(cleared) == plain);
    }
    if (mode != RuntimeGraphicsFieldsOff) return;
    RecompileRequest plainRequest{};
    plainRequest.context.liftedOffsets = lifted;
    for (const bool graphics : {false, true}) {
        if (graphics) plainRequest.graphics.emplace();
        auto body = DecodeBase64(serializer.Serialize(plainRequest));
        Require(body[4] == LiftedOffsetsRequestVersion);
        body[4] = FieldListRequestVersion;
        const auto refused = [&](const std::string& payload, std::string_view reason) {
            auto bytes = body;
            const auto list = FieldListBytes(false, mode, false, {{22439u, payload}});
            bytes.insert(bytes.end(), list.begin(), list.end());
            return Refused(bytes, reason);
        };
        auto moreExports = geometryBytes;
        moreExports[24] = 3;
        Require(refused(moreExports, graphics ? "RequestSerializer: truncated data" : "RequestSerializer: a geometry configuration without a graphics context"));
        Require(refused(geometryBytes + '\0', graphics ? "RequestSerializer: request field 22439 has unread data" : "RequestSerializer: a geometry configuration without a graphics context"));
    }
}

void VerifyOlderTessellationRequests() {
    const ShaderRecompiler::RequestSerializer serializer;
    ShaderRecompiler::RecompileRequest request{};
    request.graphics.emplace();
    request.graphics->tessellation = ShaderRecompiler::TessellationConfiguration{3u, 3u, 1u, 0u, 2u};
    auto older = DecodeBase64(serializer.Serialize(request));
    Require(older[4] == 68u);
    constexpr std::array<std::pair<std::uint8_t, std::size_t>, 5> steps{{{68u, 0u}, {67u, 1u}, {65u, 11u}, {64u, 1u}, {63u, 8u}}};
    for (const auto& [version, removed] : steps) {
        older.resize(older.size() - removed);
        older[4] = version;
        const auto replay = serializer.Deserialize(EncodeBase64(older));
        Require(replay.request.graphics && replay.request.graphics->tessellation && replay.request.graphics->tessellation->outputTopology == 2u && !replay.request.graphics->tessellation->onChip && !replay.request.graphics->geometry && !replay.request.target.splitWaveGroups);
    }
}

void VerifyVersion74Tessellation() {
    static constexpr std::string_view recorded{
        "NVNQQUoAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
        "AAAAAAAAAAAAAAAAAAAAAAAAAAABAAAAAAAAAAAAAAAAAAEEAAAAAwAAAAEAAAACAAAAAwAAAAkAAAARAAAAAQEAAAAAAAAAAAAAAAAAAAAAAAAAAAABAAAAAAAAAABADQMAAQAAAAAAAAAAAAAAAAAAAAAQAAAA"
        "AQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABAA=="
    };
    const ShaderRecompiler::RequestSerializer serializer;
    Require(ShaderRecompiler::RequestSerializer::Version(recorded) == 74u);
    const auto replay = serializer.Deserialize(recorded);
    Require(replay.request.target.bindlessImages && !replay.request.target.bindlessFragmentSubgroups && !replay.request.gcnGuestShaders.has_value());
    Require(replay.request.graphics.has_value() && replay.request.graphics->tessellation.has_value() && !replay.request.graphics->emulateBarycentrics);
    const auto& tessellation = *replay.request.graphics->tessellation;
    Require(tessellation.inputControlPoints == 4u && tessellation.outputControlPoints == 3u && tessellation.domain == 1u && tessellation.partitioning == 2u && tessellation.outputTopology == 3u && tessellation.patchesPerGroup == 9u && tessellation.primitiveGroupSize == 17u && tessellation.breakAtInstance && tessellation.mergedHull && !tessellation.onChip);
    Require(serializer.Serialize(replay.request) == recorded);
    auto onChip = replay.request;
    onChip.graphics->tessellation->onChip = true;
    const auto listed = serializer.Serialize(onChip);
    Require(ShaderRecompiler::RequestSerializer::Version(listed) == ShaderRecompiler::FieldListRequestVersion);
    const auto again = serializer.Deserialize(listed);
    Require(again.request.target.bindlessImages && !again.request.target.bindlessFragmentSubgroups && again.request.graphics->tessellation.has_value() && again.request.graphics->tessellation->onChip && again.request.graphics->tessellation->patchesPerGroup == 9u);
}

void VerifyTargetOptionsField() {
    using namespace ShaderRecompiler;
    const RequestSerializer serializer;
    for (const bool wave32 : {false, true}) {
        for (const bool shuffle : {false, true}) {
            for (const bool others : {false, true}) {
                RecompileRequest request{};
                request.target.pixelWave32Subgroups = wave32;
                request.target.spannedShuffleThroughMemory = shuffle;
                request.target.robustBufferAccess2 = others;
                request.target.exactRobustLoads = others;
                request.target.waveLdsMemoryBarriers = others;
                request.target.deviceScopeLdsMemoryBarriers = others;
                request.target.ldsLockFences = others;
                request.target.deviceAtomicWorkgroupMemoryBarriers = others;
                request.target.meshWindowBuffer = others;
                request.target.float16HostNans = others;
                request.target.meshInlineFunctions = others;
                request.target.spannedAnySubgroup = others;
                const auto encoded = serializer.Serialize(request);
                Require((DecodeBase64(encoded)[4] == FieldListRequestVersion) == (wave32 || shuffle));
                const auto replay = serializer.Deserialize(encoded);
                Require(replay.request.target.pixelWave32Subgroups == wave32 && replay.request.target.spannedShuffleThroughMemory == shuffle);
                Require(replay.request.target.robustBufferAccess2 == others && replay.request.target.exactRobustLoads == others && replay.request.target.waveLdsMemoryBarriers == others);
                Require(replay.request.target.deviceScopeLdsMemoryBarriers == others && replay.request.target.ldsLockFences == others && replay.request.target.deviceAtomicWorkgroupMemoryBarriers == others);
                Require(replay.request.target.meshWindowBuffer == others && replay.request.target.float16HostNans == others && replay.request.target.meshInlineFunctions == others && replay.request.target.spannedAnySubgroup == others);
                Require(serializer.Serialize(replay.request) == encoded);
            }
        }
    }
}

void VerifyLaneOrderedLdsAtomicsField() {
    using namespace ShaderRecompiler;
    const RequestSerializer serializer;
    const auto plain = serializer.Serialize(RecompileRequest{});
    for (const bool ordered : {false, true}) {
        for (const bool wave32 : {false, true}) {
            RecompileRequest request{};
            request.target.laneOrderedLdsAtomics = ordered;
            request.target.pixelWave32Subgroups = wave32;
            const auto encoded = serializer.Serialize(request);
            Require((DecodeBase64(encoded)[4] == FieldListRequestVersion) == (ordered || wave32));
            Require((encoded == plain) == (!ordered && !wave32));
            const auto replay = serializer.Deserialize(encoded);
            Require(replay.request.target.laneOrderedLdsAtomics == ordered && replay.request.target.pixelWave32Subgroups == wave32);
            Require(serializer.Serialize(replay.request) == encoded);
        }
    }
}

int main(int argc, char** argv) {
    VerifyGraphicsFields();
    VerifyRequestLayouts();
    VerifyGeometryRequests();
    VerifyOnChipTessellation();
    VerifyTargetOptionsField();
    VerifyLaneOrderedLdsAtomicsField();
    if (argc == 2 && std::string_view(argv[1]) == "--layouts") return 0;
    VerifyGraphicsFieldsTarget();
    VerifyOlderTessellationRequests();
    VerifyVersion74Tessellation();
    VerifyLiftedOffsets();
    VerifyLiftedOffsetsWithSplitState();
    VerifyMeshLayerLocationField();
    VerifyCoupledF16F64Denorms();
    VerifyDescriptorLimits();
    VerifyBindlessGcnGuestShaders();
    VerifyFmaFloatField();
    VerifyBindlessTargetFlags();
    VerifyGcnGuestShadersOption();
    VerifyCoherentLoopLoadBarriers();
    VerifySplitState();
    VerifyTexelOffsetLimits();
    VerifySampleContexts();
    VerifyReplayOptions();
    VerifyInstanceStepRateField();
    VerifySingleSampleVersion63();
    VerifyTargetOptions();
    VerifySharedInt64AtomicsOption();
    return VerifyVersion56Compatibility();
}
