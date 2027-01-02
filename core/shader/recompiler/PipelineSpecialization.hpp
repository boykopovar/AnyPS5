#ifndef CORE_SHADER_RECOMPILER_PIPELINESPECIALIZATION_HPP
#define CORE_SHADER_RECOMPILER_PIPELINESPECIALIZATION_HPP

#include <cstdint>
#include <cstdlib>
#include <string_view>

namespace ShaderRecompiler {

struct PipelineSpecializationConstant {
    std::uint32_t id;
    std::uint32_t value;

    bool operator==(const PipelineSpecializationConstant&) const = default;
};

namespace PipelineSpecialization {

inline constexpr std::uint32_t CompareBase = 49152u;
inline constexpr std::uint32_t CompareWords = 3u;
inline constexpr std::uint32_t BufferBase = 0u;
inline constexpr std::uint32_t BufferWords = 4u;
inline constexpr std::uint32_t ImageBase = 1024u;
inline constexpr std::uint32_t ImageWords = 5u;
inline constexpr std::uint32_t PackedStoreSwizzleModeBase = 65408u;
inline constexpr std::uint32_t ImageComponentBase = 65536u;
inline constexpr std::uint32_t ImageComponentBits = 2u;
inline constexpr std::uint32_t NormalizedImageBase = 65664u;
inline constexpr std::uint32_t CompareReferenceFormatBase = 65920u;
inline constexpr std::uint32_t GuestExtentBase = 66048u;
inline constexpr std::uint32_t ScaledImageMinWidth = 1280u;
inline constexpr std::uint32_t ScaledImageMinHeight = 720u;
inline constexpr std::uint32_t D16TowardZeroBase = 65792u;
inline constexpr std::uint32_t RectListCullNan = 65407u;
inline constexpr std::uint32_t ImageNormalizedValues = 1u << (4u * ImageComponentBits);
inline constexpr std::uint32_t ImageAtomicsIgnored = 1u << (4u * ImageComponentBits + 1u);
enum class ImageComponentConstant : std::uint32_t { None, Zero, IntegerOne, FloatOne };
inline constexpr std::uint32_t VertexBase = 4096u;
inline constexpr std::uint32_t VertexWords = 6u;
inline constexpr std::uint32_t PushDataOffset = 8188u;
inline constexpr std::uint32_t ExportBase = 8192u;
inline constexpr std::uint32_t ExportPackingBase = 8224u;
inline constexpr std::uint32_t DualSourceBlend = 8232u;
inline constexpr std::uint32_t RasterPrimitive = 8233u;
inline constexpr std::uint32_t LayerExported = 8234u;
inline constexpr std::uint32_t StencilReferenceOffset = 8235u;
inline constexpr std::uint32_t ReversedBlend = 8236u;
inline constexpr std::uint32_t MeshLayerBase = 8237u;
inline constexpr std::uint32_t MeshLayerCount = 8238u;
inline constexpr std::uint32_t StorePages = 8239u;
inline constexpr std::uint32_t DepthRemapBase = 8240u;
inline constexpr std::uint32_t DepthRemapWords = 1u;
inline constexpr std::uint32_t WorkgroupOffsetBase = 8241u;
inline constexpr std::uint32_t WorkgroupOffsetWords = 3u;
inline constexpr std::uint32_t AtomicLockTableBase = 8244u;
inline constexpr std::uint32_t AtomicLockTableWords = 2u;
inline constexpr std::uint32_t SampleCounterBase = 8246u;
inline constexpr std::uint32_t SampleCounterWords = 2u;
inline constexpr std::uint32_t FragCoordScale = 8248u;
inline constexpr std::uint32_t HeapCountBase = 8256u;
inline constexpr std::uint32_t MipCountBase = 8320u;
inline constexpr std::uint32_t CubeFaceLimitBase = 8448u;
inline constexpr std::uint32_t DescriptorQueryBase = 8704u;
inline constexpr std::uint32_t StoreQuantizeBase = 12288u;
inline constexpr std::uint32_t StoreQuantizeWords = 4u;
inline constexpr std::uint32_t StoreChannelsBase = 12800u;
inline constexpr std::uint32_t DescriptorIndexBase = 16384u;
inline constexpr std::uint32_t DescriptorIndexStride = 256u;
inline constexpr std::uint32_t FoldOffsetBase = 59456u;
inline constexpr std::uint32_t UnnormalizedBaseLevelBase = 57408u;
inline constexpr std::uint32_t MirrorUnnormalizedBase = 59584u;
inline constexpr std::uint32_t MirrorUnnormalizedNative = 32u;
inline constexpr std::uint32_t MinLodBase = 57600u;
inline constexpr std::uint32_t SamplerLodBiasBase = 59712u;
inline constexpr float SamplerLodBiasShaderThreshold = 15.0f;
inline constexpr std::uint32_t GatherLodBase = 57792u;
inline constexpr std::uint32_t GatherLodBiasBase = 59840u;
inline constexpr std::uint32_t GatherImageMinLodBase = 57920u;
inline constexpr std::uint32_t FmaskFormatBase = 58048u;
inline constexpr std::uint32_t VolumeGatherBase = 58176u;
inline constexpr std::uint32_t GatherImageShapeBase = 58432u;
inline constexpr std::uint32_t StorageReadBase = 58560u;
inline constexpr std::uint32_t VolumeFilterBase = 59008u;
inline constexpr std::uint32_t HalfBorderUnnormalizedBase = 59968u;
inline constexpr std::uint32_t UnnormalizedScaledBase = 60096u;
inline constexpr std::uint32_t PointRoundCoordBase = 58752u;
inline constexpr std::uint32_t PointRoundCoordSnap = 1u;
inline constexpr std::uint32_t PointRoundCoordUnnormalized = 2u;
inline constexpr std::uint32_t PointRoundCoordMinLodShift = 3u;
inline constexpr std::uint32_t PointRoundCoordMaxLodShift = 15u;
inline constexpr std::uint32_t PointRoundCoordLodMask = 0xfffu;
inline constexpr std::uint32_t PointRoundCoordFixedLevel = 1u << 27u;
inline constexpr std::uint32_t PointRoundCoordGuestBiasBeyond = 1u << 28u;
inline constexpr std::uint32_t ScaleUnnormalizedBase = 58880u;
inline constexpr std::uint32_t GatherBorderBase = 59328u;
inline constexpr std::uint32_t GatherCompareFunctionShift = 2u;
inline constexpr std::uint32_t PackedGatherClampBase = 60224u;
inline constexpr std::uint32_t PackedGatherClampToEdge = 0x92u;

inline constexpr std::uint32_t DescriptorIndex(std::uint32_t binding, std::uint32_t element) {
    return DescriptorIndexBase + binding * DescriptorIndexStride + element;
}

inline constexpr bool IsWorkgroupOffset(std::uint32_t id) {
    return id >= WorkgroupOffsetBase && id < WorkgroupOffsetBase + WorkgroupOffsetWords;
}

inline constexpr bool IsDispatchSupplied(std::uint32_t id) {
    return IsWorkgroupOffset(id) || id == StorePages;
}

inline constexpr bool IsAtomicLockTable(std::uint32_t id) {
    return id >= AtomicLockTableBase && id < AtomicLockTableBase + AtomicLockTableWords;
}

inline bool SwitchValueOn(const char* value) {
    return value != nullptr && std::string_view(value) != "" && std::string_view(value) != "0";
}

inline bool SwitchOn(const char* name) {
    return SwitchValueOn(std::getenv(name));
}

inline constexpr const char* RuntimeDescriptorFieldsSwitch = "APS5_RUNTIME_DESCRIPTOR_FIELDS";
inline constexpr const char* RuntimeGraphicsFieldsSwitch = "APS5_RUNTIME_GRAPHICS_FIELDS";

inline bool RuntimeDescriptorFields(bool compute) {
    static const bool enabled = SwitchOn(RuntimeDescriptorFieldsSwitch);
    return compute && enabled;
}

inline constexpr std::string_view RuntimeGraphicsStrideValue = "stride";

inline const char* RuntimeGraphicsFieldsValue(const char* value) {
    if (!SwitchValueOn(value)) return nullptr;
    return std::string_view(value) == RuntimeGraphicsStrideValue ? RuntimeGraphicsStrideValue.data() : "1";
}

inline bool RuntimeGraphicsFields(bool compute) {
    static const bool enabled = SwitchOn(RuntimeGraphicsFieldsSwitch);
    return !compute && enabled;
}

inline bool RuntimeGraphicsFormats(bool compute) {
    static const bool enabled = [] {
        const char* value = RuntimeGraphicsFieldsValue(std::getenv(RuntimeGraphicsFieldsSwitch));
        return value != nullptr && std::string_view(value) == "1";
    }();
    return !compute && enabled;
}

inline bool RuntimeBufferWords(bool compute) {
    return compute || RuntimeGraphicsFields(compute);
}

inline bool RuntimeBufferStride(bool compute) {
    static const bool enabled = std::getenv("APS5_NO_RUNTIME_BUFFER_WORDS") == nullptr && std::getenv("APS5_NO_RUNTIME_BUFFER_STRIDE") == nullptr;
    return RuntimeBufferWords(compute) && enabled;
}

inline bool RuntimeBufferFormat(bool compute, bool descriptorFormatted, bool typed, bool readOnly) {
    static const bool enabled = std::getenv("APS5_NO_RUNTIME_BUFFER_WORDS") == nullptr && std::getenv("APS5_NO_RUNTIME_BUFFER_FORMAT") == nullptr;
    static const bool typedFormat = std::getenv("APS5_RUNTIME_TYPED_BUFFER_FORMAT") != nullptr;
    static const bool formattedFormat = std::getenv("APS5_RUNTIME_FORMATTED_BUFFER_FORMAT") != nullptr;
    static const bool writtenFormattedFormat = std::getenv("APS5_RUNTIME_WRITTEN_FORMATTED_BUFFER_FORMAT") != nullptr;
    if (!RuntimeBufferWords(compute) || !enabled) return false;
    if (descriptorFormatted) return compute ? formattedFormat && (readOnly || writtenFormattedFormat) : RuntimeGraphicsFormats(compute) && readOnly;
    return !typed || (compute ? typedFormat : RuntimeGraphicsFormats(compute));
}

inline bool RuntimeBufferAlignment(bool compute, bool readOnly) {
    static const bool enabled = std::getenv("APS5_NO_RUNTIME_BUFFER_WORDS") == nullptr && std::getenv("APS5_NO_RUNTIME_BUFFER_ALIGNMENT") == nullptr;
    static const bool written = std::getenv("APS5_RUNTIME_WRITTEN_BUFFER_ALIGNMENT") != nullptr;
    return RuntimeBufferWords(compute) && enabled && (readOnly || written);
}

inline constexpr bool IsSampleCounter(std::uint32_t id) {
    return id >= SampleCounterBase && id < SampleCounterBase + SampleCounterWords;
}

inline constexpr bool IsPipelineAddress(std::uint32_t id) {
    return IsAtomicLockTable(id) || IsSampleCounter(id);
}

}

}

#endif
