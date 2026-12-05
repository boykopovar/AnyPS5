#include "prx/libSceAgcDriver/Graphics/include/PipelineInputs.hpp"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>

using namespace AgcDriver::Graphics;

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "%s\n", message);
    std::exit(1);
}

}

int main() {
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
    std::uint64_t goodBytes = 0;
    {
        std::ofstream out(file, std::ios::binary);
        const auto append = [&](const std::vector<std::byte>& bytes) {
            Require(static_cast<bool>(out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))), "could not write fixture");
            goodBytes += bytes.size();
        };
        append(EncodePipelineInputsHeader());
        append(EncodePipelineInputRequest(request));
        append(EncodePipelineInputCompute(compute));
        append(EncodePipelineInputCompute(compute));
        append(EncodePipelineInputRecord(PipelineInputKind::Compute, PipelineInputsRecordVersion + 1, {}));
        out.put('x');
    }
    const auto contents = ReadPipelineInputs(file);
    Require(contents.headerValid && contents.format == PipelineInputsFormat && contents.records == 4, "could not read the supported record framing");
    Require(contents.validBytes == goodBytes && contents.bytes == goodBytes + 1 && contents.skipped.contains("unreadable: torn tail"), "the reader did not preserve the valid prefix of a torn store");
    Require(contents.skipped.contains("duplicate: record held twice"), "the reader did not reject a duplicate record");
    Require(contents.recordErrors && contents.skipped.size() == 3, "the reader did not flag the unsupported record version");
    Require(contents.compute.size() == 1 && contents.compute.front().id == compute.id && contents.compute.front().pushConstants, "compute record did not round-trip");
    Require(contents.requests.size() == 1, "request record did not round-trip");
    unsigned streamedRequests = 0;
    const auto streamed = ReadPipelineInputs(file, [&](const PipelineInputRequest& entry) {
        Require(entry.id == request.id && entry.request == request.request, "streamed input did not preserve the request");
        ++streamedRequests;
    });
    Require(streamedRequests == 1 && streamed.requests.empty() && streamed.validBytes == contents.validBytes,
            "streaming the requests changed the valid prefix or retained the decoded body");
    const auto& decoded = contents.requests.front();
    Require(decoded.id == request.id && decoded.request == request.request && decoded.switches == request.switches &&
            decoded.target == request.target && decoded.context == request.context && decoded.imageViews == request.imageViews,
            "request metadata changed during encoding");
    return 0;
}
