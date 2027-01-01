#ifndef CORE_SHADER_RECOMPILIER_OPTIMIZATION_INCLUDE_OPTIMIZATION_RESOURCEMATERIALIZER_HPP
#define CORE_SHADER_RECOMPILIER_OPTIMIZATION_INCLUDE_OPTIMIZATION_RESOURCEMATERIALIZER_HPP

#include "IntermediateRepresentation/IrProgram.hpp"
#include "Optimization/SrtWalker.hpp"
#include "ImageTableAbi.hpp"
#include "BindlessImageAbi.hpp"
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <span>
#include <string>
#include <vector>

namespace ShaderRecompiler {

struct ImageTableElement {
    std::array<std::uint32_t, 8> words{};
    RdnaImageDimension dimension = RdnaImageDimension::Unknown;
    bool depthCompare = false;
    DescriptorBindingKind kind = DescriptorBindingKind::Buffers;
    SamplerMask samplers{};
    bool atomic = false;
    bool atomic64 = false;

    bool operator==(const ImageTableElement& other) const = default;
};

struct ImageTableSamplerElement {
    std::array<std::uint32_t, 4> words{};
    bool compare = false;
    bool point = false;
    bool integerBorder = false;

    bool operator==(const ImageTableSamplerElement& other) const = default;
};

struct ImageTablePoisonRecord {
    std::array<std::uint32_t, 8> words{};
    std::uint32_t dwordCount = 0;
    std::uint32_t resource = 0;
    ImageTableAbi::PoisonReason reason = ImageTableAbi::PoisonReason::OutsideSnapshot;

    bool operator==(const ImageTablePoisonRecord& other) const = default;
};

struct ResolvedImageTables {
    std::vector<std::uint32_t> map;
    std::vector<ImageTableElement> elements;
    std::vector<ImageTableSamplerElement> samplers;
    std::vector<ImageTablePoisonRecord> poison;
    std::uint32_t faults = 0;

    bool operator==(const ResolvedImageTables& other) const = default;
};

struct ImageTableReuseCounts {
    std::uint64_t unwritten = 0;
    std::uint64_t compared = 0;
    std::uint64_t wordsRead = 0;
    std::uint64_t shared = 0;
    std::uint64_t columns = 0;
    std::uint64_t resolutions = 0;
    std::uint64_t resolutionsShared = 0;
    std::uint64_t resolutionCalls = 0;
    std::uint64_t layoutShared = 0;
    std::uint64_t decodes = 0;
    std::uint64_t decodesShared = 0;
    std::uint64_t columnHits = 0;
    std::uint64_t columnInsertions = 0;
};

struct RuntimeImageModeMatch {
    std::optional<std::uint32_t> mode;
    ImageTableAbi::PoisonReason reason = ImageTableAbi::PoisonReason::InvalidFormat;
    std::string detail;
};

class ConvertedSampleRequired : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct ViewLevelsPastChain {
    std::uint32_t levels = 0;
    bool base = false;
};

class LayerRowSamplesRequired : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct BindlessInterface {
    std::uint64_t id = 0;
    ImageResource image;
    std::vector<ImageResource> modes;
};

class ResourceMaterializer {
public:
    static ViewLevelsPastChain LevelsPastChain(const DescriptorValue& descriptor);
    static std::uint32_t EmulatedCompareState(const ShaderInfo& info, const ResourceSnapshot& snapshot, std::uint32_t index);
    static std::uint32_t VolumeGatherState(const ShaderInfo& info, const ResourceSnapshot& snapshot, std::uint32_t index);
    static std::uint32_t VolumeCompareState(const ShaderInfo& info, const ResourceSnapshot& snapshot, std::uint32_t index);
    void ApplyStaticInterface(IrProgram& program, bool nativeSampleOffsets = true) const;
    static void MarkNarrowImageAtomics(IrProgram& program, bool enabled);
    static std::vector<ImageResource> RuntimeImageModes(const ImageResource& image);
    static ImageModeList SharedRuntimeImageModes(const ImageResource& image);
    static std::string RuntimeImageModeName(const ImageResource& mode);
    static RuntimeImageModeMatch TryRuntimeImageMode(const ImageResource& image, const DescriptorValue& descriptor, std::span<const ImageResource> modes, bool asBound = false);
    static std::uint32_t RuntimeImageMode(const ImageResource& image, const DescriptorValue& descriptor, std::span<const ImageResource> modes);
    static bool DescriptorOnlyQuery(const ImageResource& image);
    static std::uint32_t ShortCubeFaceLimit(const DescriptorValue& descriptor);
    static void PrepareImageModes(ShaderInfo& info);
    static std::uint32_t StorageReadImage(const ShaderInfo& info, std::uint32_t sampled);
    static bool StorageReadCandidate(const ImageResource& storage, const ImageResource& sampled);
    static const char* UnnormalizedSampleMismatch(const ImageResource& image);
    static void MergeRanges(std::vector<std::pair<std::uint64_t, std::uint64_t>>& ranges);
    static std::shared_ptr<const ResolvedImageTables> ResolveImageTablesShared(const ShaderInfo& info, const ResourceSnapshot& snapshot, std::uint64_t memoKey);
    static std::shared_ptr<const ResolvedImageTables> UnboundImageTables(const ShaderInfo& info, const ResourceSnapshot& snapshot);
    static std::uint32_t ImageTableCount(const ShaderInfo& info);
    static bool NullImageDescriptor(const ImageResource& image, const DescriptorValue& descriptor);
    static bool IgnoresImageAtomics(const ImageResource& image, const DescriptorValue& descriptor);
    static bool IgnoresImageReads(const ImageResource& image, const DescriptorValue& descriptor);
    static ResolvedImageTables ResolveImageTables(const ShaderInfo& info, const ResourceSnapshot& snapshot, std::uint64_t memoKey = 0);
    static bool BindlessCandidate(const ImageResource& image, IrShaderStage stage);
    static bool BindlessImage(const ShaderInfo& info, IrShaderStage stage, std::uint32_t resource);
    static bool UsesBindlessImages(const ShaderInfo& info, IrShaderStage stage);
    static bool AllBindlessImageTables(const ShaderInfo& info, IrShaderStage stage);
    static bool RequiresPointSampler(const ImageResource& mode);
    static std::uint64_t BindlessInterfaceId(const ImageResource& image, std::span<const ImageResource> modes);
    static std::uint64_t RegisterBindlessInterface(const ImageResource& image, std::span<const ImageResource> modes);
    static void RegisterBindlessInterfaces(const ShaderInfo& info, IrShaderStage stage);
    static std::shared_ptr<const BindlessInterface> FindBindlessInterface(std::uint64_t id);
    static std::vector<BindlessImageAbi::TableRegistration> BindlessTables(const ShaderInfo& info, IrShaderStage stage, const ResourceSnapshot& snapshot);
    [[nodiscard]] IrResourcePlan ExtractPlan(const IrProgram& program) const;
    static void CompactPlan(IrResourcePlan& plan);
    static void DropIrStorage(IrResourcePlan& plan);
    void Materialize(const IrResourcePlan& program, const SrtRuntime& runtime, ResourceSnapshot& snapshot) const;
    static std::uint64_t SpecializationNanoseconds();
    static ImageTableReuseCounts TableReuse();
    static std::uint64_t EvaluateNanoseconds();
    static std::uint64_t MaterializeNanoseconds();
};

}

#endif
