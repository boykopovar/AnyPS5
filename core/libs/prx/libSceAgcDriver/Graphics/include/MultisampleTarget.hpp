#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_MULTISAMPLETARGET_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_MULTISAMPLETARGET_HPP

#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DccMetadata.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/SampleOrder.hpp"
#include "BdaAbi.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace AgcDriver::Graphics {

class StorageTexture;
class Texture;
struct GuestTextureResource;

std::optional<DccKeys> MultisampledCmaskKeys(std::uint8_t code);

class MultisampledCmask {
public:
    MultisampledCmask() = default;
    MultisampledCmask(std::uint64_t cmaskAddress, std::uint64_t cmaskBytes) : address(cmaskAddress), bytes(cmaskBytes) {}
    void NoteFill(std::uint64_t fillAddress, std::size_t fillBytes, std::uint32_t pattern);
    void SeedCode(std::optional<std::uint8_t> code);
    void CheckAddress(std::uint64_t cmaskAddress) const;
    bool TakeClear();
    DccKeys Keys() const { return keys; }
    const std::string& Refusal() const { return refusal; }
    std::uint64_t Address() const { return address; }
    std::uint64_t Bytes() const { return bytes; }

private:
    std::uint64_t address = 0;
    std::uint64_t bytes = 0;
    DccKeys keys = DccKeys::Uncompressed;
    std::string refusal;
};

class MultisampledColorFill {
public:
    explicit MultisampledColorFill(const ColorTarget& target);
    void NoteFill(std::uint64_t fillAddress, std::size_t fillBytes, std::uint32_t pattern);
    std::optional<std::uint32_t> TakeFill(std::span<const std::pair<std::uint64_t, std::uint64_t>> kept = {});
    void Discard();
    std::optional<std::uint32_t> Pending() const { return filled; }
    const std::string& Refusal() const { return refusal; }
    std::uint64_t NotedOver(std::uint64_t begin, std::uint64_t end) const;
    std::uint64_t UnlikeOver(std::uint64_t begin, std::uint64_t end) const;
    bool StoredOver(std::uint64_t begin, std::uint64_t end) const;
    bool MixedOver(std::uint64_t begin, std::uint64_t end) const;

private:
    struct Partial {
        std::uint64_t begin = 0;
        std::uint64_t end = 0;
        std::uint64_t note = 0;

        bool Overlaps(std::uint64_t first, std::uint64_t last) const { return begin < last && first < end; }
    };

    static void Add(std::vector<Partial>& fills, const Partial& fill);
    static std::uint64_t NewestOver(std::span<const Partial> fills, std::uint64_t begin, std::uint64_t end);

    std::uint64_t address = 0;
    std::uint64_t bytes = 0;
    std::optional<std::uint32_t> filled;
    std::vector<Partial> partial;
    std::vector<Partial> betweenWhole;
    std::string refusal;
    std::uint64_t noted = 0;
    std::uint64_t whole = 0;
    std::uint64_t unlikeWhole = 0;
};

enum class MultisampleColorContent { Unknown, Fill, FastClear, Clear, Drawn };

struct MultisampleColorAlias {
    std::uint64_t address = 0;
    std::uint64_t bytes = 0;
    VkFormat format = VK_FORMAT_UNDEFINED;
    std::uint32_t samples = 0;
    MultisampleColorContent newest = MultisampleColorContent::Unknown;
    std::optional<VkClearColorValue> value;
    std::optional<std::uint8_t> byte;
    std::shared_ptr<std::atomic<bool>> active;
    std::uint64_t contents = 0;
    std::uint64_t filledBytes = 0;
    std::uint64_t fills = 0;
    std::uint64_t unlikeFills = 0;
    bool stored = false;
    bool drawn = false;
};

std::optional<MultisampleColorAlias> MultisampleColorTargetOver(std::uint64_t address, std::size_t bytes);
std::vector<MultisampleColorAlias> MultisampleColorTargetsOver(std::uint64_t address, std::size_t bytes);
void WithMultisampleTargetsLockForTest(const std::function<void()>& inside);

std::uint64_t MultisampledColorBytes(const ColorTarget& target);
std::size_t MultisampledDccBytes(const ColorTarget& target);
VkClearColorValue MultisampledDccClear(const ColorTarget& target, std::span<const std::byte> dcc, std::span<const std::byte> cmask);
bool MultisampledFillClearColor(const ColorTarget& target, std::uint32_t fill, VkClearColorValue& clear);
struct MultisampledSingleClear {
    std::uint64_t descriptor = 0;
    std::array<std::uint32_t, 4> color{};
};
std::optional<MultisampledSingleClear> MatchMultisampledSingleClear(std::span<const std::uint32_t> code, std::span<const std::uint32_t> userData, const std::array<std::uint32_t, 3>& numThreads);
void NoteMultisampledSingleClear(const GuestTextureResource& resource, const std::array<std::uint32_t, 4>& color);
bool TakeMultisampledSingleClear(std::span<const std::uint32_t> code, std::span<const std::uint32_t> userData, const std::array<std::uint32_t, 3>& numThreads);
bool TakeMultisampledClear(MultisampledCmask& cmask, MultisampledColorFill& colorFill, const ColorTarget& use, VkClearColorValue& clear, std::span<const std::pair<std::uint64_t, std::uint64_t>> kept = {});
SampleOrderTarget MultisampleTargetOrderTarget(const Context& context, const ColorTarget& target);
std::shared_ptr<Texture> MultisampleTargetTexture(const Context& context, const GuestTextureResource& resource, VkComponentMapping components, VkImageViewType viewType = VK_IMAGE_VIEW_TYPE_2D);
std::shared_ptr<Texture> MultisampleTargetFirstSample(const Context& context, const GuestTextureResource& resource, VkComponentMapping components);
struct MultisampleColorSnapshot {
    std::vector<std::byte> original;
    std::vector<std::byte> current;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> kept;
};

std::vector<std::byte> ReadMultisampleTargetSamples_nid_no_patch(const Context& context, const ColorTarget& target);
MultisampleColorSnapshot ReadMultisampleTargetColorSnapshot_nid_no_patch(const Context& context, const ColorTarget& target);
void PublishMultisampleTargetColor_nid_no_patch(const Context& context, const ColorTarget& target);
void SynchronizeMultisampleTargetRead_nid_no_patch(std::uint64_t address, std::size_t bytes);
void PublishMultisampleColorUnderGpuRead_nid_no_patch(std::uint64_t address, std::size_t bytes);
class DrawMultisampleAttachments {
public:
    explicit DrawMultisampleAttachments(std::span<const std::shared_ptr<void>> owners);
    ~DrawMultisampleAttachments();
    DrawMultisampleAttachments(const DrawMultisampleAttachments&) = delete;
    DrawMultisampleAttachments& operator=(const DrawMultisampleAttachments&) = delete;

private:
    std::size_t restore;
};
VkImageView MultisampleTargetView(const Context& context, const ColorTarget& target, VkImage* image = nullptr);
VkImageView MultisampleTargetView(const Context& context, const ColorTarget& target, std::shared_ptr<void>& owner, VkImage* image = nullptr);
bool RepeatMultisampleTargetView(const Context& context, const ColorTarget& target, const std::shared_ptr<void>& owner, VkImage image, VkImageView view);
void PrepareMultisampleTargetForDraw_nid_no_patch(const Context& context, const ColorTarget& target, bool drawn = true);
void KeepMultisampleTarget_nid_no_patch(const std::shared_ptr<void>& owner);
std::shared_ptr<void> ResidentMultisampleOwner(const Context& context, const ColorTarget& target);
void MaterializeMultisampleTargetClear(const Context& context, const ColorTarget& target);
VkImageView MultisampleTargetStorageView(const Context& context, const GuestTextureResource& resource, bool uintStorage = false);
bool MultisampleTargetStorable(const Context& context, const ColorTarget& target);
void ResolveMultisampleTarget(const Context& context, const ColorTarget& source, StorageTexture& destination, VkFormat format, std::uint32_t mip, std::uint32_t depthSlice);
bool MultisampledColorFillAbsorbs(std::uint64_t address, std::size_t bytes, std::uint32_t pattern);
void NoteColorMetadataFill(std::uint64_t address, std::size_t bytes, std::uint32_t pattern);
std::shared_ptr<Texture> MultisampleTargetFmaskTexture_nid_no_patch(const Context& context, const GuestTextureResource& resource, VkComponentMapping components);
void ClearMultisampleTargets(VkDevice device);
bool MultisampleDccUnwatchLocksGpu(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges);
void SaveMultisampleDccBeforeUnwatch(std::uint64_t address, std::size_t bytes);
void SetMultisampleDccPublishHookForTest(void (*hook)());
void SetMultisampleDccCopyHookForTest(void (*hook)());
void SetMultisampleDccMaterializeHookForTest(void (*hook)());
void SetMultisampleDccRecreateHookForTest(void (*hook)());
std::uint64_t MultisampleTargetRangeGeneration();
std::uint64_t MultisampleClaimSerial();
std::optional<std::vector<ShaderRecompiler::BdaAbi::Range>> ExcludeMultisampleTargetRanges(
    VkDevice device, std::span<const ShaderRecompiler::BdaAbi::Range> ranges, std::uint64_t& generation);
void InstallResidentImageReadGuard_nid_no_patch();
void UpdateResidentImageUnmapObserver_nid_no_patch();
void RetireResidentImagesOver_nid_no_patch(std::uintptr_t address, std::size_t bytes);
void ClaimMultisampleTargetMemory(std::uint64_t address, std::uint64_t bytes);
bool MultisampleColorTargetOverlaps(std::uint64_t address, std::uint64_t bytes);
void MultisampleTargetsHoldSamples(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges, std::span<bool> over);
std::uint64_t MultisampleGuardSerial();
void ClaimMultisampleTargetStore(std::uint64_t address, std::uint64_t bytes, std::vector<std::shared_ptr<std::atomic<bool>>>* taken = nullptr);
class MultisampleStoreClaims {
public:
    MultisampleStoreClaims() = default;
    MultisampleStoreClaims(const MultisampleStoreClaims&) = delete;
    MultisampleStoreClaims& operator=(const MultisampleStoreClaims&) = delete;
    ~MultisampleStoreClaims() { if (!claims.empty()) release(); }
    void Claim(std::uint64_t address, std::uint64_t bytes) { ClaimMultisampleTargetStore(address, bytes, &claims); }
    bool ClaimOwner(std::shared_ptr<std::atomic<bool>> owner);
    void Commit() { claims.clear(); }

private:
    void release() noexcept;

    std::vector<std::shared_ptr<std::atomic<bool>>> claims;
};
void GuardOneFragmentFmask(const Context& context, const ColorTarget& target);
bool HoldsMultisampleTargetsLock();
void RequireNoMultisampleTarget(std::uint64_t address, std::size_t bytes, const char* access, DepthReadCause cause = DepthReadCause::Access);
void RequireNoMultisampleColorTarget(std::uint64_t address, std::size_t bytes, const char* access);
void RetireMultisampleColorTarget(const std::shared_ptr<std::atomic<bool>>& active);
void RetireMultisampleColorTargetsOnFmaskWrite(std::uint64_t address, std::size_t bytes);
void ClaimMultisampleColorTargetsUnderFill(std::uint64_t address, std::size_t bytes);
bool StoreClaimsMultisampleTargets(std::uint64_t address, std::size_t bytes);
void ClaimMultisampleTargetsUnderStore(std::uint64_t address, std::size_t bytes);
std::vector<std::pair<std::uint64_t, std::uint64_t>> HostOnlySampleRanges(std::uint64_t address, std::size_t bytes);
struct RetiredGpuOwners {
    std::size_t color = 0;
    std::size_t depthOwners = 0;
    std::size_t depthSurfaces = 0;
    std::size_t depthPlanes = 0;
};
RetiredGpuOwners RetireGpuOwnersOver(std::uint64_t address, std::size_t bytes);
std::vector<std::pair<std::uint64_t, std::uint64_t>> GpuOwnedRanges(std::uint64_t address, std::size_t bytes);
std::size_t ResidentOwnersOver(std::uint64_t address, std::size_t bytes, bool gpuOnly);
void OmitGpuOwnersForTest(bool omit);
std::uint64_t GpuOwnerInventoryWalksForTest();

}

#endif
