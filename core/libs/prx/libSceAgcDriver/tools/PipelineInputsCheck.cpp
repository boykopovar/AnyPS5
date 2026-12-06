#include "PipelineInputsCheck.hpp"
#include "ControlFlow/RequestSerializer.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineInputs.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include <algorithm>
#include <exception>
#include <map>
#include <set>

namespace AgcDriver::Tools {

PipelineInputsCheckReport CheckPipelineInputs(const PipelineInputsCheckOptions& options) {
    const auto journal = Graphics::ReadJournalComputeRecipes(options.journal);
    if (!journal) return {};
    std::map<Graphics::PipelineInputId, ShaderRecompiler::PipelineIdentity> computeRequests;
    const auto store = Graphics::ReadPipelineInputs(options.inputs, [&](const Graphics::PipelineInputRequest& request) {
        if (request.stage != ShaderRecompiler::ShaderStage::Compute || request.sourceVersion != journal->sourceVersion ||
            request.output.Empty() || request.id != Graphics::PipelineRequestInputId(request)) return;
        try {
            auto decoded = ShaderRecompiler::RequestSerializer{}.Deserialize(request.request);
            bool gcnGuestShaders = false;
            if (decoded.request.shader.stage != ShaderRecompiler::ShaderStage::Compute ||
                !Graphics::ApplyPipelineInputTarget(request.target, decoded.request.target, gcnGuestShaders).empty() ||
                !Graphics::ApplyPipelineInputContext(request.context, decoded.request.context).empty()) return;
            computeRequests.emplace(request.id, request.output);
        } catch (const std::exception&) {
        }
    });
    if (!store.headerValid || store.validBytes != store.bytes || std::ranges::any_of(store.skipped, [](const auto& entry) {
        return entry.first != "duplicate: record held twice";
    })) return {};

    std::set<std::pair<ShaderRecompiler::PipelineIdentity, bool>> covered;
    for (const auto& compute : store.compute) {
        const auto request = computeRequests.find(compute.request);
        if (request != computeRequests.end() && request->second == compute.output &&
            compute.id == Graphics::ComputePipelineInputId(compute.request)) {
            covered.emplace(compute.output, compute.pushConstants);
        }
    }
    PipelineInputsCheckReport report{true, journal->keys.size(), 0};
    for (const auto& key : journal->keys) {
        if (covered.contains(key)) ++report.matched;
    }
    return report;
}

}
