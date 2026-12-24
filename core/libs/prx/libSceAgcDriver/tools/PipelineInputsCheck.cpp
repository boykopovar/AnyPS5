#include "PipelineInputsCheck.hpp"
#include "Optimization/RequestMemoryView.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineInputs.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include <algorithm>
#include <array>
#include <exception>
#include <map>
#include <set>
#include <stdexcept>
#include <optional>
#include <string>
#include <tuple>
#include <utility>

namespace AgcDriver::Tools {

namespace {

class ReplayMemory : public ShaderRecompiler::RequestMemoryView {
public:
    ReplayMemory(std::span<const ShaderRecompiler::MemoryRegion> regions, std::span<const Graphics::PipelineInputImageView> views) : RequestMemoryView(regions), views(views) {}

    static bool Normalize(void* context, std::uint32_t, std::array<std::uint32_t, 8>& descriptor, ShaderRecompiler::SrtImageViewIdentity&) {
        const auto* self = static_cast<const ReplayMemory*>(static_cast<const ShaderRecompiler::RequestMemoryView*>(context));
        const auto found = std::ranges::find_if(self->views, [&](const Graphics::PipelineInputImageView& view) { return view.provenance == descriptor; });
        if (found == self->views.end()) return false;
        descriptor = found->effective;
        return true;
    }

private:
    std::span<const Graphics::PipelineInputImageView> views;
};

}

DecodedPipelineInput DecodePipelineInput(const Graphics::PipelineInputRequest& input) {
    auto decoded = ShaderRecompiler::RequestSerializer{}.Deserialize(input.request);
    if (decoded.request.shader.stage != input.stage) throw std::invalid_argument("the recorded shader stage differs from the serialized request");
    const auto& current = Graphics::CurrentPipelineInputSwitches();
    if (input.switches != current) {
        const auto value = [](const Graphics::PipelineInputSwitches& switches, const std::string& name) {
            const auto found = std::ranges::find(switches, name, &std::pair<std::string, std::string>::first);
            return found == switches.end() ? std::string("unset") : "'" + found->second + "'";
        };
        auto names = input.switches;
        names.insert(names.end(), current.begin(), current.end());
        for (const auto& [name, ignored] : names) {
            const auto recorded = value(input.switches, name);
            const auto here = value(current, name);
            if (recorded != here) throw std::invalid_argument("incompatible: translation switch " + name + " was " + recorded + " when the input was recorded and is " + here + " here");
        }
        throw std::invalid_argument("incompatible: the recorded translation switches differ from this process's");
    }
    bool gcnGuestShaders = false;
    if (auto error = Graphics::ApplyPipelineInputTarget(input.target, decoded.request.target, gcnGuestShaders); !error.empty()) {
        throw std::invalid_argument(std::move(error));
    }
    if (gcnGuestShaders != ShaderRecompiler::GcnGuestShaders()) {
        throw std::invalid_argument(std::string("incompatible: target gcnGuestShaders was ") + (gcnGuestShaders ? "1" : "0") +
            " when the input was recorded and is " + (ShaderRecompiler::GcnGuestShaders() ? "1" : "0") + " here");
    }
    if (auto error = Graphics::ApplyPipelineInputContext(input.context, decoded.request.context); !error.empty()) {
        throw std::invalid_argument(std::move(error));
    }
    decoded.request.useCache = false;
    return {std::move(decoded), gcnGuestShaders};
}

ShaderRecompiler::RecompileResult RetranslatePrepared(const ShaderRecompiler::RecompileRequest& request, std::span<const Graphics::PipelineInputImageView> views) {
    for (bool retried = false;; retried = true) {
        try {
            const auto handle = ShaderRecompiler::PrepareShader(request);
            const auto invocation = ShaderRecompiler::PreparedShaderInvocation::TryCreate(request, handle);
            if (!invocation.has_value()) throw std::runtime_error("the request does not match its prepared shader");
            ReplayMemory memory(request.context.memory, views);
            auto runtime = memory.MakeRuntime(request.context.userData, request.shader.codeAddress);
            runtime.normalizeImageView = &ReplayMemory::Normalize;
            const auto capture = invocation->Capture(runtime);
            return *invocation->Materialize(*capture);
        } catch (const ShaderRecompiler::NanSpeculationRetry&) {
            if (retried) throw;
        }
    }
}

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
    using RequestKey = std::tuple<Graphics::PipelineInputId, ShaderRecompiler::ShaderStage, ShaderRecompiler::PipelineIdentity>;
    std::set<RequestKey> requests;
    const auto store = Graphics::ReadPipelineInputs(options.inputs, [&](const Graphics::PipelineInputRequest& request) {
        if (request.sourceVersion != journal->sourceVersion || request.output.Empty()) return;
        try {
            auto decoded = ShaderRecompiler::RequestSerializer{}.Deserialize(request.request);
            bool gcnGuestShaders = false;
            if (decoded.request.shader.stage != request.stage ||
                !Graphics::ApplyPipelineInputTarget(request.target, decoded.request.target, gcnGuestShaders).empty() ||
                !Graphics::ApplyPipelineInputContext(request.context, decoded.request.context).empty()) return;
            requests.emplace(request.id, request.stage, request.output);
        } catch (const std::exception&) {
        }
    });
    if (!store.headerValid || store.validBytes != store.bytes || std::ranges::any_of(store.skipped, [&](const auto& entry) {
        return entry.first != "duplicate: record held twice" && entry.first != "incompatible: graphics recipe format" &&
               !Graphics::SkipsOnlyPortableInputs(store, entry.first);
    }) || std::ranges::any_of(store.gaps, [](const auto& gap) {
        return gap.subject == Graphics::PipelineInputGapSubject::Store;
    })) return {};

    std::set<std::pair<ShaderRecompiler::PipelineIdentity, bool>> covered;
    for (const auto& compute : store.compute) {
        if (requests.contains({compute.request, ShaderRecompiler::ShaderStage::Compute, compute.output})) {
            covered.emplace(compute.output, compute.pushConstants);
        }
    }
    PipelineInputsCheckReport report{true, journal->keys.size(), 0};
    for (const auto& key : journal->keys) {
        if (covered.contains(key)) ++report.matched;
    }
    std::set<std::vector<std::byte>> expected;
    for (const auto& encoded : journal->graphics) {
        Graphics::GraphicsPipelineRecipe recipe;
        if (!Graphics::DecodeGraphicsPipelineRecipe(encoded, recipe)) return {};
        expected.emplace(CoverageRecipeKey(std::move(recipe)));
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
            if (!stage.Generated()) matches &= requests.contains({stage.request, stage.stage, stage.output});
            target.identity = {};
            substituted |= stage.Substituted();
        }
        if (!matches || input.id != Graphics::GraphicsPipelineInputId(input.stages, Graphics::EncodeGraphicsPipelineRecipe(recipe))) continue;
        for (std::size_t index = 0; index < input.stages.size(); ++index) recipe.stages[index].identity = input.stages[index].output;
        auto key = CoverageRecipeKey(std::move(recipe));
        if (expected.contains(key)) graphics[std::move(key)] |= !substituted;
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
