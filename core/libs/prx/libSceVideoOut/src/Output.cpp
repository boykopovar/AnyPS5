#include "prx/libSceVideoOut/include/VideoOut.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

#include "SceTypes.hpp"
#include "prx/libSceVideoOut/include/Output.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include "prx/libSceVideoOut/include/VideoOutDriver.hpp"
#include "prx/libkernel/AppMetadata/include/AppMetadata.hpp"
#include "prx/libkernel_sys/include/Api.hpp"
#include "prx/libSceAgcDriver/Execution/include/HmdOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/HostHdr.hpp"
#include "prx/libSceAgcDriver/Execution/include/OpenXrSession.hpp"

namespace {

struct VideoOutHostResolution {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

std::uint32_t ParseVideoOutHostDimension(const char* text, const char* name) {
    if (text == nullptr) return 0;
    const std::string_view value(text);
    std::uint32_t parsed = 0;
    const auto result = std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (value.empty() || result.ec != std::errc{} || result.ptr != value.data() + value.size() || parsed == 0) {
        throw std::runtime_error(std::string("VideoOut: invalid ") + name + " '" + std::string(value) + "'");
    }
    return parsed;
}

std::optional<int> ForcedFlipRate() {
    const char* text = std::getenv("APS5_FLIP_RATE");
    if (text == nullptr || text[0] == '\0') return std::nullopt;
    const std::string_view value(text);
    int parsed = 0;
    const auto result = std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (result.ec != std::errc{} || result.ptr != value.data() + value.size() || parsed < 0 || parsed > 2) {
        throw std::runtime_error("APS5_FLIP_RATE must be 0, 1 or 2, not '" + std::string(value) + "'");
    }
    return parsed;
}

VideoOutHostResolution VideoOutHostResolutionLimit() {
    static const VideoOutHostResolution limit = [] {
        VideoOutHostResolution parsed{};
        if (const char* text = std::getenv("ANYPS5_VIDEO_OUT_MAX_WIDTH")) parsed.width = ParseVideoOutHostDimension(text, "ANYPS5_VIDEO_OUT_MAX_WIDTH");
        if (const char* text = std::getenv("ANYPS5_VIDEO_OUT_MAX_HEIGHT")) parsed.height = ParseVideoOutHostDimension(text, "ANYPS5_VIDEO_OUT_MAX_HEIGHT");
        return parsed;
    }();
    return limit;
}

bool VideoOutHostResolutionLimited() {
    const auto limit = VideoOutHostResolutionLimit();
    if ((limit.width != 0 && limit.width < 3840) || (limit.height != 0 && limit.height < 2160)) return true;
    const auto configured = VideoOutDriver::Get().ConfiguredDisplayResolution();
    return configured.has_value() && *configured == VIDEO_OUT_RESOLUTION_1080P;
}

}

static constexpr std::uint32_t VIDEO_OUT_OUTPUT_OPTIONS_FIRST_WORD = 0x00FF0000;
static constexpr std::size_t VIDEO_OUT_OUTPUT_OPTIONS_FREE_WORD = 3;
static constexpr int VIDEO_OUT_ERROR_0x8029001C = -2144796644;
static constexpr int WINDOW_MODE_MARGIN_REFUSED = 4096;

static VideoOutOutputStatus outputStatus(const auto& cfg) {
    VideoOutOutputStatus status{};
    status.resolution = VideoOutDriver::Get().GetDisplayResolution();
    const bool hdr = AgcDriver::CurrentHostHdr().available;
    status.dynamicRange = hdr ? VIDEO_OUT_DYNAMIC_RANGE_HDR : VIDEO_OUT_DYNAMIC_RANGE_SDR;
    status.refreshRate = (cfg.outputMode == VIDEO_OUT_OUTPUT_MODE_119_88HZ) ? VIDEO_OUT_REFRESH_RATE_119_88HZ : VIDEO_OUT_REFRESH_RATE_59_94HZ;
    status.flags = 0;
    return status;
}

int ValidateVideoOutOutputMode_nid_no_patch(uint64_t mode, const VideoOutOutputOptions* options, int displayRefreshRate) {
    switch (mode) {
    case VIDEO_OUT_OUTPUT_MODE_DEFAULT:
        break;
    case VIDEO_OUT_OUTPUT_MODE_119_88HZ:
        if (displayRefreshRate < VIDEO_OUT_HIGH_FRAME_RATE_DISPLAY_HZ) return VIDEO_OUT_ERROR_UNSUPPORTED_OUTPUT_MODE;
        break;
    case 0x4: case 0x7: case 0x8: case 0xC: case 0xD: case 0xE: case 0x10: case 0x11: case 0x13:
        return VIDEO_OUT_ERROR_UNSUPPORTED_OUTPUT_MODE;
    default:
        return VIDEO_OUT_ERROR_UNKNOWN_OUTPUT_MODE;
    }
    if (options != nullptr) {
        VideoOutOutputOptions localOptions{};
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(&localOptions, options, sizeof(localOptions));
        errno = savedErrno;
        if (!copied) GuestFault_nid_no_patch(__func__);
        for (std::size_t index = 0; index < std::size(localOptions.internalData); ++index) {
            const std::uint32_t expected = index == 0 ? VIDEO_OUT_OUTPUT_OPTIONS_FIRST_WORD : 0;
            if (index != VIDEO_OUT_OUTPUT_OPTIONS_FREE_WORD && localOptions.internalData[index] != expected) return VIDEO_OUT_ERROR_INVALID_VALUE;
        }
    }
    return 0;
}

int VideoOutOutputSupport_nid_no_patch(uint64_t mode, const VideoOutOutputOptions* options, int displayRefreshRate) {
    const int result = ValidateVideoOutOutputMode_nid_no_patch(mode, options, displayRefreshRate);
    if (mode == VIDEO_OUT_OUTPUT_MODE_119_88HZ && result == VIDEO_OUT_ERROR_UNSUPPORTED_OUTPUT_MODE) return 0;
    return result != 0 ? result : 1;
}

static int validateOutputConfig(int handle, uint64_t mode, const VideoOutOutputOptions* options, void* reservedPtr, uint64_t reserved) {
    if (!VideoOutDriver::Get().HasConfig(handle) || !VideoOutDriver::Get().IsOpen(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    if (reservedPtr != nullptr || reserved != 0) return VIDEO_OUT_ERROR_INVALID_VALUE;
    return VideoOutOutputSupport_nid_no_patch(mode, options, VideoOutDriver::Get().GetDisplayRefreshRate());
}

static void validateOpenParam(const void* param) {
    if (param == nullptr) return;
    VideoOutOpenParam openParam{};
    const int savedErrno = errno;
    const bool copiedHeader = GuestCopyIn_nid_no_patch(&openParam, param, offsetof(VideoOutOpenParam, affinity));
    errno = savedErrno;
    if (!copiedHeader) GuestFault_nid_no_patch(__func__);
    if (openParam.firstWord != VIDEO_OUT_OPEN_PARAM_FIRST_WORD) {
        throw std::runtime_error(std::string(__func__) + ": unsupported first word");
    }
    if (openParam.setPriority > 1 || openParam.setAffinity > 1) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_VALUE");
    }
    if (openParam.setPriority == 1 && (openParam.priority < VIDEO_OUT_SERVICE_THREAD_PRIORITY_HIGHEST || openParam.priority > VIDEO_OUT_SERVICE_THREAD_PRIORITY_LOWEST)) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_VALUE");
    }
    if (openParam.setAffinity == 1) {
        const int affinityErrno = errno;
        const bool copiedAffinity = GuestCopyIn_nid_no_patch(&openParam.affinity, static_cast<const std::byte*>(param) + offsetof(VideoOutOpenParam, affinity), sizeof(openParam.affinity));
        errno = affinityErrno;
        if (!copiedAffinity) GuestFault_nid_no_patch(__func__);
        if (openParam.affinity == 0 || (openParam.affinity & ~VIDEO_OUT_SERVICE_THREAD_AFFINITY_ALL) != 0) {
            throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_VALUE");
        }
    }
}

int ConfiguredFlipRate(int requested) {
    if (const auto forced = ForcedFlipRate()) return *forced;
    return requested;
}

extern "C" {

int APS5_VABI sceVideoOutOpen(int userId, int busType, int index, const void* param) try {
    if (busType == VIDEO_OUT_BUS_TYPE_HMD2_MAIN && !AgcDriverOpenXrHeadsetAvailable_nid_no_patch()) return VIDEO_OUT_ERROR_INVALID_VALUE;
    validateOpenParam(param);
    if (userId != 255 && userId != 0) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_VALUE");
    }
    if (busType != VIDEO_OUT_BUS_TYPE_MAIN && busType != VIDEO_OUT_BUS_TYPE_OVERLAY && busType != VIDEO_OUT_BUS_TYPE_SUB && busType != VIDEO_OUT_BUS_TYPE_HMD2_MAIN) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_VALUE");
    }
    if (index != 0) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_VALUE");
    }
    auto& driver = VideoOutDriver::Get();
    if (busType == VIDEO_OUT_BUS_TYPE_HMD2_MAIN && !AgcDriverOpenXrSessionActive_nid_no_patch()) return VIDEO_OUT_ERROR_INVALID_VALUE;
    const int handle = driver.Open(busType);
    if (handle < 0) return VIDEO_OUT_ERROR_RESOURCE_BUSY;
    return handle;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutClose(int handle) try {
    if (!VideoOutDriver::Get().Close(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    if (handle == VIDEO_OUT_HMD_HANDLE) AgcDriverHmdWaitUnused_nid_no_patch();
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutGetDeviceCapabilityInfo_(int handle, void* info, std::uint64_t size) try {
    if (!VideoOutDriver::Get().HasConfig(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    if (info == nullptr || size != sizeof(std::uint64_t)) return VIDEO_OUT_ERROR_INVALID_VALUE;
    const std::uint64_t capabilities = 1;
    if (!GuestBytes(info).CopyOut(&capabilities, sizeof(capabilities))) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

void APS5_VABI sceVideoOutModeSetAny_(void* mode, std::uint32_t size) {
    if (mode == nullptr) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_ADDRESS");
    }
    if (!GuestBytes(mode).CopyOut(&size, sizeof(size))) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_ADDRESS");
    }
    if (size > sizeof(size)) {
        std::array<std::byte, 256> fill{};
        fill.fill(std::byte{0xFF});
        for (std::size_t written = sizeof(size); written < size;) {
            const auto chunk = std::min<std::size_t>(fill.size(), size - written);
            if (!GuestBytes(static_cast<const std::byte*>(mode) + written).CopyOut(fill.data(), chunk)) {
                throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_ADDRESS");
            }
            written += chunk;
        }
    }
}

int APS5_VABI sceVideoOutAllowOutputResolutionWqhdDetection(int handle) try {
    if (!VideoOutDriver::Get().HasConfig(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    if (VideoOutDriver::Get().GetConfig(handle) == nullptr) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutSetFlipRate(int handle, int rate) try {
    if (!VideoOutDriver::Get().HasConfig(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    if (cfg == nullptr) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    if (rate < 0 || rate > (sceKernelIsPs4Process() ? 2 : 3)) return VIDEO_OUT_ERROR_INVALID_VALUE;
    std::lock_guard lock(cfg->mutex);
    cfg->Check();
    cfg->flipRate = ConfiguredFlipRate(rate);
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutGetFlipStatus(int handle, VideoOutFlipStatus* status) try {
    if (status == nullptr) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    if (!VideoOutDriver::Get().HasConfig(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    std::unique_lock lock(cfg->mutex);
    cfg->Check();
    if (cfg->ps4 || sceKernelIsPs4Process()) {
        const auto& current = cfg->flipStatus;
        const VideoOutFlipStatusPs4 legacy{current.count, current.processTime, current.tsc, current.flipArg, current.submitTsc, 0, current.gcQueueNum, current.flipPendingNum, current.currentBuffer, 0};
        if (!GuestPtr<VideoOutFlipStatusPs4>(status).CopyOut(legacy)) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    } else {
        if (!GuestPtr<VideoOutFlipStatus>(status).CopyOut(cfg->flipStatus)) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    }
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutGetVblankStatus(int handle, VideoOutVblankStatus* status) try {
    if (status == nullptr) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    if (!VideoOutDriver::Get().HasConfig(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    std::unique_lock lock(cfg->mutex);
    cfg->Check();
    if (cfg->ps4 || sceKernelIsPs4Process()) {
        const auto& current = cfg->vblankStatus;
        const VideoOutVblankStatusPs4 legacy{current.count, current.processTime, current.reserved, current.flags};
        if (!GuestPtr<VideoOutVblankStatusPs4>(status).CopyOut(legacy)) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    } else {
        if (!GuestPtr<VideoOutVblankStatus>(status).CopyOut(cfg->vblankStatus)) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    }
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutGetOutputStatus(int handle, VideoOutOutputStatus* status) try {
    if (status == nullptr) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    if (!VideoOutDriver::Get().HasConfig(handle) || !VideoOutDriver::Get().IsOpen(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    if (cfg == nullptr) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    std::unique_lock lock(cfg->mutex);
    cfg->Check();
    if (!GuestPtr<VideoOutOutputStatus>(status).CopyOut(outputStatus(*cfg))) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

static bool isFreshHandle(int handle);

int APS5_VABI sceVideoOutGetOutputStatusWithVrr(int handle, void* status) try {
    if (status == nullptr) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    if (!VideoOutDriver::Get().HasConfig(handle) || !VideoOutDriver::Get().IsOpen(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    if (isFreshHandle(handle)) return VIDEO_OUT_ERROR_0x8029001C;
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    std::unique_lock lock(cfg->mutex);
    cfg->Check();
    std::array<std::byte, 80> bytes{};
    const auto output = outputStatus(*cfg);
    std::memcpy(bytes.data(), &output, sizeof(output));
    if (!GuestBytes(status).CopyOut(bytes.data(), bytes.size())) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutGetResolutionStatus(int handle, VideoOutResolutionStatus* status) try {
    if (status == nullptr) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    if (!VideoOutDriver::Get().HasConfig(handle) || !VideoOutDriver::Get().IsOpen(handle)) {
        return VIDEO_OUT_ERROR_INVALID_HANDLE;
    }
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    std::unique_lock lock(cfg->mutex);
    cfg->Check();
    VideoOutResolutionStatus value{};
    const bool uhd = VideoOutDriver::Get().GetDisplayResolution() == VIDEO_OUT_RESOLUTION_2160P;
    value.fullWidth  = uhd ? 3840 : 1920;
    value.fullHeight = uhd ? 2160 : 1080;
    value.paneWidth  = value.fullWidth;
    value.paneHeight = value.fullHeight;
    value.refreshRate = (cfg->outputMode == VIDEO_OUT_OUTPUT_MODE_119_88HZ) ? VIDEO_OUT_REFRESH_RATE_119_88HZ : VIDEO_OUT_REFRESH_RATE_59_94HZ;
    if (!GuestPtr<VideoOutResolutionStatus>(status).CopyOut(value)) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutIsFlipPending(int handle) try {
    if (!VideoOutDriver::Get().HasConfig(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    std::unique_lock lock(cfg->mutex);
    cfg->Check();
    return cfg->flipStatus.flipPendingNum;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

static bool isFreshHandle(int handle) {
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    std::unique_lock lock(cfg->mutex);
    cfg->Check();
    return cfg->buffersEverRegistered.none();
}

int APS5_VABI sceVideoOutSetFlipMaster(std::int32_t handle, std::int32_t masterHandle) try {
    return VideoOutDriver::Get().SetFlipMaster(handle, masterHandle);
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutClearFlipMaster(std::int32_t handle) try {
    return VideoOutDriver::Get().ClearFlipMaster(handle);
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

static int cursorHandleError(const char* function, int handle, int index) {
    if (index != 0) NotImplemented_nid_no_patch(function);
    if (!VideoOutDriver::Get().HasConfig(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    return 0;
}

int APS5_VABI sceVideoOutCursorEnable(int32_t handle, int32_t index, const void* address) try {
    if (const int error = cursorHandleError(__func__, handle, index)) return error;
    if (address == nullptr) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    NotImplemented_nid_no_patch(__func__);
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutCursorDisable(int32_t handle, int32_t index) try {
    if (const int error = cursorHandleError(__func__, handle, index)) return error;
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutCursorSetImageAddress(int32_t handle, int32_t index, const void* address) try {
    if (const int error = cursorHandleError(__func__, handle, index)) return error;
    if (address == nullptr) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    NotImplemented_nid_no_patch(__func__);
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutCursorSetPosition(int32_t handle, int32_t index, uint32_t, uint32_t) try {
    if (const int error = cursorHandleError(__func__, handle, index)) return error;
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutCursorSetHotSpot(int32_t handle, int32_t index, uint32_t, uint32_t) try {
    if (const int error = cursorHandleError(__func__, handle, index)) return error;
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutCursorSet2xMagnify(int32_t handle, int32_t index, bool) try {
    if (const int error = cursorHandleError(__func__, handle, index)) return error;
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutWaitVblank(int handle) try {
    if (!VideoOutDriver::Get().HasConfig(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    if (cfg == nullptr) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    std::unique_lock lock(cfg->mutex);
    cfg->Check();
    const uint64_t count = cfg->vblankStatus.count;
    cfg->vblankCond.wait(lock, cfg->shutdownToken, [&] { return !cfg->opened || cfg->closing || cfg->failure || cfg->vblankStatus.count != count; });
    cfg->Check();
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutInitializeOutputOptions(VideoOutOutputOptions* options) {
    if (options == nullptr) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    VideoOutOutputOptions localOptions{};
    localOptions.internalData[0] = VIDEO_OUT_OUTPUT_OPTIONS_FIRST_WORD;
    const bool copied = GuestCopyOut_nid_no_patch(options, &localOptions, sizeof(localOptions));
    if (!copied) GuestFault_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceVideoOutIsOutputSupported(int handle, uint64_t mode, const VideoOutOutputOptions* options, void* reservedPtr, uint64_t reserved) try {
    const int result = validateOutputConfig(handle, mode, options, reservedPtr, reserved);
    if (result == VIDEO_OUT_ERROR_UNKNOWN_OUTPUT_MODE && VideoOutHostResolutionLimited()) return 0;
    return result;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutConfigureOutput(int handle, uint64_t mode, const VideoOutOutputOptions* options, void* reservedPtr, uint64_t reserved) try {
    const int supported = sceVideoOutIsOutputSupported(handle, mode, options, reservedPtr, reserved);
    if (supported < 0) {
        return supported;
    }
    if (mode == VIDEO_OUT_OUTPUT_MODE_119_88HZ && (GetAppAttribute3_nid_no_patch() & 0x40u) == 0) return VIDEO_OUT_ERROR_UNSUPPORTED_OUTPUT_MODE;
    if (supported == 0) return VIDEO_OUT_ERROR_UNAVAILABLE_OUTPUT_MODE;
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    if (cfg == nullptr) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_HANDLE");
    }
    std::unique_lock lock(cfg->mutex);
    cfg->Check();
    cfg->outputMode = mode;
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutSetWindowModeMargins(int handle, int top, int bottom) try {
    if (!VideoOutDriver::Get().HasConfig(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    if (top < 0 || bottom < 0 || top >= WINDOW_MODE_MARGIN_REFUSED || bottom >= WINDOW_MODE_MARGIN_REFUSED) return VIDEO_OUT_ERROR_INVALID_VALUE;
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutLatencyControlWaitBeforeInput(int handle, const void* input) try {
    if (input == nullptr) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    if (!VideoOutDriver::Get().IsOpen(handle)) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_HANDLE");
    }
    std::uint8_t probe = 0;
    if (!GuestCopyIn_nid_no_patch(&probe, input, sizeof(probe))) GuestFault_nid_no_patch(__func__);
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutLatencyMeasureSetStartPoint(int handle, uint32_t point) try {
    (void)point;
    if (!VideoOutDriver::Get().HasConfig(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutColorSettingsSetGamma(VideoOutColorSettings* settings, float gamma) {
    if (settings == nullptr) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_ADDRESS");
    }
    if (!std::isfinite(gamma) || gamma < 0.1f || gamma > 2.0f) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_VALUE");
    }
    static_assert(offsetof(VideoOutColorSettings, gamma) == 0);
    const bool copied = GuestCopyOut_nid_no_patch(settings, &gamma, sizeof(gamma));
    if (!copied) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_ADDRESS");
    }
    return 0;
}

int APS5_VABI sceVideoOutAdjustColor(int handle, const VideoOutColorSettings* settings) try {
    if (settings == nullptr) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_ADDRESS");
    }
    VideoOutColorSettings localSettings{};
    const bool copied = GuestCopyIn_nid_no_patch(&localSettings, settings, sizeof(localSettings));
    if (!copied) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_ADDRESS");
    }
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    if (cfg == nullptr) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_HANDLE");
    }
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutColorSpaceConversionSettingsSetDefaultSdrToHdrConversion(VideoOutColorSpaceConversionSettings* settings) {
    if (settings == nullptr) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_ADDRESS");
    }
    const VideoOutColorSpaceConversionSettings zeroSettings{};
    const bool copied = GuestCopyOut_nid_no_patch(settings, &zeroSettings, sizeof(zeroSettings));
    if (!copied) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_ADDRESS");
    }
    return 0;
}

int APS5_VABI sceVideoOutColorSpaceConversionSettingsSetSdrToHdrConversion(VideoOutColorSpaceConversionSettings* settings, float lumaScale, uint32_t option) {
    if (settings == nullptr) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_ADDRESS");
    }
    const int savedErrno = errno;
    bool writable = false;
    {
        GuestArena::HostWrite guard(settings, sizeof(VideoOutColorSpaceConversionSettings));
        writable = guard.Open() && GuestWritable_nid_no_patch(settings, sizeof(VideoOutColorSpaceConversionSettings));
    }
    errno = savedErrno;
    if (!writable) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_ADDRESS");
    }
    (void)lumaScale;
    (void)option;
    return 0;
}

int APS5_VABI sceVideoOutAdjustColorSpaceConversion(int handle, const VideoOutColorSpaceConversionSettings* settings) try {
    if (settings == nullptr) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_ADDRESS");
    }
    VideoOutColorSpaceConversionSettings localSettings{};
    const bool copied = GuestCopyIn_nid_no_patch(&localSettings, settings, sizeof(localSettings));
    if (!copied) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_ADDRESS");
    }
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    if (cfg == nullptr) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_HANDLE");
    }
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutAdjustColor_(int handle, const VideoOutColorSettings* settings, uint32_t settings_size) {
    if (settings_size < sizeof(VideoOutColorSettings)) throw std::runtime_error("sceVideoOutAdjustColor_: VIDEO_OUT_ERROR_INVALID_VALUE");
    return sceVideoOutAdjustColor(handle, settings);
}

int APS5_VABI sceVideoOutColorSettingsSetGamma_(VideoOutColorSettings* settings, float gamma, uint32_t settings_size) {
    if (settings_size < sizeof(VideoOutColorSettings)) throw std::runtime_error("sceVideoOutColorSettingsSetGamma_: VIDEO_OUT_ERROR_INVALID_VALUE");
    return sceVideoOutColorSettingsSetGamma(settings, gamma);
}

int APS5_VABI sceVideoOutColorSpaceConversionSettingsSetDefaultSdrToHdrConversion_(VideoOutColorSpaceConversionSettings* settings, uint32_t settings_size) {
    if (settings_size < sizeof(VideoOutColorSpaceConversionSettings)) throw std::runtime_error("sceVideoOutColorSpaceConversionSettingsSetDefaultSdrToHdrConversion_: VIDEO_OUT_ERROR_INVALID_VALUE");
    return sceVideoOutColorSpaceConversionSettingsSetDefaultSdrToHdrConversion(settings);
}

int APS5_VABI sceVideoOutColorSpaceConversionSettingsSetSdrToHdrConversion_(VideoOutColorSpaceConversionSettings* settings, float lumaScale, uint32_t option, uint32_t settings_size) {
    if (settings_size < sizeof(VideoOutColorSpaceConversionSettings)) throw std::runtime_error("sceVideoOutColorSpaceConversionSettingsSetSdrToHdrConversion_: VIDEO_OUT_ERROR_INVALID_VALUE");
    return sceVideoOutColorSpaceConversionSettingsSetSdrToHdrConversion(settings, lumaScale, option);
}

int APS5_VABI sceVideoOutAdjustColorSpaceConversion_(int handle, const VideoOutColorSpaceConversionSettings* settings, uint32_t settings_size) {
    if (settings_size < sizeof(VideoOutColorSpaceConversionSettings)) throw std::runtime_error("sceVideoOutAdjustColorSpaceConversion_: VIDEO_OUT_ERROR_INVALID_VALUE");
    return sceVideoOutAdjustColorSpaceConversion(handle, settings);
}

int APS5_VABI sceVideoOutSetGlobalBlendSpace(int handle, uint32_t space, uint32_t option) try {
    if (!VideoOutDriver::Get().HasConfig(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    if (VideoOutDriver::Get().GetConfig(handle) == nullptr) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    (void)space;
    (void)option;
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutVrrUnpegFromFixedRate(int handle) try {
    if (handle == -1) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    if (!VideoOutDriver::Get().HasConfig(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutVrrPegToFixedRate(int handle, uint64_t arg1, uint64_t arg2) try {
    if (handle == -1) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    if (!VideoOutDriver::Get().HasConfig(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    if (arg1 != 0 || arg2 != 0) {
        throw std::runtime_error(std::string(__func__) + ": unknown arguments " + std::to_string(arg1) + ", " + std::to_string(arg2));
    }
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutAddVrrStatusFlagsPrivilege() {
    return 0;
}

}
