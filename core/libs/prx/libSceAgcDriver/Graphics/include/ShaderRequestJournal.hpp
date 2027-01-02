#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_SHADERREQUESTJOURNAL_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_SHADERREQUESTJOURNAL_HPP

#include "Recompiler.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

namespace AgcDriver::Graphics {

inline constexpr std::uint32_t ShaderRequestJournalMagic = 0x4a525341u;
inline constexpr std::uint32_t ShaderRequestJournalFormat = 3u;

struct JournaledGraphicsContext {
    std::uint32_t firstUserSgpr = 0u;
    std::optional<ShaderRecompiler::MeshConfiguration> mesh;
    std::optional<ShaderRecompiler::TessellationConfiguration> tessellation;
    std::uint32_t drawIndexCount = 0u;
    std::uint32_t drawInstanceCount = 0u;
    std::optional<ShaderRecompiler::MeshBarycentricLayout> meshBarycentrics;
    bool emulateBarycentrics = false;
    std::uint32_t meshLayerLocation = ShaderRecompiler::BarycentricEmulationLayout::NoLocation;
    bool specializedImageSelectors = false;
    std::optional<std::array<std::uint32_t, ShaderRecompiler::TessellationConstantWords>> tessellationConstants;
    std::optional<ShaderRecompiler::GeometryConfiguration> geometry;
};

struct JournaledShaderRequest {
    std::array<std::uint64_t, 2> requestId{};
    std::array<std::uint64_t, 2> codeId{};
    std::uint64_t codeAddress = 0u;
    bool gcnGuestShaders = false;
    ShaderRecompiler::ShaderStage stage = ShaderRecompiler::ShaderStage::Compute;
    std::shared_ptr<const std::vector<std::uint32_t>> code;
    std::uint32_t waveSize = 64u;
    std::uint32_t userDataBaseRegister = 0u;
    std::uint32_t userDataCount = 0u;
    ShaderRecompiler::BindingLayout layout{};
    std::optional<ShaderRecompiler::ShaderComputeStageInfo> compute;
    std::optional<ShaderRecompiler::ShaderPixelStageInfo> pixel;
    std::optional<ShaderRecompiler::ShaderVertexStageInfo> vertex;
    std::optional<ShaderRecompiler::ShaderFloatMode> floatMode;
    std::vector<std::uint32_t> linkedCallFallbacks;
    std::vector<std::uint32_t> splitState;
    std::vector<std::uint32_t> liftedOffsets;
    bool convertedSamples = false;
    bool layerRowSamples = false;
    std::optional<JournaledGraphicsContext> graphics;
};

struct ShaderRequestJournalLoadStats {
    std::uint64_t fileBytes = 0u;
    std::uint64_t validBytes = 0u;
    std::uint64_t codeRecords = 0u;
    std::uint64_t requestRecords = 0u;
    std::uint64_t duplicateCodes = 0u;
    std::uint64_t duplicateRequests = 0u;
    std::uint64_t droppedRecords = 0u;
    bool headerValid = false;
};

struct ShaderRequestJournalCounters {
    std::uint64_t recordedCodes = 0u;
    std::uint64_t recordedRequests = 0u;
    std::uint64_t duplicateRequests = 0u;
    std::uint64_t writtenBytes = 0u;
    std::uint64_t writeFailures = 0u;
    std::uint64_t capStopped = 0u;
};

class ShaderRequestJournalWriter {
public:
    ShaderRequestJournalWriter(std::filesystem::path path, std::uint64_t maxBytes);
    ~ShaderRequestJournalWriter();
    ShaderRequestJournalWriter(const ShaderRequestJournalWriter&) = delete;
    ShaderRequestJournalWriter& operator=(const ShaderRequestJournalWriter&) = delete;

    bool Record(const ShaderRecompiler::RecompileRequest& request);
    [[nodiscard]] ShaderRequestJournalCounters Totals() const;

private:
    struct State;
    std::unique_ptr<State> state;
};

[[nodiscard]] bool ShaderRequestJournalEnabled();
[[nodiscard]] std::filesystem::path ShaderRequestJournalPath();
void RecordShaderRequest(const ShaderRecompiler::RecompileRequest& request);
void FlushShaderRequestJournal();
void ShutdownShaderRequestJournal();
[[nodiscard]] unsigned ShaderRequestJournalWorkers();
void SetShaderRequestJournalFailResizeForTest(bool fail);
[[nodiscard]] std::size_t ShaderRequestJournalInflightCodesForTest();
[[nodiscard]] ShaderRequestJournalCounters ShaderRequestJournalTotals();
[[nodiscard]] bool IsShaderRequestJournalFile(const std::filesystem::path& path);
[[nodiscard]] bool LoadShaderRequestJournal(const std::filesystem::path& path, std::vector<JournaledShaderRequest>& out, ShaderRequestJournalLoadStats* stats = nullptr);

} // namespace AgcDriver::Graphics

#endif
