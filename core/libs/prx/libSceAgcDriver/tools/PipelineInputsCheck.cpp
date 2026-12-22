#include "PipelineInputsCheck.hpp"
#include "Optimization/RequestMemoryView.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineInputs.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include <algorithm>
#include <exception>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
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

PipelineInputsCheckReport CheckPipelineInputs(const PipelineInputsCheckOptions& options) {
    const auto journal = Graphics::ReadJournalComputeRecipes(options.journal);
    if (!journal) return {};
    std::map<Graphics::PipelineInputId, ShaderRecompiler::PipelineIdentity> computeRequests;
    const auto store = Graphics::ReadPipelineInputs(options.inputs, [&](const Graphics::PipelineInputRequest& request) {
        if (request.stage != ShaderRecompiler::ShaderStage::Compute || request.sourceVersion != journal->sourceVersion ||
            request.output.Empty()) return;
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
        if (request != computeRequests.end() && request->second == compute.output) {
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
