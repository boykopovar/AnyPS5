#ifndef CORE_SHADER_RECOMPILER_SHADERDISKCACHE_HPP
#define CORE_SHADER_RECOMPILER_SHADERDISKCACHE_HPP

#include "CompiledVariant.hpp"
#include "IntermediateRepresentation/IrMetadata/ResourcePlan.hpp"
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <functional>
#include <string>
#include <vector>

namespace ShaderRecompiler {
struct NanSpeculationConfig;
}

namespace ShaderRecompiler::ShaderDiskCache {

inline constexpr std::uint32_t FormatVersion = 139;
inline constexpr std::uint32_t EntryLayoutVersion = 2;
inline constexpr std::size_t EntryHeaderBytes = 80;
inline constexpr std::size_t MaxCachedSpirvWords = 16u * 1024u * 1024u;

enum class LoadStatus {
    Loaded,
    Absent,
    KeyMismatch,
    Rejected,
    Stale,
};

struct Counters {
    std::uint64_t hits = 0;
    std::uint64_t misses = 0;
    std::uint64_t writes = 0;
    std::uint64_t loadFailures = 0;
    std::uint64_t writeFailures = 0;
    std::uint64_t bytesRead = 0;
    std::uint64_t bytesWritten = 0;
    std::uint64_t planHits = 0;
    std::uint64_t planMisses = 0;
    std::uint64_t planWrites = 0;
    std::uint64_t planLoadFailures = 0;
    std::uint64_t specializedHits = 0;
    std::uint64_t specializedMisses = 0;
    std::uint64_t specializedWrites = 0;
    std::uint64_t specializedLoadFailures = 0;
    std::uint64_t prebuiltHits = 0;
    std::uint64_t prebuiltMisses = 0;
    std::uint64_t prebuiltRejected = 0;
    std::uint64_t lookupNanoseconds = 0;
    std::uint64_t readNanoseconds = 0;
    std::uint64_t decodeNanoseconds = 0;
    std::uint64_t loadNanoseconds = 0;
    std::uint64_t maxLoadNanoseconds = 0;
    std::uint64_t prebuiltBytesRead = 0;
    std::uint64_t prebuiltLoadNanoseconds = 0;
    std::uint64_t frontReused = 0;
    std::uint64_t frontRebuilt = 0;
    std::uint64_t reuseChecks = 0;
    std::uint64_t reuseMismatches = 0;
    std::uint64_t specializedReused = 0;
    std::uint64_t specializedRebuilt = 0;
    std::uint64_t refreshes = 0;
};

[[nodiscard]] std::uint64_t SourceVersion();
[[nodiscard]] std::vector<std::byte> SwitchKey(const std::function<const char*(const char*)>& environment);
[[nodiscard]] std::string PipelineJournalName();
[[nodiscard]] std::string PipelineJournalNameFor(const std::function<const char*(const char*)>& environment);
[[nodiscard]] std::uint64_t SourceVersionFor(const NanSpeculationConfig& speculation, bool exactF32);
[[nodiscard]] std::uint64_t SourceVersionFor(std::uint64_t finalStepVersion, const NanSpeculationConfig& speculation, bool exactF32);
[[nodiscard]] std::uint64_t FrontVersion();
[[nodiscard]] std::uint64_t BuildVersion();

void BuildKey(const RecompileRequest& request, std::uint32_t hostSubgroupSize, std::vector<std::byte>& key);

[[nodiscard]] std::string EntryName(std::span<const std::byte> key);

[[nodiscard]] std::string PipelineCacheFileName(std::uint32_t vendorID, std::uint32_t deviceID, std::uint32_t driverVersion, std::span<const std::uint8_t> uuid);
[[nodiscard]] bool IsPipelineCacheFileName(const std::filesystem::path& name);
[[nodiscard]] std::filesystem::path SeedMarker(const std::filesystem::path& pipelineCacheFile);

void EncodeResult(const RecompileResult& result, std::vector<std::byte>& out);
[[nodiscard]] bool DecodeResult(std::span<const std::byte> bytes, RecompileResult& result, std::shared_ptr<const void> owner = nullptr);
[[nodiscard]] bool ValidateCachedSpirv(std::span<const std::uint32_t> words, bool nonConstantImageOffsets);

[[nodiscard]] std::vector<std::byte> EncodeEntry(std::span<const std::byte> key, const CompiledVariant& variant, std::uint64_t frontVersion = FrontVersion());
[[nodiscard]] std::vector<std::byte> EncodeEntryAt(std::span<const std::byte> key, const CompiledVariant& variant, std::uint64_t frontVersion, std::uint32_t format);
[[nodiscard]] LoadStatus DecodeEntry(std::span<const std::byte> file, std::span<const std::byte> key, CompiledVariant& variant, std::shared_ptr<const void> owner = nullptr, bool mapped = false);
[[nodiscard]] LoadStatus DecodePrebuiltEntry(std::span<const std::byte> file, std::span<const std::byte> key, CompiledVariant& variant, bool nonConstantImageOffsets);

void BuildPlanKey(const RecompileRequest& request, std::uint32_t hostSubgroupSize, std::vector<std::byte>& key);
[[nodiscard]] bool EncodePlan(const IrResourcePlan& plan, std::vector<std::byte>& out);
[[nodiscard]] bool DecodePlan(std::span<const std::byte> bytes, IrResourcePlan& plan);
[[nodiscard]] std::vector<std::byte> EncodePlanEntry(std::span<const std::byte> key, const IrResourcePlan& plan);
[[nodiscard]] LoadStatus DecodePlanEntry(std::span<const std::byte> file, std::span<const std::byte> key, IrResourcePlan& plan);

[[nodiscard]] bool Enabled();
[[nodiscard]] std::filesystem::path EntryDirectory();

[[nodiscard]] bool Load(std::span<const std::byte> key, CompiledVariant& variant, bool nonConstantImageOffsets = false);
[[nodiscard]] LoadStatus Find(std::span<const std::byte> key, CompiledVariant& variant, bool nonConstantImageOffsets = false);
void NoteFrontEndChange(bool reused);
void NoteReuseCheck(bool mismatch);
void Store(std::vector<std::byte> key, std::shared_ptr<const CompiledVariant> variant);
[[nodiscard]] std::shared_ptr<const CompiledVariant> Persist(std::span<const std::byte> key, const CompiledVariant& variant);
[[nodiscard]] bool LoadPlan(std::span<const std::byte> key, IrResourcePlan& plan);
[[nodiscard]] std::shared_ptr<const IrResourcePlan> LoadSharedPlan(std::span<const std::byte> key, std::uint64_t shaderHash);
void StorePlan(std::vector<std::byte> key, std::shared_ptr<const IrResourcePlan> plan);
[[nodiscard]] bool LoadSpecialized(std::span<const std::byte> key, SharedSpirv& words, bool* pending = nullptr, std::size_t expectedWords = 0);
[[nodiscard]] std::vector<std::byte> StoredSpecializedKey(std::span<const std::byte> key);
[[nodiscard]] LoadStatus FindSpecialized(std::span<const std::byte> key, SharedSpirv& words, SpirvContentHash& input, bool* pending = nullptr, std::size_t expectedWords = 0);
void StoreSpecialized(std::vector<std::byte> key, std::vector<std::uint32_t> words, SpirvContentHash input = {});
void NoteSpecializedFrontEndChange(bool reused);
[[nodiscard]] std::shared_ptr<const CompiledVariant> Refresh(std::span<const std::byte> key, const CompiledVariant& variant);
[[nodiscard]] bool RefreshSpecialized(std::span<const std::byte> key, std::span<const std::uint32_t> words, const SpirvContentHash& input);
void Flush();
void HoldWrites(bool held);
void SetRefreshProbe(std::function<void(const std::filesystem::path&)> probe);
void ReleaseMapped(const SharedSpirv& spirv) noexcept;
[[nodiscard]] bool MapsSpecialized() noexcept;
void ReleaseRead(const SharedSpirv& spirv) noexcept;

class ReadScope {
public:
    explicit ReadScope(const SharedSpirv& spirv) noexcept : spirv(spirv) {}
    ReadScope(const ReadScope&) = delete;
    ReadScope& operator=(const ReadScope&) = delete;
    ~ReadScope() { ReleaseRead(spirv); }

private:
    const SharedSpirv& spirv;
};

void Shutdown();
[[nodiscard]] unsigned Writers();
[[nodiscard]] std::uint64_t MappedBytes();
[[nodiscard]] Counters Totals();
void SetZstdEnabled(bool enabled);
[[nodiscard]] bool ZstdEnabled();
void SetMaterializedSpirvBudget(std::uint64_t bytes);
[[nodiscard]] std::uint64_t MaterializedSpirvBudget();
[[nodiscard]] std::uint64_t MaterializedSpirvBytes();

}

#endif
