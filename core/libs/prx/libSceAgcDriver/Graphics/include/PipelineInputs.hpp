#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_PIPELINEINPUTS_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_PIPELINEINPUTS_HPP

#include "Recompiler.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace AgcDriver::Graphics {

using PipelineInputId = std::array<std::uint64_t, 2>;
using PipelineInputSwitches = std::vector<std::pair<std::string, std::string>>;
using PipelineInputTarget = std::vector<std::pair<std::string, std::uint64_t>>;

inline constexpr std::uint32_t PipelineInputsMagic = 0x4e495041u;
inline constexpr std::uint32_t PipelineInputsFormat = 3u;
inline constexpr std::uint32_t PipelineInputsRecordVersion = 1u;
inline constexpr std::uint32_t PipelineInputsMinimumRecordVersion = 1u;

enum class PipelineInputKind : std::uint32_t { Request = 1, Compute = 2 };

enum class PipelineInputField : std::uint32_t {
    Id = 1,
    Stage = 2,
    Switches = 3,
    Request = 4,
    Output = 5,
    Build = 6,
    RequestId = 7,
    PushConstants = 8,
    Target = 12,
    Context = 13,
    ImageViews = 14,
};

struct PipelineInputImageView {
    std::array<std::uint32_t, 8> provenance{};
    std::array<std::uint32_t, 8> effective{};
    bool operator==(const PipelineInputImageView&) const = default;
};

struct PipelineInputRequest {
    PipelineInputId id{};
    ShaderRecompiler::ShaderStage stage = ShaderRecompiler::ShaderStage::Compute;
    PipelineInputSwitches switches;
    PipelineInputTarget target;
    PipelineInputTarget context;
    std::vector<PipelineInputImageView> imageViews;
    std::string request;
    ShaderRecompiler::PipelineIdentity output;
    std::uint64_t buildSourceVersion = 0;
    std::uint64_t sourceVersion = 0;
    std::uint64_t recordOffset = 0;
};

enum class PipelineInputReadMode { Full, Metadata };

struct PipelineInputCompute {
    PipelineInputId id{};
    PipelineInputId request{};
    bool pushConstants = false;
    ShaderRecompiler::PipelineIdentity output;
};

struct PipelineInputsContents {
    bool present = false;
    bool headerValid = false;
    bool repairableHeader = false;
    bool recordErrors = false;
    std::uint32_t format = 0;
    std::vector<PipelineInputRequest> requests;
    std::vector<PipelineInputCompute> compute;
    std::map<std::string, std::uint64_t> skipped;
    std::uint64_t records = 0;
    std::uint64_t validBytes = 0;
    std::uint64_t bytes = 0;
    std::uint64_t heldBytes = 0;
};

[[nodiscard]] PipelineInputId PipelineRequestInputId(const PipelineInputRequest& request);
[[nodiscard]] PipelineInputTarget PipelineInputTargetFields(const ShaderRecompiler::SpirvTarget& target);
[[nodiscard]] PipelineInputTarget PipelineInputContextFields(const ShaderRecompiler::GuestContext& context);
[[nodiscard]] std::string ApplyPipelineInputTarget(const PipelineInputTarget& recorded, ShaderRecompiler::SpirvTarget& target, bool& gcnGuestShaders);
[[nodiscard]] std::string ApplyPipelineInputContext(const PipelineInputTarget& recorded, ShaderRecompiler::GuestContext& context);
[[nodiscard]] PipelineInputId ComputePipelineInputId(const PipelineInputId& request);
void SetPipelineInputsReadLimitForTest(std::size_t bytes);
[[nodiscard]] std::size_t PipelineInputsReadHoldLimit();
[[nodiscard]] std::size_t PipelineInputMetadataHeldBytes(const PipelineInputRequest& request);
[[nodiscard]] std::size_t PipelineInputMetadataHeldBytes(const PipelineInputCompute& compute);
[[nodiscard]] std::vector<std::byte> EncodePipelineInputsHeader();
[[nodiscard]] std::vector<std::byte> EncodePipelineInputRecord(PipelineInputKind kind, std::uint32_t version, std::span<const std::pair<std::uint32_t, std::vector<std::byte>>> fields);
[[nodiscard]] std::vector<std::byte> EncodePipelineInputRequest(const PipelineInputRequest& request);
[[nodiscard]] std::vector<std::byte> EncodePipelineInputCompute(const PipelineInputCompute& compute);
[[nodiscard]] PipelineInputsContents ReadPipelineInputs(const std::filesystem::path& path,
    const std::function<void(const PipelineInputRequest&)>& visitRequest = {},
    PipelineInputReadMode mode = PipelineInputReadMode::Full);
[[nodiscard]] std::string ReadPipelineInputRequestBody(const std::filesystem::path& path, const PipelineInputRequest& request);

[[nodiscard]] bool PipelineInputsEnabled();
[[nodiscard]] std::filesystem::path PipelineInputsPath();
[[nodiscard]] const PipelineInputSwitches& CurrentPipelineInputSwitches();
bool RecordComputePipelineInput(const ShaderRecompiler::RecompileRequest& translated, ShaderRecompiler::MemoryRegionView memory,
                                const ShaderRecompiler::RecompileResult& result, const ShaderRecompiler::ResourceCapture* capture);
void FlushPipelineInputs();

}

#endif
