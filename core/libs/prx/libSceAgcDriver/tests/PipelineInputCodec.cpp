#include "prx/libSceAgcDriver/Graphics/include/PipelineInputs.hpp"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <random>
#include <stdexcept>

using namespace AgcDriver::Graphics;

namespace {

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

}

int main() try {
    const auto root = std::filesystem::temp_directory_path() / ("anyps5-input-codec-" + std::to_string(std::random_device{}()));
    Require(std::filesystem::create_directory(root), "could not create the input store fixture");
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
    {
        ShaderRecompiler::SpirvTarget target;
        auto recorded = PipelineInputTargetFields(target);
        std::erase_if(recorded, [](const auto& field) { return field.first == "fragmentSubgroups"; });
        target.fragmentSubgroups = false;
        bool gcnGuestShaders = false;
        const auto rejected = ApplyPipelineInputTarget(recorded, target, gcnGuestShaders);
        Require(rejected.empty(), rejected.c_str());
        Require(!target.fragmentSubgroups, "a record without the fragment subgroup field replaced the value of its serialized request");
    }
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
        SetPipelineInputsReadLimitForTest(std::size_t{512} << 20u);
        const std::string reason = "unreadable: pipeline input records exceed the 1 MiB a read holds in memory";
        Require(held.recordErrors && held.skipped.contains(reason) && !held.requests.empty() && held.requests.size() < 8u &&
                held.requests.front().imageViews.size() == wide.imageViews.size(),
                "the reader retained image views past its memory limit instead of reporting the limit");
        Require(visited == 8u && !streamedWide.recordErrors && streamedWide.requests.empty(),
                "streaming requests counted their bodies against the memory limit");
        Require(counted.recordErrors && counted.skipped.contains(reason) && counted.records == 9000u && counted.compute.size() == 1u,
                "the reader's per-record bookkeeping grew past its memory limit");
    }
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
}
