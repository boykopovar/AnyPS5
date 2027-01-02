#include "GraphicsTests.hpp"
#include "AllocationCounter.hpp"
#include "Optimization/DescriptorBindingBuilder.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestSamplerResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Sampler.hpp"
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <type_traits>
#include <limits>

namespace {

using namespace AgcDriver::Graphics;

struct Fields {
    std::uint32_t clampX = 2;
    std::uint32_t clampY = 2;
    std::uint32_t clampZ = 2;
    std::uint32_t maxAnisoRatio = 0;
    std::uint32_t depthCompareFunc = 0;
    bool forceUnormCoords = false;
    std::uint32_t anisoThreshold = 0;
    bool forceSrgb = false;
    std::uint32_t anisoBias = 0;
    bool truncCoord = false;
    bool disableCubeWrap = false;
    std::uint32_t filterMode = 0;
    bool disableDegamma = false;
    std::uint32_t minLodRaw = 0;
    std::uint32_t maxLodRaw = 0xc00;
    std::uint32_t perfMip = 0;
    std::uint32_t perfZ = 0;
    std::uint32_t lodBiasRaw = 0;
    std::uint32_t lodBiasSec = 0;
    std::uint32_t xyMagFilter = 1;
    std::uint32_t xyMinFilter = 1;
    std::uint32_t zFilter = 1;
    std::uint32_t mipFilter = 2;
    bool pointPreclamp = false;
    bool anisoOverride = false;
    bool blendZeroPrt = false;
    std::uint32_t borderColorType = 0;
};

std::array<std::uint32_t, 4> pack(const Fields& f) {
    std::array<std::uint32_t, 4> words{};
    words[0] = (f.clampX & 0x7u) | ((f.clampY & 0x7u) << 3u) | ((f.clampZ & 0x7u) << 6u) | ((f.maxAnisoRatio & 0x7u) << 9u)
        | ((f.depthCompareFunc & 0x7u) << 12u) | ((f.forceUnormCoords ? 1u : 0u) << 15u) | ((f.anisoThreshold & 0x7u) << 16u)
        | ((f.forceSrgb ? 1u : 0u) << 20u) | ((f.anisoBias & 0x3fu) << 21u) | ((f.truncCoord ? 1u : 0u) << 27u)
        | ((f.disableCubeWrap ? 1u : 0u) << 28u) | ((f.filterMode & 0x3u) << 29u) | ((f.disableDegamma ? 1u : 0u) << 31u);
    words[1] = (f.minLodRaw & 0xfffu) | ((f.maxLodRaw & 0xfffu) << 12u) | ((f.perfMip & 0xfu) << 24u) | ((f.perfZ & 0xfu) << 28u);
    words[2] = (f.lodBiasRaw & 0x3fffu) | ((f.lodBiasSec & 0x3fu) << 14u) | ((f.xyMagFilter & 0x3u) << 20u)
        | ((f.xyMinFilter & 0x3u) << 22u) | ((f.zFilter & 0x3u) << 24u) | ((f.mipFilter & 0x3u) << 26u)
        | ((f.pointPreclamp ? 1u : 0u) << 28u) | ((f.anisoOverride ? 1u : 0u) << 29u) | ((f.blendZeroPrt ? 1u : 0u) << 30u);
    words[3] = (f.borderColorType & 0x3u) << 30u;
    return words;
}

template<typename TAction>
void reject(TAction action, std::string_view reason) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        Require(std::string_view(error.what()).find(reason) != std::string_view::npos, std::string("unexpected guest sampler test error: ") + error.what());
        return;
    }
    throw std::runtime_error(std::string("expected guest sampler rejection: ") + std::string(reason));
}

void rejectFields(const Fields& f, std::string_view reason) {
    const auto words = pack(f);
    reject([&] { DecodeSamplerResource(words); }, reason);
}

void rejectUnnormalized(const Fields& f, std::string_view reason) {
    const auto words = pack(f);
    reject([&] { DecodeSamplerResource(words, true); }, reason);
}

void requireUnnormalized(const GuestSamplerResource& result, const char* what) {
    Require(result.unnormalizedCoordinates, std::string(what) + ": unnormalized coordinates were not decoded");
    Require(result.mipmapMode == VK_SAMPLER_MIPMAP_MODE_NEAREST && result.minLod == 0.0f && result.maxLod == 0.0f, std::string(what) + ": unnormalized coordinates need nearest mips and a zero LOD range");
    Require(result.lodBias == 0.0f && !result.anisotropyEnable && result.maxAnisotropy == 1.0f, std::string(what) + ": unnormalized coordinates need no LOD bias and no anisotropy");
}

bool nearlyEqual(float a, float b) {
    return std::fabs(a - b) < 0.001f;
}

struct SamplerCapture {
    bool created = false;
    const void* next = nullptr;
    VkSamplerReductionMode reductionMode = VK_SAMPLER_REDUCTION_MODE_MAX_ENUM;
    bool borderMapping = false;
    VkComponentMapping borderComponents{};
    bool borderSrgb = false;
    VkSamplerCreateFlags flags = 0;
    bool anisotropyEnable = false;
    float maxAnisotropy = 0.0f;
    float mipLodBias = 0.0f;
    VkSamplerAddressMode addressModeU = VK_SAMPLER_ADDRESS_MODE_MAX_ENUM;
    VkSamplerAddressMode addressModeV = VK_SAMPLER_ADDRESS_MODE_MAX_ENUM;
    VkSamplerAddressMode addressModeW = VK_SAMPLER_ADDRESS_MODE_MAX_ENUM;
    VkSamplerMipmapMode mipmapMode = VK_SAMPLER_MIPMAP_MODE_MAX_ENUM;
};
SamplerCapture samplerCapture;

template<typename THandle>
THandle fakeHandle(std::uint64_t value) {
    if constexpr (std::is_pointer_v<THandle>) return reinterpret_cast<THandle>(static_cast<std::uintptr_t>(value));
    else return static_cast<THandle>(value);
}

VKAPI_ATTR VkResult VKAPI_CALL captureCreateSampler(VkDevice, const VkSamplerCreateInfo* info, const VkAllocationCallbacks*, VkSampler* sampler) {
    samplerCapture.created = true;
    samplerCapture.next = info->pNext;
    samplerCapture.flags = info->flags;
    samplerCapture.anisotropyEnable = info->anisotropyEnable == VK_TRUE;
    samplerCapture.maxAnisotropy = info->maxAnisotropy;
    samplerCapture.mipLodBias = info->mipLodBias;
    samplerCapture.addressModeU = info->addressModeU;
    samplerCapture.addressModeV = info->addressModeV;
    samplerCapture.addressModeW = info->addressModeW;
    samplerCapture.mipmapMode = info->mipmapMode;
    const auto* reduction = static_cast<const VkSamplerReductionModeCreateInfoEXT*>(info->pNext);
    if (reduction != nullptr && reduction->sType == VK_STRUCTURE_TYPE_SAMPLER_REDUCTION_MODE_CREATE_INFO_EXT && reduction->pNext == nullptr) samplerCapture.reductionMode = reduction->reductionMode;
    for (const auto* next = static_cast<const VkBaseInStructure*>(info->pNext); next != nullptr; next = next->pNext) {
        if (next->sType != VK_STRUCTURE_TYPE_SAMPLER_BORDER_COLOR_COMPONENT_MAPPING_CREATE_INFO_EXT) continue;
        const auto* border = reinterpret_cast<const VkSamplerBorderColorComponentMappingCreateInfoEXT*>(next);
        samplerCapture.borderMapping = true;
        samplerCapture.borderComponents = border->components;
        samplerCapture.borderSrgb = border->srgb == VK_TRUE;
    }
    *sampler = fakeHandle<VkSampler>(0x5a);
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL captureDestroySampler(VkDevice, VkSampler, const VkAllocationCallbacks*) {}

struct LimitedSamplers {
    static inline std::size_t live = 0;
    static inline std::size_t limit = 0;
    static VKAPI_ATTR VkResult VKAPI_CALL Create(VkDevice, const VkSamplerCreateInfo*, const VkAllocationCallbacks*, VkSampler* sampler) {
        if (live >= limit) return VK_ERROR_TOO_MANY_OBJECTS;
        *sampler = reinterpret_cast<VkSampler>(++live);
        return VK_SUCCESS;
    }
    static VKAPI_ATTR void VKAPI_CALL Destroy(VkDevice, VkSampler, const VkAllocationCallbacks*) { --live; }
    static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL Proc(VkDevice, const char* name) {
        if (std::strcmp(name, "vkCreateSampler") == 0) return reinterpret_cast<PFN_vkVoidFunction>(&Create);
        if (std::strcmp(name, "vkDestroySampler") == 0) return reinterpret_cast<PFN_vkVoidFunction>(&Destroy);
        return nullptr;
    }
};

PFN_vkVoidFunction VKAPI_CALL captureProc(VkDevice, const char* name) {
    if (std::strcmp(name, "vkCreateSampler") == 0) return reinterpret_cast<PFN_vkVoidFunction>(captureCreateSampler);
    if (std::strcmp(name, "vkDestroySampler") == 0) return reinterpret_cast<PFN_vkVoidFunction>(captureDestroySampler);
    return nullptr;
}

SamplerCapture createSampler(const Context& context, const GuestSamplerResource& resource, const std::optional<BorderComponentMapping>& borderMapping = std::nullopt) {
    samplerCapture = {};
    const Sampler sampler(context, resource, borderMapping);
    Require(sampler.Handle() != VK_NULL_HANDLE, "sampler test did not create a sampler");
    return samplerCapture;
}

void RunSamplerReductionTests(const Fields& base) {
    Context context{};
    context.limits.maxSamplerAnisotropy = 1.0f;
    context.deviceProc = captureProc;
    context.samplerFilterMinmax = true;
    context.samplerFilterMinmaxAcrossMips = true;

    const std::array<std::uint32_t, 4> capturedSampler{0x20000092u, 0x00fff000u, 0x05500000u, 0u};
    const auto captured = DecodeSamplerResource(capturedSampler);
    Require(captured.reductionMode == VK_SAMPLER_REDUCTION_MODE_MIN_EXT, "captured min-reduction sampler decoded to another reduction mode");
    Require(captured.magFilter == VK_FILTER_LINEAR && captured.minFilter == VK_FILTER_LINEAR && captured.mipmapMode == VK_SAMPLER_MIPMAP_MODE_NEAREST, "captured min-reduction sampler filters decoded incorrectly");
    Require(captured.addressModeU == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE && captured.addressModeV == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE && captured.addressModeW == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, "captured min-reduction sampler address modes decoded incorrectly");
    Require(!captured.anisotropyEnable && captured.compareOp == VK_COMPARE_OP_NEVER && nearlyEqual(captured.maxLod, 4095.0f / 256.0f), "captured min-reduction sampler fields decoded incorrectly");

    const std::array modes{VK_SAMPLER_REDUCTION_MODE_WEIGHTED_AVERAGE_EXT, VK_SAMPLER_REDUCTION_MODE_MIN_EXT, VK_SAMPLER_REDUCTION_MODE_MAX_EXT};
    for (std::uint32_t mode = 0; mode < modes.size(); ++mode) {
        for (const std::uint32_t filter : {0u, 1u}) {
            Fields reduced = base;
            reduced.filterMode = mode;
            reduced.xyMagFilter = filter;
            reduced.xyMinFilter = filter;
            reduced.mipFilter = 1;
            const auto decoded = DecodeSamplerResource(pack(reduced));
            Require(decoded.reductionMode == modes.at(mode), "sampler reduction mode decoded incorrectly");
            const auto created = createSampler(context, decoded);
            Require(created.created, "sampler test did not reach vkCreateSampler");
            if (mode == 0u) Require(created.next == nullptr, "a weighted-average sampler chained a reduction mode");
            else Require(created.reductionMode == modes.at(mode), "a min or max sampler did not chain its reduction mode");
            const Sampler sampler(context, decoded);
            Require(sampler.RequiresFilterMinmax() == (mode != 0u && filter == 1u), "sampler min/max format requirement is wrong");
        }
    }
    Fields noMip = base;
    noMip.filterMode = 2;
    noMip.mipFilter = 0;
    Require(DecodeSamplerResource(pack(noMip)).reductionMode == VK_SAMPLER_REDUCTION_MODE_MAX_EXT, "a max sampler without mip filtering was not decoded");
    Fields linearMip = base;
    linearMip.mipFilter = 2;
    for (std::uint32_t mode = 1; mode < modes.size(); ++mode) {
        for (const std::uint32_t filter : {0u, 1u}) {
            linearMip.filterMode = mode;
            linearMip.xyMagFilter = filter;
            linearMip.xyMinFilter = filter;
            const auto decoded = DecodeSamplerResource(pack(linearMip));
            Require(decoded.reductionMode == modes.at(mode) && decoded.mipmapMode == VK_SAMPLER_MIPMAP_MODE_LINEAR, "a min or max sampler with a linear mip filter decoded incorrectly");
            const auto created = createSampler(context, decoded);
            Require(created.reductionMode == modes.at(mode), "a min or max sampler with a linear mip filter did not chain its reduction mode");
            Require(Sampler(context, decoded).RequiresFilterMinmax(), "a min or max sampler with a linear mip filter does not require min/max filtering");
        }
    }
    context.samplerFilterMinmaxAcrossMips = false;
    reject([&] { createSampler(context, DecodeSamplerResource(pack(linearMip))); }, "lavapipe does not reduce across both levels");
    linearMip.mipFilter = 1;
    static_cast<void>(createSampler(context, DecodeSamplerResource(pack(linearMip))));
    context.samplerFilterMinmaxAcrossMips = true;

    for (const std::uint32_t mip : {1u, 2u}) {
        Fields blendMode = base;
        blendMode.filterMode = 3;
        blendMode.xyMagFilter = 1;
        blendMode.xyMinFilter = 1;
        blendMode.mipFilter = mip;
        const auto decoded = DecodeSamplerResource(pack(blendMode));
        Require(decoded.reductionMode == VK_SAMPLER_REDUCTION_MODE_WEIGHTED_AVERAGE_EXT, "filter mode 3 did not decode to a weighted average");
        const auto created = createSampler(context, decoded);
        Require(created.created && created.next == nullptr, "a filter mode 3 sampler chained a reduction mode");
        Require(!Sampler(context, decoded).RequiresFilterMinmax(), "a filter mode 3 sampler requires min/max filtering");
    }
    Fields anisoReduction = base;
    anisoReduction.maxAnisoRatio = 2;
    anisoReduction.mipFilter = 1;
    context.samplerAnisotropy = true;
    context.limits.maxSamplerAnisotropy = 16.0f;
    for (std::uint32_t mode = 1; mode < modes.size(); ++mode) {
        for (const std::uint32_t filter : {2u, 3u}) {
            anisoReduction.filterMode = mode;
            anisoReduction.xyMagFilter = filter;
            anisoReduction.xyMinFilter = filter;
            const auto decoded = DecodeSamplerResource(pack(anisoReduction));
            Require(decoded.reductionMode == modes.at(mode) && decoded.anisotropyEnable && decoded.maxAnisotropy == 4.0f, "anisotropic min or max sampler decoded incorrectly");
            const auto created = createSampler(context, decoded);
            Require(created.reductionMode == modes.at(mode), "an anisotropic min or max sampler did not chain its reduction mode");
            Require(created.anisotropyEnable && created.maxAnisotropy == 4.0f, "an anisotropic min or max sampler lost its anisotropy");
            Require(Sampler(context, decoded).RequiresFilterMinmax() == (filter == 3u), "anisotropic sampler min/max format requirement is wrong");
        }
    }
    context.samplerAnisotropy = false;
    context.limits.maxSamplerAnisotropy = 1.0f;
    anisoReduction.filterMode = 0;
    Require(DecodeSamplerResource(pack(anisoReduction)).anisotropyEnable, "anisotropic weighted-average sampler was rejected");

    auto compared = captured;
    compared.compareEnable = true;
    reject([&] { createSampler(context, compared); }, "min or max reduction with depth comparison");
    auto weightedCompare = DecodeSamplerResource(pack(base));
    weightedCompare.compareEnable = true;
    Require(createSampler(context, weightedCompare).created, "weighted-average comparison sampler was rejected");
    context.samplerFilterMinmax = false;
    reject([&] { createSampler(context, captured); }, "min or max reduction which the device does not support");
    Require(createSampler(context, DecodeSamplerResource(pack(base))).created, "weighted-average sampler needs min/max support");

    context.formatProperties = [](VkPhysicalDevice, VkFormat format, VkFormatProperties* properties) {
        *properties = {};
        if (format == VK_FORMAT_R32_SFLOAT) properties->optimalTilingFeatures = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_MINMAX_BIT_EXT;
        if (format == VK_FORMAT_R32G32_SFLOAT) properties->optimalTilingFeatures = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
        if (format == VK_FORMAT_R8G8B8A8_UNORM) properties->linearTilingFeatures = VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_MINMAX_BIT_EXT;
    };
    context.samplerFilterMinmax = true;
    Fields minPoint = base;
    minPoint.filterMode = 1;
    minPoint.xyMagFilter = 0;
    minPoint.xyMinFilter = 0;
    minPoint.mipFilter = 1;
    const std::array samplers{std::make_shared<Sampler>(context, DecodeSamplerResource(pack(base))), std::make_shared<Sampler>(context, captured), std::make_shared<Sampler>(context, DecodeSamplerResource(pack(minPoint)))};
    RequireFilterMinmax(context, VK_FORMAT_R32_SFLOAT, 0b010u, samplers);
    RequireFilterMinmax(context, VK_FORMAT_R8G8B8A8_UNORM, 0u, samplers);
    RequireFilterMinmax(context, VK_FORMAT_R8G8B8A8_UNORM, 0b101u, samplers);
    reject([&] { RequireFilterMinmax(context, VK_FORMAT_R8G8B8A8_UNORM, 0b010u, samplers); }, "format 37 does not support min/max filtering is sampled through a min or max reduction sampler");
    reject([&] { RequireFilterMinmax(context, VK_FORMAT_R32G32_SFLOAT, 0b011u, samplers); }, "does not support min/max filtering");
    reject([&] { RequireFilterMinmax(context, VK_FORMAT_R32_SFLOAT, 0b1000u, samplers); }, "sampler element 3, which its shader does not bind");

    const auto borderSampler = [&](std::uint32_t clamp, std::uint32_t borderColorType) {
        Fields fields = base;
        fields.clampY = clamp;
        fields.borderColorType = borderColorType;
        return std::make_shared<Sampler>(context, DecodeSamplerResource(pack(fields)));
    };
    const std::array borderSamplers{borderSampler(6u, 0u), borderSampler(6u, 1u), borderSampler(6u, 2u), borderSampler(2u, 1u)};
    Require(!borderSamplers[0]->ReadsOpaqueBlackBorder() && borderSamplers[1]->ReadsOpaqueBlackBorder() && !borderSamplers[2]->ReadsOpaqueBlackBorder() && !borderSamplers[3]->ReadsOpaqueBlackBorder(), "opaque black border detection is wrong");
    for (std::uint32_t swizzle = 0; swizzle <= 5u; ++swizzle) RequireBorderSwizzle(swizzle, 0b1101u, borderSamplers);
    RequireBorderSwizzle(0u, 0b0010u, borderSamplers);
    RequireBorderSwizzle(4u, 0b0010u, borderSamplers);
    for (std::uint32_t swizzle : {1u, 2u, 3u, 5u}) reject([&] { RequireBorderSwizzle(swizzle, 0b0010u, borderSamplers); }, "moves the alpha channel is sampled through an opaque black border");
    reject([&] { RequireBorderSwizzle(1u, 0b10000u, borderSamplers); }, "sampler element 4, which its shader does not bind");

    const auto pointFiltered = [](const std::array<std::uint32_t, 4>& words) { return ShaderRecompiler::PointFilteredSamplerWord(words[0], words[2]); };
    Require(pointFiltered(pack(base)) == 0x05000000u, "a point-filtered weighted-average sampler kept its bilinear or linear mip filter");
    Fields blendModeThree = base;
    blendModeThree.filterMode = 3;
    Require(pointFiltered(pack(blendModeThree)) == pointFiltered(pack(base)), "a point-filtered filter mode 3 sampler, which blends as a weighted average, did not point-sample like filter mode 0");
    Require(pointFiltered(pack(minPoint)) == pack(minPoint)[2], "a point-filtered min sampler that already point-samples changed");
    reject([&] { pointFiltered(capturedSampler); }, "needs point filtering");
    Fields maxLinearMip = minPoint;
    maxLinearMip.filterMode = 2;
    maxLinearMip.mipFilter = 2;
    reject([&] { pointFiltered(pack(maxLinearMip)); }, "needs point filtering");
    Fields minAnisoPoint = minPoint;
    minAnisoPoint.xyMagFilter = 2;
    minAnisoPoint.xyMinFilter = 2;
    minAnisoPoint.maxAnisoRatio = 1;
    reject([&] { pointFiltered(pack(minAnisoPoint)); }, "needs point filtering");
}

void RunNonSeamlessCubeTests(const Fields& base) {
    Fields nonSeamless = base;
    nonSeamless.disableCubeWrap = true;
    const auto decoded = DecodeSamplerResource(pack(nonSeamless));
    Require(decoded.nonSeamlessCube, "DISABLE_CUBE_WRAP was not decoded as a non-seamless cube sampler");
    Require(!DecodeSamplerResource(pack(base)).nonSeamlessCube, "a sampler without DISABLE_CUBE_WRAP decoded as non-seamless");

    Context context{};
    context.limits.maxSamplerAnisotropy = 1.0f;
    context.deviceProc = captureProc;
    context.nonSeamlessCubeMap = true;
    Require((createSampler(context, decoded).flags & VK_SAMPLER_CREATE_NON_SEAMLESS_CUBE_MAP_BIT_EXT) != 0u, "a non-seamless cube sampler was created without VK_SAMPLER_CREATE_NON_SEAMLESS_CUBE_MAP_BIT_EXT");
    Require(createSampler(context, DecodeSamplerResource(pack(base))).flags == 0u, "a seamless sampler was created with flags");

    context.nonSeamlessCubeMap = false;
    Require(createSampler(context, decoded).flags == 0u, "a sampler set the non-seamless flag without the device feature");
}

void RunMirrorOnceTests(const Fields& base) {
    Context context{};
    context.limits.maxSamplerAnisotropy = 1.0f;
    context.deviceProc = captureProc;
    for (const std::uint32_t clamp : {3u, 5u, 7u}) {
        for (int axis = 0; axis < 3; ++axis) {
            Fields mirrored = base;
            (axis == 0 ? mirrored.clampX : axis == 1 ? mirrored.clampY : mirrored.clampZ) = clamp;
            const auto decoded = DecodeSamplerResource(pack(mirrored));
            context.samplerMirrorClampToEdge = false;
            reject([&] { createSampler(context, decoded); }, "mirror-once clamp mode which the device does not support");
            context.samplerMirrorClampToEdge = true;
            const auto created = createSampler(context, decoded);
            Require(created.created, "a mirror-once sampler was rejected on a device with VK_KHR_sampler_mirror_clamp_to_edge");
            const auto mode = axis == 0 ? created.addressModeU : axis == 1 ? created.addressModeV : created.addressModeW;
            Require(mode == VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE, "a mirror-once sampler was created with another address mode");
        }
    }
    context.samplerMirrorClampToEdge = false;
    Require(createSampler(context, DecodeSamplerResource(pack(base))).created, "a sampler without mirror-once modes needs VK_KHR_sampler_mirror_clamp_to_edge");
}

void RunCustomBorderCacheLimitTests(const Fields& base) {
    constexpr std::uint32_t limit = 32;
    std::atomic<std::uint32_t> live{0};
    Context context{};
    context.limits.maxSamplerAnisotropy = 1.0f;
    context.deviceProc = captureProc;
    context.customBorderColor = true;
    context.maxCustomBorderColorSamplers = limit;
    context.customBorderColorSamplers = &live;

    Fields custom = base;
    custom.clampX = 6;
    custom.borderColorType = 3;
    const auto words = pack(custom);
    const auto get = [&](SamplerCache& cache, std::uint32_t index) {
        const BorderColor color{std::bit_cast<std::uint32_t>(static_cast<float>(index) / limit), 0, 0, 0};
        return cache.Get(context, words, false, false, false, false, std::nullopt, &color);
    };

    {
        SamplerCache cache;
        const std::weak_ptr<Sampler> ordinary = cache.Get(context, pack(base), false);
        const auto retained = get(cache, 0);
        const std::weak_ptr<Sampler> oldestUnused = get(cache, 1);
        for (std::uint32_t index = 2; index < limit; ++index) get(cache, index);

        Require(live.load() == limit, "custom border sampler test did not reach the device limit");
        get(cache, limit);
        Require(live.load() == limit && oldestUnused.expired(), "a new color must reuse the oldest cache-only custom sampler slot");
        Require(get(cache, 0) == retained && !ordinary.expired(), "custom border eviction removed a retained or ordinary sampler");
    }
    Require(live.load() == 0, "custom border cache teardown leaked samplers");

    {
        SamplerCache cache;
        std::array<std::shared_ptr<Sampler>, limit> retained;
        for (std::uint32_t index = 0; index < limit; ++index) retained[index] = get(cache, index);

        reject([&] { get(cache, limit); }, "maxCustomBorderColorSamplers");
        Require(live.load() == limit, "failed custom border creation changed the live sampler count");
        retained.front().reset();
        get(cache, limit);
        Require(live.load() == limit, "releasing a retained sampler did not make its cache slot reusable");
    }
    Require(live.load() == 0, "custom border cache leaked samplers after a capacity rejection");
}

void RunSamplerCacheLimitTests(const Fields& base) {
    constexpr std::uint32_t Limit = 8u;
    Context context{};
    context.limits.maxSamplerAnisotropy = 1.0f;
    context.deviceProc = LimitedSamplers::Proc;
    LimitedSamplers::limit = Limit;
    const auto get = [&](SamplerCache& cache, std::uint32_t index) {
        auto words = pack(base);
        words[1] = index << 12u;
        return cache.Get(context, words, false);
    };
    {
        SamplerCache cache;
        std::vector<std::shared_ptr<Sampler>> held;
        for (std::uint32_t index = 0; index < Limit; ++index) held.push_back(get(cache, index));
        bool refused = false;
        try {
            get(cache, Limit);
        } catch (const SamplerCreationError& error) {
            refused = error.AllocationFailed();
        }
        Require(refused && LimitedSamplers::live == Limit && get(cache, 0u) == held[0], "a sampler created over the device limit did not fail or dropped a held sampler");
        held.resize(3u);
        const auto created = get(cache, Limit);
        Require(created != nullptr && LimitedSamplers::live == 4u, "a failed creation did not drop exactly the samplers only the cache holds");
        const auto hits = cache.Hits();
        for (std::uint32_t index = 0; index < 3u; ++index) Require(get(cache, index) == held[index], "a failed creation dropped a held sampler from the cache");
        Require(cache.Hits() == hits + 3u, "a held sampler was not served from the cache after a failed creation");
    }
    Require(LimitedSamplers::live == 0u, "the sampler cache leaked a sampler after a failed creation");
}

bool SameSwizzles(const VkComponentMapping& left, const VkComponentMapping& right) {
    return left.r == right.r && left.g == right.g && left.b == right.b && left.a == right.a;
}

void RunBorderComponentMappingTests(const Fields& base) {
    constexpr auto R = VK_COMPONENT_SWIZZLE_R;
    constexpr auto G = VK_COMPONENT_SWIZZLE_G;
    constexpr auto B = VK_COMPONENT_SWIZZLE_B;
    constexpr auto A = VK_COMPONENT_SWIZZLE_A;
    const OpaqueBlackPairing plain{{{R, G, B, A}, false}, {4, 5, 6, 7}};
    const OpaqueBlackPairing unswizzled{{{}, false}, {7, 6, 5, 4}};
    const OpaqueBlackPairing reversed{{{A, B, G, R}, false}, {7, 6, 5, 4}};
    const OpaqueBlackPairing reversedSrgb{{{A, B, G, R}, true}, {7, 6, 5, 4}};
    const OpaqueBlackPairing splat{{{R, R, R, R}, false}, {4, 4, 4, 4}};
    const OpaqueBlackPairing bgra{{{B, G, R, A}, false}, {6, 5, 4, 7}};
    const OpaqueBlackPairing constantAlpha{{{R, G, B, VK_COMPONENT_SWIZZLE_ONE}, false}, {4, 5, 6, 1}};
    const OpaqueBlackPairing reorderedHost{{{A, B, G, R}, false}, {4, 5, 6, 7}};
    const OpaqueBlackPairing reorderedHostMoving{{{B, R, G, B}, false}, {7, 6, 5, 4}};

    Context context{};
    context.limits.maxSamplerAnisotropy = 1.0f;
    context.deviceProc = captureProc;
    context.borderColorSwizzle = true;
    context.borderColorSwizzleFromImage = true;
    Require(!OpaqueBlackBorderMapping(context, std::array{reversed, plain, reorderedHostMoving}).has_value(), "a device that swizzles borders from the image view was given a border component mapping");
    context.borderColorSwizzleFromImage = false;
    Require(!OpaqueBlackBorderMapping(context, std::span<const OpaqueBlackPairing>{}).has_value(), "a sampler without textures was given a border component mapping");
    Require(!OpaqueBlackBorderMapping(context, std::array{plain, unswizzled, bgra, constantAlpha, reorderedHost}).has_value(), "textures whose swizzles keep the opaque black border gave their sampler a border component mapping");
    const OpaqueBlackPairing implicitAlpha{{{A, B, G, VK_COMPONENT_SWIZZLE_IDENTITY}, false}, {7, 6, 5, 7}};
    const OpaqueBlackPairing explicitAlpha{{{A, B, G, A}, false}, {7, 6, 5, 7}};
    Require(OpaqueBlackBorderMapping(context, std::array{implicitAlpha, explicitAlpha}).has_value(), "an identity component and its explicit channel were taken for different swizzles");
    const auto mapping = OpaqueBlackBorderMapping(context, std::array{reversed, reversed});
    Require(mapping.has_value() && SameSwizzles(mapping->components, reversed.view.components) && !mapping->srgb, "a W,Z,Y,X texture did not give its sampler the view's border component mapping");
    const auto splatMapping = OpaqueBlackBorderMapping(context, std::array{splat});
    Require(splatMapping.has_value() && SameSwizzles(splatMapping->components, splat.view.components), "an X,X,X,X texture did not give its sampler the view's border component mapping");
    const auto srgbMapping = OpaqueBlackBorderMapping(context, std::array{reversedSrgb});
    Require(srgbMapping.has_value() && srgbMapping->srgb, "an sRGB view's border component mapping was not marked sRGB");
    Require(!OpaqueBlackBorderMapping(context, std::array{reversed, plain}).has_value(), "a sampler paired with textures of different swizzles, one of which moves the border, did not keep the host's border");
    Require(!OpaqueBlackBorderMapping(context, std::array{bgra, reversed}).has_value(), "a sampler paired with textures of different swizzles, one of which moves the border, did not keep the host's border");
    Require(!OpaqueBlackBorderMapping(context, std::array{reversed, reversedSrgb}).has_value(), "a sampler paired with textures of different swizzles, one of which moves the border, did not keep the host's border");
    Require(!OpaqueBlackBorderMapping(context, std::array{splat, unswizzled}).has_value(), "a sampler paired with textures of different swizzles, one of which moves the border, did not keep the host's border");
    Require(!OpaqueBlackBorderMapping(context, std::array{reorderedHostMoving}).has_value(), "a texture whose host channel order changes the swizzled opaque black border did not keep the host's border");
    context.borderColorSwizzle = false;
    Require(!OpaqueBlackBorderMapping(context, std::array{plain, bgra}).has_value(), "textures that keep the opaque black border needed VK_EXT_border_color_swizzle");
    Require(!OpaqueBlackBorderMapping(context, std::array{reversed}).has_value(), "a texture that moves the opaque black border did not keep the host's border without VK_EXT_border_color_swizzle");

    Fields black = base;
    black.clampX = 6u;
    black.borderColorType = 1u;
    const auto blackResource = DecodeSamplerResource(pack(black));
    reject([&] { createSampler(context, blackResource, mapping); }, "border color component mapping needs VK_EXT_border_color_swizzle");
    context.borderColorSwizzle = true;
    const auto created = createSampler(context, blackResource, mapping);
    Require(created.borderMapping && SameSwizzles(created.borderComponents, reversed.view.components) && !created.borderSrgb, "a sampler was created without its border component mapping");
    Require(createSampler(context, blackResource, srgbMapping).borderSrgb, "an sRGB border component mapping was created without srgb");
    Require(!createSampler(context, blackResource).borderMapping, "a sampler without a border component mapping chained one");

    Require(BorderMappingKey(std::nullopt) == 0u && BorderMappingKey(mapping) != 0u && BorderMappingKey(mapping) != BorderMappingKey(srgbMapping) && BorderMappingKey(mapping) != BorderMappingKey(splatMapping), "border component mappings share a sampler key");
    SamplerCache cache;
    const auto words = pack(black);
    const auto unmapped = cache.Get(context, words, false);
    const auto mapped = cache.Get(context, words, false, false, false, false, mapping);
    Require(unmapped != mapped && !unmapped->BorderMapping().has_value() && mapped->BorderMapping().has_value(), "the sampler cache served one sampler with and without a border component mapping");
    Require(cache.Get(context, words, false, false, false, false, mapping) == mapped && cache.Misses() == 2u, "a sampler with a border component mapping was not served from the cache");
    Require(cache.Get(context, words, false, false, false, false, srgbMapping) != mapped && cache.Misses() == 3u, "the sampler cache served an sRGB border component mapping from a linear one");

    Fields white = black;
    white.borderColorType = 2u;
    const std::array samplers{std::make_shared<Sampler>(context, blackResource), std::make_shared<Sampler>(context, blackResource, mapping), std::make_shared<Sampler>(context, DecodeSamplerResource(pack(white)))};
    Require(CheckOpaqueBlackPairing(context, plain, 0b001u, samplers) && CheckOpaqueBlackPairing(context, bgra, 0b101u, samplers) && CheckOpaqueBlackPairing(context, reversed, 0b110u, samplers), "an image table texture whose swizzle agrees with its samplers' borders was reported as disagreeing");
    Require(!CheckOpaqueBlackPairing(context, reversed, 0b001u, samplers), "an image table texture whose swizzle moves the border of an unmapped sampler was reported as agreeing");
    Require(!CheckOpaqueBlackPairing(context, plain, 0b010u, samplers) && !CheckOpaqueBlackPairing(context, reversedSrgb, 0b010u, samplers), "an image table texture whose swizzle disagrees with its sampler's border mapping was reported as agreeing");
    reject([&] { CheckOpaqueBlackPairing(context, plain, 0b1000u, samplers); }, "sampler element 3, which its shader does not bind");
    context.borderColorSwizzleFromImage = true;
    Require(CheckOpaqueBlackPairing(context, reversed, 0b011u, samplers), "a device that swizzles borders from the image view reported an image table texture as disagreeing");
}

void RunSamplerCacheDegammaTests(const Fields& base) {
    Context context{};
    context.limits.maxSamplerAnisotropy = 1.0f;
    context.deviceProc = captureProc;
    Fields forcedSrgb = base;
    forcedSrgb.forceSrgb = true;
    const auto words = pack(forcedSrgb);
    SamplerCache unpaired;
    reject([&] { unpaired.Get(context, words, false); }, "forces sRGB decoding");
    SamplerCache cache;
    const auto paired = cache.Get(context, words, false, false, true);
    Require(paired->ForcesDegamma() && cache.Get(context, words, false, false, true) == paired && cache.Misses() == 1u, "a paired FORCE_DEGAMMA sampler must be created once and then served from the cache");
    reject([&] { cache.Get(context, words, false); }, "forces sRGB decoding");
}

void RunSamplerParameterBoundsTests(const Fields& base) {
    Context context{};
    context.limits.maxSamplerAnisotropy = 16.0f;
    context.limits.maxSamplerLodBias = 15.0f;
    context.samplerAnisotropy = true;
    context.samplerMirrorClampToEdge = true;
    context.deviceProc = captureProc;

    const auto valid = DecodeSamplerResource(pack(base));

    for (const auto mode : {VK_SAMPLER_ADDRESS_MODE_REPEAT, VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER, VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE}) {
        auto resource = valid;
        resource.addressModeU = mode;
        resource.addressModeV = mode;
        resource.addressModeW = mode;
        Require(createSampler(context, resource).created, "valid address mode was rejected");
    }

    auto badAddressU = valid;
    badAddressU.addressModeU = static_cast<VkSamplerAddressMode>(99);
    reject([&] { createSampler(context, badAddressU); }, "invalid address mode");

    auto badAddressV = valid;
    badAddressV.addressModeV = static_cast<VkSamplerAddressMode>(99);
    reject([&] { createSampler(context, badAddressV); }, "invalid address mode");

    auto badAddressW = valid;
    badAddressW.addressModeW = static_cast<VkSamplerAddressMode>(99);
    reject([&] { createSampler(context, badAddressW); }, "invalid address mode");

    context.samplerMirrorClampToEdge = false;
    auto badMirrorClamp = valid;
    badMirrorClamp.addressModeU = VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE;
    reject([&] { createSampler(context, badMirrorClamp); }, "mirror-once clamp mode");
    context.samplerMirrorClampToEdge = true;

    auto badMipmap = valid;
    badMipmap.mipmapMode = static_cast<VkSamplerMipmapMode>(99);
    reject([&] { createSampler(context, badMipmap); }, "invalid mipmap mode");

    auto badMag = valid;
    badMag.magFilter = static_cast<VkFilter>(99);
    reject([&] { createSampler(context, badMag); }, "invalid mag filter");

    auto badMin = valid;
    badMin.minFilter = static_cast<VkFilter>(99);
    reject([&] { createSampler(context, badMin); }, "invalid min filter");

    context.limits.maxSamplerLodBias = 14.0f;
    auto badLodHigh = valid;
    badLodHigh.lodBias = 14.5f;
    reject([&] { createSampler(context, badLodHigh); }, "requests a LOD bias beyond the device limit");

    auto badLodLow = valid;
    badLodLow.lodBias = -14.5f;
    reject([&] { createSampler(context, badLodLow); }, "requests a LOD bias beyond the device limit");

    auto nanLod = valid;
    nanLod.lodBias = std::numeric_limits<float>::quiet_NaN();
    reject([&] { createSampler(context, nanLod); }, "requests a LOD bias beyond the device limit");

    auto badLodOrder = valid;
    badLodOrder.minLod = 5.0f;
    badLodOrder.maxLod = 2.0f;
    reject([&] { createSampler(context, badLodOrder); }, "minimum LOD past its maximum LOD");

    auto negativeMinLod = valid;
    negativeMinLod.minLod = -1.0f;
    reject([&] { createSampler(context, negativeMinLod); }, "minimum LOD past its maximum LOD");

    context.limits.maxSamplerAnisotropy = 4.0f;
    auto anisoValid = valid;
    anisoValid.anisotropyEnable = true;
    anisoValid.maxAnisotropy = 4.0f;
    const auto createdAniso = createSampler(context, anisoValid);
    Require(createdAniso.created && createdAniso.anisotropyEnable && createdAniso.maxAnisotropy == 4.0f, "anisotropy 4x was not created properly");

    auto anisoDisabled = valid;
    anisoDisabled.anisotropyEnable = false;
    anisoDisabled.maxAnisotropy = 4.0f;
    const auto createdDisabled = createSampler(context, anisoDisabled);
    Require(createdDisabled.maxAnisotropy == 1.0f, "disabled anisotropy must clamp to 1.0");

    auto anisoBelowOne = valid;
    anisoBelowOne.anisotropyEnable = true;
    anisoBelowOne.maxAnisotropy = 0.5f;
    reject([&] { createSampler(context, anisoBelowOne); }, "requests an anisotropy ratio below 1.0");

    auto anisoAboveLimit = valid;
    anisoAboveLimit.anisotropyEnable = true;
    anisoAboveLimit.maxAnisotropy = 8.0f;
    reject([&] { createSampler(context, anisoAboveLimit); }, "requests an anisotropy ratio beyond the device limit");

    auto unnormAniso = valid;
    unnormAniso.unnormalizedCoordinates = true;
    unnormAniso.anisotropyEnable = true;
    reject([&] { createSampler(context, unnormAniso); }, "unnormalized coordinates enables anisotropic filtering");

    auto unnormLinearMip = valid;
    unnormLinearMip.unnormalizedCoordinates = true;
    unnormLinearMip.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    reject([&] { createSampler(context, unnormLinearMip); }, "unnormalized coordinates uses linear mipmap mode");

    auto unnormRepeat = valid;
    unnormRepeat.unnormalizedCoordinates = true;
    unnormRepeat.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    unnormRepeat.minLod = 0.0f;
    unnormRepeat.maxLod = 0.0f;
    unnormRepeat.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    reject([&] { createSampler(context, unnormRepeat); }, "unnormalized coordinates uses an unsupported address mode");
}

}

void RunPairedSamplerTests() {
    const auto visited = [](std::uint64_t pairs, std::size_t samplers) {
        std::vector<std::uint32_t> result;
        ForEachPairedSampler(pairs, samplers, [&](std::uint32_t sampler) { result.push_back(sampler); });
        return result;
    };
    const std::uint64_t pairs = (std::uint64_t{1} << 0u) | (std::uint64_t{1} << 31u) | (std::uint64_t{1} << 32u) | (std::uint64_t{1} << 40u) | (std::uint64_t{1} << 63u);
    Require(visited(pairs, 64u) == std::vector<std::uint32_t>{0u, 31u, 32u, 40u, 63u}, "an image paired with sampler elements 32 and above did not visit them");
    Require(visited(pairs, 33u) == std::vector<std::uint32_t>{0u, 31u, 32u}, "an image paired with sampler elements past the shader's samplers visited them");
    Require(visited(0u, 64u).empty(), "an image paired with no sampler visited one");
}

#ifdef APS5_AGC_ALLOCATION_COUNT
void RunSamplerBorderColorMessageTests() {
    Fields fields;
    fields.clampX = 4;
    fields.borderColorType = 3;
    const auto words = pack(fields);
    const BorderColor color{0x3f000000u, 0x3e800000u, 0x3e000000u, 0x3f800000u};
    BeginAllocationCount_nid_no_patch();
    for (std::uint32_t index = 0; index < 64u; ++index)
        Require(DecodeSamplerResource(words, false, false, false, &color).borderColor == VK_BORDER_COLOR_FLOAT_CUSTOM_EXT,
                "a border color read from the table must decode to the custom border color");
    const auto allocations = EndAllocationCount_nid_no_patch();
    Require(allocations == 0u, "AGC graphics: a sampler that reads its border color from the table must build no failure message: 64 decodes allocated " + std::to_string(allocations) + " times");
}
#endif

void RunGuestSamplerResourceTests() {
#ifdef APS5_AGC_ALLOCATION_COUNT
    RunSamplerBorderColorMessageTests();
#endif
    RunPairedSamplerTests();
    Fields base;
    auto result = DecodeSamplerResource(pack(base));
    Require(result.magFilter == VK_FILTER_LINEAR && result.minFilter == VK_FILTER_LINEAR, "linear filter fields decoded incorrectly");
    Require(result.mipmapMode == VK_SAMPLER_MIPMAP_MODE_LINEAR, "linear mip filter must decode to linear mipmap mode");
    Require(result.addressModeU == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, "clamp mode 2 must decode to clamp-to-edge");
    Require(!result.anisotropyEnable && result.maxAnisotropy == 1.0f, "non-anisotropic filter must leave anisotropy disabled");
    Require(nearlyEqual(result.maxLod, 12.0f), "max LOD decoded incorrectly");
    Require(result.borderColor == VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK, "border color type 0 must decode to transparent black");

    Fields nearest = base;
    nearest.xyMagFilter = 0;
    nearest.xyMinFilter = 0;
    nearest.zFilter = 0;
    nearest.mipFilter = 0;
    result = DecodeSamplerResource(pack(nearest));
    Require(result.magFilter == VK_FILTER_NEAREST && result.minFilter == VK_FILTER_NEAREST, "filter 0 must decode to nearest");
    Require(result.mipmapMode == VK_SAMPLER_MIPMAP_MODE_NEAREST, "mip filter 0 must decode to nearest mipmap mode");
    Require(result.minLod == 0.0f && result.maxLod == 0.25f, "disabled mip filtering must hold the level at the base while its LOD range still reaches minification");
    Fields nearestHeld = nearest;
    nearestHeld.maxLodRaw = 0;
    result = DecodeSamplerResource(pack(nearestHeld));
    Require(result.minLod == 0.0f && result.maxLod == 0.0f, "disabled mip filtering with a zero MAX_LOD must keep a zero LOD range");
    Fields nearestMinified = nearest;
    nearestMinified.xyMinFilter = 1;
    nearestMinified.minLodRaw = 0x200;
    result = DecodeSamplerResource(pack(nearestMinified));
    Require(result.magFilter == VK_FILTER_NEAREST && result.minFilter == VK_FILTER_LINEAR && result.mipmapMode == VK_SAMPLER_MIPMAP_MODE_NEAREST && result.minLod == 0.25f && result.maxLod == 0.25f, "disabled mip filtering with a MIN_LOD above 0 must stay minified at the base level");
    Fields nearestInverted = nearest;
    nearestInverted.minLodRaw = 0x200;
    nearestInverted.maxLodRaw = 0x100;
    result = DecodeSamplerResource(pack(nearestInverted));
    Require(result.minLod == 0.25f && result.maxLod == 0.25f, "disabled mip filtering with MIN_LOD past MAX_LOD must stay minified at the base level");

    Fields addressModes = base;
    addressModes.clampX = 0;
    addressModes.clampY = 1;
    addressModes.clampZ = 4;
    result = DecodeSamplerResource(pack(addressModes));
    Require(result.addressModeU == VK_SAMPLER_ADDRESS_MODE_REPEAT, "clamp mode 0 must decode to repeat");
    Require(result.addressModeV == VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT, "clamp mode 1 must decode to mirrored repeat");
    Require(result.addressModeW == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER, "clamp mode 4 must decode to clamp-to-border");

    Fields pointHalfBorder = nearest;
    pointHalfBorder.clampX = 4;
    pointHalfBorder.clampY = 4;
    pointHalfBorder.clampZ = 4;
    result = DecodeSamplerResource(pack(pointHalfBorder));
    Require(result.addressModeU == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE && result.addressModeV == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, "clamp mode 4 with point XY filters must decode to clamp-to-edge");
    Require(result.addressModeW == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER, "clamp mode 4 on Z keeps clamp-to-border");
    Fields linearMagHalfBorder = pointHalfBorder;
    linearMagHalfBorder.xyMagFilter = 1;
    result = DecodeSamplerResource(pack(linearMagHalfBorder));
    Require(result.addressModeU == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER && result.addressModeV == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER, "clamp mode 4 with a bilinear filter keeps clamp-to-border");

    Fields aniso = base;
    aniso.xyMagFilter = 2;
    aniso.xyMinFilter = 2;
    aniso.zFilter = 2;
    aniso.maxAnisoRatio = 3;
    result = DecodeSamplerResource(pack(aniso));
    Require(result.anisotropyEnable, "anisotropic filter must enable anisotropy");
    Require(nearlyEqual(result.maxAnisotropy, 8.0f), "anisotropy ratio 3 must decode to 8x");
    for (std::uint32_t ratio = 5; ratio < 8u; ++ratio) {
        aniso.maxAnisoRatio = ratio;
        result = DecodeSamplerResource(pack(aniso));
        Require(result.anisotropyEnable && result.maxAnisotropy == 1.0f, "anisotropy ratios 5 to 7 must decode to 1x");
    }

    Fields invertedLod = base;
    invertedLod.minLodRaw = 100;
    invertedLod.maxLodRaw = 50;
    result = DecodeSamplerResource(pack(invertedLod));
    Require(result.minLod == 100.0f / 256.0f && result.maxLod == 100.0f / 256.0f, "MIN_LOD past MAX_LOD must hold the LOD at MIN_LOD");
    invertedLod.maxLodRaw = 0;
    Require(!HoldsLodAtZero(pack(invertedLod)), "MIN_LOD past a zero MAX_LOD must not hold the LOD at 0");

    const std::array<std::uint32_t, 4> capturedSampler{0u, 0x00fff000u, 0x09000000u, 0u};
    const auto captured = DecodeSamplerResource(capturedSampler);
    Require(captured.magFilter == VK_FILTER_NEAREST && captured.minFilter == VK_FILTER_NEAREST, "captured 2D sampler filters decoded incorrectly");
    Require(captured.mipmapMode == VK_SAMPLER_MIPMAP_MODE_LINEAR && nearlyEqual(captured.maxLod, 4095.0f / 256.0f), "captured 2D sampler mip settings decoded incorrectly");
    Require(captured.addressModeU == VK_SAMPLER_ADDRESS_MODE_REPEAT && captured.addressModeV == VK_SAMPLER_ADDRESS_MODE_REPEAT, "captured 2D sampler address modes decoded incorrectly");
    for (std::uint32_t zFilter = 0; zFilter < 4; ++zFilter) {
        Fields twoDimensional = base;
        twoDimensional.zFilter = zFilter;
        const auto decoded = DecodeSamplerResource(pack(twoDimensional));
        Require(decoded.magFilter == VK_FILTER_LINEAR && decoded.minFilter == VK_FILTER_LINEAR, "Z filter changed 2D filtering");
    }

    Fields anisoAdjustedPoint = base;
    anisoAdjustedPoint.mipFilter = 3;
    Fields plainPoint = base;
    plainPoint.mipFilter = 1;
    const auto adjusted = DecodeSamplerResource(pack(anisoAdjustedPoint));
    const auto pointMip = DecodeSamplerResource(pack(plainPoint));
    Require(adjusted.mipmapMode == VK_SAMPLER_MIPMAP_MODE_NEAREST && adjusted.minLod == pointMip.minLod && adjusted.maxLod == pointMip.maxLod && !adjusted.anisotropyEnable, "POINT_ANISO_ADJ without anisotropic filtering did not decode as point mip filtering");
    anisoAdjustedPoint.xyMinFilter = 3;
    anisoAdjustedPoint.maxAnisoRatio = 2;
    const auto anisotropic = DecodeSamplerResource(pack(anisoAdjustedPoint));
    Require(anisotropic.mipmapMode == VK_SAMPLER_MIPMAP_MODE_NEAREST && anisotropic.anisotropyEnable && anisotropic.maxAnisotropy == 4.0f, "POINT_ANISO_ADJ with anisotropic filtering did not decode as point mip filtering of the anisotropy-adjusted LOD");

    const std::array compareOps{VK_COMPARE_OP_NEVER, VK_COMPARE_OP_LESS, VK_COMPARE_OP_EQUAL, VK_COMPARE_OP_LESS_OR_EQUAL, VK_COMPARE_OP_GREATER, VK_COMPARE_OP_NOT_EQUAL, VK_COMPARE_OP_GREATER_OR_EQUAL, VK_COMPARE_OP_ALWAYS};
    for (std::uint32_t function = 0; function < compareOps.size(); ++function) {
        Fields comparison = base;
        comparison.depthCompareFunc = function;
        const auto decoded = DecodeSamplerResource(pack(comparison));
        Require(decoded.compareOp == compareOps.at(function), "sampler depth comparison function decoded incorrectly");
        Require(!decoded.compareEnable, "sampler descriptor enabled comparison without shader metadata");
    }

    Fields badUnorm = base;
    badUnorm.forceUnormCoords = true;
    rejectFields(badUnorm, "unnormalized coordinates");

    const std::array<std::uint32_t, 4> capturedUnnormalized{0x00008092u, 0x00fff000u, 0x05500000u, 0u};
    reject([&] { DecodeSamplerResource(capturedUnnormalized); }, "uses unnormalized coordinates which are not implemented");
    const auto unnormalized = DecodeSamplerResource(capturedUnnormalized, true);
    requireUnnormalized(unnormalized, "captured unnormalized S#");
    Require(unnormalized.magFilter == VK_FILTER_LINEAR && unnormalized.minFilter == VK_FILTER_LINEAR, "captured unnormalized S# filters decoded incorrectly");
    Require(unnormalized.addressModeU == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE && unnormalized.addressModeV == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, "captured unnormalized S# clamp modes decoded incorrectly");
    Require(unnormalized.borderColor == VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK, "captured unnormalized S# border color decoded incorrectly");
    Require(!DecodeSamplerResource(pack(base)).unnormalizedCoordinates, "a normalized S# decoded to unnormalized coordinates");

    Fields unnormalizedBase = base;
    unnormalizedBase.forceUnormCoords = true;
    Fields unnormalizedPoint = unnormalizedBase;
    unnormalizedPoint.xyMagFilter = 0;
    unnormalizedPoint.xyMinFilter = 0;
    const auto point = DecodeSamplerResource(pack(unnormalizedPoint), true);
    requireUnnormalized(point, "unnormalized point S#");
    Require(point.magFilter == VK_FILTER_NEAREST && point.minFilter == VK_FILTER_NEAREST, "unnormalized point S# filters decoded incorrectly");
    const std::array borders{VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK, VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK, VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE};
    for (std::uint32_t type = 0; type < borders.size(); ++type) {
        Fields border = unnormalizedBase;
        border.clampX = 6;
        border.clampY = 6;
        border.borderColorType = type;
        const auto decoded = DecodeSamplerResource(pack(border), true);
        requireUnnormalized(decoded, "unnormalized clamp-to-border S#");
        Require(decoded.addressModeU == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER && decoded.addressModeV == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER && decoded.borderColor == borders[type], "unnormalized clamp-to-border S# decoded incorrectly");
    }
    for (std::uint32_t mipFilter = 0; mipFilter < 3; ++mipFilter) {
        Fields mips = unnormalizedBase;
        mips.mipFilter = mipFilter;
        requireUnnormalized(DecodeSamplerResource(pack(mips), true), "unnormalized S# mip filter");
    }
    Fields unnormalizedBias = unnormalizedBase;
    unnormalizedBias.lodBiasRaw = 256;
    requireUnnormalized(DecodeSamplerResource(pack(unnormalizedBias), true), "unnormalized S# with a LOD bias");
    Fields unnormalizedMinLod = unnormalizedBase;
    unnormalizedMinLod.minLodRaw = 0x100;
    unnormalizedMinLod.maxLodRaw = 0x400;
    requireUnnormalized(DecodeSamplerResource(pack(unnormalizedMinLod), true), "unnormalized S# with a minimum LOD");
    unnormalizedMinLod.maxLodRaw = 0x80;
    rejectUnnormalized(unnormalizedMinLod, "minimum LOD past its maximum LOD");

    Fields unequalFilters = unnormalizedBase;
    unequalFilters.xyMinFilter = 0;
    const auto unequal = DecodeSamplerResource(pack(unequalFilters), true);
    requireUnnormalized(unequal, "unnormalized S# with different min and mag filters");
    Require(unequal.magFilter == VK_FILTER_LINEAR && unequal.minFilter == VK_FILTER_LINEAR, "unnormalized coordinates must use mag filter for both filters");
    unequalFilters.minLodRaw = 1;
    const auto minified = DecodeSamplerResource(pack(unequalFilters), true);
    requireUnnormalized(minified, "unnormalized S# with different min and mag filters and a minimum LOD");
    Require(minified.magFilter == VK_FILTER_NEAREST && minified.minFilter == VK_FILTER_NEAREST, "unnormalized coordinates with a minimum LOD above 0 must use min filter for both filters");
    Fields unnormalizedAniso = unnormalizedBase;
    unnormalizedAniso.xyMagFilter = 2;
    unnormalizedAniso.xyMinFilter = 2;
    rejectUnnormalized(unnormalizedAniso, "unnormalized coordinates with anisotropic filtering");
    Fields clampZero = unnormalizedBase;
    clampZero.clampX = 0;
    clampZero.clampY = 0;
    const auto zeroDecoded = DecodeSamplerResource(pack(clampZero), true);
    requireUnnormalized(zeroDecoded, "unnormalized S# with clamp mode 0");
    Require(zeroDecoded.addressModeU == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE && zeroDecoded.addressModeV == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, "unnormalized clamp mode 0 must decode to clamp-to-edge");
    for (const std::uint32_t clamp : {1u, 3u}) {
        Fields mirrored = unnormalizedBase;
        mirrored.clampX = clamp;
        mirrored.clampY = clamp;
        const auto decoded = DecodeSamplerResource(pack(mirrored), true);
        requireUnnormalized(decoded, clamp == 1u ? "unnormalized S# with clamp mode 1" : "unnormalized S# with clamp mode 3");
        Require(decoded.addressModeU == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE && decoded.addressModeV == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, "unnormalized clamp mode " + std::to_string(clamp) + " must decode to clamp-to-edge after the shader mirrors the coordinate");
    }
    for (std::uint32_t type = 0; type < borders.size(); ++type) {
        Fields mirroredBorder = unnormalizedBase;
        mirroredBorder.clampX = 7;
        mirroredBorder.clampY = type == 0u ? 2u : 7u;
        mirroredBorder.borderColorType = type;
        const auto decoded = DecodeSamplerResource(pack(mirroredBorder), true);
        requireUnnormalized(decoded, "unnormalized S# with clamp mode 7");
        Require(decoded.addressModeU == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER && decoded.addressModeV == (type == 0u ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER) && decoded.borderColor == borders[type], "unnormalized clamp mode 7 must decode to clamp-to-border after the shader mirrors the coordinate");
    }
    for (const std::uint32_t clamp : {4u, 5u}) {
        for (const std::uint32_t magFilter : {0u, 1u}) {
            Fields halfBorder = unnormalizedBase;
            halfBorder.clampX = clamp;
            halfBorder.clampY = clamp;
            halfBorder.xyMagFilter = magFilter;
            halfBorder.xyMinFilter = 1u - magFilter;
            halfBorder.borderColorType = 2;
            const auto decoded = DecodeSamplerResource(pack(halfBorder), true);
            requireUnnormalized(decoded, clamp == 4u ? "unnormalized S# with clamp mode 4" : "unnormalized S# with clamp mode 5");
            const auto expected = magFilter == 1u ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            Require(decoded.addressModeU == expected && decoded.addressModeV == expected && decoded.borderColor == VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE, "unnormalized clamp mode " + std::to_string(clamp) + " must decode to clamp-to-border with a bilinear and clamp-to-edge with a point magnification filter");
        }
    }
    Fields unnormalizedBiased = unnormalizedBase;
    unnormalizedBiased.lodBiasRaw = 256;
    unnormalizedBiased.lodBiasSec = 8;
    const auto unnormalizedBiasedResult = DecodeSamplerResource(pack(unnormalizedBiased), true);
    requireUnnormalized(unnormalizedBiasedResult, "unnormalized S# with primary and secondary LOD bias");
    Require(unnormalizedBiasedResult.lodBias == 0.0f, "unnormalized coordinates must zero host lodBias");
    for (const std::uint32_t filter : {0u, 1u}) {
        Fields unnormalizedUntruncated = unnormalizedBase;
        unnormalizedUntruncated.xyMagFilter = filter;
        unnormalizedUntruncated.xyMinFilter = filter;
        Fields unnormalizedTruncated = unnormalizedUntruncated;
        unnormalizedTruncated.truncCoord = true;
        const auto truncatedResult = DecodeSamplerResource(pack(unnormalizedTruncated), true);
        const auto untruncatedResult = DecodeSamplerResource(pack(unnormalizedUntruncated), true);
        requireUnnormalized(truncatedResult, "unnormalized S# with TRUNC_COORD");
        Require(truncatedResult.magFilter == untruncatedResult.magFilter && truncatedResult.minFilter == untruncatedResult.minFilter
                && truncatedResult.addressModeU == untruncatedResult.addressModeU && truncatedResult.addressModeV == untruncatedResult.addressModeV
                && truncatedResult.borderColor == untruncatedResult.borderColor,
            "TRUNC_COORD must not change the host sampler of an unnormalized S#");
    }
    auto truncatedBlend = pack(unnormalizedBase);
    truncatedBlend[0] |= 1u << 19u;
    requireUnnormalized(DecodeSamplerResource(truncatedBlend, true), "unnormalized MC_COORD_TRUNC sampler");
    for (const auto mode : {1u, 2u}) {
        auto reduced = truncatedBlend;
        reduced[2] &= ~(3u << 26u);
        reduced[0] |= mode << 29u;
        const auto decoded = DecodeSamplerResource(reduced, true);
        requireUnnormalized(decoded, "unnormalized MC_COORD_TRUNC reduction sampler");
        Require(decoded.reductionMode == (mode == 1u ? VK_SAMPLER_REDUCTION_MODE_MIN_EXT : VK_SAMPLER_REDUCTION_MODE_MAX_EXT), "MC sampler lost its reduction mode");
        reduced[2] |= 2u << 26u;
        const auto linearMip = DecodeSamplerResource(reduced, true);
        requireUnnormalized(linearMip, "unnormalized MC_COORD_TRUNC reduction sampler with a linear mip filter");
        Require(linearMip.reductionMode == decoded.reductionMode, "MC sampler with a linear mip filter lost its reduction mode");
    }
    rejectUnnormalized(base, "bound as unnormalized without FORCE_UNNORMALIZED");

    Fields forcedSrgb = base;
    forcedSrgb.forceSrgb = true;
    rejectFields(forcedSrgb, "forces sRGB decoding");
    const auto forced = DecodeSamplerResource(pack(forcedSrgb), false, true);
    const auto plain = DecodeSamplerResource(pack(base));
    Require(forced.forceDegamma && !plain.forceDegamma, "FORCE_DEGAMMA must be decoded into forceDegamma");
    Require(forced.magFilter == plain.magFilter && forced.minFilter == plain.minFilter && forced.mipmapMode == plain.mipmapMode && forced.maxLod == plain.maxLod, "FORCE_DEGAMMA must not change the host sampler state");
    RunSamplerCacheDegammaTests(base);
    RunSamplerCacheLimitTests(base);
    RunCustomBorderCacheLimitTests(base);
    RunBorderComponentMappingTests(base);

    Fields truncated = base;
    truncated.truncCoord = true;
    truncated.perfMip = 1;
    truncated.perfZ = 1;
    truncated.anisoThreshold = 1;
    truncated.anisoBias = 1;
    static_cast<void>(DecodeSamplerResource(pack(truncated)));

    RunNonSeamlessCubeTests(base);
    RunMirrorOnceTests(base);
    RunSamplerReductionTests(base);
    RunSamplerParameterBoundsTests(base);

    Fields degamma = base;
    degamma.disableDegamma = true;
    const auto degammaResult = DecodeSamplerResource(pack(degamma));
    Require(degammaResult.disableDegamma && !plain.disableDegamma, "disableDegamma must be decoded into disableDegamma");
    Require(degammaResult.magFilter == plain.magFilter && degammaResult.minFilter == plain.minFilter && degammaResult.mipmapMode == plain.mipmapMode && degammaResult.maxLod == plain.maxLod && degammaResult.minLod == plain.minLod && degammaResult.lodBias == plain.lodBias && degammaResult.anisotropyEnable == plain.anisotropyEnable && degammaResult.addressModeU == plain.addressModeU && degammaResult.addressModeV == plain.addressModeV && degammaResult.addressModeW == plain.addressModeW, "disableDegamma must not change the host sampler state");

    Fields secLodBias = base;
    secLodBias.lodBiasSec = 1;
    const auto secResult = DecodeSamplerResource(pack(secLodBias));
    Require(nearlyEqual(secResult.lodBias, 0.0f), "secondary LOD bias must not alter host lodBias");
    secLodBias.lodBiasSec = 0x3f;
    const auto negSecResult = DecodeSamplerResource(pack(secLodBias));
    Require(nearlyEqual(negSecResult.lodBias, 0.0f), "negative secondary LOD bias must not alter host lodBias");
    secLodBias.lodBiasRaw = 256;
    secLodBias.lodBiasSec = 8;
    const auto combinedResult = DecodeSamplerResource(pack(secLodBias));
    Require(nearlyEqual(combinedResult.lodBias, 1.0f), "nonzero secondary LOD bias must leave primary lodBias unaffected");

    Fields preclamped = base;
    preclamped.mipFilter = 1;
    preclamped.minLodRaw = 0x99;
    preclamped.maxLodRaw = 0x1b3;
    preclamped.pointPreclamp = true;
    preclamped.xyMagFilter = preclamped.xyMinFilter == 0u ? 1u : 0u;
    for (const auto mipFilter : {1u, 3u}) {
        preclamped.mipFilter = mipFilter;
        const auto clamped = DecodeSamplerResource(pack(preclamped));
        preclamped.pointPreclamp = false;
        const auto unclamped = DecodeSamplerResource(pack(preclamped));
        preclamped.pointPreclamp = true;
        Require(clamped.mipmapMode == unclamped.mipmapMode && clamped.minFilter == unclamped.minFilter && clamped.magFilter == unclamped.magFilter && nearlyEqual(clamped.minLod, 0x99 / 256.0f) && nearlyEqual(clamped.maxLod, 0x1b3 / 256.0f) && clamped.minLod == unclamped.minLod && clamped.maxLod == unclamped.maxLod, "MIP_POINT_PRECLAMP changed the sampler, where gfx1036 reads the same level with the bit set or clear");
    }
    preclamped.mipFilter = 1;
    preclamped.minLodRaw = 0;
    preclamped.maxLodRaw = 0x71;
    const auto lowMax = DecodeSamplerResource(pack(preclamped));
    Require(nearlyEqual(lowMax.minLod, 0.0f) && nearlyEqual(lowMax.maxLod, 0x71 / 256.0f), "MIP_POINT_PRECLAMP truncated a maximum LOD between 0 and 1, which makes the host magnify at every LOD");

    Fields anisoOverride = base;
    anisoOverride.xyMagFilter = 2;
    anisoOverride.xyMinFilter = 2;
    anisoOverride.zFilter = 2;
    anisoOverride.maxAnisoRatio = 3;
    const auto withoutOverride = DecodeSamplerResource(pack(anisoOverride));
    anisoOverride.anisoOverride = true;
    const auto withOverride = DecodeSamplerResource(pack(anisoOverride));
    Require(withOverride.anisotropyEnable == withoutOverride.anisotropyEnable && withOverride.maxAnisotropy == withoutOverride.maxAnisotropy && withOverride.magFilter == withoutOverride.magFilter && withOverride.minFilter == withoutOverride.minFilter, "ANISO_OVERRIDE changed the decoded sampler");
    const auto overrideWords = pack(anisoOverride);
    Require(!SingleLevelSamplerWords(overrideWords, false, true).has_value(), "ANISO_OVERRIDE changed a sampler of mipmapped images");
    Require(!SingleLevelSamplerWords(overrideWords, false, false).has_value(), "ANISO_OVERRIDE changed a sampler with no paired image");
    const auto singleLevel = SingleLevelSamplerWords(overrideWords, true, false);
    Require(singleLevel.has_value() && (*singleLevel)[0] == overrideWords[0] && (*singleLevel)[1] == overrideWords[1] && (*singleLevel)[3] == overrideWords[3], "ANISO_OVERRIDE did not keep the sampler's other words");
    const auto singleLevelSampler = DecodeSamplerResource(*singleLevel);
    Require(!singleLevelSampler.anisotropyEnable && singleLevelSampler.maxAnisotropy == 1.0f && singleLevelSampler.magFilter == withOverride.magFilter && singleLevelSampler.minFilter == withOverride.minFilter && singleLevelSampler.mipmapMode == withOverride.mipmapMode, "ANISO_OVERRIDE left anisotropy on a single-level image's sampler");
    reject([&] { SingleLevelSamplerWords(overrideWords, true, true); }, "both single-level and mipmapped");
    Require(!SingleLevelSamplerWords(pack(base), true, false).has_value(), "a sampler without ANISO_OVERRIDE changed");
    Fields linearOverride = base;
    linearOverride.anisoOverride = true;
    Require(!SingleLevelSamplerWords(pack(linearOverride), true, true).has_value(), "ANISO_OVERRIDE changed a sampler without anisotropy");
    anisoOverride.xyMagFilter = 3;
    anisoOverride.xyMinFilter = 3;
    const auto linearPlain = DecodeSamplerResource(*SingleLevelSamplerWords(pack(anisoOverride), true, false));
    Require(!linearPlain.anisotropyEnable && linearPlain.magFilter == VK_FILTER_LINEAR && linearPlain.minFilter == VK_FILTER_LINEAR, "ANISO_OVERRIDE did not keep linear filtering");
    {
        const ShaderRecompiler::ScopedGcnGuestShadersOverride gcn(true);
        Require(!SingleLevelSamplerWords(pack(anisoOverride), true, false).has_value(), "DISABLE_LSB_CEIL of a GCN S# removed anisotropy as ANISO_OVERRIDE");
        Require(!SingleLevelSamplerWords(pack(anisoOverride), true, true).has_value(), "DISABLE_LSB_CEIL of a GCN S# changed a sampler of single-level and mipmapped images");
    }
    Require(SingleLevelSamplerWords(pack(anisoOverride), true, false).has_value(), "the GCN S# case left ANISO_OVERRIDE disabled for RDNA2 samplers");

    Fields blendZero = base;
    blendZero.blendZeroPrt = true;
    const auto prtBlend = DecodeSamplerResource(pack(blendZero));
    const auto residentBase = DecodeSamplerResource(pack(base));
    Require(prtBlend.mipmapMode == residentBase.mipmapMode && prtBlend.minFilter == residentBase.minFilter && prtBlend.magFilter == residentBase.magFilter && prtBlend.minLod == residentBase.minLod && prtBlend.maxLod == residentBase.maxLod && prtBlend.borderColor == residentBase.borderColor, "BLEND_ZERO_PRT changed the decoded sampler");

    Fields unusedTable = base;
    unusedTable.borderColorType = 3;
    const auto unread = DecodeSamplerResource(pack(unusedTable));
    Require(unread.addressModeU == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE && unread.addressModeV == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE && unread.addressModeW == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        "a table border colour with clamp-to-edge addressing must decode");
    for (std::uint32_t mode : {0u, 1u, 2u, 3u}) {
        Fields unreadMode = base;
        unreadMode.borderColorType = 3;
        unreadMode.clampX = mode;
        DecodeSamplerResource(pack(unreadMode));
    }
    Require(!BorderColorTableIndex(pack(unusedTable)).has_value(), "a table border colour that no axis reads must not name a table entry");
    const BorderColor tableColor{0x3e19999au, 0x3f000000u, 0x3d4ccccdu, 0u};
    for (std::uint32_t mode : {4u, 5u, 6u, 7u}) {
        for (int axis = 0; axis < 3; ++axis) {
            Fields readTable = base;
            readTable.borderColorType = 3;
            (axis == 0 ? readTable.clampX : axis == 1 ? readTable.clampY : readTable.clampZ) = mode;
            auto words = pack(readTable);
            words[3] |= 0x5a3u;
            Require(BorderColorTableIndex(words) == 0x5a3u, "a sampler that reads the border colour table must name BORDER_COLOR_PTR");
            reject([&] { DecodeSamplerResource(words); }, "border color table entry 1443");
            const auto decoded = DecodeSamplerResource(words, false, false, false, &tableColor);
            Require(decoded.borderColor == VK_BORDER_COLOR_FLOAT_CUSTOM_EXT && decoded.customBorderColor == tableColor, "a table border colour must decode to the entry as a custom float colour");
        }
    }
    for (std::uint32_t type = 0; type < 3u; ++type) {
        Fields fixed = base;
        fixed.clampX = 6;
        fixed.borderColorType = type;
        auto words = pack(fixed);
        words[3] |= 0x5a3u;
        Require(!BorderColorTableIndex(words).has_value(), "a fixed border colour must not name a table entry");
        Require(DecodeSamplerResource(words, false, false, false, &tableColor).borderColor != VK_BORDER_COLOR_FLOAT_CUSTOM_EXT, "a fixed border colour must ignore a table colour");
    }
    Require(BorderColorTableEntry(0x5059a0600ull, 0) == 0x5059a0600ull && BorderColorTableEntry(0x5059a0600ull, 0xfffu) == 0x5059a0600ull + 0xfffull * 16u, "border colour table entries are 16 bytes apart");
    reject([] { BorderColorTableEntry(0x5059a0600ull, 0x1000u); }, "BORDER_COLOR_PTR");
    const std::array<std::uint32_t, 4> capturedTable{0x00007092u, 0x00fff000u, 0x05000000u, 0xc0000000u};
    const auto capturedUnread = DecodeSamplerResource(capturedTable);
    Require(capturedUnread.addressModeU == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE && capturedUnread.addressModeW == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, "captured table-border sampler decoded incorrectly");

    Fields opaqueBlack = base;
    opaqueBlack.borderColorType = 1;
    Require(DecodeSamplerResource(pack(opaqueBlack)).borderColor == VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK, "border color type 1 must decode to opaque black");
    Require(DecodeSamplerResource(pack(opaqueBlack), false, false, true).borderColor == VK_BORDER_COLOR_INT_OPAQUE_BLACK, "border color type 1 of a sampler for integer images must decode to integer opaque black");
    Fields opaqueWhite = base;
    opaqueWhite.borderColorType = 2;
    Require(DecodeSamplerResource(pack(opaqueWhite)).borderColor == VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE, "border color type 2 must decode to opaque white");
    Require(DecodeSamplerResource(pack(opaqueWhite), false, false, true).borderColor == VK_BORDER_COLOR_INT_OPAQUE_WHITE, "border color type 2 of a sampler for integer images must decode to integer opaque white");
    Require(DecodeSamplerResource(pack(base), false, false, true).borderColor == VK_BORDER_COLOR_INT_TRANSPARENT_BLACK, "border color type 0 of a sampler for integer images must decode to integer transparent black");

    Fields positiveBias = base;
    positiveBias.lodBiasRaw = 256;
    Require(nearlyEqual(DecodeSamplerResource(pack(positiveBias)).lodBias, 1.0f), "positive LOD bias decoded incorrectly");
    Fields negativeBias = base;
    negativeBias.lodBiasRaw = static_cast<std::uint32_t>(-256) & 0x3fffu;
    Require(nearlyEqual(DecodeSamplerResource(pack(negativeBias)).lodBias, -1.0f), "negative LOD bias decoded incorrectly");

    std::array<std::uint32_t, 3> shortWords{};
    reject([&] { DecodeSamplerResource(shortWords); }, "4 dwords");
}
