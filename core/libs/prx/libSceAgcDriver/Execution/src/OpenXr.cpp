#include "prx/libSceAgcDriver/Execution/include/OpenXr.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/HmdOutput.hpp"
#include "prx/libSceAgcDriver/Graphics/include/HeadsetQueue.hpp"

#include "prx/libc/include/HostThread.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "prx/libc/include/general/LogMacros.hpp"

#define XR_USE_GRAPHICS_API_VULKAN
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include <SDL_error.h>
#include <SDL_loadso.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <thread>

namespace AgcDriver::OpenXr {
namespace {

#define APS5_XR_FUNCTIONS(X) \
    X(xrDestroyInstance) X(xrResultToString) \
    X(xrGetInstanceProperties) X(xrGetSystem) X(xrGetSystemProperties) X(xrEnumerateViewConfigurationViews) \
    X(xrGetVulkanGraphicsRequirementsKHR) X(xrGetVulkanInstanceExtensionsKHR) X(xrGetVulkanDeviceExtensionsKHR) \
    X(xrGetVulkanGraphicsDeviceKHR) X(xrCreateSession) X(xrDestroySession) X(xrCreateReferenceSpace) X(xrDestroySpace) \
    X(xrEnumerateSwapchainFormats) X(xrCreateSwapchain) X(xrDestroySwapchain) X(xrEnumerateSwapchainImages) \
    X(xrAcquireSwapchainImage) X(xrWaitSwapchainImage) X(xrReleaseSwapchainImage) X(xrPollEvent) X(xrBeginSession) \
    X(xrEndSession) X(xrWaitFrame) X(xrBeginFrame) X(xrEndFrame) X(xrLocateViews) X(xrRequestExitSession) \
    X(xrStringToPath) X(xrCreateActionSet) X(xrDestroyActionSet) X(xrCreateAction) X(xrSuggestInteractionProfileBindings) \
    X(xrAttachSessionActionSets) X(xrSyncActions) X(xrGetActionStateBoolean) X(xrGetActionStateFloat) \
    X(xrGetActionStateVector2f) X(xrCreateActionSpace) X(xrLocateSpace) X(xrApplyHapticFeedback)

constexpr XrViewConfigurationType kViewConfiguration = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
constexpr std::uint32_t kEyes = 2;

struct Eye {
    XrSwapchain swapchain = XR_NULL_HANDLE;
    std::vector<VkImage> images;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

struct Runtime {
    void* library = nullptr;
    PFN_xrGetInstanceProcAddr getInstanceProcAddr = nullptr;
#define X(name) PFN_##name name = nullptr;
    APS5_XR_FUNCTIONS(X)
#undef X
    XrInstance instance = XR_NULL_HANDLE;
    XrSystemId system = XR_NULL_SYSTEM_ID;
    std::uint32_t minimumVulkan = 0;
    std::vector<std::string> instanceExtensions;
    std::vector<std::string> deviceExtensions;

    XrSession session = XR_NULL_HANDLE;
    XrSpace localSpace = XR_NULL_HANDLE;
    XrSpace space = XR_NULL_HANDLE;
    XrSpace viewSpace = XR_NULL_HANDLE;
    std::array<Eye, kEyes> eyes;
    std::optional<Hmd::ShownFrame> shown;
    XrActionSet actionSet = XR_NULL_HANDLE;
    std::array<XrPath, 2> hands{};
    XrAction gripPose = XR_NULL_HANDLE;
    XrAction aimPose = XR_NULL_HANDLE;
    XrAction trigger = XR_NULL_HANDLE;
    XrAction squeeze = XR_NULL_HANDLE;
    XrAction stick = XR_NULL_HANDLE;
    XrAction stickClick = XR_NULL_HANDLE;
    XrAction primary = XR_NULL_HANDLE;
    XrAction secondary = XR_NULL_HANDLE;
    XrAction menu = XR_NULL_HANDLE;
    XrAction bumper = XR_NULL_HANDLE;
    XrAction faceUp = XR_NULL_HANDLE;
    XrAction faceDown = XR_NULL_HANDLE;
    bool frameControllers = false;
    XrAction haptic = XR_NULL_HANDLE;
    bool eyeGaze = false;
    XrAction gaze = XR_NULL_HANDLE;
    XrSpace gazeSpace = XR_NULL_HANDLE;
    std::array<XrSpace, 2> gripSpaces{};
    std::array<XrSpace, 2> aimSpaces{};
    std::int64_t swapchainFormat = 0;
    std::jthread loop;
    std::atomic<bool> ended{false};

    PFN_vkGetDeviceProcAddr deviceProc = nullptr;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    PFN_vkResetCommandBuffer resetCommands = nullptr;
    PFN_vkBeginCommandBuffer beginCommands = nullptr;
    PFN_vkEndCommandBuffer endCommands = nullptr;
    PFN_vkCmdPipelineBarrier barrier = nullptr;
    PFN_vkCmdClearColorImage clearImage = nullptr;
    PFN_vkQueueSubmit queueSubmit = nullptr;
    PFN_vkQueueWaitIdle queueWaitIdle = nullptr;
};

Runtime* runtime = nullptr;
std::mutex runtimeMutex;
bool prepareAttempted = false;
std::atomic<bool> sessionActive{false};

const char* Name(XrResult result) {
    static thread_local char text[XR_MAX_RESULT_STRING_SIZE];
    if (runtime != nullptr && runtime->xrResultToString != nullptr && runtime->instance != XR_NULL_HANDLE) {
        runtime->xrResultToString(runtime->instance, result, text);
    } else {
        std::snprintf(text, sizeof(text), "XrResult %d", static_cast<int>(result));
    }
    return text;
}

bool Check(XrResult result, const char* what) {
    if (XR_SUCCEEDED(result)) return true;
    APS5_LOG_OUT("[openxr] %s failed: %s", what, Name(result));
    return false;
}

std::vector<std::string> Split(const std::string& text) {
    std::vector<std::string> out;
    std::istringstream stream(text);
    for (std::string item; stream >> item;) out.push_back(item);
    return out;
}

bool LoadLoader(Runtime& rt) {
    const char* names[] = {"libopenxr_loader.so.1", "libopenxr_loader.so", "openxr_loader.dll", "libopenxr_loader.dylib"};
    for (const char* name : names) {
        rt.library = SDL_LoadObject(name);
        if (rt.library != nullptr) break;
    }
    if (rt.library == nullptr) {
        APS5_LOG_OUT("[openxr] OpenXR loader not found: %s", SDL_GetError());
        return false;
    }
    rt.getInstanceProcAddr = reinterpret_cast<PFN_xrGetInstanceProcAddr>(SDL_LoadFunction(rt.library, "xrGetInstanceProcAddr"));
    if (rt.getInstanceProcAddr == nullptr) {
        APS5_LOG_OUT("[openxr] xrGetInstanceProcAddr missing in the OpenXR loader", 0);
        return false;
    }
    return true;
}

template <class Function>
bool Resolve(Runtime& rt, XrInstance instance, const char* name, Function& out) {
    PFN_xrVoidFunction raw = nullptr;
    if (XR_FAILED(rt.getInstanceProcAddr(instance, name, &raw)) || raw == nullptr) return false;
    out = reinterpret_cast<Function>(raw);
    return true;
}

bool ResolveAll(Runtime& rt) {
    bool ok = true;
#define X(name) ok &= Resolve(rt, rt.instance, #name, rt.name);
    APS5_XR_FUNCTIONS(X)
#undef X
    return ok;
}

void StopSession(Runtime& rt) {
    if (rt.loop.joinable()) {
        if (!rt.ended && XR_SUCCEEDED(rt.xrRequestExitSession(rt.session))) {
            for (int waited = 0; waited < 300 && !rt.ended; ++waited) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        rt.loop.request_stop();
        rt.loop.join();
    }
    for (auto& eye : rt.eyes) {
        if (eye.swapchain != XR_NULL_HANDLE) rt.xrDestroySwapchain(eye.swapchain);
        eye = Eye{};
    }
    for (auto* spaces : {&rt.gripSpaces, &rt.aimSpaces}) {
        for (auto& space : *spaces) {
            if (space != XR_NULL_HANDLE) rt.xrDestroySpace(space);
            space = XR_NULL_HANDLE;
        }
    }
    if (rt.gazeSpace != XR_NULL_HANDLE) rt.xrDestroySpace(rt.gazeSpace);
    rt.gazeSpace = XR_NULL_HANDLE;
    if (rt.viewSpace != XR_NULL_HANDLE) rt.xrDestroySpace(rt.viewSpace);
    if (rt.space != XR_NULL_HANDLE && rt.space != rt.localSpace) rt.xrDestroySpace(rt.space);
    if (rt.localSpace != XR_NULL_HANDLE) rt.xrDestroySpace(rt.localSpace);
    rt.viewSpace = XR_NULL_HANDLE;
    rt.space = XR_NULL_HANDLE;
    rt.localSpace = XR_NULL_HANDLE;
    if (rt.session != XR_NULL_HANDLE) rt.xrDestroySession(rt.session);
    rt.session = XR_NULL_HANDLE;
    if (rt.actionSet != XR_NULL_HANDLE) rt.xrDestroyActionSet(rt.actionSet);
    rt.actionSet = XR_NULL_HANDLE;
    if (rt.pool != VK_NULL_HANDLE) reinterpret_cast<PFN_vkDestroyCommandPool>(rt.deviceProc(rt.device, "vkDestroyCommandPool"))(rt.device, rt.pool, nullptr);
    rt.pool = VK_NULL_HANDLE;
    rt.commands = VK_NULL_HANDLE;
    rt.queue = VK_NULL_HANDLE;
    rt.device = VK_NULL_HANDLE;
}

struct RuntimeDeleter {
    void operator()(Runtime* rt) const {
        StopSession(*rt);
        if (rt->instance != XR_NULL_HANDLE && rt->xrDestroyInstance != nullptr) rt->xrDestroyInstance(rt->instance);
        if (rt->library != nullptr) SDL_UnloadObject(rt->library);
        delete rt;
    }
};

void ReleaseRuntime() {
    if (runtime != nullptr) RuntimeDeleter{}(runtime);
    runtime = nullptr;
}

bool CreateBlackResources(Runtime& rt, const SessionVulkan& vk) {
    const auto getDevice = reinterpret_cast<PFN_vkGetDeviceProcAddr>(vk.instanceProc(vk.instance, "vkGetDeviceProcAddr"));
    if (getDevice == nullptr) return false;
    rt.deviceProc = getDevice;
    rt.device = vk.device;
#define LOAD(field, name) rt.field = reinterpret_cast<PFN_##name>(getDevice(vk.device, #name)); if (rt.field == nullptr) return false;
    LOAD(resetCommands, vkResetCommandBuffer)
    LOAD(beginCommands, vkBeginCommandBuffer)
    LOAD(endCommands, vkEndCommandBuffer)
    LOAD(barrier, vkCmdPipelineBarrier)
    LOAD(clearImage, vkCmdClearColorImage)
    LOAD(queueSubmit, vkQueueSubmit)
    LOAD(queueWaitIdle, vkQueueWaitIdle)
#undef LOAD
    const auto getQueue = reinterpret_cast<PFN_vkGetDeviceQueue>(getDevice(vk.device, "vkGetDeviceQueue"));
    const auto createPool = reinterpret_cast<PFN_vkCreateCommandPool>(getDevice(vk.device, "vkCreateCommandPool"));
    const auto allocate = reinterpret_cast<PFN_vkAllocateCommandBuffers>(getDevice(vk.device, "vkAllocateCommandBuffers"));
    if (getQueue == nullptr || createPool == nullptr || allocate == nullptr) return false;
    getQueue(vk.device, vk.queueFamily, vk.queueIndex, &rt.queue);
    VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = vk.queueFamily;
    if (createPool(vk.device, &poolInfo, nullptr, &rt.pool) != VK_SUCCESS) return false;
    VkCommandBufferAllocateInfo allocateInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocateInfo.commandPool = rt.pool;
    allocateInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocateInfo.commandBufferCount = 1;
    return allocate(vk.device, &allocateInfo, &rt.commands) == VK_SUCCESS;
}

bool ClearBlack(Runtime& rt, VkImage image) {
    if (rt.resetCommands(rt.commands, 0) != VK_SUCCESS) return false;
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (rt.beginCommands(rt.commands, &begin) != VK_SUCCESS) return false;
    VkImageMemoryBarrier toClear{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toClear.srcAccessMask = 0;
    toClear.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toClear.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    toClear.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toClear.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toClear.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toClear.image = image;
    toClear.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    rt.barrier(rt.commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toClear);
    const VkClearColorValue black{};
    const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    rt.clearImage(rt.commands, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &range);
    VkImageMemoryBarrier toAttachment = toClear;
    toAttachment.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toAttachment.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    toAttachment.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toAttachment.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    rt.barrier(rt.commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, nullptr, 0, nullptr, 1, &toAttachment);
    if (rt.endCommands(rt.commands) != VK_SUCCESS) return false;
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &rt.commands;
    std::lock_guard queueLock(Graphics::HeadsetQueueMutex());
    if (rt.queueSubmit(rt.queue, 1, &submit, VK_NULL_HANDLE) != VK_SUCCESS) return false;
    return rt.queueWaitIdle(rt.queue) == VK_SUCCESS;
}

bool CreateSwapchains(Runtime& rt) {
    std::uint32_t formatCount = 0;
    if (!Check(rt.xrEnumerateSwapchainFormats(rt.session, 0, &formatCount, nullptr), "xrEnumerateSwapchainFormats")) return false;
    std::vector<std::int64_t> formats(formatCount);
    if (!Check(rt.xrEnumerateSwapchainFormats(rt.session, formatCount, &formatCount, formats.data()), "xrEnumerateSwapchainFormats")) return false;
    const std::array<std::int64_t, 4> preferred{VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_B8G8R8A8_UNORM};
    rt.swapchainFormat = formats.empty() ? 0 : formats.front();
    for (const auto format : preferred) {
        if (std::find(formats.begin(), formats.end(), format) != formats.end()) {
            rt.swapchainFormat = format;
            break;
        }
    }
    std::uint32_t viewCount = 0;
    if (!Check(rt.xrEnumerateViewConfigurationViews(rt.instance, rt.system, kViewConfiguration, 0, &viewCount, nullptr), "xrEnumerateViewConfigurationViews")) return false;
    std::vector<XrViewConfigurationView> views(viewCount, XrViewConfigurationView{XR_TYPE_VIEW_CONFIGURATION_VIEW});
    if (!Check(rt.xrEnumerateViewConfigurationViews(rt.instance, rt.system, kViewConfiguration, viewCount, &viewCount, views.data()), "xrEnumerateViewConfigurationViews")) return false;
    if (viewCount != kEyes) {
        APS5_LOG_OUT("[openxr] unexpected view count %u", viewCount);
        return false;
    }
    for (std::uint32_t eye = 0; eye < kEyes; ++eye) {
        XrSwapchainCreateInfo info{XR_TYPE_SWAPCHAIN_CREATE_INFO};
        info.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
        info.format = rt.swapchainFormat;
        info.sampleCount = 1;
        info.width = views[eye].recommendedImageRectWidth;
        info.height = views[eye].recommendedImageRectHeight;
        info.faceCount = 1;
        info.arraySize = 1;
        info.mipCount = 1;
        Eye& target = rt.eyes[eye];
        if (!Check(rt.xrCreateSwapchain(rt.session, &info, &target.swapchain), "xrCreateSwapchain")) return false;
        target.width = info.width;
        target.height = info.height;
        std::uint32_t imageCount = 0;
        if (!Check(rt.xrEnumerateSwapchainImages(target.swapchain, 0, &imageCount, nullptr), "xrEnumerateSwapchainImages")) return false;
        std::vector<XrSwapchainImageVulkanKHR> images(imageCount, XrSwapchainImageVulkanKHR{XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR});
        if (!Check(rt.xrEnumerateSwapchainImages(target.swapchain, imageCount, &imageCount, reinterpret_cast<XrSwapchainImageBaseHeader*>(images.data())), "xrEnumerateSwapchainImages")) return false;
        for (const auto& image : images) target.images.push_back(image.image);
        APS5_LOG_OUT("[openxr] eye %u swapchain %ux%u images=%u format=%lld", eye, info.width, info.height, imageCount, static_cast<long long>(rt.swapchainFormat));
    }
    return true;
}

bool EndFrame(Runtime& rt, const XrFrameState& frame, const XrCompositionLayerProjection* layer) {
    const XrCompositionLayerBaseHeader* layers[] = {reinterpret_cast<const XrCompositionLayerBaseHeader*>(layer)};
    XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
    end.displayTime = frame.predictedDisplayTime;
    end.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    end.layerCount = layer != nullptr ? 1u : 0u;
    end.layers = layer != nullptr ? layers : nullptr;
    std::lock_guard queueLock(Graphics::HeadsetQueueMutex());
    return Check(rt.xrEndFrame(rt.session, &end), "xrEndFrame");
}

bool Acquire(Runtime& rt, Eye& target, std::uint32_t& index) {
    XrSwapchainImageAcquireInfo acquire{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    std::lock_guard queueLock(Graphics::HeadsetQueueMutex());
    return Check(rt.xrAcquireSwapchainImage(target.swapchain, &acquire, &index), "xrAcquireSwapchainImage");
}

bool Release(Runtime& rt, Eye& target) {
    XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    std::lock_guard queueLock(Graphics::HeadsetQueueMutex());
    return Check(rt.xrReleaseSwapchainImage(target.swapchain, &release), "xrReleaseSwapchainImage");
}

constexpr XrViewStateFlags ValidViews = XR_VIEW_STATE_ORIENTATION_VALID_BIT | XR_VIEW_STATE_POSITION_VALID_BIT;

bool LocateHead(Runtime& rt, XrTime time, std::array<XrView, kEyes>& views, bool& valid) {
    XrViewLocateInfo locate{XR_TYPE_VIEW_LOCATE_INFO};
    locate.viewConfigurationType = kViewConfiguration;
    locate.displayTime = time;
    locate.space = rt.space;
    XrViewState viewState{XR_TYPE_VIEW_STATE};
    std::uint32_t located = 0;
    if (!Check(rt.xrLocateViews(rt.session, &locate, &viewState, kEyes, &located, views.data()), "xrLocateViews") || located != kEyes) return false;
    valid = (viewState.viewStateFlags & ValidViews) == ValidViews;
    if (!valid) {
        Hmd::SetHeadPoses(nullptr);
        return true;
    }
    Hmd::HeadPoses poses{};
    for (std::uint32_t eye = 0; eye < kEyes; ++eye) {
        const auto& pose = views[eye].pose;
        poses.eyes[eye] = {{pose.position.x, pose.position.y, pose.position.z}, {pose.orientation.x, pose.orientation.y, pose.orientation.z, pose.orientation.w}};
    }
    XrSpaceLocation head{XR_TYPE_SPACE_LOCATION};
    constexpr XrSpaceLocationFlags validHead = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    if (XR_FAILED(rt.xrLocateSpace(rt.viewSpace, rt.space, time, &head)) || (head.locationFlags & validHead) != validHead) {
        Hmd::SetHeadPoses(nullptr);
        return true;
    }
    poses.head = {{head.pose.position.x, head.pose.position.y, head.pose.position.z}, {head.pose.orientation.x, head.pose.orientation.y, head.pose.orientation.z, head.pose.orientation.w}};
    Hmd::SetHeadPoses(&poses);
    return true;
}

bool CopyEyes(Runtime& rt) {
    std::array<VkImage, kEyes> images{};
    for (std::uint32_t eye = 0; eye < kEyes; ++eye) {
        Eye& target = rt.eyes[eye];
        std::uint32_t index = 0;
        if (!Acquire(rt, target, index)) return false;
        XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
        wait.timeout = XR_INFINITE_DURATION;
        if (!Check(rt.xrWaitSwapchainImage(target.swapchain, &wait), "xrWaitSwapchainImage")) return false;
        images[eye] = target.images[index];
    }
    rt.shown.reset();
    try {
        const std::array<VkExtent2D, kEyes> extents{VkExtent2D{rt.eyes[0].width, rt.eyes[0].height}, VkExtent2D{rt.eyes[1].width, rt.eyes[1].height}};
        rt.shown = Hmd::Show([&](const DisplayBuffer& buffer) { return DriverDetail::Driver::Get().HmdBlit(buffer, images, extents, static_cast<VkFormat>(rt.swapchainFormat)); });
    } catch (const ProcessShutdown&) {
        return false;
    } catch (const std::exception& error) {
        static std::atomic<bool> reported{false};
        if (!reported.exchange(true)) APS5_LOG_OUT("[openxr] eye image copy failed: %s", error.what());
    }
    static bool reportedFirst = false;
    if (rt.shown && !reportedFirst) {
        reportedFirst = true;
        APS5_LOG_OUT("[openxr] first eye image copied into the headset", 0);
    }
    bool cleared = true;
    if (!rt.shown) {
        for (std::uint32_t eye = 0; eye < kEyes; ++eye) cleared = ClearBlack(rt, images[eye]) && cleared;
    }
    for (std::uint32_t eye = 0; eye < kEyes; ++eye) {
        Eye& target = rt.eyes[eye];
        if (!Release(rt, target) || !cleared) return false;
    }
    return true;
}

bool RenderFrame(Runtime& rt, const XrFrameState& frame, const std::array<XrView, kEyes>& views) {
    const auto current = Hmd::Current();
    const bool copied = rt.shown && current && rt.shown->serial == current->serial;
    if (!copied && !CopyEyes(rt)) return false;
    const bool drawn = rt.shown.has_value();
    std::array<XrCompositionLayerProjectionView, kEyes> projection{};
    for (std::uint32_t eye = 0; eye < kEyes; ++eye) {
        const Eye& target = rt.eyes[eye];
        projection[eye].type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
        projection[eye].pose = views[eye].pose;
        projection[eye].fov = views[eye].fov;
        if (drawn) {
            const float outside = std::atan(Hmd::TanOut), inside = std::atan(Hmd::TanIn);
            projection[eye].fov = {eye == 0 ? -outside : -inside, eye == 0 ? inside : outside, std::atan(Hmd::TanTop), -std::atan(Hmd::TanBottom)};
        }
        projection[eye].subImage.swapchain = target.swapchain;
        projection[eye].subImage.imageRect = {{0, 0}, {static_cast<std::int32_t>(target.width), static_cast<std::int32_t>(target.height)}};
        projection[eye].subImage.imageArrayIndex = 0;
    }
    XrCompositionLayerProjection layer{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    layer.space = rt.space;
    if (drawn) {
        std::array<XrView, kEyes> headViews{XrView{XR_TYPE_VIEW}, XrView{XR_TYPE_VIEW}};
        XrViewLocateInfo headLocate{XR_TYPE_VIEW_LOCATE_INFO};
        headLocate.viewConfigurationType = kViewConfiguration;
        headLocate.displayTime = frame.predictedDisplayTime;
        headLocate.space = rt.viewSpace;
        XrViewState headState{XR_TYPE_VIEW_STATE};
        std::uint32_t headLocated = 0;
        if (XR_SUCCEEDED(rt.xrLocateViews(rt.session, &headLocate, &headState, kEyes, &headLocated, headViews.data())) && headLocated == kEyes && (headState.viewStateFlags & ValidViews) == ValidViews) {
            layer.space = rt.shown->head ? rt.space : rt.viewSpace;
            for (std::uint32_t eye = 0; eye < kEyes; ++eye) {
                const auto& eyePose = headViews[eye].pose;
                projection[eye].pose = eyePose;
                if (!rt.shown->head) continue;
                const auto placed = Hmd::Combine(*rt.shown->head, {{eyePose.position.x, eyePose.position.y, eyePose.position.z}, {eyePose.orientation.x, eyePose.orientation.y, eyePose.orientation.z, eyePose.orientation.w}});
                projection[eye].pose = {{placed.orientation[0], placed.orientation[1], placed.orientation[2], placed.orientation[3]}, {placed.position[0], placed.position[1], placed.position[2]}};
            }
        }
    }
    layer.viewCount = kEyes;
    layer.views = projection.data();
    return EndFrame(rt, frame, &layer);
}

void SetSessionActive(bool active) {
    sessionActive = active;
    Hmd::SetSession(active);
}

XrPath Path(Runtime& rt, const char* text) {
    XrPath path = XR_NULL_PATH;
    rt.xrStringToPath(rt.instance, text, &path);
    return path;
}

bool CreateAction(Runtime& rt, XrAction& action, const char* name, const char* localized, XrActionType type) {
    XrActionCreateInfo info{XR_TYPE_ACTION_CREATE_INFO};
    std::snprintf(info.actionName, sizeof(info.actionName), "%s", name);
    std::snprintf(info.localizedActionName, sizeof(info.localizedActionName), "%s", localized);
    info.actionType = type;
    info.countSubactionPaths = static_cast<std::uint32_t>(rt.hands.size());
    info.subactionPaths = rt.hands.data();
    return Check(rt.xrCreateAction(rt.actionSet, &info, &action), "xrCreateAction");
}

bool CreateInput(Runtime& rt) {
    XrActionSetCreateInfo setInfo{XR_TYPE_ACTION_SET_CREATE_INFO};
    std::snprintf(setInfo.actionSetName, sizeof(setInfo.actionSetName), "vr_controllers");
    std::snprintf(setInfo.localizedActionSetName, sizeof(setInfo.localizedActionSetName), "VR controllers");
    if (!Check(rt.xrCreateActionSet(rt.instance, &setInfo, &rt.actionSet), "xrCreateActionSet")) return false;
    rt.hands = {Path(rt, "/user/hand/left"), Path(rt, "/user/hand/right")};
    if (!CreateAction(rt, rt.gripPose, "grip_pose", "Controller pose", XR_ACTION_TYPE_POSE_INPUT) || !CreateAction(rt, rt.aimPose, "aim_pose", "Pointer pose", XR_ACTION_TYPE_POSE_INPUT)
        || !CreateAction(rt, rt.trigger, "trigger", "Trigger (L2/R2)", XR_ACTION_TYPE_FLOAT_INPUT) || !CreateAction(rt, rt.squeeze, "grip", "Grip (L1/R1)", XR_ACTION_TYPE_FLOAT_INPUT)
        || !CreateAction(rt, rt.stick, "stick", "Stick", XR_ACTION_TYPE_VECTOR2F_INPUT) || !CreateAction(rt, rt.stickClick, "stick_click", "Stick click (L3/R3)", XR_ACTION_TYPE_BOOLEAN_INPUT)
        || !CreateAction(rt, rt.primary, "primary", "Square / Cross", XR_ACTION_TYPE_BOOLEAN_INPUT) || !CreateAction(rt, rt.secondary, "secondary", "Triangle / Circle", XR_ACTION_TYPE_BOOLEAN_INPUT)
        || !CreateAction(rt, rt.menu, "menu", "Create / Options", XR_ACTION_TYPE_BOOLEAN_INPUT) || !CreateAction(rt, rt.haptic, "haptic", "Vibration", XR_ACTION_TYPE_VIBRATION_OUTPUT)
        || !CreateAction(rt, rt.bumper, "bumper", "Upper trigger (L2/R2)", XR_ACTION_TYPE_BOOLEAN_INPUT) || !CreateAction(rt, rt.faceUp, "face_up", "Triangle", XR_ACTION_TYPE_BOOLEAN_INPUT)
        || !CreateAction(rt, rt.faceDown, "face_down", "Square", XR_ACTION_TYPE_BOOLEAN_INPUT)) {
        return false;
    }
    const auto suggest = [&](const char* profile, std::initializer_list<std::pair<XrAction, const char*>> bindings) {
        std::vector<XrActionSuggestedBinding> suggested;
        for (const auto& [action, path] : bindings) suggested.push_back({action, Path(rt, path)});
        XrInteractionProfileSuggestedBinding info{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
        info.interactionProfile = Path(rt, profile);
        info.countSuggestedBindings = static_cast<std::uint32_t>(suggested.size());
        info.suggestedBindings = suggested.data();
        return Check(rt.xrSuggestInteractionProfileBindings(rt.instance, &info), profile);
    };
    const bool touch = suggest("/interaction_profiles/oculus/touch_controller", {
        {rt.gripPose, "/user/hand/left/input/grip/pose"}, {rt.gripPose, "/user/hand/right/input/grip/pose"},
        {rt.aimPose, "/user/hand/left/input/aim/pose"}, {rt.aimPose, "/user/hand/right/input/aim/pose"},
        {rt.trigger, "/user/hand/left/input/trigger/value"}, {rt.trigger, "/user/hand/right/input/trigger/value"},
        {rt.squeeze, "/user/hand/left/input/squeeze/value"}, {rt.squeeze, "/user/hand/right/input/squeeze/value"},
        {rt.stick, "/user/hand/left/input/thumbstick"}, {rt.stick, "/user/hand/right/input/thumbstick"},
        {rt.stickClick, "/user/hand/left/input/thumbstick/click"}, {rt.stickClick, "/user/hand/right/input/thumbstick/click"},
        {rt.primary, "/user/hand/left/input/x/click"}, {rt.primary, "/user/hand/right/input/a/click"},
        {rt.secondary, "/user/hand/left/input/y/click"}, {rt.secondary, "/user/hand/right/input/b/click"},
        {rt.menu, "/user/hand/left/input/menu/click"},
        {rt.haptic, "/user/hand/left/output/haptic"}, {rt.haptic, "/user/hand/right/output/haptic"}});
    const bool index = suggest("/interaction_profiles/valve/index_controller", {
        {rt.gripPose, "/user/hand/left/input/grip/pose"}, {rt.gripPose, "/user/hand/right/input/grip/pose"},
        {rt.aimPose, "/user/hand/left/input/aim/pose"}, {rt.aimPose, "/user/hand/right/input/aim/pose"},
        {rt.trigger, "/user/hand/left/input/trigger/value"}, {rt.trigger, "/user/hand/right/input/trigger/value"},
        {rt.squeeze, "/user/hand/left/input/squeeze/value"}, {rt.squeeze, "/user/hand/right/input/squeeze/value"},
        {rt.stick, "/user/hand/left/input/thumbstick"}, {rt.stick, "/user/hand/right/input/thumbstick"},
        {rt.stickClick, "/user/hand/left/input/thumbstick/click"}, {rt.stickClick, "/user/hand/right/input/thumbstick/click"},
        {rt.primary, "/user/hand/left/input/a/click"}, {rt.primary, "/user/hand/right/input/a/click"},
        {rt.secondary, "/user/hand/left/input/b/click"}, {rt.secondary, "/user/hand/right/input/b/click"},
        {rt.haptic, "/user/hand/left/output/haptic"}, {rt.haptic, "/user/hand/right/output/haptic"}});
    const bool frame = rt.frameControllers && suggest("/interaction_profiles/valve/frame_controller", {
        {rt.gripPose, "/user/hand/left/input/grip/pose"}, {rt.gripPose, "/user/hand/right/input/grip/pose"},
        {rt.aimPose, "/user/hand/left/input/aim/pose"}, {rt.aimPose, "/user/hand/right/input/aim/pose"},
        {rt.trigger, "/user/hand/left/input/trigger/value"}, {rt.trigger, "/user/hand/right/input/trigger/value"},
        {rt.bumper, "/user/hand/left/input/bumper/click"}, {rt.bumper, "/user/hand/right/input/bumper/click"},
        {rt.squeeze, "/user/hand/left/input/squeeze/value"}, {rt.squeeze, "/user/hand/right/input/squeeze/value"},
        {rt.stick, "/user/hand/left/input/thumbstick"}, {rt.stick, "/user/hand/right/input/thumbstick"},
        {rt.stickClick, "/user/hand/left/input/thumbstick/click"}, {rt.stickClick, "/user/hand/right/input/thumbstick/click"},
        {rt.faceUp, "/user/hand/left/input/dpad_up/click"}, {rt.faceUp, "/user/hand/left/input/dpad_right/click"},
        {rt.faceDown, "/user/hand/left/input/dpad_down/click"}, {rt.faceDown, "/user/hand/left/input/dpad_left/click"},
        {rt.primary, "/user/hand/right/input/a/click"}, {rt.secondary, "/user/hand/right/input/b/click"},
        {rt.faceDown, "/user/hand/right/input/x/click"}, {rt.faceUp, "/user/hand/right/input/y/click"},
        {rt.menu, "/user/hand/right/input/menu/click"},
        {rt.haptic, "/user/hand/left/output/haptic"}, {rt.haptic, "/user/hand/right/output/haptic"}});
    if (!touch && !index && !frame) return false;
    if (rt.eyeGaze) {
        XrActionCreateInfo info{XR_TYPE_ACTION_CREATE_INFO};
        std::snprintf(info.actionName, sizeof(info.actionName), "eye_gaze");
        std::snprintf(info.localizedActionName, sizeof(info.localizedActionName), "Eye gaze");
        info.actionType = XR_ACTION_TYPE_POSE_INPUT;
        if (Check(rt.xrCreateAction(rt.actionSet, &info, &rt.gaze), "xrCreateAction eye gaze")) {
            const XrActionSuggestedBinding gazeBinding{rt.gaze, Path(rt, "/user/eyes_ext/input/gaze_ext/pose")};
            XrInteractionProfileSuggestedBinding suggested{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
            suggested.interactionProfile = Path(rt, "/interaction_profiles/ext/eye_gaze_interaction");
            suggested.countSuggestedBindings = 1;
            suggested.suggestedBindings = &gazeBinding;
            XrActionSpaceCreateInfo spaceInfo{XR_TYPE_ACTION_SPACE_CREATE_INFO};
            spaceInfo.action = rt.gaze;
            spaceInfo.poseInActionSpace.orientation.w = 1.0f;
            if (!Check(rt.xrSuggestInteractionProfileBindings(rt.instance, &suggested), "eye gaze bindings") || !Check(rt.xrCreateActionSpace(rt.session, &spaceInfo, &rt.gazeSpace), "xrCreateActionSpace eye gaze")) rt.gazeSpace = XR_NULL_HANDLE;
        }
    }
    for (std::size_t hand = 0; hand < rt.hands.size(); ++hand) {
        XrActionSpaceCreateInfo spaceInfo{XR_TYPE_ACTION_SPACE_CREATE_INFO};
        spaceInfo.subactionPath = rt.hands[hand];
        spaceInfo.poseInActionSpace.orientation.w = 1.0f;
        spaceInfo.action = rt.gripPose;
        if (!Check(rt.xrCreateActionSpace(rt.session, &spaceInfo, &rt.gripSpaces[hand]), "xrCreateActionSpace grip")) return false;
        spaceInfo.action = rt.aimPose;
        if (!Check(rt.xrCreateActionSpace(rt.session, &spaceInfo, &rt.aimSpaces[hand]), "xrCreateActionSpace aim")) return false;
    }
    XrSessionActionSetsAttachInfo attach{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
    attach.countActionSets = 1;
    attach.actionSets = &rt.actionSet;
    return Check(rt.xrAttachSessionActionSets(rt.session, &attach), "xrAttachSessionActionSets");
}

void StorePose(const XrPosef& pose, float* out) {
    out[0] = pose.position.x;
    out[1] = pose.position.y;
    out[2] = pose.position.z;
    out[3] = pose.orientation.x;
    out[4] = pose.orientation.y;
    out[5] = pose.orientation.z;
    out[6] = pose.orientation.w;
}

void ReadInput(Runtime& rt, XrTime time) {
    if (rt.actionSet == XR_NULL_HANDLE) return;
    const XrActiveActionSet active{rt.actionSet, XR_NULL_PATH};
    XrActionsSyncInfo sync{XR_TYPE_ACTIONS_SYNC_INFO};
    sync.countActiveActionSets = 1;
    sync.activeActionSets = &active;
    if (rt.xrSyncActions(rt.session, &sync) != XR_SUCCESS) {
        Hmd::ReleaseControllers();
        return;
    }
    const bool headTracked = Hmd::HeadTracked();
    const XrSpace base = headTracked ? rt.space : rt.viewSpace;
    for (std::uint32_t hand = 0; hand < rt.hands.size(); ++hand) {
        XrActionStateGetInfo get{XR_TYPE_ACTION_STATE_GET_INFO};
        get.subactionPath = rt.hands[hand];
        const auto pressed = [&](XrAction action) {
            get.action = action;
            XrActionStateBoolean state{XR_TYPE_ACTION_STATE_BOOLEAN};
            return XR_SUCCEEDED(rt.xrGetActionStateBoolean(rt.session, &get, &state)) && state.isActive && state.currentState;
        };
        const auto value = [&](XrAction action) {
            get.action = action;
            XrActionStateFloat state{XR_TYPE_ACTION_STATE_FLOAT};
            return XR_SUCCEEDED(rt.xrGetActionStateFloat(rt.session, &get, &state)) && state.isActive ? state.currentState : 0.0f;
        };
        AgcDriverHmdController controller{};
        controller.buttons = (pressed(rt.primary) ? Hmd::ControllerPrimary : 0u) | (pressed(rt.secondary) ? Hmd::ControllerSecondary : 0u)
            | (pressed(rt.stickClick) ? Hmd::ControllerStickClick : 0u) | (pressed(rt.menu) ? Hmd::ControllerMenu : 0u)
            | (pressed(rt.faceUp) ? Hmd::ControllerFaceUp : 0u) | (pressed(rt.faceDown) ? Hmd::ControllerFaceDown : 0u);
        controller.trigger = pressed(rt.bumper) ? 1.0f : value(rt.trigger);
        controller.squeeze = value(rt.squeeze);
        get.action = rt.stick;
        XrActionStateVector2f stick{XR_TYPE_ACTION_STATE_VECTOR2F};
        if (XR_SUCCEEDED(rt.xrGetActionStateVector2f(rt.session, &get, &stick)) && stick.isActive) {
            controller.stick[0] = stick.currentState.x;
            controller.stick[1] = stick.currentState.y;
        }
        XrSpaceLocation grip{XR_TYPE_SPACE_LOCATION};
        XrSpaceLocation aim{XR_TYPE_SPACE_LOCATION};
        constexpr XrSpaceLocationFlags valid = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
        if (XR_SUCCEEDED(rt.xrLocateSpace(rt.gripSpaces[hand], base, time, &grip)) && (grip.locationFlags & valid) == valid
            && XR_SUCCEEDED(rt.xrLocateSpace(rt.aimSpaces[hand], base, time, &aim)) && (aim.locationFlags & valid) == valid) {
            controller.tracked = 1;
            StorePose(grip.pose, controller.grip);
            StorePose(aim.pose, controller.aim);
        }
        Hmd::SetController(hand, controller, headTracked);
        if (const float amplitude = Hmd::TakeHaptic(hand); amplitude >= 0.0f) {
            XrHapticVibration vibration{XR_TYPE_HAPTIC_VIBRATION};
            vibration.amplitude = amplitude;
            vibration.duration = amplitude > 0.0f ? 100'000'000 : XR_MIN_HAPTIC_DURATION;
            vibration.frequency = XR_FREQUENCY_UNSPECIFIED;
            XrHapticActionInfo info{XR_TYPE_HAPTIC_ACTION_INFO};
            info.action = rt.haptic;
            info.subactionPath = rt.hands[hand];
            rt.xrApplyHapticFeedback(rt.session, &info, reinterpret_cast<const XrHapticBaseHeader*>(&vibration));
        }
    }
}

bool Recenter(Runtime& rt, XrTime time) {
    XrSpaceLocation head{XR_TYPE_SPACE_LOCATION};
    constexpr XrSpaceLocationFlags valid = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    if (XR_FAILED(rt.xrLocateSpace(rt.viewSpace, rt.localSpace, time, &head)) || (head.locationFlags & valid) != valid) return false;
    const auto& q = head.pose.orientation;
    const float forwardX = -2.0f * (q.x * q.z + q.w * q.y);
    const float forwardZ = -(1.0f - 2.0f * (q.x * q.x + q.y * q.y));
    const float yaw = std::atan2(-forwardX, -forwardZ);
    XrReferenceSpaceCreateInfo info{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    info.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    info.poseInReferenceSpace.orientation = {0.0f, std::sin(0.5f * yaw), 0.0f, std::cos(0.5f * yaw)};
    info.poseInReferenceSpace.position = head.pose.position;
    XrSpace recentered = XR_NULL_HANDLE;
    if (!Check(rt.xrCreateReferenceSpace(rt.session, &info, &recentered), "xrCreateReferenceSpace recenter")) return false;
    if (rt.space != rt.localSpace) rt.xrDestroySpace(rt.space);
    rt.space = recentered;
    return true;
}

void ReadGaze(Runtime& rt, XrTime time) {
    if (rt.gazeSpace == XR_NULL_HANDLE) return;
    XrSpaceLocation location{XR_TYPE_SPACE_LOCATION};
    constexpr XrSpaceLocationFlags valid = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
    if (XR_FAILED(rt.xrLocateSpace(rt.gazeSpace, rt.viewSpace, time, &location)) || (location.locationFlags & valid) != valid) {
        Hmd::SetGaze(nullptr);
        return;
    }
    const auto& q = location.pose.orientation;
    const float direction[3] = {-2.0f * (q.x * q.z + q.w * q.y), -2.0f * (q.y * q.z - q.w * q.x), -(1.0f - 2.0f * (q.x * q.x + q.y * q.y))};
    Hmd::SetGaze(direction);
}

void FrameLoop(std::stop_token stop, Runtime* rt) {
    struct Ending {
        Runtime& rt;
        ~Ending() {
            SetSessionActive(false);
            rt.ended = true;
        }
    } ending{*rt};
    bool sessionRunning = false;
    bool visible = false;
    std::uint64_t frames = 0;
    while (!stop.stop_requested()) {
        XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};
        while (rt->xrPollEvent(rt->instance, &event) == XR_SUCCESS) {
            if (event.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
                const auto& changed = *reinterpret_cast<const XrEventDataSessionStateChanged*>(&event);
                APS5_LOG_OUT("[openxr] session state %d", static_cast<int>(changed.state));
                visible = changed.state == XR_SESSION_STATE_VISIBLE || changed.state == XR_SESSION_STATE_FOCUSED;
                if (changed.state == XR_SESSION_STATE_READY) {
                    XrSessionBeginInfo begin{XR_TYPE_SESSION_BEGIN_INFO};
                    begin.primaryViewConfigurationType = kViewConfiguration;
                    sessionRunning = Check(rt->xrBeginSession(rt->session, &begin), "xrBeginSession");
                    SetSessionActive(sessionRunning);
                    rt->ended = !sessionRunning;
                } else if (changed.state == XR_SESSION_STATE_STOPPING) {
                    SetSessionActive(false);
                    rt->xrEndSession(rt->session);
                    sessionRunning = false;
                    rt->ended = true;
                } else if (changed.state == XR_SESSION_STATE_EXITING || changed.state == XR_SESSION_STATE_LOSS_PENDING) {
                    APS5_LOG_OUT("[openxr] runtime ended the session", 0);
                    return;
                }
            } else if (event.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) {
                APS5_LOG_OUT("[openxr] instance loss pending", 0);
                return;
            }
            event = XrEventDataBuffer{XR_TYPE_EVENT_DATA_BUFFER};
        }
        if (!sessionRunning) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }
        XrFrameWaitInfo waitInfo{XR_TYPE_FRAME_WAIT_INFO};
        XrFrameState frame{XR_TYPE_FRAME_STATE};
        if (!Check(rt->xrWaitFrame(rt->session, &waitInfo, &frame), "xrWaitFrame")) return;
        XrFrameBeginInfo beginInfo{XR_TYPE_FRAME_BEGIN_INFO};
        {
            std::lock_guard queueLock(Graphics::HeadsetQueueMutex());
            if (!Check(rt->xrBeginFrame(rt->session, &beginInfo), "xrBeginFrame")) return;
        }
        if (Hmd::TakeRecenter() && !Recenter(*rt, frame.predictedDisplayTime)) Hmd::RequestRecenter();
        ReadInput(*rt, frame.predictedDisplayTime);
        ReadGaze(*rt, frame.predictedDisplayTime);
        std::array<XrView, kEyes> views{XrView{XR_TYPE_VIEW}, XrView{XR_TYPE_VIEW}};
        bool located = false;
        if (!LocateHead(*rt, frame.predictedDisplayTime, views, located)) return;
        if (!(located && frame.shouldRender && visible ? RenderFrame(*rt, frame, views) : EndFrame(*rt, frame, nullptr))) return;
        if (++frames == 1) APS5_LOG_OUT("[openxr] first frame submitted, period %lld ns", static_cast<long long>(frame.predictedDisplayPeriod));
    }
}

}

bool Requested() {
    static const bool requested = [] {
        const char* value = std::getenv("APS5_OPENXR");
        return value != nullptr && *value != '\0' && std::strcmp(value, "0") != 0;
    }();
    return requested;
}

bool SessionActive() {
    return sessionActive;
}

bool Prepared() {
    std::lock_guard lock(runtimeMutex);
    return runtime != nullptr && runtime->instance != XR_NULL_HANDLE;
}

bool Prepare() {
    std::lock_guard lock(runtimeMutex);
    if (runtime != nullptr) return runtime->instance != XR_NULL_HANDLE;
    if (prepareAttempted) return false;
    prepareAttempted = true;
    std::unique_ptr<Runtime, RuntimeDeleter> rt(new Runtime);
    if (!LoadLoader(*rt)) return false;
    PFN_xrEnumerateInstanceExtensionProperties enumerate = nullptr;
    PFN_xrCreateInstance create = nullptr;
    if (!Resolve(*rt, XR_NULL_HANDLE, "xrEnumerateInstanceExtensionProperties", enumerate) || !Resolve(*rt, XR_NULL_HANDLE, "xrCreateInstance", create)) {
        APS5_LOG_OUT("[openxr] OpenXR loader lacks the instance functions", 0);
        return false;
    }
    std::uint32_t count = 0;
    if (const XrResult result = enumerate(nullptr, 0, &count, nullptr); XR_FAILED(result)) {
        APS5_LOG_OUT("[openxr] no usable OpenXR runtime: xrEnumerateInstanceExtensionProperties failed (%d)", static_cast<int>(result));
        return false;
    }
    std::vector<XrExtensionProperties> extensions(count, XrExtensionProperties{XR_TYPE_EXTENSION_PROPERTIES});
    if (XR_FAILED(enumerate(nullptr, count, &count, extensions.data()))) return false;
    const bool vulkan = std::any_of(extensions.begin(), extensions.end(), [](const auto& item) { return std::strcmp(item.extensionName, XR_KHR_VULKAN_ENABLE_EXTENSION_NAME) == 0; });
    if (!vulkan) {
        APS5_LOG_OUT("[openxr] the runtime has no %s", XR_KHR_VULKAN_ENABLE_EXTENSION_NAME);
        return false;
    }
    const bool eyeGazeOffered = std::any_of(extensions.begin(), extensions.end(), [](const auto& item) { return std::strcmp(item.extensionName, XR_EXT_EYE_GAZE_INTERACTION_EXTENSION_NAME) == 0; });
    const bool frameOffered = std::any_of(extensions.begin(), extensions.end(), [](const auto& item) { return std::strcmp(item.extensionName, "XR_VALVE_frame_controller_interaction") == 0; });
    std::vector<const char*> enabled{XR_KHR_VULKAN_ENABLE_EXTENSION_NAME};
    if (eyeGazeOffered) enabled.push_back(XR_EXT_EYE_GAZE_INTERACTION_EXTENSION_NAME);
    if (frameOffered) enabled.push_back("XR_VALVE_frame_controller_interaction");
    XrInstanceCreateInfo info{XR_TYPE_INSTANCE_CREATE_INFO};
    std::strncpy(info.applicationInfo.applicationName, "AnyPS5", XR_MAX_APPLICATION_NAME_SIZE - 1);
    std::strncpy(info.applicationInfo.engineName, "AnyPS5", XR_MAX_ENGINE_NAME_SIZE - 1);
    info.applicationInfo.apiVersion = XR_API_VERSION_1_0;
    info.enabledExtensionCount = static_cast<std::uint32_t>(enabled.size());
    info.enabledExtensionNames = enabled.data();
    if (const XrResult result = create(&info, &rt->instance); XR_FAILED(result)) {
        APS5_LOG_OUT("[openxr] xrCreateInstance failed (%d): is the headset connected and the runtime running?", static_cast<int>(result));
        rt->instance = XR_NULL_HANDLE;
        return false;
    }
    if (!ResolveAll(*rt)) {
        APS5_LOG_OUT("[openxr] the runtime lacks a required function", 0);
        return false;
    }
    XrInstanceProperties properties{XR_TYPE_INSTANCE_PROPERTIES};
    if (XR_SUCCEEDED(rt->xrGetInstanceProperties(rt->instance, &properties))) {
        APS5_LOG_OUT("[openxr] runtime %s %u.%u.%u", properties.runtimeName, XR_VERSION_MAJOR(properties.runtimeVersion), XR_VERSION_MINOR(properties.runtimeVersion), XR_VERSION_PATCH(properties.runtimeVersion));
    }
    XrSystemGetInfo systemInfo{XR_TYPE_SYSTEM_GET_INFO};
    systemInfo.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    if (const XrResult result = rt->xrGetSystem(rt->instance, &systemInfo, &rt->system); XR_FAILED(result)) {
        APS5_LOG_OUT("[openxr] no headset system (%d)", static_cast<int>(result));
        return false;
    }
    XrSystemEyeGazeInteractionPropertiesEXT eyeGazeProperties{XR_TYPE_SYSTEM_EYE_GAZE_INTERACTION_PROPERTIES_EXT};
    XrSystemProperties system{XR_TYPE_SYSTEM_PROPERTIES};
    if (eyeGazeOffered) system.next = &eyeGazeProperties;
    if (XR_SUCCEEDED(rt->xrGetSystemProperties(rt->instance, rt->system, &system))) APS5_LOG_OUT("[openxr] system %s", system.systemName);
    rt->eyeGaze = eyeGazeOffered && eyeGazeProperties.supportsEyeGazeInteraction;
    rt->frameControllers = frameOffered;
    APS5_LOG_OUT("[openxr] eye tracking %s", rt->eyeGaze ? "available" : "unavailable");
    XrGraphicsRequirementsVulkanKHR requirements{XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN_KHR};
    if (!Check(rt->xrGetVulkanGraphicsRequirementsKHR(rt->instance, rt->system, &requirements), "xrGetVulkanGraphicsRequirementsKHR")) return false;
    rt->minimumVulkan = VK_MAKE_API_VERSION(0, XR_VERSION_MAJOR(requirements.minApiVersionSupported), XR_VERSION_MINOR(requirements.minApiVersionSupported), 0);
    std::string buffer(4096, '\0');
    std::uint32_t length = 0;
    if (!Check(rt->xrGetVulkanInstanceExtensionsKHR(rt->instance, rt->system, static_cast<std::uint32_t>(buffer.size()), &length, buffer.data()), "xrGetVulkanInstanceExtensionsKHR")) return false;
    rt->instanceExtensions = Split(buffer.c_str());
    std::fill(buffer.begin(), buffer.end(), '\0');
    if (!Check(rt->xrGetVulkanDeviceExtensionsKHR(rt->instance, rt->system, static_cast<std::uint32_t>(buffer.size()), &length, buffer.data()), "xrGetVulkanDeviceExtensionsKHR")) return false;
    rt->deviceExtensions = Split(buffer.c_str());
    APS5_LOG_OUT("[openxr] Vulkan requirements: version %u.%u, %u instance and %u device extensions", VK_API_VERSION_MAJOR(rt->minimumVulkan), VK_API_VERSION_MINOR(rt->minimumVulkan), static_cast<unsigned>(rt->instanceExtensions.size()), static_cast<unsigned>(rt->deviceExtensions.size()));
    runtime = rt.release();
    return true;
}

void Disable(const char* reason) {
    std::lock_guard lock(runtimeMutex);
    if (runtime == nullptr) return;
    APS5_LOG_OUT("[openxr] continuing without a headset: %s", reason);
    ReleaseRuntime();
}

std::uint32_t MinimumVulkanVersion() {
    std::lock_guard lock(runtimeMutex);
    return runtime != nullptr ? runtime->minimumVulkan : 0u;
}

std::vector<std::string> InstanceExtensions() {
    std::lock_guard lock(runtimeMutex);
    return runtime != nullptr ? runtime->instanceExtensions : std::vector<std::string>{};
}

std::vector<std::string> DeviceExtensions() {
    std::lock_guard lock(runtimeMutex);
    return runtime != nullptr ? runtime->deviceExtensions : std::vector<std::string>{};
}

VkPhysicalDevice PreferredPhysicalDevice(VkInstance instance) {
    std::lock_guard lock(runtimeMutex);
    if (runtime == nullptr) return VK_NULL_HANDLE;
    VkPhysicalDevice device = VK_NULL_HANDLE;
    if (!Check(runtime->xrGetVulkanGraphicsDeviceKHR(runtime->instance, runtime->system, instance, &device), "xrGetVulkanGraphicsDeviceKHR")) return VK_NULL_HANDLE;
    return device;
}

bool StartSession(const SessionVulkan& vk) {
    std::lock_guard lock(runtimeMutex);
    if (runtime == nullptr || runtime->session != XR_NULL_HANDLE) return false;
    Runtime& rt = *runtime;
    if (!CreateBlackResources(rt, vk)) {
        APS5_LOG_OUT("[openxr] could not prepare the Vulkan queue for the session", 0);
        StopSession(rt);
        return false;
    }
    XrGraphicsBindingVulkanKHR binding{XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR};
    binding.instance = vk.instance;
    binding.physicalDevice = vk.physicalDevice;
    binding.device = vk.device;
    binding.queueFamilyIndex = vk.queueFamily;
    binding.queueIndex = vk.queueIndex;
    XrSessionCreateInfo info{XR_TYPE_SESSION_CREATE_INFO};
    info.next = &binding;
    info.systemId = rt.system;
    if (!Check(rt.xrCreateSession(rt.instance, &info, &rt.session), "xrCreateSession")) {
        rt.session = XR_NULL_HANDLE;
        StopSession(rt);
        return false;
    }
    XrReferenceSpaceCreateInfo spaceInfo{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    spaceInfo.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    spaceInfo.poseInReferenceSpace.orientation.w = 1.0f;
    XrReferenceSpaceCreateInfo viewInfo = spaceInfo;
    viewInfo.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
    if (!Check(rt.xrCreateReferenceSpace(rt.session, &spaceInfo, &rt.localSpace), "xrCreateReferenceSpace") || !Check(rt.xrCreateReferenceSpace(rt.session, &viewInfo, &rt.viewSpace), "xrCreateReferenceSpace view") || !CreateSwapchains(rt)) {
        StopSession(rt);
        return false;
    }
    rt.space = rt.localSpace;
    if (!CreateInput(rt)) APS5_LOG_OUT("[openxr] controller input is unavailable", 0);
    rt.ended = false;
    SetSessionActive(true);
    rt.loop = Libc::StartHostJThread(&FrameLoop, &rt);
    APS5_LOG_OUT("[openxr] session created, frame loop started", 0);
    return true;
}

void EndSession(VkDevice device) {
    std::lock_guard lock(runtimeMutex);
    if (runtime != nullptr && device != VK_NULL_HANDLE && runtime->device == device) StopSession(*runtime);
}

void Shutdown() {
    std::lock_guard lock(runtimeMutex);
    ReleaseRuntime();
}

}

extern "C" bool AgcDriverOpenXrSessionActive_nid_no_patch() {
    return AgcDriver::OpenXr::SessionActive();
}

extern "C" bool AgcDriverOpenXrHeadsetAvailable_nid_no_patch() {
    return AgcDriver::OpenXr::Requested() && AgcDriver::OpenXr::Prepare();
}
