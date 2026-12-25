#include "PipelineInputsCheck.hpp"
#include "ControlFlow/RequestSerializer.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineInputs.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include <algorithm>
#include <exception>
#include <map>
#include <set>
#include <tuple>
#include <utility>

namespace AgcDriver::Tools {

PipelineInputsCheckReport CheckPipelineInputs(const PipelineInputsCheckOptions& options) {
    const auto journal = Graphics::ReadJournalComputeRecipes(options.journal);
    if (!journal) return {};
    std::map<Graphics::PipelineInputId, std::set<std::pair<ShaderRecompiler::PipelineIdentity, std::uint64_t>>> computeRequests;
    const auto store = Graphics::ReadPipelineInputs(options.inputs, [&](const Graphics::PipelineInputRequest& request) {
        if (request.stage != ShaderRecompiler::ShaderStage::Compute || request.output.Empty()) return;
        try {
            auto decoded = ShaderRecompiler::RequestSerializer{}.Deserialize(request.request);
            bool gcnGuestShaders = false;
            if (decoded.request.shader.stage != ShaderRecompiler::ShaderStage::Compute ||
                !Graphics::ApplyPipelineInputTarget(request.target, decoded.request.target, gcnGuestShaders).empty() ||
                !Graphics::ApplyPipelineInputContext(request.context, decoded.request.context).empty()) return;
            computeRequests[request.id].emplace(request.output, request.sourceVersion);
        } catch (const std::exception&) {
        }
    });
    if (!store.headerValid || store.validBytes != store.bytes || std::ranges::any_of(store.skipped, [](const auto& entry) {
        return entry.first != "duplicate: record held twice";
    })) return {};

    std::set<std::tuple<ShaderRecompiler::PipelineIdentity, bool, std::uint64_t>> covered;
    for (const auto& compute : store.compute) {
        const auto request = computeRequests.find(compute.request);
        if (request == computeRequests.end()) continue;
        for (const auto& [output, buildVersion] : request->second) {
            if (output == compute.output) covered.emplace(output, compute.pushConstants, buildVersion);
        }
    }
    PipelineInputsCheckReport report{true, journal->size(), 0};
    for (const auto& pipeline : *journal) {
        if (std::ranges::any_of(pipeline.buildVersions, [&](std::uint64_t buildVersion) { return covered.contains({pipeline.identity, pipeline.pushConstants, buildVersion}); })) ++report.matched;
    }
    return report;
}

}
