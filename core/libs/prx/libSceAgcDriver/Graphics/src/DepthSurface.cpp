#include "prx/libSceAgcDriver/Graphics/include/MemoryAccounting.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RenderScale.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/ThreadScratch.hpp"
#include "prx/libc/include/HostThreadSlot.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/PrimedSharedMutex.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BufferPool.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/FirstSampleCopy.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuardSpans.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTextureLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Pipeline.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureFormat.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureDetiler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureSwizzleEquations.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Execution/include/Mutex.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libSceAgcDriver/Graphics/shaders/DepthToStorage_spv.h"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "RdnaDecoder/include/RdnaDecoder/RdnaDescriptorFormat.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <limits>
#include <shared_mutex>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <vector>

namespace AgcDriver::Graphics {
namespace {

std::uint64_t depthWrites = 0;
std::uint64_t mirrorEpoch = 0;
std::atomic<void (*)(DepthPublicationStage)> depthPublicationHook{nullptr};

std::uint64_t RegisteredBacking(std::uint64_t address) {
    const auto range = GuestAllocations::GuestAllocationsLookup_nid_postfix(static_cast<std::uintptr_t>(address), false);
    return range != nullptr ? range->backingSerial : 0;
}

std::pair<std::uint32_t, std::uint32_t> DepthBlockExtent(std::uint32_t bytesPerTexel, std::uint32_t samples = 1u) {
    const auto sampleBits = static_cast<std::uint32_t>(std::countr_zero(samples));
    const auto pixelBits = 16u - static_cast<std::uint32_t>(std::countr_zero(bytesPerTexel)) - sampleBits;
    const auto widthBits = (pixelBits + ((sampleBits & 1u) == 0u ? 1u : 0u)) / 2u;
    return {1u << widthBits, 1u << (pixelBits - widthBits)};
}

Recorder* RecorderFor(const Context& context) {
    auto* recorder = Recorder::Active();
    return recorder != nullptr && recorder->Device() == context.device ? recorder : nullptr;
}

bool storageFits(const DepthTarget& target, const GuestTextureResource& descriptor) {
    const bool d16 = target.format == VK_FORMAT_D16_UNORM || target.format == VK_FORMAT_D16_UNORM_S8_UINT;
    const auto format = ResolveTextureFormat(descriptor.format);
    const bool sized = d16 ? (format == VK_FORMAT_R16_UINT || format == VK_FORMAT_R16_UNORM || format == VK_FORMAT_R16_SINT || format == VK_FORMAT_R16_SNORM || format == VK_FORMAT_R16_SFLOAT) : (format == VK_FORMAT_R32_SFLOAT || format == VK_FORMAT_R32_UINT || format == VK_FORMAT_R32_SINT);
    return sized && descriptor.width == target.extent.width && descriptor.height == target.extent.height && descriptor.mipCount == 1 && (descriptor.dimension == TextureDimension::k2D || descriptor.dimension == TextureDimension::k2DArray);
}

std::atomic<bool> directDepthCopy{std::getenv("APS5_NO_DIRECT_DEPTH_COPY") == nullptr};
std::atomic<bool> forcedDepthUploadImage{false};
std::atomic<std::uint64_t> depthUploads{0};
std::atomic<std::uint64_t> directDepthCopies{0};

std::uint32_t aspectCopyBytes(VkFormat format, VkImageAspectFlagBits aspect) {
    if (aspect != VK_IMAGE_ASPECT_DEPTH_BIT) return 0;
    if (format == VK_FORMAT_D32_SFLOAT || format == VK_FORMAT_D32_SFLOAT_S8_UINT) return 4;
    if (format == VK_FORMAT_D16_UNORM || format == VK_FORMAT_D16_UNORM_S8_UINT) return 2;
    return 0;
}

bool singleComponent(VkFormat format, std::uint32_t bytes) {
    switch (bytes) {
        case 2: return format == VK_FORMAT_R16_SFLOAT || format == VK_FORMAT_R16_UNORM || format == VK_FORMAT_R16_SNORM || format == VK_FORMAT_R16_UINT || format == VK_FORMAT_R16_SINT;
        case 4: return format == VK_FORMAT_R32_SFLOAT || format == VK_FORMAT_R32_SINT || format == VK_FORMAT_R32_UINT;
        default: return false;
    }
}

bool raw16DepthAlias(VkFormat format) {
    return singleComponent(format, 2u);
}

bool fallbackDepthFormat(VkFormat guest, VkFormat host) {
    return guest == VK_FORMAT_D16_UNORM_S8_UINT && host != guest;
}

std::uint32_t paddedDepthRowTexels(std::uint32_t width) {
    return width + (width & 1u);
}

void ensureDeviceBuffer(std::shared_ptr<DeviceBuffer>& buffer, const Context& context, std::size_t bytes, VkBufferUsageFlags usage, Recorder* recorder, CommandBatch* batch) {
    if (buffer != nullptr && buffer->Size() >= bytes) return;
    if (buffer != nullptr) {
        if (recorder != nullptr) recorder->Keep(buffer, buffer->Size());
        else if (batch != nullptr) batch->Keep(buffer);
    }
    buffer = std::make_shared<DeviceBuffer>(context, bytes, usage);
}

std::atomic<bool> depthTransferPasses{std::getenv("APS5_NO_DEPTH_TRANSFER_PASS") == nullptr};
std::atomic<std::uint64_t> depthTransferPassCount{0};
std::atomic<std::uint64_t> armedHtileClears{0};
std::atomic<std::size_t> registeredHtileFills{0};
std::atomic<std::uint64_t> discardedHtileClears{0};

bool depthToStoragePass(const Context& context, VkFormat depthFormat, VkFormat colorFormat) {
    if (!context.pushDescriptors || !depthTransferPasses.load(std::memory_order_relaxed)) return false;
    return aspectCopyBytes(depthFormat, VK_IMAGE_ASPECT_DEPTH_BIT) == 4 && singleComponent(colorFormat, 4);
}

struct RectPush {
    std::array<std::uint32_t, 2> offset;
    std::array<std::uint32_t, 2> extent;
};

class DepthToStoragePass {
public:
    explicit DepthToStoragePass(const Context& context) : context(context) {
        this->context.bufferPool.reset();
        try {
            pushSet = context.Function<PFN_vkCmdPushDescriptorSetKHR>("vkCmdPushDescriptorSetKHR");
            const std::array<VkDescriptorSetLayoutBinding, 2> bindings{{{0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}, {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}}};
            VkDescriptorSetLayoutCreateInfo setInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
            setInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
            setInfo.bindingCount = static_cast<std::uint32_t>(bindings.size());
            setInfo.pBindings = bindings.data();
            Check(context.Function<PFN_vkCreateDescriptorSetLayout>("vkCreateDescriptorSetLayout")(context.device, &setInfo, nullptr, &setLayout), "vkCreateDescriptorSetLayout depth to storage");
            const VkPushConstantRange rect{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(RectPush)};
            VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
            layoutInfo.setLayoutCount = 1;
            layoutInfo.pSetLayouts = &setLayout;
            layoutInfo.pushConstantRangeCount = 1;
            layoutInfo.pPushConstantRanges = &rect;
            Check(context.Function<PFN_vkCreatePipelineLayout>("vkCreatePipelineLayout")(context.device, &layoutInfo, nullptr, &layout), "vkCreatePipelineLayout depth to storage");
            const auto compute = CreateShaderModule(context, DEPTH_TO_STORAGE_SPV, sizeof(DEPTH_TO_STORAGE_SPV), "vkCreateShaderModule depth to storage");
            VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
            info.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, compute, "main", nullptr};
            info.layout = layout;
            VkResult created;
            {
                auto pipelineCacheLock = context.LockPipelineCacheForUse();
                created = context.Function<PFN_vkCreateComputePipelines>("vkCreateComputePipelines")(context.device, context.pipelineCache, 1, &info, nullptr, &pipeline);
            }
            context.Function<PFN_vkDestroyShaderModule>("vkDestroyShaderModule")(context.device, compute, nullptr);
            Check(created, "vkCreateComputePipelines depth to storage");
        } catch (...) {
            release();
            throw;
        }
    }
    ~DepthToStoragePass() { release(); }
    DepthToStoragePass(const DepthToStoragePass&) = delete;
    DepthToStoragePass& operator=(const DepthToStoragePass&) = delete;

    VkDevice Device() const { return context.device; }

    void Record(VkCommandBuffer commands, VkImageView depthPlane, VkImageView texels, std::span<const VkRect2D> rects) const {
        const VkDescriptorImageInfo depthInfo{VK_NULL_HANDLE, depthPlane, VK_IMAGE_LAYOUT_GENERAL};
        const VkDescriptorImageInfo texelInfo{VK_NULL_HANDLE, texels, VK_IMAGE_LAYOUT_GENERAL};
        const std::array<VkWriteDescriptorSet, 2> writes{imageWrite(0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, depthInfo), imageWrite(1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, texelInfo)};
        context.BindComputePipeline(commands, pipeline);
        pushSet(commands, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, static_cast<std::uint32_t>(writes.size()), writes.data());
        const auto pushConstants = context.Resolved(&DeviceFunctions::cmdPushConstants, "vkCmdPushConstants");
        const auto dispatch = context.Resolved(&DeviceFunctions::cmdDispatch, "vkCmdDispatch");
        for (const auto& rect : rects) {
            const RectPush push{{static_cast<std::uint32_t>(rect.offset.x), static_cast<std::uint32_t>(rect.offset.y)}, {rect.extent.width, rect.extent.height}};
            pushConstants(commands, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
            dispatch(commands, (rect.extent.width + 7u) / 8u, (rect.extent.height + 7u) / 8u, 1);
        }
    }

private:
    static VkWriteDescriptorSet imageWrite(std::uint32_t binding, VkDescriptorType type, const VkDescriptorImageInfo& info) {
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstBinding = binding;
        write.descriptorCount = 1;
        write.descriptorType = type;
        write.pImageInfo = &info;
        return write;
    }

    void release() noexcept {
        context.Function<PFN_vkDestroyPipeline>("vkDestroyPipeline")(context.device, pipeline, nullptr);
        context.Function<PFN_vkDestroyPipelineLayout>("vkDestroyPipelineLayout")(context.device, layout, nullptr);
        context.Function<PFN_vkDestroyDescriptorSetLayout>("vkDestroyDescriptorSetLayout")(context.device, setLayout, nullptr);
        pipeline = VK_NULL_HANDLE;
        layout = VK_NULL_HANDLE;
        setLayout = VK_NULL_HANDLE;
    }

    Context context;
    PFN_vkCmdPushDescriptorSetKHR pushSet = nullptr;
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
};

std::mutex& depthToStoragePassesMutex() {
    static std::mutex mutex;
    return mutex;
}

std::vector<std::unique_ptr<DepthToStoragePass>>& depthToStoragePasses() {
    static auto* list = new std::vector<std::unique_ptr<DepthToStoragePass>>();
    return *list;
}

DepthToStoragePass& depthToStoragePassFor(const Context& context) {
    std::lock_guard lock(depthToStoragePassesMutex());
    auto& list = depthToStoragePasses();
    for (const auto& pass : list) {
        if (pass->Device() == context.device) return *pass;
    }
    list.push_back(std::make_unique<DepthToStoragePass>(context));
    return *list.back();
}

struct DepthGuard {
    VkDevice device;
    std::uint64_t address;
    std::size_t bytes;
    std::shared_ptr<std::atomic<bool>> active;
    std::vector<GuestMemory::UnchangedQuery> live;
    std::shared_ptr<std::atomic<bool>> hostWritten;
    std::shared_ptr<std::atomic<bool>> hostEverWritten;
};

PrimedSharedMutex& depthGuardMutex() {
    static PrimedSharedMutex mutex;
    return mutex;
}

std::vector<DepthGuard>& depthGuards() {
    static std::vector<DepthGuard> ranges;
    return ranges;
}

std::atomic<bool>& anyDepthGuard() {
    static std::atomic<bool> any{false};
    return any;
}

std::atomic<std::uint64_t>& depthGuardGeneration() {
    static std::atomic<std::uint64_t> generation{0};
    return generation;
}

void publishDepthGuards(bool changed) {
    if (changed) depthGuardGeneration().fetch_add(1, std::memory_order_release);
    anyDepthGuard().store(!depthGuards().empty(), std::memory_order_release);
}

bool mayOverlapDepthGuard(std::uint64_t address, std::uint64_t bytes) {
    if (RuntimeSwitches::Set(RuntimeSwitch::NoGuardSpans)) return true;
    struct SpansStorage {};
    auto& spans = HostThreadLocal<GuardSpans, SpansStorage>();
    if (spans.Generation() != depthGuardGeneration().load(std::memory_order_acquire)) {
        std::shared_lock lock(depthGuardMutex());
        spans.Fill(depthGuardGeneration().load(std::memory_order_relaxed), depthGuards());
        NoteGuardSpans(GuardSpanEvent::Refill);
    }
    if (spans.Overlaps(address, bytes)) {
        NoteGuardSpans(GuardSpanEvent::Overlap);
        return true;
    }
    NoteGuardSpans(GuardSpanEvent::Clear);
    if (!VerifyGuardSpans()) return false;
    std::shared_lock lock(depthGuardMutex());
    const bool overlapped = std::ranges::any_of(depthGuards(), [&](const auto& range) { return address < range.address + range.bytes && range.address < address + bytes; });
    const auto generation = depthGuardGeneration().load(std::memory_order_relaxed);
    if (overlapped && generation != spans.Generation()) spans.Fill(generation, depthGuards());
    if (overlapped && !spans.Overlaps(address, bytes)) ReportGuardSpanMiss("depth", address, bytes);
    else NoteGuardSpans(GuardSpanEvent::Verified);
    return overlapped;
}

std::atomic<std::uint32_t>& pendingOverwriteProofs() {
    static std::atomic<std::uint32_t> count{0u};
    return count;
}

struct DepthSamplingState {
    std::vector<GuestMemory::UnchangedQuery> initial;
    std::optional<float> initialDepth;
    std::optional<std::uint8_t> initialStencil;
    std::string refusal;
    std::optional<float> aliasDepth;
    std::optional<std::uint8_t> aliasStencil;
    std::optional<MultisampleColorAlias> unprovenStencil;
    std::optional<MultisampleColorAlias> depthAlias;
    bool unevenPlanes = false;
    std::optional<std::uint8_t> overwriteStencil;
    std::optional<MultisampleColorAlias> stencilAlias;
    std::shared_ptr<Buffer> importedSamples;
    std::shared_ptr<Buffer> importedStencil;
    bool importedPerSample = false;
    bool importedByCopy = false;

    void Refuse(const char* reason) {
        if (refusal.empty()) refusal = reason;
    }
};

constexpr const char* stencilAliasRefusal = "native multisample stencil plane aliases a multisampled colour target whose samples are only on the host";
constexpr const char* depthAliasRefusal = "native multisample depth or HTILE aliases a multisampled colour target whose samples are only on the host";

std::optional<MultisampleColorAlias> soleDepthAlias(const GuestMemory::UnchangedQuery& plane, std::uint32_t samples) {
    const auto aliases = MultisampleColorTargetsOver(plane.address, plane.bytes);
    if (aliases.size() != 1u || aliases.front().samples != samples || aliases.front().active == nullptr) return std::nullopt;
    return aliases.front();
}

bool sameAliasValue(const MultisampleColorAlias& recorded, const MultisampleColorAlias& current) {
    return recorded.value.has_value() == current.value.has_value() && (!recorded.value || std::memcmp(&*recorded.value, &*current.value, sizeof(VkClearColorValue)) == 0);
}

bool unchangedAlias(const MultisampleColorAlias& recorded, const GuestMemory::UnchangedQuery& plane) {
    const auto aliases = MultisampleColorTargetsOver(plane.address, plane.bytes);
    if (aliases.size() != 1u) return false;
    const auto& current = aliases.front();
    return current.active == recorded.active && current.contents == recorded.contents && current.newest == recorded.newest && current.fills == recorded.fills && sameAliasValue(recorded, current);
}

bool sameDepthAlias(const MultisampleColorAlias& recorded, const GuestMemory::UnchangedQuery& plane) {
    const auto aliases = MultisampleColorTargetsOver(plane.address, plane.bytes);
    if (aliases.size() != 1u) return false;
    const auto& current = aliases.front();
    const auto sameValue = sameAliasValue(recorded, current);
    const bool refilled = recorded.newest == MultisampleColorContent::Clear && current.newest == MultisampleColorContent::Fill && current.fills > recorded.fills && current.fills - recorded.fills == current.sameRun && current.filledBytes >= current.bytes;
    return current.active == recorded.active && current.contents == recorded.contents && (current.newest == recorded.newest || refilled) && (current.fills == recorded.fills || refilled) && sameValue;
}

std::optional<std::uint8_t> aliasedStencil(const MultisampleColorAlias& alias, const GuestMemory::UnchangedQuery& plane, std::uint32_t samples) {
    const bool r8 = alias.format == VK_FORMAT_R8_UNORM || alias.format == VK_FORMAT_R8_UINT;
    const bool known = alias.newest == MultisampleColorContent::Fill || alias.newest == MultisampleColorContent::FastClear || alias.newest == MultisampleColorContent::Clear;
    if (!r8 || !known || alias.samples != samples || alias.address != plane.address || alias.bytes != plane.bytes) return std::nullopt;
    return alias.byte;
}

std::optional<float> aliasedDepth(const MultisampleColorAlias& alias, const GuestMemory::UnchangedQuery& plane, std::uint32_t samples) {
    const bool r32 = alias.format == VK_FORMAT_R32_SFLOAT;
    const bool known = alias.newest == MultisampleColorContent::Fill || alias.newest == MultisampleColorContent::FastClear || alias.newest == MultisampleColorContent::Clear;
    if (!r32 || !known || !alias.value || alias.samples != samples || alias.address != plane.address || alias.bytes != plane.bytes) return std::nullopt;
    const auto value = alias.value->float32[0];
    if (!(value >= 0.0f && value <= 1.0f)) return std::nullopt;
    return value;
}

void reportAlias(const MultisampleColorAlias& alias, const GuestMemory::UnchangedQuery& range, const char* plane) {
    static std::atomic<int> reports{0};
    if (reports.fetch_add(1) >= 8) return;
    char newest[96];
    const char* operation = alias.newest == MultisampleColorContent::Fill ? "fill" : alias.newest == MultisampleColorContent::FastClear ? "CMASK fast clear" : alias.newest == MultisampleColorContent::Clear ? "clear" : alias.newest == MultisampleColorContent::Drawn ? "drawn" : "unknown";
    if (alias.byte) std::snprintf(newest, sizeof(newest), "%s 0x%02x", operation, *alias.byte);
    else if (alias.value) std::snprintf(newest, sizeof(newest), "%s 0x%08x 0x%08x 0x%08x 0x%08x", operation, alias.value->uint32[0], alias.value->uint32[1], alias.value->uint32[2], alias.value->uint32[3]);
    else std::snprintf(newest, sizeof(newest), "%s", operation);
    std::fprintf(stderr, "[gpu] native multisample %s 0x%llx+0x%zx aliases multisampled colour target 0x%llx+0x%llx (vk format %d, %u samples), newest %s\n", plane, static_cast<unsigned long long>(range.address), range.bytes, static_cast<unsigned long long>(alias.address), static_cast<unsigned long long>(alias.bytes), static_cast<int>(alias.format), alias.samples, newest);
}

bool htileProvesStencilClear(std::uint32_t word) {
    return ((word >> 8u) & 3u) == 0u;
}

bool htileProvesClear(std::uint32_t word, bool depthOnly, float clearDepth) {
    if ((word & 15u) == 15u) return false;
    const auto depth = depthOnly ? word : word & 0xfffff00fu;
    if (depth == 0u) return clearDepth == 0.0f;
    if (depth == (depthOnly ? 0xfffffff0u : 0xfffc0000u)) return clearDepth == 1.0f;
    return false;
}

std::uint64_t fillNoteAfter(const Recorder& recorder, const GuestMemory::UnchangedQuery& range, std::uint64_t floor, std::uint32_t word) {
    std::uint64_t found = 0u;
    for (const auto& write : recorder.PendingWritesOver(range.address, range.bytes)) {
        if (write.note <= floor) continue;
        if (found != 0u || write.begin > range.address || write.end < range.address + range.bytes || write.word != static_cast<std::int64_t>(word)) return 0u;
        found = write.note;
    }
    return found;
}

std::uint64_t newestFillNote(const Recorder& recorder, const GuestMemory::UnchangedQuery& range, std::uint64_t floor, std::uint32_t word) {
    std::uint64_t newest = 0u;
    bool proves = false;
    for (const auto& write : recorder.PendingWritesOver(range.address, range.bytes)) {
        if (write.note <= newest) continue;
        newest = write.note;
        proves = write.note >= floor && write.begin <= range.address && write.end >= range.address + range.bytes && write.word == static_cast<std::int64_t>(word);
    }
    return proves ? newest : 0u;
}

std::uint64_t multisampledPlaneBytes(const DepthTarget& target, std::uint32_t bytesPerTexel) {
    if (target.gcn) {
        Require(target.gcnSliceTiles != 0u, "a PS4 multisampled depth target has no slice size");
        return static_cast<std::uint64_t>(target.gcnSliceTiles) * 64u * bytesPerTexel * target.samples;
    }
    return MultisampledDepthBytes_nid_no_patch(target.extent, bytesPerTexel, target.samples);
}

bool uniformPlaneTarget(const DepthTarget& target) {
    return target.format == VK_FORMAT_D32_SFLOAT_S8_UINT && target.stencilAddress != 0u && target.htileAddress == 0u;
}

template <typename Element>
std::optional<Element> uniformPlaneValue(std::uint64_t address, std::size_t bytes) {
    std::array<Element, 16384> chunk{};
    std::optional<Element> value;
    for (std::size_t offset = 0u; offset < bytes;) {
        const auto count = std::min(chunk.size(), (bytes - offset) / sizeof(Element));
        const auto elements = std::span(chunk).first(count);
        GuestMemory::Read(address + offset, std::as_writable_bytes(elements));
        if (!value) value = elements.front();
        if (std::ranges::any_of(elements, [&](Element element) { return element != *value; })) return std::nullopt;
        offset += count * sizeof(Element);
    }
    return value;
}

const char* readDepthPlane(const Context& context, const DepthTarget& target, const MultisampleTextureLayout& layout, DepthSamplingState& state);
const char* readStencilPlane(const Context& context, const DepthTarget& target, const MultisampleTextureLayout& layout, DepthSamplingState& state);

DepthSamplingState prepareUniformPlaneSampling(const Context& context, const DepthTarget& target, DepthSamplingState state) {
    bool stencilRead = false;
    const auto refuse = [&](const char* reason) {
        state.refusal = reason;
        state.importedSamples.reset();
        if (stencilRead) state.initialStencil.reset();
        state.importedStencil.reset();
        state.importedPerSample = false;
        state.importedByCopy = false;
        return state;
    };
    if (target.gcn) return refuse("PS4 native multisample depth without HTILE is not implemented");
    if (target.depthSwizzle != 24u || target.firstSlice != 0u || target.lastSlice != 0u) return refuse("native multisample depth arrays or non-Z_X layout are not implemented");
    if ((target.pipeBankXor & ~0xcf00u) != 0u) return refuse("unsupported native multisample depth XOR");
    if (target.address == 0u || (target.address & 65535u) != 0u || (target.stencilAddress & 65535u) != 0u) return refuse("native multisample depth base is not aligned");
    if (target.htileStencil) return refuse("native multisample stencil import is not implemented");
    state.initial = {{target.address, static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(target.extent, 4u, target.samples)), 0u}, {target.stencilAddress, static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(target.extent, 1u, target.samples)), 0u}};
    for (const auto& range : state.initial) {
        if (range.address > std::numeric_limits<std::uint64_t>::max() - range.bytes) return refuse("native depth import range overflows");
        if (!GuestMemory::Accessible(reinterpret_cast<const void*>(range.address), range.bytes) || !GuestMemory::Watched(range.address, range.bytes)) return refuse("native multisample depth import requires watched accessible guest memory");
    }
    const auto& depth = state.initial[0];
    const auto& stencil = state.initial[1];
    if (depth.address + depth.bytes > stencil.address && stencil.address + stencil.bytes > depth.address) return refuse("native depth and stencil initial ranges overlap");
    for (std::size_t index = 0u; index < state.initial.size(); ++index) {
        const auto alias = MultisampleColorTargetOver(state.initial[index].address, state.initial[index].bytes);
        if (!alias) continue;
        if (index == 0u) {
            if (const auto depthValue = aliasedDepth(*alias, state.initial[index], target.samples)) {
                state.aliasDepth = *depthValue;
                continue;
            }
        }
        reportAlias(*alias, state.initial[index], index == 1u ? "stencil plane" : "depth");
        return refuse(index == 1u ? stencilAliasRefusal : depthAliasRefusal);
    }
    for (auto& range : state.initial) {
        if (auto* recorder = RecorderFor(context)) recorder->SyncThrough(range.address, range.bytes);
        StorageTexture::FlushPending(range.address, range.bytes);
        GuestMemory::FlushGpuWrites(range.address, range.bytes);
        if (!GuestMemory::Accessible(reinterpret_cast<const void*>(range.address), range.bytes) || !GuestMemory::Watched(range.address, range.bytes)) return refuse("native multisample depth import requires watched accessible guest memory");
        GuestMemory::MaterializeKnownZero(range.address, range.bytes);
        range.generation = GuestMemory::CollectWritesUncached(range.address, range.bytes);
        if (range.generation == 0u) return refuse("native multisample depth import requires tracked generations");
    }
    state.unevenPlanes = true;
    const auto importRefusal = [&](const GuestMemory::UnchangedQuery& plane, std::uint32_t elementBytes, const auto& read, const char* unread) -> const char* {
        if (HostDepthFormat(context, target.format) != target.format) return unread;
        const MultisampleTextureLayout layout(TextureTileMode::kZ64KBX, elementBytes, target.samples, target.extent.width, target.extent.height, 1u, target.pipeBankXor);
        return layout.Bytes() == plane.bytes ? read(context, target, layout, state) : unread;
    };
    if (state.aliasDepth) {
        state.initialDepth = *state.aliasDepth;
    } else {
        const auto depthWord = uniformPlaneValue<std::uint32_t>(depth.address, depth.bytes);
        const auto depthValue = depthWord ? std::bit_cast<float>(*depthWord) : 0.0f;
        if (depthWord && depthValue >= 0.0f && depthValue <= 1.0f) state.initialDepth = depthValue;
        else if (const auto* refusal = importRefusal(depth, 4u, readDepthPlane, "native multisample depth plane without HTILE does not hold one depth value in [0, 1]")) return refuse(refusal);
    }
    const auto stencilByte = uniformPlaneValue<std::uint8_t>(stencil.address, stencil.bytes);
    if (!stencilByte) {
        if (const auto* refusal = importRefusal(stencil, 1u, readStencilPlane, "native multisample stencil plane without HTILE does not hold one stencil value")) return refuse(refusal);
        stencilRead = true;
    }
    state.unevenPlanes = false;
    for (const auto& range : state.initial) GuestMemory::CollectWritesUncached(range.address, range.bytes);
    if (!GuestMemory::UnchangedSinceAll(state.initial)) return refuse("guest writes raced native multisample depth import");
    if (stencilByte) state.initialStencil = *stencilByte;
    return state;
}

bool bareDepthTarget(const DepthTarget& target) {
    return target.samples != 1u && target.format == VK_FORMAT_D32_SFLOAT && target.stencilAddress == 0u && target.htileAddress == 0u && !target.htileStencil;
}

constexpr VkImageUsageFlags importedSampleUsage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
constexpr VkImageUsageFlags copiedSampleUsage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
constexpr VkImageCreateFlags importedSampleFlags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT | VK_IMAGE_CREATE_EXTENDED_USAGE_BIT;

bool detilesDepthSamples(const Context& context, const DepthTarget& target, VkImageUsageFlags sampleUsage) {
    if (context.detiler == nullptr || context.imageFormatProperties == nullptr || !context.storageImageMultisample || !context.storageImageWriteWithoutFormat) return false;
    const auto supports = [&](VkFormat format, VkImageUsageFlags usage, VkImageCreateFlags flags) {
        VkImageFormatProperties properties{};
        return context.imageFormatProperties(context.physical, format, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, usage, flags, &properties) == VK_SUCCESS && (properties.sampleCounts & target.samples) != 0u && target.extent.width <= properties.maxExtent.width && target.extent.height <= properties.maxExtent.height;
    };
    return supports(TextureDetiler::ImageElementFormat(4u), VK_IMAGE_USAGE_STORAGE_BIT, 0u) && supports(VK_FORMAT_R32_SFLOAT, sampleUsage, importedSampleFlags);
}

bool importsDepthSamples(const Context& context, const DepthTarget& target) {
    return context.sampleRateShading && detilesDepthSamples(context, target, importedSampleUsage);
}

bool copiesDepthSamples(const Context& context, const DepthTarget& target) {
    return context.depthRangeUnrestricted && DirectDepthCopy(context, target.format, VK_IMAGE_ASPECT_DEPTH_BIT, VK_FORMAT_R32_SFLOAT) && detilesDepthSamples(context, target, copiedSampleUsage) && MultisampleDepthCopyWorks(context, target.format, target.samples);
}

bool importsStencilSamples(const Context& context, const DepthTarget& target) {
    if (!context.sampleRateShading || context.detiler == nullptr || context.imageFormatProperties == nullptr || !context.storageImageMultisample || !context.storageImageWriteWithoutFormat) return false;
    if ((context.limits.framebufferStencilSampleCounts & target.samples) == 0u) return false;
    VkImageFormatProperties properties{};
    return context.imageFormatProperties(context.physical, TextureDetiler::ImageElementFormat(1u), VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, importedSampleUsage, 0u, &properties) == VK_SUCCESS && (properties.sampleCounts & target.samples) != 0u && target.extent.width <= properties.maxExtent.width && target.extent.height <= properties.maxExtent.height;
}

const char* detileStencilPlane(const Context& context, const DepthTarget& target, const MultisampleTextureLayout& layout, std::span<const std::byte> tiled, DepthSamplingState& state) {
    const auto linearBytes = static_cast<std::size_t>(layout.LinearBytes());
    auto samples = std::make_shared<Buffer>(context, (linearBytes + 3u) & ~std::size_t{3}, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    const auto linear = samples->Bytes().first(linearBytes);
    layout.DetileHoisted(tiled, linear);
    if (std::ranges::all_of(linear, [&](std::byte value) { return value == linear.front(); })) {
        state.initialStencil = std::to_integer<std::uint8_t>(linear.front());
        return nullptr;
    }
    if (!importsStencilSamples(context, target)) return "importing an uneven native multisample stencil plane requires multisampled storage image writes without format, sample-rate shading and a sampled multisampled R8 unsigned integer image";
    state.importedStencil = std::move(samples);
    state.initialStencil = std::uint8_t{0};
    return nullptr;
}

const char* readStencilPlane(const Context& context, const DepthTarget& target, const MultisampleTextureLayout& layout, DepthSamplingState& state) {
    const auto& plane = state.initial[1];
    std::vector<std::byte> tiled(plane.bytes);
    GuestMemory::Read(plane.address, std::span(tiled));
    return detileStencilPlane(context, target, layout, tiled, state);
}

bool uniformBytes(std::span<const std::byte> bytes) {
    return std::ranges::all_of(bytes, [&](std::byte value) { return value == bytes.front(); });
}

const char* importSeparateStencil(const Context& context, const DepthTarget& target, std::span<const std::byte> tiled, DepthSamplingState& state) {
    if (uniformBytes(tiled)) {
        state.initialStencil = std::to_integer<std::uint8_t>(tiled.front());
        return nullptr;
    }
    if (target.gcn) return "importing an uneven PS4 native multisample stencil plane is not implemented";
    if (HostDepthFormat(context, target.format) != target.format) return "importing an uneven native multisample stencil plane requires a host image of the guest format";
    const MultisampleTextureLayout layout(TextureTileMode::kZ64KBX, 1u, target.samples, target.extent.width, target.extent.height, 1u, target.pipeBankXor);
    if (layout.Bytes() != tiled.size()) return "native multisample stencil plane layout differs from its guarded range";
    return detileStencilPlane(context, target, layout, tiled, state);
}

const char* readDepthPlane(const Context& context, const DepthTarget& target, const MultisampleTextureLayout& layout, DepthSamplingState& state) {
    const auto& plane = state.initial.front();
    std::vector<std::byte> tiled(plane.bytes);
    GuestMemory::Read(plane.address, std::span(tiled));
    const auto linearBytes = static_cast<std::size_t>(layout.LinearBytes());
    auto samples = std::make_shared<Buffer>(context, linearBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    const auto linear = samples->Bytes().first(linearBytes);
    layout.DetileHoisted(tiled, linear);
    std::uint32_t first = 0u;
    std::memcpy(&first, linear.data(), sizeof(first));
    bool uniform = true;
    bool exact = true;
    for (std::size_t offset = 0u; offset < linearBytes; offset += sizeof(std::uint32_t)) {
        std::uint32_t bits = 0u;
        std::memcpy(&bits, linear.data() + offset, sizeof(bits));
        const auto depth = std::bit_cast<float>(bits);
        uniform = uniform && bits == first;
        exact = exact && (bits == 0u || (std::isnormal(depth) && depth > 0.0f && depth <= 1.0f));
    }
    const auto value = std::bit_cast<float>(first);
    if (uniform && value >= 0.0f && value <= 1.0f) {
        state.initialDepth = value;
        return nullptr;
    }
    const bool drawn = exact && importsDepthSamples(context, target);
    if (!drawn && !copiesDepthSamples(context, target)) {
        if (!exact) return "native multisample depth plane without HTILE compression holds a sample other than +0 or a normal depth in (0, 1], which only a bit copy through VK_KHR_maintenance8 with VK_EXT_depth_range_unrestricted imports";
        return "importing an uneven native multisample depth plane requires multisampled storage image writes without format, sample-rate shading and a sampled multisampled R32 float image";
    }
    state.importedSamples = std::move(samples);
    state.importedPerSample = true;
    state.importedByCopy = !drawn;
    return nullptr;
}

DepthSamplingState prepareDepthPlaneSampling(const Context& context, const DepthTarget& target, DepthSamplingState state) {
    const auto refuse = [&](const char* reason) {
        state.refusal = reason;
        state.importedSamples.reset();
        state.importedPerSample = false;
        state.importedByCopy = false;
        return state;
    };
    if (target.gcn) return refuse("PS4 native multisample depth without HTILE is not implemented");
    if (target.depthSwizzle != 24u || target.firstSlice != 0u || target.lastSlice != 0u) return refuse("native multisample depth arrays or non-Z_X layout are not implemented");
    if ((target.pipeBankXor & ~0xcf00u) != 0u) return refuse("unsupported native multisample depth XOR");
    if (target.address == 0u || (target.address & 65535u) != 0u) return refuse("native multisample depth base is not aligned");
    state.initial = {{target.address, static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(target.extent, 4u, target.samples)), 0u}};
    auto& plane = state.initial.front();
    if (plane.address > std::numeric_limits<std::uint64_t>::max() - plane.bytes) return refuse("native depth import range overflows");
    if (!GuestMemory::Accessible(reinterpret_cast<const void*>(plane.address), plane.bytes) || !GuestMemory::Watched(plane.address, plane.bytes)) return refuse("native multisample depth import requires watched accessible guest memory");
    const MultisampleTextureLayout layout(TextureTileMode::kZ64KBX, 4u, target.samples, target.extent.width, target.extent.height, 1u, target.pipeBankXor);
    if (layout.Bytes() != plane.bytes) return refuse("native multisample depth plane layout differs from its guarded range");
    if (const auto alias = MultisampleColorTargetOver(plane.address, plane.bytes)) {
        const auto depthValue = aliasedDepth(*alias, plane, target.samples);
        if (!depthValue) {
            reportAlias(*alias, plane, "depth");
            return refuse(depthAliasRefusal);
        }
        state.aliasDepth = *depthValue;
    }
    if (auto* recorder = RecorderFor(context)) recorder->SyncThrough(plane.address, plane.bytes);
    StorageTexture::FlushPending(plane.address, plane.bytes);
    GuestMemory::FlushGpuWrites(plane.address, plane.bytes);
    if (!GuestMemory::Accessible(reinterpret_cast<const void*>(plane.address), plane.bytes) || !GuestMemory::Watched(plane.address, plane.bytes)) return refuse("native multisample depth import requires watched accessible guest memory");
    GuestMemory::MaterializeKnownZero(plane.address, plane.bytes);
    plane.generation = GuestMemory::CollectWritesUncached(plane.address, plane.bytes);
    if (plane.generation == 0u) return refuse("native multisample depth import requires tracked generations");
    if (state.aliasDepth) state.initialDepth = *state.aliasDepth;
    else if (const auto* reason = readDepthPlane(context, target, layout, state)) return refuse(reason);
    GuestMemory::CollectWritesUncached(plane.address, plane.bytes);
    if (!GuestMemory::UnchangedSinceAll(state.initial)) return refuse("guest writes raced native multisample depth import");
    return state;
}

DepthSamplingState prepareDepthSampling(const Context& context, const DepthTarget& target) {
    DepthSamplingState state;
    const auto refuse = [&](const char* reason) {
        state.refusal = reason;
        return state;
    };
    if (target.samples != 2u && target.samples != 4u && target.samples != 8u) return refuse("unsupported native depth sample count");
    if (uniformPlaneTarget(target)) return prepareUniformPlaneSampling(context, target, std::move(state));
    if (bareDepthTarget(target)) return prepareDepthPlaneSampling(context, target, std::move(state));
    const bool stencil = target.format == VK_FORMAT_D32_SFLOAT_S8_UINT;
    const bool stencilPlane = stencil && !target.htileStencil && target.htileDepthOnly;
    if (target.format != VK_FORMAT_D16_UNORM && target.format != VK_FORMAT_D32_SFLOAT && !stencil) return refuse("native multisample stencil or depth format import is not implemented");
    if (target.gcn && (target.firstSlice != 0u || target.lastSlice != 0u)) return refuse("PS4 native multisample depth arrays are not implemented");
    if (!target.gcn && (target.depthSwizzle != 24u || target.firstSlice != 0u || target.lastSlice != 0u)) return refuse("native multisample depth arrays or non-Z_X layout are not implemented");
    if (!target.gcn && (target.pipeBankXor & ~0xcf00u) != 0u) return refuse("unsupported native multisample depth XOR");
    if (target.address == 0u || (!target.gcn && (target.address & 65535u) != 0u)) return refuse("native multisample depth base is not aligned");
    if (stencil != (target.stencilAddress != 0u) || (!stencil && target.htileStencil)) return refuse("native multisample stencil import is not implemented");
    if (stencil && !stencilPlane && (!target.htileStencil || target.htileDepthOnly)) return refuse("native multisample stencil import requires HTILE stencil metadata");
    if (stencil && !target.gcn && (target.stencilAddress & 65535u) != 0u) return refuse("native multisample stencil base is not aligned");
    if (target.htileAddress == 0u || (target.htileAddress & 255u) != 0u || (target.htileVrsEncoding != 0u && (target.htileVrsEncoding != 1u || target.htileDepthOnly))) return refuse("native multisample depth initial import requires HTILE without VRS or with the two-bit VRS encoding");
    if (target.clearDepth != 0.0f && target.clearDepth != 1.0f) return refuse("native multisample depth initial clear value is not implemented");
    if (target.gcn) {
        if (target.format != VK_FORMAT_D32_SFLOAT_S8_UINT) return refuse("PS4 native multisample depth import is only implemented for D32 S8 targets with HTILE");
        const auto depthMode = GcnTileMode(target.gcnDepthTileIndex);
        const auto stencilMode = GcnTileMode(target.gcnStencilTileIndex);
        if (!IsGcnDepthTiled(depthMode) || !IsGcnDepthTiled(stencilMode)) return refuse("PS4 native multisample depth outside the 2D and PRT depth tile modes is not implemented");
        if (GcnDepthTileSplit(depthMode) != 64u << target.gcnDepthTileSplit || GcnDepthTileSplit(stencilMode) != 64u << target.gcnStencilTileSplit) return refuse("a PS4 depth or stencil tile mode index disagrees with its TILE_SPLIT");
        if (64u * 4u * target.samples > 16u * GcnDepthTileSplit(depthMode)) return refuse("a PS4 multisampled depth micro tile split into more than 16 slices is not implemented");
        const auto depthTiles = GcnTiling(depthMode, 4u, target.samples);
        const auto stencilTiles = GcnTiling(stencilMode, 1u, target.samples);
        if (depthTiles.blockWidth != stencilTiles.blockWidth || depthTiles.blockHeight != stencilTiles.blockHeight || depthTiles.bankMask != stencilTiles.bankMask) return refuse("PS4 native multisample depth and stencil planes in different macro tile modes are not implemented");
        if (target.extent.width % depthTiles.blockWidth != 0u) return refuse("PS4 native multisample depth pitch is not a whole number of macro tiles");
        if (GcnMultisampleTextureLayout(depthMode, 4u, target.samples, target.extent.width, target.extent.height).Bytes() != multisampledPlaneBytes(target, 4u) || GcnMultisampleTextureLayout(stencilMode, 1u, target.samples, target.extent.width, target.extent.height).Bytes() != multisampledPlaneBytes(target, 1u)) return refuse("PS4 native multisample depth slice size differs from its tile layout");
    }
    state.initial = {{target.address, static_cast<std::size_t>(multisampledPlaneBytes(target, target.format == VK_FORMAT_D16_UNORM ? 2u : 4u)), 0u}, {target.htileAddress, static_cast<std::size_t>(DepthHtileBytes(target)), 0u}};
    if (stencil) state.initial.push_back({target.stencilAddress, static_cast<std::size_t>(multisampledPlaneBytes(target, 1u)), 0u});
    for (const auto& range : state.initial) {
        if (range.address > std::numeric_limits<std::uint64_t>::max() - range.bytes) return refuse("native depth import range overflows");
        if (!GuestMemory::Accessible(reinterpret_cast<const void*>(range.address), range.bytes) || !GuestMemory::Watched(range.address, range.bytes)) return refuse("native multisample depth import requires watched accessible guest memory");
    }
    for (std::size_t first = 0u; first < state.initial.size(); ++first) {
        for (std::size_t second = first + 1u; second < state.initial.size(); ++second) {
            const auto& a = state.initial[first];
            const auto& b = state.initial[second];
            if (a.address + a.bytes > b.address && b.address + b.bytes > a.address) return refuse("native depth, stencil and HTILE initial ranges overlap");
        }
    }
    for (std::size_t index = 0u; index < state.initial.size(); ++index) {
        const auto& range = state.initial[index];
        const auto alias = MultisampleColorTargetOver(range.address, range.bytes);
        if (!alias) continue;
        std::optional<float> depthValue;
        std::optional<std::uint8_t> stencilValue;
        if (index == 0u) {
            depthValue = aliasedDepth(*alias, range, target.samples);
            if (const auto sole = soleDepthAlias(range, target.samples)) {
                reportAlias(*sole, range, "depth");
                state.depthAlias = sole;
                if (!depthValue) continue;
            }
        } else if (index == 2u && stencilPlane) stencilValue = aliasedStencil(*alias, range, target.samples);
        if (!depthValue && !stencilValue) {
            reportAlias(*alias, range, index == 2u ? "stencil plane" : index == 1u ? "HTILE" : "depth");
            if (index == 2u && stencilPlane) {
                state.unprovenStencil = alias;
                continue;
            }
            return refuse(index == 2u ? stencilAliasRefusal : depthAliasRefusal);
        }
        if (depthValue) state.aliasDepth = *depthValue;
        else {
            state.aliasStencil = *stencilValue;
            state.stencilAlias = *alias;
        }
    }
    const auto& htile = state.initial[1];
    for (auto& range : state.initial) {
        if (auto* recorder = RecorderFor(context)) recorder->SyncThrough(range.address, range.bytes);
        StorageTexture::FlushPending(range.address, range.bytes);
        GuestMemory::FlushGpuWrites(range.address, range.bytes);
        if (!GuestMemory::Accessible(reinterpret_cast<const void*>(range.address), range.bytes) || !GuestMemory::Watched(range.address, range.bytes)) return refuse("native multisample depth import requires watched accessible guest memory");
        GuestMemory::MaterializeKnownZero(range.address, range.bytes);
        range.generation = GuestMemory::CollectWritesUncached(range.address, range.bytes);
        if (range.generation == 0u) return refuse("native multisample depth import requires tracked generations");
    }
    std::vector<std::uint32_t> metadata(htile.bytes / sizeof(std::uint32_t));
    GuestMemory::Read(target.htileAddress, std::as_writable_bytes(std::span(metadata)), 256u);
    if (!target.htilePipeAligned && std::adjacent_find(metadata.begin(), metadata.end(), [](std::uint32_t first, std::uint32_t second) { return first != second; }) != metadata.end()) return refuse("native multisample depth HTILE that is not pipe-aligned holds more than one word");
    if (state.aliasDepth && state.depthAlias && !std::all_of(metadata.begin(), metadata.end(), [&](std::uint32_t word) { return htileProvesClear(word, target.htileDepthOnly, *state.aliasDepth); })) state.aliasDepth.reset();
    const float depthClear = state.aliasDepth.value_or(target.clearDepth);
    const bool rawDepth = target.htileDepthOnly && !target.gcn && !state.depthAlias && !state.aliasDepth && std::ranges::all_of(metadata, [](std::uint32_t word) { return (word & 15u) == 15u; });
    if (rawDepth) {
        if (target.format == VK_FORMAT_D16_UNORM || HostDepthFormat(context, target.format) != target.format) return refuse("native multisample depth import from expanded HTILE requires a D32 host image of the guest format");
        const MultisampleTextureLayout layout(TextureTileMode::kZ64KBX, 4u, target.samples, target.extent.width, target.extent.height, 1u, target.pipeBankXor);
        if (layout.Bytes() != state.initial.front().bytes) return refuse("native multisample depth plane layout differs from its guarded range");
        if (const auto* reason = readDepthPlane(context, target, layout, state)) return refuse(reason);
    }
    for (const auto word : metadata) {
        if (!rawDepth && !htileProvesClear(word, target.htileDepthOnly, depthClear)) return refuse("native multisample depth initial HTILE does not prove its clear value");
        if (stencil && !stencilPlane && !htileProvesStencilClear(word)) return refuse("native multisample stencil initial HTILE does not prove its clear value");
    }
    const bool readPlane = stencilPlane && !state.aliasStencil && !state.unprovenStencil;
    std::vector<std::byte> stencilBytes;
    if (readPlane) {
        stencilBytes.resize(state.initial[2].bytes);
        GuestMemory::Read(target.stencilAddress, std::span(stencilBytes));
        if (const auto hook = depthPublicationHook.load(std::memory_order_acquire)) hook(DepthPublicationStage::StencilPlaneRead);
    }
    for (const auto& range : state.initial) GuestMemory::CollectWritesUncached(range.address, range.bytes);
    std::vector<GuestMemory::UnchangedQuery> unchanged;
    for (std::size_t index = 0u; index < state.initial.size(); ++index) {
        if (!readPlane || index != 2u) unchanged.push_back(state.initial[index]);
    }
    if (!GuestMemory::UnchangedSinceAll(unchanged)) return refuse("guest writes raced native multisample depth import");
    if (readPlane) {
        auto& range = state.initial[2];
        range.generation = GuestMemory::CollectWritesUncached(range.address, range.bytes);
        if (range.generation == 0u) return refuse("native multisample depth import requires tracked generations");
        std::vector<std::byte> plane(range.bytes);
        GuestMemory::Read(target.stencilAddress, std::span(plane));
        if (plane != stencilBytes) return refuse("guest writes raced native multisample depth import");
        if (const auto* reason = importSeparateStencil(context, target, stencilBytes, state)) return refuse(reason);
    }
    if (state.aliasDepth) state.initialDepth = *state.aliasDepth;
    return state;
}

std::atomic<bool> depthPlaneClearEnabled{true};

enum DepthClearDecline : std::size_t { DeclineLayers, DeclineFormat, DeclineValue, DeclineColor, DeclinePending, DeclineCoverage, DeclineSize, DeclineCount };
static_assert(DeclineCount <= 8, "DepthClearStatistics::declined holds eight reasons");

struct DepthClearCounters {
    std::atomic<std::uint64_t> matched{0};
    std::atomic<std::uint64_t> taken{0};
    std::atomic<std::uint64_t> copiesSkipped{0};
    std::atomic<std::uint64_t> clears{0};
    std::atomic<std::uint64_t> bytesSkipped{0};
    std::array<std::atomic<std::uint64_t>, 8> declined{};
};

DepthClearCounters& depthClearCounters() {
    static DepthClearCounters counters;
    return counters;
}

struct DepthPlaneStoreCounters {
    std::atomic<std::uint64_t> stores{0};
    std::atomic<std::uint64_t> units{0};
    std::atomic<std::uint64_t> bytes{0};
};

DepthPlaneStoreCounters& depthPlaneStoreCounters() {
    static DepthPlaneStoreCounters counters;
    return counters;
}

bool anyUnit(const std::vector<bool>& units) {
    return std::find(units.begin(), units.end(), true) != units.end();
}

thread_local DepthPlaneOverwrite* currentOverwrite = nullptr;

std::optional<DepthPlaneOverwrite> decodeOverwrite(const StorageImageClear& clear) {
    auto& counters = depthClearCounters();
    ++counters.matched;
    const auto decline = [&](DepthClearDecline why) -> std::optional<DepthPlaneOverwrite> {
        ++counters.declined[why];
        return std::nullopt;
    };
    DepthPlaneOverwrite overwrite;
    overwrite.image = clear.image;
    try {
        overwrite.view = DecodeTextureResource(clear.image);
    } catch (...) {
        return decline(DeclineFormat);
    }
    const auto& view = overwrite.view;
    const bool oneLayer = view.dimension == TextureDimension::k2D || (view.dimension == TextureDimension::k2DArray && view.baseArray == 0 && view.depthOrLastArray == 0);
    if (!oneLayer || view.baseLevel != 0) return decline(DeclineLayers);
    VkFormat format = VK_FORMAT_UNDEFINED;
    try {
        format = ResolveTextureFormat(view.format);
    } catch (...) {
        return decline(DeclineFormat);
    }
    enum class Kind { Unorm16, Uint16, Float32, Uint32 };
    Kind kind;
    switch (format) {
        case VK_FORMAT_R16_UNORM: kind = Kind::Unorm16; break;
        case VK_FORMAT_R16_UINT: kind = Kind::Uint16; break;
        case VK_FORMAT_R32_SFLOAT: kind = Kind::Float32; break;
        case VK_FORMAT_R32_UINT:
        case VK_FORMAT_R32_SINT: kind = Kind::Uint32; break;
        default: return decline(DeclineFormat);
    }
    const std::uint64_t base = clear.color[0] | (static_cast<std::uint64_t>(clear.color[1] & 0xffffu) << 32u);
    const std::uint64_t stride = (clear.color[1] >> 16u) & 0x3fffu;
    const std::uint64_t extent = stride == 0 ? clear.color[2] : static_cast<std::uint64_t>(clear.color[2]) * stride;
    if (base == 0 || (base & 3u) != 0u || extent < 16u || !GuestMemory::Accessible(reinterpret_cast<const void*>(base), 16)) return decline(DeclineColor);
    if (const auto* recorder = Recorder::Active(); recorder != nullptr && recorder->PendingWriteOverlaps(base, 16)) return decline(DeclinePending);
    const std::pair<std::uint64_t, std::uint64_t> colorRange{base, base + 16u};
    if (StorageTexture::AnyPendingOverlaps(std::span(&colorRange, 1))) return decline(DeclinePending);
    std::uint32_t c0 = 0;
    try {
        GuestMemory::Read(base, std::as_writable_bytes(std::span(&c0, 1)), 4);
    } catch (...) {
        return decline(DeclineColor);
    }
    switch (kind) {
        case Kind::Unorm16:
            if (c0 == 0u || c0 == 0x80000000u) overwrite.raw = 0u;
            else if (c0 == 0x3f800000u) overwrite.raw = 0xffffu;
            else return decline(DeclineValue);
            overwrite.bits = 16u;
            overwrite.depth = static_cast<float>(overwrite.raw) / 65535.0f;
            break;
        case Kind::Uint16:
            if (c0 != 0u && c0 != 0xffffu) return decline(DeclineValue);
            overwrite.raw = c0;
            overwrite.bits = 16u;
            overwrite.depth = static_cast<float>(overwrite.raw) / 65535.0f;
            break;
        case Kind::Float32:
        case Kind::Uint32: {
            const auto depth = std::bit_cast<float>(c0);
            if (c0 != 0u && !(std::isnormal(depth) && depth > 0.0f && depth <= 1.0f)) return decline(DeclineValue);
            overwrite.raw = c0;
            overwrite.bits = 32u;
            overwrite.depth = depth;
            break;
        }
    }
    overwrite.colorAddress = base;
    overwrite.colorBits = c0;
    overwrite.width = clear.width;
    overwrite.height = clear.height;
    return overwrite;
}

std::shared_ptr<OwnedImage> MakeProbeImage(const Context& context, VkFormat format, VkExtent3D extent, std::uint32_t samples, VkImageUsageFlags usage, VkImageCreateFlags flags = 0) {
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.flags = flags;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = extent;
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = static_cast<VkSampleCountFlagBits>(samples);
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = usage;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    auto owned = std::make_shared<OwnedImage>(context, VK_NULL_HANDLE, VK_NULL_HANDLE);
    VkImage image = VK_NULL_HANDLE;
    Check(context.Function<PFN_vkCreateImage>("vkCreateImage")(context.device, &info, nullptr, &image), "vkCreateImage depth copy probe");
    owned->image = image;
    owned->Allocate(context, info, "vkAllocateMemory depth copy probe");
    Check(context.Function<PFN_vkBindImageMemory>("vkBindImageMemory")(context.device, image, owned->allocation.Memory(), owned->allocation.Offset()), "vkBindImageMemory depth copy probe");
    return owned;
}

bool ProbeStencilShadowCopy(const Context& context, VkFormat format, std::uint32_t samples) {
    if (context.detiler == nullptr) return false;
    if (auto* recorder = RecorderFor(context)) recorder->Sync();
    bool works = true;
    VkImageView view = VK_NULL_HANDLE;
    VkImageView sourceView = VK_NULL_HANDLE;
    VkRenderPass patternPass = VK_NULL_HANDLE;
    VkFramebuffer patternFb = VK_NULL_HANDLE;
    std::shared_ptr<OwnedImage> source;
    std::shared_ptr<OwnedImage> shadow;
    try {
        constexpr VkExtent3D extent{129u, 67u, 1u};
        source = MakeProbeImage(context, format, extent, samples, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
            SampleLocationsCompatibleDepth(context, format, samples) ? VK_IMAGE_CREATE_SAMPLE_LOCATIONS_COMPATIBLE_DEPTH_BIT_EXT : 0);
        shadow = MakeProbeImage(context, format, extent, samples, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | (HasStencil(format) ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : 0u));
        CommandBatch batch(context);
        const auto commands = batch.Handle();
        const VkImageSubresourceRange aspects{VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT, 0, 1, 0, 1};
        const auto barrier = context.Resolved(&DeviceFunctions::cmdPipelineBarrier, "vkCmdPipelineBarrier");
        std::array<VkImageMemoryBarrier, 2> toGeneral{};
        for (std::size_t index = 0; index < toGeneral.size(); ++index) {
            auto& entry = toGeneral[index];
            entry.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            entry.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            entry.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            entry.newLayout = VK_IMAGE_LAYOUT_GENERAL;
            entry.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            entry.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            entry.image = index == 0 ? source->image : shadow->image;
            entry.subresourceRange = aspects;
        }
        barrier(commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, static_cast<std::uint32_t>(toGeneral.size()), toGeneral.data());
        const VkClearDepthStencilValue clear{0.25f, 0xa5u};
        const VkImageSubresourceRange depthOnly{VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
        context.Function<PFN_vkCmdClearDepthStencilImage>("vkCmdClearDepthStencilImage")(commands, source->image, VK_IMAGE_LAYOUT_GENERAL, &clear, 1, &depthOnly);
        context.Function<PFN_vkCmdClearDepthStencilImage>("vkCmdClearDepthStencilImage")(commands, shadow->image, VK_IMAGE_LAYOUT_GENERAL, &clear, 1, &aspects);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkImageViewCreateInfo sourceViewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        sourceViewInfo.image = source->image;
        sourceViewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        sourceViewInfo.format = format;
        sourceViewInfo.subresourceRange = aspects;
        Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &sourceViewInfo, nullptr, &sourceView), "vkCreateImageView stencil shadow probe attachment");
        const VkAttachmentDescription attachment{0u, format, static_cast<VkSampleCountFlagBits>(samples), VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_STORE, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL};
        const VkAttachmentReference reference{0u, VK_IMAGE_LAYOUT_GENERAL};
        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.pDepthStencilAttachment = &reference;
        VkRenderPassCreateInfo passInfo{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        passInfo.attachmentCount = 1u;
        passInfo.pAttachments = &attachment;
        passInfo.subpassCount = 1u;
        passInfo.pSubpasses = &subpass;
        Check(context.Function<PFN_vkCreateRenderPass>("vkCreateRenderPass")(context.device, &passInfo, nullptr, &patternPass), "vkCreateRenderPass stencil shadow probe");
        VkFramebufferCreateInfo fbInfo{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fbInfo.renderPass = patternPass;
        fbInfo.attachmentCount = 1u;
        fbInfo.pAttachments = &sourceView;
        fbInfo.width = extent.width;
        fbInfo.height = extent.height;
        fbInfo.layers = 1u;
        Check(context.Function<PFN_vkCreateFramebuffer>("vkCreateFramebuffer")(context.device, &fbInfo, nullptr, &patternFb), "vkCreateFramebuffer stencil shadow probe");
        const auto attachmentAccess = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, attachmentAccess);
        VkClearValue passClear{};
        VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        begin.renderPass = patternPass;
        begin.framebuffer = patternFb;
        begin.renderArea = {{0, 0}, {extent.width, extent.height}};
        begin.clearValueCount = 1u;
        begin.pClearValues = &passClear;
        context.Function<PFN_vkCmdBeginRenderPass>("vkCmdBeginRenderPass")(commands, &begin, VK_SUBPASS_CONTENTS_INLINE);
        constexpr std::uint32_t tile = 16u;
        for (std::uint32_t cy = 0; cy * tile < extent.height; ++cy) {
            for (std::uint32_t cx = 0; cx * tile < extent.width; ++cx) {
                VkClearAttachment pattern{};
                pattern.aspectMask = VK_IMAGE_ASPECT_STENCIL_BIT;
                pattern.clearValue.depthStencil.stencil = (cx * 37u + cy * 53u + 0x5au) & 0xffu;
                const VkClearRect rect{{{static_cast<std::int32_t>(cx * tile), static_cast<std::int32_t>(cy * tile)}, {std::min(tile, extent.width - cx * tile), std::min(tile, extent.height - cy * tile)}}, 0u, 1u};
                context.Function<PFN_vkCmdClearAttachments>("vkCmdClearAttachments")(commands, 1u, &pattern, 1u, &rect);
            }
        }
        context.Function<PFN_vkCmdEndRenderPass>("vkCmdEndRenderPass")(commands);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        VkImageCopy region{};
        region.srcSubresource = {aspects.aspectMask, 0, 0, 1};
        region.dstSubresource = region.srcSubresource;
        region.extent = extent;
        context.Function<PFN_vkCmdCopyImage>("vkCmdCopyImage")(commands, source->image, VK_IMAGE_LAYOUT_GENERAL, shadow->image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
        VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        viewInfo.image = shadow->image;
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        viewInfo.format = format;
        viewInfo.subresourceRange = {VK_IMAGE_ASPECT_STENCIL_BIT, 0, 1, 0, 1};
        Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &viewInfo, nullptr, &view), "vkCreateImageView stencil shadow probe");
        const std::uint32_t elements = extent.width * extent.height * samples;
        const auto bytes = (static_cast<std::size_t>(elements) + 3u) & ~std::size_t{3u};
        Buffer linear(context, bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
        context.detiler->DispatchMultisampleReadback(commands, VK_FORMAT_R8_UINT, linear.Handle(), 0u, bytes, view, extent.width, extent.height, 1u, samples, 0u, elements);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
        linear.Invalidate();
        works = true;
        for (std::uint32_t element = 0; element < elements && works; ++element) {
            const auto pixel = element / samples;
            const auto x = pixel % extent.width;
            const auto y = (pixel / extent.width) % extent.height;
            works = linear.Bytes()[element] == static_cast<std::byte>(((x / tile) * 37u + (y / tile) * 53u + 0x5au) & 0xffu);
        }
    } catch (...) {
        works = false;
    }
    if (view != VK_NULL_HANDLE) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, view, nullptr);
    if (sourceView != VK_NULL_HANDLE) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, sourceView, nullptr);
    if (patternFb != VK_NULL_HANDLE) context.Function<PFN_vkDestroyFramebuffer>("vkDestroyFramebuffer")(context.device, patternFb, nullptr);
    if (patternPass != VK_NULL_HANDLE) context.Function<PFN_vkDestroyRenderPass>("vkDestroyRenderPass")(context.device, patternPass, nullptr);
    return works;
}

bool StencilShadowCopyWorks(const Context& context, VkFormat format, std::uint32_t samples) {
    const std::pair key{format, samples};
    const auto cached = std::find_if(context.stencilShadowCopyProbes.begin(), context.stencilShadowCopyProbes.end(), [&](const auto& entry) { return entry.first == key; });
    if (cached != context.stencilShadowCopyProbes.end()) return cached->second;
    const bool works = ProbeStencilShadowCopy(context, format, samples);
    context.stencilShadowCopyProbes.emplace_back(key, works);
    return works;
}

struct SampledHtileClears {
    std::uint64_t depth = 0;
    std::uint64_t stencil = 0;

    bool operator==(const SampledHtileClears&) const = default;
};

class DepthSurface;
std::pair<std::uint64_t, std::uint64_t> staleStencilRange(const DepthSurface& surface);
void noteStalePlane(std::uint64_t begin, std::uint64_t end);
bool sameDepthPlaneLayout(const DepthTarget& a, const DepthTarget& b);
void retireStencil(DepthSurface& surface);
bool stencilMirrorable(const DepthTarget& target);
GuestTextureResource mirrorResource(const DepthTarget& target);
bool readsPlaneLayout(const DepthSurface& surface, const GuestTextureResource& resource, std::uint32_t layer, VkImageAspectFlagBits aspect);
std::uint64_t nextPlaneSerial();
void noteDepthProducer();

float quantizeDepth(VkFormat format, VkFormat hostFormat, float depth) {
    if (format != VK_FORMAT_D16_UNORM_S8_UINT || hostFormat == format) return depth;
    return std::rint(std::clamp(depth, 0.0f, 1.0f) * 65535.0f) * (1.0f / 65535.0f);
}

class DepthSurface {
public:
    DepthSurface(const Context& context, const DepthTarget& target, DepthSamplingState sampling = {}, std::uint32_t arrayLayers = 1, std::shared_ptr<OwnedImage> array = {}, std::uint32_t layer = 0) : context(context), target(target), hostFormat(HostDepthFormat(context, target.format)), layer(layer), sampling(std::move(sampling)) {
        samplingObservations.resize(this->sampling.initial.size());
        VkFormatProperties properties{};
        context.formatProperties(context.physical, hostFormat, &properties);
        Require((properties.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) != 0, "depth/stencil format " + std::to_string(hostFormat) + " cannot be an attachment on this device");
        Require(target.samples != 1u || (properties.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) != 0, "depth/stencil format " + std::to_string(hostFormat) + " cannot be sampled on this device");
        Require(target.extent.width <= context.limits.maxFramebufferWidth && target.extent.height <= context.limits.maxFramebufferHeight, "depth target exceeds framebuffer limits");
        const VkImageAspectFlags aspects = VK_IMAGE_ASPECT_DEPTH_BIT | (target.stencilAddress != 0 ? VK_IMAGE_ASPECT_STENCIL_BIT : 0u);
        Require(layer < arrayLayers && (arrayLayers == 1u || target.samples == 1u), "a depth surface layer is outside its single-sample array image");
        const VkImageAspectFlags imageAspects = aspects | (HasStencil(hostFormat) ? VK_IMAGE_ASPECT_STENCIL_BIT : 0u);
        try {
            VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            if (SampleLocationsCompatibleDepth(context, hostFormat, target.samples)) info.flags = VK_IMAGE_CREATE_SAMPLE_LOCATIONS_COMPATIBLE_DEPTH_BIT_EXT;
            info.imageType = VK_IMAGE_TYPE_2D;
            info.format = hostFormat;
            info.extent = {target.extent.width, target.extent.height, 1};
            hostExtent = target.extent;
            if (array == nullptr && arrayLayers == 1u && EligibleForRenderScale(target.extent.width, target.extent.height, 1u, target.samples, 1u, false) &&
                (properties.optimalTilingFeatures & (VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT)) == (VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT)) {
                hostScaled = true;
                hostExtent = ScaleExtent(target.extent, RenderScale());
                info.extent = {hostExtent.width, hostExtent.height, 1};
            }
            info.mipLevels = 1;
            info.arrayLayers = arrayLayers;
            info.samples = static_cast<VkSampleCountFlagBits>(target.samples);
            info.tiling = VK_IMAGE_TILING_OPTIMAL;
            info.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
            sampleable = target.samples == 1;
            if (target.samples != 1) {
                Require(context.imageFormatProperties != nullptr, "native multisample depth requires image format queries");
                VkImageFormatProperties shadowProperties{};
                VkImageFormatProperties directProperties{};
                const auto sampledUsage = sampleShadowUsage();
                const auto shadowResult = context.imageFormatProperties(context.physical, hostFormat, info.imageType, info.tiling, sampledUsage, 0, &shadowProperties);
                if (shadowResult != VK_ERROR_FORMAT_NOT_SUPPORTED) Check(shadowResult, "vkGetPhysicalDeviceImageFormatProperties sampled depth shadow");
                const auto directResult = context.imageFormatProperties(context.physical, hostFormat, info.imageType, info.tiling, info.usage | VK_IMAGE_USAGE_SAMPLED_BIT, info.flags, &directProperties);
                if (directResult != VK_ERROR_FORMAT_NOT_SUPPORTED) Check(directResult, "vkGetPhysicalDeviceImageFormatProperties sampled depth attachment");
                const auto supports = [&](VkResult result, const VkImageFormatProperties& supported) {
                    return (properties.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) != 0 && result == VK_SUCCESS && (supported.sampleCounts & info.samples) != 0 && supported.maxMipLevels >= 1u && supported.maxArrayLayers >= 1u && supported.maxExtent.depth >= 1u && info.extent.width <= supported.maxExtent.width && info.extent.height <= supported.maxExtent.height;
                };
                useSampleShadow = supports(shadowResult, shadowProperties);
                const bool directSampleable = supports(directResult, directProperties);
                if (useSampleShadow && directSampleable && HasStencil(hostFormat)) useSampleShadow = StencilShadowCopyWorks(context, hostFormat, info.samples);
                sampleable = useSampleShadow || directSampleable;
                if (!useSampleShadow && directSampleable) {
                    info.usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
                    directSampled = true;
                }
            }
            if (target.samples == 1 && sampleable) info.usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
            info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            if (target.samples != 1) {
                VkImageFormatProperties attachment{};
                const auto result = context.imageFormatProperties(context.physical, hostFormat, info.imageType, info.tiling, info.usage, info.flags, &attachment);
                Require(result == VK_SUCCESS && (attachment.sampleCounts & info.samples) != 0u, "depth/stencil format " + std::to_string(hostFormat) + " cannot hold " + std::to_string(target.samples) + " samples on this device");
            }
            if (array != nullptr) {
                image = array->image;
                owned = std::move(array);
            } else {
                Check(context.Function<PFN_vkCreateImage>("vkCreateImage")(context.device, &info, nullptr, &image), "vkCreateImage depth");
                VkMemoryRequirements requirements{};
                context.Function<PFN_vkGetImageMemoryRequirements>("vkGetImageMemoryRequirements")(context.device, image, &requirements);
                VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
                allocation.allocationSize = requirements.size;
                allocation.memoryTypeIndex = context.MemoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
                memory = AllocateImageMemory(context, allocation, requirements.memoryTypeBits, "vkAllocateMemory depth target");
                Check(context.Function<PFN_vkBindImageMemory>("vkBindImageMemory")(context.device, image, memory, 0), "vkBindImageMemory depth");
                if (target.samples != 1u || arrayLayers != 1u) owned = std::make_shared<OwnedImage>(this->context, image, memory);
            }
            VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            viewInfo.image = image;
            viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
            viewInfo.format = hostFormat;
            viewInfo.subresourceRange = {aspects, 0, 1, layer, 1};
            Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &viewInfo, nullptr, &view), "vkCreateImageView depth");
            if (target.samples != 1u && sampleable && this->sampling.refusal.empty()) CheckCurrent();
            auto* recorder = RecorderFor(context);
            if (recorder != nullptr && owned != nullptr) recorder->Keep(owned);
            std::unique_ptr<CommandBatch> batch;
            if (recorder == nullptr) batch = std::make_unique<CommandBatch>(context);
            const auto commands = recorder != nullptr ? recorder->Commands() : batch->Handle();
            VkImageMemoryBarrier toGeneral{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            toGeneral.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            toGeneral.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            toGeneral.newLayout = VK_IMAGE_LAYOUT_GENERAL;
            toGeneral.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toGeneral.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toGeneral.image = image;
            toGeneral.subresourceRange = {imageAspects, 0, 1, layer, 1};
            const auto barrier = context.Resolved(&DeviceFunctions::cmdPipelineBarrier, "vkCmdPipelineBarrier");
            barrier(commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toGeneral);
            const VkClearDepthStencilValue clear{quantizeDepth(target.format, hostFormat, this->sampling.initialDepth.value_or(target.clearDepth)), this->sampling.initialStencil.value_or(this->sampling.aliasStencil.value_or(target.clearStencil))};
            const VkImageSubresourceRange clearRange{aspects, 0, 1, layer, 1};
            context.Function<PFN_vkCmdClearDepthStencilImage>("vkCmdClearDepthStencilImage")(commands, image, VK_IMAGE_LAYOUT_GENERAL, &clear, 1, &clearRange);
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
            std::vector<std::shared_ptr<void>> imported;
            if (this->sampling.importedSamples != nullptr) importSamples(commands, recorder, imported);
            if (this->sampling.importedStencil != nullptr) importStencil(commands, recorder, imported);
            if (batch) batch->SubmitAndWait();
            else {
                Recorder::CountBarriers(Recorder::CommandClass::Draw, 2);
                for (auto& object : imported) recorder->Keep(std::move(object));
            }
        } catch (...) {
            release();
            throw;
        }
        if (this->sampling.overwriteStencil) pendingOverwriteProofs().fetch_add(1u, std::memory_order_acq_rel);
    }

    ~DepthSurface() {
        if (sampling.overwriteStencil) pendingOverwriteProofs().fetch_sub(1u, std::memory_order_acq_rel);
        release();
    }
    DepthSurface(const DepthSurface&) = delete;
    DepthSurface& operator=(const DepthSurface&) = delete;

    std::vector<GuestMemory::UnchangedQuery> mappedParts(const GuestMemory::UnchangedQuery& plane) const {
        std::shared_lock lock(depthGuardMutex());
        for (const auto& range : depthGuards()) {
            if (range.active == active && range.address == plane.address && range.bytes == plane.bytes) return range.live;
        }
        return {plane};
    }

    std::uint64_t collectMappedWrites(const GuestMemory::UnchangedQuery& plane) const {
        const auto parts = mappedParts(plane);
        if (parts.empty()) return GuestMemory::TrackerGeneration();
        std::uint64_t generation = 0u;
        for (const auto& part : parts) {
            const auto collected = GuestMemory::CollectWritesUncached(part.address, part.bytes);
            if (collected == 0u) return 0u;
            generation = std::max(generation, collected);
        }
        return generation;
    }

    bool unchangedMapped(const GuestMemory::UnchangedQuery& plane, std::uint64_t generation) const {
        for (const auto& part : mappedParts(plane)) {
            if (!GuestMemory::UnchangedSince(part.address, part.bytes, generation)) return false;
        }
        return true;
    }

    bool unchangedCollectedMapped(const GuestMemory::UnchangedQuery& plane, std::uint64_t generation) const {
        for (const auto& part : mappedParts(plane)) {
            if (!GuestMemory::UnchangedSinceCollected(part.address, part.bytes, generation)) return false;
        }
        return true;
    }

    bool storesUnchangedMapped(const GuestMemory::UnchangedQuery& plane, std::uint64_t generation) const {
        for (const auto& part : mappedParts(plane)) {
            if (!GuestMemory::StoreUnchangedSince(part.address, part.bytes, generation)) return false;
        }
        return true;
    }

    bool storesUnchangedAllMapped(std::span<const GuestMemory::UnchangedQuery> planes) const {
        for (const auto& plane : planes) {
            if (!storesUnchangedMapped(plane, plane.generation)) return false;
        }
        return true;
    }

    const GuestMemory::UnchangedQuery* SeparateStencilPlane() const {
        return samplingActive && target.stencilAddress != 0u && !target.htileStencil && target.htileDepthOnly && sampling.initial.size() > 2u ? &sampling.initial[2] : nullptr;
    }

    void CheckCurrent() {
        if (target.samples == 1u) return;
        ProveOverwrite();
        const auto clearLease = clearGeneration == 0u && stencilClearGeneration == 0u ? GuestAllocations::Lease{} : GuestAllocations::GuestAllocationsAcquireAll_nid_postfix();
        Require(active->load(std::memory_order_acquire), "the native multisample depth owner was released");
        Require(sampling.refusal.empty(), sampling.refusal);
        Require(!clearPending, "native multisample depth clear has not been recorded");
        const auto* recorder = RecorderFor(context);
        if (recorder != nullptr && clearGeneration != 0u && clearPattern.has_value() && clearFillNote == 0u) clearFillNote = fillNoteAfter(*recorder, sampling.initial[1], clearFillFloor, *clearPattern);
        if (recorder != nullptr && stencilClearGeneration != 0u && stencilFillNote == 0u) stencilFillNote = fillNoteAfter(*recorder, sampling.initial[2], stencilFillFloor, *stencilClearValue * 0x01010101u);
        if (!publication.empty()) {
            if (auto* pending = RecorderFor(context)) {
                if (clearFillNote != 0u) pending->SyncThrough(sampling.initial[1].address, sampling.initial[1].bytes);
                if (stencilFillNote != 0u) pending->SyncThrough(sampling.initial[2].address, sampling.initial[2].bytes);
            }
        }
        const auto newestHtileNote = recorder != nullptr && sampling.initial.size() > 1u ? recorder->NewestStoreNote(sampling.initial[1].address, sampling.initial[1].bytes) : 0u;
        const bool queuedFill = clearPattern.has_value() && clearFillNote != 0u && newestHtileNote == clearFillNote;
        const auto newestStencilNote = recorder != nullptr && sampling.initial.size() > 2u ? recorder->NewestStoreNote(sampling.initial[2].address, sampling.initial[2].bytes) : 0u;
        const bool queuedStencilFill = stencilClearValue.has_value() && stencilFillNote != 0u && newestStencilNote == stencilFillNote;
        const bool separatePlane = target.stencilAddress != 0u && !target.htileStencil && target.htileDepthOnly && sampling.initial.size() > 2u;
        bool stencilPlaneAliased = false;
        for (std::size_t index = 0u; index < sampling.initial.size(); ++index) {
            const auto& range = sampling.initial[index];
            for (const auto& part : mappedParts(range)) Require(GuestMemory::Accessible(reinterpret_cast<const void*>(part.address), part.bytes) && GuestMemory::Watched(part.address, part.bytes), "native multisample depth requires watched accessible guest memory");
            if (recorder != nullptr && !(index == 1u && queuedFill) && !(index == 2u && queuedStencilFill) && recorder->PendingWriteOverlaps(range.address, range.bytes)) {
                Require(!recorder->PendingStoreOverlaps(range.address, range.bytes), "external GPU writes over native multisample depth are not implemented");
                const auto settled = GuestMemory::TrackerGeneration();
                RecorderFor(context)->SyncThrough(range.address, range.bytes);
                Require(!GuestMemory::WrittenSince(range.address, range.bytes, settled), "external GPU writes over native multisample depth are not implemented");
            }
            const auto parts = mappedParts(range);
            if (parts.size() == 1u && parts.front().address == range.address && parts.front().bytes == range.bytes) GuestMemory::CollectWritesForGpuUse(range, samplingObservations[index]);
            else static_cast<void>(collectMappedWrites(range));
            const auto alias = MultisampleColorTargetOver(range.address, range.bytes);
            if (!alias || (index == 2u && sampling.unprovenStencil && stencilClearGeneration == 0u)) continue;
            if (index == 0u && sampling.depthAlias && sameDepthAlias(*sampling.depthAlias, range)) continue;
            const bool uniform = uniformPlaneTarget(target);
            std::optional<float> depthValue;
            std::optional<std::uint8_t> stencilValue;
            if (index == 0u) depthValue = aliasedDepth(*alias, range, target.samples);
            else if (index == 2u && separatePlane) stencilValue = aliasedStencil(*alias, range, target.samples);
            bool kept = false;
            if (depthValue) kept = !sampling.importedPerSample && std::bit_cast<std::uint32_t>(*depthValue) == std::bit_cast<std::uint32_t>(sampling.initialDepth.value_or(target.clearDepth));
            else if (stencilValue) kept = stencilClearGeneration != 0u ? *stencilValue == *stencilClearValue : *stencilValue == sampling.aliasStencil;
            const bool stencilRange = index == 2u || (index == 1u && uniform);
            if (!kept) reportAlias(*alias, range, stencilRange ? "stencil plane" : index == 1u ? "HTILE" : "depth");
            Require(kept, stencilRange ? stencilAliasRefusal : depthAliasRefusal);
            if (index == 2u && stencilClearGeneration != 0u) sampling.stencilAlias = *alias;
            if (stencilValue) stencilPlaneAliased = true;
        }
        if (stencilClearGeneration != 0u) {
            auto& plane = sampling.initial[2];
            const bool gpuFill = stencilFillNote != 0u && (queuedStencilFill || newestStencilNote == 0u);
            Require(unchangedCollectedMapped(plane, stencilClearGeneration), "CPU writes raced native multisample stencil plane fill");
            if (stencilPlaneAliased) sampling.aliasStencil = *stencilClearValue;
            else Require(gpuFill || stencilStored || GuestMemory::StoredAllSince_nid_no_patch(plane.address, plane.bytes, stencilClearGeneration), "native multisample stencil plane fill has no complete tracked store");
            if (!queuedStencilFill && !stencilPlaneAliased) {
                Require(GuestMemory::Accessible(reinterpret_cast<const void*>(plane.address), plane.bytes), "native multisample stencil plane fill over memory the guest released is not implemented");
                const auto* bytes = reinterpret_cast<const std::uint8_t*>(plane.address);
                Require(std::all_of(bytes, bytes + plane.bytes, [&](std::uint8_t value) { return value == *stencilClearValue; }), "native multisample stencil plane does not hold its fill value");
            }
            const auto generation = collectMappedWrites(plane);
            Require(unchangedCollectedMapped(plane, stencilClearGeneration), "CPU writes raced native multisample stencil plane fill");
            stencilFill = *stencilClearValue;
            RecordClear(VK_IMAGE_ASPECT_STENCIL_BIT);
            plane.generation = generation;
            RebasePublication(2u);
            stencilClearGeneration = 0u;
            sampling.unprovenStencil.reset();
        }
        if (clearGeneration != 0u) {
            const auto& metadata = sampling.initial[1];
            const bool gpuFill = clearPattern.has_value() && clearFillNote != 0u && (queuedFill || newestHtileNote == 0u);
            for (std::size_t index = 0u; index < sampling.initial.size(); ++index) {
                const auto& plane = sampling.initial[index];
                if (index == 1u) continue;
                static_cast<void>(collectMappedWrites(plane));
                Require(storesUnchangedMapped(plane, clearedPlane(index) ? clearPlaneGeneration[index] : plane.generation), "guest writes over native multisample depth are not implemented");
            }
            Require(GuestMemory::UnchangedSinceCollected(metadata.address, metadata.bytes, clearGeneration), "CPU writes raced native multisample depth clear");
            Require(gpuFill || clearStored || GuestMemory::StoredAllSince_nid_no_patch(metadata.address, metadata.bytes, clearGeneration), "native multisample depth clear has no complete tracked HTILE store");
            Require(clearDepth == 0.0f || clearDepth == 1.0f, "native multisample depth clear value is not implemented");
            auto current = sampling.initial;
            current[1].generation = GuestMemory::CollectWritesUncached(metadata.address, metadata.bytes);
            for (std::size_t index = 0u; index < current.size(); ++index) {
                if (clearedPlane(index)) current[index].generation = collectMappedWrites(current[index]);
            }
            std::vector<std::uint32_t> words(queuedFill ? 1u : metadata.bytes / sizeof(std::uint32_t), queuedFill ? *clearPattern : 0u);
            Require(queuedFill || GuestMemory::Accessible(reinterpret_cast<const void*>(metadata.address), metadata.bytes), "native multisample depth clear over HTILE the guest released is not implemented");
            if (!queuedFill) std::memcpy(words.data(), reinterpret_cast<const void*>(metadata.address), metadata.bytes);
            for (const auto word : words) {
                Require(htileProvesClear(word, target.htileDepthOnly, clearDepth), "native multisample depth completed HTILE does not prove its clear value");
                Require((clearAspects & VK_IMAGE_ASPECT_STENCIL_BIT) == 0u || htileProvesStencilClear(word), "native multisample stencil completed HTILE does not prove its clear value");
            }
            for (std::size_t index = 0u; index < current.size(); ++index) {
                if (index == 1u) static_cast<void>(GuestMemory::CollectWritesUncached(current[index].address, current[index].bytes));
                else static_cast<void>(collectMappedWrites(current[index]));
            }
            bool clearUnchanged = true;
            for (std::size_t index = 0u; index < current.size(); ++index) {
                const auto generation = index != 1u && clearedPlane(index) ? clearPlaneGeneration[index] : current[index].generation;
                clearUnchanged = clearUnchanged && (index == 1u ? GuestMemory::UnchangedSince(current[index].address, current[index].bytes, generation) : storesUnchangedMapped(current[index], generation));
            }
            Require(clearUnchanged, "guest writes raced native multisample depth clear");
            Require(GuestMemory::UnchangedSinceCollected(metadata.address, metadata.bytes, clearGeneration), "CPU writes raced native multisample depth clear");
            RecordClear(clearAspects);
            sampling.initial = current;
            RebasePublication(1u);
            for (std::size_t index = 0u; index < current.size(); ++index) {
                if (clearedPlane(index)) RebasePublication(index);
            }
            clearGeneration = 0u;
            clearAspects = 0u;
            clearPlaneGeneration = {};
            pendingClear = 0u;
        }
        Require(storesUnchangedAllMapped(sampling.initial), "guest writes over native multisample depth are not implemented");
    }

    void CheckResource(const GuestTextureResource& resource) const {
        if (target.samples == 1u) return;
        const auto require = [&](bool condition, const char* reason) {
            if (!condition) Require(false, std::string(reason) + DescribeRead(resource));
        };
        const bool stencil = target.stencilAddress != 0u && resource.baseAddress == target.stencilAddress;
        const bool identity = stencil ? resource.format == 5u : resource.baseAddress == target.address && resource.format == (target.format == VK_FORMAT_D16_UNORM ? 7u : 22u);
        if (target.gcn) {
            require(identity && resource.samples == target.samples && resource.width <= target.extent.width && resource.height <= target.extent.height && resource.gcnPitch == target.extent.width, "native multisample depth sampled identity or format mismatch");
            require(resource.dimension == TextureDimension::k2DMsaa && resource.tileMode == GcnTileMode(stencil ? target.gcnStencilTileIndex : target.gcnDepthTileIndex) && resource.depthOrLastArray == 0u && resource.baseArray == 0u && resource.baseLevel == 0u && resource.mipCount == 1u && resource.minLod == 0u, "native multisample depth sampled array, mip or layout is not implemented");
            const auto tiles = GcnTiling(resource.tileMode, stencil ? 1u : 4u, target.samples);
            const auto macroRows = [&](std::uint32_t height) { return (height + tiles.blockHeight - 1u) / tiles.blockHeight; };
            require(tiles.splitSlices == 1u || macroRows(resource.height) == macroRows(target.extent.height), "sampling a PS4 multisampled depth plane through a T# whose split slices lie at another stride than its target's is not implemented");
            return;
        }
        require(identity && resource.width == target.extent.width && resource.height == target.extent.height && resource.samples == target.samples, "native multisample depth sampled identity or format mismatch");
        require(resource.dimension == TextureDimension::k2DMsaa && resource.tileMode == TextureTileMode::kZ64KBX && resource.depthOrLastArray == 0u && resource.baseArray == 0u && resource.baseLevel == 0u && resource.lastLevel == 0u && resource.mipCount == 1u && resource.allocatedMipCount == 1u && resource.minLod == 0u, "native multisample depth sampled array, mip or layout is not implemented");
        if (uniformPlaneTarget(target) || bareDepthTarget(target)) {
            require(resource.pipeBankXor == target.pipeBankXor && resource.dccAddress == 0u && !resource.dccAlphaOnMsb, "native multisample depth sampled metadata or XOR mismatch");
            return;
        }
        const bool htile = resource.dccAddress == target.htileAddress && resource.dccPipeAligned == target.htilePipeAligned;
        const bool bare = resource.dccAddress == 0u && !resource.dccPipeAligned;
        if (stencil) {
            require(resource.pipeBankXor == target.pipeBankXor && bare && !resource.dccAlphaOnMsb && ((!target.htileStencil && target.htileDepthOnly) || expanded), "native multisample depth sampled metadata or XOR mismatch");
            return;
        }
        const bool layout = resource.pipeBankXor == target.pipeBankXor && resource.iterate256 == target.iterate256 && !resource.dccAlphaOnMsb;
        if (layout && bare && !htile && !expanded) {
            static std::atomic<int> reports{0};
            if (reports.fetch_add(1) < 8) std::fprintf(stderr, "[gpu] native multisample depth 0x%llx sampled through a descriptor without metadata before an in-place expand (last DB_RENDER_CONTROL 0x%08x)\n", static_cast<unsigned long long>(target.address), renderControl);
        }
        require(layout && (htile || (bare && expanded)), "native multisample depth sampled metadata or XOR mismatch");
    }

    std::string DescribeRead(const GuestTextureResource& resource) const {
        char text[768];
        std::snprintf(text, sizeof(text), " (T# 0x%llx: format %u, %ux%u, %u samples, dimension %d, swizzle mode %u, XOR 0x%x, metadata 0x%llx%s%s%s, levels %u-%u of %u allocated %u, slices %u-%u, min LOD %u; target 0x%llx: stencil 0x%llx, vk format %d, %ux%u, %u samples, swizzle mode %u, XOR 0x%x, HTILE 0x%llx%s%s%s%s)",
                      static_cast<unsigned long long>(resource.baseAddress), resource.format, resource.width, resource.height, resource.samples, static_cast<int>(resource.dimension), static_cast<unsigned>(resource.tileMode), resource.pipeBankXor, static_cast<unsigned long long>(resource.dccAddress), resource.dccPipeAligned ? " pipe-aligned" : "", resource.iterate256 ? " iterate256" : "", resource.dccAlphaOnMsb ? " alpha on MSB" : "", resource.baseLevel, resource.lastLevel, resource.mipCount, resource.allocatedMipCount, resource.baseArray, resource.depthOrLastArray, resource.minLod,
                      static_cast<unsigned long long>(target.address), static_cast<unsigned long long>(target.stencilAddress), static_cast<int>(target.format), target.extent.width, target.extent.height, target.samples, target.depthSwizzle, target.pipeBankXor, static_cast<unsigned long long>(target.htileAddress), target.htilePipeAligned ? " pipe-aligned" : "", target.iterate256 ? " iterate256" : "", target.htileDepthOnly ? " depth only" : "", expanded ? ", expanded" : "");
        return text;
    }

    bool clearedPlane(std::size_t index) const {
        if (clearGeneration == 0u || index == 1u || index >= sampling.initial.size() || clearPlaneGeneration[index] == 0u) return false;
        return index == 0u ? (clearAspects & VK_IMAGE_ASPECT_DEPTH_BIT) != 0u : (clearAspects & VK_IMAGE_ASPECT_STENCIL_BIT) != 0u;
    }

    void RequireStencilProven() const {
        if (sampling.unprovenStencil) {
            const auto& plane = sampling.initial[2];
            reportAlias(MultisampleColorTargetOver(plane.address, plane.bytes).value_or(*sampling.unprovenStencil), plane, "unproven stencil plane");
        }
        Require(!sampling.unprovenStencil, stencilAliasRefusal);
    }

    void ApplyFastClear() {
        if (samplingActive) {
            CheckCurrent();
            Require(pendingClear == 0u, "native multisample depth fast-clear transition is not implemented");
        }
        const auto aspects = pendingClear & (VK_IMAGE_ASPECT_DEPTH_BIT | (target.stencilAddress != 0 ? VK_IMAGE_ASPECT_STENCIL_BIT : 0u));
        pendingClear = 0;
        SettleShaderClear();
        if (aspects == 0) return;
        RecordClear(aspects);
    }

    void RecordClear(VkImageAspectFlags aspects) {
        const float depth = depthFill.value_or(clearDepth);
        const std::uint8_t stencil = stencilFill.value_or(clearStencil);
        depthFill.reset();
        stencilFill.reset();
        RecordClearValue(aspects, depth, stencil);
    }

    void RecordClearValue(VkImageAspectFlags aspects, float depth, std::uint8_t stencil) {
        written = ++depthWrites;
        auto* recorder = RecorderFor(context);
        std::unique_ptr<CommandBatch> batch;
        if (recorder == nullptr) batch = std::make_unique<CommandBatch>(context);
        const auto commands = recorder != nullptr ? recorder->Commands(PassBreak::Fill) : batch->Handle();
        constexpr VkAccessFlags access = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        if (aspects == VK_IMAGE_ASPECT_STENCIL_BIT && directSampled) RecordStencilClearPass(commands, access, stencil);
        else {
            const VkImageSubresourceRange range{aspects, 0, 1, layer, 1};
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, access, VK_ACCESS_TRANSFER_WRITE_BIT);
            const VkClearDepthStencilValue clear{quantizeDepth(target.format, hostFormat, depth), stencil};
            context.Function<PFN_vkCmdClearDepthStencilImage>("vkCmdClearDepthStencilImage")(commands, image, VK_IMAGE_LAYOUT_GENERAL, &clear, 1, &range);
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, access);
        }
        if (batch) batch->SubmitAndWait();
        else {
            Recorder::CountBarriers(Recorder::CommandClass::Draw, 2);
            recorder->Keep(owned);
        }
    }

    void RecordStencilClearPass(VkCommandBuffer commands, VkAccessFlags access, std::uint8_t stencil) {
        if (stencilClearPass == VK_NULL_HANDLE) {
            const VkAttachmentDescription attachment{0u, hostFormat, static_cast<VkSampleCountFlagBits>(target.samples), VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL};
            const VkAttachmentReference reference{0u, VK_IMAGE_LAYOUT_GENERAL};
            VkSubpassDescription subpass{};
            subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
            subpass.pDepthStencilAttachment = &reference;
            VkRenderPassCreateInfo info{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
            info.attachmentCount = 1u;
            info.pAttachments = &attachment;
            info.subpassCount = 1u;
            info.pSubpasses = &subpass;
            Check(context.Function<PFN_vkCreateRenderPass>("vkCreateRenderPass")(context.device, &info, nullptr, &stencilClearPass), "vkCreateRenderPass native depth stencil fill");
            VkFramebufferCreateInfo framebuffer{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
            framebuffer.renderPass = stencilClearPass;
            framebuffer.attachmentCount = 1u;
            framebuffer.pAttachments = &view;
            framebuffer.width = hostExtent.width;
            framebuffer.height = hostExtent.height;
            framebuffer.layers = 1u;
            Check(context.Function<PFN_vkCreateFramebuffer>("vkCreateFramebuffer")(context.device, &framebuffer, nullptr, &stencilClearFb), "vkCreateFramebuffer native depth stencil fill");
        }
        const auto attachment = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, access, attachment);
        VkClearValue value{};
        value.depthStencil.stencil = stencil;
        VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        begin.renderPass = stencilClearPass;
        begin.framebuffer = stencilClearFb;
        begin.renderArea = {{0, 0}, hostExtent};
        begin.clearValueCount = 1u;
        begin.pClearValues = &value;
        context.Function<PFN_vkCmdBeginRenderPass>("vkCmdBeginRenderPass")(commands, &begin, VK_SUBPASS_CONTENTS_INLINE);
        context.Function<PFN_vkCmdEndRenderPass>("vkCmdEndRenderPass")(commands);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, access);
    }

    bool UnormStencilView(const GuestTextureResource& resource) const {
        return target.samples == 1 && target.stencilAddress != 0 && resource.baseAddress == target.stencilAddress && ResolveTextureFormat(resource.format) == VK_FORMAT_R8_UNORM;
    }

    bool SampledAccepts(std::span<const std::uint32_t> words, const GuestTextureResource& resource) const {
        const bool stencil = target.stencilAddress != 0 && resource.baseAddress == target.stencilAddress;
        const bool d16 = target.format == VK_FORMAT_D16_UNORM || target.format == VK_FORMAT_D16_UNORM_S8_UINT;
        const auto expected = stencil ? VK_FORMAT_R8_UINT : d16 ? VK_FORMAT_R16_UNORM : VK_FORMAT_R32_SFLOAT;
        const bool depthBits = !stencil && words.size() >= 4 && ShaderRecompiler::DepthBitsTextureWidth(words[1], words[3]) == (d16 ? 16u : 32u);
        const bool oneSlice = target.samples != 1 ? resource.dimension == TextureDimension::k2DMsaa : resource.dimension == TextureDimension::k2D || (resource.dimension == TextureDimension::k2DArray && resource.depthOrLastArray == 0);
        return (ResolveTextureFormat(resource.format) == expected || depthBits || UnormStencilView(resource)) && oneSlice && (target.gcn && target.samples != 1u ? resource.width <= target.extent.width && resource.height <= target.extent.height && resource.gcnPitch == target.extent.width : resource.width == target.extent.width && resource.height == target.extent.height) && resource.baseLevel == 0 && resource.lastLevel == 0 && resource.baseArray == 0;
    }

    std::shared_ptr<Texture> Sampled(std::span<const std::uint32_t> words, const GuestTextureResource& resource, VkComponentMapping components, bool drawn = false, VkImageViewType multisampleViewType = VK_IMAGE_VIEW_TYPE_2D, bool copySource = false) {
        if (!copySource) CheckCurrent();
        CheckResource(resource);
        const bool compressionEnabled = words.size() > 6u && ((words[6] >> 21u) & 1u) != 0u;
        Require(!bareDepthTarget(target) || !compressionEnabled, "native multisample depth without HTILE sampled through a descriptor that enables HTILE compression is not implemented");
        std::array<std::uint32_t, 13> key{};
        std::copy_n(words.begin(), std::min<std::size_t>(words.size(), 8), key.begin());
        key[8] = components.r;
        key[9] = components.g;
        key[10] = components.b;
        key[11] = components.a;
        key[12] = static_cast<std::uint32_t>(multisampleViewType);
        const bool multisampled = target.samples != 1;
        Require(!multisampled || sampleable, "the device cannot sample the native depth target's format and sample count");
        const bool stencil = target.stencilAddress != 0 && resource.baseAddress == target.stencilAddress;
        const auto format = ResolveTextureFormat(resource.format);
        const bool d16 = target.format == VK_FORMAT_D16_UNORM || target.format == VK_FORMAT_D16_UNORM_S8_UINT;
        const auto expected = stencil ? VK_FORMAT_R8_UINT : d16 ? VK_FORMAT_R16_UNORM : VK_FORMAT_R32_SFLOAT;
        const bool depthBits = !stencil && words.size() >= 4 && ShaderRecompiler::DepthBitsTextureWidth(words[1], words[3]) == (d16 ? 16u : 32u);
        if (multisampled) {
            Require(!depthBits && format == expected, "native multisampled depth sampling needs a numeric depth-plane format");
            Require(!stencil || (context.limits.sampledImageStencilSampleCounts & target.samples) != 0u, "the device cannot sample the native depth target's stencil at its sample count");
            Require(resource.samples == target.samples, "the sampled depth descriptor's sample count differs from its native target");
            Require(hostFormat == target.format, "sampling a native multisampled depth plane that the device stores in another depth format is not implemented");
        }
        if (stencil && UnormStencilView(resource) && SampledAccepts(words, resource)) {
            return unormStencil(key, components, resource.dimension == TextureDimension::k2DArray ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D, drawn);
        }
        if (!SampledAccepts(words, resource)) {
            char text[448];
            std::snprintf(text, sizeof(text), "AGC graphics: sampling the %s plane of depth surface 0x%llx (%ux%u, vk format %d) as a %ux%u texture of guest format %u (vk %d), tile mode %u, dimension %d, levels %u-%u, slice %u is not implemented (T# %08x %08x %08x %08x %08x %08x %08x %08x)",
                          stencil ? "stencil" : "depth", static_cast<unsigned long long>(target.address), target.extent.width, target.extent.height, static_cast<int>(target.format), resource.width, resource.height, resource.format, static_cast<int>(format),
                          static_cast<unsigned>(resource.tileMode), static_cast<int>(resource.dimension), resource.baseLevel, resource.lastLevel, resource.baseArray, key[0], key[1], key[2], key[3], key[4], key[5], key[6], key[7]);
            throw std::runtime_error(text);
        }
        if (multisampled && target.gcn && (resource.width != target.extent.width || resource.height != target.extent.height)) return croppedSampled(key, {resource.width, resource.height}, components, stencil, multisampleViewType, drawn, copySource);
        if (multisampled && useSampleShadow) {
            if (sampleShadow == nullptr) createSampleShadow();
            refreshSampleShadow(drawn, stencil);
        }
        if (const auto found = textures.find(key); found != textures.end()) return found->second;
        const auto viewType = multisampled ? multisampleViewType : resource.dimension == TextureDimension::k2DArray ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
        const auto sampledImage = useSampleShadow ? sampleShadow : owned;
        auto texture = std::make_shared<Texture>(context, useSampleShadow ? sampleShadow->image : image, hostFormat, stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_DEPTH_BIT, components, viewType, useSampleShadow ? 0u : layer, sampledImage, 0, 1u);
        if (multisampled) {
            Require(copySource || samplingActive, "native multisample depth sampling requires its creation-time owner");
            texture->MarkRefreshedPerUse();
        }
        textures.emplace(key, texture);
        return texture;
    }

    std::shared_ptr<Texture> FirstSample(const Texture& source, VkComponentMapping components) {
        auto* recorder = RecorderFor(context);
        Require(recorder != nullptr, "a native multisampled depth target is sampled only by recorded draws and dispatches");
        const bool d16 = target.format == VK_FORMAT_D16_UNORM || target.format == VK_FORMAT_D16_UNORM_S8_UINT;
        const auto format = d16 ? VK_FORMAT_R16_UNORM : VK_FORMAT_R32_SFLOAT;
        if (firstSample == nullptr) firstSample = std::make_shared<FirstSampleTextures>(context, format, target.extent);
        firstSample->copy.Record(*recorder, source.View(), source.Layout());
        const std::array<std::uint32_t, 4> key{static_cast<std::uint32_t>(components.r), static_cast<std::uint32_t>(components.g), static_cast<std::uint32_t>(components.b), static_cast<std::uint32_t>(components.a)};
        auto& texture = firstSample->textures[key];
        if (texture == nullptr) {
            texture = std::make_shared<Texture>(context, firstSample->copy.Image(), format, VK_IMAGE_ASPECT_COLOR_BIT, components);
            texture->MarkRefreshedPerUse();
        }
        return {firstSample, texture.get()};
    }

    void NoteShaderClear(std::uint64_t note) {
        const ShaderClearUndo before{note, pendingClear & VK_IMAGE_ASPECT_DEPTH_BIT, depthFill, shaderCleared, shaderClearSettled, writtenSinceClear};
        NoteHtileClear(VK_IMAGE_ASPECT_DEPTH_BIT);
        shaderCleared = true;
        if (note != 0u) shaderClearUndo = before;
    }

    void DropShaderClear(std::uint64_t note) {
        if (!shaderClearUndo.has_value() || shaderClearUndo->note != note) return;
        const auto before = *shaderClearUndo;
        ForgetClear(VK_IMAGE_ASPECT_DEPTH_BIT);
        pendingClear |= before.pending;
        depthFill = before.fill;
        shaderCleared = before.cleared;
        shaderClearSettled = before.settled;
        writtenSinceClear = before.written;
    }

    void SettleShaderClear() {
        shaderClearUndo.reset();
        shaderClearSettled = shaderClearSettled || shaderCleared;
        shaderCleared = false;
    }

    void ForgetClear(VkImageAspectFlags aspects) {
        pendingClear &= ~aspects;
        if ((aspects & VK_IMAGE_ASPECT_DEPTH_BIT) != 0) {
            depthFill.reset();
            SettleShaderClear();
        }
        if ((aspects & VK_IMAGE_ASPECT_STENCIL_BIT) != 0) stencilFill.reset();
    }

    void TakeStencilBaseline() {
        const auto [begin, end] = staleStencilRange(*this);
        const auto bytes = static_cast<std::size_t>(end - begin);
        if (GuestMemory::Watched(begin, bytes) || !GuestMemory::Accessible(reinterpret_cast<const void*>(begin), bytes)) {
            StorageTexture::InstallUnwatchHook();
            stencilBaseline.clear();
            return;
        }
        stencilBaseline.resize(bytes);
        GuestMemory::Read(begin, stencilBaseline);
    }

    void DropStencilReload() {
        if (!StencilMirrorable()) unloadedPlanes &= ~static_cast<VkImageAspectFlags>(VK_IMAGE_ASPECT_STENCIL_BIT);
    }

    void MarkStencilStale(bool written = false, std::optional<std::uint64_t> position = std::nullopt) {
        if (written) {
            stencilWrittenSinceClear = true;
            DropStencilReload();
        }
        if (!StencilMirrorable()) return;
        const auto [begin, end] = staleStencilRange(*this);
        const auto bytes = static_cast<std::size_t>(end - begin);
        if (stencilBaseline.size() != bytes || (written && !GuestMemory::EqualsCommittedUnsynced(begin, stencilBaseline))) TakeStencilBaseline();
        if (written && stencilBaseline.empty() && GuestMemory::Rewatched(begin, bytes)) {
            GuestMemory::CollectWrites(begin, bytes);
            const auto now = GuestMemory::TrackerGeneration();
            if (GuestMemory::StoredOnlyUnwatchedSince(begin, bytes, stencilGeneration)) stencilGeneration = now;
        }
        const bool raised = !stencilStale;
        stencilStale = true;
        if (raised) noteDepthProducer();
        stencilMark = nextPlaneSerial();
        if (written || stencilWrittenAt == 0) stencilWrittenAt = GuestMemory::TrackerGeneration();
        stencilPosition = position.has_value() ? *position : AgcDriver::DriverDetail::DrawPipeline::StreamPosition();
        noteStalePlane(begin, end);
    }

    VkImageAspectFlags MetadataClears() const {
        return pendingClear & ((depthFill.has_value() ? 0u : VK_IMAGE_ASPECT_DEPTH_BIT) | (stencilFill.has_value() ? 0u : VK_IMAGE_ASPECT_STENCIL_BIT));
    }

    void ForgetMetadataClear() {
        replacedHtile = true;
        replacementClear = 0;
        ForgetClear(MetadataClears());
        shaderClearSettled = false;
        expanded = false;
    }

    void NoteHtileClear(VkImageAspectFlags aspects) {
        const bool raised = (pendingClear & aspects) != aspects;
        ForgetClear(aspects);
        pendingClear |= aspects;
        if (raised) noteDepthProducer();
        if ((aspects & VK_IMAGE_ASPECT_DEPTH_BIT) != 0u) {
            NoteDepthWork();
            writtenSinceClear = false;
        }
        if ((aspects & VK_IMAGE_ASPECT_STENCIL_BIT) != 0u) {
            stencilWrittenAt = GuestMemory::TrackerGeneration();
            MarkStencilStale();
            DropStencilReload();
            stencilWrittenSinceClear = false;
        }
    }

    void NotePlaneFill(VkImageAspectFlagBits aspect, float depth, std::uint8_t stencil) {
        const bool raised = (pendingClear & aspect) == 0u;
        replacementClear &= ~aspect;
        pendingClear |= aspect;
        if (raised) noteDepthProducer();
        if (aspect == VK_IMAGE_ASPECT_DEPTH_BIT) {
            depthFill = depth;
            SettleShaderClear();
            NoteDepthWork();
        } else {
            stencilFill = stencil;
            MarkStencilStale(true);
        }
    }

    void TakeGuestSnapshotFrom(const DepthSurface& source) {
        if (source.guestSnapshot == nullptr) return;
        SizeUnits(source.guestSnapshot->bytes.size());
        if (guestSnapshot != source.guestSnapshot) DropMirror();
        guestSnapshot = source.guestSnapshot;
        unitGeneration = source.unitGeneration;
    }

    void TakeStaleUnitsFrom(DepthSurface& source) {
        if (!source.AnyStale()) return;
        SizeUnits(source.planeBytes);
        const bool raised = staleCount != staleUnits.size();
        const auto reused = source.ChangedBackingUnits();
        for (std::size_t unit = 0; unit < staleUnits.size(); ++unit) {
            if (unit >= source.staleUnits.size() || !source.staleUnits[unit] || (unit < reused.size() && reused[unit])) continue;
            if (!staleUnits[unit]) ++staleCount;
            staleUnits[unit] = true;
            unitDrawn[unit] = std::max(unitDrawn[unit], source.unitDrawn[unit]);
        }
        depthMark = std::max(depthMark, source.depthMark);
        depthWrittenAt = std::max(depthWrittenAt, source.depthWrittenAt);
        source.ClearStale();
        if (raised) noteDepthProducer();
    }

    void CopyAspectFrom(const DepthSurface& source, VkImageAspectFlagBits aspect) {
        if (aspect == VK_IMAGE_ASPECT_DEPTH_BIT) depthUnstored = depthUnstored || source.depthUnstored;
        if (aspect == VK_IMAGE_ASPECT_STENCIL_BIT) stencilUnstored = stencilUnstored || source.stencilUnstored;
        ForgetClear(aspect);
        NoteHostWrite();
        auto* recorder = RecorderFor(context);
        std::unique_ptr<CommandBatch> batch;
        if (recorder == nullptr) batch = std::make_unique<CommandBatch>(context);
        const auto commands = recorder != nullptr ? recorder->Commands(PassBreak::Copy) : batch->Handle();
        constexpr VkAccessFlags all = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, all, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
        VkImageCopy region{};
        region.srcSubresource = {static_cast<VkImageAspectFlags>(aspect), 0, source.layer, 1};
        region.dstSubresource = {static_cast<VkImageAspectFlags>(aspect), 0, layer, 1};
        region.extent = {hostExtent.width, hostExtent.height, 1};
        if (hostScaled || source.hostScaled) {
            VkImageBlit blit{};
            blit.srcSubresource = region.srcSubresource;
            blit.srcOffsets[1] = {static_cast<std::int32_t>(source.hostScaled ? source.hostExtent.width : target.extent.width), static_cast<std::int32_t>(source.hostScaled ? source.hostExtent.height : target.extent.height), 1};
            blit.dstSubresource = region.dstSubresource;
            blit.dstOffsets[1] = {static_cast<std::int32_t>(hostExtent.width), static_cast<std::int32_t>(hostExtent.height), 1};
            context.Function<PFN_vkCmdBlitImage>("vkCmdBlitImage")(commands, source.image, VK_IMAGE_LAYOUT_GENERAL, image, VK_IMAGE_LAYOUT_GENERAL, 1, &blit, VK_FILTER_NEAREST);
        } else {
            context.Function<PFN_vkCmdCopyImage>("vkCmdCopyImage")(commands, source.image, VK_IMAGE_LAYOUT_GENERAL, image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
        }
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, all);
        if (batch) batch->SubmitAndWait();
        else Recorder::CountBarriers(Recorder::CommandClass::Draw, 2);
    }

    bool Holds(const Texture* texture) const {
        const auto held = [&](const auto& entry) { return entry.second.get() == texture; };
        return std::any_of(textures.begin(), textures.end(), held) || std::any_of(stencilCopy.textures.begin(), stencilCopy.textures.end(), held);
    }

    bool StencilPlaneReadFromMemory(const GuestTextureResource& resource) const {
        const bool bare = resource.dccAddress == 0u && !resource.dccPipeAligned && !resource.dccAlphaOnMsb;
        const bool plane = resource.format == 5u && resource.width == target.extent.width && resource.height == target.extent.height && resource.samples == target.samples && resource.dimension == TextureDimension::k2DMsaa && resource.tileMode == TextureTileMode::kZ64KBX && resource.pipeBankXor == target.pipeBankXor && resource.depthOrLastArray == 0u && resource.baseArray == 0u && resource.lastLevel == 0u;
        return target.samples != 1u && target.htileStencil && !expanded && bare && plane && !hostWritten->load(std::memory_order_acquire);
    }

    bool SampledElsewhere() const {
        const auto sampled = [](const auto& entry) { return entry.second.use_count() > 1; };
        return std::any_of(textures.begin(), textures.end(), sampled) || std::any_of(stencilCopy.textures.begin(), stencilCopy.textures.end(), sampled);
    }

    void NoteHostWrite() {
        rendered.reset();
        if (samplingActive && !hostWritten->load(std::memory_order_acquire)) capturePublication();
        const bool raised = !hostWritten->load(std::memory_order_acquire);
        hostEverWritten->store(true, std::memory_order_release);
        hostWritten->store(true, std::memory_order_release);
        if (raised) noteDepthProducer();
    }

    void ProveOverwrite() {
        if (!sampling.overwriteStencil || !hostEverWritten->load(std::memory_order_acquire) || Recorder::InCompletion()) return;
        const auto value = *sampling.overwriteStencil;
        sampling.overwriteStencil.reset();
        pendingOverwriteProofs().fetch_sub(1u, std::memory_order_acq_rel);
        if (!sampleable || context.detiler == nullptr || !active->load(std::memory_order_acquire)) return;
        if (auto* recorder = RecorderFor(context)) recorder->Sync();
        for (const auto& range : sampling.initial) {
            StorageTexture::FlushPending(range.address, range.bytes);
            GuestMemory::FlushGpuWrites(range.address, range.bytes);
        }
        if (useSampleShadow) {
            if (sampleShadow == nullptr) createSampleShadow();
            refreshSampleShadow(true, true);
            if (auto* recorder = RecorderFor(context)) recorder->Sync();
        }
        const auto samples = static_cast<std::uint64_t>(target.extent.width) * target.extent.height * target.samples;
        const auto stencil = readBackSamples(VK_IMAGE_ASPECT_STENCIL_BIT, samples);
        const auto bytes = stencil->Bytes().first(static_cast<std::size_t>(samples));
        if (std::ranges::any_of(bytes, [&](std::byte stored) { return stored != static_cast<std::byte>(value); })) return;
        for (const auto& range : sampling.initial) GuestMemory::CollectWritesUncached(range.address, range.bytes);
        if (!GuestMemory::UnchangedSinceAll(sampling.initial)) return;
        sampling.refusal.clear();
        {
            std::unique_lock guardLock(depthGuardMutex());
            for (const auto& range : sampling.initial) depthGuards().push_back({context.device, range.address, range.bytes, active, {{range.address, range.bytes, 0u}}, hostWritten, hostEverWritten});
            publishDepthGuards(true);
        }
        InstallResidentImageReadGuard_nid_no_patch();
        samplingActive = true;
        capturePublication();
    }

    bool GuestReplacedSincePublication() {
        if (target.samples == 1u || !samplingActive || !sampling.refusal.empty() || hostWritten->load(std::memory_order_acquire) || publicationInProgress) return false;
        if (clearPending || clearGeneration != 0u || stencilClearGeneration != 0u || pendingClear != 0u) return false;
        if (sampling.aliasDepth || sampling.aliasStencil || sampling.depthAlias || sampling.stencilAlias) return false;
        for (const auto& range : sampling.initial) GuestMemory::CollectWrites(range.address, range.bytes);
        return !GuestMemory::UnchangedSinceAll(sampling.initial);
    }

    bool GuestHoldsSamples() const {
        return target.samples != 1u && uniformPlaneTarget(target) && samplingActive && sampling.refusal.empty() && !hostWritten->load(std::memory_order_acquire);
    }

    bool PublishedUnderStorage() const {
        return GuestHoldsSamples() && std::ranges::any_of(sampling.initial, [](const auto& range) {
            const std::pair<std::uint64_t, std::uint64_t> plane{range.address, range.address + range.bytes};
            return StorageTexture::AnyPendingUnitsOverlap(std::span(&plane, 1u));
        });
    }

    bool PublishToGuest(DepthReadCause cause);

    void PublishForGuestRead() {
        if (!hostWritten->load(std::memory_order_acquire)) return;
        Require(!HoldsMultisampleTargetsLock(), "sample-preserving guest publication of native multisample depth is not implemented while a multisampled colour target is being acquired");
        PublishToGuest(DepthReadCause::Access);
    }

    bool depthUnstored = false;
    bool stencilUnstored = false;
    std::uint64_t written = ++depthWrites;
    std::shared_ptr<std::atomic<bool>> hostWritten = std::make_shared<std::atomic<bool>>(false);
    std::shared_ptr<std::atomic<bool>> hostEverWritten = std::make_shared<std::atomic<bool>>(false);
    bool retired = false;
    std::optional<RenderedSampleLocations> rendered;
    bool replacedHtile = false;
    VkImageAspectFlags replacementClear = 0;
    std::uint64_t replacementDepthGeneration = 0;
    std::uint64_t replacementStencilGeneration = 0;

    std::uint64_t DepthEnd() const { return target.address + depthBytes(); }

    std::uint64_t StencilEnd() const { return target.stencilAddress != 0 ? target.stencilAddress + stencilBytes() : 0; }

    bool Overlaps(std::uint64_t address, std::uint64_t bytes) const {
        const auto end = address + bytes;
        if (address < target.address + depthBytes() && target.address < end) return true;
        return target.stencilAddress != 0 && address < target.stencilAddress + stencilBytes() && target.stencilAddress < end;
    }

    bool PlaneCoveredBy(bool stencilPlane, std::span<const std::pair<std::uint64_t, std::uint64_t>> written, std::span<const WrittenStorageExtent> extents) const {
        const auto reaches = [&](std::uint64_t address, std::uint32_t bytesPerTexel) {
            const auto [blockWidth, blockHeight] = DepthBlockExtent(bytesPerTexel, target.samples);
            const std::array<std::uint32_t, 3> block{65536u, blockWidth, blockHeight};
            const auto blocksPerRow = (target.extent.width + blockWidth - 1u) / blockWidth;
            return std::any_of(extents.begin(), extents.end(), [&](const auto& extent) {
                return extent.address == address && extent.bytesPerElement == bytesPerTexel * target.samples && extent.block == block && extent.blocksPerRow == blocksPerRow && extent.width >= target.extent.width && extent.height >= target.extent.height;
            });
        };
        const auto covers = [&](std::uint64_t begin, std::uint64_t end) {
            for (const auto& [writtenBegin, writtenEnd] : written) {
                if (writtenEnd <= begin) continue;
                if (writtenBegin > begin) return false;
                begin = writtenEnd;
                if (begin >= end) return true;
            }
            return false;
        };
        if (stencilPlane) return target.stencilAddress != 0 && (reaches(target.stencilAddress, 1u) || covers(target.stencilAddress, target.stencilAddress + stencilBytes()));
        const bool d16 = target.format == VK_FORMAT_D16_UNORM || target.format == VK_FORMAT_D16_UNORM_S8_UINT;
        return reaches(target.address, d16 ? 2u : 4u) || covers(target.address, target.address + depthBytes());
    }

    bool CoveredBy(std::span<const std::pair<std::uint64_t, std::uint64_t>> written, std::span<const WrittenStorageExtent> extents) const {
        return PlaneCoveredBy(false, written, extents) || PlaneCoveredBy(true, written, extents);
    }

    bool StencilWrittenInMemory() const {
        if (target.stencilAddress == 0) return false;
        GuestMemory::CollectWrites(target.stencilAddress, static_cast<std::size_t>(stencilBytes()));
        const auto bytes = static_cast<std::size_t>(stencilBytes());
        return GuestMemory::WrittenSince(target.stencilAddress, bytes, stencilMemory) && !GuestMemory::OnlyRewatchedSince(target.stencilAddress, bytes, stencilMemory);
    }

    void NoteMemory() {
        depthMemory = GuestMemory::CollectWrites(target.address, static_cast<std::size_t>(depthBytes()));
        stencilMemory = target.stencilAddress != 0 ? GuestMemory::CollectWrites(target.stencilAddress, static_cast<std::size_t>(stencilBytes())) : 0;
    }

    bool OverwrittenOnGpu() const {
        std::array<std::pair<std::uint64_t, std::uint64_t>, 2> ranges{{{target.address, target.address + depthBytes()}, {target.stencilAddress, target.stencilAddress + stencilBytes()}}};
        return StorageTexture::AnyPendingOverlaps(std::span(ranges).first(target.stencilAddress != 0 ? 2u : 1u));
    }

    std::vector<std::byte> ReadPlaneTexels(bool stencil) {
        const bool d16 = target.format == VK_FORMAT_D16_UNORM || target.format == VK_FORMAT_D16_UNORM_S8_UINT;
        const bool widened = !stencil && fallbackDepthFormat(target.format, hostFormat);
        const auto texels = static_cast<std::size_t>(target.extent.width) * target.extent.height;
        if ((pendingClear & (stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_DEPTH_BIT)) != 0u) return ClearedTexels(stencil, texels);
        if (auto* recorder = RecorderFor(context)) recorder->Sync();
        Buffer linear(context, texels * (stencil ? 1u : d16 && !widened ? 2u : 4u), VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        CommandBatch batch(context);
        const VkImageAspectFlags readAspect = static_cast<VkImageAspectFlags>(stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_DEPTH_BIT);
        VkBufferImageCopy region{0, 0, 0, {readAspect, 0, layer, 1}, {0, 0, 0}, {target.extent.width, target.extent.height, 1}};
        RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        if (hostScaled) {
            const auto& upload = depthUploadImage();
            batch.Keep(upload);
            const auto barrier = context.Resolved(&DeviceFunctions::cmdPipelineBarrier, "vkCmdPipelineBarrier");
            VkImageMemoryBarrier toDst{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            toDst.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            toDst.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            toDst.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            toDst.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toDst.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toDst.image = upload->image;
            toDst.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT | (HasStencil(hostFormat) ? VK_IMAGE_ASPECT_STENCIL_BIT : 0u), 0, 1, 0, 1};
            barrier(batch.Handle(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toDst);
            VkImageBlit blit{};
            blit.srcSubresource = {readAspect, 0, layer, 1};
            blit.srcOffsets[1] = {static_cast<std::int32_t>(hostExtent.width), static_cast<std::int32_t>(hostExtent.height), 1};
            blit.dstSubresource = {readAspect, 0, 0, 1};
            blit.dstOffsets[1] = {static_cast<std::int32_t>(target.extent.width), static_cast<std::int32_t>(target.extent.height), 1};
            context.Function<PFN_vkCmdBlitImage>("vkCmdBlitImage")(batch.Handle(), image, VK_IMAGE_LAYOUT_GENERAL, upload->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_NEAREST);
            VkImageMemoryBarrier toSrc = toDst;
            toSrc.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            toSrc.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            toSrc.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            toSrc.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            barrier(batch.Handle(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toSrc);
            auto uploadRegion = region;
            uploadRegion.imageSubresource.baseArrayLayer = 0;
            context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(batch.Handle(), upload->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, linear.Handle(), 1, &uploadRegion);
        } else {
            context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(batch.Handle(), image, VK_IMAGE_LAYOUT_GENERAL, linear.Handle(), 1, &region);
        }
        RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
        linear.Invalidate();
        const std::span<const std::byte> host = linear.Bytes();
        if (!widened) return {host.begin(), host.end()};
        std::vector<std::uint32_t> wide(texels);
        std::memcpy(wide.data(), host.data(), texels * sizeof(std::uint32_t));
        std::vector<std::byte> narrow(texels * sizeof(std::uint16_t));
        for (std::size_t texel = 0; texel < texels; ++texel) {
            const auto depth = hostFormat == VK_FORMAT_D24_UNORM_S8_UINT ? static_cast<double>(wide[texel] & 0xffffffu) / 0xffffff : static_cast<double>(std::bit_cast<float>(wide[texel]));
            const auto value = static_cast<std::uint16_t>(std::lrint(std::clamp(depth, 0.0, 1.0) * 65535.0));
            std::memcpy(narrow.data() + texel * sizeof(value), &value, sizeof(value));
        }
        return narrow;
    }

    std::vector<std::byte> ClearedTexels(bool stencil, std::size_t texels) const {
        if (stencil) return std::vector<std::byte>(texels, static_cast<std::byte>(stencilFill.value_or(clearStencil)));
        const auto depth = quantizeDepth(target.format, hostFormat, depthFill.value_or(clearDepth));
        const bool d16 = target.format == VK_FORMAT_D16_UNORM || target.format == VK_FORMAT_D16_UNORM_S8_UINT;
        const auto narrow = static_cast<std::uint16_t>(std::lrint(std::clamp(static_cast<double>(depth), 0.0, 1.0) * 65535.0));
        std::vector<std::byte> cleared(texels * (d16 ? sizeof(narrow) : sizeof(depth)));
        for (std::size_t texel = 0; texel < texels; ++texel) {
            if (d16) std::memcpy(cleared.data() + texel * sizeof(narrow), &narrow, sizeof(narrow));
            else std::memcpy(cleared.data() + texel * sizeof(depth), &depth, sizeof(depth));
        }
        return cleared;
    }

    bool OverwrittenInMemory() const {
        GuestMemory::CollectWrites(target.address, static_cast<std::size_t>(depthBytes()));
        if (GuestMemory::WrittenSince(target.address, static_cast<std::size_t>(depthBytes()), depthMemory)) return true;
        if (target.stencilAddress == 0) return false;
        GuestMemory::CollectWrites(target.stencilAddress, static_cast<std::size_t>(stencilBytes()));
        return GuestMemory::WrittenSince(target.stencilAddress, static_cast<std::size_t>(stencilBytes()), stencilMemory);
    }

    VkImageAspectFlags pendingClear = 0;
    bool shaderCleared = false;
    bool shaderClearSettled = false;
    SampledHtileClears sampledClears;
    struct ShaderClearUndo {
        std::uint64_t note;
        VkImageAspectFlags pending;
        std::optional<float> fill;
        bool cleared;
        bool settled;
        bool written;
    };
    std::optional<ShaderClearUndo> shaderClearUndo;
    float clearDepth = 0.0f;
    std::uint8_t clearStencil = 0;
    std::optional<float> depthFill;
    std::optional<std::uint8_t> stencilFill;

    bool StorageViewMatches(std::span<const std::uint32_t> words, const GuestTextureResource& resource) const {
        if (resource.width != target.extent.width || resource.height != target.extent.height) return false;
        const bool stencil = target.stencilAddress != 0 && resource.baseAddress == target.stencilAddress;
        const bool d16 = target.format == VK_FORMAT_D16_UNORM || target.format == VK_FORMAT_D16_UNORM_S8_UINT;
        const auto expected = stencil ? VK_FORMAT_R8_UINT : d16 ? VK_FORMAT_R16_UNORM : VK_FORMAT_R32_SFLOAT;
        const bool depthBits = !stencil && words.size() >= 4 && ShaderRecompiler::DepthBitsTextureWidth(words[1], words[3]) == (d16 ? 16u : 32u);
        const bool raw16 = !stencil && d16 && singleComponent(ResolveTextureFormat(resource.format), 2u);
        return ResolveTextureFormat(resource.format) == expected || depthBits || raw16;
    }

    void RequireStorable(const GuestTextureResource& resource) const {
        static_cast<void>(resource);
        Require(target.samples == 1, "storage image access to a multisampled depth surface is not implemented");
    }

    static GuestTextureResource PlainPlaneView(GuestTextureResource view) {
        if (view.dimension == TextureDimension::k2DArray && view.baseArray == 0 && view.depthOrLastArray == 0) view.dimension = TextureDimension::k2D;
        return view;
    }

    std::shared_ptr<StorageTexture> Storage(std::span<const std::uint32_t> words, const GuestTextureResource& requested, std::uint32_t mip) {
        if (!StorageViewMatches(words, requested)) return nullptr;
        const auto resource = PlainPlaneView(requested);
        const bool stencil = target.stencilAddress != 0 && resource.baseAddress == target.stencilAddress;
        if (resource.dimension != TextureDimension::k2D) {
            char text[256];
            std::snprintf(text, sizeof(text), "AGC graphics: storage image access to depth/stencil surface 0x%llx is not implemented (storage=%ux%u guest format=%u mip=%u dimension=%d tile=%d)", static_cast<unsigned long long>(resource.baseAddress), resource.width, resource.height, resource.format, mip, static_cast<int>(resource.dimension), static_cast<int>(resource.tileMode));
            throw std::runtime_error(text);
        }
        RequireStorable(resource);
        const bool d16 = target.format == VK_FORMAT_D16_UNORM || target.format == VK_FORMAT_D16_UNORM_S8_UINT;
        const auto format = ResolveTextureFormat(resource.format);
        const bool raw16Backing = !stencil && d16 && (format == VK_FORMAT_R16_SNORM || format == VK_FORMAT_R16_SINT || format == VK_FORMAT_R16_SFLOAT);
        auto* overwrite = stencil ? nullptr : PlaneOverwritten(words);
        ApplyFastClear();
        auto& plane = stencil ? stencilPlane : depthPlane;
        if (plane.storage == nullptr || plane.storage->Descriptor().format != resource.format || plane.storage->Descriptor().tileMode != resource.tileMode || plane.storage->Descriptor().baseAddress != resource.baseAddress || plane.storage->Descriptor().dimension != resource.dimension) {
            std::erase_if(plane.replaced, [](const auto& old) { return old.expired(); });
            if (plane.storage != nullptr) plane.replaced.push_back(plane.storage);
            plane.storage = raw16Backing ? StorageTexture::CreateRaw16Depth(context, *context.detiler, resource, 0) : StorageTexture::Create(context, *context.detiler, resource, 0);
        }
        if (overwrite != nullptr) {
            ++depthClearCounters().copiesSkipped;
        } else {
            copyPlane(plane, plane.storage, stencil, true, RecorderFor(context) == nullptr);
        }
        return plane.storage;
    }

    bool OverwritesWholePlane(const DepthPlaneOverwrite& overwrite) const {
        const bool d16 = target.format == VK_FORMAT_D16_UNORM || target.format == VK_FORMAT_D16_UNORM_S8_UINT;
        return overwrite.bits == (d16 ? 16u : 32u) && overwrite.width >= target.extent.width && overwrite.height >= target.extent.height;
    }

    DepthPlaneOverwrite* PlaneOverwritten(std::span<const std::uint32_t> words) const {
        auto* overwrite = currentOverwrite;
        if (overwrite == nullptr || words.size() < overwrite->image.size() || !std::equal(overwrite->image.begin(), overwrite->image.end(), words.begin())) return nullptr;
        const bool d16 = target.format == VK_FORMAT_D16_UNORM || target.format == VK_FORMAT_D16_UNORM_S8_UINT;
        auto& declined = depthClearCounters().declined;
        if (overwrite->bits != (d16 ? 16u : 32u)) {
            ++declined[DeclineSize];
            return nullptr;
        }
        if (overwrite->width < target.extent.width || overwrite->height < target.extent.height) {
            ++declined[DeclineCoverage];
            return nullptr;
        }
        return overwrite;
    }

    bool StoreOverwrite(const StorageTexture& mirror) {
        auto* overwrite = currentOverwrite;
        if (overwrite == nullptr || !OverwritesWholePlane(*overwrite)) return false;
        const auto& described = mirror.Descriptor();
        const auto view = PlainPlaneView(overwrite->view);
        if (described.baseAddress != view.baseAddress || described.format != view.format || described.tileMode != view.tileMode || described.dimension != view.dimension) return false;
        std::uint32_t current = 0;
        try {
            GuestMemory::Read(overwrite->colorAddress, std::as_writable_bytes(std::span(&current, 1)), 4);
        } catch (...) {
            return false;
        }
        if (current != overwrite->colorBits) return false;
        auto* recorder = RecorderFor(context);
        Require(recorder != nullptr, "depth surface storage clears need the recorder of the surface's device");
        const bool d16 = target.format == VK_FORMAT_D16_UNORM || target.format == VK_FORMAT_D16_UNORM_S8_UINT;
        const auto bytes = static_cast<std::size_t>(target.extent.width) * target.extent.height * (d16 ? 2u : 4u);
        recorder->Commands(PassBreak::WriteBack);
        const auto timing = recorder->BeginGpuTiming(Recorder::CommandClass::Copy);
        RecordClearValue(VK_IMAGE_ASPECT_DEPTH_BIT, overwrite->depth, clearStencil);
        recorder->EndGpuTiming(timing, bytes);
        auto& counters = depthClearCounters();
        ++counters.clears;
        counters.bytesSkipped += 2u * bytes;
        return true;
    }

    bool StoreBack(const StorageTexture& candidate) {
        for (const bool stencil : {false, true}) {
            auto& plane = stencil ? stencilPlane : depthPlane;
            if (plane.storage.get() == &candidate) {
                if (stencil || !StoreOverwrite(candidate)) copyPlane(plane, plane.storage, stencil, false);
                replacementClear &= ~(stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_DEPTH_BIT);
                written = ++depthWrites;
                NoteHostWrite();
                return true;
            }
            if (std::none_of(plane.replaced.begin(), plane.replaced.end(), [&](const auto& old) { return old.lock().get() == &candidate; })) continue;
            char text[288];
            std::snprintf(text, sizeof(text), "AGC graphics: storage image writes to the %s plane of depth surface 0x%llx through a view that another view of the plane (guest format %u, tile mode %d) replaced are not implemented", stencil ? "stencil" : "depth", static_cast<unsigned long long>(target.address), plane.storage->Descriptor().format, static_cast<int>(plane.storage->Descriptor().tileMode));
            throw std::runtime_error(text);
        }
        return false;
    }

    void PrepareDepthUpload() {
        if (hostScaled || DepthUploadImage(context)) static_cast<void>(depthUploadImage());
    }

    const std::shared_ptr<OwnedImage>& UploadImage() { return depthUploadImage(); }

    bool CopyStagingToDepth(VkCommandBuffer commands, VkBuffer staging, std::span<const VkBufferImageCopy> regions, Recorder* recorder, CommandBatch* batch = nullptr) {
        if (hostScaled || DepthUploadImage(context)) {
            copyStagingThroughDepthUpload(commands, staging, regions, recorder, batch);
            return true;
        }
        std::vector<VkBufferImageCopy> layered(regions.begin(), regions.end());
        for (auto& region : layered) region.imageSubresource.baseArrayLayer = layer;
        context.Function<PFN_vkCmdCopyBufferToImage>("vkCmdCopyBufferToImage")(commands, staging, image, VK_IMAGE_LAYOUT_GENERAL, static_cast<std::uint32_t>(layered.size()), layered.data());
        return false;
    }

    void CopyDepthTo(const std::shared_ptr<StorageTexture>& storage) {
        ApplyFastClear();
        copyPlane(depthPlane, storage, false, true);
    }

    void CopyStencilTo(const std::shared_ptr<StorageTexture>& storage) {
        ApplyFastClear();
        copyPlane(stencilPlane, storage, true, true);
    }

    bool Covers(const StorageTexture& candidate) const {
        return CoversPlane(candidate, false) || CoversPlane(candidate, true);
    }

    bool StoreBackCovering(const StorageTexture& candidate, bool keepClear) {
        for (const bool stencil : {false, true}) {
            const auto aspect = stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_DEPTH_BIT;
            if (!CoversPlane(candidate, stencil) || !readsPlaneLayout(*this, candidate.Descriptor(), 0, aspect)) continue;
            if (keepClear && ((pendingClear | replacementClear) & aspect) != 0u) return false;
            auto& plane = stencil ? stencilPlane : depthPlane;
            const auto source = std::const_pointer_cast<StorageTexture>(candidate.shared_from_this());
            copyPlane(plane, source, stencil, false);
            ForgetClear(aspect);
            replacementClear &= ~aspect;
            written = ++depthWrites;
            NoteHostWrite();
            return true;
        }
        return false;
    }

    void StoreForeignStencil(bool cleared) {
        if (StorageTexture::EightBitWrites() == stencilWritesSeen) return;
        const bool clearing = cleared || (pendingClear & VK_IMAGE_ASPECT_STENCIL_BIT) != 0u;
        if (stencilStale && !clearing) return;
        const auto bytes = static_cast<std::size_t>(StencilMirrorBytes());
        const auto storage = StorageTexture::FindPending(target.stencilAddress, bytes);
        if (storage == nullptr || storage == stencilMirror.storage || (stencilMirror.storage != nullptr && stencilMirror.storage->Dirty() && GuestMemory::Watched(target.stencilAddress, bytes)) || (stencilTaken.lock() == storage && stencilTakenVersion == storage->Version()) || storage->Descriptor().width != target.extent.width || storage->Descriptor().height != target.extent.height || readsPlaneLayout(*this, storage->Descriptor(), 0, VK_IMAGE_ASPECT_STENCIL_BIT)) return;
        Syncing guard{syncing};
        if (!StorageTexture::FlushPending(target.stencilAddress, bytes, stencilMirror.storage.get(), "stencil plane sync", PublishScope::None)) return;
        if (!clearing) {
            unloadedPlanes |= VK_IMAGE_ASPECT_STENCIL_BIT;
            return;
        }
        GuestMemory::CollectWrites(target.stencilAddress, bytes);
        NoteStencilStored(GuestMemory::TrackerGeneration());
    }

    void TakeStencilStorage(bool cleared) {
        if (target.samples != 1 || target.stencilAddress == 0) return;
        const auto writes = StorageTexture::EightBitWrites();
        if (writes == stencilWritesSeen) return;
        stencilWritesSeen = writes;
        const auto bytes = DepthPlaneBytes(target, 1u);
        auto storage = StorageTexture::FindPending(target.stencilAddress, bytes);
        if (storage == nullptr || storage == stencilMirror.storage || storage->Device() != context.device) return;
        const auto& described = storage->Descriptor();
        const auto format = ResolveTextureFormat(described.format);
        if (described.baseAddress != target.stencilAddress || described.width != target.extent.width || described.height != target.extent.height || (format != VK_FORMAT_R8_UINT && format != VK_FORMAT_R8_UNORM)) return;
        if (stencilTaken.lock() == storage && stencilTakenVersion == storage->Version()) return;
        storage->Refresh();
        if (!cleared) copyPlane(stencilPlane, storage, true, false, Recorder::Active() == nullptr);
        stencilTaken = storage;
        stencilTakenVersion = storage->Version();
        written = ++depthWrites;
        NoteHostWrite();
    }

    void TakeStorage() {
        if (target.samples != 1) return;
        if ((pendingClear & VK_IMAGE_ASPECT_DEPTH_BIT) != 0) return;
        const bool d16 = target.format == VK_FORMAT_D16_UNORM || target.format == VK_FORMAT_D16_UNORM_S8_UINT;
        const auto bytes = DepthPlaneBytes(target, d16 ? 2u : 4u);
        auto storage = StorageTexture::FindPending(target.address, bytes);
        if (storage == nullptr) storage = StorageTexture::FindLive(target.address, bytes);
        if (storage == nullptr || !storageFits(target, storage->Descriptor())) return;
        if (!readsPlaneLayout(*this, storage->Descriptor(), 0, VK_IMAGE_ASPECT_DEPTH_BIT)) {
            StorePendingImages(mirrorResource(target));
            if (StorageTexture::FindPending(target.address, bytes) != storage) {
                unloadedPlanes |= VK_IMAGE_ASPECT_DEPTH_BIT;
                return;
            }
        }
        storage->Refresh();
        if (fallbackDepthFormat(target.format, hostFormat)) {
            copyPlaneConverted(depthPlane, storage, true, RecorderFor(context) == nullptr, nullptr);
            ForgetClear(VK_IMAGE_ASPECT_DEPTH_BIT);
            return;
        }
        const bool direct = !hostScaled && !storage->IsScaled() && DirectDepthCopy(context, hostFormat, VK_IMAGE_ASPECT_DEPTH_BIT, storage->ImageFormat());
        if (!direct && depthPlane.staging == nullptr) depthPlane.staging = std::make_shared<DeviceBuffer>(context, static_cast<std::size_t>(target.extent.width) * target.extent.height * (d16 ? 2u : 4u), VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        auto* recorder = RecorderFor(context);
        std::unique_ptr<CommandBatch> batch;
        if (recorder == nullptr) batch = std::make_unique<CommandBatch>(context);
        const auto commands = recorder != nullptr ? recorder->Commands(PassBreak::Copy) : batch->Handle();
        if (recorder != nullptr) {
            recorder->Keep(storage);
            if (depthPlane.staging != nullptr) recorder->Keep(depthPlane.staging, depthPlane.staging->Size());
        } else {
            batch->Keep(storage);
            if (depthPlane.staging != nullptr) batch->Keep(depthPlane.staging);
        }
        VkBufferImageCopy depthRegion{0, 0, 0, {VK_IMAGE_ASPECT_DEPTH_BIT, 0, layer, 1}, {0, 0, 0}, {target.extent.width, target.extent.height, 1}};
        VkBufferImageCopy colorRegion = depthRegion;
        colorRegion.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        if (direct) {
            const VkImageCopy copy{{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {VK_IMAGE_ASPECT_DEPTH_BIT, 0, layer, 1}, {0, 0, 0}, {target.extent.width, target.extent.height, 1}};
            const bool discarding = target.stencilAddress == 0;
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
            if (discarding) {
                VkImageMemoryBarrier discard{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
                discard.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                discard.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                discard.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
                discard.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                discard.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                discard.image = image;
                discard.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, layer, 1};
                const auto barrier = context.Resolved(&DeviceFunctions::cmdPipelineBarrier, "vkCmdPipelineBarrier");
                barrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &discard);
                context.Function<PFN_vkCmdCopyImage>("vkCmdCopyImage")(commands, storage->Image(), VK_IMAGE_LAYOUT_GENERAL, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
                VkImageMemoryBarrier toGeneral = discard;
                toGeneral.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                toGeneral.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
                toGeneral.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
                toGeneral.newLayout = VK_IMAGE_LAYOUT_GENERAL;
                barrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &toGeneral);
            } else {
                context.Function<PFN_vkCmdCopyImage>("vkCmdCopyImage")(commands, storage->Image(), VK_IMAGE_LAYOUT_GENERAL, image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
                RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
            }
            directDepthCopies.fetch_add(1, std::memory_order_relaxed);
            if (batch) batch->SubmitAndWait();
            else Recorder::CountBarriers(Recorder::CommandClass::Copy, discarding ? 3 : 2);
            return;
        }
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        storage->CopyHostImageToBuffer(commands, depthPlane.staging->Handle(), std::span(&colorRegion, 1), recorder, batch.get(), VK_IMAGE_LAYOUT_GENERAL);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
        if (hostScaled) {
            copyStagingThroughDepthUpload(commands, depthPlane.staging->Handle(), std::span(&depthRegion, 1), recorder, batch.get());
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
        } else if (target.stencilAddress == 0) {
            VkImageMemoryBarrier discard{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            discard.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            discard.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            discard.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            discard.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            discard.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            discard.image = image;
            discard.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, layer, 1};
            const auto barrier = context.Resolved(&DeviceFunctions::cmdPipelineBarrier, "vkCmdPipelineBarrier");
            barrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &discard);
            context.Function<PFN_vkCmdCopyBufferToImage>("vkCmdCopyBufferToImage")(commands, depthPlane.staging->Handle(), image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &depthRegion);
            VkImageMemoryBarrier toGeneral = discard;
            toGeneral.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            toGeneral.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
            toGeneral.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            toGeneral.newLayout = VK_IMAGE_LAYOUT_GENERAL;
            barrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &toGeneral);
        } else {
            context.Function<PFN_vkCmdCopyBufferToImage>("vkCmdCopyBufferToImage")(commands, depthPlane.staging->Handle(), image, VK_IMAGE_LAYOUT_GENERAL, 1, &depthRegion);
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
        }
        if (batch) batch->SubmitAndWait();
        else Recorder::CountBarriers(Recorder::CommandClass::Copy, target.stencilAddress == 0 ? 4 : 3);
        ForgetClear(VK_IMAGE_ASPECT_DEPTH_BIT);
    }

    std::shared_ptr<StorageTexture> Mirror(const GuestTextureResource& resource) {
        if (mirrorPlane.storage == nullptr) {
            mirrorPlane.storage = StorageTexture::Create(context, *context.detiler, resource, 0);
            observeMirror(mirrorPlane.storage);
            ++mirrorEpoch;
        }
        return mirrorPlane.storage;
    }

    bool StoresUnits(const StorageTexture& mirror) const {
        return mirror.BlockUnits() && mirror.TrackedUnits() == staleUnits.size();
    }

    std::shared_ptr<StorageTexture> StoreDepthPlane(const GuestTextureResource& resource, std::vector<bool>& units) {
        ApplyFastClear();
        auto mirror = Mirror(resource);
        auto& counters = depthPlaneStoreCounters();
        ++counters.stores;
        const auto planeBytes = mirror->GuestBytes();
        if (!StoresUnits(*mirror)) {
            units.assign(units.size(), true);
            copyPlane(mirrorPlane, mirror, false, true, true);
            mirror->MarkWholeWritten(depthPosition);
            counters.units += units.size();
            counters.bytes += planeBytes;
            return mirror;
        }
        const auto rects = mirror->UnitRects(units);
        copyPlane(mirrorPlane, mirror, false, true, true, &rects);
        mirror->MarkUnitsWritten(units, depthPosition);
        for (std::size_t unit = 0; unit < units.size(); ++unit) {
            if (!units[unit]) continue;
            ++counters.units;
            counters.bytes += std::min<std::uint64_t>(unitBytes, planeBytes - unit * unitBytes);
        }
        return mirror;
    }

    void SizeUnits(std::uint64_t bytesOfPlane) {
        planeBytes = bytesOfPlane;
        static const bool whole = std::getenv("APS5_DEPTH_PLANE_WHOLE_STORE") != nullptr;
        const std::uint64_t bytes = !whole && !target.gcnTileMode.has_value() && target.address % 65536u == 0 ? std::uint64_t{65536} : std::max<std::uint64_t>(planeBytes, 1u);
        const auto count = static_cast<std::size_t>(std::max<std::uint64_t>((planeBytes + bytes - 1u) / bytes, 1u));
        if (unitBytes == bytes && staleUnits.size() == count) return;
        unitBytes = bytes;
        staleUnits.assign(count, false);
        staleCount = 0;
        unitGeneration.assign(count, 0);
        unitDrawn.assign(count, 0);
        guestSnapshot = std::make_shared<GuestSnapshot>();
        unitBacking.assign(count, 0);
        backingGeneration = 0;
    }

    const StorageTexture* MirrorStorage() const {
        return mirrorPlane.storage.get();
    }

    bool AnyStale() const {
        return staleCount != 0;
    }

    void NoteDepthWork() {
        depthMark = nextPlaneSerial();
        depthWrittenAt = GuestMemory::TrackerGeneration();
        writtenSinceClear = true;
        depthPosition = AgcDriver::DriverDetail::DrawPipeline::StreamPosition();
    }

    bool AllStale() const {
        return staleCount != 0 && staleCount == staleUnits.size();
    }

    void MarkAllStale(std::uint64_t planeBytes) {
        SizeUnits(planeBytes);
        const bool raised = staleCount != staleUnits.size();
        staleUnits.assign(staleUnits.size(), true);
        staleCount = staleUnits.size();
        if (raised) noteDepthProducer();
    }

    void NoteDrawn(std::uint64_t order) {
        unitDrawn.assign(staleUnits.size(), order);
    }

    void ClearStale() {
        staleUnits.assign(staleUnits.size(), false);
        staleCount = 0;
    }

    void ClearStale(const std::vector<bool>& units) {
        for (std::size_t unit = 0; unit < units.size() && unit < staleUnits.size(); ++unit) {
            if (!units[unit] || !staleUnits[unit]) continue;
            staleUnits[unit] = false;
            --staleCount;
        }
    }

    bool AnyStaleIn(std::uint64_t planeBytes, std::uint64_t begin, std::uint64_t end) const {
        const auto plane = target.address;
        if (staleCount == 0u || unitBytes == 0 || begin >= end || begin >= plane + planeBytes || plane >= end) return false;
        const auto from = std::max(begin, plane) - plane;
        const auto to = std::min(end, plane + planeBytes) - plane;
        const auto last = std::min<std::uint64_t>((to - 1u) / unitBytes, staleUnits.size() - 1u);
        for (auto unit = from / unitBytes; unit <= last; ++unit) {
            if (staleUnits[static_cast<std::size_t>(unit)]) return true;
        }
        return false;
    }

    bool ViewsImage(const Texture* texture) const {
        return texture != nullptr && std::any_of(textures.begin(), textures.end(), [&](const auto& entry) { return entry.second.get() == texture; });
    }

    VkImageAspectFlags PendingClearAspects() const {
        VkImageAspectFlags aspects = pendingClear;
        if (!sampling.refusal.empty()) return aspects;
        if (clearPending || clearGeneration != 0u) aspects |= clearAspects;
        if (stencilClearGeneration != 0u) aspects |= VK_IMAGE_ASPECT_STENCIL_BIT;
        return aspects;
    }

    void NoteClearRaised(VkImageAspectFlags before) const {
        if ((PendingClearAspects() & ~before) != 0u) noteDepthProducer();
    }

    std::pair<std::uint64_t, std::uint64_t> ClearedPlaneRange(bool stencil) const {
        const std::size_t index = stencil ? 2u : 0u;
        if (samplingActive && index < sampling.initial.size()) return {sampling.initial[index].address, sampling.initial[index].address + sampling.initial[index].bytes};
        if (stencil) return target.stencilAddress != 0u ? staleStencilRange(*this) : std::pair<std::uint64_t, std::uint64_t>{};
        return {target.address, target.address + (target.samples == 1u ? MirrorBytes() : depthBytes())};
    }

    bool ClearPendingIn(std::uint64_t begin, std::uint64_t end) const {
        const auto aspects = PendingClearAspects();
        const auto touches = [&](bool stencil) {
            const auto [first, last] = ClearedPlaneRange(stencil);
            return first < last && first < end && begin < last;
        };
        return ((aspects & VK_IMAGE_ASPECT_DEPTH_BIT) != 0u && touches(false)) || ((aspects & VK_IMAGE_ASPECT_STENCIL_BIT) != 0u && touches(true));
    }

    std::vector<bool> StaleUnitsIn(std::uint64_t planeBytes, std::uint64_t begin, std::uint64_t end) const {
        std::vector<bool> units(staleUnits.size(), false);
        const auto plane = target.address;
        if (units.empty() || unitBytes == 0 || begin >= end || begin >= plane + planeBytes || plane >= end) return units;
        const auto from = std::max(begin, plane) - plane;
        const auto to = std::min(end, plane + planeBytes) - plane;
        const auto last = std::min<std::uint64_t>((to - 1u) / unitBytes, units.size() - 1u);
        for (auto unit = from / unitBytes; unit <= last; ++unit) units[static_cast<std::size_t>(unit)] = staleUnits[static_cast<std::size_t>(unit)];
        return units;
    }

    std::pair<std::uint64_t, std::uint64_t> UnitHull(const std::vector<bool>& units, std::uint64_t planeBytes) const {
        std::uint64_t first = planeBytes;
        std::uint64_t last = 0;
        for (std::size_t unit = 0; unit < units.size(); ++unit) {
            if (!units[unit]) continue;
            first = std::min<std::uint64_t>(first, unit * unitBytes);
            last = std::max<std::uint64_t>(last, std::min<std::uint64_t>(planeBytes, (unit + 1u) * unitBytes));
        }
        return {target.address + first, target.address + std::max(first, last)};
    }

    void NoteStored(const std::vector<bool>& units, std::uint64_t generation) {
        for (std::size_t unit = 0; unit < units.size() && unit < unitGeneration.size(); ++unit) {
            if (units[unit]) unitGeneration[unit] = generation;
        }
    }

    struct ObservedUnits {
        std::vector<std::byte> plane;
        std::unique_ptr<std::byte[]> packed;
    };

    std::vector<bool> WrittenUnits(const GuestTextureResource& resource, std::uint64_t& generation, ObservedUnits* observed = nullptr) {
        Syncing guard{syncing};
        const auto bytes = static_cast<std::size_t>(MirrorBytes());
        Require(bytes <= std::numeric_limits<std::uint64_t>::max() - resource.baseAddress, "depth memory range overflow");
        SizeUnits(bytes);
        Require(awaitGuestSnapshot(), "depth memory cannot be compared during its write-back completion");
        if (guestSnapshot->bytes.size() != bytes) {
            std::vector<std::byte> baseline(bytes);
            GuestMemory::ReadCommittedCheckedUnsynced(resource.baseAddress, baseline);
            guestSnapshot->bytes.swap(baseline);
        }
        const auto collected = GuestMemory::CollectWrites(resource.baseAddress, bytes);
        generation = GuestMemory::TrackerGeneration();
        std::vector<bool> changed;
        const auto mark = [&](std::size_t unit) {
            if (changed.empty()) changed.assign(unitGeneration.size(), false);
            changed[unit] = true;
        };
        const auto writtenSince = [&](std::uint64_t address, std::size_t length, std::uint64_t since) {
            if (!GuestMemory::WrittenSince(address, length, since)) return false;
            return !GuestMemory::StoredOnlyUnwatchedSince(address, length, since) || !snapshotHolds(address, length);
        };
        if (collected == 0u) {
            for (std::size_t unit = 0; unit < unitGeneration.size(); ++unit) {
                const auto offset = unit * unitBytes;
                const auto address = resource.baseAddress + offset;
                const auto length = static_cast<std::size_t>(std::min<std::uint64_t>(unitBytes, bytes - offset));
                if (GuestMemory::CollectWritesUncached(address, length) != 0u) {
                    if (unitGeneration[unit] != 0u && writtenSince(address, length, unitGeneration[unit])) mark(unit);
                    continue;
                }
                if (unitGeneration[unit] != 0u && GuestMemory::OverwrittenAllSince_nid_no_patch(address, length, unitGeneration[unit])) {
                    mark(unit);
                    continue;
                }
                constexpr std::uint64_t pageBytes = 4096u;
                for (std::size_t page = 0; page < length;) {
                    const auto pageAddress = address + page;
                    const auto pageLength = static_cast<std::size_t>(std::min<std::uint64_t>(length - page, pageBytes - pageAddress % pageBytes));
                    if (GuestMemory::CollectWritesUncached(pageAddress, pageLength) != 0u && unitGeneration[unit] != 0u && writtenSince(pageAddress, pageLength, unitGeneration[unit])) mark(unit);
                    page += pageLength;
                }
                if (GuestMemory::CpuStoredSince(address, length, unitGeneration[unit])) mark(unit);
            }
            generation = GuestMemory::TrackerGeneration();
        } else if (unitGeneration.size() == 1u) {
            if (writtenSince(resource.baseAddress, bytes, unitGeneration[0])) mark(0);
        } else {
            const auto oldest = *std::min_element(unitGeneration.begin(), unitGeneration.end());
            if (oldest == 0u || GuestMemory::WrittenSince(resource.baseAddress, bytes, oldest)) {
                std::vector<std::uint8_t> stamped(unitGeneration.size(), GuestMemory::BlockUnchanged);
                if (GuestMemory::ChangedBlocks(resource.baseAddress, bytes, unitGeneration, stamped)) {
                    for (std::size_t unit = 0; unit < stamped.size(); ++unit) {
                        const auto offset = unit * unitBytes;
                        if (unitGeneration[unit] != 0u && stamped[unit] == GuestMemory::BlockWritten && writtenSince(resource.baseAddress + offset, static_cast<std::size_t>(std::min<std::uint64_t>(unitBytes, bytes - offset)), unitGeneration[unit])) mark(unit);
                    }
                }
            }
        }
        if (collected == 0u) {
            GuestMemory::FlushGpuWrites(resource.baseAddress, bytes);
            Require(awaitGuestSnapshot(), "depth memory cannot be compared during its write-back completion");
            observeComparedUnits(resource.baseAddress, bytes, changed, observed != nullptr ? &observed->plane : nullptr);
        } else if (observed != nullptr && anyUnit(changed)) {
            if (RuntimeSwitches::Set(RuntimeSwitch::NoDepthUnitRead)) {
                observed->plane.resize(bytes);
                GuestMemory::ReadCommittedCheckedUnsynced(resource.baseAddress, observed->plane);
            } else {
                observed->packed = readUnits(resource.baseAddress, changed);
            }
        }
        return changed;
    }

    void StorePendingImages(const GuestTextureResource& resource) {
        const auto bytes = planeBytes != 0 ? planeBytes : DescribeSurface(resource).guestBytes;
        if (!StorageTexture::AnyPendingInside(resource.baseAddress, static_cast<std::size_t>(bytes), mirrorPlane.storage.get())) return;
        struct Syncing {
            bool& flag;
            bool previous;
            ~Syncing() { flag = previous; }
        } guard{syncing, syncing};
        syncing = true;
        static_cast<void>(StorageTexture::FlushPending(resource.baseAddress, static_cast<std::size_t>(bytes), mirrorPlane.storage.get(), "depth plane sync", PublishScope::None));
    }

    std::vector<bool> ChangedBackingUnits() const {
        std::vector<bool> changed(unitBacking.size(), false);
        if (backingGeneration == GuestAllocations::GuestAllocationsGeneration_nid_postfix()) return changed;
        for (std::size_t unit = 0; unit < unitBacking.size(); ++unit) {
            changed[unit] = unitBacking[unit] != 0 && RegisteredBacking(target.address + unit * unitBytes) != unitBacking[unit];
        }
        return changed;
    }

    static constexpr std::uint32_t MemoryLoadRounds = 4;

    struct LoadedUnits {
        std::vector<bool> units;
        std::uint64_t generation = 0u;
        bool inSnapshot = true;

        void Add(const LoadedUnits& next) {
            units.resize(std::max(units.size(), next.units.size()));
            for (std::size_t unit = 0; unit < next.units.size(); ++unit) {
                if (next.units[unit]) units[unit] = true;
            }
            generation = next.generation;
            inSnapshot = inSnapshot && next.inSnapshot;
        }
    };

    void SyncFromMemory(const GuestTextureResource& resource, bool storing = false) {
        static_cast<void>(LoadFromMemory(resource, storing, false));
    }

    void SyncForDraw(const GuestTextureResource& resource, bool depthCleared) {
        LoadedUnits loaded;
        for (std::uint32_t round = 0; round < MemoryLoadRounds; ++round) {
            loaded.Add(LoadFromMemory(resource, false, depthCleared));
            if (!StoredDuringLoad(resource.baseAddress, loaded)) return;
        }
    }

    static std::uint64_t CollectStores(std::uint64_t address, std::size_t bytes) {
        if (GuestMemory::Watched(address, bytes)) GuestMemory::CollectWritesUncached(address, bytes);
        else GuestMemory::CollectWatchedParts(address, bytes);
        return GuestMemory::TrackerGeneration();
    }

    static bool StoredSince(std::uint64_t address, std::size_t bytes, std::uint64_t generation) {
        return GuestMemory::WrittenSince(address, bytes, generation) || GuestMemory::CpuStoredSince(address, bytes, generation);
    }

    bool StoredDuringLoad(std::uint64_t address, const LoadedUnits& loaded) {
        if (!anyUnit(loaded.units)) return false;
        const auto now = CollectStores(address, static_cast<std::size_t>(planeBytes));
        bool missed = false;
        for (std::size_t unit = 0; unit < loaded.units.size(); ++unit) {
            if (!loaded.units[unit] || !StoredSince(address + unit * unitBytes, unitLength(unit), loaded.generation)) continue;
            if (loaded.inSnapshot && snapshotHolds(address + unit * unitBytes, unitLength(unit))) unitGeneration[unit] = now;
            else missed = true;
        }
        return missed;
    }

    LoadedUnits LoadFromMemory(const GuestTextureResource& resource, bool storing, bool depthCleared) {
        StorePendingImages(resource);
        Syncing guard{syncing};
        std::uint64_t generation = 0;
        ObservedUnits observed;
        auto changed = WrittenUnits(resource, generation, &observed);
        if ((unloadedPlanes & VK_IMAGE_ASPECT_DEPTH_BIT) != 0) {
            changed.assign(unitGeneration.size(), true);
            observed.packed.reset();
            observed.plane.resize(static_cast<std::size_t>(planeBytes));
            GuestMemory::FlushGpuWrites(resource.baseAddress, observed.plane.size());
            GuestMemory::ReadCommittedCheckedUnsynced(resource.baseAddress, observed.plane);
        }
        // The registry generation moves on every mapping mutation, so an unchanged value means every recorded backing is still current. Read it before the lookups: a mutation racing them leaves the stored value old and the next sync refreshes again.
        if (const auto registryGeneration = GuestAllocations::GuestAllocationsGeneration_nid_postfix(); registryGeneration != backingGeneration) {
            for (std::size_t unit = 0; unit < unitBacking.size(); ++unit) unitBacking[unit] = RegisteredBacking(target.address + unit * unitBytes);
            backingGeneration = registryGeneration;
        }
        const bool clearing = (pendingClear & VK_IMAGE_ASPECT_DEPTH_BIT) != 0;
        if (depthCleared || (clearing && !storing) || !anyUnit(changed)) {
            commitGuestSnapshot(changed, observed);
            unitGeneration.assign(unitGeneration.size(), generation);
            unloadedPlanes &= ~VK_IMAGE_ASPECT_DEPTH_BIT;
            return {std::move(changed), generation};
        }
        StorageTexture::NoteRefreshWork();
        if (clearing) {
            ClearStale();
            ForgetClear(VK_IMAGE_ASPECT_DEPTH_BIT);
        } else {
            ClearStale(changed);
        }
        if (mirrorPlane.storage == nullptr) {
            static_cast<void>(Mirror(resource));
        } else {
            static_cast<void>(mirrorPlane.storage->Refresh());
        }
        unitGeneration.assign(unitGeneration.size(), generation);
        const auto mirror = mirrorPlane.storage;
        static const bool fromAlias = std::getenv("APS5_NO_DEPTH_FROM_ALIAS") == nullptr;
        if (fromAlias && StoresUnits(*mirror)) {
            if (const auto writers = StorageTexture::DepthPlaneWriters(*mirror, changed); !writers.empty()) {
                auto rest = changed;
                for (const auto& [writer, units] : writers) {
                    for (std::size_t unit = 0; unit < units.size(); ++unit) {
                        if (units[unit]) rest[unit] = false;
                    }
                }
                if (anyUnit(rest)) {
                    const auto rects = mirror->UnitRects(rest);
                    copyPlane(mirrorPlane, mirror, false, false, true, &rects);
                }
                for (const auto& [writer, units] : writers) {
                    const auto rects = writer->UnitRects(units);
                    copyPlane(mirrorPlane, writer, false, false, true, &rects);
                }
                unloadedPlanes &= ~VK_IMAGE_ASPECT_DEPTH_BIT;
                written = ++depthWrites;
                return {std::move(changed), generation, false};
            }
        }
        if (StoresUnits(*mirror)) {
            const auto rects = mirror->UnitRects(changed);
            copyPlane(mirrorPlane, mirror, false, false, true, &rects);
        } else {
            ClearStale();
            copyPlane(mirrorPlane, mirror, false, false, true);
        }
        commitGuestSnapshot(changed, observed);
        unloadedPlanes &= ~VK_IMAGE_ASPECT_DEPTH_BIT;
        written = ++depthWrites;
        return {std::move(changed), generation};
    }

    void DropMirror() {
        mirrorPlane = {};
    }

    bool StencilMirrorable() const {
        return stencilMirrorable(target);
    }

    void SyncStencilFromMemory(const GuestTextureResource& resource) {
        static_cast<void>(LoadStencilFromMemory(resource));
    }

    void SyncStencilForDraw(const GuestTextureResource& resource) {
        for (std::uint32_t round = 0; round < MemoryLoadRounds; ++round) {
            if (!LoadStencilFromMemory(resource) || !StencilStoredDuringLoad(resource.baseAddress)) return;
        }
    }

    bool StencilStoredDuringLoad(std::uint64_t address) {
        const auto bytes = static_cast<std::size_t>(StencilMirrorBytes());
        const auto now = CollectStores(address, bytes);
        if (!StoredSince(address, bytes, stencilGeneration)) return false;
        if (stencilBaseline.size() != bytes || !GuestMemory::EqualsCommittedUnsynced(address, stencilBaseline)) return true;
        stencilGeneration = now;
        return false;
    }

    bool LoadStencilFromMemory(const GuestTextureResource& resource) {
        const auto bytes = static_cast<std::size_t>(StencilMirrorBytes());
        const bool watched = GuestMemory::Watched(resource.baseAddress, bytes);
        if (!watched) {
            Syncing guard{syncing};
            GuestMemory::FlushGpuWrites(resource.baseAddress, bytes);
            GuestMemory::CollectWatchedParts(resource.baseAddress, bytes);
        }
        GuestMemory::CollectWrites(resource.baseAddress, bytes);
        const auto generation = GuestMemory::TrackerGeneration();
        const auto previouslyUnloaded = unloadedPlanes;
        const bool changed = (unloadedPlanes & VK_IMAGE_ASPECT_STENCIL_BIT) != 0 || StencilWrittenSinceBaseline(resource.baseAddress, bytes);
        unloadedPlanes &= ~VK_IMAGE_ASPECT_STENCIL_BIT;
        const auto previousGeneration = stencilGeneration;
        stencilGeneration = generation;
        if (!changed || (pendingClear & VK_IMAGE_ASPECT_STENCIL_BIT) != 0) return false;
        auto previousBaseline = std::move(stencilBaseline);
        const bool previousStale = stencilStale;
        try {
            stencilStale = false;
            TakeStencilBaseline();
            StorageTexture::NoteRefreshWork();
            {
                struct Syncing {
                    bool& flag;
                    ~Syncing() { flag = false; }
                } guard{syncing};
                syncing = true;
                if (stencilMirror.storage == nullptr) stencilMirror.storage = StorageTexture::Create(context, *context.detiler, resource, 0);
                else static_cast<void>(stencilMirror.storage->Refresh());
            }
            copyPlane(stencilMirror, stencilMirror.storage, true, false, true);
        } catch (...) {
            stencilMirror = {};
            stencilBaseline = std::move(previousBaseline);
            stencilGeneration = previousGeneration;
            stencilStale = previousStale;
            unloadedPlanes = previouslyUnloaded;
            throw;
        }
        written = ++depthWrites;
        return true;
    }

    std::shared_ptr<StorageTexture> StoreStencilPlane(const GuestTextureResource& resource) {
        ApplyFastClear();
        if (stencilMirror.storage == nullptr) stencilMirror.storage = StorageTexture::Create(context, *context.detiler, resource, 0);
        copyPlane(stencilMirror, stencilMirror.storage, true, true, true);
        const auto bytes = static_cast<std::size_t>(StencilMirrorBytes());
        const auto taken = stencilTaken.lock();
        const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> stored{{{target.stencilAddress, target.stencilAddress + bytes}}};
        const bool readBetween = taken != nullptr && AgcDriver::DriverDetail::DrawPipeline::HeldReads(target.stencilAddress, bytes, stencilPosition, taken->WritePosition());
        if (taken != nullptr && !readBetween && stencilTakenVersion == taken->Version() && StorageTexture::FindPending(target.stencilAddress, bytes) == taken && StorageTexture::DiscardPendingCovered(stored, stencilMirror.storage.get()) != 0) taken->ForgetUpload();
        stencilMirror.storage->MarkWholeWritten(stencilPosition);
        stencilStale = false;
        return stencilMirror.storage;
    }

    bool StencilWrittenSinceBaseline(std::uint64_t begin, std::size_t bytes) {
        const bool compared = stencilBaseline.size() == bytes;
        if (GuestMemory::Watched(begin, bytes)) {
            if (stencilGeneration == 0u || !GuestMemory::WrittenSince(begin, bytes, stencilGeneration)) return false;
            if (!compared) return !GuestMemory::OnlyRewatchedSince(begin, bytes, stencilGeneration);
            if (!GuestMemory::StoredOnlyUnwatchedSince(begin, bytes, stencilGeneration)) return true;
            if (GuestMemory::EqualsCommittedUnsynced(begin, stencilBaseline)) return false;
            Syncing guard{syncing};
            GuestMemory::FlushGpuWrites(begin, bytes);
        }
        return (compared && !GuestMemory::EqualsCommittedUnsynced(begin, stencilBaseline)) || GuestMemory::CpuStoredSince(begin, bytes, stencilGeneration);
    }

    void NoteStencilStored(std::uint64_t generation) {
        stencilGeneration = generation;
        if (StencilMirrorable()) TakeStencilBaseline();
    }

    VkImageAspectFlags unloadedPlanes = 0;
    bool writtenSinceClear = false;
    bool stencilWrittenSinceClear = false;
    bool stencilStale = false;
    std::uint64_t stencilGeneration = 0;
    std::vector<std::byte> stencilBaseline;

    bool GuestSnapshotReady() {
        return guestSnapshot == nullptr || awaitGuestSnapshot();
    }

    std::vector<bool> staleUnits;
    std::size_t staleCount = 0;
    std::uint64_t depthMark = 0;
    std::uint64_t stencilMark = 0;
    std::uint64_t depthWrittenAt = 0;
    std::uint64_t stencilWrittenAt = 0;
    std::uint64_t depthPosition = 0;
    std::uint64_t stencilPosition = 0;
    std::vector<std::uint64_t> unitBacking;
    std::uint64_t backingGeneration = 0;
    std::vector<std::uint64_t> unitGeneration;
    std::vector<std::uint64_t> unitDrawn;
    std::uint64_t unitBytes = 0;
    std::uint64_t planeBytes = 0;
    std::uint64_t settledZeroMarks = 0;
    bool syncing = false;
    std::uint64_t scannedEpoch = 0;
    mutable std::uint64_t mirrorBytes = 0;
    mutable std::uint64_t stencilMirrorBytes = 0;

    std::uint64_t MirrorBytes() const;
    std::uint64_t StencilMirrorBytes() const;

    const Context context;
    const DepthTarget target;
    DepthTarget htileTarget = target;
    const VkFormat hostFormat;
    VkExtent2D hostExtent{};
    bool hostScaled = false;
    const std::uint32_t layer;
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    std::shared_ptr<std::atomic<bool>> active = std::make_shared<std::atomic<bool>>(true);
    bool sampleable = true;
    bool samplingActive = false;
    bool htilePartlyFilled = false;
    DepthSamplingState sampling;
    mutable std::vector<GuestMemory::GpuUseObservation> samplingObservations;
    bool clearPending = false;
    std::uint64_t clearGeneration = 0u;
    bool clearCompletionQueued = false;
    std::uint32_t clearDispatchesPending = 0u;
    VkImageAspectFlags clearAspects = 0u;
    std::optional<std::uint32_t> clearPattern;
    std::uint64_t clearFillNote = 0u;
    std::uint64_t clearFillFloor = 0u;
    std::array<std::uint64_t, 3> clearPlaneGeneration{};
    bool clearStored = false;
    std::uint64_t stencilClearGeneration = 0u;
    std::optional<std::uint8_t> stencilClearValue;
    std::uint64_t stencilFillNote = 0u;
    std::uint64_t stencilFillFloor = 0u;
    bool stencilStored = false;
    bool expanded = false;
    std::uint32_t renderControl = 0u;
    std::shared_ptr<OwnedImage> owned;
    std::shared_ptr<OwnedImage> sampleShadow;
    bool useSampleShadow = false;
    bool directSampled = false;
    VkRenderPass stencilClearPass = VK_NULL_HANDLE;
    VkFramebuffer stencilClearFb = VK_NULL_HANDLE;
    std::uint64_t sampleShadowWritten = 0u;
    bool sampleShadowStencil = false;
    struct CroppedShadow {
        VkExtent2D extent{};
        std::shared_ptr<OwnedImage> image;
        std::uint64_t written = 0u;
        bool stencil = false;
        std::vector<std::array<std::uint32_t, 13>> keys;
    };
    static constexpr std::size_t maxCroppedShadows = 4u;
    std::vector<CroppedShadow> croppedShadows;

private:
    struct PublicationPlane {
        static constexpr std::size_t PageBytes = 4096u;
        static constexpr std::size_t Repeated = std::numeric_limits<std::size_t>::max();
        GuestMemory::UnchangedQuery range;
        std::vector<std::uint32_t> words;
        std::vector<std::size_t> starts;
        std::vector<std::byte> stored;

        std::byte Byte(std::size_t offset) const {
            const auto page = offset / PageBytes;
            if (starts[page] != Repeated) return stored[starts[page] + offset % PageBytes];
            return static_cast<std::byte>(words[page] >> (offset % 4u * 8u));
        }

        std::vector<std::byte> Expand() const {
            return ExpandPagedSnapshot(range.bytes, words, starts, stored, PageBytes, Repeated);
        }
    };
    std::vector<PublicationPlane> publication;
    bool publicationInProgress = false;
    bool publicationFailed = false;
    std::exception_ptr publicationFailure;

    void capturePublication() {
        if ((target.format != VK_FORMAT_D32_SFLOAT_S8_UINT && target.format != VK_FORMAT_D32_SFLOAT) || context.detiler == nullptr) return;
        try {
            const auto lease = GuestAllocations::GuestAllocationsAcquireAll_nid_postfix();
            CheckCurrent();
            std::vector<PublicationPlane> captured;
            for (const auto& range : sampling.initial) captured.push_back(CapturePublication(range));
            for (const auto& plane : captured) {
                Require(unchangedCollectedMapped(plane.range, plane.range.generation), "guest writes raced native multisample depth publication capture");
                Require(unchangedMapped(plane.range, plane.range.generation), "guest writes raced native multisample depth publication capture");
            }
            for (const auto& range : sampling.initial) Require(collectMappedWrites(range) != 0u, "guest writes raced native multisample depth publication capture");
            Require(storesUnchangedAllMapped(sampling.initial), "guest writes raced native multisample depth publication capture");
            publication = std::move(captured);
        } catch (...) {
            publicationFailure = std::current_exception();
            publication.clear();
        }
    }

    std::unique_ptr<Buffer> readBackSamples(VkImageAspectFlagBits aspect, std::uint64_t elements) {
        const bool depth = aspect == VK_IMAGE_ASPECT_DEPTH_BIT;
        const auto linearBytes = (elements * (depth ? 4u : 1u) + 3u) & ~std::uint64_t{3u};
        Require(linearBytes <= context.limits.maxStorageBufferRange, "native multisample depth publication exceeds the device's readback range");
        auto linear = std::make_unique<Buffer>(context, static_cast<std::size_t>(linearBytes), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        VkImageView arrayView = VK_NULL_HANDLE;
        try {
            VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            info.image = useSampleShadow ? sampleShadow->image : image;
            info.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
            info.format = hostFormat;
            info.subresourceRange = {static_cast<VkImageAspectFlags>(aspect), 0u, 1u, 0u, 1u};
            Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &info, nullptr, &arrayView), "vkCreateImageView depth publication");
            CommandBatch batch(context);
            constexpr VkAccessFlags writes = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT;
            RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, writes, VK_ACCESS_SHADER_READ_BIT);
            context.detiler->DispatchMultisampleReadback(batch.Handle(), depth ? VK_FORMAT_D32_SFLOAT : VK_FORMAT_R8_UINT, linear->Handle(), 0u, linearBytes, arrayView, target.extent.width, target.extent.height, 1u, target.samples, 0u, static_cast<std::uint32_t>(elements));
            RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
            batch.SubmitAndWait();
        } catch (...) {
            if (arrayView != VK_NULL_HANDLE) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, arrayView, nullptr);
            throw;
        }
        context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, arrayView, nullptr);
        linear->Invalidate();
        return linear;
    }

    PublicationPlane CapturePublication(const GuestMemory::UnchangedQuery& range) {
        PublicationPlane plane;
        plane.range = range;
        plane.range.generation = collectMappedWrites(range);
        const auto parts = mappedParts(range);
        const auto pages = (range.bytes + PublicationPlane::PageBytes - 1u) / PublicationPlane::PageBytes;
        plane.words.assign(pages, 0u);
        plane.starts.assign(pages, PublicationPlane::Repeated);
        std::array<std::byte, PublicationPlane::PageBytes> page;
        for (std::size_t index = 0u; index < pages; ++index) {
            const auto first = index * PublicationPlane::PageBytes;
            const auto length = std::min(PublicationPlane::PageBytes, range.bytes - first);
            const auto pageBegin = range.address + first;
            const auto pageEnd = pageBegin + length;
            bool mapped = false;
            page.fill(std::byte{0});
            for (const auto& part : parts) {
                const auto begin = std::max(part.address, pageBegin);
                const auto end = std::min(part.address + part.bytes, pageEnd);
                if (begin >= end) continue;
                mapped = true;
                GuestMemory::CopyGuestBytes(page.data() + (begin - pageBegin), reinterpret_cast<const void*>(begin), end - begin);
            }
            if (!mapped) continue;
            if (length <= 4u || std::equal(page.begin() + 4u, page.begin() + length, page.begin())) {
                std::memcpy(&plane.words[index], page.data(), std::min<std::size_t>(length, 4u));
            } else {
                plane.starts[index] = plane.stored.size();
                plane.stored.insert(plane.stored.end(), page.begin(), page.begin() + length);
            }
        }
        Require(unchangedCollectedMapped(range, plane.range.generation) && unchangedMapped(range, plane.range.generation), "guest writes raced native multisample depth publication capture");
        return plane;
    }

    void RebasePublication(std::size_t index) {
        if (publication.empty()) return;
        try {
            const auto& range = sampling.initial[index];
            auto& kept = publication[index];
            if (kept.range.address == range.address && kept.range.bytes == range.bytes) {
                const auto generation = collectMappedWrites(range);
                if (generation != 0u && unchangedCollectedMapped(range, kept.range.generation) && unchangedMapped(range, kept.range.generation)) {
                    kept.range = range;
                    kept.range.generation = generation;
                    return;
                }
            }
            publication[index] = CapturePublication(range);
        } catch (...) {
            publicationFailure = std::current_exception();
            publication.clear();
        }
    }

    struct PlaneStorage {
        std::shared_ptr<StorageTexture> storage;
        std::vector<std::weak_ptr<StorageTexture>> replaced;
        std::shared_ptr<DeviceBuffer> staging;
        std::shared_ptr<DeviceBuffer> conversion;
    };
    struct StencilCopy {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        std::unique_ptr<DeviceBuffer> staging;
        std::map<std::array<std::uint32_t, 13>, std::shared_ptr<Texture>> textures;
        std::uint64_t written = 0;
        bool filled = false;
    };
    struct Syncing {
        bool& flag;
        bool previous;
        explicit Syncing(bool& flag) : flag(flag), previous(flag) { flag = true; }
        ~Syncing() { flag = previous; }
    };
    struct GuestSnapshot {
        std::vector<std::byte> bytes;
        std::shared_ptr<TextureWriteBackObserver> writeBacks;
    };
    std::shared_ptr<GuestSnapshot> guestSnapshot;

    void observeMirror(const std::shared_ptr<StorageTexture>& mirror) {
        if (!guestSnapshot->writeBacks) {
            guestSnapshot->writeBacks = std::make_shared<TextureWriteBackObserver>([snapshot = std::weak_ptr(guestSnapshot), address = target.address](std::uint64_t begin, std::span<const std::byte> bytes) {
                const auto alive = snapshot.lock();
                if (alive == nullptr || begin < address || begin - address > alive->bytes.size() || bytes.size() > alive->bytes.size() - (begin - address)) return;
                std::memcpy(alive->bytes.data() + (begin - address), bytes.data(), bytes.size());
            });
        }
        mirror->ShareWriteBackObserver(guestSnapshot->writeBacks);
    }

    bool awaitGuestSnapshot() {
        const auto writes = guestSnapshot->writeBacks;
        return !writes || writes->Await();
    }

    bool snapshotHolds(std::uint64_t address, std::size_t bytes) {
        GuestMemory::FlushGpuWrites(address, bytes);
        Require(awaitGuestSnapshot(), "depth memory cannot be compared during its write-back completion");
        return GuestMemory::EqualsCommittedUnsynced(address, std::span<const std::byte>(guestSnapshot->bytes).subspan(static_cast<std::size_t>(address - target.address), bytes));
    }

    std::size_t unitLength(std::size_t unit) const {
        return static_cast<std::size_t>(std::min<std::uint64_t>(unitBytes, planeBytes - unit * unitBytes));
    }

    std::unique_ptr<std::byte[]> readUnits(std::uint64_t address, const std::vector<bool>& units) const {
        const auto count = static_cast<std::size_t>(std::count(units.begin(), units.end(), true));
        auto packed = std::make_unique_for_overwrite<std::byte[]>(count * static_cast<std::size_t>(unitBytes));
        auto* next = packed.get();
        for (std::size_t unit = 0; unit < units.size(); ++unit) {
            if (!units[unit]) continue;
            const auto length = unitLength(unit);
            GuestMemory::ReadCommittedCheckedUnsynced(address + unit * unitBytes, {next, length});
            next += length;
        }
        return packed;
    }

    void commitGuestSnapshot(const std::vector<bool>& units, const ObservedUnits& observed) {
        const auto* packed = observed.packed.get();
        for (std::size_t unit = 0; unit < units.size(); ++unit) {
            if (!units[unit]) continue;
            const auto offset = static_cast<std::size_t>(unit * unitBytes);
            const auto length = unitLength(unit);
            std::memcpy(guestSnapshot->bytes.data() + offset, packed != nullptr ? packed : observed.plane.data() + offset, length);
            if (packed != nullptr) packed += length;
        }
    }

    void observeComparedUnits(std::uint64_t address, std::size_t bytes, std::vector<bool>& changed, std::vector<std::byte>* observed);

    std::map<std::array<std::uint32_t, 13>, std::shared_ptr<Texture>> textures;
    struct FirstSampleTextures {
        FirstSampleTextures(const Context& context, VkFormat format, VkExtent2D extent) : copy(context, format, extent) {}
        FirstSampleCopy copy;
        std::map<std::array<std::uint32_t, 4>, std::shared_ptr<Texture>> textures;
    };
    std::shared_ptr<FirstSampleTextures> firstSample;
    PlaneStorage depthPlane;
    PlaneStorage stencilPlane;
    std::weak_ptr<StorageTexture> stencilTaken;
    std::uint64_t stencilTakenVersion = 0;
    std::uint64_t stencilWritesSeen = 0;
    std::uint64_t depthMemory = 0;
    std::uint64_t stencilMemory = 0;
    StencilCopy stencilCopy;
    VkImageView transferView = VK_NULL_HANDLE;
    std::shared_ptr<OwnedImage> depthUpload;

    const std::shared_ptr<OwnedImage>& depthUploadImage() {
        if (depthUpload != nullptr) return depthUpload;
        VkImage uploadImage = VK_NULL_HANDLE;
        VkDeviceMemory uploadMemory = VK_NULL_HANDLE;
        try {
            VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            info.imageType = VK_IMAGE_TYPE_2D;
            info.format = hostFormat;
            info.extent = {target.extent.width, target.extent.height, 1};
            info.mipLevels = 1;
            info.arrayLayers = 1;
            info.samples = VK_SAMPLE_COUNT_1_BIT;
            info.tiling = VK_IMAGE_TILING_OPTIMAL;
            info.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
            info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            Check(context.Function<PFN_vkCreateImage>("vkCreateImage")(context.device, &info, nullptr, &uploadImage), "vkCreateImage depth upload");
            VkMemoryRequirements requirements{};
            context.Function<PFN_vkGetImageMemoryRequirements>("vkGetImageMemoryRequirements")(context.device, uploadImage, &requirements);
            VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            allocation.allocationSize = requirements.size;
            allocation.memoryTypeIndex = context.MemoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            Check(MemoryAccounting::Allocate(context, allocation, "depth upload", &uploadMemory), "vkAllocateMemory depth upload");
            Check(context.Function<PFN_vkBindImageMemory>("vkBindImageMemory")(context.device, uploadImage, uploadMemory, 0), "vkBindImageMemory depth upload");
            depthUpload = std::make_shared<OwnedImage>(context, uploadImage, uploadMemory);
        } catch (...) {
            if (uploadImage != VK_NULL_HANDLE) context.Function<PFN_vkDestroyImage>("vkDestroyImage")(context.device, uploadImage, nullptr);
            if (uploadMemory != VK_NULL_HANDLE) MemoryAccounting::Free(context, uploadMemory);
            throw;
        }
        return depthUpload;
    }

    VkImageUsageFlags sampleShadowUsage() const {
        return VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | (HasStencil(hostFormat) ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : 0u);
    }

    std::shared_ptr<OwnedImage> uploadSamples(VkCommandBuffer commands, std::shared_ptr<Buffer> staged, std::uint32_t sampleBytes, VkFormat format, VkImageCreateFlags flags, VkImageUsageFlags usage, std::vector<std::shared_ptr<void>>& kept) {
        Require(context.detiler != nullptr && hostFormat == target.format, "importing native multisample depth samples requires a texture detiler and a host image of the guest format");
        kept.push_back(staged);
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        info.flags = flags;
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = format;
        info.extent = {target.extent.width, target.extent.height, 1};
        info.mipLevels = 1;
        info.arrayLayers = 1;
        info.samples = static_cast<VkSampleCountFlagBits>(target.samples);
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.usage = usage;
        info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        VkImage created = VK_NULL_HANDLE;
        Check(context.Function<PFN_vkCreateImage>("vkCreateImage")(context.device, &info, nullptr, &created), "vkCreateImage native depth samples");
        const auto source = std::make_shared<OwnedImage>(context, created, VK_NULL_HANDLE);
        kept.push_back(source);
        source->Allocate(context, info, "vkAllocateMemory native depth samples");
        Check(context.Function<PFN_vkBindImageMemory>("vkBindImageMemory")(context.device, source->image, source->allocation.Memory(), source->allocation.Offset()), "vkBindImageMemory native depth samples");
        const auto storage = std::make_shared<Texture>(context, source->image, TextureDetiler::ImageElementFormat(sampleBytes), VK_IMAGE_ASPECT_COLOR_BIT, VkComponentMapping{}, VK_IMAGE_VIEW_TYPE_2D_ARRAY, 0u, source, VK_IMAGE_USAGE_STORAGE_BIT);
        kept.push_back(storage);
        VkImageMemoryBarrier toGeneral{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        toGeneral.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        toGeneral.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        toGeneral.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        toGeneral.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toGeneral.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toGeneral.image = source->image;
        toGeneral.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        context.Resolved(&DeviceFunctions::cmdPipelineBarrier, "vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toGeneral);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
        const auto alignment = std::max<VkDeviceSize>(4u, context.limits.minStorageBufferOffsetAlignment);
        const auto stride = context.limits.maxStorageBufferRange / alignment * alignment;
        Require(stride != 0u, "importing native multisample depth samples needs a storage range of at least one aligned element");
        const auto bytes = static_cast<std::uint64_t>(target.extent.width) * target.extent.height * target.samples * sampleBytes;
        Require(staged->Bytes().size() >= bytes, "the staged native multisample depth samples do not cover the target");
        for (std::uint64_t offset = 0u; offset < bytes; offset += stride) {
            const auto count = std::min<std::uint64_t>(stride, bytes - offset);
            context.detiler->DispatchMultisampleImage(commands, sampleBytes, staged->Handle(), offset, (count + 3u) & ~std::uint64_t{3}, storage->View(), target.extent.width, target.extent.height, 1u, target.samples, static_cast<std::uint32_t>(offset / sampleBytes), static_cast<std::uint32_t>(count / sampleBytes));
        }
        return source;
    }

    void importSamples(VkCommandBuffer commands, Recorder* recorder, std::vector<std::shared_ptr<void>>& kept) {
        const bool copied = sampling.importedByCopy;
        const auto source = uploadSamples(commands, std::move(sampling.importedSamples), sizeof(float), VK_FORMAT_R32_SFLOAT, importedSampleFlags, copied ? copiedSampleUsage : importedSampleUsage, kept);
        if (copied) copySamples(commands, source->image);
        else drawSamples(commands, recorder, source, kept);
        if (recorder != nullptr) Recorder::CountBarriers(copied ? Recorder::CommandClass::Copy : Recorder::CommandClass::Draw, 4);
    }

    void importStencil(VkCommandBuffer commands, Recorder* recorder, std::vector<std::shared_ptr<void>>& kept) {
        const auto format = TextureDetiler::ImageElementFormat(1u);
        const auto source = uploadSamples(commands, std::move(sampling.importedStencil), 1u, format, 0u, importedSampleUsage, kept);
        const auto sampled = std::make_shared<Texture>(context, source->image, format, VK_IMAGE_ASPECT_COLOR_BIT, VkComponentMapping{}, VK_IMAGE_VIEW_TYPE_2D, 0u, source, VK_IMAGE_USAGE_SAMPLED_BIT);
        kept.push_back(sampled);
        CommandState batchState;
        if (recorder == nullptr) batchState.Begin(commands);
        auto& recording = recorder != nullptr ? recorder->GraphicsState() : batchState;
        Require(recording.Commands() == commands, "the native multisample stencil sample import draws outside the command buffer that imports it");
        RecordStencilSampleImport(context, recording, {image, view, hostFormat, target.extent, target.samples, SampleOrderMethod::DepthStencilBits, owned}, sampled->View(), kept);
        if (recorder != nullptr) Recorder::CountBarriers(Recorder::CommandClass::Draw, 4);
    }

    void drawSamples(VkCommandBuffer commands, Recorder* recorder, const std::shared_ptr<OwnedImage>& samples, std::vector<std::shared_ptr<void>>& kept) {
        const auto sampled = std::make_shared<Texture>(context, samples->image, VK_FORMAT_R32_SFLOAT, VK_IMAGE_ASPECT_COLOR_BIT, VkComponentMapping{}, VK_IMAGE_VIEW_TYPE_2D, 0u, samples, VK_IMAGE_USAGE_SAMPLED_BIT);
        kept.push_back(sampled);
        CommandState batchState;
        if (recorder == nullptr) batchState.Begin(commands);
        auto& recording = recorder != nullptr ? recorder->GraphicsState() : batchState;
        Require(recording.Commands() == commands, "the native multisample depth sample import draws outside the command buffer that imports it");
        RecordDepthSampleImport(context, recording, {image, view, hostFormat, target.extent, target.samples, SampleOrderMethod::Depth, owned}, sampled->View(), kept);
    }

    void copySamples(VkCommandBuffer commands, VkImage samples) {
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
        const VkImageCopy copy{{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1}, {0, 0, 0}, {target.extent.width, target.extent.height, 1}};
        context.Function<PFN_vkCmdCopyImage>("vkCmdCopyImage")(commands, samples, VK_IMAGE_LAYOUT_GENERAL, image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
        directDepthCopies.fetch_add(1, std::memory_order_relaxed);
    }

    void createSampleShadow() {
        sampleShadow = createShadowImage(hostExtent);
    }

    std::shared_ptr<OwnedImage> createShadowImage(VkExtent2D extent) {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        try {
            std::shared_ptr<OwnedImage> shadow;
            VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            info.imageType = VK_IMAGE_TYPE_2D;
            info.format = hostFormat;
            info.extent = {extent.width, extent.height, 1};
            info.mipLevels = 1;
            info.arrayLayers = 1;
            info.samples = static_cast<VkSampleCountFlagBits>(target.samples);
            info.tiling = VK_IMAGE_TILING_OPTIMAL;
            info.usage = sampleShadowUsage();
            info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            Check(context.Function<PFN_vkCreateImage>("vkCreateImage")(context.device, &info, nullptr, &image), "vkCreateImage sampled depth shadow");
            auto owned = std::make_shared<OwnedImage>(context, image, VK_NULL_HANDLE);
            image = VK_NULL_HANDLE;
            owned->Allocate(context, info, "vkAllocateMemory sampled depth shadow");
            Check(context.Function<PFN_vkBindImageMemory>("vkBindImageMemory")(context.device, owned->image, owned->allocation.Memory(), owned->allocation.Offset()), "vkBindImageMemory sampled depth shadow");
            shadow = std::move(owned);
            auto* recorder = RecorderFor(context);
            if (recorder != nullptr) recorder->Keep(shadow);
            std::unique_ptr<CommandBatch> batch;
            if (recorder == nullptr) batch = std::make_unique<CommandBatch>(context);
            const auto commands = recorder != nullptr ? recorder->Commands(PassBreak::Copy) : batch->Handle();
            VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            barrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.image = shadow->image;
            barrier.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT | (HasStencil(hostFormat) ? VK_IMAGE_ASPECT_STENCIL_BIT : 0u), 0, 1, 0, 1};
            context.Resolved(&DeviceFunctions::cmdPipelineBarrier, "vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
            if (batch) batch->SubmitAndWait();
            else Recorder::CountBarriers(Recorder::CommandClass::Draw, 1);
            return shadow;
        } catch (...) {
            if (image != VK_NULL_HANDLE) context.Function<PFN_vkDestroyImage>("vkDestroyImage")(context.device, image, nullptr);
            if (memory != VK_NULL_HANDLE) MemoryAccounting::Free(context, memory);
            throw;
        }
    }

    void refreshSampleShadow(bool drawn, bool stencilRead = false) {
        Require(sampleShadow != nullptr, "native multisample depth shadow was not created");
        copyIntoShadow(sampleShadow, hostExtent, sampleShadowWritten, sampleShadowStencil, drawn, stencilRead);
    }

    void copyIntoShadow(const std::shared_ptr<OwnedImage>& shadow, VkExtent2D extent, std::uint64_t& shadowWritten, bool& shadowStencil, bool drawn, bool stencilRead) {
        if (stencilRead && !shadowStencil) {
            shadowStencil = true;
            shadowWritten = 0u;
        }
        if (!drawn && shadowWritten == written) return;
        auto* recorder = RecorderFor(context);
        std::unique_ptr<CommandBatch> batch;
        if (recorder == nullptr) batch = std::make_unique<CommandBatch>(context);
        const auto commands = recorder != nullptr ? recorder->Commands(PassBreak::Copy) : batch->Handle();
        if (recorder != nullptr) recorder->Keep(shadow);
        constexpr VkAccessFlags accesses = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, accesses, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
        VkImageCopy region{};
        region.srcSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT | (shadowStencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0u), 0, 0, 1};
        region.dstSubresource = region.srcSubresource;
        region.srcSubresource.baseArrayLayer = layer;
        region.extent = {extent.width, extent.height, 1};
        context.Function<PFN_vkCmdCopyImage>("vkCmdCopyImage")(commands, image, VK_IMAGE_LAYOUT_GENERAL, shadow->image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, accesses);
        if (batch) batch->SubmitAndWait();
        else Recorder::CountBarriers(Recorder::CommandClass::Draw, 2);
        shadowWritten = written;
    }

    std::shared_ptr<Texture> croppedSampled(const std::array<std::uint32_t, 13>& key, VkExtent2D extent, VkComponentMapping components, bool stencil, VkImageViewType viewType, bool drawn, bool copySource) {
        Require(useSampleShadow, "sampling a PS4 native multisample depth target through a descriptor smaller than the target needs a sampled depth shadow on this device");
        auto found = std::ranges::find_if(croppedShadows, [&](const CroppedShadow& shadow) { return shadow.extent.width == extent.width && shadow.extent.height == extent.height; });
        if (found == croppedShadows.end()) {
            if (croppedShadows.size() == maxCroppedShadows) {
                const auto& oldest = croppedShadows.front();
                for (const auto& viewed : oldest.keys) textures.erase(viewed);
                croppedShadows.erase(croppedShadows.begin());
            }
            croppedShadows.push_back({extent, createShadowImage(extent)});
            found = std::prev(croppedShadows.end());
        }
        copyIntoShadow(found->image, extent, found->written, found->stencil, drawn, stencil);
        if (const auto cached = textures.find(key); cached != textures.end()) return cached->second;
        Require(copySource || samplingActive, "native multisample depth sampling requires its creation-time owner");
        auto texture = std::make_shared<Texture>(context, found->image->image, hostFormat, stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_DEPTH_BIT, components, viewType, 0, found->image);
        texture->MarkRefreshedPerUse();
        textures.emplace(key, texture);
        found->keys.push_back(key);
        return texture;
    }

    std::shared_ptr<Texture> unormStencil(const std::array<std::uint32_t, 13>& key, VkComponentMapping components, VkImageViewType viewType, bool drawn) {
        if (stencilCopy.image == VK_NULL_HANDLE) {
            VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            info.imageType = VK_IMAGE_TYPE_2D;
            info.format = VK_FORMAT_R8_UNORM;
            info.extent = {hostExtent.width, hostExtent.height, 1};
            info.mipLevels = 1;
            info.arrayLayers = 1;
            info.samples = VK_SAMPLE_COUNT_1_BIT;
            info.tiling = VK_IMAGE_TILING_OPTIMAL;
            info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
            info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            try {
                Check(context.Function<PFN_vkCreateImage>("vkCreateImage")(context.device, &info, nullptr, &stencilCopy.image), "vkCreateImage stencil copy");
                VkMemoryRequirements requirements{};
                context.Function<PFN_vkGetImageMemoryRequirements>("vkGetImageMemoryRequirements")(context.device, stencilCopy.image, &requirements);
                VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
                allocation.allocationSize = requirements.size;
                allocation.memoryTypeIndex = context.MemoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
                stencilCopy.memory = AllocateImageMemory(context, allocation, requirements.memoryTypeBits, "vkAllocateMemory stencil copy");
                Check(context.Function<PFN_vkBindImageMemory>("vkBindImageMemory")(context.device, stencilCopy.image, stencilCopy.memory, 0), "vkBindImageMemory stencil copy");
                stencilCopy.staging = std::make_unique<DeviceBuffer>(context, static_cast<std::size_t>(hostExtent.width) * hostExtent.height, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
            } catch (...) {
                releaseStencilCopy();
                throw;
            }
        }
        if (drawn || !stencilCopy.filled || stencilCopy.written != written) {
            copyStencil();
            stencilCopy.written = drawn ? 0 : written;
        }
        auto& texture = stencilCopy.textures[key];
        if (texture == nullptr) {
            texture = std::make_shared<Texture>(context, stencilCopy.image, VK_FORMAT_R8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, components, viewType);
            texture->MarkRefreshedPerUse();
        }
        return texture;
    }

    void copyStencil() {
        auto* recorder = RecorderFor(context);
        std::unique_ptr<CommandBatch> batch;
        if (recorder == nullptr) batch = std::make_unique<CommandBatch>(context);
        const auto commands = recorder != nullptr ? recorder->Commands(PassBreak::Copy) : batch->Handle();
        const auto barrier = context.Resolved(&DeviceFunctions::cmdPipelineBarrier, "vkCmdPipelineBarrier");
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
        VkBufferImageCopy region{0, 0, 0, {VK_IMAGE_ASPECT_STENCIL_BIT, 0, layer, 1}, {0, 0, 0}, {hostExtent.width, hostExtent.height, 1}};
        context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(commands, image, VK_IMAGE_LAYOUT_GENERAL, stencilCopy.staging->Handle(), 1, &region);
        VkImageMemoryBarrier toTransfer{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        toTransfer.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
        toTransfer.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        toTransfer.oldLayout = stencilCopy.filled ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED;
        toTransfer.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        toTransfer.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toTransfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toTransfer.image = stencilCopy.image;
        toTransfer.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        const VkBufferMemoryBarrier staged{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, stencilCopy.staging->Handle(), 0, VK_WHOLE_SIZE};
        barrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 1, &staged, 1, &toTransfer);
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        context.Function<PFN_vkCmdCopyBufferToImage>("vkCmdCopyBufferToImage")(commands, stencilCopy.staging->Handle(), stencilCopy.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        VkImageMemoryBarrier toGeneral = toTransfer;
        toGeneral.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        toGeneral.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        toGeneral.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        toGeneral.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        barrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &toGeneral);
        stencilCopy.filled = true;
        if (batch) batch->SubmitAndWait();
        else Recorder::CountBarriers(Recorder::CommandClass::Copy, 3);
    }

    void releaseStencilCopy() noexcept {
        stencilCopy.textures.clear();
        stencilCopy.staging.reset();
        if (stencilCopy.image) context.Function<PFN_vkDestroyImage>("vkDestroyImage")(context.device, stencilCopy.image, nullptr);
        if (stencilCopy.memory) MemoryAccounting::Free(context, stencilCopy.memory);
        stencilCopy = {};
    }

    std::uint64_t depthBytes() const {
        const bool d16 = target.format == VK_FORMAT_D16_UNORM || target.format == VK_FORMAT_D16_UNORM_S8_UINT;
        return DepthPlaneBytes(target, d16 ? 2u : 4u);
    }

    std::uint64_t stencilBytes() const {
        return DepthPlaneBytes(target, 1u);
    }
    PlaneStorage mirrorPlane;
    PlaneStorage stencilMirror;

    bool CoversPlane(const StorageTexture& storage, bool stencil) const {
        const auto& resource = storage.Descriptor();
        const auto address = stencil ? target.stencilAddress : target.address;
        if (address == 0 || resource.baseAddress != address || resource.width != target.extent.width || resource.height != target.extent.height || resource.baseLevel != 0 || resource.mipCount != 1) return false;
        if (resource.dimension != TextureDimension::k2D && (resource.dimension != TextureDimension::k2DArray || resource.baseArray != 0 || resource.depthOrLastArray != 0)) return false;
        if (target.samples != 1) return false;
        const bool d16 = target.format == VK_FORMAT_D16_UNORM || target.format == VK_FORMAT_D16_UNORM_S8_UINT;
        const auto format = ResolveTextureFormat(resource.format);
        return stencil ? format == VK_FORMAT_R8_UINT : d16 ? raw16DepthAlias(format) : format == VK_FORMAT_R32_SFLOAT;
    }

    void copyStagingThroughDepthUpload(VkCommandBuffer commands, VkBuffer staging, std::span<const VkBufferImageCopy> regions, Recorder* recorder, CommandBatch* batch) {
        const auto& upload = depthUploadImage();
        if (recorder != nullptr) recorder->Keep(upload);
        else batch->Keep(upload);
        const auto count = static_cast<std::uint32_t>(regions.size());
        std::vector<VkBufferImageCopy> staged(regions.begin(), regions.end());
        for (auto& region : staged) region.imageSubresource.baseArrayLayer = 0;
        const auto barrier = context.Resolved(&DeviceFunctions::cmdPipelineBarrier, "vkCmdPipelineBarrier");
        VkImageMemoryBarrier toTransfer{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        toTransfer.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        toTransfer.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        toTransfer.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        toTransfer.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toTransfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toTransfer.image = upload->image;
        toTransfer.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT | (HasStencil(hostFormat) ? VK_IMAGE_ASPECT_STENCIL_BIT : 0u), 0, 1, 0, 1};
        barrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toTransfer);
        const bool partial = hostScaled && (staged.size() != 1u || staged[0].imageOffset.x != 0 || staged[0].imageOffset.y != 0 || staged[0].imageExtent.width != target.extent.width || staged[0].imageExtent.height != target.extent.height);
        const VkImageAspectFlags regionAspect = !staged.empty() ? staged.front().imageSubresource.aspectMask : VK_IMAGE_ASPECT_DEPTH_BIT;
        if (partial) {
            VkImageBlit preBlit{};
            preBlit.srcSubresource = {regionAspect, 0, layer, 1};
            preBlit.srcOffsets[1] = {static_cast<std::int32_t>(hostExtent.width), static_cast<std::int32_t>(hostExtent.height), 1};
            preBlit.dstSubresource = {regionAspect, 0, 0, 1};
            preBlit.dstOffsets[1] = {static_cast<std::int32_t>(target.extent.width), static_cast<std::int32_t>(target.extent.height), 1};
            context.Function<PFN_vkCmdBlitImage>("vkCmdBlitImage")(commands, image, VK_IMAGE_LAYOUT_GENERAL, upload->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &preBlit, VK_FILTER_NEAREST);
            VkImageMemoryBarrier between = toTransfer;
            between.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            between.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            between.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            barrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &between);
        }
        context.Function<PFN_vkCmdCopyBufferToImage>("vkCmdCopyBufferToImage")(commands, staging, upload->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, count, staged.data());
        VkImageMemoryBarrier toSource = toTransfer;
        toSource.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        toSource.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        toSource.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        toSource.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toSource);
        if (hostScaled && !staged.empty()) {
            VkImageBlit blit{};
            blit.srcSubresource = {regionAspect, 0, 0, 1};
            blit.srcOffsets[1] = {static_cast<std::int32_t>(target.extent.width), static_cast<std::int32_t>(target.extent.height), 1};
            blit.dstSubresource = {regionAspect, 0, layer, 1};
            blit.dstOffsets[1] = {static_cast<std::int32_t>(hostExtent.width), static_cast<std::int32_t>(hostExtent.height), 1};
            context.Function<PFN_vkCmdBlitImage>("vkCmdBlitImage")(commands, upload->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image, VK_IMAGE_LAYOUT_GENERAL, 1, &blit, VK_FILTER_NEAREST);
        } else if (!hostScaled) {
            std::vector<VkImageCopy> copies;
            copies.reserve(regions.size());
            for (const auto& region : staged) {
                auto destination = region.imageSubresource;
                destination.baseArrayLayer = layer;
                copies.push_back({region.imageSubresource, region.imageOffset, destination, region.imageOffset, region.imageExtent});
            }
            context.Function<PFN_vkCmdCopyImage>("vkCmdCopyImage")(commands, upload->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image, VK_IMAGE_LAYOUT_GENERAL, count, copies.data());
        }
        depthUploads.fetch_add(1, std::memory_order_relaxed);
    }

    void copyPlaneConverted(PlaneStorage& plane, const std::shared_ptr<StorageTexture>& storage, bool toDepth, bool ownBatch, const std::vector<VkRect2D>* rects) {
        Require(context.detiler != nullptr, "depth format conversion requires a texture detiler");
        const bool useD16S8D24Lookup = toDepth && target.format == VK_FORMAT_D16_UNORM_S8_UINT && hostFormat == VK_FORMAT_D24_UNORM_S8_UINT;
        if (useD16S8D24Lookup) context.detiler->PrepareD16S8D24Lookup();
        std::vector<VkRect2D> areas;
        if (rects == nullptr) {
            areas.push_back({{0, 0}, target.extent});
        } else {
            areas = *rects;
        }
        std::vector<VkDeviceSize> r16Offsets;
        std::vector<VkDeviceSize> depthOffsets;
        r16Offsets.reserve(areas.size());
        depthOffsets.reserve(areas.size());
        VkDeviceSize r16Total = 0;
        VkDeviceSize depthTotal = 0;
        std::uint64_t moved = 0;
        for (const auto& rect : areas) {
            Require(rect.offset.x >= 0 && rect.offset.y >= 0 && rect.extent.width != 0 && rect.extent.height != 0, "a depth conversion rectangle is empty");
            Require(static_cast<std::uint64_t>(rect.offset.x) + rect.extent.width <= target.extent.width && static_cast<std::uint64_t>(rect.offset.y) + rect.extent.height <= target.extent.height, "a depth conversion rectangle lies outside the depth plane");
            const auto width = rect.extent.width;
            const auto height = rect.extent.height;
            const std::uint64_t r16RowBytes = static_cast<std::uint64_t>(paddedDepthRowTexels(width)) * 2u;
            const std::uint64_t depthRowBytes = static_cast<std::uint64_t>(width) * 4u;
            r16Offsets.push_back(r16Total);
            depthOffsets.push_back(depthTotal);
            r16Total += r16RowBytes * height;
            depthTotal += depthRowBytes * height;
            moved += static_cast<std::uint64_t>(width) * height * 2u;
        }
        Require(r16Total <= std::numeric_limits<std::size_t>::max() && depthTotal <= std::numeric_limits<std::size_t>::max(), "a depth conversion buffer is too large");
        auto* recorder = RecorderFor(context);
        Require(recorder != nullptr || ownBatch, "depth surface storage copies need an active recorder");
        std::unique_ptr<CommandBatch> batch;
        if (recorder == nullptr) batch = std::make_unique<CommandBatch>(context);
        constexpr VkBufferUsageFlags usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        ensureDeviceBuffer(plane.staging, context, static_cast<std::size_t>(r16Total), usage, recorder, batch.get());
        ensureDeviceBuffer(plane.conversion, context, static_cast<std::size_t>(depthTotal), usage, recorder, batch.get());
        if (recorder != nullptr) {
            recorder->Keep(plane.staging, plane.staging->Size());
            recorder->Keep(plane.conversion, plane.conversion->Size());
        } else if (batch != nullptr) {
            batch->Keep(plane.staging);
            batch->Keep(plane.conversion);
        }
        const auto commands = recorder != nullptr ? recorder->Commands(PassBreak::Copy) : batch->Handle();
        if (recorder != nullptr) recorder->Keep(storage);
        else batch->Keep(storage);
        const std::uint32_t timing = recorder != nullptr ? recorder->BeginGpuTiming(Recorder::CommandClass::Copy) : 0u;
        const auto region = [](VkDeviceSize offset, std::uint32_t rowLength, const VkRect2D& rect, VkImageAspectFlags aspect) {
            VkBufferImageCopy copy{};
            copy.bufferOffset = offset;
            copy.bufferRowLength = rowLength;
            copy.imageSubresource = {aspect, 0, 0, 1};
            copy.imageOffset = {rect.offset.x, rect.offset.y, 0};
            copy.imageExtent = {rect.extent.width, rect.extent.height, 1};
            return copy;
        };
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
        const auto registerValidation = [&](std::function<void()> validation) {
            if (recorder != nullptr) recorder->OnValidated(std::move(validation));
            else batch->OnValidated(std::move(validation));
        };
        std::uint32_t uploadBarriers = 0;
        if (toDepth) {
            for (std::size_t index = 0; index < areas.size(); ++index) {
                const auto copy = region(r16Offsets[index], paddedDepthRowTexels(areas[index].extent.width), areas[index], VK_IMAGE_ASPECT_COLOR_BIT);
                storage->CopyHostImageToBuffer(commands, plane.staging->Handle(), std::span(&copy, 1), recorder, batch.get(), VK_IMAGE_LAYOUT_GENERAL);
            }
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
            for (std::size_t index = 0; index < areas.size(); ++index) {
                context.detiler->DispatchDepthConvert(commands, plane.staging->Handle(), r16Offsets[index], plane.conversion->Handle(), depthOffsets[index], areas[index].extent.width, areas[index].extent.height, paddedDepthRowTexels(areas[index].extent.width) * 2u, areas[index].extent.width * 4u, hostFormat, true, registerValidation, useD16S8D24Lookup);
            }
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            std::vector<VkBufferImageCopy> copies;
            copies.reserve(areas.size());
            for (std::size_t index = 0; index < areas.size(); ++index) {
                copies.push_back(region(depthOffsets[index], 0, areas[index], VK_IMAGE_ASPECT_DEPTH_BIT));
            }
            if (hostScaled) {
                copyStagingThroughDepthUpload(commands, plane.conversion->Handle(), copies, recorder, batch.get());
                uploadBarriers = 2;
            } else if (CopyStagingToDepth(commands, plane.conversion->Handle(), copies, recorder, batch.get())) uploadBarriers = 2;
        } else {
            if (hostScaled) {
                const auto& upload = depthUploadImage();
                if (recorder != nullptr) recorder->Keep(upload);
                else batch->Keep(upload);
                const auto barrier = context.Resolved(&DeviceFunctions::cmdPipelineBarrier, "vkCmdPipelineBarrier");
                VkImageMemoryBarrier toDst{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
                toDst.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                toDst.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                toDst.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
                toDst.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                toDst.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                toDst.image = upload->image;
                toDst.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT | (HasStencil(hostFormat) ? VK_IMAGE_ASPECT_STENCIL_BIT : 0u), 0, 1, 0, 1};
                barrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toDst);
                VkImageBlit blit{};
                blit.srcSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, layer, 1};
                blit.srcOffsets[1] = {static_cast<std::int32_t>(hostExtent.width), static_cast<std::int32_t>(hostExtent.height), 1};
                blit.dstSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1};
                blit.dstOffsets[1] = {static_cast<std::int32_t>(target.extent.width), static_cast<std::int32_t>(target.extent.height), 1};
                context.Function<PFN_vkCmdBlitImage>("vkCmdBlitImage")(commands, image, VK_IMAGE_LAYOUT_GENERAL, upload->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_NEAREST);
                VkImageMemoryBarrier toSrc = toDst;
                toSrc.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                toSrc.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
                toSrc.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
                toSrc.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
                barrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toSrc);
                for (std::size_t index = 0; index < areas.size(); ++index) {
                    const auto copy = region(depthOffsets[index], 0, areas[index], VK_IMAGE_ASPECT_DEPTH_BIT);
                    context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(commands, upload->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, plane.conversion->Handle(), 1, &copy);
                }
                uploadBarriers = 2;
            } else {
                for (std::size_t index = 0; index < areas.size(); ++index) {
                    auto copy = region(depthOffsets[index], 0, areas[index], VK_IMAGE_ASPECT_DEPTH_BIT);
                    copy.imageSubresource.baseArrayLayer = layer;
                    context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(commands, image, VK_IMAGE_LAYOUT_GENERAL, plane.conversion->Handle(), 1, &copy);
                }
            }
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
            for (std::size_t index = 0; index < areas.size(); ++index) {
                context.detiler->DispatchDepthConvert(commands, plane.conversion->Handle(), depthOffsets[index], plane.staging->Handle(), r16Offsets[index], areas[index].extent.width, areas[index].extent.height, areas[index].extent.width * 4u, paddedDepthRowTexels(areas[index].extent.width) * 2u, hostFormat, false, registerValidation);
            }
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            for (std::size_t index = 0; index < areas.size(); ++index) {
                const auto copy = region(r16Offsets[index], paddedDepthRowTexels(areas[index].extent.width), areas[index], VK_IMAGE_ASPECT_COLOR_BIT);
                storage->CopyBufferToHostImage(commands, plane.staging->Handle(), std::span(&copy, 1), rects != nullptr, recorder, batch.get(), VK_IMAGE_LAYOUT_GENERAL);
            }
        }
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
        if (batch) {
            batch->SubmitAndWait();
            return;
        }
        Recorder::CountBarriers(Recorder::CommandClass::Copy, 4 + uploadBarriers);
        recorder->EndGpuTiming(timing, moved);
    }

    void copyPlane(PlaneStorage& plane, const std::shared_ptr<StorageTexture>& storage, bool stencil, bool toStorage, bool ownBatch = false, const std::vector<VkRect2D>* rects = nullptr) {
        if (rects != nullptr && rects->empty()) return;
        if (!stencil && fallbackDepthFormat(target.format, hostFormat)) {
            copyPlaneConverted(plane, storage, !toStorage, ownBatch, rects);
            return;
        }
        auto* recorder = Recorder::Active();
        Require(recorder != nullptr || ownBatch, "depth surface storage copies need an active recorder");
        std::unique_ptr<CommandBatch> batch;
        if (recorder == nullptr) batch = std::make_unique<CommandBatch>(context);
        const bool d16 = target.format == VK_FORMAT_D16_UNORM || target.format == VK_FORMAT_D16_UNORM_S8_UINT;
        const std::uint32_t texelBytes = stencil ? 1u : d16 ? 2u : 4u;
        const auto bytes = static_cast<std::size_t>(target.extent.width) * target.extent.height * texelBytes;
        const auto aspect = stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_DEPTH_BIT;
        const bool direct = !hostScaled && !storage->IsScaled() && !stencil && DirectDepthCopy(context, hostFormat, aspect, storage->ImageFormat());
        const bool passes = !hostScaled && !storage->IsScaled() && toStorage && !stencil && target.samples == 1 && depthToStoragePass(context, hostFormat, storage->ImageFormat());
        if (!direct && !passes && plane.staging == nullptr) plane.staging = std::make_shared<DeviceBuffer>(context, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        const auto commands = recorder != nullptr ? recorder->Commands(PassBreak::Copy) : batch->Handle();
        if (recorder != nullptr) {
            recorder->Keep(storage);
            if (plane.staging != nullptr) recorder->Keep(plane.staging, plane.staging->Size());
        } else {
            batch->Keep(storage);
        }
        const std::uint32_t timing = recorder != nullptr ? recorder->BeginGpuTiming(Recorder::CommandClass::Copy) : 0u;
        const VkBufferImageCopy planeRegion{0, 0, 0, {stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_DEPTH_BIT, 0, layer, 1}, {0, 0, 0}, {target.extent.width, target.extent.height, 1}};
        std::vector<VkBufferImageCopy> planeRegions;
        std::size_t moved = bytes;
        if (rects == nullptr) {
            planeRegions.push_back(planeRegion);
        } else {
            moved = 0;
            for (const auto& rect : *rects) {
                auto region = planeRegion;
                region.bufferOffset = (static_cast<VkDeviceSize>(rect.offset.y) * target.extent.width + static_cast<VkDeviceSize>(rect.offset.x)) * texelBytes;
                region.bufferRowLength = target.extent.width;
                region.imageOffset = {rect.offset.x, rect.offset.y, 0};
                region.imageExtent = {rect.extent.width, rect.extent.height, 1};
                planeRegions.push_back(region);
                moved += static_cast<std::size_t>(rect.extent.width) * rect.extent.height * texelBytes;
            }
        }
        if (passes) {
            const std::vector<VkRect2D> whole{{{0, 0}, target.extent}};
            const auto& areas = rects != nullptr ? *rects : whole;
            const auto texels = storage->AtomicView(0, storage->Descriptor().dimension == TextureDimension::k2DArray);
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
            depthToStoragePassFor(context).Record(commands, depthTransferView(), texels, areas);
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
            depthTransferPassCount.fetch_add(1, std::memory_order_relaxed);
            if (batch) {
                batch->SubmitAndWait();
                return;
            }
            Recorder::CountBarriers(Recorder::CommandClass::Copy, 2);
            recorder->EndGpuTiming(timing, moved);
            return;
        }
        auto colorRegions = planeRegions;
        for (auto& region : colorRegions) region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        const auto count = static_cast<std::uint32_t>(planeRegions.size());
        const auto sourceImage = toStorage ? image : storage->Image();
        const auto destinationImage = toStorage ? storage->Image() : image;
        if (direct) {
            std::vector<VkImageCopy> copies;
            for (const auto& region : planeRegions) {
                const VkImageSubresourceLayers planeLayers{static_cast<VkImageAspectFlags>(aspect), 0, layer, 1};
                const VkImageSubresourceLayers colorLayers{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                copies.push_back({toStorage ? planeLayers : colorLayers, region.imageOffset, toStorage ? colorLayers : planeLayers, region.imageOffset, region.imageExtent});
            }
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
            context.Function<PFN_vkCmdCopyImage>("vkCmdCopyImage")(commands, sourceImage, VK_IMAGE_LAYOUT_GENERAL, destinationImage, VK_IMAGE_LAYOUT_GENERAL, count, copies.data());
            directDepthCopies.fetch_add(1, std::memory_order_relaxed);
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
            if (batch) {
                batch->SubmitAndWait();
                return;
            }
            Recorder::CountBarriers(Recorder::CommandClass::Copy, 2);
            recorder->EndGpuTiming(timing, moved);
            return;
        }
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        if (hostScaled && toStorage) {
            const auto& upload = depthUploadImage();
            if (recorder != nullptr) recorder->Keep(upload);
            else batch->Keep(upload);
            const auto barrier = context.Resolved(&DeviceFunctions::cmdPipelineBarrier, "vkCmdPipelineBarrier");
            VkImageMemoryBarrier toDst{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            toDst.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            toDst.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            toDst.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            toDst.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toDst.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toDst.image = upload->image;
            toDst.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT | (HasStencil(hostFormat) ? VK_IMAGE_ASPECT_STENCIL_BIT : 0u), 0, 1, 0, 1};
            barrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toDst);
            VkImageBlit blit{};
            blit.srcSubresource = {aspect, 0, layer, 1};
            blit.srcOffsets[1] = {static_cast<std::int32_t>(hostExtent.width), static_cast<std::int32_t>(hostExtent.height), 1};
            blit.dstSubresource = {aspect, 0, 0, 1};
            blit.dstOffsets[1] = {static_cast<std::int32_t>(target.extent.width), static_cast<std::int32_t>(target.extent.height), 1};
            context.Function<PFN_vkCmdBlitImage>("vkCmdBlitImage")(commands, sourceImage, VK_IMAGE_LAYOUT_GENERAL, upload->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_NEAREST);
            VkImageMemoryBarrier toSrc = toDst;
            toSrc.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            toSrc.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            toSrc.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            toSrc.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            barrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toSrc);
            auto uploadRegions = planeRegions;
            for (auto& region : uploadRegions) region.imageSubresource.baseArrayLayer = 0;
            context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(commands, upload->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, plane.staging->Handle(), count, uploadRegions.data());
        } else if (!toStorage) {
            storage->CopyHostImageToBuffer(commands, plane.staging->Handle(), colorRegions, recorder, batch.get(), VK_IMAGE_LAYOUT_GENERAL);
        } else {
            context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(commands, sourceImage, VK_IMAGE_LAYOUT_GENERAL, plane.staging->Handle(), count, planeRegions.data());
        }
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
        const bool throughUpload = !toStorage && (hostScaled || (!stencil && DepthUploadImage(context)));
        if (throughUpload) {
            copyStagingThroughDepthUpload(commands, plane.staging->Handle(), planeRegions, recorder, batch.get());
        } else if (toStorage) {
            storage->CopyBufferToHostImage(commands, plane.staging->Handle(), colorRegions, rects != nullptr, recorder, batch.get(), VK_IMAGE_LAYOUT_GENERAL);
        } else {
            context.Function<PFN_vkCmdCopyBufferToImage>("vkCmdCopyBufferToImage")(commands, plane.staging->Handle(), destinationImage, VK_IMAGE_LAYOUT_GENERAL, count, planeRegions.data());
        }
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
        if (batch) {
            batch->SubmitAndWait();
            return;
        }
        Recorder::CountBarriers(Recorder::CommandClass::Copy, throughUpload ? 5 : 3);
        recorder->EndGpuTiming(timing, moved);
    }

    VkImageView depthTransferView() {
        if (transferView != VK_NULL_HANDLE) return transferView;
        VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        info.image = image;
        info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        info.format = hostFormat;
        info.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, layer, 1};
        Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &info, nullptr, &transferView), "vkCreateImageView depth to storage");
        return transferView;
    }

    void release() noexcept {
        depthPlane = {};
        stencilPlane = {};
        releaseStencilCopy();
        depthUpload.reset();
        mirrorPlane = {};
        stencilMirror = {};
        textures.clear();
        noteDepthProducer();
        if (transferView) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, transferView, nullptr);
        transferView = VK_NULL_HANDLE;
        if (stencilClearFb) context.Function<PFN_vkDestroyFramebuffer>("vkDestroyFramebuffer")(context.device, stencilClearFb, nullptr);
        if (stencilClearPass) context.Function<PFN_vkDestroyRenderPass>("vkDestroyRenderPass")(context.device, stencilClearPass, nullptr);
        stencilClearFb = VK_NULL_HANDLE;
        stencilClearPass = VK_NULL_HANDLE;
        if (view) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, view, nullptr);
        if (owned != nullptr) owned.reset();
        else {
            if (image) context.Function<PFN_vkDestroyImage>("vkDestroyImage")(context.device, image, nullptr);
            if (memory) MemoryAccounting::Free(context, memory);
        }
        view = VK_NULL_HANDLE;
        image = VK_NULL_HANDLE;
        memory = VK_NULL_HANDLE;
    }
};

void DepthSurface::observeComparedUnits(std::uint64_t address, std::size_t bytes, std::vector<bool>& changed, std::vector<std::byte>* observed) {
    std::array<std::byte, 65536> current;
    for (std::size_t unit = 0; unit < unitGeneration.size(); ++unit) {
        const auto first = static_cast<std::size_t>(unit * unitBytes);
        const auto length = static_cast<std::size_t>(std::min<std::uint64_t>(unitBytes, bytes - first));
        for (std::size_t done = 0; done < length;) {
            const auto offset = first + done;
            const auto count = std::min(current.size(), length - done);
            GuestMemory::ReadCommittedCheckedUnsynced(address + offset, std::span(current).first(count));
            if (std::memcmp(guestSnapshot->bytes.data() + offset, current.data(), count) != 0) {
                if (changed.empty()) changed.assign(unitGeneration.size(), false);
                changed[unit] = true;
            }
            if (observed != nullptr && !changed.empty() && changed[unit]) {
                if (observed->empty()) *observed = guestSnapshot->bytes;
                std::memcpy(observed->data() + offset, current.data(), count);
            }
            done += count;
        }
    }
}

struct DepthPlaneSlice {
    VkImage image = VK_NULL_HANDLE;
    std::uint32_t layer = 0;
    std::uint64_t written = 0;
    VkFormat hostFormat = VK_FORMAT_UNDEFINED;
    bool convert = false;
    VkExtent2D hostExtent{};
    bool hostScaled = false;
    std::shared_ptr<OwnedImage> upload;
};

bool DepthPlaneReuse() {
    static const bool enabled = std::getenv("APS5_NO_DEPTH_PLANE_REUSE") == nullptr;
    return enabled;
}

class DepthPlaneCopy {
public:
    DepthPlaneCopy(const Context& context, std::uint64_t address, VkExtent2D extent, VkFormat format, std::uint32_t layers, std::uint32_t backed) : context(context), address(address), extent(extent), format(format), layers(layers), resident(layers), guestLayers(layers), surfaceLayers(layers) {
        auto info = PlaneCopyInfo(extent, format, layers);
        const std::array<std::uint32_t, 2> families{context.queueFamily, context.sparseFamily};
        try {
            if (backed < layers && PlaneCopyCanBeSparse(context, info)) {
                info.flags |= VK_IMAGE_CREATE_SPARSE_BINDING_BIT | VK_IMAGE_CREATE_SPARSE_RESIDENCY_BIT;
                if (context.sparseQueue != VK_NULL_HANDLE && context.sparseFamily != context.queueFamily) {
                    info.sharingMode = VK_SHARING_MODE_CONCURRENT;
                    info.queueFamilyIndexCount = static_cast<std::uint32_t>(families.size());
                    info.pQueueFamilyIndices = families.data();
                }
                Check(context.Function<PFN_vkCreateImage>("vkCreateImage")(context.device, &info, nullptr, &image), "vkCreateImage sparse depth plane copy");
                owned = std::make_shared<OwnedImage>(context, image, VK_NULL_HANDLE);
                VkMemoryRequirements requirements{};
                context.Function<PFN_vkGetImageMemoryRequirements>("vkGetImageMemoryRequirements")(context.device, image, &requirements);
                const auto sparse = SparseRequirements(context, image);
                std::optional<SparseLevelBinds> plan;
                if (!SparseLayersShareTail(sparse, info.mipLevels, aspect())) plan = PlanSparseLevels(info.extent, info.mipLevels, std::max(backed, 1u), requirements.alignment, sparse, 0u, aspect(), layers);
                if (plan) {
                    imageBytes = BindSparseLevels(context, *owned, *plan, requirements);
                    memory = owned->memory;
                    resident = std::max(backed, 1u);
                    return;
                }
                release();
                info = PlaneCopyInfo(extent, format, layers);
            }
            Check(context.Function<PFN_vkCreateImage>("vkCreateImage")(context.device, &info, nullptr, &image), "vkCreateImage depth plane copy");
            owned = std::make_shared<OwnedImage>(context, image, VK_NULL_HANDLE);
            owned->Allocate(context, info, "vkAllocateMemory depth plane copy");
            memory = owned->allocation.Memory();
            Check(context.Function<PFN_vkBindImageMemory>("vkBindImageMemory")(context.device, image, memory, owned->allocation.Offset()), "vkBindImageMemory depth plane copy");
            imageBytes = owned->memoryBytes;
        } catch (...) {
            release();
            throw;
        }
    }

    static VkImageCreateInfo PlaneCopyInfo(VkExtent2D extent, VkFormat format, std::uint32_t layers) {
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        info.flags = layers % 6u == 0 && extent.width == extent.height ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0u;
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = format;
        info.extent = {extent.width, extent.height, 1};
        info.mipLevels = 1;
        info.arrayLayers = layers;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        return info;
    }

    static bool PlaneCopyCanBeSparse(const Context& context, const VkImageCreateInfo& info) {
        const auto aspect = info.format == VK_FORMAT_R16_UINT ? VK_IMAGE_ASPECT_COLOR_BIT : VK_IMAGE_ASPECT_DEPTH_BIT;
        return context.residencyNonResidentStrict && SparseImageSupported(context, info, aspect);
    }
    ~DepthPlaneCopy() { release(); }
    DepthPlaneCopy(const DepthPlaneCopy&) = delete;
    DepthPlaneCopy& operator=(const DepthPlaneCopy&) = delete;

    std::shared_ptr<Texture> Refresh(std::span<const DepthPlaneSlice> slices, const GuestTextureResource& resource, VkComponentMapping components, VkImageViewType viewType, std::uint32_t baseLayer) {
        const auto requested = static_cast<std::uint32_t>(slices.size());
        Require(requested != 0 && requested <= layers, "depth plane copy slices exceed its layers");
        Require(baseLayer < requested, "a depth plane copy view starts past the slices it was given");
        const auto geometry = DescribeSurface(resource);
        Require(!geometry.levelMajor, "depth planes of a PS4 layered surface with several mip levels (stored level by level) are not implemented");
        const bool guestFill = std::any_of(slices.begin(), slices.end(), [](const auto& slice) { return slice.image == VK_NULL_HANDLE; });
        if (guestFill && (geometry.layers != requested || geometry.sliceLinearBytes < sliceBytes() || geometry.mips.empty())) {
            char text[320];
            std::snprintf(text, sizeof(text), "AGC graphics: depth plane copy geometry does not match its layers (copy %ux%u, %u layers, %llu bytes a slice; texture %ux%u guest format %u, dimension %d, tile mode %d, %u layers, %llu bytes a slice, %zu mips)", extent.width, extent.height, layers, static_cast<unsigned long long>(sliceBytes()), resource.width, resource.height, resource.format, static_cast<int>(resource.dimension), static_cast<int>(resource.tileMode), geometry.layers, static_cast<unsigned long long>(geometry.sliceLinearBytes), geometry.mips.size());
            throw std::runtime_error(text);
        }
        const auto stagingLayerStride = (std::max<VkDeviceSize>(geometry.sliceLinearBytes, sliceBytes()) + 3u) & ~VkDeviceSize{3u};
        const auto stagingBytes = static_cast<std::size_t>(stagingLayerStride * std::min(requested, resident));
        const VkDeviceSize paddedSliceBytes = static_cast<VkDeviceSize>(paddedDepthRowTexels(extent.width)) * extent.height * 2u;
        const bool hasFallback = std::any_of(slices.begin(), slices.end(), [](const auto& slice) { return slice.convert; });
        const auto stagingBaseBytes = (stagingBytes + 3u) & ~std::size_t{3u};
        const auto allocatedStagingBytes = stagingBaseBytes + (hasFallback ? static_cast<std::size_t>(paddedSliceBytes * requested) : 0u);
        std::vector<std::shared_ptr<Buffer>> uploads;
        std::vector<std::uint32_t> uploadLayers;
        std::vector<GuestLayer> uploadGuest;
        std::vector<std::uint32_t> copiedLayers;
        for (std::uint32_t layer = 0; layer < requested; ++layer) {
            if (layer >= resident) {
                Require(slices[layer].image == VK_NULL_HANDLE, "a depth surface slice lies in the unbound part of a sparse depth plane copy");
                continue;
            }
            auto& held = guestLayers[layer];
            const auto& surface = surfaceLayers[layer];
            if (slices[layer].image != VK_NULL_HANDLE) {
                if (slices[layer].written != 0 && surface.image == slices[layer].image && surface.layer == slices[layer].layer && surface.written == slices[layer].written && surface.hostFormat == slices[layer].hostFormat && surface.convert == slices[layer].convert) continue;
                copiedLayers.push_back(layer);
                continue;
            }
            StorageTexture::FlushPending(resource.baseAddress + geometry.GuestLayerOffset(layer), static_cast<std::size_t>(geometry.layerBytes), nullptr, "depth plane copy");
            GuestLayer current{resource.baseAddress + geometry.GuestLayerOffset(layer), geometry.layerBytes, resource.tileMode, resource.pipeBankXor, geometry.thick, GuestMemory::CollectWrites(resource.baseAddress + geometry.GuestLayerOffset(layer), static_cast<std::size_t>(geometry.layerBytes))};
            current.uncommitted = current.generation == 0 && GuestMemory::CommittedRanges(current.address, static_cast<std::size_t>(current.bytes)).empty();
            const bool unchanged = current.uncommitted ? held.uncommitted : held.generation != 0 && GuestMemory::UnchangedSince(current.address, static_cast<std::size_t>(current.bytes), held.generation);
            if (surface.image == VK_NULL_HANDLE && held.address == current.address && held.bytes == current.bytes && held.tileMode == current.tileMode && held.pipeBankXor == current.pipeBankXor && held.thick == current.thick && !Recorder::SnapshotWriteOverlaps(current.address, static_cast<std::size_t>(current.bytes)) && unchanged) {
                held.generation = current.generation;
                continue;
            }
            auto upload = std::make_shared<Buffer>(context, static_cast<std::size_t>(geometry.layerBytes), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
            GuestMemory::ReadCommitted(current.address, upload->Bytes().first(static_cast<std::size_t>(geometry.layerBytes)));
            uploads.push_back(std::move(upload));
            uploadLayers.push_back(layer);
            uploadGuest.push_back(current);
        }
        if (!copiedLayers.empty() || !uploads.empty()) {
            if (staging != nullptr && allocatedStagingBytes > staging->Size()) {
                if (auto* current = RecorderFor(context)) current->Keep(staging, staging->Size());
            }
            if (staging == nullptr || allocatedStagingBytes > staging->Size()) staging = std::make_shared<DeviceBuffer>(context, allocatedStagingBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
            try {
                record(slices, resource, geometry, copiedLayers, uploads, uploadLayers, staging, stagingLayerStride);
            } catch (...) {
                for (const auto layer : copiedLayers) {
                    surfaceLayers[layer] = {};
                    guestLayers[layer] = {};
                }
                for (const auto layer : uploadLayers) {
                    surfaceLayers[layer] = {};
                    guestLayers[layer] = {};
                }
                throw;
            }
            for (const auto layer : copiedLayers) {
                guestLayers[layer] = {};
                surfaceLayers[layer] = slices[layer];
            }
            for (std::size_t index = 0; index < uploadLayers.size(); ++index) {
                const auto layer = uploadLayers[index];
                surfaceLayers[layer] = {};
                guestLayers[layer] = uploadGuest[index];
            }
        }
        const auto viewLayers = viewType == VK_IMAGE_VIEW_TYPE_2D ? 1u : requested - baseLayer;
        const std::array<std::uint32_t, 7> key{static_cast<std::uint32_t>(components.r), static_cast<std::uint32_t>(components.g), static_cast<std::uint32_t>(components.b), static_cast<std::uint32_t>(components.a), static_cast<std::uint32_t>(viewType), baseLayer, viewLayers};
        auto& texture = textures[key];
        if (texture == nullptr) {
            texture = std::make_shared<Texture>(context, image, format, aspect(), components, viewType, baseLayer, owned, 0, viewLayers);
            if (!DepthPlaneReuse()) texture->MarkRefreshedPerUse();
        }
        return texture;
    }

    const Context context;
    const std::uint64_t address;
    const VkExtent2D extent;
    const VkFormat format;
    const std::uint32_t layers;
    std::uint32_t resident;
    VkDeviceSize imageBytes = 0;
    std::uint64_t lastUse = 0;
    std::uint64_t lastPresent = 0;
    VkDeviceSize HeldBytes() const { return imageBytes + (staging != nullptr ? staging->Size() : 0u) + (conversion != nullptr ? conversion->Size() : 0u); }

private:
    struct GuestLayer {
        std::uint64_t address = 0;
        std::uint64_t bytes = 0;
        TextureTileMode tileMode = TextureTileMode::kLinear;
        std::uint32_t pipeBankXor = 0;
        bool thick = false;
        std::uint64_t generation = 0;
        bool uncommitted = false;
    };

    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    std::shared_ptr<OwnedImage> owned;
    std::shared_ptr<DeviceBuffer> staging;
    std::shared_ptr<DeviceBuffer> conversion;
    std::map<std::array<std::uint32_t, 7>, std::shared_ptr<Texture>> textures;
    std::vector<GuestLayer> guestLayers;
    std::vector<DepthPlaneSlice> surfaceLayers;
    bool filled = false;

    void record(std::span<const DepthPlaneSlice> slices, const GuestTextureResource& resource, const SurfaceGeometry& geometry, std::span<const std::uint32_t> copiedLayers, std::span<const std::shared_ptr<Buffer>> uploads, std::span<const std::uint32_t> uploadLayers, const std::shared_ptr<DeviceBuffer>& staging, VkDeviceSize stagingLayerStride) {
        const auto requested = static_cast<std::uint32_t>(slices.size());
        std::vector<std::uint32_t> convertedLayers;
        for (const auto layer : copiedLayers) {
            if (slices[layer].convert) convertedLayers.push_back(layer);
        }
        if (!uploads.empty() || !convertedLayers.empty()) {
            Require(context.detiler != nullptr, "depth plane copy requires a texture detiler");
            context.detiler->BeginBatch();
        }
        const VkDeviceSize r16SlotBytes = static_cast<VkDeviceSize>(paddedDepthRowTexels(extent.width)) * extent.height * 2u;
        const VkDeviceSize hostSlotBytes = static_cast<VkDeviceSize>(extent.width) * extent.height * 4u;
        const VkDeviceSize r16Base = convertedLayers.empty() ? 0u : static_cast<VkDeviceSize>(staging->Size()) - r16SlotBytes * requested;
        if (!convertedLayers.empty()) {
            Require(staging->Size() >= r16SlotBytes * requested, "a converted depth plane copy needs its staging tail");
        }
        if (!convertedLayers.empty() && (conversion == nullptr || conversion->Size() < hostSlotBytes * requested)) {
            if (conversion != nullptr) {
                if (auto* current = Recorder::Active(); current != nullptr && current->Device() == context.device) current->Keep(conversion, conversion->Size());
            }
            conversion = std::make_shared<DeviceBuffer>(context, static_cast<std::size_t>(hostSlotBytes * requested), VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        }
        auto* recorder = RecorderFor(context);
        std::unique_ptr<CommandBatch> batch;
        if (recorder == nullptr) batch = std::make_unique<CommandBatch>(context);
        const auto commands = recorder != nullptr ? recorder->Commands(uploads.empty() ? PassBreak::Copy : PassBreak::Upload) : batch->Handle();
        const auto registerValidation = [&](std::function<void()> validation) {
            if (recorder != nullptr) recorder->OnValidated(std::move(validation));
            else batch->OnValidated(std::move(validation));
        };
        const auto barrier = context.Resolved(&DeviceFunctions::cmdPipelineBarrier, "vkCmdPipelineBarrier");
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
        std::vector<VkBufferImageCopy> regions;
        const auto& mip = geometry.mips.front();
        const auto region = [&](std::uint32_t layer, VkImageAspectFlags aspectMask, std::uint32_t imageLayer) {
            VkBufferImageCopy copy{};
            copy.bufferOffset = static_cast<VkDeviceSize>(layer) * stagingLayerStride + mip.linearOffset;
            copy.bufferRowLength = mip.pitchBytes / texelBytes();
            copy.imageSubresource = {aspectMask, 0, imageLayer, 1};
            copy.imageExtent = {extent.width, extent.height, 1};
            return copy;
        };
        const auto convertedRegion = [&](std::uint32_t layer) {
            VkBufferImageCopy copy{};
            copy.bufferOffset = r16Base + r16SlotBytes * layer;
            copy.bufferRowLength = paddedDepthRowTexels(extent.width);
            copy.imageSubresource = {aspect(), 0, layer, 1};
            copy.imageExtent = {extent.width, extent.height, 1};
            return copy;
        };
        if (recorder != nullptr) {
            recorder->Keep(staging, staging->Size());
            if (conversion != nullptr) recorder->Keep(conversion, conversion->Size());
            if (owned != nullptr) recorder->Keep(owned);
        }
        for (const auto layer : copiedLayers) {
            const auto& slice = slices[layer];
            const VkImageAspectFlags copyAspect = slice.convert ? VK_IMAGE_ASPECT_DEPTH_BIT : sourceAspect();
            VkImage copySource = slice.image;
            VkImageLayout copySourceLayout = VK_IMAGE_LAYOUT_GENERAL;
            std::uint32_t copySourceLayer = slice.layer;
            if (slice.hostScaled && slice.upload != nullptr) {
                if (recorder != nullptr) recorder->Keep(slice.upload);
                else batch->Keep(slice.upload);
                VkImageMemoryBarrier toDst{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
                toDst.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                toDst.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                toDst.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
                toDst.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                toDst.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                toDst.image = slice.upload->image;
                toDst.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT | (HasStencil(slice.hostFormat) ? VK_IMAGE_ASPECT_STENCIL_BIT : 0u), 0, 1, 0, 1};
                barrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toDst);
                VkImageBlit blit{};
                blit.srcSubresource = {copyAspect, 0, slice.layer, 1};
                blit.srcOffsets[1] = {static_cast<std::int32_t>(slice.hostExtent.width), static_cast<std::int32_t>(slice.hostExtent.height), 1};
                blit.dstSubresource = {copyAspect, 0, 0, 1};
                blit.dstOffsets[1] = {static_cast<std::int32_t>(extent.width), static_cast<std::int32_t>(extent.height), 1};
                context.Function<PFN_vkCmdBlitImage>("vkCmdBlitImage")(commands, slice.image, VK_IMAGE_LAYOUT_GENERAL, slice.upload->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_NEAREST);
                VkImageMemoryBarrier toSrc = toDst;
                toSrc.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                toSrc.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
                toSrc.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
                toSrc.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
                barrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toSrc);
                copySource = slice.upload->image;
                copySourceLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
                copySourceLayer = 0;
            }
            if (slice.convert) {
                VkBufferImageCopy copy{};
                copy.bufferOffset = hostSlotBytes * layer;
                copy.bufferRowLength = 0;
                copy.imageSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, copySourceLayer, 1};
                copy.imageExtent = {extent.width, extent.height, 1};
                context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(commands, copySource, copySourceLayout, conversion->Handle(), 1, &copy);
            } else {
                const auto copy = region(layer, sourceAspect(), copySourceLayer);
                context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(commands, copySource, copySourceLayout, staging->Handle(), 1, &copy);
                regions.push_back(region(layer, aspect(), layer));
            }
        }
        if (!uploads.empty() || !convertedLayers.empty()) {
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_HOST_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
            for (std::size_t upload = 0; upload < uploads.size(); ++upload) {
                const auto layer = uploadLayers[upload];
                if (recorder != nullptr) recorder->Keep(uploads[upload], uploads[upload]->Bytes().size());
                context.detiler->Dispatch(commands, resource.tileMode, texelBytes(), uploads[upload]->Handle(), 0, staging->Handle(), static_cast<std::uint64_t>(layer) * stagingLayerStride, geometry.mips.front(), false, layer, geometry.thick, {.pipeBankXor = resource.pipeBankXor});
                regions.push_back(region(layer, aspect(), layer));
            }
            for (const auto layer : convertedLayers) {
                context.detiler->DispatchDepthConvert(commands, conversion->Handle(), hostSlotBytes * layer, staging->Handle(), r16Base + r16SlotBytes * layer, extent.width, extent.height, extent.width * 4u, paddedDepthRowTexels(extent.width) * 2u, slices[layer].hostFormat, false, registerValidation);
                regions.push_back(convertedRegion(layer));
            }
        }
        VkImageMemoryBarrier toTransfer{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        toTransfer.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
        toTransfer.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        toTransfer.oldLayout = filled ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED;
        toTransfer.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        toTransfer.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toTransfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toTransfer.image = image;
        toTransfer.subresourceRange = {aspect(), 0, 1, 0, layers};
        const VkBufferMemoryBarrier staged{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, staging->Handle(), 0, VK_WHOLE_SIZE};
        barrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 1, &staged, 1, &toTransfer);
        context.Function<PFN_vkCmdCopyBufferToImage>("vkCmdCopyBufferToImage")(commands, staging->Handle(), image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, static_cast<std::uint32_t>(regions.size()), regions.data());
        VkImageMemoryBarrier toGeneral = toTransfer;
        toGeneral.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        toGeneral.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        toGeneral.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        toGeneral.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        barrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &toGeneral);
        filled = true;
        if (batch) batch->SubmitAndWait();
        else Recorder::CountBarriers(Recorder::CommandClass::Draw, 3);
    }

    std::uint32_t texelBytes() const {
        return format == VK_FORMAT_D32_SFLOAT ? 4u : (format == VK_FORMAT_R8_UINT || format == VK_FORMAT_R8_UNORM) ? 1u : 2u;
    }

    VkDeviceSize sliceBytes() const {
        return static_cast<VkDeviceSize>(extent.width) * extent.height * texelBytes();
    }

    VkImageAspectFlags sourceAspect() const {
        return (format == VK_FORMAT_R8_UINT || format == VK_FORMAT_R8_UNORM) ? VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_DEPTH_BIT;
    }

    VkImageAspectFlags aspect() const {
        return (format == VK_FORMAT_R16_UINT || format == VK_FORMAT_R8_UINT || format == VK_FORMAT_R8_UNORM) ? VK_IMAGE_ASPECT_COLOR_BIT : VK_IMAGE_ASPECT_DEPTH_BIT;
    }

    void release() noexcept {
        for (const auto& [key, texture] : textures) {
            static_cast<void>(key);
            if (texture == nullptr || texture.use_count() <= 1) continue;
            try {
                NoteReleasedTexture(texture, address);
            } catch (...) {
                texture->MarkReleased();
            }
        }
        textures.clear();
        staging.reset();
        conversion.reset();
        if (owned != nullptr) owned.reset();
        else {
            if (image) context.Function<PFN_vkDestroyImage>("vkDestroyImage")(context.device, image, nullptr);
            if (memory) MemoryAccounting::Free(context, memory);
        }
        image = VK_NULL_HANDLE;
        memory = VK_NULL_HANDLE;
    }
};

std::uint32_t backedPlaneLayers(std::uint64_t address, const SurfaceGeometry& geometry, std::span<const DepthPlaneSlice> slices) {
    const auto declared = static_cast<std::uint32_t>(slices.size());
    if (geometry.thick || geometry.layerBytes == 0u) return declared;
    std::uint32_t backed = 0;
    for (auto layer = declared; layer > 0u; --layer) {
        if (slices[layer - 1u].image != VK_NULL_HANDLE) {
            backed = layer;
            break;
        }
    }
    const auto bytes = geometry.GuestLayerOffset(declared);
    const auto ranges = GuestMemory::CommittedRanges(address, static_cast<std::size_t>(bytes));
    if (!ranges.empty()) {
        const auto end = std::min(ranges.back().second, address + bytes);
        if (end > address) backed = std::max(backed, static_cast<std::uint32_t>((end - address - 1u) / geometry.layerBytes) + 1u);
    }
    return backed;
}

std::map<std::tuple<VkDevice, std::uint64_t, std::uint32_t, std::uint32_t, VkFormat>, std::unique_ptr<DepthPlaneCopy>>& planeCopies() {
    static auto* copies = new std::map<std::tuple<VkDevice, std::uint64_t, std::uint32_t, std::uint32_t, VkFormat>, std::unique_ptr<DepthPlaneCopy>>();
    return *copies;
}

struct CachedPlaneCopyBudget {
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    std::uint64_t present = 0;
    VkDeviceSize budget = 0;
};

std::map<VkDevice, CachedPlaneCopyBudget>& planeCopyBudgets() {
    static auto* budgets = new std::map<VkDevice, CachedPlaneCopyBudget>();
    return *budgets;
}

std::uint64_t& planeCopyClock() {
    static std::uint64_t clock = 0;
    return clock;
}

bool systemMemoryHeap(const VkPhysicalDeviceMemoryProperties& memory, std::uint32_t heap) {
    bool typed = false;
    for (std::uint32_t type = 0; type < std::min<std::uint32_t>(memory.memoryTypeCount, VK_MAX_MEMORY_TYPES); ++type) {
        if (memory.memoryTypes[type].heapIndex != heap) continue;
        if ((memory.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) == 0) return false;
        typed = true;
    }
    return typed;
}

VkDeviceSize depthPlaneCopyBudget(const Context& context, std::uint64_t present) {
    static const std::optional<VkDeviceSize> configured = []() -> std::optional<VkDeviceSize> {
        const char* text = std::getenv("APS5_DEPTH_PLANE_COPY_MIB");
        if (text == nullptr) return std::nullopt;
        return static_cast<VkDeviceSize>(std::strtoull(text, nullptr, 10)) << 20u;
    }();
    if (configured.has_value()) return *configured;
    if (context.memoryProperties2 == nullptr || context.physical == VK_NULL_HANDLE) return DepthPlaneCopyBudget(context.BudgetMemory(), nullptr, context.memoryPolicy.stagingPoolInSystemMemory);
    auto& budgets = planeCopyBudgets();
    if (context.device != VK_NULL_HANDLE) {
        if (const auto it = budgets.find(context.device); it != budgets.end() && it->second.physical == context.physical && it->second.present == present) return it->second.budget;
    }
    const auto reported = context.ReportedBudget();
    const auto budget = DepthPlaneCopyBudget(context.BudgetMemory(), &reported, context.memoryPolicy.stagingPoolInSystemMemory);
    if (context.device != VK_NULL_HANDLE) budgets[context.device] = {context.physical, present, budget};
    return budget;
}

bool evictPlaneCopies(const Context& context, const std::tuple<VkDevice, std::uint64_t, std::uint32_t, std::uint32_t, VkFormat>& keep) {
    auto& copies = planeCopies();
    bool evictable = false;
    VkDeviceSize total = 0;
    for (const auto& entry : copies) {
        if (std::get<0>(entry.first) != context.device) continue;
        total += entry.second->HeldBytes();
        if (entry.first != keep) evictable = true;
    }
    if (!evictable) return false;
    const auto present = Recorder::Presents();
    const auto budget = depthPlaneCopyBudget(context, present);
    if (budget == 0) return false;
    const auto ceiling = budget + std::min(budget, std::numeric_limits<VkDeviceSize>::max() - budget);
    bool evicted = false;
    while (total > budget) {
        const bool over = total > ceiling;
        auto oldest = copies.end();
        for (auto it = copies.begin(); it != copies.end(); ++it) {
            if (std::get<0>(it->first) != context.device || it->first == keep || (!over && it->second->lastPresent + 1u >= present)) continue;
            if (oldest == copies.end() || it->second->lastUse < oldest->second->lastUse) oldest = it;
        }
        if (oldest == copies.end()) break;
        total -= oldest->second->HeldBytes();
        copies.erase(oldest);
        evicted = true;
    }
    return evicted;
}

struct LayeredSlice {
    DepthSurface* surface;
    std::uint32_t layer;
};

class LayeredDepthStorage {
public:
    LayeredDepthStorage(const Context& context, const GuestTextureResource& resource, const DepthTarget& base, std::uint32_t bytesPerTexel, std::uint32_t firstLayer, std::uint32_t layers) : context(context), base(base), extent(base.extent), bytesPerTexel(bytesPerTexel), firstLayer(firstLayer), layers(layers), hostFormat(HostDepthFormat(context, base.format)) {
        const auto bytes = SurfaceGuestBytes(resource);
        layerPitchBytes = DescribeSurface(resource).GuestLayerOffset(1);
        StorageTexture::FlushPending(resource.baseAddress, static_cast<std::size_t>(bytes), nullptr, "storage image creation", PublishScope::None);
        const bool d16 = base.format == VK_FORMAT_D16_UNORM || base.format == VK_FORMAT_D16_UNORM_S8_UINT;
        const auto format = ResolveTextureFormat(resource.format);
        const bool raw16 = d16 && (format == VK_FORMAT_R16_SNORM || format == VK_FORMAT_R16_SINT || format == VK_FORMAT_R16_SFLOAT);
        storage = raw16 ? StorageTexture::CreateRaw16Depth(context, *context.detiler, resource, 0) : StorageTexture::Create(context, *context.detiler, resource, 0);
        Require(storage->ImageLayers() == layers, "a layered depth storage view's image does not hold its layers");
        if (!DirectDepthCopy(context, hostFormat, VK_IMAGE_ASPECT_DEPTH_BIT, storage->ImageFormat())) {
            const auto stagingBytes = std::max<VkDeviceSize>(stagingSliceBytes(), paddedR16Bytes());
            staging = std::make_shared<DeviceBuffer>(context, static_cast<std::size_t>(stagingBytes) * layers, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
            if (fallbackDepthFormat(base.format, hostFormat)) conversion = std::make_shared<DeviceBuffer>(context, static_cast<std::size_t>(hostSliceBytes()) * layers, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        }
    }

    void Copy(std::span<const LayeredSlice> slices, bool toStorage) {
        if (slices.empty()) return;
        for (const auto& slice : slices) Require(slice.surface->hostFormat == hostFormat && !slice.surface->hostScaled, "a layered depth storage copy mixes depth host formats or render scales");
        const bool useD16S8D24Lookup = !toStorage && base.format == VK_FORMAT_D16_UNORM_S8_UINT && hostFormat == VK_FORMAT_D24_UNORM_S8_UINT;
        if (useD16S8D24Lookup) {
            Require(context.detiler != nullptr, "a layered D16S8-to-D24 lookup requires a texture detiler");
            context.detiler->PrepareD16S8D24Lookup();
        }
        auto* recorder = Recorder::Active();
        Require(recorder != nullptr, "depth surface storage copies need an active recorder");
        const auto commands = recorder->Commands(PassBreak::Copy);
        recorder->Keep(storage);
        const auto timing = recorder->BeginGpuTiming(Recorder::CommandClass::Copy);
        std::vector<VkBufferImageCopy> storageRegions;
        const auto region = [&](std::uint32_t layer, VkImageAspectFlags aspect, std::uint32_t imageLayer, std::uint64_t offset) {
            VkBufferImageCopy copy{};
            copy.bufferOffset = offset;
            copy.imageSubresource = {aspect, 0, imageLayer, 1};
            copy.imageExtent = {extent.width, extent.height, 1};
            return copy;
        };
        for (const auto& slice : slices) storageRegions.push_back(region(slice.layer, VK_IMAGE_ASPECT_COLOR_BIT, slice.layer, stagingSliceBytes() * slice.layer));
        if (!fallbackDepthFormat(base.format, hostFormat) && DirectDepthCopy(context, hostFormat, VK_IMAGE_ASPECT_DEPTH_BIT, storage->ImageFormat())) {
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
            for (const auto& slice : slices) {
                const VkImageSubresourceLayers depthLayers{VK_IMAGE_ASPECT_DEPTH_BIT, 0, slice.surface->layer, 1};
                const VkImageSubresourceLayers colorLayers{VK_IMAGE_ASPECT_COLOR_BIT, 0, slice.layer, 1};
                const VkImageCopy copy{toStorage ? depthLayers : colorLayers, {0, 0, 0}, toStorage ? colorLayers : depthLayers, {0, 0, 0}, {extent.width, extent.height, 1}};
                context.Function<PFN_vkCmdCopyImage>("vkCmdCopyImage")(commands, toStorage ? slice.surface->image : storage->Image(), VK_IMAGE_LAYOUT_GENERAL, toStorage ? storage->Image() : slice.surface->image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
                directDepthCopies.fetch_add(1, std::memory_order_relaxed);
            }
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
            Recorder::CountBarriers(Recorder::CommandClass::Copy, 2);
            recorder->EndGpuTiming(timing, sliceBytes() * slices.size());
            return;
        }
        const auto copyToBuffer = context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer");
        const auto copyToImage = context.Function<PFN_vkCmdCopyBufferToImage>("vkCmdCopyBufferToImage");
        std::uint32_t uploadBarriers = 0;
        if (fallbackDepthFormat(base.format, hostFormat)) {
            Require(context.detiler != nullptr, "a layered depth conversion requires a texture detiler");
            Require(conversion != nullptr, "a layered depth conversion needs its staging buffers");
            if (!toStorage) for (const auto& slice : slices) slice.surface->PrepareDepthUpload();
            const auto hostLayerBytes = hostSliceBytes();
            const auto paddedLayerBytes = paddedR16Bytes();
            const auto paddedWidth = paddedDepthRowTexels(extent.width);
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
            if (toStorage) {
                for (const auto& slice : slices) {
                    const auto copy = region(slice.layer, VK_IMAGE_ASPECT_DEPTH_BIT, slice.surface->layer, hostLayerBytes * slice.layer);
                    copyToBuffer(commands, slice.surface->image, VK_IMAGE_LAYOUT_GENERAL, conversion->Handle(), 1, &copy);
                }
                RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
                for (const auto& slice : slices) context.detiler->DispatchDepthConvert(commands, conversion->Handle(), hostLayerBytes * slice.layer, staging->Handle(), paddedLayerBytes * slice.layer, extent.width, extent.height, extent.width * 4u, paddedWidth * 2u, hostFormat, false, [&](std::function<void()> validation) { recorder->OnValidated(std::move(validation)); });
                RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
                for (const auto& slice : slices) {
                    auto copy = region(slice.layer, VK_IMAGE_ASPECT_COLOR_BIT, slice.layer, paddedLayerBytes * slice.layer);
                    copy.bufferRowLength = paddedWidth;
                    copyToImage(commands, staging->Handle(), storage->Image(), VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
                }
            } else {
                for (const auto& slice : slices) {
                    auto copy = region(slice.layer, VK_IMAGE_ASPECT_COLOR_BIT, slice.layer, paddedLayerBytes * slice.layer);
                    copy.bufferRowLength = paddedWidth;
                    copyToBuffer(commands, storage->Image(), VK_IMAGE_LAYOUT_GENERAL, staging->Handle(), 1, &copy);
                }
                RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
                for (const auto& slice : slices) context.detiler->DispatchDepthConvert(commands, staging->Handle(), paddedLayerBytes * slice.layer, conversion->Handle(), hostLayerBytes * slice.layer, extent.width, extent.height, paddedWidth * 2u, extent.width * 4u, hostFormat, true, [&](std::function<void()> validation) { recorder->OnValidated(std::move(validation)); }, useD16S8D24Lookup);
                RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
                for (const auto& slice : slices) {
                    const auto copy = region(slice.layer, VK_IMAGE_ASPECT_DEPTH_BIT, 0, hostLayerBytes * slice.layer);
                    if (slice.surface->CopyStagingToDepth(commands, conversion->Handle(), {&copy, 1}, recorder)) uploadBarriers += 2;
                }
            }
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
            recorder->Keep(staging, staging->Size());
            recorder->Keep(conversion, conversion->Size());
            Recorder::CountBarriers(Recorder::CommandClass::Copy, 4 + uploadBarriers);
            recorder->EndGpuTiming(timing, sliceBytes() * slices.size());
            return;
        }
        if (staging == nullptr) staging = std::make_shared<DeviceBuffer>(context, static_cast<std::size_t>(stagingSliceBytes()) * layers, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
        if (toStorage) {
            for (const auto& slice : slices) {
                const auto copy = region(slice.layer, VK_IMAGE_ASPECT_DEPTH_BIT, slice.surface->layer, stagingSliceBytes() * slice.layer);
                copyToBuffer(commands, slice.surface->image, VK_IMAGE_LAYOUT_GENERAL, staging->Handle(), 1, &copy);
            }
        } else {
            copyToBuffer(commands, storage->Image(), VK_IMAGE_LAYOUT_GENERAL, staging->Handle(), static_cast<std::uint32_t>(storageRegions.size()), storageRegions.data());
        }
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
        if (toStorage) {
            copyToImage(commands, staging->Handle(), storage->Image(), VK_IMAGE_LAYOUT_GENERAL, static_cast<std::uint32_t>(storageRegions.size()), storageRegions.data());
        } else {
            for (const auto& slice : slices) {
                const auto copy = region(slice.layer, VK_IMAGE_ASPECT_DEPTH_BIT, 0, stagingSliceBytes() * slice.layer);
                if (slice.surface->CopyStagingToDepth(commands, staging->Handle(), {&copy, 1}, recorder)) uploadBarriers += 2;
            }
        }
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
        recorder->Keep(staging, staging->Size());
        Recorder::CountBarriers(Recorder::CommandClass::Copy, 3 + uploadBarriers);
        recorder->EndGpuTiming(timing, sliceBytes() * slices.size());
    }

    const Context context;
    const DepthTarget base;
    const VkExtent2D extent;
    const std::uint32_t bytesPerTexel;
    const std::uint32_t firstLayer;
    const std::uint32_t layers;
    const VkFormat hostFormat;
    std::uint64_t layerPitchBytes = 0;
    std::shared_ptr<StorageTexture> storage;

private:
    std::shared_ptr<DeviceBuffer> staging;
    std::shared_ptr<DeviceBuffer> conversion;

    VkDeviceSize sliceBytes() const {
        return static_cast<VkDeviceSize>(extent.width) * extent.height * bytesPerTexel;
    }

    VkDeviceSize stagingSliceBytes() const {
        return (sliceBytes() + 3u) & ~VkDeviceSize{3u};
    }

    VkDeviceSize hostSliceBytes() const {
        return static_cast<VkDeviceSize>(extent.width) * extent.height * 4u;
    }

    VkDeviceSize paddedR16Bytes() const {
        return static_cast<VkDeviceSize>(paddedDepthRowTexels(extent.width)) * extent.height * 2u;
    }
};

std::map<std::tuple<VkDevice, std::uint64_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, int, int, std::uint32_t, std::uint32_t, VkFormat>, std::unique_ptr<LayeredDepthStorage>>& layeredStorages() {
    static auto* storages = new std::map<std::tuple<VkDevice, std::uint64_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, int, int, std::uint32_t, std::uint32_t, VkFormat>, std::unique_ptr<LayeredDepthStorage>>();
    return *storages;
}

bool sameStorage(const DepthTarget& a, const DepthTarget& b) {
    return a.address == b.address && a.stencilAddress == b.stencilAddress && a.extent.width == b.extent.width && a.extent.height == b.extent.height && a.format == b.format && a.samples == b.samples && (a.samples == 1u || (a.htileAddress == b.htileAddress && a.htileStencil == b.htileStencil && a.depthSwizzle == b.depthSwizzle && a.pipeBankXor == b.pipeBankXor && a.firstSlice == b.firstSlice && a.lastSlice == b.lastSlice && a.iterate256 == b.iterate256 && a.htilePipeAligned == b.htilePipeAligned && a.htileVrsEncoding == b.htileVrsEncoding && a.htileDepthOnly == b.htileDepthOnly && a.gcn == b.gcn && a.gcnSliceTiles == b.gcnSliceTiles && a.gcnDepthTileIndex == b.gcnDepthTileIndex && a.gcnStencilTileIndex == b.gcnStencilTileIndex && a.gcnDepthTileSplit == b.gcnDepthTileSplit && a.gcnStencilTileSplit == b.gcnStencilTileSplit));
}

bool sameSurface(const DepthTarget& a, const DepthTarget& b) {
    return sameStorage(a, b) && a.gcnTileMode == b.gcnTileMode && a.firstSlice == b.firstSlice;
}

bool sameLayoutWithin(const DepthTarget& owner, const DepthTarget& target) {
    if (owner.samples == 1u || owner.htileAddress != 0u || owner.depthSwizzle != 24u || target.extent.width > owner.extent.width || target.extent.height > owner.extent.height) return false;
    auto resized = target;
    resized.extent = owner.extent;
    if (!sameSurface(owner, resized)) return false;
    const auto depthBytes = owner.format == VK_FORMAT_D16_UNORM || owner.format == VK_FORMAT_D16_UNORM_S8_UINT ? 2u : 4u;
    for (const auto elementBytes : {depthBytes, owner.stencilAddress != 0u ? 1u : depthBytes}) {
        const MultisampleTextureLayout held(TextureTileMode::kZ64KBX, elementBytes, owner.samples, owner.extent.width, owner.extent.height, 1u, owner.pipeBankXor);
        const MultisampleTextureLayout bound(TextureTileMode::kZ64KBX, elementBytes, owner.samples, target.extent.width, target.extent.height, 1u, owner.pipeBankXor);
        if (held.Pitch() != bound.Pitch() || held.PaddedHeight() != bound.PaddedHeight() || held.Bytes() != bound.Bytes()) return false;
    }
    return true;
}

bool holdsTarget(const DepthTarget& owner, const DepthTarget& target) {
    return sameSurface(owner, target) || sameLayoutWithin(owner, target);
}

std::recursive_mutex& surfacesMutex() {
    static std::recursive_mutex mutex;
    return mutex;
}

std::vector<std::unique_ptr<DepthSurface>>& surfaces() {
    static auto* list = new std::vector<std::unique_ptr<DepthSurface>>();
    return *list;
}

std::atomic<std::uint64_t> surfacesSerial{0};

struct LivePlane {
    std::uint64_t begin;
    std::uint64_t end;
    std::size_t order;
    DepthSurface* surface;
};

class LivePlanes {
public:
    std::span<const LivePlane> At(std::uint64_t address) const {
        const auto found = std::ranges::equal_range(planes_, address, {}, &LivePlane::begin);
        return {found.begin(), found.end()};
    }

    template <typename Visit>
    bool AnyOverlapping(std::uint64_t address, std::uint64_t end, Visit&& visit) const {
        const auto first = std::ranges::lower_bound(planes_, address > longest_ ? address - longest_ : 0u, {}, &LivePlane::begin);
        for (auto plane = first; plane != planes_.end() && plane->begin < end; ++plane) {
            if (address < plane->end && visit(*plane)) return true;
        }
        return false;
    }

    void Refresh() {
        const std::pair current{surfacesSerial.load(std::memory_order_acquire), surfaces().size()};
        if (listed_ == current) return;
        planes_.clear();
        longest_ = 0;
        for (const auto& surface : surfaces()) {
            if (surface->retired) continue;
            const auto order = planes_.size();
            planes_.push_back({surface->target.address, surface->DepthEnd(), order, surface.get()});
            planes_.push_back({surface->target.stencilAddress, surface->StencilEnd(), order, surface.get()});
        }
        for (const auto& plane : planes_) longest_ = std::max(longest_, plane.end - plane.begin);
        std::ranges::sort(planes_, {}, [](const LivePlane& plane) { return std::pair{plane.begin, plane.order}; });
        listed_ = current;
    }

private:
    std::vector<LivePlane> planes_;
    std::uint64_t longest_ = 0;
    std::pair<std::uint64_t, std::size_t> listed_{};
};

const LivePlanes& livePlanes() {
    static auto* planes = new LivePlanes();
    planes->Refresh();
    return *planes;
}

DepthSurface* drawnSurface(const Context& context, const DepthTarget& target) {
    DepthSurface* retired = nullptr;
    DepthSurface* within = nullptr;
    for (const auto& candidate : surfaces()) {
        if (!candidate->active->load(std::memory_order_acquire) || candidate->context.device != context.device) continue;
        if (sameSurface(candidate->target, target)) {
            if (!candidate->retired) return candidate.get();
            if (retired == nullptr) retired = candidate.get();
        }
        if (within == nullptr && sameLayoutWithin(candidate->target, target)) within = candidate.get();
    }
    return retired != nullptr ? retired : within;
}

struct PlaneOwner {
    DepthSurface* surface = nullptr;
    std::uint64_t serial = 0;
};

using PlaneOwners = std::map<std::pair<VkDevice, std::uint64_t>, PlaneOwner>;

std::uint64_t planeBinds = 0;

PlaneOwners& depthOwners() {
    static auto* owners = new PlaneOwners();
    return *owners;
}

PlaneOwners& stencilOwners() {
    static auto* owners = new PlaneOwners();
    return *owners;
}

bool mirrorable(const DepthTarget& target);
GuestTextureResource stencilResource(const DepthTarget& target);
std::uint32_t planeSliceXor(const GuestTextureResource& resource, std::uint32_t slice);
void storePlane(DepthSurface& surface, VkImageAspectFlagBits aspect);

bool samePlaneLayout(const DepthTarget& owner, const DepthTarget& target, VkImageAspectFlagBits aspect) {
    if (owner.firstSlice == target.firstSlice) return true;
    if (aspect == VK_IMAGE_ASPECT_STENCIL_BIT) return !stencilMirrorable(target) || !stencilMirrorable(owner) || stencilResource(owner).pipeBankXor == stencilResource(target).pipeBankXor;
    return !mirrorable(target) || !mirrorable(owner) || mirrorResource(owner).pipeBankXor == mirrorResource(target).pipeBankXor;
}

bool ownsPlane(const DepthSurface& surface);
void retireStoringStale(DepthSurface& surface);

bool storePendingDepth(const DepthSurface& surface, const DepthSurface* inherited) {
    if (!mirrorable(surface.target)) return false;
    bool stored = false;
    for (const auto& other : surfaces()) {
        if (other.get() == &surface || other.get() == inherited || other->context.device != surface.context.device || other->target.address != surface.target.address) continue;
        if (!other->active->load(std::memory_order_acquire) || !other->AnyStale()) continue;
        if (ownsPlane(*other)) storePlane(*other, VK_IMAGE_ASPECT_DEPTH_BIT);
        else retireStoringStale(*other);
        stored = true;
    }
    return stored;
}

bool takePlane(DepthSurface& surface, PlaneOwners& owners, std::uint64_t address, VkImageAspectFlagBits aspect, bool created, VkImageAspectFlags clearAspects) {
    auto& entry = owners[{surface.context.device, address}];
    auto* owner = entry.surface;
    const bool sameImage = owner != nullptr && owner->active->load(std::memory_order_acquire) && owner != &surface && owner->target.format == surface.target.format && owner->target.samples == surface.target.samples && owner->target.extent.width == surface.target.extent.width && owner->target.extent.height == surface.target.extent.height;
    const bool compatible = sameImage && samePlaneLayout(owner->target, surface.target, aspect);
    if (sameImage && !compatible) {
        const bool filled = aspect == VK_IMAGE_ASPECT_DEPTH_BIT ? surface.depthFill.has_value() : surface.stencilFill.has_value();
        const bool sharesHtile = surface.htileTarget.htileAddress != 0u && surface.htileTarget.htileAddress == owner->htileTarget.htileAddress;
        const bool ownerStoresClear = sharesHtile && (aspect == VK_IMAGE_ASPECT_STENCIL_BIT ? owner->stencilWrittenSinceClear : owner->writtenSinceClear);
        if ((owner->pendingClear & aspect) == 0 && (surface.pendingClear & aspect) != 0 && (filled || ownerStoresClear)) {
            surface.ForgetClear(aspect);
            if (aspect == VK_IMAGE_ASPECT_STENCIL_BIT) retireStencil(surface);
        }
    }
    if (aspect == VK_IMAGE_ASPECT_DEPTH_BIT && owner != nullptr && owner != &surface && !sameImage && (owner->pendingClear & aspect) == 0 && surface.depthFill.has_value()) surface.ForgetClear(aspect);
    const bool stored = aspect == VK_IMAGE_ASPECT_DEPTH_BIT && owner != &surface && storePendingDepth(surface, compatible && sameDepthPlaneLayout(surface.target, owner->target) ? owner : nullptr);
    if (sameImage && !compatible) {
        storePlane(*owner, aspect);
        if (created && (clearAspects & aspect) == 0) surface.unloadedPlanes |= aspect;
    }
    if (compatible && aspect == VK_IMAGE_ASPECT_DEPTH_BIT) surface.TakeGuestSnapshotFrom(*owner);
    if (compatible && (!created || (clearAspects & aspect) == 0)) {
        if ((owner->pendingClear & aspect) != 0) {
            if (aspect == VK_IMAGE_ASPECT_DEPTH_BIT) {
                surface.depthFill = owner->depthFill;
                surface.depthMark = std::max(surface.depthMark, owner->depthMark);
                surface.depthWrittenAt = std::max(surface.depthWrittenAt, owner->depthWrittenAt);
                surface.writtenSinceClear = false;
                surface.depthPosition = std::max(surface.depthPosition, owner->depthPosition);
            } else {
                surface.stencilFill = owner->stencilFill;
                if (surface.target.samples == 1u && (!surface.htileTarget.htileStencil || surface.htileTarget.htileAddress != owner->htileTarget.htileAddress) && !surface.stencilFill.has_value()) surface.stencilFill = owner->clearStencil;
                surface.stencilMark = std::max(surface.stencilMark, owner->stencilMark);
                surface.stencilWrittenAt = std::max(surface.stencilWrittenAt, owner->stencilWrittenAt);
                surface.stencilWrittenSinceClear = false;
                surface.stencilPosition = std::max(surface.stencilPosition, owner->stencilPosition);
            }
            if (!created || (aspect == VK_IMAGE_ASPECT_DEPTH_BIT ? surface.depthFill.has_value() : surface.stencilFill.has_value())) {
                const bool raised = (surface.pendingClear & aspect) == 0u;
                surface.pendingClear |= aspect;
                if (raised) noteDepthProducer();
            }
        } else {
            surface.CopyAspectFrom(*owner, aspect);
            if (aspect == VK_IMAGE_ASPECT_DEPTH_BIT) surface.writtenSinceClear = owner->writtenSinceClear;
            else surface.stencilWrittenSinceClear = owner->stencilWrittenSinceClear;
        }
        if (aspect == VK_IMAGE_ASPECT_STENCIL_BIT && surface.StencilMirrorable() && owner->StencilMirrorable()) {
            surface.stencilBaseline = owner->stencilBaseline;
            surface.stencilGeneration = owner->stencilGeneration;
            surface.stencilWrittenAt = std::max(surface.stencilWrittenAt, owner->stencilWrittenAt);
        }
        surface.unloadedPlanes = (surface.unloadedPlanes & ~static_cast<VkImageAspectFlags>(aspect)) | (owner->unloadedPlanes & aspect);
    }
    if (compatible && aspect == VK_IMAGE_ASPECT_DEPTH_BIT && sameDepthPlaneLayout(surface.target, owner->target)) surface.TakeStaleUnitsFrom(*owner);
    if (compatible && aspect == VK_IMAGE_ASPECT_STENCIL_BIT && surface.StencilMirrorable() && owner->stencilStale) {
        surface.MarkStencilStale(false, (clearAspects & aspect) != 0 ? std::nullopt : std::optional(owner->stencilPosition));
        retireStencil(*owner);
    }
    const bool retiled = compatible && !sameDepthPlaneLayout(surface.target, owner->target);
    if (stored && created && !retiled && !surface.AnyStale() && (clearAspects & aspect) == 0) surface.unloadedPlanes |= aspect;
    entry = {&surface, ++planeBinds};
    return compatible;
}

bool ownsPlane(const DepthSurface& surface) {
    const auto owns = [&](const PlaneOwners& owners) { return std::any_of(owners.begin(), owners.end(), [&](const auto& entry) { return entry.second.surface == &surface; }); };
    return owns(depthOwners()) || owns(stencilOwners());
}

bool takePlanes(DepthSurface& surface, bool created, VkImageAspectFlags clearAspects) {
    std::array<DepthSurface*, 2> displaced{};
    const auto previous = [&](PlaneOwners& owners, std::uint64_t address) {
        const auto found = owners.find({surface.context.device, address});
        return found == owners.end() || found->second.surface == &surface ? nullptr : found->second.surface;
    };
    displaced[0] = previous(depthOwners(), surface.target.address);
    if (surface.target.stencilAddress != 0) displaced[1] = previous(stencilOwners(), surface.target.stencilAddress);
    const bool depthSupplied = takePlane(surface, depthOwners(), surface.target.address, VK_IMAGE_ASPECT_DEPTH_BIT, created, clearAspects);
    if (surface.target.stencilAddress != 0) takePlane(surface, stencilOwners(), surface.target.stencilAddress, VK_IMAGE_ASPECT_STENCIL_BIT, created, clearAspects);
    for (std::size_t index = 0; index < displaced.size(); ++index) {
        auto* owner = displaced[index];
        if (owner == nullptr || (index == 1 && owner == displaced[0]) || owner->retired || owner->target.samples != 1u || ownsPlane(*owner)) continue;
        retireStoringStale(*owner);
    }
    return depthSupplied;
}

DepthSurface* planeSurface(VkDevice device, std::uint64_t address) {
    const auto depth = depthOwners().find({device, address});
    const auto stencil = stencilOwners().find({device, address});
    const bool hasDepth = depth != depthOwners().end() && depth->second.surface->active->load(std::memory_order_acquire);
    const bool hasStencil = stencil != stencilOwners().end() && stencil->second.surface->active->load(std::memory_order_acquire);
    if (hasDepth && (!hasStencil || depth->second.serial > stencil->second.serial)) return depth->second.surface;
    if (hasStencil) return stencil->second.surface;
    const auto planes = livePlanes().At(address);
    const auto found = std::find_if(planes.rbegin(), planes.rend(), [&](const auto& plane) { return plane.end != 0 && plane.surface->active->load(std::memory_order_acquire) && plane.surface->context.device == device; });
    return found == planes.rend() ? nullptr : found->surface;
}

DepthSurface* depthSlice(VkDevice device, std::uint64_t address, const DepthTarget& base) {
    auto* owner = planeSurface(device, address);
    if (owner == nullptr || owner->retired) return nullptr;
    const auto& target = owner->target;
    if (target.samples != 1u || target.address != address || target.extent.width != base.extent.width || target.extent.height != base.extent.height || target.format != base.format) return nullptr;
    return owner;
}

DepthSurface* stencilSlice(VkDevice device, std::uint64_t address, const DepthTarget& base) {
    auto* owner = planeSurface(device, address);
    if (owner == nullptr || owner->retired) return nullptr;
    const auto& target = owner->target;
    if (target.samples != 1u || target.stencilAddress == 0 || target.stencilAddress != address || target.extent.width != base.extent.width || target.extent.height != base.extent.height || !HasStencil(owner->hostFormat)) return nullptr;
    return owner;
}

bool readsPlaneLayout(const DepthSurface& surface, const GuestTextureResource& resource, std::uint32_t layer, VkImageAspectFlagBits aspect) {
    const bool stencil = aspect == VK_IMAGE_ASPECT_STENCIL_BIT;
    if (surface.target.gcnTileMode.has_value() || (stencil ? !surface.StencilMirrorable() : !mirrorable(surface.target))) return true;
    const auto plane = stencil ? stencilResource(surface.target) : mirrorResource(surface.target);
    return plane.pipeBankXor == (resource.pipeBankXor ^ planeSliceXor(plane, layer));
}

void settlePendingHtileClear(const Context& context, std::uint64_t address) {
    if (Recorder::InCompletion()) return;
    auto* recorder = RecorderFor(context);
    if (recorder == nullptr) return;
    std::pair<std::uint64_t, std::size_t> metadata;
    {
        std::lock_guard lock(surfacesMutex());
        const auto* surface = planeSurface(context.device, address);
        if (surface == nullptr || !surface->samplingActive || surface->clearGeneration == 0u || !surface->clearCompletionQueued || !surface->sampling.refusal.empty()) return;
        const auto& range = surface->sampling.initial[1];
        metadata = {range.address, range.bytes};
    }
    if (recorder->PendingWriteOverlaps(metadata.first, metadata.second)) recorder->SyncThrough(metadata.first, metadata.second);
}

std::map<std::uint64_t, std::size_t>& clearedHtiles() {
    static auto* cleared = new std::map<std::uint64_t, std::size_t>();
    return *cleared;
}

struct HtileFillState {
    std::uint64_t serial = 0u;
    bool pending = false;
};

std::map<std::uint64_t, HtileFillState>& htileFillStates() {
    static auto* states = new std::map<std::uint64_t, HtileFillState>();
    return *states;
}

std::uint64_t htileFillSerial = 0u;

class ClearedHtileUse {
public:
    ClearedHtileUse(std::unique_lock<std::recursive_mutex>& lock, const DepthTarget& target);
    ClearedHtileUse(const ClearedHtileUse&) = delete;
    ClearedHtileUse& operator=(const ClearedHtileUse&) = delete;
    ~ClearedHtileUse() { Release(true); }
    bool Cleared() const { return !record.empty(); }
    void Consume() { Release(false); }
    static bool Holds(std::uint64_t address) {
        for (const auto* use = first; use != nullptr; use = use->next) {
            if (use->record.key() == address) return true;
        }
        return false;
    }
    static void ForgetWritten(std::uint64_t begin, std::uint64_t end) {
        for (auto* use = first; use != nullptr; use = use->next) {
            if (use->record.key() < end && begin < use->record.key() + use->record.mapped()) use->restorable = false;
        }
    }
    static void ForgetFill(std::uint64_t serial) {
        for (auto* use = first; use != nullptr; use = use->next) {
            if (use->serial == serial) use->restorable = false;
        }
    }
    static bool RevertFill(std::uint64_t serial, std::size_t previousBytes, std::size_t copyBytes, std::uint64_t previousSerial) {
        for (auto* use = first; use != nullptr; use = use->next) {
            if (use->serial != serial) continue;
            use->record.mapped() = use->record.mapped() < copyBytes ? std::min(previousBytes, use->record.mapped()) : previousBytes;
            use->serial = previousSerial;
            return true;
        }
        return false;
    }

private:
    void Release(bool restore);

    inline static ClearedHtileUse* first = nullptr;
    std::unique_lock<std::recursive_mutex>& lock;
    std::map<std::uint64_t, std::size_t>::node_type record;
    std::uint64_t serial = 0u;
    bool restorable = true;
    ClearedHtileUse* next = nullptr;
};

bool pendingHtileFill(std::uint64_t address) {
    const auto& states = htileFillStates();
    const auto found = states.find(address);
    return found != states.end() && found->second.pending;
}

void publishRegisteredHtileFills() {
    const auto& cleared = clearedHtiles();
    std::erase_if(htileFillStates(), [&](const auto& state) { return !cleared.contains(state.first) && !ClearedHtileUse::Holds(state.first); });
    registeredHtileFills.store(cleared.size(), std::memory_order_release);
}

void forgetClearedHtiles(std::uint64_t address, std::size_t bytes) {
    struct Kept {
        std::uint64_t begin;
        std::size_t size;
        HtileFillState state;
    };
    auto& cleared = clearedHtiles();
    auto& states = htileFillStates();
    const auto end = address + bytes;
    ClearedHtileUse::ForgetWritten(address, end);
    std::vector<Kept> kept;
    const auto overlapped = std::erase_if(cleared, [&](const auto& entry) {
        const auto entryEnd = entry.first + entry.second;
        if (entry.first >= end || address >= entryEnd) return false;
        const auto found = states.find(entry.first);
        const auto state = found != states.end() ? found->second : HtileFillState{};
        if (entry.first < address) kept.push_back({entry.first, static_cast<std::size_t>(address - entry.first), state});
        if (entryEnd > end) kept.push_back({end, static_cast<std::size_t>(entryEnd - end), state});
        return true;
    });
    if (overlapped == 0u) return;
    for (const auto& part : kept) {
        const auto beside = cleared.find(part.begin);
        if (beside != cleared.end() && (part.state.pending || beside->second >= part.size)) continue;
        cleared[part.begin] = part.size;
        states[part.begin] = part.state;
    }
    publishRegisteredHtileFills();
}

std::map<std::uint64_t, std::size_t>::iterator findClearedHtile(const DepthTarget& target) {
    auto& cleared = clearedHtiles();
    if (target.htileAddress == 0) return cleared.end();
    return std::find_if(cleared.begin(), cleared.end(), [&](const auto& entry) { return HtileFillCovers(target, entry.first, entry.second); });
}

std::vector<bool> takeClearedHtiles(std::span<const DepthTarget> targets) {
    auto& cleared = clearedHtiles();
    std::vector<bool> taken;
    std::set<std::uint64_t> used;
    for (const auto& target : targets) {
        const auto found = findClearedHtile(target);
        taken.push_back(found != cleared.end());
        if (found != cleared.end()) used.insert(found->first);
    }
    for (const auto address : used) cleared.erase(address);
    return taken;
}

ClearedHtileUse::ClearedHtileUse(std::unique_lock<std::recursive_mutex>& lock, const DepthTarget& target) : lock(lock) {
    const auto found = findClearedHtile(target);
    if (found == clearedHtiles().end()) return;
    const auto state = htileFillStates().find(found->first);
    if (state != htileFillStates().end()) serial = state->second.serial;
    record = clearedHtiles().extract(found);
    next = std::exchange(first, this);
}

void ClearedHtileUse::Release(bool restore) {
    if (record.empty()) return;
    if (!lock.owns_lock()) lock.lock();
    auto** link = &first;
    while (*link != this) link = &(*link)->next;
    *link = next;
    const auto state = htileFillStates().find(record.key());
    if (restore && restorable && state != htileFillStates().end() && state->second.serial == serial) clearedHtiles().insert(std::move(record));
    record = {};
    publishRegisteredHtileFills();
}

std::vector<DepthSurface*> drawnDepths;
std::atomic<bool> drawnPlaneStored{false};

bool drawn(const DepthSurface* surface) {
    return std::find(drawnDepths.begin(), drawnDepths.end(), surface) != drawnDepths.end();
}

struct LayeredDepth {
    LayeredDepth(const Context& context, const DepthTarget& target, std::vector<DepthSurface*> slices) : context(context), target(target), slices(std::move(slices)), image(this->slices.front()->owned) {
        VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        viewInfo.image = image->image;
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        viewInfo.format = this->slices.front()->hostFormat;
        viewInfo.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT | (target.stencilAddress != 0 ? VK_IMAGE_ASPECT_STENCIL_BIT : 0u), 0, 1, this->slices.front()->layer, target.layers};
        Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &viewInfo, nullptr, &view), "vkCreateImageView layered depth");
    }
    ~LayeredDepth() { context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, view, nullptr); }
    LayeredDepth(const LayeredDepth&) = delete;
    LayeredDepth& operator=(const LayeredDepth&) = delete;

    const Context context;
    const DepthTarget target;
    const std::vector<DepthSurface*> slices;
    const std::shared_ptr<OwnedImage> image;
    VkImageView view = VK_NULL_HANDLE;
};

std::vector<std::unique_ptr<LayeredDepth>>& layeredDepths() {
    static auto* list = new std::vector<std::unique_ptr<LayeredDepth>>();
    return *list;
}

DepthTarget layerTarget(const DepthTarget& target, std::uint32_t layer) {
    auto slice = target;
    const bool d16 = target.format == VK_FORMAT_D16_UNORM || target.format == VK_FORMAT_D16_UNORM_S8_UINT;
    slice.address += static_cast<std::uint64_t>(layer) * (target.depthSlicePitch != 0u ? target.depthSlicePitch : DepthPlaneBytes(target, d16 ? 2u : 4u));
    if (slice.stencilAddress != 0) slice.stencilAddress += static_cast<std::uint64_t>(layer) * (target.stencilSlicePitch != 0u ? target.stencilSlicePitch : DepthPlaneBytes(target, 1u));
    if (slice.htileAddress != 0) slice.htileAddress += static_cast<std::uint64_t>(layer) * (target.htileSlicePitch != 0u ? target.htileSlicePitch : DepthHtileBytes(target));
    slice.firstSlice = target.firstSlice + layer;
    slice.lastSlice = slice.firstSlice;
    slice.layers = 1;
    return slice;
}

struct ExpandWrite {
    const DepthSurface* source = nullptr;
    std::uint64_t written = 0;
    std::weak_ptr<StorageTexture> destination;
    std::uint64_t version = 0;
};

using ExpandKey = std::pair<VkDevice, std::uint64_t>;

std::map<ExpandKey, ExpandWrite>& expandWrites() {
    static auto* writes = new std::map<ExpandKey, ExpandWrite>();
    return *writes;
}

std::map<ExpandKey, std::size_t>& unstoredExpands() {
    static auto* writes = new std::map<ExpandKey, std::size_t>();
    return *writes;
}

std::atomic<std::uint64_t> expandsRun{0};
std::atomic<std::uint64_t> expandsSkipped{0};
std::atomic<std::uint64_t> expandsStored{0};

std::atomic<std::uint64_t> surfacesReleased{0};
std::atomic<std::uint64_t> storageScans{0};

struct UnclaimedAddressesTag {};

struct UnclaimedAddresses {
    struct Entry {
        VkDevice device = VK_NULL_HANDLE;
        std::uint64_t address = 0;
        std::uint64_t serial = 0;
    };
    std::array<Entry, 32> entries{};

    Entry& Slot(std::uint64_t address) {
        return entries[static_cast<std::size_t>((address >> 8u) * 0x9E3779B97F4A7C15ull >> 59u)];
    }

    bool Holds(VkDevice device, std::uint64_t address, std::uint64_t serial) {
        const auto& entry = Slot(address);
        return entry.device == device && entry.address == address && entry.serial == serial;
    }

    void Remember(VkDevice device, std::uint64_t address, std::uint64_t serial) {
        Slot(address) = {device, address, serial};
    }
};

void retire(DepthSurface& surface);

void releaseRetired(const Context& context) {
    auto* recorder = Recorder::Active();
    if (recorder != nullptr && recorder->Device() != context.device) return;
    auto& list = surfaces();
    for (auto it = list.begin(); it != list.end();) {
        auto& surface = **it;
        const bool nativeReleased = surface.target.samples != 1u && !surface.active->load(std::memory_order_acquire) && !surface.hostWritten->load(std::memory_order_acquire);
        if ((!surface.retired && !nativeReleased) || surface.context.device != context.device || (surface.target.samples != 1u && !nativeReleased) || surface.SampledElsewhere()) {
            ++it;
            continue;
        }
        auto& groups = layeredDepths();
        const auto holds = [&](const auto& group) { return std::ranges::find(group->slices, &surface) != group->slices.end(); };
        if (recorder != nullptr) recorder->ReserveRetention(1 + static_cast<std::size_t>(std::ranges::count_if(groups, holds)));
        if (!surface.retired) retire(surface);
        std::erase(drawnDepths, &surface);
        for (auto group = groups.begin(); group != groups.end();) {
            if (!holds(*group)) {
                ++group;
                continue;
            }
            std::shared_ptr<LayeredDepth> held = std::move(*group);
            group = groups.erase(group);
            if (recorder != nullptr) recorder->Keep(std::move(held));
        }
        std::shared_ptr<DepthSurface> released = std::move(*it);
        it = list.erase(it);
        surfacesReleased.fetch_add(1, std::memory_order_release);
        if (recorder != nullptr) recorder->Keep(std::move(released));
    }
}

constexpr std::uint32_t DepthOnlyExpandedHtile = 0xfffc000fu;

std::uint32_t expandedHtileWord(std::uint32_t word, bool stencilInHtile, VkImageAspectFlags cleared, bool twoBitVrs) {
    if (!stencilInHtile) return (cleared & VK_IMAGE_ASPECT_DEPTH_BIT) != 0 ? DepthOnlyExpandedHtile : word;
    if ((cleared & VK_IMAGE_ASPECT_DEPTH_BIT) != 0) word = (word & (twoBitVrs ? 0xff0u : 0x3f0u)) | 0xfffff00fu;
    if ((cleared & VK_IMAGE_ASPECT_STENCIL_BIT) != 0) word |= 0x3f0u;
    return word;
}

bool DepthSurface::PublishToGuest(DepthReadCause cause) {
    Require(!Recorder::InCompletion(), "native multisample depth publication inside a GPU completion is not implemented");
    Require(!publicationInProgress, "recursive native multisample depth publication is not implemented");
    Require(!publicationFailed, "a previous native multisample depth publication store did not complete");
    struct PublicationScope {
        bool& inProgress;
        ~PublicationScope() { inProgress = false; }
    } scope{publicationInProgress};
    publicationInProgress = true;
    if (publicationFailure) std::rethrow_exception(publicationFailure);
    const bool bare = bareDepthTarget(target);
    const bool htile = !uniformPlaneTarget(target) && !bare;
    const bool stencilOwner = target.format == VK_FORMAT_D32_SFLOAT_S8_UINT;
    const bool publishable = bare ? publication.size() == 1u : (stencilOwner || target.format == VK_FORMAT_D32_SFLOAT) && publication.size() == (stencilOwner && htile ? 3u : 2u);
    if (!clearPending && (clearGeneration != 0u || stencilClearGeneration != 0u) &&
        publishable && hostFormat == target.format &&
        sampling.refusal.empty() && sampleable && context.detiler != nullptr) {
        CheckCurrent();
        if (publicationFailure) std::rethrow_exception(publicationFailure);
    }
    Require(publishable && hostFormat == target.format, "sample-preserving guest publication of native multisample depth is not implemented for this owner");
    Require(sampling.refusal.empty(), sampling.refusal);
    if (stencilOwner) RequireStencilProven();
    Require(!clearPending && clearGeneration == 0u && stencilClearGeneration == 0u && pendingClear == 0u, "native multisample depth publication with an unapplied clear is not implemented");
    Require(sampleable && context.detiler != nullptr, "sample-preserving guest publication of native multisample depth requires sampled readback support");
    const auto lease = GuestAllocations::GuestAllocationsAcquireAll_nid_postfix();
    std::array<std::vector<GuestMemory::UnchangedQuery>, 3> live;
    {
        std::shared_lock guardLock(depthGuardMutex());
        for (std::size_t index = 0u; index < publication.size(); ++index) {
            const auto& plane = publication[index];
            const auto found = std::ranges::find_if(depthGuards(), [&](const auto& range) { return range.hostWritten == hostWritten && range.address == plane.range.address && range.bytes == plane.range.bytes; });
            Require(found != depthGuards().end(), "native multisample depth publication lost its guarded plane");
            live[index] = found->live;
        }
    }
    const auto supersedes = [&] {
        return std::array{sampling.depthAlias && unchangedAlias(*sampling.depthAlias, sampling.initial[0]), false, sampling.stencilAlias && unchangedAlias(*sampling.stencilAlias, sampling.initial[2])};
    };
    const auto superseded = supersedes();
    for (std::size_t index = 0u; index < live.size(); ++index) {
        for (const auto& part : live[index]) {
            Require(GuestMemory::Accessible(reinterpret_cast<const void*>(part.address), part.bytes, true) && GuestMemory::Watched(part.address, part.bytes), "native multisample depth publication requires watched accessible guest memory");
            Require(superseded[index] || !MultisampleColorTargetOver(part.address, part.bytes), "native multisample depth publication over a resident colour target is not implemented");
            const std::pair<std::uint64_t, std::uint64_t> range{part.address, part.address + part.bytes};
            Require(!StorageTexture::AnyPendingUnitsOverlap(std::span(&range, 1u)), "native multisample depth publication over pending storage image writes is not implemented");
        }
    }
    for (const auto& parts : live) {
        for (const auto& part : parts) GuestMemory::FlushGpuWrites(part.address, part.bytes);
    }
    if (auto* recorder = RecorderFor(context)) recorder->Sync();
    Require(active->load(std::memory_order_acquire), "the native multisample depth owner was released during publication");
    if (useSampleShadow) {
        if (sampleShadow == nullptr) createSampleShadow();
        refreshSampleShadow(true, HasStencil(hostFormat));
        if (auto* recorder = RecorderFor(context)) recorder->Sync();
    }
    std::array<std::vector<std::byte>, 3> result;
    for (std::size_t index = 0u; index < publication.size(); ++index) {
        if (htile && index == 1u) continue;
        const auto elementBytes = index == 0u ? 4u : 1u;
        const auto aspect = index == 0u ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_STENCIL_BIT;
        const auto publish = [&](const auto& layout) {
            Require(layout.Bytes() == publication[index].range.bytes, "native multisample depth publication layout differs from its guarded range");
            const auto linear = readBackSamples(aspect, layout.LinearBytes() / elementBytes);
            result[index] = publication[index].Expand();
            layout.TileHoisted(linear->Bytes().first(static_cast<std::size_t>(layout.LinearBytes())), result[index]);
        };
        if (target.gcn) publish(GcnMultisampleTextureLayout(GcnTileMode(index == 0u ? target.gcnDepthTileIndex : target.gcnStencilTileIndex), elementBytes, target.samples, target.extent.width, target.extent.height));
        else publish(MultisampleTextureLayout(TextureTileMode::kZ64KBX, elementBytes, target.samples, target.extent.width, target.extent.height, 1u, target.pipeBankXor));
    }
    if (htile) {
        result[1] = publication[1].Expand();
        for (std::size_t offset = 0u; offset < result[1].size(); offset += 4u) {
            std::uint32_t word;
            std::memcpy(&word, result[1].data() + offset, 4u);
            word = expandedHtileWord(word, !target.htileDepthOnly, stencilOwner ? VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_DEPTH_BIT, target.htileVrsEncoding == 1u);
            std::memcpy(result[1].data() + offset, &word, 4u);
        }
    }
    std::array<std::vector<std::byte>, 3> current;
    std::array<bool, 3> tookGuest{};
    std::array<std::vector<std::size_t>, 3> undecided;
    bool ambiguous = false;
    bool rewritten = false;
    std::vector<GuestMemory::UnchangedQuery> observed;
    for (std::size_t index = 0u; index < publication.size(); ++index) {
        const auto& plane = publication[index];
        current[index].resize(plane.range.bytes);
        for (const auto& part : live[index]) {
            observed.push_back({part.address, part.bytes, GuestMemory::CollectWritesUncached(part.address, part.bytes)});
            const auto begin = static_cast<std::size_t>(part.address - plane.range.address);
            const auto end = begin + part.bytes;
            GuestMemory::CopyGuestBytes(current[index].data() + begin, reinterpret_cast<const void*>(part.address), part.bytes);
            for (auto first = begin; first < end;) {
                const auto address = plane.range.address + first;
                const auto bytes = std::min<std::size_t>(4096u - (address & 4095u), end - first);
                if (!GuestMemory::UnchangedSinceLastCollect(address, bytes, plane.range.generation)) {
                    if (GuestMemory::StoredAllSince_nid_no_patch(address, bytes, plane.range.generation)) {
                        if (!std::equal(current[index].begin() + first, current[index].begin() + first + bytes, result[index].begin() + first)) tookGuest[index] = true;
                        std::copy_n(current[index].begin() + first, bytes, result[index].begin() + first);
                    } else {
                        std::optional<bool> pageUnstored;
                        for (std::size_t offset = first; offset < first + bytes; ++offset) {
                            if (current[index][offset] != plane.Byte(offset) || current[index][offset] == result[index][offset] || GuestMemory::StoredAllSince_nid_no_patch(plane.range.address + offset, 1u, plane.range.generation)) {
                                if (current[index][offset] != result[index][offset]) tookGuest[index] = true;
                                result[index][offset] = current[index][offset];
                                continue;
                            }
                            if (!pageUnstored) pageUnstored = GuestMemory::StoreUnchangedSinceLastCollect(address, bytes, plane.range.generation);
                            if (*pageUnstored || GuestMemory::StoreUnchangedSinceLastCollect(plane.range.address + offset, 1u, plane.range.generation)) continue;
                            if (cause == DepthReadCause::Access || cause == DepthReadCause::Write) {
                                ambiguous = true;
                                undecided[index].push_back(offset);
                                continue;
                            }
                            tookGuest[index] = true;
                            result[index][offset] = current[index][offset];
                        }
                    }
                }
                first += bytes;
            }
        }
    }
    if (ambiguous && std::ranges::find(tookGuest, true) != tookGuest.end()) {
        const auto depthImportable = [&] {
            const MultisampleTextureLayout layout(TextureTileMode::kZ64KBX, 4u, target.samples, target.extent.width, target.extent.height, 1u, target.pipeBankXor);
            if (result[0].size() != static_cast<std::size_t>(layout.Bytes())) return false;
            std::vector<std::byte> linear(static_cast<std::size_t>(layout.LinearBytes()));
            layout.Detile(result[0], linear);
            bool uniform = true;
            bool exact = true;
            std::uint32_t first = 0u;
            std::memcpy(&first, linear.data(), sizeof(first));
            for (std::size_t offset = 0u; offset + sizeof(std::uint32_t) <= linear.size(); offset += sizeof(std::uint32_t)) {
                std::uint32_t word = 0u;
                std::memcpy(&word, linear.data() + offset, sizeof(word));
                const auto depth = std::bit_cast<float>(word);
                uniform = uniform && word == first;
                exact = exact && (word == 0u || (std::isnormal(depth) && depth > 0.0f && depth <= 1.0f));
            }
            const auto value = std::bit_cast<float>(first);
            return (uniform && value >= 0.0f && value <= 1.0f) || (exact && context.detiler != nullptr && (importsDepthSamples(context, target) || copiesDepthSamples(context, target)));
        };
        const auto stencilImportable = [&](std::span<const std::byte> plane) {
            if (uniformBytes(plane)) return true;
            if (target.gcn) return false;
            const MultisampleTextureLayout layout(TextureTileMode::kZ64KBX, 1u, target.samples, target.extent.width, target.extent.height, 1u, target.pipeBankXor);
            if (plane.size() != static_cast<std::size_t>(layout.Bytes())) return false;
            std::vector<std::byte> linear(static_cast<std::size_t>(layout.LinearBytes()));
            layout.Detile(plane, linear);
            return uniformBytes(linear) || importsStencilSamples(context, target);
        };
        const bool separateStencil = target.format == VK_FORMAT_D32_SFLOAT_S8_UINT && !target.htileStencil && target.htileDepthOnly;
        const bool htileStencil = target.format == VK_FORMAT_D32_SFLOAT_S8_UINT && target.htileStencil;
        const auto htileProven = [&] {
            const float clearDepth = sampling.aliasDepth.value_or(this->clearDepth);
            for (std::size_t offset = 0u; offset + sizeof(std::uint32_t) <= result[1].size(); offset += sizeof(std::uint32_t)) {
                std::uint32_t word = 0u;
                std::memcpy(&word, result[1].data() + offset, sizeof(word));
                if (!htileProvesClear(word, target.htileDepthOnly, clearDepth)) return false;
                if (htileStencil && !htileProvesStencilClear(word)) return false;
            }
            return true;
        };
        bool importable = true;
        if (uniformPlaneTarget(target)) importable = depthImportable() && stencilImportable(result[1]);
        else if (bareDepthTarget(target)) importable = depthImportable();
        else if (target.htileAddress != 0u) importable = htileProven() && (!separateStencil || stencilImportable(result[2]));
        else importable = false;
        if (!importable) {
            for (std::size_t index = 0u; index < undecided.size(); ++index) {
                for (const auto offset : undecided[index]) result[index][offset] = current[index][offset];
                tookGuest[index] = tookGuest[index] || !undecided[index].empty();
            }
            rewritten = true;
        }
    }
    if (const auto hook = depthPublicationHook.load(std::memory_order_acquire)) hook(DepthPublicationStage::GuestCopied);
    for (const auto& range : observed) GuestMemory::CollectWritesUncached(range.address, range.bytes);
    for (const auto& range : observed) Require(GuestMemory::UnchangedSinceCollected(range.address, range.bytes, range.generation), "guest writes raced native multisample depth publication");
    Require(GuestMemory::UnchangedSinceAll(observed), "guest writes raced native multisample depth publication");
    Require(active->load(std::memory_order_acquire) && !clearPending && clearGeneration == 0u && stencilClearGeneration == 0u && pendingClear == 0u, "native multisample depth ownership changed during publication");
    Require(supersedes() == superseded, "native multisample depth publication over a resident colour target is not implemented");
    publicationFailed = true;
    if (const auto hook = depthPublicationHook.load(std::memory_order_acquire)) hook(DepthPublicationStage::BeforeCommit);
    auto seen = observed.begin();
    for (std::size_t index = 0u; index < publication.size(); ++index) {
        for (const auto& part : live[index]) {
            const auto offset = static_cast<std::size_t>(part.address - publication[index].range.address);
            const auto lost = GuestMemory::WriteChangedIfHeld(part.address, std::span<const std::byte>(result[index]).subspan(offset, part.bytes), std::span<const std::byte>(current[index]).subspan(offset, part.bytes), (seen++)->generation);
            Require(lost == 0u, "guest writes raced native multisample depth publication");
        }
        if (const auto hook = depthPublicationHook.load(std::memory_order_acquire)) hook(DepthPublicationStage::PlaneCommitted);
    }
    publicationFailed = false;
    bool publishedExpanded = htile;
    for (std::size_t index = 0u; index < publication.size(); ++index) {
        const auto& range = sampling.initial[index];
        const bool whole = live[index].size() == 1u && live[index][0].address == range.address && live[index][0].bytes == range.bytes;
        if (tookGuest[index] || !whole) {
            publishedExpanded = false;
            continue;
        }
        const auto generation = GuestMemory::CollectWritesUncached(range.address, range.bytes);
        std::vector<std::byte> committed(range.bytes);
        GuestMemory::CopyGuestBytes(committed.data(), reinterpret_cast<const void*>(range.address), range.bytes);
        if (committed == result[index]) sampling.initial[index].generation = generation;
        else publishedExpanded = false;
    }
    if (publishedExpanded) expanded = true;
    hostWritten->store(false, std::memory_order_release);
    publication.clear();
    if (superseded[0]) RetireMultisampleColorTarget(sampling.depthAlias->active);
    if (superseded[2]) RetireMultisampleColorTarget(sampling.stencilAlias->active);
    if (rewritten) {
        active->store(false, std::memory_order_release);
        std::unique_lock guardLock(depthGuardMutex());
        const auto removed = std::erase_if(depthGuards(), [&](const auto& range) { return range.active == active; });
        publishDepthGuards(removed != 0u);
        static std::atomic<std::uint32_t> reports{0};
        if (reports.fetch_add(1) < 8) std::fprintf(stderr, "[gpu] native multisample depth 0x%llx (%ux%u, %u samples) ended at a publication: the guest rewrote its planes and %zu bytes it may have stored were left as the guest's\n", static_cast<unsigned long long>(target.address), target.extent.width, target.extent.height, target.samples, undecided[0].size() + undecided[1].size() + undecided[2].size());
    }
    return std::ranges::find(tookGuest, true) != tookGuest.end();
}

std::vector<std::shared_ptr<std::atomic<bool>>> publishWrittenDepth(std::span<const std::shared_ptr<std::atomic<bool>>> written, DepthReadCause cause) {
    std::lock_guard gpu(GuestMemory::GpuMutex());
    if (!Recorder::InCompletion()) {
        std::vector<std::pair<Recorder*, std::pair<std::uint64_t, std::size_t>>> pendingHtileClears;
        {
            std::lock_guard lock(surfacesMutex());
            for (const auto& flag : written) {
                if (!flag->load(std::memory_order_acquire)) continue;
                const auto found = std::ranges::find_if(surfaces(), [&](const auto& surface) { return surface->hostWritten == flag && surface->active->load(std::memory_order_acquire); });
                if (found == surfaces().end()) continue;
                const auto& surface = **found;
                if (!surface.samplingActive || surface.clearGeneration == 0u || !surface.clearCompletionQueued || !surface.sampling.refusal.empty() || surface.sampling.initial.size() <= 1u) continue;
                if (auto* recorder = RecorderFor(surface.context)) {
                    const auto& range = surface.sampling.initial[1];
                    if (recorder->PendingWriteOverlaps(range.address, range.bytes)) pendingHtileClears.emplace_back(recorder, std::pair{range.address, range.bytes});
                }
            }
        }
        for (const auto& [recorder, metadata] : pendingHtileClears) {
            if (recorder->PendingWriteOverlaps(metadata.first, metadata.second)) recorder->SyncThrough(metadata.first, metadata.second);
        }
    }
    std::lock_guard lock(surfacesMutex());
    std::vector<std::shared_ptr<std::atomic<bool>>> tookGuest;
    for (const auto& flag : written) {
        if (!flag->load(std::memory_order_acquire)) continue;
        const auto found = std::ranges::find_if(surfaces(), [&](const auto& surface) { return surface->hostWritten == flag && surface->active->load(std::memory_order_acquire); });
        if (found == surfaces().end()) continue;
        if ((*found)->PublishToGuest(cause)) tookGuest.push_back((*found)->active);
    }
    return tookGuest;
}

std::mutex& htileReadsMutex() {
    static std::mutex mutex;
    return mutex;
}

struct HtileRead {
    std::size_t bytes = 0;
    std::uint64_t generation = 0;
    bool stencil = false;
    bool depthOnlyExpanded = false;
    std::uint64_t pendingRecorderId = 0;
    std::uint64_t pendingNote = 0;
};

std::map<std::uint64_t, HtileRead>& htileReads() {
    static auto* reads = new std::map<std::uint64_t, HtileRead>();
    return *reads;
}

std::map<std::uint64_t, std::uint64_t>& depthOnlyExpandedRanges() {
    static auto* ranges = new std::map<std::uint64_t, std::uint64_t>();
    return *ranges;
}

void cutDepthOnlyExpanded(std::uint64_t address, std::uint64_t end) {
    auto& ranges = depthOnlyExpandedRanges();
    auto range = ranges.upper_bound(address);
    if (range != ranges.begin()) --range;
    while (range != ranges.end() && range->first < end) {
        const auto [first, last] = *range;
        if (last <= address) {
            ++range;
            continue;
        }
        range = ranges.erase(range);
        if (first < address) ranges.emplace(first, address);
        if (end < last) ranges.emplace(end, last);
    }
}

using UntrackedHtileStamp = std::array<std::uint64_t, 5>;

struct SampledHtileLook {
    std::uint64_t epoch = 0;
    std::uint64_t stamp = 0;
    std::uint64_t writeNote = 0;

    bool operator==(const SampledHtileLook&) const = default;
};

struct SampledHtileRead {
    std::size_t bytes = 0;
    std::uint64_t generation = 0;
    bool stencil = false;
    SampledHtileLook look;
    std::optional<UntrackedHtileStamp> untracked;
    SampledHtileClears clears;
};

std::map<std::uint64_t, SampledHtileRead>& sampledHtileReads() {
    static auto* reads = new std::map<std::uint64_t, SampledHtileRead>();
    return *reads;
}

struct HtileChanges {
    std::size_t bytes = 0;
    std::uint64_t count = 0;
};

std::map<std::uint64_t, HtileChanges>& htileChanges() {
    static auto* changes = new std::map<std::uint64_t, HtileChanges>();
    return *changes;
}

void noteHtileRead(std::uint64_t address, const HtileRead& read) {
    auto& changes = htileChanges()[address];
    changes.bytes = std::max(changes.bytes, read.bytes);
    ++changes.count;
    auto end = address + read.bytes;
    cutDepthOnlyExpanded(address, end);
    htileReads()[address] = read;
    sampledHtileReads().erase(address);
    if (!read.depthOnlyExpanded || read.bytes == 0u) return;
    auto& ranges = depthOnlyExpandedRanges();
    auto next = ranges.lower_bound(address);
    if (next != ranges.end() && next->first == end) {
        end = next->second;
        next = ranges.erase(next);
    }
    if (next != ranges.begin() && std::prev(next)->second == address) std::prev(next)->second = end;
    else ranges.emplace(address, end);
}

struct UntrackedHtileScan {
    std::size_t bytes = 0;
    bool stencil = false;
    UntrackedHtileStamp stamp{};
};

std::map<std::uint64_t, UntrackedHtileScan>& untrackedHtileScans() {
    static auto* scans = new std::map<std::uint64_t, UntrackedHtileScan>();
    return *scans;
}

std::optional<UntrackedHtileStamp> untrackedHtileStamp(const Recorder* recorder, std::uint64_t address, std::size_t bytes) {
    const auto epoch = GuestMemory::CollectEpoch();
    if (epoch == 0) return std::nullopt;
    GuestMemory::FlushGpuWrites(address, bytes);
    const auto hint = GuestMemory::UntrackedHint(address, bytes);
    const UntrackedHtileStamp stamp{hint != 0, hint != 0 ? hint : epoch, GuestMemory::NewestStamp(address, bytes), GuestMemory::ForgetSerial(), recorder != nullptr ? recorder->NewestWriteNote(address, bytes) : 0};
    if ((stamp[3] & 1u) != 0) return std::nullopt;
    return stamp;
}

template<class Memo>
void forgetOverlapping(Memo& memo, std::uint64_t address, std::size_t bytes) {
    const auto end = memo.lower_bound(address + bytes);
    for (auto entry = memo.begin(); entry != end;) {
        if (entry->first + entry->second.bytes > address) entry = memo.erase(entry);
        else ++entry;
    }
}

void forgetHtileReads(std::uint64_t address, std::size_t bytes) {
    std::lock_guard lock(htileReadsMutex());
    forgetOverlapping(htileReads(), address, bytes);
    forgetOverlapping(sampledHtileReads(), address, bytes);
    cutDepthOnlyExpanded(address, address + bytes);
    forgetOverlapping(untrackedHtileScans(), address, bytes);
    for (auto changes = htileChanges().begin(), end = htileChanges().lower_bound(address + bytes); changes != end; ++changes) {
        if (changes->first + changes->second.bytes > address) ++changes->second.count;
    }
}

bool overlapsDepthGuard(std::uint64_t address, std::uint64_t bytes) {
    if (!anyDepthGuard().load(std::memory_order_acquire) || !mayOverlapDepthGuard(address, bytes)) return false;
    std::shared_lock lock(depthGuardMutex());
    return std::ranges::any_of(depthGuards(), [&](const auto& range) { return range.active->load(std::memory_order_acquire) && address < range.address + range.bytes && range.address < address + bytes; });
}

bool RoutesToNativeDepthOwner(const DepthTarget& target) {
    if (target.samples != 1u) return true;
    if (target.htileAddress == 0) return false;
    return overlapsDepthGuard(target.htileAddress, static_cast<std::uint64_t>(DepthHtileBytes(target)));
}

std::optional<std::uint32_t> htileAfterPendingFills(const Recorder& recorder, std::uint64_t address, std::size_t bytes) {
    auto writes = recorder.PendingWritesOver(address, bytes);
    std::sort(writes.begin(), writes.end(), [](const Recorder::PendingWrite& a, const Recorder::PendingWrite& b) { return a.note > b.note; });
    std::vector<std::pair<std::uint64_t, std::uint64_t>> unwritten{{address, address + bytes}};
    std::vector<std::pair<std::uint64_t, std::uint64_t>> stored;
    std::optional<std::uint32_t> landed;
    for (const auto& write : writes) {
        if (unwritten.empty()) break;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> rest;
        bool covered = false;
        for (const auto& [from, to] : unwritten) {
            if (write.end <= from || to <= write.begin) {
                rest.emplace_back(from, to);
                continue;
            }
            covered = true;
            if (write.finished) stored.emplace_back(std::max(from, write.begin), std::min(to, write.end));
            if (from < write.begin) rest.emplace_back(from, write.begin);
            if (write.end < to) rest.emplace_back(write.end, to);
        }
        unwritten = std::move(rest);
        if (!covered) continue;
        if (write.word < 0 || (landed.has_value() && *landed != static_cast<std::uint32_t>(write.word))) return std::nullopt;
        landed = static_cast<std::uint32_t>(write.word);
    }
    if (!landed.has_value()) return std::nullopt;
    stored.insert(stored.end(), unwritten.begin(), unwritten.end());
    std::array<std::uint64_t, 64> chunk{};
    const std::uint64_t expectedPair = (static_cast<std::uint64_t>(*landed) << 32) | *landed;
    for (const auto& [from, to] : stored) {
        if (from % 4u != 0 || to % 4u != 0) return std::nullopt;
        std::uint64_t cursor = from;
        while (cursor < to) {
            const auto span = static_cast<std::size_t>(std::min<std::uint64_t>(to - cursor, sizeof(chunk)));
            std::memcpy(chunk.data(), reinterpret_cast<const void*>(cursor), span);
            const auto pairs = span / 8u;
            for (std::size_t index = 0; index < pairs; ++index) {
                if (chunk[index] != expectedPair) return std::nullopt;
            }
            if ((span % 8u) != 0u) {
                std::uint32_t tail = 0;
                std::memcpy(&tail, reinterpret_cast<const std::uint8_t*>(chunk.data()) + pairs * 8u, sizeof(tail));
                if (tail != *landed) return std::nullopt;
            }
            cursor += span;
        }
    }
    return landed;
}

struct HtileMaskWrite {
    HtileMaskClear clear;
    std::uint64_t note;
    std::uint64_t recorderId;
    VkDevice device;
};

std::mutex& htileMasksMutex() {
    static std::mutex mutex;
    return mutex;
}

std::vector<HtileMaskWrite>& htileMasks() {
    static auto* masks = new std::vector<HtileMaskWrite>();
    return *masks;
}

struct HiZPatchCounters {
    std::atomic<std::uint64_t> matched{0};
    std::atomic<std::uint64_t> wholeWord{0};
    std::atomic<std::uint64_t> skipped{0};
    std::atomic<std::uint64_t> fromFill{0};
    std::atomic<std::uint64_t> fromMask{0};
    std::atomic<std::uint64_t> fromCurrent{0};
    std::atomic<std::uint64_t> noPending{0};
    std::atomic<std::uint64_t> unknown{0};
    std::atomic<std::uint64_t> finishedWrite{0};
    std::atomic<std::uint64_t> registered{0};
    std::atomic<std::uint64_t> taken{0};
    std::atomic<std::uint64_t> kept{0};
    std::atomic<std::uint64_t> switchedOff{0};
    std::atomic<std::uint64_t> bindNone{0};
    std::atomic<std::uint64_t> bindUncovered{0};
    std::atomic<std::uint64_t> bindNewer{0};
    std::atomic<std::uint64_t> bindUnexpressed{0};
    std::atomic<std::uint64_t> bindStoreRefused{0};
    std::atomic<std::uint64_t> bindSwitchedOff{0};
    std::atomic<std::uint64_t> bindSettled{0};
    std::atomic<std::uint64_t> bindNative{0};
    std::atomic<std::uint32_t> bindExamples{0};
    std::atomic<std::int64_t> lastReport{0};
    struct Range {
        std::uint64_t address = 0;
        std::size_t bytes = 0;
        std::uint64_t patches = 0;
    };
    std::mutex rangesMutex;
    std::vector<Range> ranges;
};

bool profileHtile() {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    return profile;
}

HiZPatchCounters& hiZPatchCounters() {
    static HiZPatchCounters counters;
    return counters;
}

void reportHiZPatches() {
    if (!profileHtile()) return;
    auto& counters = hiZPatchCounters();
    const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    auto last = counters.lastReport.load(std::memory_order_relaxed);
    if (nowMs - last < 10000 || !counters.lastReport.compare_exchange_strong(last, nowMs)) return;
    const auto count = [](const std::atomic<std::uint64_t>& value) { return static_cast<unsigned long long>(value.load(std::memory_order_relaxed)); };
    AgcDriver::ProfilePrint_nid_no_patch("[htile] Hi-Z patches (cumulative): %llu matched (%llu whole-word, %llu keep-low-12), %llu skipped as no-ops over native depth; before-state known from a pending fill %llu, from a pending mask clear %llu, from current memory with no write pending %llu; unknown: %llu no pending write (memory guarded or unreadable), %llu other pending writes, %llu over a write that had already finished on the GPU; %llu after-states registered on the patch's write, %llu depth binds took one instead of reading the HTILE (%llu of them found it not cleared); %llu patches left to the bind's read with APS5_NO_HTILE_HIZ_AFTER_STATE set\n", count(counters.matched), count(counters.wholeWord), count(counters.matched) - count(counters.wholeWord), count(counters.skipped), count(counters.fromFill), count(counters.fromMask), count(counters.fromCurrent), count(counters.noPending), count(counters.unknown), count(counters.finishedWrite), count(counters.registered), count(counters.taken), count(counters.kept), count(counters.switchedOff));
    std::string ranges;
    {
        std::lock_guard lock(counters.rangesMutex);
        for (const auto& range : counters.ranges) {
            char text[96];
            std::snprintf(text, sizeof(text), "%s0x%llx+0x%zx x%llu", ranges.empty() ? "" : ", ", static_cast<unsigned long long>(range.address), range.bytes, static_cast<unsigned long long>(range.patches));
            ranges += text;
        }
    }
    AgcDriver::ProfilePrint_nid_no_patch("[htile] Hi-Z after-states at depth binds (cumulative): reads of the HTILE with a write pending: %llu with no Hi-Z after-state over it, %llu whose registered range does not cover the bind's HTILE, %llu after a newer write over it, %llu not expressible for the target, %llu whose GPU store was refused, %llu not taken because APS5_NO_HTILE_HIZ_AFTER_STATE is set, %llu after every write over it had finished on the GPU; %llu binds routed to a native depth owner with one registered and a write pending; patches per range: %s\n", count(counters.bindNone), count(counters.bindUncovered), count(counters.bindNewer), count(counters.bindUnexpressed), count(counters.bindStoreRefused), count(counters.bindSwitchedOff), count(counters.bindSettled), count(counters.bindNative), ranges.empty() ? "none" : ranges.c_str());
}

void noteHiZPatchRange(const HtileClearedHiZPatch& patch) {
    auto& counters = hiZPatchCounters();
    std::lock_guard lock(counters.rangesMutex);
    const auto found = std::ranges::find_if(counters.ranges, [&](const auto& range) { return range.address == patch.address && range.bytes == patch.bytes; });
    if (found != counters.ranges.end()) {
        ++found->patches;
        return;
    }
    constexpr std::size_t KeptRanges = 16;
    if (counters.ranges.size() >= KeptRanges) return;
    counters.ranges.push_back({patch.address, patch.bytes, 1u});
    if (profileHtile()) AgcDriver::ProfilePrint_nid_no_patch("[htile] Hi-Z patch range %zu: 0x%llx+0x%zx (%s, value 0x%08x)\n", counters.ranges.size(), static_cast<unsigned long long>(patch.address), patch.bytes, patch.keepLow12 ? "keep-low-12" : "whole-word", patch.value);
}

std::optional<HtileMaskWrite> hiZMaskOver(const Recorder& recorder, std::uint64_t address, std::size_t bytes) {
    std::optional<HtileMaskWrite> found;
    std::lock_guard lock(htileMasksMutex());
    for (const auto& write : htileMasks()) {
        if (write.recorderId == recorder.Id() && write.clear.fromHiZPatch && write.clear.address < address + bytes && address < write.clear.address + write.clear.bytes) found = write;
    }
    return found;
}

void exampleHiZBind(const char* reason, const DepthTarget& target, std::size_t bytes, const HtileMaskWrite& write, std::uint64_t newest) {
    if (!profileHtile() || hiZPatchCounters().bindExamples.fetch_add(1u, std::memory_order_relaxed) >= 8u) return;
    const auto& clear = write.clear;
    AgcDriver::ProfilePrint_nid_no_patch("[htile] Hi-Z after-state not taken at a depth bind: %s; bind HTILE 0x%llx+0x%zx (stencil %d, first slice %u, samples %u), registered 0x%llx+0x%zx on note %llu (mask 0x%08x value 0x%08x, from %s), newest note over the bind's HTILE %llu\n", reason, static_cast<unsigned long long>(target.htileAddress), bytes, target.htileStencil ? 1 : 0, static_cast<unsigned>(target.firstSlice), static_cast<unsigned>(target.samples), static_cast<unsigned long long>(clear.address), clear.bytes, static_cast<unsigned long long>(write.note), clear.mask, clear.value, clear.fromCurrent ? "current memory" : "a pending fill or mask clear", static_cast<unsigned long long>(newest));
}

void noteHiZBindRead(const Recorder& recorder, const DepthTarget& target, std::size_t bytes, bool storeRefused) {
    auto& counters = hiZPatchCounters();
    const auto write = hiZMaskOver(recorder, target.htileAddress, bytes);
    if (!write.has_value()) {
        counters.bindNone.fetch_add(1u, std::memory_order_relaxed);
        return;
    }
    const auto newest = recorder.NewestWriteNote(target.htileAddress, bytes);
    const char* reason = nullptr;
    if (write->clear.address > target.htileAddress || write->clear.address + write->clear.bytes < target.htileAddress + bytes) {
        counters.bindUncovered.fetch_add(1u, std::memory_order_relaxed);
        reason = "the registered range does not cover the bind's HTILE";
    } else if (write->note != newest) {
        counters.bindNewer.fetch_add(1u, std::memory_order_relaxed);
        reason = "a newer write over the HTILE";
    } else if (write->clear.fromHiZPatch && RuntimeSwitches::Set(RuntimeSwitch::NoHtileHiZAfterState)) {
        counters.bindSwitchedOff.fetch_add(1u, std::memory_order_relaxed);
        reason = "APS5_NO_HTILE_HIZ_AFTER_STATE is set";
    } else if (write->clear.fromHiZPatch && recorder.PendingWriteSettled(target.htileAddress, bytes)) {
        counters.bindSettled.fetch_add(1u, std::memory_order_relaxed);
        reason = "every write over the HTILE had finished on the GPU";
    } else if (storeRefused) {
        counters.bindStoreRefused.fetch_add(1u, std::memory_order_relaxed);
        reason = "the GPU store of the expanded words was refused";
    } else {
        counters.bindUnexpressed.fetch_add(1u, std::memory_order_relaxed);
        reason = "not expressible for this target";
    }
    exampleHiZBind(reason, target, bytes, *write, newest);
    reportHiZPatches();
}

void noteHiZNativeBind(const Context& context, const DepthTarget& target) {
    if (target.htileAddress == 0u) return;
    const auto* recorder = RecorderFor(context);
    if (recorder == nullptr) return;
    const auto bytes = static_cast<std::size_t>(DepthHtileBytes(target));
    const auto write = hiZMaskOver(*recorder, target.htileAddress, bytes);
    if (!write.has_value()) return;
    std::uint64_t newest = 0;
    {
        std::lock_guard gpu(GuestMemory::GpuMutex());
        if (!recorder->PendingWriteOverlaps(target.htileAddress, bytes)) return;
        newest = recorder->NewestWriteNote(target.htileAddress, bytes);
    }
    hiZPatchCounters().bindNative.fetch_add(1u, std::memory_order_relaxed);
    exampleHiZBind("routed to a native depth owner", target, bytes, *write, newest);
    reportHiZPatches();
}

bool memoryShows(const HtileMaskClear& clear, std::uint64_t address, std::size_t bytes) {
    const std::span words(reinterpret_cast<const volatile std::uint32_t*>(address), bytes / 4u);
    return std::ranges::all_of(words, [&](std::uint32_t word) { return ((word ^ clear.value) & ~clear.mask) == 0u; });
}

std::optional<HtileMaskClear> registeredMaskClear(const Recorder& recorder, std::uint64_t address, std::size_t bytes) {
    const auto newest = recorder.NewestWriteNote(address, bytes);
    if (newest == 0) return std::nullopt;
    std::optional<HtileMaskClear> clear;
    std::lock_guard lock(htileMasksMutex());
    for (const auto& write : htileMasks()) {
        if (write.recorderId == recorder.Id() && write.note == newest && write.clear.address <= address && write.clear.address + write.clear.bytes >= address + bytes) clear = write.clear;
    }
    if (clear.has_value() && clear->fromHiZPatch && (RuntimeSwitches::Set(RuntimeSwitch::NoHtileHiZAfterState) || recorder.PendingWriteSettled(address, bytes))) return std::nullopt;
    if (clear.has_value() && recorder.PendingWriteSettled(address, bytes) && !memoryShows(*clear, address, bytes)) return std::nullopt;
    return clear;
}

std::optional<std::pair<VkImageAspectFlags, std::uint32_t>> htileAfterMaskClear(const Recorder& recorder, const DepthTarget& target, std::size_t bytes, bool* fromHiZPatch = nullptr) {
    const auto clear = registeredMaskClear(recorder, target.htileAddress, bytes);
    if (!clear.has_value() || (clear->mask & 0xfu) != 0 || (clear->value & 0xfu) != 0) return std::nullopt;
    if (fromHiZPatch != nullptr) *fromHiZPatch = clear->fromHiZPatch;
    if (target.firstSlice != 0 && clear->mask != 0) return std::nullopt;
    if (!target.htileStencil) return std::pair<VkImageAspectFlags, std::uint32_t>{VK_IMAGE_ASPECT_DEPTH_BIT, DepthOnlyExpandedHtile};
    const auto vrs = target.htileVrsEncoding == 1u ? 0xc00u : 0u;
    if ((clear->mask & (0x300u | vrs)) != 0) return std::nullopt;
    if (((clear->value >> 8u) & 0x3u) == 0) return std::pair<VkImageAspectFlags, std::uint32_t>{VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT, 0xfffff3ffu | (clear->value & vrs)};
    if ((clear->mask & 0x3f0u) != 0) return std::nullopt;
    return std::pair<VkImageAspectFlags, std::uint32_t>{VK_IMAGE_ASPECT_DEPTH_BIT, (clear->value & (0x3f0u | vrs)) | 0xfffff00fu};
}

bool htileKeptByHiZPatch(const Recorder& recorder, const DepthTarget& target, std::size_t bytes) {
    const auto clear = registeredMaskClear(recorder, target.htileAddress, bytes);
    if (!clear.has_value() || !clear->fromHiZPatch) return false;
    const auto inside = [&](std::uint64_t address) { return address >= target.htileAddress && address - target.htileAddress < bytes; };
    const bool depthKept = (clear->value & 0xfu) != 0u || inside(clear->depthKept);
    const bool stencilKept = ((clear->value >> 8u) & 0x3u) != 0u || inside(clear->stencilKept);
    return depthKept && (!target.htileStencil || stencilKept);
}

bool storeHtileOnGpu(const Context& context, Recorder& recorder, std::uint64_t address, std::size_t bytes, std::uint32_t word) {
    if (address % 4u != 0 || bytes % 4u != 0) return false;
    const auto* import = HostImportFor(context, address, bytes);
    if (import == nullptr) return false;
    recorder.FlushKeyStoresOverlapping(address, bytes);
    recorder.FlushStoresOverlapping(address, bytes);
    const auto commands = recorder.Commands(PassBreak::Metadata);
    const auto timing = recorder.BeginGpuTiming(Recorder::CommandClass::Fill);
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    Recorder::CountBarriers(Recorder::CommandClass::Fill);
    context.Resolved(&DeviceFunctions::cmdFillBuffer, "vkCmdFillBuffer")(commands, import->buffer, address - import->base, bytes, word);
    constexpr VkAccessFlags filledAccess = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_HOST_READ_BIT;
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, filledAccess);
    Recorder::CountBarriers(Recorder::CommandClass::Fill);
    recorder.EndGpuTiming(timing, bytes);
    recorder.MarkCovered(filledAccess);
    recorder.NotePendingWordFill(address, bytes, word);
    GuestMemory::MarkWritten(address, bytes);
    return true;
}

std::mutex& copyDestinationsMutex() {
    static std::mutex mutex;
    return mutex;
}

struct CopyDestination {
    std::uint64_t first = 0u;
    std::uint64_t second = 0u;
    std::uint64_t serial = 0u;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ended;
};

std::vector<CopyDestination>& copyDestinations() {
    static auto* ranges = new std::vector<CopyDestination>();
    return *ranges;
}

std::uint64_t& copyDestinationSerial() {
    static std::uint64_t serial = 0u;
    return serial;
}

std::uint64_t newestCopyDestination() {
    std::lock_guard lock(copyDestinationsMutex());
    return copyDestinationSerial();
}

std::vector<CopyDestination>& evictedCopyDestinations() {
    static auto* ranges = new std::vector<CopyDestination>();
    return *ranges;
}

struct CopyHole {
    std::uint64_t first = 0u;
    std::uint64_t second = 0u;
    std::uint64_t age = 0u;
};

std::vector<CopyHole>& copyHoles() {
    static auto* holes = new std::vector<CopyHole>();
    return *holes;
}

void trimCopyHoles() {
    auto& holes = copyHoles();
    while (holes.size() > 64u) {
        std::size_t closest = 0u;
        for (std::size_t index = 1u; index + 1u < holes.size(); ++index) {
            if (holes[index + 1u].first - holes[index].second < holes[closest + 1u].first - holes[closest].second) closest = index;
        }
        holes[closest].second = holes[closest + 1u].second;
        holes[closest].age = std::max(holes[closest].age, holes[closest + 1u].age);
        holes.erase(holes.begin() + static_cast<std::ptrdiff_t>(closest + 1u));
    }
}

void addCopyHole(std::uint64_t first, std::uint64_t end) {
    if (first >= end) return;
    static std::uint64_t age = 0u;
    auto& holes = copyHoles();
    holes.push_back({first, end, ++age});
    std::ranges::sort(holes, {}, &CopyHole::first);
    std::size_t kept = 0u;
    for (std::size_t index = 1u; index < holes.size(); ++index) {
        if (holes[index].first <= holes[kept].second) {
            holes[kept].second = std::max(holes[kept].second, holes[index].second);
            holes[kept].age = std::max(holes[kept].age, holes[index].age);
        } else {
            holes[++kept] = holes[index];
        }
    }
    holes.resize(kept + 1u);
    trimCopyHoles();
}

void coverCopyHoles(std::uint64_t first, std::uint64_t end) {
    auto& holes = copyHoles();
    std::vector<CopyHole> kept;
    for (const auto& hole : holes) {
        if (hole.second <= first || end <= hole.first) {
            kept.push_back(hole);
            continue;
        }
        if (hole.first < first) kept.push_back({hole.first, first, hole.age});
        if (end < hole.second) kept.push_back({end, hole.second, hole.age});
    }
    holes = std::move(kept);
    trimCopyHoles();
}

void compactEvictedCopies(std::vector<CopyDestination>& ranges) {
    while (ranges.size() > 64u) {
        std::size_t closest = 0u;
        auto gap = std::numeric_limits<std::uint64_t>::max();
        auto crossed = std::numeric_limits<std::uint64_t>::max();
        for (std::size_t index = 0u; index + 1u < ranges.size(); ++index) {
            const auto hullEnd = std::max(ranges[index].second, ranges[index + 1u].second);
            std::uint64_t newest = 0u;
            for (const auto& hole : copyHoles()) {
                if (ranges[index].first < hole.second && hole.first < hullEnd) newest = std::max(newest, hole.age);
            }
            const auto next = ranges[index + 1u].first;
            const auto between = next > ranges[index].second ? next - ranges[index].second : 0u;
            if (newest < crossed || (newest == crossed && between < gap)) {
                crossed = newest;
                gap = between;
                closest = index;
            }
        }
        auto& kept = ranges[closest];
        const auto& merged = ranges[closest + 1u];
        kept.second = std::max(kept.second, merged.second);
        kept.serial = std::max(kept.serial, merged.serial);
        coverCopyHoles(kept.first, kept.second);
        ranges.erase(ranges.begin() + static_cast<std::ptrdiff_t>(closest + 1u));
    }
}

void keepEvictedCopy(const CopyDestination& evicted) {
    auto& ranges = evictedCopyDestinations();
    ranges.insert(std::ranges::upper_bound(ranges, evicted.first, {}, &CopyDestination::first), evicted);
    compactEvictedCopies(ranges);
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> partsNotEnded(const CopyDestination& copy, std::uint64_t address, std::uint64_t end) {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> parts;
    auto begin = std::max(copy.first, address);
    const auto last = std::min(copy.second, end);
    for (const auto& [endedFirst, endedLast] : copy.ended) {
        if (last <= begin || last <= endedFirst) break;
        if (endedLast <= begin) continue;
        if (begin < endedFirst) parts.emplace_back(begin, endedFirst);
        begin = endedLast;
    }
    if (begin < last) parts.emplace_back(begin, last);
    return parts;
}

bool copiedOver(std::uint64_t address, std::size_t bytes) {
    std::lock_guard lock(copyDestinationsMutex());
    return std::ranges::any_of(copyDestinations(), [&](const auto& range) { return !partsNotEnded(range, address, address + bytes).empty(); });
}

bool copiedOverOrEvicted(std::uint64_t address, std::size_t bytes) {
    const auto overlaps = [&](const auto& range) { return address < range.second && range.first < address + bytes; };
    std::lock_guard lock(copyDestinationsMutex());
    return std::ranges::any_of(copyDestinations(), overlaps) || std::ranges::any_of(evictedCopyDestinations(), overlaps);
}

void forgetCopiesInside(std::uint64_t address, std::size_t bytes, std::uint64_t notAfter = std::numeric_limits<std::uint64_t>::max()) {
    const auto inside = [&](const auto& range) { return range.serial <= notAfter && address <= range.first && range.second <= address + bytes; };
    std::lock_guard lock(copyDestinationsMutex());
    std::erase_if(copyDestinations(), inside);
    const auto end = address + bytes;
    std::vector<CopyDestination> kept;
    for (const auto& range : evictedCopyDestinations()) {
        if (range.serial > notAfter || range.second <= address || end <= range.first) {
            kept.push_back(range);
            continue;
        }
        addCopyHole(std::max(range.first, address), std::min(range.second, end));
        if (range.first < address) kept.push_back({range.first, address, range.serial});
        if (end < range.second) kept.push_back({end, range.second, range.serial});
    }
    std::ranges::sort(kept, {}, &CopyDestination::first);
    compactEvictedCopies(kept);
    evictedCopyDestinations() = std::move(kept);
}

struct PendingFillSpan {
    std::uint64_t id = 0u;
    std::uint64_t first = 0u;
    std::uint64_t second = 0u;
};

std::vector<PendingFillSpan>& pendingFillSpans() {
    static auto* spans = new std::vector<PendingFillSpan>();
    return *spans;
}

std::uint64_t notePendingFillSpan(std::uint64_t address, std::size_t bytes) {
    static std::uint64_t serial = 0u;
    std::lock_guard lock(copyDestinationsMutex());
    pendingFillSpans().push_back({++serial, address, address + bytes});
    return serial;
}

void forgetPendingFillSpan(std::uint64_t id) {
    if (id == 0u) return;
    std::lock_guard lock(copyDestinationsMutex());
    std::erase_if(pendingFillSpans(), [&](const PendingFillSpan& span) { return span.id == id; });
}

std::vector<CopyDestination> cutCopies(const std::vector<CopyDestination>& ranges, std::uint64_t address, std::uint64_t end, bool markHoles) {
    std::vector<CopyDestination> kept;
    kept.reserve(ranges.size() + 1u);
    for (const auto& range : ranges) {
        if (range.second <= address || end <= range.first) {
            kept.push_back(range);
            continue;
        }
        if (markHoles) addCopyHole(std::max(range.first, address), std::min(range.second, end));
        if (range.first < address) kept.push_back({range.first, address, range.serial, range.ended});
        if (end < range.second) kept.push_back({end, range.second, range.serial, range.ended});
    }
    return kept;
}

void forgetReplacedCopies(std::uint64_t address, std::uint64_t end) {
    std::lock_guard lock(copyDestinationsMutex());
    copyDestinations() = cutCopies(copyDestinations(), address, end, false);
    auto evicted = cutCopies(evictedCopyDestinations(), address, end, true);
    std::ranges::sort(evicted, {}, &CopyDestination::first);
    compactEvictedCopies(evicted);
    evictedCopyDestinations() = std::move(evicted);
}

void endLockedCopies(std::uint64_t address, std::uint64_t end, std::uint64_t notAfter) {
    for (auto& range : copyDestinations()) {
        if (range.serial > notAfter || range.second <= address || end <= range.first) continue;
        auto first = std::max(range.first, address);
        auto last = std::min(range.second, end);
        std::erase_if(range.ended, [&](const auto& part) {
            if (part.second < first || last < part.first) return false;
            first = std::min(first, part.first);
            last = std::max(last, part.second);
            return true;
        });
        range.ended.insert(std::ranges::upper_bound(range.ended, std::pair(first, last)), {first, last});
    }
}

bool forgetCopiesWithoutClears(std::uint64_t address, std::size_t bytes, bool depthOnly, std::uint64_t notAfter) {
    const auto end = address + bytes;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> replaced;
    {
        std::lock_guard lock(copyDestinationsMutex());
        for (const auto& range : copyDestinations()) {
            if (range.serial <= notAfter) std::ranges::copy(partsNotEnded(range, address, end), std::back_inserter(replaced));
        }
    }
    std::array<std::uint32_t, 4096> block;
    bool expanded = depthOnly;
    for (auto begin = address; begin < end && (expanded || !replaced.empty()); begin += sizeof(block)) {
        const auto words = std::span(block).first(std::min<std::size_t>(block.size(), (end - begin) / 4u));
        GuestMemory::Read(begin, std::as_writable_bytes(words), 4);
        expanded = expanded && std::ranges::all_of(words, [](std::uint32_t word) { return word == DepthOnlyExpandedHtile; });
        std::erase_if(replaced, [&](const auto& range) {
            const auto first = std::max(range.first, begin);
            const auto last = std::min(range.second, begin + words.size_bytes());
            if (last <= first) return false;
            const auto from = static_cast<std::size_t>((first - begin) / 4u);
            return std::ranges::any_of(words.subspan(from, static_cast<std::size_t>((last - begin + 3u) / 4u) - from), [](std::uint32_t word) { return HtileFillClears(word, true) != 0u; });
        });
    }
    if (expanded) replaced = {{address, end}};
    std::lock_guard lock(copyDestinationsMutex());
    for (const auto& [first, last] : replaced) endLockedCopies(first, last, notAfter);
    return expanded;
}

bool readAsDepthOnlyExpanded(std::uint64_t address, std::size_t bytes) {
    std::lock_guard lock(htileReadsMutex());
    const auto found = htileReads().find(address);
    return found != htileReads().end() && found->second.bytes == bytes && found->second.depthOnlyExpanded;
}

bool insideDepthOnlyExpanded(std::uint64_t address, std::size_t bytes) {
    std::lock_guard lock(htileReadsMutex());
    const auto after = depthOnlyExpandedRanges().upper_bound(address);
    return after != depthOnlyExpandedRanges().begin() && address + bytes <= std::prev(after)->second;
}

VkImageAspectFlags storeBackClearedHtile(const Context& context, const DepthTarget& target) {
    if (target.htileAddress == 0) return 0;
    const auto bytes = static_cast<std::size_t>(DepthHtileBytes(target));
    if (!GuestMemory::Accessible(reinterpret_cast<const void*>(target.htileAddress), bytes, true)) return 0;
    auto* recorder = RecorderFor(context);
    const bool pending = recorder != nullptr && recorder->PendingWriteOverlaps(target.htileAddress, bytes);
    const auto copiesBefore = newestCopyDestination();
    const bool copied = copiedOver(target.htileAddress, bytes);
    if (copied && (pending || StorageTexture::AnyPendingInside(target.htileAddress, bytes, nullptr) || AnyShadowedOverlaps(target.htileAddress, bytes))) return 0;
    const auto collected = GuestMemory::CollectWrites(target.htileAddress, bytes);
    const auto untracked = !pending && collected == 0 ? untrackedHtileStamp(recorder, target.htileAddress, bytes) : std::nullopt;
    if (!pending) {
        std::lock_guard lock(htileReadsMutex());
        const auto found = htileReads().find(target.htileAddress);
        if (found != htileReads().end() && found->second.bytes == bytes && (found->second.stencil || !target.htileStencil) && found->second.generation != 0 && GuestMemory::UnchangedSince(target.htileAddress, bytes, found->second.generation)) return 0;
        if (untracked) {
            const auto scanned = untrackedHtileScans().find(target.htileAddress);
            if (scanned != untrackedHtileScans().end() && scanned->second.bytes == bytes && scanned->second.stencil == target.htileStencil && scanned->second.stamp == *untracked) return 0;
        }
    }
    {
        std::lock_guard lock(htileReadsMutex());
        sampledHtileReads().erase(target.htileAddress);
    }
    const bool readExpanded = readAsDepthOnlyExpanded(target.htileAddress, bytes);
    bool depthOnlyExpanded = readExpanded || (!pending && insideDepthOnlyExpanded(target.htileAddress, bytes));
    const auto clears = [&](std::uint32_t word) { return depthOnlyExpanded && word == DepthOnlyExpandedHtile ? 0u : HtileFillClears(word, target.htileStencil); };
    static const bool pendingFills = std::getenv("APS5_NO_PENDING_HTILE_FILLS") == nullptr;
    if (pending && pendingFills) {
        std::lock_guard gpu(GuestMemory::GpuMutex());
        const auto pendingNote = recorder->NewestWriteNote(target.htileAddress, bytes);
        {
            std::lock_guard lock(htileReadsMutex());
            const auto found = htileReads().find(target.htileAddress);
            if (found != htileReads().end() && found->second.bytes == bytes && (found->second.stencil || !target.htileStencil) && found->second.pendingRecorderId == recorder->Id() && found->second.pendingNote != 0 && found->second.pendingNote == pendingNote && found->second.generation != 0 && GuestMemory::UnchangedSince(target.htileAddress, bytes, found->second.generation)) return 0;
        }
        bool fromHiZPatch = false;
        if (const auto landed = htileAfterPendingFills(*recorder, target.htileAddress, bytes)) {
            const VkImageAspectFlags cleared = (VK_IMAGE_ASPECT_DEPTH_BIT | (target.htileStencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0u)) & clears(*landed);
            if (cleared == 0) {
                std::lock_guard lock(htileReadsMutex());
                noteHtileRead(target.htileAddress, {bytes, collected, target.htileStencil || *landed == DepthOnlyExpandedHtile, *landed == DepthOnlyExpandedHtile, recorder->Id(), pendingNote});
                return 0;
            }
            if (storeHtileOnGpu(context, *recorder, target.htileAddress, bytes, expandedHtileWord(*landed, target.htileStencil, cleared, target.htileVrsEncoding == 1u))) {
                const auto generation = GuestMemory::CollectWrites(target.htileAddress, bytes);
                const auto storedNote = recorder->NewestWriteNote(target.htileAddress, bytes);
                std::lock_guard lock(htileReadsMutex());
                noteHtileRead(target.htileAddress, {bytes, generation, true, !target.htileStencil, recorder->Id(), storedNote});
                return cleared;
            }
        } else if (const auto known = htileAfterMaskClear(*recorder, target, bytes, &fromHiZPatch); known.has_value() && storeHtileOnGpu(context, *recorder, target.htileAddress, bytes, known->second)) {
            if (fromHiZPatch) hiZPatchCounters().taken.fetch_add(1u, std::memory_order_relaxed);
            const auto generation = GuestMemory::CollectWrites(target.htileAddress, bytes);
            const auto storedNote = recorder->NewestWriteNote(target.htileAddress, bytes);
            std::lock_guard lock(htileReadsMutex());
            noteHtileRead(target.htileAddress, {bytes, generation, true, !target.htileStencil, recorder->Id(), storedNote});
            return known->first;
        } else if (htileKeptByHiZPatch(*recorder, target, bytes)) {
            hiZPatchCounters().taken.fetch_add(1u, std::memory_order_relaxed);
            hiZPatchCounters().kept.fetch_add(1u, std::memory_order_relaxed);
            return 0;
        } else {
            noteHiZBindRead(*recorder, target, bytes, known.has_value());
        }
    }
    std::vector<std::uint32_t> words(copied ? 0u : bytes / 4u);
    if (!copied) GuestMemory::Read(target.htileAddress, std::as_writable_bytes(std::span(words)), 4);
    if (!readExpanded && depthOnlyExpanded) depthOnlyExpanded = std::ranges::all_of(words, [](std::uint32_t word) { return word == DepthOnlyExpandedHtile; });
    VkImageAspectFlags cleared = copied ? 0u : VK_IMAGE_ASPECT_DEPTH_BIT | (target.htileStencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0u);
    for (const auto word : words) cleared &= clears(word);
    auto generation = collected;
    if (cleared != 0) {
        for (auto& word : words) word = expandedHtileWord(word, target.htileStencil, cleared, target.htileVrsEncoding == 1u);
        GuestMemory::Write(target.htileAddress, std::as_bytes(std::span(words)), 4);
        generation = GuestMemory::CollectWrites(target.htileAddress, bytes);
    }
    const bool expanded = copied ? forgetCopiesWithoutClears(target.htileAddress, bytes, depthOnlyExpanded || !target.htileStencil, copiesBefore) : std::ranges::all_of(words, [](std::uint32_t word) { return word == DepthOnlyExpandedHtile; });
    std::lock_guard lock(htileReadsMutex());
    noteHtileRead(target.htileAddress, {bytes, generation, target.htileStencil || cleared != 0 || expanded, expanded});
    if (cleared == 0 && untracked) untrackedHtileScans()[target.htileAddress] = {bytes, target.htileStencil, *untracked};
    else untrackedHtileScans().erase(target.htileAddress);
    return cleared;
}

void forgetSampledHtileRead(std::uint64_t address, const SampledHtileClears& clears) {
    std::lock_guard lock(htileReadsMutex());
    if (const auto read = sampledHtileReads().find(address); read != sampledHtileReads().end() && read->second.clears == clears) sampledHtileReads().erase(read);
}

std::uint64_t htileChangeCount(const DepthTarget& target) {
    std::lock_guard lock(htileReadsMutex());
    auto& changes = htileChanges()[target.htileAddress];
    changes.bytes = std::max(changes.bytes, static_cast<std::size_t>(DepthHtileBytes(target)));
    return changes.count;
}

bool htileWordsSampled(const DepthTarget& target) {
    const auto bytes = static_cast<std::size_t>(DepthHtileBytes(target));
    return !RoutesToNativeDepthOwner(target) && GuestMemory::Accessible(reinterpret_cast<const void*>(target.htileAddress), bytes) && !copiedOver(target.htileAddress, bytes);
}

SampledHtileClears readSampledHtileClears(const Context& context, const DepthTarget& target) {
    const auto address = target.htileAddress;
    const auto bytes = static_cast<std::size_t>(DepthHtileBytes(target));
    auto* recorder = RecorderFor(context);
    const auto lookNow = [&] { return SampledHtileLook{GuestMemory::CollectEpoch(), GuestMemory::NewestStamp(address, bytes), recorder != nullptr ? recorder->NewestWriteNote(address, bytes) : 0u}; };
    const auto covers = [&](const auto& read) { return read.bytes == bytes && (read.stencil || !target.htileStencil); };
    if (const auto look = lookNow(); look.epoch != 0) {
        std::lock_guard lock(htileReadsMutex());
        if (const auto sampled = sampledHtileReads().find(address); sampled != sampledHtileReads().end() && covers(sampled->second) && sampled->second.look == look) return sampled->second.clears;
    }
    if (!htileWordsSampled(target)) return {};
    const auto collected = GuestMemory::CollectWrites(address, bytes);
    const bool pending = recorder != nullptr && recorder->PendingWriteOverlaps(address, bytes);
    if (pending && recorder->NewestStoreNote(address, bytes) < recorder->NewestWriteNote(address, bytes)) return {};
    const auto untracked = !pending && collected == 0 ? untrackedHtileStamp(recorder, address, bytes) : std::nullopt;
    const auto look = lookNow();
    const auto stillRead = [&](const auto& read) { return covers(read) && read.generation != 0 && GuestMemory::UnchangedSince(address, bytes, read.generation); };
    {
        std::lock_guard lock(htileReadsMutex());
        if (const auto bound = htileReads().find(address); !pending && bound != htileReads().end() && stillRead(bound->second)) {
            auto& read = sampledHtileReads()[address];
            read = {bytes, collected, bound->second.stencil, look, untracked, {0u, bound->second.stencil || read.bytes != bytes ? 0u : read.clears.stencil}};
            return read.clears;
        }
        if (const auto sampled = sampledHtileReads().find(address); sampled != sampledHtileReads().end() && covers(sampled->second) && sampled->second.look.writeNote == look.writeNote && (stillRead(sampled->second) || (untracked && sampled->second.untracked == untracked))) {
            sampled->second.look = look;
            return sampled->second.clears;
        }
    }
    const bool readExpanded = readAsDepthOnlyExpanded(address, bytes);
    bool depthOnlyExpanded = readExpanded || (!pending && insideDepthOnlyExpanded(address, bytes));
    const auto clears = [&](std::uint32_t word) { return depthOnlyExpanded && word == DepthOnlyExpandedHtile ? 0u : HtileFillClears(word, target.htileStencil); };
    VkImageAspectFlags cleared = VK_IMAGE_ASPECT_DEPTH_BIT | (target.htileStencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0u);
    bool known = false;
    if (pending) {
        std::lock_guard gpu(GuestMemory::GpuMutex());
        known = true;
        if (const auto landed = htileAfterPendingFills(*recorder, address, bytes)) cleared &= clears(*landed);
        else if (const auto masked = htileAfterMaskClear(*recorder, target, bytes)) cleared &= masked->first;
        else if (htileKeptByHiZPatch(*recorder, target, bytes)) cleared = 0;
        else known = false;
    }
    if (!known) {
        std::vector<std::uint32_t> words(bytes / sizeof(std::uint32_t));
        GuestMemory::Read(address, std::as_writable_bytes(std::span(words)), 4);
        if (!readExpanded && depthOnlyExpanded) depthOnlyExpanded = std::ranges::all_of(words, [](std::uint32_t word) { return word == DepthOnlyExpandedHtile; });
        for (const auto word : words) cleared &= clears(word);
    }
    std::lock_guard lock(htileReadsMutex());
    static std::uint64_t newestClear = 0;
    auto& read = sampledHtileReads()[address];
    const auto before = read.bytes == bytes ? read.clears : SampledHtileClears{};
    const auto clearOf = [&](VkImageAspectFlags aspect, std::uint64_t known) { return (cleared & aspect) == 0u ? 0u : known != 0u ? known : ++newestClear; };
    read = {bytes, collected, target.htileStencil, look, untracked, {clearOf(VK_IMAGE_ASPECT_DEPTH_BIT, before.depth), target.htileStencil ? clearOf(VK_IMAGE_ASPECT_STENCIL_BIT, before.stencil) : before.stencil}};
    return read.clears;
}

struct StalePlanes {
    std::mutex mutex;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
    std::atomic<std::uint64_t> begin{std::numeric_limits<std::uint64_t>::max()};
    std::atomic<std::uint64_t> end{0};
    std::atomic<std::uint64_t> serial{1};
};

StalePlanes& stalePlanes() {
    static auto* planes = new StalePlanes();
    return *planes;
}

void publishStaleHull(StalePlanes& planes) {
    auto begin = std::numeric_limits<std::uint64_t>::max();
    std::uint64_t end = 0;
    for (const auto& range : planes.ranges) {
        begin = std::min(begin, range.first);
        end = std::max(end, range.second);
    }
    planes.begin.store(begin, std::memory_order_release);
    planes.end.store(end, std::memory_order_release);
    planes.serial.fetch_add(1, std::memory_order_acq_rel);
}

void noteStalePlane(std::uint64_t begin, std::uint64_t end) {
    auto& planes = stalePlanes();
    bool first = false;
    {
        std::lock_guard lock(planes.mutex);
        if (std::find(planes.ranges.begin(), planes.ranges.end(), std::pair{begin, end}) != planes.ranges.end()) return;
        first = planes.ranges.empty();
        planes.ranges.emplace_back(begin, end);
        publishStaleHull(planes);
    }
    noteDepthProducer();
    if (first) UpdateResidentImageUnmapObserver_nid_no_patch();
}

void markDrawn(DepthSurface& surface) {
    const auto plane = surface.target.address;
    const auto planeBytes = surface.MirrorBytes();
    surface.NoteDepthWork();
    surface.MarkAllStale(planeBytes);
    surface.NoteDrawn(NextRecordOrder());
    noteStalePlane(plane, plane + planeBytes);
}

bool overlapsStalePlane(std::uint64_t begin, std::uint64_t end) {
    auto& planes = stalePlanes();
    if (begin >= planes.end.load(std::memory_order_acquire) || planes.begin.load(std::memory_order_acquire) >= end) return false;
    std::lock_guard lock(planes.mutex);
    return std::any_of(planes.ranges.begin(), planes.ranges.end(), [&](const auto& range) { return begin < range.second && range.first < end; });
}

std::atomic<std::uint64_t>& planeSerial() {
    static std::atomic<std::uint64_t> serial{0};
    return serial;
}

std::uint64_t nextPlaneSerial() {
    return planeSerial().fetch_add(1, std::memory_order_acq_rel) + 1;
}

std::atomic<std::uint64_t>& producerSerial() {
    static std::atomic<std::uint64_t> serial{0};
    return serial;
}

void noteDepthProducer() {
    producerSerial().fetch_add(1, std::memory_order_acq_rel);
}

struct UnmappedPlane {
    std::uint64_t begin;
    std::uint64_t end;
    std::uint64_t serial;
};

struct UnmappedPlanes {
    std::mutex mutex;
    std::vector<UnmappedPlane> ranges;
};

UnmappedPlanes& unmappedPlanes() {
    static auto* unmapped = new UnmappedPlanes();
    return *unmapped;
}

void noteUnmappedPlane(std::uint64_t begin, std::uint64_t end) {
    if (!overlapsStalePlane(begin, end)) return;
    auto& unmapped = unmappedPlanes();
    std::lock_guard lock(unmapped.mutex);
    unmapped.ranges.push_back({begin, end, nextPlaneSerial()});
}

bool unmappedSince(std::uint64_t begin, std::uint64_t end, std::uint64_t mark) {
    auto& unmapped = unmappedPlanes();
    std::lock_guard lock(unmapped.mutex);
    return std::any_of(unmapped.ranges.begin(), unmapped.ranges.end(), [&](const auto& range) { return range.serial > mark && range.begin < end && begin < range.end; });
}

std::vector<bool> aliasWrittenUnits(std::uint64_t plane, std::uint64_t planeBytes, std::uint64_t unitBytes, std::size_t count, std::uint64_t generation) {
    std::vector<bool> units(count, false);
    if (unitBytes == 0) return units;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
    GuestMemory::AliasWrittenRanges(plane, static_cast<std::size_t>(planeBytes), generation, ranges);
    for (const auto& [begin, end] : ranges) {
        for (auto unit = (begin - plane) / unitBytes; unit <= (end - 1 - plane) / unitBytes && unit < count; ++unit) units[static_cast<std::size_t>(unit)] = true;
    }
    return units;
}

bool aliasWritten(std::uint64_t begin, std::size_t bytes, std::uint64_t generation) {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
    GuestMemory::AliasWrittenRanges(begin, bytes, generation, ranges);
    return !ranges.empty();
}

std::vector<bool> unmappedUnits(std::uint64_t plane, std::uint64_t planeBytes, std::uint64_t unitBytes, std::size_t count, std::uint64_t mark) {
    std::vector<bool> units(count, false);
    if (unitBytes == 0) return units;
    auto& unmapped = unmappedPlanes();
    std::lock_guard lock(unmapped.mutex);
    for (const auto& range : unmapped.ranges) {
        if (range.serial <= mark || range.begin >= plane + planeBytes || plane >= range.end) continue;
        const auto first = (std::max(range.begin, plane) - plane) / unitBytes;
        const auto last = (std::min(range.end, plane + planeBytes) - 1 - plane) / unitBytes;
        for (auto unit = first; unit <= last && unit < count; ++unit) units[static_cast<std::size_t>(unit)] = true;
    }
    return units;
}

void pruneUnmappedPlanes(const std::vector<UnmappedPlane>& marked) {
    auto& unmapped = unmappedPlanes();
    std::lock_guard lock(unmapped.mutex);
    std::erase_if(unmapped.ranges, [&](const auto& range) { return std::none_of(marked.begin(), marked.end(), [&](const auto& plane) { return plane.serial < range.serial && range.begin < plane.end && plane.begin < range.end; }); });
}

bool mirrorable(const DepthTarget& target) {
    if (target.samples != 1) return false;
    const auto bytes = aspectCopyBytes(target.format, VK_IMAGE_ASPECT_DEPTH_BIT);
    return target.gcnTileMode.has_value() ? bytes == 4u : bytes != 0u && target.depthSwizzle == XorSwizzleMode(TextureTileMode::kZ64KBX);
}

bool stencilMirrorable(const DepthTarget& target) {
    return target.samples == 1u && target.stencilAddress != 0u && target.depthSwizzle == XorSwizzleMode(TextureTileMode::kZ64KBX);
}

std::uint32_t planeSliceXor(const GuestTextureResource& resource, std::uint32_t slice) {
    if (slice == 0u) return 0u;
    const auto elementBytes = BytesPerElement(resource.format);
    if (IsGcnMacroTiled(resource.tileMode)) return GcnLayerBankXor(GcnTiling(resource.tileMode, elementBytes), slice);
    const auto swizzle = XorSwizzleMode(resource.tileMode);
    if (swizzle == 0u) return 0u;
    const auto* equation = FindTextureSwizzleEquation(swizzle, elementBytes);
    Require(equation != nullptr, "a depth plane has no swizzle equation");
    return SwizzleSliceXor(*equation, slice);
}

GuestTextureResource mirrorResource(const DepthTarget& target) {
    GuestTextureResource resource{};
    resource.baseAddress = target.address;
    resource.width = target.extent.width;
    resource.height = target.extent.height;
    resource.mipCount = 1;
    resource.allocatedMipCount = 1;
    resource.tileMode = target.gcnTileMode.value_or(TextureTileMode::kZ64KBX);
    resource.gcnPitch = target.gcnTileMode.has_value() ? target.extent.width : 0u;
    resource.dimension = TextureDimension::k2D;
    resource.format = aspectCopyBytes(target.format, VK_IMAGE_ASPECT_DEPTH_BIT) == 2u ? 7u : 22u;
    resource.dstSelX = 4;
    resource.dstSelY = 5;
    resource.dstSelZ = 6;
    resource.dstSelW = 7;
    resource.pipeBankXor = planeSliceXor(resource, target.firstSlice);
    return resource;
}

bool sameDepthPlaneLayout(const DepthTarget& a, const DepthTarget& b) {
    if (!mirrorable(a) || !mirrorable(b)) return false;
    const auto first = mirrorResource(a);
    const auto second = mirrorResource(b);
    return first.tileMode == second.tileMode && first.gcnPitch == second.gcnPitch && first.pipeBankXor == second.pipeBankXor;
}

std::pair<std::uint64_t, std::uint64_t> stalePlaneRange(const DepthSurface& surface) {
    return {surface.target.address, surface.target.address + surface.MirrorBytes()};
}

GuestTextureResource stencilResource(const DepthTarget& target) {
    auto resource = mirrorResource(target);
    resource.baseAddress = target.stencilAddress;
    resource.format = 5;
    resource.pipeBankXor = planeSliceXor(resource, target.firstSlice);
    return resource;
}

std::uint64_t DepthSurface::MirrorBytes() const {
    if (mirrorBytes == 0) mirrorBytes = SurfaceGuestBytes(mirrorResource(target));
    return mirrorBytes;
}

std::uint64_t DepthSurface::StencilMirrorBytes() const {
    if (stencilMirrorBytes == 0) stencilMirrorBytes = SurfaceGuestBytes(stencilResource(target));
    return stencilMirrorBytes;
}

std::pair<std::uint64_t, std::uint64_t> staleStencilRange(const DepthSurface& surface) {
    return {surface.target.stencilAddress, surface.target.stencilAddress + surface.StencilMirrorBytes()};
}

void forgetStaleRange(std::pair<std::uint64_t, std::uint64_t> plane) {
    if (std::any_of(surfaces().begin(), surfaces().end(), [&](const auto& other) { return (other->AnyStale() && stalePlaneRange(*other) == plane) || (other->stencilStale && staleStencilRange(*other) == plane); })) return;
    auto& planes = stalePlanes();
    std::lock_guard lock(planes.mutex);
    if (std::erase(planes.ranges, plane) != 0u) publishStaleHull(planes);
}

void retireStencil(DepthSurface& surface) {
    if (!surface.stencilStale) return;
    surface.stencilStale = false;
    forgetStaleRange(staleStencilRange(surface));
}

void settleUntouchedPages(DepthSurface& surface) {
    const auto marks = GuestMemory::KnownZeroMarks();
    if (marks == surface.settledZeroMarks) return;
    const auto settle = [](std::uint64_t address, std::size_t bytes) {
        GuestMemory::MaterializeKnownZero(address, bytes);
        GuestMemory::CollectWritesUncached(address, bytes);
    };
    if (mirrorable(surface.target)) settle(surface.target.address, static_cast<std::size_t>(surface.MirrorBytes()));
    if (surface.StencilMirrorable()) settle(surface.target.stencilAddress, static_cast<std::size_t>(surface.StencilMirrorBytes()));
    surface.settledZeroMarks = marks;
}

bool storeMirror(const StorageTexture& mirror, std::uint64_t begin, std::uint64_t end, const char* reason, PublishScope publish = PublishScope::Whole) {
    const auto bytes = static_cast<std::size_t>(end - begin);
    return StorageTexture::FlushPending(begin, bytes, nullptr, reason, publish) && !mirror.PendingOverlapsRange(begin, bytes);
}

bool stencilWrittenSinceBaseline(DepthSurface& surface, std::uint64_t begin, std::size_t bytes) {
    if (GuestMemory::Watched(begin, bytes)) GuestMemory::CollectWritesUncached(begin, bytes);
    else GuestMemory::CollectWatchedParts(begin, bytes);
    return surface.StencilWrittenSinceBaseline(begin, bytes);
}

void storeStaleStencil(DepthSurface& surface) {
    if (!surface.stencilStale || surface.syncing || !surface.StencilMirrorable()) return;
    const auto [begin, end] = staleStencilRange(surface);
    const auto bytes = static_cast<std::size_t>(end - begin);
    if (GuestMemory::CommittedRanges(begin, bytes).empty()) return;
    if (unmappedSince(begin, end, surface.stencilMark) || stencilWrittenSinceBaseline(surface, begin, bytes) || aliasWritten(begin, bytes, surface.stencilWrittenAt)) {
        retireStencil(surface);
        return;
    }
    const auto mirror = surface.StoreStencilPlane(stencilResource(surface.target));
    forgetStaleRange(staleStencilRange(surface));
    if (!storeMirror(*mirror, begin, end, "stencil plane store")) return;
    GuestMemory::CollectWrites(begin, bytes);
    surface.NoteStencilStored(GuestMemory::TrackerGeneration());
}

void retireDepth(DepthSurface& surface) {
    surface.ClearStale();
    if (mirrorable(surface.target)) forgetStaleRange(stalePlaneRange(surface));
}

void retire(DepthSurface& surface) {
    if (!surface.retired) surfacesSerial.fetch_add(1, std::memory_order_release);
    surface.retired = true;
    surface.depthUnstored = false;
    surface.stencilUnstored = false;
    for (auto* owners : {&depthOwners(), &stencilOwners()}) {
        std::erase_if(*owners, [&](const auto& entry) { return entry.second.surface == &surface; });
    }
    retireStencil(surface);
    retireDepth(surface);
}

void keepCommitted(std::uint64_t plane, std::uint64_t planeBytes, std::uint64_t unitBytes, std::vector<bool>& units) {
    for (std::size_t unit = 0; unit < units.size(); ++unit) {
        const auto offset = unit * unitBytes;
        units[unit] = units[unit] && offset < planeBytes && GuestMemory::DescribeCommitted(plane + offset, static_cast<std::size_t>(std::min(unitBytes, planeBytes - offset))).whole;
    }
}

std::vector<bool> storableUnits(const DepthSurface& surface, const std::vector<bool>& written) {
    const bool clearing = (surface.pendingClear & VK_IMAGE_ASPECT_DEPTH_BIT) != 0;
    auto units = clearing ? std::vector<bool>(surface.staleUnits.size(), true) : surface.staleUnits;
    const auto removed = unmappedUnits(surface.target.address, surface.MirrorBytes(), surface.unitBytes, units.size(), surface.depthMark);
    const auto reused = surface.ChangedBackingUnits();
    const auto aliased = aliasWrittenUnits(surface.target.address, surface.MirrorBytes(), surface.unitBytes, units.size(), surface.depthWrittenAt);
    for (std::size_t unit = 0; unit < units.size(); ++unit) {
        if ((unit < written.size() && written[unit]) || removed[unit] || aliased[unit] || (unit < reused.size() && reused[unit])) units[unit] = false;
    }
    if (clearing && anyUnit(written)) units.assign(units.size(), false);
    return units;
}

void storeStaleDepth(DepthSurface& surface, void (*release)(DepthSurface&)) {
    if (!surface.AnyStale() || !mirrorable(surface.target)) {
        release(surface);
        return;
    }
    const auto resource = mirrorResource(surface.target);
    const auto planeBytes = surface.MirrorBytes();
    std::uint64_t generation = 0;
    GuestMemory::CollectWritesUncached(surface.target.address, static_cast<std::size_t>(planeBytes));
    const auto written = surface.WrittenUnits(resource, generation);
    auto units = storableUnits(surface, written);
    std::shared_ptr<StorageTexture> mirror;
    if (anyUnit(units) && (!anyUnit(written) || surface.StoresUnits(*surface.Mirror(resource)))) mirror = surface.StoreDepthPlane(resource, units);
    release(surface);
    if (mirror == nullptr) return;
    const auto [begin, end] = surface.UnitHull(units, planeBytes);
    if (storeMirror(*mirror, begin, end, "depth plane store")) surface.NoteStored(units, GuestMemory::TrackerGeneration());
}

void storePlane(DepthSurface& surface, VkImageAspectFlagBits aspect) {
    if (aspect == VK_IMAGE_ASPECT_DEPTH_BIT) {
        storeStaleDepth(surface, retireDepth);
        return;
    }
    if (!surface.StencilWrittenInMemory()) storeStaleStencil(surface);
    retireStencil(surface);
}

void retireStoringStale(DepthSurface& surface) {
    if (!surface.StencilWrittenInMemory()) storeStaleStencil(surface);
    storeStaleDepth(surface, retire);
}

void retireReplaced(DepthSurface& surface, bool depthReplaced, bool stencilReplaced) {
    if (!stencilReplaced) storeStaleStencil(surface);
    if (depthReplaced) retire(surface);
    else storeStaleDepth(surface, retire);
}
}

std::uint64_t DepthSurfacesSerial() {
    return surfacesSerial.load(std::memory_order_acquire);
}

std::uint64_t DepthSurfaceStorageScans() {
    return storageScans.load(std::memory_order_relaxed);
}

std::uint64_t DepthSurfacesReleased() {
    return surfacesReleased.load(std::memory_order_acquire);
}

std::uint64_t DepthSliceBytes(VkExtent2D extent, std::uint32_t bytesPerTexel) {
    const auto [blockWidth, blockHeight] = DepthBlockExtent(bytesPerTexel);
    const auto width = static_cast<std::uint64_t>((extent.width + blockWidth - 1) / blockWidth * blockWidth);
    const auto height = static_cast<std::uint64_t>((extent.height + blockHeight - 1) / blockHeight * blockHeight);
    return width * height * bytesPerTexel;
}

std::uint64_t MultisampledDepthBytes_nid_no_patch(VkExtent2D extent, std::uint32_t bytesPerTexel, std::uint32_t samples) {
    Require(extent.width != 0u && extent.width <= 16384u && extent.height != 0u && extent.height <= 16384u, "invalid multisample depth extent");
    Require((bytesPerTexel == 1u || bytesPerTexel == 2u || bytesPerTexel == 4u) && (samples == 2u || samples == 4u || samples == 8u), "unsupported multisample depth footprint");
    const auto [blockWidth, blockHeight] = DepthBlockExtent(bytesPerTexel, samples);
    const auto width = static_cast<std::uint64_t>((extent.width + blockWidth - 1u) / blockWidth * blockWidth);
    const auto height = static_cast<std::uint64_t>((extent.height + blockHeight - 1u) / blockHeight * blockHeight);
    return width * height * bytesPerTexel * samples;
}

std::uint64_t DepthPlaneBytes(const DepthTarget& target, std::uint32_t bytesPerTexel) {
    if (target.samples != 1u) return multisampledPlaneBytes(target, bytesPerTexel);
    if (target.gcn && target.gcnSliceTiles != 0u) return static_cast<std::uint64_t>(target.gcnSliceTiles) * 64u * bytesPerTexel;
    return DepthSliceBytes(target.extent, bytesPerTexel);
}

void proveOverwrittenPlanes(std::uint64_t address, std::size_t bytes) {
    std::lock_guard gpu(GuestMemory::GpuMutex());
    std::lock_guard lock(surfacesMutex());
    for (const auto& surface : surfaces()) {
        if (surface->sampling.overwriteStencil && surface->active->load(std::memory_order_acquire) && surface->Overlaps(address, bytes)) surface->ProveOverwrite();
    }
}

void RequireNoResidentDepthRead_nid_no_patch(std::uint64_t address, std::size_t bytes, std::optional<std::pair<std::uint64_t, std::size_t>> htileClear, bool allowPublication, DepthReadCause cause) {
    if (bytes != 0u && pendingOverwriteProofs().load(std::memory_order_acquire) != 0u && allowPublication && !HoldsMultisampleTargetsLock()) proveOverwrittenPlanes(address, bytes);
    if (bytes == 0u || !anyDepthGuard().load(std::memory_order_acquire)) return;
    Require(address <= std::numeric_limits<std::uint64_t>::max() - bytes, "native depth read range overflows");
    if (!mayOverlapDepthGuard(address, bytes)) return;
    const auto overlaps = [&](const DepthGuard& range) { return address < range.address + range.bytes && range.address < address + bytes; };
    if (htileClear.has_value() && htileClear->second <= std::numeric_limits<std::uint64_t>::max() - htileClear->first && htileClear->first <= address && bytes <= htileClear->second && address - htileClear->first <= htileClear->second - bytes) {
        std::lock_guard lock(surfacesMutex());
        std::shared_lock guardLock(depthGuardMutex());
        const bool accepted = std::ranges::all_of(depthGuards(), [&](const auto& range) {
            if (!overlaps(range)) return true;
            return std::ranges::any_of(surfaces(), [&](const auto& surface) {
                if (surface->active != range.active || !surface->active->load(std::memory_order_acquire) || !surface->samplingActive || !surface->sampling.refusal.empty() || !surface->clearPending) return false;
                const auto& metadata = surface->sampling.initial[1];
                return metadata.address == range.address && metadata.bytes == range.bytes && metadata.address == htileClear->first && metadata.bytes <= htileClear->second;
            });
        });
        if (accepted) return;
    }
    std::vector<std::shared_ptr<std::atomic<bool>>> written;
    {
        std::shared_lock lock(depthGuardMutex());
        if (std::ranges::none_of(depthGuards(), overlaps)) return;
        for (const auto& range : depthGuards()) {
            if (overlaps(range) && range.hostWritten->load(std::memory_order_acquire) && std::ranges::find(written, range.hostWritten) == written.end()) written.push_back(range.hostWritten);
        }
    }
    std::vector<std::shared_ptr<std::atomic<bool>>> tookGuest;
    if (!written.empty()) {
        Require(allowPublication && !HoldsMultisampleTargetsLock(), "sample-preserving guest publication of native multisample depth is not implemented while a multisampled colour target is being acquired");
        if (const auto hook = depthPublicationHook.load(std::memory_order_acquire)) hook(DepthPublicationStage::ReadCaptured);
        tookGuest = publishWrittenDepth(written, cause);
    }
    std::unique_lock lock(depthGuardMutex());
    for (const auto& range : depthGuards()) {
        if (overlaps(range)) Require(!range.hostWritten->load(std::memory_order_acquire), "sample-preserving guest publication of native multisample depth is not implemented");
    }
    for (const auto& range : depthGuards()) {
        if (!overlaps(range) || !range.active->load(std::memory_order_acquire)) continue;
        const bool replaced = cause == DepthReadCause::Attachment || cause == DepthReadCause::Write || (cause == DepthReadCause::Reuse && std::ranges::find(tookGuest, range.active) != tookGuest.end());
        if (replaced || !range.hostEverWritten->load(std::memory_order_acquire)) range.active->store(false, std::memory_order_release);
    }
    const auto removed = std::erase_if(depthGuards(), [](const auto& range) { return !range.active->load(std::memory_order_acquire); });
    publishDepthGuards(removed != 0);
}

void HostWrittenDepthGuardsOverlap(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges, std::span<bool> over) {
    Require(over.size() == ranges.size(), "a batched host-written depth guard query has another number of answers than ranges");
    if (ranges.empty() || !anyDepthGuard().load(std::memory_order_acquire)) return;
    std::shared_lock lock(depthGuardMutex());
    for (const auto& range : depthGuards()) {
        if (!range.active->load(std::memory_order_acquire) || !range.hostWritten->load(std::memory_order_acquire)) continue;
        for (std::size_t index = 0; index < ranges.size(); ++index) {
            const auto [begin, end] = ranges[index];
            if (!over[index] && begin < end && begin < range.address + range.bytes && range.address < end) over[index] = true;
        }
    }
}

void AppendHostWrittenDepthRanges(std::uint64_t address, std::size_t bytes, std::vector<std::pair<std::uint64_t, std::uint64_t>>& ranges) {
    if (bytes == 0u || !anyDepthGuard().load(std::memory_order_acquire)) return;
    std::shared_lock lock(depthGuardMutex());
    for (const auto& range : depthGuards()) {
        if (address < range.address + range.bytes && range.address < address + bytes && range.hostWritten->load(std::memory_order_acquire)) ranges.emplace_back(range.address, range.bytes);
    }
}

void AppendStaleDepthPlanes(std::uint64_t address, std::size_t bytes, std::vector<std::pair<std::uint64_t, std::uint64_t>>& ranges) {
    const auto end = address + bytes;
    if (bytes == 0u || !overlapsStalePlane(address, end)) return;
    auto& planes = stalePlanes();
    std::lock_guard lock(planes.mutex);
    for (const auto& [begin, stop] : planes.ranges) {
        if (begin < end && address < stop) ranges.emplace_back(begin, stop - begin);
    }
}

void SetDepthPublicationHookForTest(void (*hook)(DepthPublicationStage)) {
    depthPublicationHook.store(hook, std::memory_order_release);
}

std::optional<RenderedSampleLocations> NoteDepthSurfaceWrite(const Context& context, const DepthTarget& target) {
    if (target.samples == 1u) return std::nullopt;
    std::lock_guard lock(surfacesMutex());
    const auto* drawn = drawnSurface(context, target);
    Require(drawn != nullptr, "a native multisample depth attachment was retired while its draw resolved resources");
    const auto rendered = drawn->rendered;
    for (const auto& surface : surfaces()) {
        if (surface->active->load(std::memory_order_acquire) && surface->context.device == context.device && holdsTarget(surface->target, target)) surface->NoteHostWrite();
    }
    return rendered;
}

void NoteDepthSurfaceRendered(const Context& context, const DepthTarget& target, const RenderedSampleLocations& rendered) {
    std::lock_guard lock(surfacesMutex());
    if (auto* surface = drawnSurface(context, target)) surface->rendered = rendered;
}

bool HasResidentDepthGuards_nid_no_patch() {
    return anyDepthGuard().load(std::memory_order_acquire);
}

bool ResidentDepthGuardOverlaps_nid_no_patch(std::uint64_t address, std::size_t bytes) {
    if (bytes == 0u || !anyDepthGuard().load(std::memory_order_acquire)) return false;
    Require(address <= std::numeric_limits<std::uint64_t>::max() - bytes, "native depth overlap range overflows");
    std::shared_lock lock(depthGuardMutex());
    return std::ranges::any_of(depthGuards(), [&](const DepthGuard& range) {
        return range.active->load(std::memory_order_acquire) && address < range.address + range.bytes && range.address < address + bytes;
    });
}

static std::size_t retireDepthOver(std::uintptr_t address, std::size_t bytes, bool replaced) {
    if (bytes == 0u) return 0;
    Require(address <= std::numeric_limits<std::uint64_t>::max() - bytes, "native depth release range overflows");
    const auto end = address + bytes;
    noteUnmappedPlane(address, end);
    if (!HasResidentDepthGuards_nid_no_patch()) return 0;
    std::unique_lock lock(depthGuardMutex());
    std::vector<std::shared_ptr<std::atomic<bool>>> replacedOwners;
    if (replaced) {
        for (const auto& range : depthGuards()) {
            if (range.address < end && address < range.address + range.bytes && range.active->load(std::memory_order_acquire) && std::ranges::find(replacedOwners, range.active) == replacedOwners.end()) replacedOwners.push_back(range.active);
        }
    }
    for (auto& range : depthGuards()) {
        std::vector<GuestMemory::UnchangedQuery> remaining;
        remaining.reserve(range.live.size() + 1u);
        for (const auto& part : range.live) {
            const auto finish = part.address + part.bytes;
            const auto first = std::max<std::uint64_t>(address, part.address);
            const auto last = std::min<std::uint64_t>(end, finish);
            if (first >= last) remaining.push_back(part);
            else {
                if (part.address < first) remaining.push_back({part.address, static_cast<std::size_t>(first - part.address), 0u});
                if (last < finish) remaining.push_back({last, static_cast<std::size_t>(finish - last), 0u});
            }
        }
        range.live = std::move(remaining);
    }
    for (const auto& range : depthGuards()) {
        const bool retired = replaced ? std::ranges::find(replacedOwners, range.active) != replacedOwners.end()
                                      : std::ranges::all_of(depthGuards(), [&](const auto& part) { return part.active != range.active || part.live.empty(); });
        if (retired) {
            range.active->store(false, std::memory_order_release);
            range.hostWritten->store(false, std::memory_order_release);
        }
    }
    const auto removed = std::erase_if(depthGuards(), [](const auto& range) { return !range.active->load(std::memory_order_acquire); });
    publishDepthGuards(removed != 0);
    return replacedOwners.size();
}

void RetireUnmappedDepth_nid_no_patch(std::uintptr_t address, std::size_t bytes) {
    static_cast<void>(retireDepthOver(address, bytes, false));
}

static bool surfaceFootprintOverlaps(const DepthSurface& surface, std::uint64_t address, std::uint64_t end, bool metadata = true) {
    const auto overlaps = [&](std::uint64_t begin, std::uint64_t length) { return begin != 0u && begin < end && address < begin + length; };
    const auto& target = surface.target;
    const bool d16 = target.format == VK_FORMAT_D16_UNORM || target.format == VK_FORMAT_D16_UNORM_S8_UINT;
    const auto planeBytes = [&](std::uint32_t bytesPerTexel) { return DepthPlaneBytes(target, bytesPerTexel); };
    return overlaps(target.address, planeBytes(d16 ? 2u : 4u)) || overlaps(target.stencilAddress, planeBytes(1u)) || (metadata && overlaps(surface.htileTarget.htileAddress, DepthHtileBytes(surface.htileTarget)));
}

RetiredDepth RetireReplacedDepth_nid_no_patch(std::uintptr_t address, std::size_t bytes) {
    RetiredDepth retired;
    retired.owners = retireDepthOver(address, bytes, true);
    if (bytes == 0u) return retired;
    const auto end = static_cast<std::uint64_t>(address) + bytes;
    std::lock_guard gpu(GuestMemory::GpuMutex());
    std::lock_guard lock(surfacesMutex());
    forgetHtileReads(address, bytes);
    forgetReplacedCopies(address, end);
    forgetClearedHtiles(address, bytes);
    for (const auto& surface : surfaces()) {
        const bool singleSample = surface->target.samples == 1u;
        const auto& htile = surface->htileTarget;
        if (singleSample && htile.htileAddress != 0u && htile.htileAddress < end && address < htile.htileAddress + DepthHtileBytes(htile)) surface->ForgetMetadataClear();
        if (!surfaceFootprintOverlaps(*surface, address, end, !singleSample || !surface->retired)) continue;
        surface->active->store(false, std::memory_order_release);
        surface->hostWritten->store(false, std::memory_order_release);
        if (surface->retired) continue;
        retired.planes += surface->AnyStale() || surface->stencilStale;
        ++retired.surfaces;
        retire(*surface);
    }
    return retired;
}

std::size_t ResidentDepthOwnersOver(std::uint64_t address, std::size_t bytes, bool gpuOnly) {
    if (bytes == 0u) return 0;
    const auto end = address + bytes;
    std::size_t owners = 0;
    {
        std::shared_lock lock(depthGuardMutex());
        owners += static_cast<std::size_t>(std::ranges::count_if(depthGuards(), [&](const DepthGuard& range) {
            return range.active->load(std::memory_order_acquire) && (!gpuOnly || range.hostWritten->load(std::memory_order_acquire)) && range.address < end && address < range.address + range.bytes;
        }));
    }
    std::lock_guard gpu(GuestMemory::GpuMutex());
    std::lock_guard lock(surfacesMutex());
    owners += static_cast<std::size_t>(std::ranges::count_if(surfaces(), [&](const auto& surface) {
        return !surface->retired && (!gpuOnly || surface->AnyStale() || surface->stencilStale) && surfaceFootprintOverlaps(*surface, address, end);
    }));
    return owners;
}

bool SampleLocationsCompatibleDepth(const Context& context, VkFormat format, std::uint32_t samples) {
    if (samples == 0 || (context.sampleLocationSampleCounts & samples) == 0) return false;
    VkImageFormatProperties properties{};
    const auto result = context.imageFormatProperties(context.physical, format, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
        VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_CREATE_SAMPLE_LOCATIONS_COMPATIBLE_DEPTH_BIT_EXT, &properties);
    if (result == VK_ERROR_FORMAT_NOT_SUPPORTED) return false;
    Check(result, "vkGetPhysicalDeviceImageFormatProperties sample locations depth");
    return (properties.sampleCounts & samples) != 0;
}

VkFormat HostDepthFormat(const Context& context, VkFormat format) {
    if (format != VK_FORMAT_D16_UNORM_S8_UINT) return format;
    thread_local VkPhysicalDevice lastPhysical = VK_NULL_HANDLE;
    thread_local VkFormat lastFormat = VK_FORMAT_UNDEFINED;
    if (context.physical == lastPhysical && lastFormat != VK_FORMAT_UNDEFINED) return lastFormat;
    static AgcDriver::Mutex mutex;
    static std::map<VkPhysicalDevice, VkFormat> chosen;
    std::lock_guard lock(mutex);
    if (const auto found = chosen.find(context.physical); found != chosen.end()) {
        lastPhysical = context.physical;
        lastFormat = found->second;
        return found->second;
    }
    constexpr VkFormatFeatureFlags required = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
    auto host = format;
    for (const auto candidate : {VK_FORMAT_D16_UNORM_S8_UINT, VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D32_SFLOAT_S8_UINT}) {
        VkFormatProperties properties{};
        context.formatProperties(context.physical, candidate, &properties);
        if ((properties.optimalTilingFeatures & required) != required) continue;
        host = candidate;
        break;
    }
    chosen.emplace(context.physical, host);
    lastPhysical = context.physical;
    lastFormat = host;
    return host;
}

DepthBiasConstant HostDepthBiasConstant(const Context& context, VkFormat format, DepthBiasUnits units, float constant, const VkViewport* clippedViewport) {
    constexpr auto formatUnits = VK_DEPTH_BIAS_REPRESENTATION_LEAST_REPRESENTABLE_VALUE_FORMAT_EXT;
    const auto isFloat = [](VkFormat depth) { return depth == VK_FORMAT_D32_SFLOAT || depth == VK_FORMAT_D32_SFLOAT_S8_UINT; };
    const bool d16 = format == VK_FORMAT_D16_UNORM || format == VK_FORMAT_D16_UNORM_S8_UINT;
    const bool floatUnits = units == DepthBiasUnits::Float || (units == DepthBiasUnits::Target && !d16);
    if (constant == 0.0f) return {constant, formatUnits};
    const auto host = HostDepthFormat(context, format);
    if (!isFloat(host)) return {std::ldexp(constant, (host == VK_FORMAT_D24_UNORM_S8_UINT ? 24 : 16) - (floatUnits ? 24 : 16)), formatUnits};
    if (floatUnits) return {constant, formatUnits};
    if (context.depthBiasForceUnorm) return {constant * 256.0f, VK_DEPTH_BIAS_REPRESENTATION_LEAST_REPRESENTABLE_VALUE_FORCE_UNORM_EXT};
    if (context.depthBiasFloat) return {std::ldexp(constant, -16), VK_DEPTH_BIAS_REPRESENTATION_FLOAT_EXT};
    Require(isFloat(format), "a constant depth bias on a 16-bit depth target with stencil that the device stores as 32-bit float depth needs VK_EXT_depth_bias_control's force-unorm or float representation");
    if (clippedViewport != nullptr) {
        const auto [low, high] = std::minmax(clippedViewport->minDepth, clippedViewport->maxDepth);
        if (std::isfinite(clippedViewport->minDepth) && std::isfinite(clippedViewport->maxDepth) &&
            low >= std::numeric_limits<float>::min() && high <= 1.0f) {
            const int exponent = std::ilogb(high);
            if (std::ilogb(low) == exponent) {
                const float scaled = std::ldexp(constant, 7 - exponent);
                if (std::isfinite(scaled)) return {scaled, formatUnits};
            }
        }
    }
    return {constant * 256.0f, formatUnits};
}

VkImageView RepeatDepthSurfaceView(const Context& context, const DepthTarget& target, bool depthWritten, bool stencilWritten) {
    if (target.depthPartiallyResident || target.stencilPartiallyResident) return VK_NULL_HANDLE;
    if (target.layers != 1u) return VK_NULL_HANDLE;
    std::lock_guard gpu(GuestMemory::GpuMutex());
    std::lock_guard lock(surfacesMutex());
    auto* surface = drawnDepths.size() == 1u ? drawnDepths.front() : nullptr;
    if (surface == nullptr || target.samples != 1u || surface->retired || surface->syncing || surface->pendingClear != 0u || (depthWritten && surface->shaderClearSettled) || surface->context.device != context.device || !surface->active->load(std::memory_order_acquire) || !sameSurface(surface->target, target)) return VK_NULL_HANDLE;
    surface->written = ++depthWrites;
    if (depthWritten && !mirrorable(target)) surface->depthUnstored = true;
    if (depthWritten && mirrorable(target)) {
        surface->NoteDepthWork();
        if (!surface->AllStale()) {
            const auto planeBytes = surface->MirrorBytes();
            surface->MarkAllStale(planeBytes);
            noteStalePlane(target.address, target.address + planeBytes);
        }
        surface->NoteDrawn(NextRecordOrder());
    }
    if (stencilWritten) surface->MarkStencilStale(true);
    if (stencilWritten && target.stencilAddress != 0u && !surface->StencilMirrorable()) surface->stencilUnstored = true;
    return surface->view;
}

const char* DepthPlanesObligation(VkDevice device, std::uint64_t address, std::uint64_t bytes) {
    std::lock_guard gpu(GuestMemory::GpuMutex());
    std::lock_guard lock(surfacesMutex());
    for (const auto& surface : surfaces()) {
        if (surface->context.device != device || !surface->Overlaps(address, bytes)) continue;
        if (surface->AnyStale()) return "a depth plane to store";
        if (!surface->retired) return "a depth surface to retire";
    }
    return nullptr;
}

const char* DepthTargetObligation(const Context& context, const DepthTarget& target, bool depthWritten) {
    if (target.layers != 1u) return "a layered depth target";
    const bool nativeOwner = RoutesToNativeDepthOwner(target);
    std::lock_guard gpu(GuestMemory::GpuMutex());
    std::lock_guard lock(surfacesMutex());
    DepthSurface* surface = nullptr;
    for (const auto& candidate : surfaces()) {
        if (candidate->active->load(std::memory_order_acquire) && candidate->context.device == context.device && sameSurface(candidate->target, target)) {
            surface = candidate.get();
            break;
        }
    }
    if (surface == nullptr || drawnDepths.size() != 1u || surface != drawnDepths.front()) return "another depth surface";
    if (surface->htileTarget.htileAddress != target.htileAddress || surface->htileTarget.htileStencil != target.htileStencil) return "another HTILE";
    if (surface->pendingClear != 0u) return "a pending depth clear";
    if (depthWritten && surface->shaderClearSettled) return "a shader clear to end for the other surfaces of the HTILE";
    if (depthWritten && mirrorable(target) && !surface->AnyStale()) return "marking a depth write";
    if (target.htileAddress != 0u) {
        const auto& cleared = clearedHtiles();
        if (std::ranges::any_of(cleared, [&](const auto& entry) { return HtileFillCovers(target, entry.first, entry.second); })) return "an HTILE clear to take";
        const auto bytes = static_cast<std::size_t>(DepthHtileBytes(target));
        auto* recorder = RecorderFor(context);
        const VkImageAspectFlags aspects = VK_IMAGE_ASPECT_DEPTH_BIT | (target.htileStencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0u);
        if (recorder != nullptr && recorder->PendingWriteOverlaps(target.htileAddress, bytes)) {
            const auto landed = htileAfterPendingFills(*recorder, target.htileAddress, bytes);
            if (landed.has_value() ? (aspects & HtileFillClears(*landed, target.htileStencil)) != 0u : htileAfterMaskClear(*recorder, target, bytes).has_value()) return "a pending HTILE clear";
        } else if (!nativeOwner) {
            const std::span words(reinterpret_cast<const std::uint32_t*>(target.htileAddress), bytes / 4u);
            VkImageAspectFlags clears = aspects;
            for (const auto word : words) clears &= HtileFillClears(word, target.htileStencil);
            if (clears != 0u) return "an HTILE clear to store back";
        }
    }
    const auto owner = depthOwners().find({context.device, target.address});
    if (owner != depthOwners().end() && owner->second.surface != surface && owner->second.surface->active->load(std::memory_order_acquire) && !owner->second.surface->retired) return "a plane ownership move";
    if (!surface->AnyStale() && surface->MirrorStorage() != nullptr) {
        if (const auto* owed = surface->MirrorStorage()->RefreshObligation()) return owed;
    }
    return nullptr;
}

bool DepthTargetOverlaps(const DepthTarget& target, std::uint64_t address, std::uint64_t bytes) {
    if (bytes == 0u) return false;
    const auto limit = std::numeric_limits<std::uint64_t>::max();
    if (address > limit - bytes || target.firstSlice != 0u || target.lastSlice != 0u) return true;
    const auto dimensionLimit = std::numeric_limits<std::uint32_t>::max() - 1023u;
    if (target.extent.width == 0u || target.extent.height == 0u || target.extent.width > dimensionLimit || target.extent.height > dimensionLimit) return true;
    if (target.samples != 1u && target.samples != 2u && target.samples != 4u && target.samples != 8u) return true;
    if (target.samples != 1u && (target.extent.width > 16384u || target.extent.height > 16384u)) return true;
    if (static_cast<std::uint64_t>(target.extent.width) + 1023u > limit / (static_cast<std::uint64_t>(target.extent.height) + 1023u) / 4u / target.samples) return true;
    const auto overlaps = [&](std::uint64_t begin, std::uint64_t size) {
        return size != 0u && (begin > limit - size || (address < begin + size && begin < address + bytes));
    };
    const auto planeBytes = [&](std::uint32_t bytesPerTexel) { return DepthPlaneBytes(target, bytesPerTexel); };
    const bool d16 = target.format == VK_FORMAT_D16_UNORM || target.format == VK_FORMAT_D16_UNORM_S8_UINT;
    return overlaps(target.address, planeBytes(d16 ? 2u : 4u)) || (target.stencilAddress != 0u && overlaps(target.stencilAddress, planeBytes(1u))) || (target.htileAddress != 0u && overlaps(target.htileAddress, DepthHtileBytes(target)));
}


namespace {

bool resident(std::uint64_t address, std::uint64_t bytes) {
    return GuestMemory::DescribeCommitted(address, static_cast<std::size_t>(bytes)).whole;
}

void endSurfacesUnderReusedHtile(const Context& context, const DepthTarget& target) {
    if (target.htileAddress == 0u) return;
    const auto end = target.htileAddress + DepthHtileBytes(target);
    for (const auto& candidate : surfaces()) {
        const auto& held = candidate->target;
        if (!candidate->active->load(std::memory_order_acquire) || candidate->context.device != context.device || !candidate->htilePartlyFilled || holdsTarget(held, target)) continue;
        if (held.htileAddress >= end || target.htileAddress >= held.htileAddress + DepthHtileBytes(held)) continue;
        static std::atomic<std::uint32_t> reports{0};
        if (reports.fetch_add(1) < 8) std::fprintf(stderr, "[gpu] native multisample depth 0x%llx (%ux%u, %u samples, HTILE 0x%llx) ends: its partly filled HTILE is reused by depth target 0x%llx (%ux%u, %u samples, HTILE 0x%llx)\n", static_cast<unsigned long long>(held.address), held.extent.width, held.extent.height, held.samples, static_cast<unsigned long long>(held.htileAddress), static_cast<unsigned long long>(target.address), target.extent.width, target.extent.height, target.samples, static_cast<unsigned long long>(target.htileAddress));
        {
            std::unique_lock guardLock(depthGuardMutex());
            candidate->active->store(false, std::memory_order_release);
            candidate->hostWritten->store(false, std::memory_order_release);
            const auto removed = std::erase_if(depthGuards(), [&](const auto& range) { return range.active == candidate->active; });
            publishDepthGuards(removed != 0);
        }
        retire(*candidate);
    }
}

void requireNativePlanesFree(const DepthTarget& target) {
    const bool d16 = target.format == VK_FORMAT_D16_UNORM || target.format == VK_FORMAT_D16_UNORM_S8_UINT;
    const auto depthBytes = DepthPlaneBytes(target, d16 ? 2u : 4u);
    const auto stencilBytes = target.stencilAddress == 0u ? 0u : DepthPlaneBytes(target, 1u);
    const auto metadataBytes = target.htileAddress == 0u ? 0u : DepthHtileBytes(target);
    Require(target.address <= std::numeric_limits<std::uint64_t>::max() - depthBytes && target.stencilAddress <= std::numeric_limits<std::uint64_t>::max() - stencilBytes && target.htileAddress <= std::numeric_limits<std::uint64_t>::max() - metadataBytes, "native depth attachment range overflows");
    RequireNoResidentDepthRead_nid_no_patch(target.address, static_cast<std::size_t>(depthBytes), std::nullopt, true, DepthReadCause::Reuse);
    if (stencilBytes != 0u) RequireNoResidentDepthRead_nid_no_patch(target.stencilAddress, static_cast<std::size_t>(stencilBytes), std::nullopt, true, DepthReadCause::Reuse);
    if (metadataBytes != 0u) RequireNoResidentDepthRead_nid_no_patch(target.htileAddress, static_cast<std::size_t>(metadataBytes), std::nullopt, true, DepthReadCause::Reuse);
    std::shared_lock guardLock(depthGuardMutex());
    for (const auto& range : depthGuards()) {
        const bool overlapsRange = (target.address < range.address + range.bytes && range.address < target.address + depthBytes) || (stencilBytes != 0u && target.stencilAddress < range.address + range.bytes && range.address < target.stencilAddress + stencilBytes) || (metadataBytes != 0u && target.htileAddress < range.address + range.bytes && range.address < target.htileAddress + metadataBytes);
        Require(!overlapsRange || !range.active->load(std::memory_order_acquire) || !range.hostEverWritten->load(std::memory_order_acquire), "a native multisample depth attachment over the planes of a host-written owner of another identity is not implemented");
    }
}

void claimTargetPlanes(const DepthTarget& target) {
    const auto planeBytes = [&](std::uint32_t bytesPerTexel) { return DepthPlaneBytes(target, bytesPerTexel); };
    if (target.depthPartiallyResident) Require(resident(target.address, planeBytes(target.format == VK_FORMAT_D16_UNORM || target.format == VK_FORMAT_D16_UNORM_S8_UINT ? 2u : 4u)) && (target.htileAddress == 0u || resident(target.htileAddress, DepthHtileBytes(target))), "partially resident depth (DB_Z_INFO) with pages that are not mapped is unsupported");
    if (target.stencilPartiallyResident) Require(resident(target.stencilAddress, planeBytes(1u)), "partially resident stencil (DB_STENCIL_INFO) with pages that are not mapped is unsupported");
    ClaimMultisampleTargetMemory(target.address, planeBytes(target.format == VK_FORMAT_D16_UNORM || target.format == VK_FORMAT_D16_UNORM_S8_UINT ? 2u : 4u));
    if (target.stencilAddress != 0u) ClaimMultisampleTargetMemory(target.stencilAddress, planeBytes(1u));
    if (target.htileAddress != 0u) ClaimMultisampleTargetMemory(target.htileAddress, DepthHtileBytes(target));
}

bool shaderClearsNoted = false;

bool sharesShaderClear(const DepthSurface& surface, const DepthTarget& bound) {
    if (!shaderClearsNoted || bound.htileAddress == 0u || bound.samples != 1u) return false;
    return std::ranges::any_of(surfaces(), [&](const auto& other) {
        const auto& htile = other->htileTarget;
        return other.get() != &surface && other->shaderCleared && (other->MetadataClears() & VK_IMAGE_ASPECT_DEPTH_BIT) != 0u && other->context.device == surface.context.device && htile.htileAddress == bound.htileAddress && HtileFillCovers(bound, htile.htileAddress, static_cast<std::size_t>(DepthHtileBytes(htile)));
    });
}

void endShaderClears(const DepthSurface& surface, const DepthTarget& bound) {
    if (!shaderClearsNoted || bound.htileAddress == 0u) return;
    shaderClearsNoted = false;
    for (const auto& other : surfaces()) {
        const auto& htile = other->htileTarget;
        if (other.get() != &surface && other->context.device == surface.context.device && htile.htileAddress == bound.htileAddress) {
            if (other->shaderCleared && htile.samples == 1u && HtileFillCovers(htile, bound.htileAddress, static_cast<std::size_t>(DepthHtileBytes(bound)))) other->ForgetClear(other->MetadataClears() & VK_IMAGE_ASPECT_DEPTH_BIT);
            other->shaderCleared = false;
        }
        shaderClearsNoted = shaderClearsNoted || other->shaderCleared;
    }
}

void publishShaderClear(const DepthTarget& bound) {
    auto& covered = clearedHtiles()[bound.htileAddress];
    covered = std::max(covered, static_cast<std::size_t>(DepthHtileBytes(bound)));
    htileFillStates()[bound.htileAddress] = {++htileFillSerial, false};
    publishRegisteredHtileFills();
}

void bindHtile(DepthSurface& surface, const DepthTarget& target) {
    auto& bound = surface.htileTarget;
    if (bound.htileAddress != target.htileAddress) {
        const auto clears = surface.MetadataClears();
        if (surface.shaderCleared && (clears & VK_IMAGE_ASPECT_DEPTH_BIT) != 0u) publishShaderClear(bound);
        surface.ForgetClear(clears);
        surface.shaderClearSettled = false;
    }
    bound = target;
}

bool startsFromMemory(const Context& context, const DepthTarget& target) {
    if (context.detiler == nullptr || !mirrorable(target) || aspectCopyBytes(target.format, VK_IMAGE_ASPECT_DEPTH_BIT) != 2u) return false;
    const auto bytes = static_cast<std::size_t>(DepthPlaneBytes(target, 2u));
    if (MultisampleColorTargetOverlaps(target.address, bytes) || GuestMemory::CommittedRanges(target.address, bytes, true).empty()) return false;
    if (target.htileAddress != 0u) {
        const auto htileBytes = static_cast<std::size_t>(DepthHtileBytes(target));
        const auto* recorder = RecorderFor(context);
        if ((recorder != nullptr && recorder->PendingWriteOverlaps(target.htileAddress, htileBytes)) || !resident(target.htileAddress, htileBytes)) return false;
        std::vector<std::uint32_t> words(htileBytes / sizeof(std::uint32_t));
        GuestMemory::ReadCommittedUnsynced(target.htileAddress, std::as_writable_bytes(std::span(words)));
        if (!std::ranges::all_of(words, [](std::uint32_t word) { return (word & 0xfu) == 0xfu; })) return false;
    }
    return true;
}

void storeResultsOverPlane(const DepthTarget& target) {
    const auto bytes = static_cast<std::size_t>(DepthPlaneBytes(target, 2u));
    static_cast<void>(FlushDepthPlanes(target.address, bytes));
    GuestMemory::FlushGpuWrites(target.address, bytes);
    GuestMemory::CollectWritesUncached(target.address, bytes);
}

void bindSurface(const Context& context, DepthSurface* surface, const DepthTarget& target, bool created, bool cleared, VkImageAspectFlags htileCleared, bool depthWritten, bool stencilTested, bool stencilWritten, std::span<DepthSurface* const> drawing, bool retiled = false) {
    const bool wasRetired = surface->retired;
    if (wasRetired) surfacesSerial.fetch_add(1, std::memory_order_release);
    surface->retired = false;
    const auto owner = depthOwners().find({context.device, target.address});
    const bool inherits = owner != depthOwners().end() && owner->second.surface->active->load(std::memory_order_acquire) && !owner->second.surface->retired;
    const bool joinsHtile = created || surface->htileTarget.htileAddress != target.htileAddress;
    if (target.samples == 1u && !joinsHtile && surface->htileTarget.htileStencil && !target.htileStencil && (surface->MetadataClears() & VK_IMAGE_ASPECT_STENCIL_BIT) != 0u) surface->stencilFill = surface->clearStencil;
    if (cleared && !joinsHtile && !wasRetired && surface->shaderClearSettled) {
        cleared = false;
        if (!depthWritten) publishShaderClear(target);
    }
    surface->clearDepth = target.clearDepth;
    surface->clearStencil = target.clearStencil;
    if (target.samples == 1u) bindHtile(*surface, target);
    cleared = cleared || (joinsHtile && !surface->shaderCleared && sharesShaderClear(*surface, target));
    const bool takesClear = cleared || surface->shaderCleared || (depthWritten && surface->shaderClearSettled) || (htileCleared & VK_IMAGE_ASPECT_DEPTH_BIT) != 0u;
    const auto stencilOwner = stencilOwners().find({context.device, target.stencilAddress});
    const bool stencilRebound = stencilOwner == stencilOwners().end() || stencilOwner->second.surface != surface;
    const auto clearAspects = htileCleared | (cleared ? VK_IMAGE_ASPECT_DEPTH_BIT : 0u);
    const bool stencilResized = stencilRebound && stencilOwner != stencilOwners().end() && (stencilOwner->second.surface->target.extent.width != target.extent.width || stencilOwner->second.surface->target.extent.height != target.extent.height);
    const bool depthSupplied = takePlanes(*surface, created, clearAspects);
    if (takesClear && depthWritten) endShaderClears(*surface, target);
    if (cleared || htileCleared != 0u) surface->expanded = false;
    retiled = retiled && !surface->AnyStale();
    if (created && !inherits && target.htileAddress == 0) surface->TakeStorage();
    if (cleared && (!created || inherits)) {
        if (target.samples != 1u && (!created || !surface->samplingActive)) surface->sampling.Refuse("native multisample depth fast-clear transition is not implemented");
        if (!created) surface->NoteHtileClear(VK_IMAGE_ASPECT_DEPTH_BIT);
    }
    if (!created) surface->NoteHtileClear(htileCleared);
    cleared = cleared || (htileCleared & VK_IMAGE_ASPECT_DEPTH_BIT) != 0u || ((surface->pendingClear & VK_IMAGE_ASPECT_DEPTH_BIT) != 0u && !surface->depthFill.has_value());
    settleUntouchedPages(*surface);
    const bool depthCleared = created && (clearAspects & VK_IMAGE_ASPECT_DEPTH_BIT) != 0;
    const bool unorm16 = aspectCopyBytes(target.format, VK_IMAGE_ASPECT_DEPTH_BIT) == 2u;
    if (created && (retiled || (!depthSupplied && !depthCleared && startsFromMemory(context, target)))) surface->unloadedPlanes |= VK_IMAGE_ASPECT_DEPTH_BIT;
    if (mirrorable(target)) {
        if (unorm16 && (surface->unloadedPlanes & VK_IMAGE_ASPECT_DEPTH_BIT) != 0u) storeResultsOverPlane(target);
        surface->SyncForDraw(mirrorResource(target), depthCleared);
    }
    const bool stencilCleared = created && (htileCleared & VK_IMAGE_ASPECT_STENCIL_BIT) != 0u;
    if (surface->StencilMirrorable()) {
        if (!stencilResized) surface->StoreForeignStencil(stencilCleared);
        surface->SyncStencilForDraw(stencilResource(target));
    }
    surface->TakeStencilStorage(stencilCleared);
    surface->ApplyFastClear();
    if (takesClear) surface->shaderClearSettled = !depthWritten;
    if (stencilTested && surface->samplingActive) surface->RequireStencilProven();
    for (auto* previous : drawnDepths) {
        if (std::find(drawing.begin(), drawing.end(), previous) == drawing.end()) previous->written = ++depthWrites;
    }
    surface->written = ++depthWrites;
    surface->NoteMemory();
    if (mirrorable(target) && surface->scannedEpoch != mirrorEpoch) {
        surface->scannedEpoch = mirrorEpoch;
        const auto plane = stalePlaneRange(*surface);
        for (const auto& other : surfaces()) {
            if (other.get() == surface || other->context.device != context.device || other->written >= surface->written || !mirrorable(other->target)) continue;
            const auto otherPlane = stalePlaneRange(*other);
            if (otherPlane == plane || otherPlane.first >= plane.second || plane.first >= otherPlane.second) continue;
            other->ClearStale(other->StaleUnitsIn(other->MirrorBytes(), plane.first, plane.second));
            other->DropMirror();
        }
    }
    if ((depthWritten || cleared) && !mirrorable(target)) surface->depthUnstored = true;
    if ((depthWritten || cleared) && mirrorable(target)) markDrawn(*surface);
    if (stencilWritten || ((created || stencilRebound) && !surface->stencilStale)) surface->MarkStencilStale(stencilWritten);
    if (stencilWritten && target.stencilAddress != 0u && !surface->StencilMirrorable()) surface->stencilUnstored = true;
}

bool retireOtherTilings(const Context& context, const DepthTarget& target) {
    if (!target.gcnTileMode.has_value() || !mirrorable(target)) return false;
    bool retiled = false;
    for (const auto& candidate : surfaces()) {
        if (!candidate->active->load(std::memory_order_acquire) || candidate->context.device != context.device || candidate->retired || !mirrorable(candidate->target) || !sameStorage(candidate->target, target) || sameSurface(candidate->target, target)) continue;
        retireStoringStale(*candidate);
        retiled = true;
    }
    return retiled;
}

std::vector<DepthSurface*> slicesOfOneImage(const Context& context, std::span<const DepthTarget> slices) {
    std::vector<DepthSurface*> layers;
    for (const auto& slice : slices) {
        const auto found = std::ranges::find_if(surfaces(), [&](const auto& surface) {
            return surface->active->load(std::memory_order_acquire) && !surface->retired && surface->context.device == context.device && sameSurface(surface->target, slice) &&
                (layers.empty() || (surface->owned == layers.front()->owned && surface->layer == layers.front()->layer + layers.size()));
        });
        if (found == surfaces().end()) return {};
        layers.push_back(found->get());
    }
    return layers;
}

VkImageView layeredDepthView(const Context& context, const DepthTarget& target, bool depthWritten, bool stencilTested, bool stencilWritten) {
    Require(target.samples == 1u, "layered rendering into a multisampled depth target is unsupported");
    Require(target.address != 0u, "layered rendering into a depth target without a depth plane is unsupported");
    std::vector<DepthTarget> slices;
    std::vector<VkImageAspectFlags> htileCleared;
    for (std::uint32_t layer = 0; layer < target.layers; ++layer) {
        slices.push_back(layerTarget(target, layer));
        claimTargetPlanes(slices.back());
        htileCleared.push_back(RoutesToNativeDepthOwner(slices.back()) ? VkImageAspectFlags{0} : storeBackClearedHtile(context, slices.back()));
    }
    std::lock_guard gpu(GuestMemory::GpuMutex());
    for (const auto& slice : slices) settlePendingHtileClear(context, slice.address);
    std::unique_lock lock(surfacesMutex());
    const auto cleared = takeClearedHtiles(slices);
    auto& groups = layeredDepths();
    const auto match = [&](bool drawable) {
        return std::find_if(groups.begin(), groups.end(), [&](const auto& group) {
            return group->context.device == context.device && group->target.layers == target.layers && sameSurface(group->target, target) && std::ranges::all_of(group->slices, [&](const DepthSurface* slice) { return slice->active->load(std::memory_order_acquire) && (!drawable || !slice->retired); });
        });
    };
    auto found = match(true);
    const auto requirePlanesFree = [&] {
        lock.unlock();
        for (const auto& slice : slices) requireNativePlanesFree(slice);
        lock.lock();
    };
    if (found == groups.end() && !slicesOfOneImage(context, slices).empty()) {
        requirePlanesFree();
        if (auto shared = slicesOfOneImage(context, slices); !shared.empty()) {
            groups.push_back(std::make_unique<LayeredDepth>(context, target, std::move(shared)));
            found = std::prev(groups.end());
        }
    }
    if (found == groups.end()) found = match(false);
    const bool created = found == groups.end();
    if (created) {
        requirePlanesFree();
        releaseRetired(context);
        std::vector<std::unique_ptr<DepthSurface>> owned;
        std::vector<DepthSurface*> layers;
        for (std::uint32_t layer = 0; layer < target.layers; ++layer) {
            owned.push_back(std::make_unique<DepthSurface>(context, slices[layer], DepthSamplingState{}, target.layers, layer == 0 ? nullptr : owned.front()->owned, layer));
            layers.push_back(owned.back().get());
        }
        auto group = std::make_unique<LayeredDepth>(context, target, std::move(layers));
        surfacesSerial.fetch_add(1, std::memory_order_release);
        for (auto& surface : owned) surfaces().push_back(std::move(surface));
        ++mirrorEpoch;
        groups.push_back(std::move(group));
        found = std::prev(groups.end());
    }
    const auto& group = **found;
    for (std::uint32_t layer = 0; layer < target.layers; ++layer) bindSurface(context, group.slices[layer], slices[layer], created, cleared[layer], htileCleared[layer], depthWritten, stencilTested, stencilWritten, group.slices);
    drawnDepths.assign(group.slices.begin(), group.slices.end());
    return group.view;
}

}

VkExtent2D DepthSurfaceHostExtent(const Context& context, const DepthTarget& target) {
    if (!RenderScaleEnabled() || target.layers != 1u) return target.extent;
    std::lock_guard lock(surfacesMutex());
    const auto* surface = drawnSurface(context, target);
    if (surface != nullptr) return surface->hostExtent;
    return target.extent;
}

bool DepthSurfaceIsScaled(const Context& context, const DepthTarget& target) {
    if (!RenderScaleEnabled() || target.layers != 1u) return false;
    std::lock_guard lock(surfacesMutex());
    const auto* surface = drawnSurface(context, target);
    return surface != nullptr && surface->hostScaled;
}

VkImageView DepthSurfaceView(const Context& context, const DepthTarget& target, bool depthWritten, bool stencilTested) {
    return DepthSurfaceViewWithStencilWriteIntent(context, target, depthWritten, stencilTested, true);
}

VkImageView DepthSurfaceViewWithStencilWriteIntent(const Context& context, const DepthTarget& target, bool depthWritten, bool stencilTested, bool stencilWritten, std::optional<std::uint8_t> overwrittenStencil) {
    if (target.layers != 1u) return layeredDepthView(context, target, depthWritten, stencilTested, stencilWritten);
    claimTargetPlanes(target);
    const bool nativeOwner = RoutesToNativeDepthOwner(target);
    if (nativeOwner) noteHiZNativeBind(context, target);
    auto htileCleared = nativeOwner ? VkImageAspectFlags{0} : storeBackClearedHtile(context, target);
    std::lock_guard gpu(GuestMemory::GpuMutex());
    settlePendingHtileClear(context, target.address);
    std::unique_lock lock(surfacesMutex());
    ClearedHtileUse clearedHtile(lock, target);
    const bool cleared = clearedHtile.Cleared();
    endSurfacesUnderReusedHtile(context, target);
    auto* surface = drawnSurface(context, target);
    if (surface != nullptr && ((overwrittenStencil && surface->PublishedUnderStorage()) || surface->GuestReplacedSincePublication())) {
        std::unique_lock guardLock(depthGuardMutex());
        surface->active->store(false, std::memory_order_release);
        std::erase_if(depthGuards(), [&](const auto& range) { return range.active == surface->active; });
        anyDepthGuard().store(!depthGuards().empty(), std::memory_order_release);
        surface = nullptr;
    }
    if (htileCleared != 0u) {
        for (const auto& candidate : surfaces()) {
            if (candidate.get() == surface || candidate->context.device != context.device || !candidate->replacedHtile || !candidate->retired || !candidate->active->load(std::memory_order_acquire)) continue;
            const auto& other = candidate->htileTarget;
            if (other.htileAddress == target.htileAddress && other.htileStencil == target.htileStencil && DepthHtileBytes(other) == DepthHtileBytes(target)) {
                candidate->replacementClear |= htileCleared;
                if ((htileCleared & VK_IMAGE_ASPECT_DEPTH_BIT) != 0u && mirrorable(other)) candidate->replacementDepthGeneration = GuestMemory::TrackerGeneration();
                if ((htileCleared & VK_IMAGE_ASPECT_STENCIL_BIT) != 0u && candidate->StencilMirrorable()) candidate->replacementStencilGeneration = GuestMemory::TrackerGeneration();
            }
        }
    }
    if (surface != nullptr) {
        auto savedClear = std::exchange(surface->replacementClear, 0u);
        if (surface->htileTarget.htileAddress != target.htileAddress) savedClear = 0u;
        if (!target.htileStencil) savedClear &= ~VK_IMAGE_ASPECT_STENCIL_BIT;
        if ((savedClear & VK_IMAGE_ASPECT_DEPTH_BIT) != 0u && surface->replacementDepthGeneration != 0u &&
            GuestMemory::OverwrittenAllSince_nid_no_patch(surface->target.address, static_cast<std::size_t>(surface->MirrorBytes()), surface->replacementDepthGeneration)) {
            savedClear &= ~VK_IMAGE_ASPECT_DEPTH_BIT;
            surface->ForgetClear(VK_IMAGE_ASPECT_DEPTH_BIT);
        }
        if ((savedClear & VK_IMAGE_ASPECT_STENCIL_BIT) != 0u && surface->replacementStencilGeneration != 0u &&
            GuestMemory::OverwrittenAllSince_nid_no_patch(surface->target.stencilAddress, static_cast<std::size_t>(surface->StencilMirrorBytes()), surface->replacementStencilGeneration)) {
            savedClear &= ~VK_IMAGE_ASPECT_STENCIL_BIT;
            surface->ForgetClear(VK_IMAGE_ASPECT_STENCIL_BIT);
        }
        htileCleared |= savedClear;
        surface->replacedHtile = false;
    }
    const bool created = surface == nullptr;
    if (!created) surface->ProveOverwrite();
    const bool retiled = retireOtherTilings(context, target);
    GuestAllocations::Lease creationLease;
    if (created) {
        const bool d16 = target.format == VK_FORMAT_D16_UNORM || target.format == VK_FORMAT_D16_UNORM_S8_UINT;
        const auto depthBytes = DepthPlaneBytes(target, d16 ? 2u : 4u);
        const auto stencilBytes = target.stencilAddress == 0u ? 0u : DepthPlaneBytes(target, 1u);
        const auto metadataBytes = target.htileAddress == 0u ? 0u : DepthHtileBytes(target);
        Require(target.address <= std::numeric_limits<std::uint64_t>::max() - depthBytes && target.stencilAddress <= std::numeric_limits<std::uint64_t>::max() - stencilBytes && target.htileAddress <= std::numeric_limits<std::uint64_t>::max() - metadataBytes, "native depth attachment range overflows");
        lock.unlock();
        RequireNoResidentDepthRead_nid_no_patch(target.address, static_cast<std::size_t>(depthBytes), std::nullopt, true, DepthReadCause::Attachment);
        if (stencilBytes != 0u) RequireNoResidentDepthRead_nid_no_patch(target.stencilAddress, static_cast<std::size_t>(stencilBytes), std::nullopt, true, DepthReadCause::Attachment);
        if (metadataBytes != 0u) RequireNoResidentDepthRead_nid_no_patch(target.htileAddress, static_cast<std::size_t>(metadataBytes), std::nullopt, true, DepthReadCause::Attachment);
        auto sampling = target.samples == 1u ? DepthSamplingState{} : prepareDepthSampling(context, target);
        if (sampling.unevenPlanes && overwrittenStencil) {
            sampling.overwriteStencil = overwrittenStencil;
            sampling.initialStencil = static_cast<std::uint8_t>(~*overwrittenStencil);
        }
        creationLease = target.samples == 1u || !sampling.refusal.empty() ? GuestAllocations::Lease{} : GuestAllocations::GuestAllocationsAcquireAll_nid_postfix();
        lock.lock();
        releaseRetired(context);
        surfacesSerial.fetch_add(1, std::memory_order_release);
        surfaces().push_back(std::make_unique<DepthSurface>(context, target, std::move(sampling)));
        ++mirrorEpoch;
        auto& fresh = *surfaces().back();
        if (target.samples != 1u && fresh.sampleable && fresh.sampling.refusal.empty()) {
            std::unique_lock guardLock(depthGuardMutex());
            for (const auto& range : fresh.sampling.initial) depthGuards().push_back({context.device, range.address, range.bytes, fresh.active, {{range.address, range.bytes, 0u}}, fresh.hostWritten, fresh.hostEverWritten});
            publishDepthGuards(true);
            InstallResidentImageReadGuard_nid_no_patch();
            fresh.samplingActive = true;
        }
        surface = surfaces().back().get();
    }
    clearedHtile.Consume();
    bindSurface(context, surface, target, created, cleared, htileCleared, depthWritten, stencilTested, stencilWritten, std::span<DepthSurface* const>(&surface, 1), retiled);
    drawnDepths.assign(1, surface);
    return surface->view;
}

SampleOrderTarget DepthSurfaceOrderTarget(const Context& context, const DepthTarget& target) {
    std::lock_guard gpu(GuestMemory::GpuMutex());
    std::unique_lock lock(surfacesMutex());
    for (const auto& candidate : surfaces()) {
        if (!candidate->active->load(std::memory_order_acquire) || candidate->context.device != context.device || !holdsTarget(candidate->target, target)) continue;
        Require(candidate->sampleable, "the multisampled depth surface whose samples are put in the guest's order cannot be sampled");
        return {candidate->image, candidate->view, candidate->hostFormat, candidate->target.extent, target.samples, DepthSampleOrderMethod(context, target), candidate->owned};
    }
    throw std::runtime_error("AGC graphics: the multisampled depth surface whose samples are put in the guest's order is not resident");
}

SampleOrderTarget DepthSurfaceMaskedTarget(const Context& context, const DepthTarget& target) {
    std::lock_guard gpu(GuestMemory::GpuMutex());
    std::unique_lock lock(surfacesMutex());
    for (const auto& candidate : surfaces()) {
        if (!candidate->active->load(std::memory_order_acquire) || candidate->context.device != context.device || !holdsTarget(candidate->target, target)) continue;
        return {candidate->image, candidate->view, candidate->hostFormat, candidate->target.extent, target.samples, DepthSampleOrderMethod(context, target), candidate->owned};
    }
    throw std::runtime_error("AGC graphics: the depth surface whose masked pixels are put back after the draw is not resident");
}

DepthSampleLocations DepthSurfaceSampleLocations(const Context& context, const DepthTarget& target) {
    std::lock_guard gpu(GuestMemory::GpuMutex());
    std::unique_lock lock(surfacesMutex());
    for (const auto& candidate : surfaces()) {
        if (!candidate->active->load(std::memory_order_acquire) || candidate->context.device != context.device || !holdsTarget(candidate->target, target)) continue;
        DepthSampleLocations depth;
        depth.image = candidate->image;
        depth.format = candidate->hostFormat;
        depth.samples = target.samples;
        depth.keep = candidate->owned;
        return depth;
    }
    throw std::runtime_error("AGC graphics: the depth surface drawn at custom sample locations is not resident");
}

SampleOrderTarget DepthSurfaceAnchorSource(const Context& context, const DepthTarget& target, std::optional<RenderedSampleLocations>& rendered) {
    std::lock_guard gpu(GuestMemory::GpuMutex());
    std::unique_lock lock(surfacesMutex());
    auto* surface = drawnSurface(context, target);
    if (surface == nullptr) throw std::runtime_error("AGC graphics: the depth surface expanded for a color-writing draw is not resident");
    Require(surface->target.samples == target.samples && surface->owned != nullptr, "the depth surface expanded for a color-writing draw is not a multisampled surface of its own");
    rendered = surface->rendered;
    return {surface->image, surface->view, surface->hostFormat, surface->target.extent, target.samples, DepthSampleOrderMethod(context, target), surface->owned};
}

namespace {

class AnchorTwin {
public:
    AnchorTwin(const Context& context, VkFormat format, VkExtent2D extent, std::uint32_t samples, VkImageAspectFlags aspects) : context(context), format(format), extent(extent), samples(samples), aspects(aspects) {
        this->context.bufferPool.reset();
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        if (SampleLocationsCompatibleDepth(context, format, samples)) info.flags = VK_IMAGE_CREATE_SAMPLE_LOCATIONS_COMPATIBLE_DEPTH_BIT_EXT;
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = format;
        info.extent = {extent.width, extent.height, 1};
        info.mipLevels = 1;
        info.arrayLayers = 1;
        info.samples = static_cast<VkSampleCountFlagBits>(samples);
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        VkImage image = VK_NULL_HANDLE;
        Check(context.Function<PFN_vkCreateImage>("vkCreateImage")(context.device, &info, nullptr, &image), "vkCreateImage depth expanded for a color-writing draw");
        owned = std::make_shared<OwnedImage>(context, image, VK_NULL_HANDLE);
        owned->Allocate(context, info, "vkAllocateMemory depth expanded for a color-writing draw");
        Check(context.Function<PFN_vkBindImageMemory>("vkBindImageMemory")(context.device, image, owned->allocation.Memory(), owned->allocation.Offset()), "vkBindImageMemory depth expanded for a color-writing draw");
        VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        viewInfo.image = image;
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = format;
        viewInfo.subresourceRange = {aspects, 0, 1, 0, 1};
        Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &viewInfo, nullptr, &view), "vkCreateImageView depth expanded for a color-writing draw");
    }
    ~AnchorTwin() {
        if (view) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, view, nullptr);
    }
    AnchorTwin(const AnchorTwin&) = delete;
    AnchorTwin& operator=(const AnchorTwin&) = delete;

    Context context;
    VkFormat format;
    VkExtent2D extent;
    std::uint32_t samples;
    VkImageAspectFlags aspects;
    std::shared_ptr<OwnedImage> owned;
    VkImageView view = VK_NULL_HANDLE;
};

struct AnchorTwins {
    std::mutex mutex;
    std::vector<std::pair<std::shared_ptr<AnchorTwin>, std::uint64_t>> entries;
    std::uint64_t uses = 0;
};

AnchorTwins& anchorTwins() {
    static AnchorTwins twins;
    return twins;
}

}

SampleOrderTarget DepthSurfaceAnchorTwin(const Context& context, const DepthTarget& target, std::uint32_t samples) {
    const auto format = HostDepthFormat(context, target.format);
    const VkImageAspectFlags aspects = VK_IMAGE_ASPECT_DEPTH_BIT | (target.stencilAddress != 0 ? VK_IMAGE_ASPECT_STENCIL_BIT : 0u);
    const auto method = DepthSampleOrderMethod(context, target);
    auto& twins = anchorTwins();
    std::lock_guard lock(twins.mutex);
    for (auto& [twin, used] : twins.entries) {
        if (twin->context.device != context.device || twin->format != format || twin->extent.width != target.extent.width || twin->extent.height != target.extent.height || twin->samples != samples || twin->aspects != aspects) continue;
        used = ++twins.uses;
        return {twin->owned->image, twin->view, format, twin->extent, samples, method, twin};
    }
    constexpr std::size_t bound = 4;
    while (twins.entries.size() >= bound) {
        twins.entries.erase(std::ranges::min_element(twins.entries, {}, [](const auto& entry) { return entry.second; }));
        surfacesReleased.fetch_add(1, std::memory_order_release);
    }
    auto twin = std::make_shared<AnchorTwin>(context, format, target.extent, samples, aspects);
    twins.entries.emplace_back(twin, ++twins.uses);
    return {twin->owned->image, twin->view, format, twin->extent, samples, method, twin};
}

bool DepthPlanesStale() {
    auto& planes = stalePlanes();
    return planes.begin.load(std::memory_order_acquire) < planes.end.load(std::memory_order_acquire);
}

std::uint64_t NextRecordOrder() {
    static std::atomic<std::uint64_t> order{0};
    return order.fetch_add(1, std::memory_order_relaxed) + 1u;
}

std::uint64_t KeepNewerDepthUnits(std::uint64_t address, std::size_t bytes, std::uint64_t recorded, const std::function<std::uint64_t()>& stamp) {
    const auto end = bytes > std::numeric_limits<std::uint64_t>::max() - address ? std::numeric_limits<std::uint64_t>::max() : address + bytes;
    if (recorded == 0 || bytes == 0 || !overlapsStalePlane(address, end)) return stamp();
    struct Kept {
        DepthSurface* surface;
        std::size_t unit;
        std::uint64_t from;
        std::size_t bytes;
        std::uint64_t since;
    };
    std::vector<Kept> kept;
    {
        std::lock_guard gpu(GuestMemory::GpuMutex());
        std::lock_guard lock(surfacesMutex());
        for (const auto& surface : surfaces()) {
            if (!surface->AnyStale() || surface->retired || !mirrorable(surface->target) || surface->unitBytes == 0 || surface->planeBytes == 0) continue;
            const auto plane = surface->target.address;
            const auto planeBytes = surface->planeBytes;
            if (plane >= end || address >= plane + planeBytes) continue;
            const auto units = surface->StaleUnitsIn(planeBytes, address, end);
            for (std::size_t unit = 0; unit < units.size() && unit < surface->unitDrawn.size() && unit < surface->unitGeneration.size(); ++unit) {
                if (!units[unit] || surface->unitDrawn[unit] <= recorded || surface->unitGeneration[unit] == 0) continue;
                const auto from = plane + unit * surface->unitBytes;
                const auto length = static_cast<std::size_t>(std::min<std::uint64_t>(surface->unitBytes, planeBytes - unit * surface->unitBytes));
                if (GuestMemory::UnchangedSince(from, length, surface->unitGeneration[unit])) kept.push_back({surface.get(), unit, from, length, surface->unitGeneration[unit]});
            }
        }
    }
    const auto generation = stamp();
    if (generation == 0 || kept.empty()) return generation;
    std::lock_guard gpu(GuestMemory::GpuMutex());
    std::lock_guard lock(surfacesMutex());
    for (const auto& entry : kept) {
        if (std::none_of(surfaces().begin(), surfaces().end(), [&](const auto& surface) { return surface.get() == entry.surface; })) continue;
        auto& surface = *entry.surface;
        if (entry.unit >= surface.staleUnits.size() || entry.unit >= surface.unitGeneration.size() || !surface.staleUnits[entry.unit] || surface.unitGeneration[entry.unit] != entry.since) continue;
        if (GuestMemory::UnchangedSinceCollected(entry.from, entry.bytes, entry.since)) surface.unitGeneration[entry.unit] = std::max(entry.since, generation);
    }
    return generation;
}

template <typename Surface>
static bool liveSurface(const Surface& surface) {
    return surface.active->load(std::memory_order_acquire) && !surface.retired;
}

template <typename Surface>
static bool holdsStaleResults(const Surface& surface) {
    return surface.AnyStale() || surface.stencilStale || surface.stencilFill.has_value() || surface.depthFill.has_value();
}

bool DepthSurfacePendingResultsOverlap(std::uint64_t address, std::size_t bytes) {
    const auto end = bytes > std::numeric_limits<std::uint64_t>::max() - address ? std::numeric_limits<std::uint64_t>::max() : address + bytes;
    std::lock_guard lock(surfacesMutex());
    return std::any_of(surfaces().begin(), surfaces().end(), [&](const auto& surface) { return liveSurface(*surface) && ((holdsStaleResults(*surface) && surface->Overlaps(address, bytes)) || surface->ClearPendingIn(address, end)); });
}

template <typename Surface>
static bool flushesResultsIn(const Surface& surface, std::uint64_t begin, std::uint64_t end) {
    if (surface.stencilStale) {
        const auto [stencilBegin, stencilEnd] = staleStencilRange(surface);
        if (stencilBegin < end && begin < stencilEnd) return true;
    }
    if (!surface.AnyStale()) return false;
    const auto plane = surface.target.address;
    const auto planeBytes = surface.MirrorBytes();
    if (plane >= end || begin >= plane + planeBytes) return false;
    return surface.AnyStaleIn(planeBytes, begin, end);
}

void DepthSurfacesPendingResultsOverlap(std::span<DepthResultsQuery> queries) {
    auto& planes = stalePlanes();
    const auto hullBegin = planes.begin.load(std::memory_order_acquire);
    const auto hullEnd = planes.end.load(std::memory_order_acquire);
    std::vector<std::size_t> candidates;
    if (hullBegin < hullEnd) {
        std::lock_guard staleLock(planes.mutex);
        for (std::size_t index = 0; index < queries.size(); ++index) {
            const auto& query = queries[index];
            if (query.over || query.end <= query.begin || query.begin >= hullEnd || hullBegin >= query.end) continue;
            if (std::any_of(planes.ranges.begin(), planes.ranges.end(), [&](const auto& range) { return query.begin < range.second && range.first < query.end; })) candidates.push_back(index);
        }
    }
    std::lock_guard lock(surfacesMutex());
    for (const auto& surface : surfaces()) {
        const bool clearing = liveSurface(*surface) && surface->PendingClearAspects() != 0u;
        const auto check = [&](DepthResultsQuery& query) {
            if (query.over || query.begin >= query.end) return;
            if ((clearing && surface->ClearPendingIn(query.begin, query.end)) || (!surface->ViewsImage(query.sampled) && flushesResultsIn(*surface, query.begin, query.end))) query.over = true;
        };
        if (clearing) {
            for (auto& query : queries) check(query);
        } else if (surface->AnyStale() || surface->stencilStale) {
            for (const auto index : candidates) check(queries[index]);
        }
    }
}

std::uint64_t DepthProducerSerial() {
    return producerSerial().load(std::memory_order_acquire) + surfacesSerial.load(std::memory_order_acquire) + depthGuardGeneration().load(std::memory_order_acquire);
}

bool DepthPlanesStaleOver(std::uint64_t address, std::size_t bytes) {
    const auto end = bytes > std::numeric_limits<std::uint64_t>::max() - address ? std::numeric_limits<std::uint64_t>::max() : address + bytes;
    return bytes != 0u && overlapsStalePlane(address, end);
}

std::uint64_t StalePlanesSerial() {
    return stalePlanes().serial.load(std::memory_order_acquire);
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> FlushDepthPlanes(std::uint64_t address, std::size_t bytes, DepthPlaneScope scope, PublishScope publish) {
    struct FlushingSlot {};
    const bool flushing = HostThreadSlot<bool, FlushingSlot>::Get();
    const auto end = bytes > std::numeric_limits<std::uint64_t>::max() - address ? std::numeric_limits<std::uint64_t>::max() : address + bytes;
    if (flushing || !overlapsStalePlane(address, end)) return {};
    if (scope == DepthPlaneScope::Overlapped) {
        std::lock_guard lock(surfacesMutex());
        const auto staleInRange = [&](const auto& surface) {
            if (surface->syncing) return false;
            if (surface->stencilStale) {
                const auto [stencilBegin, stencilEnd] = staleStencilRange(*surface);
                if (stencilBegin < end && address < stencilEnd) return true;
            }
            return surface->AnyStale() && ((surface->pendingClear & VK_IMAGE_ASPECT_DEPTH_BIT) != 0 || anyUnit(surface->StaleUnitsIn(surface->MirrorBytes(), address, end)));
        };
        if (std::none_of(surfaces().begin(), surfaces().end(), staleInRange)) return {};
    }
    HostThreadSlot<bool, FlushingSlot>::Set(true);
    struct Reset {
        ~Reset() { HostThreadSlot<bool, FlushingSlot>::Set(false); }
    } reset;
    struct Stored {
        DepthSurface* surface;
        std::shared_ptr<StorageTexture> mirror;
        std::vector<bool> units;
        std::uint64_t begin;
        std::uint64_t end;
        bool flushed;
    };
    std::vector<Stored> stored;
    struct StoredStencil {
        DepthSurface* surface;
        std::shared_ptr<StorageTexture> mirror;
        std::uint64_t begin;
        std::uint64_t end;
        bool flushed;
    };
    std::vector<StoredStencil> storedStencils;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
    {
        std::lock_guard gpu(GuestMemory::GpuMutex());
        std::lock_guard lock(surfacesMutex());
        std::vector<std::pair<std::uint64_t, std::uint64_t>> remaining;
        std::vector<UnmappedPlane> marked;
        for (const auto& surface : surfaces()) {
            if (surface->stencilStale && !surface->syncing) {
                const auto [stencilBegin, stencilEnd] = staleStencilRange(*surface);
                if (stencilBegin < end && address < stencilEnd) {
                    const auto stencilBytes = static_cast<std::size_t>(stencilEnd - stencilBegin);
                    if (GuestMemory::CommittedRanges(stencilBegin, stencilBytes).empty() ||
                        unmappedSince(stencilBegin, stencilEnd, surface->stencilMark) ||
                        stencilWrittenSinceBaseline(*surface, stencilBegin, stencilBytes) ||
                        aliasWritten(stencilBegin, stencilBytes, surface->stencilWrittenAt)) {
                        surface->stencilStale = false;
                    } else {
                        auto mirror = surface->StoreStencilPlane(stencilResource(surface->target));
                        ranges.emplace_back(stencilBegin, stencilEnd - stencilBegin);
                        storedStencils.push_back({surface.get(), std::move(mirror), stencilBegin, stencilEnd, false});
                        if (drawn(surface.get())) drawnPlaneStored.store(true, std::memory_order_release);
                    }
                }
            }
            if (surface->stencilStale) {
                remaining.push_back(staleStencilRange(*surface));
                marked.push_back({remaining.back().first, remaining.back().second, surface->stencilMark});
            }
            if (!surface->AnyStale()) continue;
            const auto resource = mirrorResource(surface->target);
            const auto plane = surface->target.address;
            const auto planeBytes = surface->MirrorBytes();
            const bool overlapped = !surface->syncing && plane < end && address < plane + planeBytes;
            if (overlapped && Recorder::InCompletion() && !surface->GuestSnapshotReady()) {
                if (surface->AnyStale()) {
                    remaining.emplace_back(plane, plane + planeBytes);
                    marked.push_back({plane, plane + planeBytes, surface->depthMark});
                }
                continue;
            }
            if (overlapped && (surface->pendingClear & VK_IMAGE_ASPECT_DEPTH_BIT) != 0) surface->MarkAllStale(planeBytes);
            if (overlapped && (scope == DepthPlaneScope::Whole || anyUnit(surface->StaleUnitsIn(planeBytes, address, end)))) {
                const auto removed = unmappedUnits(plane, planeBytes, surface->unitBytes, surface->staleUnits.size(), surface->depthMark);
                const bool uncommitted = GuestMemory::CommittedRanges(plane, static_cast<std::size_t>(planeBytes)).empty();
                if (uncommitted || anyUnit(removed)) {
                    static std::atomic<bool> reported{false};
                    if (!reported.exchange(true)) std::fprintf(stderr, "[gpu] depth plane 0x%llx+0x%llx was unmapped with GPU results pending; they are dropped\n", static_cast<unsigned long long>(plane), static_cast<unsigned long long>(planeBytes));
                    if (uncommitted) surface->ClearStale();
                    else surface->ClearStale(removed);
                    if (!surface->AnyStale()) continue;
                }
                if (const auto aliased = aliasWrittenUnits(plane, planeBytes, surface->unitBytes, surface->staleUnits.size(), surface->depthWrittenAt); anyUnit(aliased)) {
                    surface->ClearStale(aliased);
                    if (!surface->AnyStale()) continue;
                }
                const auto reused = surface->ChangedBackingUnits();
                if (anyUnit(reused)) {
                    static std::atomic<bool> reported{false};
                    if (!reported.exchange(true)) std::fprintf(stderr, "[gpu] depth plane 0x%llx+0x%llx was re-registered with GPU results pending; they are dropped\n", static_cast<unsigned long long>(plane), static_cast<unsigned long long>(planeBytes));
                    surface->ClearStale(reused);
                    if (!surface->AnyStale()) continue;
                }
                GuestMemory::CollectWritesUncached(plane, static_cast<std::size_t>(planeBytes));
                surface->SyncFromMemory(resource, true);
                auto units = scope == DepthPlaneScope::Whole ? surface->staleUnits : surface->StaleUnitsIn(planeBytes, address, end);
                if (anyUnit(units)) {
                    auto mirror = surface->StoreDepthPlane(resource, units);
                    surface->ClearStale(units);
                    const auto hull = surface->UnitHull(units, planeBytes);
                    ranges.emplace_back(hull.first, hull.second - hull.first);
                    stored.push_back({surface.get(), std::move(mirror), std::move(units), hull.first, hull.second, false});
                    if (drawn(surface.get())) drawnPlaneStored.store(true, std::memory_order_release);
                }
            }
            if (surface->AnyStale()) {
                remaining.emplace_back(plane, plane + planeBytes);
                marked.push_back({plane, plane + planeBytes, surface->depthMark});
            }
        }
        auto& planes = stalePlanes();
        std::lock_guard staleLock(planes.mutex);
        planes.ranges = std::move(remaining);
        publishStaleHull(planes);
        pruneUnmappedPlanes(marked);
    }
    for (auto& entry : stored) entry.flushed = storeMirror(*entry.mirror, entry.begin, entry.end, "depth plane store", publish);
    for (auto& entry : storedStencils) entry.flushed = storeMirror(*entry.mirror, entry.begin, entry.end, "stencil plane store", publish);
    const auto generation = GuestMemory::TrackerGeneration();
    std::lock_guard gpu(GuestMemory::GpuMutex());
    std::lock_guard lock(surfacesMutex());
    for (const auto& entry : storedStencils) {
        if (!entry.flushed || std::none_of(surfaces().begin(), surfaces().end(), [&](const auto& candidate) { return candidate.get() == entry.surface; })) continue;
        GuestMemory::CollectWrites(entry.begin, static_cast<std::size_t>(entry.end - entry.begin));
        entry.surface->NoteStencilStored(GuestMemory::TrackerGeneration());
    }
    for (const auto& entry : stored) {
        if (!entry.flushed || std::none_of(surfaces().begin(), surfaces().end(), [&](const auto& candidate) { return candidate.get() == entry.surface; })) continue;
        entry.surface->NoteStored(entry.units, generation);
        entry.surface->NoteMemory();
    }
    return ranges;
}

bool StencilUnwatchLocksGpu(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges) {
    return std::ranges::any_of(ranges, [](const auto& range) { return range.first < range.second && overlapsStalePlane(range.first, range.second); });
}

static std::atomic<void (*)(std::uint64_t address, std::size_t bytes, bool checked)> stencilUnwatchHookForTest{nullptr};

void SetStencilUnwatchHookForTest(void (*hook)(std::uint64_t address, std::size_t bytes, bool checked)) {
    stencilUnwatchHookForTest.store(hook, std::memory_order_release);
}

void SaveStencilBeforeUnwatch(std::uint64_t address, std::size_t bytes) {
    const auto end = address + bytes;
    if (!overlapsStalePlane(address, end)) return;
    RequireGpuLockBeforeImports("the stencil unwatch hook");
    std::lock_guard gpu(GuestMemory::GpuMutex());
    std::lock_guard lock(surfacesMutex());
    for (const auto& surface : surfaces()) {
        if (!surface->stencilStale) continue;
        const auto [stencilBegin, stencilEnd] = staleStencilRange(*surface);
        const auto stencilBytes = static_cast<std::size_t>(stencilEnd - stencilBegin);
        if (stencilBegin >= end || address >= stencilEnd || !GuestMemory::Watched(stencilBegin, stencilBytes)) continue;
        std::vector<std::byte> leaving;
        if (GuestMemory::Accessible(reinterpret_cast<const void*>(stencilBegin), stencilBytes)) {
            leaving.resize(stencilBytes);
            GuestMemory::ReadCommittedUnsynced(stencilBegin, leaving);
        }
        const auto hook = stencilUnwatchHookForTest.load(std::memory_order_acquire);
        if (hook != nullptr) hook(stencilBegin, stencilBytes, false);
        const bool written = stencilWrittenSinceBaseline(*surface, stencilBegin, stencilBytes);
        if (hook != nullptr) hook(stencilBegin, stencilBytes, true);
        if (written) {
            retireStencil(*surface);
            surface->unloadedPlanes |= VK_IMAGE_ASPECT_STENCIL_BIT;
            surface->stencilGeneration = GuestMemory::TrackerGeneration();
        } else if (const auto* recorder = Recorder::Active(); recorder != nullptr && recorder->PendingWriteOverlaps(stencilBegin, stencilBytes)) {
            continue;
        }
        surface->stencilBaseline = std::move(leaving);
    }
}

DepthPlaneStoreStatistics DepthPlaneStoreCounts() {
    const auto& counters = depthPlaneStoreCounters();
    DepthPlaneStoreStatistics statistics;
    statistics.stores = counters.stores.load();
    statistics.units = counters.units.load();
    statistics.bytes = counters.bytes.load();
    return statistics;
}

HostDepthPlanes ReadHostDepthPlanes(const std::function<void(std::uint64_t address, std::span<const std::byte> bytes)>& visit) {
    std::lock_guard gpu(GuestMemory::GpuMutex());
    std::lock_guard lock(surfacesMutex());
    HostDepthPlanes result;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> visited;
    const auto read = [&](DepthSurface& surface, bool stencil, std::uint64_t unitBytes, const std::vector<bool>& units) {
        const auto address = stencil ? surface.target.stencilAddress : surface.target.address;
        const auto extent = surface.target.extent;
        std::vector<std::byte> memory;
        std::vector<std::byte> plane;
        try {
            const auto resource = stencil ? stencilResource(surface.target) : mirrorResource(surface.target);
            const ColorTargetLayout layout(extent.width, extent.height, ColorTileMode::Z64KBX, BytesPerElement(resource.format), resource.pipeBankXor);
            memory.resize(layout.Bytes());
            GuestMemory::ReadCommittedUnsynced(address, memory);
            plane = memory;
            layout.Tile(surface.ReadPlaneTexels(stencil), plane);
        } catch (const std::exception& failure) {
            ++result.left;
            std::fprintf(stderr, "[gpu] %s plane 0x%llx (%ux%u) is not read back: %s\n", stencil ? "stencil" : "depth", static_cast<unsigned long long>(address), extent.width, extent.height, failure.what());
            return;
        }
        const auto end = address + plane.size();
        if (plane == memory && std::ranges::none_of(visited, [&](const auto& range) { return address < range.second && range.first < end; })) return;
        for (std::size_t first = 0; first < units.size(); ++first) {
            if (!units[first]) continue;
            auto last = first + 1u;
            while (last < units.size() && units[last]) ++last;
            const auto begin = static_cast<std::size_t>(std::min<std::uint64_t>(first * unitBytes, plane.size()));
            const auto stop = static_cast<std::size_t>(std::min<std::uint64_t>(last * unitBytes, plane.size()));
            if (begin < stop) visit(address + begin, std::span(plane).subspan(begin, stop - begin));
            first = last;
        }
        visited.emplace_back(address, end);
        ++result.read;
    };
    const auto readDepth = [&](DepthSurface& surface) {
        const auto& target = surface.target;
        if (target.gcnTileMode.has_value()) {
            ++result.left;
            return;
        }
        const auto resource = mirrorResource(target);
        const auto bytes = static_cast<std::size_t>(surface.MirrorBytes());
        std::uint64_t generation = 0;
        GuestMemory::CollectWritesUncached(target.address, bytes);
        const auto written = surface.WrittenUnits(resource, generation);
        auto units = storableUnits(surface, written);
        keepCommitted(target.address, bytes, surface.unitBytes, units);
        if (anyUnit(units)) read(surface, false, surface.unitBytes, units);
    };
    const auto readStencil = [&](DepthSurface& surface) {
        const auto [begin, end] = staleStencilRange(surface);
        const auto bytes = static_cast<std::size_t>(end - begin);
        if (GuestMemory::Watched(begin, bytes) && GuestMemory::CollectWritesUncached(begin, bytes) == 0u) {
            ++result.left;
            return;
        }
        std::vector<bool> units{!unmappedSince(begin, end, surface.stencilMark) && !stencilWrittenSinceBaseline(surface, begin, bytes) && !aliasWritten(begin, bytes, surface.stencilWrittenAt)};
        keepCommitted(begin, bytes, bytes, units);
        if (anyUnit(units)) read(surface, true, bytes, units);
    };
    std::vector<DepthSurface*> newestLast;
    for (const auto& surface : surfaces()) {
        if (surface->active->load(std::memory_order_acquire) && !surface->retired && !surface->syncing) newestLast.push_back(surface.get());
    }
    std::ranges::sort(newestLast, {}, &DepthSurface::written);
    for (auto* const surface : newestLast) {
        if (surface->target.samples != 1u) {
            if (surface->hostWritten->load(std::memory_order_acquire)) ++result.left;
            if (surface->stencilUnstored) ++result.left;
            continue;
        }
        if (surface->AnyStale()) {
            readDepth(*surface);
        } else if (surface->depthUnstored) {
            ++result.left;
        }
        if (surface->stencilStale) {
            readStencil(*surface);
        } else if (surface->stencilUnstored) {
            ++result.left;
        }
    }
    return result;
}

std::uint64_t HtileDepthClearAddress(std::span<const std::uint32_t> code, std::span<const std::uint32_t> userData, const std::array<std::uint32_t, 3>& numThreads) {
    static constexpr std::array<std::uint32_t, 17> htileMaskKernel{0xd7460000u, 0x04010c06u, 0x34000084u, 0xdc388000u, 0x04020000u, 0xbf8c3f70u, 0xd7710008u, 0x00120805u, 0xd7710009u, 0x00120a05u, 0xd771000au, 0x00120c05u, 0xd771000bu, 0x00120e05u, 0xdc788000u, 0x00020800u, 0xbf810000u};
    if (userData.size() < 6 || numThreads[0] != 64 || numThreads[1] != 1 || numThreads[2] != 1) return 0;
    if (code.size() < htileMaskKernel.size() || !std::equal(htileMaskKernel.begin(), htileMaskKernel.end(), code.begin())) return 0;
    if ((userData[5] & 0xfu) != 0 || (userData[4] & 0xfu) != 0) return 0;
    return userData[2] | (static_cast<std::uint64_t>(userData[3]) << 32u);
}

std::optional<HtileMaskClear> MatchHtileBufferMaskClear(std::span<const std::uint32_t> code, std::span<const std::uint32_t> userData, const ShaderRecompiler::ShaderComputeStageInfo& compute, std::span<const std::uint32_t> packet, std::uint64_t indirectArguments) {
    static constexpr std::array<std::uint32_t, 16> kernel{0xd7460004u, 0x04010c0cu, 0xe00c2000u, 0x80000004u, 0xbf8c3f70u, 0xd7710000u, 0x00120008u, 0xd7710001u, 0x00160209u, 0xd7710002u, 0x001a040au, 0xd7710003u, 0x001e060bu, 0xe01c2000u, 0x80000004u, 0xbf810000u};
    if (userData.size() != 12u || packet.size() < 5u || indirectArguments != 0u) return std::nullopt;
    if (code.size() < kernel.size() || !std::equal(kernel.begin(), kernel.end(), code.begin())) return std::nullopt;
    if (compute.numThreads != std::array<std::uint32_t, 3>{64u, 1u, 1u} || !compute.groupIdEnable[0] || compute.threadIdComponentCount == 0u || compute.threadIdComponentCount > 3u) return std::nullopt;
    if (packet[1] == 0u || packet[2] != 1u || packet[3] != 1u || (packet[4] & 0x3u) != 0x1u) return std::nullopt;
    for (std::size_t word = 1; word < 4; ++word) {
        if (userData[4 + word] != userData[4] || userData[8 + word] != userData[8]) return std::nullopt;
    }
    if ((userData[8] & 0xfu) != 0u || (userData[4] & 0xfu) != 0u) return std::nullopt;
    const auto stride = (userData[1] >> 16u) & 0x3fffu;
    const bool swizzled = ((userData[1] >> 31u) & 1u) != 0u;
    const bool addTid = ((userData[3] >> 23u) & 1u) != 0u;
    const auto type = userData[3] >> 30u;
    const auto format = (userData[3] >> 12u) & 0x7fu;
    const auto selects = userData[3] & 0xfffu;
    if (stride != 16u || swizzled || addTid || type != 0u || format != 75u || selects != 0xfacu) return std::nullopt;
    const auto address = userData[0] | (static_cast<std::uint64_t>(userData[1] & 0xffffu) << 32u);
    const std::uint64_t threads = (packet[4] & 0x20u) != 0u ? packet[1] : static_cast<std::uint64_t>(packet[1]) * 64u;
    const auto records = std::min<std::uint64_t>(threads, userData[2]);
    if (address == 0u || (address & 15u) != 0u || records == 0u || records > 0x400000u) return std::nullopt;
    return HtileMaskClear{address, static_cast<std::size_t>(records * 16u), userData[8], userData[4]};
}

namespace {

enum class HiZValue : std::uint8_t { Unknown, Constant, UserData, GroupId, ThreadId, Index, Loaded, LowBits, Inserted, Cleared, Patched, Changed, AllLanes };

struct HiZSymbol {
    HiZValue kind = HiZValue::Unknown;
    std::uint32_t value = 0;
    std::uint32_t form = 0;
    bool operator==(const HiZSymbol&) const = default;
};

std::optional<bool> htileHiZPatchForm(std::span<const std::uint32_t> code, std::size_t userWords, std::uint32_t groupWidth, bool wave64) {
    constexpr std::uint32_t Whole = 1u;
    constexpr std::uint32_t KeepLow12 = 2u;
    constexpr std::size_t MaxWords = 96u;
    constexpr std::uint32_t ValueWord = 4u;
    std::array<HiZSymbol, 128> scalars{};
    std::array<HiZSymbol, 64> vectors{};
    HiZSymbol vcc{};
    HiZSymbol exec{HiZValue::AllLanes};
    for (std::uint32_t index = 0; index < userWords && index < scalars.size(); ++index) scalars[index] = {HiZValue::UserData, index};
    if (userWords < scalars.size()) scalars[userWords] = {HiZValue::GroupId};
    vectors[0] = {HiZValue::ThreadId};
    bool loaded = false;
    bool stored = false;
    std::optional<std::uint32_t> skipTarget;
    HiZSymbol skipExec{};
    std::optional<std::uint32_t> storedForm;
    const auto plain = [](const ShaderRecompiler::RdnaOperand& operand) {
        return operand.sdwaSel == 6u && !operand.sdwaSext && !operand.negate && !operand.absolute && !operand.opSel && !operand.dpp && !operand.dpp8 && operand.omod == 0u;
    };
    const auto read = [&](const ShaderRecompiler::RdnaOperand& operand) -> HiZSymbol {
        using Kind = ShaderRecompiler::RdnaOperandKind;
        switch (operand.kind) {
        case Kind::ScalarRegister: return operand.reg < scalars.size() ? scalars[operand.reg] : HiZSymbol{};
        case Kind::VectorRegister: return operand.reg < vectors.size() ? vectors[operand.reg] : HiZSymbol{};
        case Kind::VccLo: return vcc;
        case Kind::ExecLo: return exec;
        case Kind::IntegerInlineConstant:
        case Kind::LiteralConstant: return {HiZValue::Constant, operand.value};
        default: return {};
        }
    };
    const auto write = [&](const ShaderRecompiler::RdnaOperand& operand, HiZSymbol value, bool pair) {
        using Kind = ShaderRecompiler::RdnaOperandKind;
        switch (operand.kind) {
        case Kind::ScalarRegister:
            if (operand.reg >= scalars.size()) return false;
            scalars[operand.reg] = value;
            if (pair && operand.reg + 1u < scalars.size()) scalars[operand.reg + 1u] = {};
            return true;
        case Kind::VectorRegister:
            if (operand.reg >= vectors.size()) return false;
            vectors[operand.reg] = value;
            return true;
        case Kind::VccLo: vcc = value; return true;
        case Kind::ExecLo: exec = value; return true;
        default: return false;
        }
    };
    const auto writeMask = [&](const ShaderRecompiler::RdnaOperand& operand, HiZSymbol value) {
        if (wave64 && operand.kind == ShaderRecompiler::RdnaOperandKind::ScalarRegister && (operand.reg & 1u) != 0u) return false;
        return write(operand, value, wave64);
    };
    const auto either = [](HiZSymbol a, HiZSymbol b, auto&& test) { return test(a, b) ? std::optional{std::pair{a, b}} : test(b, a) ? std::optional{std::pair{b, a}} : std::nullopt; };
    std::uint32_t word = 0;
    try {
        while (word < code.size() && word < MaxWords) {
            const auto instruction = ShaderRecompiler::DecodeRdnaInstruction(word * 4u, code, word);
            if (instruction.wordCount == 0u) return std::nullopt;
            const auto pc = word * 4u;
            word += instruction.wordCount;
            using Op = ShaderRecompiler::RdnaOpcode;
            const auto count = instruction.sourceCount;
            if (instruction.clampResult || !plain(instruction.destination) || (count > 0u && !plain(instruction.source0)) || (count > 1u && !plain(instruction.source1)) || (count > 2u && !plain(instruction.source2))) return std::nullopt;
            if (stored && instruction.op != Op::SEndpgm) return std::nullopt;
            switch (instruction.op) {
            case Op::SInstPrefetch:
            case Op::SWaitcnt:
            case Op::SNop:
                break;
            case Op::SEndpgm:
                if (!stored || (skipTarget && (*skipTarget != pc || (skipExec.kind != HiZValue::AllLanes && skipExec != HiZSymbol{HiZValue::Changed, 0xfu, *storedForm})))) return std::nullopt;
                return *storedForm == Whole ? std::optional{false} : std::optional{true};
            case Op::SCbranchExecz:
                if (skipTarget) return std::nullopt;
                skipTarget = instruction.branchTarget;
                skipExec = exec;
                break;
            case Op::VLshlAddU32: {
                if (count != 3u || exec.kind != HiZValue::AllLanes || read(instruction.source0).kind != HiZValue::GroupId || read(instruction.source1) != HiZSymbol{HiZValue::Constant, static_cast<std::uint32_t>(std::countr_zero(groupWidth))} || read(instruction.source2).kind != HiZValue::ThreadId) return std::nullopt;
                if (!write(instruction.destination, {HiZValue::Index}, false)) return std::nullopt;
                break;
            }
            case Op::BufferLoadDwordx4:
            case Op::BufferStoreDwordx4: {
                if (!instruction.idxen || instruction.offen || instruction.lds || (instruction.rawWords[1] & (1u << 23u)) != 0u || instruction.memoryOffset != 0u || instruction.dataDwordCount != 4u) return std::nullopt;
                if (read(instruction.source0).kind != HiZValue::Index || read(instruction.source2) != HiZSymbol{HiZValue::Constant, 0u}) return std::nullopt;
                if (instruction.source1.kind != ShaderRecompiler::RdnaOperandKind::ScalarRegister || instruction.source1.reg != 0u) return std::nullopt;
                for (std::uint32_t part = 0; part < 4u; ++part) {
                    if (scalars[part] != HiZSymbol{HiZValue::UserData, part}) return std::nullopt;
                }
                if (instruction.destination.kind != ShaderRecompiler::RdnaOperandKind::VectorRegister || instruction.destination.reg + 4u > vectors.size()) return std::nullopt;
                const auto data = instruction.destination.reg;
                if (instruction.op == Op::BufferLoadDwordx4) {
                    if (loaded || exec.kind != HiZValue::AllLanes) return std::nullopt;
                    loaded = true;
                    for (std::uint32_t part = 0; part < 4u; ++part) vectors[data + part] = {HiZValue::Loaded, part};
                    break;
                }
                if (!loaded) return std::nullopt;
                const auto form = vectors[data].form;
                for (std::uint32_t part = 0; part < 4u; ++part) {
                    if (vectors[data + part] != HiZSymbol{HiZValue::Patched, part, form}) return std::nullopt;
                }
                if (exec.kind != HiZValue::AllLanes && exec != HiZSymbol{HiZValue::Changed, 0xfu, form}) return std::nullopt;
                stored = true;
                storedForm = form;
                break;
            }
            case Op::VAndB32: {
                const auto pair = either(read(instruction.source0), read(instruction.source1), [](HiZSymbol a, HiZSymbol b) { return a == HiZSymbol{HiZValue::Constant, 15u} && b.kind == HiZValue::Loaded; });
                if (count != 2u || !pair || exec.kind != HiZValue::AllLanes || !write(instruction.destination, {HiZValue::LowBits, pair->second.value}, false)) return std::nullopt;
                break;
            }
            case Op::VBfiB32: {
                const auto source = read(instruction.source1);
                if (count != 3u || exec.kind != HiZValue::AllLanes || read(instruction.source0) != HiZSymbol{HiZValue::Constant, 0xfffu} || source.kind != HiZValue::Loaded || read(instruction.source2) != HiZSymbol{HiZValue::UserData, ValueWord}) return std::nullopt;
                if (!write(instruction.destination, {HiZValue::Inserted, source.value}, false)) return std::nullopt;
                break;
            }
            case Op::VMovB32: {
                if (count != 1u || exec.kind != HiZValue::AllLanes || !write(instruction.destination, read(instruction.source0), false)) return std::nullopt;
                break;
            }
            case Op::VCmpEqU32: {
                const auto pair = either(read(instruction.source0), read(instruction.source1), [](HiZSymbol a, HiZSymbol b) { return a == HiZSymbol{HiZValue::Constant, 0u} && b.kind == HiZValue::LowBits; });
                if (count != 2u || !pair || exec.kind != HiZValue::AllLanes || !writeMask(instruction.destination, {HiZValue::Cleared, pair->second.value})) return std::nullopt;
                break;
            }
            case Op::VCmpNeU32: {
                const auto pair = either(read(instruction.source0), read(instruction.source1), [](HiZSymbol a, HiZSymbol b) { return a.kind == HiZValue::Patched && b == HiZSymbol{HiZValue::Loaded, a.value}; });
                if (count != 2u || !pair || exec.kind != HiZValue::AllLanes || !writeMask(instruction.destination, {HiZValue::Changed, 1u << pair->first.value, pair->first.form})) return std::nullopt;
                break;
            }
            case Op::VCndmaskB32: {
                const auto kept = read(instruction.source0);
                const auto chosen = read(instruction.source1);
                const auto lanes = count > 2u ? read(instruction.source2) : vcc;
                if (count < 2u || exec.kind != HiZValue::AllLanes || kept.kind != HiZValue::Loaded || lanes != HiZSymbol{HiZValue::Cleared, kept.value}) return std::nullopt;
                std::uint32_t form = 0;
                if (chosen == HiZSymbol{HiZValue::UserData, ValueWord}) form = Whole;
                else if (chosen == HiZSymbol{HiZValue::Inserted, kept.value}) form = KeepLow12;
                if (form == 0u || !write(instruction.destination, {HiZValue::Patched, kept.value, form}, false)) return std::nullopt;
                break;
            }
            case Op::SOrB32:
            case Op::SOrB64: {
                const auto a = read(instruction.source0);
                const auto b = read(instruction.source1);
                if (a.kind != HiZValue::Changed || b.kind != HiZValue::Changed || a.form != b.form || (wave64 && instruction.op == Op::SOrB32)) return std::nullopt;
                if (!write(instruction.destination, {HiZValue::Changed, a.value | b.value, a.form}, instruction.op == Op::SOrB64)) return std::nullopt;
                break;
            }
            case Op::SMovB32:
            case Op::SMovB64: {
                if (instruction.destination.kind != ShaderRecompiler::RdnaOperandKind::ExecLo || read(instruction.source0).kind != HiZValue::Changed || exec.kind != HiZValue::AllLanes) return std::nullopt;
                exec = read(instruction.source0);
                break;
            }
            case Op::SAndSaveexecB32:
            case Op::SAndSaveexecB64: {
                const auto lanes = read(instruction.source0);
                if (lanes.kind != HiZValue::Changed || exec.kind != HiZValue::AllLanes || !write(instruction.destination, exec, instruction.op == Op::SAndSaveexecB64)) return std::nullopt;
                exec = lanes;
                break;
            }
            default:
                return std::nullopt;
            }
        }
    } catch (const std::exception&) {
        return std::nullopt;
    }
    return std::nullopt;
}

}

std::optional<HtileClearedHiZPatch> MatchHtileClearedHiZPatch(std::span<const std::uint32_t> code, std::span<const std::uint32_t> userData, const ShaderRecompiler::ShaderComputeStageInfo& compute, std::span<const std::uint32_t> packet, std::uint64_t indirectArguments) {
    if (userData.size() != 5u || packet.size() < 5u || indirectArguments != 0u) return std::nullopt;
    if (compute.numThreads != std::array<std::uint32_t, 3>{32u, 1u, 1u} || !compute.groupIdEnable[0] || compute.threadIdComponentCount == 0u || compute.threadIdComponentCount > 3u) return std::nullopt;
    if (packet[1] == 0u || packet[2] != 1u || packet[3] != 1u || (packet[4] & 0x3u) != 0x1u) return std::nullopt;
    const auto stride = (userData[1] >> 16u) & 0x3fffu;
    const bool swizzled = ((userData[1] >> 31u) & 1u) != 0u;
    const bool addTid = ((userData[3] >> 23u) & 1u) != 0u;
    const auto outOfBounds = (userData[3] >> 28u) & 3u;
    const auto type = userData[3] >> 30u;
    if (stride != 16u || swizzled || addTid || type != 0u || outOfBounds > 1u) return std::nullopt;
    const auto address = userData[0] | (static_cast<std::uint64_t>(userData[1] & 0xffffu) << 32u);
    const std::uint64_t threads = (packet[4] & 0x20u) != 0u ? packet[1] : static_cast<std::uint64_t>(packet[1]) * 32u;
    const auto records = std::min<std::uint64_t>(threads, userData[2]);
    if (address == 0u || (address & 3u) != 0u || records == 0u || records > 0x400000u) return std::nullopt;
    const auto keepLow12 = htileHiZPatchForm(code, userData.size(), compute.numThreads[0], (packet[4] & 0x8000u) == 0u);
    if (!keepLow12) return std::nullopt;
    auto& counters = hiZPatchCounters();
    counters.matched.fetch_add(1u, std::memory_order_relaxed);
    if (!*keepLow12) counters.wholeWord.fetch_add(1u, std::memory_order_relaxed);
    return HtileClearedHiZPatch{address, static_cast<std::size_t>(records * 16u), userData[4], *keepLow12};
}

bool SkipNoOpHtileHiZPatch(const HtileClearedHiZPatch& patch) {
    if (patch.bytes == 0u) return false;
    std::lock_guard gpu(GuestMemory::GpuMutex());
    std::lock_guard lock(surfacesMutex());
    const auto owner = std::find_if(surfaces().begin(), surfaces().end(), [&](const auto& surface) {
        return surface->active->load(std::memory_order_acquire) && surface->samplingActive && surface->target.htileAddress == patch.address && surface->sampling.initial.size() > 1u && patch.bytes >= surface->sampling.initial[1].bytes;
    });
    if (owner == surfaces().end() || (*owner)->clearPending || (*owner)->pendingClear != 0u || !(*owner)->sampling.refusal.empty()) return false;
    if (!GuestMemory::Accessible(reinterpret_cast<const void*>(patch.address), patch.bytes)) return false;
    if (auto* recorder = RecorderFor((*owner)->context); recorder != nullptr && recorder->PendingWriteOverlaps(patch.address, patch.bytes)) recorder->SyncThrough(patch.address, patch.bytes);
    const auto replaced = patch.keepLow12 ? ~0xfffu : ~0u;
    const auto bounds = patch.value & replaced;
    const auto* words = reinterpret_cast<const std::uint32_t*>(patch.address);
    for (std::size_t index = 0u; index < patch.bytes / sizeof(std::uint32_t); ++index) {
        if ((words[index] & 15u) == 0u && (words[index] & replaced) != bounds) return false;
    }
    hiZPatchCounters().skipped.fetch_add(1u, std::memory_order_relaxed);
    reportHiZPatches();
    return true;
}

namespace {

template<class Patched>
std::optional<HtileMaskClear> htileHiZPatchOverCurrent(const Recorder& recorder, const HtileClearedHiZPatch& patch, const Patched& patched) {
    if (overlapsDepthGuard(patch.address, patch.bytes) || !GuestMemory::Accessible(reinterpret_cast<const void*>(patch.address), patch.bytes)) return std::nullopt;
    std::vector<std::uint32_t> words(patch.bytes / 4u);
    try {
        GuestMemory::Read(patch.address, std::as_writable_bytes(std::span(words)), 4);
    } catch (const std::runtime_error&) {
        return std::nullopt;
    }
    if (recorder.PendingWriteOverlaps(patch.address, patch.bytes)) return std::nullopt;
    HtileMaskClear after{patch.address, patch.bytes, 0u, ~0u};
    std::uint32_t any = 0u;
    for (std::size_t index = 0; index < words.size(); ++index) {
        const auto word = patched(words[index]);
        after.value &= word;
        any |= word;
        if (after.depthKept == 0u && (word & 0xfu) != 0u) after.depthKept = patch.address + index * 4u;
        if (after.stencilKept == 0u && ((word >> 8u) & 0x3u) != 0u) after.stencilKept = patch.address + index * 4u;
    }
    after.mask = after.value ^ any;
    after.fromCurrent = true;
    return after;
}

}

std::optional<HtileMaskClear> HtileHiZPatchAfter(const Context& context, const HtileClearedHiZPatch& patch) {
    auto& counters = hiZPatchCounters();
    noteHiZPatchRange(patch);
    if (RuntimeSwitches::Set(RuntimeSwitch::NoHtileHiZAfterState)) {
        counters.switchedOff.fetch_add(1u, std::memory_order_relaxed);
        reportHiZPatches();
        return std::nullopt;
    }
    std::optional<HtileMaskClear> after;
    auto* recorder = RecorderFor(context);
    if (recorder == nullptr || patch.bytes == 0u || patch.address % 4u != 0u || patch.bytes % 4u != 0u) {
        counters.unknown.fetch_add(1u, std::memory_order_relaxed);
        reportHiZPatches();
        return std::nullopt;
    }
    {
        std::lock_guard gpu(GuestMemory::GpuMutex());
        const auto note = recorder->NewestWriteNote(patch.address, patch.bytes);
        const auto patched = [&](std::uint32_t word) { return (word & 15u) != 0u ? word : patch.keepLow12 ? (word & 0xfffu) | (patch.value & ~0xfffu) : patch.value; };
        if (note == 0u || !recorder->PendingWriteOverlaps(patch.address, patch.bytes)) {
            after = htileHiZPatchOverCurrent(*recorder, patch, patched);
            if (after.has_value()) counters.fromCurrent.fetch_add(1u, std::memory_order_relaxed);
            else counters.noPending.fetch_add(1u, std::memory_order_relaxed);
        } else if (recorder->FinishedWriteOverlaps(patch.address, patch.bytes)) {
            counters.finishedWrite.fetch_add(1u, std::memory_order_relaxed);
        } else if (const auto landed = !overlapsDepthGuard(patch.address, patch.bytes) && GuestMemory::Accessible(reinterpret_cast<const void*>(patch.address), patch.bytes) ? htileAfterPendingFills(*recorder, patch.address, patch.bytes) : std::nullopt) {
            counters.fromFill.fetch_add(1u, std::memory_order_relaxed);
            after = HtileMaskClear{patch.address, patch.bytes, 0u, patched(*landed)};
        } else if (const auto mask = registeredMaskClear(*recorder, patch.address, patch.bytes); mask.has_value() && ((mask->mask | mask->value) & 15u) == 0u) {
            counters.fromMask.fetch_add(1u, std::memory_order_relaxed);
            after = patch.keepLow12 ? HtileMaskClear{patch.address, patch.bytes, mask->mask & 0xfffu, (mask->value & 0xfffu) | (patch.value & ~0xfffu)} : HtileMaskClear{patch.address, patch.bytes, 0u, patch.value};
        } else if (mask.has_value() && (mask->value & 15u) != 0u) {
            counters.fromMask.fetch_add(1u, std::memory_order_relaxed);
            after = HtileMaskClear{patch.address, patch.bytes, mask->mask, mask->value};
        } else {
            counters.unknown.fetch_add(1u, std::memory_order_relaxed);
        }
        if (after.has_value()) {
            after->afterNote = note;
            after->recorderId = recorder->Id();
            after->fromHiZPatch = true;
        }
    }
    reportHiZPatches();
    return after;
}

HtileHiZPatchStatistics HtileHiZPatchCounts() {
    const auto& counters = hiZPatchCounters();
    HtileHiZPatchStatistics statistics;
    statistics.matched = counters.matched.load();
    statistics.wholeWord = counters.wholeWord.load();
    statistics.skipped = counters.skipped.load();
    statistics.fromFill = counters.fromFill.load();
    statistics.fromMask = counters.fromMask.load();
    statistics.fromCurrent = counters.fromCurrent.load();
    statistics.noPending = counters.noPending.load();
    statistics.unknown = counters.unknown.load();
    statistics.finishedWrite = counters.finishedWrite.load();
    statistics.registered = counters.registered.load();
    statistics.taken = counters.taken.load();
    statistics.kept = counters.kept.load();
    statistics.switchedOff = counters.switchedOff.load();
    statistics.bindNone = counters.bindNone.load();
    statistics.bindUncovered = counters.bindUncovered.load();
    statistics.bindNewer = counters.bindNewer.load();
    statistics.bindUnexpressed = counters.bindUnexpressed.load();
    statistics.bindStoreRefused = counters.bindStoreRefused.load();
    statistics.bindSwitchedOff = counters.bindSwitchedOff.load();
    statistics.bindSettled = counters.bindSettled.load();
    statistics.bindNative = counters.bindNative.load();
    return statistics;
}

std::optional<MemoryValueFill> MatchMemoryValueFill(std::span<const std::uint32_t> code, std::span<const std::uint32_t> userData, const std::array<std::uint32_t, 3>& numThreads, const std::array<std::uint32_t, 3>& groups) {
    static constexpr std::array<std::uint32_t, 9> kernel{0xd7460000u, 0x04010c08u, 0xf4201a82u, 0xfa000000u, 0xbf8cc07fu, 0x7e02026au, 0xe0102000u, 0x80000100u, 0xbf810000u};
    if (userData.size() < 8 || numThreads != std::array<std::uint32_t, 3>{64u, 1u, 1u} || groups[1] != 1u || groups[2] != 1u) return std::nullopt;
    if (code.size() < kernel.size() || !std::equal(kernel.begin(), kernel.end(), code.begin())) return std::nullopt;
    const auto stride = (userData[1] >> 16u) & 0x3fffu;
    const bool swizzled = ((userData[1] >> 31u) & 1u) != 0;
    const bool addTid = ((userData[3] >> 23u) & 1u) != 0;
    const auto type = userData[3] >> 30u;
    const auto format = (userData[3] >> 12u) & 0x7fu;
    const auto valueStride = (userData[5] >> 16u) & 0x3fffu;
    const auto valueBytes = valueStride == 0 ? static_cast<std::uint64_t>(userData[6]) : static_cast<std::uint64_t>(userData[6]) * valueStride;
    if (type != 0 || stride != 4 || swizzled || addTid || format < 20u || format > 22u || valueBytes < 4u) return std::nullopt;
    const auto dwords = std::min<std::uint64_t>(static_cast<std::uint64_t>(groups[0]) * 64u, userData[2]);
    const auto address = userData[0] | (static_cast<std::uint64_t>(userData[1] & 0xffffu) << 32u);
    const auto valueAddress = userData[4] | (static_cast<std::uint64_t>(userData[5] & 0xffffu) << 32u);
    if (dwords == 0 || valueAddress == 0 || (valueAddress & 3u) != 0) return std::nullopt;
    return MemoryValueFill{address, static_cast<std::size_t>(dwords * 4u), valueAddress};
}

void NoteMemoryValueFill(const MemoryValueFill& fill) {
    std::uint32_t value = 0;
    GuestMemory::Read(fill.valueAddress, std::as_writable_bytes(std::span(&value, 1)), 4);
    NoteDepthMetadataFill(fill.address, fill.bytes, value);
}

std::optional<StorageImageClear> MatchStorageImageClear(std::span<const std::uint32_t> code, std::span<const std::uint32_t> userData, const ShaderRecompiler::ShaderComputeStageInfo& compute, const std::array<std::uint32_t, 3>& groups) {
    static constexpr std::array<std::uint32_t, 15> kernel{0xd7460004u, 0x0401060cu, 0xf4280204u, 0xfa000000u, 0xd7460005u, 0x0405060du, 0x7e0c020eu, 0xbf8cc07fu, 0x7e000208u, 0x7e020209u, 0x7e04020au, 0x7e06020bu, 0xf0200f28u, 0x00000004u, 0xbf810000u};
    if (code.size() < kernel.size() || code[0] != kernel[0]) return std::nullopt;
    const auto colorRegister = (code[2] >> 6u) & 0x7fu;
    if (colorRegister != 8u && (colorRegister < 16u || colorRegister > 100u || colorRegister % 4u != 0u)) return std::nullopt;
    auto expected = kernel;
    expected[2] += (colorRegister - 8u) << 6u;
    for (std::size_t word = 8u; word < 12u; ++word) expected[word] += colorRegister - 8u;
    if (!std::equal(expected.begin(), expected.end(), code.begin())) return std::nullopt;
    if (userData.size() != 12u) return std::nullopt;
    if (compute.numThreads != std::array<std::uint32_t, 3>{8u, 8u, 1u}) return std::nullopt;
    if (!compute.groupIdEnable[0] || !compute.groupIdEnable[1] || !compute.groupIdEnable[2]) return std::nullopt;
    if (compute.threadIdComponentCount < 2u) return std::nullopt;
    std::array<std::uint64_t, 3> covered{};
    for (std::size_t axis = 0; axis < 3u; ++axis) covered[axis] = compute.partialThreads[axis] != 0u ? compute.partialThreads[axis] : static_cast<std::uint64_t>(groups[axis]) * compute.numThreads[axis];
    if (covered[0] == 0u || covered[1] == 0u || covered[2] != 1u) return std::nullopt;
    StorageImageClear clear;
    std::copy_n(userData.begin(), clear.image.size(), clear.image.begin());
    std::copy_n(userData.begin() + static_cast<std::ptrdiff_t>(clear.image.size()), clear.color.size(), clear.color.begin());
    clear.width = static_cast<std::uint32_t>(std::min<std::uint64_t>(covered[0], std::numeric_limits<std::uint32_t>::max()));
    clear.height = static_cast<std::uint32_t>(std::min<std::uint64_t>(covered[1], std::numeric_limits<std::uint32_t>::max()));
    return clear;
}

std::uint64_t StorageImageClearAddress(const StorageImageClear& clear) {
    try {
        return DecodeTextureResource(clear.image).baseAddress;
    } catch (...) {
        return 0u;
    }
}

DepthPlaneClear::DepthPlaneClear(const StorageImageClear& clear) {
    if (!depthPlaneClearEnabled.load(std::memory_order_relaxed)) return;
    const auto decoded = decodeOverwrite(clear);
    if (decoded) {
        value = *decoded;
        previous = currentOverwrite;
        currentOverwrite = &value;
        installed = true;
        ++depthClearCounters().taken;
    }
}

DepthPlaneClear::~DepthPlaneClear() {
    if (installed) currentOverwrite = previous;
}

DepthClearStatistics DepthClearCounts() {
    const auto& counters = depthClearCounters();
    DepthClearStatistics statistics;
    statistics.matched = counters.matched.load();
    statistics.taken = counters.taken.load();
    statistics.copiesSkipped = counters.copiesSkipped.load();
    statistics.clears = counters.clears.load();
    statistics.bytesSkipped = counters.bytesSkipped.load();
    for (std::size_t reason = 0; reason < statistics.declined.size(); ++reason) statistics.declined[reason] = counters.declined[reason].load();
    return statistics;
}

void SetDepthPlaneClearForTest(bool enabled) {
    depthPlaneClearEnabled.store(enabled, std::memory_order_relaxed);
}

std::size_t HtileDepthClearBytes_nid_no_patch(std::span<const std::uint32_t> code, std::span<const std::uint32_t> userData, const ShaderRecompiler::ShaderComputeStageInfo& compute, std::span<const std::uint32_t> packet, std::uint64_t indirectArguments) {
    if (userData.size() != 6u || packet.size() < 5u || indirectArguments != 0u || compute.PartialGroups() || !compute.groupIdEnable[0] || compute.threadIdComponentCount == 0u || compute.threadIdComponentCount > 3u) return 0u;
    if (packet[1] == 0u || packet[1] > 0x400000u || packet[2] != 1u || packet[3] != 1u || (packet[4] & 0x23u) != 1u) return 0u;
    const auto address = HtileDepthClearAddress(code, userData, compute.numThreads);
    if (address == 0u || (address & 15u) != 0u) return 0u;
    const auto bytes = static_cast<std::uint64_t>(packet[1]) * 1024u;
    return address <= std::numeric_limits<std::uint64_t>::max() - bytes ? static_cast<std::size_t>(bytes) : 0u;
}

void NoteHtileMaskOnGpu(const Context& context, const HtileMaskClear& clear) {
    const auto* recorder = RecorderFor(context);
    if (recorder == nullptr || clear.bytes == 0) return;
    const auto end = clear.address + clear.bytes;
    std::uint64_t note = 0;
    bool covers = false;
    const auto writes = recorder->PendingWritesOver(clear.address, clear.bytes);
    for (const auto& write : writes) {
        if (write.note <= note) continue;
        note = write.note;
        covers = write.begin <= clear.address && write.end >= end;
    }
    if (clear.afterNote != 0u && (recorder->Id() != clear.recorderId || note <= clear.afterNote || std::ranges::any_of(writes, [&](const auto& write) { return write.note > clear.afterNote && write.note != note; }))) covers = false;
    if (clear.afterNote != 0u && !clear.fromCurrent && std::ranges::none_of(writes, [&](const auto& write) { return write.note == clear.afterNote; })) covers = false;
    if (clear.fromCurrent && (recorder->Id() != clear.recorderId || std::ranges::any_of(writes, [&](const auto& write) { return write.note != note; }))) covers = false;
    std::lock_guard lock(htileMasksMutex());
    auto& masks = htileMasks();
    std::erase_if(masks, [&](const HtileMaskWrite& write) { return clear.address < write.clear.address + write.clear.bytes && write.clear.address < end; });
    if (!covers) return;
    if (clear.fromHiZPatch) hiZPatchCounters().registered.fetch_add(1u, std::memory_order_relaxed);
    constexpr std::size_t KeptMasks = 64;
    if (masks.size() >= KeptMasks) masks.erase(masks.begin());
    masks.push_back({clear, note, recorder->Id(), context.device});
}

void ForgetHtileMasks_nid_no_patch(std::uint64_t recorderId) {
    std::lock_guard lock(htileMasksMutex());
    std::erase_if(htileMasks(), [&](const HtileMaskWrite& write) { return write.recorderId == recorderId; });
}

void NoteCopyDestination(std::uint64_t address, std::size_t bytes) {
    if (bytes == 0) return;
    std::lock_guard lock(copyDestinationsMutex());
    auto& ranges = copyDestinations();
    std::erase_if(ranges, [&](const auto& range) { return address <= range.first && range.second <= address + bytes; });
    ranges.push_back({address, address + bytes, ++copyDestinationSerial()});
    coverCopyHoles(address, address + bytes);
    std::erase_if(evictedCopyDestinations(), [&](const auto& range) { return address <= range.first && range.second <= address + bytes; });
    if (ranges.size() > 256u) {
        keepEvictedCopy(ranges.front());
        ranges.erase(ranges.begin());
    }
}

bool HtileFillPendingOver(std::uint64_t address, std::size_t bytes) {
    if (bytes == 0u) return false;
    std::lock_guard lock(copyDestinationsMutex());
    return std::ranges::any_of(pendingFillSpans(), [&](const PendingFillSpan& span) { return address < span.second && span.first < address + bytes; });
}

std::size_t EvictedCopyRangeCount() {
    std::lock_guard lock(copyDestinationsMutex());
    return evictedCopyDestinations().size();
}

namespace {

bool noteHtileDepthClear(std::uint64_t htileAddress, std::size_t bytes, std::size_t nativeBytes, HtileFillNote* pending) {
    if (pending == nullptr) forgetCopiesInside(htileAddress, bytes);
    const auto copiesBefore = pending != nullptr ? newestCopyDestination() : 0u;
    const auto spanId = pending != nullptr && bytes != 0u ? notePendingFillSpan(htileAddress, bytes) : 0u;
    if (pending != nullptr) pending->spanId = spanId;
    std::vector<std::pair<Context, GuestMemory::UnchangedQuery>> clearedPlanes;
    {
        std::lock_guard lock(surfacesMutex());
        for (const auto& surface : surfaces()) {
            if (!surface->active->load(std::memory_order_acquire) || !surface->samplingActive || surface->target.htileAddress != htileAddress) continue;
            if (surface->target.stencilAddress != 0u) continue;
            const auto& metadata = surface->sampling.initial[1];
            if (nativeBytes != bytes || nativeBytes < metadata.bytes || !GuestMemory::Accessible(reinterpret_cast<const void*>(metadata.address), metadata.bytes) || !GuestMemory::Watched(metadata.address, metadata.bytes)) continue;
            clearedPlanes.emplace_back(surface->context, surface->sampling.initial[0]);
        }
    }
    for (const auto& [context, plane] : clearedPlanes) StorageTexture::FlushPending(plane.address, plane.bytes);
    if (!clearedPlanes.empty()) {
        std::lock_guard gpu(GuestMemory::GpuMutex());
        for (const auto& [context, plane] : clearedPlanes) {
            if (auto* planeRecorder = RecorderFor(context); planeRecorder != nullptr && planeRecorder->PendingWriteOverlaps(plane.address, plane.bytes)) planeRecorder->SyncThrough(plane.address, plane.bytes);
        }
    }
    std::lock_guard lock(surfacesMutex());
    forgetHtileReads(htileAddress, bytes);
    bool existing = false;
    bool completionCandidate = false;
    const auto surfaceNote = pending != nullptr ? ++htileFillSerial : 0u;
    if (pending != nullptr) pending->surfaceNote = surfaceNote;
    for (const auto& surface : surfaces()) {
        if (!surface->active->load(std::memory_order_acquire)) continue;
        const auto& htile = surface->htileTarget;
        if (htile.htileAddress != 0u && htileAddress < htile.htileAddress + DepthHtileBytes(htile) && htile.htileAddress < htileAddress + bytes) surface->expanded = false;
        if (surface->samplingActive && surface->target.htileAddress == htileAddress) {
            const auto& metadata = surface->sampling.initial[1];
            if (surface->target.stencilAddress != 0u) surface->sampling.Refuse("native multisample depth HTILE mask clear of a stencil surface is not implemented");
            else if (nativeBytes != bytes || nativeBytes < metadata.bytes || !GuestMemory::Accessible(reinterpret_cast<const void*>(metadata.address), metadata.bytes) || !GuestMemory::Watched(metadata.address, metadata.bytes)) surface->sampling.Refuse("native multisample depth incomplete or unproven fast-clear transition is not implemented");
            else {
                const auto before = surface->PendingClearAspects();
                surface->clearGeneration = 0u;
                surface->clearFillFloor = 0u;
                surface->clearPending = true;
                surface->clearCompletionQueued = false;
                surface->clearAspects = VK_IMAGE_ASPECT_DEPTH_BIT;
                surface->clearPattern.reset();
                surface->clearFillNote = 0u;
                surface->clearStored = false;
                surface->NoteClearRaised(before);
                completionCandidate = true;
            }
            existing = true;
            continue;
        }
        if (!HtileFillCovers(htile, htileAddress, bytes)) continue;
        if (surface->target.samples != 1u) surface->sampling.Refuse("native multisample depth fast-clear transition is not implemented");
        surface->NoteShaderClear(surfaceNote);
        shaderClearsNoted = true;
        existing = true;
    }
    if (!existing) {
        auto& cleared = clearedHtiles();
        auto& state = htileFillStates()[htileAddress];
        if (pending != nullptr) {
            const auto previous = cleared.find(htileAddress);
            *pending = {htileAddress, ++htileFillSerial, previous != cleared.end() ? std::optional(previous->second) : std::nullopt, state.serial, state.pending};
            pending->spanId = spanId;
            pending->surfaceNote = surfaceNote;
            state = {pending->serial, true};
        } else {
            state = {++htileFillSerial, false};
        }
        cleared[htileAddress] = bytes;
        publishRegisteredHtileFills();
    }
    if (pending != nullptr) {
        pending->copyAddress = htileAddress;
        pending->copyBytes = bytes;
        pending->copiesBefore = copiesBefore;
        pending->spanId = spanId;
    }
    return completionCandidate;
}

}

bool NoteHtileDepthClear(std::uint64_t htileAddress, std::size_t bytes, std::size_t nativeBytes) {
    return noteHtileDepthClear(htileAddress, bytes, nativeBytes, nullptr);
}

bool NoteHtileDepthClear(std::uint64_t htileAddress, std::size_t bytes, std::size_t nativeBytes, HtileFillNote& pending) {
    DropHtileFill(pending);
    return noteHtileDepthClear(htileAddress, bytes, nativeBytes, &pending);
}

void CommitHtileFill(HtileFillNote& note) {
    if (note.serial != 0u) {
        std::lock_guard lock(surfacesMutex());
        for (auto& [address, state] : htileFillStates()) {
            if (state.serial == note.serial) state.pending = false;
        }
    }
    if (note.copyBytes != 0u) forgetCopiesInside(note.copyAddress, note.copyBytes, note.copiesBefore);
    forgetPendingFillSpan(note.spanId);
    note = {};
}

void DropHtileFill(HtileFillNote& note) noexcept {
    forgetPendingFillSpan(note.spanId);
    if (note.surfaceNote != 0u) {
        std::lock_guard lock(surfacesMutex());
        for (const auto& surface : surfaces()) surface->DropShaderClear(note.surfaceNote);
    }
    if (note.serial == 0u) {
        note = {};
        return;
    }
    {
        std::lock_guard lock(surfacesMutex());
        auto& cleared = clearedHtiles();
        auto& states = htileFillStates();
        const auto found = states.find(note.address);
        if (found != states.end() && found->second.serial == note.serial && note.previousBytes.has_value()) {
            const auto whole = cleared.find(note.address);
            bool reverted = false;
            if (whole != cleared.end()) {
                whole->second = whole->second < note.copyBytes ? std::min(*note.previousBytes, whole->second) : *note.previousBytes;
                reverted = true;
            } else {
                reverted = ClearedHtileUse::RevertFill(note.serial, *note.previousBytes, note.copyBytes, note.previousSerial);
            }
            if (reverted) found->second = {note.previousSerial, note.previousPending};
        }
        for (const auto& [address, state] : states) {
            if (state.serial == note.serial) cleared.erase(address);
        }
        ClearedHtileUse::ForgetFill(note.serial);
        publishRegisteredHtileFills();
    }
    note = {};
}

std::size_t RegisteredHtileFillCount() {
    return registeredHtileFills.load(std::memory_order_acquire);
}

HtileSample SampledHtileClear(const GuestTextureResource& resource) {
    const auto depthFormat = ResolveTextureFormat(resource.format);
    if (resource.dccAddress == 0u || (depthFormat != VK_FORMAT_R32_SFLOAT && depthFormat != VK_FORMAT_R16_UNORM)) return HtileSample::Unknown;
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes({resource.width, resource.height}));
    if (bytes == 0u) return HtileSample::Unknown;
    const bool descriptorHtile = resource.tileMode == TextureTileMode::kZ64KBX && resource.dccPipeAligned &&
        resource.dimension == TextureDimension::k2D && resource.depthOrLastArray == 0u &&
        resource.baseLevel == 0u && resource.mipCount == 1u && resource.allocatedMipCount <= 1u;
    const auto covered = [&] {
        std::lock_guard lock(surfacesMutex());
        const auto& cleared = clearedHtiles();
        return std::any_of(cleared.begin(), cleared.end(), [&](const auto& entry) { return !pendingHtileFill(entry.first) && HtileFillCovers(resource.dccAddress, {resource.width, resource.height}, entry.first, entry.second); });
    };
    if (!descriptorHtile && (registeredHtileFills.load(std::memory_order_acquire) == 0u || !covered())) return HtileSample::Unknown;
    if (resource.dimension == TextureDimension::kCube || resource.dimension == TextureDimension::k3D || resource.baseArray != 0u || resource.samples != 1u || ((resource.dimension == TextureDimension::k2DArray || resource.dimension == TextureDimension::k1DArray) && resource.depthOrLastArray > resource.baseArray)) return HtileSample::Unknown;
    if (resource.mipCount > 1u || resource.lastLevel > resource.baseLevel) return HtileSample::Unknown;
    const auto guarded = [&] { return descriptorHtile && (HtileFillPendingOver(resource.dccAddress, bytes) || Recorder::SnapshotWriteOverlaps(resource.dccAddress, bytes) || copiedOverOrEvicted(resource.dccAddress, bytes)); };
    const auto notProved = [&] { return descriptorHtile && !guarded() && (registeredHtileFills.load(std::memory_order_acquire) == 0u || !covered()) ? HtileSample::Unknown : HtileSample::Stored; };
    if (AnyShadowedOverlaps(resource.dccAddress, bytes)) {
        if (!GuestMemory::GpuMutex().HeldByThisThread()) return notProved();
        PublishShadow(resource.dccAddress, bytes, PublishScope::Whole, PublishReason::Keys);
    }
    if (GuestMemory::GpuMutex().HeldByThisThread()) {
        if (auto* recorder = Recorder::Active(); recorder != nullptr && recorder->PendingWriteOverlaps(resource.dccAddress, bytes)) recorder->SyncThrough(resource.dccAddress, bytes);
    }
    if (!GuestMemory::Accessible(reinterpret_cast<const void*>(resource.dccAddress), bytes)) return notProved();
    if (!GuestMemory::GpuMutex().HeldByThisThread()) return notProved();
    const std::span words(reinterpret_cast<const std::uint32_t*>(resource.dccAddress), bytes / sizeof(std::uint32_t));
    const auto proves = [&](float depth) { return std::ranges::any_of(std::array{true, false}, [&](bool depthOnly) { return std::ranges::all_of(words, [&](std::uint32_t word) { return htileProvesClear(word, depthOnly, depth); }); }); };
    const bool zero = proves(0.0f);
    const bool one = !zero && proves(1.0f);
    if (!zero && !one) {
        if (!descriptorHtile) return HtileSample::Stored;
        const bool htileOwned = HtileFillPendingOver(resource.dccAddress, bytes) || (registeredHtileFills.load(std::memory_order_acquire) != 0u && covered());
        return htileOwned ? HtileSample::Stored : HtileSample::Unknown;
    }
    if (guarded()) return HtileSample::Stored;
    if (!descriptorHtile && !covered()) return HtileSample::Unknown;
    return zero ? HtileSample::ClearZero : HtileSample::ClearOne;
}

void ArmHtileDepthClear(std::uint64_t htileAddress, std::size_t bytes) {
    std::lock_guard lock(surfacesMutex());
    armedHtileClears.fetch_add(1, std::memory_order_relaxed);
    for (const auto& surface : surfaces()) {
        if (!surface->active->load(std::memory_order_acquire) || !surface->samplingActive || surface->target.htileAddress != htileAddress || !surface->clearPending) continue;
        const auto& metadata = surface->sampling.initial[1];
        if (bytes < metadata.bytes) continue;
        const auto& plane = surface->sampling.initial[0];
        surface->clearPlaneGeneration = {};
        surface->clearPlaneGeneration[0] = surface->collectMappedWrites(plane);
        surface->clearGeneration = GuestMemory::CollectWritesUncached(metadata.address, metadata.bytes);
        surface->clearPending = false;
        if (surface->clearGeneration == 0u) surface->sampling.Refuse("native multisample depth clear requires tracked HTILE generations");
    }
}

void QueueHtileDepthClear(HtileClearDispatch& dispatch, std::uint64_t htileAddress, std::size_t bytes) {
    std::lock_guard lock(surfacesMutex());
    for (const auto& surface : surfaces()) {
        if (!surface->active->load(std::memory_order_acquire) || !surface->samplingActive || surface->target.htileAddress != htileAddress) continue;
        if (bytes < surface->sampling.initial[1].bytes) continue;
        ++surface->clearDispatchesPending;
        dispatch.surfaces.push_back(surface->active);
        if (surface->clearGeneration == 0u || !surface->sampling.refusal.empty()) continue;
        surface->clearCompletionQueued = true;
    }
}

namespace {

void releaseHtileClearDispatch(const HtileClearDispatch& dispatch) {
    for (const auto& surface : surfaces()) {
        if (std::ranges::none_of(dispatch.surfaces, [&](const auto& active) { return active.get() == surface->active.get(); })) continue;
        if (surface->clearDispatchesPending != 0u && --surface->clearDispatchesPending == 0u) surface->clearCompletionQueued = false;
    }
}

}

void CompleteHtileDepthClear(const HtileClearDispatch& dispatch, std::uint64_t htileAddress, std::size_t bytes) {
    std::lock_guard lock(surfacesMutex());
    releaseHtileClearDispatch(dispatch);
    for (const auto& surface : surfaces()) {
        if (!surface->active->load(std::memory_order_acquire) || !surface->samplingActive || surface->target.htileAddress != htileAddress) continue;
        const auto& metadata = surface->sampling.initial[1];
        if (bytes < metadata.bytes) continue;
        if (surface->clearGeneration == 0u) continue;
        Require(GuestMemory::UnchangedSinceCollected(metadata.address, metadata.bytes, surface->clearGeneration), "CPU writes raced native multisample depth clear");
        GuestMemory::MarkWritten(metadata.address, metadata.bytes);
    }
}

void DiscardHtileDepthClear(const HtileClearDispatch& dispatch, std::uint64_t htileAddress, std::size_t bytes) {
    std::lock_guard lock(surfacesMutex());
    discardedHtileClears.fetch_add(1, std::memory_order_relaxed);
    releaseHtileClearDispatch(dispatch);
    for (const auto& surface : surfaces()) {
        if (!surface->active->load(std::memory_order_acquire) || !surface->samplingActive || surface->target.htileAddress != htileAddress || surface->clearGeneration == 0u) continue;
        if (bytes < surface->sampling.initial[1].bytes) continue;
        surface->clearCompletionQueued = false;
        surface->sampling.Refuse("native multisample depth clear dispatch was discarded before it ran");
    }
}

void ClearDepthSurfaces(VkDevice device) {
    std::lock_guard gpu(GuestMemory::GpuMutex());
    {
        auto& twins = anchorTwins();
        std::lock_guard lock(twins.mutex);
        std::erase_if(twins.entries, [&](const auto& entry) { return entry.first->context.device == device; });
    }
    {
        std::lock_guard lock(htileMasksMutex());
        std::erase_if(htileMasks(), [&](const HtileMaskWrite& write) { return write.device == device; });
    }
    std::lock_guard lock(surfacesMutex());
    drawnDepths.clear();
    surfacesSerial.fetch_add(1, std::memory_order_release);
    std::erase_if(layeredDepths(), [&](const auto& group) { return group->context.device == device; });
    std::erase_if(depthOwners(), [&](const auto& entry) { return entry.first.first == device; });
    std::erase_if(stencilOwners(), [&](const auto& entry) { return entry.first.first == device; });
    std::erase_if(surfaces(), [&](const auto& surface) { return surface->context.device == device; });
    std::erase_if(expandWrites(), [&](const auto& entry) { return entry.first.first == device; });
    std::erase_if(unstoredExpands(), [&](const auto& entry) { return entry.first.first == device; });
    std::erase_if(planeCopies(), [&](const auto& entry) { return std::get<0>(entry.first) == device; });
    planeCopyBudgets().erase(device);
    std::erase_if(layeredStorages(), [&](const auto& entry) { return std::get<0>(entry.first) == device; });
    {
        std::lock_guard passesLock(depthToStoragePassesMutex());
        std::erase_if(depthToStoragePasses(), [&](const auto& pass) { return pass->Device() == device; });
    }
    std::unique_lock guardLock(depthGuardMutex());
    const auto removed = std::erase_if(depthGuards(), [&](const auto& range) { return range.device == device; });
    publishDepthGuards(removed != 0);
    UpdateResidentImageUnmapObserver_nid_no_patch();
}

std::optional<VkExtent2D> ActiveDepthExtent(VkDevice device, std::uint64_t address) {
    std::lock_guard lock(surfacesMutex());
    for (const auto& surface : surfaces()) {
        if (surface->active->load(std::memory_order_acquire) && surface->context.device == device && !surface->retired && surface->target.address == address && surface->target.samples == 1u) return surface->target.extent;
    }
    return std::nullopt;
}

std::size_t DepthPlaneCopyCount() {
    return planeCopies().size();
}

bool DepthPlaneCopyCanBeSparse(const Context& context, VkExtent2D extent, VkFormat format, std::uint32_t layers) {
    auto info = DepthPlaneCopy::PlaneCopyInfo(extent, format, layers);
    if (!DepthPlaneCopy::PlaneCopyCanBeSparse(context, info)) return false;
    info.flags |= VK_IMAGE_CREATE_SPARSE_BINDING_BIT | VK_IMAGE_CREATE_SPARSE_RESIDENCY_BIT;
    VkImage image = VK_NULL_HANDLE;
    Check(context.Function<PFN_vkCreateImage>("vkCreateImage")(context.device, &info, nullptr, &image), "vkCreateImage sparse depth plane copy query");
    const auto sparse = SparseRequirements(context, image);
    context.Function<PFN_vkDestroyImage>("vkDestroyImage")(context.device, image, nullptr);
    const auto aspect = format == VK_FORMAT_R16_UINT ? VK_IMAGE_ASPECT_COLOR_BIT : VK_IMAGE_ASPECT_DEPTH_BIT;
    return !SparseLayersShareTail(sparse, info.mipLevels, aspect);
}

VkDeviceSize DepthPlaneCopyBytes() {
    VkDeviceSize total = 0;
    for (const auto& entry : planeCopies()) total += entry.second->HeldBytes();
    return total;
}

VkDeviceSize DepthPlaneCopyBudget(const VkPhysicalDeviceMemoryProperties& memory, const VkPhysicalDeviceMemoryBudgetPropertiesEXT* reported, bool integratedGpu) {
    const auto largest = LargestDeviceLocalHeap(memory);
    VkDeviceSize size = largest ? memory.memoryHeaps[*largest].size : 0;
    if (largest && reported != nullptr && reported->heapBudget[*largest] != 0) size = std::min(size, reported->heapBudget[*largest]);
    if (largest && (integratedGpu || systemMemoryHeap(memory, *largest))) return std::max<VkDeviceSize>(VkDeviceSize{256} << 20u, size / 64u);
    return std::max<VkDeviceSize>(VkDeviceSize{256} << 20u, size / 16u);
}

VkDeviceSize DepthPlaneCopyBudget(const Context& context) {
    std::lock_guard lock(surfacesMutex());
    return depthPlaneCopyBudget(context, Recorder::Presents());
}

namespace {

thread_local bool depthCopySourceActive = false;

struct SampledHtileTarget {
    DepthTarget target;
    SampledHtileClears taken;
};

std::vector<SampledHtileTarget> sampledHtileTargets(const Context& context, const GuestTextureResource& resource) {
    std::vector<SampledHtileTarget> targets;
    if (resource.dccAddress == 0u || resource.tileMode != TextureTileMode::kZ64KBX || !resource.dccPipeAligned || resource.mipCount != 1u) return targets;
    const bool cube = resource.dimension == TextureDimension::kCube;
    const bool layered = cube || (resource.dimension == TextureDimension::k2DArray && resource.depthOrLastArray != 0);
    if (!layered && resource.dimension != TextureDimension::k2D && resource.dimension != TextureDimension::k2DArray) return targets;
    std::lock_guard lock(surfacesMutex());
    const auto take = [&](std::uint64_t address, std::uint64_t layer) {
        const auto* surface = planeSurface(context.device, address);
        if (surface == nullptr || surface->retired || surface->target.samples != 1u || surface->htileTarget.htileAddress == 0u) return;
        const auto& target = surface->htileTarget;
        const auto slicePitch = target.htileSlicePitch != 0u ? target.htileSlicePitch : DepthHtileBytes(target);
        if (target.htileAddress == resource.dccAddress + layer * slicePitch) targets.push_back({target, surface->sampledClears});
    };
    if (!layered) {
        take(resource.baseAddress, 0u);
        return targets;
    }
    const auto geometry = DescribeSurface(resource);
    const auto layers = cube ? std::max(resource.depthOrLastArray + 1u, 6u) : resource.depthOrLastArray + 1u;
    for (auto layer = resource.baseArray; layer < layers; ++layer) take(resource.baseAddress + geometry.GuestLayerOffset(layer), layer);
    return targets;
}

void takeSampledHtileClears(const Context& context, const GuestTextureResource& resource) {
    for (const auto& [target, taken] : sampledHtileTargets(context, resource)) {
        const auto changes = htileChangeCount(target);
        const auto clears = readSampledHtileClears(context, target);
        const bool takesStencil = target.htileStencil && target.stencilAddress != 0u;
        if ((clears.depth == 0u || clears.depth == taken.depth) && (!takesStencil || clears.stencil == 0u || clears.stencil == taken.stencil)) continue;
        std::lock_guard gpu(GuestMemory::GpuMutex());
        const bool sampled = htileWordsSampled(target);
        std::lock_guard lock(surfacesMutex());
        if (!sampled || htileChangeCount(target) != changes) {
            forgetSampledHtileRead(target.htileAddress, clears);
            continue;
        }
        for (const auto& surface : surfaces()) {
            const auto& htile = surface->htileTarget;
            if (!surface->active->load(std::memory_order_acquire) || surface->retired || surface->context.device != context.device || surface->target.samples != 1u || htile.htileAddress != target.htileAddress || DepthHtileBytes(htile) != DepthHtileBytes(target)) continue;
            const bool stencil = takesStencil && htile.htileStencil && surface->target.stencilAddress == target.stencilAddress;
            const auto takes = [](std::uint64_t clear, std::uint64_t& taken) { return clear != 0u && std::exchange(taken, clear) != clear; };
            VkImageAspectFlags aspects = 0u;
            if (surface->target.address == target.address && takes(clears.depth, surface->sampledClears.depth)) aspects |= VK_IMAGE_ASPECT_DEPTH_BIT;
            if (stencil && takes(clears.stencil, surface->sampledClears.stencil)) aspects |= VK_IMAGE_ASPECT_STENCIL_BIT;
            if (aspects == 0u) continue;
            surface->expanded = false;
            surface->NoteHtileClear(aspects);
        }
    }
}

}

std::shared_ptr<Texture> DepthSurfaceFirstSample(const Context& context, std::span<const std::uint32_t> words, const GuestTextureResource& resource, VkComponentMapping components) {
    Require(resource.dimension == TextureDimension::k2DMsaa, "reading sample 0 of a depth surface needs a multisampled descriptor");
    const auto source = DepthSurfaceTexture(context, words, resource, VkComponentMapping{}, VK_IMAGE_VIEW_TYPE_2D);
    Require(source != nullptr, "reading sample 0 of a multisampled depth surface whose depth plane is not at the descriptor's address is not implemented");
    std::lock_guard lock(surfacesMutex());
    auto* found = planeSurface(context.device, resource.baseAddress);
    Require(found != nullptr && found->target.address == resource.baseAddress, "reading sample 0 of a multisampled depth surface whose depth plane is not at the descriptor's address is not implemented");
    Require(!found->target.gcn || (resource.width == found->target.extent.width && resource.height == found->target.extent.height), "reading sample 0 of a PS4 multisampled depth target through a T# smaller than the target is not implemented");
    return found->FirstSample(*source, components);
}

std::shared_ptr<Texture> DepthSurfaceTexture(const Context& context, std::span<const std::uint32_t> words, const GuestTextureResource& resource, VkComponentMapping components, VkImageViewType multisampleViewType) {
    const auto held = [&](const auto& surface) {
        return surface->active->load(std::memory_order_acquire) && surface->context.device == context.device && !surface->retired && (surface->target.address == resource.baseAddress || (surface->target.stencilAddress != 0 && surface->target.stencilAddress == resource.baseAddress));
    };
    {
        std::lock_guard lock(surfacesMutex());
        if (std::none_of(surfaces().begin(), surfaces().end(), held)) return nullptr;
    }
    takeSampledHtileClears(context, resource);
    std::lock_guard gpu(GuestMemory::GpuMutex());
    settlePendingHtileClear(context, resource.baseAddress);
    std::unique_lock lock(surfacesMutex());
    auto* found = planeSurface(context.device, resource.baseAddress);
    if (found == nullptr) return nullptr;
    const auto& base = found->target;
    const bool stencil = base.stencilAddress != 0 && resource.baseAddress == base.stencilAddress;
    const auto aspect = stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_DEPTH_BIT;
    if (!readsPlaneLayout(*found, resource, 0, aspect)) return nullptr;
    if (base.samples != 1u && resource.dimension != TextureDimension::k2DMsaa && found->samplingActive && !depthCopySourceActive) {
        found->PublishForGuestRead();
        return nullptr;
    }
    if (stencil && BytesPerElement(resource.format) != 1u) return nullptr;
    if (stencil && found->StencilMirrorable()) found->SyncStencilFromMemory(stencilResource(base));
    if (base.samples != 1u && resource.dimension != TextureDimension::k2DMsaa && found->GuestHoldsSamples()) return nullptr;
    if (base.samples == 1u && resource.dimension == TextureDimension::k2DMsaa) return nullptr;
    if (base.samples != 1u) {
        auto* recorder = RecorderFor(context);
        Require(recorder != nullptr, "a native multisampled depth target is sampled only by recorded draws and dispatches");
        if (depthCopySourceActive) {
            found->CheckResource(resource);
            found->ApplyFastClear();
        } else {
            found->CheckCurrent();
            if (stencil && found->StencilPlaneReadFromMemory(resource)) return nullptr;
            if (stencil) found->RequireStencilProven();
            found->CheckResource(resource);
            Require(found->pendingClear == 0u, "native multisample depth fast-clear transition is not implemented");
        }
        RecordMemoryBarrier(context, recorder->Commands(), VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
        Recorder::CountBarriers(Recorder::CommandClass::Draw, 1);
        return found->Sampled(words, resource, components, drawn(found), multisampleViewType, depthCopySourceActive);
    }
    const bool exact = resource.width == base.extent.width && resource.height == base.extent.height;
    const bool cropped = !exact && base.gcn && !stencil && found->hostFormat == base.format && (resource.gcnPitch == 0 || resource.gcnPitch == base.extent.width) && resource.width <= base.extent.width && resource.height <= base.extent.height && resource.baseArray == 0 && resource.lastLevel == 0 && resource.dimension == TextureDimension::k2D;
    if ((!exact && !cropped) || resource.baseLevel != 0) return nullptr;
    const bool d16 = base.format == VK_FORMAT_D16_UNORM || base.format == VK_FORMAT_D16_UNORM_S8_UINT;
    const auto format = ResolveTextureFormat(resource.format);
    const bool depthBits = !stencil && words.size() >= 4 && ShaderRecompiler::DepthBitsTextureWidth(words[1], words[3]) == (d16 ? 16u : 32u);
    const bool integer = d16 && format == VK_FORMAT_R16_UINT && !depthBits;
    if (!stencil && format != (d16 ? VK_FORMAT_R16_UNORM : VK_FORMAT_R32_SFLOAT) && !depthBits && !integer) return nullptr;
    const bool cube = resource.dimension == TextureDimension::kCube;
    const bool layered = cube || (resource.dimension == TextureDimension::k2DArray && resource.depthOrLastArray != 0);
    const bool sampled = !cropped && !layered && (stencil || !integer);
    const bool stencilUnorm = stencil && format == VK_FORMAT_R8_UNORM;
    const auto copyFormat = stencil ? (stencilUnorm ? VK_FORMAT_R8_UNORM : VK_FORMAT_R8_UINT) : integer ? VK_FORMAT_R16_UINT : d16 ? VK_FORMAT_R16_UNORM : VK_FORMAT_R32_SFLOAT;
    const bool planes = (format == copyFormat || depthBits) && resource.lastLevel == 0 && !(resource.baseArray != 0 && (cube || !layered || resource.baseArray > resource.depthOrLastArray)) && !(cube && resource.depthOrLastArray != 0 && (resource.depthOrLastArray + 1u) % 6u != 0u) && (resource.dimension == TextureDimension::k2D || resource.dimension == TextureDimension::k2DArray || cube);
    if (!(sampled ? found->SampledAccepts(words, resource) : planes) && (found->OverwrittenInMemory() || found->OverwrittenOnGpu())) {
        retireStoringStale(*found);
        return nullptr;
    }
    if (!stencil && mirrorable(base)) found->SyncFromMemory(mirrorResource(base));
    found->ApplyFastClear();
    if (sampled) return found->Sampled(words, resource, components, drawn(found));
    const auto layers = cube ? std::max(resource.depthOrLastArray + 1u, 6u) : layered ? resource.depthOrLastArray + 1u : 1u;
    if (!planes) {
        char text[400];
        std::snprintf(text, sizeof(text), "AGC graphics: sampling the %s planes of depth surface 0x%llx (%ux%u, vk format %d) as a %ux%u texture of guest format %u (vk %d), dimension %d, %u slices, levels %u-%u, base slice %u is not implemented (last array %u, depth bits %d, copy format %d)", stencil ? "stencil" : "depth", static_cast<unsigned long long>(base.address), base.extent.width, base.extent.height, static_cast<int>(base.format), resource.width, resource.height, resource.format, static_cast<int>(format), static_cast<int>(resource.dimension), layers, resource.baseLevel, resource.lastLevel, resource.baseArray, resource.depthOrLastArray, depthBits ? 1 : 0, static_cast<int>(copyFormat));
        throw std::runtime_error(text);
    }
    const auto imageFormat = stencil ? copyFormat : integer ? VK_FORMAT_R16_UINT : d16 ? VK_FORMAT_D16_UNORM : VK_FORMAT_D32_SFLOAT;
    const VkExtent2D extent{resource.width, resource.height};
    auto& copies = planeCopies();
    using CopyKey = std::tuple<VkDevice, std::uint64_t, std::uint32_t, std::uint32_t, VkFormat>;
    const auto planeAddress = stencil ? base.stencilAddress : base.address;
    const auto whole = copies.find(CopyKey{context.device, planeAddress, extent.width, extent.height, imageFormat});
    const bool shared = whole != copies.end() && whole->second != nullptr && whole->second->layers >= layers;
    const auto viewed = cube || shared ? resource : ViewedArrayWindow(resource, true);
    const auto viewedLayers = viewed.baseAddress == resource.baseAddress ? layers : viewed.depthOrLastArray + 1u;
    const auto viewedAddress = planeAddress + (viewed.baseAddress - resource.baseAddress);
    std::vector<DepthPlaneSlice> slices;
    const auto geometry = DescribeSurface(viewed);
    Require(!geometry.levelMajor, "depth planes of a PS4 layered surface with several mip levels (stored level by level) are not implemented");
    for (std::uint32_t layer = 0; layer < viewedLayers; ++layer) {
        const auto address = viewedAddress + geometry.GuestLayerOffset(layer);
        auto* slice = stencil ? stencilSlice(context.device, address, base) : depthSlice(context.device, address, base);
        if (slice != nullptr) {
            if (!readsPlaneLayout(*slice, viewed, layer, aspect)) return nullptr;
            if (stencil && slice != found && slice->StencilMirrorable()) slice->SyncStencilFromMemory(stencilResource(slice->target));
            if (!stencil && slice != found && mirrorable(slice->target)) slice->SyncFromMemory(mirrorResource(slice->target));
            slice->ApplyFastClear();
            slices.push_back({slice->image, slice->layer, drawn(slice) ? 0u : slice->written, slice->hostFormat, !stencil && fallbackDepthFormat(base.format, slice->hostFormat), slice->hostExtent, slice->hostScaled, slice->hostScaled ? slice->UploadImage() : nullptr});
        } else {
            slices.push_back({});
        }
    }
    const CopyKey copyKey{context.device, viewedAddress, extent.width, extent.height, imageFormat};
    auto planeCopy = copies.find(copyKey);
    const auto backed = layered && !cube ? backedPlaneLayers(viewedAddress, geometry, slices) : viewedLayers;
    const bool replaced = planeCopy != copies.end() && planeCopy->second != nullptr && (planeCopy->second->layers < viewedLayers || planeCopy->second->resident < std::min(backed, viewedLayers));
    if (planeCopy == copies.end() || planeCopy->second == nullptr || replaced) planeCopy = copies.insert_or_assign(copyKey, std::make_unique<DepthPlaneCopy>(context, viewedAddress, extent, imageFormat, viewedLayers, backed)).first;
    auto& copy = planeCopy->second;
    copy->lastUse = ++planeCopyClock();
    copy->lastPresent = Recorder::Presents();
    auto texture = copy->Refresh(slices, viewed, components, cube || resource.dimension == TextureDimension::k2DArray ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D, layered && !cube ? viewed.baseArray : 0u);
    if (DepthPlaneReuse() && !texture->HasReuseLookup()) {
        texture->SetReuseLookup([context, lookupWords = std::vector<std::uint32_t>(words.begin(), words.end()), resource, components] { return DepthSurfaceTexture(context, lookupWords, resource, components); });
    }
    const bool evicted = evictPlaneCopies(context, copyKey);
    lock.unlock();
    if (replaced || evicted) {
        std::vector<std::shared_ptr<ShaderResources>> stale;
        SharedResourceCache().DropReleasedTextures(&stale);
        if (auto* recorder = Recorder::Active(); recorder != nullptr && recorder->Recording()) {
            for (auto& entry : stale) {
                entry->KeepStorageImageBytes(*recorder);
                recorder->Keep(std::move(entry));
            }
        }
    }
    return texture;
}

bool DepthSurfaceHolds(const Context& context, const GuestTextureResource& resource, const Texture* texture) {
    if ((resource.dimension != TextureDimension::k2D && resource.dimension != TextureDimension::k2DMsaa) || resource.baseArray != 0) return false;
    takeSampledHtileClears(context, resource);
    std::lock_guard gpu(GuestMemory::GpuMutex());
    const auto address = resource.baseAddress;
    settlePendingHtileClear(context, address);
    std::lock_guard lock(surfacesMutex());
    auto* found = planeSurface(context.device, address);
    if (found == nullptr || !found->Holds(texture) || (found->target.samples == 1u && found->pendingClear != 0u)) return false;
    if (!depthCopySourceActive) found->CheckCurrent();
    found->CheckResource(resource);
    return true;
}

void KeepDrawnDepthPlanesStale(bool depthWritten, bool stencilWritten) {
    if (!drawnPlaneStored.exchange(false, std::memory_order_acq_rel)) return;
    std::lock_guard gpu(GuestMemory::GpuMutex());
    std::lock_guard lock(surfacesMutex());
    for (auto* surface : drawnDepths) {
        if (depthWritten && mirrorable(surface->target) && !surface->AllStale()) markDrawn(*surface);
        if (stencilWritten && !surface->stencilStale) surface->MarkStencilStale(true);
    }
}

bool SamplesNativeDepthTarget_nid_no_patch(const Context& context, const DepthTarget& target, std::span<const std::shared_ptr<Texture>> sampled) {
    if (target.samples == 1u || sampled.empty()) return false;
    std::lock_guard gpu(GuestMemory::GpuMutex());
    std::lock_guard lock(surfacesMutex());
    for (const auto& surface : surfaces()) {
        if (!surface->active->load(std::memory_order_acquire)) continue;
        if (surface->context.device != context.device || !holdsTarget(surface->target, target)) continue;
        if (std::any_of(sampled.begin(), sampled.end(), [&](const auto& texture) { return texture != nullptr && surface->Holds(texture.get()); })) return true;
    }
    return false;
}

VkImageAspectFlags HtileFillClears(std::uint32_t pattern, bool stencilInHtile) {
    VkImageAspectFlags cleared = (pattern & 0xfu) == 0 ? VK_IMAGE_ASPECT_DEPTH_BIT : 0u;
    if (stencilInHtile && ((pattern >> 8u) & 0x3u) == 0) cleared |= VK_IMAGE_ASPECT_STENCIL_BIT;
    return cleared;
}

std::uint64_t HtileMetadataBytes(VkExtent2D extent, bool pipeAligned) {
    const auto block = ShaderRecompiler::GcnGuestShaders() ? VkExtent2D{512u, 512u} : pipeAligned ? VkExtent2D{1024u, 512u} : VkExtent2D{256u, 256u};
    const auto blocks = static_cast<std::uint64_t>((extent.width + block.width - 1u) / block.width) * ((extent.height + block.height - 1u) / block.height);
    return blocks * (block.width / 8u) * (block.height / 8u) * sizeof(std::uint32_t);
}

std::uint64_t DepthHtileBytes(const DepthTarget& target) {
    return HtileMetadataBytes(target.extent, target.samples == 1u || target.htilePipeAligned);
}

bool HtileFillCovers(std::uint64_t htile, VkExtent2D extent, std::uint64_t address, std::size_t bytes) {
    if (htile == 0 || htile < address || htile >= address + bytes) return false;
    return address + bytes - htile >= HtileMetadataBytes(extent);
}

bool PlaneFillCovers(std::uint64_t plane, std::uint64_t planeBytes, std::uint64_t address, std::size_t bytes) {
    return plane != 0 && plane >= address && plane + planeBytes <= address + bytes;
}

bool HtileFillCovers(const DepthTarget& target, std::uint64_t address, std::size_t bytes) {
    return PlaneFillCovers(target.htileAddress, DepthHtileBytes(target), address, bytes);
}

std::optional<std::uint8_t> StencilFillValue(std::uint32_t pattern) {
    const auto byte = static_cast<std::uint8_t>(pattern & 0xffu);
    if (pattern != byte * 0x01010101u) return std::nullopt;
    return byte;
}

std::optional<float> DepthFillValue(std::uint32_t pattern, bool d16) {
    if (d16) {
        if ((pattern >> 16u) != (pattern & 0xffffu)) return std::nullopt;
        return static_cast<float>(pattern & 0xffffu) / 65535.0f;
    }
    const auto value = std::bit_cast<float>(pattern);
    if (!(value >= 0.0f && value <= 1.0f)) return std::nullopt;
    return value;
}

namespace {

std::optional<float> planeFillDepth(const DepthTarget& target, std::uint64_t address, std::size_t bytes, std::uint32_t pattern) {
    if (target.samples != 1u || HtileFillCovers(target, address, bytes)) return std::nullopt;
    const bool d16 = target.format == VK_FORMAT_D16_UNORM || target.format == VK_FORMAT_D16_UNORM_S8_UINT;
    if (!PlaneFillCovers(target.address, DepthPlaneBytes(target, d16 ? 2u : 4u), address, bytes)) return std::nullopt;
    return DepthFillValue(pattern, d16);
}

void settleImportsUnderFill(std::uint64_t address, std::size_t bytes) {
    std::vector<Context> contexts;
    {
        std::lock_guard lock(surfacesMutex());
        for (const auto& surface : surfaces()) {
            if (!surface->active->load(std::memory_order_acquire) || !surface->samplingActive) continue;
            const bool covered = std::any_of(surface->sampling.initial.begin(), surface->sampling.initial.end(), [&](const auto& range) { return address < range.address + range.bytes && range.address < address + bytes; });
            if (covered && std::none_of(contexts.begin(), contexts.end(), [&](const Context& context) { return context.device == surface->context.device; })) contexts.push_back(surface->context);
        }
    }
    for (const auto& context : contexts) SettleOwnImports(context, address, bytes);
}

}

static bool planeMappedUnder(const std::shared_ptr<std::atomic<bool>>& owner, const GuestMemory::UnchangedQuery& plane, std::uint64_t address, std::size_t bytes) {
    const auto first = std::max<std::uint64_t>(address, plane.address);
    const auto last = std::min<std::uint64_t>(address + bytes, plane.address + plane.bytes);
    std::shared_lock lock(depthGuardMutex());
    for (const auto& range : depthGuards()) {
        if (range.active != owner || range.address != plane.address) continue;
        return std::ranges::any_of(range.live, [&](const auto& part) { return part.address < last && first < part.address + part.bytes; });
    }
    return true;
}

void NoteDepthMetadataFill(std::uint64_t address, std::size_t bytes, std::uint32_t pattern) {
    forgetCopiesInside(address, bytes);
    std::vector<GuestMemory::UnchangedQuery> clearedPlanes;
    {
        std::lock_guard lock(surfacesMutex());
        for (const auto& surface : surfaces()) {
            const auto& target = surface->target;
            if (!surface->active->load(std::memory_order_acquire) || !surface->samplingActive || target.samples == 1u || target.htileAddress == 0u || !HtileFillCovers(target, address, bytes)) continue;
            clearedPlanes.push_back(surface->sampling.initial[0]);
            if (target.htileStencil && surface->sampling.initial.size() > 2u) clearedPlanes.push_back(surface->sampling.initial[2]);
        }
    }
    for (const auto& plane : clearedPlanes) StorageTexture::FlushPending(plane.address, plane.bytes);
    std::lock_guard gpu(GuestMemory::GpuMutex());
    settleImportsUnderFill(address, bytes);
    std::lock_guard lock(surfacesMutex());
    forgetHtileReads(address, bytes);
    if (HtileFillClears(pattern, false) == 0u) forgetClearedHtiles(address, bytes);
    for (const auto& surface : surfaces()) {
        if (!surface->active->load(std::memory_order_acquire)) continue;
        const auto& target = surface->target;
        const bool touched = std::any_of(surface->sampling.initial.begin(), surface->sampling.initial.end(), [&](const auto& range) { return address < range.address + range.bytes && range.address < address + bytes && planeMappedUnder(surface->active, range, address, bytes); });
        const bool htileUnmapped = surface->samplingActive && surface->sampling.initial.size() > 1u && !planeMappedUnder(surface->active, surface->sampling.initial[1], address, bytes);
        const auto& htile = surface->htileTarget;
        if (touched || surface->Overlaps(address, bytes) || (htile.htileAddress != 0u && address < htile.htileAddress + DepthHtileBytes(htile) && htile.htileAddress < address + bytes && !htileUnmapped)) surface->expanded = false;
        if (const auto* separate = surface->SeparateStencilPlane()) {
            const auto& plane = *separate;
            if (address < plane.address + plane.bytes && plane.address < address + bytes && planeMappedUnder(surface->active, plane, address, bytes)) {
                const auto value = StencilFillValue(pattern);
                if (!PlaneFillCovers(plane.address, plane.bytes, address, bytes)) surface->sampling.Refuse("native multisample stencil plane partial fill transition is not implemented");
                else if (!value.has_value()) surface->sampling.Refuse("native multisample stencil plane fill of more than one byte value is not implemented");
                else if (!GuestMemory::Accessible(reinterpret_cast<const void*>(plane.address), plane.bytes) || !GuestMemory::Watched(plane.address, plane.bytes)) surface->sampling.Refuse("native multisample stencil plane fill over unwatched memory is not implemented");
                else {
                    const auto* recorder = RecorderFor(surface->context);
                    const auto refill = surface->stencilClearGeneration != 0u && surface->stencilClearValue == value && surface->stencilFillNote == 0u && recorder != nullptr ? fillNoteAfter(*recorder, plane, surface->stencilFillFloor, *value * 0x01010101u) : 0u;
                    const auto priorFloor = surface->stencilFillFloor;
                    const auto before = surface->PendingClearAspects();
                    if (refill != 0u) surface->stencilFillNote = refill;
                    else {
                        surface->stencilClearGeneration = surface->collectMappedWrites(plane);
                        surface->stencilClearValue = *value;
                        surface->stencilFillNote = recorder != nullptr ? newestFillNote(*recorder, plane, priorFloor, *value * 0x01010101u) : 0u;
                        surface->stencilFillFloor = recorder != nullptr ? recorder->NewestWriteNote(plane.address, plane.bytes) : 0u;
                        surface->stencilStored = GuestMemory::StoredAllSince_nid_no_patch(plane.address, plane.bytes, plane.generation);
                    }
                    surface->NoteClearRaised(before);
                }
            }
        }
        const bool overlaps = target.samples != 1u && target.htileAddress != 0u && address < target.htileAddress + DepthHtileBytes(target) && target.htileAddress < address + bytes;
        if (overlaps && htileUnmapped) continue;
        if (overlaps && surface->samplingActive && HtileFillCovers(target, address, bytes)) {
            const auto& metadata = surface->sampling.initial[1];
            if (!GuestMemory::Accessible(reinterpret_cast<const void*>(metadata.address), metadata.bytes) || !GuestMemory::Watched(metadata.address, metadata.bytes)) surface->sampling.Refuse("native multisample depth metadata fill over unwatched memory is not implemented");
            else {
                const auto* recorder = RecorderFor(surface->context);
                const auto refill = surface->clearGeneration != 0u && surface->clearPattern == pattern && surface->clearFillNote == 0u && recorder != nullptr ? fillNoteAfter(*recorder, metadata, surface->clearFillFloor, pattern) : 0u;
                const auto priorFloor = surface->clearFillFloor;
                const auto before = surface->PendingClearAspects();
                if (surface->clearPending || (surface->clearGeneration != 0u && !surface->clearPattern.has_value())) {
                    surface->clearPending = false;
                    surface->clearCompletionQueued = false;
                    surface->clearGeneration = 0u;
                    surface->clearAspects = 0u;
                    surface->clearFillNote = 0u;
                    surface->clearFillFloor = 0u;
                    surface->clearStored = false;
                }
                if (auto* planeRecorder = RecorderFor(surface->context); planeRecorder != nullptr) {
                    for (std::size_t index = 0u; index < surface->sampling.initial.size(); ++index) {
                        const auto& plane = surface->sampling.initial[index];
                        if (index != 1u && planeRecorder->PendingWriteOverlaps(plane.address, plane.bytes)) planeRecorder->SyncThrough(plane.address, plane.bytes);
                    }
                }
                surface->clearPlaneGeneration = {};
                surface->clearPlaneGeneration[0] = surface->collectMappedWrites(surface->sampling.initial[0]);
                if (target.htileStencil && surface->sampling.initial.size() > 2u) surface->clearPlaneGeneration[2] = surface->collectMappedWrites(surface->sampling.initial[2]);
                if (refill != 0u) surface->clearFillNote = refill;
                else {
                    surface->clearGeneration = GuestMemory::CollectWritesUncached(metadata.address, metadata.bytes);
                    surface->clearAspects = VK_IMAGE_ASPECT_DEPTH_BIT | (target.htileStencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0u);
                    surface->clearPattern = pattern;
                    surface->clearFillNote = recorder != nullptr ? newestFillNote(*recorder, metadata, priorFloor, pattern) : 0u;
                    surface->clearFillFloor = recorder != nullptr ? recorder->NewestWriteNote(metadata.address, metadata.bytes) : 0u;
                    surface->clearStored = GuestMemory::StoredAllSince_nid_no_patch(metadata.address, metadata.bytes, metadata.generation);
                }
                surface->NoteClearRaised(before);
            }
            continue;
        }
        if (overlaps) {
            surface->sampling.Refuse("native multisample depth metadata fill transition is not implemented");
            if (!HtileFillCovers(target, address, bytes)) surface->htilePartlyFilled = true;
        }
        if (HtileFillCovers(htile, address, bytes)) {
            const VkImageAspectFlags written = VK_IMAGE_ASPECT_DEPTH_BIT | (htile.htileStencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0u);
            surface->ForgetClear(written);
            surface->NoteHtileClear(HtileFillClears(pattern, htile.htileStencil));
            continue;
        }
        if (target.samples != 1) continue;
        if (const auto depth = planeFillDepth(target, address, bytes, pattern)) surface->NotePlaneFill(VK_IMAGE_ASPECT_DEPTH_BIT, *depth, 0);
        if (PlaneFillCovers(target.stencilAddress, DepthPlaneBytes(target, 1u), address, bytes)) {
            if (const auto stencil = StencilFillValue(pattern)) surface->NotePlaneFill(VK_IMAGE_ASPECT_STENCIL_BIT, 0.0f, *stencil);
        }
    }
}

std::size_t DiscardFilledDepthPlanes(std::uint64_t address, std::size_t bytes, std::uint32_t pattern) {
    if (bytes == 0 || !overlapsStalePlane(address, address + bytes)) return 0;
    std::lock_guard lock(surfacesMutex());
    std::size_t discarded = 0;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> remaining;
    for (const auto& surface : surfaces()) {
        if (surface->stencilStale) remaining.push_back(staleStencilRange(*surface));
        if (!surface->AnyStale()) continue;
        const auto& target = surface->target;
        const auto plane = stalePlaneRange(*surface);
        const auto depth = surface->active->load(std::memory_order_acquire) ? planeFillDepth(target, address, bytes, pattern) : std::nullopt;
        if (!surface->syncing && depth.has_value() && PlaneFillCovers(plane.first, plane.second - plane.first, address, bytes)) {
            surface->ClearStale();
            surface->NotePlaneFill(VK_IMAGE_ASPECT_DEPTH_BIT, *depth, 0);
            ++discarded;
        }
        if (surface->AnyStale()) remaining.push_back(plane);
    }
    if (discarded == 0) return 0;
    auto& planes = stalePlanes();
    std::lock_guard staleLock(planes.mutex);
    planes.ranges = std::move(remaining);
    publishStaleHull(planes);
    return discarded;
}

bool NativeStencilPlaneOver(std::uint64_t address, std::size_t bytes) {
    std::lock_guard lock(surfacesMutex());
    return std::ranges::any_of(surfaces(), [&](const auto& surface) {
        const auto* plane = surface->active->load(std::memory_order_acquire) ? surface->SeparateStencilPlane() : nullptr;
        return plane != nullptr && address < plane->address + plane->bytes && plane->address < address + bytes;
    });
}

void NoteDepthRenderControl(const DepthRenderControl& draw) {
    std::lock_guard gpu(GuestMemory::GpuMutex());
    std::lock_guard lock(surfacesMutex());
    for (const auto& surface : surfaces()) {
        if (!surface->active->load(std::memory_order_acquire) || surface->target.samples == 1u || surface->target.samples != draw.samples || surface->target.address != draw.address) continue;
        surface->renderControl = draw.control;
        const bool depthExpand = (draw.control & 0x40u) != 0u;
        const bool stencilExpand = (draw.control & 0x20u) != 0u;
        if (depthExpand && (stencilExpand || surface->target.stencilAddress == 0u)) surface->expanded = true;
        else if ((draw.control & 3u) != 0u) surface->expanded = false;
    }
}

bool DepthRenderControlDrains(const DepthRenderControl& draw) {
    if (draw.samples == 1u) return false;
    if ((draw.control & 0x40u) != 0u) return true;
    if ((draw.control & 3u) == 0u) return false;
    std::lock_guard lock(surfacesMutex());
    return std::any_of(surfaces().begin(), surfaces().end(), [&](const auto& surface) { return surface->active->load(std::memory_order_acquire) && surface->target.samples == draw.samples && surface->target.address == draw.address; });
}

bool DepthSurfaceAt(const Context& context, std::span<const std::uint32_t> words, const GuestTextureResource& resource) {
    std::lock_guard lock(surfacesMutex());
    const auto* found = planeSurface(context.device, resource.baseAddress);
    if (found == nullptr) return false;
    const auto& target = found->target;
    if (resource.width != target.extent.width || resource.height != target.extent.height) return false;
    const bool stencil = target.stencilAddress != 0 && target.stencilAddress == resource.baseAddress;
    const bool d16 = target.format == VK_FORMAT_D16_UNORM || target.format == VK_FORMAT_D16_UNORM_S8_UINT;
    const auto expected = stencil ? VK_FORMAT_R8_UINT : d16 ? VK_FORMAT_R16_UNORM : VK_FORMAT_R32_SFLOAT;
    const bool depthBits = !stencil && words.size() >= 4 && ShaderRecompiler::DepthBitsTextureWidth(words[1], words[3]) == (d16 ? 16u : 32u);
    const bool raw16 = !stencil && d16 && singleComponent(ResolveTextureFormat(resource.format), 2u);
    return ResolveTextureFormat(resource.format) == expected || depthBits || raw16;
}

bool DepthSurfaceMayServeSampled(const Context& context, const GuestTextureResource& resource, bool hasStorageSource) {
    std::lock_guard lock(surfacesMutex());
    const auto* found = planeSurface(context.device, resource.baseAddress);
    if (found == nullptr) return false;
    if (found->samplingActive && found->clearGeneration != 0u && found->clearCompletionQueued && found->sampling.refusal.empty()) return true;
    const auto& base = found->target;
    if (base.samples != 1u) return true;
    const bool d16 = base.format == VK_FORMAT_D16_UNORM || base.format == VK_FORMAT_D16_UNORM_S8_UINT;
    if (d16 && hasStorageSource) return true;
    const bool stencil = base.stencilAddress != 0 && resource.baseAddress == base.stencilAddress;
    if (stencil) return BytesPerElement(resource.format) == 1u;
    if (resource.dimension == TextureDimension::k2DMsaa) return false;
    const bool exact = resource.width == base.extent.width && resource.height == base.extent.height;
    const bool cropped = !exact && base.gcn && found->hostFormat == base.format && (resource.gcnPitch == 0 || resource.gcnPitch == base.extent.width) && resource.width <= base.extent.width && resource.height <= base.extent.height && resource.baseArray == 0 && resource.lastLevel == 0 && resource.dimension == TextureDimension::k2D;
    if ((!exact && !cropped) || resource.baseLevel != 0) return false;
    const auto format = ResolveTextureFormat(resource.format);
    const bool integer = d16 && format == VK_FORMAT_R16_UINT;
    const bool depthBitsCandidate = format == (d16 ? VK_FORMAT_R16_UINT : VK_FORMAT_R32_UINT) || (!d16 && format == VK_FORMAT_R32_SINT);
    return format == (d16 ? VK_FORMAT_R16_UNORM : VK_FORMAT_R32_SFLOAT) || integer || depthBitsCandidate;
}

namespace {

std::vector<LayeredSlice> layeredSlices(const Context& context, const LayeredDepthStorage& storage) {
    const auto& base = storage.base;
    std::vector<LayeredSlice> slices;
    for (std::uint32_t layer = storage.firstLayer; layer < storage.layers; ++layer) {
        const auto address = base.address + static_cast<std::uint64_t>(layer) * storage.layerPitchBytes;
        auto* slice = depthSlice(context.device, address, base);
        if (slice != nullptr && slice->target.samples == 1) slices.push_back({slice, layer});
    }
    return slices;
}

std::shared_ptr<StorageTexture> layeredDepthStorage(const Context& context, DepthSurface& surface, const GuestTextureResource& resource, std::uint32_t mip) {
    auto target = surface.target;
    target.address = resource.baseAddress;
    const auto layers = resource.depthOrLastArray + 1u;
    const bool d16 = target.format == VK_FORMAT_D16_UNORM || target.format == VK_FORMAT_D16_UNORM_S8_UINT;
    const auto bytesPerTexel = d16 ? 2u : 4u;
    surface.RequireStorable(resource);
    const auto geometry = DescribeSurface(resource);
    Require(!geometry.levelMajor, "depth planes of a PS4 layered surface with several mip levels (stored level by level) are not implemented");
    for (auto layer = resource.baseArray; layer < layers; ++layer) {
        const auto* slice = depthSlice(context.device, resource.baseAddress + geometry.GuestLayerOffset(layer), target);
        if (slice != nullptr && !readsPlaneLayout(*slice, resource, layer, VK_IMAGE_ASPECT_DEPTH_BIT)) return nullptr;
    }
    const std::tuple key{context.device, resource.baseAddress, resource.width, resource.height, layers, resource.format, static_cast<int>(resource.tileMode), static_cast<int>(resource.dimension), resource.baseArray, resource.pipeBankXor, target.format};
    auto found = layeredStorages().find(key);
    if (found == layeredStorages().end()) found = layeredStorages().emplace(key, std::make_unique<LayeredDepthStorage>(context, resource, target, bytesPerTexel, resource.baseArray, layers)).first;
    else static_cast<void>(found->second->storage->Refresh());
    auto& entry = found->second;
    const auto slices = layeredSlices(context, *entry);
    for (const auto& slice : slices) slice.surface->ApplyFastClear();
    entry->Copy(slices, true);
    return entry->storage;
}

}

std::shared_ptr<StorageTexture> DepthSurfaceStorage(const Context& context, std::span<const std::uint32_t> words, const GuestTextureResource& resource, std::uint32_t mip) {
    if (mip != 0 || resource.baseLevel != 0) return nullptr;
    auto& unclaimed = ThreadScratch<UnclaimedAddresses, UnclaimedAddressesTag>();
    if (unclaimed.Holds(context.device, resource.baseAddress, surfacesSerial.load(std::memory_order_acquire))) return nullptr;
    storageScans.fetch_add(1, std::memory_order_relaxed);
    std::lock_guard lock(surfacesMutex());
    const auto serial = surfacesSerial.load(std::memory_order_acquire);
    auto* found = planeSurface(context.device, resource.baseAddress);
    if (found == nullptr) {
        unclaimed.Remember(context.device, resource.baseAddress, serial);
        return nullptr;
    }
    auto& surface = *found;
    const bool stencil = surface.target.stencilAddress != 0 && surface.target.stencilAddress == resource.baseAddress;
    if (!readsPlaneLayout(surface, resource, 0, stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_DEPTH_BIT)) return nullptr;
    if (stencil || resource.dimension != TextureDimension::k2DArray || (resource.baseArray == 0 && resource.depthOrLastArray == 0)) return surface.Storage(words, resource, mip);
    if (!surface.StorageViewMatches(words, resource)) return nullptr;
    return layeredDepthStorage(context, surface, ViewedArrayWindow(resource, true), mip);
}

DepthCopySourceScope::DepthCopySourceScope(bool active) : previous(depthCopySourceActive) {
    depthCopySourceActive = active;
}

DepthCopySourceScope::~DepthCopySourceScope() {
    depthCopySourceActive = previous;
}

std::array<std::uint32_t, 8> DepthCopySourceWords(const DepthTarget& target, bool stencil) {
    const bool multisampled = target.samples != 1u;
    const bool swizzled = target.depthSwizzle == XorSwizzleMode(TextureTileMode::kZ64KBX);
    const auto planeXor = multisampled || !swizzled ? target.pipeBankXor : (stencil ? stencilResource(target) : mirrorResource(target)).pipeBankXor;
    const auto base = ((stencil ? target.stencilAddress : target.address) | planeXor) >> 8u;
    const auto metadata = multisampled && !stencil ? target.htileAddress >> 8u : 0u;
    const auto count = static_cast<std::uint32_t>(std::countr_zero(target.samples));
    const auto width = target.extent.width - 1u, height = target.extent.height - 1u;
    const auto type = multisampled ? 14u : 9u;
    const auto word6 = (multisampled && !stencil && target.iterate256 ? 1u << 10u : 0u) | (multisampled && !stencil && target.htilePipeAligned ? 1u << 19u : 0u) | (metadata != 0 ? 1u << 21u : 0u) | (static_cast<std::uint32_t>(metadata & 255u) << 24u);
    return {static_cast<std::uint32_t>(base), static_cast<std::uint32_t>((base >> 32u) & 255u) | ((stencil ? 5u : 22u) << 20u) | ((width & 3u) << 30u), (width >> 2u) | (height << 14u), (type << 28u) | (target.depthSwizzle << 20u) | (count << 16u) | 0x204u, 0u, count << 4u, word6, static_cast<std::uint32_t>(metadata >> 8u)};
}

bool DepthSurfaceStoreBack(const Context& context, const StorageTexture& storage, bool wholePlaneWritten) {
    std::lock_guard lock(surfacesMutex());
    for (auto& [key, entry] : layeredStorages()) {
        if (std::get<0>(key) != context.device || entry->storage.get() != &storage) continue;
        const auto slices = layeredSlices(context, *entry);
        entry->Copy(slices, false);
        for (const auto& slice : slices) {
            slice.surface->replacementClear &= ~VK_IMAGE_ASPECT_DEPTH_BIT;
            slice.surface->written = ++depthWrites;
            slice.surface->NoteHostWrite();
        }
        return true;
    }
    const DepthSurface* backing = nullptr;
    for (const auto& surface : surfaces()) {
        if (!surface->active->load(std::memory_order_acquire) || surface->context.device != context.device || !surface->StoreBack(storage)) continue;
        backing = surface.get();
        break;
    }
    const DepthSurface* newest = nullptr;
    if (backing == nullptr) {
        const auto found = std::find_if(surfaces().rbegin(), surfaces().rend(), [&](const auto& surface) { return surface->context.device == context.device && surface->active->load(std::memory_order_acquire) && surface->Covers(storage); });
        if (found != surfaces().rend()) newest = found->get();
        const auto* owner = planeSurface(context.device, storage.Descriptor().baseAddress);
        const auto layered = [](const DepthSurface& surface) { return surface.target.samples == 1u && surface.owned != nullptr; };
        if (newest != nullptr && owner != nullptr && owner->Covers(storage) && (layered(*owner) || layered(*newest))) newest = owner;
    }
    bool stored = backing != nullptr;
    for (const auto& surface : surfaces()) {
        if (surface.get() == backing || surface->context.device != context.device || !surface->active->load(std::memory_order_acquire)) continue;
        if (backing != nullptr || wholePlaneWritten || surface.get() == newest) stored = surface->StoreBackCovering(storage, surface.get() != newest && !wholePlaneWritten) || stored;
    }
    return stored;
}

bool DepthSurfaceAt(std::uint64_t address) {
    std::lock_guard lock(surfacesMutex());
    return std::ranges::any_of(livePlanes().At(address), [](const auto& plane) { return plane.surface->active->load(std::memory_order_acquire); });
}

bool Depth16SurfaceAt(std::uint64_t address) {
    std::lock_guard lock(surfacesMutex());
    return std::ranges::any_of(livePlanes().At(address), [](const auto& plane) {
        const auto format = plane.surface->target.format;
        return (format == VK_FORMAT_D16_UNORM || format == VK_FORMAT_D16_UNORM_S8_UINT) && plane.surface->active->load(std::memory_order_acquire);
    });
}

bool DepthSurfaceOverlaps(VkDevice device, std::uint64_t address, std::uint64_t bytes) {
    std::lock_guard lock(surfacesMutex());
    return livePlanes().AnyOverlapping(address, address + bytes, [&](const auto& plane) { return plane.surface->active->load(std::memory_order_acquire) && plane.surface->context.device == device; });
}

void RetireDepthSurfaces(VkDevice device, std::uint64_t address, std::uint64_t bytes) {
    std::lock_guard gpu(GuestMemory::GpuMutex());
    std::lock_guard lock(surfacesMutex());
    std::vector<LivePlane> overlapping;
    livePlanes().AnyOverlapping(address, address + bytes, [&](const auto& plane) {
        if (plane.surface->context.device == device) overlapping.push_back(plane);
        return false;
    });
    std::ranges::sort(overlapping, {}, &LivePlane::order);
    for (const auto& plane : overlapping) {
        auto* surface = plane.surface;
        if (surface->retired) continue;
        const auto replaced = [&](std::uint64_t begin, std::uint64_t end) { return address <= begin && end <= address + bytes; };
        const auto [stencilBegin, stencilEnd] = staleStencilRange(*surface);
        retireReplaced(*surface, replaced(surface->target.address, surface->DepthEnd()), replaced(stencilBegin, stencilEnd));
    }
}

namespace {

bool sixteenBitDepth(VkFormat format) {
    return format == VK_FORMAT_D16_UNORM || format == VK_FORMAT_D16_UNORM_S8_UINT;
}

GuestTextureResource depthPlaneView(std::uint64_t address, const DepthTarget& target, VkFormat format) {
    GuestTextureResource plane{};
    plane.baseAddress = address;
    plane.width = target.extent.width;
    plane.height = target.extent.height;
    plane.mipCount = 1;
    plane.tileMode = TextureTileMode::kZ64KBX;
    plane.dimension = TextureDimension::k2D;
    plane.format = FindGuestColorTargetFormat(format, format == VK_FORMAT_R8_UINT ? 1u : format == VK_FORMAT_R16_UNORM ? 2u : 4u).value();
    plane.dstSelX = 4;
    plane.dstSelY = 5;
    plane.dstSelZ = 6;
    plane.dstSelW = 7;
    plane.pipeBankXor = planeSliceXor(plane, target.firstSlice);
    return plane;
}

void recordPlaneClear(const Context& context, const std::shared_ptr<StorageTexture>& plane, float depth) {
    auto* recorder = Recorder::Active();
    Require(recorder != nullptr, "depth plane clears need an active recorder");
    const auto commands = recorder->Commands(PassBreak::Fill);
    recorder->Keep(plane);
    const auto timing = recorder->BeginGpuTiming(Recorder::CommandClass::FillClear);
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    VkClearColorValue clear{};
    clear.float32[0] = depth;
    const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    context.Function<PFN_vkCmdClearColorImage>("vkCmdClearColorImage")(commands, plane->Image(), VK_IMAGE_LAYOUT_GENERAL, &clear, 1, &range);
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
    Recorder::CountBarriers(Recorder::CommandClass::FillClear, 2);
    recorder->EndGpuTiming(timing, plane->GuestBytes());
}

void recordPlaneCopy(const Context& context, const std::shared_ptr<StorageTexture>& source, const std::shared_ptr<StorageTexture>& destination, VkExtent2D extent) {
    auto* recorder = Recorder::Active();
    Require(recorder != nullptr, "depth plane copies need an active recorder");
    const auto commands = recorder->Commands(PassBreak::Copy);
    recorder->Keep(source);
    recorder->Keep(destination);
    const auto timing = recorder->BeginGpuTiming(Recorder::CommandClass::Copy);
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
    VkImageCopy region{};
    region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.dstSubresource = region.srcSubresource;
    region.extent = {extent.width, extent.height, 1};
    if (source->IsScaled() || destination->IsScaled()) {
        const auto from = source->IsScaled() ? source->HostExtent() : extent;
        const auto to = destination->IsScaled() ? destination->HostExtent() : extent;
        VkImageBlit blit{};
        blit.srcSubresource = region.srcSubresource;
        blit.srcOffsets[1] = {static_cast<std::int32_t>(from.width), static_cast<std::int32_t>(from.height), 1};
        blit.dstSubresource = region.dstSubresource;
        blit.dstOffsets[1] = {static_cast<std::int32_t>(to.width), static_cast<std::int32_t>(to.height), 1};
        context.Function<PFN_vkCmdBlitImage>("vkCmdBlitImage")(commands, source->Image(), VK_IMAGE_LAYOUT_GENERAL, destination->Image(), VK_IMAGE_LAYOUT_GENERAL, 1, &blit, VK_FILTER_NEAREST);
    } else {
        context.Function<PFN_vkCmdCopyImage>("vkCmdCopyImage")(commands, source->Image(), VK_IMAGE_LAYOUT_GENERAL, destination->Image(), VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    }
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
    Recorder::CountBarriers(Recorder::CommandClass::Copy, 2);
    recorder->EndGpuTiming(timing, destination->GuestBytes());
}

}

void RunDepthExpandPass(const Context& context, const DepthExpandPass& pass) {
    const auto& source = pass.source;
    const auto failure = [&](std::uint64_t destination, const char* what) {
        char text[288];
        std::snprintf(text, sizeof(text), "AGC graphics: an out-of-place DB expand from 0x%llx (%ux%u) to 0x%llx %s is not implemented", static_cast<unsigned long long>(source.address), source.extent.width, source.extent.height, static_cast<unsigned long long>(destination), what);
        return std::runtime_error(text);
    };
    const bool d16 = sixteenBitDepth(source.format);
    for (const bool stencil : {false, true}) {
        const auto address = stencil ? pass.stencilDestination : pass.destination;
        if (address == 0) continue;
        const std::uint32_t bytesPerTexel = stencil ? 1u : d16 ? 2u : 4u;
        const auto [blockWidth, blockHeight] = DepthBlockExtent(bytesPerTexel);
        const std::array<WrittenStorageExtent, 1> extents{{{address, source.extent.width, source.extent.height, bytesPerTexel, {65536u, blockWidth, blockHeight}, (source.extent.width + blockWidth - 1u) / blockWidth}}};
        {
            std::lock_guard lock(surfacesMutex());
            if (planeSurface(context.device, address) == nullptr) continue;
            if (stencil && std::any_of(surfaces().begin(), surfaces().end(), [&](const auto& surface) { return surface->context.device == context.device && !surface->retired && surface->target.stencilAddress == address && (surface->AnyStale() || !mirrorable(surface->target)); })) throw failure(address, "into the stencil plane of a live depth surface whose host-only depth it does not write");
        }
        RetireCoveredDepthSurfaces(context.device, {}, extents);
        std::lock_guard lock(surfacesMutex());
        if (planeSurface(context.device, address) != nullptr) throw failure(address, "into a live depth surface it does not cover");
    }
    expandsRun.fetch_add(1, std::memory_order_relaxed);
    bool copied = false;
    bool synced = false;
    for (const bool stencil : {false, true}) {
        const auto address = stencil ? pass.stencilDestination : pass.destination;
        if (address == 0) continue;
        const auto planeFormat = stencil ? VK_FORMAT_R8_UINT : d16 ? VK_FORMAT_R16_UNORM : VK_FORMAT_R32_SFLOAT;
        const auto destination = CachedStorageSurface(context, depthPlaneView(address, source, planeFormat));
        if (destination == nullptr) throw failure(address, "without a storage image of the write base");
        const ExpandKey key{context.device, address};
        enum class Read { Surface, Clear, GuestBytes } read = Read::Surface;
        ExpandWrite wrote;
        {
            std::lock_guard lock(surfacesMutex());
            const auto owner = depthOwners().find({context.device, source.address});
            bool ownerOfOtherLayout = false;
            if (owner != depthOwners().end()) {
                const auto& other = owner->second.surface->target;
                if (sixteenBitDepth(other.format) == d16 && owner->second.surface->hostFormat == other.format && other.samples == 1 && (other.extent.width != source.extent.width || other.extent.height != source.extent.height || !samePlaneLayout(other, source, stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_DEPTH_BIT))) ownerOfOtherLayout = true;
            }
            if (owner != depthOwners().end() && !ownerOfOtherLayout) {
                auto* surface = owner->second.surface;
                const auto& target = surface->target;
                if (sixteenBitDepth(target.format) != d16 || surface->hostFormat != target.format || target.samples != 1 || target.extent.width != source.extent.width || target.extent.height != source.extent.height) throw failure(address, "from a depth surface of another extent, format or sample count");
                if (stencil && target.stencilAddress != source.stencilAddress) throw failure(address, "of a stencil plane its depth surface does not hold");
                if (!std::exchange(synced, true)) {
                    if (mirrorable(target)) surface->SyncFromMemory(mirrorResource(target));
                    if (surface->StencilMirrorable()) surface->SyncStencilFromMemory(stencilResource(target));
                }
                surface->ApplyFastClear();
                const auto last = expandWrites().find(key);
                if (last != expandWrites().end() && last->second.source == surface && last->second.written == surface->written && last->second.destination.lock() == destination && last->second.version == destination->Version()) continue;
                if (stencil) surface->CopyStencilTo(destination);
                else surface->CopyDepthTo(destination);
                wrote.source = surface;
                wrote.written = surface->written;
            } else {
                read = !stencil && findClearedHtile(source) != clearedHtiles().end() ? Read::Clear : Read::GuestBytes;
            }
        }
        if (read == Read::Clear) recordPlaneClear(context, destination, source.clearDepth);
        if (read == Read::GuestBytes) {
            const auto plane = CachedStorageSurface(context, depthPlaneView(stencil ? source.stencilAddress : source.address, source, planeFormat));
            if (plane == nullptr) throw failure(address, "without a storage image of the read base");
            recordPlaneCopy(context, plane, destination, source.extent);
        }
        destination->MarkDirty();
        wrote.destination = destination;
        wrote.version = destination->Version();
        {
            std::lock_guard lock(surfacesMutex());
            expandWrites()[key] = std::move(wrote);
            unstoredExpands()[key] = static_cast<std::size_t>(destination->GuestBytes());
        }
        copied = true;
        static bool reported[2][3] = {};
        if (!std::exchange(reported[stencil ? 1 : 0][static_cast<int>(read)], true)) {
            const auto from = static_cast<unsigned long long>(stencil ? source.stencilAddress : source.address);
            const auto written = static_cast<unsigned long long>(address);
            if (read == Read::Surface) std::fprintf(stderr, "[gpu] DB expand: the %s plane of 0x%llx (%ux%u) is written at 0x%llx\n", stencil ? "stencil" : "depth", from, source.extent.width, source.extent.height, written);
            else std::fprintf(stderr, "[gpu] DB expand: 0x%llx (%ux%u) has no depth surface; %s written at 0x%llx\n", from, source.extent.width, source.extent.height, read == Read::Clear ? "DB_DEPTH_CLEAR (an HTILE clear is pending) is" : "its guest bytes are", written);
        }
    }
    if (!copied) expandsSkipped.fetch_add(1, std::memory_order_relaxed);
}

void StoreDepthExpandWrites(const Context& context) {
    std::vector<std::pair<std::uint64_t, std::size_t>> planes;
    {
        std::lock_guard lock(surfacesMutex());
        auto& unstored = unstoredExpands();
        for (auto entry = unstored.begin(); entry != unstored.end();) {
            if (entry->first.first != context.device) {
                ++entry;
                continue;
            }
            planes.emplace_back(entry->first.second, entry->second);
            entry = unstored.erase(entry);
        }
    }
    std::vector<std::pair<std::uint64_t, std::size_t>> kept;
    for (const auto& [address, bytes] : planes) {
        if (HostImportOverlaps(context, address, bytes) && StorageTexture::FlushPending(address, bytes, nullptr, "DB expand")) {
            expandsStored.fetch_add(1, std::memory_order_relaxed);
            continue;
        }
        const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> range{{{address, address + bytes}}};
        if (StorageTexture::AnyPendingOverlaps(range)) kept.emplace_back(address, bytes);
    }
    if (kept.empty()) return;
    std::lock_guard lock(surfacesMutex());
    for (const auto& [address, bytes] : kept) unstoredExpands().try_emplace({context.device, address}, bytes);
}

DepthExpandStatistics DepthExpandCounts() {
    return {expandsRun.load(std::memory_order_relaxed), expandsSkipped.load(std::memory_order_relaxed), expandsStored.load(std::memory_order_relaxed)};
}

void RetireCoveredDepthSurfaces(VkDevice device, std::span<const std::pair<std::uint64_t, std::uint64_t>> written, std::span<const WrittenStorageExtent> extents) {
    std::lock_guard gpu(GuestMemory::GpuMutex());
    std::lock_guard lock(surfacesMutex());
    for (const auto& surface : surfaces()) {
        if (surface->context.device != device || surface->retired || !surface->CoveredBy(written, extents)) continue;
        retireReplaced(*surface, surface->PlaneCoveredBy(false, written, extents), surface->PlaneCoveredBy(true, written, extents));
        if (surface->target.samples == 1u || !surface->samplingActive || surface->hostWritten->load(std::memory_order_acquire)) continue;
        std::unique_lock guardLock(depthGuardMutex());
        surface->active->store(false, std::memory_order_release);
        std::erase_if(depthGuards(), [&](const auto& range) { return range.active == surface->active; });
        anyDepthGuard().store(!depthGuards().empty(), std::memory_order_release);
    }
}

bool MultisampleDepthCopyWorks(const Context& context, VkFormat format, std::uint32_t samples) {
    if (context.detiler == nullptr) return false;
    const std::pair key{format, samples};
    auto& probes = context.depthSampleCopyProbes;
    const auto cached = std::find_if(probes.begin(), probes.end(), [&](const auto& entry) { return entry.first == key; });
    if (cached != probes.end()) return cached->second;
    constexpr VkImageUsageFlags depthUsage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    VkImageFormatProperties properties{};
    if (context.imageFormatProperties == nullptr || context.imageFormatProperties(context.physical, format, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, depthUsage, 0u, &properties) != VK_SUCCESS || (properties.sampleCounts & samples) == 0u) return false;
    if (auto* recorder = RecorderFor(context)) recorder->Sync();
    constexpr VkExtent3D extent{2u, 2u, 1u};
    const auto elements = extent.width * extent.height * samples;
    const auto bytes = elements * sizeof(float);
    const auto color = MakeProbeImage(context, VK_FORMAT_R32_SFLOAT, extent, samples, copiedSampleUsage, importedSampleFlags);
    const auto depth = MakeProbeImage(context, format, extent, samples, depthUsage);
    Texture source(context, color->image, VK_FORMAT_R32_UINT, VK_IMAGE_ASPECT_COLOR_BIT, {}, VK_IMAGE_VIEW_TYPE_2D_ARRAY, 0u, color, VK_IMAGE_USAGE_STORAGE_BIT);
    Texture destination(context, depth->image, format, VK_IMAGE_ASPECT_DEPTH_BIT, {}, VK_IMAGE_VIEW_TYPE_2D_ARRAY, 0u, depth, VK_IMAGE_USAGE_SAMPLED_BIT);
    Buffer input(context, bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    Buffer output(context, bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    for (std::uint32_t index = 0; index < elements; ++index) {
        const float value = static_cast<float>(index + 1u) / static_cast<float>(elements + 1u);
        std::memcpy(input.Bytes().data() + index * sizeof(float), &value, sizeof(value));
    }
    CommandBatch batch(context);
    const auto commands = batch.Handle();
    std::array<VkImageMemoryBarrier, 2> barriers{};
    for (auto& barrier : barriers) {
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    }
    barriers[0].dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    barriers[0].image = color->image;
    barriers[0].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    barriers[1].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barriers[1].image = depth->image;
    barriers[1].subresourceRange = {static_cast<VkImageAspectFlags>(VK_IMAGE_ASPECT_DEPTH_BIT | (HasStencil(format) ? VK_IMAGE_ASPECT_STENCIL_BIT : 0u)), 0, 1, 0, 1};
    context.Resolved(&DeviceFunctions::cmdPipelineBarrier, "vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, barriers.size(), barriers.data());
    const VkClearDepthStencilValue clear{1.0f, 0u};
    context.Function<PFN_vkCmdClearDepthStencilImage>("vkCmdClearDepthStencilImage")(commands, depth->image, VK_IMAGE_LAYOUT_GENERAL, &clear, 1, &barriers[1].subresourceRange);
    context.detiler->DispatchMultisampleImage(commands, sizeof(float), input.Handle(), 0u, bytes, source.View(), extent.width, extent.height, 1u, samples, 0u, elements);
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
    const VkImageCopy copy{{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {}, {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1}, {}, extent};
    context.Function<PFN_vkCmdCopyImage>("vkCmdCopyImage")(commands, color->image, VK_IMAGE_LAYOUT_GENERAL, depth->image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    context.detiler->DispatchMultisampleReadback(commands, VK_FORMAT_D32_SFLOAT, output.Handle(), 0u, bytes, destination.View(), extent.width, extent.height, 1u, samples, 0u, elements);
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
    batch.SubmitAndWait();
    output.Invalidate();
    const bool works = std::memcmp(input.Bytes().data(), output.Bytes().data(), bytes) == 0;
    probes.emplace_back(key, works);
    return works;
}

bool DirectDepthCopy(const Context& context, VkFormat depthFormat, VkImageAspectFlagBits aspect, VkFormat colorFormat) {
    if (!context.maintenance8 || !directDepthCopy.load(std::memory_order_relaxed)) return false;
    const auto bytes = aspectCopyBytes(depthFormat, aspect);
    return bytes != 0 && singleComponent(colorFormat, bytes);
}

std::uint64_t DirectDepthCopyCount() {
    return directDepthCopies.load(std::memory_order_relaxed);
}

void SetDirectDepthCopy(bool enabled) {
    directDepthCopy.store(enabled && std::getenv("APS5_NO_DIRECT_DEPTH_COPY") == nullptr, std::memory_order_relaxed);
}

void SetDepthTransferPasses(bool enabled) {
    depthTransferPasses.store(enabled && std::getenv("APS5_NO_DEPTH_TRANSFER_PASS") == nullptr, std::memory_order_relaxed);
}

std::uint64_t DepthTransferPassCount() {
    return depthTransferPassCount.load(std::memory_order_relaxed);
}

std::uint64_t ArmedHtileDepthClearCount() {
    return armedHtileClears.load(std::memory_order_relaxed);
}

std::uint64_t DiscardedHtileDepthClearCount() {
    return discardedHtileClears.load(std::memory_order_relaxed);
}

std::uint32_t PendingHtileDepthClearDispatches(std::uint64_t htileAddress) {
    std::lock_guard lock(surfacesMutex());
    std::uint32_t pending = 0u;
    for (const auto& surface : surfaces()) {
        if (surface->active->load(std::memory_order_acquire) && surface->target.htileAddress == htileAddress) pending += surface->clearDispatchesPending;
    }
    return pending;
}

bool DepthUploadImage(const Context& context) {
    return context.depthUploadImage || forcedDepthUploadImage.load(std::memory_order_relaxed);
}

std::uint64_t DepthUploadCount() {
    return depthUploads.load(std::memory_order_relaxed);
}

void SetDepthUploadImage(bool enabled) {
    forcedDepthUploadImage.store(enabled && std::getenv("APS5_NO_DEPTH_UPLOAD_IMAGE") == nullptr, std::memory_order_relaxed);
}

}
