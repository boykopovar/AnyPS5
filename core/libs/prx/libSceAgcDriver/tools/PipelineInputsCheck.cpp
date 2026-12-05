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
    const auto journal = Graphics::ReadJournalPipelineRecipes(options.journal);
    if (!journal) return {};
    const auto store = Graphics::ReadPipelineInputs(options.inputs);
    if (!store.headerValid || store.validBytes != store.bytes || std::ranges::any_of(store.skipped, [](const auto& entry) {
        return entry.first != "duplicate: record held twice";
    })) return {};

    std::map<Graphics::PipelineInputId, const Graphics::PipelineInputRequest*> requests;
    for (const auto& request : store.requests) {
        if (request.sourceVersion != journal->sourceVersion || request.output.Empty() ||
            request.id != Graphics::PipelineRequestInputId(request)) continue;
        try {
            const auto decoded = ShaderRecompiler::RequestSerializer{}.Deserialize(request.request);
            if (decoded.request.shader.stage == request.stage) requests.emplace(request.id, &request);
        } catch (const std::exception&) {
        }
    }

    std::set<std::pair<ShaderRecompiler::PipelineIdentity, bool>> covered;
    for (const auto& compute : store.compute) {
        const auto request = requests.find(compute.request);
        if (request != requests.end() && request->second->stage == ShaderRecompiler::ShaderStage::Compute &&
            request->second->output == compute.output &&
            compute.id == Graphics::ComputePipelineInputId(compute.request)) {
            covered.emplace(compute.output, compute.pushConstants);
        }
    }
    PipelineInputsCheckReport report{true, journal->keys.size(), 0};
    for (const auto& key : journal->keys) {
        if (covered.contains(key)) ++report.matched;
    }
    std::map<std::vector<std::byte>, bool> graphics;
    for (const auto& input : store.graphics) {
        if (input.recipeFormat != Graphics::PipelineInputsRecipeVersion || !journal->graphics.contains(input.recipe)) continue;
        Graphics::GraphicsPipelineRecipe recipe;
        if (!Graphics::DecodeGraphicsPipelineRecipe(input.recipe, recipe) || input.stages.size() != recipe.stages.size()) continue;
        bool matches = true;
        bool substituted = false;
        for (std::size_t index = 0; index < input.stages.size(); ++index) {
            const auto& stage = input.stages[index];
            auto& target = recipe.stages[index];
            matches &= stage.stage == target.stage && stage.output == target.identity &&
                       stage.pushConstantOffset == target.pushConstantOffset && stage.Generated() == target.generated;
            if (!stage.Generated()) {
                const auto request = requests.find(stage.request);
                matches &= request != requests.end() && request->second->stage == stage.stage && request->second->output == stage.output;
            }
            target.identity = {};
            substituted |= stage.Substituted();
        }
        if (!matches || input.id != Graphics::GraphicsPipelineInputId(input.stages, Graphics::EncodeGraphicsPipelineRecipe(recipe))) continue;
        graphics[input.recipe] |= !substituted;
    }
    report.graphics = journal->graphics.size();
    report.graphicsMatched = std::ranges::count_if(graphics, [](const auto& entry) { return entry.second; });
    report.graphicsSubstituted = graphics.size() - report.graphicsMatched;
    return report;
}

}
