#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_SAMPLER_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_SAMPLER_HPP

#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestSamplerResource.hpp"
#include "prx/libSceAgcDriver/Execution/include/Mutex.hpp"
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>

namespace AgcDriver::Graphics {

struct BorderComponentMapping {
    VkComponentMapping components{};
    bool srgb = false;
};

struct OpaqueBlackPairing {
    BorderComponentMapping view;
    std::array<std::uint8_t, 4> dstSel{};
};

class Sampler {
public:
    Sampler(const Context& context, const GuestSamplerResource& descriptor, const std::optional<BorderComponentMapping>& borderMapping = std::nullopt);
    ~Sampler();
    Sampler(const Sampler&) = delete;
    Sampler& operator=(const Sampler&) = delete;

    bool ForcesDegamma() const;
    bool DisablesDegamma() const;
    VkSampler Handle() const;
    bool RequiresFilterMinmax() const;
    bool ReadsOpaqueBlackBorder() const;
    const std::optional<BorderComponentMapping>& BorderMapping() const { return borderMapping; }
    bool RequiresNonSeamlessCube() const;
    static void Validate(const Context& context, const GuestSamplerResource& descriptor);
    static bool ShaderAppliesLodBias(const GuestSamplerResource& descriptor);
    static bool ReadsOpaqueBlackBorder(const GuestSamplerResource& descriptor);

private:
    friend class SamplerCache;

    void release() noexcept;

    Context context;
    bool forcesDegamma = false;
    bool disablesDegamma = false;
    VkSampler sampler = VK_NULL_HANDLE;
    bool requiresFilterMinmax = false;
    bool opaqueBlackBorder = false;
    std::optional<BorderComponentMapping> borderMapping;
    bool requiresNonSeamlessCube = false;
    bool customBorder = false;
};

// One VkSampler per distinct S# (its 4 words plus the shader's depth-compare use and the
// unnormalized proof): samplers are immutable and DecodeSamplerResource is a pure function of the
// words and the proof, so equal keys mean equal samplers and nothing ever invalidates an entry.
// Holders keep a shared_ptr, so an entry evicted from the LRU-capped cache lives on while a
// descriptor set in flight references it. One cache per device.
// APS5_NO_SAMPLER_CACHE=1 creates a sampler per binding as before.
class SamplerCache {
public:
    explicit SamplerCache(std::size_t capacity = 1024);
    SamplerCache(const SamplerCache&) = delete;
    SamplerCache& operator=(const SamplerCache&) = delete;
    std::shared_ptr<Sampler> Get(const Context& context, std::span<const std::uint32_t> words, bool compareEnable, bool unnormalizedProven = false, bool forceDegammaPaired = false, bool integerBorder = false, const std::optional<BorderComponentMapping>& borderMapping = std::nullopt, const BorderColor* tableColor = nullptr);
    // APS5_PROFILE_DRAW counters: lookups served by an existing sampler, and samplers created.
    std::uint64_t Hits() const { return hits; }
    std::uint64_t Misses() const { return misses; }

private:
    struct Entry {
        std::shared_ptr<Sampler> sampler;
        std::uint64_t lastUse;
    };
    AgcDriver::Mutex mutex;
    std::map<std::array<std::uint32_t, 9>, Entry> entries;
    std::uint64_t clock = 0;
    std::size_t capacity;
    std::uint64_t hits = 0;
    std::uint64_t misses = 0;
};

void RequireFilterMinmax(const Context& context, VkFormat format, std::uint64_t samplerMask, std::span<const std::shared_ptr<Sampler>> samplers);
bool ForcesDegammaOn(std::uint32_t guestFormat, std::uint64_t samplerMask, std::span<const std::shared_ptr<Sampler>> samplers);
bool DisablesDegammaOn(std::uint32_t guestFormat, std::uint64_t samplerMask, std::span<const std::shared_ptr<Sampler>> samplers);
void RequireBorderSwizzle(std::uint32_t bcSwizzle, std::uint64_t samplerMask, std::span<const std::shared_ptr<Sampler>> samplers);
std::uint32_t BorderMappingKey(const std::optional<BorderComponentMapping>& mapping);
std::optional<BorderComponentMapping> OpaqueBlackBorderMapping(const Context& context, std::span<const OpaqueBlackPairing> pairings);
bool CheckOpaqueBlackPairing(const Context& context, const OpaqueBlackPairing& pairing, std::uint64_t samplerMask, std::span<const std::shared_ptr<Sampler>> samplers);
void RequireNonSeamlessCube(bool cube, std::uint64_t samplerMask, std::span<const std::shared_ptr<Sampler>> samplers);
void RequireDisablesDegammaOn(std::uint32_t guestFormat, std::uint64_t samplerMask, std::span<const std::shared_ptr<Sampler>> samplers);

}

#endif
