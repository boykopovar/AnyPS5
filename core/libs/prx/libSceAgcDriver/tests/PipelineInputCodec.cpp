#include "prx/libSceAgcDriver/Graphics/include/PipelineInputs.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include "prx/libSceAgcDriver/Graphics/src/CacheFileLock.hpp"
#include "ShaderCacheDirectory.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <future>
#include <iterator>
#include <limits>
#include <optional>
#include <random>
#include <stdexcept>
#include <zstd.h>

using namespace AgcDriver::Graphics;

namespace {

template<typename TCheck>
void RequireRejected(TCheck check, const char* message) {
    try {
        check();
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error(message);
}

void CheckPortableCompute(const std::filesystem::path& path) {
    using namespace ShaderRecompiler;
    constexpr PipelineShaderSha256 expected{
        0x88, 0xd4, 0x26, 0x6f, 0xd4, 0xe6, 0x33, 0x8d, 0x13, 0xb8, 0x45, 0xfc, 0xf2, 0x89, 0x57, 0x9d,
        0x20, 0x9c, 0x89, 0x78, 0x23, 0xb9, 0x21, 0x7d, 0xa3, 0xe1, 0x61, 0x93, 0x6f, 0x03, 0x15, 0x89};
    Require(ShaderCodeSha256(std::array{0x64636261u}) == expected, "SHA-256 does not match the known digest");

    const std::array code{0xc2bcac0cu, 0xd31f0ab8u, 0x219b32eau, 0xa0eb3a81u, 0xbf810000u};
    const std::string header = "registered-guest-header";
    const auto headerBytes = std::as_bytes(std::span(header));
    const ShaderBinary origin{ShaderStage::Compute, 0x3000, code, 0x5000, headerBytes};
    const std::array memory{MemoryRegion{0x7000, std::as_bytes(std::span(&code.back(), 1))}};
    RecompileRequest request{};
    request.shader = origin;
    request.context.waveSize = 64;
    request.context.compute.emplace();
    request.context.memory = memory;
    request.context.convertedSamples = request.context.layerRowSamples = true;
    request.target.maxImageArrayLayers = 2048;
    request.target.bindlessImages = request.target.float64DenormPreserve = true;

    PipelineInputRequest exact{};
    exact.request = RequestSerializer{}.Serialize(request);
    exact.target = {{"bindlessImages", 1}};
    exact.id = PipelineRequestInputId(exact);
    SpirvTarget destination{};
    const std::array capabilities{14u, 2u};
    destination.supportedCapabilities = capabilities;
    destination.maxImageArrayLayers = 256;
    destination.subgroupSize = 32;
    destination.shaderImageMinLod = true;
    destination.sharedInt64Atomics = true;
    const auto rebased = DecodePipelineInputForTarget(exact, destination);
    Require(rebased.request.target.maxImageArrayLayers == 256 && rebased.request.target.subgroupSize == 32 &&
            rebased.request.target.shaderImageMinLod && rebased.request.target.supportedCapabilities.data() == capabilities.data() &&
            !rebased.request.target.bindlessImages && !rebased.request.target.float64DenormPreserve &&
            !rebased.request.context.convertedSamples && !rebased.request.context.layerRowSamples &&
            rebased.request.context.waveSize == 64, "origin target flags survived local retargeting");
    auto sharedAtomics = request;
    sharedAtomics.target.sharedInt64Atomics = true;
    auto exactAtomics = exact;
    exactAtomics.request = RequestSerializer{}.Serialize(sharedAtomics);
    exactAtomics.id = PipelineRequestInputId(exactAtomics);
    Require(exactAtomics.id != exact.id && RequestSerializer{}.Deserialize(exactAtomics.request).request.target.sharedInt64Atomics,
        "a stored request lost the shared 64-bit atomics of its target");
    auto withoutAtomics = destination;
    withoutAtomics.sharedInt64Atomics = false;
    Require(!DecodePipelineInputForTarget(exactAtomics, withoutAtomics).request.target.sharedInt64Atomics &&
            DecodePipelineInputForTarget(exact, destination).request.target.sharedInt64Atomics,
        "shared 64-bit atomics do not follow the local target");

    const auto encoded = MakePortableComputeInput(request, origin, expected, true, false);
    Require(MakePortableComputeInput(sharedAtomics, origin, expected, true, false).id == encoded.id, "portable ID depends on shared 64-bit atomics");
    request.target = destination;
    Require(MakePortableComputeInput(request, origin, expected, true, false).id == encoded.id, "portable ID depends on the origin target");
    Require(AppendPortableComputeInput(path, encoded), "portable compute was not appended");
    Require(!AppendPortableComputeInput(path, encoded), "portable compute was appended twice");
    const auto withoutPush = MakePortableComputeInput(request, origin, expected, false, false);
    Require(AppendPortableComputeInput(path, withoutPush), "another push-constant mode was discarded");
    const auto loaded = ReadPipelineInputs(path);
    Require(loaded.headerValid && loaded.records == 2 && loaded.skipped.empty() && loaded.portableCompute.size() == 2,
        "portable compute records were not read");
    const auto& portable = loaded.portableCompute.front();
    Require(portable.id == encoded.id && portable.pushConstants && portable.shaderSha256 == ShaderCodeSha256(code),
        "portable metadata changed");
    const auto stripped = RequestSerializer{}.Deserialize(portable.request);
    Require(stripped.request.shader.code.empty() && stripped.request.shader.header.empty() &&
            stripped.request.shader.codeAddress == 0 && stripped.request.shader.headerAddress == 0 &&
            stripped.request.context.memory.size() == 1 && stripped.request.context.memory.front().guestAddress == 0x7000,
        "the serialized request retains shader data");

    const ShaderBinary relocated{ShaderStage::Compute, 0x24000, code, 0x25000, headerBytes};
    const PortableLocalShader localShader{relocated, PortableShaderSource::Registered, ShaderCodeSha256(relocated.code), expected};
    const auto resolved = ResolvePortableComputeInput(portable, &localShader, destination, false);
    Require(resolved.Ok(), "a shader could not resolve at a new address");
    Require(resolved.request->request.shader.codeAddress == relocated.codeAddress &&
            resolved.request->request.shader.headerAddress == relocated.headerAddress &&
            resolved.request->request.shader.code.data() == code.data() &&
            resolved.request->request.shader.header.data() == headerBytes.data() &&
            resolved.request->request.target.maxImageArrayLayers == destination.maxImageArrayLayers &&
            !stripped.request.target.sharedInt64Atomics && resolved.request->request.target.sharedInt64Atomics,
        "resolved compute shader did not relocate or inject local target");
    const auto resolvedWithoutAtomics = ResolvePortableComputeInput(portable, &localShader, withoutAtomics, false);
    Require(resolvedWithoutAtomics.Ok() && !resolvedWithoutAtomics.request->request.target.sharedInt64Atomics && resolved.request->request.target.sharedInt64Atomics,
        "a resolved compute shader does not take shared 64-bit atomics from the local target");

    Require(ResolvePortableComputeInput(portable, nullptr, destination, false).status == PortableResolveStatus::MissingShader,
        "missing compute shader did not report MissingShader");
    auto wrongAbi = localShader;
    wrongAbi.guestAbi[0] ^= 1;
    Require(ResolvePortableComputeInput(portable, &wrongAbi, destination, false).status == PortableResolveStatus::AbiMismatch,
        "different guest ABI did not report AbiMismatch");
    Require(ResolvePortableComputeInput(portable, &localShader, destination, true).status == PortableResolveStatus::IsaMismatch,
        "different guest ISA did not report IsaMismatch");

    auto wrongDigest = localShader;
    wrongDigest.digest[0] ^= 1;
    Require(ResolvePortableComputeInput(portable, &wrongDigest, destination, false).status == PortableResolveStatus::ShaderMismatch,
        "wrong shader digest did not report ShaderMismatch");
    auto wrongStageShader = localShader;
    wrongStageShader.binary.stage = ShaderStage::Fragment;
    Require(ResolvePortableComputeInput(portable, &wrongStageShader, destination, false).status == PortableResolveStatus::ShaderMismatch,
        "wrong local shader stage did not report ShaderMismatch");
    auto badOffsetInput = portable;
    badOffsetInput.entryOffset = static_cast<std::uint32_t>(relocated.code.size_bytes());
    Require(ResolvePortableComputeInput(badOffsetInput, &localShader, destination, false).status == PortableResolveStatus::ShaderMismatch,
        "out-of-bounds compute entry offset did not report ShaderMismatch");
    auto staleOffsetInput = portable;
    staleOffsetInput.entryOffset = 4;
    Require(ResolvePortableComputeInput(staleOffsetInput, &localShader, destination, false).status == PortableResolveStatus::InvalidRecord,
        "mutated compute entry offset resolved under old ID");

    auto truncatedRequest = portable;
    truncatedRequest.request = "corrupted-request-payload";
    Require(ResolvePortableComputeInput(truncatedRequest, &localShader, destination, false).status == PortableResolveStatus::InvalidRecord,
        "corrupted compute request did not report InvalidRecord");

    auto overlappingRequest = stripped.request;
    const std::array localOverlap{MemoryRegion{relocated.codeAddress + 4u, std::as_bytes(std::span(code).subspan(1))}};
    overlappingRequest.context.memory = localOverlap;
    auto overlappingInput = portable;
    overlappingInput.request = RequestSerializer{}.Serialize(overlappingRequest);
    overlappingInput.id = PortableComputeInputId(overlappingInput);
    Require(ResolvePortableComputeInput(overlappingInput, &localShader, destination, false).status == PortableResolveStatus::InvalidRecord,
        "relocated compute memory overlap did not report InvalidRecord");

    auto embeddedRequest = stripped.request;
    embeddedRequest.shader = origin;
    auto embeddedInput = portable;
    embeddedInput.request = RequestSerializer{}.Serialize(embeddedRequest);
    embeddedInput.id = PortableComputeInputId(embeddedInput);
    Require(ResolvePortableComputeInput(embeddedInput, &localShader, destination, false).status == PortableResolveStatus::InvalidRecord,
        "compute request with embedded shader code did not report InvalidRecord");

    auto staleRequestInput = portable;
    auto staleRequest = stripped.request;
    staleRequest.context.waveSize = 32;
    staleRequestInput.request = RequestSerializer{}.Serialize(staleRequest);
    Require(ResolvePortableComputeInput(staleRequestInput, &localShader, destination, false).status == PortableResolveStatus::InvalidRecord,
        "mutated compute request resolved under old ID");

    const std::array overlapping{MemoryRegion{origin.codeAddress + 4u, std::as_bytes(std::span(code).subspan(1))}};
    request.context.memory = overlapping;
    RequireRejected([&] { static_cast<void>(MakePortableComputeInput(request, origin, expected, true, false)); },
        "a captured slice of the shader code was accepted");

    std::ifstream file(path, std::ios::binary);
    const std::string stored((std::istreambuf_iterator<char>(file)), {});
    const auto absent = [&](std::string_view bytes) {
        const auto words = std::as_bytes(std::span(code));
        return bytes.find({reinterpret_cast<const char*>(words.data()), words.size()}) == std::string_view::npos &&
            bytes.find(header) == std::string_view::npos &&
            bytes.find({reinterpret_cast<const char*>(&origin.codeAddress), sizeof(origin.codeAddress)}) == std::string_view::npos &&
            bytes.find({reinterpret_cast<const char*>(&origin.headerAddress), sizeof(origin.headerAddress)}) == std::string_view::npos;
    };
    Require(absent(stored), "a binary field contains the code, header, or addresses");
    constexpr std::string_view frameMagic = "\x28\xb5\x2f\xfd";
    std::size_t frames = 0;
    for (std::size_t offset = stored.find(frameMagic); offset != std::string::npos; offset = stored.find(frameMagic, offset + 1)) {
        const auto* frame = stored.data() + offset;
        const auto length = ZSTD_findFrameCompressedSize(frame, stored.size() - offset);
        Require(!ZSTD_isError(length), "cannot read zstd field");
        const auto size = ZSTD_getFrameContentSize(frame, length);
        Require(size < 4096, "unexpected expanded field size");
        std::string expanded(static_cast<std::size_t>(size), '\0');
        Require(ZSTD_decompress(expanded.data(), expanded.size(), frame, length) == expanded.size() &&
            absent(expanded) && expanded == portable.request, "an expanded zstd field retains shader data");
        ++frames;
    }
    Require(frames == 2, "the portable requests were not framed with zstd");
}

void CheckPortableGraphics(const std::filesystem::path& path) {
    using namespace ShaderRecompiler;
    const std::array vertexWords{0xb4f3a24du, 0x738c31aeu, 0xe0a81b42u, 0xd927612au, 0xbf810000u};
    const std::array fragmentWords{0x1c741736u, 0xefb82cbdu, 0x9adf810eu, 0x8ba55fa1u, 0xbf810000u};
    const std::string vertexHeader = "registered-vertex-header";
    const std::string fragmentHeader = "built-in-fragment-header";
    const ShaderBinary vertex{ShaderStage::Vertex, 0x123456789acdef00, vertexWords, 0x223456781acdef00, std::as_bytes(std::span(vertexHeader))};
    const ShaderBinary fragment{ShaderStage::Fragment, 0x323456781acdef00, fragmentWords, 0x423456781acdef00, std::as_bytes(std::span(fragmentHeader))};
    const auto abi = ShaderCodeSha256(std::array{42u});
    PortableLocalShader primary{vertex, PortableShaderSource::Registered, ShaderCodeSha256(vertexWords), abi};
    const std::array linked{PortableLocalShader{fragment, PortableShaderSource::NullPixel, {}, {}}};
    auto entry = vertex;
    entry.codeAddress += 4;
    entry.code = entry.code.subspan(1);
    auto linkedEntry = fragment;
    linkedEntry.codeAddress += 4;
    linkedEntry.code = linkedEntry.code.subspan(1, 3);
    const std::array programs{LinkedProgram{ProgramRole::Fragment, linkedEntry, 16, 8, {}}};
    RecompileRequest request{};
    request.shader = entry;
    request.context.waveSize = 32;
    request.target.maxImageArrayLayers = 2048;
    request.target.fixedPushSlots = true;
    request.graphics.emplace();
    request.graphics->linkedPrograms = programs;
    request.graphics->draw = {0x123456000ull, 24u, 2u, 3u};

    const auto stage = MakePortableStageInput(request, primary, linked, false);
    auto relocatedAddressRequest = request;
    relocatedAddressRequest.graphics->draw.indexAddress += 0x1000;
    const auto relocatedAddressStage = MakePortableStageInput(relocatedAddressRequest, primary, linked, false);
    Require(relocatedAddressStage.id == stage.id && relocatedAddressStage.request == stage.request,
        "relocating draw indexAddress changed the portable stage");

    auto builtInRequest = request;
    builtInRequest.shader = fragment;
    builtInRequest.graphics->linkedPrograms = {};
    const auto builtIn = MakePortableStageInput(builtInRequest, linked.front(), {}, false);
    Require(builtIn.shaderSha256 == PipelineShaderSha256{} && builtIn.guestAbi == PipelineShaderSha256{} &&
        builtIn.shaderSource == PortableShaderSource::NullPixel, "built-in stage contains registered shader keys");

    GraphicsPipelineRecipe graphics{};
    graphics.stages = {{ShaderStage::Vertex, {111, 222}, 0, false}, {ShaderStage::Fragment, {333, 444}, 128, false}};
    graphics.mainLayoutKey = {123};
    graphics.fragmentLayoutKey = {456};
    graphics.splitSets = true;
    graphics.state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    graphics.vertexInput.bindings.push_back({0, 16, VK_VERTEX_INPUT_RATE_VERTEX});
    const std::array refs{PortableGraphicsStageRef{stage.stage, stage.id, 0}, PortableGraphicsStageRef{builtIn.stage, builtIn.id, 128}};
    const auto recipe = MakePortableGraphicsRecipe(graphics, refs);
    graphics.stages.back().generated = true;
    RequireRejected([&] { static_cast<void>(MakePortableGraphicsRecipe(graphics, refs)); }, "generated stage accepted in a portable recipe");
    graphics.stages.back().generated = false;
    auto tooManyAttrs = graphics;
    tooManyAttrs.vertexInput.attributes.assign(65, VkVertexInputAttributeDescription{});
    RequireRejected([&] { static_cast<void>(MakePortableGraphicsRecipe(tooManyAttrs, refs)); },
        "recipe with 65 vertex attributes was accepted");
    auto tooManyBindings = graphics;
    tooManyBindings.vertexInput.bindings.assign(65, VkVertexInputBindingDescription{});
    RequireRejected([&] { static_cast<void>(MakePortableGraphicsRecipe(tooManyBindings, refs)); },
        "recipe with 65 vertex bindings was accepted");
    auto tooManyColors = graphics;
    tooManyColors.state.colors.assign(9, ColorTarget{});
    RequireRejected([&] { static_cast<void>(MakePortableGraphicsRecipe(tooManyColors, refs)); },
        "recipe with 9 color targets was accepted");
    auto tooManyViewports = graphics;
    tooManyViewports.state.extraViewports.assign(MaxViewports, VkViewport{0, 0, 1, 1, 0, 1});
    RequireRejected([&] { static_cast<void>(MakePortableGraphicsRecipe(tooManyViewports, refs)); },
        "recipe with MaxViewports extra viewports was accepted");

    Require(AppendPortableStageInput(path, stage) && AppendPortableStageInput(path, builtIn) &&
        AppendPortableGraphicsRecipe(path, recipe), "portable stage or recipe was not appended");
    Require(!AppendPortableStageInput(path, stage) && !AppendPortableGraphicsRecipe(path, recipe), "portable graphics input was appended twice");
    const auto loaded = ReadPipelineInputs(path);
    Require(loaded.headerValid && loaded.records == 3 && loaded.skipped.empty() &&
        loaded.portableStages.size() == 2 && loaded.portableGraphics.size() == 1, "portable graphics round trip failed");
    const auto& readStage = loaded.portableStages.front();
    Require(readStage.id == stage.id && readStage.entryOffset == 4 && readStage.fixedPushSlots &&
        readStage.linkedShaders == stage.linkedShaders && readStage.linkedShaders.front().wordCount == 3, "portable stage reference changed");
    const auto readRecipe = ResolvePortableGraphicsRecipe(loaded.portableGraphics.front());
    Require(readRecipe.has_value(), "portable graphics recipe failed to resolve");
    Require(loaded.portableGraphics.front().id == recipe.id && loaded.portableGraphics.front().stages == recipe.stages &&
        readRecipe->state.topology == graphics.state.topology && readRecipe->vertexInput.bindings.size() == 1 &&
        readRecipe->vertexInput.bindings.front().stride == 16 && !readRecipe->splitSets && readRecipe->mainLayoutKey.empty() &&
        readRecipe->fragmentLayoutKey.empty() && readRecipe->stages.front().identity.Empty() &&
        readRecipe->stages.back().identity.Empty(), "portable graphics recipe retained device layouts or lost pipeline state");

    auto wrongRecipeId = loaded.portableGraphics.front();
    wrongRecipeId.id[0] ^= 1;
    Require(!ResolvePortableGraphicsRecipe(wrongRecipeId).has_value(), "portable graphics recipe with wrong ID resolved");
    auto malformedRecipe = loaded.portableGraphics.front();
    malformedRecipe.recipeBytes = {std::byte{0xff}, std::byte{0x01}};
    malformedRecipe.id = PortableGraphicsRecipeId(malformedRecipe);
    Require(!ResolvePortableGraphicsRecipe(malformedRecipe).has_value(), "malformed recipe bytes resolved");
    auto dirtyRecipeData = *readRecipe;
    dirtyRecipeData.splitSets = true;
    auto dirtyRecipe = loaded.portableGraphics.front();
    dirtyRecipe.recipeBytes = EncodeGraphicsPipelineRecipe(dirtyRecipeData);
    dirtyRecipe.id = PortableGraphicsRecipeId(dirtyRecipe);
    Require(!ResolvePortableGraphicsRecipe(dirtyRecipe).has_value(), "recipe with splitSets resolved");

    const auto empty = [](const ShaderBinary& binary) {
        return binary.code.empty() && binary.header.empty() && binary.codeAddress == 0 && binary.headerAddress == 0;
    };
    const auto decoded = RequestSerializer{}.Deserialize(readStage.request);
    Require(empty(decoded.request.shader) && empty(decoded.request.graphics->linkedPrograms.front().binary),
        "deserialized portable stage contains a shader binary or its addresses");
    Require(decoded.request.graphics->draw.indexAddress == 0 &&
        decoded.request.graphics->draw.indexCount == 24 &&
        decoded.request.graphics->draw.indexElementBytes == 2 &&
        decoded.request.graphics->draw.instanceCount == 3,
        "portable stage retained draw indexAddress or altered draw parameters");
    const auto builtInDecoded = RequestSerializer{}.Deserialize(loaded.portableStages.back().request);
    Require(empty(builtInDecoded.request.shader), "deserialized built-in binary was embedded");

    auto registeredLinked = linked;
    registeredLinked.front().source = PortableShaderSource::Registered;
    registeredLinked.front().digest = ShaderCodeSha256(fragmentWords);
    registeredLinked.front().guestAbi = ShaderCodeSha256(std::array{17u});
    const auto registeredStage = MakePortableStageInput(request, primary, registeredLinked, false);
    const auto registeredPath = path.parent_path() / "portable-registered-link";
    Require(AppendPortableStageInput(registeredPath, registeredStage), "registered linked stage was not appended");
    const auto withLink = ReadPipelineInputs(registeredPath);
    Require(withLink.headerValid && withLink.skipped.empty() && withLink.portableStages.size() == 1 &&
        withLink.portableStages.front().linkedShaders.front().guestAbi == registeredLinked.front().guestAbi,
        "registered linked stage did not preserve guestAbi in round trip");

    auto badBuiltinLink = linked;
    badBuiltinLink.front().guestAbi = ShaderCodeSha256(std::array{23u});
    RequireRejected([&] { static_cast<void>(MakePortableStageInput(request, primary, badBuiltinLink, false)); },
        "built-in linked shader with non-zero guestAbi was accepted");

    primary.binary.codeAddress += 0x1000;
    primary.binary.headerAddress += 0x2000;
    auto relocated = linked.front();
    relocated.binary.codeAddress += 0x4000;
    relocated.binary.headerAddress += 0x8000;
    const std::array linkedPtrs{&relocated};
    SpirvTarget target{};
    target.fixedPushSlots = true;
    target.maxImageArrayLayers = 128;
    target.subgroupSize = 32;
    const auto resolve = [&](const PortableStageInput& input) {
        return ResolvePortableStageInput(input, &primary, linkedPtrs, target, false);
    };
    const auto resolved = resolve(readStage);
    Require(resolved.Ok(), "portable stage failed to resolve");
    const auto& restored = resolved.request->request.graphics->linkedPrograms.front().binary;
    Require(resolved.request->request.shader.codeAddress == primary.binary.codeAddress + 4 &&
        resolved.request->request.shader.headerAddress == primary.binary.headerAddress &&
        resolved.request->request.shader.code.front() == vertexWords[1] &&
        restored.codeAddress == relocated.binary.codeAddress + 4 && restored.headerAddress == relocated.binary.headerAddress &&
        restored.code.size() == 3 && restored.code.front() == fragmentWords[1] &&
        resolved.request->request.target.maxImageArrayLayers == 128 && resolved.request->request.target.subgroupSize == 32,
        "portable stage resolution did not relocate both binaries or inject the target");
    const auto resolvedBuiltin = ResolvePortableStageInput(builtIn, &relocated, {}, target, false);
    Require(resolvedBuiltin.Ok() && resolvedBuiltin.request->request.shader.codeAddress == relocated.binary.codeAddress,
        "built-in reference did not resolve");

    auto relocatedWithAbi = relocated;
    relocatedWithAbi.guestAbi = ShaderCodeSha256(std::array{29u});
    const std::array relocatedAbiPtrs{&relocatedWithAbi};
    Require(ResolvePortableStageInput(readStage, &primary, relocatedAbiPtrs, target, false).Ok(),
        "built-in linked shader did not use tag-based matching when local guestAbi was non-zero");

    const std::array registeredPtrs{&registeredLinked.front()};
    Require(ResolvePortableStageInput(withLink.portableStages.front(), &primary, registeredPtrs, target, false).Ok(),
        "registered link with matching ABI failed to resolve");
    auto mutatedLinkedAbi = registeredLinked;
    mutatedLinkedAbi.front().guestAbi[0] ^= 1;
    const std::array wrongLinkPtrs{&mutatedLinkedAbi.front()};
    Require(ResolvePortableStageInput(withLink.portableStages.front(), &primary, wrongLinkPtrs, target, false).status ==
            PortableResolveStatus::AbiMismatch,
        "registered link with changed ABI did not report AbiMismatch");
    {
        auto originalPrimary = primary;
        originalPrimary.binary = vertex;
        Require(MakePortableStageInput(request, originalPrimary, mutatedLinkedAbi, false).id != registeredStage.id,
            "changing a registered link ABI did not change the portable stage ID");
    }

    auto dirtyBuiltinRef = readStage;
    dirtyBuiltinRef.linkedShaders.front().guestAbi[0] = 1;
    Require(resolve(dirtyBuiltinRef).status == PortableResolveStatus::InvalidRecord,
        "built-in linked ref with non-zero guestAbi resolved");

    auto staleBuiltinOffset = builtIn;
    staleBuiltinOffset.entryOffset = 4;
    Require(ResolvePortableStageInput(staleBuiltinOffset, &relocated, {}, target, false).status == PortableResolveStatus::InvalidRecord,
        "mutated stage entryOffset resolved under old ID");

    Require(ResolvePortableStageInput(readStage, nullptr, linkedPtrs, target, false).status == PortableResolveStatus::MissingShader,
        "missing primary stage shader did not report MissingShader");
    const std::array nullLinked{static_cast<const PortableLocalShader*>(nullptr)};
    Require(ResolvePortableStageInput(readStage, &primary, nullLinked, target, false).status == PortableResolveStatus::MissingShader,
        "null linked shader did not report MissingShader");
    Require(ResolvePortableStageInput(readStage, &primary, {}, target, false).status == PortableResolveStatus::MissingShader,
        "linked count mismatch did not report MissingShader");

    auto wrongAbi = readStage;
    wrongAbi.guestAbi[0] ^= 1;
    Require(resolve(wrongAbi).status == PortableResolveStatus::AbiMismatch, "incompatible stage ABI did not report AbiMismatch");
    auto wrongIsa = readStage;
    wrongIsa.gcnGuest = true;
    Require(resolve(wrongIsa).status == PortableResolveStatus::IsaMismatch, "incompatible stage ISA did not report IsaMismatch");
    auto wrongSlots = readStage;
    wrongSlots.fixedPushSlots = false;
    Require(resolve(wrongSlots).status == PortableResolveStatus::TargetMismatch, "incompatible push slots did not report TargetMismatch");
    auto wrongDigest = readStage;
    wrongDigest.shaderSha256[0] ^= 1;
    Require(resolve(wrongDigest).status == PortableResolveStatus::ShaderMismatch, "incompatible stage digest did not report ShaderMismatch");
    auto wrongSource = readStage;
    wrongSource.linkedShaders.front().shaderSource = PortableShaderSource::StencilCopy;
    Require(resolve(wrongSource).status == PortableResolveStatus::ShaderMismatch, "incompatible linked source did not report ShaderMismatch");

    auto withIndexAddress = decoded.request;
    withIndexAddress.graphics->draw.indexAddress = 0x2468ace000ull;
    auto dirtyDraw = readStage;
    dirtyDraw.request = RequestSerializer{}.Serialize(withIndexAddress);
    dirtyDraw.id = PortableStageInputId(dirtyDraw);
    Require(resolve(dirtyDraw).status == PortableResolveStatus::InvalidRecord,
        "portable stage with non-zero draw indexAddress resolved");

    auto withCode = decoded.request;
    withCode.graphics->linkedPrograms = programs;
    auto wrongEmbedded = readStage;
    wrongEmbedded.request = RequestSerializer{}.Serialize(withCode);
    wrongEmbedded.id = PortableStageInputId(wrongEmbedded);
    Require(resolve(wrongEmbedded).status == PortableResolveStatus::InvalidRecord,
        "linked shader with embedded code or addresses did not report InvalidRecord");

    const std::array localOverlap{MemoryRegion{relocated.binary.headerAddress + 1, std::as_bytes(std::span(fragmentWords))}};
    withCode = decoded.request;
    withCode.context.memory = localOverlap;
    wrongEmbedded.request = RequestSerializer{}.Serialize(withCode);
    wrongEmbedded.id = PortableStageInputId(wrongEmbedded);
    Require(resolve(wrongEmbedded).status == PortableResolveStatus::InvalidRecord,
        "memory overlap with relocated linked header did not report InvalidRecord");

    auto staleRequestStage = readStage;
    auto withInstances = decoded.request;
    withInstances.graphics->draw.instanceCount = 4;
    staleRequestStage.request = RequestSerializer{}.Serialize(withInstances);
    Require(resolve(staleRequestStage).status == PortableResolveStatus::InvalidRecord,
        "mutated stage request resolved under old ID");

    auto corruptedStage = readStage;
    corruptedStage.request = "corrupted-stage-payload";
    Require(resolve(corruptedStage).status == PortableResolveStatus::InvalidRecord,
        "corrupted stage request did not report InvalidRecord");

    primary.binary = vertex;
    const std::array originalOverlap{MemoryRegion{fragment.codeAddress + 1, std::as_bytes(std::span(fragmentWords))}};
    request.context.memory = originalOverlap;
    RequireRejected([&] { static_cast<void>(MakePortableStageInput(request, primary, linked, false)); },
        "a memory region overlapping linked code was accepted");

    std::ifstream file(path, std::ios::binary);
    const std::string stored((std::istreambuf_iterator<char>(file)), {});
    const auto checkBytes = [&](std::string_view bytes) {
        const auto absent = [&](std::span<const std::byte> sequence) {
            return bytes.find({reinterpret_cast<const char*>(sequence.data()), sequence.size()}) == std::string_view::npos;
        };
        const std::uint64_t drawIndexAddress = 0x123456000ull;
        Require(absent(std::as_bytes(std::span(&drawIndexAddress, 1))),
            "portable stage stored the draw index address");
        for (const auto& binary : {vertex, fragment, entry, linkedEntry}) {
            Require(absent(std::as_bytes(binary.code)) && absent(binary.header) &&
                absent(std::as_bytes(std::span(&binary.codeAddress, 1))) && absent(std::as_bytes(std::span(&binary.headerAddress, 1))),
                "portable stage stored the code, header, or addresses of a shader");
        }
    };
    checkBytes(stored);
    constexpr std::string_view frameMagic = "\x28\xb5\x2f\xfd";
    std::size_t frames = 0;
    for (std::size_t offset = stored.find(frameMagic); offset != std::string::npos; offset = stored.find(frameMagic, offset + 1)) {
        const auto* frame = stored.data() + offset;
        const auto length = ZSTD_findFrameCompressedSize(frame, stored.size() - offset);
        Require(!ZSTD_isError(length), "cannot read portable stage zstd frame");
        const auto size = ZSTD_getFrameContentSize(frame, length);
        Require(size < 4096, "unexpected expanded stage size");
        std::string expanded(static_cast<std::size_t>(size), '\0');
        Require(ZSTD_decompress(expanded.data(), expanded.size(), frame, length) == expanded.size(), "cannot expand stage request");
        checkBytes(expanded);
        Require(expanded == loaded.portableStages.at(frames).request, "expanded stage differs from the loaded request");
        ++frames;
    }
    Require(frames == 2, "portable stage requests were not compressed");
}

template<typename TValue>
std::vector<std::byte> RawField(const TValue& value) {
    const auto bytes = std::as_bytes(std::span(&value, 1));
    return {bytes.begin(), bytes.end()};
}

std::vector<std::byte> CompressedField(const std::string& text) {
    std::vector<std::byte> out(sizeof(std::uint64_t) + ZSTD_compressBound(text.size()));
    const std::uint64_t raw = text.size();
    std::memcpy(out.data(), &raw, sizeof(raw));
    const auto size = ZSTD_compress(out.data() + sizeof(raw), out.size() - sizeof(raw), text.data(), text.size(), 3);
    Require(!ZSTD_isError(size), "could not compress a fixture request");
    out.resize(sizeof(raw) + size);
    return out;
}

void WriteRecords(const std::filesystem::path& path, std::span<const std::vector<std::byte>> records) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    const auto header = EncodePipelineInputsHeader();
    out.write(reinterpret_cast<const char*>(header.data()), static_cast<std::streamsize>(header.size()));
    for (const auto& record : records) out.write(reinterpret_cast<const char*>(record.data()), static_cast<std::streamsize>(record.size()));
    out.close();
    Require(static_cast<bool>(out), "could not write a fixture record");
}

void CheckPortableOutput(const std::filesystem::path& directory) {
    using namespace ShaderRecompiler;
    const std::array code{0xc2bcac0cu, 0xd31f0ab8u, 0x219b32eau, 0xa0eb3a81u, 0xbf810000u};
    const std::string header = "registered-guest-header";
    const ShaderBinary computeBinary{ShaderStage::Compute, 0x3000, code, 0x5000, std::as_bytes(std::span(header))};
    const auto abi = ShaderCodeSha256(std::array{7u});
    RecompileRequest computeRequest{};
    computeRequest.shader = computeBinary;
    computeRequest.context.waveSize = 64;
    computeRequest.context.compute.emplace();
    const PipelineIdentity computeOutput{0x1122334455667788ull, 0x99aabbccddeeff00ull};
    const auto plainCompute = MakePortableComputeInput(computeRequest, computeBinary, abi, true, false);
    const auto outputCompute = MakePortableComputeInput(computeRequest, computeBinary, abi, true, false, computeOutput);
    Require(plainCompute.output.Empty() && outputCompute.output == computeOutput && outputCompute.id == plainCompute.id,
        "the compute output changed the portable ID");

    const std::array vertexWords{0xb4f3a24du, 0x738c31aeu, 0xe0a81b42u, 0xd927612au, 0xbf810000u};
    const std::array fragmentWords{0x1c741736u, 0xefb82cbdu, 0x9adf810eu, 0x8ba55fa1u, 0xbf810000u};
    const std::string vertexHeader = "registered-vertex-header";
    const std::string fragmentHeader = "built-in-fragment-header";
    const ShaderBinary vertex{ShaderStage::Vertex, 0x123456789acdef00, vertexWords, 0x223456781acdef00, std::as_bytes(std::span(vertexHeader))};
    const ShaderBinary fragment{ShaderStage::Fragment, 0x323456781acdef00, fragmentWords, 0x423456781acdef00, std::as_bytes(std::span(fragmentHeader))};
    const PortableLocalShader primary{vertex, PortableShaderSource::Registered, ShaderCodeSha256(vertexWords), abi};
    const std::array linked{PortableLocalShader{fragment, PortableShaderSource::NullPixel, {}, {}}};
    RecompileRequest stageRequest{};
    stageRequest.shader = vertex;
    stageRequest.context.waveSize = 32;
    stageRequest.target.fixedPushSlots = true;
    stageRequest.graphics.emplace();
    const PipelineIdentity stageOutput{0x0102030405060708ull, 0x1112131415161718ull};
    const auto plainStage = MakePortableStageInput(stageRequest, primary, {}, false);
    const auto outputStage = MakePortableStageInput(stageRequest, primary, {}, false, stageOutput);
    auto builtInRequest = stageRequest;
    builtInRequest.shader = fragment;
    const auto builtIn = MakePortableStageInput(builtInRequest, linked.front(), {}, false);
    Require(plainStage.output.Empty() && outputStage.output == stageOutput && outputStage.id == plainStage.id,
        "the stage output changed the portable ID");

    const auto withOutput = directory / "portable-output";
    Require(AppendPortableComputeInput(withOutput, outputCompute) && AppendPortableStageInput(withOutput, outputStage),
        "portable inputs with an output were not appended");
    const auto loaded = ReadPipelineInputs(withOutput);
    Require(loaded.headerValid && loaded.records == 2 && loaded.skipped.empty() && loaded.portableCompute.size() == 1 &&
        loaded.portableStages.size() == 1, "portable inputs with an output were not read");
    Require(loaded.portableCompute.front().output == computeOutput && loaded.portableCompute.front().id == outputCompute.id &&
        loaded.portableStages.front().output == stageOutput && loaded.portableStages.front().id == outputStage.id,
        "a portable output changed in the round trip");

    const auto legacy = directory / "portable-legacy";
    Require(AppendPortableComputeInput(legacy, plainCompute) && AppendPortableStageInput(legacy, plainStage),
        "portable inputs without an output were not appended");
    const auto old = ReadPipelineInputs(legacy);
    Require(old.headerValid && old.records == 2 && old.skipped.empty() && old.portableCompute.size() == 1 &&
        old.portableStages.size() == 1 && old.portableCompute.front().output.Empty() && old.portableStages.front().output.Empty(),
        "a record without an output was not read as before");
    std::ifstream plain(legacy, std::ios::binary);
    std::ifstream tagged(withOutput, std::ios::binary);
    const std::string plainBytes((std::istreambuf_iterator<char>(plain)), {});
    const std::string taggedBytes((std::istreambuf_iterator<char>(tagged)), {});
    Require(taggedBytes.size() == plainBytes.size() + 2 * (sizeof(std::uint64_t) * 2 + 16), "an empty output was stored");

    const std::vector<std::byte> shortOutput(15);
    const auto computeFields = [&](std::vector<std::byte> output) {
        return std::vector<std::pair<std::uint32_t, std::vector<std::byte>>>{
            {static_cast<std::uint32_t>(PipelineInputField::Id), RawField(outputCompute.id)},
            {static_cast<std::uint32_t>(PipelineInputField::Stage), RawField(static_cast<std::uint32_t>(ShaderStage::Compute))},
            {static_cast<std::uint32_t>(PipelineInputField::ShaderSha256), RawField(outputCompute.shaderSha256)},
            {static_cast<std::uint32_t>(PipelineInputField::GuestAbi), RawField(outputCompute.guestAbi)},
            {static_cast<std::uint32_t>(PipelineInputField::EntryOffset), RawField(outputCompute.entryOffset)},
            {static_cast<std::uint32_t>(PipelineInputField::PushConstants), RawField(std::uint8_t{1})},
            {static_cast<std::uint32_t>(PipelineInputField::GuestIsa), RawField(std::uint8_t{0})},
            {static_cast<std::uint32_t>(PipelineInputField::Request), CompressedField(outputCompute.request)},
            {static_cast<std::uint32_t>(PipelineInputField::Output), std::move(output)},
        };
    };
    const auto stageFields = [&](std::vector<std::byte> output) {
        return std::vector<std::pair<std::uint32_t, std::vector<std::byte>>>{
            {static_cast<std::uint32_t>(PipelineInputField::Id), RawField(outputStage.id)},
            {static_cast<std::uint32_t>(PipelineInputField::Stage), RawField(static_cast<std::uint32_t>(ShaderStage::Vertex))},
            {static_cast<std::uint32_t>(PipelineInputField::ShaderSource), RawField(PortableShaderSource::Registered)},
            {static_cast<std::uint32_t>(PipelineInputField::ShaderSha256), RawField(outputStage.shaderSha256)},
            {static_cast<std::uint32_t>(PipelineInputField::GuestAbi), RawField(outputStage.guestAbi)},
            {static_cast<std::uint32_t>(PipelineInputField::EntryOffset), RawField(outputStage.entryOffset)},
            {static_cast<std::uint32_t>(PipelineInputField::GuestIsa), RawField(std::uint8_t{0})},
            {static_cast<std::uint32_t>(PipelineInputField::FixedPushSlots), RawField(std::uint8_t{1})},
            {static_cast<std::uint32_t>(PipelineInputField::LinkedShaders), RawField(std::uint32_t{0})},
            {static_cast<std::uint32_t>(PipelineInputField::Request), CompressedField(outputStage.request)},
            {static_cast<std::uint32_t>(PipelineInputField::Output), std::move(output)},
        };
    };
    const auto bad = directory / "portable-bad-output";
    const std::array records{
        EncodePipelineInputRecord(PipelineInputKind::PortableCompute, PipelineInputsRecordVersion, computeFields(shortOutput)),
        EncodePipelineInputRecord(PipelineInputKind::PortableStage, PipelineInputsRecordVersion, stageFields(shortOutput)),
    };
    WriteRecords(bad, records);
    const auto rejected = ReadPipelineInputs(bad);
    Require(rejected.records == 2 && rejected.portableCompute.empty() && rejected.portableStages.empty() &&
        rejected.skipped.size() == 2 && rejected.skipped.contains("unreadable: malformed portable compute output") &&
        rejected.skipped.contains("unreadable: malformed portable stage output"), "a malformed output was accepted");
    Require(AppendPortableComputeInput(bad, outputCompute) && AppendPortableStageInput(bad, outputStage),
        "an unreadable existing record blocked appending a valid portable record");
    Require(!AppendPortableComputeInput(bad, outputCompute) && !AppendPortableStageInput(bad, outputStage),
        "a valid portable record was appended twice beside an unreadable record");
    const auto recovered = ReadPipelineInputs(bad);
    Require(recovered.records == 4 && recovered.portableCompute.size() == 1 && recovered.portableStages.size() == 1 &&
        recovered.skipped.size() == 2 && recovered.skipped.contains("unreadable: malformed portable compute output") &&
        recovered.skipped.contains("unreadable: malformed portable stage output"),
        "appended valid portable records did not load beside unreadable records");

    auto unknown = computeFields(RawField(computeOutput));
    unknown.emplace_back(99u, std::vector<std::byte>(8));
    const std::array unknownRecords{EncodePipelineInputRecord(PipelineInputKind::PortableCompute, PipelineInputsRecordVersion, unknown)};
    WriteRecords(directory / "portable-unknown-field", unknownRecords);
    const auto unknownRead = ReadPipelineInputs(directory / "portable-unknown-field");
    Require(unknownRead.portableCompute.empty() && unknownRead.skipped.contains("incompatible: unknown field 99"),
        "an unknown field was accepted beside the output");

    GraphicsPipelineRecipe graphics{};
    graphics.stages = {{ShaderStage::Vertex, {111, 222}, 0, false}, {ShaderStage::Fragment, {333, 444}, 128, false}};
    graphics.state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    const PipelineInputId canonical = outputStage.id;
    const PipelineInputId duplicate{canonical[0] ^ 0x55u, canonical[1] + 3u};
    const std::array canonicalRefs{PortableGraphicsStageRef{ShaderStage::Vertex, canonical, 0}, PortableGraphicsStageRef{ShaderStage::Fragment, builtIn.id, 128}};
    const std::array duplicateRefs{PortableGraphicsStageRef{ShaderStage::Vertex, duplicate, 0}, PortableGraphicsStageRef{ShaderStage::Fragment, builtIn.id, 128}};
    const auto first = MakePortableGraphicsRecipe(graphics, canonicalRefs);
    auto second = MakePortableGraphicsRecipe(graphics, duplicateRefs);
    Require(first.id == PortableGraphicsRecipeId(first) && second.id == PortableGraphicsRecipeId(second) && first.id != second.id,
        "graphics recipes with different stage IDs share an ID");
    for (auto& stage : second.stages) {
        if (stage.stageInputId == duplicate) stage.stageInputId = canonical;
    }
    second.id = PortableGraphicsRecipeId(second);
    Require(second.id == first.id && second.stages == first.stages, "remapped graphics recipes did not converge on one ID");
}

void CheckReservedKindsRejected(const std::filesystem::path& path) {
    using namespace ShaderRecompiler;
    const std::array code{0xc2bcac0cu, 0xd31f0ab8u, 0x219b32eau, 0xa0eb3a81u, 0xbf810000u};
    const std::string header = "registered-guest-header";
    const ShaderBinary binary{ShaderStage::Compute, 0x3000, code, 0x5000, std::as_bytes(std::span(header))};
    RecompileRequest request{};
    request.shader = binary;
    request.context.waveSize = 64;
    request.context.compute.emplace();
    const auto valid = MakePortableComputeInput(request, binary, ShaderCodeSha256(std::array{9u}), true, false);
    const std::array<std::pair<std::uint32_t, std::vector<std::byte>>, 1> payload{{
        {static_cast<std::uint32_t>(PipelineInputField::Id), RawField(valid.id)},
    }};
    const std::array reservedKinds{4u, 5u, 15u, 19u};
    std::vector<std::vector<std::byte>> records;
    records.push_back(EncodePortableComputeInput(valid));
    for (const auto reserved : reservedKinds) {
        records.push_back(EncodePipelineInputRecord(static_cast<PipelineInputKind>(reserved), PipelineInputsRecordVersion, payload));
    }
    records.push_back(EncodePipelineInputCompute({ComputePipelineInputId(valid.id), valid.id, true, {}}));
    WriteRecords(path, records);

    const auto loaded = ReadPipelineInputs(path);
    Require(loaded.headerValid && loaded.records == 6 && loaded.portableCompute.size() == 1 && loaded.compute.size() == 1,
        "reserved kinds corrupted adjacent valid records");
    for (const auto reserved : reservedKinds) {
        const auto key = "incompatible: unknown record kind " + std::to_string(reserved);
        Require(loaded.skipped.contains(key) && loaded.skipped.at(key) == 1, "reserved record kind was not rejected");
    }
}

void CheckPortableBatchAndBudget(const std::filesystem::path& directory) {
    using namespace ShaderRecompiler;
    const std::array code{0xc2bcac0cu, 0xd31f0ab8u, 0x219b32eau, 0xa0eb3a81u, 0xbf810000u};
    const std::string header = "registered-guest-header";
    const auto headerBytes = std::as_bytes(std::span(header));
    const ShaderBinary computeBinary{ShaderStage::Compute, 0x3000, code, 0x5000, headerBytes};
    const auto abi = ShaderCodeSha256(std::array{31u});
    RecompileRequest computeRequest{};
    computeRequest.shader = computeBinary;
    computeRequest.context.waveSize = 64;
    computeRequest.context.compute.emplace();
    const auto computeA = MakePortableComputeInput(computeRequest, computeBinary, abi, true, false);
    const auto computeB = MakePortableComputeInput(computeRequest, computeBinary, abi, false, false);

    const std::array vertexWords{0xb4f3a24du, 0x738c31aeu, 0xe0a81b42u, 0xd927612au, 0xbf810000u};
    const std::array fragmentWords{0x1c741736u, 0xefb82cbdu, 0x9adf810eu, 0x8ba55fa1u, 0xbf810000u};
    const std::string vertexHeader = "registered-vertex-header";
    const std::string fragmentHeader = "built-in-fragment-header";
    const ShaderBinary vertex{ShaderStage::Vertex, 0x10000, vertexWords, 0x20000, std::as_bytes(std::span(vertexHeader))};
    const ShaderBinary fragment{ShaderStage::Fragment, 0x30000, fragmentWords, 0x40000, std::as_bytes(std::span(fragmentHeader))};
    const PortableLocalShader primary{vertex, PortableShaderSource::Registered, ShaderCodeSha256(vertexWords), abi};
    const PortableLocalShader builtInShader{fragment, PortableShaderSource::NullPixel, {}, {}};
    RecompileRequest stageRequest{};
    stageRequest.shader = vertex;
    stageRequest.context.waveSize = 32;
    stageRequest.target.fixedPushSlots = true;
    stageRequest.graphics.emplace();
    const auto stage = MakePortableStageInput(stageRequest, primary, {}, false);
    auto builtInRequest = stageRequest;
    builtInRequest.shader = fragment;
    const auto builtIn = MakePortableStageInput(builtInRequest, builtInShader, {}, false);

    GraphicsPipelineRecipe graphics{};
    graphics.stages = {{ShaderStage::Vertex, {111, 222}, 0, false}, {ShaderStage::Fragment, {333, 444}, 128, false}};
    graphics.state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    const std::array refs{PortableGraphicsStageRef{stage.stage, stage.id, 0}, PortableGraphicsStageRef{builtIn.stage, builtIn.id, 128}};
    const auto recipe = MakePortableGraphicsRecipe(graphics, refs);

    const auto batchPath = directory / "portable-batch";
    const std::array firstCompute{computeA, computeA, computeB};
    const std::array firstStages{stage, stage, builtIn};
    const std::array firstGraphics{recipe, recipe};
    Require(AppendPortableInputs(batchPath, firstCompute, firstStages, firstGraphics) == 5,
        "batch append added the wrong count of unique portable records");
    Require(AppendPortableInputs(batchPath, firstCompute, firstStages, firstGraphics) == 0,
        "batch append duplicated already-present portable records");
    const auto loadedBatch = ReadPipelineInputs(batchPath);
    Require(loadedBatch.headerValid && loadedBatch.records == 5 && loadedBatch.skipped.empty() &&
        loadedBatch.portableCompute.size() == 2 && loadedBatch.portableStages.size() == 2 &&
        loadedBatch.portableGraphics.size() == 1,
        "batch appended portable records did not round trip");

    SetPipelineInputsReadLimitForTest(std::size_t{8} << 20u);
    std::vector<std::vector<std::byte>> records;
    records.reserve(9);
    {
        std::vector<std::byte> largeMemory(std::size_t{45} << 14u, std::byte{0});
        for (unsigned i = 0; i < 8; ++i) {
            largeMemory[0] = static_cast<std::byte>(i);
            const std::array regions{MemoryRegion{0x7000, largeMemory}};
            computeRequest.context.memory = regions;
            const auto entry = MakePortableComputeInput(computeRequest, computeBinary, abi, true, false);
            records.push_back(EncodePortableComputeInput(entry));
        }
    }
    PipelineInputRequest legacyRequest{};
    legacyRequest.request.assign(std::size_t{40} << 14u, 'L');
    legacyRequest.id = PipelineRequestInputId(legacyRequest);
    records.push_back(EncodePipelineInputRequest(legacyRequest));
    const auto budgetPath = directory / "portable-budget";
    WriteRecords(budgetPath, records);
    records.clear();
    const auto budgeted = ReadPipelineInputs(budgetPath);
    Require(budgeted.headerValid && budgeted.records == 9 && budgeted.requests.size() == 1 &&
        budgeted.requests.front().id == legacyRequest.id && budgeted.portableCompute.size() == 7 &&
        budgeted.skipped.size() == 1 &&
        budgeted.skipped.contains("unreadable: pipeline input records exceed the 8 MiB a read holds in memory") &&
        budgeted.skipped.at("unreadable: pipeline input records exceed the 8 MiB a read holds in memory") == 1 &&
        SkipsOnlyPortableInputs(budgeted, "unreadable: pipeline input records exceed the 8 MiB a read holds in memory") &&
        !SkipsOnlyPortableInputs(budgeted, "unreadable: torn tail"),
        "portable records displaced a legacy request under the 8 MiB budget");

    const auto sizedCompute = [&](char tag, std::size_t bytes) {
        auto input = computeA;
        input.request.assign(bytes, tag);
        input.id = PortableComputeInputId(input);
        return input;
    };
    const auto legacyChunk = [](char tag, std::size_t bytes) {
        PipelineInputRequest request{};
        request.request.assign(bytes, tag);
        request.id = PipelineRequestInputId(request);
        return request;
    };
    constexpr std::size_t chunk = std::size_t{64} << 14u;
    constexpr auto budgetSkip = "unreadable: pipeline input records exceed the 8 MiB a read holds in memory";

    {
        std::vector<std::vector<std::byte>> records;
        for (char tag = 'a'; tag < 'h'; ++tag) records.push_back(EncodePipelineInputRequest(legacyChunk(tag, chunk)));
        const auto displaced = sizedCompute('C', std::size_t{40} << 14u);
        const auto retained = sizedCompute('A', std::size_t{10} << 14u);
        records.push_back(EncodePortableComputeInput(displaced));
        records.push_back(EncodePortableComputeInput(retained));
        records.push_back(EncodePipelineInputRequest(legacyChunk('z', std::size_t{30} << 14u)));
        records.push_back(EncodePortableComputeInput(retained));
        const auto path = directory / "portable-displaced-retained";
        WriteRecords(path, records);
        const auto loaded = ReadPipelineInputs(path);
        Require(loaded.headerValid && loaded.requests.size() == 8 && loaded.portableCompute.size() == 1 &&
            loaded.portableCompute.front().id == retained.id && !loaded.skipped.contains("duplicate: record held twice") &&
            loaded.skipped.contains(budgetSkip) && loaded.skipped.at(budgetSkip) == 2,
            "a portable record displaced by a legacy request was not retained again when space returned");
    }

    {
        std::vector<std::vector<std::byte>> records;
        for (char tag = 'a'; tag < 'h'; ++tag) records.push_back(EncodePipelineInputRequest(legacyChunk(tag, chunk)));
        const auto displaced = sizedCompute('D', std::size_t{50} << 14u);
        const auto deferred = sizedCompute('R', std::size_t{30} << 14u);
        records.push_back(EncodePortableComputeInput(displaced));
        records.push_back(EncodePortableComputeInput(deferred));
        records.push_back(EncodePipelineInputRequest(legacyChunk('z', std::size_t{15} << 14u)));
        records.push_back(EncodePortableComputeInput(deferred));
        const auto path = directory / "portable-budget-rejected-retained";
        WriteRecords(path, records);
        const auto loaded = ReadPipelineInputs(path);
        Require(loaded.headerValid && loaded.requests.size() == 8 && loaded.portableCompute.size() == 1 &&
            loaded.portableCompute.front().id == deferred.id && !loaded.skipped.contains("duplicate: record held twice") &&
            loaded.skipped.contains(budgetSkip) && loaded.skipped.at(budgetSkip) == 2,
            "a portable record rejected by the budget was not retained after space returned");
    }

    {
        const auto retained = sizedCompute('K', std::size_t{1} << 14u);
        std::vector<std::vector<std::byte>> records;
        records.push_back(EncodePortableComputeInput(retained));
        records.push_back(EncodePortableComputeInput(retained));
        const auto path = directory / "portable-held-twice";
        WriteRecords(path, records);
        const auto loaded = ReadPipelineInputs(path);
        Require(loaded.headerValid && loaded.portableCompute.size() == 1 && loaded.portableCompute.front().id == retained.id &&
            loaded.skipped.contains("duplicate: record held twice") && loaded.skipped.at("duplicate: record held twice") == 1 &&
            !loaded.skipped.contains(budgetSkip),
            "a retained portable record repeated in the store was not skipped as a duplicate");
    }
    SetPipelineInputsReadLimitForTest(std::size_t{512} << 20u);
}

void SetInputStoreLimit(const char* mebibytes) {
#ifdef _WIN32
    _putenv_s("APS5_PIPELINE_INPUTS_MAX_MIB", mebibytes);
#else
    if (*mebibytes != '\0') setenv("APS5_PIPELINE_INPUTS_MAX_MIB", mebibytes, 1);
    else unsetenv("APS5_PIPELINE_INPUTS_MAX_MIB");
#endif
}

std::string FileBytes(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

void WriteFormat3Records(const std::filesystem::path& path, std::span<const std::vector<std::byte>> records) {
    constexpr std::size_t hashedBytes = 2 * sizeof(std::uint32_t) + 2 * sizeof(std::uint64_t);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    const std::array<std::uint32_t, 4> header{PipelineInputsMagic, 3u, 0u, 0u};
    out.write(reinterpret_cast<const char*>(header.data()), sizeof(header));
    for (const auto& record : records) {
        const auto payload = std::span(record).subspan(hashedBytes + sizeof(std::uint64_t));
        out.write(reinterpret_cast<const char*>(record.data()), hashedBytes);
        out.write(reinterpret_cast<const char*>(payload.data()), static_cast<std::streamsize>(payload.size()));
    }
    out.close();
    Require(static_cast<bool>(out), "could not write a format 3 fixture");
}

void CheckBothFamilies(const std::filesystem::path& directory) {
    using namespace ShaderRecompiler;
    const std::array code{0xc2bcac0cu, 0xd31f0ab8u, 0x219b32eau, 0xa0eb3a81u, 0xbf810000u};
    const std::string header = "registered-guest-header";
    const auto headerBytes = std::as_bytes(std::span(header));
    const ShaderBinary computeBinary{ShaderStage::Compute, 0x3000, code, 0x5000, headerBytes};
    const ShaderBinary vertexBinary{ShaderStage::Vertex, 0x3000, code, 0x5000, headerBytes};
    const auto abi = ShaderCodeSha256(std::array{41u});
    RecompileRequest computeRequest{};
    computeRequest.shader = computeBinary;
    computeRequest.context.waveSize = 64;
    computeRequest.context.compute.emplace();
    RecompileRequest stageRequest{};
    stageRequest.shader = vertexBinary;
    stageRequest.context.waveSize = 32;
    stageRequest.graphics.emplace();
    const auto portableCompute = MakePortableComputeInput(computeRequest, computeBinary, abi, true, false);
    const auto otherCompute = MakePortableComputeInput(computeRequest, computeBinary, abi, false, false);
    const auto portableStage = MakePortableStageInput(stageRequest, {vertexBinary, PortableShaderSource::Registered, ShaderCodeSha256(code), abi}, {}, false);

    GraphicsPipelineRecipe recipe{};
    recipe.stages.push_back({ShaderStage::Vertex, {17u, 19u}, 0, false});
    const std::array refs{PortableGraphicsStageRef{ShaderStage::Vertex, portableStage.id, 0}};
    const auto portableGraphics = MakePortableGraphicsRecipe(recipe, refs);

    PipelineInputRequest request{};
    request.request = "translation request beside portable records";
    request.id = PipelineRequestInputId(request);
    const PipelineInputCompute compute{ComputePipelineInputId(request.id), request.id, true, {}};
    PipelineInputGraphics graphics;
    graphics.recipeFormat = PipelineInputsRecipeVersion;
    graphics.recipe = EncodeGraphicsPipelineRecipe(recipe);
    graphics.stages.emplace_back().output = recipe.stages.front().identity;
    recipe.stages.front().identity = {};
    graphics.id = GraphicsPipelineInputId(graphics.stages, EncodeGraphicsPipelineRecipe(recipe));

    std::vector<std::vector<std::byte>> records{
        EncodePortableComputeInput(portableCompute), EncodePipelineInputRequest(request),
        EncodePortableStageInput(portableStage), EncodePipelineInputCompute(compute),
        EncodePortableGraphicsRecipe(portableGraphics), EncodePipelineInputGraphics(graphics),
    };
    const auto requireBoth = [&](const PipelineInputsContents& contents, std::uint32_t format, std::size_t portable, const char* message) {
        Require(contents.headerValid && contents.format == format && contents.validBytes == contents.bytes &&
            contents.requests.size() == 1 && contents.requests.front().id == request.id && contents.requests.front().request == request.request &&
            contents.compute.size() == 1 && contents.compute.front().id == compute.id &&
            contents.graphics.size() == 1 && contents.graphics.front().id == graphics.id && contents.graphics.front().recipe == graphics.recipe &&
            contents.portableCompute.size() == portable && contents.portableCompute.front().id == portableCompute.id &&
            contents.portableStages.size() == 1 && contents.portableStages.front().id == portableStage.id &&
            contents.portableGraphics.size() == 1 && contents.portableGraphics.front().id == portableGraphics.id, message);
    };

    const auto current = directory / "both-families";
    WriteRecords(current, records);
    const auto loaded = ReadPipelineInputs(current);
    requireBoth(loaded, PipelineInputsFormat, 1, "a store with both record families did not load");
    Require(loaded.skipped.empty() && !loaded.recordErrors, "a store with both record families reported a skipped record");

    const auto older = directory / "both-families-format-3";
    WriteFormat3Records(older, records);
    const auto olderLoaded = ReadPipelineInputs(older);
    requireBoth(olderLoaded, 3u, 1, "a format 3 store with both record families did not load");
    Require(olderLoaded.skipped.empty() && !olderLoaded.recordErrors, "a format 3 store reported a skipped record");
    Require(!AppendPortableComputeInput(older, portableCompute) && ReadPipelineInputs(older).format == 3u,
        "a duplicate portable record rewrote a format 3 store");
    Require(AppendPortableComputeInput(older, otherCompute), "a portable record was not appended to a format 3 store");
    const auto extended = ReadPipelineInputs(older);
    requireBoth(extended, PipelineInputsFormat, 2, "appending to a format 3 store lost an earlier record");
    Require(extended.skipped.empty() && extended.records == records.size() + 1, "appending to a format 3 store changed its records");

    const std::array<std::pair<std::uint32_t, std::vector<std::byte>>, 1> payload{{
        {static_cast<std::uint32_t>(PipelineInputField::Id), RawField(request.id)},
    }};
    records.push_back(EncodePipelineInputRecord(static_cast<PipelineInputKind>(19u), PipelineInputsRecordVersion, payload));
    WriteFormat3Records(older, records);
    const auto unknown = ReadPipelineInputs(older);
    requireBoth(unknown, 3u, 1, "an unknown kind hid the records of a format 3 store");
    Require(unknown.recordErrors && unknown.skipped.size() == 1 && unknown.skipped.contains("incompatible: unknown record kind 19"),
        "an unknown kind in a format 3 store was not reported");
    Require(UpgradeLockedPipelineInputs(older) && !UpgradeLockedPipelineInputs(older), "a format 3 store was not upgraded once");
    WriteRecords(current, records);
    Require(FileBytes(older) == FileBytes(current), "an upgraded store differs from one written in the current format");

    WriteFormat3Records(older, records);
    {
        std::ofstream out(older, std::ios::binary | std::ios::app);
        out.put('x');
    }
    const auto damaged = FileBytes(older);
    RequireRejected([&] { UpgradeLockedPipelineInputs(older); }, "a format 3 store with a torn tail was upgraded");
    RequireRejected([&] { static_cast<void>(AppendPortableComputeInput(older, otherCompute)); }, "a torn format 3 store was extended");
    Require(FileBytes(older) == damaged && ReadPipelineInputs(older).skipped.contains("unreadable: torn tail"), "a refused store was changed");

    std::filesystem::resize_file(older, 2 * sizeof(std::uint32_t));
    Require(ReadPipelineInputs(older).repairableHeader, "a torn format 3 header was not repairable");

    std::vector<std::byte> noise(std::size_t{2} << 20u);
    std::mt19937 random(5u);
    for (auto& value : noise) value = static_cast<std::byte>(random());
    const std::array regions{MemoryRegion{0x70000, noise}};
    computeRequest.context.memory = regions;
    const auto large = MakePortableComputeInput(computeRequest, computeBinary, abi, true, false);
    WriteRecords(current, records);
    const auto before = FileBytes(current);
    SetInputStoreLimit("1");
    RequireRejected([&] { static_cast<void>(AppendPortableComputeInput(current, large)); }, "a portable record passed the store's size limit");
    Require(AppendPortableComputeInput(current, otherCompute), "a portable record that fits the size limit was refused");
    SetInputStoreLimit("");
    Require(FileBytes(current).starts_with(before) && ReadPipelineInputs(current).portableCompute.size() == 2, "a refused portable record changed the store");
    Require(AppendPortableComputeInput(current, large), "a portable record was refused below the size limit");

    const auto started = directory / "portable-generation";
    Require(AppendPortableComputeInput(started, portableCompute), "a portable record did not start a store");
    const auto generation = ReadPipelineInputs(started).generation;
    Require(generation != 0 && AppendPortableComputeInput(started, otherCompute) && ReadPipelineInputs(started).generation == generation,
        "a portable append did not give a new store a generation or changed it later");
    const std::array lost{generation};
    Require(MarkPipelineInputsIncomplete(started, 1u, lost), "the portable store was not marked incomplete");
    const auto marked = ReadPipelineInputs(started);
    Require(marked.portableCompute.size() == 2 && marked.skipped.size() == 1 && !SkipsOnlyPortableInputs(marked, marked.skipped.begin()->first),
        "an interrupted writer's mark was lost or taken for a skipped portable record");
}

void CheckPortablePipelineBound(const std::filesystem::path& directory) {
    using namespace ShaderRecompiler;
    const std::array code{0xc2bcac0cu, 0xd31f0ab8u, 0x219b32eau, 0xa0eb3a81u, 0xbf810000u};
    const std::string header = "registered-guest-header";
    const ShaderBinary computeBinary{ShaderStage::Compute, 0x3000, code, 0x5000, std::as_bytes(std::span(header))};
    const ShaderBinary vertexBinary{ShaderStage::Vertex, 0x3000, code, 0x5000, std::as_bytes(std::span(header))};
    const auto abi = ShaderCodeSha256(std::array{43u});
    const auto compute = [&](std::uint32_t variant, PipelineIdentity output) {
        const std::array data{variant};
        const std::array memory{MemoryRegion{0x70000, std::as_bytes(std::span(data))}};
        RecompileRequest request{};
        request.shader = computeBinary;
        request.context.waveSize = 64;
        request.context.compute.emplace();
        request.context.memory = memory;
        return MakePortableComputeInput(request, computeBinary, abi, true, false, output);
    };
    const auto stage = [&](std::uint32_t instances, PipelineIdentity output) {
        RecompileRequest request{};
        request.shader = vertexBinary;
        request.context.waveSize = 32;
        request.graphics.emplace();
        request.graphics->draw.instanceCount = instances;
        return MakePortableStageInput(request, {vertexBinary, PortableShaderSource::Registered, ShaderCodeSha256(code), abi}, {}, false, output);
    };
    const auto recipe = [](const PortableStageInput& input, VkPrimitiveTopology topology) {
        GraphicsPipelineRecipe graphics{};
        graphics.stages = {{ShaderStage::Vertex, {111, 222}, 0, false}};
        graphics.state.topology = topology;
        const std::array refs{PortableGraphicsStageRef{ShaderStage::Vertex, input.id, 0}};
        return MakePortableGraphicsRecipe(graphics, refs);
    };
    constexpr PipelineIdentity output{5u, 7u};
    std::size_t refused = 0;

    const auto computePath = directory / "portable-compute-bound";
    const std::array first{compute(1u, output), compute(2u, output), compute(3u, output)};
    Require(AppendPortableInputs(computePath, first, {}, {}, &refused) == 2 && refused == 1, "one batch passed the per-pipeline limit");
    const std::array later{compute(4u, output), compute(5u, {5u, 8u}), compute(6u, {}), compute(7u, {}), compute(8u, {})};
    Require(AppendPortableInputs(computePath, later, {}, {}, &refused) == 4 && refused == 1,
        "the per-pipeline limit missed a stored record or counted a record without an output");
    Require(AppendPortableInputs(computePath, std::span(first).first(2), {}, {}, &refused) == 0 && refused == 0, "a duplicate was counted as refused");

    const auto graphicsPath = directory / "portable-graphics-bound";
    const std::array stages{stage(1u, output), stage(2u, output), stage(3u, output)};
    const std::array recipes{recipe(stages[0], VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST), recipe(stages[1], VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST),
        recipe(stages[2], VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST)};
    Require(AppendPortableInputs(graphicsPath, {}, stages, recipes, &refused) == 4 && refused == 2,
        "a third stage tuple of one graphics pipeline was recorded");
    const std::array other{recipe(stages[2], VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP)};
    Require(AppendPortableInputs(graphicsPath, {}, std::span(stages).last(1), other, &refused) == 2 && refused == 0,
        "the first recipe of another graphics pipeline lost its stage to the module limit");
    const auto loaded = ReadPipelineInputs(graphicsPath);
    Require(loaded.skipped.empty() && loaded.portableStages.size() == 3 && loaded.portableGraphics.size() == 3 &&
        std::ranges::all_of(loaded.portableGraphics, [&](const auto& entry) {
            return std::ranges::find(loaded.portableStages, entry.stages.front().stageInputId, &PortableStageInput::id) != loaded.portableStages.end();
        }), "a stored graphics recipe refers to a refused stage");
}

void RehashRecordHeader(std::vector<std::byte>& record) {
    constexpr std::size_t hashedBytes = 2 * sizeof(std::uint32_t) + 2 * sizeof(std::uint64_t);
    const auto hash = ShaderRecompiler::HashBytes(std::span<const std::byte>(record.data(), hashedBytes));
    std::memcpy(record.data() + hashedBytes, &hash, sizeof(hash));
}

void CheckPortableCarry(const std::filesystem::path& directory) {
    using namespace ShaderRecompiler;
    const std::array code{0xc2bcac0cu, 0xd31f0ab8u, 0x219b32eau, 0xa0eb3a81u, 0xbf810000u};
    const std::string header = "registered-guest-header";
    const ShaderBinary computeBinary{ShaderStage::Compute, 0x3000, code, 0x5000, std::as_bytes(std::span(header))};
    const ShaderBinary vertexBinary{ShaderStage::Vertex, 0x3000, code, 0x5000, std::as_bytes(std::span(header))};
    const auto abi = ShaderCodeSha256(std::array{47u});
    constexpr PipelineIdentity output{11u, 13u};
    std::vector<std::byte> noise(std::size_t{2} << 20u);
    std::mt19937 random(7u);
    for (auto& value : noise) value = static_cast<std::byte>(random());
    const std::array regions{MemoryRegion{0x70000, noise}};
    RecompileRequest computeRequest{};
    computeRequest.shader = computeBinary;
    computeRequest.context.waveSize = 64;
    computeRequest.context.compute.emplace();
    const auto shared = MakePortableComputeInput(computeRequest, computeBinary, abi, true, false, output);
    computeRequest.context.memory = regions;
    const auto large = MakePortableComputeInput(computeRequest, computeBinary, abi, true, false, output);
    RecompileRequest stageRequest{};
    stageRequest.shader = vertexBinary;
    stageRequest.context.waveSize = 32;
    stageRequest.graphics.emplace();
    const auto stage = MakePortableStageInput(stageRequest, {vertexBinary, PortableShaderSource::Registered, ShaderCodeSha256(code), abi}, {}, false, output);
    GraphicsPipelineRecipe graphics{};
    graphics.stages = {{ShaderStage::Vertex, {111, 222}, 0, false}};
    const std::array refs{PortableGraphicsStageRef{ShaderStage::Vertex, stage.id, 0}};
    const auto recipe = MakePortableGraphicsRecipe(graphics, refs);
    PipelineInputRequest sourceRequest{};
    sourceRequest.request = "request of the source store";
    sourceRequest.id = PipelineRequestInputId(sourceRequest);
    PipelineInputRequest targetRequest{};
    targetRequest.request = "request of the target store";
    targetRequest.id = PipelineRequestInputId(targetRequest);

    const auto source = directory / "carry-source";
    const std::array sourceRecords{EncodePortableComputeInput(shared), EncodePipelineInputRequest(sourceRequest),
        EncodePortableStageInput(stage), EncodePortableGraphicsRecipe(recipe)};
    WriteRecords(source, sourceRecords);
    const auto requireCarried = [&](const std::filesystem::path& path, const char* message) {
        const auto contents = ReadPipelineInputs(path);
        Require(contents.headerValid && contents.skipped.empty() && contents.validBytes == contents.bytes &&
            contents.portableCompute.size() == 1 && contents.portableCompute.front().id == shared.id && contents.portableCompute.front().request == shared.request &&
            contents.portableStages.size() == 1 && contents.portableStages.front().id == stage.id && contents.portableStages.front().output.Empty() &&
            contents.portableGraphics.size() == 1 && contents.portableGraphics.front().id == recipe.id, message);
        return contents;
    };

    const auto target = directory / "carry-target";
    const std::array targetRecords{EncodePipelineInputRequest(targetRequest), EncodePortableComputeInput(shared)};
    WriteRecords(target, targetRecords);
    const auto intact = FileBytes(target);
    {
        std::ofstream torn(target, std::ios::binary | std::ios::app);
        torn.put('x');
    }
    SetPipelineInputsReadLimitForTest(600u);
    const auto limited = ReadPipelineInputs(source, [](const PipelineInputRequest&) {});
    const auto carried = CarryPortableInputs(source, target);
    SetPipelineInputsReadLimitForTest(std::size_t{512} << 20u);
    Require(!limited.skipped.empty() && std::ranges::all_of(limited.skipped, [&](const auto& entry) { return SkipsOnlyPortableInputs(limited, entry.first); }),
        "the read limit did not drop the portable records of the source");
    Require(carried.carried == 2 && carried.alreadyStored == 1 && carried.lost == 0, "the portable records of a store were not all carried");
    Require(FileBytes(target).starts_with(intact), "carrying portable records changed the target's own records");
    const auto contents = requireCarried(target, "a carried portable record changed or kept the output of the other build");
    Require(contents.requests.size() == 1 && contents.requests.front().id == targetRequest.id, "carrying portable records copied a request without retranslation");
    const auto complete = FileBytes(target);
    const auto again = CarryPortableInputs(source, target);
    Require(again.carried == 0 && again.alreadyStored == 3 && FileBytes(target) == complete, "a second carry changed the target store");

    const auto fresh = directory / "carry-fresh";
    Require(CarryPortableInputs(source, fresh).carried == 3, "portable records were not carried into a new store");
    Require(requireCarried(fresh, "a new store did not hold the carried records").portableCompute.front().output.Empty(), "a carried compute record kept the output of the other build");
    const auto metadata = ReadPipelineInputs(fresh, {}, {}, PipelineInputReadMode::Metadata);
    Require(metadata.portableCompute.size() == 1 && metadata.portableCompute.front().request.empty() && metadata.portableGraphics.front().recipeBytes.empty() &&
        metadata.heldBytes <= 3u * 128u, "a metadata read kept or charged the bodies of portable records");

    const std::array wideRecords{EncodePortableComputeInput(large), EncodePortableStageInput(stage)};
    WriteRecords(source, wideRecords);
    const auto bounded = directory / "carry-bounded";
    SetInputStoreLimit("1");
    const auto partial = CarryPortableInputs(source, bounded);
    SetInputStoreLimit("");
    Require(partial.carried == 1 && partial.lost == 1 && ReadPipelineInputs(bounded).portableStages.size() == 1, "a record above the target's size limit was not reported");

    auto damaged = complete;
    damaged[damaged.size() / 2] ^= 1;
    {
        std::ofstream out(target, std::ios::binary | std::ios::trunc);
        out.write(damaged.data(), static_cast<std::streamsize>(damaged.size()));
    }
    RequireRejected([&] { static_cast<void>(CarryPortableInputs(source, target)); }, "portable records were carried into a damaged store");
    Require(FileBytes(target) == damaged, "a refused carry changed the target store");

    for (const bool torn : {false, true}) {
        WriteFormat3Records(target, targetRecords);
        if (torn) {
            std::ofstream out(target, std::ios::binary | std::ios::app);
            out.put('x');
        }
        WriteFormat3Records(source, sourceRecords);
        Require(CarryPortableInputs(source, target).carried == 2, "portable records were not carried between format 3 stores");
        Require(requireCarried(target, "a format 3 target store was damaged by the carry").format == PipelineInputsFormat, "a format 3 target store was extended without an upgrade");
        Require(FileBytes(target) == complete, "a carry into a format 3 store differs from one into the current format");
    }
    WriteFormat3Records(target, targetRecords);
    Require(UpgradePipelineInputs(target) && FileBytes(target) == intact && !UpgradePipelineInputs(target), "the target store was not upgraded once");
}

void CheckTargetFlagInputs(const std::filesystem::path& path) {
    using namespace ShaderRecompiler;
    for (const auto stage : {ShaderStage::Compute, ShaderStage::Fragment}) {
        std::vector<PipelineInputRequest> inputs;
        std::vector<std::vector<std::byte>> records;
        const auto record = [&](const SpirvTarget& target) {
            RecompileRequest request{};
            request.shader.stage = stage;
            request.context.waveSize = 64;
            if (stage == ShaderStage::Compute) {
                request.context.compute.emplace();
            } else {
                request.context.pixel.emplace();
                request.graphics.emplace();
                request.graphics->specializedImageSelectors = true;
            }
            request.target = target;
            PipelineInputRequest input{};
            input.stage = stage;
            input.request = RequestSerializer{}.Serialize(request);
            input.id = PipelineRequestInputId(input);
            Require(RequestSerializer::Version(input.request) == GraphicsFieldsRequestVersion || (stage == ShaderStage::Compute && !PipelineSpecialization::RuntimeGraphicsFields(false)),
                "a rebuilt graphics stage was not recorded in the graphics fields request version");
            Require(std::ranges::find(inputs, input.id, &PipelineInputRequest::id) == inputs.end(), "a target flag did not change the ID of a recorded input");
            records.push_back(EncodePipelineInputRequest(input));
            inputs.push_back(std::move(input));
        };
        record({});
        for (const auto& flag : GraphicsFieldsTargetFlags) {
            SpirvTarget target{};
            target.*flag.member = true;
            record(target);
        }
        WriteRecords(path, records);
        const auto contents = ReadPipelineInputs(path);
        Require(contents.headerValid && contents.recordErrors == 0 && contents.requests.size() == inputs.size(), "the recorded inputs with target flags were not read");
        for (std::size_t index = 0; index < inputs.size(); ++index) {
            const auto stored = std::ranges::find(contents.requests, inputs[index].id, &PipelineInputRequest::id);
            Require(stored != contents.requests.end() && stored->request == inputs[index].request, "a recorded input with a target flag changed");
            const auto decoded = RequestSerializer{}.Deserialize(stored->request);
            Require(stage == ShaderStage::Compute || decoded.request.graphics->specializedImageSelectors, "a rebuilt graphics stage lost its specialized selectors");
            for (std::size_t position = 0; position < GraphicsFieldsTargetFlags.size(); ++position) {
                const auto member = GraphicsFieldsTargetFlags[position].member;
                const bool set = position + 1u == index;
                Require(decoded.request.target.*member == set, "a recorded input changed a flag of its target");
                SpirvTarget local{};
                local.*member = !set;
                Require(DecodePipelineInputForTarget(*stored, local).request.target.*member == !set, "a retargeted input kept a target flag of its origin");
            }
        }
    }
}

std::string ApplyBindlessField(bool recordedBindless, std::uint64_t recordedValue, bool requestBindless, ShaderRecompiler::SpirvTarget& applied) {
    ShaderRecompiler::SpirvTarget recordedTarget;
    recordedTarget.bindlessImages = recordedBindless;
    auto recorded = PipelineInputTargetFields(recordedTarget);
    const auto field = std::ranges::find_if(recorded, [](const auto& entry) { return entry.first == "bindlessImages"; });
    Require(field != recorded.end(), "the recorded input target lost its bindlessImages field");
    field->second = recordedValue;
    applied = {};
    applied.bindlessImages = requestBindless;
    bool gcnGuestShaders = false;
    return ApplyPipelineInputTarget(recorded, applied, gcnGuestShaders);
}

void VerifyBindlessTargetMatch() {
    ShaderRecompiler::SpirvTarget applied;
    Require(ApplyBindlessField(true, 1u, true, applied).empty() && applied.bindlessImages, "a bindless input target was refused for a bindless request");
    Require(ApplyBindlessField(false, 0u, false, applied).empty() && !applied.bindlessImages, "a non-bindless input target was refused for a non-bindless request");
    Require(ApplyBindlessField(true, 1u, false, applied) == "incompatible: the input target needs bindless images but its request does not", "a bindless input target was accepted for a request without bindless images");
    Require(ApplyBindlessField(false, 0u, true, applied) == "incompatible: the request needs bindless images but its input target does not", "a non-bindless input target was accepted for a bindless request");
    for (const bool requestBindless : {false, true}) {
        Require(ApplyBindlessField(true, 2u, requestBindless, applied) == "unreadable: malformed target bindlessImages", "a malformed bindlessImages field was accepted");
    }
}

}

void CheckRecipesBeforeCountingByte(const std::filesystem::path& root) {
    using namespace ShaderRecompiler;
    const auto file = root / "recipes-before-counting-byte";
    GraphicsPipelineRecipe recipe{};
    recipe.stages = {{ShaderStage::Vertex, {111, 222}, 0, false}};
    const auto recorded = [&](std::uint32_t version, bool countsSamples) {
        PipelineInputGraphics graphics;
        graphics.recipeFormat = version;
        auto canonical = recipe;
        canonical.state.countsSamples = countsSamples;
        graphics.recipe = EncodeGraphicsPipelineRecipe(canonical);
        graphics.stages.emplace_back().output = canonical.stages.front().identity;
        canonical.stages.front().identity = {};
        graphics.id = GraphicsPipelineInputId(graphics.stages, EncodeGraphicsPipelineRecipe(canonical), version);
        return graphics;
    };
    const auto older = recorded(PipelineInputsMinimumRecipeVersion, true);
    const auto current = recorded(PipelineInputsRecipeVersion, true);
    const auto uncounted = recorded(PipelineInputsRecipeVersion, false);
    Require(older.id != current.id && older.recipe == current.recipe && uncounted.recipe != current.recipe, "the recipe versions are not told apart");
    const std::array refs{PortableGraphicsStageRef{ShaderStage::Vertex, {5, 7}, 0}};
    const auto portable = MakePortableGraphicsRecipe(recipe, refs);
    auto firstVersion = EncodePortableGraphicsRecipe(portable);
    std::memcpy(firstVersion.data() + sizeof(std::uint32_t), &PortableGraphicsMinimumRecordVersion, sizeof(PortableGraphicsMinimumRecordVersion));
    RehashRecordHeader(firstVersion);
    const std::array records{EncodePipelineInputGraphics(older), EncodePipelineInputGraphics(uncounted), firstVersion};
    WriteRecords(file, records);
    const auto contents = ReadPipelineInputs(file);
    Require(contents.skipped.empty() && contents.graphics.size() == 2 && contents.graphics.front().id == current.id &&
            contents.graphics.front().recipeFormat == PipelineInputsRecipeVersion && contents.graphics.back().id == uncounted.id &&
            contents.portableGraphics.size() == 1 && contents.portableGraphics.front().id == portable.id,
            "a recipe recorded before the counting byte was not read as a current one");
    const std::array rejected{EncodePipelineInputGraphics(older), EncodePipelineInputGraphics(current), EncodePipelineInputGraphics(recorded(PipelineInputsMinimumRecipeVersion, false)),
        EncodePipelineInputGraphics(recorded(PipelineInputsMinimumRecipeVersion - 1u, true)), EncodePipelineInputGraphics(recorded(PipelineInputsRecipeVersion + 1u, true))};
    WriteRecords(file, rejected);
    const auto refused = ReadPipelineInputs(file);
    Require(refused.graphics.size() == 1 && refused.skipped.at("duplicate: record held twice") == 1 && refused.skipped.at("unreadable: malformed graphics recipe") == 1 &&
            refused.skipped.at("incompatible: graphics recipe format") == 2, "an older recipe with a counting byte or an unknown recipe version was read");
}

void CheckRecordedOptionalTarget(const std::string& name, bool ShaderRecompiler::SpirvTarget::*member) {
    using ShaderRecompiler::SpirvTarget;
    const auto field = [&](const PipelineInputTarget& fields) {
        return std::ranges::find_if(fields, [&](const auto& entry) { return entry.first == name; });
    };
    SpirvTarget enabled{};
    enabled.*member = true;
    const auto withField = PipelineInputTargetFields(enabled);
    const auto recorded = field(withField);
    Require(recorded != withField.end() && recorded->second == 1u, "the recorded target dropped " + name);
    SpirvTarget restored{};
    bool gcnGuestShaders = false;
    const auto applied = ApplyPipelineInputTarget(withField, restored, gcnGuestShaders);
    Require(applied.empty() && restored.*member, "a recorded target with " + name + " was restored without it: '" + applied + "'");

    const auto withoutField = PipelineInputTargetFields(SpirvTarget{});
    Require(field(withoutField) == withoutField.end(), "a target without " + name + " recorded the field, which changes the ID of its record");
    SpirvTarget applyTo{};
    applyTo.*member = true;
    Require(ApplyPipelineInputTarget(withoutField, applyTo, gcnGuestShaders).empty() && !(applyTo.*member),
            "a record without " + name + " kept it from the target it was applied to");

    auto malformed = withField;
    malformed[static_cast<std::size_t>(std::distance(withField.begin(), recorded))].second = 2u;
    Require(ApplyPipelineInputTarget(malformed, restored, gcnGuestShaders) == "unreadable: malformed target " + name,
            "a malformed " + name + " field was accepted");
}

void CheckTargetRecordedBeforeFusedFma() {
    using ShaderRecompiler::SpirvTarget;
    bool gcnGuestShaders = false;
    const auto without = [](PipelineInputTarget fields, std::string_view name) {
        Require(std::erase_if(fields, [&](const auto& entry) { return entry.first == name; }) == 1u, "a target field was not recorded: " + std::string(name));
        return fields;
    };
    const auto fields = PipelineInputTargetFields(SpirvTarget{});
    SpirvTarget applyTo{};
    applyTo.float16FusedFma = true;
    const auto older = ApplyPipelineInputTarget(without(fields, "float16FusedFma"), applyTo, gcnGuestShaders);
    Require(older.empty() && !applyTo.float16FusedFma, "a record made before the fused f16 FMA field was refused or kept the field: '" + older + "'");
    Require(ApplyPipelineInputTarget(without(fields, "float16HostNans"), applyTo, gcnGuestShaders) == "incompatible: input missing: target float16HostNans",
            "a record without the host NaN field was accepted");
    auto malformed = fields;
    std::ranges::find_if(malformed, [](const auto& entry) { return entry.first == "float16FusedFma"; })->second = 2u;
    Require(ApplyPipelineInputTarget(malformed, applyTo, gcnGuestShaders) == "unreadable: malformed target float16FusedFma", "a malformed fused f16 FMA field was accepted");
}

void CheckOlderRecordVersions(const std::filesystem::path& path) {
    using namespace ShaderRecompiler;
    const std::array code{0xc2bcac0cu, 0xd31f0ab8u, 0x219b32eau, 0xa0eb3a81u, 0xbf810000u};
    const std::string header = "registered-guest-header";
    const ShaderBinary binary{ShaderStage::Compute, 0x3000, code, 0x5000, std::as_bytes(std::span(header))};
    RecompileRequest request{};
    request.shader = binary;
    request.context.waveSize = 64;
    request.context.compute.emplace();
    const auto compute = MakePortableComputeInput(request, binary, ShaderCodeSha256(std::array{9u}), true, false);
    GraphicsPipelineRecipe recipe{};
    recipe.stages.push_back({ShaderStage::Vertex, {17u, 19u}, 0, false});
    recipe.state.stages.tessellation = TessellationConfiguration{3u, 3u, 1u, 0u, 2u};
    recipe.state.stages.tessellation->onChip = true;
    const std::array refs{PortableGraphicsStageRef{ShaderStage::Vertex, compute.id, 0}};
    const auto graphics = MakePortableGraphicsRecipe(recipe, refs);
    const auto resolved = ResolvePortableGraphicsRecipe(graphics);
    Require(resolved.has_value() && resolved->state.stages.tessellation.has_value() && resolved->state.stages.tessellation->onChip, "a portable graphics recipe lost on-chip tessellation");
    const auto stamped = [](std::vector<std::byte> record, std::uint32_t version) {
        std::memcpy(record.data() + sizeof(std::uint32_t), &version, sizeof(version));
        RehashRecordHeader(record);
        return record;
    };
    constexpr std::uint32_t olderVersion = PortableGraphicsMinimumRecordVersion - 1u;
    const std::array records{stamped(EncodePortableComputeInput(compute), olderVersion), stamped(EncodePortableGraphicsRecipe(graphics), olderVersion)};
    WriteRecords(path, records);
    const auto older = ReadPipelineInputs(path);
    Require(older.headerValid && older.records == 2 && older.portableCompute.size() == 1 && older.portableCompute.front().id == compute.id, "an older portable compute record was refused");
    Require(older.portableGraphics.empty() && older.skipped.size() == 1 && older.skipped.contains("incompatible: record version " + std::to_string(olderVersion) + " below minimum " + std::to_string(PortableGraphicsMinimumRecordVersion)),
        "a portable graphics record with an older recipe layout was read");
    Require(AppendPortableGraphicsRecipe(path, graphics), "an older portable graphics record kept the current one from being appended");
    const auto current = ReadPipelineInputs(path);
    Require(current.records == 3 && current.portableGraphics.size() == 1 && current.portableGraphics.front().id == graphics.id, "the current portable graphics record was not read beside the older one");
}

int main() try {
    VerifyBindlessTargetMatch();
    const auto root = std::filesystem::temp_directory_path() / ("anyps5-input-codec-" + std::to_string(std::random_device{}()));
    Require(std::filesystem::create_directory(root), "could not create the input store fixture");
    struct Cleanup {
        std::filesystem::path root;
        ~Cleanup() {
            std::error_code error;
            std::filesystem::remove_all(root, error);
        }
    } cleanup{root};
    CheckTargetFlagInputs(root / "target-flag-inputs");
    const auto file = root / "pipeline-inputs";
    PipelineInputRequest request{};
    request.request = "translation request fixture";
    request.switches = {{"APS5_FIXTURE", "1"}};
    request.target = {{"subgroupSize", 32}};
    request.context = {{"waveSize", 64}};
    request.imageViews.emplace_back().effective[0] = 17;
    request.id = PipelineRequestInputId(request);
    Require(request.id == PipelineInputId{0xca39c5ec94edbd81ull, 0x01b8f113243bb34cull},
                 "streamed request hashing changed the persisted request ID");
    const PipelineInputCompute compute{ComputePipelineInputId(request.id), request.id, true, {}};
    auto laterRequest = request;
    laterRequest.sourceVersion = request.sourceVersion + 1;
    auto withoutPushConstants = compute;
    withoutPushConstants.pushConstants = false;
    auto unsupported = EncodePipelineInputCompute(withoutPushConstants);
    const std::uint32_t unsupportedVersion = PipelineInputsRecordVersion + 1;
    std::memcpy(unsupported.data() + sizeof(std::uint32_t), &unsupportedVersion, sizeof(unsupportedVersion));
    RehashRecordHeader(unsupported);
    std::uint64_t goodBytes = 0;
    {
        std::ofstream out(file, std::ios::binary);
        const auto append = [&](const std::vector<std::byte>& bytes) {
            Require(static_cast<bool>(out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))), "could not write fixture");
            goodBytes += bytes.size();
        };
        append(EncodePipelineInputsHeader());
        append(EncodePipelineInputRequest(request));
        append(EncodePipelineInputRequest(laterRequest));
        append(EncodePipelineInputCompute(compute));
        append(EncodePipelineInputCompute(compute));
        append(EncodePipelineInputCompute(withoutPushConstants));
        append(unsupported);
        out.put('x');
    }
    const auto contents = ReadPipelineInputs(file);
    Require(contents.headerValid && contents.format == PipelineInputsFormat && contents.records == 6, "could not read the supported record framing");
    Require(contents.validBytes == goodBytes && contents.bytes == goodBytes + 1 && contents.skipped.contains("unreadable: torn tail"), "the reader did not preserve the valid prefix of a torn store");
    Require(contents.skipped.contains("duplicate: record held twice"), "the reader did not reject a duplicate record");
    const auto rejectedVersion = contents.skipped.find("incompatible: record version " + std::to_string(unsupportedVersion) +
        " above this build's " + std::to_string(PipelineInputsRecordVersion));
    Require(contents.recordErrors && rejectedVersion != contents.skipped.end() && rejectedVersion->second == 1,
            "the reader did not reject the unsupported record version");
    Require(contents.compute.size() == 2 && contents.compute.front().id == compute.id && contents.compute.front().pushConstants &&
            contents.compute.back().id == compute.id && !contents.compute.back().pushConstants, "one push-constant mode was removed as a duplicate");
    Require(contents.requests.size() == 2 && contents.requests.back().id == request.id &&
            contents.requests.back().sourceVersion == laterRequest.sourceVersion, "one source version was removed as a duplicate");
    unsigned streamedRequests = 0;
    const auto streamed = ReadPipelineInputs(file, [&](const PipelineInputRequest& entry) {
        Require(entry.id == request.id && entry.request == request.request, "streamed input did not preserve the request");
        ++streamedRequests;
    });
    Require(streamedRequests == 2 && streamed.requests.empty() && streamed.validBytes == contents.validBytes,
            "streaming the requests changed the valid prefix or retained the decoded body");
    const auto& decoded = contents.requests.front();
    Require(decoded.id == request.id && decoded.request == request.request && decoded.switches == request.switches &&
            decoded.target == request.target && decoded.context == request.context && decoded.imageViews == request.imageViews,
            "request metadata changed during encoding");
    const auto corrupted = root / "corrupted-inputs";
    const auto header = EncodePipelineInputsHeader();
    const auto invalid = [&] {
        auto bytes = EncodePipelineInputCompute(compute);
        bytes[2 * sizeof(std::uint32_t) + sizeof(std::uint64_t)] ^= std::byte{1};
        return bytes;
    }();
    const auto intact = EncodePipelineInputCompute(withoutPushConstants);
    {
        std::ofstream out(corrupted, std::ios::binary);
        for (const auto* bytes : {&header, &invalid, &intact}) {
            out.write(reinterpret_cast<const char*>(bytes->data()), static_cast<std::streamsize>(bytes->size()));
        }
        out.close();
        Require(static_cast<bool>(out), "could not write the checksum fixture");
    }
    const auto checked = ReadPipelineInputs(corrupted);
    Require(checked.headerValid && checked.validBytes == header.size() && checked.recordErrors &&
            checked.skipped.contains("unreadable: record checksum mismatch") &&
            !checked.skipped.contains("unreadable: torn tail"), "the reader treated a corrupt complete record as a repairable tail");
    const auto graphicsFile = root / "graphics-inputs";
    GraphicsPipelineRecipe recipe{};
    recipe.stages.push_back({ShaderRecompiler::ShaderStage::Vertex, {17u, 19u}, 0, false});
    auto clamped = recipe;
    clamped.state.depth.emplace();
    clamped.state.depthBias = true;
    clamped.state.depthBiasClamp = 1.0f;
    const auto clampKey = PipelineInputRecipeId(EncodeGraphicsPipelineRecipe(clamped));
    clamped.state.depthBiasClamp = 2.0f;
    Require(clampKey == PipelineInputRecipeId(EncodeGraphicsPipelineRecipe(clamped)),
                 "equivalent nonzero depth bias clamps consumed separate input caps");
    clamped.state.depthBiasClamp = 0.0f;
    Require(clampKey != PipelineInputRecipeId(EncodeGraphicsPipelineRecipe(clamped)),
                 "clamped and unclamped pipelines shared an input cap");
    PipelineInputGraphics graphics;
    graphics.recipeFormat = PipelineInputsRecipeVersion;
    graphics.recipe = EncodeGraphicsPipelineRecipe(recipe);
    graphics.stages.emplace_back().output = recipe.stages.front().identity;
    recipe.stages.front().identity = {};
    graphics.id = GraphicsPipelineInputId(graphics.stages, EncodeGraphicsPipelineRecipe(recipe));
    auto wrongVersion = graphics;
    wrongVersion.recipeFormat = 1u;
    auto truncated = graphics;
    truncated.recipe.resize(1);
    auto invalidStage = graphics;
    invalidStage.stages.front().stage = static_cast<ShaderRecompiler::ShaderStage>(std::numeric_limits<std::uint32_t>::max());
    auto wrongId = graphics;
    ++wrongId.id.front();
    {
        std::ofstream out(graphicsFile, std::ios::binary);
        const auto append = [&](const std::vector<std::byte>& bytes) {
            out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        };
        append(EncodePipelineInputsHeader());
        append(EncodePipelineInputGraphics(truncated));
        append(EncodePipelineInputGraphics(invalidStage));
        append(EncodePipelineInputGraphics(wrongId));
        append(EncodePipelineInputGraphics(wrongVersion));
        append(EncodePipelineInputGraphics(graphics));
        out.close();
        Require(static_cast<bool>(out), "could not write the graphics input fixture");
    }
    const auto graphicsContents = ReadPipelineInputs(graphicsFile);
    const auto rejectedOnce = [&](const char* reason) {
        const auto found = graphicsContents.skipped.find(reason);
        return found != graphicsContents.skipped.end() && found->second == 1;
    };
    if (!graphicsContents.recordErrors || !rejectedOnce("incompatible: graphics recipe format") ||
        !rejectedOnce("unreadable: malformed graphics recipe") || !rejectedOnce("unreadable: malformed graphics stages") ||
        !rejectedOnce("unreadable: graphics input id mismatch") || graphicsContents.graphics.size() != 1 ||
        graphicsContents.graphics.front().id != graphics.id || graphicsContents.graphics.front().recipe != graphics.recipe) {
        for (const auto& [reason, count] : graphicsContents.skipped) {
            std::fprintf(stderr, "%s (%llu)\n", reason.c_str(), static_cast<unsigned long long>(count));
        }
        throw std::runtime_error("a rejected graphics record was indexed or hid the valid recipe");
    }
    const auto olderRecipeFile = root / "older-recipe-inputs";
    {
        std::ofstream out(olderRecipeFile, std::ios::binary);
        for (const auto& bytes : {EncodePipelineInputsHeader(), EncodePipelineInputGraphics(wrongVersion), EncodePipelineInputGraphics(graphics)}) {
            out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        }
        out.close();
        Require(static_cast<bool>(out), "could not write the older recipe fixture");
    }
    const auto olderRecipe = ReadPipelineInputs(olderRecipeFile);
    Require(!olderRecipe.recordErrors && olderRecipe.skipped.contains("incompatible: graphics recipe format") &&
                 olderRecipe.graphics.size() == 1 && olderRecipe.graphics.front().id == graphics.id,
                 "a graphics record with another recipe format made the store unusable");
    unsigned streamedGraphics = 0;
    const auto streamedGraphicsContents = ReadPipelineInputs(graphicsFile, {}, [&](const PipelineInputGraphics& entry) {
        Require(entry.id == graphics.id && entry.recipe == graphics.recipe, "the streamed graphics record changed");
        ++streamedGraphics;
    });
    Require(streamedGraphics == 1 && streamedGraphicsContents.graphics.empty() && streamedGraphicsContents.validBytes == graphicsContents.validBytes,
                 "streaming the graphics records changed the valid prefix or retained the recipe");
    for (const bool withPrefix : {false, true}) {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        const auto header = EncodePipelineInputsHeader();
        const auto prefix = withPrefix ? EncodePipelineInputRequest(request) : std::vector<std::byte>{};
        auto oversized = EncodePipelineInputCompute(compute);
        const std::uint64_t payloadBytes = (std::uint64_t{128} << 20u) + 8;
        std::memcpy(oversized.data() + 2 * sizeof(std::uint32_t), &payloadBytes, sizeof(payloadBytes));
        out.write(reinterpret_cast<const char*>(header.data()), static_cast<std::streamsize>(header.size()));
        if (withPrefix) out.write(reinterpret_cast<const char*>(prefix.data()), static_cast<std::streamsize>(prefix.size()));
        out.write(reinterpret_cast<const char*>(oversized.data()), static_cast<std::streamsize>(oversized.size()));
        out.close();
        Require(static_cast<bool>(out), "could not write an oversized record header");
        const auto validBytes = header.size() + prefix.size();
        if (!withPrefix) std::filesystem::resize_file(file, validBytes + oversized.size() + payloadBytes);
        const auto rejected = ReadPipelineInputs(file);
        Require(rejected.skipped.contains("unreadable: the encoded pipeline input record exceeds 128 MiB"),
                "the reader did not reject an oversized encoded record before reading its payload");
        Require(rejected.headerValid && rejected.format == PipelineInputsFormat && rejected.validBytes == validBytes,
                     "the oversized record discarded the valid prefix metadata");
        Require(rejected.skipped.contains("unreadable: torn tail"), "the reader did not report the truncated record stream");
        Require(rejected.recordErrors, "the reader classified the oversized record as repairable");
        if (withPrefix) {
            Require(rejected.records == 1 && rejected.requests.size() == 1 && rejected.requests.front().id == request.id,
                         "the oversized record discarded the decoded prefix");
        }
    }
    CheckPortableCompute(root / "portable-inputs");
    CheckPortableGraphics(root / "portable-graphics");
    CheckPortableOutput(root);
    CheckReservedKindsRejected(root / "reserved-kinds");
    CheckPortableBatchAndBudget(root);
    CheckRecordedOptionalTarget("inlineNanRepairs", &ShaderRecompiler::SpirvTarget::inlineNanRepairs);
    CheckRecordedOptionalTarget("barycentricBuiltinsReadFragCoord", &ShaderRecompiler::SpirvTarget::barycentricBuiltinsReadFragCoord);
    CheckRecordedOptionalTarget("laneOrderedLdsAtomics", &ShaderRecompiler::SpirvTarget::laneOrderedLdsAtomics);
    CheckRecordedOptionalTarget("laneReadShuffle", &ShaderRecompiler::SpirvTarget::laneReadShuffle);
    CheckRecordedOptionalTarget("coherentLoopLoadBarriers", &ShaderRecompiler::SpirvTarget::coherentLoopLoadBarriers);
    CheckTargetRecordedBeforeFusedFma();
    CheckOlderRecordVersions(root / "older-record-versions");
    CheckRecipesBeforeCountingByte(root);
    CheckBothFamilies(root);
    CheckPortablePipelineBound(root);
    CheckPortableCarry(root);
    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        const auto header = EncodePipelineInputsHeader(0x1234u);
        out.write(reinterpret_cast<const char*>(header.data()), static_cast<std::streamsize>(header.size()));
        out.close();
        Require(static_cast<bool>(out) && ReadPipelineInputsGeneration(file) == 0x1234u, "the store header did not report its generation");
        std::filesystem::resize_file(file, header.size() - 1u);
        Require(!ReadPipelineInputsGeneration(file), "a short store header reported a generation");
    }
    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        const auto header = EncodePipelineInputsHeader();
        const auto prefix = EncodePipelineInputRequest(request);
        auto damaged = EncodePipelineInputCompute(compute);
        std::uint64_t payloadBytes = 0;
        std::memcpy(&payloadBytes, damaged.data() + 2 * sizeof(std::uint32_t), sizeof(payloadBytes));
        payloadBytes += 4096u;
        std::memcpy(damaged.data() + 2 * sizeof(std::uint32_t), &payloadBytes, sizeof(payloadBytes));
        out.write(reinterpret_cast<const char*>(header.data()), static_cast<std::streamsize>(header.size()));
        out.write(reinterpret_cast<const char*>(prefix.data()), static_cast<std::streamsize>(prefix.size()));
        out.write(reinterpret_cast<const char*>(damaged.data()), static_cast<std::streamsize>(damaged.size()));
        out.close();
        Require(static_cast<bool>(out), "could not write a record whose length runs past the file");
        const auto read = ReadPipelineInputs(file);
        Require(read.headerValid && read.recordErrors && read.validBytes == header.size() + prefix.size() &&
                     read.skipped.contains("unreadable: record checksum mismatch") && !read.skipped.contains("unreadable: torn tail"),
                     "a complete record whose damaged length runs past the file was taken for a repairable torn tail");
    }
    {
        const auto bounded = root / "bounded-inputs";
        const auto bookkeeping = root / "bookkeeping-inputs";
        auto wide = request;
        wide.imageViews.resize(4096);
        for (std::size_t index = 0; index < wide.imageViews.size(); ++index) wide.imageViews[index].effective[0] = static_cast<std::uint32_t>(index);
        const auto writeStore = [&](const std::filesystem::path& path, const auto& records) {
            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            const auto write = [&](const std::vector<std::byte>& bytes) {
                out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            };
            write(EncodePipelineInputsHeader());
            records(write);
            out.close();
            Require(static_cast<bool>(out), "could not write the memory bound fixture");
        };
        writeStore(bounded, [&](const auto& write) {
            for (std::uint64_t version = 0; version < 8u; ++version) {
                auto entry = wide;
                entry.sourceVersion = version;
                entry.id = PipelineRequestInputId(entry);
                write(EncodePipelineInputRequest(entry));
            }
        });
        writeStore(bookkeeping, [&](const auto& write) {
            const auto encoded = EncodePipelineInputCompute(compute);
            for (unsigned copy = 0; copy < 9000u; ++copy) write(encoded);
        });
        SetPipelineInputsReadLimitForTest(std::size_t{1} << 20u);
        const auto held = ReadPipelineInputs(bounded);
        unsigned visited = 0;
        const auto streamedWide = ReadPipelineInputs(bounded, [&](const PipelineInputRequest&) { ++visited; });
        const auto counted = ReadPipelineInputs(bookkeeping, [](const PipelineInputRequest&) {});
        const auto metadata = ReadPipelineInputs(bounded, {}, {}, PipelineInputReadMode::Metadata);
        const auto graphicsBound = root / "graphics-bound-inputs";
        writeStore(graphicsBound, [&](const auto& write) { write(EncodePipelineInputGraphics(graphics)); });
        SetPipelineInputsReadLimitForTest(256u);
        const auto keptGraphics = ReadPipelineInputs(graphicsBound);
        unsigned visitedGraphics = 0;
        const auto streamedGraphics = ReadPipelineInputs(graphicsBound, {}, [&](const PipelineInputGraphics&) { ++visitedGraphics; });
        SetPipelineInputsReadLimitForTest(std::size_t{512} << 20u);
        const std::string reason = "unreadable: pipeline input records exceed the 1 MiB a read holds in memory";
        Require(held.recordErrors && held.skipped.contains(reason) && !SkipsOnlyPortableInputs(held, reason) && !held.requests.empty() && held.requests.size() < 8u &&
                     held.requests.front().imageViews.size() == wide.imageViews.size(),
                     "the reader retained image views past its memory limit instead of reporting the limit");
        Require(visited == 8u && !streamedWide.recordErrors && streamedWide.requests.empty(),
                     "streaming requests counted their bodies against the memory limit");
        Require(counted.recordErrors && counted.skipped.contains(reason) && counted.records == 9000u && counted.compute.size() == 1u,
                     "the reader's per-record bookkeeping grew past its memory limit");
        Require(metadata.recordErrors && metadata.skipped.contains(reason) && !metadata.requests.empty() && metadata.requests.size() < 8u &&
                     metadata.requests.front().request.empty() && metadata.requests.front().recordOffset != 0,
                     "a metadata read retained requests past its memory limit instead of reporting the limit");
        Require(keptGraphics.recordErrors && keptGraphics.graphics.empty() && keptGraphics.records == 1u,
                     "the reader kept a graphics recipe past its memory limit");
        Require(visitedGraphics == 1u && !streamedGraphics.recordErrors && streamedGraphics.graphics.empty(),
                     "streaming graphics records counted their recipes against the memory limit");
    }
    {
        const auto marked = root / "marked-inputs";
        auto lockPath = marked;
        lockPath += ".incomplete.lock";
        const std::array<std::uint64_t, 1> lost{7u};
        std::future<bool> marking;
        std::optional<CacheFileLock> held(std::in_place, lockPath);
        Require(held->Held(), "could not hold the shutdown marker lock");
        marking = std::async(std::launch::async, [&] { return MarkPipelineInputsIncomplete(marked, 1u, lost); });
        Require(marking.wait_for(std::chrono::milliseconds(100)) == std::future_status::timeout,
                     "the shutdown marker was written while another writer held its lock");
        held.reset();
        Require(marking.get(), "the shutdown marker was not written after its lock was released");
        const auto read = ReadPipelineInputs(marked);
        Require(std::ranges::any_of(read.skipped, [](const auto& entry) { return entry.first.starts_with("incomplete:"); }),
                     "the shutdown marker written after the lock was released is not reported");
    }
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
}
