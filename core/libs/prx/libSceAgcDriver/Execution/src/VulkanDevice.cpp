#include "prx/libSceAgcDriver/Execution/include/MeshWorkGroupLimits.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileSettings.hpp"
#include "prx/libSceAgcDriver/Graphics/shaders/SplitSelect_spv.h"
#include "prx/libSceAgcDriver/Execution/include/HostStall.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libc/include/HostThread.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include "prx/libc/include/PreciseWait.hpp"
#include "prx/libSceAgcDriver/Execution/include/FrameDumpIo.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineSpecialization.hpp"
#include "PipelineSpecialization.hpp"
#include "prx/libSceAgcDriver/Graphics/include/VertexInput.hpp"
#include "prx/libSceAgcDriver/Execution/include/CaptureTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/Mutex.hpp"
#include "prx/libSceAgcDriver/Execution/include/MemoryTypes.hpp"
#include "prx/libSceAgcDriver/Execution/include/CompileBudget.hpp"
#include "prx/libSceAgcDriver/Execution/include/PipelineVariantTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/GpuIndex.hpp"
#include "BdaAbi.hpp"
#include "SplitStateAbi.hpp"
#include "ShaderDiskCache.hpp"
#if ANYPS5_ENABLE_SPIRV_TOOLS
#include "SpirvBackend/SpirvOptimizer.hpp"
#endif
#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include "prx/libSceAgcDriver/Graphics/include/CommandCheckpoints.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineLibrary.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DeferredDestruction.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/OpenXr.hpp"
#include "prx/libSceAgcDriver/Graphics/include/HeadsetQueue.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MemoryAccounting.hpp"
#include "prx/libSceAgcDriver/Execution/include/Float16ConversionProbe.hpp"
#include "prx/libSceAgcDriver/Execution/include/Float16FmaProbe.hpp"
#include "prx/libSceAgcDriver/Execution/include/Float16NanProbe.hpp"
#include "prx/libSceAgcDriver/Execution/include/FloatFlushProbe.hpp"
#include "prx/libSceAgcDriver/Execution/include/ImageViewMinLodProbe.hpp"
#include "prx/libSceAgcDriver/Execution/include/LaneOperationProbe.hpp"
#include "prx/libSceAgcDriver/Execution/include/StartupProbeCache.hpp"
#include "CacheKey.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "prx/libSceAgcDriver/Execution/include/FragmentBarycentricProbe.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTimer.hpp"
#include "prx/libSceAgcDriver/Execution/include/BdaFeatures.hpp"
#include "prx/libSceAgcDriver/Execution/include/HostReportSources.hpp"
#include "prx/libSceAgcDriver/Execution/include/HostReportVulkan.hpp"
#include "prx/libSceAgcDriver/Execution/include/Profiles.hpp"
#include "prx/libSceAgcDriver/Execution/include/BdaAtomics.hpp"
#include "prx/libSceAgcDriver/Execution/include/RasterOrderGroup.hpp"
#include "prx/libSceAgcDriver/Execution/include/DeviceFault.hpp"
#include "prx/libSceAgcDriver/Execution/include/FragmentBarycentric.hpp"
#include "prx/libSceAgcDriver/Execution/include/Float32FlushControl.hpp"
#include "prx/libSceAgcDriver/Execution/include/PipelineLinkOptimization.hpp"
#include "prx/libSceAgcDriver/Execution/include/InterlockEpilog.hpp"
#include "prx/libSceAgcDriver/Graphics/include/LabelDemand.hpp"
#include "prx/libSceAgcDriver/Execution/include/SubgroupBarrier.hpp"
#include "prx/libSceAgcDriver/Execution/include/PipelineCacheSnapshotLock.hpp"
#include "prx/libSceAgcDriver/Execution/include/TessellationPipelineCache.hpp"
#include "prx/libSceAgcDriver/Execution/include/IndexedIndirectPatches.hpp"
#include "prx/libSceAgcDriver/Execution/include/SubgroupClock.hpp"
#include "prx/libSceAgcDriver/Execution/include/ShaderDeviceProfile.hpp"
#include "prx/libSceAgcDriver/Execution/include/FrameLimit.hpp"
#include "prx/libSceAgcDriver/Execution/include/PresentMode.hpp"
#include "prx/libSceAgcDriver/Execution/include/SwapchainImages.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceOverlay.hpp"
#include "prx/libSceAgcDriver/Execution/include/KeyboardOverlay.hpp"
#include "prx/libSceAgcDriver/Execution/include/PadStatusOverlay.hpp"
#include "prx/libSceAgcDriver/Execution/include/PresentationPass.hpp"
#include "prx/libSceAgcDriver/Execution/include/PresentationScaler.hpp"
#include "prx/libSceAgcDriver/Execution/include/HmdOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/PresentationUpscaler.hpp"
#include "prx/libSceAgcDriver/Execution/include/Screenshot.hpp"
#include "prx/libSceAgcDriver/Execution/include/SubmissionSnapshots.hpp"
#include "prx/libSceAgcDriver/BootFeatureSwitches.hpp"
#include "ShaderCacheDirectory.hpp"
#include "ShaderCacheSourceVersion.hpp"
#include "ShaderDiskCache.hpp"
#include "prx/libSceAgcDriver/TraceRevision.hpp"
#include "prx/libSceAgcDriver/Execution/include/UpscaleMode.hpp"
#include "prx/libkernel/AppMetadata/include/AppMetadata.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PlaceholderImages.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DccMetadata.hpp"
#include "prx/libSceAgcDriver/Execution/include/DisplayFormat.hpp"
#include "prx/libSceAgcDriver/Execution/include/HostHdr.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/SampleOrder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/SampleZeroColor.hpp"
#include "prx/libSceAgcDriver/Graphics/include/StagedMerge.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureDetiler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GpuColorTransfer.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BufferPool.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BindlessTable.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BindlessResolvers.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureService.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureCache.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineCache.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureFormat.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/QueueSubmitter.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/RunReport.hpp"
#include "prx/libc/include/RunReportComponent.hpp"
#include "RdnaDecoder/DiagnosticSink.hpp"
#include "prx/libSceAgcDriver/Execution/include/ComputeCompileHelper.hpp"
#include "ShaderDiskCache.hpp"
#include "prx/libSceAgcDriver/Execution/include/GraphicsPipelineLibrary.hpp"
#ifdef _WIN32
#include <set>
#include <windows.h>
#include <psapi.h>
#include <sddl.h>
#else
#include <cerrno>
#include <csignal>
#include <dlfcn.h>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif
#include <atomic>
#include <chrono>
#include <charconv>
#include <condition_variable>
#include <filesystem>
#include <future>
#include <fstream>
#include <iterator>
#include <random>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <mutex>
#include <SDL_loadso.h>
#include <SDL_error.h>
#include <spirv/unified1/spirv.hpp>
#include <array>
#include <optional>
#include <algorithm>
#include <sstream>
#include <bit>
#include <cstring>
#include <deque>

namespace AgcDriver::Graphics {
std::uint32_t LastCheckpointMarkerSerial() noexcept;
std::uint32_t LastCheckpointMarkerToken() noexcept;
void TeardownCheckpointMarkers() noexcept;
void ResetCheckpointSnapshots() noexcept;
}
#include <limits>
#include <list>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <utility>

#ifndef _WIN32
extern char** environ;
#endif

namespace AgcDriver {

CompileBudget& BackgroundCompileBudget(VkDriverId driver) {
    static BackgroundCompileBudgets budgets = [] {
        const auto builds = BackgroundCompileBuildsFor(std::getenv("APS5_BACKGROUND_COMPILE_BUILDS"));
        auto memory = BackgroundCompileMemoryFor(std::thread::hardware_concurrency(), InstalledHostMemory());
        if (builds.has_value()) memory.builds = *builds;
        memory.reserve = ConfiguredCompileReserve();
        memory.headroom = HostCompileHeadroom;
        return BackgroundCompileBudgets(std::getenv("APS5_BACKGROUND_COMPILE_KIB"), std::move(memory), builds.value_or(std::numeric_limits<unsigned>::max()));
    }();
    return budgets.For(driver);
}

std::string SoftwareFallbackWarning(VkPhysicalDeviceType selectedType, std::string_view selectedName, std::string_view hardwareName, PresentationRejection rejection, bool requested) {
    if (requested || selectedType != VK_PHYSICAL_DEVICE_TYPE_CPU || hardwareName.empty() || rejection == PresentationRejection::None) return {};
    const auto reason = rejection == PresentationRejection::MissingSwapchain ? "does not support VK_KHR_swapchain" : "cannot present to this window with a graphics and compute queue";
    return "Vulkan warning: selected software device " + std::string(selectedName) + " because hardware GPU " + std::string(hardwareName) + " " + reason + "; performance may be poor";
}

SpirvShape DescribeSpirvShape(std::span<const std::uint32_t> words) {
    SpirvShape shape;
    std::size_t functionStart = 0;
    for (std::size_t cursor = 5; cursor < words.size() && (words[cursor] >> 16u) != 0u; cursor += words[cursor] >> 16u) {
        switch (words[cursor] & 0xffffu) {
            case spv::OpFunction:
                ++shape.functions;
                functionStart = cursor;
                break;
            case spv::OpFunctionEnd:
                shape.largestFunctionWords = std::max(shape.largestFunctionWords, cursor + (words[cursor] >> 16u) - functionStart);
                break;
            case spv::OpLoopMerge: ++shape.loops; break;
            case spv::OpSwitch: ++shape.switches; break;
            case spv::OpSelectionMerge: ++shape.selections; break;
            case spv::OpFunctionCall: ++shape.calls; break;
            default: break;
        }
    }
    return shape;
}

std::string ComputePipelineBuildDetails(std::uint64_t program, ComputeBuildOrigin origin, const SpirvShape& shape) {
    const char* built = origin == ComputeBuildOrigin::Ahead ? "ahead" : origin == ComputeBuildOrigin::JournalReplay ? "journal replay" : "at use";
    char text[256];
    std::snprintf(text, sizeof(text), "program 0x%llx, %s; %zu functions, largest %zu words, %zu loops, %zu switches, %zu selections, %zu calls", static_cast<unsigned long long>(program), built, shape.functions, shape.largestFunctionWords, shape.loops, shape.switches, shape.selections, shape.calls);
    return text;
}

DeviceQueuePlan PlanDeviceQueues(std::span<const VkQueueFamilyProperties> families, std::uint32_t family, bool settles, bool sparseBinding, bool presents, bool headset) {
    DeviceQueuePlan plan;
    const auto count = static_cast<std::uint32_t>(families.size());
    plan.headset = headset && family < count && families[family].queueCount >= 2;
    const auto familyQueues = family < count ? families[family].queueCount - (plan.headset ? 1u : 0u) : 0u;
    if (settles) {
        if (familyQueues >= 2) {
            plan.mainCount = 2;
            plan.settle = true;
            plan.settleFamily = family;
            plan.settleIndex = 1;
        } else {
            const auto copies = [&](std::uint32_t index) { return index != family && families[index].queueCount != 0 && (families[index].queueFlags & (VK_QUEUE_TRANSFER_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_GRAPHICS_BIT)) != 0; };
            for (std::uint32_t i = 0; i < count && !plan.settle; ++i) {
                if (copies(i) && (families[i].queueFlags & (VK_QUEUE_COMPUTE_BIT | VK_QUEUE_GRAPHICS_BIT)) == 0) plan.settle = true, plan.settleFamily = i;
            }
            for (std::uint32_t i = 0; i < count && !plan.settle; ++i) {
                if (copies(i)) plan.settle = true, plan.settleFamily = i;
            }
        }
    }
    if (presents && family < count) {
        if (const auto index = SelectPresentQueue(familyQueues, plan.mainCount)) {
            plan.present = true;
            plan.presentIndex = *index;
            plan.mainCount = *index + 1;
        }
    }
    if (plan.headset) plan.headsetIndex = plan.mainCount++;
    if (!sparseBinding) return plan;
    const auto taken = [&](std::uint32_t index) { return plan.settle && index == plan.settleFamily ? plan.settleIndex + 1 : 0u; };
    const auto binds = [&](std::uint32_t index) { return index != family && families[index].queueCount > taken(index) && (families[index].queueFlags & VK_QUEUE_SPARSE_BINDING_BIT) != 0; };
    for (std::uint32_t i = 0; i < count && plan.sparseFamily == VK_QUEUE_FAMILY_IGNORED; ++i) {
        if (binds(i) && families[i].queueFlags == VK_QUEUE_SPARSE_BINDING_BIT) plan.sparseFamily = i;
    }
    for (std::uint32_t i = 0; i < count && plan.sparseFamily == VK_QUEUE_FAMILY_IGNORED; ++i) {
        if (binds(i)) plan.sparseFamily = i;
    }
    if (plan.sparseFamily != VK_QUEUE_FAMILY_IGNORED) {
        plan.sparseIndex = taken(plan.sparseFamily);
        plan.sparseBinding = true;
    } else {
        plan.sparseBinding = family < count && (families[family].queueFlags & VK_QUEUE_SPARSE_BINDING_BIT) != 0;
    }
    return plan;
}

bool ChooseDeviceFaultVendorBinary(bool requested, bool faultSupported, bool vendorBinarySupported) noexcept {
    return requested && faultSupported && vendorBinarySupported;
}

const char* DeviceFaultVendorDumpPath() noexcept {
    const char* path = std::getenv("APS5_DUMP_DEVICE_FAULT");
    return path != nullptr && *path != '\0' ? path : nullptr;
}

bool WriteDeviceFaultVendorBinary(const char* path, const void* data, std::size_t size) noexcept {
    try {
        if (path == nullptr || *path == '\0' || (data == nullptr && size != 0)) return false;
        std::ofstream dump(path, std::ios::binary | std::ios::trunc);
        if (!dump) return false;
        if (size != 0) {
            dump.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
            if (!dump) return false;
        }
        dump.close();
        return static_cast<bool>(dump);
    } catch (...) {
        return false;
    }
}

void DumpDeviceFaultVendorBinary(VkDevice device, PFN_vkGetDeviceFaultInfoEXT faultInfo, const char* path) noexcept {
    try {
        constexpr VkDeviceSize DeviceFaultVendorBinaryLimit = 64u * 1024u * 1024u;
        if (device == VK_NULL_HANDLE || faultInfo == nullptr || path == nullptr || *path == '\0') return;
        VkDeviceFaultCountsEXT counts{VK_STRUCTURE_TYPE_DEVICE_FAULT_COUNTS_EXT};
        if (faultInfo(device, &counts, nullptr) != VK_SUCCESS) return;
        if (counts.vendorBinarySize == 0) return;
        if (counts.vendorBinarySize > DeviceFaultVendorBinaryLimit) {
            std::fprintf(stderr, "[device-fault] vendor binary of %llu bytes exceeds the 64 MiB dump bound\n", static_cast<unsigned long long>(counts.vendorBinarySize));
            return;
        }
        std::vector<std::byte> binary(static_cast<std::size_t>(counts.vendorBinarySize));
        VkDeviceFaultInfoEXT info{VK_STRUCTURE_TYPE_DEVICE_FAULT_INFO_EXT};
        info.pVendorBinaryData = binary.data();
        counts.addressInfoCount = 0;
        counts.vendorInfoCount = 0;
        counts.vendorBinarySize = static_cast<VkDeviceSize>(binary.size());
        const auto result = faultInfo(device, &counts, &info);
        if (result != VK_SUCCESS && result != VK_INCOMPLETE) return;
        const auto bytes = static_cast<std::size_t>(std::min<VkDeviceSize>(counts.vendorBinarySize, binary.size()));
        if (bytes == 0) return;
        if (!WriteDeviceFaultVendorBinary(path, binary.data(), bytes)) {
            std::fprintf(stderr, "[device-fault] vendor binary dump to %s failed\n", path);
            return;
        }
        std::fprintf(stderr, "[device-fault] vendor binary: %zu bytes written to %s\n", bytes, path);
    } catch (...) {
    }
}

APS5_RUN_REPORT_COMPONENT("libSceAgcDriver")

namespace {

std::atomic<bool> teardownLossForTest{false};

#ifdef _WIN32
constexpr const char* VulkanLoaderName = "vulkan-1.dll";
#elif defined(__APPLE__)
constexpr const char* VulkanLoaderName = "libvulkan.1.dylib";
#else
constexpr const char* VulkanLoaderName = "libvulkan.so.1";
#endif

void HoldVulkanDriversResident() {
    static VkInstance resident = VK_NULL_HANDLE;
    if (resident != VK_NULL_HANDLE) return;
    void* const library = SDL_LoadObject(VulkanLoaderName);
    if (library == nullptr) return;
    const auto instanceProc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_LoadFunction(library, "vkGetInstanceProcAddr"));
    const auto createInstance = instanceProc == nullptr ? nullptr : reinterpret_cast<PFN_vkCreateInstance>(instanceProc(VK_NULL_HANDLE, "vkCreateInstance"));
    VkApplicationInfo application{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    application.pApplicationName = "AnyPS5 libSceAgcDriver";
    application.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo create{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    create.pApplicationInfo = &application;
#ifdef __APPLE__
    const char* const portability = VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME;
    create.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
    create.enabledExtensionCount = 1;
    create.ppEnabledExtensionNames = &portability;
#endif
    if (createInstance == nullptr || createInstance(&create, nullptr, &resident) != VK_SUCCESS) {
        resident = VK_NULL_HANDLE;
        SDL_UnloadObject(library);
        return;
    }
    APS5_LOG_OUT("Vulkan drivers held resident instance=%p", reinterpret_cast<void*>(resident));
}

class LostDeviceCheckedDispatchArguments {
public:
    static LostDeviceCheckedDispatchArguments& Instance() noexcept {
        static LostDeviceCheckedDispatchArguments instance;
        return instance;
    }
    void Note(AgcDriver::FaultToken token, std::weak_ptr<Graphics::Buffer> buffer, VkDeviceSize offset) noexcept {
        try {
            const std::scoped_lock lock(mutex);
            auto& slot = slots[static_cast<std::size_t>(token) % slots.size()];
            slot.token = token;
            slot.buffer = std::move(buffer);
            slot.offset = offset;
            slot.checked = true;
        } catch (...) {
        }
    }
    void Clear(AgcDriver::FaultToken token) noexcept {
        try {
            const std::scoped_lock lock(mutex);
            auto& slot = slots[static_cast<std::size_t>(token) % slots.size()];
            if (!slot.checked) return;
            slot = {};
        } catch (...) {
        }
    }
    AgcDriver::DeviceFaultCheckedWords Read(AgcDriver::FaultToken token, std::uint32_t* words, std::uint32_t count) noexcept {
        try {
            const std::scoped_lock lock(mutex);
            const auto& slot = slots[static_cast<std::size_t>(token) % slots.size()];
            if (!slot.checked || slot.token != token) return AgcDriver::DeviceFaultCheckedWords::none;
            auto buffer = slot.buffer.lock();
            if (buffer == nullptr) return AgcDriver::DeviceFaultCheckedWords::released;
            static auto* keptPastDeviceLoss = new std::vector<std::shared_ptr<Graphics::Buffer>>();
            keptPastDeviceLoss->push_back(buffer);
            const std::size_t bytes = static_cast<std::size_t>(count) * sizeof(std::uint32_t);
            if (!buffer->Mapped() || slot.offset > buffer->Size() || bytes > buffer->Size() - slot.offset) return AgcDriver::DeviceFaultCheckedWords::deviceLocal;
            std::memcpy(words, buffer->Bytes().data() + slot.offset, bytes);
            return AgcDriver::DeviceFaultCheckedWords::read;
        } catch (...) {
            return AgcDriver::DeviceFaultCheckedWords::none;
        }
    }

private:
    struct Slot {
        AgcDriver::FaultToken token = 0;
        std::weak_ptr<Graphics::Buffer> buffer;
        VkDeviceSize offset = 0;
        bool checked = false;
    };
    std::mutex mutex;
    std::array<Slot, 256> slots;
};

bool DeviceFaultGuestWordsNow(std::uint64_t address, std::uint32_t* words, std::uint32_t count) noexcept {
    try {
        return GuestMemory::CopyMapped(address, std::as_writable_bytes(std::span(words, count))) == GuestMemory::Compare::Equal;
    } catch (...) {
        return false;
    }
}

AgcDriver::DeviceFaultCheckedWords DeviceFaultCheckedWordsNow(AgcDriver::FaultToken token, std::uint32_t* words, std::uint32_t count) noexcept {
    return LostDeviceCheckedDispatchArguments::Instance().Read(token, words, count);
}

#if !defined(_WIN32) && !defined(__linux__)
struct BootFeatureCapture {
    std::vector<std::string> environment;
    std::vector<std::string> redactions;
    std::string failure;
};

const BootFeatureCapture bootFeatureCapture = [] {
    BootFeatureCapture capture;
    try {
        capture.environment = BootFeatureEnvironment();
        capture.redactions = SystemHostSources().redactions();
    } catch (const std::exception& error) {
        capture.failure = error.what();
    } catch (...) {
        capture.failure = "unknown error";
    }
    return capture;
}();
#endif

std::atomic<unsigned long long> descriptorUse[7 * 4];

void CountDescriptor(int type, int, int usage) {
    if (!LibcRunReportEnabled_nid_no_patch()) return;
    if (type >= 0 && type < 7 && usage >= 0 && usage < 4) descriptorUse[type * 4 + usage].fetch_add(1, std::memory_order_relaxed);
}

const ShaderRecompiler::DiagnosticSink runReportSink{
    .enabled = LibcRunReportEnabled_nid_no_patch,
    .shader = LibcRunReportShader_nid_no_patch,
    .unsupportedInstruction = LibcRunReportUnsupportedInstruction_nid_no_patch,
    .imageFormat = LibcRunReportImageFormat_nid_no_patch,
    .descriptor = CountDescriptor,
    .compileTime = LibcRunReportShaderCompileTime_nid_no_patch,
    .profileLine = [](const char* text) { AgcDriver::ProfilePrint_nid_no_patch("%s", text); },
};
[[maybe_unused]] const bool runReportSinkInstalled = (LibcRunReportSetDescriptorCounters_nid_no_patch(descriptorUse), ShaderRecompiler::SetDiagnosticSink(&runReportSink), true);


std::uint64_t fillCompletionSyncs = 0;

void check(VkResult result, const char* operation) {
    if (result == VK_ERROR_DEVICE_LOST) Graphics::ReportDeviceLost();
    if (result != VK_SUCCESS) {
        throw std::runtime_error(std::string(operation) + ": Vulkan result " + std::to_string(result));
    }
}

void require(bool condition, const char* reason) {
    if (!condition) throw std::runtime_error(std::string("Vulkan presentation: ") + reason);
}

void reportHost(const HostGpuFacts& gpu, bool printReport, bool lacking) {
    auto facts = printReport ? CollectHostFacts(SystemHostSources()) : HostFacts{};
    if (!printReport) {
        try {
            facts.redactions = SystemHostSources().redactions();
        } catch (const std::exception&) {
        }
    }
    if (printReport) {
        static std::atomic<bool> printed{false};
        if (!printed.exchange(true)) {
            facts.gpu = gpu;
            const auto text = FormatHostReport(facts);
            std::fputs(text.c_str(), stderr);
            std::fflush(stderr);
        }
    }
    if (lacking) throw std::runtime_error(DescribeMissingRequirements(gpu, facts.redactions));
}

void checkHostRequirements(const HostGpuQuery& query, bool printReport, bool profiles) {
    HostGpuFacts gpu;
    try {
        gpu = CollectHostGpuFacts(query);
    } catch (const std::exception& error) {
        if (printReport) std::fprintf(stderr, "AnyPS5 host report: the GPU could not be queried: %s\n", error.what());
        if (profiles && ParseProfilesSetting(std::getenv("ANYPS5_PROFILES"))) throw std::runtime_error(std::string("ANYPS5_PROFILES: the GPU could not be queried: ") + error.what());
        return;
    }
    const bool lacking = !MissingRequirements(gpu).empty();
    if (printReport || lacking) reportHost(gpu, printReport, lacking);
    if (profiles) ApplyHostProfiles(gpu);
}

bool CoreVulkanCapability(std::uint32_t capability) {
    switch (capability) {
        case spv::CapabilityMatrix:
        case spv::CapabilityShader:
        case spv::CapabilityInputAttachment:
        case spv::CapabilitySampled1D:
        case spv::CapabilityImage1D:
        case spv::CapabilitySampledBuffer:
        case spv::CapabilityImageBuffer:
        case spv::CapabilityImageQuery:
        case spv::CapabilityDerivativeControl:
        case spv::CapabilityStorageImageExtendedFormats:
            return true;
        default:
            return false;
    }
}

bool SharedOnlyInt64Atomics(std::span<const std::uint32_t> words) {
    struct PointerType {
        std::uint32_t storageClass;
        std::uint32_t pointee;
    };
    if (words.size() < 5u) return false;
    std::unordered_set<std::uint32_t> scalar64Types;
    std::unordered_map<std::uint32_t, PointerType> pointerTypes;
    std::unordered_map<std::uint32_t, std::uint32_t> resultTypes;
    for (std::size_t cursor = 5u; cursor < words.size();) {
        const auto count = words[cursor] >> 16u;
        const auto op = words[cursor] & 0xffffu;
        if (count == 0u || count > words.size() - cursor) return false;
        switch (op) {
            case spv::OpTypeInt:
            case spv::OpTypeFloat:
                if (count >= 3u && words[cursor + 2u] == 64u) scalar64Types.insert(words[cursor + 1u]);
                break;
            case spv::OpTypePointer:
                if (count >= 4u) pointerTypes[words[cursor + 1u]] = PointerType{words[cursor + 2u], words[cursor + 3u]};
                break;
            case spv::OpVariable:
            case spv::OpAccessChain:
            case spv::OpInBoundsAccessChain:
            case spv::OpPtrAccessChain:
            case spv::OpInBoundsPtrAccessChain:
            case spv::OpBitcast:
            case spv::OpPhi:
            case spv::OpSelect:
            case spv::OpFunctionParameter:
            case spv::OpLoad:
            case spv::OpCopyObject:
            case spv::OpConvertUToPtr:
            case spv::OpFunctionCall:
            case spv::OpCompositeExtract:
            case spv::OpUndef:
            case spv::OpImageTexelPointer:
                if (count >= 3u) resultTypes[words[cursor + 2u]] = words[cursor + 1u];
                break;
            default:
                break;
        }
        cursor += count;
    }
    const auto resolvePointer = [&](std::uint32_t id) -> const PointerType* {
        const auto typeIt = resultTypes.find(id);
        if (typeIt == resultTypes.end()) return nullptr;
        const auto ptrIt = pointerTypes.find(typeIt->second);
        if (ptrIt == pointerTypes.end()) return nullptr;
        return &ptrIt->second;
    };
    for (std::size_t cursor = 5u; cursor < words.size();) {
        const auto count = words[cursor] >> 16u;
        const auto op = words[cursor] & 0xffffu;
        if (count == 0u || count > words.size() - cursor) return false;
        switch (op) {
            case spv::OpAtomicStore: {
                if (count < 5u) return false;
                const auto* ptr = resolvePointer(words[cursor + 1u]);
                if (ptr == nullptr) return false;
                if (scalar64Types.contains(ptr->pointee) && ptr->storageClass != spv::StorageClassWorkgroup) return false;
                break;
            }
            case spv::OpAtomicLoad:
            case spv::OpAtomicExchange:
            case spv::OpAtomicCompareExchange:
            case spv::OpAtomicCompareExchangeWeak:
            case spv::OpAtomicIIncrement:
            case spv::OpAtomicIDecrement:
            case spv::OpAtomicIAdd:
            case spv::OpAtomicISub:
            case spv::OpAtomicSMin:
            case spv::OpAtomicUMin:
            case spv::OpAtomicSMax:
            case spv::OpAtomicUMax:
            case spv::OpAtomicAnd:
            case spv::OpAtomicOr:
            case spv::OpAtomicXor: {
                if (count < 6u) return false;
                if (scalar64Types.contains(words[cursor + 1u])) {
                    const auto* ptr = resolvePointer(words[cursor + 3u]);
                    if (ptr == nullptr || ptr->storageClass != spv::StorageClassWorkgroup) return false;
                }
                break;
            }
            default:
                break;
        }
        cursor += count;
    }
    return true;
}

VkResult TryCreateComputePipeline(VkDevice device, PFN_vkCreateComputePipelines create, VkPipelineCache cache, VkShaderModule module, std::uint64_t spirvBytes, VkPipelineLayout layout, VkPipelineCreateFlags flags, VkPipelineShaderStageCreateFlags stageFlags, const VkSpecializationInfo* specialization, std::uint32_t subgroupSize, VkPipeline* pipeline, Graphics::PipelineCacheSynchronization* synchronization = nullptr) {
    VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    info.flags = flags;
    info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    info.stage.flags = stageFlags;
    info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    info.stage.module = module;
    info.stage.pName = "main";
    const PerformanceCounters::PipelineBuild building;
    info.stage.pSpecializationInfo = specialization;
    VkPipelineShaderStageRequiredSubgroupSizeCreateInfoEXT subgroup{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO_EXT};
    subgroup.requiredSubgroupSize = subgroupSize;
    if (subgroupSize != 0) info.stage.pNext = &subgroup;
    info.layout = layout;
    const auto createPipeline = [&] {
        auto cacheLock = synchronization != nullptr ? synchronization->LockForPipelineUse() : Graphics::PipelineCacheSynchronization::PipelineUseLock{};
        return create(device, cache, 1, &info, nullptr, pipeline);
    };
    return spirvBytes != 0 ? PipelineCompileMemory().Compile(spirvBytes, "vkCreateComputePipelines", createPipeline) : createPipeline();
}

void CreateComputePipeline(VkDevice device, PFN_vkCreateComputePipelines create, VkPipelineCache cache, VkShaderModule module, std::uint64_t spirvBytes, VkPipelineLayout layout, VkPipelineCreateFlags flags, VkPipelineShaderStageCreateFlags stageFlags, const VkSpecializationInfo* specialization, std::uint32_t subgroupSize, VkPipeline* pipeline, Graphics::PipelineCacheSynchronization* synchronization = nullptr) {
    check(TryCreateComputePipeline(device, create, cache, module, spirvBytes, layout, flags, stageFlags, specialization, subgroupSize, pipeline, synchronization), "vkCreateComputePipelines");
    PerformanceCounters::CountPipeline();
}

constexpr std::size_t MaxReplayPipelineCacheBytes = std::size_t{4} << 30u;
constexpr std::chrono::seconds ComputeCompileHelperTimeout{600};
constexpr std::chrono::milliseconds ComputeCompileHelperSample{250};
constexpr std::chrono::seconds ComputeCompileHelperRetryWait{120};
constexpr std::chrono::seconds ComputeCompileHelperStopWait{10};

void ValidateReplayPipelineCache(std::span<const std::byte> data, const VkPhysicalDeviceProperties& properties) {
    require(data.size() <= MaxReplayPipelineCacheBytes, "replay pipeline cache exceeds 4 GiB");
    if (data.empty()) return;
    require(data.size() >= 32, "replay pipeline cache header is truncated");
    const auto word = [&](std::size_t offset) {
        std::uint32_t result = 0;
        for (unsigned shift = 0; shift < 32; shift += 8) result |= std::to_integer<std::uint32_t>(data[offset++]) << shift;
        return result;
    };
    require(word(0) >= 32 && word(0) <= data.size() && word(4) == VK_PIPELINE_CACHE_HEADER_VERSION_ONE, "unsupported replay pipeline cache header");
    require(word(8) == properties.vendorID && word(12) == properties.deviceID, "replay pipeline cache belongs to another device");
    for (std::size_t index = 0; index < VK_UUID_SIZE; ++index) require(std::to_integer<std::uint8_t>(data[16 + index]) == properties.pipelineCacheUUID[index], "replay pipeline cache UUID differs from the driver");
}

#ifdef _WIN32
std::filesystem::path ModuleFilePath(HMODULE module) {
    std::wstring buffer(MAX_PATH, L'\0');
    for (;;) {
        const DWORD len = GetModuleFileNameW(module, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (len == 0u) return {};
        if (len < buffer.size()) {
            buffer.resize(len);
            return std::filesystem::path(buffer);
        }
        buffer.resize(buffer.size() * 2u);
    }
}
#endif

std::filesystem::path DriverModuleDirectory() {
#ifdef _WIN32
    HMODULE selfModule = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&DriverModuleDirectory), &selfModule)) return {};
    return ModuleFilePath(selfModule).parent_path();
#else
    Dl_info info{};
    if (dladdr(reinterpret_cast<const void*>(&DriverModuleDirectory), &info) == 0 || info.dli_fname == nullptr || info.dli_fname[0] == '\0') return {};
    return std::filesystem::path(info.dli_fname).parent_path();
#endif
}

std::filesystem::path ExecutableDirectory() {
#ifdef _WIN32
    return ModuleFilePath(nullptr).parent_path();
#else
    std::error_code error;
    const auto path = std::filesystem::read_symlink("/proc/self/exe", error);
    return error ? std::filesystem::path{} : path.parent_path();
#endif
}

std::filesystem::path DiscoverComputeCompileHelperPath() {
    return VulkanDevice::FindComputeCompileHelper({DriverModuleDirectory(), ExecutableDirectory()});
}

#ifdef _WIN32
const std::filesystem::path& ComputeCompileHelperLibraryDirectory() {
    static const std::filesystem::path directory = VulkanDevice::ComputeCompileHelperLibraries(DriverModuleDirectory());
    return directory;
}
#endif

std::filesystem::path ReadComputeCompileHelperPath() {
#ifdef _WIN32
    const wchar_t* value = _wgetenv(L"APS5_COMPUTE_COMPILE_HELPER");
    if (value != nullptr && *value != L'\0') {
        const std::wstring_view text(value);
        if (text == L"0" || text == L"off" || text == L"none") return {};
        return std::filesystem::path(value);
    }
#else
    const char* value = std::getenv("APS5_COMPUTE_COMPILE_HELPER");
    if (value != nullptr && *value != '\0') {
        const std::string_view text(value);
        if (text == "0" || text == "off" || text == "none") return {};
        return std::filesystem::path(value);
    }
#endif
    return DiscoverComputeCompileHelperPath();
}

std::size_t ReadComputeCompileHelperMinWords() {
    const char* text = std::getenv("APS5_COMPUTE_COMPILE_HELPER_MIN_WORDS");
    if (text == nullptr || *text == '\0') return 262144u;
    std::size_t value = 0;
    const auto end = text + std::strlen(text);
    const auto parsed = std::from_chars(text, end, value);
    return parsed.ec == std::errc{} && parsed.ptr == end ? value : 262144u;
}

std::uint32_t ReadComputeCompileHelperJobs() {
    const char* text = std::getenv("APS5_COMPUTE_COMPILE_HELPER_JOBS");
    if (text == nullptr || *text == '\0' || std::strcmp(text, "auto") == 0) return 0u;
    std::uint32_t value = 0;
    const auto end = text + std::strlen(text);
    const auto parsed = std::from_chars(text, end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end || value == 0u) return 0u;
    return std::min(value, 32u);
}

std::uint64_t ComputeCompileHelperReserve() {
    static const std::uint64_t reserve = [] {
        const auto standard = ComputeHelperDefaultReserve(InstalledHostMemory());
        const char* text = std::getenv("APS5_COMPUTE_COMPILE_HELPER_RESERVE_MIB");
        if (text == nullptr || *text == '\0') return standard;
        std::uint64_t mebibytes = 0;
        const auto end = text + std::strlen(text);
        const auto parsed = std::from_chars(text, end, mebibytes);
        if (parsed.ec != std::errc{} || parsed.ptr != end || mebibytes > (std::numeric_limits<std::uint64_t>::max() >> 20u)) return standard;
        return mebibytes << 20u;
    }();
    return reserve;
}

std::uint32_t ComputeHelperSlotLimit(std::uint32_t configuredJobs, std::size_t spirvWords) {
    return ComputeHelperSlotLimitFor(configuredJobs, std::thread::hardware_concurrency(), ComputeCompileHelperReserve(), HostCompileHeadroom(), spirvWords);
}

ComputeHelperMemory& ComputeCompileHelperMemory() {
    static ComputeHelperMemory memory(HostCompileHeadroom, ComputeCompileHelperReserve());
    return memory;
}

std::filesystem::path ComputeCompileHelperErrorPath(const std::filesystem::path& cacheOutPath) {
    auto path = cacheOutPath;
    path += ".err";
    return path;
}

std::string ComputeCompileHelperStderr(const std::filesystem::path& path) {
    constexpr std::uintmax_t Limit = 2048;
    std::error_code sizeError;
    const auto size = std::filesystem::file_size(path, sizeError);
    if (sizeError || size == 0) return {};
    std::ifstream stream(path, std::ios::binary);
    if (!stream) return {};
    const auto start = size > Limit ? size - Limit : 0;
    stream.seekg(static_cast<std::streamoff>(start));
    std::string text(static_cast<std::size_t>(size - start), '\0');
    stream.read(text.data(), static_cast<std::streamsize>(text.size()));
    text.resize(static_cast<std::size_t>(stream.gcount()));
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ')) text.pop_back();
    const auto reason = text.find("compute pipeline replay:");
    if (reason != std::string::npos) text.erase(0, reason);
    std::string line;
    line.reserve(text.size());
    for (const char ch : text) {
        if (ch == '\r') continue;
        if (ch == '\n') line += " | ";
        else line.push_back(ch);
    }
    return start != 0 && reason == std::string::npos ? "..." + line : line;
}

std::string WithComputeCompileHelperStderr(std::string error, const std::filesystem::path& path) {
    const auto text = ComputeCompileHelperStderr(path);
    if (!text.empty()) error += "; helper stderr: " + text;
    return error;
}

std::string HexCode(std::uint64_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llx", static_cast<unsigned long long>(value));
    return text;
}

constexpr std::string_view ComputeCompileHelperStartFailure = "helper could not start: ";

#ifdef _WIN32
bool LoaderFailure(DWORD exitCode) {
    switch (exitCode) {
        case 0xc0000135u:
        case 0xc0000138u:
        case 0xc0000139u:
        case 0xc000007bu:
        case 0xc0000142u:
            return true;
        default:
            return false;
    }
}

LONG SetHelperHardErrorMode(HANDLE process) {
    using SetInformation = LONG(NTAPI*)(HANDLE, ULONG, PVOID, ULONG);
    static const auto set = reinterpret_cast<SetInformation>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtSetInformationProcess")));
    if (set == nullptr) return static_cast<LONG>(0xc0000139u);
    constexpr ULONG ProcessDefaultHardErrorModeClass = 12u;
    ULONG mode = (GetErrorMode() | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX) & ~static_cast<ULONG>(SEM_FAILCRITICALERRORS);
    return set(process, ProcessDefaultHardErrorModeClass, &mode, sizeof(mode));
}
#endif

#ifndef _WIN32
std::optional<std::uint64_t> HelperPrivateBytes(pid_t process) {
    std::ifstream status("/proc/" + std::to_string(process) + "/status");
    std::string label;
    std::uint64_t kib = 0;
    while (status >> label) {
        if (label == "RssAnon:" && status >> kib) return kib * 1024u;
        status.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
    }
    return std::nullopt;
}

struct QueuedComputeCompileHelpers {
    std::mutex mutex;
    std::vector<pid_t> children;
};

QueuedComputeCompileHelpers& StoppedComputeCompileHelpers() {
    static QueuedComputeCompileHelpers queued;
    return queued;
}

void ReapQueuedComputeCompileHelpers() {
    auto& queued = StoppedComputeCompileHelpers();
    std::lock_guard lock(queued.mutex);
    std::erase_if(queued.children, [](pid_t child) {
        int ignored = 0;
        pid_t gone = 0;
        do {
            gone = waitpid(child, &ignored, WNOHANG);
        } while (gone < 0 && errno == EINTR);
        return gone != 0;
    });
}

ComputeHelperReaper ReapStoppedComputeCompileHelper(pid_t child) {
    try {
        Libc::StartHostThread([child] {
            int ignored = 0;
            while (waitpid(child, &ignored, 0) < 0 && errno == EINTR) {}
        }).detach();
        return ComputeHelperReaper::Thread;
    } catch (const std::exception&) {
    }
    auto& queued = StoppedComputeCompileHelpers();
    std::lock_guard lock(queued.mutex);
    try {
        queued.children.push_back(child);
        return ComputeHelperReaper::NextRun;
    } catch (const std::bad_alloc&) {
        return ComputeHelperReaper::None;
    }
}
#endif

void RemoveComputeCompileHelperDirectories(const std::filesystem::path& more = {}) noexcept {
    static std::mutex mutex;
    static std::vector<std::filesystem::path> left;
    try {
        std::lock_guard lock(mutex);
        std::erase_if(left, [](const std::filesystem::path& path) {
            std::error_code failed;
            std::filesystem::remove_all(path, failed);
            return !failed;
        });
        if (more.empty()) return;
        std::error_code failed;
        std::filesystem::remove_all(more, failed);
        if (failed) left.push_back(more);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "[compute-helper] a helper directory was left in place: %s\n", error.what());
    }
}

std::string ComputeCompileHelperLimitText(std::chrono::milliseconds timeout) {
    return timeout.count() % 1000 == 0 ? std::to_string(timeout.count() / 1000) + " s" : std::to_string(timeout.count()) + " ms";
}

bool RunComputeCompileHelper(const std::filesystem::path& helper, const std::filesystem::path& capturePath, const std::filesystem::path& cacheOutPath, std::string& error, const std::function<void(std::uint64_t)>& observe = {}, const std::function<bool()>& cancelled = {}, std::chrono::milliseconds timeout = ComputeCompileHelperTimeout) {
    const auto errorPath = ComputeCompileHelperErrorPath(cacheOutPath);
    const auto stoppedBecause = [&](bool stop) {
        return stop ? std::string("helper was stopped because its build was cancelled") : "helper did not finish in " + ComputeCompileHelperLimitText(timeout) + " and was stopped";
    };
#ifdef _WIN32
    const auto quote = [](const std::wstring& value) {
        std::wstring out(1, L'"');
        for (const wchar_t ch : value) {
            if (ch == L'"') out += L"\\\"";
            else out.push_back(ch);
        }
        out.push_back(L'"');
        return out;
    };
    std::wstring commandLine = quote(helper.wstring()) + L" " + quote(capturePath.wstring()) + L" --cache-out " + quote(cacheOutPath.wstring()) + L" --no-validate --exact-specialization --capture-device";
    std::vector<wchar_t> environment;
    if (wchar_t* block = GetEnvironmentStringsW(); block != nullptr) {
        environment = VulkanDevice::ComputeCompileHelperEnvironment(block, ComputeCompileHelperLibraryDirectory());
        FreeEnvironmentStringsW(block);
    }
    SECURITY_ATTRIBUTES security{};
    security.nLength = sizeof(security);
    security.bInheritHandle = TRUE;
    HANDLE nullIn = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    HANDLE nullOut = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    HANDLE errorOut = CreateFileW(errorPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &security, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    const HANDLE output = errorOut != INVALID_HANDLE_VALUE ? errorOut : nullOut;
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = nullIn;
    startup.StartupInfo.hStdOutput = output;
    startup.StartupInfo.hStdError = output;
    std::vector<HANDLE> inherited;
    for (const HANDLE handle : {nullIn, output}) {
        if (handle != INVALID_HANDLE_VALUE) inherited.push_back(handle);
    }
    SIZE_T attributeBytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeBytes);
    std::vector<std::max_align_t> attributeStorage((attributeBytes + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
    auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributeStorage.data());
    const bool initialised = !inherited.empty() && InitializeProcThreadAttributeList(attributes, 1, 0, &attributeBytes) != 0;
    const bool listed = initialised && UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited.data(), inherited.size() * sizeof(HANDLE), nullptr, nullptr) != 0;
    if (listed) startup.lpAttributeList = attributes;
    PROCESS_INFORMATION process{};
    const BOOL started = CreateProcessW(helper.c_str(), commandLine.data(), nullptr, nullptr, listed ? TRUE : FALSE, CREATE_SUSPENDED | CREATE_NO_WINDOW | (listed ? EXTENDED_STARTUPINFO_PRESENT : 0u) | (environment.empty() ? 0u : CREATE_UNICODE_ENVIRONMENT), environment.empty() ? nullptr : environment.data(), nullptr, &startup.StartupInfo, &process);
    const DWORD startError = started ? 0u : GetLastError();
    if (initialised) DeleteProcThreadAttributeList(attributes);
    if (nullIn != INVALID_HANDLE_VALUE) CloseHandle(nullIn);
    if (nullOut != INVALID_HANDLE_VALUE) CloseHandle(nullOut);
    if (errorOut != INVALID_HANDLE_VALUE) CloseHandle(errorOut);
    if (!started) {
        error = std::string(ComputeCompileHelperStartFailure) + "CreateProcessW failed with error " + std::to_string(startError);
        return false;
    }
    const LONG modeStatus = SetHelperHardErrorMode(process.hProcess);
    const DWORD resumed = modeStatus >= 0 ? ResumeThread(process.hThread) : static_cast<DWORD>(-1);
    if (resumed != 1u) {
        const DWORD resumeError = modeStatus >= 0 && resumed == static_cast<DWORD>(-1) ? GetLastError() : 0u;
        const BOOL terminated = TerminateProcess(process.hProcess, 1);
        const DWORD terminateError = terminated ? 0u : GetLastError();
        const bool exited = WaitForSingleObject(process.hProcess, static_cast<DWORD>(std::chrono::duration_cast<std::chrono::milliseconds>(ComputeCompileHelperStopWait).count())) == WAIT_OBJECT_0;
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        std::string reason = modeStatus < 0 ? "its error mode could not be set (status " + HexCode(static_cast<ULONG>(modeStatus)) + ")" : resumed == static_cast<DWORD>(-1) ? "ResumeThread failed with error " + std::to_string(resumeError) : "ResumeThread found its thread suspended " + std::to_string(resumed) + " times instead of once";
        if (!terminated) reason += "; TerminateProcess failed with error " + std::to_string(terminateError);
        if (!exited) reason += "; it had not exited " + std::to_string(ComputeCompileHelperStopWait.count()) + " s later and was left behind";
        error = std::string(ComputeCompileHelperStartFailure) + reason;
        return false;
    }
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    bool finished = false;
    bool stop = false;
    std::string waitFailure;
    for (;;) {
        stop = cancelled && cancelled();
        if (stop) break;
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
        if (left.count() <= 0) break;
        const DWORD waited = WaitForSingleObject(process.hProcess, static_cast<DWORD>(std::min(left, ComputeCompileHelperSample).count()));
        if (waited == WAIT_OBJECT_0) {
            finished = true;
            break;
        }
        if (waited == WAIT_FAILED) {
            waitFailure = "waiting for the helper failed with error " + std::to_string(GetLastError()) + " and it was stopped";
            break;
        }
        if (!observe) continue;
        PROCESS_MEMORY_COUNTERS_EX counters{};
        counters.cb = sizeof(counters);
        if (K32GetProcessMemoryInfo(process.hProcess, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters)) != 0) observe(static_cast<std::uint64_t>(counters.PrivateUsage));
    }
    if (!finished) {
        const BOOL terminated = TerminateProcess(process.hProcess, 1);
        const DWORD terminateError = terminated ? 0u : GetLastError();
        const bool exited = WaitForSingleObject(process.hProcess, static_cast<DWORD>(std::chrono::duration_cast<std::chrono::milliseconds>(ComputeCompileHelperStopWait).count())) == WAIT_OBJECT_0;
        DWORD exitCode = 1;
        if (exited) GetExitCodeProcess(process.hProcess, &exitCode);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        auto reason = waitFailure.empty() ? stoppedBecause(stop) : waitFailure;
        if (!terminated) reason += "; TerminateProcess failed with error " + std::to_string(terminateError);
        reason += exited ? " (exit code " + HexCode(exitCode) + ")" : "; it had not exited " + std::to_string(ComputeCompileHelperStopWait.count()) + " s later and was left running";
        error = WithComputeCompileHelperStderr(reason, errorPath);
        return false;
    }
    DWORD exitCode = 1;
    GetExitCodeProcess(process.hProcess, &exitCode);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    if (LoaderFailure(exitCode)) {
        error = WithComputeCompileHelperStderr(std::string(ComputeCompileHelperStartFailure) + "the loader ended it with " + HexCode(exitCode) + ", a library it needs or an entry point in one is missing", errorPath);
        return false;
    }
    if (exitCode != 0) {
        error = WithComputeCompileHelperStderr("helper exited with code " + HexCode(exitCode), errorPath);
        return false;
    }
    return true;
#else
    ReapQueuedComputeCompileHelpers();
    std::string helperText = helper.string();
    std::string captureText = capturePath.string();
    std::string cacheOutText = cacheOutPath.string();
    char flagCacheOut[] = "--cache-out";
    char flagNoValidate[] = "--no-validate";
    char flagExactSpecialization[] = "--exact-specialization";
    char flagCaptureDevice[] = "--capture-device";
    char* const arguments[] = {helperText.data(), captureText.data(), flagCacheOut, cacheOutText.data(), flagNoValidate, flagExactSpecialization, flagCaptureDevice, nullptr};
    std::vector<char*> environment;
    for (char** entry = environ; entry != nullptr && *entry != nullptr; ++entry) {
        const std::string_view text(*entry);
        if (text.starts_with("APS5_COMPUTE_COMPILE_HELPER=") || text.starts_with("APS5_PIPELINE_STATS=")) continue;
        environment.push_back(*entry);
    }
    environment.push_back(nullptr);
    int output = open(errorPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    const bool outputIsErrorFile = output >= 0;
    if (!outputIsErrorFile) output = open("/dev/null", O_WRONLY | O_CLOEXEC);
    posix_spawn_file_actions_t actions;
    int spawned = posix_spawn_file_actions_init(&actions);
    const bool initialised = spawned == 0;
    if (spawned == 0 && output >= 0) {
        spawned = posix_spawn_file_actions_adddup2(&actions, output, STDOUT_FILENO);
        if (spawned == 0 && outputIsErrorFile) spawned = posix_spawn_file_actions_adddup2(&actions, output, STDERR_FILENO);
    }
#if defined(__GLIBC__) && (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 34))
    if (spawned == 0) spawned = posix_spawn_file_actions_addclosefrom_np(&actions, STDERR_FILENO + 1);
#endif
    pid_t child = -1;
    if (spawned == 0) spawned = posix_spawn(&child, helperText.c_str(), &actions, nullptr, arguments, environment.data());
    if (initialised) posix_spawn_file_actions_destroy(&actions);
    if (output >= 0) close(output);
    if (spawned != 0) {
        error = std::string(ComputeCompileHelperStartFailure) + "posix_spawn failed: " + std::string(std::strerror(spawned));
        return false;
    }
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    auto sampled = std::chrono::steady_clock::now();
    int status = 0;
    for (;;) {
        if (observe && std::chrono::steady_clock::now() - sampled >= ComputeCompileHelperSample) {
            sampled = std::chrono::steady_clock::now();
            if (const auto used = HelperPrivateBytes(child)) observe(*used);
        }
        const pid_t reaped = waitpid(child, &status, WNOHANG);
        if (reaped == child) break;
        if (reaped < 0 && errno != EINTR) {
            error = "waitpid failed: " + std::string(std::strerror(errno));
            return false;
        }
        const bool stop = cancelled && cancelled();
        if (stop || std::chrono::steady_clock::now() >= deadline) {
            auto reason = stoppedBecause(stop);
            if (kill(child, SIGKILL) != 0) reason += "; SIGKILL failed: " + std::string(std::strerror(errno));
            const auto stopDeadline = std::chrono::steady_clock::now() + ComputeCompileHelperStopWait;
            bool exited = false;
            for (;;) {
                const pid_t gone = waitpid(child, &status, WNOHANG);
                if (gone == child || (gone < 0 && errno != EINTR)) {
                    exited = true;
                    break;
                }
                if (std::chrono::steady_clock::now() >= stopDeadline) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
            if (exited) {
                reason += " (wait status " + HexCode(static_cast<unsigned>(status)) + ")";
            } else {
                reason += "; it had not exited " + std::to_string(ComputeCompileHelperStopWait.count()) + " s later";
                switch (ReapStoppedComputeCompileHelper(child)) {
                    case ComputeHelperReaper::Thread: reason += " and is reaped in the background"; break;
                    case ComputeHelperReaper::NextRun: reason += "; no thread could start to reap it, so the next helper run reaps it"; break;
                    case ComputeHelperReaper::None: reason += "; no thread could start to reap it and it could not be queued for the next helper run, so it stays unreaped"; break;
                }
            }
            error = WithComputeCompileHelperStderr(reason, errorPath);
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if (WIFSIGNALED(status)) {
        error = WithComputeCompileHelperStderr("helper was stopped by signal " + std::to_string(WTERMSIG(status)) + " (wait status " + HexCode(static_cast<unsigned>(status)) + ")", errorPath);
        return false;
    }
    if (WIFEXITED(status) && WEXITSTATUS(status) == 127) {
        error = WithComputeCompileHelperStderr(std::string(ComputeCompileHelperStartFailure) + "it exited with code 0x7f, which the dynamic loader and a failed exec return", errorPath);
        return false;
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        error = WithComputeCompileHelperStderr("helper exited with code " + HexCode(static_cast<unsigned>(WIFEXITED(status) ? WEXITSTATUS(status) : status)), errorPath);
        return false;
    }
    return true;
#endif
}

#ifdef _WIN32
const wchar_t* ComputePipelineDumpDirectory() { return _wgetenv(L"APS5_DUMP_COMPUTE_PIPELINES"); }
#else
const char* ComputePipelineDumpDirectory() { return std::getenv("APS5_DUMP_COMPUTE_PIPELINES"); }
#endif

bool CaptureComputePipeline(std::size_t words) {
    const char* minimum = std::getenv("APS5_DUMP_COMPUTE_MIN_WORDS");
    if (minimum == nullptr) return true;
    std::uint32_t threshold = 0;
    const auto end = minimum + std::strlen(minimum);
    const auto parsed = std::from_chars(minimum, end, threshold);
    require(parsed.ec == std::errc{} && parsed.ptr == end && threshold <= ComputePipelineCapture::MaxSpirvWords, "APS5_DUMP_COMPUTE_MIN_WORDS must be an integer from 0 through 8388608");
    return words >= threshold;
}

using ResourceCache = Graphics::ResourceCache;

std::uint32_t DumpScale();
void WriteFrameBmp(int index, std::uint32_t width, std::uint32_t height, std::span<const std::byte> pixels);
FrameDumpOutput frameDumpOutput;

class FrameDumpWriter {
public:
    ~FrameDumpWriter() {
        {
            std::lock_guard lock(mutex);
            stopping = true;
        }
        changed.notify_all();
        if (worker.joinable()) worker.join();
    }

    void Enqueue(int index, std::uint32_t width, std::uint32_t height, bool screenshot, std::vector<std::byte> pixels, Screenshot::PixelFormat format = Screenshot::PixelFormat::Bgra8) {
        std::unique_lock lock(mutex);
        require(!stopping, "frame dump writer has stopped");
        if (!screenshot && !frameDumpOutput.Enabled_nid_no_patch()) return;
        require(pixels.size() <= maxBytes, "a frame dump exceeds the 64 MiB queue");
        changed.wait(lock, [&] { return stopping || pixels.size() <= maxBytes - queuedBytes; });
        require(!stopping, "frame dump writer has stopped");
        if (!worker.joinable()) worker = Libc::StartHostThread([this] { run(); });
        const auto bytes = pixels.size();
        pending.push_back({index, width, height, screenshot, std::move(pixels), format});
        queuedBytes += bytes;
        changed.notify_all();
    }

    bool Idle() {
        std::lock_guard lock(mutex);
        return queuedBytes == 0;
    }

private:
    struct Frame {
        int index;
        std::uint32_t width;
        std::uint32_t height;
        bool screenshot;
        std::vector<std::byte> pixels;
        Screenshot::PixelFormat format;
    };

    void run() {
        try {
            for (;;) {
                std::deque<Frame> batch;
                {
                    std::unique_lock lock(mutex);
                    changed.wait(lock, [this] { return stopping || !pending.empty(); });
                    if (pending.empty() && stopping) return;
                    batch.swap(pending);
                }
                for (const auto& frame : batch) {
                    if (frame.screenshot) {
                        try {
                            const auto path = Screenshot::Write(GetAppTitleId_nid_postfix().value, frame.width, frame.height, frame.pixels, frame.format);
                            std::fprintf(stderr, "[gpu] screenshot saved: %s\n", path.string().c_str());
                        } catch (const Screenshot::WriteError& error) {
                            std::fprintf(stderr, "[gpu] screenshot could not be saved: %s\n", error.what());
                        }
                    } else {
                        WriteFrameBmp(frame.index, frame.width, frame.height, frame.pixels);
                    }
                    std::lock_guard lock(mutex);
                    queuedBytes -= frame.pixels.size();
                    changed.notify_all();
                }
            }
        } catch (const std::exception& error) {
            std::fprintf(stderr, "[gpu] frame dump writer failed: %s\n", error.what());
            std::terminate();
        }
    }

    static constexpr std::size_t maxBytes = 64 * 1024 * 1024;
    std::mutex mutex;
    std::condition_variable changed;
    std::deque<Frame> pending;
    std::thread worker;
    std::size_t queuedBytes = 0;
    bool stopping = false;
};

VulkanDevice::PresentStatistics presentCounters{};
std::atomic<std::uint64_t> upscaledPresents{0};

}

struct ComputePipelineObjects {
    VkDevice device = VK_NULL_HANDLE;
    PFN_vkDestroyShaderModule destroyModule = nullptr;
    PFN_vkDestroyPipelineLayout destroyLayout = nullptr;
    PFN_vkDestroyPipeline destroyPipeline = nullptr;
    VkShaderModule module = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkDescriptorSetLayout resourcesLayout = VK_NULL_HANDLE;
    bool storePages = false;
    bool pushConstants = false;
    std::mutex splitMutex;
    std::map<std::array<std::uint32_t, 4>, VkPipeline> splitPipelines;
    ~ComputePipelineObjects() {
        for (const auto& [base, split] : splitPipelines) destroyPipeline(device, split, nullptr);
        if (pipeline != VK_NULL_HANDLE) destroyPipeline(device, pipeline, nullptr);
        if (layout != VK_NULL_HANDLE) destroyLayout(device, layout, nullptr);
        if (module != VK_NULL_HANDLE) destroyModule(device, module, nullptr);
    }
};

struct ComputePipelineKey {
    ShaderRecompiler::PipelineIdentity identity;
    bool pushConstants = false;
    auto operator<=>(const ComputePipelineKey&) const = default;
    static ComputePipelineKey Of(const ShaderRecompiler::RecompileResult& shader, bool pushConstants) { return {Graphics::DescribedPipelineIdentity(shader), pushConstants}; }
};

namespace {

thread_local bool buildingAhead = false;

const char* ComputeBuilderName(ComputeBuildOrigin origin) noexcept {
    switch (origin) {
        case ComputeBuildOrigin::JournalReplay: return "boot replay";
        case ComputeBuildOrigin::Ahead: return "in game, ahead";
        case ComputeBuildOrigin::AtUse: return "in game";
    }
    return "in game";
}

Graphics::PipelineIdText ComputePipelineIdOf(const ComputePipelineKey& key) noexcept {
    return Graphics::ComputePipelineId(key.identity.high, key.identity.low, key.pushConstants);
}

constexpr std::size_t TracedComputeFirstUses = 65536;
constexpr char ComputeFirstUsesFull[] = "untracked";

struct ComputeFirstUses {
    std::set<ComputePipelineKey> keys;
    bool full = false;
};

const char* ComputeFirstUse(ComputeFirstUses& used, bool probing, const ComputePipelineKey& key, const char* outcome) noexcept {
    if (probing || !Graphics::PipelineIdsTraced() || key.identity.Empty() || buildingAhead) return nullptr;
    if (used.keys.size() >= TracedComputeFirstUses) {
        if (used.full) return nullptr;
        used.full = true;
        return ComputeFirstUsesFull;
    }
    try {
        return used.keys.insert(key).second ? outcome : nullptr;
    } catch (...) {
        return nullptr;
    }
}

void TraceComputeFirstUse(const ComputePipelineKey& key, const char* outcome) noexcept {
    if (outcome == nullptr) return;
    if (outcome == ComputeFirstUsesFull) {
        char detail[96];
        std::snprintf(detail, sizeof(detail), "(%zu compute IDs tracked on this device; later first uses are not traced)", TracedComputeFirstUses);
        Graphics::TracePipelineId("first-use", "unknown", "untracked", detail);
        return;
    }
    Graphics::TracePipelineId("first-use", ComputePipelineIdOf(key).data(), outcome);
}

void TraceComputeLoad(const ComputePipelineKey& key, const char* outcome, const char* detail) noexcept {
    if (Graphics::PipelineIdsTraced() && !key.identity.Empty()) Graphics::TracePipelineId("load", ComputePipelineIdOf(key).data(), outcome, detail);
}

void JoinComputeBuild(std::set<ComputePipelineKey>& joins, const ComputePipelineKey& key) noexcept {
    if (!Graphics::PipelineIdsTraced()) return;
    try {
        joins.insert(key);
    } catch (...) {
        return;
    }
    TraceComputeLoad(key, "pending", "(another thread is building it)");
}

void TraceComputeJoinEnd(const ComputePipelineKey& key, bool joined, bool built, const char* builder) noexcept {
    if (!joined) return;
    char detail[96];
    std::snprintf(detail, sizeof(detail), "(joined the %s build)", builder);
    TraceComputeLoad(key, built ? "built" : "failed", detail);
}

void TraceComputeCreate(const ComputePipelineKey& key, const char* builder, std::chrono::steady_clock::time_point start, std::size_t words, std::uint64_t programAddress) noexcept {
    if (!Graphics::PipelineIdsTraced() || key.identity.Empty()) return;
    char detail[256];
    std::snprintf(detail, sizeof(detail), "(%s, %.0f ms, %zu SPIR-V words, program 0x%llx)", builder, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(), words, static_cast<unsigned long long>(programAddress));
    Graphics::TracePipelineId("create", ComputePipelineIdOf(key).data(), "built", detail);
}

}

constexpr std::uint64_t WorkgroupMemoryGranule = 1u << 20u;

struct WorkgroupMemory {
    VkDevice device = VK_NULL_HANDLE;
    PFN_vkDestroyDescriptorPool destroyPool = nullptr;
    std::unique_ptr<Graphics::DeviceBuffer> buffer;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    ~WorkgroupMemory() {
        buffer.reset();
        if (pool != VK_NULL_HANDLE) destroyPool(device, pool, nullptr);
    }
};

struct ScratchPool {
    VkDevice device = VK_NULL_HANDLE;
    PFN_vkDestroyDescriptorPool destroyPool = nullptr;
    std::unique_ptr<Graphics::DeviceBuffer> buffer;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    std::uint64_t slots = 0;
    std::uint64_t headerBytes = 0;
    std::uint64_t bytes = 0;
    std::uint64_t lastUse = 0;
    ~ScratchPool() {
        buffer.reset();
        if (pool != VK_NULL_HANDLE) destroyPool(device, pool, nullptr);
    }
};

void ZeroScratchPoolHeader(const Graphics::Context& context, const ScratchPool& pool) {
    Graphics::CommandBatch batch(context);
    context.Resolved(&Graphics::DeviceFunctions::cmdFillBuffer, "vkCmdFillBuffer")(batch.Handle(), pool.buffer->Handle(), 0, pool.headerBytes, 0u);
    Graphics::RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    batch.SubmitAndWait();
}

std::uint64_t MebibytesFromEnvironment(const char* name, std::uint64_t fallback) {
    std::uint64_t mebibytes = fallback;
    if (const char* text = std::getenv(name)) {
        char* end = nullptr;
        const auto parsed = std::strtoull(text, &end, 10);
        if (end != text && *end == 0 && parsed != 0) mebibytes = parsed;
    }
    return mebibytes << 20u;
}

std::uint64_t ScratchPoolCapBytes() {
    static const std::uint64_t bytes = MebibytesFromEnvironment("APS5_SCRATCH_POOL_MIB", 64);
    return bytes;
}

constexpr std::uint64_t ScratchPoolBufferLimit = std::uint64_t{1} << 31u;

std::uint64_t ScratchPoolTotalBytes() {
    static const std::uint64_t bytes = MebibytesFromEnvironment("APS5_SCRATCH_POOL_TOTAL_MIB", 256);
    return bytes;
}

struct VulkanDevice::State {
    bool compileOnly = false;
    CompileOnly::Warm warm = CompileOnly::Warm::None;
    bool probeCompiles = false;
    std::mutex warmMutex;
    bool warmStarted = false;
    std::stop_source warmStop;
    struct WarmCounters {
        std::atomic<std::uint64_t> needed{0}, created{0}, resident{0}, wouldCompile{0}, unprobed{0}, skipped{0}, refused{0}, cancelled{0}, failed{0};
        std::atomic<double> longestMilliseconds{0};
    } warmCounters;
    void* library = nullptr;
    PFN_vkGetInstanceProcAddr instanceProc = nullptr;
    PFN_vkGetDeviceProcAddr deviceProc = nullptr;
    VkInstance instance = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    VkCommandPool pool = VK_NULL_HANDLE;
    void* window = nullptr;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkExtent2D extent{};
    std::vector<VkImage> images;
    VkFence acquireFence = VK_NULL_HANDLE;
    VkCommandBuffer hmdCommands = VK_NULL_HANDLE;
    std::unique_ptr<PresentationScaler> hmdScaler;
    VkFence hmdFence = VK_NULL_HANDLE;
    VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR;
    std::uint64_t presentedAddress = 0;
    struct RetiredSwapchain {
        VkSwapchainKHR swapchain = VK_NULL_HANDLE;
        std::vector<VkSemaphore> rendered;
    };
    std::vector<VkSemaphore> rendered;
    std::vector<RetiredSwapchain> retiredSwapchains;
    VkPhysicalDeviceMemoryProperties memoryProperties{};
    VkBuffer uploadBuffer = VK_NULL_HANDLE;
    VkDeviceMemory uploadMemory = VK_NULL_HANDLE;
    void* uploadMapping = nullptr;
    VkDeviceSize uploadSize = 0;
    VkPhysicalDeviceProperties properties{};
    std::string driverInfo;
    VkDriverId driverId = VK_DRIVER_ID_MAX_ENUM;
    std::uint32_t pixelFunctionStorageDwords = 4096u;
    bool individuallyFreeDescriptorSets = false;
    bool tessellationPipelineCache = true;
    bool orderedInterlockEpilogs = false;
    PFN_vkGetCalibratedTimestampsKHR calibratedTimestamps = nullptr;
    PFN_vkCmdSetCheckpointNV checkpointMarker = nullptr;
    PFN_vkCmdWriteBufferMarkerAMD bufferMarker = nullptr;
    VkBuffer markerBuffer = VK_NULL_HANDLE;
    VkDeviceMemory markerMemory = VK_NULL_HANDLE;
    void* markerMapping = nullptr;
    bool deviceLostHook = false;
    std::atomic<bool> hookRetired{false};
    std::atomic<unsigned> hookActive{0};
    bool deferDestruction = false;
    PFN_vkGetDeviceProcAddr contextDeviceProc = nullptr;
    VkTimeDomainKHR hostTimeDomain = VK_TIME_DOMAIN_DEVICE_KHR;
    VkPhysicalDeviceSubgroupProperties subgroup{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES};
    std::vector<std::uint32_t> capabilities{1};
    std::vector<std::string_view> spirvExtensions;
    std::unique_ptr<const ShaderDeviceProfile> shaderProfile;
    bool tessellationShader = false;
    bool spirv14 = false;
    bool meshShader = false;
    bool fragmentShaderBarycentric = false;
    bool shaderTerminateInvocation = false;
    bool fusedExactArithmetic = false;
    bool fragmentBarycentricBuiltins = false;
    bool barycentricBuiltinsReadFragCoord = false;
    bool barycentricBuiltinsWrong = false;
    bool hostInterpolationFirst = false;
    bool geometryShader = false;
    bool multiViewport = false;
    bool largePoints = false;
    bool sampleRateShading = false;
    bool storageImageMultisample = false;
    bool storageImageWriteWithoutFormat = false;
    bool shaderClipDistance = false;
    bool shaderCullDistance = false;
    bool shaderClock = false;
    bool narrowSubgroupClock = false;
    bool float64DenormPreserve = false;
    bool float16DenormPreserve = false;
    bool coupledF16F64Denorms = false;
    bool float32FlushToZeroCandidate = false;
    bool float32FlushToZero = false;
    bool float32FlushComputeOnly = false;
    bool float16WidenNans = false;
    bool float16NarrowNans = false;
    bool float32DenormPreserve = false;
    bool float16HostNanCandidate = false;
    bool float16HostNans = false;
    bool float16FusedFmaCandidate = false;
    bool float16FusedFma = false;
    bool probingFloatControls = false;
    bool demoteToHelperInvocation = false;
    bool earlyFragmentSampleMaskTestBeforeSampleCounting = false;
    bool robustBufferAccess2 = false;
    bool exactRobustLoads = false;
    bool subgroupControlBarriers = true;
    bool workgroupScopeFences = true;
    bool ldsLockFences = false;
    bool laneOrderedLdsAtomics = false;
    bool deviceAtomicWorkgroupMemoryBarriers = false;
    bool coherentLoopLoadBarriers = false;
    bool descriptorIndexing = false;
    bool storageBufferUpdateAfterBind = false;
    bool sampledImageUpdateAfterBind = false;
    bool descriptorBindingPartiallyBound = false;
    bool descriptorBindingVariableDescriptorCount = false;
    bool runtimeDescriptorArray = false;
    bool storageImageUpdateAfterBind = false;
    bool updateUnusedWhilePending = false;
    bool bindlessImages = false;
    std::string bindlessUnsupported;
    bool nullDescriptor = false;
    std::unique_ptr<Graphics::BindlessTable> bindlessTable;
    std::unique_ptr<Graphics::TextureService> textureService;
    VkPhysicalDeviceDescriptorIndexingPropertiesEXT descriptorIndexingProperties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_PROPERTIES_EXT};
    bool recordsAfterBindLimits = false;
    bool imageInt64Atomics = false;
    bool bufferInt64Atomics = false;
    bool sharedInt64Atomics = false;
    bool viewportIndexLayer = false;
    bool imageFormatList = false;
    bool imageViewFormatReinterpretation = true;
    bool fmaFloat16 = false;
    bool fmaFloat32 = false;
    bool primitiveListRestart = false;
    bool depthClipControl = false;
    bool depthClipEnable = false;
    bool graphicsPipelineLibrary = false;
    bool pipelineLinkTimeOptimization = true;
    bool dynamicColorWriteMask = false;
    bool dynamicDepthBiasEnable = false;
    bool depthBiasControl = false;
    bool depthBiasForceUnorm = false;
    bool depthBiasFloat = false;
    bool depthBiasExact = false;
    bool imageViewMinLod = false;
    bool imageViewMinLodExtension = false;
    bool shaderResourceMinLod = false;
    bool shaderImageMinLod = false;
    bool pipelineExecutableInfo = false;
    bool pipelineCreationCacheControl = false;
    bool maintenance8 = false;
    bool pushDescriptors = false;
    bool depthUploadImage = false;
    bool maintenance5 = false;
    bool fillModeNonSolid = false;
    bool wideLines = false;
    std::uint32_t srgbDecodeFormats = 0;
    std::array<std::uint64_t, 2> storageReadFormats{};
    std::uint32_t srgbCopyFormats = 0;
    std::uint32_t scaledSampledFormats = 0;
    std::uint32_t optionalSampledFormats = 0;
    bool storageImageWithoutFormat = false;
    VkSampleCountFlags sampleLocationSampleCounts = 0;
    VkSampleCountFlags sampleLocationGridSampleCounts = 0;
    std::array<VkExtent2D, 4> sampleLocationGridSizes{};
    bool shaderStencilExport = false;
    bool depthClamp = false;
    bool depthBounds = false;
    bool depthBiasClamp = false;
    bool dualSrcBlend = false;
    bool logicOp = false;
    bool independentBlend = false;
    bool occlusionQueryPrecise = false;
    VkDeviceSize hostImportAlignment = 0;
    VkDeviceSize maxMemoryAllocationSize = 0;
    Graphics::MemoryPolicy memoryPolicy{};
    bool hostPointerImport = false;
    bool earlyLabelReapOwed = false;
    bool dmaBufImport = false;
    bool sparseBinding = false;
    bool sparseResidencyBuffer = false;
    bool sparseResidencyAliased = false;
    bool sparseResidencyImage2D = false;
    std::uint32_t queueFamily = 0;
    bool queueTimestamps = false;
    std::uint32_t sparseFamily = VK_QUEUE_FAMILY_IGNORED;
    std::uint32_t sparseIndex = 0;
    VkQueue sparseQueue = VK_NULL_HANDLE;
    std::mutex sparseQueueMutex;
    VkQueue settleQueue = VK_NULL_HANDLE;
    std::uint32_t settleFamily = 0;
    VkCommandPool settlePool = VK_NULL_HANDLE;
    std::mutex settleQueueMutex;
    VkQueue presentQueue = VK_NULL_HANDLE;
    std::mutex presentQueueMutex;
    bool memoryBudget = false;
    bool pageableDeviceLocalMemory = false;
    bool depthRangeUnrestricted = false;
    bool samplerAnisotropy = false;
    bool textureCompressionBC = false;
    bool samplerFilterMinmax = false;
    bool samplerMirrorClampToEdge = false;
    bool nonSeamlessCubeMap = false;
    bool borderColorSwizzle = false;
    bool borderColorSwizzleFromImage = false;
    VkSampleCountFlags mergedCoverageSampleCounts = 0;
    bool customBorderColor = false;
    std::uint32_t maxCustomBorderColorSamplers = 0;
    std::atomic<std::uint32_t> customBorderColorSamplers{0};
    VkSampleCountFlags truncatedCoverageSampleCounts = 0;
    bool mixedAttachmentSamples = false;
    bool fragmentShaderPixelInterlock = false;
    bool conservativeRasterization = false;
    bool provokingVertexLast = false;
    bool provokingVertexModePerPipeline = false;
    bool timelineSemaphores = false;
    bool computeWave32 = false;
    bool meshWave32 = false;
    bool pixelWave32 = false;
    std::uint32_t maxComputeSubgroupSize = 0;
    std::uint32_t minComputeSubgroupSize = 0;
    bool spannedAnySubgroup = false;
    bool computeFullSubgroups = false;
    bool spannedWaves = false;
    bool drawIndirectFirstInstance = false;
    bool multiDrawIndirect = false;
    bool drawIndirectCount = false;
    bool indexedIndirectPatches = true;
    Graphics::DeviceFunctions deviceFunctions;
    bool functionsReady = false;
    Graphics::StorageImageFormatCache storageImageFormats;
    Graphics::Context context;
    bool contextReady = false;
    std::atomic<bool> handoverClosed{false};
    std::unique_ptr<Graphics::TextureDetiler> detiler;
    std::unique_ptr<Graphics::Recorder> recorder;
    std::vector<std::pair<std::array<std::uint32_t, 4>, std::shared_ptr<Graphics::DeviceBuffer>>> patternBuffers;
    struct RepeatedFill {
        std::size_t bytes = 0;
        std::array<std::uint32_t, 4> pattern{};
        std::uint64_t generation = 0;
        std::uint64_t importSerial = 0;
        std::uint64_t unwatchSerial = 0;
    };
    std::unordered_map<std::uint64_t, RepeatedFill> repeatedFills;
    VkDescriptorSetLayout workgroupMemoryLayout = VK_NULL_HANDLE;
    std::shared_ptr<WorkgroupMemory> workgroupMemory;
    std::shared_ptr<WorkgroupMemory> splitStateMemory;
    std::shared_ptr<WorkgroupMemory> splitSelectMemory;
    VkPipelineLayout splitSelectLayout = VK_NULL_HANDLE;
    VkPipeline splitSelectPipeline = VK_NULL_HANDLE;
    std::shared_ptr<Graphics::Buffer> splitTargets;
    std::uint64_t splitTargetBytes = 0;
    std::mutex scratchPoolsMutex;
    std::map<ShaderRecompiler::PipelineIdentity, std::shared_ptr<ScratchPool>> scratchPools;
    std::uint64_t scratchPoolUses = 0;
    AgcDriver::Mutex computePipelinesMutex;
    std::map<ComputePipelineKey, std::shared_ptr<ComputePipelineObjects>> computePipelines;
    struct PendingComputeBuild {
        std::shared_future<std::shared_ptr<ComputePipelineObjects>> result;
        bool background;
        std::uint64_t program = 0;
        std::uint64_t words = 0;
        std::chrono::steady_clock::time_point started{};
    };
    std::map<ComputePipelineKey, PendingComputeBuild> computePipelinesBuilding;
    std::set<ComputePipelineKey> computePipelinesQueued;
    std::set<ComputePipelineKey> computePipelinesAdmitting;
    std::map<ComputePipelineKey, std::chrono::steady_clock::duration> computePipelineWaits;
    std::set<ComputePipelineKey> computePipelinesFailed;
    ComputeFirstUses computeFirstUses;
    std::set<ComputePipelineKey> computeReplayJoins;
    std::mutex prebuiltGraphicsKeysMutex;
    std::unordered_set<std::uint64_t> prebuiltGraphicsKeys;
    std::unordered_set<std::uint64_t> queuedGraphicsKeys;
    std::unordered_set<std::uint64_t> prebuildingGraphicsKeys;
    std::condition_variable prebuiltGraphicsKeysSettled;
    std::shared_ptr<Graphics::PipelineJournalReplay> journalReplay;
    std::atomic<bool> journalReplayPending{false};
    std::stop_source prebuildStop;
    std::atomic<std::uint64_t> computePipelinesCreated{0};
    std::unique_ptr<Graphics::GpuColorTransfer> colorTransfer;
    std::shared_ptr<Graphics::BufferPool> bufferPool;
    std::unique_ptr<Graphics::Buffer> emptyBuffer;
    std::unique_ptr<Graphics::Buffer> oversizedBuffer;
    std::unique_ptr<Graphics::Buffer> atomicLockTable;
    std::unique_ptr<Graphics::Buffer> shaderSampleCounter;
    std::unique_ptr<Graphics::PlaceholderImages> placeholderImages;
    std::unique_ptr<Graphics::TextureCache> textureCache;
    std::unique_ptr<Graphics::PipelineJournalUse> pipelineCacheUse;
    bool persistPipelines = true;
    std::unique_ptr<Graphics::PipelineCache> pipelineCache;
    std::filesystem::path computeCompileHelper;
    std::size_t computeCompileHelperMinWords = 262144u;
    std::uint32_t computeCompileHelperJobs = 0u;
    ComputeHelperSlots computeHelperSlots;
    std::atomic<std::uint64_t> computePipelinesCompiledByHelper{0};
    std::atomic<std::uint64_t> computeHelperCapturesNotPrepared{0};
    std::atomic<std::uint64_t> computeHelperRuns{0};
    std::atomic<bool> computeHelperUnstartable{false};
    std::unique_ptr<Graphics::DescriptorCache> descriptorCache;
    std::unique_ptr<Graphics::VertexInputCache> vertexInputs;
    Graphics::VertexBufferFormats vertexFormats;
    std::unique_ptr<Graphics::SamplerCache> samplerCache;
    Graphics::ResourceCache& resourceCache = Graphics::SharedResourceCache();
    std::shared_ptr<std::vector<std::shared_ptr<Graphics::ShaderResources>>> copiedWriters = std::make_shared<std::vector<std::shared_ptr<Graphics::ShaderResources>>>();
    VkPhysicalDeviceMeshShaderPropertiesEXT meshLimits{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_PROPERTIES_EXT};
    std::unique_ptr<PresentationScaler> scaler;
    std::unique_ptr<PresentationPass> presentation;
    std::unique_ptr<PresentationPass> planePass;
    std::unique_ptr<PerformanceOverlay> overlay;
    std::unique_ptr<PresentationUpscaler> upscaler;
    std::unique_ptr<PerformanceOverlay> keyboard;
    std::unique_ptr<PerformanceOverlay> padStatus;
    VkFormat surfaceFormat = VK_FORMAT_B8G8R8A8_UNORM;
    VkColorSpaceKHR surfaceColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    bool swapchainColorSpaces = false;
    bool hdrMetadata = false;
    std::vector<VkSurfaceFormatKHR> surfaceFormats;
    std::uint64_t surfaceDisplayGeneration = 0;
    std::uint64_t metadataGeneration = 0;
    std::unique_ptr<PresentationScaler> hdrScaler;
    VkFormat hdrScalerSource = VK_FORMAT_UNDEFINED;
    bool imageAcquired = false;
    std::uint32_t acquiredIndex = 0;
    struct PresentSlot {
        VkFence fence = VK_NULL_HANDLE;
        VkCommandBuffer commands = VK_NULL_HANDLE;
        std::shared_ptr<void> kept;
        std::shared_ptr<void> keptPlane;
        std::unique_ptr<Graphics::Buffer> dumpBuffer;
        std::unique_ptr<PresentationScaler> dumpScaler;
        std::uint32_t dumpWidth = 0;
        std::uint32_t dumpHeight = 0;
        std::uint32_t dumpScale = 1;
        bool dumpRecorded = false;
        bool dumpScreenshot = false;
        Screenshot::PixelFormat dumpPixelFormat = Screenshot::PixelFormat::Bgra8;
        int dumpIndex = 0;
        std::vector<std::byte> dumpFallback;
        std::uint32_t imageIndex = 0;
        bool inFlight = false;
        bool shared = false;
        std::uint64_t recorderSerial = 0;
        std::uint64_t previousSerial = 0;
        std::chrono::steady_clock::time_point submittedAt{};
        VkQueryPool queries = VK_NULL_HANDLE;
        std::uint64_t blitBytes = 0;
        bool blitTimed = false;
    };
    std::vector<PresentSlot> presentSlots;
    std::size_t presentCursor = 0;
    std::uint64_t lastPresentSerial = 0;
    struct RetiredRange {
        std::uint64_t afterSerial;
        std::uint64_t throughSerial;
    };
    std::deque<RetiredRange> retiredRanges;
    AgcDriver::Mutex presentMutex;
    bool queuePending = false;
    bool queueGuestFrame = false;
    bool presentingGuestFrame = false;
    std::uint32_t traceWidth = 0;
    std::uint32_t traceHeight = 0;
    std::uint64_t traceSerial = 0;
    bool tracePending = false;
    std::uint32_t queueIndex = 0;
    int nextDumpIndex = 0;
    bool nextDumpScreenshot = false;
    std::vector<std::byte> nextDumpFallback;
    FrameDumpWriter dumpWriter;

    template<typename TFunction>
    TFunction InstanceFunction(const char* name) const {
        auto function = reinterpret_cast<TFunction>(instanceProc(instance, name));
        if (function == nullptr) {
            throw std::runtime_error(std::string("Vulkan instance function missing: ") + name);
        }
        return function;
    }

    template<typename TFunction>
    TFunction DeviceFunction(Graphics::FunctionName name) const {
        ++Graphics::DeviceProcLookups();
        auto function = reinterpret_cast<TFunction>(deviceProc(device, name.Value()));
        if (function == nullptr) {
            throw std::runtime_error(std::string("Vulkan device function missing: ") + name.Value());
        }
        return function;
    }

    void CreateWorkgroupMemoryLayout() {
        const VkDescriptorSetLayoutBinding binding{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        info.bindingCount = 1;
        info.pBindings = &binding;
        check(DeviceFunction<PFN_vkCreateDescriptorSetLayout>("vkCreateDescriptorSetLayout")(device, &info, nullptr, &workgroupMemoryLayout), "vkCreateDescriptorSetLayout workgroup memory");
    }

    std::shared_ptr<WorkgroupMemory> WorkgroupMemoryFor(const Graphics::Context& context, std::uint32_t x, std::uint32_t y, std::uint32_t z, std::uint32_t dwords) {
        const std::uint64_t range = properties.limits.maxStorageBufferRange;
        const auto groupBytes = static_cast<std::uint64_t>(dwords) * 4u;
        std::uint64_t groups = 1;
        for (const std::uint64_t count : {x, y, z}) {
            if (count != 0u && groups > range / groupBytes / count) {
                throw std::runtime_error("Vulkan dispatch: the LDS of " + std::to_string(x) + "x" + std::to_string(y) + "x" + std::to_string(z) + " workgroups of " + std::to_string(groupBytes) + " bytes each is over maxStorageBufferRange " + std::to_string(range));
            }
            groups *= count;
        }
        const auto bytes = std::max<std::uint64_t>(groups, 1u) * groupBytes;
        if (workgroupMemory != nullptr && workgroupMemory->buffer->Size() >= bytes) return workgroupMemory;
        const auto size = std::min<std::uint64_t>((bytes + WorkgroupMemoryGranule - 1u) / WorkgroupMemoryGranule * WorkgroupMemoryGranule, range);
        workgroupMemory = StorageMemory(context, size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        return workgroupMemory;
    }

    std::shared_ptr<WorkgroupMemory> SplitStateFor(const Graphics::Context& context, std::uint64_t bytes) {
        const std::uint64_t range = properties.limits.maxStorageBufferRange;
        if (bytes > range) throw std::runtime_error("Vulkan dispatch: the split state of " + std::to_string(bytes) + " bytes is over maxStorageBufferRange " + std::to_string(range) + "; lower APS5_SPLIT_STATE_LANES");
        if (splitStateMemory != nullptr && splitStateMemory->buffer->Size() >= bytes) return splitStateMemory;
        splitStateMemory = StorageMemory(context, std::min<std::uint64_t>((bytes + WorkgroupMemoryGranule - 1u) / WorkgroupMemoryGranule * WorkgroupMemoryGranule, range), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        return splitStateMemory;
    }

    std::shared_ptr<WorkgroupMemory> StorageMemory(const Graphics::Context& context, std::uint64_t size, VkBufferUsageFlags usage) {
        auto memory = std::make_shared<WorkgroupMemory>();
        memory->device = device;
        memory->destroyPool = DeviceFunction<PFN_vkDestroyDescriptorPool>("vkDestroyDescriptorPool");
        memory->buffer = std::make_unique<Graphics::DeviceBuffer>(context, static_cast<std::size_t>(size), usage);
        const VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1};
        VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        poolInfo.maxSets = 1;
        poolInfo.poolSizeCount = 1;
        poolInfo.pPoolSizes = &poolSize;
        check(DeviceFunction<PFN_vkCreateDescriptorPool>("vkCreateDescriptorPool")(device, &poolInfo, nullptr, &memory->pool), "vkCreateDescriptorPool workgroup memory");
        VkDescriptorSetAllocateInfo allocation{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        allocation.descriptorPool = memory->pool;
        allocation.descriptorSetCount = 1;
        allocation.pSetLayouts = &workgroupMemoryLayout;
        check(DeviceFunction<PFN_vkAllocateDescriptorSets>("vkAllocateDescriptorSets")(device, &allocation, &memory->set), "vkAllocateDescriptorSets workgroup memory");
        const VkDescriptorBufferInfo described{memory->buffer->Handle(), 0, size};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = memory->set;
        write.dstBinding = 0;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        write.pBufferInfo = &described;
        DeviceFunction<PFN_vkUpdateDescriptorSets>("vkUpdateDescriptorSets")(device, 1, &write, 0, nullptr);
        return memory;
    }

    std::shared_ptr<ScratchPool> ScratchPoolFor(const Graphics::Context& context, const ShaderRecompiler::PipelineIdentity& identity, std::uint32_t slotDwords, std::uint64_t groups) {
        const auto range = std::min<std::uint64_t>(properties.limits.maxStorageBufferRange, ScratchPoolBufferLimit);
        const auto slotBytes = (static_cast<std::uint64_t>(slotDwords) + 2u) * 4u;
        if (slotBytes > range) {
            throw std::runtime_error("Vulkan dispatch: one scratch pool slot of " + std::to_string(slotBytes) + " bytes is over the scratch pool buffer limit of " + std::to_string(range) + " bytes");
        }
        const auto capSlots = std::max<std::uint64_t>(std::min({ScratchPoolCapBytes(), ScratchPoolTotalBytes(), range}) / slotBytes, 1u);
        const auto wanted = std::clamp<std::uint64_t>(groups, 1u, capSlots);
        std::lock_guard lock(scratchPoolsMutex);
        const auto use = ++scratchPoolUses;
        if (const auto found = scratchPools.find(identity); found != scratchPools.end() && found->second->slots >= wanted) {
            found->second->lastUse = use;
            return found->second;
        }
        const auto size = wanted * slotBytes;
        EvictScratchPools(identity, size);
        auto created = std::make_shared<ScratchPool>();
        created->device = device;
        created->destroyPool = DeviceFunction<PFN_vkDestroyDescriptorPool>("vkDestroyDescriptorPool");
        created->slots = wanted;
        created->headerBytes = wanted * 2u * 4u;
        created->bytes = size;
        created->lastUse = use;
        created->buffer = std::make_unique<Graphics::DeviceBuffer>(context, static_cast<std::size_t>(size), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        const VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1};
        VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        poolInfo.maxSets = 1;
        poolInfo.poolSizeCount = 1;
        poolInfo.pPoolSizes = &poolSize;
        check(DeviceFunction<PFN_vkCreateDescriptorPool>("vkCreateDescriptorPool")(device, &poolInfo, nullptr, &created->pool), "vkCreateDescriptorPool scratch pool");
        VkDescriptorSetAllocateInfo allocation{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        allocation.descriptorPool = created->pool;
        allocation.descriptorSetCount = 1;
        allocation.pSetLayouts = &workgroupMemoryLayout;
        check(DeviceFunction<PFN_vkAllocateDescriptorSets>("vkAllocateDescriptorSets")(device, &allocation, &created->set), "vkAllocateDescriptorSets scratch pool");
        const VkDescriptorBufferInfo described{created->buffer->Handle(), 0, size};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = created->set;
        write.dstBinding = 0;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        write.pBufferInfo = &described;
        DeviceFunction<PFN_vkUpdateDescriptorSets>("vkUpdateDescriptorSets")(device, 1, &write, 0, nullptr);
        ZeroScratchPoolHeader(context, *created);
        scratchPools[identity] = created;
        return created;
    }

    void EvictScratchPools(const ShaderRecompiler::PipelineIdentity& identity, std::uint64_t needed) {
        scratchPools.erase(identity);
        std::uint64_t held = 0;
        for (const auto& [key, pool] : scratchPools) held += pool->bytes;
        while (!scratchPools.empty() && held + needed > ScratchPoolTotalBytes()) {
            const auto oldest = std::min_element(scratchPools.begin(), scratchPools.end(), [](const auto& left, const auto& right) { return left.second->lastUse < right.second->lastUse; });
            held -= oldest->second->bytes;
            scratchPools.erase(oldest);
        }
    }

    void CreateMarkerBuffer() {
        bufferMarker = DeviceFunction<PFN_vkCmdWriteBufferMarkerAMD>("vkCmdWriteBufferMarkerAMD");
        VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        buffer.size = 2 * sizeof(std::uint32_t);
        buffer.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        buffer.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        check(DeviceFunction<PFN_vkCreateBuffer>("vkCreateBuffer")(device, &buffer, nullptr, &markerBuffer), "vkCreateBuffer buffer markers");
        VkMemoryRequirements requirements{};
        DeviceFunction<PFN_vkGetBufferMemoryRequirements>("vkGetBufferMemoryRequirements")(device, markerBuffer, &requirements);
        std::uint32_t memoryType = memoryProperties.memoryTypeCount;
        const auto flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        for (std::uint32_t i = 0; i < memoryProperties.memoryTypeCount; ++i) {
            if ((requirements.memoryTypeBits & (1u << i)) != 0 && (memoryProperties.memoryTypes[i].propertyFlags & flags) == flags) {
                memoryType = i;
                break;
            }
        }
        require(memoryType < memoryProperties.memoryTypeCount, "coherent host memory for buffer markers is unavailable");
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.allocationSize = requirements.size;
        allocation.memoryTypeIndex = memoryType;
        check(Graphics::MemoryAccounting::Allocate(DeviceFunction<PFN_vkAllocateMemory>("vkAllocateMemory"), device, 0, allocation, &markerMemory), "vkAllocateMemory buffer markers");
        Graphics::MemoryAccounting::Record(device, markerMemory, allocation, memoryProperties, "buffer markers");
        check(DeviceFunction<PFN_vkBindBufferMemory>("vkBindBufferMemory")(device, markerBuffer, markerMemory, 0), "vkBindBufferMemory buffer markers");
        check(DeviceFunction<PFN_vkMapMemory>("vkMapMemory")(device, markerMemory, 0, buffer.size, 0, &markerMapping), "vkMapMemory buffer markers");
        std::memset(markerMapping, 0, buffer.size);
    }

    void Upload(std::span<const std::byte> pixels) {
        if (uploadSize < pixels.size()) {
            if (uploadMapping) DeviceFunction<PFN_vkUnmapMemory>("vkUnmapMemory")(device, uploadMemory);
            uploadMapping = nullptr;
            if (uploadBuffer) DeviceFunction<PFN_vkDestroyBuffer>("vkDestroyBuffer")(device, uploadBuffer, nullptr);
            uploadBuffer = VK_NULL_HANDLE;
            if (uploadMemory) Graphics::MemoryAccounting::Free(DeviceFunction<PFN_vkFreeMemory>("vkFreeMemory"), device, uploadMemory);
            uploadMemory = VK_NULL_HANDLE;
            uploadSize = 0;
            VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
            buffer.size = pixels.size();
            buffer.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            buffer.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            check(DeviceFunction<PFN_vkCreateBuffer>("vkCreateBuffer")(device, &buffer, nullptr, &uploadBuffer), "vkCreateBuffer display upload");
            VkMemoryRequirements requirements{};
            DeviceFunction<PFN_vkGetBufferMemoryRequirements>("vkGetBufferMemoryRequirements")(device, uploadBuffer, &requirements);
            std::uint32_t memoryType = memoryProperties.memoryTypeCount;
            const auto flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
            for (std::uint32_t i = 0; i < memoryProperties.memoryTypeCount; ++i) {
                if ((requirements.memoryTypeBits & (1u << i)) != 0 && (memoryProperties.memoryTypes[i].propertyFlags & flags) == flags) {
                    memoryType = i;
                    break;
                }
            }
            require(memoryType < memoryProperties.memoryTypeCount, "coherent host upload memory is unavailable");
            VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            allocation.allocationSize = requirements.size;
            allocation.memoryTypeIndex = memoryType;
            check(Graphics::MemoryAccounting::Allocate(DeviceFunction<PFN_vkAllocateMemory>("vkAllocateMemory"), device, 0, allocation, &uploadMemory), "vkAllocateMemory display upload");
            Graphics::MemoryAccounting::Record(device, uploadMemory, allocation, memoryProperties, "display upload");
            check(DeviceFunction<PFN_vkBindBufferMemory>("vkBindBufferMemory")(device, uploadBuffer, uploadMemory, 0), "vkBindBufferMemory display upload");
            check(DeviceFunction<PFN_vkMapMemory>("vkMapMemory")(device, uploadMemory, 0, pixels.size(), 0, &uploadMapping), "vkMapMemory display upload");
            uploadSize = pixels.size();
        }
        std::memcpy(uploadMapping, pixels.data(), pixels.size());
    }

    bool SharedSlotInFlight() {
        std::lock_guard lock(presentMutex);
        return std::any_of(presentSlots.begin(), presentSlots.end(), [](const auto& slot) { return slot.inFlight && slot.shared; });
    }

    bool CopiedWriterOverlaps(std::uint64_t address, std::size_t bytes) const {
        const auto overlaps = [&](const auto& writer) { return writer->CopiedWritesOverlap(address, bytes); };
        return std::any_of(copiedWriters->begin(), copiedWriters->end(), overlaps) || std::any_of(Graphics::DrawCopiedWriters()->begin(), Graphics::DrawCopiedWriters()->end(), overlaps);
    }

    void DestroyRetiredSwapchains() {
        if (retiredSwapchains.empty()) return;
        const auto destroySemaphore = DeviceFunction<PFN_vkDestroySemaphore>("vkDestroySemaphore");
        const auto destroySwapchain = DeviceFunction<PFN_vkDestroySwapchainKHR>("vkDestroySwapchainKHR");
        for (const auto& retired : retiredSwapchains) {
            for (auto semaphore : retired.rendered) {
                if (semaphore) destroySemaphore(device, semaphore, nullptr);
            }
            destroySwapchain(device, retired.swapchain, nullptr);
        }
        retiredSwapchains.clear();
    }

    void RetireSlot(PresentSlot& slot, bool lost = false) {
        slot.inFlight = false;
        if (presentation) presentation->Release(static_cast<std::size_t>(&slot - presentSlots.data()));
        if (upscaler) upscaler->Release(static_cast<std::size_t>(&slot - presentSlots.data()));
        if (planePass) planePass->Release(static_cast<std::size_t>(&slot - presentSlots.data()));
        slot.kept.reset();
        slot.keptPlane.reset();
        if (slot.dumpRecorded) {
            slot.dumpRecorded = false;
            if (!lost) WriteFrameDump(slot);
        }
        if (slot.blitTimed && slot.queries != VK_NULL_HANDLE && !lost) {
            std::uint64_t stamps[2] = {};
            const auto queried = DeviceFunction<PFN_vkGetQueryPoolResults>("vkGetQueryPoolResults")(device, slot.queries, 0, 2, sizeof(stamps), stamps, sizeof(std::uint64_t), VK_QUERY_RESULT_64_BIT);
            if (queried == VK_ERROR_DEVICE_LOST && recorder) recorder->NoteDeviceLost();
            if (queried == VK_SUCCESS && stamps[1] > stamps[0]) {
                Graphics::Recorder::AddGpuTiming(Graphics::Recorder::CommandClass::PresentBlit, static_cast<double>(stamps[1] - stamps[0]) * properties.limits.timestampPeriod, slot.blitBytes);
            }
        }
        if (!recorder) return;
        const auto afterFlip = recorder->NewestSubmitted() - slot.recorderSerial;
        presentCounters.batchesAfterFlip += afterFlip;
        if (auto* frame = PerformanceContext::Current()) frame->NoteRetired(afterFlip, 0, 0);
        retiredRanges.push_back({slot.previousSerial, slot.recorderSerial});
        SettleRetired(false);
    }

    void SettleRetired(bool force) {
        const auto newest = recorder->NewestSubmitted();
        while (!retiredRanges.empty()) {
            const auto range = retiredRanges.front();
            std::size_t missing = 0;
            const auto batches = recorder->CompletedBatches(range.afterSerial, range.throughSerial, missing);
            if (missing != 0 && !force && newest < range.afterSerial + Graphics::Recorder::CompletedRingSize / 2) break;
            retiredRanges.pop_front();
            double busyMs = 0, firstNs = 0, lastNs = 0;
            bool stamped = false;
            std::uint64_t checked = 0, overwritten = 0;
            for (const auto& batch : batches) {
                if (batch.gpuEndNs > batch.gpuStartNs) {
                    busyMs += (batch.gpuEndNs - batch.gpuStartNs) / 1e6;
                    firstNs = stamped ? std::min(firstNs, batch.gpuStartNs) : batch.gpuStartNs;
                    lastNs = stamped ? std::max(lastNs, batch.gpuEndNs) : batch.gpuEndNs;
                    stamped = true;
                }
                if (batch.readGeneration == 0) continue;
                for (const auto& [begin, end] : batch.reads) {
                    ++checked;
                    GuestMemory::CollectWritesUncached(begin, end - begin);
                    if (!GuestMemory::UnchangedSince(begin, end - begin, batch.readGeneration)) ++overwritten;
                }
            }
            const double gapMs = stamped ? (lastNs - firstNs) / 1e6 - busyMs : 0;
            if (auto* frame = PerformanceContext::Current()) frame->NoteRetired(0, busyMs, gapMs);
            if (stamped && missing == 0) Graphics::Recorder::NoteFrameGpuBusy(busyMs);
            presentCounters.gpuBusyMs += busyMs;
            presentCounters.gpuGapMs += gapMs;
            presentCounters.gpuUnread += missing;
            presentCounters.readsChecked += checked;
            presentCounters.readsOverwritten += overwritten;
        }
    }

    void WriteFrameDump(PresentSlot& slot) {
        require(slot.dumpBuffer != nullptr, "frame dump was not recorded");
        slot.dumpBuffer->Invalidate();
        const auto full = slot.dumpBuffer->Bytes();
        const auto index = slot.dumpIndex;
        if (slot.dumpScreenshot) {
            require(full.size() == static_cast<std::size_t>(slot.dumpWidth) * slot.dumpHeight * 4, "invalid screenshot pixels");
            dumpWriter.Enqueue(index, slot.dumpWidth, slot.dumpHeight, true, std::vector<std::byte>(full.begin(), full.end()), slot.dumpPixelFormat);
            slot.dumpFallback.clear();
            return;
        }
        const auto scale = slot.dumpScale;
        require(scale != 0 && full.size() == static_cast<std::size_t>(slot.dumpWidth) * slot.dumpHeight * 4, "invalid frame dump pixels");
        std::span<const std::byte> source = full;
        if (slot.dumpFallback.size() == full.size() && std::all_of(full.begin(), full.end(), [](std::byte value) { return value == std::byte{0}; }) &&
            std::any_of(slot.dumpFallback.begin(), slot.dumpFallback.end(), [](std::byte value) { return value != std::byte{0}; })) {
            source = slot.dumpFallback;
            AgcDriver::ProfilePrint_nid_no_patch("[gpu] frame_%03d.bmp: the GPU readback was empty; wrote the CPU decode\n", index);
        }
        const auto width = (slot.dumpWidth + scale - 1) / scale;
        const auto height = (slot.dumpHeight + scale - 1) / scale;
        std::vector<std::byte> pixels(static_cast<std::size_t>(width) * height * 4);
        for (std::uint32_t y = 0; y < height; ++y) {
            for (std::uint32_t x = 0; x < width; ++x) std::memcpy(pixels.data() + (static_cast<std::size_t>(y) * width + x) * 4, source.data() + (static_cast<std::size_t>(y) * scale * slot.dumpWidth + static_cast<std::size_t>(x) * scale) * 4, 4);
        }
        static const auto start = std::chrono::steady_clock::now();
        AgcDriver::ProfilePrint_nid_no_patch("[gpu] frame_%03d.bmp: %ux%u display read back on the GPU at %.1f s\n", index, slot.dumpWidth, slot.dumpHeight, std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
        dumpWriter.Enqueue(index, width, height, false, std::move(pixels));
        slot.dumpFallback.clear();
    }

    void WaitPresentFence(VkFence fence) {
        static const bool poll = std::getenv("APS5_PRESENT_POLL_FENCE") != nullptr;
        if (!poll) {
            check(DeviceFunction<PFN_vkWaitForFences>("vkWaitForFences")(device, 1, &fence, VK_TRUE, std::numeric_limits<std::uint64_t>::max()), "vkWaitForFences present");
            return;
        }
        const auto status = DeviceFunction<PFN_vkGetFenceStatus>("vkGetFenceStatus");
        for (;;) {
            const auto result = status(device, fence);
            if (result == VK_SUCCESS) return;
            if (result != VK_NOT_READY) check(result, "vkGetFenceStatus present");
            const auto until = std::chrono::steady_clock::now() + std::chrono::microseconds(50);
            while (std::chrono::steady_clock::now() < until) std::this_thread::yield();
        }
    }

    ~State() {
        OpenXr::EndSession(device);
        if (textureService != nullptr) textureService->StopAndJoinWorker();
        if (journalReplay != nullptr) {
            journalReplay->Cancel();
            journalReplay->Wait();
            journalReplay.reset();
            Graphics::ReportPipelineJournal();
        }
        contextReady = false;
        if (deviceLostHook && Graphics::DeviceLostOwner() == this) {
            Graphics::SetDeviceLostHook({});
            Graphics::DeviceLostOwner() = nullptr;
            hookRetired.store(true, std::memory_order_release);
            while (hookActive.load(std::memory_order_acquire) != 0) std::this_thread::yield();
        }
        Graphics::ResetCheckpointSnapshots();
        if (compileOnly && device != VK_NULL_HANDLE) {
            {
                std::lock_guard pipelines(computePipelinesMutex);
                computePipelines.clear();
                computePipelinesBuilding.clear();
            }
            if (workgroupMemoryLayout != VK_NULL_HANDLE) DeviceFunction<PFN_vkDestroyDescriptorSetLayout>("vkDestroyDescriptorSetLayout")(device, workgroupMemoryLayout, nullptr);
            descriptorCache.reset();
            atomicLockTable.reset();
            context.bufferPool.reset();
            bufferPool.reset();
            pipelineCache.reset();
            Graphics::MemoryAccounting::ForgetDevice(device);
            reinterpret_cast<PFN_vkDestroyDevice>(deviceProc(device, "vkDestroyDevice"))(device, nullptr);
            device = VK_NULL_HANDLE;
        }
        if (device != VK_NULL_HANDLE) {
            Graphics::QueueSubmitter::RetireDevice(device);
            GuestMemory::RetireFlushHook();
            auto idle = reinterpret_cast<PFN_vkDeviceWaitIdle>(deviceProc(device, "vkDeviceWaitIdle"))(device);
            if (idle != VK_SUCCESS && idle != VK_ERROR_DEVICE_LOST) std::terminate();
            if (teardownLossForTest.exchange(false, std::memory_order_acq_rel)) idle = VK_ERROR_DEVICE_LOST;
            if (recorder && idle == VK_ERROR_DEVICE_LOST) recorder->NoteDeviceLost();
            const auto lost = [&] { return recorder ? recorder->DeviceLost() : idle == VK_ERROR_DEVICE_LOST; };
            {
                std::lock_guard lock(presentMutex);
                for (auto& slot : presentSlots) {
                    if (slot.inFlight) RetireSlot(slot, lost());
                }
                if (recorder) SettleRetired(true);
            }
            for (auto& slot : presentSlots) {
                slot.dumpBuffer.reset();
                slot.dumpScaler.reset();
            }
            if (recorder && !lost()) {
                try {
                    Graphics::PublishAllShadows(context, Graphics::PublishReason::Teardown);
                    recorder->Sync();
                } catch (const std::exception& error) {
                    std::fprintf(stderr, "[gpu] unit shadow teardown: %s\n", error.what());
                }
            }
            Graphics::DestroyShadows(device);
            recorder.reset();
            Graphics::QueueSubmitter::RetireDevice(device);
            textureService.reset();
            Graphics::ClearCachedPipelines(device);
            bindlessTable.reset();
            Graphics::ClearDepthSurfaces(device);
            Graphics::ClearMultisampleTargets(device);
            Graphics::ClearSampleOrders(device);
            Graphics::ClearStagedMerges(device);
            Graphics::ClearSampleZeroColors(device);
            {
                std::lock_guard pipelines(computePipelinesMutex);
                computePipelines.clear();
                computePipelinesBuilding.clear();
                computePipelinesQueued.clear();
                computePipelineWaits.clear();
                computePipelinesFailed.clear();
            }
            Graphics::DropCopiedWriters(*copiedWriters);
            resourceCache.Clear();
            Graphics::ClearRetainedSpaces(device);
            Graphics::ClearCachedTextures(device);
            Graphics::ClearSnapshotCopies(device);
            Graphics::ClearUploadCopies(device);
            Graphics::ClearImageMirrors(device);
            Graphics::ClearHostImports(device, true);
            Graphics::ClearResidentRanges(device);
            patternBuffers.clear();
            repeatedFills.clear();
            workgroupMemory.reset();
            splitStateMemory.reset();
            splitSelectMemory.reset();
            if (splitSelectPipeline != VK_NULL_HANDLE) reinterpret_cast<PFN_vkDestroyPipeline>(deviceProc(device, "vkDestroyPipeline"))(device, splitSelectPipeline, nullptr);
            if (splitSelectLayout != VK_NULL_HANDLE) reinterpret_cast<PFN_vkDestroyPipelineLayout>(deviceProc(device, "vkDestroyPipelineLayout"))(device, splitSelectLayout, nullptr);
            splitTargets.reset();
            scratchPools.clear();
            if (workgroupMemoryLayout != VK_NULL_HANDLE) reinterpret_cast<PFN_vkDestroyDescriptorSetLayout>(deviceProc(device, "vkDestroyDescriptorSetLayout"))(device, workgroupMemoryLayout, nullptr);
            descriptorCache.reset();
            vertexInputs.reset();
            emptyBuffer.reset();
            oversizedBuffer.reset();
            atomicLockTable.reset();
            shaderSampleCounter.reset();
            placeholderImages.reset();
            samplerCache.reset();
            textureCache.reset();
            detiler.reset();
            colorTransfer.reset();
            overlay.reset();
            upscaler.reset();
            planePass.reset();
            keyboard.reset();
            padStatus.reset();
            presentation.reset();
            scaler.reset();
            hdrScaler.reset();
            hmdScaler.reset();
            pipelineCache.reset();
            context.bufferPool.reset();
            bufferPool.reset();
            const auto destroyFence = reinterpret_cast<PFN_vkDestroyFence>(deviceProc(device, "vkDestroyFence"));
            if (acquireFence) destroyFence(device, acquireFence, nullptr);
            if (hmdFence) destroyFence(device, hmdFence, nullptr);
            const auto destroyQueryPool = reinterpret_cast<PFN_vkDestroyQueryPool>(deviceProc(device, "vkDestroyQueryPool"));
            for (const auto& slot : presentSlots) {
                if (slot.fence) destroyFence(device, slot.fence, nullptr);
                if (slot.queries) destroyQueryPool(device, slot.queries, nullptr);
            }
            const auto destroySemaphore = reinterpret_cast<PFN_vkDestroySemaphore>(deviceProc(device, "vkDestroySemaphore"));
            for (auto semaphore : rendered) {
                if (semaphore) destroySemaphore(device, semaphore, nullptr);
            }
            DestroyRetiredSwapchains();
            if (uploadMapping) reinterpret_cast<PFN_vkUnmapMemory>(deviceProc(device, "vkUnmapMemory"))(device, uploadMemory);
            if (uploadBuffer) reinterpret_cast<PFN_vkDestroyBuffer>(deviceProc(device, "vkDestroyBuffer"))(device, uploadBuffer, nullptr);
            if (uploadMemory) Graphics::MemoryAccounting::Free(reinterpret_cast<PFN_vkFreeMemory>(deviceProc(device, "vkFreeMemory")), device, uploadMemory);
            if (markerMapping) reinterpret_cast<PFN_vkUnmapMemory>(deviceProc(device, "vkUnmapMemory"))(device, markerMemory);
            if (markerBuffer) reinterpret_cast<PFN_vkDestroyBuffer>(deviceProc(device, "vkDestroyBuffer"))(device, markerBuffer, nullptr);
            if (markerMemory) Graphics::MemoryAccounting::Free(reinterpret_cast<PFN_vkFreeMemory>(deviceProc(device, "vkFreeMemory")), device, markerMemory);
            Graphics::TeardownCheckpointMarkers();
            if (swapchain) reinterpret_cast<PFN_vkDestroySwapchainKHR>(deviceProc(device, "vkDestroySwapchainKHR"))(device, swapchain, nullptr);
            const auto destroyPool = reinterpret_cast<PFN_vkDestroyCommandPool>(deviceProc(device, "vkDestroyCommandPool"));
            const auto destroyDevice = reinterpret_cast<PFN_vkDestroyDevice>(deviceProc(device, "vkDestroyDevice"));
            if (pool != VK_NULL_HANDLE) {
                destroyPool(device, pool, nullptr);
            }
            if (settlePool != VK_NULL_HANDLE) destroyPool(device, settlePool, nullptr);
            Graphics::DestroyRecordingPools(context);
            Graphics::DestroyDeferredObjects(device);
            Graphics::MemoryAccounting::ForgetDevice(device);
            destroyDevice(device, nullptr);
        }
        if (instance != VK_NULL_HANDLE) {
            if (surface) reinterpret_cast<PFN_vkDestroySurfaceKHR>(instanceProc(instance, "vkDestroySurfaceKHR"))(instance, surface, nullptr);
            reinterpret_cast<PFN_vkDestroyInstance>(instanceProc(instance, "vkDestroyInstance"))(instance, nullptr);
        }
        if (library != nullptr) {
            SDL_UnloadObject(library);
        }
    }
};

ComputePipelineReplayResult VulkanDevice::ReplayComputePipeline(const ComputePipelineCapture& capture, std::span<const std::byte> initialCache, bool validateSpirv, bool exportCache, bool exactSpecialization) {
    require(state->compileOnly, "pipeline replay requires a compile-only device");
    const auto start = std::chrono::steady_clock::now();
    const auto elapsed = [](auto since) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - since).count(); };
    capture.Validate();
    ValidateReplayPipelineCache(initialCache, state->properties);
    require((capture.flags & VK_PIPELINE_CREATE_CAPTURE_STATISTICS_BIT_KHR) == 0 || state->pipelineExecutableInfo, "captured pipeline statistics feature is not enabled");
    require(capture.stageFlags == 0 || state->computeFullSubgroups, "captured full compute subgroups are unsupported");
    if (capture.requiredSubgroupSize != 0) {
        VkPhysicalDeviceSubgroupSizeControlPropertiesEXT subgroup{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_PROPERTIES_EXT};
        VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &subgroup};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2")(state->physical, &properties);
        require(state->computeWave32 && capture.requiredSubgroupSize >= subgroup.minSubgroupSize && capture.requiredSubgroupSize <= subgroup.maxSubgroupSize && (subgroup.requiredSubgroupSizeStages & VK_SHADER_STAGE_COMPUTE_BIT) != 0, "captured required subgroup size is unsupported");
    }
    const auto target = Target();
    require(capture.spirv[1] <= target.spirvVersion, "captured SPIR-V version exceeds enabled device support");
    for (std::size_t cursor = 5; cursor < capture.spirv.size(); cursor += capture.spirv[cursor] >> 16u) {
        const auto count = capture.spirv[cursor] >> 16u;
        if ((capture.spirv[cursor] & 0xffffu) == spv::OpCapability) {
            require(count == 2, "captured SPIR-V capability is not enabled");
            const bool supported = CoreVulkanCapability(capture.spirv[cursor + 1]) || (target.sharedInt64Atomics && capture.spirv[cursor + 1] == spv::CapabilityInt64Atomics && SharedOnlyInt64Atomics(capture.spirv)) || std::ranges::find(target.supportedCapabilities, capture.spirv[cursor + 1]) != target.supportedCapabilities.end();
            require(supported, "captured SPIR-V capability is not enabled");
        }
    }
    if (validateSpirv) {
#if ANYPS5_ENABLE_SPIRV_TOOLS
        static_cast<void>(ShaderRecompiler::ValidateAndOptimizeSpirv(capture.spirv, target.vulkanVersion, target.spirvVersion, target.nonConstantImageOffsets, false));
#else
        throw std::runtime_error("compute pipeline replay requires ANYPS5_ENABLE_SPIRV_TOOLS=ON");
#endif
    }
    ShaderRecompiler::RecompileResult shader;
    shader.spirv = capture.spirv;
    VkDeviceAddress atomicLockTableAddress = graphicsContext().atomicLockTable;
    if (exactSpecialization) {
        std::uint64_t capturedLockTable = 0;
        for (const auto& value : capture.specialization) {
            if (!ShaderRecompiler::PipelineSpecialization::IsAtomicLockTable(value.id)) continue;
            capturedLockTable |= static_cast<std::uint64_t>(value.value) << (32u * (value.id - ShaderRecompiler::PipelineSpecialization::AtomicLockTableBase));
        }
        atomicLockTableAddress = capturedLockTable;
    }
    for (const auto& value : capture.specialization) shader.specialization.push_back({value.id, value.value});
    const Graphics::PipelineSpecialization specialization(shader, atomicLockTableAddress);
    const auto& limits = state->properties.limits;
    require(capture.sets.size() <= limits.maxBoundDescriptorSets, "captured descriptor sets exceed device limits");
    for (const auto& range : capture.pushConstants) require(range.offset + range.size <= limits.maxPushConstantsSize, "captured push constants exceed device limits");
    struct ReplayObjects {
        VkDevice device;
        PFN_vkDestroyDescriptorSetLayout destroySetLayout;
        PFN_vkDestroyPipelineCache destroyCache;
        std::vector<VkDescriptorSetLayout> sets;
        VkPipelineCache cache = VK_NULL_HANDLE;
        ~ReplayObjects() {
            for (auto layout : sets) destroySetLayout(device, layout, nullptr);
            if (cache != VK_NULL_HANDLE) destroyCache(device, cache, nullptr);
        }
    } replay{state->device, state->DeviceFunction<PFN_vkDestroyDescriptorSetLayout>("vkDestroyDescriptorSetLayout"), state->DeviceFunction<PFN_vkDestroyPipelineCache>("vkDestroyPipelineCache"), {}};
    ComputePipelineObjects objects;
    objects.device = state->device;
    objects.destroyModule = state->DeviceFunction<PFN_vkDestroyShaderModule>("vkDestroyShaderModule");
    objects.destroyLayout = state->DeviceFunction<PFN_vkDestroyPipelineLayout>("vkDestroyPipelineLayout");
    objects.destroyPipeline = state->DeviceFunction<PFN_vkDestroyPipeline>("vkDestroyPipeline");
    ComputePipelineReplayResult result;
    result.deviceName = state->properties.deviceName;
    result.vendorId = state->properties.vendorID;
    result.deviceId = state->properties.deviceID;
    result.driverVersion = state->properties.driverVersion;
    result.apiVersion = state->properties.apiVersion;
    std::copy_n(state->properties.pipelineCacheUUID, VK_UUID_SIZE, result.pipelineCacheUuid.begin());
    result.initialCacheBytes = initialCache.size();
    auto phase = std::chrono::steady_clock::now();
    VkPipelineCacheCreateInfo cacheInfo{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    cacheInfo.initialDataSize = initialCache.size();
    cacheInfo.pInitialData = initialCache.data();
    check(state->DeviceFunction<PFN_vkCreatePipelineCache>("vkCreatePipelineCache")(state->device, &cacheInfo, nullptr, &replay.cache), "vkCreatePipelineCache replay");
    result.cacheMilliseconds = elapsed(phase);
    phase = std::chrono::steady_clock::now();
    objects.module = Graphics::CreateShaderModule(state->DeviceFunction<PFN_vkCreateShaderModule>("vkCreateShaderModule"), state->device, state->graphicsPipelineLibrary, capture.spirv.data(), capture.spirv.size() * sizeof(std::uint32_t), "vkCreateShaderModule replay");
    result.moduleMilliseconds = elapsed(phase);
    phase = std::chrono::steady_clock::now();
    std::array<std::array<std::uint64_t, 4>, 2> descriptorCounts{};
    bool hasUpdateAfterBindLayout = false;
    for (const auto& layout : capture.sets) {
        const bool updateAfterBind = (layout.flags & VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT) != 0;
        hasUpdateAfterBindLayout |= updateAfterBind;
        require(!updateAfterBind || state->storageBufferUpdateAfterBind || state->sampledImageUpdateAfterBind || state->storageImageUpdateAfterBind, "captured update-after-bind descriptors are unsupported");
        std::vector<VkDescriptorSetLayoutBinding> bindings;
        std::vector<VkDescriptorBindingFlags> flags;
        std::uint32_t variableCount = 0;
        for (const auto& binding : layout.bindings) {
            require((binding.flags & VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT) == 0 || state->descriptorBindingPartiallyBound, "captured partially-bound descriptors are unsupported");
            require((binding.flags & VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT) == 0 || state->descriptorBindingVariableDescriptorCount, "captured variable descriptor count is unsupported");
            require((binding.flags & VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT) == 0 || (binding.type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER ? state->storageBufferUpdateAfterBind : binding.type == VK_DESCRIPTOR_TYPE_STORAGE_IMAGE ? state->storageImageUpdateAfterBind : state->sampledImageUpdateAfterBind), "captured update-after-bind descriptors are unsupported");
            require((binding.flags & VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT) == 0 || state->updateUnusedWhilePending, "captured update-unused-while-pending descriptors are unsupported");
            if ((binding.flags & VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT) != 0) variableCount = binding.count;
            bindings.push_back({binding.binding, binding.type, binding.count, binding.stages, nullptr});
            flags.push_back(binding.flags);
            const std::size_t kind = binding.type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER ? 0 : binding.type == VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE ? 1 : binding.type == VK_DESCRIPTOR_TYPE_STORAGE_IMAGE ? 2 : 3;
            descriptorCounts[updateAfterBind ? 1 : 0][kind] += binding.count;
        }
        VkDescriptorSetLayoutBindingFlagsCreateInfo bindingFlags{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO};
        bindingFlags.bindingCount = static_cast<std::uint32_t>(flags.size());
        bindingFlags.pBindingFlags = flags.data();
        VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        info.pNext = std::ranges::any_of(flags, [](auto value) { return value != 0; }) ? &bindingFlags : nullptr;
        info.flags = layout.flags;
        info.bindingCount = static_cast<std::uint32_t>(bindings.size());
        info.pBindings = bindings.data();
        VkDescriptorSetVariableDescriptorCountLayoutSupport variableSupport{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_VARIABLE_DESCRIPTOR_COUNT_LAYOUT_SUPPORT};
        VkDescriptorSetLayoutSupport support{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_SUPPORT, variableCount != 0 ? &variableSupport : nullptr};
        state->DeviceFunction<PFN_vkGetDescriptorSetLayoutSupport>("vkGetDescriptorSetLayoutSupport")(state->device, &info, &support);
        require(support.supported == VK_TRUE, "captured descriptor set layout is unsupported");
        require(variableCount <= variableSupport.maxVariableDescriptorCount, "captured variable descriptor count exceeds layout support");
        VkDescriptorSetLayout handle = VK_NULL_HANDLE;
        check(state->DeviceFunction<PFN_vkCreateDescriptorSetLayout>("vkCreateDescriptorSetLayout")(state->device, &info, nullptr, &handle), "vkCreateDescriptorSetLayout replay");
        replay.sets.push_back(handle);
    }
    const std::array<std::uint32_t, 4> regularLimits{std::min(limits.maxDescriptorSetStorageBuffers, limits.maxPerStageDescriptorStorageBuffers), std::min(limits.maxDescriptorSetSampledImages, limits.maxPerStageDescriptorSampledImages), std::min(limits.maxDescriptorSetStorageImages, limits.maxPerStageDescriptorStorageImages), std::min(limits.maxDescriptorSetSamplers, limits.maxPerStageDescriptorSamplers)};
    const auto& indexed = state->descriptorIndexingProperties;
    const std::array<std::uint32_t, 4> indexedLimits{std::min(indexed.maxDescriptorSetUpdateAfterBindStorageBuffers, indexed.maxPerStageDescriptorUpdateAfterBindStorageBuffers), std::min(indexed.maxDescriptorSetUpdateAfterBindSampledImages, indexed.maxPerStageDescriptorUpdateAfterBindSampledImages), std::min(indexed.maxDescriptorSetUpdateAfterBindStorageImages, indexed.maxPerStageDescriptorUpdateAfterBindStorageImages), std::min(indexed.maxDescriptorSetUpdateAfterBindSamplers, indexed.maxPerStageDescriptorUpdateAfterBindSamplers)};
    std::uint64_t regularResources = 0;
    std::uint64_t indexedResources = 0;
    for (std::size_t kind = 0; kind < regularLimits.size(); ++kind) {
        require(descriptorCounts[0][kind] <= regularLimits[kind], "captured pipeline descriptors exceed device limits");
        require(!hasUpdateAfterBindLayout || descriptorCounts[0][kind] + descriptorCounts[1][kind] <= indexedLimits[kind], "captured update-after-bind pipeline descriptors exceed device limits");
        if (kind != 3) {
            regularResources += descriptorCounts[0][kind];
            indexedResources += descriptorCounts[0][kind] + descriptorCounts[1][kind];
        }
    }
    require(regularResources <= limits.maxPerStageResources && (!hasUpdateAfterBindLayout || indexedResources <= indexed.maxPerStageUpdateAfterBindResources), "captured pipeline resources exceed device limits");
    VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layoutInfo.setLayoutCount = static_cast<std::uint32_t>(replay.sets.size());
    layoutInfo.pSetLayouts = replay.sets.data();
    layoutInfo.pushConstantRangeCount = static_cast<std::uint32_t>(capture.pushConstants.size());
    layoutInfo.pPushConstantRanges = capture.pushConstants.data();
    check(state->DeviceFunction<PFN_vkCreatePipelineLayout>("vkCreatePipelineLayout")(state->device, &layoutInfo, nullptr, &objects.layout), "vkCreatePipelineLayout replay");
    result.layoutMilliseconds = elapsed(phase);
    phase = std::chrono::steady_clock::now();
    CreateComputePipeline(state->device, state->DeviceFunction<PFN_vkCreateComputePipelines>("vkCreateComputePipelines"), replay.cache, objects.module, capture.spirv.size() * sizeof(std::uint32_t), objects.layout, capture.flags, capture.stageFlags, specialization.Info(), capture.requiredSubgroupSize, &objects.pipeline);
    result.pipelineMilliseconds = elapsed(phase);
    if ((capture.flags & VK_PIPELINE_CREATE_CAPTURE_STATISTICS_BIT_KHR) != 0) Graphics::LogPipelineStatistics_nid_no_patch(graphicsContext(), objects.pipeline);
    phase = std::chrono::steady_clock::now();
    if (!exportCache) {
        result.totalMilliseconds = elapsed(start);
        return result;
    }
    const auto getCache = state->DeviceFunction<PFN_vkGetPipelineCacheData>("vkGetPipelineCacheData");
    std::size_t cacheBytes = 0;
    check(getCache(state->device, replay.cache, &cacheBytes, nullptr), "vkGetPipelineCacheData size replay");
    require(cacheBytes <= MaxReplayPipelineCacheBytes, "exported replay pipeline cache exceeds 4 GiB");
    result.cache.resize(cacheBytes);
    check(getCache(state->device, replay.cache, &cacheBytes, result.cache.data()), "vkGetPipelineCacheData replay");
    result.cache.resize(cacheBytes);
    result.cacheMilliseconds += elapsed(phase);
    result.totalMilliseconds = elapsed(start);
    return result;
}

VulkanDevice::VulkanDevice(const PresentationWindow* window) : VulkanDevice(window, false, CompileOnly{}) {}

VulkanDevice::VulkanDevice(CompileOnly options) : VulkanDevice(nullptr, true, options) {}

VulkanDevice::VulkanDevice(const PresentationWindow* window, bool compileOnly, CompileOnly options) : state(std::make_unique<State>()), serial([] { static std::atomic<std::uint64_t> serials{0}; return serials.fetch_add(1, std::memory_order_relaxed) + 1; }()) {
    state->compileOnly = compileOnly;
    if (!compileOnly) {
        state->computeCompileHelper = ReadComputeCompileHelperPath();
        state->computeCompileHelperMinWords = ReadComputeCompileHelperMinWords();
        state->computeCompileHelperJobs = ReadComputeCompileHelperJobs();
    }
    state->warm = options.warm;
    if (!compileOnly && ShaderRecompiler::ShaderDiskCache::Enabled()) {
        using Use = Graphics::PipelineJournalUse;
        state->persistPipelines = false;
        try {
            const auto directory = Graphics::PipelineJournalDirectory();
            std::filesystem::create_directories(directory);
            auto failure = Use::Failure::Io;
            state->pipelineCacheUse = Use::TryAcquire(directory, Use::Mode::Shared, &failure);
            if (state->pipelineCacheUse == nullptr && failure == Use::Failure::Contended) throw std::runtime_error("could not claim the shared pipeline cache at " + directory.string());
            state->persistPipelines = state->pipelineCacheUse != nullptr;
        } catch (const std::filesystem::filesystem_error&) {
        }
    }
    const bool hostReport = !compileOnly && ParseHostReportSetting(std::getenv("ANYPS5_HOST_REPORT"));
    APS5_LOG_OUT("VulkanDevice constructor window=%p", static_cast<const void*>(window));
    state->library = SDL_LoadObject(VulkanLoaderName);
    if (state->library == nullptr) {
        throw VulkanUnavailable(std::string("Vulkan loader: ") + SDL_GetError());
    }
    APS5_LOG_OUT("Vulkan loader loaded library=%p", state->library);
    state->instanceProc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_LoadFunction(state->library, "vkGetInstanceProcAddr"));
    if (state->instanceProc == nullptr) {
        throw std::runtime_error("Vulkan loader: vkGetInstanceProcAddr missing");
    }
    AgcDriverLockVulkanLoader_nid_postfix();
    struct LoaderUnlock {
        ~LoaderUnlock() { AgcDriverUnlockVulkanLoader_nid_postfix(); }
    } loaderUnlock;
    HoldVulkanDriversResident();
    VkApplicationInfo application{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    application.pApplicationName = "AnyPS5 libSceAgcDriver";
    application.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo create{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    create.pApplicationInfo = &application;
    std::vector<const char*> instanceExtensions;
    if (window != nullptr) {
        APS5_LOG_OUT("Presentation window context=%p extent=%ux%u extensions=%zu", window->context, window->width, window->height, window->extensions.size());
        require(window->context && window->createSurface && window->getDrawableSize && window->width && window->height, "invalid window descriptor");
        instanceExtensions.assign(window->extensions.begin(), window->extensions.end());
        std::uint32_t availableCount = 0;
        const auto enumerateExtensions = state->InstanceFunction<PFN_vkEnumerateInstanceExtensionProperties>("vkEnumerateInstanceExtensionProperties");
        check(enumerateExtensions(nullptr, &availableCount, nullptr), "vkEnumerateInstanceExtensionProperties");
        std::vector<VkExtensionProperties> available(availableCount);
        check(enumerateExtensions(nullptr, &availableCount, available.data()), "vkEnumerateInstanceExtensionProperties");
        for (const auto* name : instanceExtensions) {
            require(name != nullptr, "null instance extension");
            if (std::none_of(available.begin(), available.end(), [&](const auto& item) { return std::strcmp(item.extensionName, name) == 0; })) {
                throw std::runtime_error(std::string("Vulkan presentation: required instance extension missing: ") + name);
            }
        }
        if (std::any_of(available.begin(), available.end(), [](const auto& item) { return std::strcmp(item.extensionName, VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME) == 0; })) {
            instanceExtensions.push_back(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);
            state->swapchainColorSpaces = true;
        }
    }
    std::vector<std::string> headsetExtensions;
    if (OpenXr::Requested() && OpenXr::Prepare()) {
        std::uint32_t xrAvailableCount = 0;
        const auto xrEnumerateExtensions = state->InstanceFunction<PFN_vkEnumerateInstanceExtensionProperties>("vkEnumerateInstanceExtensionProperties");
        check(xrEnumerateExtensions(nullptr, &xrAvailableCount, nullptr), "vkEnumerateInstanceExtensionProperties");
        std::vector<VkExtensionProperties> xrAvailable(xrAvailableCount);
        check(xrEnumerateExtensions(nullptr, &xrAvailableCount, xrAvailable.data()), "vkEnumerateInstanceExtensionProperties");
        const auto minimumVersion = OpenXr::MinimumVulkanVersion();
        const auto enumerateVersion = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(state->instanceProc(VK_NULL_HANDLE, "vkEnumerateInstanceVersion"));
        std::uint32_t loaderVersion = VK_API_VERSION_1_0;
        if (enumerateVersion != nullptr) check(enumerateVersion(&loaderVersion), "vkEnumerateInstanceVersion");
        headsetExtensions = OpenXr::InstanceExtensions();
        const auto missing = std::find_if(headsetExtensions.begin(), headsetExtensions.end(), [&](const auto& name) { return std::none_of(xrAvailable.begin(), xrAvailable.end(), [&](const auto& item) { return name == item.extensionName; }); });
        if (missing != headsetExtensions.end()) {
            OpenXr::Disable(("the Vulkan loader does not offer the instance extension " + *missing).c_str());
        } else if (minimumVersion > loaderVersion) {
            OpenXr::Disable("the runtime needs a newer Vulkan loader");
        } else {
            application.apiVersion = std::max(application.apiVersion, minimumVersion);
            for (const auto& name : headsetExtensions) {
                if (std::none_of(instanceExtensions.begin(), instanceExtensions.end(), [&](const char* item) { return name == item; })) instanceExtensions.push_back(name.c_str());
            }
        }
    }
#ifdef __APPLE__
    instanceExtensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
    create.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
#endif
    create.enabledExtensionCount = static_cast<std::uint32_t>(instanceExtensions.size());
    create.ppEnabledExtensionNames = instanceExtensions.empty() ? nullptr : instanceExtensions.data();
    const VkResult instanceResult = state->InstanceFunction<PFN_vkCreateInstance>("vkCreateInstance")(&create, nullptr, &state->instance);
    if (instanceResult == VK_ERROR_INCOMPATIBLE_DRIVER) throw VulkanUnavailable("vkCreateInstance: Vulkan result " + std::to_string(instanceResult));
    check(instanceResult, "vkCreateInstance");
    APS5_LOG_OUT("Vulkan instance created instance=%p", reinterpret_cast<void*>(state->instance));
    if (window != nullptr) {
        state->surface = window->createSurface(window->context, state->instance);
        require(state->surface != VK_NULL_HANDLE, "window returned a null surface");
        state->window = window->context;
        APS5_LOG_OUT("Vulkan surface created surface=%p window=%p", reinterpret_cast<void*>(state->surface), state->window);
    }
    state->deviceProc = state->InstanceFunction<PFN_vkGetDeviceProcAddr>("vkGetDeviceProcAddr");
    const auto enumerate = state->InstanceFunction<PFN_vkEnumeratePhysicalDevices>("vkEnumeratePhysicalDevices");
    std::uint32_t count = 0;
    check(enumerate(state->instance, &count, nullptr), "vkEnumeratePhysicalDevices");
    APS5_LOG_OUT("Physical device count=%u", count);
    std::vector<VkPhysicalDevice> devices(count);
    check(enumerate(state->instance, &count, devices.data()), "vkEnumeratePhysicalDevices");
    devices.resize(count);
    const VkPhysicalDevice openXrDevice = OpenXr::PreferredPhysicalDevice(state->instance);
    if (openXrDevice != VK_NULL_HANDLE) APS5_LOG_OUT("[openxr] the runtime wants physical device %p", reinterpret_cast<void*>(openXrDevice));
    VkPhysicalDevice selected = VK_NULL_HANDLE;
    std::uint32_t family = 0;
    int selectedRank = -1;
    const char* requestedName = std::getenv("ANYPS5_GPU");
    if (requestedName != nullptr && *requestedName == '\0') requestedName = nullptr;
    const auto requestedIndex = RequestedGpuIndex();
    const bool explicitRequest = requestedName != nullptr || requestedIndex.has_value();
    const auto matchesRequest = [&](const char* deviceName) {
        const std::string_view name(deviceName);
        const std::string_view request(requestedName);
        if (request.size() > name.size()) return false;
        for (std::size_t start = 0; start + request.size() <= name.size(); ++start) {
            std::size_t index = 0;
            while (index < request.size() && std::tolower(static_cast<unsigned char>(name[start + index])) == std::tolower(static_cast<unsigned char>(request[index]))) ++index;
            if (index == request.size()) return true;
        }
        return false;
    };
    std::string candidateNames;
    std::vector<std::string> candidateList;
    std::string rejectedHardwareName;
    PresentationRejection rejectedHardwareReason = PresentationRejection::None;
    int rejectedHardwareRank = -1;
    const auto rankDeviceType = [](VkPhysicalDeviceType type) {
        switch (type) {
            case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return 3;
            case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 2;
            case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return 1;
            default: return 0;
        }
    };
    const std::array<const char*, 1> presentationExtensions{VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    for (std::size_t deviceIndex = 0; deviceIndex < devices.size(); ++deviceIndex) {
        const auto physical = devices[deviceIndex];
        VkPhysicalDeviceProperties properties{};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceProperties>("vkGetPhysicalDeviceProperties")(physical, &properties);
        APS5_LOG_OUT("Physical device candidate=%p name=%s api=0x%x type=%d", reinterpret_cast<void*>(physical), properties.deviceName, properties.apiVersion, static_cast<int>(properties.deviceType));
        if (!candidateNames.empty()) candidateNames += ", ";
        candidateNames += properties.deviceName;
        candidateList.emplace_back(properties.deviceName);
        if (properties.apiVersion < VK_API_VERSION_1_1) {
            continue;
        }
        if (requestedIndex.has_value() && deviceIndex != *requestedIndex) continue;
        if (requestedName != nullptr && !matchesRequest(properties.deviceName)) continue;
        const bool headsetDevice = physical == openXrDevice && properties.apiVersion >= application.apiVersion;
        const int rank = headsetDevice ? 5 : explicitRequest ? 4 : rankDeviceType(properties.deviceType);
        if (rank <= selectedRank) {
            continue;
        }
        bool swapchain = true;
        if (window != nullptr) {
            std::uint32_t extensionCount = 0;
            auto enumerateExtensions = state->InstanceFunction<PFN_vkEnumerateDeviceExtensionProperties>("vkEnumerateDeviceExtensionProperties");
            check(enumerateExtensions(physical, nullptr, &extensionCount, nullptr), "vkEnumerateDeviceExtensionProperties");
            std::vector<VkExtensionProperties> extensions(extensionCount);
            check(enumerateExtensions(physical, nullptr, &extensionCount, extensions.data()), "vkEnumerateDeviceExtensionProperties");
            swapchain = std::all_of(presentationExtensions.begin(), presentationExtensions.end(), [&](const char* name) {
                return std::any_of(extensions.begin(), extensions.end(), [&](const auto& item) { return std::strcmp(item.extensionName, name) == 0; });
            });
        }
        std::uint32_t families = 0;
        auto getFamilies = state->InstanceFunction<PFN_vkGetPhysicalDeviceQueueFamilyProperties>("vkGetPhysicalDeviceQueueFamilyProperties");
        getFamilies(physical, &families, nullptr);
        std::vector<VkQueueFamilyProperties> queues(families);
        getFamilies(physical, &families, queues.data());
        bool graphicsCompute = false;
        bool presentable = false;
        for (std::uint32_t i = 0; i < families; ++i) {
            if (queues[i].queueCount != 0 && (queues[i].queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) == (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) {
                graphicsCompute = true;
                if (window != nullptr) {
                    if (!swapchain) continue;
                    VkBool32 supported = VK_FALSE;
                    check(state->InstanceFunction<PFN_vkGetPhysicalDeviceSurfaceSupportKHR>("vkGetPhysicalDeviceSurfaceSupportKHR")(physical, i, state->surface, &supported), "vkGetPhysicalDeviceSurfaceSupportKHR");
                    if (!supported) continue;
                }
                presentable = true;
                selected = physical;
                family = i;
                selectedRank = rank;
                break;
            }
        }
        if (window != nullptr && !explicitRequest && rank >= 2 && rank > rejectedHardwareRank && graphicsCompute && !presentable) {
            rejectedHardwareName = properties.deviceName;
            rejectedHardwareReason = swapchain ? PresentationRejection::NoSurfaceQueue : PresentationRejection::MissingSwapchain;
            rejectedHardwareRank = rank;
        }
    }
    if (selected == VK_NULL_HANDLE && requestedIndex.has_value()) {
        std::string request = "at ANYPS5_GPU_INDEX=" + std::to_string(*requestedIndex);
        if (requestedName != nullptr) request += std::string(" whose name contains ANYPS5_GPU=\"") + requestedName + "\"";
        throw std::runtime_error("Vulkan: no usable device " + request + "; devices: " + candidateNames);
    }
    if (selected == VK_NULL_HANDLE && requestedName != nullptr) {
        throw std::runtime_error(std::string("Vulkan: no usable device whose name contains ANYPS5_GPU=\"") + requestedName + "\"; devices: " + candidateNames);
    }
    if (selected == VK_NULL_HANDLE) {
        throw VulkanUnavailable(window ? "Vulkan: no Vulkan 1.1 device with graphics, compute and swapchain presentation" : "Vulkan: no Vulkan 1.1 graphics and compute queue");
    }
    if (selectedRank != 5) OpenXr::Disable("the GPU the runtime needs is not usable for this device");
    APS5_LOG_OUT("Physical device selected physical=%p queueFamily=%u", reinterpret_cast<void*>(selected), family);
    VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    properties.pNext = &state->subgroup;
    state->InstanceFunction<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2")(selected, &properties);
    state->properties = properties.properties;
    state->physical = selected;
    if (window != nullptr) {
        const auto warning = SoftwareFallbackWarning(state->properties.deviceType, state->properties.deviceName, rejectedHardwareName, rejectedHardwareReason, explicitRequest);
        if (!warning.empty()) std::fprintf(stderr, "%s\n", warning.c_str());
    }
    state->srgbDecodeFormats = Graphics::SrgbDecodeFormats(state->InstanceFunction<PFN_vkGetPhysicalDeviceFormatProperties>("vkGetPhysicalDeviceFormatProperties"), selected);
    state->scaledSampledFormats = Graphics::ScaledSampledFormats(state->InstanceFunction<PFN_vkGetPhysicalDeviceFormatProperties>("vkGetPhysicalDeviceFormatProperties"), selected);
    state->optionalSampledFormats = Graphics::OptionalSampledFormats(state->InstanceFunction<PFN_vkGetPhysicalDeviceFormatProperties>("vkGetPhysicalDeviceFormatProperties"), selected);
    state->srgbCopyFormats = Graphics::SrgbCopyFormats(state->InstanceFunction<PFN_vkGetPhysicalDeviceFormatProperties>("vkGetPhysicalDeviceFormatProperties"), selected, state->srgbDecodeFormats);
    if ((state->subgroup.supportedOperations & VK_SUBGROUP_FEATURE_BASIC_BIT) != 0) {
        state->capabilities.push_back(spv::CapabilityGroupNonUniform);
        if ((state->subgroup.supportedOperations & VK_SUBGROUP_FEATURE_BALLOT_BIT) != 0) state->capabilities.push_back(spv::CapabilityGroupNonUniformBallot);
        if ((state->subgroup.supportedOperations & VK_SUBGROUP_FEATURE_SHUFFLE_BIT) != 0) state->capabilities.push_back(spv::CapabilityGroupNonUniformShuffle);
        if ((state->subgroup.supportedOperations & VK_SUBGROUP_FEATURE_ARITHMETIC_BIT) != 0) state->capabilities.push_back(spv::CapabilityGroupNonUniformArithmetic);
        if ((state->subgroup.supportedOperations & VK_SUBGROUP_FEATURE_QUAD_BIT) != 0) state->capabilities.push_back(spv::CapabilityGroupNonUniformQuad);
        if ((state->subgroup.supportedOperations & VK_SUBGROUP_FEATURE_CLUSTERED_BIT) != 0) state->capabilities.push_back(spv::CapabilityGroupNonUniformClustered);
    }
    APS5_LOG_OUT("Selected GPU name=%s vendor=0x%x device=0x%x driverVersion=%u subgroup=%u", state->properties.deviceName, state->properties.vendorID, state->properties.deviceID, state->properties.driverVersion, state->subgroup.subgroupSize);
    state->InstanceFunction<PFN_vkGetPhysicalDeviceMemoryProperties>("vkGetPhysicalDeviceMemoryProperties")(selected, &state->memoryProperties);
    for (std::uint32_t i = 0; i < state->memoryProperties.memoryHeapCount; ++i) APS5_LOG_OUT("Memory heap %u size=%.1f MiB flags=0x%x", i, state->memoryProperties.memoryHeaps[i].size / 1048576.0, state->memoryProperties.memoryHeaps[i].flags);
    for (std::uint32_t i = 0; i < state->memoryProperties.memoryTypeCount; ++i) APS5_LOG_OUT("Memory type %u heap=%u flags=0x%x", i, state->memoryProperties.memoryTypes[i].heapIndex, state->memoryProperties.memoryTypes[i].propertyFlags);
    std::uint32_t extensionCount = 0;
    const auto enumerateDeviceExtensions = state->InstanceFunction<PFN_vkEnumerateDeviceExtensionProperties>("vkEnumerateDeviceExtensionProperties");
    check(enumerateDeviceExtensions(selected, nullptr, &extensionCount, nullptr), "vkEnumerateDeviceExtensionProperties");
    std::vector<VkExtensionProperties> availableExtensions(extensionCount);
    check(enumerateDeviceExtensions(selected, nullptr, &extensionCount, availableExtensions.data()), "vkEnumerateDeviceExtensionProperties");
    const auto hasExtension = [&](const char* name) { return std::any_of(availableExtensions.begin(), availableExtensions.end(), [&](const auto& item) { return std::strcmp(item.extensionName, name) == 0; }); };
    VkDriverId driverId{};
    if (hasExtension(VK_KHR_DRIVER_PROPERTIES_EXTENSION_NAME)) {
        VkPhysicalDeviceDriverProperties driver{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
        VkPhysicalDeviceProperties2 driverProperties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &driver};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2")(selected, &driverProperties);
        driverId = driver.driverID;
        state->deferDestruction = driver.driverID == VK_DRIVER_ID_MOLTENVK && std::getenv("APS5_NO_DEFERRED_DESTRUCTION") == nullptr;
        state->driverInfo = std::string(driver.driverName) + " " + driver.driverInfo;
        state->driverId = driver.driverID;
        state->depthUploadImage = driver.driverID == VK_DRIVER_ID_AMD_PROPRIETARY && std::getenv("APS5_NO_DEPTH_UPLOAD_IMAGE") == nullptr;
        state->individuallyFreeDescriptorSets = driver.driverID == VK_DRIVER_ID_MESA_LLVMPIPE;
        state->fusedExactArithmetic = driver.driverID == VK_DRIVER_ID_MOLTENVK;
        state->tessellationPipelineCache = TessellationPipelineCacheUsable(driver.driverID);
        state->orderedInterlockEpilogs = OrderedInterlockEpilogs(driver.driverID, state->properties.driverVersion);
        state->indexedIndirectPatches = IndexedIndirectPatchesUsable(driver.driverID);
        state->hostInterpolationFirst = HostInterpolationPreferred(driver.driverID) && std::getenv("APS5_NO_HOST_INTERPOLATION_FIRST") == nullptr;
        APS5_LOG_OUT("Pixel interpolation driver=%d hostInterpolationFirst=%d", static_cast<int>(driver.driverID), state->hostInterpolationFirst ? 1 : 0);
        state->subgroupControlBarriers = SubgroupControlBarrierUsable(driver.driverID, state->properties.driverVersion);
        APS5_LOG_OUT("Wave LDS barriers driver=%d version=0x%08x subgroupControlBarriers=%d", static_cast<int>(driver.driverID), state->properties.driverVersion, state->subgroupControlBarriers ? 1 : 0);
        state->workgroupScopeFences = WorkgroupScopeFenceUsable(driver.driverID);
        state->ldsLockFences = LdsLockFencesRequired(driver.driverID);
        state->laneOrderedLdsAtomics = LdsAtomicLaneOrderRequired(driver.driverID);
        state->deviceAtomicWorkgroupMemoryBarriers = DeviceAtomicWorkgroupMemoryBarriersRequired(driver.driverID, driver.driverInfo);
        state->coherentLoopLoadBarriers = CoherentLoopLoadBarriersRequired(driver.driverID) && std::getenv("APS5_NO_COHERENT_LOOP_LOAD_BARRIERS") == nullptr;
    }
    {
        const auto driverText = state->driverInfo.empty() ? std::to_string(state->properties.driverVersion) : state->driverInfo;
        LibcRunReportSetGpu_nid_no_patch(state->properties.vendorID, state->properties.deviceName, driverText.c_str(), state->properties.apiVersion);
        HostGpuQuery hostQuery;
        hostQuery.instanceProc = state->instanceProc;
        hostQuery.instance = state->instance;
        hostQuery.physical = selected;
        hostQuery.surface = state->surface;
        hostQuery.presentation = window != nullptr;
        hostQuery.subgroupSize = state->subgroup.subgroupSize;
        hostQuery.extensions = availableExtensions;
        hostQuery.candidates = candidateList;
        hostQuery.requestedPresentMode = std::getenv("ANYPS5_PRESENT_MODE");
        hostQuery.hostImportsAllowed = std::getenv("APS5_NO_HOST_IMPORT") == nullptr;
        checkHostRequirements(hostQuery, hostReport, !state->compileOnly);
    }
    if (driverId == VK_DRIVER_ID_NVIDIA_PROPRIETARY && hasExtension(VK_NV_SHADER_SM_BUILTINS_EXTENSION_NAME)) {
        VkPhysicalDeviceShaderSMBuiltinsPropertiesNV smBuiltins{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_SM_BUILTINS_PROPERTIES_NV};
        VkPhysicalDeviceProperties2 smProperties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &smBuiltins};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2")(selected, &smProperties);
        const auto subgroup = state->subgroup.subgroupSize;
        if (smBuiltins.shaderSMCount != 0u && smBuiltins.shaderWarpsPerSM != 0u && subgroup != 0u) {
            const auto invocations = static_cast<std::uint64_t>(smBuiltins.shaderSMCount) * smBuiltins.shaderWarpsPerSM * subgroup;
            const auto budgetDwords = (4ull << 30) / (invocations * 4ull);
            if (budgetDwords < state->pixelFunctionStorageDwords) state->pixelFunctionStorageDwords = static_cast<std::uint32_t>(budgetDwords);
        }
    }
    auto byteFeatures = QueryBdaByteFeatures(selected, state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2"), availableExtensions);
    auto bdaFeatures = QueryBdaFeatures(selected, state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2"), availableExtensions);
    require(hasExtension(VK_KHR_SHADER_FLOAT_CONTROLS_EXTENSION_NAME), "VK_KHR_shader_float_controls is unavailable");
    VkPhysicalDeviceFloatControlsProperties floatControls{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FLOAT_CONTROLS_PROPERTIES};
    VkPhysicalDeviceProperties2 floatProperties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &floatControls};
    state->InstanceFunction<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2")(selected, &floatProperties);
    require(floatControls.shaderSignedZeroInfNanPreserveFloat32 == VK_TRUE, "shaderSignedZeroInfNanPreserveFloat32 is unavailable");
    const bool spirv14 = hasExtension(VK_KHR_SPIRV_1_4_EXTENSION_NAME);
    state->spirv14 = spirv14;
    if (hasExtension(VK_KHR_FORMAT_FEATURE_FLAGS_2_EXTENSION_NAME)) state->storageReadFormats = Graphics::StorageReadFormats(state->InstanceFunction<PFN_vkGetPhysicalDeviceFormatProperties2>("vkGetPhysicalDeviceFormatProperties2"), selected);
    const bool meshAvailable = spirv14 && hasExtension(VK_EXT_MESH_SHADER_EXTENSION_NAME);
    VkPhysicalDeviceMeshShaderFeaturesEXT meshFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT};
    if (meshAvailable) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &meshFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
        state->meshShader = meshFeatures.meshShader == VK_TRUE;
        VkPhysicalDeviceProperties2 meshProperties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &state->meshLimits};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2")(selected, &meshProperties);
        ApplyMeshWorkGroupLimits(state->meshLimits, driverId);
    }
    meshFeatures = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT};
    meshFeatures.meshShader = state->meshShader;
    VkPhysicalDeviceComputeShaderDerivativesFeaturesKHR derivativeFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COMPUTE_SHADER_DERIVATIVES_FEATURES_KHR};
    const auto* derivativeExtension = ShaderDeviceProfile::ComputeDerivativeExtension(availableExtensions);
    if (derivativeExtension != nullptr) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &derivativeFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
    }
    derivativeFeatures.computeDerivativeGroupQuads = VK_FALSE;
    VkPhysicalDeviceFragmentShaderBarycentricFeaturesKHR barycentricFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_BARYCENTRIC_FEATURES_KHR};
    if (hasExtension(VK_KHR_FRAGMENT_SHADER_BARYCENTRIC_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &barycentricFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
        state->fragmentShaderBarycentric = barycentricFeatures.fragmentShaderBarycentric == VK_TRUE && std::getenv("APS5_NO_FRAGMENT_SHADER_BARYCENTRIC") == nullptr;
        state->fragmentBarycentricBuiltins = state->fragmentShaderBarycentric;
        if (state->fragmentShaderBarycentric && hasExtension(VK_KHR_DRIVER_PROPERTIES_EXTENSION_NAME)) {
            state->fragmentShaderBarycentric = FragmentShaderBarycentricUsable(driverId, state->fragmentShaderBarycentric);
        }
    }
    VkPhysicalDeviceShaderTerminateInvocationFeaturesKHR terminateFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_TERMINATE_INVOCATION_FEATURES_KHR};
    if (hasExtension(VK_KHR_SHADER_TERMINATE_INVOCATION_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &terminateFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
        state->shaderTerminateInvocation = terminateFeatures.shaderTerminateInvocation == VK_TRUE;
    }
    VkPhysicalDeviceFragmentShaderInterlockFeaturesEXT interlockFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_INTERLOCK_FEATURES_EXT};
    if (hasExtension(VK_EXT_FRAGMENT_SHADER_INTERLOCK_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &interlockFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
        state->fragmentShaderPixelInterlock = interlockFeatures.fragmentShaderPixelInterlock == VK_TRUE;
    }
    interlockFeatures = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_INTERLOCK_FEATURES_EXT};
    interlockFeatures.fragmentShaderPixelInterlock = VK_TRUE;
    VkPhysicalDeviceShaderClockFeaturesKHR clockFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_CLOCK_FEATURES_KHR};
    if (hasExtension(VK_KHR_SHADER_CLOCK_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &clockFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
        state->shaderClock = clockFeatures.shaderSubgroupClock == VK_TRUE && clockFeatures.shaderDeviceClock == VK_TRUE;
    }
    if (state->shaderClock && hasExtension(VK_KHR_DRIVER_PROPERTIES_EXTENSION_NAME)) {
        state->narrowSubgroupClock = NarrowSubgroupClock(driverId, state->properties.deviceID, state->properties.deviceName);
        APS5_LOG_OUT("Shader clock driver=%d narrowSubgroupClock=%d", static_cast<int>(driverId), state->narrowSubgroupClock ? 1 : 0);
    }
    VkPhysicalDeviceShaderDemoteToHelperInvocationFeaturesEXT demoteFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DEMOTE_TO_HELPER_INVOCATION_FEATURES_EXT};
    if (hasExtension(VK_EXT_SHADER_DEMOTE_TO_HELPER_INVOCATION_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &demoteFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
        state->demoteToHelperInvocation = demoteFeatures.shaderDemoteToHelperInvocation == VK_TRUE;
    }
    demoteFeatures = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DEMOTE_TO_HELPER_INVOCATION_FEATURES_EXT};
    demoteFeatures.shaderDemoteToHelperInvocation = VK_TRUE;
    if (hasExtension(VK_KHR_MAINTENANCE_5_EXTENSION_NAME)) {
        VkPhysicalDeviceMaintenance5PropertiesKHR maintenance5{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_5_PROPERTIES_KHR};
        VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &maintenance5};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2")(selected, &properties);
        state->earlyFragmentSampleMaskTestBeforeSampleCounting = maintenance5.earlyFragmentSampleMaskTestBeforeSampleCounting == VK_TRUE;
    }
    std::vector<const char*> deviceExtensions;
    if (window != nullptr) deviceExtensions.assign(presentationExtensions.begin(), presentationExtensions.end());
    if (window != nullptr && hasExtension(VK_EXT_HDR_METADATA_EXTENSION_NAME)) {
        deviceExtensions.push_back(VK_EXT_HDR_METADATA_EXTENSION_NAME);
        state->hdrMetadata = true;
    }
    if (state->fragmentBarycentricBuiltins) {
        deviceExtensions.push_back(VK_KHR_FRAGMENT_SHADER_BARYCENTRIC_EXTENSION_NAME);
        state->capabilities.push_back(spv::CapabilityFragmentBarycentricKHR);
        state->spirvExtensions.push_back("SPV_KHR_fragment_shader_barycentric");
    }
    if (state->shaderTerminateInvocation) {
        deviceExtensions.push_back(VK_KHR_SHADER_TERMINATE_INVOCATION_EXTENSION_NAME);
        state->spirvExtensions.push_back("SPV_KHR_terminate_invocation");
    }
    if (state->fragmentShaderPixelInterlock) {
        deviceExtensions.push_back(VK_EXT_FRAGMENT_SHADER_INTERLOCK_EXTENSION_NAME);
        state->capabilities.push_back(spv::CapabilityFragmentShaderPixelInterlockEXT);
        state->spirvExtensions.push_back("SPV_EXT_fragment_shader_interlock");
    }
    if (hasExtension(VK_EXT_SHADER_STENCIL_EXPORT_EXTENSION_NAME)) {
        deviceExtensions.push_back(VK_EXT_SHADER_STENCIL_EXPORT_EXTENSION_NAME);
        state->capabilities.push_back(spv::CapabilityStencilExportEXT);
        state->spirvExtensions.push_back("SPV_EXT_shader_stencil_export");
        state->shaderStencilExport = true;
    }
    if (state->shaderClock) {
        deviceExtensions.push_back(VK_KHR_SHADER_CLOCK_EXTENSION_NAME);
        state->capabilities.push_back(spv::CapabilityShaderClockKHR);
        state->spirvExtensions.push_back("SPV_KHR_shader_clock");
    }
    if (derivativeFeatures.computeDerivativeGroupLinear == VK_TRUE) {
        deviceExtensions.push_back(derivativeExtension);
        state->capabilities.push_back(spv::CapabilityComputeDerivativeGroupLinearKHR);
        state->spirvExtensions.push_back(std::string_view(derivativeExtension) == VK_NV_COMPUTE_SHADER_DERIVATIVES_EXTENSION_NAME ? "SPV_NV_compute_shader_derivatives" : "SPV_KHR_compute_shader_derivatives");
    }
    VkPhysicalDeviceShaderAtomicInt64FeaturesKHR atomicInt64Features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_ATOMIC_INT64_FEATURES_KHR};
    if (hasExtension(VK_KHR_SHADER_ATOMIC_INT64_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &atomicInt64Features};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
    }
    const bool bufferInt64Atomics = atomicInt64Features.shaderBufferInt64Atomics == VK_TRUE;
    const bool rawSharedInt64Atomics = atomicInt64Features.shaderSharedInt64Atomics == VK_TRUE;
    if (bufferInt64Atomics) state->capabilities.push_back(spv::CapabilityInt64Atomics);
    VkPhysicalDeviceWorkgroupMemoryExplicitLayoutFeaturesKHR explicitLayoutFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_WORKGROUP_MEMORY_EXPLICIT_LAYOUT_FEATURES_KHR};
    if (hasExtension(VK_KHR_WORKGROUP_MEMORY_EXPLICIT_LAYOUT_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &explicitLayoutFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
    }
    const bool sharedInt64Atomics = spirv14 && rawSharedInt64Atomics && explicitLayoutFeatures.workgroupMemoryExplicitLayout == VK_TRUE && driverId != VK_DRIVER_ID_AMD_PROPRIETARY;
    atomicInt64Features = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_ATOMIC_INT64_FEATURES_KHR};
    if (bufferInt64Atomics) atomicInt64Features.shaderBufferInt64Atomics = VK_TRUE;
    if (sharedInt64Atomics) atomicInt64Features.shaderSharedInt64Atomics = VK_TRUE;
    if (bufferInt64Atomics || sharedInt64Atomics) deviceExtensions.push_back(VK_KHR_SHADER_ATOMIC_INT64_EXTENSION_NAME);
    state->bufferInt64Atomics = bufferInt64Atomics;
    explicitLayoutFeatures = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_WORKGROUP_MEMORY_EXPLICIT_LAYOUT_FEATURES_KHR};
    if (sharedInt64Atomics) {
        explicitLayoutFeatures.workgroupMemoryExplicitLayout = VK_TRUE;
        deviceExtensions.push_back(VK_KHR_WORKGROUP_MEMORY_EXPLICIT_LAYOUT_EXTENSION_NAME);
        state->capabilities.push_back(spv::CapabilityWorkgroupMemoryExplicitLayoutKHR);
        state->spirvExtensions.push_back("SPV_KHR_workgroup_memory_explicit_layout");
    }
    state->sharedInt64Atomics = sharedInt64Atomics;
    VkPhysicalDeviceShaderImageAtomicInt64FeaturesEXT imageAtomicInt64Features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_IMAGE_ATOMIC_INT64_FEATURES_EXT};
    if (hasExtension(VK_EXT_SHADER_IMAGE_ATOMIC_INT64_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &imageAtomicInt64Features};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
    }
    const bool imageInt64Atomics = imageAtomicInt64Features.shaderImageInt64Atomics == VK_TRUE;
    imageAtomicInt64Features = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_IMAGE_ATOMIC_INT64_FEATURES_EXT};
    imageAtomicInt64Features.shaderImageInt64Atomics = VK_TRUE;
    if (imageInt64Atomics) {
        deviceExtensions.push_back(VK_EXT_SHADER_IMAGE_ATOMIC_INT64_EXTENSION_NAME);
        state->capabilities.push_back(spv::CapabilityInt64ImageEXT);
        state->imageInt64Atomics = true;
        state->spirvExtensions.push_back("SPV_EXT_shader_image_int64");
    }
    if (hasExtension(VK_EXT_SHADER_VIEWPORT_INDEX_LAYER_EXTENSION_NAME)) {
        deviceExtensions.push_back(VK_EXT_SHADER_VIEWPORT_INDEX_LAYER_EXTENSION_NAME);
        state->capabilities.push_back(spv::CapabilityShaderViewportIndexLayerEXT);
        state->spirvExtensions.push_back("SPV_EXT_shader_viewport_index_layer");
        state->viewportIndexLayer = true;
    }
    if (hasExtension(VK_KHR_IMAGE_FORMAT_LIST_EXTENSION_NAME)) {
        deviceExtensions.push_back(VK_KHR_IMAGE_FORMAT_LIST_EXTENSION_NAME);
        state->imageFormatList = true;
    }
    if (state->demoteToHelperInvocation) {
        deviceExtensions.push_back(VK_EXT_SHADER_DEMOTE_TO_HELPER_INVOCATION_EXTENSION_NAME);
        state->capabilities.push_back(spv::CapabilityDemoteToHelperInvocation);
        state->spirvExtensions.push_back("SPV_EXT_demote_to_helper_invocation");
    }
    deviceExtensions.push_back(VK_KHR_SHADER_FLOAT_CONTROLS_EXTENSION_NAME);
    state->capabilities.push_back(spv::CapabilitySignedZeroInfNanPreserve);
    state->spirvExtensions.push_back("SPV_KHR_float_controls");
    VkPhysicalDeviceShaderFloat16Int8FeaturesKHR float16Features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES_KHR};
    if (hasExtension(VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &float16Features};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
    }
    const bool float16Rte = float16Features.shaderFloat16 == VK_TRUE && floatControls.shaderRoundingModeRTEFloat16 == VK_TRUE &&
        floatControls.shaderDenormPreserveFloat16 == VK_TRUE && floatControls.shaderSignedZeroInfNanPreserveFloat16 == VK_TRUE;
    float16Features = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES_KHR};
    float16Features.shaderFloat16 = VK_TRUE;
    state->float16HostNanCandidate = float16Rte && std::getenv("APS5_NO_HOST_F16_NANS") == nullptr;
    if (float16Rte) {
        deviceExtensions.push_back(VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME);
        state->capabilities.push_back(spv::CapabilityFloat16);
        state->capabilities.push_back(spv::CapabilityRoundingModeRTE);
        state->capabilities.push_back(spv::CapabilityDenormPreserve);
    }
    state->float16DenormPreserve = floatControls.shaderDenormPreserveFloat16 == VK_TRUE &&
        floatControls.denormBehaviorIndependence == VK_SHADER_FLOAT_CONTROLS_INDEPENDENCE_ALL;
    const auto float32Flush = Float32FlushControlFor(driverId, floatControls.shaderDenormFlushToZeroFloat32, floatControls.denormBehaviorIndependence);
    state->float32FlushToZeroCandidate = float32Flush.probe && std::getenv("APS5_NO_HW_F32_FLUSH") == nullptr;
    state->float32FlushComputeOnly = float32Flush.computeOnly;
    if (state->float32FlushToZeroCandidate && float32Flush.declared) state->capabilities.push_back(spv::CapabilityDenormFlushToZero);
    state->float32DenormPreserve = floatControls.shaderDenormPreserveFloat32 == VK_TRUE && floatControls.denormBehaviorIndependence != VK_SHADER_FLOAT_CONTROLS_INDEPENDENCE_NONE && std::getenv("APS5_NO_HW_F32_PRESERVE") == nullptr;
    if ((state->float16DenormPreserve || state->float32DenormPreserve) && std::find(state->capabilities.begin(), state->capabilities.end(), static_cast<std::uint32_t>(spv::CapabilityDenormPreserve)) == state->capabilities.end()) state->capabilities.push_back(spv::CapabilityDenormPreserve);
    VkPhysicalDeviceShaderFmaFeaturesKHR fmaFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FMA_FEATURES_KHR};
    if (hasExtension(VK_KHR_SHADER_FMA_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &fmaFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
    }
    const bool float16Fma = float16Rte && fmaFeatures.shaderFmaFloat16 == VK_TRUE;
    const bool float32Fma = hasExtension(VK_KHR_SHADER_FMA_EXTENSION_NAME) && fmaFeatures.shaderFmaFloat32 == VK_TRUE && driverId == VK_DRIVER_ID_MESA_RADV;
    fmaFeatures = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FMA_FEATURES_KHR};
    fmaFeatures.shaderFmaFloat16 = float16Fma ? VK_TRUE : VK_FALSE;
    fmaFeatures.shaderFmaFloat32 = float32Fma ? VK_TRUE : VK_FALSE;
    state->fmaFloat16 = float16Fma;
    state->fmaFloat32 = float32Fma;
    state->float16FusedFmaCandidate = float16Rte && !float16Fma && std::getenv("APS5_NO_NATIVE_F16_FMA") == nullptr;
    if (float16Fma || float32Fma) {
        deviceExtensions.push_back(VK_KHR_SHADER_FMA_EXTENSION_NAME);
        state->capabilities.push_back(spv::CapabilityFMAKHR);
        state->spirvExtensions.push_back("SPV_KHR_fma");
    }
    deviceExtensions.push_back(VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME);
    if (byteFeatures.storageBuffer8BitAccess == VK_TRUE) {
        deviceExtensions.push_back(VK_KHR_8BIT_STORAGE_EXTENSION_NAME);
        state->capabilities.push_back(4448);
        state->spirvExtensions.push_back("SPV_KHR_8bit_storage");
    }
    state->capabilities.push_back(11);
    state->capabilities.push_back(5347);
    state->spirvExtensions.push_back("SPV_KHR_physical_storage_buffer");
    state->depthRangeUnrestricted = hasExtension(VK_EXT_DEPTH_RANGE_UNRESTRICTED_EXTENSION_NAME);
    if (state->depthRangeUnrestricted) deviceExtensions.push_back(VK_EXT_DEPTH_RANGE_UNRESTRICTED_EXTENSION_NAME);
    if (hasExtension(VK_EXT_SAMPLE_LOCATIONS_EXTENSION_NAME)) {
        VkPhysicalDeviceSampleLocationsPropertiesEXT locations{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SAMPLE_LOCATIONS_PROPERTIES_EXT};
        VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &locations};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2")(selected, &properties);
        if (locations.sampleLocationSubPixelBits >= 4 && locations.sampleLocationCoordinateRange[0] <= 0.0f && locations.sampleLocationCoordinateRange[1] >= 15.0f / 16.0f) {
            const auto multisampleProperties = state->InstanceFunction<PFN_vkGetPhysicalDeviceMultisamplePropertiesEXT>("vkGetPhysicalDeviceMultisamplePropertiesEXT");
            std::string grids;
            for (const auto samples : {VK_SAMPLE_COUNT_1_BIT, VK_SAMPLE_COUNT_2_BIT, VK_SAMPLE_COUNT_4_BIT, VK_SAMPLE_COUNT_8_BIT}) {
                if ((locations.sampleLocationSampleCounts & samples) == 0) continue;
                VkMultisamplePropertiesEXT multisample{VK_STRUCTURE_TYPE_MULTISAMPLE_PROPERTIES_EXT};
                multisampleProperties(selected, samples, &multisample);
                const auto grid = multisample.maxSampleLocationGridSize;
                state->sampleLocationGridSizes[static_cast<std::size_t>(std::countr_zero(static_cast<std::uint32_t>(samples)))] = grid;
                if (grid.width != 0 && grid.height != 0) state->sampleLocationSampleCounts |= samples;
                if (AgcDriver::Graphics::HostsSampleLocationGrid(grid)) state->sampleLocationGridSampleCounts |= samples;
                grids += (grids.empty() ? "" : ", ") + std::to_string(static_cast<std::uint32_t>(samples)) + " samples " + std::to_string(grid.width) + "x" + std::to_string(grid.height);
            }
            if (!grids.empty()) std::fprintf(stderr, "[gpu] largest sample location grids (vkGetPhysicalDeviceMultisamplePropertiesEXT): %s; maxSampleLocationGridSize for every count %ux%u\n", grids.c_str(), locations.maxSampleLocationGridSize.width, locations.maxSampleLocationGridSize.height);
        }
        if (state->sampleLocationSampleCounts != 0) deviceExtensions.push_back(VK_EXT_SAMPLE_LOCATIONS_EXTENSION_NAME);
    }
    const char* fifoLatestReadyExtension = hasExtension(VK_KHR_PRESENT_MODE_FIFO_LATEST_READY_EXTENSION_NAME) ? VK_KHR_PRESENT_MODE_FIFO_LATEST_READY_EXTENSION_NAME : hasExtension("VK_EXT_present_mode_fifo_latest_ready") ? "VK_EXT_present_mode_fifo_latest_ready" : nullptr;
    const char* requestedPresentMode = std::getenv("ANYPS5_PRESENT_MODE");
    VkPhysicalDevicePresentModeFifoLatestReadyFeaturesKHR fifoLatestReadyFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_MODE_FIFO_LATEST_READY_FEATURES_KHR};
    bool fifoLatestReady = false;
    if (window != nullptr && requestedPresentMode != nullptr && std::strcmp(requestedPresentMode, "fifo_latest_ready") == 0 && fifoLatestReadyExtension != nullptr) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &fifoLatestReadyFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
        fifoLatestReady = fifoLatestReadyFeatures.presentModeFifoLatestReady == VK_TRUE;
        if (fifoLatestReady) deviceExtensions.push_back(fifoLatestReadyExtension);
    }
    const bool imageRobustness = hasExtension(VK_EXT_IMAGE_ROBUSTNESS_EXTENSION_NAME);
    if (imageRobustness) deviceExtensions.push_back(VK_EXT_IMAGE_ROBUSTNESS_EXTENSION_NAME);
    if (hasExtension(VK_EXT_SAMPLER_FILTER_MINMAX_EXTENSION_NAME)) {
        VkPhysicalDeviceSamplerFilterMinmaxPropertiesEXT minmaxProperties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SAMPLER_FILTER_MINMAX_PROPERTIES_EXT};
        VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &minmaxProperties};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2")(selected, &properties);
        state->samplerFilterMinmax = minmaxProperties.filterMinmaxSingleComponentFormats == VK_TRUE && minmaxProperties.filterMinmaxImageComponentMapping == VK_TRUE;
        if (state->samplerFilterMinmax) deviceExtensions.push_back(VK_EXT_SAMPLER_FILTER_MINMAX_EXTENSION_NAME);
    }
    state->samplerMirrorClampToEdge = hasExtension(VK_KHR_SAMPLER_MIRROR_CLAMP_TO_EDGE_EXTENSION_NAME);
    if (state->samplerMirrorClampToEdge) deviceExtensions.push_back(VK_KHR_SAMPLER_MIRROR_CLAMP_TO_EDGE_EXTENSION_NAME);
    if (hasExtension(VK_EXT_CONSERVATIVE_RASTERIZATION_EXTENSION_NAME)) {
        VkPhysicalDeviceConservativeRasterizationPropertiesEXT conservativeProperties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CONSERVATIVE_RASTERIZATION_PROPERTIES_EXT};
        VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &conservativeProperties};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2")(selected, &properties);
        state->conservativeRasterization = conservativeProperties.primitiveOverestimationSize <= 1.0f / 256.0f && conservativeProperties.degenerateTrianglesRasterized == VK_TRUE;
        if (state->conservativeRasterization) deviceExtensions.push_back(VK_EXT_CONSERVATIVE_RASTERIZATION_EXTENSION_NAME);
    }
    state->drawIndirectCount = hasExtension(VK_KHR_DRAW_INDIRECT_COUNT_EXTENSION_NAME);
    if (state->drawIndirectCount) deviceExtensions.push_back(VK_KHR_DRAW_INDIRECT_COUNT_EXTENSION_NAME);
    state->memoryBudget = hasExtension(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
    if (const auto cap = Graphics::DeviceLocalBudgetCapBytes(); cap != 0) APS5_LOG_OUT("Device-local budget cap %llu MiB (APS5_DEVICE_LOCAL_BUDGET_MIB): the budget code reads every device-local heap's size%s as at most the cap; heap usage and the driver's memory types and limits are unchanged",static_cast<unsigned long long>(cap >> 20u), state->memoryBudget ? " and VK_EXT_memory_budget budget" : " (no VK_EXT_memory_budget)");
    const bool importsAllowed = std::getenv("APS5_NO_HOST_IMPORT") == nullptr;
    VkPhysicalDeviceMaintenance3Properties maintenance3{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_3_PROPERTIES};
    VkPhysicalDeviceDriverProperties driverProperties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES, &maintenance3};
    VkPhysicalDeviceExternalMemoryHostPropertiesEXT hostProperties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_MEMORY_HOST_PROPERTIES_EXT, &driverProperties};
    state->hostPointerImport = importsAllowed && hasExtension(VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME);
    {
        VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, state->hostPointerImport ? static_cast<void*>(&hostProperties) : static_cast<void*>(&driverProperties)};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2")(selected, &properties);
    }
    state->maxMemoryAllocationSize = maintenance3.maxMemoryAllocationSize;
#ifndef _WIN32
    state->dmaBufImport = importsAllowed && DmaBufImportUsable(driverProperties.driverID, hasExtension(VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME), hasExtension(VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME));
#endif
#ifdef _WIN32
    constexpr bool windows = true;
#else
    constexpr bool windows = false;
#endif
    state->memoryPolicy = Graphics::ChooseMemoryPolicy({.driver = driverProperties.driverID, .type = state->properties.deviceType, .windows = windows, .hostPointerImport = state->hostPointerImport, .dmaBufImport = state->dmaBufImport, .memory = state->memoryProperties}, ProfiledVariable);
    APS5_LOG_OUT("Memory policy: class=%s draw inputs in place=%d below=%zu read traps over host pointer imports=%d written staging max=%llu KiB swept max=%llu KiB resident budget=%llu MiB strided writes swept=%d staging pool in system memory=%d importable GDS=%d", Graphics::Name(state->memoryPolicy.deviceClass), static_cast<int>(state->memoryPolicy.drawInputsInPlace), state->memoryPolicy.drawInputsInPlaceBelow, static_cast<int>(state->memoryPolicy.readTrapsOverHostPointerImports), static_cast<unsigned long long>(state->memoryPolicy.writtenShadowMax >> 10u), static_cast<unsigned long long>(state->memoryPolicy.sweptShadowMax >> 10u), static_cast<unsigned long long>(state->memoryPolicy.residentBudget >> 20u), static_cast<int>(state->memoryPolicy.stridedWritesSwept), static_cast<int>(state->memoryPolicy.stagingPoolInSystemMemory), static_cast<int>(state->memoryPolicy.importableGds));
    if (state->hostPointerImport || state->dmaBufImport) {
#ifdef _WIN32
        state->hostImportAlignment = hostProperties.minImportedHostPointerAlignment;
#else
        state->hostImportAlignment = state->hostPointerImport ? hostProperties.minImportedHostPointerAlignment : static_cast<VkDeviceSize>(sysconf(_SC_PAGESIZE));
#endif
        if (!compileOnly) Graphics::SetHostImportWindow(8ull << 20u);
        if (!compileOnly) Graphics::SetHostImportMaxBytes(maintenance3.maxMemoryAllocationSize);
        if (!compileOnly) {
            const char* pieceMib = std::getenv("APS5_HOST_IMPORT_PIECE_MIB");
            Graphics::SetHostImportPieceBytes((pieceMib != nullptr ? std::strtoull(pieceMib, nullptr, 10) : 256ull) << 20u);
        }
        if (!compileOnly) Pm4::RequestImportableGds(state->memoryPolicy.importableGds);
#ifdef _WIN32
        if (const char* value = std::getenv("APS5_WORKING_SET_MIB"); value != nullptr && !compileOnly) {
            const SIZE_T bytes = static_cast<SIZE_T>(std::strtoull(value, nullptr, 10)) << 20u;
            if (!SetProcessWorkingSetSizeEx(GetCurrentProcess(), bytes, bytes * 2, QUOTA_LIMITS_HARDWS_MIN_DISABLE | QUOTA_LIMITS_HARDWS_MAX_DISABLE)) std::fprintf(stderr, "[gpu] SetProcessWorkingSetSizeEx failed: %lu\n", GetLastError());
        }
#endif
        if (state->hostPointerImport) deviceExtensions.push_back(VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME);
#ifndef _WIN32
        if (state->dmaBufImport) {
            deviceExtensions.push_back(VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME);
            deviceExtensions.push_back(VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME);
        }
#endif
    }
    VkPhysicalDevicePrimitiveTopologyListRestartFeaturesEXT listRestartFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRIMITIVE_TOPOLOGY_LIST_RESTART_FEATURES_EXT};
    if (hasExtension(VK_EXT_PRIMITIVE_TOPOLOGY_LIST_RESTART_EXTENSION_NAME) && std::getenv("APS5_NO_LIST_RESTART") == nullptr) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &listRestartFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
        state->primitiveListRestart = listRestartFeatures.primitiveTopologyListRestart == VK_TRUE;
        if (state->primitiveListRestart) deviceExtensions.push_back(VK_EXT_PRIMITIVE_TOPOLOGY_LIST_RESTART_EXTENSION_NAME);
    }
    listRestartFeatures = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRIMITIVE_TOPOLOGY_LIST_RESTART_FEATURES_EXT};
    listRestartFeatures.primitiveTopologyListRestart = state->primitiveListRestart ? VK_TRUE : VK_FALSE;
    VkPhysicalDeviceProvokingVertexFeaturesEXT provokingFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_FEATURES_EXT};
    if (hasExtension(VK_EXT_PROVOKING_VERTEX_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &provokingFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
        state->provokingVertexLast = provokingFeatures.provokingVertexLast == VK_TRUE;
        if (state->provokingVertexLast) {
            VkPhysicalDeviceProvokingVertexPropertiesEXT provokingProperties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_PROPERTIES_EXT};
            VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &provokingProperties};
            state->InstanceFunction<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2")(selected, &properties);
            state->provokingVertexModePerPipeline = provokingProperties.provokingVertexModePerPipeline == VK_TRUE;
            deviceExtensions.push_back(VK_EXT_PROVOKING_VERTEX_EXTENSION_NAME);
        }
    }
    provokingFeatures = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_FEATURES_EXT};
    provokingFeatures.provokingVertexLast = state->provokingVertexLast ? VK_TRUE : VK_FALSE;
    VkPhysicalDeviceImageViewMinLodFeaturesEXT minLodFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_VIEW_MIN_LOD_FEATURES_EXT};
    if (hasExtension(VK_EXT_IMAGE_VIEW_MIN_LOD_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &minLodFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
        state->imageViewMinLodExtension = minLodFeatures.minLod == VK_TRUE;
        state->imageViewMinLod = state->imageViewMinLodExtension && std::getenv("APS5_NO_IMAGE_VIEW_MIN_LOD") == nullptr;
        if (state->imageViewMinLodExtension) deviceExtensions.push_back(VK_EXT_IMAGE_VIEW_MIN_LOD_EXTENSION_NAME);
    }
    minLodFeatures = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_VIEW_MIN_LOD_FEATURES_EXT};
    minLodFeatures.minLod = VK_TRUE;
    VkPhysicalDeviceMaintenance8FeaturesKHR maintenance8Features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_8_FEATURES_KHR};
    if (hasExtension(VK_KHR_MAINTENANCE_8_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &maintenance8Features};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
        state->maintenance8 = maintenance8Features.maintenance8 == VK_TRUE;
        if (state->maintenance8) deviceExtensions.push_back(VK_KHR_MAINTENANCE_8_EXTENSION_NAME);
    }
    maintenance8Features = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_8_FEATURES_KHR};
    maintenance8Features.maintenance8 = VK_TRUE;
    state->pushDescriptors = hasExtension(VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME);
    if (state->pushDescriptors) deviceExtensions.push_back(VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME);
    VkPhysicalDeviceDepthClipEnableFeaturesEXT depthClipEnableFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_CLIP_ENABLE_FEATURES_EXT};
    if (hasExtension(VK_EXT_DEPTH_CLIP_ENABLE_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &depthClipEnableFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
        state->depthClipEnable = depthClipEnableFeatures.depthClipEnable == VK_TRUE;
        if (state->depthClipEnable) deviceExtensions.push_back(VK_EXT_DEPTH_CLIP_ENABLE_EXTENSION_NAME);
    }
    VkPhysicalDeviceDepthClipControlFeaturesEXT depthClipFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_CLIP_CONTROL_FEATURES_EXT};
    if (hasExtension(VK_EXT_DEPTH_CLIP_CONTROL_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &depthClipFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
        state->depthClipControl = depthClipFeatures.depthClipControl == VK_TRUE;
        if (state->depthClipControl) deviceExtensions.push_back(VK_EXT_DEPTH_CLIP_CONTROL_EXTENSION_NAME);
    }
    VkPhysicalDeviceNonSeamlessCubeMapFeaturesEXT nonSeamlessCubeFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_NON_SEAMLESS_CUBE_MAP_FEATURES_EXT};
    if (hasExtension(VK_EXT_NON_SEAMLESS_CUBE_MAP_EXTENSION_NAME) && std::getenv("APS5_NO_NON_SEAMLESS_CUBE_MAP") == nullptr) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &nonSeamlessCubeFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
        state->nonSeamlessCubeMap = nonSeamlessCubeFeatures.nonSeamlessCubeMap == VK_TRUE;
        if (state->nonSeamlessCubeMap) deviceExtensions.push_back(VK_EXT_NON_SEAMLESS_CUBE_MAP_EXTENSION_NAME);
    }
    nonSeamlessCubeFeatures = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_NON_SEAMLESS_CUBE_MAP_FEATURES_EXT};
    VkPhysicalDevicePageableDeviceLocalMemoryFeaturesEXT pageableFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PAGEABLE_DEVICE_LOCAL_MEMORY_FEATURES_EXT};
    if (std::getenv("APS5_PAGEABLE_DEVICE_MEMORY") != nullptr && hasExtension(VK_EXT_MEMORY_PRIORITY_EXTENSION_NAME) && hasExtension(VK_EXT_PAGEABLE_DEVICE_LOCAL_MEMORY_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &pageableFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
        state->pageableDeviceLocalMemory = pageableFeatures.pageableDeviceLocalMemory == VK_TRUE;
        if (state->pageableDeviceLocalMemory) {
            deviceExtensions.push_back(VK_EXT_MEMORY_PRIORITY_EXTENSION_NAME);
            deviceExtensions.push_back(VK_EXT_PAGEABLE_DEVICE_LOCAL_MEMORY_EXTENSION_NAME);
        }
    }
    pageableFeatures = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PAGEABLE_DEVICE_LOCAL_MEMORY_FEATURES_EXT, nullptr, state->pageableDeviceLocalMemory ? VK_TRUE : VK_FALSE};
    VkPhysicalDeviceBorderColorSwizzleFeaturesEXT borderColorSwizzleFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BORDER_COLOR_SWIZZLE_FEATURES_EXT};
    if (hasExtension(VK_EXT_BORDER_COLOR_SWIZZLE_EXTENSION_NAME) && hasExtension(VK_EXT_CUSTOM_BORDER_COLOR_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &borderColorSwizzleFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
        state->borderColorSwizzle = borderColorSwizzleFeatures.borderColorSwizzle == VK_TRUE;
        state->borderColorSwizzleFromImage = state->borderColorSwizzle && borderColorSwizzleFeatures.borderColorSwizzleFromImage == VK_TRUE;
        if (state->borderColorSwizzle) {
            deviceExtensions.push_back(VK_EXT_CUSTOM_BORDER_COLOR_EXTENSION_NAME);
            deviceExtensions.push_back(VK_EXT_BORDER_COLOR_SWIZZLE_EXTENSION_NAME);
        }
    }
    borderColorSwizzleFeatures = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BORDER_COLOR_SWIZZLE_FEATURES_EXT};
    borderColorSwizzleFeatures.borderColorSwizzle = state->borderColorSwizzle ? VK_TRUE : VK_FALSE;
    borderColorSwizzleFeatures.borderColorSwizzleFromImage = state->borderColorSwizzleFromImage ? VK_TRUE : VK_FALSE;
    VkPhysicalDevicePortabilitySubsetFeaturesKHR portabilityFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PORTABILITY_SUBSET_FEATURES_KHR};
    const bool portabilitySubset = hasExtension(VK_KHR_PORTABILITY_SUBSET_EXTENSION_NAME);
    if (portabilitySubset) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &portabilityFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
        state->imageViewFormatReinterpretation = portabilityFeatures.imageViewFormatReinterpretation != VK_FALSE;
        deviceExtensions.push_back(VK_KHR_PORTABILITY_SUBSET_EXTENSION_NAME);
    }
    nonSeamlessCubeFeatures.nonSeamlessCubeMap = VK_TRUE;
    VkPhysicalDeviceCoverageReductionModeFeaturesNV coverageReductionFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COVERAGE_REDUCTION_MODE_FEATURES_NV};
    if (hasExtension(VK_NV_FRAMEBUFFER_MIXED_SAMPLES_EXTENSION_NAME) && hasExtension(VK_NV_COVERAGE_REDUCTION_MODE_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &coverageReductionFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
        if (coverageReductionFeatures.coverageReductionMode == VK_TRUE) {
            const auto combinations = state->InstanceFunction<PFN_vkGetPhysicalDeviceSupportedFramebufferMixedSamplesCombinationsNV>("vkGetPhysicalDeviceSupportedFramebufferMixedSamplesCombinationsNV");
            std::uint32_t count = 0;
            check(combinations(selected, &count, nullptr), "vkGetPhysicalDeviceSupportedFramebufferMixedSamplesCombinationsNV");
            std::vector<VkFramebufferMixedSamplesCombinationNV> supported(count, {VK_STRUCTURE_TYPE_FRAMEBUFFER_MIXED_SAMPLES_COMBINATION_NV});
            check(combinations(selected, &count, supported.data()), "vkGetPhysicalDeviceSupportedFramebufferMixedSamplesCombinationsNV");
            for (const auto& combination : supported) {
                if (combination.coverageReductionMode == VK_COVERAGE_REDUCTION_MODE_MERGE_NV && combination.colorSamples == VK_SAMPLE_COUNT_1_BIT && combination.depthStencilSamples == 0) state->mergedCoverageSampleCounts |= combination.rasterizationSamples;
                if (combination.coverageReductionMode == VK_COVERAGE_REDUCTION_MODE_TRUNCATE_NV && combination.colorSamples == VK_SAMPLE_COUNT_1_BIT && combination.depthStencilSamples == combination.rasterizationSamples) state->truncatedCoverageSampleCounts |= combination.rasterizationSamples;
            }
        }
        if (state->mergedCoverageSampleCounts != 0 || state->truncatedCoverageSampleCounts != 0) {
            deviceExtensions.push_back(VK_NV_FRAMEBUFFER_MIXED_SAMPLES_EXTENSION_NAME);
            deviceExtensions.push_back(VK_NV_COVERAGE_REDUCTION_MODE_EXTENSION_NAME);
        }
    } else if (hasExtension(VK_AMD_MIXED_ATTACHMENT_SAMPLES_EXTENSION_NAME)) {
        state->mixedAttachmentSamples = true;
        state->truncatedCoverageSampleCounts = state->properties.limits.framebufferDepthSampleCounts & state->properties.limits.framebufferColorSampleCounts & ~static_cast<VkSampleCountFlags>(VK_SAMPLE_COUNT_1_BIT);
        deviceExtensions.push_back(VK_AMD_MIXED_ATTACHMENT_SAMPLES_EXTENSION_NAME);
    }
    coverageReductionFeatures = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COVERAGE_REDUCTION_MODE_FEATURES_NV};
    coverageReductionFeatures.coverageReductionMode = VK_TRUE;
    VkPhysicalDeviceCustomBorderColorFeaturesEXT customBorderFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CUSTOM_BORDER_COLOR_FEATURES_EXT};
    if (hasExtension(VK_EXT_CUSTOM_BORDER_COLOR_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &customBorderFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
        VkPhysicalDeviceCustomBorderColorPropertiesEXT customBorderProperties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CUSTOM_BORDER_COLOR_PROPERTIES_EXT};
        VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &customBorderProperties};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2")(selected, &properties);
        state->customBorderColor = customBorderFeatures.customBorderColors == VK_TRUE && customBorderFeatures.customBorderColorWithoutFormat == VK_TRUE && customBorderProperties.maxCustomBorderColorSamplers != 0;
        state->maxCustomBorderColorSamplers = customBorderProperties.maxCustomBorderColorSamplers;
        if (state->customBorderColor) deviceExtensions.push_back(VK_EXT_CUSTOM_BORDER_COLOR_EXTENSION_NAME);
    }
    customBorderFeatures = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CUSTOM_BORDER_COLOR_FEATURES_EXT};
    customBorderFeatures.customBorderColors = VK_TRUE;
    customBorderFeatures.customBorderColorWithoutFormat = VK_TRUE;
    VkPhysicalDeviceGraphicsPipelineLibraryFeaturesEXT libraryFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_FEATURES_EXT};
    VkPhysicalDeviceExtendedDynamicStateFeaturesEXT dynamicStateFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT};
    VkPhysicalDeviceDynamicRenderingFeaturesKHR renderingFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR};
    constexpr std::array<const char*, 6> libraryExtensions{VK_KHR_PIPELINE_LIBRARY_EXTENSION_NAME, VK_EXT_GRAPHICS_PIPELINE_LIBRARY_EXTENSION_NAME, VK_EXT_EXTENDED_DYNAMIC_STATE_EXTENSION_NAME, VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME, VK_KHR_DEPTH_STENCIL_RESOLVE_EXTENSION_NAME, VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME};
    bool libraryDevice = false;
    if (std::all_of(libraryExtensions.begin(), libraryExtensions.end(), hasExtension)) {
        dynamicStateFeatures.pNext = &renderingFeatures;
        libraryFeatures.pNext = &dynamicStateFeatures;
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &libraryFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
        VkPhysicalDeviceGraphicsPipelineLibraryPropertiesEXT libraryProperties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_PROPERTIES_EXT};
        VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &libraryProperties};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2")(selected, &properties);
        libraryDevice = libraryFeatures.graphicsPipelineLibrary == VK_TRUE && dynamicStateFeatures.extendedDynamicState == VK_TRUE && renderingFeatures.dynamicRendering == VK_TRUE && libraryProperties.graphicsPipelineLibraryFastLinking == VK_TRUE && properties.properties.limits.maxPushConstantsSize >= Graphics::PipelinePushConstantBytes;
        if (libraryDevice) deviceExtensions.insert(deviceExtensions.end(), libraryExtensions.begin(), libraryExtensions.end());
        state->graphicsPipelineLibrary = libraryDevice && std::getenv("APS5_NO_GPL") == nullptr && GraphicsPipelineLibraryUsable(driverId, state->properties.deviceID, state->properties.driverVersion);
        if (state->graphicsPipelineLibrary && hasExtension(VK_KHR_DRIVER_PROPERTIES_EXTENSION_NAME)) {
            state->pipelineLinkTimeOptimization = PipelineLinkTimeOptimizationUsable(driverId);
        }
    }
    VkPhysicalDeviceMaintenance5FeaturesKHR maintenance5Features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_5_FEATURES_KHR};
    if (state->graphicsPipelineLibrary && hasExtension(VK_KHR_MAINTENANCE_5_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &maintenance5Features};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
        state->maintenance5 = maintenance5Features.maintenance5 == VK_TRUE;
        if (state->maintenance5) deviceExtensions.push_back(VK_KHR_MAINTENANCE_5_EXTENSION_NAME);
    }
    maintenance5Features = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_5_FEATURES_KHR};
    maintenance5Features.maintenance5 = VK_TRUE;
    VkPhysicalDeviceExtendedDynamicState3FeaturesEXT dynamicState3Features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_3_FEATURES_EXT};
    if (hasExtension(VK_EXT_EXTENDED_DYNAMIC_STATE_3_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &dynamicState3Features};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
        state->dynamicColorWriteMask = dynamicState3Features.extendedDynamicState3ColorWriteMask == VK_TRUE && std::getenv("APS5_NO_DYNAMIC_COLOR_WRITE_MASK") == nullptr;
        if (state->dynamicColorWriteMask) deviceExtensions.push_back(VK_EXT_EXTENDED_DYNAMIC_STATE_3_EXTENSION_NAME);
    }
    dynamicState3Features = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_3_FEATURES_EXT};
    dynamicState3Features.extendedDynamicState3ColorWriteMask = VK_TRUE;
    VkPhysicalDeviceExtendedDynamicState2FeaturesEXT dynamicState2Features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_2_FEATURES_EXT};
    if (state->graphicsPipelineLibrary && hasExtension(VK_EXT_EXTENDED_DYNAMIC_STATE_2_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &dynamicState2Features};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
        state->dynamicDepthBiasEnable = dynamicState2Features.extendedDynamicState2 == VK_TRUE && std::getenv("APS5_NO_DYNAMIC_DEPTH_BIAS_ENABLE") == nullptr;
        if (state->dynamicDepthBiasEnable) deviceExtensions.push_back(VK_EXT_EXTENDED_DYNAMIC_STATE_2_EXTENSION_NAME);
    }
    dynamicState2Features = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_2_FEATURES_EXT};
    dynamicState2Features.extendedDynamicState2 = VK_TRUE;
    VkPhysicalDeviceDepthBiasControlFeaturesEXT depthBiasControlFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_BIAS_CONTROL_FEATURES_EXT};
    if (hasExtension(VK_EXT_DEPTH_BIAS_CONTROL_EXTENSION_NAME) && std::getenv("APS5_NO_DEPTH_BIAS_CONTROL") == nullptr) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &depthBiasControlFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
        state->depthBiasControl = depthBiasControlFeatures.depthBiasControl == VK_TRUE;
        state->depthBiasExact = state->depthBiasControl && depthBiasControlFeatures.depthBiasExact == VK_TRUE;
        state->depthBiasForceUnorm = state->depthBiasExact && depthBiasControlFeatures.leastRepresentableValueForceUnormRepresentation == VK_TRUE && std::getenv("APS5_NO_DEPTH_BIAS_FORCE_UNORM") == nullptr;
        state->depthBiasFloat = state->depthBiasControl && depthBiasControlFeatures.floatRepresentation == VK_TRUE;
        if (state->depthBiasControl) deviceExtensions.push_back(VK_EXT_DEPTH_BIAS_CONTROL_EXTENSION_NAME);
    }
    depthBiasControlFeatures = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_BIAS_CONTROL_FEATURES_EXT};
    depthBiasControlFeatures.depthBiasControl = VK_TRUE;
    depthBiasControlFeatures.leastRepresentableValueForceUnormRepresentation = state->depthBiasForceUnorm ? VK_TRUE : VK_FALSE;
    depthBiasControlFeatures.floatRepresentation = state->depthBiasFloat ? VK_TRUE : VK_FALSE;
    depthBiasControlFeatures.depthBiasExact = state->depthBiasExact ? VK_TRUE : VK_FALSE;
    renderingFeatures = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR, nullptr, VK_TRUE};
    libraryFeatures = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_FEATURES_EXT, &dynamicStateFeatures, VK_TRUE};
    dynamicStateFeatures = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT, &renderingFeatures, VK_TRUE};
    if (state->spirv14) deviceExtensions.push_back(VK_KHR_SPIRV_1_4_EXTENSION_NAME);
    if (state->meshShader) {
        deviceExtensions.push_back(VK_EXT_MESH_SHADER_EXTENSION_NAME);
        state->capabilities.push_back(5283);
        state->spirvExtensions.push_back("SPV_EXT_mesh_shader");
    }
    const float priority = 1.0f;
    VkDeviceQueueCreateInfo queueInfo{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queueInfo.queueFamilyIndex = family;
    queueInfo.queueCount = 1;
    queueInfo.pQueuePriorities = &priority;
    const float priorities[4]{1.0f, 1.0f, 1.0f, 1.0f};
#ifdef _WIN32
    const bool settles = true;
#else
    const bool settles = state->dmaBufImport;
#endif
    std::vector<VkQueueFamilyProperties> queues;
    {
        std::uint32_t families = 0;
        auto getFamilies = state->InstanceFunction<PFN_vkGetPhysicalDeviceQueueFamilyProperties>("vkGetPhysicalDeviceQueueFamilyProperties");
        getFamilies(selected, &families, nullptr);
        queues.resize(families);
        getFamilies(selected, &families, queues.data());
    }
    VkDeviceCreateInfo deviceInfo{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    deviceInfo.queueCreateInfoCount = 1;
    deviceInfo.pQueueCreateInfos = &queueInfo;
    VkPhysicalDeviceFeatures available{};
    state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures>("vkGetPhysicalDeviceFeatures")(selected, &available);
    require(available.vertexPipelineStoresAndAtomics && available.fragmentStoresAndAtomics, "graphics shader buffer writes and atomics are unavailable");
    VkPhysicalDeviceFeatures enabled{};
    enabled.shaderInt64 = VK_TRUE;
    enabled.shaderInt16 = available.shaderInt16;
    if (enabled.shaderInt16) state->capabilities.push_back(spv::CapabilityInt16);
    enabled.shaderFloat64 = available.shaderFloat64 && floatControls.shaderSignedZeroInfNanPreserveFloat64;
    if (enabled.shaderFloat64) state->capabilities.push_back(spv::CapabilityFloat64);
    state->coupledF16F64Denorms = enabled.shaderFloat64 && floatControls.denormBehaviorIndependence == VK_SHADER_FLOAT_CONTROLS_INDEPENDENCE_32_BIT_ONLY &&
        floatControls.shaderDenormPreserveFloat16 == VK_TRUE && floatControls.shaderDenormPreserveFloat64 == VK_TRUE;
    if (state->coupledF16F64Denorms) {
        state->float16DenormPreserve = true;
        std::fprintf(stderr, "[float-controls] f16 and f64 denormals share one mode on this device: DenormPreserve 16 and 64 are declared together\n");
    }
    state->float64DenormPreserve = enabled.shaderFloat64 && floatControls.shaderDenormPreserveFloat64 == VK_TRUE &&
        (floatControls.denormBehaviorIndependence == VK_SHADER_FLOAT_CONTROLS_INDEPENDENCE_ALL || state->coupledF16F64Denorms);
    if (state->float64DenormPreserve && std::find(state->capabilities.begin(), state->capabilities.end(), static_cast<std::uint32_t>(spv::CapabilityDenormPreserve)) == state->capabilities.end()) state->capabilities.push_back(spv::CapabilityDenormPreserve);
    enabled.vertexPipelineStoresAndAtomics = VK_TRUE;
    enabled.fragmentStoresAndAtomics = VK_TRUE;
    enabled.tessellationShader = available.tessellationShader;
    state->tessellationShader = enabled.tessellationShader == VK_TRUE;
    if (state->tessellationShader) state->capabilities.push_back(3);
    VkPhysicalDeviceShaderDrawParametersFeatures drawParametersFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DRAW_PARAMETERS_FEATURES};
    {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &drawParametersFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
    }
    const bool drawParameters = drawParametersFeatures.shaderDrawParameters == VK_TRUE;
    drawParametersFeatures = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DRAW_PARAMETERS_FEATURES, nullptr, VK_TRUE};
    if (drawParameters) state->capabilities.push_back(spv::CapabilityDrawParameters);
    APS5_LOG_OUT("Vulkan features tessellationAvailable=%u mesh=%u depthClip=%u depthRangeUnrestricted=%u pipelineLibrary=%u", static_cast<unsigned>(state->tessellationShader), static_cast<unsigned>(state->meshShader), static_cast<unsigned>(state->depthClipControl), static_cast<unsigned>(state->depthRangeUnrestricted), static_cast<unsigned>(state->graphicsPipelineLibrary));
    require(available.samplerAnisotropy && available.textureCompressionBC, "device lacks sampler anisotropy or BC texture compression support required for texture sampling");
    enabled.samplerAnisotropy = VK_TRUE;
    enabled.textureCompressionBC = VK_TRUE;
    require(available.independentBlend, "device lacks independentBlend, required for color targets with different blend states");
    enabled.independentBlend = VK_TRUE;
    enabled.robustBufferAccess = available.robustBufferAccess;
    const auto plan = PlanDeviceQueues(queues, family, settles, available.sparseBinding == VK_TRUE, window != nullptr, window != nullptr && OpenXr::Prepared());
    if (window != nullptr && !plan.headset) OpenXr::Disable("the graphics queue family has no second queue");
    const bool settleQueue = plan.settle;
    const auto settleFamily = plan.settleFamily;
    const auto settleIndex = plan.settleIndex;
    VkDeviceQueueCreateInfo queueInfos[3]{queueInfo, {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO}, {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO}};
    queueInfos[0].queueCount = plan.mainCount;
    queueInfos[0].pQueuePriorities = plan.mainCount > 1 ? priorities : &priority;
    deviceInfo.queueCreateInfoCount = 1;
    const auto addQueue = [&](std::uint32_t queueFamily, std::uint32_t index) {
        for (std::uint32_t info = 1; info < deviceInfo.queueCreateInfoCount; ++info) {
            if (queueInfos[info].queueFamilyIndex != queueFamily) continue;
            queueInfos[info].queueCount = std::max(queueInfos[info].queueCount, index + 1);
            queueInfos[info].pQueuePriorities = queueInfos[info].queueCount == 2 ? priorities : &priority;
            return;
        }
        auto& added = queueInfos[deviceInfo.queueCreateInfoCount++];
        added = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        added.queueFamilyIndex = queueFamily;
        added.queueCount = index + 1;
        added.pQueuePriorities = added.queueCount == 2 ? priorities : &priority;
    };
    if (plan.settle && plan.settleFamily != family) addQueue(plan.settleFamily, plan.settleIndex);
    if (plan.sparseFamily != VK_QUEUE_FAMILY_IGNORED) addQueue(plan.sparseFamily, plan.sparseIndex);
    deviceInfo.pQueueCreateInfos = queueInfos;
    state->sparseFamily = plan.sparseFamily;
    state->sparseIndex = plan.sparseIndex;
    state->sparseBinding = plan.sparseBinding;
    enabled.sparseBinding = state->sparseBinding ? VK_TRUE : VK_FALSE;
    enabled.sparseResidencyBuffer = state->sparseBinding ? available.sparseResidencyBuffer : VK_FALSE;
    enabled.sparseResidencyAliased = state->sparseBinding ? available.sparseResidencyAliased : VK_FALSE;
    state->sparseResidencyBuffer = enabled.sparseResidencyBuffer == VK_TRUE;
    state->sparseResidencyAliased = enabled.sparseResidencyAliased == VK_TRUE;
    enabled.sparseResidencyImage2D = state->sparseBinding ? available.sparseResidencyImage2D : VK_FALSE;
    state->sparseResidencyImage2D = enabled.sparseResidencyImage2D == VK_TRUE;
    enabled.drawIndirectFirstInstance = available.drawIndirectFirstInstance;
    enabled.multiDrawIndirect = available.multiDrawIndirect;
    state->drawIndirectFirstInstance = enabled.drawIndirectFirstInstance == VK_TRUE;
    state->multiDrawIndirect = enabled.multiDrawIndirect == VK_TRUE;
    enabled.depthClamp = available.depthClamp;
    state->depthClamp = enabled.depthClamp == VK_TRUE;
    enabled.fillModeNonSolid = available.fillModeNonSolid;
    state->fillModeNonSolid = enabled.fillModeNonSolid == VK_TRUE;
    enabled.wideLines = available.wideLines;
    state->wideLines = enabled.wideLines == VK_TRUE;
    enabled.depthBounds = available.depthBounds;
    state->depthBounds = enabled.depthBounds == VK_TRUE;
    enabled.depthBiasClamp = available.depthBiasClamp;
    state->depthBiasClamp = enabled.depthBiasClamp == VK_TRUE;
    enabled.dualSrcBlend = available.dualSrcBlend;
    enabled.logicOp = available.logicOp;
    state->logicOp = enabled.logicOp == VK_TRUE;
    state->dualSrcBlend = enabled.dualSrcBlend == VK_TRUE;
    state->independentBlend = enabled.independentBlend == VK_TRUE;
    enabled.occlusionQueryPrecise = available.occlusionQueryPrecise;
    state->occlusionQueryPrecise = enabled.occlusionQueryPrecise == VK_TRUE;
    enabled.shaderStorageImageMultisample = available.shaderStorageImageMultisample;
    state->storageImageMultisample = enabled.shaderStorageImageMultisample == VK_TRUE;
    if (enabled.shaderStorageImageMultisample) {
        state->capabilities.push_back(spv::CapabilityStorageImageMultisample);
        state->capabilities.push_back(spv::CapabilityImageMSArray);
    }
    enabled.shaderStorageImageWriteWithoutFormat = available.shaderStorageImageWriteWithoutFormat;
    state->storageImageWriteWithoutFormat = enabled.shaderStorageImageWriteWithoutFormat == VK_TRUE;
    enabled.shaderStorageImageReadWithoutFormat = available.shaderStorageImageReadWithoutFormat;
    enabled.shaderImageGatherExtended = available.shaderImageGatherExtended;
    if (enabled.shaderImageGatherExtended) state->capabilities.push_back(spv::CapabilityImageGatherExtended);
    enabled.shaderResourceMinLod = available.shaderResourceMinLod;
    if (enabled.shaderResourceMinLod) state->capabilities.push_back(spv::CapabilityMinLod);
    state->shaderResourceMinLod = enabled.shaderResourceMinLod == VK_TRUE;
    state->shaderImageMinLod = state->shaderResourceMinLod && !state->imageViewMinLod;
    enabled.sampleRateShading = available.sampleRateShading;
    enabled.geometryShader = available.geometryShader;
    state->geometryShader = enabled.geometryShader == VK_TRUE;
    enabled.multiViewport = available.multiViewport && state->properties.limits.maxViewports >= Graphics::MaxViewports ? VK_TRUE : VK_FALSE;
    state->multiViewport = enabled.multiViewport == VK_TRUE;
    if (enabled.multiViewport) state->capabilities.push_back(spv::CapabilityMultiViewport);
    enabled.largePoints = available.largePoints;
    state->largePoints = enabled.largePoints == VK_TRUE;
    state->sampleRateShading = enabled.sampleRateShading == VK_TRUE;
    if (enabled.sampleRateShading) state->capabilities.push_back(spv::CapabilityInterpolationFunction);
    if (enabled.geometryShader) state->capabilities.push_back(spv::CapabilityGeometry);
    enabled.shaderClipDistance = available.shaderClipDistance;
    enabled.shaderCullDistance = available.shaderCullDistance;
    state->shaderClipDistance = enabled.shaderClipDistance == VK_TRUE;
    state->shaderCullDistance = enabled.shaderCullDistance == VK_TRUE;
    if (enabled.shaderClipDistance) state->capabilities.push_back(spv::CapabilityClipDistance);
    if (enabled.shaderCullDistance) state->capabilities.push_back(spv::CapabilityCullDistance);
    if (enabled.shaderStorageImageWriteWithoutFormat) state->capabilities.push_back(spv::CapabilityStorageImageWriteWithoutFormat);
    if (enabled.shaderStorageImageReadWithoutFormat) state->capabilities.push_back(spv::CapabilityStorageImageReadWithoutFormat);
    state->storageImageWithoutFormat = enabled.shaderStorageImageWriteWithoutFormat == VK_TRUE && enabled.shaderStorageImageReadWithoutFormat == VK_TRUE;
    enabled.shaderSampledImageArrayDynamicIndexing = available.shaderSampledImageArrayDynamicIndexing;
    enabled.shaderStorageImageArrayDynamicIndexing = available.shaderStorageImageArrayDynamicIndexing;
    if (enabled.shaderSampledImageArrayDynamicIndexing) state->capabilities.push_back(spv::CapabilitySampledImageArrayDynamicIndexing);
    if (enabled.shaderStorageImageArrayDynamicIndexing) state->capabilities.push_back(spv::CapabilityStorageImageArrayDynamicIndexing);
    if (ShaderRecompiler::PipelineSpecialization::RuntimeGraphicsFields(false)) {
        enabled.shaderStorageBufferArrayDynamicIndexing = available.shaderStorageBufferArrayDynamicIndexing;
        if (enabled.shaderStorageBufferArrayDynamicIndexing) state->capabilities.push_back(spv::CapabilityStorageBufferArrayDynamicIndexing);
    }
    VkPhysicalDeviceDescriptorIndexingFeaturesEXT descriptorIndexingFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES_EXT};
    if (hasExtension(VK_EXT_DESCRIPTOR_INDEXING_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &descriptorIndexingFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
        state->descriptorIndexing = descriptorIndexingFeatures.shaderSampledImageArrayNonUniformIndexing == VK_TRUE && descriptorIndexingFeatures.shaderStorageImageArrayNonUniformIndexing == VK_TRUE;
        state->storageBufferUpdateAfterBind = descriptorIndexingFeatures.descriptorBindingStorageBufferUpdateAfterBind == VK_TRUE;
        state->sampledImageUpdateAfterBind = descriptorIndexingFeatures.descriptorBindingSampledImageUpdateAfterBind == VK_TRUE;
        state->descriptorBindingPartiallyBound = descriptorIndexingFeatures.descriptorBindingPartiallyBound == VK_TRUE;
        state->descriptorBindingVariableDescriptorCount = descriptorIndexingFeatures.descriptorBindingVariableDescriptorCount == VK_TRUE;
        state->runtimeDescriptorArray = descriptorIndexingFeatures.runtimeDescriptorArray == VK_TRUE;
        state->storageImageUpdateAfterBind = descriptorIndexingFeatures.descriptorBindingStorageImageUpdateAfterBind == VK_TRUE;
        state->updateUnusedWhilePending = descriptorIndexingFeatures.descriptorBindingUpdateUnusedWhilePending == VK_TRUE;
        state->recordsAfterBindLimits = state->storageBufferUpdateAfterBind || state->sampledImageUpdateAfterBind || Graphics::BindlessImagesRequested();
        if (state->recordsAfterBindLimits || (compileOnly && state->storageImageUpdateAfterBind)) {
            VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &state->descriptorIndexingProperties};
            state->InstanceFunction<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2")(selected, &properties);
        }
    }
    descriptorIndexingFeatures = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES_EXT};
    const bool enableDescriptorIndexing = state->descriptorIndexing || state->storageBufferUpdateAfterBind || state->sampledImageUpdateAfterBind || state->descriptorBindingPartiallyBound || state->descriptorBindingVariableDescriptorCount || state->runtimeDescriptorArray
        || (compileOnly && (state->storageImageUpdateAfterBind || state->updateUnusedWhilePending));
    if (enableDescriptorIndexing) deviceExtensions.push_back(VK_EXT_DESCRIPTOR_INDEXING_EXTENSION_NAME);
    if (state->descriptorIndexing) {
        descriptorIndexingFeatures.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
        descriptorIndexingFeatures.shaderStorageImageArrayNonUniformIndexing = VK_TRUE;
        state->capabilities.push_back(spv::CapabilityShaderNonUniform);
        state->capabilities.push_back(spv::CapabilitySampledImageArrayNonUniformIndexing);
        state->capabilities.push_back(spv::CapabilityStorageImageArrayNonUniformIndexing);
        state->spirvExtensions.push_back("SPV_EXT_descriptor_indexing");
    }
    descriptorIndexingFeatures.descriptorBindingStorageBufferUpdateAfterBind = state->storageBufferUpdateAfterBind ? VK_TRUE : VK_FALSE;
    descriptorIndexingFeatures.descriptorBindingSampledImageUpdateAfterBind = state->sampledImageUpdateAfterBind ? VK_TRUE : VK_FALSE;
    if (compileOnly) {
        descriptorIndexingFeatures.descriptorBindingStorageImageUpdateAfterBind = state->storageImageUpdateAfterBind ? VK_TRUE : VK_FALSE;
        descriptorIndexingFeatures.descriptorBindingUpdateUnusedWhilePending = state->updateUnusedWhilePending ? VK_TRUE : VK_FALSE;
    }
    descriptorIndexingFeatures.descriptorBindingPartiallyBound = state->descriptorBindingPartiallyBound ? VK_TRUE : VK_FALSE;
    descriptorIndexingFeatures.descriptorBindingVariableDescriptorCount = state->descriptorBindingVariableDescriptorCount ? VK_TRUE : VK_FALSE;
    descriptorIndexingFeatures.runtimeDescriptorArray = state->runtimeDescriptorArray ? VK_TRUE : VK_FALSE;
    if (state->runtimeDescriptorArray) {
        state->capabilities.push_back(spv::CapabilityRuntimeDescriptorArray);
        if (!state->descriptorIndexing) state->spirvExtensions.push_back("SPV_EXT_descriptor_indexing");
    }
    state->samplerAnisotropy = true;
    state->textureCompressionBC = true;
    deviceInfo.pEnabledFeatures = &enabled;
    VkPhysicalDevicePipelineCreationCacheControlFeaturesEXT pipelineCacheControlFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_CREATION_CACHE_CONTROL_FEATURES_EXT};
    if (hasExtension(VK_EXT_PIPELINE_CREATION_CACHE_CONTROL_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &pipelineCacheControlFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
        state->pipelineCreationCacheControl = pipelineCacheControlFeatures.pipelineCreationCacheControl == VK_TRUE;
        if (state->pipelineCreationCacheControl) deviceExtensions.push_back(VK_EXT_PIPELINE_CREATION_CACHE_CONTROL_EXTENSION_NAME);
    }
    state->probeCompiles = state->pipelineCreationCacheControl && state->warm == CompileOnly::Warm::DryRun && options.probe;
    pipelineCacheControlFeatures = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_CREATION_CACHE_CONTROL_FEATURES_EXT};
    pipelineCacheControlFeatures.pipelineCreationCacheControl = VK_TRUE;
    const char* calibratedTimestamps = !PerformanceTrace::Configured() ? nullptr : hasExtension(VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME) ? VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME : hasExtension(VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME) ? VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME : nullptr;
    if (calibratedTimestamps != nullptr) deviceExtensions.push_back(calibratedTimestamps);
    headsetExtensions = OpenXr::DeviceExtensions();
    if (const auto missing = std::find_if(headsetExtensions.begin(), headsetExtensions.end(), [&](const auto& name) { return !hasExtension(name.c_str()); }); missing != headsetExtensions.end()) {
        OpenXr::Disable(("the GPU does not offer the device extension " + *missing).c_str());
        headsetExtensions.clear();
    }
    for (const auto& name : headsetExtensions) {
        if (std::none_of(deviceExtensions.begin(), deviceExtensions.end(), [&](const char* item) { return name == item; })) deviceExtensions.push_back(name.c_str());
    }
    deviceInfo.enabledExtensionCount = static_cast<std::uint32_t>(deviceExtensions.size());
    deviceInfo.ppEnabledExtensionNames = deviceExtensions.data();
    if (state->pipelineCreationCacheControl) {
        pipelineCacheControlFeatures.pNext = const_cast<void*>(deviceInfo.pNext);
        deviceInfo.pNext = &pipelineCacheControlFeatures;
    }
    if (state->meshShader) {
        meshFeatures.pNext = const_cast<void*>(deviceInfo.pNext);
        deviceInfo.pNext = &meshFeatures;
    }
    if (state->depthClipEnable) {
        depthClipEnableFeatures.pNext = const_cast<void*>(deviceInfo.pNext);
        deviceInfo.pNext = &depthClipEnableFeatures;
    }
    if (state->depthClipControl) {
        depthClipFeatures.pNext = const_cast<void*>(deviceInfo.pNext);
        deviceInfo.pNext = &depthClipFeatures;
    }
    if (state->pageableDeviceLocalMemory) {
        pageableFeatures.pNext = const_cast<void*>(deviceInfo.pNext);
        deviceInfo.pNext = &pageableFeatures;
    }
    if (libraryDevice) {
        renderingFeatures.pNext = const_cast<void*>(deviceInfo.pNext);
        deviceInfo.pNext = &libraryFeatures;
    }
    if (state->primitiveListRestart) {
        listRestartFeatures.pNext = const_cast<void*>(deviceInfo.pNext);
        deviceInfo.pNext = &listRestartFeatures;
    }
    if (state->provokingVertexLast) {
        provokingFeatures.pNext = const_cast<void*>(deviceInfo.pNext);
        deviceInfo.pNext = &provokingFeatures;
    }
    if (state->imageViewMinLodExtension) {
        minLodFeatures.pNext = const_cast<void*>(deviceInfo.pNext);
        deviceInfo.pNext = &minLodFeatures;
    }
    fifoLatestReadyFeatures = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_MODE_FIFO_LATEST_READY_FEATURES_KHR};
    fifoLatestReadyFeatures.presentModeFifoLatestReady = VK_TRUE;
    if (fifoLatestReady) {
        fifoLatestReadyFeatures.pNext = const_cast<void*>(deviceInfo.pNext);
        deviceInfo.pNext = &fifoLatestReadyFeatures;
    }
    if (state->maintenance5) {
        maintenance5Features.pNext = const_cast<void*>(deviceInfo.pNext);
        deviceInfo.pNext = &maintenance5Features;
    }
    if (state->dynamicColorWriteMask) {
        dynamicState3Features.pNext = const_cast<void*>(deviceInfo.pNext);
        deviceInfo.pNext = &dynamicState3Features;
    }
    if (state->dynamicDepthBiasEnable) {
        dynamicState2Features.pNext = const_cast<void*>(deviceInfo.pNext);
        deviceInfo.pNext = &dynamicState2Features;
    }
    if (state->depthBiasControl) {
        depthBiasControlFeatures.pNext = const_cast<void*>(deviceInfo.pNext);
        deviceInfo.pNext = &depthBiasControlFeatures;
    }
    if (state->maintenance8) {
        maintenance8Features.pNext = const_cast<void*>(deviceInfo.pNext);
        deviceInfo.pNext = &maintenance8Features;
    }
    if (state->nonSeamlessCubeMap) {
        nonSeamlessCubeFeatures.pNext = const_cast<void*>(deviceInfo.pNext);
        deviceInfo.pNext = &nonSeamlessCubeFeatures;
    }
    if (state->borderColorSwizzle) {
        borderColorSwizzleFeatures.pNext = const_cast<void*>(deviceInfo.pNext);
        deviceInfo.pNext = &borderColorSwizzleFeatures;
    }
    if (portabilitySubset) {
        portabilityFeatures.pNext = const_cast<void*>(deviceInfo.pNext);
        deviceInfo.pNext = &portabilityFeatures;
    }
    if (!state->mixedAttachmentSamples && (state->mergedCoverageSampleCounts != 0 || state->truncatedCoverageSampleCounts != 0)) {
        coverageReductionFeatures.pNext = const_cast<void*>(deviceInfo.pNext);
        deviceInfo.pNext = &coverageReductionFeatures;
    }
    if (state->customBorderColor) {
        customBorderFeatures.pNext = const_cast<void*>(deviceInfo.pNext);
        deviceInfo.pNext = &customBorderFeatures;
    }
    byteFeatures.pNext = const_cast<void*>(deviceInfo.pNext);
    if (state->fragmentBarycentricBuiltins) {
        barycentricFeatures.pNext = byteFeatures.pNext;
        byteFeatures.pNext = &barycentricFeatures;
    }
    if (state->shaderTerminateInvocation) {
        terminateFeatures.shaderTerminateInvocation = VK_TRUE;
        terminateFeatures.pNext = byteFeatures.pNext;
        byteFeatures.pNext = &terminateFeatures;
    }
    if (state->fragmentShaderPixelInterlock) {
        interlockFeatures.pNext = byteFeatures.pNext;
        byteFeatures.pNext = &interlockFeatures;
    }
    if (state->shaderClock) {
        clockFeatures.pNext = byteFeatures.pNext;
        byteFeatures.pNext = &clockFeatures;
    }
    if (derivativeFeatures.computeDerivativeGroupLinear == VK_TRUE) {
        derivativeFeatures.pNext = byteFeatures.pNext;
        byteFeatures.pNext = &derivativeFeatures;
    }
    if (float16Rte) {
        float16Features.pNext = byteFeatures.pNext;
        byteFeatures.pNext = &float16Features;
    }
    if (float16Fma || float32Fma) {
        fmaFeatures.pNext = byteFeatures.pNext;
        byteFeatures.pNext = &fmaFeatures;
    }
    if (bufferInt64Atomics || sharedInt64Atomics) {
        atomicInt64Features.pNext = byteFeatures.pNext;
        byteFeatures.pNext = &atomicInt64Features;
    }
    if (sharedInt64Atomics) {
        explicitLayoutFeatures.pNext = byteFeatures.pNext;
        byteFeatures.pNext = &explicitLayoutFeatures;
    }
    if (imageInt64Atomics) {
        imageAtomicInt64Features.pNext = byteFeatures.pNext;
        byteFeatures.pNext = &imageAtomicInt64Features;
    }
    if (state->demoteToHelperInvocation) {
        demoteFeatures.pNext = byteFeatures.pNext;
        byteFeatures.pNext = &demoteFeatures;
    }
    VkPhysicalDeviceImageRobustnessFeaturesEXT imageRobustnessFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_ROBUSTNESS_FEATURES_EXT, nullptr, VK_TRUE};
    if (imageRobustness) {
        imageRobustnessFeatures.pNext = byteFeatures.pNext;
        byteFeatures.pNext = &imageRobustnessFeatures;
    }
    if (enableDescriptorIndexing) {
        descriptorIndexingFeatures.pNext = byteFeatures.pNext;
        byteFeatures.pNext = &descriptorIndexingFeatures;
    }
    if (drawParameters) {
        drawParametersFeatures.pNext = byteFeatures.pNext;
        byteFeatures.pNext = &drawParametersFeatures;
    }
    VkPhysicalDeviceTimelineSemaphoreFeaturesKHR timelineFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES_KHR};
    if (hasExtension(VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME) && std::getenv("APS5_NO_TIMELINE") == nullptr) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &timelineFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
        state->timelineSemaphores = timelineFeatures.timelineSemaphore == VK_TRUE;
    }
    VkPhysicalDeviceSubgroupSizeControlFeaturesEXT subgroupSizeFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES_EXT};
    if (hasExtension(VK_EXT_SUBGROUP_SIZE_CONTROL_EXTENSION_NAME) && state->subgroup.subgroupSize >= 32u) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &subgroupSizeFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
        VkPhysicalDeviceSubgroupSizeControlPropertiesEXT subgroupSize{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_PROPERTIES_EXT};
        VkPhysicalDeviceProperties2 sizeProperties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &subgroupSize};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2")(selected, &sizeProperties);
        state->computeWave32 = subgroupSizeFeatures.subgroupSizeControl == VK_TRUE && subgroupSize.minSubgroupSize <= 32u && subgroupSize.maxSubgroupSize >= 32u &&
            (subgroupSize.requiredSubgroupSizeStages & VK_SHADER_STAGE_COMPUTE_BIT) != 0;
        state->meshWave32 = state->meshShader && subgroupSizeFeatures.subgroupSizeControl == VK_TRUE && subgroupSize.minSubgroupSize <= 32u && subgroupSize.maxSubgroupSize >= 32u &&
            (subgroupSize.requiredSubgroupSizeStages & VK_SHADER_STAGE_MESH_BIT_EXT) != 0;
        state->pixelWave32 = subgroupSizeFeatures.subgroupSizeControl == VK_TRUE && subgroupSize.minSubgroupSize <= 32u && subgroupSize.maxSubgroupSize >= 32u &&
            state->subgroup.subgroupSize > 32u && (subgroupSize.requiredSubgroupSizeStages & VK_SHADER_STAGE_FRAGMENT_BIT) != 0 && std::getenv("APS5_NO_PIXEL_WAVE32") == nullptr;
        state->maxComputeSubgroupSize = subgroupSize.maxSubgroupSize;
        state->minComputeSubgroupSize = subgroupSize.minSubgroupSize;
        state->computeFullSubgroups = state->computeWave32 && subgroupSizeFeatures.computeFullSubgroups == VK_TRUE;
    }
    if (state->computeWave32 || state->meshWave32 || state->pixelWave32) {
        subgroupSizeFeatures = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES_EXT};
        subgroupSizeFeatures.subgroupSizeControl = VK_TRUE;
        subgroupSizeFeatures.computeFullSubgroups = state->computeFullSubgroups ? VK_TRUE : VK_FALSE;
        deviceExtensions.push_back(VK_EXT_SUBGROUP_SIZE_CONTROL_EXTENSION_NAME);
        deviceInfo.enabledExtensionCount = static_cast<std::uint32_t>(deviceExtensions.size());
        deviceInfo.ppEnabledExtensionNames = deviceExtensions.data();
        subgroupSizeFeatures.pNext = byteFeatures.pNext;
        byteFeatures.pNext = &subgroupSizeFeatures;
        APS5_LOG_OUT("Wave32 programs run on subgroups of %u: compute %d, mesh %d, pixel %d", 32u, state->computeWave32, state->meshWave32, state->pixelWave32);
    }
    state->spannedWaves = state->computeFullSubgroups && std::getenv("APS5_NO_SPANNED_WAVE") == nullptr;
    state->spannedAnySubgroup = state->spannedWaves && state->minComputeSubgroupSize < 32u && state->driverId != VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS;
    APS5_LOG_OUT("single-wave wave64 compute spans full subgroups: %d, of any size: %d", state->spannedWaves, state->spannedAnySubgroup);
    timelineFeatures = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES_KHR};
    timelineFeatures.timelineSemaphore = VK_TRUE;
    if (state->timelineSemaphores) {
        deviceExtensions.push_back(VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME);
        deviceInfo.enabledExtensionCount = static_cast<std::uint32_t>(deviceExtensions.size());
        deviceInfo.ppEnabledExtensionNames = deviceExtensions.data();
        timelineFeatures.pNext = byteFeatures.pNext;
        byteFeatures.pNext = &timelineFeatures;
    } else {
        std::fprintf(stderr, "[gpu] timeline semaphores unavailable or disabled; drains wait under the GPU mutex\n");
    }
    VkPhysicalDevicePipelineExecutablePropertiesFeaturesKHR pipelineFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_EXECUTABLE_PROPERTIES_FEATURES_KHR};
    const auto pipelineStats = std::getenv("APS5_PIPELINE_STATS");
    if (pipelineStats && std::string_view(pipelineStats) == "1") {
        Graphics::Require(hasExtension(VK_KHR_PIPELINE_EXECUTABLE_PROPERTIES_EXTENSION_NAME), "APS5_PIPELINE_STATS requires VK_KHR_pipeline_executable_properties");
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &pipelineFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
        Graphics::Require(pipelineFeatures.pipelineExecutableInfo == VK_TRUE, "APS5_PIPELINE_STATS requires pipelineExecutableInfo");
        state->pipelineExecutableInfo = true;
        deviceExtensions.push_back(VK_KHR_PIPELINE_EXECUTABLE_PROPERTIES_EXTENSION_NAME);
        deviceInfo.enabledExtensionCount = static_cast<std::uint32_t>(deviceExtensions.size());
        deviceInfo.ppEnabledExtensionNames = deviceExtensions.data();
        pipelineFeatures.pNext = byteFeatures.pNext;
        byteFeatures.pNext = &pipelineFeatures;
    }
    VkPhysicalDeviceFaultFeaturesEXT faultFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT};
    if (hasExtension(VK_EXT_DEVICE_FAULT_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &faultFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
    }
    AgcDriver::deviceFaultGuestWords.store(&DeviceFaultGuestWordsNow, std::memory_order_release);
    AgcDriver::deviceFaultCheckedWords.store(&DeviceFaultCheckedWordsNow, std::memory_order_release);
    const char* vendorDumpPath = DeviceFaultVendorDumpPath();
    const bool vendorDumpRequested = vendorDumpPath != nullptr;
    const bool vendorBinarySupported = faultFeatures.deviceFaultVendorBinary == VK_TRUE;
    const bool deviceFault = faultFeatures.deviceFault == VK_TRUE;
    const bool vendorBinary = ChooseDeviceFaultVendorBinary(vendorDumpRequested, deviceFault, vendorBinarySupported);
    if (deviceFault) {
        faultFeatures = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT};
        faultFeatures.deviceFault = VK_TRUE;
        faultFeatures.deviceFaultVendorBinary = vendorBinary ? VK_TRUE : VK_FALSE;
        deviceExtensions.push_back(VK_EXT_DEVICE_FAULT_EXTENSION_NAME);
        deviceInfo.enabledExtensionCount = static_cast<std::uint32_t>(deviceExtensions.size());
        deviceInfo.ppEnabledExtensionNames = deviceExtensions.data();
        faultFeatures.pNext = byteFeatures.pNext;
        byteFeatures.pNext = &faultFeatures;
    }
    if (vendorBinary) std::fprintf(stderr, "[gpu] APS5_DUMP_DEVICE_FAULT: deviceFaultVendorBinary enabled, vendor binary will be written to %s\n", vendorDumpPath);
    else if (vendorDumpRequested) std::fprintf(stderr, "[gpu] APS5_DUMP_DEVICE_FAULT: the device does not support deviceFaultVendorBinary, no vendor binary will be written\n");
    const bool checkpointsRequested = std::getenv("APS5_GPU_CHECKPOINTS") != nullptr;
    const bool checkpoints = checkpointsRequested && hasExtension(VK_NV_DEVICE_DIAGNOSTIC_CHECKPOINTS_EXTENSION_NAME);
    const bool bufferMarkers = checkpointsRequested && !checkpoints && hasExtension(VK_AMD_BUFFER_MARKER_EXTENSION_NAME);
    if (checkpoints || bufferMarkers) {
        deviceExtensions.push_back(checkpoints ? VK_NV_DEVICE_DIAGNOSTIC_CHECKPOINTS_EXTENSION_NAME : VK_AMD_BUFFER_MARKER_EXTENSION_NAME);
        deviceInfo.enabledExtensionCount = static_cast<std::uint32_t>(deviceExtensions.size());
        deviceInfo.ppEnabledExtensionNames = deviceExtensions.data();
    }
    const bool diagnosticsRequested = std::getenv("APS5_NV_DIAGNOSTICS") != nullptr;
    VkPhysicalDeviceDiagnosticsConfigFeaturesNV diagnosticsFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DIAGNOSTICS_CONFIG_FEATURES_NV};
    if (diagnosticsRequested && hasExtension(VK_NV_DEVICE_DIAGNOSTICS_CONFIG_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &diagnosticsFeatures};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &features);
    }
    const auto diagnostics = ChooseDeviceDiagnostics(diagnosticsRequested, diagnosticsFeatures.diagnosticsConfig == VK_TRUE, hasExtension(VK_NV_DEVICE_DIAGNOSTIC_CHECKPOINTS_EXTENSION_NAME));
    VkDeviceDiagnosticsConfigCreateInfoNV diagnosticsConfig{VK_STRUCTURE_TYPE_DEVICE_DIAGNOSTICS_CONFIG_CREATE_INFO_NV};
    if (diagnostics.config) {
        diagnosticsFeatures = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DIAGNOSTICS_CONFIG_FEATURES_NV};
        diagnosticsFeatures.diagnosticsConfig = VK_TRUE;
        diagnosticsConfig.flags = diagnostics.flags;
        deviceExtensions.push_back(VK_NV_DEVICE_DIAGNOSTICS_CONFIG_EXTENSION_NAME);
        if (diagnostics.checkpoints && !checkpoints) deviceExtensions.push_back(VK_NV_DEVICE_DIAGNOSTIC_CHECKPOINTS_EXTENSION_NAME);
        deviceInfo.enabledExtensionCount = static_cast<std::uint32_t>(deviceExtensions.size());
        deviceInfo.ppEnabledExtensionNames = deviceExtensions.data();
        diagnosticsConfig.pNext = byteFeatures.pNext;
        diagnosticsFeatures.pNext = &diagnosticsConfig;
        byteFeatures.pNext = &diagnosticsFeatures;
        std::fprintf(stderr, "[gpu] APS5_NV_DIAGNOSTICS: VK_NV_device_diagnostics_config enabled (shader debug info, resource tracking, automatic checkpoints, shader error reporting)\n");
    } else if (diagnosticsRequested) {
        std::fprintf(stderr, "[gpu] APS5_NV_DIAGNOSTICS: the device does not support VK_NV_device_diagnostics_config\n");
    }
    const bool diagnosticCheckpoints = diagnostics.config && diagnostics.checkpoints;
    bdaFeatures.pNext = byteFeatures.storageBuffer8BitAccess == VK_TRUE ? &byteFeatures : byteFeatures.pNext;
    VkPhysicalDeviceRobustness2FeaturesEXT robustness2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT};
    if (hasExtension(VK_EXT_ROBUSTNESS_2_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 queried{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &robustness2};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(selected, &queried);
    }
    state->robustBufferAccess2 = robustness2.robustBufferAccess2 == VK_TRUE && enabled.robustBufferAccess == VK_TRUE;
    if (state->robustBufferAccess2 && std::getenv("APS5_NO_EXACT_ROBUST_LOADS") == nullptr) {
        VkPhysicalDeviceRobustness2PropertiesEXT robustnessLimits{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_PROPERTIES_EXT};
        VkPhysicalDeviceProperties2 queriedLimits{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &robustnessLimits};
        state->InstanceFunction<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2")(selected, &queriedLimits);
        state->exactRobustLoads = robustnessLimits.robustStorageBufferAccessSizeAlignment == 1u;
    }
    if (robustness2.nullDescriptor == VK_TRUE || state->robustBufferAccess2) {
        const bool nullDescriptor = robustness2.nullDescriptor == VK_TRUE;
        robustness2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT};
        robustness2.nullDescriptor = nullDescriptor ? VK_TRUE : VK_FALSE;
        robustness2.robustBufferAccess2 = state->robustBufferAccess2 ? VK_TRUE : VK_FALSE;
        robustness2.pNext = bdaFeatures.pNext;
        bdaFeatures.pNext = &robustness2;
        deviceExtensions.push_back(VK_EXT_ROBUSTNESS_2_EXTENSION_NAME);
        deviceInfo.enabledExtensionCount = static_cast<std::uint32_t>(deviceExtensions.size());
        deviceInfo.ppEnabledExtensionNames = deviceExtensions.data();
    }
    state->nullDescriptor = robustness2.nullDescriptor == VK_TRUE;
    if (Graphics::BindlessImagesRequested()) {
        const Graphics::BindlessFeatureSupport support{true, state->nullDescriptor, state->runtimeDescriptorArray, state->descriptorBindingPartiallyBound, state->descriptorIndexing, state->descriptorIndexing, state->sampledImageUpdateAfterBind, state->storageImageUpdateAfterBind, state->updateUnusedWhilePending, enabled.shaderSampledImageArrayDynamicIndexing == VK_TRUE, state->properties.limits.maxBoundDescriptorSets};
        Graphics::Context limits{};
        limits.limits = state->properties.limits;
        limits.descriptorIndexing = state->descriptorIndexing;
        limits.descriptorIndexingLimits = state->descriptorIndexingProperties;
        limits.runtimeDescriptorArray = state->runtimeDescriptorArray;
        limits.partiallyBound = state->descriptorBindingPartiallyBound;
        limits.variableDescriptorCount = state->descriptorBindingVariableDescriptorCount;
        limits.sampledImageUpdateAfterBind = state->sampledImageUpdateAfterBind;
        limits.storageBufferUpdateAfterBind = state->storageBufferUpdateAfterBind;
        limits.imageTableCapacity = Graphics::ImageTableCapacity(limits);
        limits.samplerTableCapacity = Graphics::SamplerTableCapacity(limits);
        auto missing = Graphics::BindlessUnsupported(support);
        if (!missing && (state->subgroup.supportedStages & VK_SHADER_STAGE_FRAGMENT_BIT) == 0) missing = "fragment subgroup operations";
        if (!missing) missing = Graphics::DescriptorHeap::Unfit(Graphics::DescriptorHeap::DeviceCapacities(limits));
        if (missing) {
            std::fprintf(stderr, "[bindless] APS5_BINDLESS_IMAGES=1 is ignored: the device lacks %s\n", missing->c_str());
            state->bindlessUnsupported = *missing;
        } else {
            descriptorIndexingFeatures.descriptorBindingSampledImageUpdateAfterBind = VK_TRUE;
            descriptorIndexingFeatures.descriptorBindingStorageImageUpdateAfterBind = VK_TRUE;
            descriptorIndexingFeatures.descriptorBindingUpdateUnusedWhilePending = VK_TRUE;
            state->bindlessImages = true;
        }
    }
    deviceInfo.pNext = &bdaFeatures;
    check(state->InstanceFunction<PFN_vkCreateDevice>("vkCreateDevice")(selected, &deviceInfo, nullptr, &state->device), "vkCreateDevice");
    if (state->bindlessImages) {
        Graphics::Context heapContext{};
        heapContext.device = state->device;
        heapContext.deviceProc = state->deviceProc;
        heapContext.limits = state->properties.limits;
        describeDescriptorIndexing(heapContext);
        const auto capacities = Graphics::DescriptorHeap::DeviceCapacities(heapContext);
        const VkShaderStageFlags graphicsStages = VK_SHADER_STAGE_ALL_GRAPHICS | (state->meshShader ? VK_SHADER_STAGE_MESH_BIT_EXT : 0u);
        if (!Graphics::DescriptorHeap::SupportsLayout(heapContext, capacities, VK_SHADER_STAGE_COMPUTE_BIT) ||
            !Graphics::DescriptorHeap::SupportsLayout(heapContext, capacities, graphicsStages)) {
            state->bindlessUnsupported = "support for the bindless descriptor set layout";
            state->bindlessImages = false;
            std::fprintf(stderr, "[bindless] APS5_BINDLESS_IMAGES=1 is ignored: the device lacks %s\n", state->bindlessUnsupported.c_str());
        }
    }
    state->shaderProfile = std::make_unique<const ShaderDeviceProfile>(buildTarget(), deviceInfo, state->properties.limits);
    if (compileOnly) {
        if (state->warm == CompileOnly::Warm::None) {
            state->bufferPool = std::make_shared<Graphics::BufferPool>(graphicsContext());
            state->descriptorCache = std::make_unique<Graphics::DescriptorCache>(graphicsContext());
            state->atomicLockTable = std::make_unique<Graphics::Buffer>(graphicsContext(), ShaderRecompiler::RuntimeAbi::AtomicLockCount * sizeof(std::uint32_t), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
            return;
        }
        state->pipelineCache = std::make_unique<Graphics::PipelineCache>(graphicsContext(), state->properties, true, state->warm == CompileOnly::Warm::DryRun, state->maintenance8);
        state->descriptorCache = std::make_unique<Graphics::DescriptorCache>(graphicsContext());
        state->CreateWorkgroupMemoryLayout();
        state->context = buildContext();
        state->contextReady = true;
        return;
    }
    if (checkpoints) state->deviceProc = Graphics::CheckpointCommandKinds(state->device, state->deviceProc);
    if (state->deferDestruction) state->contextDeviceProc = Graphics::DeferDestructionToIdle(state->device, state->deviceProc);
    if (calibratedTimestamps != nullptr) {
        const bool khr = std::strcmp(calibratedTimestamps, VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME) == 0;
        const auto domains = reinterpret_cast<PFN_vkGetPhysicalDeviceCalibrateableTimeDomainsKHR>(state->instanceProc(state->instance, khr ? "vkGetPhysicalDeviceCalibrateableTimeDomainsKHR" : "vkGetPhysicalDeviceCalibrateableTimeDomainsEXT"));
        std::uint32_t domainCount = 0;
        std::vector<VkTimeDomainKHR> available;
        if (domains != nullptr && domains(selected, &domainCount, nullptr) == VK_SUCCESS) {
            available.resize(domainCount);
            if (domains(selected, &domainCount, available.data()) != VK_SUCCESS) available.clear();
        }
#ifdef _WIN32
        const std::array hosts{VK_TIME_DOMAIN_QUERY_PERFORMANCE_COUNTER_KHR};
#else
        const std::array hosts{VK_TIME_DOMAIN_CLOCK_MONOTONIC_KHR, VK_TIME_DOMAIN_CLOCK_MONOTONIC_RAW_KHR};
#endif
        const auto host = std::ranges::find_first_of(hosts, available);
        if (std::ranges::find(available, VK_TIME_DOMAIN_DEVICE_KHR) != available.end() && host != hosts.end()) {
            state->hostTimeDomain = *host;
            state->calibratedTimestamps = khr ? state->DeviceFunction<PFN_vkGetCalibratedTimestampsKHR>("vkGetCalibratedTimestampsKHR") : state->DeviceFunction<PFN_vkGetCalibratedTimestampsKHR>("vkGetCalibratedTimestampsEXT");
        }
    }
    state->DeviceFunction<PFN_vkGetDeviceQueue>("vkGetDeviceQueue")(state->device, family, 0, &state->queue);
    state->queueFamily = family;
    state->queueTimestamps = queues.at(family).timestampValidBits != 0u;
    if (!state->queueTimestamps) APS5_LOG_OUT("Queue family %u has no timestamps, GPU times are not measured", family);
    if (plan.present && std::getenv("APS5_NO_PRESENT_QUEUE") == nullptr) {
        state->DeviceFunction<PFN_vkGetDeviceQueue>("vkGetDeviceQueue")(state->device, family, plan.presentIndex, &state->presentQueue);
        APS5_LOG_OUT("Presentation queue family=%u index=%u", family, plan.presentIndex);
    }
    if (settleQueue) {
        state->settleFamily = settleFamily;
        state->DeviceFunction<PFN_vkGetDeviceQueue>("vkGetDeviceQueue")(state->device, settleFamily, settleIndex, &state->settleQueue);
    }
    if (state->sparseFamily != VK_QUEUE_FAMILY_IGNORED) state->DeviceFunction<PFN_vkGetDeviceQueue>("vkGetDeviceQueue")(state->device, state->sparseFamily, state->sparseIndex, &state->sparseQueue);
    if (checkpoints) state->checkpointMarker = state->DeviceFunction<PFN_vkCmdSetCheckpointNV>("vkCmdSetCheckpointNV");
    if (bufferMarkers) state->CreateMarkerBuffer();
    const bool queueCheckpoints = checkpoints || diagnosticCheckpoints;
    if (deviceFault || queueCheckpoints || bufferMarkers) {
        const auto faultInfo = deviceFault ? state->DeviceFunction<PFN_vkGetDeviceFaultInfoEXT>("vkGetDeviceFaultInfoEXT") : nullptr;
        const auto checkpointData = queueCheckpoints ? state->DeviceFunction<PFN_vkGetQueueCheckpointDataNV>("vkGetQueueCheckpointDataNV") : nullptr;
        Graphics::DeviceLostHook() = [device = state->device, queue = state->queue, present = state->presentQueue, settle = state->settleQueue, sparse = state->sparseQueue, faultInfo, checkpointData, vendorDump = vendorBinary, owner = state.get(), reportResidency = checkpointsRequested]() noexcept {
            owner->hookActive.fetch_add(1, std::memory_order_acq_rel);
            try {
                if (!owner->hookRetired.load(std::memory_order_acquire)) {
                    bool stateZero = owner->markerMapping == nullptr;
                    if (owner->markerMapping != nullptr) {
                        std::uint32_t words[2];
                        std::memcpy(words, owner->markerMapping, sizeof(words));
                        stateZero = words[0] == 0 && words[1] == 0;
                        if (stateZero) {
                            std::fprintf(stderr, "[device-fault] no buffer marker reached\n");
                        } else {
                            const AgcDriver::FaultTokenRing& ring = AgcDriver::FaultTokenRing::Instance();
                            for (std::size_t i = 0; i < 2; ++i) {
                                if (words[i] == 0) {
                                    if (i == 1) std::fprintf(stderr, "[device-fault] no dispatch finished\n");
                                    continue;
                                }
                                char tokenLine[192];
                                if (const auto found = ring.Find(static_cast<AgcDriver::FaultToken>(words[i]))) {
                                    std::snprintf(tokenLine, sizeof(tokenLine), "[device-fault] last dispatch %s: token %u, batch %llu, program 0x%llx, variant 0x%llx (%.47s)", i == 0 ? "reached" : "finished", static_cast<unsigned>(found->token), static_cast<unsigned long long>(found->submitSerial), static_cast<unsigned long long>(found->programAddress), static_cast<unsigned long long>(found->variantId), found->desc);
                                } else {
                                    std::snprintf(tokenLine, sizeof(tokenLine), "[device-fault] last dispatch %s: token %u not in the ring", i == 0 ? "reached" : "finished", static_cast<unsigned>(words[i]));
                                }
                                std::fprintf(stderr, "%s\n", tokenLine);
                            }
                        }
                    }
                    if (stateZero) {
                        const std::uint32_t recorderToken = Graphics::LastCheckpointMarkerToken();
                        if (recorderToken != 0) {
                            const AgcDriver::FaultTokenRing& ring = AgcDriver::FaultTokenRing::Instance();
                            char tokenLine[192];
                            if (const auto found = ring.Find(static_cast<AgcDriver::FaultToken>(recorderToken))) {
                                std::snprintf(tokenLine, sizeof(tokenLine), "[device-fault] last dispatch %s: token %u, batch %llu, program 0x%llx, variant 0x%llx (%.47s)", "reached", static_cast<unsigned>(found->token), static_cast<unsigned long long>(found->submitSerial), static_cast<unsigned long long>(found->programAddress), static_cast<unsigned long long>(found->variantId), found->desc);
                            } else {
                                std::snprintf(tokenLine, sizeof(tokenLine), "[device-fault] last dispatch %s: token %u not in the ring", "reached", static_cast<unsigned>(recorderToken));
                            }
                            std::fprintf(stderr, "%s\n", tokenLine);
                        }
                    }
                    std::fprintf(stderr, "[device-fault] gpu %.256s vendor 0x%x device 0x%x driver %.256s commit %.12s%s\n", owner->properties.deviceName, static_cast<unsigned>(owner->properties.vendorID), static_cast<unsigned>(owner->properties.deviceID), owner->driverInfo.c_str(), APS5_TRACE_COMMIT, APS5_TRACE_DIRTY != 0 ? " dirty" : "");
                    {
                        std::uint32_t printedEnvs = 0;
                        const std::uint32_t maxEnvs = 32;
                        std::uint32_t scannedEnvs = 0;
                        const std::uint32_t maxScannedEnvs = 512;
#ifdef _WIN32
                        char** entries = _environ;
#else
                        char** entries = ::environ;
#endif
                        for (; entries != nullptr && *entries != nullptr && printedEnvs < maxEnvs && scannedEnvs < maxScannedEnvs; ++entries) {
                            ++scannedEnvs;
                            const char* entry = *entries;
                            if (std::strncmp(entry, "APS5_", 5) != 0) continue;
                            std::fprintf(stderr, "[device-fault] env %.256s\n", entry);
                            ++printedEnvs;
                        }
                    }
                    const std::uint64_t submitSerial = Graphics::LastCheckpointMarkerSerial();
                    AgcDriver::SubmitBracket bracket{};
                    if (submitSerial != 0) {
                        if (const auto found = AgcDriver::SubmissionSnapshots::DeviceSnapshots().FindBracket(submitSerial)) {
                            bracket = *found;
                        }
                    }
                    std::fprintf(stderr, "[device-fault] queue main\n");
                    if (reportResidency) {
                        const std::uint64_t shadowRefused = Graphics::StagingShadowsRefused();
                        if (shadowRefused != 0) std::fprintf(stderr, "[device-fault] staging shadow copies refused: %llu (process-wide total)\n", static_cast<unsigned long long>(shadowRefused));
                        for (const auto& line : DeviceFaultReport(device, faultInfo, queue, checkpointData, submitSerial, &AgcDriver::SubmissionSnapshots::DeviceSnapshots(), bracket, AgcDriver::FaultTokenRing::Instance(), [](std::uint64_t va) noexcept {
                            AgcDriver::DeviceFaultResidencyProbe probe{};
                            try {
                                if (const auto space = Graphics::GuestBufferMemory::TrySnapshotAddressSpace(); space.has_value() && space->second != nullptr) {
                                    for (const auto& range : *space->second) {
                                        if (range.begin <= va && va < range.end) { probe.boundNow = true; break; }
                                    }
                                }
                            } catch (...) {
                            }
                            return probe;
                        })) std::fprintf(stderr, "%s\n", line.c_str());
                    } else {
                        for (const auto& line : DeviceFaultReport(device, faultInfo, queue, checkpointData, submitSerial, &AgcDriver::SubmissionSnapshots::DeviceSnapshots(), bracket, AgcDriver::FaultTokenRing::Instance())) std::fprintf(stderr, "%s\n", line.c_str());
                    }
                    if (owner->recorder != nullptr && AgcDriver::DeviceFaultEffectiveBracket(queue, checkpointData, submitSerial, &AgcDriver::SubmissionSnapshots::DeviceSnapshots(), bracket, AgcDriver::FaultTokenRing::Instance()).submitSerial == 0) {
                        const auto& recorder = *owner->recorder;
                        for (const auto& line : AgcDriver::DeviceFaultLastWorkLines(AgcDriver::FaultTokenRing::Instance(), recorder.FaultBatchProgress(), recorder.Id())) std::fprintf(stderr, "%s\n", line.c_str());
                    }
                    const VkQueue extraQueues[] = {present, settle, sparse};
                    for (VkQueue extra : extraQueues) {
                        if (extra == VK_NULL_HANDLE || extra == queue) continue;
                        const char* role = extra == present ? "present" : extra == settle ? "settle" : "sparse";
                        std::fprintf(stderr, "[device-fault] queue %s\n", role);
                        for (const auto& line : DeviceFaultReport(VK_NULL_HANDLE, nullptr, extra, checkpointData, 0, nullptr, AgcDriver::SubmitBracket{}, AgcDriver::FaultTokenRing::Instance())) std::fprintf(stderr, "%s\n", line.c_str());
                    }
                    if (vendorDump) DumpDeviceFaultVendorBinary(device, faultInfo, DeviceFaultVendorDumpPath());
                }
            } catch (...) {
            }
            owner->hookActive.fetch_sub(1, std::memory_order_acq_rel);
        };
        Graphics::DeviceLostOwner() = state.get();
        state->deviceLostHook = true;
    }
    APS5_LOG_OUT("Vulkan device ready device=%p queue=%p family=%u", reinterpret_cast<void*>(state->device), reinterpret_cast<void*>(state->queue), family);
    VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = family;
    check(state->DeviceFunction<PFN_vkCreateCommandPool>("vkCreateCommandPool")(state->device, &poolInfo, nullptr, &state->pool), "vkCreateCommandPool");
    if (state->settleQueue != VK_NULL_HANDLE) {
        VkCommandPoolCreateInfo settlePoolInfo = poolInfo;
        settlePoolInfo.queueFamilyIndex = state->settleFamily;
        check(state->DeviceFunction<PFN_vkCreateCommandPool>("vkCreateCommandPool")(state->device, &settlePoolInfo, nullptr, &state->settlePool), "vkCreateCommandPool settle");
    }
    static const bool procTable = std::getenv("APS5_NO_PROC_TABLE") == nullptr;
    if (procTable) {
        Graphics::FillDeviceFunctions(graphicsContext(), state->deviceFunctions);
        state->functionsReady = true;
    }
    Graphics::PrepareImportWatch(graphicsContext());
    state->bufferPool = std::make_shared<Graphics::BufferPool>(graphicsContext());
    state->emptyBuffer = std::make_unique<Graphics::Buffer>(graphicsContext(), Graphics::EmptyBufferBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    std::ranges::fill(state->emptyBuffer->Bytes(), std::byte{0});
    state->oversizedBuffer = std::make_unique<Graphics::Buffer>(graphicsContext(), Graphics::EmptyBufferBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    std::ranges::fill(state->oversizedBuffer->Bytes(), std::byte{0});
    if (!compileOnly && Pm4::GdsImportable() && Graphics::HostImportFor(graphicsContext(), Pm4::GdsAddress(), Pm4::GdsAllocationBytes, Graphics::ImportRequester::Map) == nullptr) Pm4::RejectGdsImport();
    if (!state->imageInt64Atomics || !state->bufferInt64Atomics || state->storageImageWithoutFormat) {
        state->atomicLockTable = std::make_unique<Graphics::Buffer>(graphicsContext(), ShaderRecompiler::RuntimeAbi::AtomicLockCount * sizeof(std::uint32_t), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
        const auto words = state->atomicLockTable->Bytes();
        std::memset(words.data(), 0, words.size());
    }
    if (graphicsContext().bufferDeviceAddress) {
        state->shaderSampleCounter = std::make_unique<Graphics::Buffer>(graphicsContext(), sizeof(std::uint64_t), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        const auto words = state->shaderSampleCounter->Bytes();
        std::memset(words.data(), 0, words.size());
    }
    static const bool headlessPipelineCache = std::getenv("APS5_HEADLESS_PIPELINE_CACHE") != nullptr;
    state->pipelineCache = std::make_unique<Graphics::PipelineCache>(graphicsContext(), state->properties, state->persistPipelines && (window != nullptr || compileOnly || headlessPipelineCache), !state->persistPipelines, state->maintenance8);
    static std::once_flag bootFeatures;
    std::call_once(bootFeatures, [] {
        try {
#ifdef _WIN32
            const auto environment = BootFeatureEnvironment();
            const auto redactions = SystemHostSources().redactions();
#elif defined(__linux__)
            std::vector<std::string> redactions;
            const auto environment = BootFeatureEnvironment(&redactions);
#else
            if (!bootFeatureCapture.failure.empty()) throw std::runtime_error(bootFeatureCapture.failure);
            const auto& environment = bootFeatureCapture.environment;
            const auto& redactions = bootFeatureCapture.redactions;
#endif
            const bool cached = !ShaderRecompiler::ShaderCacheDirectory().empty();
            const auto manifest = FormatBootFeatureManifest(environment, BootFeatureSwitches, redactions,
                    {APS5_TRACE_COMMIT, APS5_TRACE_DIRTY, ShaderRecompiler::ShaderDiskCache::Generated::SourceVersion,
                     cached ? std::optional(ShaderRecompiler::ShaderDiskCache::SourceVersion()) : std::nullopt});
            std::fwrite(manifest.data(), 1, manifest.size(), stderr);
        } catch (const std::exception& error) {
            std::fprintf(stderr, "[features] manifest failed: %s\n", error.what());
        } catch (...) {
            std::fprintf(stderr, "[features] manifest failed: unknown error\n");
        }
    });
    if (!compileOnly && state->presentQueue != VK_NULL_HANDLE) {
        std::unique_lock gpuLock(GuestMemory::GpuMutex(), std::defer_lock);
        if (!GuestMemory::GpuMutex().HeldByThisThread()) gpuLock.lock();
        auto presentContext = graphicsContext();
        presentContext.queue = state->presentQueue;
        Graphics::TextureDetiler::SubmitStartupMove(presentContext);
    }
    state->detiler = std::make_unique<Graphics::TextureDetiler>(graphicsContext());
    state->textureCache = std::make_unique<Graphics::TextureCache>(graphicsContext());
    state->colorTransfer = std::make_unique<Graphics::GpuColorTransfer>(graphicsContext());
    state->descriptorCache = std::make_unique<Graphics::DescriptorCache>(graphicsContext());
    state->vertexInputs = std::make_unique<Graphics::VertexInputCache>(graphicsContext());
    state->samplerCache = std::make_unique<Graphics::SamplerCache>();
    state->CreateWorkgroupMemoryLayout();
    if (!state->shaderProfile->NullDescriptors()) {
        std::unique_lock gpuLock(GuestMemory::GpuMutex(), std::defer_lock);
        if (!GuestMemory::GpuMutex().HeldByThisThread()) gpuLock.lock();
        state->placeholderImages = std::make_unique<Graphics::PlaceholderImages>(graphicsContext());
    }
    state->recorder = std::make_unique<Graphics::Recorder>(graphicsContext(), state->timelineSemaphores);
    state->recorder->Activate();
    MemoryTypes::Install();
    if (state->bindlessImages) {
        const auto context = graphicsContext();
        const auto capacities = Graphics::DescriptorHeap::DeviceCapacities(context);
        const auto& limits = state->descriptorIndexingProperties;
        std::fprintf(stderr, "[bindless] heap: %u sampled images, %u storage images, %u samplers (update-after-bind limits per stage: %u sampled, %u storage, %u samplers, %u resources; per set: %u sampled, %u storage, %u samplers; maxSamplerAllocationCount %u)\n", capacities.sampledImages, capacities.storageImages, capacities.samplers, limits.maxPerStageDescriptorUpdateAfterBindSampledImages, limits.maxPerStageDescriptorUpdateAfterBindStorageImages, limits.maxPerStageDescriptorUpdateAfterBindSamplers, limits.maxPerStageUpdateAfterBindResources, limits.maxDescriptorSetUpdateAfterBindSampledImages, limits.maxDescriptorSetUpdateAfterBindStorageImages, limits.maxDescriptorSetUpdateAfterBindSamplers, state->properties.limits.maxSamplerAllocationCount);
        state->bindlessTable = std::make_unique<Graphics::BindlessTable>(context, capacities, Graphics::DeviceImageKeys::InitialBuckets, Graphics::DeviceImageKeys::MaxBuckets, Graphics::BindlessRingRecords());
        std::fprintf(stderr, "[bindless] miss ring: %u records per batch, reported-miss set %u slots (each missing key reported once per clear)\n", state->bindlessTable->RingCapacity(), state->bindlessTable->SeenSlots());
    }
    state->context = buildContext();
    state->contextReady = true;
    if (window != nullptr) {
        require(window->getDrawableSize != nullptr, "missing window drawable size query");
        std::uint32_t drawableWidth = 0;
        std::uint32_t drawableHeight = 0;
        window->getDrawableSize(window->context, &drawableWidth, &drawableHeight);
        require(drawableWidth != 0 && drawableHeight != 0, "window has a zero drawable size at creation");
        VkSurfaceCapabilitiesKHR surface{};
        check(state->InstanceFunction<PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR>("vkGetPhysicalDeviceSurfaceCapabilitiesKHR")(selected, state->surface, &surface), "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
        state->extent = {drawableWidth, drawableHeight};
        APS5_LOG_OUT("Surface capabilities drawable=%ux%u min=%ux%u max=%ux%u minImages=%u maxImages=%u usage=0x%x", drawableWidth, drawableHeight, surface.minImageExtent.width, surface.minImageExtent.height, surface.maxImageExtent.width, surface.maxImageExtent.height, surface.minImageCount, surface.maxImageCount, surface.supportedUsageFlags);
        if (surface.currentExtent.width != std::numeric_limits<std::uint32_t>::max() && surface.currentExtent.width != 0 && surface.currentExtent.height != 0) {
            drawableWidth = surface.currentExtent.width;
            drawableHeight = surface.currentExtent.height;
            state->extent = {drawableWidth, drawableHeight};
        }
        require(drawableWidth >= surface.minImageExtent.width && drawableWidth <= surface.maxImageExtent.width && drawableHeight >= surface.minImageExtent.height && drawableHeight <= surface.maxImageExtent.height, "unsupported output extent");
        require((surface.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) != 0, "surface does not support transfer destination images");
        require((surface.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) != 0, "opaque composition is unavailable");
        require((surface.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) != 0, "identity surface transform is unavailable");
        refreshSurfaceFormats();
        SetPresentingHdr10(false);
        require(std::any_of(state->surfaceFormats.begin(), state->surfaceFormats.end(), [](const auto& format) { return format.format == VK_FORMAT_B8G8R8A8_UNORM && format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR; }), "BGRA8 sRGB-nonlinear surface format is unavailable");
        std::uint32_t presentModeCount = 0;
        auto getPresentModes = state->InstanceFunction<PFN_vkGetPhysicalDeviceSurfacePresentModesKHR>("vkGetPhysicalDeviceSurfacePresentModesKHR");
        check(getPresentModes(selected, state->surface, &presentModeCount, nullptr), "vkGetPhysicalDeviceSurfacePresentModesKHR");
        std::vector<VkPresentModeKHR> presentModes(presentModeCount);
        check(getPresentModes(selected, state->surface, &presentModeCount, presentModes.data()), "vkGetPhysicalDeviceSurfacePresentModesKHR");
        presentModes.resize(presentModeCount);
        state->presentMode = SelectPresentMode(std::getenv("ANYPS5_PRESENT_MODE"), presentModes);
        require((surface.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) != 0, "surface does not support color attachment images");
        VkSwapchainCreateInfoKHR swapchain{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
        swapchain.surface = state->surface;
        swapchain.minImageCount = AgcDriver::SwapchainImageCount(surface);
        swapchain.imageFormat = state->surfaceFormat;
        swapchain.imageColorSpace = state->surfaceColorSpace;
        swapchain.imageExtent = state->extent;
        swapchain.imageArrayLayers = 1;
        swapchain.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        swapchain.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        swapchain.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
        swapchain.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        swapchain.presentMode = state->presentMode;
        swapchain.clipped = VK_FALSE;
        check(state->DeviceFunction<PFN_vkCreateSwapchainKHR>("vkCreateSwapchainKHR")(state->device, &swapchain, nullptr, &state->swapchain), "vkCreateSwapchainKHR");
        std::uint32_t imageCount = 0;
        auto getImages = state->DeviceFunction<PFN_vkGetSwapchainImagesKHR>("vkGetSwapchainImagesKHR");
        check(getImages(state->device, state->swapchain, &imageCount, nullptr), "vkGetSwapchainImagesKHR");
        state->images.resize(imageCount);
        check(getImages(state->device, state->swapchain, &imageCount, state->images.data()), "vkGetSwapchainImagesKHR");
        APS5_LOG_OUT("Swapchain created swapchain=%p extent=%ux%u images=%u", reinterpret_cast<void*>(state->swapchain), state->extent.width, state->extent.height, imageCount);
        VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        const auto createFence = state->DeviceFunction<PFN_vkCreateFence>("vkCreateFence");
        check(createFence(state->device, &fence, nullptr, &state->acquireFence), "vkCreateFence");
        state->images.resize(imageCount);
        state->rendered.resize(imageCount, VK_NULL_HANDLE);
        VkCommandBufferAllocateInfo allocation{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocation.commandPool = state->pool;
        allocation.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocation.commandBufferCount = 1;
        state->presentSlots.resize(FlipInFlight() + 1);
        for (auto& slot : state->presentSlots) {
            check(createFence(state->device, &fence, nullptr, &slot.fence), "vkCreateFence present");
            check(state->DeviceFunction<PFN_vkAllocateCommandBuffers>("vkAllocateCommandBuffers")(state->device, &allocation, &slot.commands), "vkAllocateCommandBuffers");
        }
        state->scaler = std::make_unique<PresentationScaler>(graphicsContext(), VK_FORMAT_B8G8R8A8_UNORM, state->surfaceFormat);
        state->presentation = std::make_unique<PresentationPass>(graphicsContext(), state->presentSlots.size());
        if (PresentationStretches_nid_postfix()) std::fprintf(stderr, "[present] ANYPS5_ASPECT=stretch: the display buffer fills the window, without keeping its aspect ratio\n");
        const auto upscale = SelectUpscaleMode(std::getenv("ANYPS5_UPSCALE"), std::getenv("ANYPS5_FSR_SHARPNESS"));
        if (upscale.fsr) {
            state->upscaler = std::make_unique<PresentationUpscaler>(graphicsContext(), state->presentSlots.size(), upscale.sharpness);
            std::fprintf(stderr, "[present] ANYPS5_UPSCALE=fsr: FSR 1 EASU and RCAS when the window is larger than the display buffer, the normal scaler otherwise; RCAS sharpness %.2f\n", static_cast<double>(upscale.sharpness));
        }
    }
    const auto probeCacheDirectory = StartupProbeCacheDirectory();
    const auto probeSwitchKey = probeCacheDirectory.empty() ? std::vector<std::byte>{} : ShaderRecompiler::ShaderDiskCache::SwitchKey([](const char* name) -> const char* { return std::getenv(name); });
    static_assert(VK_UUID_SIZE == 16u);
    StartupProbeDeviceKey probeDevice;
    if (!probeCacheDirectory.empty()) {
        probeDevice.vendorId = state->properties.vendorID;
        probeDevice.deviceId = state->properties.deviceID;
        probeDevice.driverVersion = state->properties.driverVersion;
        probeDevice.driverId = static_cast<std::uint32_t>(state->driverId);
        probeDevice.subgroupSize = state->subgroup.subgroupSize;
        probeDevice.subgroupControlBarriers = state->subgroupControlBarriers;
        probeDevice.sourceVersion = ShaderRecompiler::ShaderDiskCache::SourceVersion();
        probeDevice.probeSourceVersion = StartupProbeSourceVersion();
        std::copy_n(state->properties.pipelineCacheUUID, probeDevice.pipelineCacheUuid.size(), probeDevice.pipelineCacheUuid.begin());
        probeDevice.deviceName = state->properties.deviceName;
        probeDevice.driverInfo = state->driverInfo;
        probeDevice.switchKey = probeSwitchKey;
    }
    const auto targetKeyWords = [&](const ShaderRecompiler::SpirvTarget& target) {
        std::vector<std::uint64_t> words;
        if (probeCacheDirectory.empty()) return words;
        ShaderRecompiler::RecompileRequest request{
            {ShaderRecompiler::ShaderStage::Compute, 0u, {}, 0u, {}},
            {target.subgroupSize, 0u, {}, std::nullopt, std::nullopt, std::nullopt, {}},
            target,
            {}
        };
        request.gcnGuestShaders = false;
        ShaderRecompiler::RecompileCacheKey::Build(request, words);
        return words;
    };
    const auto formatPair = [](std::uint32_t a, std::uint32_t b) {
        return std::to_string(a) + " " + std::to_string(b);
    };
    const auto parseU32s = [](std::string_view text, std::span<std::uint32_t> values) {
        std::istringstream stream{std::string(text)};
        for (auto& value : values) {
            if (!(stream >> value)) return false;
        }
        char trailing = '\0';
        return !(stream >> trailing);
    };
    if (state->float32FlushToZeroCandidate) {
        const auto probeStart = std::chrono::steady_clock::now();
        const auto target = Target();
        auto extra = targetKeyWords(target);
        if (!probeCacheDirectory.empty()) extra.push_back(state->float32FlushComputeOnly ? 1u : 0u);
        const auto key = probeCacheDirectory.empty() ? 0u : HashStartupProbeKey(probeDevice, "f32-flush", extra);
        bool cached = false;
        const auto probe = CachedStartupProbe(
            probeCacheDirectory, "f32-flush", key, cached,
            [&] {
                state->probingFloatControls = true;
                const auto result = ProbeFloat32FlushToZero(*this, target);
                state->probingFloatControls = false;
                return result;
            },
            [&](const FloatFlushProbeResult& result) -> std::optional<std::string> { return formatPair(result.mismatches, result.compared); },
            [&](std::string_view text) -> std::optional<FloatFlushProbeResult> {
                std::array<std::uint32_t, 2> values{};
                if (!parseU32s(text, values)) return std::nullopt;
                return FloatFlushProbeResult{values[0], values[1]};
            });
        state->float32FlushToZero = probe.mismatches == 0u;
        const auto timing = cached ? std::string("cached") : std::to_string(static_cast<std::uint64_t>(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - probeStart).count() + 0.5)) + " ms";
        std::fprintf(stderr, "[float-controls] f32 denormal flush: %s (%u of %u probe results differ from the emulated flush, %s)\n", state->float32FlushToZero ? "hardware" : "emulated", probe.mismatches, probe.compared, timing.c_str());
    }
    if (state->float32DenormPreserve) {
        const auto probeStart = std::chrono::steady_clock::now();
        const auto target = Target();
        const auto extra = targetKeyWords(target);
        const auto key = probeCacheDirectory.empty() ? 0u : HashStartupProbeKey(probeDevice, "f32-preserve", extra);
        bool cached = false;
        const auto probe = CachedStartupProbe(
            probeCacheDirectory, "f32-preserve", key, cached,
            [&] {
                state->probingFloatControls = true;
                const auto result = ProbeFloat32DenormPreserve(*this, target);
                state->probingFloatControls = false;
                return result;
            },
            [&](const FloatFlushProbeResult& result) -> std::optional<std::string> { return formatPair(result.mismatches, result.compared); },
            [&](std::string_view text) -> std::optional<FloatFlushProbeResult> {
                std::array<std::uint32_t, 2> values{};
                if (!parseU32s(text, values)) return std::nullopt;
                return FloatFlushProbeResult{values[0], values[1]};
            });
        state->float32DenormPreserve = probe.mismatches == 0u;
        const auto timing = cached ? std::string("cached") : std::to_string(static_cast<std::uint64_t>(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - probeStart).count() + 0.5)) + " ms";
        std::fprintf(stderr, "[float-controls] f32 denormal preserve: %s (%u of %u probe results on normal values differ from the default mode by more than the Vulkan precision bounds, %s)\n", state->float32DenormPreserve ? "requested" : "not requested", probe.mismatches, probe.compared, timing.c_str());
    }
    if (std::getenv("APS5_NO_NATIVE_F16_NANS") == nullptr) {
        const auto probeStart = std::chrono::steady_clock::now();
        const auto target = Target();
        const auto extra = targetKeyWords(target);
        const auto key = probeCacheDirectory.empty() ? 0u : HashStartupProbeKey(probeDevice, "f16-conv", extra);
        bool cached = false;
        const auto probe = CachedStartupProbe(
            probeCacheDirectory, "f16-conv", key, cached,
            [&] {
                state->probingFloatControls = true;
                const auto result = ProbeFloat16Conversions(*this, target);
                state->probingFloatControls = false;
                return result;
            },
            [](const Float16ConversionProbeResult& result) -> std::optional<std::string> {
                const auto encode = [](const Float16ConversionProbeDirection& direction) {
                    const auto first = direction.first.value_or(Float16ConversionMismatch{});
                    return std::to_string(direction.probed ? 1u : 0u) + " " + std::to_string(direction.mismatches) + " " + std::to_string(direction.compared) + " " + std::to_string(direction.first.has_value() ? 1u : 0u) + " " + std::to_string(first.input) + " " + std::to_string(first.emulated) + " " + std::to_string(first.native);
                };
                return encode(result.widen) + " " + encode(result.narrow);
            },
            [&](std::string_view text) -> std::optional<Float16ConversionProbeResult> {
                std::array<std::uint32_t, 14> values{};
                if (!parseU32s(text, values)) return std::nullopt;
                if (values[0] > 1u || values[3] > 1u || values[7] > 1u || values[10] > 1u) return std::nullopt;
                Float16ConversionProbeResult result;
                const auto decode = [&](std::size_t offset) {
                    Float16ConversionProbeDirection direction;
                    direction.probed = values[offset] != 0u;
                    direction.mismatches = values[offset + 1u];
                    direction.compared = values[offset + 2u];
                    if (values[offset + 3u] != 0u) direction.first = Float16ConversionMismatch{values[offset + 4u], values[offset + 5u], values[offset + 6u]};
                    return direction;
                };
                result.widen = decode(0u);
                result.narrow = decode(7u);
                return result;
            });
        state->float16WidenNans = probe.widen.probed && probe.widen.mismatches == 0u;
        state->float16NarrowNans = probe.narrow.probed && probe.narrow.mismatches == 0u;
        const auto describe = [](const Float16ConversionProbeDirection& direction, bool native) {
            if (!direction.probed) return std::string("emulated (no native conversion)");
            std::string text = std::string(native ? "native" : "emulated") + " (" + std::to_string(direction.mismatches) + " of " + std::to_string(direction.compared) + " probe results differ";
            if (direction.first) {
                char first[96];
                std::snprintf(first, sizeof(first), ", first 0x%08x: 0x%08x emulated, 0x%08x native", direction.first->input, direction.first->emulated, direction.first->native);
                text += first;
            }
            return text + ")";
        };
        const auto timing = cached ? std::string("cached") : std::to_string(static_cast<std::uint64_t>(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - probeStart).count() + 0.5)) + " ms";
        std::fprintf(stderr, "[float-controls] f16 to f32 NaN results: %s; f32 to f16 NaN results: %s (%s)\n", describe(probe.widen, state->float16WidenNans).c_str(), describe(probe.narrow, state->float16NarrowNans).c_str(), timing.c_str());
    }
    if (state->float16FusedFmaCandidate) {
        const auto probeStart = std::chrono::steady_clock::now();
        const auto target = Target();
        const auto extra = targetKeyWords(target);
        const auto key = probeCacheDirectory.empty() ? 0u : HashStartupProbeKey(probeDevice, "f16-fma", extra);
        bool cached = false;
        const auto probe = CachedStartupProbe(
            probeCacheDirectory, "f16-fma", key, cached,
            [&] {
                state->probingFloatControls = true;
                const auto result = ProbeFloat16FusedFma(*this, target);
                state->probingFloatControls = false;
                return result;
            },
            [&](const Float16FmaProbeResult& result) -> std::optional<std::string> { return formatPair(result.mismatches, result.compared); },
            [&](std::string_view text) -> std::optional<Float16FmaProbeResult> {
                std::array<std::uint32_t, 2> values{};
                if (!parseU32s(text, values)) return std::nullopt;
                return Float16FmaProbeResult{values[0], values[1]};
            });
        state->float16FusedFma = probe.compared != 0u && probe.mismatches == 0u;
        const auto timing = cached ? std::string("cached") : std::to_string(static_cast<std::uint64_t>(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - probeStart).count() + 0.5)) + " ms";
        std::fprintf(stderr, "[float-controls] f16 fma: %s (%u of %u probe results differ from the fused result, %s)\n", state->float16FusedFma ? "native" : "emulated", probe.mismatches, probe.compared, timing.c_str());
    }
    if (state->float16HostNanCandidate) {
        const auto probeStart = std::chrono::steady_clock::now();
        const auto target = Target();
        const auto extra = targetKeyWords(target);
        const auto key = probeCacheDirectory.empty() ? 0u : HashStartupProbeKey(probeDevice, "f16-nan", extra);
        bool cached = false;
        const auto probe = CachedStartupProbe(
            probeCacheDirectory, "f16-nan", key, cached,
            [&] {
                state->probingFloatControls = true;
                const auto result = ProbeFloat16HostNans(*this, target);
                state->probingFloatControls = false;
                return result;
            },
            [&](const Float16NanProbeResult& result) -> std::optional<std::string> { return formatPair(result.mismatches, result.compared); },
            [&](std::string_view text) -> std::optional<Float16NanProbeResult> {
                std::array<std::uint32_t, 2> values{};
                if (!parseU32s(text, values)) return std::nullopt;
                return Float16NanProbeResult{values[0], values[1]};
            });
        state->float16HostNans = probe.mismatches == 0u;
        const auto timing = cached ? std::string("cached") : std::to_string(static_cast<std::uint64_t>(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - probeStart).count() + 0.5)) + " ms";
        std::fprintf(stderr, "[float-controls] f16 NaN results with IEEE_MODE clear: %s (%u of %u probe results differ from the selected NaN, %s)\n", state->float16HostNans ? "host" : "selected", probe.mismatches, probe.compared, timing.c_str());
    }
    if (state->fragmentBarycentricBuiltins) {
        const auto probeStart = std::chrono::steady_clock::now();
        const auto runBarycentric = [&](std::string_view name, bool readFragCoord, bool& cached) {
            const std::array<std::uint64_t, 3> extra{readFragCoord ? 1u : 0u, state->fragmentShaderBarycentric ? 1u : 0u, state->fragmentBarycentricBuiltins ? 1u : 0u};
            const auto key = probeCacheDirectory.empty() ? 0u : HashStartupProbeKey(probeDevice, name, extra);
            return CachedStartupProbe(
                probeCacheDirectory, name, key, cached,
                [&] { return ProbeFragmentBarycentricBuiltins(graphicsContext(), readFragCoord); },
                [](const FragmentBarycentricProbeResult& result) -> std::optional<std::string> {
                    return std::to_string(result.perspective.mismatches) + " " + std::to_string(result.perspective.compared) + " " + std::to_string(result.linear.mismatches) + " " + std::to_string(result.linear.compared);
                },
                [&](std::string_view text) -> std::optional<FragmentBarycentricProbeResult> {
                    std::array<std::uint32_t, 4> values{};
                    if (!parseU32s(text, values)) return std::nullopt;
                    return FragmentBarycentricProbeResult{{values[0], values[1]}, {values[2], values[3]}};
                });
        };
        bool plainCached = false;
        const auto plain = runBarycentric("barycentric-plain", false, plainCached);
        bool cached = plainCached;
        std::string verdict = "native";
        if (!plain.Correct()) {
            bool guardedCached = false;
            const auto guarded = runBarycentric("barycentric-guarded", true, guardedCached);
            cached = cached && guardedCached;
            state->barycentricBuiltinsReadFragCoord = guarded.Correct();
            state->barycentricBuiltinsWrong = !guarded.Correct();
            verdict = (state->barycentricBuiltinsWrong ? "emulated, " : "native beside gl_FragCoord, ") + std::to_string(guarded.perspective.mismatches + guarded.linear.mismatches) + " of " + std::to_string(guarded.perspective.compared + guarded.linear.compared) + " probe results differ beside it";
        }
        const auto timing = cached ? std::string("cached") : std::to_string(static_cast<std::uint64_t>(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - probeStart).count() + 0.5)) + " ms";
        std::fprintf(stderr, "[barycentrics] fragment barycentric built-ins: %s (alone, %u of %u perspective and %u of %u linear probe results differ, %s)\n", verdict.c_str(), plain.perspective.mismatches, plain.perspective.compared, plain.linear.mismatches, plain.linear.compared, timing.c_str());
    }
    if (state->imageViewMinLod && state->shaderResourceMinLod && std::getenv("APS5_NO_IMAGE_VIEW_MIN_LOD_PROBE") == nullptr) {
        const auto probeStart = std::chrono::steady_clock::now();
        const auto target = Target();
        const auto extra = targetKeyWords(target);
        const auto key = probeCacheDirectory.empty() ? 0u : HashStartupProbeKey(probeDevice, "image-min-lod", extra);
        bool cached = false;
        std::string failure;
        const auto probe = CachedStartupProbe(
            probeCacheDirectory, "image-min-lod", key, cached,
            [&] {
                state->probingFloatControls = true;
                ImageViewMinLodProbeResult result;
                try {
                    result = ProbeImageViewMinLod(*this, target);
                } catch (const std::exception& error) {
                    failure = error.what();
                }
                state->probingFloatControls = false;
                Graphics::ClearCachedTextures(state->device);
                return result;
            },
            [&](const ImageViewMinLodProbeResult& result) -> std::optional<std::string> {
                if (!failure.empty()) return std::nullopt;
                return std::to_string(result.mismatches) + " " + std::to_string(result.compared) + " " + std::to_string(result.controlMismatches) + " " + std::to_string(result.controlCompared);
            },
            [&](std::string_view text) -> std::optional<ImageViewMinLodProbeResult> {
                std::array<std::uint32_t, 4> values{};
                if (!parseU32s(text, values)) return std::nullopt;
                return ImageViewMinLodProbeResult{values[0], values[1], values[2], values[3]};
            });
        const bool conclusive = failure.empty() && probe.controlCompared != 0u && probe.controlMismatches == 0u;
        const bool shaderLane = conclusive && probe.mismatches != 0u;
        if (shaderLane) {
            state->imageViewMinLod = false;
            state->shaderImageMinLod = true;
            state->textureCache.reset();
            state->textureCache = std::make_unique<Graphics::TextureCache>(buildContext());
            state->context = buildContext();
        }
        const auto timing = cached ? std::string("cached") : std::to_string(static_cast<std::uint64_t>(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - probeStart).count() + 0.5)) + " ms";
        if (!conclusive) std::fprintf(stderr, "[image-lod] T# MIN_LOD in the image view, the probe is inconclusive: %s (%s)\n", failure.empty() ? "its control without a clamp differs from the Vulkan levels" : failure.c_str(), timing.c_str());
        else std::fprintf(stderr, "[image-lod] T# MIN_LOD in the %s (%u of %u image_sample_d_cl probe results through the image view clamp differ from the Vulkan levels, %s)\n", shaderLane ? "shader" : "image view", probe.mismatches, probe.compared, timing.c_str());
    }
    if (std::getenv("APS5_NO_LANE_OPERATION_PROBE") == nullptr) {
        if (state->subgroup.subgroupSize < 32u) {
            std::fprintf(stderr, "[lane-operations] not checked: subgroups of %u lanes do not hold half a wave64\n", state->subgroup.subgroupSize);
        } else {
            const auto probeStart = std::chrono::steady_clock::now();
            const auto wave32 = ComputeTarget(32u);
            const auto wave64 = ComputeTarget(64u);
            auto extra = targetKeyWords(wave32);
            const auto extra64 = targetKeyWords(wave64);
            extra.insert(extra.end(), extra64.begin(), extra64.end());
            const auto key = probeCacheDirectory.empty() ? 0u : HashStartupProbeKey(probeDevice, "lane-ops", extra);
            bool cached = false;
            const auto description = CachedStartupProbe(
                probeCacheDirectory, "lane-ops", key, cached,
                [&] {
                    state->probingFloatControls = true;
                    const auto probe = ProbeLaneOperations(*this, wave32, wave64);
                    state->probingFloatControls = false;
                    return std::pair<std::string, bool>{DescribeLaneOperations(probe), !probe.incomplete};
                },
                [](const std::pair<std::string, bool>& result) -> std::optional<std::string> {
                    if (!result.second || result.first.empty()) return std::nullopt;
                    return result.first;
                },
                [](std::string_view text) -> std::optional<std::pair<std::string, bool>> {
                    if (text.empty()) return std::nullopt;
                    return std::pair<std::string, bool>{std::string(text), true};
                });
            const auto timing = cached ? std::string("cached") : std::to_string(static_cast<std::uint64_t>(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - probeStart).count() + 0.5)) + " ms";
            std::fprintf(stderr, "[lane-operations] %s (%s)\n", description.first.c_str(), timing.c_str());
        }
    }
    if (state->bindlessTable) {
        auto options = Graphics::TextureService::OptionsFromEnvironment(Graphics::SampledTextureCacheBudget(state->context) / 2u);
        const bool liveBudget = std::getenv("APS5_BINDLESS_BUDGET_MIB") == nullptr;
        if (liveBudget) {
            options.budgetSource = [context = &state->context] { return Graphics::SampledTextureCacheBudget(*context) / 2u; };
            options.deviceRoomSource = [context = &state->context] {
                Graphics::TextureService::DeviceRoom room;
                if (context->memoryProperties2 == nullptr || context->physical == VK_NULL_HANDLE) return room;
                const auto heap = Graphics::LargestDeviceLocalHeap(context->BudgetMemory());
                if (!heap) return room;
                auto reported = Graphics::ReadMemoryBudget(context->memoryProperties2, context->physical, context->memory, 0u);
                if (reported.heapBudget[*heap] == 0u) return room;
                Graphics::CapDeviceLocalBudget(context->memory, reported, Graphics::DeviceLocalBudgetCapBytes());
                const auto owned = Graphics::UsageWithoutHostImports(context->memory, reported, Graphics::HostImportLiveBytes(), context->hostImportsInHeapUsage);
                room.budget = owned.heapBudget[*heap];
                room.free = owned.heapBudget[*heap] - std::min(owned.heapBudget[*heap], owned.heapUsage[*heap]);
                return room;
            };
        }
        state->textureService = std::make_unique<Graphics::TextureService>(*state->bindlessTable, std::make_shared<Graphics::DriverBindlessResolver>(state->context), std::make_shared<Graphics::GuestBindlessMemory>(), options);
        state->context.textureService = state->textureService.get();
        const auto budget = liveBudget ? Graphics::SampledTextureCacheBudget(state->context) / 2u : options.budgetBytes;
        const auto room = options.deviceRoomSource ? options.deviceRoomSource() : Graphics::TextureService::DeviceRoom{};
        std::fprintf(stderr, "[bindless] texture service: %s, budget %llu MiB%s, device memory %llu of %llu MiB free, idle after %llu submits, commit chunk %u\n", options.lazy ? "lazy (entries resolved from misses only)" : "exact (tables primed before use)", static_cast<unsigned long long>(budget >> 20u), liveBudget ? " (half the sampled texture budget, read at each present: the limit while free device memory is low and without a memory budget report, and the floor of the drop after a failed allocation)" : " (APS5_BINDLESS_BUDGET_MIB)", static_cast<unsigned long long>(room.free >> 20u), static_cast<unsigned long long>(room.budget >> 20u), static_cast<unsigned long long>(options.idleSubmits), options.commitChunk);
    }
    state->journalReplayPending.store(!compileOnly && state->persistPipelines, std::memory_order_release);
    if (window != nullptr) startJournalReplay();
    if (plan.headset) {
        OpenXr::SessionVulkan headset;
        headset.instance = state->instance;
        headset.physicalDevice = selected;
        headset.device = state->device;
        headset.queueFamily = family;
        headset.queueIndex = plan.headsetIndex;
        headset.instanceProc = state->instanceProc;
        if (!OpenXr::StartSession(headset)) OpenXr::Disable("the session did not start");
    }
}

void VulkanDevice::startJournalReplay() {
    if (!state->journalReplayPending.exchange(false, std::memory_order_acq_rel)) return;
    state->journalReplay = Graphics::StartPipelineJournalReplay(graphicsContext(), Graphics::PipelineJournalDeviceFingerprint(state->properties), {[this](const ShaderRecompiler::RecompileResult& shader, bool pushConstants, std::stop_token stop) { return ReplayComputePipeline(shader, pushConstants, stop); }});
}

VulkanDevice::~VulkanDevice() = default;

VkPipelineCreateFlags VulkanDevice::computePipelineFlags() const {
    return (graphicsContext().pipelineExecutableInfo ? VK_PIPELINE_CREATE_CAPTURE_STATISTICS_BIT_KHR : 0) | VK_PIPELINE_CREATE_DISPATCH_BASE_BIT;
}

std::uint32_t VulkanDevice::computeSubgroupSize(const ShaderRecompiler::RecompileResult& shader) const {
    return state->computeWave32 && (shader.hostSubgroupSize == 32u || shader.hostSubgroupSize > state->maxComputeSubgroupSize) ? std::min(shader.hostSubgroupSize, state->maxComputeSubgroupSize) : 0u;
}

VkPipelineShaderStageCreateFlags VulkanDevice::computeStageFlags(const ShaderRecompiler::RecompileResult& shader) const {
    if (!shader.fullSubgroups) return 0;
    require(state->computeFullSubgroups, "a spanned wave64 program needs full compute subgroups");
    if (shader.hostSubgroupSize == 0u) return VK_PIPELINE_SHADER_STAGE_CREATE_REQUIRE_FULL_SUBGROUPS_BIT | VK_PIPELINE_SHADER_STAGE_CREATE_ALLOW_VARYING_SUBGROUP_SIZE_BIT;
    require(computeSubgroupSize(shader) == 32u, "a spanned wave64 program needs full 32-lane compute subgroups");
    return VK_PIPELINE_SHADER_STAGE_CREATE_REQUIRE_FULL_SUBGROUPS_BIT;
}

bool VulkanDevice::ComputeFullSubgroups() const {
    return state->computeFullSubgroups;
}

void VulkanDevice::WaitForPipelineJournalReplay() {
    startJournalReplay();
    if (state->journalReplay != nullptr) state->journalReplay->Wait();
}

void VulkanDevice::SavePipelineCache() {
    if (state->pipelineCache) state->pipelineCache->SaveNow();
}

bool VulkanDevice::ProbesPipelineCompiles() const {
    return state->probeCompiles;
}

VulkanDevice::PipelineWarmTotals VulkanDevice::WarmPipelineJournal() {
    require(state->compileOnly && state->warm != CompileOnly::Warm::None, "a pipeline warm needs a compile-only warm device");
    std::shared_ptr<Graphics::PipelineJournalReplay> replay;
    {
        std::lock_guard lock(state->warmMutex);
        require(!state->warmStarted, "a device warms the journal once");
        state->warmStarted = true;
        if (!state->warmStop.stop_requested()) {
            Graphics::PipelineJournalHooks hooks{[this](const ShaderRecompiler::RecompileResult& shader, bool pushConstants, std::stop_token stop) { return warmComputePipeline(shader, pushConstants, stop); }, true};
            state->journalReplay = Graphics::StartPipelineJournalReplay(graphicsContext(), Graphics::PipelineJournalDeviceFingerprint(state->properties), std::move(hooks));
        }
        replay = state->journalReplay;
    }
    if (replay != nullptr) replay->Wait();
    const auto& counters = state->warmCounters;
    return {counters.needed.load(), counters.created.load(), counters.resident.load(), counters.wouldCompile.load(),
        counters.unprobed.load(), counters.skipped.load(), counters.refused.load(), counters.cancelled.load(), counters.failed.load(), counters.longestMilliseconds.load()};
}

void VulkanDevice::CancelPipelineWarm() {
    std::lock_guard lock(state->warmMutex);
    state->warmStop.request_stop();
    if (state->journalReplay != nullptr) state->journalReplay->Cancel();
}

Graphics::ComputePipelineReplayStatus VulkanDevice::warmComputePipeline(const ShaderRecompiler::RecompileResult& shader, bool pushConstants, std::stop_token stop) {
    using Outcome = Graphics::ComputePipelineReplayStatus;
    ShaderRecompiler::RuntimeAbi::RequireVersion(shader.runtimeAbiVersion);
    const auto key = ComputePipelineKey::Of(shader, pushConstants);
    auto& counters = state->warmCounters;
    counters.needed.fetch_add(1, std::memory_order_relaxed);
    const auto report = [&](const char* action, double milliseconds) {
        std::fprintf(stdout, "[pipeline-warm] %016llx%016llx words %zu action %s ms %.1f\n", static_cast<unsigned long long>(key.identity.high), static_cast<unsigned long long>(key.identity.low), shader.spirv.size(), action, milliseconds);
    };
    const auto cancelled = [&] {
        counters.cancelled.fetch_add(1, std::memory_order_relaxed);
        report("cancelled", 0);
        return Outcome::Cancelled;
    };
    if (key.identity.Empty()) {
        counters.refused.fetch_add(1, std::memory_order_relaxed);
        report("invalid-identity", 0);
        return Outcome::Empty;
    }
    if (stop.stop_requested()) return cancelled();
    if (std::ranges::any_of(shader.specialization, [](const ShaderRecompiler::PipelineSpecializationConstant& constant) { return ShaderRecompiler::PipelineSpecialization::IsAtomicLockTable(constant.id); })) {
        counters.skipped.fetch_add(1, std::memory_order_relaxed);
        report("skipped-atomic-lock-table", 0);
        return Outcome::Skipped;
    }
    const bool dryRun = state->warm == CompileOnly::Warm::DryRun;
    if (dryRun && !state->probeCompiles) {
        counters.unprobed.fetch_add(1, std::memory_order_relaxed);
        report("unprobed", 0);
        return Outcome::Skipped;
    }
    const auto spirvBytes = shader.spirv.size() * sizeof(std::uint32_t);
    const CompileBudget::Hold hold(BackgroundCompileBudget(state->driverId), spirvBytes, stop);
    if (!hold.Admitted()) return cancelled();
    const auto context = graphicsContext();
    std::optional<CompileMemory::Background> admission;
    if (!dryRun) {
        admission.emplace(PipelineCompileMemory(context.compileMemory), spirvBytes, stop);
        if (stop.stop_requested()) return cancelled();
        if (!admission->Admitted()) {
            counters.refused.fetch_add(1, std::memory_order_relaxed);
            report("memory-refused", 0);
            return Outcome::MemoryRefused;
        }
    }
    const auto start = std::chrono::steady_clock::now();
    std::shared_ptr<ComputePipelineObjects> created;
    try {
        const std::array<Graphics::CompiledShader, 1> shaders{{{ShaderRecompiler::ShaderStage::Compute, &shader, 0}}};
        const auto layouts = Graphics::DescribeSetLayouts(context, shaders);
        created = createComputePipeline(context, shader, layouts.layouts.main, layouts.mainKey, pushConstants ? VK_SHADER_STAGE_COMPUTE_BIT : 0u, 0, ComputeBuildOrigin::JournalReplay, stop, dryRun);
    } catch (...) {
        counters.failed.fetch_add(1, std::memory_order_relaxed);
        report("failed", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
        throw;
    }
    const auto milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    if (dryRun) {
        (created != nullptr ? counters.resident : counters.wouldCompile).fetch_add(1, std::memory_order_relaxed);
        report(created != nullptr ? "resident" : "would-compile", milliseconds);
        return created != nullptr ? Outcome::Present : Outcome::Skipped;
    }
    counters.created.fetch_add(1, std::memory_order_relaxed);
    auto longest = counters.longestMilliseconds.load(std::memory_order_relaxed);
    while (longest < milliseconds && !counters.longestMilliseconds.compare_exchange_weak(longest, milliseconds, std::memory_order_relaxed)) {}
    report("created", milliseconds);
    return Outcome::Built;
}

std::uint64_t VulkanDevice::ComputePipelinesCreated() const {
    return state->computePipelinesCreated.load(std::memory_order_relaxed);
}

std::uint64_t VulkanDevice::ComputePipelinesCompiledByHelper() const {
    return state->computePipelinesCompiledByHelper.load(std::memory_order_relaxed);
}

std::uint64_t VulkanDevice::ComputeHelperCapturesNotPrepared() const {
    return state->computeHelperCapturesNotPrepared.load(std::memory_order_relaxed);
}

std::uint64_t VulkanDevice::ComputeHelperRuns() const {
    return state->computeHelperRuns.load(std::memory_order_relaxed);
}

bool VulkanDevice::RunComputeCompileHelperOnceMore(const std::filesystem::path& helper, const std::filesystem::path& capturePath, const std::filesystem::path& cacheOutPath, std::string& error, unsigned& runs, const std::function<void(std::uint64_t)>& observe, const std::function<ComputeHelperMemory::Admission()>& awaitRoom, std::string_view label, const std::function<void(const std::string&)>& log, const std::function<bool()>& cancelled, std::atomic<bool>* unstartable) {
    const auto say = [&](const std::string& line) {
        if (log) log(line);
        else std::fprintf(stderr, "%s\n", line.c_str());
    };
    const std::string name = label.empty() ? std::string("a compute build") : std::string(label);
    runs = 0;
    std::string first;
    for (;;) {
        ++runs;
        const auto waitStarted = std::chrono::steady_clock::now();
        const auto admission = awaitRoom ? awaitRoom() : ComputeHelperMemory::Admission{};
        const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - waitStarted).count();
        if (unstartable != nullptr && unstartable->load(std::memory_order_relaxed)) {
            --runs;
            error = std::string(ComputeCompileHelperStartFailure) + "another build found that it cannot start" + (first.empty() ? std::string() : "; the first run: " + first);
            return false;
        }
        const auto held = " after waiting " + std::to_string(waited) + " ms for a helper slot and host memory" + (admission.room ? std::string() : std::string(", which still had no room after ") + std::to_string(ComputeCompileHelperRetryWait.count()) + " s, so it starts anyway");
        if (runs == 2) say("[compute-helper] " + name + ": the helper's second run starts" + held);
        else if (admission.waited || !admission.room) say("[compute-helper] " + name + ": the helper starts" + held);
        std::error_code ignored;
        std::filesystem::remove(cacheOutPath, ignored);
        if (RunComputeCompileHelper(helper, capturePath, cacheOutPath, error, observe, cancelled)) {
            if (!cancelled || !cancelled()) return true;
            error = "the helper finished, but its build was cancelled";
            return false;
        }
        const bool silent = error.starts_with("helper exited with code ") && error.find("compute pipeline replay:") == std::string::npos;
        if (runs >= 2 || !silent || (cancelled && cancelled())) {
            if (!first.empty()) error = (error.starts_with(ComputeCompileHelperStartFailure) ? error : "the helper failed twice: " + error) + "; the first run: " + first;
            if (unstartable != nullptr && error.starts_with(ComputeCompileHelperStartFailure) && !unstartable->exchange(true, std::memory_order_relaxed)) say("[compute-helper] " + helper.string() + ": " + error + "; compute pipelines compile in process from now on");
            return false;
        }
        first = error;
        say("[compute-helper] " + name + ": " + error + "; the helper said nothing of its own, so it runs once more, when host memory has room again, before the build falls back to an in-process compile");
    }
}

bool VulkanDevice::RunComputeCompileHelperProcess(const std::filesystem::path& helper, const std::filesystem::path& capturePath, const std::filesystem::path& cacheOutPath, std::string& error, std::chrono::milliseconds timeout) {
    return RunComputeCompileHelper(helper, capturePath, cacheOutPath, error, {}, {}, timeout);
}

std::filesystem::path VulkanDevice::FindComputeCompileHelper(const std::vector<std::filesystem::path>& directories) {
#ifdef _WIN32
    const std::filesystem::path helperName(L"agc_compute_pipeline_replay.exe");
#else
    const std::filesystem::path helperName("agc_compute_pipeline_replay");
#endif
    std::error_code error;
    for (const auto& dir : directories) {
        if (!dir.is_absolute()) continue;
        for (const auto& candidate : {
                 dir / "unpatched" / helperName,
                 dir / helperName,
                 (dir / ".." / ".." / "prx" / "libSceAgcDriver" / helperName).lexically_normal(),
                 (dir / ".." / "core" / "libs" / "prx" / "libSceAgcDriver" / helperName).lexically_normal(),
             }) {
            if (std::filesystem::is_regular_file(candidate, error) && !error) return candidate;
            error.clear();
        }
    }
    return {};
}

std::filesystem::path VulkanDevice::ComputeCompileHelperLibraries(const std::filesystem::path& driverDirectory) {
    if (!driverDirectory.is_absolute()) return {};
    auto directory = driverDirectory / "unpatched";
    std::error_code error;
    return std::filesystem::is_directory(directory, error) ? directory : std::filesystem::path{};
}

#ifdef _WIN32
std::vector<wchar_t> VulkanDevice::ComputeCompileHelperEnvironment(const wchar_t* block, const std::filesystem::path& libraries) {
    std::vector<wchar_t> environment;
    const auto add = [&](std::wstring_view entry) {
        environment.insert(environment.end(), entry.begin(), entry.end());
        environment.push_back(L'\0');
    };
    bool hasPath = false;
    for (const wchar_t* entry = block; entry != nullptr && *entry != L'\0';) {
        const std::wstring_view view(entry);
        const auto eq = view.find(L'=', 1);
        const std::wstring key(eq != std::wstring_view::npos ? view.substr(0, eq) : view);
        entry += view.size() + 1;
        if (_wcsicmp(key.c_str(), L"APS5_COMPUTE_COMPILE_HELPER") == 0 || _wcsicmp(key.c_str(), L"APS5_PIPELINE_STATS") == 0) continue;
        if (eq != std::wstring_view::npos && _wcsicmp(key.c_str(), L"PATH") == 0) {
            hasPath = true;
            if (!libraries.empty()) {
                add(key + L"=" + libraries.wstring() + L";" + std::wstring(view.substr(eq + 1)));
                continue;
            }
        }
        add(view);
    }
    if (!hasPath && !libraries.empty()) add(L"PATH=" + libraries.wstring());
    environment.push_back(L'\0');
    return environment;
}
#endif

void VulkanDevice::RemoveComputeCompileHelperDirectory(const std::filesystem::path& directory) noexcept {
    RemoveComputeCompileHelperDirectories(directory);
}

#ifndef _WIN32
ComputeHelperReaper VulkanDevice::ReapStoppedComputeCompileHelper(int process) {
    return AgcDriver::ReapStoppedComputeCompileHelper(static_cast<pid_t>(process));
}
#endif

std::filesystem::path VulkanDevice::CreateComputeCompileHelperDirectory(std::error_code& error) {
    RemoveComputeCompileHelperDirectories();
    const auto base = std::filesystem::temp_directory_path(error);
    if (error) return {};
#ifdef _WIN32
    const auto failed = [&](DWORD code) {
        error = std::error_code(static_cast<int>(code), std::system_category());
        return std::filesystem::path();
    };
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return failed(GetLastError());
    DWORD userBytes = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &userBytes);
    std::vector<std::max_align_t> user((userBytes + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
    const BOOL haveUser = userBytes >= sizeof(TOKEN_USER) && GetTokenInformation(token, TokenUser, user.data(), userBytes, &userBytes);
    const DWORD userError = GetLastError();
    CloseHandle(token);
    if (!haveUser) return failed(userError);
    LPWSTR sid = nullptr;
    if (!ConvertSidToStringSidW(reinterpret_cast<const TOKEN_USER*>(user.data())->User.Sid, &sid)) return failed(GetLastError());
    const std::wstring policy = L"D:P(A;OICI;FA;;;" + std::wstring(sid) + L")";
    LocalFree(sid);
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(policy.c_str(), SDDL_REVISION_1, &descriptor, nullptr)) return failed(GetLastError());
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
    static std::atomic<std::uint64_t> sequence{0};
    std::random_device random;
    const auto prefix = "aps5-compute-helper-" + std::to_string(GetCurrentProcessId()) + "-";
    DWORD createError = ERROR_ALREADY_EXISTS;
    for (unsigned attempt = 0; attempt < 16u && createError == ERROR_ALREADY_EXISTS; ++attempt) {
        const auto candidate = base / (prefix + std::to_string(sequence.fetch_add(1, std::memory_order_relaxed)) + "-" + HexCode((static_cast<std::uint64_t>(random()) << 32u) | random()));
        if (CreateDirectoryW(candidate.c_str(), &security)) {
            LocalFree(descriptor);
            return candidate;
        }
        createError = GetLastError();
    }
    LocalFree(descriptor);
    if (createError == ERROR_ALREADY_EXISTS) {
        error = std::make_error_code(std::errc::file_exists);
        return {};
    }
    return failed(createError);
#else
    auto pattern = (base / "aps5-compute-helper-XXXXXX").string();
    if (mkdtemp(pattern.data()) == nullptr) {
        error = std::error_code(errno, std::generic_category());
        return {};
    }
    return std::filesystem::path(pattern);
#endif
}

bool VulkanDevice::PipelineCreationCacheControl() const {
    return state->pipelineCreationCacheControl;
}

Graphics::ComputePipelineReplayStatus VulkanDevice::ReplayComputePipeline(const ShaderRecompiler::RecompileResult& shader, bool pushConstants, std::stop_token stop) {
    using enum Graphics::ComputePipelineReplayStatus;
    if (stop.stop_requested()) return Cancelled;
    ShaderRecompiler::RuntimeAbi::RequireVersion(shader.runtimeAbiVersion);
    const auto key = ComputePipelineKey::Of(shader, pushConstants);
    if (key.identity.Empty()) return Empty;
    const auto resident = [&] {
        if (state->computePipelines.contains(key)) return Present;
        if (state->computePipelinesBuilding.contains(key)) return Building;
        return Built;
    };
    {
        std::lock_guard pipelines(state->computePipelinesMutex);
        if (const auto found = resident(); found != Built) {
            if (found == Building) JoinComputeBuild(state->computeReplayJoins, key);
            return found;
        }
    }
    const auto bytes = shader.spirv.size() * sizeof(std::uint32_t);
    const CompileBudget::Hold hold(BackgroundCompileBudget(state->driverId), bytes, stop);
    if (!hold.Admitted()) return Cancelled;
    const auto context = graphicsContext();
    const CompileMemory::Background admission(PipelineCompileMemory(context.compileMemory), bytes, stop);
    if (stop.stop_requested()) return Cancelled;
    if (!admission.Admitted()) return MemoryRefused;
    const std::array<Graphics::CompiledShader, 1> shaders{{{ShaderRecompiler::ShaderStage::Compute, &shader, 0}}};
    const auto layouts = Graphics::DescribeSetLayouts(context, shaders);
    std::promise<std::shared_ptr<ComputePipelineObjects>> building;
    {
        std::lock_guard pipelines(state->computePipelinesMutex);
        if (stop.stop_requested()) return Cancelled;
        if (const auto found = resident(); found != Built) {
            if (found == Building) JoinComputeBuild(state->computeReplayJoins, key);
            return found;
        }
        state->computePipelinesBuilding.emplace(key, State::PendingComputeBuild{building.get_future().share(), true});
    }
    std::shared_ptr<ComputePipelineObjects> objects;
    std::exception_ptr error;
    bool cancelled = false;
    try {
        objects = createComputePipeline(context, shader, layouts.layouts.main, layouts.mainKey, pushConstants ? VK_SHADER_STAGE_COMPUTE_BIT : 0u, 0, ComputeBuildOrigin::JournalReplay, stop);
    } catch (const ComputeHelperCancelled&) {
        error = std::current_exception();
        cancelled = true;
    } catch (...) {
        error = std::current_exception();
    }
    bool joined = false;
    {
        std::lock_guard pipelines(state->computePipelinesMutex);
        if (objects != nullptr) {
            try {
                state->computePipelines.try_emplace(key, objects);
            } catch (...) {
                error = std::current_exception();
            }
        }
        state->computePipelinesBuilding.erase(key);
        joined = state->computeReplayJoins.erase(key) != 0;
    }
    TraceComputeJoinEnd(key, joined, objects != nullptr, "boot replay");
    if (error != nullptr) {
        building.set_exception(error);
        if (cancelled) return Cancelled;
        std::rethrow_exception(error);
    }
    building.set_value(std::move(objects));
    return Built;
}

bool VulkanDevice::HasComputePipeline(const ShaderRecompiler::RecompileResult& shader) const {
    const std::array<Graphics::CompiledShader, 1> shaders{{{ShaderRecompiler::ShaderStage::Compute, &shader, 0}}};
    const auto key = ComputePipelineKey::Of(shader, Graphics::PushConstantStages(shaders) != 0);
    std::lock_guard pipelines(state->computePipelinesMutex);
    return !key.identity.Empty() && (state->computePipelines.contains(key) || state->computePipelinesBuilding.contains(key));
}

bool VulkanDevice::HasReadyComputePipeline(const ShaderRecompiler::RecompileResult& shader) const {
    const std::array<Graphics::CompiledShader, 1> shaders{{{ShaderRecompiler::ShaderStage::Compute, &shader, 0}}};
    const auto key = ComputePipelineKey::Of(shader, Graphics::PushConstantStages(shaders) != 0);
    std::lock_guard pipelines(state->computePipelinesMutex);
    return !key.identity.Empty() && state->computePipelines.contains(key);
}

bool VulkanDevice::ComputePipelineReady(const ShaderRecompiler::RecompileResult& shader) const {
    const std::array<Graphics::CompiledShader, 1> shaders{{{ShaderRecompiler::ShaderStage::Compute, &shader, 0}}};
    const auto key = ComputePipelineKey::Of(shader, Graphics::PushConstantStages(shaders) != 0);
    std::lock_guard pipelines(state->computePipelinesMutex);
    return !key.identity.Empty() && state->computePipelines.contains(key);
}

bool PipelineBuildClockPause::Enabled() {
    static const bool enabled = [] {
        const auto* value = std::getenv("APS5_PAUSE_CLOCK_FOR_PIPELINES");
        return value != nullptr && std::strcmp(value, "1") == 0;
    }();
    return enabled;
}

PipelineBuildClockPause::PipelineBuildClockPause(bool wanted) : paused(wanted && !buildingAhead && Enabled()) {
    if (paused) KernelPauseGuestClock_nid_no_patch();
}

PipelineBuildClockPause::~PipelineBuildClockPause() {
    if (paused) KernelResumeGuestClock_nid_no_patch();
}

void VulkanDevice::PrebuildComputePipeline(const ShaderRecompiler::RecompileResult& shader, std::uint64_t programAddress, bool background) {
    std::optional<ComputePipelineKey> key;
    const auto settle = [&](bool failed) {
        if (!background || !key || key->identity.Empty()) return;
        std::lock_guard pipelines(state->computePipelinesMutex);
        state->computePipelinesQueued.erase(*key);
        if (failed) state->computePipelinesFailed.insert(*key);
    };
    try {
        const std::array<Graphics::CompiledShader, 1> shaders{{{ShaderRecompiler::ShaderStage::Compute, &shader, 0}}};
        const auto pushStages = Graphics::PushConstantStages(shaders);
        key = ComputePipelineKey::Of(shader, pushStages != 0);
        if (shader.spirv.size() < 5 || shader.spirv.Magic() != 0x07230203u) {
            settle(true);
            return;
        }
        ShaderRecompiler::RuntimeAbi::RequireVersion(shader.runtimeAbiVersion);
        const auto context = graphicsContext();
        if (context.descriptorCache == nullptr || (pushStages != 0 && state->properties.limits.maxPushConstantsSize < Graphics::ComputePushConstantBytes)) {
            settle(true);
            return;
        }
        if (HasComputePipeline(shader)) {
            settle(false);
            return;
        }
        std::optional<CompileBudget::Hold> hold;
        std::optional<CompileMemory::Background> admission;
        if (background) {
            const auto stop = state->prebuildStop.get_token();
            hold.emplace(BackgroundCompileBudget(state->driverId), shader.spirv.size() * sizeof(std::uint32_t), stop);
            {
                struct AdmissionWait {
                    State& state;
                    const ComputePipelineKey& key;
                    void Blocked() {
                        std::lock_guard pipelines(state.computePipelinesMutex);
                        state.computePipelinesAdmitting.insert(key);
                    }
                    ~AdmissionWait() {
                        std::lock_guard pipelines(state.computePipelinesMutex);
                        state.computePipelinesAdmitting.erase(key);
                    }
                } waiting{*state, *key};
                admission.emplace(PipelineCompileMemory(), shader.spirv.size() * sizeof(std::uint32_t), stop, [&] { waiting.Blocked(); });
            }
            if (stop.stop_requested() || HasComputePipeline(shader)) {
                settle(false);
                return;
            }
            if (!admission->Admitted()) {
                settle(true);
                return;
            }
        }
        const auto layouts = Graphics::DescribeSetLayouts(context, shaders);
        const auto previous = std::exchange(buildingAhead, background);
        std::shared_ptr<ComputePipelineObjects> built;
        try {
            built = computePipeline(context, shader, layouts.layouts.main, layouts.mainKey, pushStages, programAddress);
        } catch (...) {
            buildingAhead = previous;
            throw;
        }
        buildingAhead = previous;
        settle(built == nullptr);
    } catch (...) {
        settle(true);
        throw;
    }
}

void VulkanDevice::AbandonComputePipelineAhead(const ShaderRecompiler::RecompileResult& shader) {
    const std::array<Graphics::CompiledShader, 1> shaders{{{ShaderRecompiler::ShaderStage::Compute, &shader, 0}}};
    const auto key = ComputePipelineKey::Of(shader, Graphics::PushConstantStages(shaders) != 0);
    if (key.identity.Empty()) return;
    std::lock_guard pipelines(state->computePipelinesMutex);
    state->computePipelinesQueued.erase(key);
    state->computePipelinesFailed.insert(key);
}

void VulkanDevice::ReleaseComputePipelineAhead(const ShaderRecompiler::RecompileResult& shader) {
    const std::array<Graphics::CompiledShader, 1> shaders{{{ShaderRecompiler::ShaderStage::Compute, &shader, 0}}};
    const auto key = ComputePipelineKey::Of(shader, Graphics::PushConstantStages(shaders) != 0);
    if (key.identity.Empty()) return;
    std::lock_guard pipelines(state->computePipelinesMutex);
    state->computePipelinesQueued.erase(key);
}

bool VulkanDevice::AwaitComputePipelineAhead(const ShaderRecompiler::RecompileResult& shader, std::chrono::steady_clock::time_point deadline, std::chrono::steady_clock::duration total) {
    const std::array<Graphics::CompiledShader, 1> shaders{{{ShaderRecompiler::ShaderStage::Compute, &shader, 0}}};
    const auto key = ComputePipelineKey::Of(shader, Graphics::PushConstantStages(shaders) != 0);
    if (key.identity.Empty()) return true;
    const auto start = std::chrono::steady_clock::now();
    std::chrono::steady_clock::duration reserved{};
    {
        std::lock_guard pipelines(state->computePipelinesMutex);
        auto& waited = state->computePipelineWaits[key];
        reserved = std::max(std::min(deadline - start, total - waited), reserved);
        waited += reserved;
    }
    deadline = start + reserved;
    const bool settled = [&] {
        while (true) {
            std::shared_future<std::shared_ptr<ComputePipelineObjects>> building;
            {
                std::lock_guard pipelines(state->computePipelinesMutex);
                if (state->computePipelines.contains(key) || state->computePipelinesFailed.contains(key)) return true;
                if (const auto found = state->computePipelinesBuilding.find(key); found != state->computePipelinesBuilding.end()) building = found->second.result;
                else if (!state->computePipelinesQueued.contains(key)) return true;
                else if (state->computePipelinesAdmitting.contains(key)) return false;
            }
            if (building.valid()) {
                if (building.wait_until(deadline) == std::future_status::timeout) return false;
                continue;
            }
            if (std::chrono::steady_clock::now() >= deadline) return false;
#ifdef _WIN32
            PreciseSleepUs(1000);
#else
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
#endif
        }
    }();
    std::lock_guard pipelines(state->computePipelinesMutex);
    if (settled) state->computePipelineWaits.erase(key);
    else if (const auto waited = state->computePipelineWaits.find(key); waited != state->computePipelineWaits.end()) waited->second += std::chrono::steady_clock::now() - start - reserved;
    return settled;
}

bool VulkanDevice::ComputePipelineWaitSpent(const ShaderRecompiler::RecompileResult& shader, std::chrono::steady_clock::duration total) {
    const std::array<Graphics::CompiledShader, 1> shaders{{{ShaderRecompiler::ShaderStage::Compute, &shader, 0}}};
    const auto key = ComputePipelineKey::Of(shader, Graphics::PushConstantStages(shaders) != 0);
    std::lock_guard pipelines(state->computePipelinesMutex);
    const auto waited = state->computePipelineWaits.find(key);
    return waited != state->computePipelineWaits.end() && waited->second >= total;
}

VulkanDevice::PipelineAhead VulkanDevice::ComputePipelineAhead(const ShaderRecompiler::RecompileResult& shader, AheadDemand demand) {
    if (shader.spirv.size() < 5 || shader.spirv.Magic() != 0x07230203u) return PipelineAhead::Unavailable;
    const std::array<Graphics::CompiledShader, 1> shaders{{{ShaderRecompiler::ShaderStage::Compute, &shader, 0}}};
    const auto pushStages = Graphics::PushConstantStages(shaders);
    if (pushStages != 0 && state->properties.limits.maxPushConstantsSize < Graphics::ComputePushConstantBytes) return PipelineAhead::Unavailable;
    if (graphicsContext().descriptorCache == nullptr) return PipelineAhead::Unavailable;
    const auto key = ComputePipelineKey::Of(shader, pushStages != 0);
    if (key.identity.Empty()) return PipelineAhead::Unavailable;
    auto ahead = PipelineAhead::Start;
    const char* firstUse = nullptr;
    {
        std::lock_guard pipelines(state->computePipelinesMutex);
        if (state->computePipelines.contains(key)) ahead = PipelineAhead::Built;
        else if (state->computePipelinesFailed.contains(key)) return PipelineAhead::Unavailable;
        else if (state->computePipelinesBuilding.contains(key) || state->computePipelinesQueued.contains(key)) ahead = PipelineAhead::Building;
        else state->computePipelinesQueued.insert(key);
        if (demand == AheadDemand::Dispatch) firstUse = ComputeFirstUse(state->computeFirstUses, state->probingFloatControls, key, ahead == PipelineAhead::Built ? "hit" : ahead == PipelineAhead::Building ? "wait" : "create");
    }
    TraceComputeFirstUse(key, firstUse);
    return ahead;
}

bool VulkanDevice::ImportGuestMemory(const GuestAllocations::Mapped& ranges, std::uint64_t generation, bool adoptDevice) {
    if (adoptDevice) GuestMemory::AssertGpuLockHeld("VulkanDevice::ImportGuestMemory");
    return Graphics::ImportMappedRanges(graphicsContext(), ranges, generation, adoptDevice);
}

void VulkanDevice::PrepareForReplacement() {
    GuestMemory::AssertGpuLockHeld("VulkanDevice::PrepareForReplacement");
    require(state->recorder != nullptr && Graphics::Recorder::Active() == state->recorder.get(), "device replacement requires its active recorder");
    state->journalReplayPending.store(false, std::memory_order_release);
    if (state->journalReplay != nullptr) {
        state->journalReplay->Cancel();
        state->journalReplay->Wait();
        state->journalReplay.reset();
    }
    CloseHandoverRequests();
    DriverDetail::AwaitLibraryPrebuilds();
    Graphics::FlushCachedTextures(state->device);
    Graphics::PublishAllShadows(state->context, Graphics::PublishReason::Teardown);
    WaitIdle();
    if (state->textureService) state->textureService->StopWorker();
    Graphics::DestroyShadows(state->device);
    Graphics::ClearCachedPipelines(state->device);
    std::lock_guard pipelines(state->computePipelinesMutex);
    state->computePipelines.clear();
    state->computeFirstUses.keys.clear();
    state->computeFirstUses.full = false;
    state->computeReplayJoins.clear();
}

void VulkanDevice::CloseHandoverRequests() {
    state->handoverClosed.store(true, std::memory_order_release);
    state->prebuildStop.request_stop();
    if (state->device != VK_NULL_HANDLE) Graphics::RetireHandoverRequests(state->device);
}

void VulkanDevice::DropGraphicsPipelines() {
    GuestMemory::AssertGpuLockHeld("VulkanDevice::DropGraphicsPipelines");
    if (state->journalReplay != nullptr) {
        state->journalReplay->Cancel();
        state->journalReplay->Wait();
        state->journalReplay.reset();
    }
    WaitIdle();
    Graphics::ClearCachedPipelines(state->device);
}

void VulkanDevice::EndHeadsetSession() { OpenXr::EndSession(state->device); }

void VulkanDevice::WaitIdle() {
    APS5_LOG_CHARS_OUT_DEBUG("VulkanDevice::WaitIdle begin");
    static_cast<void>(Graphics::StorageTexture::StoreDrawnLinear("wait idle"));
    RetirePresents(0);
    if (state->recorder) {
        if (!state->recorder->Idle()) Graphics::Recorder::CountSync(0, __builtin_return_address(0));
        state->recorder->Sync();
    }
    std::unique_lock presentQueueLock(state->presentQueueMutex, std::defer_lock);
    if (state->presentQueue != VK_NULL_HANDLE) presentQueueLock.lock();
    std::unique_lock settleQueueLock(state->settleQueueMutex, std::defer_lock);
    if (state->settleQueue != VK_NULL_HANDLE) settleQueueLock.lock();
    std::unique_lock sparseQueueLock(state->sparseQueueMutex, std::defer_lock);
    if (state->sparseQueue != VK_NULL_HANDLE) sparseQueueLock.lock();
    {
        const Graphics::QueueAccess access(state->queue);
        std::lock_guard headsetLock(Graphics::HeadsetQueueMutex());
        check(state->DeviceFunction<PFN_vkDeviceWaitIdle>("vkDeviceWaitIdle")(state->device), "vkDeviceWaitIdle");
    }
    Graphics::CheckPixelFunctionLds(graphicsContext());
    APS5_LOG_CHARS_OUT_DEBUG("VulkanDevice::WaitIdle complete");
}

namespace {

bool OpportunisticReap() {
    static const bool enabled = std::getenv("APS5_NO_OPPORTUNISTIC_REAP") == nullptr;
    return enabled;
}

constexpr std::uint64_t SettledLabelFlips = 3;

bool LabelMappingSettled(const GuestAllocations::Range& range) {
    struct FirstLabel {
        std::uint64_t serial;
        std::uint64_t flip;
    };
    static std::mutex mutex;
    static std::unordered_map<std::uint64_t, FirstLabel> labelled;
    const auto flip = Graphics::StorageTexture::FlipSerial();
    std::lock_guard lock(mutex);
    if (labelled.size() >= 4096) labelled.clear();
    const auto [entry, inserted] = labelled.try_emplace(range.address, FirstLabel{range.backingSerial, flip});
    if (inserted || entry->second.serial != range.backingSerial) {
        entry->second = FirstLabel{range.backingSerial, flip};
        return false;
    }
    return flip - entry->second.flip >= SettledLabelFlips;
}

void countEarlyLabel(Graphics::Recorder::GuestTouch touch) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    if (!profile) return;
    constexpr std::size_t kinds = static_cast<std::size_t>(Graphics::Recorder::GuestTouch::Count) + 1;
    static std::array<std::uint64_t, kinds> counts{};
    static auto lastReport = std::chrono::steady_clock::now();
    ++counts[static_cast<std::size_t>(touch)];
    const auto now = std::chrono::steady_clock::now();
    if (now - lastReport < std::chrono::seconds(10)) return;
    lastReport = now;
    AgcDriver::ProfilePrint_nid_no_patch("[early-labels] unimported queue-0 labels (cumulative): %llu stored at once; waited because unfinished work still %llu read guest memory in place, %llu wrote it, %llu had stores to record, %llu had completion actions; %llu waited with early labels off\n", static_cast<unsigned long long>(counts[0]), static_cast<unsigned long long>(counts[1]), static_cast<unsigned long long>(counts[2]), static_cast<unsigned long long>(counts[3]), static_cast<unsigned long long>(counts[4]), static_cast<unsigned long long>(counts[5]));
}

}

bool VulkanDevice::StoreIdleResults(bool reapFirst, const std::function<bool()>& stop) {
    if (!Graphics::StorageTexture::AnyPending()) return true;
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Flush);
    std::lock_guard gpuLock(GuestMemory::GpuMutex());
    const auto lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
    const bool finished = Graphics::StorageTexture::FlushAllPendingUntil("idle", GuestMemory::YieldToGpuMutexWaiters(stop), state->device);
    SubmitRecorded(reapFirst);
    return finished;
}

void VulkanDevice::SubmitRecorded(bool reapFirst) {
    if (!state->recorder) return;
    std::exception_ptr reclaimFailure;
    if (reapFirst && OpportunisticReap()) reclaimFailure = state->recorder->ReapForSubmission();
    state->recorder->Submit();
    if (reclaimFailure) std::rethrow_exception(reclaimFailure);
}

bool VulkanDevice::SubmittedWorkRunning() const {
    return state->recorder && state->recorder->SubmittedWorkRunning();
}

bool VulkanDevice::CanWaitUnlocked() const {
    return state->recorder && state->recorder->HasTimeline();
}

std::uint64_t VulkanDevice::SubmitAndEpoch() {
    if (!state->recorder) return 0;
    if (OpportunisticReap()) state->recorder->Reap();
    return state->recorder->SubmitAndEpoch();
}

void VulkanDevice::WaitRecorded(std::uint64_t serial) {
    if (state->recorder) state->recorder->WaitSerial(serial);
}

std::uint64_t VulkanDevice::SubmittedEpoch() const {
    return state->recorder ? state->recorder->NewestSubmitted() : 0;
}

bool VulkanDevice::WaitRecordedFor(std::uint64_t serial, std::uint64_t timeoutNanos) {
    return state->recorder && state->recorder->WaitSerialFor(serial, timeoutNanos);
}

void VulkanDevice::ReapRecorded(std::uint64_t serial) {
    if (!state->recorder) return;
    Graphics::Recorder::AnnounceSyncSite(__builtin_return_address(0));
    state->recorder->FinishUpTo(serial);
}

void VulkanDevice::ReapRecorded() {
    if (state->recorder) state->recorder->Reap();
}

std::optional<Graphics::Recorder::LabelHit> VulkanDevice::PendingLabel(std::uint64_t address, std::size_t bytes, std::uint64_t afterStamp, Graphics::Recorder::LabelRefusal* refusal) const {
    if (!state->recorder) return std::nullopt;
    return state->recorder->PendingLabel(address, bytes, afterStamp, refusal);
}

bool VulkanDevice::OpenWriteOverlaps(std::uint64_t address, std::size_t bytes) const {
    return state->recorder && state->recorder->OpenWriteOverlaps(address, bytes);
}

bool VulkanDevice::PendingLabelIn(std::uint64_t address, std::size_t bytes) const {
    return state->recorder && state->recorder->PendingLabelIn(address, bytes);
}

bool VulkanDevice::OpenCompletionPending() const {
    return state->recorder && state->recorder->OpenCompletionPending();
}

void VulkanDevice::SealPassWriteOnly() {
    if (state->recorder) state->recorder->SealPassWriteOnly();
}

bool VulkanDevice::RecordedWritesSettled(std::uint64_t address, std::size_t bytes) const {
    if (!state->recorder) return true;
    const auto& recorder = *state->recorder;
    if (!recorder.PendingWriteSettled(address, bytes)) return false;
    return Graphics::Recorder::PendingCompletionLabels() == 0 || !recorder.CompletionLabelIn(address, bytes);
}

bool VulkanDevice::StoresPendingOver(std::uint64_t address, std::size_t bytes) const {
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> range{{{address, address + bytes}}};
    if (Graphics::StorageTexture::AnyPendingOverlaps(range) || Graphics::AnyShadowedOverlaps(range) || state->CopiedWriterOverlaps(address, bytes)) return true;
    return state->recorder && (state->recorder->PendingWriteOverlaps(address, bytes) || state->recorder->PendingLabelIn(address, bytes));
}

bool VulkanDevice::ReadsPendingOver(std::uint64_t address, std::size_t bytes) const {
    if (!state->recorder) return false;
    return Graphics::Recorder::ReadTracking() ? state->recorder->PendingReadOverlaps(address, bytes) : !state->recorder->Idle();
}

bool VulkanDevice::CpuReadSettled(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges) const {
    if (std::ranges::any_of(ranges, [](const auto& range) { return Graphics::Recorder::SnapshotWriteOverlaps(range.first, static_cast<std::size_t>(range.second - range.first)); })) return false;
    if (Graphics::StorageTexture::AnyPendingOverlaps(ranges) || Graphics::AnyShadowedOverlaps(ranges)) return false;
    return std::ranges::all_of(ranges, [&](const auto& range) {
        const auto address = range.first;
        const auto bytes = static_cast<std::size_t>(range.second - range.first);
        if (state->CopiedWriterOverlaps(address, bytes)) return false;
        if (!state->recorder) return true;
        const auto& recorder = *state->recorder;
        return recorder.PendingWriteSettled(address, bytes) && !recorder.PendingLabelIn(address, bytes) && !recorder.QueuedStoreOverlaps(address, bytes);
    });
}

int VulkanDevice::WriteLabelOnGpu(std::uint64_t address, std::span<const std::byte> bytes, std::size_t labelWidth, std::uint64_t stamp, std::uint32_t queue, bool reapFirst, LabelWriteKind kind) {
    static const bool storeAtLabel = Graphics::StorageTexture::StoreAtLabelRequested(std::getenv("APS5_STORE_AT_LABEL"));
    if (storeAtLabel) Graphics::StorageTexture::FlushAllPending("label", state->device);
    if (queue == 0) static_cast<void>(Graphics::StorageTexture::StoreDrawnLinear("label"));
    Graphics::StorageTexture::StoreReadbackBeforeLabel("readback before label", state->device, kind == LabelWriteKind::Completion);
    if (!state->recorder || bytes.empty() || bytes.size() > 65536 || address % 4 != 0 || bytes.size() % 4 != 0) return 4;
    auto& recorder = *state->recorder;
    static const bool reapAllQueues = std::getenv("APS5_LABEL_REAP_ALL_QUEUES") != nullptr;
    static const bool gateAll = std::getenv("APS5_LABEL_GATE_ALL") != nullptr;
    const auto hasCopiedWriters = [&] {
        return !state->copiedWriters->empty() || !Graphics::DrawCopiedWriters()->empty();
    };
    const bool needReap = !recorder.Recording() || hasCopiedWriters() || Graphics::Recorder::PendingCompletionStores() != 0 || (gateAll && recorder.HasCompletions());
    const bool reap = reapFirst && needReap && (queue == 0 || reapAllQueues) && OpportunisticReap();
    static const bool drain = std::getenv("APS5_DRAIN_COMPLETION_LABELS") != nullptr;
    const auto context = graphicsContext();
    const bool syncUnimported = queue == 0 && !recorder.SubmitHeld();
    const auto behindCompletions = [&] {
        const bool listed = hasCopiedWriters();
        if (drain) return listed ? 2 : 0;
        const bool storesPending = Graphics::Recorder::PendingCompletionStores() != 0;
        if (bytes.size() <= 8 ? !(listed || storesPending) : !(storesPending && recorder.CompletionLabelIn(address, bytes.size()))) return 0;
        recorder.AfterCompletions(address, bytes, labelWidth, stamp, queue, false);
        return 5;
    };
    static const bool earlyLabels = std::getenv("APS5_NO_EARLY_LABELS") == nullptr;
    const auto unfinishedTouch = [&] {
        if (!earlyLabels) return Graphics::Recorder::GuestTouch::Count;
        if (hasCopiedWriters() || Graphics::Recorder::PendingCompletionStores() != 0) return Graphics::Recorder::GuestTouch::Completions;
        return recorder.UnfinishedGuestTouch();
    };
    const auto submitForEarlyLabel = [&](bool reapAfter) {
        if (recorder.Recording()) {
            recorder.Submit();
            reapAfter |= OpportunisticReap();
        }
        state->earlyLabelReapOwed |= reapAfter;
        countEarlyLabel(Graphics::Recorder::GuestTouch::None);
        return 7;
    };
    if (earlyLabels && syncUnimported && !recorder.Idle() && context.hostImportAlignment == 0) {
        const auto earlyRange = GuestAllocations::GuestAllocationsLookup_nid_postfix(static_cast<std::uintptr_t>(address), true);
        const bool tracked = earlyRange != nullptr && earlyRange->address < address + bytes.size();
        if (tracked && unfinishedTouch() == Graphics::Recorder::GuestTouch::None) {
            return submitForEarlyLabel(reap);
        }
    }
    if (reap) recorder.Reap();
    if (recorder.Idle()) return 1;
    const auto unimported = [&] {
        if (const int reason = behindCompletions()) return reason;
        const auto touch = unfinishedTouch();
        if (touch == Graphics::Recorder::GuestTouch::None) {
            return submitForEarlyLabel(false);
        }
        countEarlyLabel(touch);
        recorder.Sync();
        return 7;
    };
    const auto* import = Graphics::ExistingHostImportFor(context, address, bytes.size());
    std::shared_ptr<Graphics::HostImport> unregistered;
    if (import == nullptr) {
        std::shared_ptr<const GuestAllocations::Range> guestRange;
        const bool syncGuest = syncUnimported && [&] {
            guestRange = GuestAllocations::GuestAllocationsLookup_nid_postfix(static_cast<std::uintptr_t>(address), true);
            return guestRange != nullptr && guestRange->address < address + bytes.size();
        }();
        if (syncGuest && !Graphics::HostImportCovers(context, address, bytes.size()) && !LabelMappingSettled(*guestRange)) {
            import = Graphics::HostImportFor(context, address, bytes.size(), Graphics::ImportRequester::Label);
            if (import == nullptr) return unimported();
        }
        if (import == nullptr) import = Graphics::HostImportFor(context, address, bytes.size());
        const bool listed = hasCopiedWriters();
        const bool storesPending = Graphics::Recorder::PendingCompletionStores() != 0;
        unregistered = import == nullptr && !listed && !storesPending ? Graphics::UnregisteredHostImport(context, address, bytes.size()) : nullptr;
        if (unregistered != nullptr) import = unregistered.get();
        if (import == nullptr) return syncGuest ? unimported() : 3;
    }
    if (Graphics::AnyShadowedOverlaps(address, bytes.size())) Graphics::PublishShadow(address, bytes.size(), Graphics::PublishScope::PartialUnits, Graphics::PublishReason::Label);
    const auto recordStore = [&] {
        recorder.RecordStore(import->buffer, Graphics::HostImportOffset(*import, address), bytes, address);
        if (unregistered != nullptr) recorder.Keep(unregistered);
    };
    if (const int reason = behindCompletions()) return reason;
    if (gateAll ? recorder.HasCompletions() : state->CopiedWriterOverlaps(address, bytes.size())) {
        if (drain) return 2;
        recordStore();
        recorder.AfterCompletions(address, bytes, labelWidth, stamp, queue, true);
        GuestMemory::MarkWritten(address, bytes.size());
        return 5;
    }
    recordStore();
    const bool covered = Graphics::LabelDemand::Arm(context, address, bytes.size());
    recorder.NoteLabel(address, bytes, stamp, queue, covered);
    if (covered) Graphics::LabelDemand::ConfirmCovered(address);
    GuestMemory::MarkWritten(address, bytes.size());
    static const bool submitNow = std::getenv("APS5_LABEL_SUBMIT_NOW") != nullptr;
    if (submitNow) recorder.Submit();
    return 0;
}

void VulkanDevice::ReapAfterEarlyLabel(std::uint32_t queue) {
    if (queue != 0) {
        return;
    }
    if (std::exchange(state->earlyLabelReapOwed, false)) {
        ReapRecorded();
    }
}

void VulkanDevice::DropEarlyLabelReap() {
    state->earlyLabelReapOwed = false;
}

bool VulkanDevice::AfterRecordedWork(std::function<void()> action, bool reapFirst) {
    if (!state->recorder) return false;
    if (reapFirst && OpportunisticReap()) state->recorder->Reap();
    return state->recorder->AfterRecordedWork(std::move(action));
}

void VulkanDevice::NoteHtileMask(const Graphics::HtileMaskClear& clear) const {
    Graphics::NoteHtileMaskOnGpu(graphicsContext(), clear);
}

bool VulkanDevice::DumpSamplesOnGpu(std::uint64_t address, std::uint32_t blocks) {
    static const bool syncDumps = std::getenv("APS5_SYNC_SAMPLE_DUMPS") != nullptr || std::getenv("APS5_NO_GPU_SAMPLE_DUMPS") != nullptr;
    if (syncDumps) return false;
    if (!state->recorder) return false;
    auto& recorder = *state->recorder;
    constexpr std::size_t bytes = Pm4::SampleDumpBytes;
    if (OpportunisticReap()) recorder.Reap();
    if (state->CopiedWriterOverlaps(address, bytes) || (Graphics::Recorder::PendingCompletionLabels() != 0 && recorder.CompletionLabelIn(address, bytes))) return false;
    const auto context = graphicsContext();
    Graphics::StorageTexture::FlushPending(address, bytes, nullptr, "occlusion counter dump", Graphics::PublishScope::PartialUnits);
    const auto* import = Graphics::HostImportFor(context, address, bytes);
    if (import == nullptr || import->address == 0) return false;
    if (Graphics::AnyShadowedOverlaps(address, bytes)) Graphics::PublishShadow(address, bytes, Graphics::PublishScope::PartialUnits, Graphics::PublishReason::Label);
    if (!recorder.QueuesSampleDumps()) recorder.FlushStoresOverlapping(address, bytes);
    recorder.FlushKeyStoresOverlapping(address, bytes);
    if (!recorder.DumpSamples(import->address + (address - import->base), address, blocks)) return false;
    recorder.NotePendingWrite(address, bytes);
    GuestMemory::MarkWritten(address, bytes);
    return true;
}

bool VulkanDevice::FillBuffer(std::uint64_t address, std::size_t bytes, std::span<const std::uint32_t, 4> pattern) {
    if (!state->recorder || bytes == 0 || bytes % 16 != 0 || address % 16 != 0) return false;
    auto& recorder = *state->recorder;
    if (OpportunisticReap()) recorder.Reap();
    const auto context = graphicsContext();
    const Graphics::HostImport* import = Graphics::HostImportFor(context, address, bytes);
    if (import == nullptr) import = Graphics::HostImportJoinedFor(context, address, bytes);
    if (import == nullptr) return false;
    static const bool alwaysSync = std::getenv("APS5_FILL_SYNC") != nullptr;
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    static std::uint64_t fills = 0, synced = 0, ordered = 0;
    static double syncedMs = 0;
    static double decideMs = 0, recordMs = 0, deferMs = 0, notesMs = 0, deferredRecordMs = 0;
    static std::uint64_t deferredFills = 0, uniformFills = 0, patternFills = 0, doublingSteps = 0, patternBuffersReused = 0, patternBuffersMade = 0, elidedFills = 0, elidedBytes = 0;
    static auto lastReport = std::chrono::steady_clock::now();
    static const bool chainInPlace = std::getenv("APS5_FILL_CHAIN") != nullptr;
    static constexpr std::size_t PatternBufferBytes = 16u << 20u;
    constexpr std::size_t PatternBuffersKept = 8;
    const auto fillStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    const auto fillDeferredRecordMs = deferredRecordMs;
    ++fills;
    if (recorder.PendingWriteOverlaps(address, bytes)) {
        bool sync = alwaysSync || state->CopiedWriterOverlaps(address, bytes);
        if (!sync && Graphics::Recorder::PendingCompletionLabels() != 0) {
            sync = recorder.CompletionLabelIn(address, bytes);
            if (sync) ++fillCompletionSyncs;
        }
        if (sync) {
            ++synced;
            const auto syncStart = std::chrono::steady_clock::now();
            Graphics::Recorder::CountSync(4);
            recorder.SyncThrough(address, bytes);
            syncedMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - syncStart).count();
            import = Graphics::HostImportFor(context, address, bytes);
            if (import == nullptr) import = Graphics::HostImportJoinedFor(context, address, bytes);
            if (import == nullptr) return false;
        } else {
            ++ordered;
        }
    }
    if (profile) {
        const auto now = std::chrono::steady_clock::now();
        if (now - lastReport > std::chrono::seconds(10)) {
            lastReport = now;
            AgcDriver::ProfilePrint_nid_no_patch("[fill-sync] fills (cumulative): %llu synced (%llu with a completion label pending) waited %.0f ms, %llu ordered by barrier, %llu with no pending write; phases ms: decide %.0f record %.0f defer %.0f notes %.0f; %llu deferred past the open pass; %llu uniform, %llu pattern (%llu doubling steps in place; pattern buffers reused %llu, made %llu); %llu repeated fills elided (%.0f MiB)\n", static_cast<unsigned long long>(synced), static_cast<unsigned long long>(fillCompletionSyncs), syncedMs, static_cast<unsigned long long>(ordered), static_cast<unsigned long long>(fills - synced - ordered), decideMs, recordMs, deferMs, notesMs, static_cast<unsigned long long>(deferredFills), static_cast<unsigned long long>(uniformFills), static_cast<unsigned long long>(patternFills), static_cast<unsigned long long>(doublingSteps), static_cast<unsigned long long>(patternBuffersReused), static_cast<unsigned long long>(patternBuffersMade), static_cast<unsigned long long>(elidedFills), static_cast<double>(elidedBytes) / 1048576.0);
        }
    }
    auto phaseStart = fillStart;
    auto phaseDeferredRecordMs = fillDeferredRecordMs;
    const auto phase = [&](double& total) {
        if (!profile) return;
        const auto now = std::chrono::steady_clock::now();
        total += std::chrono::duration<double, std::milli>(now - phaseStart).count() - (deferredRecordMs - phaseDeferredRecordMs);
        phaseStart = now;
        phaseDeferredRecordMs = deferredRecordMs;
    };
    phase(decideMs);
    using CommandClass = Graphics::Recorder::CommandClass;
    recorder.FlushKeyStoresOverlapping(address, bytes);
    const bool uniform = pattern[0] == pattern[1] && pattern[1] == pattern[2] && pattern[2] == pattern[3];
    const std::array<std::uint32_t, 4> patternWords{pattern[0], pattern[1], pattern[2], pattern[3]};
    static const bool elideRepeats = std::getenv("APS5_NO_FILL_ELISION") == nullptr;
    const auto importSerial = elideRepeats ? Graphics::HostImportSerial(context, address, bytes, false) : 0;
    const auto unwatchSerial = GuestMemory::UnwatchSerial();
    if (elideRepeats) {
        const auto found = state->repeatedFills.find(address);
        if (found != state->repeatedFills.end() && found->second.bytes == bytes && found->second.pattern == patternWords && found->second.importSerial == importSerial && found->second.unwatchSerial == unwatchSerial && !Graphics::LeaseWorkPending() && GuestMemory::CollectWritesUncached(address, bytes) != 0 && GuestMemory::UnchangedSince(address, bytes, found->second.generation)) {
            ++elidedFills;
            elidedBytes += bytes;
            found->second.generation = GuestMemory::MarkWritten(address, bytes);
            phase(notesMs);
            return true;
        }
    }
    std::shared_ptr<Graphics::DeviceBuffer> patternBuffer;
    if (!uniform && !chainInPlace) {
        auto& buffers = state->patternBuffers;
        const auto found = std::find_if(buffers.begin(), buffers.end(), [&](const auto& entry) { return entry.first == patternWords; });
        if (found != buffers.end()) {
            patternBuffer = found->second;
            std::rotate(found, std::next(found), buffers.end());
            ++patternBuffersReused;
        } else {
            patternBuffer = std::make_shared<Graphics::DeviceBuffer>(context, PatternBufferBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
            auto seed = std::make_shared<Graphics::Buffer>(context, 16, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
            std::memcpy(seed->Bytes().data(), pattern.data(), 16);
            recorder.Keep(seed);
            const auto chain = recorder.Commands(Graphics::PassBreak::Fill);
            const auto copyBuffer = context.Resolved(&Graphics::DeviceFunctions::cmdCopyBuffer, "vkCmdCopyBuffer");
            const VkBufferCopy first{0, 0, 16};
            copyBuffer(chain, seed->Handle(), patternBuffer->Handle(), 1, &first);
            for (std::size_t done = 16; done < PatternBufferBytes; done *= 2) {
                Graphics::RecordMemoryBarrier(context, chain, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
                const VkBufferCopy copy{0, done, done};
                copyBuffer(chain, patternBuffer->Handle(), patternBuffer->Handle(), 1, &copy);
            }
            Graphics::RecordMemoryBarrier(context, chain, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            if (buffers.size() >= PatternBuffersKept) buffers.erase(buffers.begin());
            buffers.emplace_back(patternWords, patternBuffer);
            ++patternBuffersMade;
        }
        recorder.Keep(patternBuffer);
    }
    recorder.FlushStoresOverlapping(address, bytes);
    const auto offset = Graphics::HostImportOffset(*import, address);
    const auto target = import->buffer;
    std::vector<VkBufferCopy> patternCopies;
    if (!uniform && patternBuffer != nullptr) {
        for (std::size_t done = 0; done < bytes; done += PatternBufferBytes) patternCopies.push_back({0, offset + done, std::min(PatternBufferBytes, bytes - done)});
    }
    const auto record = [address, bytes, offset, target, uniform, patternWords, patternBuffer, patternCopies](const Graphics::Context& context, Graphics::Recorder& on) {
        VkAccessFlags covered = 0;
        VkPipelineStageFlags coveredStages = 0;
        const auto commands = on.Commands(Graphics::PassBreak::Fill, &covered, &coveredStages);
        const auto timing = on.BeginGpuTiming(CommandClass::Fill);
        if (Graphics::Recorder::BarrierValidate()) {
            const std::pair<std::uint64_t, std::uint64_t> range{address, address + bytes};
            on.NoteAccess(CommandClass::Fill, Graphics::Recorder::Access{{}, std::span(&range, 1), {}, VK_PIPELINE_STAGE_TRANSFER_BIT});
        }
        const bool transferStageCovered = (coveredStages & (VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT)) != 0;
        if (transferStageCovered && (covered & VK_ACCESS_TRANSFER_WRITE_BIT) != 0 && Graphics::Recorder::MergeBarriers()) {
            Graphics::Recorder::CountMerged(CommandClass::Fill);
        } else {
            Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
            Graphics::Recorder::CountBarriers(CommandClass::Fill);
        }
        if (uniform) {
            ++uniformFills;
            context.Resolved(&Graphics::DeviceFunctions::cmdFillBuffer, "vkCmdFillBuffer")(commands, target, offset, bytes, patternWords[0]);
        } else if (patternBuffer != nullptr) {
            ++patternFills;
            context.Resolved(&Graphics::DeviceFunctions::cmdCopyBuffer, "vkCmdCopyBuffer")(commands, patternBuffer->Handle(), target, static_cast<std::uint32_t>(patternCopies.size()), patternCopies.data());
        } else {
            ++patternFills;
            auto seed = std::make_shared<Graphics::Buffer>(context, 16, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
            std::memcpy(seed->Bytes().data(), patternWords.data(), 16);
            on.Keep(seed);
            const VkBufferCopy first{0, offset, 16};
            const auto copyBuffer = context.Resolved(&Graphics::DeviceFunctions::cmdCopyBuffer, "vkCmdCopyBuffer");
            copyBuffer(commands, seed->Handle(), target, 1, &first);
            for (std::size_t done = 16; done < bytes;) {
                const auto chunk = std::min(done, bytes - done);
                Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
                Graphics::Recorder::CountBarriers(CommandClass::Fill);
                const VkBufferCopy copy{offset, offset + done, chunk};
                copyBuffer(commands, target, target, 1, &copy);
                done += chunk;
                ++doublingSteps;
            }
        }
        constexpr VkAccessFlags filledAccess = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_HOST_READ_BIT;
        Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, filledAccess);
        Graphics::Recorder::CountBarriers(CommandClass::Fill);
        on.EndGpuTiming(timing, bytes);
        on.MarkCovered(filledAccess);
    };
    static const bool deferFills = std::getenv("APS5_PASS_DEFER_FILLS") != nullptr;
    const std::pair<std::uint64_t, std::uint64_t> filled{address, address + bytes};
    const bool deferred = deferFills && (uniform || patternBuffer != nullptr) && recorder.RenderPassOpen() && !Graphics::Recorder::BarrierValidate() && !Graphics::Recorder::GpuTimingEnabled() && !DirectMemoryAliased_nid_postfix(static_cast<std::uintptr_t>(address), bytes) && !Graphics::StorageTexture::AnyLiveOverlaps(std::span(&filled, 1)) && recorder.DeferPastPass(filled, [context, record](Graphics::Recorder& after) {
        const auto start = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        record(context, after);
        if (!profile) return;
        const auto spent = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        recordMs += spent;
        deferredRecordMs += spent;
    });
    if (!deferred) record(context, recorder);
    if (deferred) ++deferredFills;
    phase(deferred ? deferMs : recordMs);
    if (uniform) recorder.NotePendingWordFill(address, bytes, pattern[0]);
    else recorder.NotePendingWrite(address, bytes);
    const auto generation = GuestMemory::MarkWritten(address, bytes);
    if (elideRepeats && generation != 0) {
        constexpr std::size_t RepeatedFillsKept = 256;
        if (state->repeatedFills.size() >= RepeatedFillsKept && !state->repeatedFills.contains(address)) state->repeatedFills.clear();
        state->repeatedFills[address] = {bytes, patternWords, generation, importSerial, unwatchSerial};
    }
    phase(notesMs);
    return true;
}

namespace {

std::atomic<std::uint64_t> copiesVerified{0}, copySourceChanged{0}, copyDestinationChanged{0}, copyReaderMissed{0};
std::atomic<std::uint64_t> copiesAliased{0}, copyAliasCreated{0}, copyAliasNoSource{0}, copyAliasShape{0}, copyAliasRefused{0};

bool CopyAliasDisabled() {
    static const bool disabled = std::getenv("APS5_NO_COPY_ALIAS") != nullptr;
    return disabled;
}

struct AliasPlan {
    std::shared_ptr<Graphics::StorageTexture> from;
    std::shared_ptr<Graphics::StorageTexture> to;
    const char* refusal = nullptr;
};

AliasPlan PlanAlias(const Graphics::Context& context, std::uint64_t destination, std::uint64_t source, std::size_t bytes) {
    AliasPlan plan;
    plan.from = Graphics::StorageTexture::FindLive(source, bytes);
    if (plan.from == nullptr) {
        plan.refusal = "no source";
        return plan;
    }
    if (!plan.from->ImageCoversGuestBytes()) {
        plan.refusal = "image byte coverage";
        return plan;
    }
    plan.to = Graphics::StorageTexture::FindLive(destination, bytes);
    plan.refusal = Graphics::StorageTexture::CopyRefusal(context, plan.to.get(), *plan.from, destination);
    return plan;
}

bool AliasCopy(const Graphics::Context& context, std::uint64_t destination, std::uint64_t source, std::size_t bytes) {
    if (CopyAliasDisabled()) return false;
    auto plan = PlanAlias(context, destination, source, bytes);
    if (plan.from == nullptr) {
        copyAliasNoSource.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    if (plan.refusal != nullptr) {
        if (plan.to != nullptr && !plan.to->SameSurfaceShape(*plan.from)) {
            copyAliasShape.fetch_add(1, std::memory_order_relaxed);
        } else {
            static std::atomic<int> reported{0};
            if (reported.fetch_add(1) < 8) WriteLogLine(stderr, "[copy] image copy 0x%llx -> 0x%llx (0x%zx bytes) refused: %s\n", static_cast<unsigned long long>(source), static_cast<unsigned long long>(destination), bytes, plan.refusal);
            copyAliasRefused.fetch_add(1, std::memory_order_relaxed);
        }
        return false;
    }
    if (plan.to == nullptr) {
        auto resource = plan.from->Descriptor();
        resource.baseAddress = destination;
        resource.dccAddress = 0;
        plan.to = Graphics::CachedStorageSurface(context, resource);
        copyAliasCreated.fetch_add(1, std::memory_order_relaxed);
    }
    const char* refusal = nullptr;
    if (!plan.to->CopyFrom(*plan.from, refusal)) throw std::runtime_error(std::string("AGC graphics: an image copy its check allowed was refused: ") + refusal);
    copiesAliased.fetch_add(1, std::memory_order_relaxed);
    return true;
}

bool AliasCopyPossible(const Graphics::Context& context, std::uint64_t destination, std::uint64_t source, std::size_t bytes) {
    return !CopyAliasDisabled() && PlanAlias(context, destination, source, bytes).refusal == nullptr;
}

}

VulkanDevice::CopyVerification VulkanDevice::CopyVerifyCounts() {
    return {copiesVerified.load(std::memory_order_relaxed), copySourceChanged.load(std::memory_order_relaxed), copyDestinationChanged.load(std::memory_order_relaxed), copyReaderMissed.load(std::memory_order_relaxed)};
}

namespace {
std::atomic<std::uint64_t> computePipelinesCreated{0};
std::atomic<std::uint64_t> computePipelinesCreatedLocked{0};
std::atomic<std::uint64_t> computePipelinesCreatedAhead{0};
std::atomic<std::uint64_t> computePipelinesBackgroundFallbacks{0};
std::atomic<std::uint64_t> computePipelinesJoined{0};
std::atomic<void (*)(bool)> computeCreateHookForTest{nullptr};

struct ColdIndirectStats {
    std::atomic<std::uint64_t> checked{0};
    std::atomic<std::uint64_t> emptySkipped{0};
    std::atomic<std::uint64_t> nonEmpty{0};
    std::atomic<std::uint64_t> unreadable{0};
    std::atomic<std::uint64_t> checkNanoseconds{0};
};

ColdIndirectStats& ColdIndirect() {
    static ColdIndirectStats stats;
    return stats;
}
std::atomic<std::uint64_t> windowSelectDispatches{0};
std::atomic<std::uint64_t> splitWaveDispatches{0};
}

std::uint64_t VulkanDevice::WindowSelectDispatches() {
    return windowSelectDispatches.load(std::memory_order_relaxed);
}

std::uint64_t VulkanDevice::SplitWaveDispatches() {
    return splitWaveDispatches.load(std::memory_order_relaxed);
}

VulkanDevice::ComputePipelineCreation VulkanDevice::ComputePipelineCounts() {
    return {computePipelinesCreated.load(std::memory_order_relaxed), computePipelinesCreatedLocked.load(std::memory_order_relaxed), computePipelinesCreatedAhead.load(std::memory_order_relaxed), computePipelinesBackgroundFallbacks.load(std::memory_order_relaxed), computePipelinesJoined.load(std::memory_order_relaxed)};
}

std::vector<VulkanDevice::ComputeBuildInFlight> VulkanDevice::ComputeBuildsInFlight() const {
    std::vector<ComputeBuildInFlight> builds;
    {
        std::lock_guard pipelines(state->computePipelinesMutex);
        builds.reserve(state->computePipelinesBuilding.size());
        for (const auto& [key, build] : state->computePipelinesBuilding) builds.push_back({build.program, build.words, build.started, build.background});
    }
    std::ranges::sort(builds, {}, &ComputeBuildInFlight::started);
    return builds;
}

void VulkanDevice::SetComputeCreateHookForTest(void (*hook)(bool)) {
    computeCreateHookForTest.store(hook, std::memory_order_release);
}

namespace {
std::atomic<std::uint64_t> graphicsLibrariesQueued{0};
std::atomic<std::uint64_t> graphicsLibrariesBuiltAhead{0};
std::atomic<std::uint64_t> graphicsLibrariesTakenOver{0};
}

VulkanDevice::GraphicsLibraryVisits VulkanDevice::GraphicsLibraryVisitCounts() {
    return {graphicsLibrariesQueued.load(std::memory_order_relaxed), graphicsLibrariesBuiltAhead.load(std::memory_order_relaxed), graphicsLibrariesTakenOver.load(std::memory_order_relaxed)};
}

VulkanDevice::ColdIndirectCheck VulkanDevice::ColdIndirectCounts() {
    const auto& stats = ColdIndirect();
    return {
        stats.checked.load(std::memory_order_relaxed),
        stats.emptySkipped.load(std::memory_order_relaxed),
        stats.nonEmpty.load(std::memory_order_relaxed),
        stats.unreadable.load(std::memory_order_relaxed),
        static_cast<double>(stats.checkNanoseconds.load(std::memory_order_relaxed)) / 1e6,
    };
}

VulkanDevice::ColdIndirectResult VulkanDevice::CheckColdIndirectArguments(std::uint64_t arguments, std::array<std::uint32_t, 3>& counts) {
    auto& stats = ColdIndirect();
    stats.checked.fetch_add(1, std::memory_order_relaxed);
    const auto started = std::chrono::steady_clock::now();
    const auto finish = [&](ColdIndirectResult result) {
        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started).count();
        if (ns > 0) stats.checkNanoseconds.fetch_add(static_cast<std::uint64_t>(ns), std::memory_order_relaxed);
        if (result == ColdIndirectResult::Empty) stats.emptySkipped.fetch_add(1, std::memory_order_relaxed);
        else if (result == ColdIndirectResult::NonEmpty) stats.nonEmpty.fetch_add(1, std::memory_order_relaxed);
        else stats.unreadable.fetch_add(1, std::memory_order_relaxed);
        return result;
    };
    constexpr std::size_t bytes = sizeof(std::uint32_t) * 3u;
    if (arguments == 0 || arguments % 4u != 0 || arguments > std::numeric_limits<std::uint64_t>::max() - bytes) return finish(ColdIndirectResult::Unreadable);
    if (!GuestMemory::Accessible(reinterpret_cast<const void*>(arguments), bytes)) return finish(ColdIndirectResult::Unreadable);
    const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::IndirectArguments);
    static_cast<void>(Graphics::FlushDepthPlanes(arguments, bytes));
    {
        GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Indirect);
        std::lock_guard gpuLock(GuestMemory::GpuMutex());
        if (state->recorder == nullptr || Graphics::Recorder::Active() != state->recorder.get()) return finish(ColdIndirectResult::Unreadable);
        Graphics::FinishLeaseWork();
        state->recorder->FlushKeyStoresOverlapping(arguments, bytes);
        state->recorder->FlushStoresOverlapping(arguments, bytes);
    }
    GuestMemory::FlushGpuWrites(arguments, bytes);
    {
        GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Indirect);
        std::lock_guard gpuLock(GuestMemory::GpuMutex());
        if (state->recorder == nullptr || Graphics::Recorder::Active() != state->recorder.get()) return finish(ColdIndirectResult::Unreadable);
        if (Graphics::LeaseWorkPending()) Graphics::FinishLeaseWork();
        const bool shadowed = Graphics::AnyShadowedOverlaps(arguments, bytes) && Graphics::PublishShadow(arguments, bytes, Graphics::PublishScope::Whole, Graphics::PublishReason::Hook) != 0;
        bool published = false;
        const bool stored = Graphics::StorageTexture::FlushPending(arguments, bytes, nullptr, "cold indirect dispatch arguments", Graphics::PublishScope::Whole, &published);
        state->recorder->FlushKeyStoresOverlapping(arguments, bytes);
        state->recorder->FlushStoresOverlapping(arguments, bytes);
        if (shadowed || stored || published || state->recorder->GuestWritesPendingIn(arguments, bytes) || state->CopiedWriterOverlaps(arguments, bytes)) {
            Graphics::Recorder::CountSync(2);
            state->recorder->SyncThrough(arguments, bytes, true);
            if (state->recorder == nullptr || Graphics::Recorder::Active() != state->recorder.get()) return finish(ColdIndirectResult::Unreadable);
        }
        const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> range{{{arguments, arguments + bytes}}};
        if (Graphics::LeaseWorkPending() || Graphics::AnyShadowedOverlaps(arguments, bytes) || Graphics::DepthSurfacePendingResultsOverlap(arguments, bytes) || Graphics::StorageTexture::AnyPendingOverlaps(range) || state->CopiedWriterOverlaps(arguments, bytes) || state->recorder->GuestWritesPendingIn(arguments, bytes)) {
            return finish(ColdIndirectResult::Unreadable);
        }
        if (GuestMemory::CopyMapped(arguments, std::as_writable_bytes(std::span(counts))) != GuestMemory::Compare::Equal) {
            return finish(ColdIndirectResult::Unreadable);
        }
    }
    return finish((counts[0] == 0 || counts[1] == 0 || counts[2] == 0) ? ColdIndirectResult::Empty : ColdIndirectResult::NonEmpty);
}

VulkanDevice::CopyAliasing VulkanDevice::CopyAliasCounts() {
    return {copiesAliased.load(std::memory_order_relaxed), copyAliasCreated.load(std::memory_order_relaxed), copyAliasNoSource.load(std::memory_order_relaxed), copyAliasShape.load(std::memory_order_relaxed), copyAliasRefused.load(std::memory_order_relaxed)};
}

bool VulkanDevice::completionStoresOver(std::uint64_t address, std::size_t bytes) const {
    static const bool alwaysSync = std::getenv("APS5_COPY_SYNC") != nullptr;
    if (alwaysSync || state->CopiedWriterOverlaps(address, bytes)) return true;
    return Graphics::Recorder::PendingCompletionLabels() != 0 && state->recorder->CompletionLabelIn(address, bytes);
}

bool VulkanDevice::copyWaitsOnCompletions(std::uint64_t address, std::size_t bytes) const {
    return state->recorder->PendingWriteOverlaps(address, bytes) && completionStoresOver(address, bytes);
}

bool VulkanDevice::GpuCopyPossible(std::uint64_t destination, std::uint64_t source, std::size_t bytes) const {
    if (!state->recorder || bytes == 0 || copyWaitsOnCompletions(source, bytes) || copyWaitsOnCompletions(destination, bytes)) return false;
    const auto context = graphicsContext();
    if (AliasCopyPossible(context, destination, source, bytes)) return true;
    return Graphics::HostImportFor(context, destination, bytes) != nullptr && Graphics::HostImportFor(context, source, bytes) != nullptr;
}

VulkanDevice::CopyOutcome VulkanDevice::CopyBuffer(std::uint64_t destination, std::uint64_t source, std::size_t bytes, std::size_t cpuMax, std::size_t gpuMax, std::size_t knownMax, std::uint64_t programAddress, std::uint32_t queue, const CopyWriterNote& noteWriter) {
    CopyOutcome outcome{2, false, 0, CopyOutcome::None, false, false, 0, 0, 0, 0, false};
    if (!state->recorder || bytes == 0) return outcome;
    auto& recorder = *state->recorder;
    static const bool waitForSource = std::getenv("APS5_COPY_WAIT_SOURCE") != nullptr;
    static const bool verify = std::getenv("APS5_COPY_VERIFY") != nullptr;
    const auto completionStoreOverlaps = [&](std::uint64_t address) { return completionStoresOver(address, bytes); };
    bool settledBySignal = false;
    const auto refusal = [&]() -> int {
        settledBySignal = false;
        if (bytes > cpuMax) return CopyOutcome::Size;
        const std::array<std::pair<std::uint64_t, std::uint64_t>, 2> ranges{{{source, source + bytes}, {destination, destination + bytes}}};
        if (Graphics::StorageTexture::AnyPendingOverlaps(ranges)) return CopyOutcome::Image;
        if (Graphics::AnyShadowedOverlaps(ranges)) return CopyOutcome::Shadow;
        if (recorder.PendingWriteOverlaps(source, bytes)) {
            if (!recorder.PendingWriteSettled(source, bytes)) return CopyOutcome::SourcePending;
            if (completionStoreOverlaps(source) || recorder.PendingLabelIn(source, bytes)) return CopyOutcome::SourceUnsettled;
            settledBySignal = true;
        }
        if (recorder.PendingWriteOverlaps(destination, bytes)) {
            static const bool strict = std::getenv("APS5_COPY_DESTINATION_STRICT") != nullptr;
            if (strict || !recorder.PendingWriteSettled(destination, bytes)) return CopyOutcome::DestinationPending;
            if (completionStoreOverlaps(destination)) return CopyOutcome::DestinationUnsettled;
        }
        if (recorder.PendingLabelIn(destination, bytes)) return CopyOutcome::Label;
        if (Graphics::Recorder::ReadTracking() ? recorder.PendingReadOverlaps(destination, bytes) : !recorder.Idle()) return CopyOutcome::Reader;
        return CopyOutcome::None;
    };
    outcome.reason = refusal();
    if (outcome.reason == CopyOutcome::SourcePending && waitForSource && queue != 0) {
        if (const auto info = recorder.DescribePendingWrite(source, bytes); info.has_value() && !info->open && info->batchesToFinish == 1) {
            const auto waitStart = std::chrono::steady_clock::now();
            Graphics::Recorder::CountSync(4);
            recorder.SyncThrough(source, bytes, true);
            outcome.waitedForSource = true;
            outcome.waitMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - waitStart).count();
            outcome.reason = refusal();
        }
    }
    if (outcome.reason == CopyOutcome::None) {
        std::vector<std::byte> expected;
        if (verify) expected.assign(reinterpret_cast<const std::byte*>(source), reinterpret_cast<const std::byte*>(source) + bytes);
        if (const auto width = GuestMemory::LabelStoreWidth(destination, bytes); width != 0) {
            std::array<std::byte, sizeof(std::uint64_t)> copied{};
            std::memcpy(copied.data(), reinterpret_cast<const void*>(source), bytes);
            GuestMemory::StoreOwnLabels(destination, std::span(copied).first(bytes), width);
        } else GuestMemory::StoreOwnBytes(destination, bytes, [&] { std::memcpy(reinterpret_cast<void*>(destination), reinterpret_cast<const void*>(source), bytes); });
        outcome.path = 0;
        outcome.sourceSettledBySignal = settledBySignal;
        if (verify) {
            if (const auto reader = recorder.DescribePendingRead(destination, bytes); reader.has_value() && !reader->signaled) copyReaderMissed.fetch_add(1, std::memory_order_relaxed);
            Graphics::Recorder::CountSync(4);
            recorder.Sync();
            copiesVerified.fetch_add(1, std::memory_order_relaxed);
            if (GuestMemory::Accessible(reinterpret_cast<const void*>(source), bytes) && std::memcmp(expected.data(), reinterpret_cast<const void*>(source), bytes) != 0) copySourceChanged.fetch_add(1, std::memory_order_relaxed);
            if (GuestMemory::Accessible(reinterpret_cast<const void*>(destination), bytes) && std::memcmp(expected.data(), reinterpret_cast<const void*>(destination), bytes) != 0) copyDestinationChanged.fetch_add(1, std::memory_order_relaxed);
        }
        return outcome;
    }
    if (outcome.reason == CopyOutcome::Reader) {
        if (const auto reader = recorder.DescribePendingRead(destination, bytes)) {
            outcome.readerSerial = reader->serial;
            outcome.readerQueue = reader->queue;
            outcome.readerKind = static_cast<int>(reader->kind);
            outcome.readerOpen = reader->open;
        }
    }
    const auto context = graphicsContext();
    const bool waitSource = copyWaitsOnCompletions(source, bytes);
    const bool waitDestination = copyWaitsOnCompletions(destination, bytes);
    if (waitSource || waitDestination) {
        outcome.synced = true;
        const auto syncStart = std::chrono::steady_clock::now();
        if (waitSource) {
            Graphics::Recorder::CountSync(4);
            recorder.SyncThrough(source, bytes);
        }
        if (waitDestination) {
            Graphics::Recorder::CountSync(4);
            recorder.SyncThrough(destination, bytes);
        }
        outcome.syncMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - syncStart).count();
    }
    if (AliasCopy(context, destination, source, bytes)) {
        noteWriter({}, 0);
        recorder.NotePendingWrite(destination, bytes);
        Graphics::StorageTexture::FlushPending(destination, bytes, nullptr, "buffer copy destination", Graphics::PublishScope::Whole);
        outcome.path = 3;
        return outcome;
    }
    if (bytes > gpuMax) {
        outcome.path = 8;
        return outcome;
    }
    Graphics::StorageTexture::FlushPending(source, bytes, nullptr, "buffer copy source", Graphics::PublishScope::Whole);
    Graphics::StorageTexture::FlushPending(destination, bytes, nullptr, "buffer copy destination", Graphics::PublishScope::PartialUnits);
    const Graphics::HostImport* destinationImport = Graphics::HostImportFor(context, destination, bytes);
    const Graphics::HostImport* sourceImport = destinationImport != nullptr ? Graphics::HostImportFor(context, source, bytes) : nullptr;
    if (destinationImport == nullptr || sourceImport == nullptr) return outcome;
    using CommandClass = Graphics::Recorder::CommandClass;
    recorder.FlushKeyStoresOverlapping(source, bytes);
    recorder.FlushKeyStoresOverlapping(destination, bytes);
    recorder.FlushStoresOverlapping(source, bytes);
    recorder.FlushStoresOverlapping(destination, bytes);
    VkAccessFlags covered = 0;
    VkPipelineStageFlags coveredStages = 0;
    const auto commands = recorder.Commands(Graphics::PassBreak::Copy, &covered, &coveredStages);
    const auto classTiming = recorder.BeginGpuTiming(CommandClass::Copy);
    if (Graphics::Recorder::BarrierValidate()) {
        const std::pair<std::uint64_t, std::uint64_t> read{source, source + bytes}, written{destination, destination + bytes};
        recorder.NoteAccess(CommandClass::Copy, Graphics::Recorder::Access{std::span(&read, 1), std::span(&written, 1), {}, VK_PIPELINE_STAGE_TRANSFER_BIT});
    }
    constexpr VkAccessFlags transferAccess = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    const bool transferStageCovered = (coveredStages & (VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT)) != 0;
    if (transferStageCovered && (covered & transferAccess) == transferAccess && Graphics::Recorder::MergeBarriers()) {
        Graphics::Recorder::CountMerged(CommandClass::Copy);
    } else {
        Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT, transferAccess);
        Graphics::Recorder::CountBarriers(CommandClass::Copy);
    }
    const auto gpuTiming = recorder.BeginGpuTiming(programAddress);
    const VkBufferCopy region{Graphics::HostImportOffset(*sourceImport, source), Graphics::HostImportOffset(*destinationImport, destination), bytes};
    context.Resolved(&Graphics::DeviceFunctions::cmdCopyBuffer, "vkCmdCopyBuffer")(commands, sourceImport->buffer, destinationImport->buffer, 1, &region);
    recorder.EndGpuTiming(gpuTiming, bytes);
    constexpr VkAccessFlags copiedAccess = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_HOST_READ_BIT;
    Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, copiedAccess);
    Graphics::Recorder::CountBarriers(CommandClass::Copy);
    recorder.EndGpuTiming(classTiming, bytes);
    recorder.MarkCovered(copiedAccess);
    recorder.NotePendingRead(source, bytes, Graphics::Recorder::ReadKind::CopySource);
    GuestMemory::MarkWritten(destination, bytes);
    recorder.NotePendingWrite(destination, bytes);
    const auto generation = GuestMemory::MarkWritten(destination, bytes);
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> sourceRange{{{source, source + bytes}}};
    const bool sourceCurrent = bytes <= knownMax && generation != 0 && !recorder.PendingWriteOverlaps(source, bytes) && !recorder.PendingLabelIn(source, bytes) && !completionStoreOverlaps(source) && !Graphics::StorageTexture::AnyPendingOverlaps(sourceRange) && !Graphics::AnyShadowedOverlaps(sourceRange);
    noteWriter(sourceCurrent ? std::span(reinterpret_cast<const std::byte*>(source), bytes) : std::span<const std::byte>{}, sourceCurrent ? generation : 0);
    recorder.NotePendingWrite(destination, bytes);
    outcome.path = 1;
    return outcome;
}

void* VulkanDevice::Window() const {
    return state->window;
}

void VulkanDevice::Resize(std::uint32_t width, std::uint32_t height) {
    APS5_LOG_OUT_DEBUG("Resize requested=%ux%u current=%ux%u", width, height, state->extent.width, state->extent.height);
    require(state->swapchain != VK_NULL_HANDLE, "cannot resize an unavailable swapchain");
    if (width == 0 || height == 0) {
        state->extent = {0, 0};
        return;
    }
    if (state->extent.width == width && state->extent.height == height) return;
    recreateSwapchain(width, height, false);
}

void VulkanDevice::recreateSwapchain(std::uint32_t width, std::uint32_t height, bool force) {
    VkSurfaceCapabilitiesKHR surface{};
    check(state->InstanceFunction<PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR>("vkGetPhysicalDeviceSurfaceCapabilitiesKHR")(state->physical, state->surface, &surface), "vkGetPhysicalDeviceSurfaceCapabilitiesKHR resize");
    if (surface.currentExtent.width != std::numeric_limits<std::uint32_t>::max()) {
        width = surface.currentExtent.width;
        height = surface.currentExtent.height;
        if (width == 0 || height == 0) {
            WaitIdle();
            state->extent = {0, 0};
            return;
        }
        if (!force && state->extent.width == width && state->extent.height == height) return;
    }
    WaitIdle();
    refreshSurfaceFormats();
    if (state->surfaceColorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT) {
        const bool offered = std::any_of(state->surfaceFormats.begin(), state->surfaceFormats.end(), [&](const VkSurfaceFormatKHR& format) { return format.format == state->surfaceFormat && format.colorSpace == state->surfaceColorSpace; });
        if (!offered || !AgcDriver::CurrentHostHdr().available) useSurfaceFormat({VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR});
    }
    require(width >= surface.minImageExtent.width && width <= surface.maxImageExtent.width && height >= surface.minImageExtent.height && height <= surface.maxImageExtent.height, "unsupported resized output extent");
    require((surface.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) != 0 && (surface.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) != 0 && (surface.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) != 0, "resized surface capabilities are unsupported");
    VkSwapchainCreateInfoKHR create{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    create.surface = state->surface;
    create.minImageCount = AgcDriver::SwapchainImageCount(surface);
    create.imageFormat = state->surfaceFormat;
    create.imageColorSpace = state->surfaceColorSpace;
    create.imageExtent = {width, height};
    create.imageArrayLayers = 1;
    create.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    create.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    create.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    create.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    create.presentMode = state->presentMode;
    create.oldSwapchain = state->swapchain;
    state->retiredSwapchains.reserve(state->retiredSwapchains.size() + 1);
    VkSwapchainKHR replacement = VK_NULL_HANDLE;
    check(state->DeviceFunction<PFN_vkCreateSwapchainKHR>("vkCreateSwapchainKHR")(state->device, &create, nullptr, &replacement), "vkCreateSwapchainKHR resize");
    state->retiredSwapchains.push_back({state->swapchain, std::move(state->rendered)});
    state->swapchain = replacement;
    state->extent = create.imageExtent;
    auto getImages = state->DeviceFunction<PFN_vkGetSwapchainImagesKHR>("vkGetSwapchainImagesKHR");
    std::uint32_t count = 0;
    check(getImages(state->device, replacement, &count, nullptr), "vkGetSwapchainImagesKHR resize");
    state->images.resize(count);
    check(getImages(state->device, replacement, &count, state->images.data()), "vkGetSwapchainImagesKHR resize");
    state->images.resize(count);
    state->rendered.assign(count, VK_NULL_HANDLE);
    if (state->surfaceColorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT) setHdrMetadata();
    APS5_LOG_OUT_DEBUG("Resize complete swapchain=%p extent=%ux%u images=%u", reinterpret_cast<void*>(state->swapchain), state->extent.width, state->extent.height, count);
}

void VulkanDevice::refreshSurfaceFormats() {
    const auto getFormats = state->InstanceFunction<PFN_vkGetPhysicalDeviceSurfaceFormatsKHR>("vkGetPhysicalDeviceSurfaceFormatsKHR");
    const auto displayGeneration = AgcDriver::CurrentHostHdr().displayGeneration;
    std::uint32_t count = 0;
    check(getFormats(state->physical, state->surface, &count, nullptr), "vkGetPhysicalDeviceSurfaceFormatsKHR");
    std::vector<VkSurfaceFormatKHR> formats(count);
    check(getFormats(state->physical, state->surface, &count, formats.data()), "vkGetPhysicalDeviceSurfaceFormatsKHR");
    formats.resize(count);
    constexpr VkFormatFeatureFlags target = VK_FORMAT_FEATURE_BLIT_DST_BIT | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT;
    std::erase_if(formats, [&](const VkSurfaceFormatKHR& format) {
        if (format.colorSpace != VK_COLOR_SPACE_HDR10_ST2084_EXT) return false;
        VkFormatProperties properties{};
        graphicsContext().formatProperties(state->physical, format.format, &properties);
        return (properties.optimalTilingFeatures & target) != target;
    });
    state->surfaceFormats = std::move(formats);
    state->surfaceDisplayGeneration = displayGeneration;
    constexpr VkFormatFeatureFlags scalerSource = VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    const std::array<VkFormat, 2> pqTexels{VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_FORMAT_A2R10G10B10_UNORM_PACK32};
    const bool sources = std::all_of(pqTexels.begin(), pqTexels.end(), [&](VkFormat format) {
        VkFormatProperties properties{};
        graphicsContext().formatProperties(state->physical, format, &properties);
        return (properties.optimalTilingFeatures & scalerSource) == scalerSource;
    });
    AgcDriverSetSurfaceHdr10_nid_postfix(state->swapchainColorSpaces && state->hdrMetadata && sources && Hdr10SurfaceFormat(state->surfaceFormats, VK_FORMAT_UNDEFINED).has_value());
}

void VulkanDevice::setHdrMetadata() {
    const auto host = AgcDriver::CurrentHostHdr();
    state->metadataGeneration = host.generation;
    require(host.available && state->hdrMetadata && state->surfaceColorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT && state->swapchain != VK_NULL_HANDLE, "HDR metadata needs HDR output, an HDR10 swapchain and VK_EXT_hdr_metadata");
    VkHdrMetadataEXT metadata{VK_STRUCTURE_TYPE_HDR_METADATA_EXT};
    metadata.displayPrimaryRed = {0.708f, 0.292f};
    metadata.displayPrimaryGreen = {0.170f, 0.797f};
    metadata.displayPrimaryBlue = {0.131f, 0.046f};
    metadata.whitePoint = {0.3127f, 0.3290f};
    metadata.maxLuminance = host.display.maxLuminance;
    metadata.minLuminance = host.display.minLuminance;
    metadata.maxContentLightLevel = PqToSdrWhiteNits(host);
    metadata.maxFrameAverageLightLevel = std::min(host.display.maxFullFrameLuminance, metadata.maxContentLightLevel);
    state->DeviceFunction<PFN_vkSetHdrMetadataEXT>("vkSetHdrMetadataEXT")(state->device, 1, &state->swapchain, &metadata);
    std::fprintf(stderr, "[videoout] HDR metadata: mastering %.1f to %.4f nits, MaxCLL %.1f nits, MaxFALL %.1f nits\n", metadata.maxLuminance, metadata.minLuminance, metadata.maxContentLightLevel, metadata.maxFrameAverageLightLevel);
}

void VulkanDevice::useSurfaceFormat(VkSurfaceFormatKHR format) {
    state->surfaceFormat = format.format;
    state->surfaceColorSpace = format.colorSpace;
    state->scaler = std::make_unique<PresentationScaler>(graphicsContext(), VK_FORMAT_B8G8R8A8_UNORM, state->surfaceFormat);
    state->hdrScaler.reset();
    state->hdrScalerSource = VK_FORMAT_UNDEFINED;
    const bool hdr = state->surfaceColorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT;
    SetPresentingHdr10(hdr);
    std::fprintf(stderr, "[videoout] presenting %s: swapchain format %d in color space %d\n", hdr ? "HDR10" : "SDR", static_cast<int>(state->surfaceFormat), static_cast<int>(state->surfaceColorSpace));
}

void VulkanDevice::SelectDynamicRange(const DisplayBuffer* buffer) {
    GuestMemory::AssertGpuLockHeld("VulkanDevice::SelectDynamicRange");
    require(state->swapchain != VK_NULL_HANDLE, "cannot select the dynamic range of an unavailable swapchain");
    if (AgcDriver::CurrentHostHdr().displayGeneration != state->surfaceDisplayGeneration) refreshSurfaceFormats();
    const auto host = AgcDriver::CurrentHostHdr();
    const bool metadataStale = state->surfaceColorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT && host.available && host.generation != state->metadataGeneration;
    if (buffer == nullptr || state->extent.width == 0 || state->extent.height == 0) {
        if (metadataStale) setHdrMetadata();
        return;
    }
    const auto wanted = DynamicRangeSurfaceFormat(state->surfaceFormats, buffer->pixelFormat, host.available);
    if (wanted.format == state->surfaceFormat && wanted.colorSpace == state->surfaceColorSpace) {
        if (metadataStale) setHdrMetadata();
        return;
    }
    WaitIdle();
    useSurfaceFormat(wanted);
    recreateSwapchain(state->extent.width, state->extent.height, true);
}

void VulkanDevice::ensureHdrScaler(VkFormat source) {
    if (state->hdrScaler != nullptr && state->hdrScalerSource == source) return;
    if (state->SharedSlotInFlight()) RetirePresents(0);
    state->hdrScaler = std::make_unique<PresentationScaler>(graphicsContext(), source, state->surfaceFormat);
    state->hdrScalerSource = source;
}

bool VulkanDevice::Presentable() const {
    return state->extent.width != 0 && state->extent.height != 0;
}

bool VulkanDevice::PresentClear(std::uint32_t width, std::uint32_t height, bool opaque, const DisplayBuffer* plane) {
    state->presentingGuestFrame = false;
    APS5_LOG_OUT_DEBUG("PresentClear width=%u height=%u opaque=%u", width, height, static_cast<unsigned>(opaque));
    return present(width, height, opaque, {}, nullptr, nullptr, VK_FILTER_LINEAR, false, false, nullptr, 0, false, plane);
}

void VulkanDevice::PresentPixels(std::uint32_t width, std::uint32_t height, std::span<const std::byte> pixels) {
    APS5_LOG_OUT("PresentPixels width=%u height=%u pixels=%zu expected=%llu", width, height, pixels.size(), static_cast<unsigned long long>(width) * height * 4u);
    require(width != 0 && height != 0 && width <= 16384 && height <= 16384, "invalid display image extent");
    require(pixels.size() == static_cast<std::uint64_t>(width) * height * 4, "invalid display pixel buffer size");
    static const int dumpLimit = [] {
        const char* value = std::getenv("APS5_DUMP_FRAMES");
        return value ? std::atoi(value) : 0;
    }();
    static int dumped = 0;
    if (frameDumpOutput.Enabled_nid_no_patch() && dumped < dumpLimit) {
        char name[32];
        std::snprintf(name, sizeof(name), "frame_%03d.bmp", dumped++);
        frameDumpOutput.Write_nid_no_patch(name, width, height, pixels);
    }
    state->presentingGuestFrame = false;
    if (!present(width, height, true, pixels)) return;
    FinishPresent();
    QueuePresent();
}

namespace {

std::uint32_t DumpScale() {
    static const std::uint32_t scale = [] {
        const char* value = std::getenv("APS5_DUMP_SCALE");
        if (value == nullptr) return std::uint32_t{4};
        std::uint32_t parsed = 0;
        const auto end = value + std::strlen(value);
        const auto result = std::from_chars(value, end, parsed);
        require(result.ec == std::errc{} && result.ptr == end && parsed > 0 && parsed <= 16384, "APS5_DUMP_SCALE must be between 1 and 16384");
        return parsed;
    }();
    return scale;
}

void QueueFrameDump(FrameDumpWriter& writer, int index, std::uint32_t fullWidth, std::uint32_t fullHeight, std::span<const std::byte> full) {
    const auto scale = DumpScale();
    require(full.size() == static_cast<std::size_t>(fullWidth) * fullHeight * 4, "invalid frame dump pixels");
    const std::uint32_t width = (fullWidth + scale - 1) / scale;
    const std::uint32_t height = (fullHeight + scale - 1) / scale;
    std::vector<std::byte> pixels(static_cast<std::size_t>(width) * height * 4);
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) std::memcpy(pixels.data() + (static_cast<std::size_t>(y) * width + x) * 4, full.data() + (static_cast<std::size_t>(y) * scale * fullWidth + x * scale) * 4, 4);
    }
    writer.Enqueue(index, width, height, false, std::move(pixels));
}

void WriteFrameBmp(int index, std::uint32_t width, std::uint32_t height, std::span<const std::byte> pixels) {
    if (!frameDumpOutput.Enabled_nid_no_patch()) return;
    char name[32];
    std::snprintf(name, sizeof(name), "frame_%03d.bmp", index);
    frameDumpOutput.Write_nid_no_patch(name, width, height, pixels);
}

ResidentPresent ResidentPresentable(const Graphics::Context& context, const Graphics::StorageTexture& image, const DisplayBuffer& buffer, VkFilter& filter, std::uint32_t& layer) {
    const auto& descriptor = image.Descriptor();
    const bool gcn = buffer.tilingMode == DisplayTilingGcn;
    if (gcn && (descriptor.tileMode != Graphics::TextureTileMode::kGcnDisplay2D || descriptor.width != buffer.pitchInPixel || descriptor.height < buffer.height || descriptor.mipCount != 1 || image.ImageDepth() != 1)) return ResidentPresent::None;
    if (!gcn && (descriptor.width != buffer.width || descriptor.height != buffer.height || descriptor.mipCount != 1 || image.ImageDepth() != 1)) return ResidentPresent::None;
    const auto slice = ResidentPresentSlice(descriptor.baseAddress, image.GuestBytes(), image.ImageLayers(), buffer.address, DisplayBufferSize(buffer));
    if (!slice) return ResidentPresent::None;
    layer = *slice;
    const auto format = Graphics::StorageFormatForGuest(context, descriptor.format);
    VkFormatProperties properties{};
    context.formatProperties(context.physical, format, &properties);
    const bool blitSource = (properties.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_SRC_BIT) != 0;
    filter = (properties.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) != 0 ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    return ResidentPresentPath(format, buffer.pixelFormat, blitSource);
}

std::shared_ptr<Graphics::StorageTexture> PresentableResident(const Graphics::Context& context, const DisplayBuffer& buffer, VkFilter& filter, bool& pending, bool& convert, std::uint32_t& layer) {
    auto resident = Graphics::StorageTexture::FindPendingSlice(buffer.address, DisplayBufferSize(buffer));
    pending = resident != nullptr;
    convert = false;
    layer = 0;
    if (resident == nullptr) return resident;
    const auto path = ResidentPresentable(context, *resident, buffer, filter, layer);
    if (path == ResidentPresent::None) resident.reset();
    convert = path == ResidentPresent::Convert;
    return resident;
}

Graphics::DccKeys ResidentKeys(const Graphics::StorageTexture& resident) {
    const auto& own = resident.Descriptor();
    GuestMemory::CollectWritesUncached(own.dccAddress, Graphics::DccKeyBytes(resident.GuestBytes()));
    return Graphics::ProvedClearKeys(own, resident.GuestBytes(), resident.KeyProof());
}

bool ResidentServesDisplay(const Graphics::StorageTexture& resident, const DisplayBuffer& buffer) {
    const auto keys = DisplayBufferKeys(buffer);
    if (keys == Graphics::DccKeys::ClearRegister) {
        char message[320];
        std::snprintf(message, sizeof(message), "VideoOut: display buffer 0x%llx reads register-clear DCC keys at 0x%llx over the pending image 0x%llx (DCC 0x%llx, filled keys %s): whether its results precede the clear is not modeled", static_cast<unsigned long long>(buffer.address), static_cast<unsigned long long>(buffer.dccAddress), static_cast<unsigned long long>(resident.Descriptor().baseAddress), static_cast<unsigned long long>(resident.Descriptor().dccAddress), Graphics::DccKeysName(resident.FilledKeys()));
        throw std::runtime_error(message);
    }
    if (Graphics::IsDccClear(resident.FilledKeys()) && resident.FilledKeys() == keys) return false;
    return Graphics::KeysServeSurface(resident.Descriptor().dccAddress, resident.UploadedKeys(), resident.FilledKeys(), buffer.dccAddress, [&] { return ResidentKeys(resident); }, [&] { return keys; });
}

bool ResidentKeysMoved(const Graphics::StorageTexture& resident) {
    return resident.Descriptor().dccAddress != 0 && ResidentKeys(resident) != resident.UploadedKeys();
}

VkClearColorValue PqClearValue(const DisplayBuffer& buffer) {
    const auto texel = DisplayBufferClearTexel(buffer, DisplayBufferKeys(buffer));
    std::uint32_t word = 0;
    std::memcpy(&word, texel.data(), sizeof(word));
    const auto color = PqClearColor(word, DisplayRedLow(buffer.pixelFormat));
    return VkClearColorValue{{color[0], color[1], color[2], color[3]}};
}

std::optional<std::array<std::byte, 4>> CompressedClearPixel(const DisplayBuffer& buffer, std::size_t bytes) {
    GuestMemory::FlushGpuWrites(buffer.address, bytes);
    const auto keys = DisplayBufferKeys(buffer);
    if (keys == Graphics::DccKeys::Uncompressed) return std::nullopt;
    return DisplayBufferClearPixel(buffer, keys);
}

std::vector<std::byte> DisplayPixels(const DisplayBuffer& buffer, const std::optional<std::array<std::byte, 4>>& cleared, bool rawPq = false) {
    if (!cleared) return rawPq ? ReadDisplayBufferTexels(buffer) : ReadDisplayBuffer(buffer);
    const auto pixel = rawPq ? DisplayBufferClearTexel(buffer, DisplayBufferKeys(buffer)) : *cleared;
    std::vector<std::byte> pixels(static_cast<std::size_t>(buffer.width) * buffer.height * pixel.size());
    for (std::size_t offset = 0; offset < pixels.size(); offset += pixel.size()) std::memcpy(pixels.data() + offset, pixel.data(), pixel.size());
    return pixels;
}

Screenshot::PixelFormat PqScreenshotFormat(bool redLow) {
    return redLow ? Screenshot::PixelFormat::Rgb10Pq : Screenshot::PixelFormat::Bgr10Pq;
}

bool NoResidentPresent() {
    static const bool no = std::getenv("APS5_NO_RESIDENT_PRESENT") != nullptr;
    return no;
}

bool RefreshPresented(Graphics::StorageTexture& resident, const DisplayBuffer& buffer, std::uint32_t layer) {
    static const bool noAdopt = std::getenv("APS5_NO_PRESENT_EPOCH") != nullptr;
    const auto bytes = DisplayBufferSize(buffer);
    if (!noAdopt) GuestMemory::AdoptLatestCollectEpoch();
    GuestMemory::CollectWritesUncached(buffer.address, bytes);
    if (GuestMemory::UnchangedSince(buffer.address, bytes, resident.GenerationFor(buffer.address, bytes)) && (buffer.dccAddress == 0 || !ResidentKeysMoved(resident))) return false;
    if (resident.ImageLayers() > 1) resident.RefreshLayers(layer, 1);
    else resident.Refresh();
    return true;
}

struct PlaneSource {
    std::shared_ptr<Graphics::StorageTexture> resident;
    std::uint32_t layer = 0;
    std::vector<std::byte> texels;
};

PlaneSource OverlayPlaneSource(const Graphics::Context& context, const DisplayBuffer& buffer) {
    require(DisplayTexelBytes(buffer.pixelFormat) == 4u && !DisplayTenBit(buffer.pixelFormat) && !DisplayPq(buffer.pixelFormat), "VideoOut: only an 8-bit SDR overlay plane is composited over the main output");
    PlaneSource source;
    if (!NoResidentPresent()) {
        VkFilter filter = VK_FILTER_LINEAR;
        bool pending = false;
        bool convert = false;
        source.resident = PresentableResident(context, buffer, filter, pending, convert, source.layer);
        if (source.resident != nullptr && buffer.dccAddress != 0 && !ResidentServesDisplay(*source.resident, buffer)) source.resident.reset();
        if (source.resident != nullptr) {
            static_cast<void>(RefreshPresented(*source.resident, buffer, source.layer));
            return source;
        }
    }
    const auto bytes = DisplayBufferSize(buffer);
    GuestMemory::FlushGpuWrites(buffer.address, bytes);
    const auto keys = buffer.dccAddress != 0 ? DisplayBufferKeys(buffer) : Graphics::DccKeys::Uncompressed;
    if (keys == Graphics::DccKeys::Uncompressed) {
        GuestMemory::CheckRange(reinterpret_cast<const void*>(buffer.address), bytes, buffer.alignment);
        source.texels = DisplayBufferTexels(buffer, {reinterpret_cast<const std::byte*>(buffer.address), bytes});
        return source;
    }
    const auto texel = DisplayBufferClearTexel(buffer, keys);
    source.texels.resize(static_cast<std::size_t>(buffer.width) * buffer.height * texel.size());
    for (std::size_t offset = 0; offset < source.texels.size(); offset += texel.size()) std::memcpy(source.texels.data() + offset, texel.data(), texel.size());
    return source;
}

struct FrameDumps {
    int limit;
    bool cpu;
    int every = 1;
    int dumped = 0;
    std::uint64_t presents = 0;
};

FrameDumps& Dumps() {
    static FrameDumps dumps{[] {
        const char* value = std::getenv("APS5_DUMP_FRAMES");
        return value ? std::atoi(value) : 0;
    }(), std::getenv("APS5_NO_GPU_DUMP") != nullptr, [] {
        const char* value = std::getenv("APS5_DUMP_FRAMES_EVERY");
        return value ? std::max(std::atoi(value), 1) : 1;
    }()};
    return dumps;
}

}

bool VulkanDevice::PresentDisplayBuffer(const DisplayBuffer& buffer, const DisplayBuffer* plane) {
    state->presentingGuestFrame = true;
    struct ClearGuestFrame {
        bool& flag;
        ~ClearGuestFrame() { flag = false; }
    } clearGuestFrame{state->presentingGuestFrame};
    state->presentedAddress = buffer.address;
    if (buffer.dccAddress != 0 && buffer.tilingMode == 0) {
        static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
        const auto before = profile ? Graphics::Recorder::ThreadWaitedMs() : 0.0;
        state->recorder->SyncThrough(buffer.dccAddress, DisplayBufferKeyBytes(buffer), true);
        if (const auto waited = profile ? Graphics::Recorder::ThreadWaitedMs() - before : 0.0; waited > 0.0) {
            ++presentCounters.keyWriterWaits;
            presentCounters.keyWriterWaitMs += waited;
        }
    }
    static const bool storeAtFlip = Graphics::StorageTexture::StoreAtFlipRequested(std::getenv("APS5_STORE_AT_FLIP"));
    if (storeAtFlip) Graphics::StorageTexture::FlushAllPending("flip", state->device);
    else Graphics::StorageTexture::FlushDumpSelected("flip");
    auto& dumps = Dumps();
    const bool passthrough = state->surfaceColorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT;
    require(!passthrough || DisplayPq(buffer.pixelFormat), "only a PQ display buffer is presented to the HDR10 swapchain");
    if (buffer.tilingMode == 1) {
        if (passthrough) ensureHdrScaler(DisplayTexelFormat(buffer.pixelFormat));
        auto pixels = passthrough ? ReadDisplayBufferTexels(buffer) : ReadDisplayBuffer(buffer);
        bool dumpFrame = false;
        std::optional<int> cpuDump;
        if (frameDumpOutput.Enabled_nid_no_patch() && dumps.dumped < dumps.limit && ++dumps.presents % static_cast<std::uint64_t>(dumps.every) == 0) {
            if (passthrough || dumps.cpu) {
                cpuDump = dumps.dumped++;
            } else {
                state->nextDumpIndex = dumps.dumped++;
                dumpFrame = true;
            }
        }
        const bool screenshot = takeScreenshot(dumpFrame);
        if (cpuDump && passthrough) QueueFrameDump(state->dumpWriter, *cpuDump, buffer.width, buffer.height, ReadDisplayBuffer(buffer));
        else if (cpuDump) QueueFrameDump(state->dumpWriter, *cpuDump, buffer.width, buffer.height, pixels);
        const bool hdrScreenshot = screenshot && passthrough && Screenshot::HdrRequested();
        auto shot = screenshot && passthrough && !hdrScreenshot ? ReadDisplayBuffer(buffer) : std::vector<std::byte>{};
        state->nextDumpFallback = dumpFrame ? pixels : std::vector<std::byte>{};
        if (!present(buffer.width, buffer.height, true, pixels, nullptr, nullptr, VK_FILTER_LINEAR, dumpFrame || (screenshot && !passthrough), false, nullptr, 0, passthrough, plane)) {
            if (dumpFrame) --dumps.dumped;
            if (screenshot) Screenshot::Request();
            return false;
        }
        if (hdrScreenshot) state->dumpWriter.Enqueue(0, buffer.width, buffer.height, true, std::move(pixels), PqScreenshotFormat(DisplayRedLow(buffer.pixelFormat)));
        else if (!shot.empty()) state->dumpWriter.Enqueue(0, buffer.width, buffer.height, true, std::move(shot));
        return true;
    }
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    static std::uint64_t residentPresents = 0, refreshedPresents = 0, notPending = 0, unsuitable = 0, gpuDumps = 0;
    static auto lastReport = std::chrono::steady_clock::now();
    const auto bytes = DisplayBufferSize(buffer);
    std::shared_ptr<Graphics::StorageTexture> resident;
    VkFilter filter = VK_FILTER_LINEAR;
    bool convert = false;
    std::uint32_t layer = 0;
    if (!NoResidentPresent()) {
        bool pending = false;
        resident = PresentableResident(graphicsContext(), buffer, filter, pending, convert, layer);
        if (resident != nullptr && buffer.dccAddress != 0 && !ResidentServesDisplay(*resident, buffer)) {
            resident.reset();
            convert = false;
        }
        if (!pending) {
            ++notPending;
        } else if (resident == nullptr) {
            ++unsuitable;
        } else {
            if (RefreshPresented(*resident, buffer, layer)) ++refreshedPresents;
            ++residentPresents;
        }
    }
    const auto cleared = buffer.dccAddress != 0 && resident == nullptr ? CompressedClearPixel(buffer, bytes) : std::nullopt;
    bool dumpFrame = false;
    std::optional<int> cpuDump;
    if (frameDumpOutput.Enabled_nid_no_patch() && dumps.dumped < dumps.limit && ++dumps.presents % static_cast<std::uint64_t>(dumps.every) == 0) {
        if (dumps.cpu || (passthrough && resident == nullptr)) {
            cpuDump = dumps.dumped++;
        } else {
            state->nextDumpIndex = dumps.dumped++;
            dumpFrame = true;
            ++gpuDumps;
        }
    }
    if (profile && std::chrono::steady_clock::now() - lastReport > std::chrono::seconds(10)) {
        lastReport = std::chrono::steady_clock::now();
        AgcDriver::ProfilePrint_nid_no_patch("[flip] (cumulative): %llu presents from the resident image (%llu refreshed first), through guest memory: %llu not pending, %llu unsuitable; %llu GPU frame dumps\n", static_cast<unsigned long long>(residentPresents), static_cast<unsigned long long>(refreshedPresents), static_cast<unsigned long long>(notPending), static_cast<unsigned long long>(unsuitable), static_cast<unsigned long long>(gpuDumps));
    }
    const bool screenshot = takeScreenshot(dumpFrame);
    auto decoded = buffer.tilingMode != DisplayTilingGcn || resident != nullptr ? std::vector<std::byte>{} : passthrough ? ReadDisplayBufferTexels(buffer) : ReadDisplayBuffer(buffer);
    if (dumpFrame && resident == nullptr) {
        state->nextDumpFallback = decoded.empty() ? DisplayPixels(buffer, cleared) : decoded;
    } else {
        state->nextDumpFallback.clear();
    }
    if (cpuDump) QueueFrameDump(state->dumpWriter, *cpuDump, buffer.width, buffer.height, DisplayPixels(buffer, cleared));
    const bool cpuScreenshot = screenshot && passthrough && resident == nullptr;
    const bool cpuHdrScreenshot = cpuScreenshot && Screenshot::HdrRequested();
    auto shot = cpuScreenshot && (!cpuHdrScreenshot || decoded.empty()) ? DisplayPixels(buffer, cleared, cpuHdrScreenshot) : std::vector<std::byte>{};
    CaptureTrace::Log("present dump=%d address=%llx width=%u height=%u resident=%d generation=%llu", dumpFrame ? state->nextDumpIndex : -1, static_cast<unsigned long long>(buffer.address), buffer.width, buffer.height, resident != nullptr, static_cast<unsigned long long>(resident ? resident->Generation() : 0));
    if (passthrough && resident == nullptr) ensureHdrScaler(DisplayTexelFormat(buffer.pixelFormat));
    VkClearColorValue uniform{};
    if (cleared && passthrough) {
        uniform = PqClearValue(buffer);
    } else if (cleared) {
        const auto channel = [&](std::size_t index) { return static_cast<float>(std::to_integer<unsigned>((*cleared)[index])) / 255.0f; };
        uniform = {{channel(2), channel(1), channel(0), channel(3)}};
    }
    if (!present(buffer.width, buffer.height, true, decoded, cleared || !decoded.empty() ? nullptr : &buffer, resident, filter, dumpFrame || (screenshot && !cpuScreenshot), convert, cleared ? &uniform : nullptr, layer, passthrough, plane)) {
        if (dumpFrame) --dumps.dumped;
        if (screenshot) Screenshot::Request();
        return false;
    }
    if (cpuScreenshot) {
        const auto format = cpuHdrScreenshot ? PqScreenshotFormat(DisplayRedLow(buffer.pixelFormat)) : Screenshot::PixelFormat::Bgra8;
        state->dumpWriter.Enqueue(0, buffer.width, buffer.height, true, shot.empty() ? std::move(decoded) : std::move(shot), format);
    }
    return true;
}

bool VulkanDevice::HmdBlit(const DisplayBuffer& buffer, std::span<const VkImage> eyes, std::span<const VkExtent2D> extents) {
    require(eyes.size() == 2 && extents.size() == 2, "the headset needs one image per eye");
    if (buffer.width < 2) return false;
    VkFilter filter = VK_FILTER_LINEAR;
    bool pending = false;
    bool convert = false;
    std::uint32_t layer = 0;
    auto resident = PresentableResident(graphicsContext(), buffer, filter, pending, convert, layer);
    if (resident != nullptr && buffer.dccAddress != 0 && !ResidentServesDisplay(*resident, buffer)) {
        resident.reset();
        convert = false;
    }
    const bool fromGuest = resident == nullptr;
    if (!fromGuest) static_cast<void>(RefreshPresented(*resident, buffer, layer));
    if (fromGuest && (buffer.tilingMode != 0 || DisplayHalfFloat(buffer.pixelFormat) || buffer.dccAddress != 0)) return false;
    if ((fromGuest || convert) && state->SharedSlotInFlight()) RetirePresents(0);
    if (fromGuest) {
        static_cast<void>(DisplayBufferSize(buffer));
        state->colorTransfer->Upload(buffer.address, buffer.width, buffer.height, Graphics::ColorTileMode::RenderTarget, DisplayTexelBytes(buffer.pixelFormat));
    }
    if (fromGuest || convert) {
        if (!state->hmdScaler) state->hmdScaler = std::make_unique<PresentationScaler>(graphicsContext(), VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_B8G8R8A8_UNORM);
        state->hmdScaler->EnsureSourceImage(buffer.width, buffer.height);
    }
    SubmitRecorded(false);
    auto device = state->device;
    if (state->hmdCommands == VK_NULL_HANDLE) {
        VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocate.commandPool = state->pool;
        allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocate.commandBufferCount = 1;
        check(state->DeviceFunction<PFN_vkAllocateCommandBuffers>("vkAllocateCommandBuffers")(device, &allocate, &state->hmdCommands), "vkAllocateCommandBuffers headset");
    }
    if (state->hmdFence == VK_NULL_HANDLE) {
        VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        check(state->DeviceFunction<PFN_vkCreateFence>("vkCreateFence")(device, &fence, nullptr, &state->hmdFence), "vkCreateFence headset");
    }
    auto commands = state->hmdCommands;
    check(state->DeviceFunction<PFN_vkResetCommandBuffer>("vkResetCommandBuffer")(commands, 0), "vkResetCommandBuffer headset");
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(state->DeviceFunction<PFN_vkBeginCommandBuffer>("vkBeginCommandBuffer")(commands, &begin), "vkBeginCommandBuffer headset");
    auto pipelineBarrier = state->DeviceFunction<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier");
    const auto imageBarrier = [](VkImage image, VkAccessFlags from, VkAccessFlags to, VkImageLayout oldLayout, VkImageLayout newLayout) {
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        barrier.srcAccessMask = from;
        barrier.dstAccessMask = to;
        barrier.oldLayout = oldLayout;
        barrier.newLayout = newLayout;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = image;
        barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
        return barrier;
    };
    const VkImage residentImage = resident != nullptr ? resident->Image() : VK_NULL_HANDLE;
    std::array<VkImageMemoryBarrier, 3> before{
        imageBarrier(eyes[0], 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL),
        imageBarrier(eyes[1], 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL),
        resident != nullptr ? imageBarrier(residentImage, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL) : VkImageMemoryBarrier{}};
    const std::uint32_t beforeCount = resident != nullptr ? 3u : 2u;
    pipelineBarrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, beforeCount, before.data());
    VkImage source = residentImage;
    VkImageLayout sourceLayout = VK_IMAGE_LAYOUT_GENERAL;
    std::uint32_t sourceLayer = layer;
    const bool pq = DisplayPq(buffer.pixelFormat);
    const auto pqWhiteNits = pq ? std::optional<float>(PqToSdrWhiteNits(AgcDriver::CurrentHostHdr())) : std::nullopt;
    if (fromGuest) {
        state->colorTransfer->Detile(commands, DisplayRedLow(buffer.pixelFormat), DisplayTenBit(buffer.pixelFormat) && !pq, false, pqWhiteNits);
    } else if (convert) {
        state->colorTransfer->DetileImage(commands, residentImage, VK_IMAGE_LAYOUT_GENERAL, buffer.width, buffer.height, Graphics::ColorTileMode::RenderTarget, DisplayRedLow(buffer.pixelFormat), DisplayTenBit(buffer.pixelFormat) && !pq, DisplayHalfFloat(buffer.pixelFormat), layer, pqWhiteNits);
    }
    if (fromGuest || convert) {
        state->hmdScaler->RecordUpload(commands, state->colorTransfer->LinearBuffer());
        source = state->hmdScaler->SourceImage();
        sourceLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        sourceLayer = 0;
    }
    auto blit = state->DeviceFunction<PFN_vkCmdBlitImage>("vkCmdBlitImage");
    const bool monoscopic = Hmd::Monoscopic();
    if (monoscopic) {
        const VkClearColorValue black{};
        const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        state->DeviceFunction<PFN_vkCmdClearColorImage>("vkCmdClearColorImage")(commands, eyes[1], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &range);
        const auto cleared = imageBarrier(eyes[1], VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        pipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &cleared);
    }
    for (std::uint32_t eye = 0; eye < 2; ++eye) {
        const auto area = Hmd::RegionOf(eye, monoscopic, buffer.width, extents[eye].width);
        VkImageBlit region{};
        region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, sourceLayer, 1};
        region.srcOffsets[0] = {area.sourceLeft, 0, 0};
        region.srcOffsets[1] = {area.sourceRight, static_cast<std::int32_t>(buffer.height), 1};
        region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.dstOffsets[1] = {area.targetWidth, static_cast<std::int32_t>(extents[eye].height), 1};
        blit(commands, source, sourceLayout, eyes[eye], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, filter);
    }
    std::array<VkImageMemoryBarrier, 3> after{
        imageBarrier(eyes[0], VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL),
        imageBarrier(eyes[1], VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL),
        resident != nullptr ? imageBarrier(residentImage, VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL) : VkImageMemoryBarrier{}};
    pipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, beforeCount, after.data());
    check(state->DeviceFunction<PFN_vkEndCommandBuffer>("vkEndCommandBuffer")(commands), "vkEndCommandBuffer headset");
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &commands;
    check(state->DeviceFunction<PFN_vkResetFences>("vkResetFences")(device, 1, &state->hmdFence), "vkResetFences headset");
    {
        const Graphics::QueueAccess access(state->queue);
        check(state->DeviceFunction<PFN_vkQueueSubmit>("vkQueueSubmit")(state->queue, 1, &submit, state->hmdFence), "vkQueueSubmit headset");
    }
    check(state->DeviceFunction<PFN_vkWaitForFences>("vkWaitForFences")(device, 1, &state->hmdFence, VK_TRUE, std::numeric_limits<std::uint64_t>::max()), "vkWaitForFences headset");
    return true;
}

bool VulkanDevice::takeScreenshot(bool dumpFrame) {
    state->nextDumpScreenshot = !dumpFrame && state->dumpWriter.Idle() && Screenshot::Take();
    return state->nextDumpScreenshot;
}

bool VulkanDevice::AcquireImage() {
    PerformanceTimer timing("Vulkan.Acquire");
    require(state->swapchain != VK_NULL_HANDLE, "device has no swapchain");
    require(state->extent.width != 0 && state->extent.height != 0, "output window is minimized");
    require(!state->imageAcquired, "the previously acquired image was not presented");
    auto wait = state->DeviceFunction<PFN_vkWaitForFences>("vkWaitForFences");
    auto reset = state->DeviceFunction<PFN_vkResetFences>("vkResetFences");
    check(reset(state->device, 1, &state->acquireFence), "vkResetFences");
    APS5_LOG_CHARS_OUT_DEBUG("acquire fence reset");
    std::uint32_t index = 0;
    timing.Mark("fence_reset");
    const auto acquired = state->DeviceFunction<PFN_vkAcquireNextImageKHR>("vkAcquireNextImageKHR")(state->device, state->swapchain, AgcDriver::SwapchainAcquireTimeoutNs, VK_NULL_HANDLE, state->acquireFence, &index);
    if (acquired == VK_ERROR_OUT_OF_DATE_KHR) {
        state->extent = {0, 0};
        return false;
    }
    if (acquired == VK_NOT_READY || acquired == VK_TIMEOUT) {
        ++presentCounters.acquireDrops;
        return false;
    }
    if (acquired != VK_SUBOPTIMAL_KHR) check(acquired, "vkAcquireNextImageKHR");
    timing.Mark("acquire_image");
    APS5_LOG_OUT_DEBUG("vkAcquireNextImageKHR index=%u imageCount=%zu", index, state->images.size());
    check(wait(state->device, 1, &state->acquireFence, VK_TRUE, std::numeric_limits<std::uint64_t>::max()), "vkWaitForFences acquire");
    timing.Mark("acquire_fence_wait");
    APS5_LOG_OUT_DEBUG("Acquire fence complete index=%u", index);
    require(index < state->images.size() && index < state->rendered.size(), "acquired image index is out of range");
    auto& rendered = state->rendered[index];
    if (rendered != VK_NULL_HANDLE) {
        state->DestroyRetiredSwapchains();
    } else {
        VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        check(state->DeviceFunction<PFN_vkCreateSemaphore>("vkCreateSemaphore")(state->device, &semaphore, nullptr, &rendered), "vkCreateSemaphore presentation");
    }
    timing.Mark("retired_swapchains");
    state->acquiredIndex = index;
    state->imageAcquired = true;
    return true;
}

bool VulkanDevice::present(std::uint32_t width, std::uint32_t height, bool opaque, std::span<const std::byte> pixels, const DisplayBuffer* display, const std::shared_ptr<Graphics::StorageTexture>& resident, VkFilter residentFilter, bool dumpFrame, bool residentConvert, const VkClearColorValue* uniform, std::uint32_t residentLayer, bool passthrough, const DisplayBuffer* plane) {
    PerformanceTimer timing("Vulkan.Present");
    APS5_LOG_OUT_DEBUG("present begin width=%u height=%u opaque=%u pixels=%zu", width, height, static_cast<unsigned>(opaque), pixels.size());
    require(state->swapchain != VK_NULL_HANDLE, "device has no swapchain");
    require(state->extent.width != 0 && state->extent.height != 0, "output window is minimized");
    require(!state->queuePending, "the previous presentation was not queued");
    require(!state->presentSlots.empty(), "device has no presentation slots");
    if (!state->imageAcquired && !AcquireImage()) return false;
    state->imageAcquired = false;
    const auto index = state->acquiredIndex;
    require(index < state->images.size() && index < state->rendered.size(), "acquired image index is out of range");
    auto& rendered = state->rendered[index];
    const bool clearOnly = pixels.empty() && display == nullptr && uniform == nullptr;
    require(!residentConvert || (resident != nullptr && display != nullptr), "a converted resident presentation needs its image and display buffer");
    require(uniform == nullptr || (pixels.empty() && display == nullptr && resident == nullptr), "a uniform presentation has no other source");
    const bool direct = resident != nullptr && !residentConvert;
    const bool drawn = resident != nullptr && residentConvert && !DisplayHalfFloat(display->pixelFormat);
    require(passthrough == (state->surfaceColorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT) || clearOnly, "a presentation's dynamic range differs from its swapchain's");
    require(!passthrough || drawn || clearOnly || (state->hdrScaler != nullptr && !dumpFrame), "an HDR10 presentation through the scaler needs the HDR10 scaler and dumps on the CPU");
    auto* scaler = passthrough && !drawn ? state->hdrScaler.get() : state->scaler.get();
    const float whiteNits = PqToSdrWhiteNits(AgcDriver::CurrentHostHdr());
    const bool shared = !clearOnly && !direct && !drawn;
    const bool upscaled = state->upscaler != nullptr && !clearOnly && PresentationUpscaler::Upscales(width, height, state->extent);
    if (shared && state->SharedSlotInFlight()) RetirePresents(0);
    if (state->presentSlots[state->presentCursor].inFlight) RetirePresents(state->presentSlots.size() - 1);
    auto& slot = state->presentSlots[state->presentCursor];
    require(!slot.inFlight, "presentation slot is still in flight");
    slot.dumpFallback = dumpFrame ? std::move(state->nextDumpFallback) : std::vector<std::byte>{};
    state->nextDumpFallback.clear();
    const bool overlay = PerformanceOverlay::Visible();
    if (plane != nullptr && state->surfaceColorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT) {
        static std::once_flag reported;
        std::call_once(reported, [] { std::fprintf(stderr, "[present] the overlay plane is not composited over an HDR10 presentation\n"); });
        plane = nullptr;
    }
    const auto planeSource = plane != nullptr ? OverlayPlaneSource(graphicsContext(), *plane) : PlaneSource{};
    const auto systemLayout = SystemOverlayLayout(state->extent);
    const bool keyboard = systemLayout.has_value();
    const auto padStatusLines = PadStatusOverlayLines();
    const bool padStatusShown = PadStatusDrawn(padStatusLines.has_value(), keyboard);
    const bool drawsOver = overlay || keyboard || padStatusShown || plane != nullptr;
    if (display != nullptr && resident == nullptr) {
        static_cast<void>(DisplayBufferSize(*display));
        state->colorTransfer->Upload(display->address, width, height, Graphics::ColorTileMode::RenderTarget, DisplayTexelBytes(display->pixelFormat));
    }
    if (!pixels.empty()) {
        state->Upload(pixels);
        PerformanceTrace::Transferred(TransferReason::PresentUpload, pixels.size());
    }
    SubmitRecorded(false);
    std::chrono::steady_clock::time_point lastSubmittedAt{};
    const std::uint64_t batchesAtBlit = state->recorder ? state->recorder->NewestSubmitted(&lastSubmittedAt) : 0;
    CaptureTrace::Log("blit dump=%d batch=%llu slot=%zu image=%u direct=%d", dumpFrame ? state->nextDumpIndex : -1, static_cast<unsigned long long>(batchesAtBlit), state->presentCursor, index, direct);
    timing.Mark("pixel_upload");
    APS5_LOG_OUT_DEBUG("present source=%s bytes=%zu", pixels.empty() ? "clear" : "pixels", pixels.size());
    auto commands = slot.commands;
    check(state->DeviceFunction<PFN_vkResetCommandBuffer>("vkResetCommandBuffer")(commands, 0), "vkResetCommandBuffer");
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(state->DeviceFunction<PFN_vkBeginCommandBuffer>("vkBeginCommandBuffer")(commands, &begin), "vkBeginCommandBuffer");
    APS5_LOG_OUT_DEBUG("Presentation command buffer begin commands=%p image=%p", reinterpret_cast<void*>(commands), reinterpret_cast<void*>(state->images[index]));
    using CommandClass = Graphics::Recorder::CommandClass;
    slot.blitTimed = state->queueTimestamps && Graphics::Recorder::ClassTimingSampled();
    Graphics::Recorder::CountPresent();
    if (slot.blitTimed) {
        if (slot.queries == VK_NULL_HANDLE) {
            VkQueryPoolCreateInfo info{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
            info.queryType = VK_QUERY_TYPE_TIMESTAMP;
            info.queryCount = 2;
            if (state->DeviceFunction<PFN_vkCreateQueryPool>("vkCreateQueryPool")(state->device, &info, nullptr, &slot.queries) != VK_SUCCESS) slot.queries = VK_NULL_HANDLE;
        }
        if (slot.queries != VK_NULL_HANDLE) {
            state->DeviceFunction<PFN_vkCmdResetQueryPool>("vkCmdResetQueryPool")(commands, slot.queries, 0, 2);
            state->DeviceFunction<PFN_vkCmdWriteTimestamp>("vkCmdWriteTimestamp")(commands, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, slot.queries, 0);
        }
        slot.blitBytes = static_cast<std::uint64_t>(state->extent.width) * state->extent.height * 4;
    }
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = state->images[index];
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    auto pipelineBarrier = state->DeviceFunction<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier");
    const auto planeSlot = static_cast<std::size_t>(&slot - state->presentSlots.data());
    VkImageMemoryBarrier planeBarrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    bool planeBound = false;
    const auto bindPlane = [&] {
        if (planeBound) return;
        planeBound = true;
        if (!state->planePass) state->planePass = std::make_unique<PresentationPass>(graphicsContext(), state->presentSlots.size());
        if (planeSource.resident == nullptr) {
            state->planePass->BindTexels(planeSlot, commands, planeSource.texels, plane->width, plane->height, plane->pixelFormat, whiteNits);
            return;
        }
        planeBarrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
        planeBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        planeBarrier.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
        planeBarrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        planeBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        planeBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        planeBarrier.image = planeSource.resident->Image();
        planeBarrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
        pipelineBarrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &planeBarrier);
        Graphics::Recorder::CountBarriers(CommandClass::PresentBlit);
        state->planePass->Bind(planeSlot, planeSource.resident->Image(), plane->width, plane->height, plane->pixelFormat, whiteNits, planeSource.layer);
    };
    const auto blendPlaneInto = [&](VkImage image, VkFormat format, VkExtent2D extent) {
        if (plane == nullptr) return;
        bindPlane();
        state->planePass->RecordOverlay(commands, planeSlot, image, format, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR, extent, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, true);
    };
    if (!drawn && !upscaled) {
        pipelineBarrier(commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
        Graphics::Recorder::CountBarriers(CommandClass::PresentBlit);
    }
    const bool hdrScreenshot = dumpFrame && state->nextDumpScreenshot && passthrough && Screenshot::HdrRequested();
    const auto dumpFormat = hdrScreenshot ? state->surfaceFormat : VK_FORMAT_B8G8R8A8_UNORM;
    if (clearOnly) {
        APS5_LOG_OUT_DEBUG("Recording swapchain clear opaque=%u image=%p", static_cast<unsigned>(opaque), reinterpret_cast<void*>(barrier.image));
        VkClearColorValue clear{};
        clear.float32[3] = opaque ? 1.0f : 0.0f;
        state->DeviceFunction<PFN_vkCmdClearColorImage>("vkCmdClearColorImage")(commands, barrier.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &clear, 1, &barrier.subresourceRange);
    } else {
        APS5_LOG_OUT_DEBUG("Recording swapchain scaled blit width=%u height=%u bytes=%zu buffer=%p image=%p", width, height, pixels.size(), reinterpret_cast<void*>(state->uploadBuffer), reinterpret_cast<void*>(barrier.image));
        require(scaler != nullptr && state->presentation != nullptr, "presentation scaler is unavailable");
        if (shared) scaler->EnsureSourceImage(width, height);
        const auto slotIndex = static_cast<std::size_t>(&slot - state->presentSlots.data());
        VkImageMemoryBarrier residentBarrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        const VkPipelineStageFlags residentStage = drawn ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_TRANSFER_BIT;
        const VkAccessFlags residentRead = drawn ? VK_ACCESS_SHADER_READ_BIT : VK_ACCESS_TRANSFER_READ_BIT;
        if (resident != nullptr) {
            residentBarrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
            residentBarrier.dstAccessMask = residentRead;
            residentBarrier.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
            residentBarrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;
            residentBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            residentBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            residentBarrier.image = resident->Image();
            residentBarrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
            pipelineBarrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, residentStage, 0, 0, nullptr, 0, nullptr, 1, &residentBarrier);
            Graphics::Recorder::CountBarriers(CommandClass::PresentBlit);
            if (residentConvert && !drawn) {
                state->colorTransfer->DetileImage(commands, resident->Image(), VK_IMAGE_LAYOUT_GENERAL, width, height, Graphics::ColorTileMode::RenderTarget, DisplayRedLow(display->pixelFormat), DisplayTenBit(display->pixelFormat), DisplayHalfFloat(display->pixelFormat), residentLayer);
                scaler->RecordUpload(commands, state->colorTransfer->LinearBuffer());
            }
        } else {
            if (display != nullptr && passthrough) {
                state->colorTransfer->Detile(commands);
            } else if (display != nullptr) {
                const bool pq = DisplayPq(display->pixelFormat);
                state->colorTransfer->Detile(commands, DisplayRedLow(display->pixelFormat), DisplayTenBit(display->pixelFormat) && !pq, DisplayHalfFloat(display->pixelFormat), pq ? std::optional<float>(whiteNits) : std::nullopt);
            }
            if (uniform != nullptr) scaler->RecordClear(commands, *uniform);
            else scaler->RecordUpload(commands, display != nullptr ? state->colorTransfer->LinearBuffer() : state->uploadBuffer);
        }
        if (upscaled) {
            const auto stageExtent = PresentationUpscaler::StageExtent(width, height, state->extent);
            const auto stage = state->upscaler->Stage(slotIndex, state->surfaceFormat, stageExtent);
            if (drawn) {
                state->presentation->Bind(slotIndex, resident->Image(), width, height, display->pixelFormat, whiteNits, residentLayer);
                state->presentation->RecordStage(commands, slotIndex, stage, state->surfaceFormat, state->surfaceColorSpace, stageExtent, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            } else {
                const AspectFitRect whole{0, 0, stageExtent.width, stageExtent.height};
                state->upscaler->RecordStageTransferDestination(commands, slotIndex);
                if (direct) PresentationScaler::RecordStretchFrom(graphicsContext(), commands, resident->Image(), VK_IMAGE_LAYOUT_GENERAL, width, height, residentFilter, stage, whole, residentLayer);
                else scaler->RecordStretch(commands, stage, whole);
                state->upscaler->RecordStageWritten(commands, slotIndex, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
            }
            state->upscaler->RecordPresent(commands, slotIndex, width, height, barrier.image, state->extent, drawsOver ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        } else if (drawn) {
            state->presentation->Bind(slotIndex, resident->Image(), width, height, display->pixelFormat, whiteNits, residentLayer);
            state->presentation->RecordPresent(commands, slotIndex, barrier.image, state->surfaceFormat, state->surfaceColorSpace, state->extent, drawsOver ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        } else {
            scaler->RecordLetterbox(commands, width, height, barrier.image, state->extent.width, state->extent.height);
            if (direct) PresentationScaler::RecordBlitFrom(graphicsContext(), commands, resident->Image(), VK_IMAGE_LAYOUT_GENERAL, width, height, residentFilter, barrier.image, state->extent.width, state->extent.height, residentLayer);
            else scaler->RecordBlit(commands, barrier.image, state->extent.width, state->extent.height);
        }
        if (dumpFrame) {
            const auto scale = state->nextDumpScreenshot ? 1 : DumpScale();
            if (drawn || direct) {
                const auto extent = PresentationPass::DumpExtent(width, height, scale);
                slot.dumpWidth = extent.width;
                slot.dumpHeight = extent.height;
                slot.dumpScale = 1;
            } else {
                slot.dumpWidth = scaler->SourceWidth();
                slot.dumpHeight = scaler->SourceHeight();
                slot.dumpScale = scale;
            }
            const auto dumpBytes = static_cast<std::size_t>(slot.dumpWidth) * slot.dumpHeight * 4;
            if (!slot.dumpBuffer || slot.dumpBuffer->Bytes().size() != dumpBytes) slot.dumpBuffer = std::make_unique<Graphics::Buffer>(graphicsContext(), dumpBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
            if (drawn) {
                state->presentation->RecordDumpImage(commands, slotIndex, scale, dumpFormat);
                blendPlaneInto(state->presentation->DumpImage(slotIndex), dumpFormat, state->presentation->DumpImageExtent(slotIndex));
                state->presentation->RecordDumpReadback(commands, slotIndex, slot.dumpBuffer->Handle());
            } else if (direct) {
                if (!slot.dumpScaler) slot.dumpScaler = std::make_unique<PresentationScaler>(graphicsContext(), VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_B8G8R8A8_UNORM);
                slot.dumpScaler->EnsureSourceImage(slot.dumpWidth, slot.dumpHeight);
                slot.dumpScaler->RecordBlitInto(commands, resident->Image(), VK_IMAGE_LAYOUT_GENERAL, VK_FILTER_NEAREST, width, height, residentLayer);
                blendPlaneInto(slot.dumpScaler->SourceImage(), VK_FORMAT_B8G8R8A8_UNORM, {slot.dumpWidth, slot.dumpHeight});
                slot.dumpScaler->RecordReadback(commands, slot.dumpBuffer->Handle());
            } else {
                blendPlaneInto(scaler->SourceImage(), scaler->SourceFormat(), {scaler->SourceWidth(), scaler->SourceHeight()});
                scaler->RecordReadback(commands, slot.dumpBuffer->Handle());
            }
        }
        if (resident != nullptr) {
            residentBarrier.srcAccessMask = residentRead;
            residentBarrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
            pipelineBarrier(commands, residentStage | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &residentBarrier);
            Graphics::Recorder::CountBarriers(CommandClass::PresentBlit);
        }
    }
    if (plane != nullptr) {
        bindPlane();
        state->planePass->RecordOverlay(commands, planeSlot, barrier.image, state->surfaceFormat, state->surfaceColorSpace, state->extent, drawn || upscaled ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, overlay || keyboard || padStatusShown ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, false, clearOnly ? AspectFitSize{} : AspectFitSize{width, height});
        if (planeSource.resident != nullptr) {
            planeBarrier.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
            planeBarrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
            pipelineBarrier(commands, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &planeBarrier);
            Graphics::Recorder::CountBarriers(CommandClass::PresentBlit);
        }
    }
    if (keyboard) {
        if (!state->keyboard) state->keyboard = std::make_unique<PerformanceOverlay>(graphicsContext(), state->presentSlots.size());
        state->keyboard->RecordRects(commands, static_cast<std::size_t>(&slot - state->presentSlots.data()), barrier.image, state->surfaceFormat, state->surfaceColorSpace, state->extent, drawn || upscaled || plane != nullptr ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, overlay ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, *systemLayout);
    }
    if (padStatusShown) {
        if (!state->padStatus) state->padStatus = std::make_unique<PerformanceOverlay>(graphicsContext(), state->presentSlots.size());
        state->padStatus->RecordRects(commands, static_cast<std::size_t>(&slot - state->presentSlots.data()), barrier.image, state->surfaceFormat, state->surfaceColorSpace, state->extent, drawn || upscaled || plane != nullptr ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, overlay ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, LayOutPadStatus(*padStatusLines, state->extent, PerformanceOverlay::Corner()));
    }
    if (overlay) {
        if (!state->overlay) state->overlay = std::make_unique<PerformanceOverlay>(graphicsContext(), state->presentSlots.size());
        state->overlay->NotePresent(std::chrono::steady_clock::now(), clearOnly ? VkExtent2D{} : VkExtent2D{width, height}, OverlayPresentInfo{std::exchange(state->presentedAddress, 0), state->presentMode, presentCounters.acquireDrops, ConfiguredFrameLimit() ? ConfiguredFrameLimit()->FramesPerSecond() : 0.0});
        state->overlay->Record(commands, static_cast<std::size_t>(&slot - state->presentSlots.data()), barrier.image, state->surfaceFormat, state->surfaceColorSpace, state->extent, drawn || upscaled || plane != nullptr || keyboard || padStatusShown ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    } else if (!drawn && !upscaled && plane == nullptr && !keyboard && !padStatusShown) {
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = 0;
        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        pipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
        Graphics::Recorder::CountBarriers(CommandClass::PresentBlit);
    }
    if (slot.blitTimed && slot.queries != VK_NULL_HANDLE) state->DeviceFunction<PFN_vkCmdWriteTimestamp>("vkCmdWriteTimestamp")(commands, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, slot.queries, 1);
    check(state->DeviceFunction<PFN_vkEndCommandBuffer>("vkEndCommandBuffer")(commands), "vkEndCommandBuffer");
    APS5_LOG_CHARS_OUT_DEBUG("Presentation command buffer recorded");
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &commands;
    submit.signalSemaphoreCount = 1;
    submit.pSignalSemaphores = &rendered;
    timing.Mark("command_record_scale");
    check(state->DeviceFunction<PFN_vkResetFences>("vkResetFences")(state->device, 1, &slot.fence), "vkResetFences present");
    {
        const Graphics::QueueAccess access(state->queue);
        check(state->DeviceFunction<PFN_vkQueueSubmit>("vkQueueSubmit")(state->queue, 1, &submit, slot.fence), "vkQueueSubmit clear");
    }
    const auto submittedAt = std::chrono::steady_clock::now();
    timing.Mark("queue_submit");
    APS5_LOG_CHARS_OUT_DEBUG("Presentation vkQueueSubmit OK");
    {
        std::lock_guard lock(state->presentMutex);
        slot.kept = resident;
        slot.keptPlane = planeSource.resident;
        slot.imageIndex = index;
        slot.inFlight = true;
        slot.shared = shared;
        slot.dumpRecorded = dumpFrame;
        slot.dumpScreenshot = dumpFrame && state->nextDumpScreenshot;
        slot.dumpPixelFormat = hdrScreenshot ? PqScreenshotFormat(dumpFormat == VK_FORMAT_A2B10G10R10_UNORM_PACK32) : Screenshot::PixelFormat::Bgra8;
        slot.dumpIndex = state->nextDumpIndex;
        slot.recorderSerial = batchesAtBlit;
        slot.previousSerial = state->lastPresentSerial;
        slot.submittedAt = submittedAt;
        state->lastPresentSerial = batchesAtBlit;
        state->presentCursor = (state->presentCursor + 1) % state->presentSlots.size();
        state->queuePending = true;
        state->queueGuestFrame = state->presentingGuestFrame;
        state->traceWidth = width;
        state->traceHeight = height;
        state->queueIndex = index;
        ++presentCounters.presents;
        if (upscaled) upscaledPresents.fetch_add(1, std::memory_order_relaxed);
        if (plane != nullptr) ++presentCounters.planes;
        if (auto* frame = PerformanceContext::Current()) {
            frame->NoteBlit(batchesAtBlit, lastSubmittedAt, submittedAt);
            const auto atFlip = frame->BatchesAtFlip();
            if (atFlip != 0 && batchesAtBlit >= atFlip) presentCounters.batchesAheadOfBlit += batchesAtBlit - atFlip;
            if (frame->FlipReached() != std::chrono::steady_clock::time_point{}) {
                presentCounters.blitSubmitAfterFlipMs += std::chrono::duration<double, std::milli>(submittedAt - frame->FlipReached()).count();
                presentCounters.lastSubmitAfterFlipMs += std::chrono::duration<double, std::milli>(std::max(lastSubmittedAt, submittedAt) - frame->FlipReached()).count();
            }
        }
    }
    return true;
}

void VulkanDevice::LoseDeviceAtTeardownForTest() {
    teardownLossForTest.store(true, std::memory_order_release);
}

std::size_t VulkanDevice::FlipInFlight() {
    static const std::size_t count = [] {
        if (std::getenv("APS5_SYNC_FLIP") != nullptr) return std::size_t{0};
        const char* value = std::getenv("APS5_FLIP_INFLIGHT");
        if (value == nullptr) return std::size_t{1};
        const long parsed = std::strtol(value, nullptr, 10);
        if (parsed >= 0 && parsed <= 2) return static_cast<std::size_t>(parsed);
        std::fprintf(stderr, "[present] APS5_FLIP_INFLIGHT=%s refused (0, 1 or 2 presentations may trail on the GPU); using 1\n", value);
        return std::size_t{1};
    }();
    return count;
}

std::uint64_t VulkanDevice::UpscaledPresents() {
    return upscaledPresents.load(std::memory_order_relaxed);
}

std::uint64_t VulkanDevice::FillCompletionSyncCount() { return fillCompletionSyncs; }

VulkanDevice::PresentStatistics VulkanDevice::PresentCounts() {
    return presentCounters;
}

bool VulkanDevice::PresentWaitsForSlots(const DisplayBuffer* buffer) const {
    if (buffer == nullptr || !state->SharedSlotInFlight()) return false;
    if (buffer->tilingMode == 1) return true;
    if (NoResidentPresent()) return true;
    VkFilter filter = VK_FILTER_LINEAR;
    bool pending = false;
    bool convert = false;
    std::uint32_t layer = 0;
    return PresentableResident(graphicsContext(), *buffer, filter, pending, convert, layer) == nullptr;
}

void VulkanDevice::PrepareDisplayRead(const DisplayBuffer& buffer) const {
    static const bool locked = std::getenv("APS5_NO_EARLY_DISPLAY_FLUSH") != nullptr;
    if (locked) return;
    if (buffer.tilingMode != 1 && !NoResidentPresent()) {
        VkFilter filter = VK_FILTER_LINEAR;
        bool pending = false;
        bool convert = false;
        std::uint32_t layer = 0;
        if (PresentableResident(graphicsContext(), buffer, filter, pending, convert, layer) != nullptr) return;
    }
    GuestMemory::FlushGpuWrites(buffer.address, DisplayBufferSize(buffer));
}

void VulkanDevice::FlipBatches(std::uint64_t& submissions, std::uint64_t& unsignaled) const {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    submissions = state->recorder ? state->recorder->Submissions() : 0;
    unsignaled = profile && state->recorder ? state->recorder->UnsignaledBatches() : 0;
}

double VulkanDevice::RetirePresents(std::size_t keepInFlight) {
    auto& slots = state->presentSlots;
    if (slots.empty()) return 0;
    PerformanceTimer timing("Vulkan.Retire");
    std::lock_guard lock(state->presentMutex);
    const auto status = state->DeviceFunction<PFN_vkGetFenceStatus>("vkGetFenceStatus");
    auto inFlight = static_cast<std::size_t>(std::count_if(slots.begin(), slots.end(), [](const auto& slot) { return slot.inFlight; }));
    double waitedMs = 0;
    bool retired = false;
    for (std::size_t i = 0; i < slots.size() && inFlight != 0; ++i) {
        auto& slot = slots[(state->presentCursor + i) % slots.size()];
        if (!slot.inFlight) continue;
        if (inFlight <= keepInFlight) {
            const auto result = status(state->device, slot.fence);
            if (result == VK_NOT_READY) break;
            check(result, "vkGetFenceStatus present");
            timing.Mark("poll");
        } else {
            const auto start = std::chrono::steady_clock::now();
            state->WaitPresentFence(slot.fence);
            waitedMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            timing.Mark("wait");
        }
        const bool dump = slot.dumpRecorded;
        state->RetireSlot(slot);
        retired = true;
        if (dump) timing.Mark("dump");
        --inFlight;
    }
    if (retired) Graphics::CheckPixelFunctionLds(graphicsContext());
    return waitedMs;
}

double VulkanDevice::FinishPresent() {
    return RetirePresents(0);
}

void VulkanDevice::QueuePresent() {
    if (!state->queuePending) return;
    PerformanceTimer timing("Vulkan.QueuePresent");
    state->queuePending = false;
    const auto index = state->queueIndex;
    require(index < state->rendered.size(), "presented image index is out of range");
    VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    present.waitSemaphoreCount = 1;
    present.pWaitSemaphores = &state->rendered[index];
    present.swapchainCount = 1;
    present.pSwapchains = &state->swapchain;
    present.pImageIndices = &index;
    std::unique_lock presentQueueLock(state->presentQueueMutex, std::defer_lock);
    if (state->presentQueue != VK_NULL_HANDLE) presentQueueLock.lock();
    VkResult presented;
    {
        const Graphics::QueueAccess access(state->presentQueue != VK_NULL_HANDLE ? VK_NULL_HANDLE : state->queue);
        presented = state->DeviceFunction<PFN_vkQueuePresentKHR>("vkQueuePresentKHR")(state->presentQueue != VK_NULL_HANDLE ? state->presentQueue : state->queue, &present);
    }
    if (presented == VK_ERROR_DEVICE_LOST && state->recorder) state->recorder->NoteDeviceLost();
    if (presented == VK_ERROR_OUT_OF_DATE_KHR) state->extent = {0, 0};
    else if (presented != VK_SUBOPTIMAL_KHR) check(presented, "vkQueuePresentKHR");
    if (state->queueGuestFrame && (presented == VK_SUCCESS || presented == VK_SUBOPTIMAL_KHR)) {
        LibcRunReportFramePresented_nid_no_patch();
        state->tracePending = true;
        state->traceSerial = Graphics::Recorder::Presents();
    }
    state->queueGuestFrame = false;
    timing.Mark("queue_present");
    APS5_LOG_OUT_DEBUG("vkQueuePresentKHR queued imageIndex=%u", index);
}

bool VulkanDevice::TakePresentTrace(std::uint32_t& width, std::uint32_t& height, std::uint64_t& serial) {
    if (!state->tracePending) return false;
    state->tracePending = false;
    width = state->traceWidth;
    height = state->traceHeight;
    serial = state->traceSerial;
    return true;
}

bool VulkanDevice::PresentsOnOwnQueue() const {
    return state->presentQueue != VK_NULL_HANDLE;
}

ShaderRecompiler::SpirvTarget VulkanDevice::ComputeTarget(std::uint32_t waveSize) const {
    auto target = Target();
    target.float32FlushToZero = state->float32FlushToZero;
    if (waveSize == 32u && state->computeWave32) target.subgroupSize = 32u;
    return target;
}

bool VulkanDevice::BindlessImagesEnabled() const {
    return state->bindlessTable != nullptr;
}

const std::string& VulkanDevice::BindlessUnsupportedReason() const {
    return state->bindlessUnsupported;
}

bool VulkanDevice::TextureServiceRunning() const {
    return state->textureService != nullptr && state->textureService->WorkerRunning();
}

const Graphics::TextureService* VulkanDevice::BindlessService() const {
    return state->textureService.get();
}

void VulkanDevice::PrimeBindlessDraw(std::span<const std::shared_ptr<const ShaderRecompiler::RecompileResult>> programs) const {
    if (state->textureService == nullptr) return;
    const auto context = graphicsContext();
    for (const auto& program : programs) {
        if (program != nullptr && program->bindlessHeap) Graphics::PrimeBindlessTables(context, program->bindlessTables);
    }
}

void VulkanDevice::BindlessPresentWait() {
    if (!state->textureService || !state->recorder) return;
    if (GuestMemory::GpuMutex().HeldByThisThread()) throw std::runtime_error("bindless present wait under the GPU lock");
    PerformanceTimer timing("Vulkan.BindlessPresentWait");
    const auto started = std::chrono::steady_clock::now();
    std::uint64_t serial = 0;
    {
        std::lock_guard lock(GuestMemory::GpuMutex());
        if (!state->textureService->WorkerRunning()) return;
        serial = state->textureService->PresentSerial(*state->recorder);
        if (serial != 0 && !state->recorder->HasTimeline()) state->recorder->Sync();
    }
    timing.Mark("present_serial");
    if (serial != 0 && state->recorder->HasTimeline()) state->recorder->WaitSerial(serial);
    timing.Mark("wait_serial");
    const auto waited = serial != 0 ? static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started).count()) : 0u;
    state->textureService->PrepareRevalidation();
    timing.Mark("early_prepare");
    {
        std::lock_guard lock(GuestMemory::GpuMutex());
        timing.Mark("gpu_mutex_wait");
        if (!state->textureService->WorkerRunning()) return;
        if (serial != 0 && state->recorder->HasTimeline()) state->recorder->FinishUpTo(serial);
        timing.Mark("finish_up_to");
        state->textureService->AfterPresentWait(*state->recorder, waited);
        timing.Mark("after_present_wait");
    }
    if (Graphics::BindlessStatsRequested()) std::fprintf(stderr, "%s\n", state->textureService->TakeFrameLine(Graphics::BindlessOldPathNanoseconds()).c_str());
}

std::string VulkanDevice::DeviceName() const {
    return state->properties.deviceName;
}

bool VulkanDevice::MatchesCaptureDevice(const ComputePipelineCapture& capture) const {
    return capture.vendorId == state->properties.vendorID && capture.deviceId == state->properties.deviceID && std::equal(capture.pipelineCacheUuid.begin(), capture.pipelineCacheUuid.end(), state->properties.pipelineCacheUUID);
}

std::uint64_t VulkanDevice::PipelineJournalFingerprint() const {
    return Graphics::PipelineJournalDeviceFingerprint(state->properties);
}

std::string VulkanDevice::DriverInfo() const {
    return state->driverInfo.empty() ? std::to_string(state->properties.driverVersion) : state->driverInfo;
}

VkDriverId VulkanDevice::DriverId() const {
    return state->driverId;
}

bool VulkanDevice::BdaAtomicsUsable() const {
    return AgcDriver::BdaAtomicsUsable(state->driverId);
}

bool VulkanDevice::RasterOrderGroupUsable() const {
    return AgcDriver::RasterOrderGroupUsable(state->driverId);
}

bool VulkanDevice::CalibrateClock(double& gpuNs, std::chrono::steady_clock::time_point& cpu) const {
    if (state->calibratedTimestamps == nullptr) return false;
    const std::array<VkCalibratedTimestampInfoKHR, 2> domains{VkCalibratedTimestampInfoKHR{VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_KHR, nullptr, VK_TIME_DOMAIN_DEVICE_KHR}, VkCalibratedTimestampInfoKHR{VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_KHR, nullptr, state->hostTimeDomain}};
    std::array<std::uint64_t, 2> stamps{};
    std::uint64_t deviation = 0;
    if (state->calibratedTimestamps(state->device, static_cast<std::uint32_t>(domains.size()), domains.data(), stamps.data(), &deviation) != VK_SUCCESS) return false;
#ifdef _WIN32
    LARGE_INTEGER counter{};
    LARGE_INTEGER frequency{};
    QueryPerformanceCounter(&counter);
    const auto now = std::chrono::steady_clock::now();
    QueryPerformanceFrequency(&frequency);
    const double sinceNs = static_cast<double>(static_cast<std::uint64_t>(counter.QuadPart) - stamps[1]) * 1e9 / static_cast<double>(frequency.QuadPart);
#else
    timespec monotonic{};
    clock_gettime(state->hostTimeDomain == VK_TIME_DOMAIN_CLOCK_MONOTONIC_RAW_KHR ? CLOCK_MONOTONIC_RAW : CLOCK_MONOTONIC, &monotonic);
    const auto now = std::chrono::steady_clock::now();
    const double sinceNs = static_cast<double>(static_cast<std::uint64_t>(monotonic.tv_sec) * 1000000000ull + static_cast<std::uint64_t>(monotonic.tv_nsec) - stamps[1]);
#endif
    gpuNs = static_cast<double>(stamps[0]) * state->properties.limits.timestampPeriod;
    cpu = now - std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double, std::nano>(sinceNs));
    return true;
}

const std::uint32_t* VulkanDevice::WorkGroupCountLimit() const {
    return state->properties.limits.maxComputeWorkGroupCount;
}

void VulkanDevice::setWorkGroupCountLimitX(std::uint32_t limit) {
    state->properties.limits.maxComputeWorkGroupCount[0] = limit;
    if (state->contextReady) state->context.limits.maxComputeWorkGroupCount[0] = limit;
}

void VulkanDevice::setWorkGroupCountLimitY(std::uint32_t limit) {
    state->properties.limits.maxComputeWorkGroupCount[1] = limit;
    if (state->contextReady) state->context.limits.maxComputeWorkGroupCount[1] = limit;
}

std::uint64_t VulkanDevice::StorageBufferRangeLimit() const {
    return state->properties.limits.maxStorageBufferRange;
}

std::uint64_t VulkanDevice::DeviceLocalBytes() const {
    const auto memory = Graphics::CappedDeviceLocalHeaps(state->memoryProperties);
    std::uint64_t largest = 0;
    for (std::uint32_t i = 0; i < memory.memoryHeapCount; ++i) {
        if ((memory.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0) largest = std::max<std::uint64_t>(largest, memory.memoryHeaps[i].size);
    }
    return largest;
}

std::uint32_t VulkanDevice::VendorId() const {
    return state->properties.vendorID;
}

bool VulkanDevice::SupportsImageFormat(VkFormat format, VkImageUsageFlags usage) const {
    VkImageFormatProperties properties{};
    const auto query = state->InstanceFunction<PFN_vkGetPhysicalDeviceImageFormatProperties>("vkGetPhysicalDeviceImageFormatProperties");
    return query(state->physical, format, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, usage, 0, &properties) == VK_SUCCESS;
}

bool VulkanDevice::SupportsVertexBufferFormat(VkFormat format) const {
    return Graphics::QueryVertexBufferFormat(graphicsContext(), format);
}

ShaderRecompiler::SpirvTarget VulkanDevice::Target() const {
    require(state->shaderProfile != nullptr, "shader device profile is unavailable");
    auto target = state->shaderProfile->Target();
    target.float32FlushToZero = state->float32FlushToZero && !state->float32FlushComputeOnly;
    target.float16HostNans = state->float16HostNans;
    target.float16FusedFma = state->float16FusedFma;
    target.fusedExactArithmetic = state->fusedExactArithmetic;
    target.hostInterpolationFirst = state->hostInterpolationFirst;
    target.float32DenormPreserve = state->float32DenormPreserve;
    target.float16WidenNans = state->float16WidenNans;
    target.float16NarrowNans = state->float16NarrowNans;
    target.fmaFloat16 = state->fmaFloat16;
    target.fmaFloat32 = state->fmaFloat32;
    target.shaderImageMinLod = state->shaderImageMinLod;
    target.barycentricBuiltinsReadFragCoord = state->barycentricBuiltinsReadFragCoord;
    if (state->barycentricBuiltinsWrong) {
        target.fragmentShaderBarycentricEnabled = false;
        target.fragmentBarycentricBuiltins = false;
    }
    return target;
}

Graphics::SampleOrder VulkanDevice::HostSampleOrder(const Graphics::State& graphics) const {
    if (!graphics.sampleLocationGrid) return {};
    return Graphics::HostSampleLocationsFor(graphicsContext(), graphics).order;
}

ShaderRecompiler::SpirvTarget VulkanDevice::buildTarget() const {
    const auto& limits = state->properties.limits;
    ShaderRecompiler::SpirvTarget target{VK_API_VERSION_1_1, state->spirv14 ? 0x00010400u : 0x00010300u, state->subgroup.subgroupSize, ShaderRecompiler::BdaAbi::Version, state->capabilities, state->spirvExtensions, false, {limits.maxComputeWorkGroupSize[0], limits.maxComputeWorkGroupSize[1], limits.maxComputeWorkGroupSize[2]}, limits.maxComputeWorkGroupInvocations, limits.maxComputeSharedMemorySize, {}, {}};
    target.fragmentShaderBarycentricEnabled = state->fragmentShaderBarycentric;
    target.fragmentBarycentricBuiltins = state->fragmentBarycentricBuiltins;
    target.nonConstantImageOffsets = state->maintenance8;
    const ShaderRecompiler::TexelOffsetLimits guest{};
    target.texelOffsetLimits = {std::max(limits.minTexelOffset, guest.minSample), std::min(static_cast<std::int32_t>(limits.maxTexelOffset), guest.maxSample), std::max(limits.minTexelGatherOffset, guest.minGather), std::min(static_cast<std::int32_t>(limits.maxTexelGatherOffset), guest.maxGather)};
    if (target.texelOffsetLimits != guest) target.texelOffsetLimits.maxLodBias = limits.maxSamplerLodBias;
    target.shaderImageMinLod = state->shaderImageMinLod;
    target.narrowSubgroupClock = state->narrowSubgroupClock;
    target.float64DenormPreserve = state->float64DenormPreserve;
    target.float16DenormPreserve = state->float16DenormPreserve;
    target.coupledF16F64Denorms = state->coupledF16F64Denorms;
    target.spannedWaves = state->spannedWaves;
    target.spannedAnySubgroup = state->spannedAnySubgroup;
    target.bindlessImages = state->bindlessImages;
    target.bindlessFragmentSubgroups = (state->subgroup.supportedStages & VK_SHADER_STAGE_FRAGMENT_BIT) != 0;
    target.depthRangeRemap = !state->depthRangeUnrestricted;
    target.fixedPushSlots = state->graphicsPipelineLibrary;
    target.registrationModules = state->graphicsPipelineLibrary;
    target.robustBufferAccess2 = state->robustBufferAccess2;
    target.exactRobustLoads = state->exactRobustLoads;
    target.waveLdsMemoryBarriers = !state->subgroupControlBarriers;
    target.largePixelFunctionLdsBuffer = state->driverId == VK_DRIVER_ID_NVIDIA_PROPRIETARY || state->driverId == VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS || state->driverId == VK_DRIVER_ID_INTEL_OPEN_SOURCE_MESA;
    target.pixelFunctionStorageDwords = state->pixelFunctionStorageDwords;
    target.deviceScopeLdsMemoryBarriers = !state->workgroupScopeFences;
    target.ldsLockFences = state->ldsLockFences;
    target.laneOrderedLdsAtomics = state->laneOrderedLdsAtomics;
    target.deviceAtomicWorkgroupMemoryBarriers = state->deviceAtomicWorkgroupMemoryBarriers;
    target.coherentLoopLoadBarriers = state->coherentLoopLoadBarriers;
    target.meshWindowBuffer = state->driverId == VK_DRIVER_ID_NVIDIA_PROPRIETARY && std::getenv("APS5_NO_MESH_WINDOW_BUFFER") == nullptr;
    target.meshInlineFunctions = state->driverId == VK_DRIVER_ID_NVIDIA_PROPRIETARY && std::getenv("APS5_NO_MESH_INLINE_FUNCTIONS") == nullptr;
    target.spannedShuffleThroughMemory = state->driverId == VK_DRIVER_ID_NVIDIA_PROPRIETARY && std::getenv("APS5_NO_SPANNED_SHUFFLE_EXCHANGE") == nullptr;
    target.spannedUnreachableStays = std::getenv("APS5_SPANNED_UNREACHABLE_STAYS") != nullptr;
    target.spannedUnreachableVerify = std::getenv("APS5_VERIFY_SPANNED_UNREACHABLE_STAYS") != nullptr;
    target.twoLaneSpanReadInline = state->driverId == VK_DRIVER_ID_NVIDIA_PROPRIETARY && std::getenv("APS5_NO_TWO_LANE_SPAN_READ_INLINE") == nullptr;
#ifdef _WIN32
    target.laneReadShuffle = state->driverId == VK_DRIVER_ID_NVIDIA_PROPRIETARY && std::getenv("APS5_NO_LANE_READ_SHUFFLE") == nullptr;
#endif
    target.allowBdaLookupUnroll = state->driverId == VK_DRIVER_ID_MESA_LLVMPIPE;
    target.inlineNanRepairs = (state->driverId == VK_DRIVER_ID_NVIDIA_PROPRIETARY || state->driverId == VK_DRIVER_ID_AMD_PROPRIETARY) && std::getenv("APS5_SPLIT_NAN_REPAIRS") == nullptr;
    target.sharedInt64Atomics = state->sharedInt64Atomics;
    target.srgbDecodeFormats = state->srgbDecodeFormats & ~state->srgbCopyFormats;
    target.storageReadFormats = state->storageReadFormats;
    target.maxImageArrayLayers = limits.maxImageArrayLayers;
    if (state->bindlessImages || ShaderRecompiler::PipelineSpecialization::RuntimeDescriptorFields(true) ||
        ShaderRecompiler::PipelineSpecialization::RuntimeGraphicsFields(false)) {
        Graphics::Context tables{};
        tables.physical = state->physical;
        tables.formatProperties = state->InstanceFunction<PFN_vkGetPhysicalDeviceFormatProperties>("vkGetPhysicalDeviceFormatProperties");
        tables.imageFormatProperties = state->InstanceFunction<PFN_vkGetPhysicalDeviceImageFormatProperties>("vkGetPhysicalDeviceImageFormatProperties");
        tables.limits = limits;
        describeDescriptorIndexing(tables);
        const auto heap = state->bindlessImages ? Graphics::DescriptorHeap::DeviceCapacities(tables) : Graphics::DescriptorHeap::Capacities{};
        const auto afterBind = state->recordsAfterBindLimits ? state->descriptorIndexingProperties : VkPhysicalDeviceDescriptorIndexingPropertiesEXT{};
        const auto missingPlaceholders = Graphics::MissingPlaceholderHeaps(state->nullDescriptor, state->storageImageMultisample, state->imageInt64Atomics, [&](const Graphics::PlaceholderImageShape& shape) { return Graphics::PlaceholderImageSupported(tables, shape); });
        target.descriptorLimits = ShaderRecompiler::DescriptorTargetLimits{limits.maxPerStageResources, limits.maxPerStageDescriptorStorageBuffers, limits.maxPerStageDescriptorSampledImages, limits.maxPerStageDescriptorStorageImages, limits.maxPerStageDescriptorSamplers, limits.maxDescriptorSetStorageBuffers, limits.maxDescriptorSetSampledImages, limits.maxDescriptorSetStorageImages, limits.maxDescriptorSetSamplers, tables.imageTableCapacity, Graphics::StorageTableCapacity(tables), tables.samplerTableCapacity,
            heap.samplers, heap.sampledImages, heap.storageImages, afterBind.maxPerStageUpdateAfterBindResources, afterBind.maxPerStageDescriptorUpdateAfterBindStorageBuffers, afterBind.maxPerStageDescriptorUpdateAfterBindSampledImages, afterBind.maxPerStageDescriptorUpdateAfterBindStorageImages, afterBind.maxPerStageDescriptorUpdateAfterBindSamplers,
            afterBind.maxDescriptorSetUpdateAfterBindStorageBuffers, afterBind.maxDescriptorSetUpdateAfterBindSampledImages, afterBind.maxDescriptorSetUpdateAfterBindStorageImages, afterBind.maxDescriptorSetUpdateAfterBindSamplers, missingPlaceholders};
    }
    target.vertexSubgroups = (state->subgroup.supportedStages & VK_SHADER_STAGE_VERTEX_BIT) != 0;
    target.tessellationEvaluationSubgroups = (state->subgroup.supportedStages & VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT) != 0;
    target.pixelWave32Subgroups = state->pixelWave32;
    if (state->meshShader) {
        const auto& mesh = state->meshLimits;
        target.mesh = ShaderRecompiler::MeshTargetLimits{{mesh.maxMeshWorkGroupSize[0], mesh.maxMeshWorkGroupSize[1], mesh.maxMeshWorkGroupSize[2]}, mesh.maxMeshWorkGroupInvocations, std::min(mesh.maxMeshSharedMemorySize, mesh.maxMeshPayloadAndSharedMemorySize), mesh.maxMeshOutputVertices, mesh.maxMeshOutputPrimitives, mesh.maxMeshOutputComponents, std::min(mesh.maxMeshOutputMemorySize, mesh.maxMeshPayloadAndOutputMemorySize), mesh.meshOutputPerVertexGranularity, mesh.meshOutputPerPrimitiveGranularity};
    }
    if (state->tessellationShader) target.tessellation = ShaderRecompiler::TessellationTargetLimits{limits.maxTessellationPatchSize, limits.maxTessellationControlPerVertexInputComponents, limits.maxTessellationControlPerVertexOutputComponents, limits.maxTessellationControlPerPatchOutputComponents, limits.maxTessellationControlTotalOutputComponents, limits.maxTessellationEvaluationInputComponents, limits.maxTessellationEvaluationOutputComponents};
    return target;
}

std::optional<ShaderRecompiler::GeometryStageLimits> VulkanDevice::GeometryLimits() const {
    if (!state->geometryShader) return std::nullopt;
    const auto& limits = state->properties.limits;
    return ShaderRecompiler::GeometryStageLimits{limits.maxGeometryInputComponents, limits.maxGeometryOutputComponents, limits.maxGeometryOutputVertices, limits.maxGeometryTotalOutputComponents, limits.maxFragmentInputComponents};
}

std::uint32_t VulkanDevice::MaxFragmentInputComponents() const {
    return state->properties.limits.maxFragmentInputComponents;
}

bool VulkanDevice::PrimitiveListRestart() const {
    return state->primitiveListRestart;
}

bool VulkanDevice::DualSrcBlend() const {
    return state->dualSrcBlend;
}

bool VulkanDevice::SamplerFilterMinmax() const {
    return state->samplerFilterMinmax;
}

bool VulkanDevice::SamplerMirrorClampToEdge() const {
    return state->samplerMirrorClampToEdge;
}

bool VulkanDevice::BorderColorSwizzle() const {
    return state->borderColorSwizzle;
}

bool VulkanDevice::ConservativeRasterization() const {
    return state->conservativeRasterization;
}

VkShaderStageFlags VulkanDevice::SubgroupStages() const {
    return state->subgroup.supportedStages;
}

bool VulkanDevice::ProvokingVertexLast() const {
    return state->provokingVertexLast;
}

bool VulkanDevice::GraphicsPipelineLibraries() const {
    return state->graphicsPipelineLibrary;
}

std::pair<VkBuffer, std::uint64_t> VulkanDevice::scratchPoolHeader(const ShaderRecompiler::RecompileResult& shader) const {
    std::lock_guard lock(state->scratchPoolsMutex);
    const auto found = state->scratchPools.find(shader.Identity());
    if (found == state->scratchPools.end() || found->second == nullptr) return {VK_NULL_HANDLE, 0};
    return {found->second->buffer->Handle(), found->second->headerBytes};
}

namespace {

VulkanDevice::DescriptorLimitsForTest& descriptorLimitClamp() {
    static VulkanDevice::DescriptorLimitsForTest clamp;
    return clamp;
}

std::mutex& descriptorLimitClampMutex() {
    static std::mutex mutex;
    return mutex;
}

std::atomic<bool> descriptorLimitsClamped{false};

void clampDescriptorLimits(Graphics::Context& context) {
    if (!descriptorLimitsClamped.load(std::memory_order_acquire)) return;
    VulkanDevice::DescriptorLimitsForTest clamp;
    {
        std::lock_guard lock(descriptorLimitClampMutex());
        clamp = descriptorLimitClamp();
    }
    const auto apply = [](std::uint32_t value, auto&... limits) {
        if (value == 0u) return;
        ((limits = std::min<std::uint32_t>(limits, value)), ...);
    };
    auto& indexed = context.descriptorIndexingLimits;
    apply(clamp.stageStorageBuffers, context.limits.maxPerStageDescriptorStorageBuffers);
    apply(clamp.updateAfterBindStageStorageBuffers != 0u ? clamp.updateAfterBindStageStorageBuffers : clamp.stageStorageBuffers, indexed.maxPerStageDescriptorUpdateAfterBindStorageBuffers);
    apply(clamp.stageResources, context.limits.maxPerStageResources);
    apply(clamp.updateAfterBindStageResources != 0u ? clamp.updateAfterBindStageResources : clamp.stageResources, indexed.maxPerStageUpdateAfterBindResources);
    apply(clamp.setStorageBuffers, context.limits.maxDescriptorSetStorageBuffers, indexed.maxDescriptorSetUpdateAfterBindStorageBuffers);
    if (!clamp.storageBufferUpdateAfterBind) context.storageBufferUpdateAfterBind = false;
}

}

void VulkanDevice::ClampDescriptorLimitsForTest(std::uint32_t stageStorageBuffers, std::uint32_t stageResources, std::uint32_t setStorageBuffers) {
    ClampDescriptorLimitsForTest({stageStorageBuffers, stageResources, setStorageBuffers});
}

void VulkanDevice::ClampDescriptorLimitsForTest(const DescriptorLimitsForTest& limits) {
    std::lock_guard lock(descriptorLimitClampMutex());
    descriptorLimitClamp() = limits;
    descriptorLimitsClamped.store(true, std::memory_order_release);
}

Graphics::Context VulkanDevice::graphicsContext() const {
    static const bool noCache = std::getenv("APS5_NO_CONTEXT_CACHE") != nullptr;
    if (state->contextReady && !noCache) {
        if (!descriptorLimitsClamped.load(std::memory_order_acquire)) return state->context;
        auto context = state->context;
        clampDescriptorLimits(context);
        return context;
    }
    auto context = buildContext();
    clampDescriptorLimits(context);
    return context;
}

void VulkanDevice::describeDescriptorIndexing(Graphics::Context& context) const {
    context.descriptorIndexing = state->descriptorIndexing;
    context.descriptorIndexingLimits = state->descriptorIndexingProperties;
    context.runtimeDescriptorArray = state->runtimeDescriptorArray;
    context.partiallyBound = state->descriptorBindingPartiallyBound;
    context.variableDescriptorCount = state->descriptorBindingVariableDescriptorCount;
    context.sampledImageUpdateAfterBind = state->sampledImageUpdateAfterBind;
    context.storageBufferUpdateAfterBind = state->storageBufferUpdateAfterBind;
    context.imageTableCapacity = Graphics::ImageTableCapacity(context);
    context.samplerTableCapacity = Graphics::SamplerTableCapacity(context);
    context.imageTableUpdateAfterBind = Graphics::ImageTableUpdateAfterBind(context);
    context.samplerTableUpdateAfterBind = Graphics::SamplerTableUpdateAfterBind(context);
}

Graphics::Context VulkanDevice::buildContext() const {
    auto context = Graphics::Context{
        state->device,
        state->physical,
        state->queue,
        state->pool,
        state->contextDeviceProc != nullptr ? state->contextDeviceProc : state->deviceProc,
        state->InstanceFunction<PFN_vkGetPhysicalDeviceFormatProperties>("vkGetPhysicalDeviceFormatProperties"),
        state->InstanceFunction<PFN_vkGetPhysicalDeviceImageFormatProperties>("vkGetPhysicalDeviceImageFormatProperties"),
        state->memoryProperties,
        state->properties.limits,
        state->tessellationShader,
        state->meshShader,
        state->meshLimits,
        state->depthClipControl,
        state->depthRangeUnrestricted,
        true,
        state->subgroup,
        state->fragmentBarycentricBuiltins,
        state->samplerAnisotropy,
        state->textureCompressionBC,
        state->detiler.get(),
        state->colorTransfer.get(),
        state->bufferPool,
        state->textureCache.get(),
        state->pipelineCache ? state->pipelineCache->Handle() : VK_NULL_HANDLE
    };
    context.depthClamp = state->depthClamp;
    context.hostImportAlignment = state->hostImportAlignment;
    context.pipelineCacheSynchronization = state->pipelineCache && (PipelineCacheSnapshotsExcludeCreation(state->driverId) || !state->computeCompileHelper.empty()) ? &state->pipelineCache->Synchronization() : nullptr;
    context.driverId = state->driverId;
    context.individuallyFreeDescriptorSets = state->individuallyFreeDescriptorSets;
    context.hostImportsInHeapUsage = Graphics::HostImportsInHeapUsage(state->driverId);
    context.queryBatchesNeedFence = Graphics::QueryBatchesNeedFence(state->driverId);
    context.tessellationPipelineCache = state->tessellationPipelineCache;
    context.persistPipelineJournal = state->persistPipelines;
    context.orderedInterlockEpilogs = state->orderedInterlockEpilogs;
    context.hostPointerImport = state->hostPointerImport;
    context.dmaBufImport = state->dmaBufImport;
    context.sparseBinding = state->sparseBinding;
    context.sparseResidencyBuffer = state->sparseResidencyBuffer;
    context.sparseResidencyAliased = state->sparseResidencyAliased;
    context.sparseResidencyImage2D = state->sparseResidencyImage2D;
    context.residencyNonResidentStrict = state->properties.sparseProperties.residencyNonResidentStrict == VK_TRUE;
    context.sparseImageFormatProperties = state->sparseResidencyImage2D ? state->InstanceFunction<PFN_vkGetPhysicalDeviceSparseImageFormatProperties>("vkGetPhysicalDeviceSparseImageFormatProperties") : nullptr;
    context.depthClipEnable = state->depthClipEnable;
    context.queueFamily = state->queueFamily;
    context.queueTimestamps = state->queueTimestamps;
    context.sparseFamily = state->sparseFamily;
    context.sparseQueue = state->sparseQueue;
    context.sparseQueueMutex = &state->sparseQueueMutex;
    context.settleQueue = state->settlePool != VK_NULL_HANDLE ? state->settleQueue : VK_NULL_HANDLE;
    context.settlePool = state->settlePool;
    context.settleFamily = state->settleFamily;
    context.settleQueueMutex = &state->settleQueueMutex;
    context.presentQueueMutex = &state->presentQueueMutex;
    context.recorder = state->recorder.get();
    context.descriptorCache = state->descriptorCache.get();
    context.vertexInputs = state->vertexInputs.get();
    context.vertexFormats = &state->vertexFormats;
    context.samplerCache = state->samplerCache.get();
    context.drawIndirectFirstInstance = state->drawIndirectFirstInstance;
    context.multiDrawIndirect = state->multiDrawIndirect;
    context.dualSrcBlend = state->dualSrcBlend;
    context.logicOp = state->logicOp;
    context.independentBlend = state->independentBlend;
    context.depthBounds = state->depthBounds;
    context.depthBiasClamp = state->depthBiasClamp;
    context.samplerFilterMinmax = state->samplerFilterMinmax;
    context.samplerFilterMinmaxAcrossMips = state->samplerFilterMinmax && state->driverId != VK_DRIVER_ID_MESA_LLVMPIPE;
    context.speculatesPointerLoads = state->driverId == VK_DRIVER_ID_MESA_LLVMPIPE;
    context.samplerMirrorClampToEdge = state->samplerMirrorClampToEdge;
    context.nonSeamlessCubeMap = state->nonSeamlessCubeMap;
    context.borderColorSwizzle = state->borderColorSwizzle;
    context.borderColorSwizzleFromImage = state->borderColorSwizzleFromImage;
    context.mergedCoverageSampleCounts = state->mergedCoverageSampleCounts;
    context.customBorderColor = state->customBorderColor;
    context.maxCustomBorderColorSamplers = state->maxCustomBorderColorSamplers;
    context.customBorderColorSamplers = &state->customBorderColorSamplers;
    context.truncatedCoverageSampleCounts = state->truncatedCoverageSampleCounts;
    context.mixedAttachmentSamples = state->mixedAttachmentSamples;
    context.conservativeRasterization = state->conservativeRasterization;
    context.meshWave32 = state->meshWave32;
    context.pixelWave32 = state->pixelWave32;
    context.provokingVertexLast = state->provokingVertexLast;
    context.graphicsPipelineLibrary = state->graphicsPipelineLibrary;
    context.pipelineLinkTimeOptimization = state->pipelineLinkTimeOptimization;
    context.dynamicColorWriteMask = state->dynamicColorWriteMask;
    context.dynamicDepthBiasEnable = state->dynamicDepthBiasEnable;
    context.depthBiasControl = state->depthBiasControl;
    context.depthBiasForceUnorm = state->depthBiasForceUnorm;
    context.depthBiasFloat = state->depthBiasFloat;
    context.depthBiasExact = state->depthBiasExact;
    context.memoryPolicy = state->memoryPolicy;
    context.maxMemoryAllocationSize = state->maxMemoryAllocationSize;
    context.provokingVertexModePerPipeline = state->provokingVertexModePerPipeline;
    context.drawIndirectCount = state->drawIndirectCount;
    context.occlusionQueryPrecise = state->occlusionQueryPrecise;
    context.emptyBuffer = state->emptyBuffer ? state->emptyBuffer->Handle() : VK_NULL_HANDLE;
    context.oversizedBuffer = state->oversizedBuffer ? state->oversizedBuffer->Handle() : VK_NULL_HANDLE;
    context.exactRobustLoads = state->exactRobustLoads;
    context.copiedWriters = state->copiedWriters.get();
    context.functions = state->functionsReady ? &state->deviceFunctions : nullptr;
    context.imageInt64Atomics = state->imageInt64Atomics;
    describeDescriptorIndexing(context);
    context.geometryShader = state->geometryShader;
    context.multiViewport = state->multiViewport;
    context.largePoints = state->largePoints;
    context.sampleRateShading = state->sampleRateShading;
    context.fillModeNonSolid = state->fillModeNonSolid;
    context.wideLines = state->wideLines;
    context.maintenance5 = state->maintenance5;
    context.storageImageMultisample = state->storageImageMultisample;
    context.storageImageWriteWithoutFormat = state->storageImageWriteWithoutFormat;
    context.shaderClipDistance = state->shaderClipDistance;
    context.shaderCullDistance = state->shaderCullDistance;
    context.shaderTerminateInvocation = state->shaderTerminateInvocation;
    context.nullDescriptors = state->shaderProfile != nullptr && state->shaderProfile->NullDescriptors();
    context.bufferInt64Atomics = state->bufferInt64Atomics;
    context.atomicLockTable = state->atomicLockTable ? state->atomicLockTable->DeviceAddress() : 0;
    context.shaderSampleCounter = state->shaderSampleCounter.get();
    context.placeholderImages = state->placeholderImages.get();
    context.bindlessTable = state->bindlessTable.get();
    context.textureService = state->textureService.get();
    context.viewportIndexLayer = state->viewportIndexLayer;
    context.imageFormatList = state->imageFormatList;
    context.imageViewFormatReinterpretation = state->imageViewFormatReinterpretation;
    context.imageFormatProperties2 = state->InstanceFunction<PFN_vkGetPhysicalDeviceImageFormatProperties2>("vkGetPhysicalDeviceImageFormatProperties2");
    context.storageImageFormats = &state->storageImageFormats;
    context.demoteToHelperInvocation = state->demoteToHelperInvocation;
    context.earlyFragmentSampleMaskTestBeforeSampleCounting = state->earlyFragmentSampleMaskTestBeforeSampleCounting;
    context.staticSampleMaskStopsShading = state->driverId != VK_DRIVER_ID_MOLTENVK;
    context.fmaFloat16 = state->fmaFloat16;
    context.fmaFloat32 = state->fmaFloat32;
    context.primitiveListRestart = state->primitiveListRestart;
    context.imageViewMinLod = state->imageViewMinLod;
    context.imageViewMinLodExtension = state->imageViewMinLodExtension;
    context.shaderResourceMinLod = state->shaderResourceMinLod;
    context.shaderImageMinLod = state->shaderImageMinLod;
    context.pipelineExecutableInfo = state->pipelineExecutableInfo;
    context.maintenance8 = state->maintenance8;
    context.pushDescriptors = state->pushDescriptors;
    context.depthUploadImage = state->depthUploadImage;
    context.srgbDecodeFormats = state->srgbDecodeFormats;
    context.srgbCopyFormats = state->srgbCopyFormats;
    context.scaledSampledFormats = state->scaledSampledFormats;
    context.optionalSampledFormats = state->optionalSampledFormats;
    context.sampleLocationSampleCounts = state->sampleLocationSampleCounts;
    context.sampleLocationGridSampleCounts = state->sampleLocationGridSampleCounts;
    context.sampleLocationGridSizes = state->sampleLocationGridSizes;
    context.shaderStencilExport = state->shaderStencilExport;
    context.memoryProperties2 =state->memoryBudget ? state->InstanceFunction<PFN_vkGetPhysicalDeviceMemoryProperties2>("vkGetPhysicalDeviceMemoryProperties2") : nullptr;
    context.singlePassStorage = state->storageImageWithoutFormat;
    context.cacheReclaim = Graphics::ReleaseTextureCaches;
    context.retainedImageReclaim = Graphics::ReleaseRetainedImageMemory;
    return context;
}

VulkanDevice::IndirectDrawSupport VulkanDevice::DrawIndirectSupport() const {
    return {state->drawIndirectFirstInstance, state->multiDrawIndirect, state->drawIndirectCount, state->indexedIndirectPatches};
}

std::optional<std::string> VulkanDevice::KnownDrawRejection(const Graphics::State& graphics, std::span<const Graphics::CompiledShader> shaders) const {
    return Graphics::KnownValidationFailure(graphicsContext(), shaders, graphics);
}

bool VulkanDevice::DrawDescriptorsFit(const Graphics::State& graphics, std::span<const Graphics::CompiledShader> shaders) const {
    static const bool noCache = std::getenv("APS5_NO_CONTEXT_CACHE") != nullptr;
    if (state->contextReady && !noCache && !descriptorLimitsClamped.load(std::memory_order_acquire)) return Graphics::DrawDescriptorsFit(state->context, graphics, shaders);
    return Graphics::DrawDescriptorsFit(graphicsContext(), graphics, shaders);
}

void VulkanDevice::ColorMetadataPass(const Graphics::ColorMetadataPass& pass) {
    Graphics::RunColorMetadataPass(graphicsContext(), pass);
}

void VulkanDevice::DepthExpandPass(const Graphics::DepthExpandPass& pass) {
    Graphics::RunDepthExpandPass(graphicsContext(), pass);
}

bool VulkanDevice::PrebuildGraphicsLibraries(const Graphics::ShaderStages& stages, std::span<const Graphics::CompiledShader> shaders) {
    PerformanceTimer timing("Vulkan.GraphicsPipelinePrebuild");
    const auto context = graphicsContext();
    if (!context.graphicsPipelineLibrary || context.descriptorCache == nullptr) return false;
    Graphics::State state{};
    state.stages = stages;
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.color.format = VK_FORMAT_R8G8B8A8_UNORM;
    state.color.exportIndex = 0;
    state.colors.push_back(state.color);
    state.hasColorTarget = true;
    state.blend.colorWriteMask = 15;
    state.blends.push_back(state.blend);
    state.renderExtent = {1, 1};
    std::vector<Graphics::CompiledShader> group(shaders.begin(), shaders.end());
    if (group.size() == 1u) {
        const bool vertex = group.front().stage == ShaderRecompiler::ShaderStage::Fragment;
        static const auto stub = [](bool vertexStub) {
            auto result = std::make_shared<ShaderRecompiler::RecompileResult>();
            const std::uint32_t model = vertexStub ? 0u : 4u;
            std::vector<std::uint32_t> words{0x07230203u, 0x00010000u, 0u, 6u, 0u, 0x00020011u, 1u, 0x0003000eu, 0u, 1u, 0x0005000fu, model, 4u, 0x6e69616du, 0u};
            if (!vertexStub) words.insert(words.end(), {0x00030010u, 4u, 7u});
            words.insert(words.end(), {0x00020013u, 2u, 0x00030021u, 3u, 2u, 0x00050036u, 2u, 4u, 0u, 3u, 0x000200f8u, 5u, 0x000100fdu, 0x00010038u});
            result->spirv = std::move(words);
            result->variantId = vertexStub ? ~std::uint64_t{0} - 1u : ~std::uint64_t{0} - 2u;
            result->runtimeAbiVersion = ShaderRecompiler::RuntimeAbi::Version;
            return result;
        };
        static const auto vertexStub = stub(true);
        static const auto fragmentStub = stub(false);
        if (vertex) group.insert(group.begin(), {ShaderRecompiler::ShaderStage::Vertex, vertexStub.get(), 0u});
        else group.push_back({ShaderRecompiler::ShaderStage::Fragment, fragmentStub.get(), Graphics::PipelinePushSlotBytes});
    }
    const auto layouts = Graphics::DescribeSetLayouts(context, group);
    return Graphics::Pipeline::Prebuild(context, state, Graphics::VertexInputLayout{}, layouts.View(), group);
}

namespace {
std::uint64_t GraphicsLibrariesKey(std::span<const Graphics::CompiledShader> shaders) {
    std::uint64_t key = 0xcbf29ce484222325ull;
    for (const auto& shader : shaders) key = (key ^ (shader.program != nullptr ? shader.program->PipelineVariantId() : 0ull)) * 0x100000001b3ull;
    return key;
}
}

bool VulkanDevice::QueueGraphicsLibrariesAhead(std::span<const Graphics::CompiledShader> shaders) {
    if (!state->graphicsPipelineLibrary || Graphics::DefersPipelineBuild(shaders)) return false;
    const auto key = GraphicsLibrariesKey(shaders);
    {
        std::lock_guard keyLock(state->prebuiltGraphicsKeysMutex);
        if (state->prebuiltGraphicsKeys.count(key) != 0 || state->prebuildingGraphicsKeys.count(key) != 0 || !state->queuedGraphicsKeys.insert(key).second) return false;
    }
    graphicsLibrariesQueued.fetch_add(1, std::memory_order_relaxed);
    return true;
}

bool VulkanDevice::PrebuildGraphicsLibrariesAhead(const Graphics::ShaderStages& stages, std::span<const Graphics::CompiledShader> shaders) {
    std::uint64_t spirvBytes = 0;
    for (const auto& shader : shaders) {
        if (shader.program != nullptr) spirvBytes += shader.program->spirv.size() * sizeof(std::uint32_t);
    }
    const CompileMemory::Background admission(PipelineCompileMemory(), spirvBytes, state->prebuildStop.get_token());
    return admission.Admitted() && PrebuildGraphicsLibraries(stages, shaders);
}

bool VulkanDevice::PrebuildGraphicsLibrariesOnFirstVisit(const Graphics::ShaderStages& stages, std::span<const Graphics::CompiledShader> shaders, bool queued) {
    if (Graphics::DefersPipelineBuild(shaders)) return false;
    const auto key = GraphicsLibrariesKey(shaders);
    {
        std::unique_lock keyLock(state->prebuiltGraphicsKeysMutex);
        if (queued) {
            if (state->queuedGraphicsKeys.erase(key) == 0) return false;
            graphicsLibrariesBuiltAhead.fetch_add(1, std::memory_order_relaxed);
        } else {
            if (state->prebuildingGraphicsKeys.contains(key)) {
                const PipelineBuildClockPause pause(HostStall::guestBlocking);
                state->prebuiltGraphicsKeysSettled.wait(keyLock, [&] { return !state->prebuildingGraphicsKeys.contains(key); });
            }
            if (state->prebuiltGraphicsKeys.count(key) != 0) return false;
            if (state->queuedGraphicsKeys.erase(key) != 0) graphicsLibrariesTakenOver.fetch_add(1, std::memory_order_relaxed);
        }
        state->prebuildingGraphicsKeys.insert(key);
    }
    const auto settle = [&] {
        {
            std::lock_guard keyLock(state->prebuiltGraphicsKeysMutex);
            state->prebuildingGraphicsKeys.erase(key);
            state->prebuiltGraphicsKeys.insert(key);
        }
        state->prebuiltGraphicsKeysSettled.notify_all();
    };
    bool built = false;
    try {
        built = PrebuildGraphicsLibraries(stages, shaders);
    } catch (const std::exception& error) {
        APS5_LOG_OUT("shader library prebuild skipped: %s", error.what());
    } catch (...) {
        settle();
        throw;
    }
    settle();
    return built;
}

bool VulkanDevice::RequestDrawPipeline(const Graphics::State& graphics, std::span<const Graphics::CompiledShader> shaders) {
    static const bool enabled = [] { const char* text = std::getenv("APS5_HANDOVER_PIPELINES"); return text != nullptr && std::strcmp(text, "1") == 0; }();
    if (!enabled) return false;
    if (state->handoverClosed.load(std::memory_order_acquire)) {
        Graphics::NoteHandoverRefusal(Graphics::HandoverRefusal::Retired);
        return false;
    }
    if (!state->contextReady) {
        Graphics::NoteHandoverRefusal(Graphics::HandoverRefusal::Unready);
        return false;
    }
    return Graphics::RequestDrawPipeline(graphicsContext(), graphics, shaders, &DriverDetail::SubmitPipelinePrebuild);
}

std::shared_ptr<Graphics::Pipeline> VulkanDevice::PrebuildDrawPipeline(const Graphics::State& graphics, std::span<const Graphics::CompiledShader> shaders) {
    if (!state->contextReady) return {};
    return Graphics::PrebuildDrawPipeline(graphicsContext(), graphics, shaders);
}

Graphics::PreparedDrawPtr VulkanDevice::PrepareDraw(const Graphics::State& graphics, const Pm4::DrawParameters& draw, std::span<const Graphics::CompiledShader> shaders, bool plan) const {
    if (!state->contextReady) return nullptr;
    return Graphics::PrepareDraw(state->context, graphics, draw, shaders, plan);
}

Graphics::DrawResult VulkanDevice::Draw(const Graphics::State& graphics, const Pm4::DrawParameters& draw, std::span<const Graphics::CompiledShader> shaders, std::span<const Graphics::GuestMemorySnapshot> snapshots, std::shared_ptr<const DrawRecipe>* recipe, const DrawTraceContext* trace, std::uint64_t shape, const Graphics::PreparedDraw* prepared, std::optional<std::uint64_t> borderColorTable, const std::function<bool()>& deviceCurrent) {
    startJournalReplay();
    for (const auto& shader : shaders) {
        require(shader.program != nullptr, "missing compiled shader");
        ShaderRecompiler::RuntimeAbi::RequireVersion(shader.program->runtimeAbiVersion);
    }
    static const bool traceDraws = std::getenv("APS5_TRACE_DRAWS") != nullptr;
    if (traceDraws) APS5_LOG_OUT("VulkanDevice::Draw indices=%u instances=%u indexSize=%u address=0x%llx shaders=%zu colorTarget=%u", draw.indexCount, draw.instanceCount, draw.indexSize, static_cast<unsigned long long>(draw.indexAddress), shaders.size(), static_cast<unsigned>(graphics.hasColorTarget));
    const auto context = Graphics::WithBorderColorTable(graphicsContext(), borderColorTable);
    const auto result = Graphics::Draw(context, graphics, draw, shaders, snapshots, recipe, trace, shape, prepared, deviceCurrent);
    if (traceDraws) APS5_LOG_CHARS_OUT("VulkanDevice::Draw complete");
    return result;
}

bool VulkanDevice::DrawInputsInPlace() const {
    return state->memoryPolicy.drawInputsInPlace;
}

namespace {

bool ResourceCacheEnabled() {
    static const bool noResourceCache = std::getenv("APS5_NO_RESOURCE_CACHE") != nullptr;
    static const bool noTextureCache = std::getenv("APS5_NO_TEXTURE_CACHE") != nullptr;
    return !noResourceCache && !noTextureCache;
}

bool TemplateDataRefresh() {
    static const bool enabled = std::getenv("APS5_NO_TEMPLATE_DATA_REFRESH") == nullptr;
    return enabled;
}

bool DispatchMove() {
    static const bool enabled = std::getenv("APS5_NO_DISPATCH_MOVE") == nullptr && TemplateDataRefresh();
    return enabled;
}

namespace {

void FlushBufferDepthPlanes(const ShaderRecompiler::RecompileResult& shader) {
    for (const auto& binding : shader.bindings) {
        if (binding.role != ShaderRecompiler::DescriptorRole::GuestBuffers) continue;
        for (std::size_t at = 0; at + 4u <= binding.guestDescriptor.size(); at += 4u) {
            const auto* words = binding.guestDescriptor.data() + at;
            const auto base = static_cast<std::uint64_t>(words[0]) | (static_cast<std::uint64_t>(words[1] & 0xffffu) << 32u);
            const auto stride = (words[1] >> 16u) & 0x3fffu;
            const auto records = static_cast<std::uint64_t>(words[2]);
            const auto bytes = stride != 0 ? records * stride : records;
            if (base != 0 && bytes != 0) static_cast<void>(Graphics::FlushDepthPlanes(base, static_cast<std::size_t>(bytes)));
        }
    }
}

}

std::size_t DispatchMoveBytes() {
    static const std::size_t bytes = [] {
        const char* text = std::getenv("APS5_DISPMOVE_MAX_KIB");
        return static_cast<std::size_t>(text != nullptr ? std::strtoull(text, nullptr, 10) : 1024ull) * 1024u;
    }();
    return bytes;
}

ResourceCache::Key DispatchContentKey(const Graphics::CompiledShader& shader, VkDevice device, bool movable = true) {
    auto key = Graphics::ShaderResources::ContentKey(shader, !TemplateDataRefresh(), movable && DispatchMove());
    const auto deviceHandle = reinterpret_cast<std::uint64_t>(device);
    key.push_back(static_cast<std::uint32_t>(deviceHandle));
    key.push_back(static_cast<std::uint32_t>(deviceHandle >> 32u));
    return key;
}

enum DispatchPhase : std::size_t { PhaseReap, PhaseResources, PhaseResourcesInsert, PhaseResourcesComplete, PhaseResourcesImages, PhaseResourcesUpload, PhaseResourcesDescriptors, PhaseResourcesOther, PhaseResourcesALocked, PhaseResourcesAddress, PhaseResourcesAUnlocked, PhaseResourcesRevalidate, PhaseResourcesFullBuild, PhaseResourcesHookWaits, PhaseProof, PhasePipeline, PhaseDecide, PhaseArgumentRead, PhaseRecordCommands, PhaseRecordKeeps, PhaseRecordDataRefresh, PhaseRecordBind, PhaseRecordMarks, PhaseRecordCompletion, PhaseRecord, PhaseSync, DispatchPhaseCount };
constexpr std::array<const char*, DispatchPhaseCount> DispatchPhaseNames{"reap", "resources", "resources: cache insert", "resources: complete (wall)", "resources: B images", "resources: B upload", "resources: B descriptors", "resources: B bda+other", "resources: A locked (bda)", "resources: address bindings (bda)", "resources A (unlocked)", "resources: revalidate", "resources: full build (locked)", "resources: hook waits", "proof", "pipeline", "decide", "argument read", "record: commands", "record: keeps", "record: data refresh", "record: bind+dispatch", "record: marks", "record: completion", "record", "sync"};
constexpr std::size_t DispatchRows = static_cast<std::size_t>(DispatchPhaseCount) + static_cast<std::size_t>(Graphics::LookupOutcomes::Count);

const char* DispatchRowName(std::size_t row) {
    if (row < DispatchPhaseCount) return DispatchPhaseNames[row];
    static const std::array<std::string, Graphics::LookupOutcomes::Count> imageRows = [] {
        std::array<std::string, Graphics::LookupOutcomes::Count> rows;
        for (std::size_t kind = 0; kind < Graphics::LookupOutcomes::Count; ++kind) rows[kind] = std::string("images: ") + Graphics::LookupOutcomes::Name(static_cast<Graphics::LookupOutcomes::Kind>(kind));
        return rows;
    }();
    return imageRows[row - DispatchPhaseCount].c_str();
}

}

struct PreparedDispatch {
    std::shared_ptr<Graphics::ShaderResources> resources;
    std::shared_ptr<Graphics::ShaderResources> cached;
    ResourceCache::Key key;
    bool exact = false;
    double prepareMs = 0;
    std::uint64_t dispatchThreads = 0;
    enum PreparePhase : std::size_t { PrepareKey, PrepareFind, PreparePrecollect, PreparePresync, PrepareStageA, PreparePhaseCount };
    std::array<double, PreparePhaseCount> phaseMs{};
    std::uint64_t presyncSerial = 0;
    std::shared_ptr<ComputePipelineObjects> objects;
    std::vector<std::uint32_t> describedLayoutKey;
};

struct RecipeHit {
    std::shared_ptr<const Recipe> recipe;
    std::shared_ptr<Graphics::ShaderResources> resources;
    std::shared_ptr<ComputePipelineObjects> objects;
    std::uint64_t presyncSerial = 0;
    bool indirect = false;
    double precheckMs = 0;
};

namespace {

struct PresyncCounters {
    std::atomic<std::uint64_t> checked{0};
    std::atomic<std::uint64_t> presyncs{0};
    std::atomic<std::uint64_t> waitedUs{0};
    std::atomic<std::uint64_t> keyChecks{0};
    std::atomic<std::uint64_t> keyWaits{0};
    std::atomic<std::int64_t> lastReport{0};
};

PresyncCounters& Presyncs() {
    static PresyncCounters counters;
    return counters;
}

bool CachedPrecollect() {
    static const bool cachedPrecollect = std::getenv("APS5_NO_CACHED_PRECOLLECT") == nullptr;
    return cachedPrecollect;
}

bool NoPresync() {
    static const bool noPresync = std::getenv("APS5_NO_PRESYNC") != nullptr;
    return noPresync;
}

bool SyncEachDispatch() {
    static const bool syncEachDispatch = std::getenv("APS5_SYNC_DISPATCH") != nullptr;
    return syncEachDispatch;
}

bool TraceDispatchIo() {
    static const bool traceIo = std::getenv("APS5_TRACE_DISPATCH_IO") != nullptr;
    return traceIo;
}

void WatchMemory(std::uint64_t programAddress) {
    struct Range {
        std::uint64_t address = 0;
        std::uint64_t bytes = 0;
    };
    static const std::vector<Range> ranges = [] {
        std::vector<Range> parsed;
        const char* text = std::getenv("APS5_WATCH_MEMORY");
        if (text == nullptr) return parsed;
        while (true) {
            char* end = nullptr;
            const auto address = std::strtoull(text, &end, 16);
            const auto bytes = *end == ':' ? std::strtoull(end + 1, &end, 16) : 0ull;
            if (address == 0 || bytes == 0 || (*end != ',' && *end != '\0')) throw std::runtime_error("APS5_WATCH_MEMORY takes <hex address>:<hex bytes>[,...]");
            parsed.push_back({address, bytes});
            if (*end == '\0') break;
            text = end + 1;
        }
        if (!SyncEachDispatch()) throw std::runtime_error("APS5_WATCH_MEMORY needs APS5_SYNC_DISPATCH=1");
        return parsed;
    }();
    if (ranges.empty()) return;
    static AgcDriver::Mutex mutex;
    static auto& history = *new std::deque<std::pair<std::uint64_t, std::vector<std::uint8_t>>>;
    static bool written = false;
    std::lock_guard lock(mutex);
    if (written) return;
    static auto& addresses = *new std::vector<std::uint64_t>;
    if (addresses.empty()) {
        std::vector<std::uint64_t> found;
        for (const auto& range : ranges) {
            std::uint64_t address = 0;
            for (std::uint64_t high = 0; high < 16 && address == 0; ++high) {
                const auto candidate = (range.address & 0xfffffffffull) | (high << 36u);
                if (GuestMemory::Accessible(reinterpret_cast<const void*>(candidate), static_cast<std::size_t>(range.bytes))) address = candidate;
            }
            if (address == 0) return;
            found.push_back(address);
        }
        addresses = std::move(found);
        for (std::size_t i = 0; i < ranges.size(); ++i) std::fprintf(stderr, "[watch] watching 0x%llx+0x%llx\n", static_cast<unsigned long long>(addresses[i]), static_cast<unsigned long long>(ranges[i].bytes));
    }
    std::vector<std::uint8_t> contents;
    for (std::size_t i = 0; i < ranges.size(); ++i) {
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(addresses[i]);
        if (!GuestMemory::Accessible(bytes, static_cast<std::size_t>(ranges[i].bytes))) return;
        contents.insert(contents.end(), bytes, bytes + ranges[i].bytes);
    }
    if (history.empty() || history.back().second != contents) {
        history.emplace_back(programAddress, std::move(contents));
        if (history.size() > 64) history.pop_front();
    }
    if (!Graphics::LoopGuardTripped()) return;
    written = true;
    for (std::size_t i = 0; i < history.size(); ++i) {
        char name[64];
        std::snprintf(name, sizeof(name), "watch_%02zu_%llx.bin", i, static_cast<unsigned long long>(history[i].first));
        std::ofstream(name, std::ios::binary).write(reinterpret_cast<const char*>(history[i].second.data()), static_cast<std::streamsize>(history[i].second.size()));
    }
    std::fprintf(stderr, "[watch] loop guard tripped: %zu contents written (watch_*.bin, oldest first)\n", history.size());
}

struct IndirectHold {
    std::array<double, DispatchRows> phaseMs{};
    std::array<std::uint64_t, DispatchRows> phaseCounts{};
    std::uint64_t count = 0;
    double totalMs = 0;
    double maxMs = 0;
    std::string maxPhases;
    std::uint64_t writersScanned = 0;
    std::uint64_t drawWritersScanned = 0;
    std::size_t maxWriters = 0;
    std::chrono::steady_clock::time_point lastReport = std::chrono::steady_clock::now();
};

struct DispatchCounters {
    std::array<double, DispatchRows> phaseTotals{};
    std::uint64_t profiledDispatches = 0;
    IndirectHold indirectHold;
    std::uint64_t cacheHits = 0, cacheMisses = 0, cacheInvalidated = 0, templateRefreshed = 0, templateSameWords = 0, templateByNumber = 0;
    double templateRevalidateMs = 0;
    std::uint64_t procLookups = 0, preBarriersRecorded = 0, preBarriersSkipped = 0;
    std::chrono::steady_clock::time_point cacheReport = std::chrono::steady_clock::now();
};

DispatchCounters& Dispatches() {
    static DispatchCounters counters;
    return counters;
}

enum RecipeMiss : std::size_t { MissNoRecipe, MissDevice, MissTemplateGone, MissObjectsGone, MissNotRecordable, RecipeMissCount };
constexpr std::array<const char*, RecipeMissCount> RecipeMissNames{"no recipe", "device", "template gone", "objects gone", "not recordable"};
constexpr std::array<const char*, RecipeMissCount> DrawRecipeMissNames{"no recipe", "device", "template gone", "targets gone", "not recordable"};
constexpr std::array<const char*, static_cast<std::size_t>(Graphics::ShaderResources::ProofPath::Count)> ProofPathNames{"fast", "T1 refreshed", "full"};
constexpr std::array<const char*, static_cast<std::size_t>(Graphics::ShaderResources::ProofFailure::Count)> ProofFailureNames{"none", "imports", "evicted", "pending", "changed", "keys", "other"};

struct RecipeCounters {
    struct Kind {
        std::atomic<std::uint64_t> hits{0};
        std::array<std::atomic<std::uint64_t>, RecipeMissCount> precheckMisses{};
        std::array<std::atomic<std::uint64_t>, static_cast<std::size_t>(Graphics::ShaderResources::ProofPath::Count)> proofPaths{};
        std::array<std::atomic<std::uint64_t>, static_cast<std::size_t>(Graphics::ShaderResources::ProofFailure::Count)> rebuilds{};
        std::atomic<std::uint64_t> rebuildDevice{0};
        std::atomic<std::uint64_t> presyncsFromRecipe{0}, presyncsRecomputed{0}, presyncWaits{0};
        std::atomic<std::uint64_t> dataRefreshed{0}, dataSkipped{0}, refreshByWords{0};
        std::atomic<std::uint64_t> restarts{0}, attaches{0}, verified{0}, verifyReplaced{0};
        std::atomic<std::uint64_t> precheckNs{0}, proofNs{0}, recordNs{0};
    };
    std::array<Kind, 3> kinds;
    std::atomic<std::int64_t> lastReport{0};
};

RecipeCounters& Recipes() {
    static RecipeCounters counters;
    return counters;
}

constexpr std::size_t MoveRefusals = static_cast<std::size_t>(Graphics::ShaderResources::MoveRefusal::Count);

struct DispatchMoveCounters {
    std::atomic<std::uint64_t> checked{0}, exact{0}, moved{0}, buffers{0}, bytes{0};
    std::atomic<std::uint64_t> rebuilt{0}, kept{0}, served{0}, inPlace{0};
    std::atomic<std::uint64_t> recipeChecked{0}, recipeMoved{0}, recipeBuffers{0}, recipeInPlace{0}, recipeBytes{0}, recipeRefused{0};
    std::array<std::atomic<std::uint64_t>, 5> sizes{};
    std::array<std::atomic<std::uint64_t>, MoveRefusals> refused{};
    std::array<std::atomic<std::uint64_t>, MoveRefusals> filtered{};
    std::atomic<std::int64_t> lastReport{0};
};

DispatchMoveCounters& DispatchMoves() {
    static DispatchMoveCounters counters;
    return counters;
}

void reportDispatchMove() {
    auto& moves = DispatchMoves();
    const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    auto last = moves.lastReport.load();
    if (nowMs - last < 10000 || !moves.lastReport.compare_exchange_strong(last, nowMs)) return;
    static DispatchMoveCounters previous;
    const auto take = [](const std::atomic<std::uint64_t>& counter, std::atomic<std::uint64_t>& prior) {
        const auto current = counter.load(std::memory_order_relaxed);
        return static_cast<unsigned long long>(current - prior.exchange(current, std::memory_order_relaxed));
    };
    const auto list = [&](const std::array<std::atomic<std::uint64_t>, MoveRefusals>& counters, std::array<std::atomic<std::uint64_t>, MoveRefusals>& priors) {
        std::string text;
        unsigned long long total = 0;
        char item[80];
        for (std::size_t i = 1; i < MoveRefusals; ++i) {
            const auto count = take(counters[i], priors[i]);
            total += count;
            if (count == 0) continue;
            std::snprintf(item, sizeof(item), "%s %s %llu", text.empty() ? "" : ",", Graphics::ShaderResources::MoveRefusalName(static_cast<Graphics::ShaderResources::MoveRefusal>(i)), count);
            text += item;
        }
        std::snprintf(item, sizeof(item), "%llu (", total);
        return std::string(item) + text + ")";
    };
    const auto checked = take(moves.checked, previous.checked);
    const auto exact = take(moves.exact, previous.exact);
    const auto moved = take(moves.moved, previous.moved);
    const auto buffers = take(moves.buffers, previous.buffers);
    const auto bytes = take(moves.bytes, previous.bytes);
    const auto inPlace = take(moves.inPlace, previous.inPlace);
    const auto rebuilt = take(moves.rebuilt, previous.rebuilt);
    const auto kept = take(moves.kept, previous.kept);
    const auto served = take(moves.served, previous.served);
    const auto recipeChecked = take(moves.recipeChecked, previous.recipeChecked);
    const auto recipeMoved = take(moves.recipeMoved, previous.recipeMoved);
    const auto recipeBuffers = take(moves.recipeBuffers, previous.recipeBuffers);
    const auto recipeInPlace = take(moves.recipeInPlace, previous.recipeInPlace);
    const auto recipeBytes = take(moves.recipeBytes, previous.recipeBytes);
    const auto recipeRefused = take(moves.recipeRefused, previous.recipeRefused);
    unsigned long long sizes[5];
    for (std::size_t i = 0; i < 5; ++i) sizes[i] = take(moves.sizes[i], previous.sizes[i]);
    const auto refused = list(moves.refused, previous.refused);
    const auto filtered = list(moves.filtered, previous.filtered);
    AgcDriver::ProfilePrint_nid_no_patch("[dispmove] (10 s) %llu template hits checked: %llu with every read-only buffer where it was built, %llu with %llu moved ones (%llu bound in place, %.2f MiB snapshotted; per dispatch up to 1 KiB %llu, 16 KiB %llu, 256 KiB %llu, 4 MiB %llu, more %llu); refused %s at stage A (the hit was dropped before the record), %s at record; after a refusal: %llu rebuilt, %llu inserted beside the movable template (kept), %llu served by an exact entry; moved-buffer recipe hits %llu: %llu with %llu moved ones (%llu bound in place, %.2f MiB snapshotted), %llu rebuilt\n", checked, exact, moved, buffers, inPlace, static_cast<double>(bytes) / 1048576.0, sizes[0], sizes[1], sizes[2], sizes[3], sizes[4], filtered.c_str(), refused.c_str(), rebuilt, kept, served, recipeChecked, recipeMoved, recipeBuffers, recipeInPlace, static_cast<double>(recipeBytes) / 1048576.0, recipeRefused);
}

void noteDispatchMoveSize(std::size_t bytes) {
    auto& moves = DispatchMoves();
    const std::size_t bucket = bytes <= 1024 ? 0 : bytes <= 16384 ? 1 : bytes <= 262144 ? 2 : bytes <= 4194304 ? 3 : 4;
    moves.sizes[bucket].fetch_add(1, std::memory_order_relaxed);
}

void reportRecipes() {
    auto& recipes = Recipes();
    const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    auto last = recipes.lastReport.load();
    if (nowMs - last < 10000 || !recipes.lastReport.compare_exchange_strong(last, nowMs)) return;
    const auto take = [](std::atomic<std::uint64_t>& counter) { return static_cast<unsigned long long>(counter.exchange(0, std::memory_order_relaxed)); };
    for (std::size_t kind = 0; kind < 3; ++kind) {
        auto& counters = recipes.kinds[kind];
        const auto hits = take(counters.hits);
        std::string misses, proofs, rebuilds;
        char text[64];
        for (std::size_t i = 0; i < RecipeMissCount; ++i) {
            std::snprintf(text, sizeof(text), "%s%s %llu", i == 0 ? "" : ", ", (kind == 2 ? DrawRecipeMissNames : RecipeMissNames)[i], take(counters.precheckMisses[i]));
            misses += text;
        }
        for (std::size_t i = 0; i < ProofPathNames.size(); ++i) {
            std::snprintf(text, sizeof(text), "%s%s %llu", i == 0 ? "" : ", ", ProofPathNames[i], take(counters.proofPaths[i]));
            proofs += text;
        }
        for (std::size_t i = 1; i < ProofFailureNames.size(); ++i) {
            std::snprintf(text, sizeof(text), "%s%s %llu", i == 1 ? "" : ", ", ProofFailureNames[i], take(counters.rebuilds[i]));
            rebuilds += text;
        }
        std::snprintf(text, sizeof(text), ", device %llu", take(counters.rebuildDevice));
        rebuilds += text;
        const auto perHit = [&](std::atomic<std::uint64_t>& ns) { return hits != 0 ? static_cast<double>(take(ns)) / 1000.0 / static_cast<double>(hits) : 0.0; };
        const auto precheckUs = perHit(counters.precheckNs);
        const auto proofUs = perHit(counters.proofNs);
        const auto recordUs = perHit(counters.recordNs);
        AgcDriver::ProfilePrint_nid_no_patch("[recipe] %s (10 s): hits %llu; pre-check misses: %s; proofs: %s; rebuilds: %s; presyncs from the recipe %llu (recomputed %llu, waited %llu); data refreshes recorded %llu / skipped by hash %llu (%llu decided by words: data hits); restarts %llu, attaches %llu; us per hit: pre-check %.1f, proof %.1f, record %.1f; verified %llu (object replaced %llu)\n", kind == 0 ? "dispatch" : kind == 1 ? "indirect" : "draw", hits, misses.c_str(), proofs.c_str(), rebuilds.c_str(), take(counters.presyncsFromRecipe), take(counters.presyncsRecomputed), take(counters.presyncWaits), take(counters.dataRefreshed), take(counters.dataSkipped), take(counters.refreshByWords), take(counters.restarts), take(counters.attaches), precheckUs, proofUs, recordUs, take(counters.verified), take(counters.verifyReplaced));
    }
}

struct DispatchTimer {
    bool profile;
    bool indirect;
    std::size_t spirvWords;
    std::uint64_t programAddress;
    std::array<double, DispatchRows> callMs{};
    std::chrono::steady_clock::time_point start;
    std::chrono::steady_clock::time_point phaseStart;
    DispatchTimer(bool profile, bool indirect, std::size_t spirvWords, std::uint64_t programAddress) : profile(profile), indirect(indirect), spirvWords(spirvWords), programAddress(programAddress), start(std::chrono::steady_clock::now()), phaseStart(start) {}
    void add(DispatchPhase which, double ms) {
        if (!profile) return;
        auto& d = Dispatches();
        callMs[which] += ms;
        d.phaseTotals[which] += ms;
        if (indirect) d.indirectHold.phaseMs[which] += ms;
    }
    void phase(DispatchPhase which) {
        if (!profile) return;
        const auto now = std::chrono::steady_clock::now();
        const auto ms = std::chrono::duration<double, std::milli>(now - phaseStart).count();
        add(which, ms);
        phaseStart = now;
        if (ms > 1000) AgcDriver::ProfilePrint_nid_no_patch("[dispatch] %s took %.0f ms (%zu words, program 0x%llx)\n", DispatchRowName(which), ms, spirvWords, static_cast<unsigned long long>(programAddress));
    }
    void restart() { phaseStart = std::chrono::steady_clock::now(); }
    std::string formatCall() const {
        std::string text;
        char row[96];
        for (std::size_t i = 0; i < DispatchRows; ++i) {
            if (callMs[i] == 0) continue;
            std::snprintf(row, sizeof(row), " %s=%.2fms", DispatchRowName(i), callMs[i]);
            text += row;
        }
        return text;
    }
    static void countDispatch(bool profile) {
        if (!profile) return;
        auto& d = Dispatches();
        if (++d.profiledDispatches % 1000 != 0) return;
        std::string report;
        for (std::size_t row = 0; row < DispatchPhaseCount; ++row) {
            if (d.phaseTotals[row] != 0) report += " " + std::string(DispatchRowName(row)) + "=" + std::to_string(static_cast<long long>(d.phaseTotals[row] / 1000)) + "s";
        }
        AgcDriver::ProfilePrint_nid_no_patch("[dispatch] %llu dispatches, phase totals:%s\n", static_cast<unsigned long long>(d.profiledDispatches), report.c_str());
    }
    void finish(std::uint64_t lookupsBefore, const char* groupsText, bool indirectHold) const {
        if (!profile) return;
        auto& d = Dispatches();
        d.procLookups += Graphics::DeviceProcLookups() - lookupsBefore;
        const auto now = std::chrono::steady_clock::now();
        const auto totalMs = std::chrono::duration<double, std::milli>(now - start).count();
        if (totalMs > 100) AgcDriver::ProfilePrint_nid_no_patch("[dispatch] %s %zu words: program=0x%llx%s\n", groupsText, spirvWords, static_cast<unsigned long long>(programAddress), formatCall().c_str());
        if (!indirectHold) return;
        auto& hold = d.indirectHold;
        ++hold.count;
        hold.totalMs += totalMs;
        if (totalMs > hold.maxMs) {
            hold.maxMs = totalMs;
            hold.maxPhases = formatCall();
        }
        if (now - hold.lastReport <= std::chrono::seconds(10)) return;
        hold.lastReport = now;
        std::string report;
        for (std::size_t i = 0; i < DispatchRows; ++i) {
            if (hold.phaseMs[i] == 0 && hold.phaseCounts[i] == 0) continue;
            char text[112];
            if (hold.phaseCounts[i] != 0) std::snprintf(text, sizeof(text), " %s %llux %.0f ms", DispatchRowName(i), static_cast<unsigned long long>(hold.phaseCounts[i]), hold.phaseMs[i]);
            else std::snprintf(text, sizeof(text), " %s %.0f ms", DispatchRowName(i), hold.phaseMs[i]);
            report += text;
        }
        AgcDriver::ProfilePrint_nid_no_patch("[indirect] %llu indirect dispatches spent %.0f ms inside the device call (10 s; max %.1f ms:%s), by phase (the 'resources: ...' rows split 'resources'; 'hook waits' overlaps them; 'images: ...' rows are the lookups by outcome, count x ms, inside 'B images'):%s; copied-writer lists scanned per decision: dispatch avg %.1f (max %zu), draw avg %.1f\n", static_cast<unsigned long long>(hold.count), hold.totalMs, hold.maxMs, hold.maxPhases.c_str(), report.c_str(), hold.count != 0 ? static_cast<double>(hold.writersScanned) / hold.count : 0.0, hold.maxWriters, hold.count != 0 ? static_cast<double>(hold.drawWritersScanned) / hold.count : 0.0);
        hold.phaseMs = {};
        hold.phaseCounts = {};
        hold.count = 0;
        hold.totalMs = 0;
        hold.maxMs = 0;
        hold.maxPhases.clear();
        hold.writersScanned = 0;
        hold.drawWritersScanned = 0;
        hold.maxWriters = 0;
    }
};

}

struct RecordedDispatch {
    const Graphics::Context* context;
    const Graphics::CompiledShader* shader;
    std::shared_ptr<Graphics::ShaderResources> resources;
    std::shared_ptr<ComputePipelineObjects> objects;
    VkShaderStageFlags pushStages;
    const std::array<std::byte, Graphics::PipelinePushConstantBytes>* pushBytes;
    std::uint32_t x, y, z;
    std::uint64_t arguments;
    const Graphics::HostImport* argumentImport;
    std::uint64_t programAddress;
    enum class DataRefresh { None, Words, Hash };
    DataRefresh dataRefresh;
    std::uint64_t dataWordsHash;
    double revalidateMs;
    DispatchTimer* timer;
    std::optional<std::pair<std::uint64_t, std::size_t>> htileClear;
    bool refreshed = false;
    bool resourceKeyMatched = false;
    bool indirect = false;
    std::shared_ptr<Graphics::ShaderResources::DrawBindings> bindings{};
    std::uint64_t cpuArguments = 0;
    int cpuReason = 0;
    std::array<std::uint32_t, 3> threadGroup{};
    std::array<std::uint32_t, 3> threadLimit{};
};

struct DispatchCompletion {
    const Graphics::Context& context;
    const std::array<Graphics::CompiledShader, 1>& shaders;
    VkShaderStageFlags pushStages;
    const std::array<std::byte, Graphics::PipelinePushConstantBytes>& pushBytes;
    const std::shared_ptr<ComputePipelineObjects>& objects;
    const std::shared_ptr<Graphics::ShaderResources>& resources;
    const ResourceCache::Key& contentKey;
    bool cacheable;
    bool fromCache;
    double revalidateMs;
    const std::shared_ptr<Graphics::ShaderResources::DrawBindings>& overlay;
    std::uint64_t lookupsBefore;
    DispatchTimer& timer;
    PerformanceTimer& timing;
    char* groupsText;
};

VkDevice VulkanDevice::Device() const {
    return state->device;
}

bool VulkanDevice::DmaBufImportSelected() const {
    return Graphics::DmaBufImportSelected(graphicsContext());
}

VulkanDevice::DispatchMoveCount VulkanDevice::DispatchMoveCounts() {
    auto& moves = DispatchMoves();
    DispatchMoveCount count{moves.checked.load(), moves.exact.load(), moves.moved.load(), 0, 0, moves.rebuilt.load(), moves.kept.load(), moves.served.load(), moves.inPlace.load(), moves.recipeMoved.load()};
    for (std::size_t i = 1; i < MoveRefusals; ++i) {
        count.refused += moves.refused[i].load();
        count.filtered += moves.filtered[i].load();
    }
    return count;
}

bool VulkanDevice::DispatchRecipes() {
    static const bool noDispatchRecipe = std::getenv("APS5_NO_DISPATCH_RECIPE") != nullptr;
    return !noDispatchRecipe;
}

bool VulkanDevice::VerifyRecipes() {
    static const bool verifyRecipe = std::getenv("APS5_VERIFY_RECIPE") != nullptr;
    return verifyRecipe;
}

bool VulkanDevice::TemplateDataRefresh() {
    return AgcDriver::TemplateDataRefresh();
}

void VulkanDevice::NoteRecipe(RecipeEvent event, bool indirect) {
    NoteRecipe(event, indirect ? RecipeKind::Indirect : RecipeKind::Dispatch);
}

void VulkanDevice::NoteRecipe(RecipeEvent event, RecipeKind kind) {
    auto& counters = Recipes().kinds[static_cast<std::size_t>(kind)];
    (event == RecipeEvent::Restart ? counters.restarts : counters.attaches).fetch_add(1, std::memory_order_relaxed);
}

void VulkanDevice::NoteDrawRecipeMiss(DrawRecipePrecheck miss) {
    auto& counters = Recipes().kinds[static_cast<std::size_t>(RecipeKind::Draw)];
    counters.precheckMisses[miss == DrawRecipePrecheck::NoRecipe ? MissNoRecipe : MissDevice].fetch_add(1, std::memory_order_relaxed);
}

std::uint64_t VulkanDevice::DrawRecipeHits() {
    return Recipes().kinds[static_cast<std::size_t>(RecipeKind::Draw)].hits.load(std::memory_order_relaxed);
}

RecipeOutcome VulkanDevice::DrawFromRecipe(const Graphics::State& graphics, const Pm4::DrawParameters& draw, std::span<const Graphics::CompiledShader> shaders, std::span<const Graphics::GuestMemorySnapshot> snapshots, const std::shared_ptr<const DrawRecipe>& recipe, const DrawTraceContext* trace, const std::function<bool()>& deviceCurrent) {
    PerformanceTimer timing("Vulkan.DrawFromRecipe");
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    auto& counters = Recipes().kinds[static_cast<std::size_t>(RecipeKind::Draw)];
    if (recipe->device != state->device) {
        counters.rebuildDevice.fetch_add(1, std::memory_order_relaxed);
        return RecipeOutcome::Rebuild;
    }
    const auto context = graphicsContext();
    const auto outcome = Graphics::DrawWithRecipe(context, graphics, draw, shaders, snapshots, *recipe, trace, deviceCurrent);
    if (outcome.miss == Graphics::DrawRecipeMiss::RecorderLost) return RecipeOutcome::RecorderLost;
    if (!outcome.recorded) {
        switch (outcome.miss) {
            case Graphics::DrawRecipeMiss::NotRecordable: counters.precheckMisses[MissNotRecordable].fetch_add(1, std::memory_order_relaxed); break;
            case Graphics::DrawRecipeMiss::TargetGone:
            case Graphics::DrawRecipeMiss::ObjectsGone: counters.precheckMisses[MissObjectsGone].fetch_add(1, std::memory_order_relaxed); break;
            case Graphics::DrawRecipeMiss::TemplateGone: counters.precheckMisses[MissTemplateGone].fetch_add(1, std::memory_order_relaxed); break;
            case Graphics::DrawRecipeMiss::Proof: counters.rebuilds[static_cast<std::size_t>(outcome.proof.failure)].fetch_add(1, std::memory_order_relaxed); break;
            default: break;
        }
        return RecipeOutcome::Rebuild;
    }
    counters.proofPaths[static_cast<std::size_t>(outcome.proof.path)].fetch_add(1, std::memory_order_relaxed);
    counters.hits.fetch_add(1, std::memory_order_relaxed);
    if (profile) {
        counters.proofNs.fetch_add(static_cast<std::uint64_t>(outcome.proofUs * 1000.0), std::memory_order_relaxed);
        counters.recordNs.fetch_add(static_cast<std::uint64_t>(outcome.recordUs * 1000.0), std::memory_order_relaxed);
        reportRecipes();
    }
    return RecipeOutcome::Recorded;
}

std::uint64_t VulkanDevice::presync(std::span<const Graphics::PresyncSurface> surfaces) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    auto& counters = Presyncs();
    bool overlaps = false;
    for (const auto& surface : surfaces) {
        const auto bytes = static_cast<std::size_t>(surface.bytes);
        if (surface.dccKeys) counters.keyChecks.fetch_add(1, std::memory_order_relaxed);
        overlaps = overlaps || (surface.dccKeys ? Graphics::DccKeyWritersPending(surface.address, bytes) : Graphics::Recorder::SnapshotWriteOverlaps(surface.address, bytes));
    }
    std::uint64_t serial = 0;
    bool texelsPending = false;
    if (overlaps) {
        std::lock_guard lock(GuestMemory::GpuMutex());
        if (state->recorder) {
            bool open = false;
            for (const auto& surface : surfaces) {
                const auto bytes = static_cast<std::size_t>(surface.bytes);
                if (surface.dccKeys && !Graphics::DccKeyWriterNeedsSync(surface.address, bytes)) continue;
                const auto info = state->recorder->DescribePendingWrite(surface.address, bytes);
                if (!info.has_value()) continue;
                open = open || info->open;
                serial = std::max(serial, info->serial);
                texelsPending = texelsPending || !surface.dccKeys;
            }
            if (open) serial = state->recorder->SubmitAndEpoch();
        }
    }
    if (serial != 0) {
        const auto waitStart = std::chrono::steady_clock::now();
        WaitRecorded(serial);
        counters.presyncs.fetch_add(1, std::memory_order_relaxed);
        if (!texelsPending) counters.keyWaits.fetch_add(1, std::memory_order_relaxed);
        counters.waitedUs.fetch_add(static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - waitStart).count()), std::memory_order_relaxed);
    }
    if (profile) {
        const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        auto last = counters.lastReport.load();
        if (nowMs - last >= 10000 && counters.lastReport.compare_exchange_strong(last, nowMs)) {
            const auto keyWaitCounts = Graphics::KeyWaitCounts();
            AgcDriver::ProfilePrint_nid_no_patch("[presync] %llu dispatches checked, %llu pre-syncs waited %.0f ms (cumulative); key ranges %llu checked, %llu pre-syncs that only the keys required; WaitForKeyWriters %llu calls: %llu without a pending writer, %llu known keys, %llu fills leaving uncompressed, %llu synced\n", static_cast<unsigned long long>(counters.checked.load()), static_cast<unsigned long long>(counters.presyncs.load()), counters.waitedUs.load() / 1000.0, static_cast<unsigned long long>(counters.keyChecks.load()), static_cast<unsigned long long>(counters.keyWaits.load()), static_cast<unsigned long long>(keyWaitCounts.calls), static_cast<unsigned long long>(keyWaitCounts.noPending), static_cast<unsigned long long>(keyWaitCounts.known), static_cast<unsigned long long>(keyWaitCounts.fillsUncompressed), static_cast<unsigned long long>(keyWaitCounts.synced));
        }
    }
    return serial;
}

VulkanDevice::PresyncStatistics VulkanDevice::PresyncCounts() {
    const auto& counters = Presyncs();
    return {counters.checked.load(std::memory_order_relaxed), counters.presyncs.load(std::memory_order_relaxed), counters.keyChecks.load(std::memory_order_relaxed), counters.keyWaits.load(std::memory_order_relaxed)};
}

std::shared_ptr<PreparedDispatch> VulkanDevice::PrepareDispatch(const ShaderRecompiler::RecompileResult& shader, std::span<const Graphics::GuestMemorySnapshot> snapshots, std::uint64_t dispatchThreads, std::uint64_t programAddress, std::optional<std::pair<std::uint64_t, std::size_t>> htileClear, const std::vector<ShaderRecompiler::RegisteredImageView>* registeredImageViews, std::optional<std::uint64_t> borderColorTable) {
    ShaderRecompiler::RuntimeAbi::RequireVersion(shader.runtimeAbiVersion);
    static const bool lockedBuild = std::getenv("APS5_LOCKED_BUILD") != nullptr;
    if (lockedBuild || shader.spirv.size() < 5 || shader.spirv.Magic() != 0x07230203u) return nullptr;
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    const auto start = std::chrono::steady_clock::now();
    const Graphics::CompiledShader compute{ShaderRecompiler::ShaderStage::Compute, &shader, 0, registeredImageViews};
    const auto context = Graphics::WithBorderColorTable(graphicsContext(), borderColorTable);
    auto prepared = std::make_shared<PreparedDispatch>();
    prepared->dispatchThreads = dispatchThreads;
    std::shared_ptr<Graphics::ShaderResources> cached;
    auto phaseStart = start;
    const auto phase = [&](PreparedDispatch::PreparePhase which) {
        if (!profile) return;
        const auto now = std::chrono::steady_clock::now();
        prepared->phaseMs[which] += std::chrono::duration<double, std::milli>(now - phaseStart).count();
        phaseStart = now;
    };
    if (!htileClear.has_value() && ResourceCacheEnabled() && shader.PipelineVariantId() != 0) {
        prepared->key = DispatchContentKey(compute, context.device);
        phase(PreparedDispatch::PrepareKey);
        cached = state->resourceCache.Find(prepared->key);
        if (cached != nullptr && DispatchMove()) {
            Graphics::ShaderResources::MoveProof proof;
            if (!cached->MovedDispatchBuffers(compute, nullptr, DispatchMoveBytes(), proof).has_value()) {
                DispatchMoves().filtered[static_cast<std::size_t>(proof.refusal)].fetch_add(1, std::memory_order_relaxed);
                prepared->key = DispatchContentKey(compute, context.device, false);
                prepared->exact = true;
                cached = state->resourceCache.Find(prepared->key);
            }
        }
        prepared->cached = cached;
        phase(PreparedDispatch::PrepareFind);
    }
    if (cached == nullptr) {
        prepared->resources = std::make_shared<Graphics::ShaderResources>(context, compute, snapshots, true, dispatchThreads, htileClear);
        phase(PreparedDispatch::PrepareStageA);
    }
    if (cached != nullptr && CachedPrecollect()) {
        cached->PrecollectSurfaces();
        phase(PreparedDispatch::PreparePrecollect);
    }
    if (!NoPresync() && CanWaitUnlocked()) {
        Presyncs().checked.fetch_add(1, std::memory_order_relaxed);
        const auto surfaces = cached != nullptr ? cached->PresyncSurfaces() : prepared->resources->PresyncSurfaces();
        prepared->presyncSerial = presync(surfaces);
        phase(PreparedDispatch::PreparePresync);
    }
    if (profile) prepared->prepareMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    const auto& built = cached != nullptr ? *cached : *prepared->resources;
    const std::array<Graphics::CompiledShader, 1> shaders{{compute}};
    const auto pushStages = Graphics::PushConstantStages(shaders);
    if (pushStages != 0 && state->properties.limits.maxPushConstantsSize < Graphics::ComputePushConstantBytes) return prepared;
    if (built.Layout() != VK_NULL_HANDLE) {
        const auto layouts = built.SetLayouts();
        prepared->objects = computePipeline(context, shader, layouts.main, layouts.mainKey, pushStages, programAddress);
    } else if (context.descriptorCache != nullptr) {
        const auto described = Graphics::DescribeSetLayouts(context, shaders);
        prepared->describedLayoutKey = described.mainKey;
        prepared->objects = computePipeline(context, shader, described.layouts.main, described.mainKey, pushStages, programAddress);
    }
    if (prepared->objects != nullptr && prepared->objects->storePages) static_cast<void>(specializedComputePipeline(context, shader, *prepared->objects, {0u, 0u, 0u}, true, programAddress));
    return prepared;
}

std::span<const double, 5> VulkanDevice::PreparePhaseMs(const PreparedDispatch& prepared) {
    static_assert(PreparedDispatch::PreparePhaseCount == 5);
    return std::span<const double, 5>(prepared.phaseMs);
}

bool VulkanDevice::PreparedUnlockedAddress(const PreparedDispatch& prepared) {
    return prepared.resources != nullptr && prepared.resources->UnlockedAddressPrepare();
}

bool VulkanDevice::PreparedStaleUnlockedAddress(const PreparedDispatch& prepared) {
    return prepared.resources != nullptr && prepared.resources->StaleUnlockedAddress();
}

std::shared_ptr<RecipeHit> VulkanDevice::PrepareRecipe(const std::shared_ptr<const Recipe>& recipe, bool indirect) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    auto& counters = Recipes().kinds[indirect ? 1 : 0];
    const auto start = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    const auto miss = [&](RecipeMiss reason) {
        counters.precheckMisses[reason].fetch_add(1, std::memory_order_relaxed);
        return std::shared_ptr<RecipeHit>{};
    };
    if (!DispatchRecipes() || recipe == nullptr) return miss(MissNoRecipe);
    if (recipe->device != state->device) return miss(MissDevice);
    auto hit = std::make_shared<RecipeHit>();
    hit->recipe = recipe;
    hit->indirect = indirect;
    hit->resources = recipe->templateRef.lock();
    if (hit->resources == nullptr) return miss(MissTemplateGone);
    hit->objects = recipe->objects.lock();
    if (hit->objects == nullptr) return miss(MissObjectsGone);
    if (CachedPrecollect()) hit->resources->PrecollectSurfaces();
    if (!NoPresync() && CanWaitUnlocked()) {
        Presyncs().checked.fetch_add(1, std::memory_order_relaxed);
        if (Graphics::HostImportsUnchanged(graphicsContext(), recipe->presyncProof)) {
            counters.presyncsFromRecipe.fetch_add(1, std::memory_order_relaxed);
            hit->presyncSerial = presync(recipe->presyncSurfaces);
        } else {
            counters.presyncsRecomputed.fetch_add(1, std::memory_order_relaxed);
            hit->presyncSerial = presync(hit->resources->PresyncSurfaces());
        }
        if (hit->presyncSerial != 0) counters.presyncWaits.fetch_add(1, std::memory_order_relaxed);
    }
    if (profile) {
        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count();
        hit->precheckMs = static_cast<double>(ns) / 1e6;
        counters.precheckNs.fetch_add(static_cast<std::uint64_t>(ns), std::memory_order_relaxed);
    }
    return hit;
}

void VulkanDevice::Dispatch(const ShaderRecompiler::RecompileResult& shader, std::uint32_t x, std::uint32_t y, std::uint32_t z, std::span<const Graphics::GuestMemorySnapshot> snapshots, std::uint64_t programAddress, std::shared_ptr<PreparedDispatch> prepared, std::shared_ptr<const Recipe>* recipe, std::optional<std::pair<std::uint64_t, std::size_t>> htileClear, const std::vector<ShaderRecompiler::RegisteredImageView>* registeredImageViews, std::optional<std::uint64_t> borderColorTable) {
    static_cast<void>(dispatch(shader, x, y, z, 0, snapshots, programAddress, std::move(prepared), recipe, {}, htileClear, registeredImageViews, borderColorTable));
}

VulkanDevice::IndirectOutcome VulkanDevice::DispatchIndirect(const ShaderRecompiler::RecompileResult& shader, std::uint64_t arguments, std::span<const Graphics::GuestMemorySnapshot> snapshots, std::uint64_t programAddress, std::shared_ptr<PreparedDispatch> prepared, std::shared_ptr<const Recipe>* recipe, const std::array<std::uint32_t, 3>& threadGroup, const std::vector<ShaderRecompiler::RegisteredImageView>* registeredImageViews, std::optional<std::uint64_t> borderColorTable) {
    return dispatch(shader, 0, 0, 0, arguments, snapshots, programAddress, std::move(prepared), recipe, threadGroup, std::nullopt, registeredImageViews, borderColorTable);
}

void VulkanDevice::decideIndirect(RecordedDispatch& record, IndirectOutcome& outcome, char* groupsText) {
    auto& recorder = *state->recorder;
    auto& timer = *record.timer;
    const auto& context = *record.context;
    const auto arguments = record.arguments;
    const bool threadDimensions = record.threadGroup != std::array<std::uint32_t, 3>{};
    const auto labelPending = [&] {
        for (std::uint64_t dword = arguments; dword < arguments + 12; dword += 4) {
            if (recorder.PendingLabel(dword, 4, 0).has_value()) return true;
        }
        return false;
    };
    if (Graphics::StorageTexture::FlushPending(arguments, 12, nullptr, "indirect dispatch arguments")) {
        outcome.cpuReason = 1;
        Graphics::Recorder::CountSync(2);
        recorder.Sync();
    } else if (record.shader->program->workgroupMemoryDwords != 0) {
        outcome.cpuReason = 8;
    } else if (labelPending() || state->CopiedWriterOverlaps(arguments, 12)) {
        outcome.cpuReason = 2;
    } else if ((record.argumentImport = Graphics::HostImportFor(context, arguments, 12)) == nullptr || (threadDimensions && record.argumentImport->address == 0)) {
        record.argumentImport = nullptr;
        outcome.cpuReason = 3;
    } else if (Graphics::Recorder::CheckGpuIndirect() && (record.argumentImport->address == 0 || !recorder.DispatchArgumentsReady())) {
        record.argumentImport = nullptr;
        outcome.cpuReason = 3;
    }
    if (timer.profile) {
        auto& hold = Dispatches().indirectHold;
        hold.writersScanned += state->copiedWriters->size();
        hold.drawWritersScanned += Graphics::DrawCopiedWriters()->size();
        hold.maxWriters = std::max(hold.maxWriters, state->copiedWriters->size());
    }
    timer.phase(PhaseDecide);
    if (outcome.cpuReason == 0) return;
    const auto readStart = std::chrono::steady_clock::now();
    Graphics::FinishLeaseWork();
    std::array<std::uint32_t, 3> groups{};
    GuestMemory::Read(arguments, std::as_writable_bytes(std::span(groups)), 4);
    if (threadDimensions) {
        record.threadLimit = groups;
        for (std::size_t axis = 0; axis < groups.size(); ++axis) groups[axis] = groups[axis] / record.threadGroup[axis] + (groups[axis] % record.threadGroup[axis] != 0 ? 1u : 0u);
    }
    if (const auto* limit = state->properties.limits.maxComputeWorkGroupCount; Graphics::Recorder::CheckGpuIndirect() && groups[0] != 0 && groups[1] != 0 && groups[2] != 0 && (groups[0] > limit[0] || groups[1] > limit[1] || groups[2] > limit[2])) {
        char text[320];
        std::snprintf(text, sizeof(text), "Vulkan dispatch: workgroup count %ux%ux%u read on the CPU from the indirect arguments at 0x%llx (program 0x%llx, thread queue tag 0x%x, cpuReason %d) exceeds device limits %ux%ux%u", groups[0], groups[1], groups[2], static_cast<unsigned long long>(arguments), static_cast<unsigned long long>(record.programAddress), GuestMemory::GpuLockThreadTag(), outcome.cpuReason, limit[0], limit[1], limit[2]);
        throw std::runtime_error(text);
    }
    outcome.argumentReadMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - readStart).count();
    record.x = groups[0];
    record.y = groups[1];
    record.z = groups[2];
    record.cpuArguments = arguments;
    record.cpuReason = outcome.cpuReason;
    timer.phase(PhaseArgumentRead);
    record.arguments = 0;
    timer.indirect = false;
    std::snprintf(groupsText, 40, "%ux%ux%u", record.x, record.y, record.z);
}

void VulkanDevice::recordSplitSelect(const Graphics::Context& context, VkCommandBuffer commands, VkDescriptorSet stateSet, const SplitSlice& slice, std::uint64_t listBase) {
    constexpr std::uint32_t PushBytes = 32;
    Graphics::Require(slice.selectTargets.size() <= SplitSelectMaxTargets && slice.selectTargets.size() <= slice.listTargets, "Vulkan dispatch: a split table call round selects more callees than its group lists hold");
    Graphics::Require(listBase <= std::numeric_limits<std::uint32_t>::max() && slice.lanesPerGroup != 0u, "Vulkan dispatch: a split table call round's group lists start past 2^32 words");
    if (state->splitSelectPipeline == VK_NULL_HANDLE) {
        const std::array<VkDescriptorSetLayout, 2> layouts{state->workgroupMemoryLayout, state->workgroupMemoryLayout};
        const VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT, 0, PushBytes};
        VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        layoutInfo.setLayoutCount = static_cast<std::uint32_t>(layouts.size());
        layoutInfo.pSetLayouts = layouts.data();
        layoutInfo.pushConstantRangeCount = 1;
        layoutInfo.pPushConstantRanges = &push;
        Graphics::Check(context.Function<PFN_vkCreatePipelineLayout>("vkCreatePipelineLayout")(context.device, &layoutInfo, nullptr, &state->splitSelectLayout), "vkCreatePipelineLayout split select");
        const auto module = Graphics::CreateShaderModule(context, SPLIT_SELECT_SPV, sizeof(SPLIT_SELECT_SPV), "vkCreateShaderModule split select");
        VkComputePipelineCreateInfo pipelineInfo{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        pipelineInfo.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
        pipelineInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        pipelineInfo.stage.module = module;
        pipelineInfo.stage.pName = "main";
        pipelineInfo.layout = state->splitSelectLayout;
        const auto created = [&] {
            const auto pipelineCacheLock = context.LockPipelineCacheForUse();
            return context.Function<PFN_vkCreateComputePipelines>("vkCreateComputePipelines")(context.device, context.pipelineCache, 1, &pipelineInfo, nullptr, &state->splitSelectPipeline);
        }();
        context.Function<PFN_vkDestroyShaderModule>("vkDestroyShaderModule")(context.device, module, nullptr);
        Graphics::Check(created, "vkCreateComputePipelines split select");
    }
    if (state->splitSelectMemory == nullptr) state->splitSelectMemory = state->StorageMemory(context, SplitSelectWords * sizeof(std::uint32_t), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    const auto selectBuffer = state->splitSelectMemory->buffer->Handle();
    Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    if (slice.selectBegin) {
        context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer")(commands, selectBuffer, 0, SplitSelectWords * sizeof(std::uint32_t), 0u);
        Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        std::vector<std::uint32_t> targets;
        for (const auto target : slice.selectTargets) {
            targets.push_back(static_cast<std::uint32_t>(target));
            targets.push_back(static_cast<std::uint32_t>(target >> 32u));
        }
        context.Resolved(&Graphics::DeviceFunctions::cmdUpdateBuffer, "vkCmdUpdateBuffer")(commands, selectBuffer, SplitSelectTargetWords * sizeof(std::uint32_t), targets.size() * sizeof(std::uint32_t), targets.data());
        Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    }
    context.BindComputePipeline(commands, state->splitSelectPipeline);
    const std::array<VkDescriptorSet, 2> sets{stateSet, state->splitSelectMemory->set};
    context.Resolved(&Graphics::DeviceFunctions::cmdBindDescriptorSets, "vkCmdBindDescriptorSets")(commands, VK_PIPELINE_BIND_POINT_COMPUTE, state->splitSelectLayout, 0, static_cast<std::uint32_t>(sets.size()), sets.data(), 0, nullptr);
    const auto targets = static_cast<std::uint32_t>(slice.selectTargets.size());
    std::array<std::uint32_t, 8> parameters{slice.lanesPerGroup, ShaderRecompiler::SplitStateAbi::HeaderDwords + slice.targetSlot * slice.capacity, slice.capacity, targets, static_cast<std::uint32_t>(listBase), slice.groups, slice.groupBase, 0u};
    static_assert(sizeof(parameters) == PushBytes);
    const auto pushConstants = context.Resolved(&Graphics::DeviceFunctions::cmdPushConstants, "vkCmdPushConstants");
    const auto dispatch = context.Resolved(&Graphics::DeviceFunctions::cmdDispatch, "vkCmdDispatch");
    pushConstants(commands, state->splitSelectLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, PushBytes, parameters.data());
    if (slice.groups != 0u) dispatch(commands, (slice.groups + 63u) / 64u, 1, 1);
    Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    parameters[7] = 1u;
    pushConstants(commands, state->splitSelectLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, PushBytes, parameters.data());
    dispatch(commands, (targets + 1u + 63u) / 64u, 1, 1);
    Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    state->recorder->Keep(state->splitSelectMemory);
}

void VulkanDevice::SetSplitSlice(const std::optional<SplitSlice>& slice) {
    splitSlice = slice;
}

std::span<const std::uint32_t> VulkanDevice::SplitTargets() {
    Graphics::Require(state->splitTargets != nullptr && state->splitTargetBytes != 0, "Vulkan dispatch: no split table call part copied its targets back");
    state->splitTargets->Invalidate();
    const auto bytes = state->splitTargets->Bytes().first(static_cast<std::size_t>(state->splitTargetBytes));
    return {reinterpret_cast<const std::uint32_t*>(bytes.data()), bytes.size() / sizeof(std::uint32_t)};
}

void VulkanDevice::recordDispatch(RecordedDispatch& record) {
    auto& d = Dispatches();
    auto& recorder = *state->recorder;
    auto& timer = *record.timer;
    const auto& context = *record.context;
    auto& resources = *record.resources;
    resources.RequireStorageDccKeysWritable();
    const auto arguments = record.arguments;
    const auto* argumentImport = record.argumentImport;
    const auto* limit = state->properties.limits.maxComputeWorkGroupCount;
    const bool split = record.shader->program->splitStateLanes != 0;
    if (split) {
        Graphics::Require(splitSlice.has_value(), "Vulkan dispatch: a split table call part is recorded outside its slice");
        Graphics::Require(record.shader->program->workgroupMemoryDwords == 0 && record.shader->program->scratchPoolSlotDwords == 0, "Vulkan dispatch: a split table call part keeps its LDS or scratch in device memory, whose slots follow the workgroup of the whole dispatch");
        Graphics::Require(splitSlice->groups <= limit[0], "Vulkan dispatch: a split table call slice holds more workgroups than maxComputeWorkGroupCount[0]");
    }
    if (argumentImport == nullptr && record.shader->program->workgroupMemoryDwords != 0 && (record.x > limit[0] || record.y > limit[1] || record.z > limit[2])) {
        char counted[128] = "";
        if (record.cpuArguments != 0) std::snprintf(counted, sizeof(counted), " (read on the CPU from the indirect arguments at 0x%llx, cpuReason %d)", static_cast<unsigned long long>(record.cpuArguments), record.cpuReason);
        char text[384];
        std::snprintf(text, sizeof(text), "Vulkan dispatch: workgroup count %ux%ux%u%s exceeds device limits %ux%ux%u and a split aliases the device-memory LDS slots, whose base is computed from gl_NumWorkGroups of a single chunk", record.x, record.y, record.z, counted, limit[0], limit[1], limit[2]);
        throw std::runtime_error(text);
    }
    auto recordFrom = timer.profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    const auto recordStep = [&](DispatchPhase which) {
        if (!timer.profile) return;
        const auto now = std::chrono::steady_clock::now();
        timer.add(which, std::chrono::duration<double, std::milli>(now - recordFrom).count());
        recordFrom = now;
    };
    const bool barrierElision = Graphics::Recorder::MergeBarriers();
    const auto touches = [&](std::uint64_t begin, std::uint64_t end) {
        const auto bytes = static_cast<std::size_t>(end - begin);
        return resources.WritesOverlap(begin, bytes) || resources.ReadsOverlap(begin, bytes) || (argumentImport != nullptr && begin < arguments + 12 && arguments < end);
    };
    if (recorder.HasQueuedKeyStores() && (resources.HoldsLease() || recorder.AnyQueuedKeyStore(touches))) recorder.FlushKeyStores();
    if (recorder.HasQueuedStores() && (resources.HoldsLease() || recorder.AnyQueuedStore(touches))) recorder.FlushStores();
    if (Graphics::ResidentOwedAny()) {
        if (argumentImport != nullptr) Graphics::LandResidentOwed(recorder, arguments, 12, Graphics::ResidentOwed::Landing::Dispatch);
        static_cast<void>(Graphics::LandResidentOwedTouching(recorder, touches, resources.HoldsLease() || resources.UsesAddressTable(), resources.ResidentOwnerKeys(), Graphics::ResidentOwed::Landing::Dispatch));
    }
    static_cast<void>(Graphics::StorageTexture::StoreDrawnLinearTouching("dispatch access", touches, resources.HoldsLease()));
    resources.RequireGuestBuffers();
    static_cast<void>(resources.RefreshStorageChangedOutsideWatch());
    std::shared_ptr<ScratchPool> pool;
    if (const auto slotDwords = record.shader->program->scratchPoolSlotDwords; slotDwords != 0) {
        const std::uint64_t groups = argumentImport != nullptr ? std::numeric_limits<std::uint64_t>::max() : static_cast<std::uint64_t>(record.x) * record.y * record.z;
        pool = state->ScratchPoolFor(context, record.shader->program->Identity(), slotDwords, groups);
    }
    bool unordered = false;
    const auto overlapQueue = Graphics::Recorder::TakeDispatchOrder(unordered);
    const auto* groupLimit = state->properties.limits.maxComputeWorkGroupCount;
    const bool overlapCapable = !split && overlapQueue != 0 && Graphics::Recorder::DispatchOverlapEnabled() && arguments == 0 && argumentImport == nullptr && record.threadGroup == std::array<std::uint32_t, 3>{} && record.shader->program->workgroupMemoryDwords == 0 && state->checkpointMarker == nullptr && state->bufferMarker == nullptr && record.x <= groupLimit[0] && record.y <= groupLimit[1] && record.z <= groupLimit[2] && !resources.HasHostGpuCopies();
    struct RunAccessesStorage {};
    struct RunAccessesLoan {
        std::vector<Graphics::Recorder::RunAccess>& kept;
        std::vector<Graphics::Recorder::RunAccess> taken = std::move(kept);
        ~RunAccessesLoan() { kept = std::move(taken); }
    } runAccessesLoan{HostThreadLocal<std::vector<Graphics::Recorder::RunAccess>, RunAccessesStorage>()};
    auto& runAccesses = runAccessesLoan.taken;
    if (overlapCapable) resources.RunAccesses(runAccesses, record.dataRefresh != RecordedDispatch::DataRefresh::None, record.shader->program->bindlessHeap);
    if (overlapCapable && record.bindings != nullptr) resources.MovedRunAccesses(*record.bindings, runAccesses);
    VkAccessFlags covered = 0;
    VkPipelineStageFlags coveredStages = 0;
    bool overlapped = false;
    const std::array<const void*, 2> runOwners{record.resources.get(), resources.MemoryOwner()};
    if (record.shader->program->bindlessHeap) {
        require(context.bindlessTable != nullptr && context.textureService != nullptr, "a bindless image dispatch needs the device's descriptor heap and texture service");
        std::unique_lock gpuLock(GuestMemory::GpuMutex(), std::defer_lock);
        if (!GuestMemory::GpuMutex().HeldByThisThread()) gpuLock.lock();
        Graphics::ServeBindlessTables(context, recorder, record.shader->program->bindlessTables, split ? splitSlice->guestDispatch : 0u);
    }
    const auto commands = overlapCapable && unordered ? recorder.OverlapCommands(overlapQueue, runOwners, runAccesses, &covered, overlapped, Graphics::PassBreak::Dispatch, &coveredStages) : recorder.Commands(Graphics::PassBreak::Dispatch, &covered, &coveredStages);
    constexpr VkAccessFlags runLeadingCovered = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    const VkPipelineStageFlags requiredStages = overlapCapable ? VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT : VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    const bool stagesCovered = (coveredStages & VK_PIPELINE_STAGE_ALL_COMMANDS_BIT) != 0 || (coveredStages & requiredStages) == requiredStages;
    if (!overlapped && (!stagesCovered || (overlapCapable && (covered & runLeadingCovered) != runLeadingCovered))) covered = 0;
    if (record.shader->program->bindlessHeap) covered = 0;
    constexpr VkAccessFlags shaderAccess = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    const bool priorCovered = !overlapped && barrierElision && (covered & shaderAccess) == shaderAccess;
    bool refreshedOnly = false;
    bool threadArgsComputed = false;
    recordStep(PhaseRecordCommands);
    recorder.Keep(record.objects);
    if (record.resources != nullptr) record.resources->KeepStorageImageBytes(recorder);
    recorder.Keep(record.resources);
    if (record.resources != nullptr) recorder.KeepBytes(record.resources.get(), record.resources->CopiedBytes());
    if (record.bindings != nullptr) {
        recorder.Keep(record.bindings);
        for (const auto& snapshot : record.bindings->snapshots) {
            if (snapshot.buffer != nullptr) recorder.KeepBytes(snapshot.buffer.get(), snapshot.buffer->Bytes().size());
        }
    }
    recordStep(PhaseRecordKeeps);
    if (record.dataRefresh != RecordedDispatch::DataRefresh::None) {
        const bool differs = record.dataRefresh == RecordedDispatch::DataRefresh::Words || resources.DataWordsHash() != record.dataWordsHash;
        if (timer.profile && record.shader->program != nullptr && record.shader->program->bindings.size() != resources.BindingCount()) ++d.templateByNumber;
        if (differs && (record.resourceKeyMatched ? resources.refreshData(commands, *record.shader, &recorder) : resources.RefreshData(commands, *record.shader, &recorder))) {
            covered = 0;
            refreshedOnly = priorCovered;
            ++d.templateRefreshed;
            d.templateRevalidateMs += record.revalidateMs;
            record.refreshed = true;
        } else {
            ++d.templateSameWords;
        }
        recordStep(PhaseRecordDataRefresh);
    }
    const Graphics::Recorder::IndirectSite indirectSite{record.programAddress, record.shader != nullptr && record.shader->program != nullptr ? record.shader->program->variantId : 0, arguments, GuestMemory::GpuLockThreadTag()};
    std::shared_ptr<Graphics::Buffer> threadArguments;
    VkDeviceSize threadArgumentsOffset = 0;
    if (record.threadGroup != std::array<std::uint32_t, 3>{}) {
        const bool readsLimit = record.shader->program->dispatchThreadLimit;
        const auto bound = readsLimit ? resources.boundShaderData(*record.shader, record.bindings.get()) : std::nullopt;
        const auto data = bound.has_value() ? bound->buffer : VK_NULL_HANDLE;
        const auto limitDword = record.shader->program->imageMetadataDword;
        Graphics::Require(!readsLimit || (data != VK_NULL_HANDLE && limitDword >= 3), "Vulkan dispatch: a thread-dimension dispatch has no ShaderData thread limit");
        const VkDeviceSize limitByte = readsLimit ? bound->offset + static_cast<VkDeviceSize>(limitDword - 3) * sizeof(std::uint32_t) : 0;
        Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        if (argumentImport != nullptr) {
            const auto slice = recorder.DispatchArguments(24);
            threadArguments = slice.buffer;
            threadArgumentsOffset = slice.offset;
            Graphics::Require(recorder.RecordDispatchArguments(commands, argumentImport->address + (arguments - argumentImport->base), slice.address, &record.threadGroup, &indirectSite), "Vulkan dispatch: thread-dimension indirect arguments need the argument kernel");
            const VkBufferCopy limit{threadArgumentsOffset + 12, limitByte, 12};
            if (readsLimit) context.Function<PFN_vkCmdCopyBuffer>("vkCmdCopyBuffer")(commands, threadArguments->Handle(), data, 1, &limit);
            threadArgsComputed = true;
        } else if (readsLimit) {
            context.Resolved(&Graphics::DeviceFunctions::cmdUpdateBuffer, "vkCmdUpdateBuffer")(commands, data, limitByte, sizeof(record.threadLimit), record.threadLimit.data());
        }
        if (readsLimit && bound->snapshot == nullptr) resources.forgetShaderDataWords(*record.shader);
        covered = 0;
        refreshedOnly = priorCovered;
    }
    using CommandClass = Graphics::Recorder::CommandClass;
    if (Graphics::Recorder::BarrierValidate()) {
        if (argumentImport != nullptr) {
            const std::pair<std::uint64_t, std::uint64_t> argumentRange{arguments, arguments + 12};
            recorder.NoteAccess(CommandClass::IndirectArguments, Graphics::Recorder::Access{std::span(&argumentRange, 1), {}, {}, VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT});
        }
        const auto reads = resources.InPlaceReads();
        const auto images = resources.StorageImages();
        auto writes = resources.GpuWrites();
        resources.PartialDwordStores(writes);
        const auto own = resources.ResidentOwnerKeys();
        recorder.NoteAccess(CommandClass::DispatchLeading, Graphics::Recorder::Access{reads, writes, images, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, resources.HoldsLease(), own});
    }
    if (argumentImport != nullptr) {
        const auto timing = recorder.BeginGpuTiming(CommandClass::IndirectArguments);
        Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_INDIRECT_COMMAND_READ_BIT);
        Graphics::Recorder::CountBarriers(CommandClass::IndirectArguments);
        recorder.EndGpuTiming(timing, 12);
        recorder.NotePendingRead(arguments, 12, Graphics::Recorder::ReadKind::Indirect);
    }
    if (overlapped) {
        if (record.refreshed) {
            Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_UNIFORM_READ_BIT);
            Graphics::Recorder::CountBarriers(CommandClass::TemplateDataRefresh);
        }
    } else if ((covered & shaderAccess) == shaderAccess && barrierElision) {
        ++d.preBarriersSkipped;
        Graphics::Recorder::CountMerged(CommandClass::DispatchLeading);
    } else {
        const auto timing = recorder.BeginGpuTiming(CommandClass::DispatchLeading);
        const VkPipelineStageFlags leadingStages = overlapCapable ? VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT : VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        const VkAccessFlags leadingAccess = overlapCapable ? VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT : VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        if (!barrierElision) {
            Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, leadingStages, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT, leadingAccess);
            recorder.ClearGraphicsWrites();
        } else if (refreshedOnly) {
            const VkPipelineStageFlags srcStage = threadArgsComputed ? VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT : VK_PIPELINE_STAGE_TRANSFER_BIT;
            const VkAccessFlags srcAccess = threadArgsComputed ? VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT : VK_ACCESS_TRANSFER_WRITE_BIT;
            Graphics::RecordMemoryBarrier(context, commands, srcStage, leadingStages, srcAccess, leadingAccess | VK_ACCESS_UNIFORM_READ_BIT);
        } else if (recorder.HasUncoveredGraphicsWrites()) {
            Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, leadingStages, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, leadingAccess);
            recorder.ClearGraphicsWrites();
        } else {
            Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, leadingStages, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, leadingAccess);
        }
        Graphics::Recorder::CountBarriers(CommandClass::DispatchLeading);
        recorder.EndGpuTiming(timing);
        ++d.preBarriersRecorded;
    }
    VkBuffer indirectBuffer = argumentImport != nullptr ? argumentImport->buffer : VK_NULL_HANDLE;
    VkDeviceSize indirectOffset = argumentImport != nullptr ? Graphics::HostImportOffset(*argumentImport, arguments) : 0;
    std::weak_ptr<Graphics::Buffer> checkedArguments;
    VkDeviceSize checkedArgumentsOffset = 0;
    if (threadArguments != nullptr) {
        indirectBuffer = threadArguments->Handle();
        indirectOffset = threadArgumentsOffset;
        checkedArguments = threadArguments;
        checkedArgumentsOffset = threadArgumentsOffset;
    } else if (argumentImport != nullptr && argumentImport->address != 0 && recorder.DispatchArgumentsReady()) {
        const auto slice = recorder.DispatchArguments(12);
        if (recorder.RecordDispatchArguments(commands, argumentImport->address + (arguments - argumentImport->base), slice.address, nullptr, &indirectSite)) {
            indirectBuffer = slice.buffer->Handle();
            indirectOffset = slice.offset;
            checkedArguments = slice.buffer;
            checkedArgumentsOffset = slice.offset;
        }
    }
    std::uint32_t splitGroups = 0;
    VkBuffer splitStateBuffer = VK_NULL_HANDLE;
    if (split) {
        const auto& slice = *splitSlice;
        const std::uint64_t listBase = static_cast<std::uint64_t>(slice.slots) * slice.capacity + ShaderRecompiler::SplitStateAbi::HeaderDwords;
        const std::uint64_t bytes = (listBase + (slice.listTargets != 0u ? (slice.listTargets + 1ull) * slice.groups : 0ull)) * sizeof(std::uint32_t);
        auto memory = state->SplitStateFor(context, bytes);
        splitStateBuffer = memory->buffer->Handle();
        if (!slice.selectTargets.empty()) recordSplitSelect(context, commands, memory->set, slice, listBase);
        const auto listed = slice.listed >= 0;
        const std::array<std::uint32_t, 7> header{slice.capacity, slice.groupBase, record.x, record.y, record.z, listed ? 1u : 0u, static_cast<std::uint32_t>(listed ? listBase + static_cast<std::uint64_t>(slice.listed) * slice.groups : 0u)};
        Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
        context.Resolved(&Graphics::DeviceFunctions::cmdUpdateBuffer, "vkCmdUpdateBuffer")(commands, memory->buffer->Handle(), 0, sizeof(header), header.data());
        if (argumentImport != nullptr) {
            Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
            const VkBufferCopy counts{indirectOffset, ShaderRecompiler::SplitStateAbi::GroupCountDword * sizeof(std::uint32_t), 3 * sizeof(std::uint32_t)};
            context.Function<PFN_vkCmdCopyBuffer>("vkCmdCopyBuffer")(commands, indirectBuffer, memory->buffer->Handle(), 1, &counts);
            splitGroups = slice.groups;
        } else {
            const std::uint64_t total = static_cast<std::uint64_t>(record.x) * record.y * record.z;
            splitGroups = slice.groupBase >= total ? 0u : static_cast<std::uint32_t>(std::min<std::uint64_t>(slice.groups, total - slice.groupBase));
        }
        Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        context.Resolved(&Graphics::DeviceFunctions::cmdBindDescriptorSets, "vkCmdBindDescriptorSets")(commands, VK_PIPELINE_BIND_POINT_COMPUTE, record.objects->layout, ShaderRecompiler::SplitStateAbi::DescriptorSet, 1, &memory->set, 0, nullptr);
        recorder.Keep(std::move(memory));
    }
    const bool storePages = record.objects->storePages && resources.StorePages();
    context.BindComputePipeline(commands, storePages ? specializedComputePipeline(context, *record.shader->program, *record.objects, {0u, 0u, 0u}, true, record.programAddress) : record.objects->pipeline);
    if (record.bindings != nullptr) Graphics::Require(record.bindings->allocation.set != VK_NULL_HANDLE, "dispatch overlay has no descriptor set");
    if (record.bindings != nullptr) context.Resolved(&Graphics::DeviceFunctions::cmdBindDescriptorSets, "vkCmdBindDescriptorSets")(commands, VK_PIPELINE_BIND_POINT_COMPUTE, record.objects->layout, 0, 1, &record.bindings->allocation.set, 0, nullptr);
    else resources.Bind(commands, VK_PIPELINE_BIND_POINT_COMPUTE, record.objects->layout);
    if (record.shader->program->bindlessHeap) context.bindlessTable->Heap().Bind(commands, VK_PIPELINE_BIND_POINT_COMPUTE, record.objects->layout, VK_SHADER_STAGE_COMPUTE_BIT);
    if (const auto dwords = record.shader->program->workgroupMemoryDwords; dwords != 0) {
        auto memory = state->WorkgroupMemoryFor(context, record.x, record.y, record.z, dwords);
        context.Resolved(&Graphics::DeviceFunctions::cmdBindDescriptorSets, "vkCmdBindDescriptorSets")(commands, VK_PIPELINE_BIND_POINT_COMPUTE, record.objects->layout, ShaderRecompiler::WorkgroupMemoryDescriptorSet, 1, &memory->set, 0, nullptr);
        recorder.Keep(std::move(memory));
    }
    if (pool != nullptr) {
        context.Resolved(&Graphics::DeviceFunctions::cmdBindDescriptorSets, "vkCmdBindDescriptorSets")(commands, VK_PIPELINE_BIND_POINT_COMPUTE, record.objects->layout, ShaderRecompiler::ScratchPoolDescriptorSet, 1, &pool->set, 0, nullptr);
        recorder.Keep(std::move(pool));
    }
    if (record.pushStages != 0) {
        context.Resolved(&Graphics::DeviceFunctions::cmdPushConstants, "vkCmdPushConstants")(commands, record.objects->layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, Graphics::ComputePushConstantBytes, record.pushBytes->data());
    }
    const auto orderedTurn = record.shader->program->orderedAppend ? std::optional(resources.guestFillTarget(Pm4::GdsAddress() + Pm4::GdsOrderedTurnOffset, sizeof(std::uint32_t))) : std::nullopt;
    const auto resetOrderedTurn = [&] {
        if (!orderedTurn.has_value()) return;
        Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        context.Resolved(&Graphics::DeviceFunctions::cmdFillBuffer, "vkCmdFillBuffer")(commands, orderedTurn->buffer, orderedTurn->offset, orderedTurn->range, 0u);
        Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    };
    resetOrderedTurn();
    recorder.NoteGuestWork(commands);
    const auto gpuTiming = recorder.BeginGpuTiming(record.programAddress != 0 ? record.programAddress : record.shader->program->variantId);
    AgcDriver::FaultToken faultToken = 0;
    static const bool dispatchFaultTokens = std::getenv("APS5_GPU_CHECKPOINTS") != nullptr;
    if (dispatchFaultTokens) {
        faultToken = AgcDriver::FaultTokenRing::Instance().Claim();
        if (faultToken != 0) {
            if (checkedArguments.expired()) LostDeviceCheckedDispatchArguments::Instance().Clear(faultToken);
            else LostDeviceCheckedDispatchArguments::Instance().Note(faultToken, std::move(checkedArguments), checkedArgumentsOffset);
            AgcDriver::FaultTokenEntry entry;
            entry.submitSerial = recorder.OpenSerial();
            entry.programAddress = record.programAddress;
            entry.variantId = record.shader != nullptr && record.shader->program != nullptr ? record.shader->program->variantId : 0;
            entry.stage = static_cast<std::uint32_t>(AgcDriver::FaultStage::compute);
            entry.queue = GuestMemory::CurrentPacket().queue;
            entry.recorderId = recorder.Id();
            entry.argBuffer = 0;
            entry.argOffset = 0;
            entry.argStride = 0;
            entry.argCount = 0;
            for (auto& word : entry.argWords) word = 0;
            if (record.arguments != 0) {
                entry.argBuffer = record.arguments;
                entry.argOffset = 0;
                std::array<std::uint32_t, 3> groups{};
                entry.argStride = static_cast<std::uint32_t>(sizeof(groups));
                try {
                    GuestMemory::ReadCommittedUnsynced(record.arguments, std::as_writable_bytes(std::span(groups)));
                    entry.argWords[0] = groups[0];
                    entry.argWords[1] = groups[1];
                    entry.argWords[2] = groups[2];
                    entry.argCount = static_cast<std::uint32_t>(groups.size());
                } catch (...) {
                    entry.argCount = 0;
                }
            } else if (record.cpuArguments != 0) {
                constexpr std::uint32_t groupDwords = 3;
                entry.argBuffer = record.cpuArguments;
                entry.argOffset = 0;
                entry.argStride = static_cast<std::uint32_t>(sizeof(std::uint32_t) * groupDwords);
                entry.argWords[0] = record.x;
                entry.argWords[1] = record.y;
                entry.argWords[2] = record.z;
                entry.argCount = groupDwords;
            }
            if (split) std::snprintf(entry.desc, sizeof(entry.desc), "split part, slice at group %u", splitSlice->groupBase);
            else if (record.arguments != 0) std::snprintf(entry.desc, sizeof(entry.desc), "dispatch indirect");
            else std::snprintf(entry.desc, sizeof(entry.desc), "dispatch %ux%ux%u", record.x, record.y, record.z);
            if (AgcDriver::FaultTokenRing::Instance().Publish(faultToken, entry)) recorder.NoteFaultToken(faultToken);
        }
    }
    if (state->checkpointMarker != nullptr) {
        state->checkpointMarker(commands, reinterpret_cast<const void*>(static_cast<std::uintptr_t>(faultToken)));
        if (faultToken != 0) Graphics::NoteRecordedCheckpoint(commands, faultToken);
    }
    if (faultToken != 0 && state->bufferMarker != nullptr) state->bufferMarker(commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, state->markerBuffer, 0, faultToken);
    if (record.shader != nullptr && record.shader->program != nullptr && record.shader->program->windowSelects) windowSelectDispatches.fetch_add(1, std::memory_order_relaxed);
    const std::uint32_t groupMultiplier = record.shader != nullptr && record.shader->program != nullptr ? record.shader->program->groupMultiplier : 1u;
    if (groupMultiplier != 1u && argumentImport != nullptr) throw std::runtime_error("Vulkan dispatch: a pipeline that multiplies the workgroups in x cannot run a dispatch whose counts the GPU reads");
    if (groupMultiplier != 1u) splitWaveDispatches.fetch_add(1, std::memory_order_relaxed);
    if (split) {
        if (splitSlice->listed >= 0) {
            context.Resolved(&Graphics::DeviceFunctions::cmdDispatchIndirect, "vkCmdDispatchIndirect")(commands, state->splitSelectMemory->buffer->Handle(), (SplitSelectArgumentWords + 4ull * static_cast<std::uint64_t>(splitSlice->listed)) * sizeof(std::uint32_t));
        } else if (splitSlice->runs.empty()) {
            if (splitGroups != 0) context.Resolved(&Graphics::DeviceFunctions::cmdDispatch, "vkCmdDispatch")(commands, splitGroups, 1, 1);
        } else {
            const auto dispatchBase = context.Function<PFN_vkCmdDispatchBase>("vkCmdDispatchBase");
            for (const auto& [first, count] : splitSlice->runs) {
                if (first >= splitGroups) break;
                dispatchBase(commands, first, 0, 0, std::min(count, splitGroups - first), 1, 1);
            }
        }
        if (splitSlice->readTargets) {
            constexpr std::uint64_t headerBytes = ShaderRecompiler::SplitStateAbi::HeaderDwords * sizeof(std::uint32_t);
            const std::uint64_t targetBytes = 2ull * splitSlice->capacity * sizeof(std::uint32_t);
            state->splitTargetBytes = headerBytes + targetBytes;
            if (state->splitTargets == nullptr || state->splitTargets->Bytes().size() < state->splitTargetBytes) state->splitTargets = std::make_shared<Graphics::Buffer>(context, static_cast<std::size_t>(state->splitTargetBytes), VK_BUFFER_USAGE_TRANSFER_DST_BIT);
            Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            const std::array<VkBufferCopy, 2> copies{{{0, 0, headerBytes}, {headerBytes + static_cast<std::uint64_t>(splitSlice->targetSlot) * splitSlice->capacity * sizeof(std::uint32_t), headerBytes, targetBytes}}};
            context.Function<PFN_vkCmdCopyBuffer>("vkCmdCopyBuffer")(commands, splitStateBuffer, state->splitTargets->Handle(), static_cast<std::uint32_t>(copies.size()), copies.data());
            Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
            recorder.Keep(state->splitTargets);
        }
    } else if (argumentImport != nullptr) {
        context.Resolved(&Graphics::DeviceFunctions::cmdDispatchIndirect, "vkCmdDispatchIndirect")(commands, indirectBuffer, indirectOffset);
    } else {
        const auto hostX = static_cast<std::uint64_t>(record.x) * groupMultiplier;
        if (hostX <= limit[0] && record.y <= limit[1] && record.z <= limit[2]) {
            context.Resolved(&Graphics::DeviceFunctions::cmdDispatch, "vkCmdDispatch")(commands, static_cast<std::uint32_t>(hostX), record.y, record.z);
        } else {
            char counted[128] = "";
            if (record.cpuArguments != 0) std::snprintf(counted, sizeof(counted), " (read on the CPU from the indirect arguments at 0x%llx, cpuReason %d)", static_cast<unsigned long long>(record.cpuArguments), record.cpuReason);
            const auto offsets = std::ranges::count_if(record.shader->program->specialization, [](const auto& constant) { return ShaderRecompiler::PipelineSpecialization::IsWorkgroupOffset(constant.id); });
            if (offsets != ShaderRecompiler::PipelineSpecialization::WorkgroupOffsetWords) {
                char text[320];
                std::snprintf(text, sizeof(text), "Vulkan dispatch: workgroup count %ux%ux%u%s times %u in x exceeds device limits %ux%ux%u and the shader takes no workgroup offset", record.x, record.y, record.z, counted, groupMultiplier, limit[0], limit[1], limit[2]);
                throw std::runtime_error(text);
            }
            const std::uint32_t stepX = limit[0] / groupMultiplier;
            Graphics::Require(stepX != 0u, "Vulkan dispatch: maxComputeWorkGroupCount[0] holds fewer workgroups than one split guest workgroup needs");
            const std::uint32_t stepY = orderedTurn.has_value() && record.x > stepX ? 1u : limit[1];
            const std::uint32_t stepZ = orderedTurn.has_value() && (record.x > stepX || record.y > limit[1]) ? 1u : limit[2];
            const auto dispatchChunk = context.Resolved(&Graphics::DeviceFunctions::cmdDispatch, "vkCmdDispatch");
            bool firstChunk = true;
            for (std::uint32_t zBase = 0; zBase < record.z; zBase += stepZ) {
                for (std::uint32_t yBase = 0; yBase < record.y; yBase += stepY) {
                    for (std::uint64_t xBase = 0; xBase < record.x; xBase += stepX) {
                        if (!firstChunk) {
                            Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
                            context.BindComputePipeline(commands, specializedComputePipeline(context, *record.shader->program, *record.objects, {static_cast<std::uint32_t>(xBase), yBase, zBase}, storePages, record.programAddress));
                            resetOrderedTurn();
                        }
                        firstChunk = false;
                        dispatchChunk(commands, static_cast<std::uint32_t>(std::min<std::uint64_t>(stepX, record.x - xBase)) * groupMultiplier, std::min(stepY, record.y - yBase), std::min(stepZ, record.z - zBase));
                    }
                }
            }
        }
    }
    if (overlapCapable) recorder.EndGpuTiming(gpuTiming);
    if (faultToken != 0 && state->bufferMarker != nullptr) state->bufferMarker(commands, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, state->markerBuffer, sizeof(std::uint32_t), faultToken);
    if (overlapCapable) {
        recorder.DeferDispatchBarrier(overlapQueue, runOwners, runAccesses);
        resources.CopyBacksAfterRun(record.resources);
    } else {
        const auto trailingTiming = recorder.BeginGpuTiming(CommandClass::DispatchTrailing);
        if (barrierElision) {
            constexpr VkAccessFlags dispatchedAccess = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
            constexpr VkPipelineStageFlags dispatchedStages = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
            Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, dispatchedStages, VK_ACCESS_SHADER_WRITE_BIT, dispatchedAccess);
            Graphics::Recorder::CountBarriers(CommandClass::DispatchTrailing);
            recorder.EndGpuTiming(gpuTiming);
            recorder.EndGpuTiming(trailingTiming);
            recorder.MarkCovered(dispatchedAccess, dispatchedStages, true);
        } else {
            constexpr VkAccessFlags dispatchedAccess = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_READ_BIT;
            Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, dispatchedAccess);
            Graphics::Recorder::CountBarriers(CommandClass::DispatchTrailing);
            recorder.EndGpuTiming(gpuTiming);
            recorder.EndGpuTiming(trailingTiming);
            recorder.MarkCovered(dispatchedAccess);
        }
    }
    recordStep(PhaseRecordBind);
    const auto htileDispatch = record.htileClear.has_value() ? std::make_shared<Graphics::HtileClearDispatch>() : nullptr;
    if (record.htileClear.has_value()) {
        const auto htileClear = *record.htileClear;
        recorder.ChangeUndoneOnDiscard([htileClear] { Graphics::ArmHtileDepthClear(htileClear.first, htileClear.second); }, [htileClear, htileDispatch] { Graphics::DiscardHtileDepthClear(*htileDispatch, htileClear.first, htileClear.second); });
    }
    {
        const Graphics::Recorder::WriterProgramScope writer(record.programAddress, record.indirect);
        resources.MarkGpuWrites(recorder, nullptr, split ? nullptr : record.shader);
    }
    if (record.htileClear.has_value()) {
        Graphics::QueueHtileDepthClear(*htileDispatch, record.htileClear->first, record.htileClear->second);
        recorder.NotePendingWrite(record.htileClear->first, record.htileClear->second);
    }
    recordStep(PhaseRecordMarks);
    const bool completionNeeded = resources.NeedsCompletion() || record.htileClear.has_value();
    if (completionNeeded && resources.Reusable()) {
        auto kept = record.resources;
        recorder.OnComplete([kept, htileClear = record.htileClear, htileDispatch] {
            kept->CheckFaults();
            if (htileClear.has_value()) Graphics::CompleteHtileDepthClear(*htileDispatch, htileClear->first, htileClear->second);
        });
    } else if (completionNeeded) {
        auto writers = state->copiedWriters;
        auto kept = record.resources;
        recorder.OnComplete([kept, writers, htileClear = record.htileClear, htileDispatch] {
            Graphics::FinishCopiedWriter(*writers, kept);
            if (htileClear.has_value()) Graphics::CompleteHtileDepthClear(*htileDispatch, htileClear->first, htileClear->second);
        });
        recorder.OnDiscard([kept, writers] { Graphics::DropCopiedWriter(*writers, kept); });
        if (resources.HasCopiedWrites()) Graphics::AddCopiedWriter(*writers, kept);
    }
    recordStep(PhaseRecordCompletion);
}

ComputePipelineCapture VulkanDevice::computePipelineCapture(const ShaderRecompiler::RecompileResult& shader, std::span<const std::uint32_t> layoutKey, std::span<const VkDescriptorBindingFlags> bindingFlags, VkShaderStageFlags pushStages) const {
    require(bindingFlags.empty() || bindingFlags.size() == layoutKey.size() / 4u, "compute capture binding flags differ from the layout");
    ComputePipelineCapture capture;
    capture.spirv = shader.spirv.Copy();
    ComputeDescriptorSetLayout resourcesLayout;
    const bool updateAfterBind = layoutKey.size() % 4u == 1u;
    resourcesLayout.flags = updateAfterBind ? VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT : 0;
    for (std::size_t index = 0; index + 4u <= layoutKey.size(); index += 4u) {
        const auto type = static_cast<VkDescriptorType>(layoutKey[index + 1u]);
        const VkDescriptorBindingFlags flags = !bindingFlags.empty() ? bindingFlags[index / 4u] : updateAfterBind && type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER ? VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT : 0u;
        resourcesLayout.bindings.push_back({layoutKey[index], type, layoutKey[index + 2u], layoutKey[index + 3u], flags});
    }
    capture.sets.push_back(std::move(resourcesLayout));
    const bool scratchPool = shader.scratchPoolSlotDwords != 0;
    const std::uint32_t extraSets = shader.splitStateLanes != 0 ? ShaderRecompiler::SplitStateAbi::DescriptorSet : scratchPool ? ShaderRecompiler::ScratchPoolDescriptorSet : shader.workgroupMemoryDwords != 0 ? ShaderRecompiler::WorkgroupMemoryDescriptorSet : 0u;
    for (std::uint32_t set = 0; set < extraSets; ++set) capture.sets.push_back({0, {{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, 0}}});
    if (shader.bindlessHeap) {
        require(state->bindlessImages, "a bindless image program needs the device's descriptor heap (APS5_BINDLESS_IMAGES=1 on a device that supports it)");
        using Heap = Graphics::DescriptorHeap;
        const auto capacities = state->bindlessTable != nullptr ? Heap::Capacities{state->bindlessTable->Heap().Capacity(Heap::Array::Samplers), state->bindlessTable->Heap().Capacity(Heap::Array::SampledImages), state->bindlessTable->Heap().Capacity(Heap::Array::StorageImages)} : Heap::DeviceCapacities(graphicsContext());
        capture.sets.resize(ShaderRecompiler::BindlessImageAbi::HeapDescriptorSet);
        ComputeDescriptorSetLayout heapLayout{Heap::LayoutFlags, {}};
        for (const auto& [binding, flags] : Heap::Bindings(capacities, VK_SHADER_STAGE_COMPUTE_BIT)) heapLayout.bindings.push_back({binding.binding, binding.descriptorType, binding.descriptorCount, binding.stageFlags, flags});
        capture.sets.push_back(std::move(heapLayout));
    }
    if (pushStages != 0) capture.pushConstants.push_back({VK_SHADER_STAGE_COMPUTE_BIT, 0, Graphics::ComputePushConstantBytes});
    for (const auto& value : shader.specialization) capture.specialization.push_back({value.id, value.value});
    capture.requiredSubgroupSize = computeSubgroupSize(shader);
    capture.stageFlags = computeStageFlags(shader);
    capture.flags = computePipelineFlags();
    capture.deviceName = state->properties.deviceName;
    capture.vendorId = state->properties.vendorID;
    capture.deviceId = state->properties.deviceID;
    capture.driverVersion = state->properties.driverVersion;
    capture.apiVersion = state->properties.apiVersion;
    std::copy_n(state->properties.pipelineCacheUUID, VK_UUID_SIZE, capture.pipelineCacheUuid.begin());
    return capture;
}

std::uint64_t VulkanDevice::JournalDeviceFingerprint() const {
    return Graphics::PipelineJournalDeviceFingerprint(state->properties);
}

ComputePipelineCapture VulkanDevice::DescribeComputePipeline(const ShaderRecompiler::RecompileResult& shader, bool pushConstants) {
    require(state->compileOnly, "describing a compute pipeline requires a compile-only device");
    ShaderRecompiler::RuntimeAbi::RequireVersion(shader.runtimeAbiVersion);
    const std::array<Graphics::CompiledShader, 1> shaders{{{ShaderRecompiler::ShaderStage::Compute, &shader, 0}}};
    const auto layouts = Graphics::DescribeSetLayouts(graphicsContext(), shaders);
    return computePipelineCapture(shader, layouts.mainKey, layouts.mainFlags, pushConstants ? VK_SHADER_STAGE_COMPUTE_BIT : 0u);
}

std::shared_ptr<ComputePipelineObjects> VulkanDevice::createComputePipeline(const Graphics::Context& context, const ShaderRecompiler::RecompileResult& shader, VkDescriptorSetLayout setLayout, std::span<const std::uint32_t> layoutKey, VkShaderStageFlags pushStages, std::uint64_t programAddress, ComputeBuildOrigin origin, std::stop_token stop, bool probe) {
    PerformanceTimer timing("Vulkan.ComputePipeline");
    const ShaderRecompiler::ShaderDiskCache::ReadScope read(shader.spirv);
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    const auto start = std::chrono::steady_clock::now();
    auto objects = std::make_shared<ComputePipelineObjects>();
    objects->device = state->device;
    objects->destroyModule = state->DeviceFunction<PFN_vkDestroyShaderModule>("vkDestroyShaderModule");
    objects->destroyLayout = state->DeviceFunction<PFN_vkDestroyPipelineLayout>("vkDestroyPipelineLayout");
    objects->destroyPipeline = state->DeviceFunction<PFN_vkDestroyPipeline>("vkDestroyPipeline");
    const auto lease = shader.spirv.Words();
    const std::span<const std::uint32_t> words = lease;
    if (words.size() < 5 || words[0] != 0x07230203u) throw std::runtime_error("Vulkan compute pipeline: invalid SPIR-V");
    objects->module = Graphics::CreateShaderModule(state->DeviceFunction<PFN_vkCreateShaderModule>("vkCreateShaderModule"), state->device, state->graphicsPipelineLibrary, words.data(), words.size_bytes(), "vkCreateShaderModule");
    objects->resourcesLayout = setLayout;
    objects->pushConstants = pushStages != 0;
    for (std::size_t cursor = 5; cursor < words.size() && (words[cursor] >> 16u) != 0u && (words[cursor] & 0xffffu) != spv::OpFunction; cursor += words[cursor] >> 16u) {
        if ((words[cursor] & 0xffffu) == spv::OpDecorate && (words[cursor] >> 16u) == 4u && cursor + 3u < words.size() && words[cursor + 2u] == spv::DecorationSpecId && words[cursor + 3u] == ShaderRecompiler::PipelineSpecialization::StorePages) objects->storePages = true;
    }
    const bool scratchPool = shader.scratchPoolSlotDwords != 0;
    const bool split = shader.splitStateLanes != 0;
    const auto extraSet = [&](bool used) { return used || split ? state->workgroupMemoryLayout : VK_NULL_HANDLE; };
    static_assert(ShaderRecompiler::BindlessImageAbi::HeapDescriptorSet > ShaderRecompiler::SplitStateAbi::DescriptorSet);
    std::array<VkDescriptorSetLayout, ShaderRecompiler::BindlessImageAbi::HeapDescriptorSet + 1u> setLayouts{setLayout, extraSet(shader.workgroupMemoryDwords != 0 || scratchPool), extraSet(scratchPool), extraSet(false), VK_NULL_HANDLE};
    const VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT, 0, Graphics::ComputePushConstantBytes};
    VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layoutInfo.setLayoutCount = split ? ShaderRecompiler::SplitStateAbi::DescriptorSet + 1 : scratchPool ? ShaderRecompiler::ScratchPoolDescriptorSet + 1 : shader.workgroupMemoryDwords != 0 ? ShaderRecompiler::WorkgroupMemoryDescriptorSet + 1 : 1;
    if (shader.bindlessHeap) {
        require(state->bindlessTable != nullptr, "a bindless image program needs the device's descriptor heap (APS5_BINDLESS_IMAGES=1 on a device that supports it)");
        auto& heap = state->bindlessTable->Heap();
        for (auto& layout : setLayouts) {
            if (layout == VK_NULL_HANDLE) layout = heap.EmptyLayout();
        }
        setLayouts[ShaderRecompiler::BindlessImageAbi::HeapDescriptorSet] = heap.Layout(VK_SHADER_STAGE_COMPUTE_BIT);
        layoutInfo.setLayoutCount = ShaderRecompiler::BindlessImageAbi::HeapDescriptorSet + 1u;
    }
    layoutInfo.pSetLayouts = setLayouts.data();
    layoutInfo.pushConstantRangeCount = pushStages != 0 ? 1 : 0;
    layoutInfo.pPushConstantRanges = pushStages != 0 ? &push : nullptr;
    check(state->DeviceFunction<PFN_vkCreatePipelineLayout>("vkCreatePipelineLayout")(state->device, &layoutInfo, nullptr, &objects->layout), "vkCreatePipelineLayout");
    const VkPipelineCreateFlags pipelineFlags = computePipelineFlags();
    const Graphics::PipelineSpecialization specialization(shader, context.atomicLockTable);
    const auto subgroupSize = computeSubgroupSize(shader);
    const auto stageFlags = computeStageFlags(shader);
    if (const auto* directory = ComputePipelineDumpDirectory(); directory != nullptr && *directory != 0 && !state->probingFloatControls && state->warm == CompileOnly::Warm::None && ComputePipelineCapture::OptionalEnabled() && CaptureComputePipeline(shader.spirv.size())) {
        const auto bindingFlags = context.descriptorCache != nullptr ? context.descriptorCache->BindingFlags(setLayout) : std::nullopt;
        if (!bindingFlags.has_value()) {
            std::fprintf(stderr, "[compute-capture] skipped compute pipeline capture: its descriptor set layout did not come from the descriptor cache, so its binding flags are unknown\n");
        } else {
            const auto path = computePipelineCapture(shader, layoutKey, *bindingFlags, pushStages).WriteOptional(directory);
            if (!path.empty()) std::fprintf(stderr, "[compute-capture] %s\n", path.string().c_str());
        }
    }
    if (profile && shader.spirv.size() > 100000) AgcDriver::ProfilePrint_nid_no_patch("[dispatch] creating a pipeline for %zu SPIR-V words (program 0x%llx)\n", shader.spirv.size(), static_cast<unsigned long long>(programAddress));
    if (shader.specializationTrace != nullptr && programAddress != 0 && !state->probingFloatControls) {
        static const std::size_t minimumWords = [] {
            const char* text = std::getenv("APS5_TRACE_SPECIALIZATION_VARIANTS_WORDS");
            const auto words = PipelineVariantTrace::MinimumWords(text);
            if (!words) std::fprintf(stderr, "[specialization-variant] APS5_TRACE_SPECIALIZATION_VARIANTS_WORDS=%s is not a whole number of SPIR-V words, using %zu\n", text, PipelineVariantTrace::DefaultMinimumWords);
            return words.value_or(PipelineVariantTrace::DefaultMinimumWords);
        }();
        static PipelineVariantTrace trace;
        static const bool boots = [] {
            const char* path = std::getenv("APS5_TRACE_SPECIALIZATION_VARIANTS_FILE");
            if (path == nullptr || *path == '\0') return false;
            std::fprintf(stderr, "[specialization-variant] %s\n", trace.OpenBootFile(path).c_str());
            return true;
        }();
        try {
            const auto& kept = *shader.specializationTrace;
            const PipelineVariantTrace::Module traced{shader.variantId, shader.spirv.size(), kept.constants, kept.unfoldedWords, kept.images, shader.spirv.ContentHash(), kept.descriptors};
            if (const auto line = trace.Next(programAddress, traced, minimumWords); !line.empty()) std::fprintf(stderr, "[specialization-variant] %s\n", line.c_str());
            if (boots) {
                for (const auto& line : trace.NextBoot(programAddress, traced, minimumWords)) std::fprintf(stderr, "[specialization-variant] %s\n", line.c_str());
            }
        } catch (const std::exception& error) {
            std::fprintf(stderr, "[specialization-variant] program 0x%llx was not traced: %s\n", static_cast<unsigned long long>(programAddress), error.what());
        }
    }
    if (Graphics::PipelineBuildStartLogging()) Graphics::LogComputePipelineBuildStart(shader);
    const auto createPipelines = state->DeviceFunction<PFN_vkCreateComputePipelines>("vkCreateComputePipelines");
    const auto spirvBytes = shader.spirv.size() * sizeof(std::uint32_t);
    bool built = false;
    bool viaHelper = false;
    std::optional<CompileBudget::Idle> idleSlot;
    std::optional<CompileMemory::Idle> idleMemory;
    if (probe) {
        const VkResult resident = TryCreateComputePipeline(state->device, createPipelines, context.pipelineCache, objects->module, 0, objects->layout, pipelineFlags | VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT_EXT, stageFlags, specialization.Info(), subgroupSize, &objects->pipeline, context.pipelineCacheSynchronization);
        if (resident == VK_PIPELINE_COMPILE_REQUIRED_EXT) return nullptr;
        check(resident, "vkCreateComputePipelines probe");
        built = true;
    }
    if (!state->computeCompileHelper.empty() && !state->computeHelperUnstartable.load(std::memory_order_relaxed) && !state->compileOnly && !state->probingFloatControls && state->pipelineCreationCacheControl && (pipelineFlags & VK_PIPELINE_CREATE_CAPTURE_STATISTICS_BIT_KHR) == 0 && context.pipelineCache != VK_NULL_HANDLE && state->pipelineCache != nullptr && context.descriptorCache != nullptr && shader.spirv.size() >= state->computeCompileHelperMinWords) {
        const VkResult resident = TryCreateComputePipeline(state->device, createPipelines, context.pipelineCache, objects->module, spirvBytes, objects->layout, pipelineFlags | VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT_EXT, stageFlags, specialization.Info(), subgroupSize, &objects->pipeline, context.pipelineCacheSynchronization);
        if (resident == VK_SUCCESS) {
            PerformanceCounters::CountPipeline();
            built = true;
        } else if (resident == VK_PIPELINE_COMPILE_REQUIRED_EXT) {
            if (const auto bindingFlags = context.descriptorCache->BindingFlags(setLayout); bindingFlags.has_value()) {
                const auto cancelled = [&stop] { return stop.stop_requested(); };
                std::error_code tempError;
                const auto tempDir = CreateComputeCompileHelperDirectory(tempError);
                if (!tempError) {
                    struct TempDirectory {
                        std::filesystem::path path;
                        ~TempDirectory() { VulkanDevice::RemoveComputeCompileHelperDirectory(path); }
                    } tempDirectory{tempDir};
                    const auto capturePath = tempDir / "pipeline.aps5cp";
                    const auto cacheOutPath = tempDir / "pipeline.vkcache";
                    const bool captureWritten = [&] {
                        try {
                            auto capture = computePipelineCapture(shader, layoutKey, *bindingFlags, pushStages);
                            for (auto& constant : capture.specialization) {
                                if (!ShaderRecompiler::PipelineSpecialization::IsAtomicLockTable(constant.id)) continue;
                                constant.value = static_cast<std::uint32_t>(context.atomicLockTable >> (32u * (constant.id - ShaderRecompiler::PipelineSpecialization::AtomicLockTableBase)));
                            }
                            const auto encoded = capture.Encode();
                            std::ofstream captureStream(capturePath, std::ios::binary | std::ios::trunc);
                            captureStream.write(reinterpret_cast<const char*>(encoded.data()), static_cast<std::streamsize>(encoded.size()));
                            captureStream.close();
                            return static_cast<bool>(captureStream);
                        } catch (const std::exception& error) {
                            state->computeHelperCapturesNotPrepared.fetch_add(1, std::memory_order_relaxed);
                            std::fprintf(stderr, "[compute-helper] 0x%llx (%zu SPIR-V words): the helper's capture could not be prepared: %s; falling back to in-process compile\n", static_cast<unsigned long long>(programAddress), shader.spirv.size(), error.what());
                            return false;
                        }
                    }();
                    if (captureWritten) {
                        std::string helperError;
                        bool ran = false;
                        idleSlot.emplace();
                        idleMemory.emplace();
                        {
                            const auto need = origin == ComputeBuildOrigin::AtUse ? ComputeHelperSlots::Need::AtUse : origin == ComputeBuildOrigin::Ahead ? ComputeHelperSlots::Need::Ahead : ComputeHelperSlots::Need::Replay;
                            const auto configuredJobs = state->computeCompileHelperJobs;
                            const auto spirvWords = shader.spirv.size();
                            const auto limit = [configuredJobs, spirvWords] { return ComputeHelperSlotLimit(configuredJobs, spirvWords); };
                            std::optional<ComputeHelperSlots::Slot> slot;
                            auto& helperMemory = ComputeCompileHelperMemory();
                            ComputeHelperMemory::Scope memoryScope(helperMemory, helperMemory.Estimate(spirvWords * sizeof(std::uint32_t)));
                            const auto awaitRoom = [&] {
                                memoryScope.Release();
                                slot.reset();
                                auto taken = state->computeHelperSlots.Take(need, limit, cancelled, &memoryScope, ComputeCompileHelperRetryWait);
                                slot.emplace(std::move(taken.slot));
                                return taken.memory;
                            };
                            unsigned runs = 0;
                            char label[96];
                            std::snprintf(label, sizeof(label), "0x%llx (%zu SPIR-V words)", static_cast<unsigned long long>(programAddress), spirvWords);
                            ran = RunComputeCompileHelperOnceMore(state->computeCompileHelper, capturePath, cacheOutPath, helperError, runs, [&](std::uint64_t used) { memoryScope.NoteUsed(used); }, awaitRoom, label, {}, cancelled, &state->computeHelperUnstartable);
                            state->computeHelperRuns.fetch_add(runs, std::memory_order_relaxed);
                        }
                        if (!ran && cancelled()) throw ComputeHelperCancelled();
                        if (ran) {
                            std::error_code sizeError;
                            const auto cacheBytes = std::filesystem::file_size(cacheOutPath, sizeError);
                            if (!sizeError && cacheBytes >= 32u && cacheBytes <= MaxReplayPipelineCacheBytes) {
                                std::vector<std::byte> helperCache;
                                bool read = false;
                                try {
                                    helperCache.resize(static_cast<std::size_t>(cacheBytes));
                                    std::ifstream cacheStream(cacheOutPath, std::ios::binary);
                                    cacheStream.read(reinterpret_cast<char*>(helperCache.data()), static_cast<std::streamsize>(helperCache.size()));
                                    read = static_cast<bool>(cacheStream);
                                } catch (const std::bad_alloc&) {
                                    std::fprintf(stderr, "[compute-helper] 0x%llx (%zu SPIR-V words): the host cannot allocate the helper's %llu-byte pipeline cache; falling back to in-process compile\n", static_cast<unsigned long long>(programAddress), shader.spirv.size(), static_cast<unsigned long long>(cacheBytes));
                                }
                                if (read) {
                                    const auto createCache = state->DeviceFunction<PFN_vkCreatePipelineCache>("vkCreatePipelineCache");
                                    const auto destroyCache = state->DeviceFunction<PFN_vkDestroyPipelineCache>("vkDestroyPipelineCache");
                                    VkPipelineCacheCreateInfo cacheInfo{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
                                    cacheInfo.initialDataSize = helperCache.size();
                                    cacheInfo.pInitialData = helperCache.data();
                                    VkPipelineCache tempCache = VK_NULL_HANDLE;
                                    if (createCache(state->device, &cacheInfo, nullptr, &tempCache) == VK_SUCCESS) {
                                        struct DestroyTempCache {
                                            VkDevice device;
                                            PFN_vkDestroyPipelineCache destroy;
                                            VkPipelineCache cache;
                                            ~DestroyTempCache() { destroy(device, cache, nullptr); }
                                        } destroyTemp{state->device, destroyCache, tempCache};
                                        const VkResult fromHelper = TryCreateComputePipeline(state->device, createPipelines, tempCache, objects->module, 0, objects->layout, pipelineFlags | VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT_EXT, stageFlags, specialization.Info(), subgroupSize, &objects->pipeline, nullptr);
                                        if (fromHelper == VK_SUCCESS) {
                                            PerformanceCounters::CountPipeline();
                                            static_cast<void>(state->pipelineCache->MergeCache(tempCache));
                                            built = true;
                                            viaHelper = true;
                                            state->computePipelinesCompiledByHelper.fetch_add(1, std::memory_order_relaxed);
                                        } else if (fromHelper == VK_ERROR_DEVICE_LOST) {
                                            check(fromHelper, "vkCreateComputePipelines helper");
                                        } else if (fromHelper != VK_PIPELINE_COMPILE_REQUIRED_EXT) {
                                            std::fprintf(stderr, "[compute-helper] 0x%llx (%zu SPIR-V words): creating the pipeline from the helper's cache returned %d; falling back to in-process compile\n", static_cast<unsigned long long>(programAddress), shader.spirv.size(), static_cast<int>(fromHelper));
                                        }
                                    }
                                }
                            }
                        } else if (!helperError.starts_with(ComputeCompileHelperStartFailure)) {
                            std::fprintf(stderr, "[compute-helper] 0x%llx (%zu SPIR-V words): %s; falling back to in-process compile\n", static_cast<unsigned long long>(programAddress), shader.spirv.size(), helperError.c_str());
                        }
                    }
                }
                if (!built && cancelled()) throw ComputeHelperCancelled();
            }
        } else {
            check(resident, "vkCreateComputePipelines");
        }
    }
    if (!built) {
        std::optional<CompileBudget::Hold> slot;
        std::optional<CompileMemory::Background> room;
        if (idleSlot.has_value() && origin != ComputeBuildOrigin::AtUse) {
            slot.emplace(BackgroundCompileBudget(state->driverId), spirvBytes, stop);
            if (slot->Admitted()) room.emplace(PipelineCompileMemory(), spirvBytes, stop);
            if (stop.stop_requested()) throw ComputeHelperCancelled();
            if (!room->Admitted()) idleMemory.reset();
        }
        CreateComputePipeline(state->device, createPipelines, context.pipelineCache, objects->module, spirvBytes, objects->layout, pipelineFlags, stageFlags, specialization.Info(), subgroupSize, &objects->pipeline, context.pipelineCacheSynchronization);
    }
    objects->destroyModule(objects->device, objects->module, nullptr);
    objects->module = VK_NULL_HANDLE;
    if (probe) return objects;
    if (!state->probingFloatControls) {
        computePipelinesCreated.fetch_add(1, std::memory_order_relaxed);
        state->computePipelinesCreated.fetch_add(1, std::memory_order_relaxed);
        if (GuestMemory::GpuMutex().HeldByThisThread()) computePipelinesCreatedLocked.fetch_add(1, std::memory_order_relaxed);
        if (buildingAhead) computePipelinesCreatedAhead.fetch_add(1, std::memory_order_relaxed);
    }
    Graphics::LogPipelineStatistics_nid_no_patch(context, objects->pipeline);
    if (!state->probingFloatControls) TraceComputeCreate(ComputePipelineKey::Of(shader, pushStages != 0), ComputeBuilderName(origin), start, shader.spirv.size(), programAddress);
    if (profile && shader.spirv.size() > 100000) AgcDriver::ProfilePrint_nid_no_patch("[dispatch] created a pipeline for %zu SPIR-V words in %.0f ms (%s%s)\n", shader.spirv.size(), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(), ComputePipelineBuildDetails(programAddress, origin, DescribeSpirvShape(words)).c_str(), viaHelper ? ", helper" : "");
    return objects;
}

VkPipeline VulkanDevice::specializedComputePipeline(const Graphics::Context& context, const ShaderRecompiler::RecompileResult& shader, ComputePipelineObjects& objects, const std::array<std::uint32_t, 3>& base, bool storePages, std::uint64_t programAddress) {
    std::lock_guard lock(objects.splitMutex);
    const std::array<std::uint32_t, 4> key{base[0], base[1], base[2], storePages ? 1u : 0u};
    if (const auto found = objects.splitPipelines.find(key); found != objects.splitPipelines.end()) return found->second;
    const PipelineBuildClockPause pause(!state->probingFloatControls);
    std::vector<ShaderRecompiler::PipelineSpecializationConstant> replaced;
    for (std::uint32_t component = 0; component < ShaderRecompiler::PipelineSpecialization::WorkgroupOffsetWords; ++component) replaced.push_back({ShaderRecompiler::PipelineSpecialization::WorkgroupOffsetBase + component, base[component]});
    if (storePages) replaced.push_back({ShaderRecompiler::PipelineSpecialization::StorePages, 1u});
    const ShaderRecompiler::ShaderDiskCache::ReadScope read(shader.spirv);
    const Graphics::PipelineSpecialization specialization(shader, context.atomicLockTable, replaced);
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    const bool reported = profile && shader.spirv.size() > 100000;
    const auto start = std::chrono::steady_clock::now();
    if (reported) AgcDriver::ProfilePrint_nid_no_patch("[dispatch] creating a pipeline variant for %zu SPIR-V words (program 0x%llx, workgroup base %u %u %u%s)\n", shader.spirv.size(), static_cast<unsigned long long>(programAddress), base[0], base[1], base[2], storePages ? ", store pages" : "");
    const auto lease = shader.spirv.Words();
    const std::span<const std::uint32_t> words = lease;
    if (words.size() < 5 || words[0] != 0x07230203u) throw std::runtime_error("Vulkan compute pipeline: invalid SPIR-V");
    VkShaderModule module = Graphics::CreateShaderModule(state->DeviceFunction<PFN_vkCreateShaderModule>("vkCreateShaderModule"), state->device, state->graphicsPipelineLibrary, words.data(), words.size_bytes(), "vkCreateShaderModule");
    VkPipeline pipeline = VK_NULL_HANDLE;
    try {
        if (Graphics::PipelineBuildStartLogging()) Graphics::LogComputePipelineBuildStart(shader);
        CreateComputePipeline(state->device, state->DeviceFunction<PFN_vkCreateComputePipelines>("vkCreateComputePipelines"), context.pipelineCache, module, shader.spirv.size() * sizeof(std::uint32_t), objects.layout, computePipelineFlags(), computeStageFlags(shader), specialization.Info(), computeSubgroupSize(shader), &pipeline, context.pipelineCacheSynchronization);
    } catch (...) {
        objects.destroyModule(objects.device, module, nullptr);
        throw;
    }
    objects.destroyModule(objects.device, module, nullptr);
    computePipelinesCreated.fetch_add(1, std::memory_order_relaxed);
    state->computePipelinesCreated.fetch_add(1, std::memory_order_relaxed);
    if (GuestMemory::GpuMutex().HeldByThisThread()) computePipelinesCreatedLocked.fetch_add(1, std::memory_order_relaxed);
    if (reported) AgcDriver::ProfilePrint_nid_no_patch("[dispatch] created a pipeline variant for %zu SPIR-V words in %.0f ms (workgroup base %u %u %u%s, %s)\n", shader.spirv.size(), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(), base[0], base[1], base[2], storePages ? ", store pages" : "", ComputePipelineBuildDetails(programAddress, buildingAhead ? ComputeBuildOrigin::Ahead : ComputeBuildOrigin::AtUse, DescribeSpirvShape(words)).c_str());
    objects.splitPipelines.emplace(key, pipeline);
    if (Graphics::PipelineIdsTraced()) {
        char builder[128];
        std::snprintf(builder, sizeof(builder), "in game, variant: workgroup offset %u %u %u, store pages %u", base[0], base[1], base[2], storePages ? 1u : 0u);
        TraceComputeCreate(ComputePipelineKey::Of(shader, objects.pushConstants), builder, start, shader.spirv.size(), programAddress);
    }
    return pipeline;
}

std::shared_ptr<ComputePipelineObjects> VulkanDevice::computePipeline(const Graphics::Context& context, const ShaderRecompiler::RecompileResult& shader, VkDescriptorSetLayout setLayout, std::span<const std::uint32_t> layoutKey, VkShaderStageFlags pushStages, std::uint64_t programAddress) {
    const auto pipelineKey = ComputePipelineKey::Of(shader, pushStages != 0);
    std::promise<std::shared_ptr<ComputePipelineObjects>> building;
    while (!pipelineKey.identity.Empty()) {
        State::PendingComputeBuild other;
        std::shared_ptr<ComputePipelineObjects> resident;
        bool create = false;
        const char* firstUse = nullptr;
        {
            std::lock_guard pipelines(state->computePipelinesMutex);
            if (const auto found = state->computePipelines.find(pipelineKey); found != state->computePipelines.end()) resident = found->second;
            else if (const auto pending = state->computePipelinesBuilding.find(pipelineKey); pending != state->computePipelinesBuilding.end()) other = pending->second;
            else {
                state->computePipelinesBuilding.emplace(pipelineKey, State::PendingComputeBuild{building.get_future().share(), buildingAhead, programAddress, shader.spirv.size(), std::chrono::steady_clock::now()});
                create = true;
            }
            firstUse = ComputeFirstUse(state->computeFirstUses, state->probingFloatControls, pipelineKey, resident != nullptr ? "hit" : create ? "create" : "wait");
        }
        TraceComputeFirstUse(pipelineKey, firstUse);
        if (resident != nullptr) return resident;
        if (create) break;
        computePipelinesJoined.fetch_add(1, std::memory_order_relaxed);
        const PipelineBuildClockPause pause(!state->probingFloatControls);
        const CompileBudget::Idle slot;
        const CompileMemory::Idle idle;
        const HostStall::Scope stall(!buildingAhead);
        if (buildingAhead || !other.background) return other.result.get();
        try {
            return other.result.get();
        } catch (...) {
            computePipelinesBackgroundFallbacks.fetch_add(1, std::memory_order_relaxed);
        }
    }
    const PipelineBuildClockPause pause(!state->probingFloatControls);
    const HostStall::Scope stall(!buildingAhead);
    const auto finish = [&](std::shared_ptr<ComputePipelineObjects> built, std::exception_ptr error) {
        if (pipelineKey.identity.Empty()) {
            if (error != nullptr) std::rethrow_exception(error);
            return built;
        }
        bool joined = false;
        {
            std::lock_guard pipelines(state->computePipelinesMutex);
            if (built != nullptr) {
                try {
                    built = state->computePipelines.try_emplace(pipelineKey, built).first->second;
                } catch (...) {
                    error = std::current_exception();
                }
            }
            state->computePipelinesBuilding.erase(pipelineKey);
            joined = state->computeReplayJoins.erase(pipelineKey) != 0;
        }
        TraceComputeJoinEnd(pipelineKey, joined, error == nullptr && built != nullptr, ComputeBuilderName(buildingAhead ? ComputeBuildOrigin::Ahead : ComputeBuildOrigin::AtUse));
        if (error != nullptr) {
            building.set_exception(error);
            std::rethrow_exception(error);
        }
        building.set_value(built);
        return built;
    };
    std::shared_ptr<ComputePipelineObjects> objects;
    try {
        if (const auto hook = computeCreateHookForTest.load(std::memory_order_acquire)) hook(buildingAhead);
        objects = createComputePipeline(context, shader, setLayout, layoutKey, pushStages, programAddress, buildingAhead ? ComputeBuildOrigin::Ahead : ComputeBuildOrigin::AtUse, buildingAhead ? state->prebuildStop.get_token() : std::stop_token{});
        if (state->persistPipelines && Graphics::PipelineJournalEnabled() && !state->probingFloatControls) Graphics::RecordComputePipeline(shader, pushStages != 0);
    } catch (...) {
        return finish(nullptr, std::current_exception());
    }
    return finish(std::move(objects), nullptr);
}

VulkanDevice::IndirectOutcome VulkanDevice::dispatch(const ShaderRecompiler::RecompileResult& shader, std::uint32_t x, std::uint32_t y, std::uint32_t z, std::uint64_t arguments, std::span<const Graphics::GuestMemorySnapshot> snapshots, std::uint64_t programAddress, std::shared_ptr<PreparedDispatch> prepared, std::shared_ptr<const Recipe>* recipeOut, const std::array<std::uint32_t, 3>& threadGroup, std::optional<std::pair<std::uint64_t, std::size_t>> htileClear, const std::vector<ShaderRecompiler::RegisteredImageView>* registeredImageViews, std::optional<std::uint64_t> borderColorTable) {
    startJournalReplay();
    FlushBufferDepthPlanes(shader);
    state->recorder->BoundKeptBytes();
    ShaderRecompiler::RuntimeAbi::RequireVersion(shader.runtimeAbiVersion);
    PerformanceTimer timing("Vulkan.Dispatch");
    if (recipeOut != nullptr) *recipeOut = nullptr;
    char groupsText[40];
    if (arguments != 0) std::snprintf(groupsText, sizeof(groupsText), "indirect");
    else std::snprintf(groupsText, sizeof(groupsText), "%ux%ux%u", x, y, z);
    APS5_LOG_OUT_DEBUG("Dispatch groups=%s spirvWords=%zu bindings=%zu pushConstants=%zu", groupsText, shader.spirv.size(), shader.bindings.size(), shader.pushConstants.size());
    if (shader.spirv.size() < 5 || shader.spirv.Magic() != 0x07230203u) {
        throw std::runtime_error("Vulkan dispatch: invalid SPIR-V");
    }
    const std::array<Graphics::CompiledShader, 1> shaders{{{ShaderRecompiler::ShaderStage::Compute, &shader, 0, registeredImageViews}}};
    const auto pushStages = Graphics::PushConstantStages(shaders);
    if (pushStages != 0 && state->properties.limits.maxPushConstantsSize < Graphics::ComputePushConstantBytes) {
        throw std::runtime_error("Vulkan dispatch: compute push constant range exceeds device limit");
    }
    auto pushBytes = Graphics::AssemblePushConstants(shaders);
    const auto context = Graphics::WithBorderColorTable(graphicsContext(), borderColorTable);
    const auto pipelineKey = ComputePipelineKey::Of(shader, pushStages != 0);
    std::shared_ptr<ComputePipelineObjects> objects = prepared != nullptr ? prepared->objects : nullptr;
    if (objects == nullptr && !pipelineKey.identity.Empty()) {
        const char* firstUse = nullptr;
        {
            std::lock_guard pipelines(state->computePipelinesMutex);
            if (const auto found = state->computePipelines.find(pipelineKey); found != state->computePipelines.end()) {
                objects = found->second;
                firstUse = ComputeFirstUse(state->computeFirstUses, state->probingFloatControls, pipelineKey, "hit");
            }
        }
        TraceComputeFirstUse(pipelineKey, firstUse);
    }
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    auto& d = Dispatches();
    DispatchTimer timer(profile, arguments != 0, shader.spirv.size(), programAddress);
    DispatchTimer::countDispatch(profile);
    const auto lookupsBefore = Graphics::DeviceProcLookups();
    std::shared_ptr<Graphics::ShaderResources> resources;
    ResourceCache::Key contentKey;
    const bool cacheable = !htileClear.has_value() && ResourceCacheEnabled() && shader.PipelineVariantId() != 0;
    bool fromCache = false;
    bool refusedMove = false;
    double revalidateMs = 0;
    std::shared_ptr<Graphics::ShaderResources::DrawBindings> overlay;
    if (prepared != nullptr && prepared->presyncSerial != 0) {
        timer.restart();
        ReapRecorded(prepared->presyncSerial);
        timer.phase(PhaseReap);
    }
    const auto subPhaseStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    const auto waitedBefore = profile ? Graphics::Recorder::ThreadWaitedMs() : 0.0;
    if (profile && arguments != 0) Graphics::ThreadLookupOutcomes() = {};
    const auto noteRefusalBuild = [](bool inserted) {
        auto& moves = DispatchMoves();
        moves.rebuilt.fetch_add(1, std::memory_order_relaxed);
        if (inserted) moves.kept.fetch_add(1, std::memory_order_relaxed);
    };
    const auto insert = [&] {
        const auto insertStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        static const bool deferEviction = std::getenv("APS5_NO_DEFERRED_EVICTION") == nullptr;
        std::vector<std::shared_ptr<Graphics::ShaderResources>> evicted;
        state->resourceCache.Insert(contentKey, resources, deferEviction ? &evicted : nullptr);
        for (auto& object : evicted) {
            object->KeepStorageImageBytes(*state->recorder);
            state->recorder->Keep(std::move(object));
        }
        if (profile) {
            timer.add(PhaseResourcesInsert, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - insertStart).count());
            if (arguments != 0) d.indirectHold.phaseCounts[PhaseResourcesInsert] += evicted.size();
        }
    };
    if (prepared != nullptr && prepared->resources != nullptr && prepared->resources->StaleUnlockedAddress()) prepared->resources.reset();
    if (prepared != nullptr && prepared->resources != nullptr) {
        resources = std::move(prepared->resources);
        contentKey = std::move(prepared->key);
        const auto before = profile ? resources->Timing() : Graphics::ShaderResources::BuildTiming{};
        const auto completeStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        resources->Complete();
        require(prepared->describedLayoutKey.empty() || std::ranges::equal(resources->SetLayouts().mainKey, prepared->describedLayoutKey), "the set layout described for the dispatch's pipeline differs from its build");
        if (profile) {
            const auto completeWall = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - completeStart).count();
            timer.add(PhaseResourcesComplete, completeWall);
            const auto& after = resources->Timing();
            const auto images = after.bindingsMs - before.bindingsMs;
            const auto upload = after.uploadMs - before.uploadMs;
            const auto descriptors = after.descriptorsMs - before.descriptorsMs;
            const auto stageA = after.prepareMs - before.prepareMs;
            const auto stageB = after.completeMs - before.completeMs;
            timer.add(PhaseResourcesImages, images);
            timer.add(PhaseResourcesUpload, upload);
            timer.add(PhaseResourcesDescriptors, descriptors);
            timer.add(PhaseResourcesOther, std::max(0.0, stageB - images - upload - descriptors));
            timer.add(PhaseResourcesALocked, stageA);
            timer.add(PhaseResourcesAddress, std::max(0.0, completeWall - stageA - stageB));
            timer.callMs[PhaseResourcesAUnlocked] += prepared->prepareMs;
            d.phaseTotals[PhaseResourcesAUnlocked] += prepared->prepareMs;
        }
        if (cacheable) {
            ++d.cacheMisses;
            if (prepared->exact) noteRefusalBuild(resources->Reusable());
            if (resources->Reusable()) insert();
        }
    } else if (cacheable) {
        static const bool preparedFind = std::getenv("APS5_NO_PREPARED_FIND") == nullptr;
        bool exactEntry = prepared != nullptr && prepared->exact;
        contentKey = prepared != nullptr && !prepared->key.empty() ? std::move(prepared->key) : DispatchContentKey(shaders[0], context.device);
        auto cached = preparedFind && prepared != nullptr && prepared->cached != nullptr ? std::move(prepared->cached) : state->resourceCache.Find(contentKey);
        if (cached != nullptr && DispatchMove() && !exactEntry && cached->MovedInputsPending(shaders[0])) {
            auto& moves = DispatchMoves();
            moves.checked.fetch_add(1, std::memory_order_relaxed);
            moves.refused[static_cast<std::size_t>(Graphics::ShaderResources::MoveRefusal::OldInputPending)].fetch_add(1, std::memory_order_relaxed);
            contentKey = DispatchContentKey(shaders[0], context.device, false);
            refusedMove = true;
            exactEntry = true;
            cached = state->resourceCache.Find(contentKey);
        }
        if (cached != nullptr) {
            if (cached->Revalidate(shaders[0])) {
                bool usable = true;
                if (DispatchMove() && !exactEntry) {
                    auto& moves = DispatchMoves();
                    Graphics::ShaderResources::MoveProof proof;
                    auto moved = cached->MovedDispatchBuffers(shaders[0], state->recorder.get(), DispatchMoveBytes(), proof);
                    moves.checked.fetch_add(1, std::memory_order_relaxed);
                    if (moved.has_value() && !moved->empty()) {
                        overlay = cached->PrepareDrawBindings(*state->recorder, *moved, true);
                        if (overlay != nullptr && overlay->allocation.set == VK_NULL_HANDLE) overlay.reset();
                        if (overlay == nullptr) {
                            proof.refusal = Graphics::ShaderResources::MoveRefusal::Bindings;
                            moved.reset();
                        }
                    }
                    if (!moved.has_value()) {
                        usable = false;
                        moves.refused[static_cast<std::size_t>(proof.refusal)].fetch_add(1, std::memory_order_relaxed);
                    } else if (moved->empty()) {
                        moves.exact.fetch_add(1, std::memory_order_relaxed);
                    } else {
                        moves.moved.fetch_add(1, std::memory_order_relaxed);
                        moves.buffers.fetch_add(proof.buffers, std::memory_order_relaxed);
                        moves.bytes.fetch_add(proof.bytes, std::memory_order_relaxed);
                        moves.inPlace.fetch_add(proof.inPlace, std::memory_order_relaxed);
                        noteDispatchMoveSize(proof.bytes);
                    }
                }
                if (!usable) {
                    contentKey = DispatchContentKey(shaders[0], context.device, false);
                    refusedMove = true;
                    cached = state->resourceCache.Find(contentKey);
                    if (cached != nullptr && cached->Revalidate(shaders[0])) usable = true;
                    else if (cached != nullptr) {
                        state->resourceCache.Remove(contentKey, cached.get());
                        ++d.cacheInvalidated;
                        cached->KeepStorageImageBytes(*state->recorder);
                        state->recorder->Keep(std::move(cached));
                    }
                }
                if (usable) {
                    if (refusedMove || exactEntry) DispatchMoves().served.fetch_add(1, std::memory_order_relaxed);
                    resources = std::move(cached);
                    fromCache = true;
                    ++d.cacheHits;
                }
            } else {
                state->resourceCache.Remove(contentKey, cached.get());
                ++d.cacheInvalidated;
                cached->KeepStorageImageBytes(*state->recorder);
                state->recorder->Keep(std::move(cached));
            }
            if (profile) {
                revalidateMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - subPhaseStart).count();
                timer.add(PhaseResourcesRevalidate, revalidateMs);
            }
        }
    }
    if (resources == nullptr) {
        const auto buildStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        resources = std::make_shared<Graphics::ShaderResources>(context, shaders[0], snapshots, false, prepared != nullptr ? prepared->dispatchThreads : 0, htileClear);
        if (profile) timer.add(PhaseResourcesFullBuild, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - buildStart).count());
        if (cacheable) {
            ++d.cacheMisses;
            if (refusedMove) noteRefusalBuild(resources->Reusable());
            if (resources->Reusable()) insert();
        }
    }
    resources->PatchPushConstants(pushBytes);
    if (profile) timer.add(PhaseResourcesHookWaits, Graphics::Recorder::ThreadWaitedMs() - waitedBefore);
    if (profile && arguments != 0) {
        const auto& outcomes = Graphics::ThreadLookupOutcomes();
        for (std::size_t kind = 0; kind < Graphics::LookupOutcomes::Count; ++kind) {
            if (outcomes.counts[kind] == 0) continue;
            const auto row = DispatchPhaseCount + kind;
            timer.callMs[row] += outcomes.ms[kind];
            d.indirectHold.phaseMs[row] += outcomes.ms[kind];
            d.indirectHold.phaseCounts[row] += outcomes.counts[kind];
        }
    }
    if (profile && std::chrono::steady_clock::now() - d.cacheReport > std::chrono::seconds(10)) {
        d.cacheReport = std::chrono::steady_clock::now();
        AgcDriver::ProfilePrint_nid_no_patch("[rescache] (cumulative): %llu hits, %llu misses, %llu invalidated, %zu entries (dispatch + draw); template hits: %llu refreshed the data buffers (revalidate %.1f ms), %llu had the same words, %llu paired their data bindings by number (no image table binding of their own); Find calls %llu, Touch calls %llu\n", static_cast<unsigned long long>(d.cacheHits), static_cast<unsigned long long>(d.cacheMisses), static_cast<unsigned long long>(d.cacheInvalidated), state->resourceCache.Size(), static_cast<unsigned long long>(d.templateRefreshed), d.templateRevalidateMs, static_cast<unsigned long long>(d.templateSameWords), static_cast<unsigned long long>(d.templateByNumber), static_cast<unsigned long long>(ResourceCache::Finds()), static_cast<unsigned long long>(ResourceCache::Touches()));
        AgcDriver::ProfilePrint_nid_no_patch("[vk] deviceProc lookups inside the device call (cumulative): %llu (%.2f per dispatch); pre-dispatch barriers recorded %llu, skipped %llu; compute pipelines created %llu (%llu under the GPU mutex)\n", static_cast<unsigned long long>(d.procLookups), d.profiledDispatches != 0 ? static_cast<double>(d.procLookups) / static_cast<double>(d.profiledDispatches) : 0.0, static_cast<unsigned long long>(d.preBarriersRecorded), static_cast<unsigned long long>(d.preBarriersSkipped), static_cast<unsigned long long>(computePipelinesCreated.load(std::memory_order_relaxed)), static_cast<unsigned long long>(computePipelinesCreatedLocked.load(std::memory_order_relaxed)));
        reportRecipes();
        reportDispatchMove();
    }
    timing.Mark("shader_resources");
    timer.phase(PhaseResources);
    static const bool verifySetLayouts = std::getenv("APS5_VERIFY_SET_LAYOUTS") != nullptr;
    if (verifySetLayouts && objects != nullptr) require(objects->resourcesLayout == resources->Layout(), "the resident compute pipeline's set layout differs from the dispatch's");
    if (objects == nullptr) {
        if (verifySetLayouts && context.descriptorCache != nullptr) {
            const auto described = Graphics::DescribeSetLayouts(context, shaders);
            require(described.layouts.main == resources->Layout() && !described.layouts.split, "the set layout described from the compute shader differs from the dispatch's");
        }
        const auto layouts = resources->SetLayouts();
        objects = computePipeline(context, shader, layouts.main, layouts.mainKey, pushStages, programAddress);
        timing.Mark("pipeline_create");
        timer.phase(PhasePipeline);
    }
    DispatchCompletion completion{context, shaders, pushStages, pushBytes, objects, resources, contentKey, cacheable, fromCache, revalidateMs, overlay, lookupsBefore, timer, timing, groupsText};
    return recordCompletedDispatch(shader, x, y, z, arguments, programAddress, recipeOut, threadGroup, htileClear, completion);
}

VulkanDevice::IndirectOutcome VulkanDevice::recordCompletedDispatch(const ShaderRecompiler::RecompileResult& shader, std::uint32_t x, std::uint32_t y, std::uint32_t z, std::uint64_t arguments, std::uint64_t programAddress, std::shared_ptr<const Recipe>* recipeOut, const std::array<std::uint32_t, 3>& threadGroup, std::optional<std::pair<std::uint64_t, std::size_t>> htileClear, DispatchCompletion& completion) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    const auto& context = completion.context;
    const auto& shaders = completion.shaders;
    const auto pushStages = completion.pushStages;
    const auto& pushBytes = completion.pushBytes;
    const auto& objects = completion.objects;
    const auto& resources = completion.resources;
    const auto& contentKey = completion.contentKey;
    const bool cacheable = completion.cacheable;
    const bool fromCache = completion.fromCache;
    const double revalidateMs = completion.revalidateMs;
    const auto& overlay = completion.overlay;
    const auto lookupsBefore = completion.lookupsBefore;
    auto& timer = completion.timer;
    auto& timing = completion.timing;
    auto* groupsText = completion.groupsText;
    auto& recorder = *state->recorder;
    IndirectOutcome outcome{0, 0};
    RecordedDispatch record{&context, &shaders[0], resources, objects, pushStages, &pushBytes, x, y, z, arguments, nullptr, programAddress, fromCache && TemplateDataRefresh() ? RecordedDispatch::DataRefresh::Words : RecordedDispatch::DataRefresh::None, 0, revalidateMs, &timer, htileClear};
    record.resourceKeyMatched = fromCache;
    record.indirect = arguments != 0;
    record.bindings = overlay;
    record.threadGroup = threadGroup;
    if (arguments != 0) decideIndirect(record, outcome, groupsText);
    const bool indirect = record.arguments != 0 || outcome.cpuReason != 0;
    recordDispatch(record);
    timing.Mark("command_record");
    timer.phase(PhaseRecord);
    APS5_LOG_OUT_DEBUG("Dispatch recorded groups=%s", groupsText);
    if (SyncEachDispatch() || (resources->HoldsLease() && Graphics::SyncLeaseWork())) {
        Graphics::Recorder::CountSync(3);
        const auto syncStart = std::chrono::steady_clock::now();
        recorder.Sync();
        timer.phase(PhaseSync);
        if (resources->HoldsLease()) Graphics::CountLeaseOutcome(true, 0, !resources->BdaReadOnly());
        if (profile) {
            struct Waits { std::uint64_t count = 0; double ms = 0; };
            static auto& byProgram = *new std::map<std::uint64_t, Waits>;
            static std::uint64_t syncs = 0;
            static double waitedMs = 0;
            static auto lastReport = std::chrono::steady_clock::now();
            const auto now = std::chrono::steady_clock::now();
            const auto ms = std::chrono::duration<double, std::milli>(now - syncStart).count();
            auto& waits = byProgram[programAddress != 0 ? programAddress : shader.PipelineVariantId()];
            ++waits.count;
            waits.ms += ms;
            ++syncs;
            waitedMs += ms;
            if (now - lastReport > std::chrono::seconds(10)) {
                lastReport = now;
                std::vector<std::pair<std::uint64_t, Waits>> hot(byProgram.begin(), byProgram.end());
                std::sort(hot.begin(), hot.end(), [](const auto& a, const auto& b) { return a.second.ms > b.second.ms; });
                AgcDriver::ProfilePrint_nid_no_patch("[address-sync] %llu address-based dispatch syncs waited %.1f s in total; by program (10 s):", static_cast<unsigned long long>(syncs), waitedMs / 1000);
                for (std::size_t i = 0; i < hot.size() && i < 8; ++i) AgcDriver::ProfilePrint_nid_no_patch(" 0x%llx x%llu %.0fms", static_cast<unsigned long long>(hot[i].first), static_cast<unsigned long long>(hot[i].second.count), hot[i].second.ms);
                AgcDriver::ProfilePrint_nid_no_patch("\n");
                byProgram.clear();
            }
        }
    } else if (resources->HoldsLease()) {
        Graphics::CountLeaseOutcome(false, recorder.Submissions() + 1, !resources->BdaReadOnly());
    }
    if (TraceDispatchIo()) std::fprintf(stderr, "[dispatch-io] %s:%s\n", groupsText, resources->Describe().c_str());
    WatchMemory(programAddress);
    if (recipeOut != nullptr && DispatchRecipes() && cacheable && (overlay == nullptr || (DispatchMove() && !Graphics::RuntimeSwitches::Set(Graphics::RuntimeSwitch::NoMovedRecipes))) && resources->Reusable() && !resources->NeedsCompletion() && objects != nullptr && !contentKey.empty()) {
        auto recipe = std::make_shared<Recipe>();
        recipe->device = state->device;
        recipe->templateRef = resources;
        recipe->key = contentKey;
        recipe->objects = objects;
        recipe->pushBytes = pushBytes;
        recipe->pushes = pushStages != 0;
        recipe->dataWordsHash = Graphics::ShaderResources::DataWordsHash(shaders[0]);
        if (!NoPresync() && CanWaitUnlocked()) {
            recipe->presyncSurfaces = resources->PresyncSurfaces();
            recipe->presyncProof = Graphics::HostImportsIdentity(context);
        }
        recipe->needsCompletion = resources->NeedsCompletion();
        recipe->holdsLease = resources->HoldsLease();
        recipe->movesBuffers = overlay != nullptr;
        *recipeOut = std::move(recipe);
    }
    timer.finish(lookupsBefore, groupsText, indirect);
    return outcome;
}

RecipeOutcome VulkanDevice::DispatchRecipe(const ShaderRecompiler::RecompileResult& shader, std::uint32_t x, std::uint32_t y, std::uint32_t z, std::uint64_t arguments, std::uint64_t programAddress, const std::shared_ptr<RecipeHit>& hit, IndirectOutcome& outcome, const std::shared_ptr<PreparedDispatch>& verify, bool refreshByWords, const std::array<std::uint32_t, 3>& threadGroup) {
    state->recorder->BoundKeptBytes();
    ShaderRecompiler::RuntimeAbi::RequireVersion(shader.runtimeAbiVersion);
    PerformanceTimer timing("Vulkan.DispatchRecipe");
    outcome = {0, 0};
    char groupsText[40];
    if (arguments != 0) std::snprintf(groupsText, sizeof(groupsText), "indirect");
    else std::snprintf(groupsText, sizeof(groupsText), "%ux%ux%u", x, y, z);
    const auto& recipe = *hit->recipe;
    auto& counters = Recipes().kinds[hit->indirect ? 1 : 0];
    auto& d = Dispatches();
    const std::array<Graphics::CompiledShader, 1> shaders{{{ShaderRecompiler::ShaderStage::Compute, &shader, 0}}};
    const auto context = graphicsContext();
    if (recipe.needsCompletion || recipe.holdsLease || !hit->resources->Reusable()) throw std::runtime_error("Vulkan dispatch: recipe over a non-reusable template");
    if (refreshByWords && !TemplateDataRefresh()) return RecipeOutcome::Rebuild;
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    DispatchTimer timer(profile, arguments != 0, shader.spirv.size(), programAddress);
    DispatchTimer::countDispatch(profile);
    const auto lookupsBefore = Graphics::DeviceProcLookups();
    if (recipe.device != state->device) {
        counters.rebuildDevice.fetch_add(1, std::memory_order_relaxed);
        return RecipeOutcome::Rebuild;
    }
    if (hit->presyncSerial != 0) {
        timer.restart();
        ReapRecorded(hit->presyncSerial);
        timer.phase(PhaseReap);
    }
    if (verify != nullptr) {
        if (verify->cached.get() != hit->resources.get()) {
            counters.verifyReplaced.fetch_add(1, std::memory_order_relaxed);
            hit->resources->KeepStorageImageBytes(*state->recorder);
            state->recorder->Keep(std::move(hit->resources));
            return RecipeOutcome::Rebuild;
        }
        std::shared_ptr<ComputePipelineObjects> mapped;
        const auto pipelineKey = ComputePipelineKey::Of(shader, recipe.pushes);
        {
            std::lock_guard pipelines(state->computePipelinesMutex);
            if (const auto found = state->computePipelines.find(pipelineKey); found != state->computePipelines.end()) mapped = found->second;
        }
        const bool byHash = TemplateDataRefresh() && hit->resources->DataWordsHash() != (refreshByWords ? Graphics::ShaderResources::DataWordsHash(shaders[0]) : recipe.dataWordsHash);
        const bool byWords = TemplateDataRefresh() && hit->resources->DataWordsDiffer(shaders[0]);
        const char* disagreement = mapped != hit->objects ? "the pipeline objects" : byHash != byWords ? "the RefreshData decision" : nullptr;
        if (disagreement != nullptr) {
            std::fprintf(stderr, "[recipe] APS5_VERIFY_RECIPE: %s of the recipe disagrees with the ordinary path (program 0x%llx)\n", disagreement, static_cast<unsigned long long>(programAddress));
            std::fflush(stderr);
            std::abort();
        }
        counters.verified.fetch_add(1, std::memory_order_relaxed);
    }
    const auto waitedBefore = profile ? Graphics::Recorder::ThreadWaitedMs() : 0.0;
    const auto proofStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    Graphics::ShaderResources::ProofReport report;
    const bool proved = hit->resources->ProveCurrent(shaders[0], &report);
    if (profile) {
        counters.proofNs.fetch_add(static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - proofStart).count()), std::memory_order_relaxed);
        timer.add(PhaseResourcesHookWaits, Graphics::Recorder::ThreadWaitedMs() - waitedBefore);
    }
    timer.phase(PhaseProof);
    if (!proved) {
        state->resourceCache.Remove(recipe.key, hit->resources.get());
        ++d.cacheInvalidated;
        hit->resources->KeepStorageImageBytes(*state->recorder);
        state->recorder->Keep(std::move(hit->resources));
        counters.rebuilds[static_cast<std::size_t>(report.failure)].fetch_add(1, std::memory_order_relaxed);
        return RecipeOutcome::Rebuild;
    }
    std::shared_ptr<Graphics::ShaderResources::DrawBindings> movedBindings;
    if (recipe.movesBuffers) {
        if (!DispatchMove() || Graphics::RuntimeSwitches::Set(Graphics::RuntimeSwitch::NoMovedRecipes)) return RecipeOutcome::Rebuild;
        FlushBufferDepthPlanes(shader);
        Graphics::ShaderResources::MoveProof moveProof;
        auto moved = hit->resources->MovedDispatchBuffers(shaders[0], state->recorder.get(), DispatchMoveBytes(), moveProof);
        if (moved.has_value() && threadGroup != std::array<std::uint32_t, 3>{}) {
            const auto data = hit->resources->shaderDataAllocation(shaders[0]);
            if (data.has_value() && std::ranges::any_of(*moved, [&](const Graphics::ShaderResources::MovedBuffer& entry) { return entry.allocation == *data; })) moved.reset();
        }
        auto& moves = DispatchMoves();
        moves.recipeChecked.fetch_add(1, std::memory_order_relaxed);
        if (!moved.has_value()) {
            moves.recipeRefused.fetch_add(1, std::memory_order_relaxed);
            return RecipeOutcome::Rebuild;
        }
        if (!moved->empty()) {
            movedBindings = hit->resources->PrepareDrawBindings(*state->recorder, *moved, true);
            if (movedBindings == nullptr || movedBindings->allocation.set == VK_NULL_HANDLE) {
                moves.recipeRefused.fetch_add(1, std::memory_order_relaxed);
                return RecipeOutcome::Rebuild;
            }
            moves.recipeMoved.fetch_add(1, std::memory_order_relaxed);
            moves.recipeBuffers.fetch_add(moveProof.buffers, std::memory_order_relaxed);
            moves.recipeInPlace.fetch_add(moveProof.inPlace, std::memory_order_relaxed);
            moves.recipeBytes.fetch_add(moveProof.bytes, std::memory_order_relaxed);
        }
    }
    counters.proofPaths[static_cast<std::size_t>(report.path)].fetch_add(1, std::memory_order_relaxed);
    ++d.cacheHits;
    state->resourceCache.Touch(recipe.key);
    const auto dataRefresh = !TemplateDataRefresh() ? RecordedDispatch::DataRefresh::None : refreshByWords ? RecordedDispatch::DataRefresh::Words : RecordedDispatch::DataRefresh::Hash;
    if (dataRefresh == RecordedDispatch::DataRefresh::Words) counters.refreshByWords.fetch_add(1, std::memory_order_relaxed);
    RecordedDispatch record{&context, &shaders[0], hit->resources, hit->objects, recipe.pushes ? VkShaderStageFlags{VK_SHADER_STAGE_COMPUTE_BIT} : VkShaderStageFlags{0}, &recipe.pushBytes, x, y, z, arguments, nullptr, programAddress, dataRefresh, recipe.dataWordsHash, 0, &timer};
    record.resourceKeyMatched = verify != nullptr || recipe.movesBuffers;
    record.bindings = movedBindings;
    record.indirect = arguments != 0;
    record.threadGroup = threadGroup;
    if (arguments != 0) decideIndirect(record, outcome, groupsText);
    const bool indirect = record.arguments != 0 || outcome.cpuReason != 0;
    const auto recordStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    recordDispatch(record);
    if (profile) counters.recordNs.fetch_add(static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - recordStart).count()), std::memory_order_relaxed);
    timing.Mark("command_record");
    timer.phase(PhaseRecord);
    counters.hits.fetch_add(1, std::memory_order_relaxed);
    if (record.dataRefresh != RecordedDispatch::DataRefresh::None) (record.refreshed ? counters.dataRefreshed : counters.dataSkipped).fetch_add(1, std::memory_order_relaxed);
    APS5_LOG_OUT_DEBUG("Dispatch recorded from recipe groups=%s", groupsText);
    if (SyncEachDispatch()) {
        Graphics::Recorder::CountSync(3);
        state->recorder->Sync();
        timer.phase(PhaseSync);
    }
    if (TraceDispatchIo()) std::fprintf(stderr, "[dispatch-io] %s:%s\n", groupsText, hit->resources->Describe().c_str());
    WatchMemory(programAddress);
    timer.finish(lookupsBefore, groupsText, indirect);
    if (profile) {
        reportRecipes();
        reportDispatchMove();
    }
    return RecipeOutcome::Recorded;
}

}
