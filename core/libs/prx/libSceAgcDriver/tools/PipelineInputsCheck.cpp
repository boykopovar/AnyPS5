#include "PipelineInputsCheck.hpp"
#include "ControlFlow/RequestSerializer.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineInputs.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include <algorithm>
#include <array>
#include <exception>
#include <map>
#include <optional>
#include <set>
#include <tuple>
#include <utility>

namespace AgcDriver::Tools {

namespace {

std::optional<std::array<std::size_t, 2>> BarycentricTessellationStages(const Graphics::GraphicsPipelineRecipe& recipe) {
    if (recipe.state.rectList || recipe.state.stages.tessellation || recipe.state.stages.path != Graphics::ShaderPath::Vertex) return std::nullopt;
    using Stage = ShaderRecompiler::ShaderStage;
    const auto control = std::ranges::find(recipe.stages, Stage::TessellationControl, &Graphics::GraphicsPipelineRecipe::Stage::stage);
    const auto evaluation = std::ranges::find(recipe.stages, Stage::TessellationEvaluation, &Graphics::GraphicsPipelineRecipe::Stage::stage);
    if (control == recipe.stages.end() || evaluation == recipe.stages.end() || control->generated != evaluation->generated) return std::nullopt;
    return std::array{static_cast<std::size_t>(control - recipe.stages.begin()), static_cast<std::size_t>(evaluation - recipe.stages.begin())};
}

std::vector<std::byte> CoverageRecipeKey(Graphics::GraphicsPipelineRecipe recipe) {
    if (const auto pair = BarycentricTessellationStages(recipe)) {
        for (const auto index : *pair) recipe.stages[index].generated = true;
    }
    return Graphics::EncodePipelineInputRecipeKey(std::move(recipe));
}

}

PipelineInputsCheckReport CheckPipelineInputs(const PipelineInputsCheckOptions& options) {
    const auto journal = Graphics::ReadJournalPipelineRecipes(options.journal);
    if (!journal) return {};
    using RequestKey = std::tuple<Graphics::PipelineInputId, ShaderRecompiler::ShaderStage, ShaderRecompiler::PipelineIdentity, std::uint64_t>;
    std::set<RequestKey> requests;
    const auto store = Graphics::ReadPipelineInputs(options.inputs, [&](const Graphics::PipelineInputRequest& request) {
        if (request.output.Empty()) return;
        try {
            auto decoded = ShaderRecompiler::RequestSerializer{}.Deserialize(request.request);
            bool gcnGuestShaders = false;
            if (decoded.request.shader.stage != request.stage ||
                !Graphics::ApplyPipelineInputTarget(request.target, decoded.request.target, gcnGuestShaders).empty() ||
                !Graphics::ApplyPipelineInputContext(request.context, decoded.request.context).empty()) return;
            requests.emplace(request.id, request.stage, request.output, request.sourceVersion);
        } catch (const std::exception&) {
        }
    });
    if (!store.headerValid || store.validBytes != store.bytes || std::ranges::any_of(store.skipped, [&](const auto& entry) {
        return entry.first != "duplicate: record held twice" && entry.first != "incompatible: graphics recipe format" &&
               !Graphics::SkipsOnlyPortableInputs(store, entry.first);
    })) return {};

    std::map<std::pair<ShaderRecompiler::PipelineIdentity, bool>, std::vector<Graphics::PipelineInputId>> computeInputs;
    for (const auto& compute : store.compute) computeInputs[{compute.output, compute.pushConstants}].push_back(compute.request);
    PipelineInputsCheckReport report{true, journal->compute.size(), 0};
    for (const auto& pipeline : journal->compute) {
        const auto inputs = computeInputs.find({pipeline.identity, pipeline.pushConstants});
        if (inputs == computeInputs.end()) continue;
        if (std::ranges::any_of(pipeline.buildVersions, [&](std::uint64_t buildVersion) {
            return std::ranges::any_of(inputs->second, [&](const auto& request) { return requests.contains({request, ShaderRecompiler::ShaderStage::Compute, pipeline.identity, buildVersion}); });
        })) ++report.matched;
    }
    std::map<std::vector<std::byte>, std::set<std::uint64_t>> expected;
    for (const auto& [encoded, buildVersions] : journal->graphics) {
        Graphics::GraphicsPipelineRecipe recipe;
        if (!Graphics::DecodeGraphicsPipelineRecipe(encoded, recipe)) return {};
        expected[CoverageRecipeKey(std::move(recipe))].insert(buildVersions.begin(), buildVersions.end());
    }
    std::map<std::vector<std::byte>, bool> graphics;
    for (const auto& input : store.graphics) {
        Graphics::GraphicsPipelineRecipe recipe;
        if (!Graphics::DecodeGraphicsPipelineRecipe(input.recipe, recipe) || input.stages.size() != recipe.stages.size()) continue;
        const auto barycentric = BarycentricTessellationStages(recipe);
        bool matches = true;
        bool substituted = false;
        for (std::size_t index = 0; index < input.stages.size(); ++index) {
            const auto& stage = input.stages[index];
            auto& target = recipe.stages[index];
            const auto barycentricStage = barycentric && (index == (*barycentric)[0] || index == (*barycentric)[1]);
            matches &= stage.stage == target.stage && stage.output == target.identity &&
                       stage.pushConstantOffset == target.pushConstantOffset;
            if (barycentricStage) matches &= stage.generator == Graphics::PipelineInputGenerator::BarycentricTessellation;
            else matches &= stage.Generated() == target.generated;
            target.identity = {};
            substituted |= stage.Substituted();
        }
        if (!matches || input.id != Graphics::GraphicsPipelineInputId(input.stages, Graphics::EncodeGraphicsPipelineRecipe(recipe))) continue;
        for (std::size_t index = 0; index < input.stages.size(); ++index) recipe.stages[index].identity = input.stages[index].output;
        auto key = CoverageRecipeKey(std::move(recipe));
        const auto journaled = expected.find(key);
        if (journaled == expected.end()) continue;
        if (std::ranges::any_of(journaled->second, [&](std::uint64_t buildVersion) {
            return std::ranges::all_of(input.stages, [&](const auto& stage) { return stage.Generated() || requests.contains({stage.request, stage.stage, stage.output, buildVersion}); });
        })) graphics[std::move(key)] |= !substituted;
    }
    report.graphics = expected.size();
    report.graphicsMatched = std::ranges::count_if(graphics, [](const auto& entry) { return entry.second; });
    report.graphicsSubstituted = graphics.size() - report.graphicsMatched;
    report.portable = store.portableCompute.size() + store.portableStages.size() + store.portableGraphics.size();
    for (const auto& [reason, count] : store.skipped) {
        if (Graphics::SkipsOnlyPortableInputs(store, reason)) report.portable += count;
    }
    return report;
}

}
