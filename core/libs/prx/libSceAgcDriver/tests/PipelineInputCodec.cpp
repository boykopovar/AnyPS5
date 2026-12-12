#include "prx/libSceAgcDriver/Graphics/include/PipelineInputs.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include "prx/libSceAgcDriver/Graphics/src/CacheFileLock.hpp"
#include "ShaderCacheDirectory.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <future>
#include <limits>
#include <optional>
#include <random>
#include <stdexcept>

using namespace AgcDriver::Graphics;

namespace {

void RequireCodec(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void RehashRecordHeader(std::vector<std::byte>& record) {
    constexpr std::size_t hashedBytes = 2 * sizeof(std::uint32_t) + 2 * sizeof(std::uint64_t);
    const auto hash = ShaderRecompiler::HashBytes(std::span<const std::byte>(record.data(), hashedBytes));
    std::memcpy(record.data() + hashedBytes, &hash, sizeof(hash));
}

}

int main() try {
    const auto root = std::filesystem::temp_directory_path() / ("anyps5-input-codec-" + std::to_string(std::random_device{}()));
    RequireCodec(std::filesystem::create_directory(root), "could not create the input store fixture");
    struct Cleanup {
        std::filesystem::path root;
        ~Cleanup() {
            std::error_code error;
            std::filesystem::remove_all(root, error);
        }
    } cleanup{root};
    const auto file = root / "pipeline-inputs";
    PipelineInputRequest request;
    request.request = "translation request fixture";
    request.switches = {{"APS5_FIXTURE", "1"}};
    request.target = {{"subgroupSize", 32}};
    request.context = {{"waveSize", 64}};
    request.imageViews.emplace_back().effective[0] = 17;
    request.id = PipelineRequestInputId(request);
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
            RequireCodec(static_cast<bool>(out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))), "could not write fixture");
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
    RequireCodec(contents.headerValid && contents.format == PipelineInputsFormat && contents.records == 6, "could not read the supported record framing");
    RequireCodec(contents.validBytes == goodBytes && contents.bytes == goodBytes + 1 && contents.skipped.contains("unreadable: torn tail"), "the reader did not preserve the valid prefix of a torn store");
    RequireCodec(contents.skipped.contains("duplicate: record held twice"), "the reader did not reject a duplicate record");
    const auto rejectedVersion = contents.skipped.find("incompatible: record version " + std::to_string(unsupportedVersion) +
        " above this build's " + std::to_string(PipelineInputsRecordVersion));
    RequireCodec(contents.recordErrors && rejectedVersion != contents.skipped.end() && rejectedVersion->second == 1,
            "the reader did not reject the unsupported record version");
    RequireCodec(contents.compute.size() == 2 && contents.compute.front().id == compute.id && contents.compute.front().pushConstants &&
            contents.compute.back().id == compute.id && !contents.compute.back().pushConstants, "one push-constant mode was removed as a duplicate");
    RequireCodec(contents.requests.size() == 2 && contents.requests.back().id == request.id &&
            contents.requests.back().sourceVersion == laterRequest.sourceVersion, "one source version was removed as a duplicate");
    unsigned streamedRequests = 0;
    const auto streamed = ReadPipelineInputs(file, [&](const PipelineInputRequest& entry) {
        RequireCodec(entry.id == request.id && entry.request == request.request, "streamed input did not preserve the request");
        ++streamedRequests;
    });
    RequireCodec(streamedRequests == 2 && streamed.requests.empty() && streamed.validBytes == contents.validBytes,
            "streaming the requests changed the valid prefix or retained the decoded body");
    const auto& decoded = contents.requests.front();
    RequireCodec(decoded.id == request.id && decoded.request == request.request && decoded.switches == request.switches &&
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
        RequireCodec(static_cast<bool>(out), "could not write the checksum fixture");
    }
    const auto checked = ReadPipelineInputs(corrupted);
    RequireCodec(checked.headerValid && checked.validBytes == header.size() && checked.recordErrors &&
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
    RequireCodec(clampKey == PipelineInputRecipeId(EncodeGraphicsPipelineRecipe(clamped)),
                 "equivalent nonzero depth bias clamps consumed separate input caps");
    clamped.state.depthBiasClamp = 0.0f;
    RequireCodec(clampKey != PipelineInputRecipeId(EncodeGraphicsPipelineRecipe(clamped)),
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
        RequireCodec(static_cast<bool>(out), "could not write the graphics input fixture");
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
        RequireCodec(static_cast<bool>(out), "could not write the older recipe fixture");
    }
    const auto olderRecipe = ReadPipelineInputs(olderRecipeFile);
    RequireCodec(!olderRecipe.recordErrors && olderRecipe.skipped.contains("incompatible: graphics recipe format") &&
                 olderRecipe.graphics.size() == 1 && olderRecipe.graphics.front().id == graphics.id,
                 "a graphics record with another recipe format made the store unusable");
    unsigned streamedGraphics = 0;
    const auto streamedGraphicsContents = ReadPipelineInputs(graphicsFile, {}, [&](const PipelineInputGraphics& entry) {
        RequireCodec(entry.id == graphics.id && entry.recipe == graphics.recipe, "the streamed graphics record changed");
        ++streamedGraphics;
    });
    RequireCodec(streamedGraphics == 1 && streamedGraphicsContents.graphics.empty() && streamedGraphicsContents.validBytes == graphicsContents.validBytes,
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
        RequireCodec(static_cast<bool>(out), "could not write an oversized record header");
        const auto validBytes = header.size() + prefix.size();
        if (!withPrefix) std::filesystem::resize_file(file, validBytes + oversized.size() + payloadBytes);
        const auto rejected = ReadPipelineInputs(file);
        RequireCodec(rejected.skipped.contains("unreadable: the encoded pipeline input record exceeds 128 MiB"),
                "the reader did not reject an oversized encoded record before reading its payload");
        RequireCodec(rejected.headerValid && rejected.format == PipelineInputsFormat && rejected.validBytes == validBytes,
                     "the oversized record discarded the valid prefix metadata");
        RequireCodec(rejected.skipped.contains("unreadable: torn tail"), "the reader did not report the truncated record stream");
        RequireCodec(rejected.recordErrors, "the reader classified the oversized record as repairable");
        if (withPrefix) {
            RequireCodec(rejected.records == 1 && rejected.requests.size() == 1 && rejected.requests.front().id == request.id,
                         "the oversized record discarded the decoded prefix");
        }
    }
    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        const auto header = EncodePipelineInputsHeader(0x1234u);
        out.write(reinterpret_cast<const char*>(header.data()), static_cast<std::streamsize>(header.size()));
        out.close();
        RequireCodec(static_cast<bool>(out) && ReadPipelineInputsGeneration(file) == 0x1234u, "the store header did not report its generation");
        std::filesystem::resize_file(file, header.size() - 1u);
        RequireCodec(!ReadPipelineInputsGeneration(file), "a short store header reported a generation");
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
        RequireCodec(static_cast<bool>(out), "could not write a record whose length runs past the file");
        const auto read = ReadPipelineInputs(file);
        RequireCodec(read.headerValid && read.recordErrors && read.validBytes == header.size() + prefix.size() &&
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
            RequireCodec(static_cast<bool>(out), "could not write the memory bound fixture");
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
        PipelineInputGap lost;
        lost.subject = PipelineInputGapSubject::Store;
        lost.reason = std::string(512u, 'g');
        lost.id = PipelineInputGapId(lost.subject, lost.output, lost.reason);
        const auto gapBound = root / "gap-bound-inputs";
        writeStore(gapBound, [&](const auto& write) { write(EncodePipelineInputGap(lost)); });
        SetPipelineInputsReadLimitForTest(256u);
        const auto keptGraphics = ReadPipelineInputs(graphicsBound);
        const auto keptGaps = ReadPipelineInputs(gapBound);
        unsigned visitedGraphics = 0;
        const auto streamedGraphics = ReadPipelineInputs(graphicsBound, {}, [&](const PipelineInputGraphics&) { ++visitedGraphics; });
        SetPipelineInputsReadLimitForTest(std::size_t{512} << 20u);
        const auto allGaps = ReadPipelineInputs(gapBound);
        const std::string reason = "unreadable: pipeline input records exceed the 1 MiB a read holds in memory";
        RequireCodec(held.recordErrors && held.skipped.contains(reason) && !held.requests.empty() && held.requests.size() < 8u &&
                     held.requests.front().imageViews.size() == wide.imageViews.size(),
                     "the reader retained image views past its memory limit instead of reporting the limit");
        RequireCodec(visited == 8u && !streamedWide.recordErrors && streamedWide.requests.empty(),
                     "streaming requests counted their bodies against the memory limit");
        RequireCodec(counted.recordErrors && counted.skipped.contains(reason) && counted.records == 9000u && counted.compute.size() == 1u,
                     "the reader's per-record bookkeeping grew past its memory limit");
        RequireCodec(metadata.recordErrors && metadata.skipped.contains(reason) && !metadata.requests.empty() && metadata.requests.size() < 8u &&
                     metadata.requests.front().request.empty() && metadata.requests.front().recordOffset != 0,
                     "a metadata read retained requests past its memory limit instead of reporting the limit");
        RequireCodec(keptGraphics.recordErrors && keptGraphics.graphics.empty() && keptGraphics.records == 1u,
                     "the reader kept a graphics recipe past its memory limit");
        RequireCodec(visitedGraphics == 1u && !streamedGraphics.recordErrors && streamedGraphics.graphics.empty(),
                     "streaming graphics records counted their recipes against the memory limit");
        RequireCodec(keptGaps.recordErrors && keptGaps.gaps.empty() && keptGaps.records == 1u &&
                     !allGaps.recordErrors && allGaps.gaps.size() == 1u && allGaps.gaps.front().reason == lost.reason,
                     "the reader kept a loss record past its memory limit");
    }
    {
        const auto marked = root / "marked-inputs";
        auto lockPath = marked;
        lockPath += ".incomplete.lock";
        const std::array<std::uint64_t, 1> lost{7u};
        std::future<bool> marking;
        std::optional<CacheFileLock> held(std::in_place, lockPath);
        RequireCodec(held->Held(), "could not hold the shutdown marker lock");
        marking = std::async(std::launch::async, [&] { return MarkPipelineInputsIncomplete(marked, 1u, lost); });
        RequireCodec(marking.wait_for(std::chrono::milliseconds(100)) == std::future_status::timeout,
                     "the shutdown marker was written while another writer held its lock");
        held.reset();
        RequireCodec(marking.get(), "the shutdown marker was not written after its lock was released");
        const auto read = ReadPipelineInputs(marked);
        RequireCodec(std::ranges::any_of(read.skipped, [](const auto& entry) { return entry.first.starts_with("incomplete:"); }),
                     "the shutdown marker written after the lock was released is not reported");
    }
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
}
