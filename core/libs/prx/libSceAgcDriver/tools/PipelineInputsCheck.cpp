#include "PipelineInputsCheck.hpp"
#include "Optimization/RequestMemoryView.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineInputs.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include <algorithm>
#include <exception>
#include <map>
#include <set>
#include <stdexcept>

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
    bool gcnGuestShaders = false;
    if (auto error = Graphics::ApplyPipelineInputTarget(input.target, decoded.request.target, gcnGuestShaders); !error.empty()) {
        throw std::invalid_argument(std::move(error));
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

PipelineInputsCheckReport CheckPipelineInputs(const PipelineInputsCheckOptions& options) {
    const auto journal = Graphics::ReadJournalPipelineRecipes(options.journal);
    if (!journal) return {};
    struct RequestIdentity {
        ShaderRecompiler::ShaderStage stage;
        ShaderRecompiler::PipelineIdentity output;
    };
    std::map<Graphics::PipelineInputId, RequestIdentity> requests;
    const auto store = Graphics::ReadPipelineInputs(options.inputs, [&](const Graphics::PipelineInputRequest& request) {
        if (request.sourceVersion != journal->sourceVersion || request.output.Empty() ||
            request.id != Graphics::PipelineRequestInputId(request)) return;
        try {
            const auto decoded = ShaderRecompiler::RequestSerializer{}.Deserialize(request.request);
            if (decoded.request.shader.stage == request.stage) requests.emplace(request.id, RequestIdentity{request.stage, request.output});
        } catch (const std::exception&) {
        }
    });
    if (!store.headerValid || store.validBytes != store.bytes || std::ranges::any_of(store.skipped, [](const auto& entry) {
        return entry.first != "duplicate: record held twice";
    }) || std::ranges::any_of(store.gaps, [](const auto& gap) {
        return gap.subject == Graphics::PipelineInputGapSubject::Store;
    })) return {};

    std::set<std::pair<ShaderRecompiler::PipelineIdentity, bool>> covered;
    for (const auto& compute : store.compute) {
        const auto request = requests.find(compute.request);
        if (request != requests.end() && request->second.stage == ShaderRecompiler::ShaderStage::Compute &&
            request->second.output == compute.output &&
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
                matches &= request != requests.end() && request->second.stage == stage.stage && request->second.output == stage.output;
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
