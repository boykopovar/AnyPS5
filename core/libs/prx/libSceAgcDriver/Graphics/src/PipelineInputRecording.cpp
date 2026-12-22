#include "prx/libSceAgcDriver/Graphics/include/PipelineInputs.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Pipeline.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Shaders.hpp"
#include "ControlFlow/RequestSerializer.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "ShaderCacheSourceVersion.hpp"
#include "ShaderDiskCache.hpp"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <optional>
#include <set>
#include <stdexcept>
#include <string_view>
#include <tuple>

namespace AgcDriver::Graphics {

namespace {

struct TargetFlag {
    const char* name;
    bool ShaderRecompiler::SpirvTarget::*member;
};

constexpr std::array<TargetFlag, 15> targetFlags{{
    {"pixelWave32Subgroups", &ShaderRecompiler::SpirvTarget::pixelWave32Subgroups},
    {"robustBufferAccess2", &ShaderRecompiler::SpirvTarget::robustBufferAccess2},
    {"exactRobustLoads", &ShaderRecompiler::SpirvTarget::exactRobustLoads},
    {"waveLdsMemoryBarriers", &ShaderRecompiler::SpirvTarget::waveLdsMemoryBarriers},
    {"deviceScopeLdsMemoryBarriers", &ShaderRecompiler::SpirvTarget::deviceScopeLdsMemoryBarriers},
    {"ldsLockFences", &ShaderRecompiler::SpirvTarget::ldsLockFences},
    {"deviceAtomicWorkgroupMemoryBarriers", &ShaderRecompiler::SpirvTarget::deviceAtomicWorkgroupMemoryBarriers},
    {"coherentLoopLoadBarriers", &ShaderRecompiler::SpirvTarget::coherentLoopLoadBarriers},
    {"meshWindowBuffer", &ShaderRecompiler::SpirvTarget::meshWindowBuffer},
    {"float16HostNans", &ShaderRecompiler::SpirvTarget::float16HostNans},
    {"meshInlineFunctions", &ShaderRecompiler::SpirvTarget::meshInlineFunctions},
    {"spannedShuffleThroughMemory", &ShaderRecompiler::SpirvTarget::spannedShuffleThroughMemory},
    {"spannedUnreachableStays", &ShaderRecompiler::SpirvTarget::spannedUnreachableStays},
    {"spannedUnreachableVerify", &ShaderRecompiler::SpirvTarget::spannedUnreachableVerify},
    {"twoLaneSpanReadInline", &ShaderRecompiler::SpirvTarget::twoLaneSpanReadInline},
}};

constexpr std::array<const char*, 2> storageReadFormatNames{"storageReadFormats0", "storageReadFormats1"};
constexpr const char* GcnGuestShadersName = "gcnGuestShaders";
constexpr const char* ConvertedSamplesName = "convertedSamples";
constexpr const char* LayerRowSamplesName = "layerRowSamples";
constexpr const char* SpirvOptimizerSwitch = "APS5_SPIRV_OPT";
constexpr const char* RuntimeDescriptorFieldsSwitch = "APS5_RUNTIME_DESCRIPTOR_FIELDS";

constexpr std::array<std::string_view, 19> NeutralSwitches{
    "APS5_PROFILE_DRAW",
    "APS5_DUMP_IR",
    "APS5_DUMP_SPIRV",
    "APS5_KEEP_SPECIALIZED_MIB",
    "APS5_NO_CODE_HASH_KEY",
    "APS5_NO_FAILURE_MEMO",
    "APS5_NO_PERF_FRONTEND_PAIR",
    "APS5_NO_PERF_DISK_PLANS",
    "APS5_NO_PERF_DOM_INTERSECTION",
    "APS5_NO_PERF_ITERATION_SELECTION",
    "APS5_NO_PERF_LAYOUT_PAIR",
    "APS5_NO_RESULT_MEMO",
    "APS5_NO_SPECIALIZED_CACHE",
    "APS5_NO_TABLE_RESOLUTION_REUSE",
    "APS5_NO_TABLE_SNAPSHOT_REUSE",
    "APS5_RESOURCE_PLAN_MB",
    "APS5_RESULT_MEMO_MB",
    "APS5_SHADER_CACHE_NO_PRUNE",
    "APS5_TRACE_SPECIALIZATION_VARIANTS",
};

const PipelineInputSwitches& translationSwitches() {
    static const auto switches = [] {
        PipelineInputSwitches found;
        const auto add = [&](std::string_view name) {
            const std::string text(name);
            const char* value = std::getenv(text.c_str());
            if (!value) return;
            if (name == RuntimeDescriptorFieldsSwitch) {
                if (*value == '\0' || std::strcmp(value, "0") == 0) return;
                value = "1";
            }
            found.emplace_back(text, value);
        };
        for (const auto name : ShaderRecompiler::ShaderDiskCache::Generated::RecompilerSwitches) {
            if (std::ranges::find(NeutralSwitches, name) == NeutralSwitches.end()) add(name);
        }
        add(SpirvOptimizerSwitch);
        std::ranges::sort(found);
        found.erase(std::unique(found.begin(), found.end()), found.end());
        return found;
    }();
    return switches;
}

void reportFailure(const char* detail) {
    static std::atomic<unsigned> reports{0};
    if (reports.fetch_add(1, std::memory_order_relaxed) < 4) std::fprintf(stderr, "[pipeline-inputs] %s\n", detail);
}

void writeComputeInput(const PipelineInputRequest& request, const PipelineInputCompute& compute) {
    using RequestKey = std::tuple<PipelineInputId, ShaderRecompiler::ShaderStage, std::uint64_t>;
    using ComputeKey = std::tuple<PipelineInputId, ShaderRecompiler::PipelineIdentity, bool>;
    struct Index {
        std::set<RequestKey> requests;
        std::set<ComputeKey> compute;
        std::optional<std::filesystem::file_time_type> stamp;
        std::uint64_t size = 0;
        std::uint64_t validBytes = 0;
        const char* rejected = nullptr;
    };
    static Index& index = *new Index;
    const auto writtenStamp = [&](const std::filesystem::path& written) {
        try {
            return std::filesystem::last_write_time(written);
        } catch (...) {
            index = Index{};
            throw;
        }
    };
    static const auto maxBytes = std::min(PipelineSwitch("APS5_PIPELINE_INPUTS_MAX_MIB", 1024u),
        std::numeric_limits<std::uint64_t>::max() >> 20u) << 20u;
    const auto path = PipelineInputsPath();
    const bool present = std::filesystem::exists(path);
    const auto size = present ? std::filesystem::file_size(path) : 0;
    const auto stamp = present ? std::optional(std::filesystem::last_write_time(path)) : std::nullopt;
    if (index.rejected && index.size == size && index.stamp == stamp) throw std::runtime_error(index.rejected);
    if (index.size != size || index.stamp != stamp) {
        Index current;
        const auto previous = ReadPipelineInputs(path, [&](const PipelineInputRequest& entry) {
            current.requests.emplace(entry.id, entry.stage, entry.sourceVersion);
        });
        const auto reject = [&](const char* reason) {
            index = Index{};
            index.size = size;
            index.stamp = stamp;
            index.rejected = reason;
            throw std::runtime_error(reason);
        };
        if (previous.present && !previous.headerValid && !previous.repairableHeader) {
            reject("could not read a compatible pipeline input store");
        }
        if (previous.recordErrors) reject("the pipeline input store contains incompatible or malformed records");
        for (const auto& entry : previous.compute) current.compute.emplace(entry.id, entry.output, entry.pushConstants);
        current.size = size;
        current.validBytes = previous.validBytes;
        current.stamp = stamp;
        index = std::move(current);
    }

    const RequestKey requestKey{request.id, request.stage, request.sourceVersion};
    const ComputeKey computeKey{compute.id, compute.output, compute.pushConstants};
    const bool addRequest = !index.requests.contains(requestKey);
    const bool addCompute = !index.compute.contains(computeKey);
    if (!addRequest && !addCompute) {
        if (index.size != index.validBytes) {
            std::filesystem::resize_file(path, index.validBytes);
            const auto written = writtenStamp(path);
            index.size = index.validBytes;
            index.stamp = written;
        }
        return;
    }
    const auto header = index.validBytes == 0 ? EncodePipelineInputsHeader() : std::vector<std::byte>{};
    const auto requestBytes = addRequest ? EncodePipelineInputRequest(request) : std::vector<std::byte>{};
    const auto computeBytes = addCompute ? EncodePipelineInputCompute(compute) : std::vector<std::byte>{};
    const auto bytesToWrite = header.size() + requestBytes.size() + computeBytes.size();
    if (index.validBytes > maxBytes || bytesToWrite > maxBytes - index.validBytes) {
        reportFailure("the pipeline input store reached its size limit");
        return;
    }
    if (size != index.validBytes) std::filesystem::resize_file(path, index.validBytes);

    std::ofstream out(path, std::ios::binary | std::ios::app);
    if (!out) throw std::runtime_error("could not open the pipeline input store");
    for (const auto* bytes : {&header, &requestBytes, &computeBytes}) {
        if (!bytes->empty()) out.write(reinterpret_cast<const char*>(bytes->data()), static_cast<std::streamsize>(bytes->size()));
    }
    out.close();
    if (!out) throw std::runtime_error("could not append to the pipeline input store");
    const auto written = writtenStamp(path);
    index.validBytes += bytesToWrite;
    index.size = index.validBytes;
    index.stamp = written;
    if (addRequest) index.requests.insert(requestKey);
    if (addCompute) index.compute.insert(computeKey);
}

}

bool PipelineInputsEnabled() {
    static const bool configured = [] {
        const char* enabled = std::getenv("APS5_PIPELINE_INPUTS");
        return enabled != nullptr && *enabled != '\0' && std::strcmp(enabled, "0") != 0;
    }();
    return configured && PipelineJournalEnabled();
}

std::filesystem::path PipelineInputsPath() {
    auto path = PipelineJournalPath();
    if (!path.empty()) path.replace_extension(".inputs");
    return path;
}

bool RecordComputePipelineInput(const ShaderRecompiler::RecompileRequest& translated, ShaderRecompiler::MemoryRegionView memory,
                                const ShaderRecompiler::RecompileResult& result, const ShaderRecompiler::ResourceCapture* capture) {
    try {
        if (!PipelineInputsEnabled() || translated.shader.stage != ShaderRecompiler::ShaderStage::Compute) return true;
        const auto identity = DescribedPipelineIdentity(result);
        if (identity.Empty()) return true;
        auto request = translated;
        request.context.memory = memory;
        PipelineInputRequest input;
        input.stage = request.shader.stage;
        input.switches = translationSwitches();
        for (const auto& flag : targetFlags) input.target.emplace_back(flag.name, request.target.*flag.member ? 1u : 0u);
        input.target.emplace_back("bindlessImages", request.target.bindlessImages ? 1u : 0u);
        for (std::size_t index = 0; index < storageReadFormatNames.size(); ++index) input.target.emplace_back(storageReadFormatNames[index], request.target.storageReadFormats[index]);
        input.target.emplace_back(GcnGuestShadersName, ShaderRecompiler::GcnGuestShaders() ? 1u : 0u);
        input.context = {{ConvertedSamplesName, request.context.convertedSamples ? 1u : 0u}, {LayerRowSamplesName, request.context.layerRowSamples ? 1u : 0u}};
        if (capture) {
            for (const auto& view : capture->snapshot.registeredImages) {
                const PipelineInputImageView observed{view.provenance.dwords, view.effective.dwords};
                if (observed.provenance != observed.effective && std::ranges::find(input.imageViews, observed) == input.imageViews.end()) input.imageViews.push_back(observed);
            }
        }
        input.request = ShaderRecompiler::RequestSerializer{}.Serialize(request);
        input.output = identity;
        input.buildSourceVersion = ShaderRecompiler::ShaderDiskCache::Generated::SourceVersion;
        input.sourceVersion = ShaderRecompiler::ShaderDiskCache::SourceVersion();
        input.id = PipelineRequestInputId(input);
        const std::array<CompiledShader, 1> stages{{{ShaderRecompiler::ShaderStage::Compute, &result, 0}}};
        const PipelineInputCompute compute{ComputePipelineInputId(input.id), input.id, PushConstantStages(stages) != 0, identity};
        const auto bytes = input.request.size() + input.imageViews.size() * sizeof(PipelineInputImageView) + sizeof(PipelineInputRequest);
        if (RunOnPipelineJournalWriter([input = std::move(input), compute] { writeComputeInput(input, compute); }, bytes)) return true;
        reportFailure("the pipeline input writer was unavailable or its queue was full");
    } catch (const std::exception& error) {
        reportFailure(error.what());
    }
    return false;
}

void FlushPipelineInputs() {
    FlushPipelineJournal();
}

}
