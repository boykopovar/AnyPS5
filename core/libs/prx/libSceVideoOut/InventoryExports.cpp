#include "prx/libSceVideoOut/include/LaterExports.hpp"
#include "prx/libSceVideoOut/include/LegacyExports.hpp"
#include "prx/libc/include/general/ExportMacros.hpp"
#include "prx/libSceVideoOut/include/InventoryExports.hpp"
#include "prx/libSceVideoOut/include/VideoOutDriver.hpp"
#include "prx/libSceAgcDriver/Execution/include/HostHdr.hpp"
#include "prx/libkernel/Equeue/Equeue.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include <array>
#include <cstdint>
#include <cstring>
#include <limits>
#include <mutex>
#include <stdexcept>

namespace {
constexpr int VideoOutErrorCurveSamplePoints = static_cast<int>(0x8029001Cu);
constexpr int VideoOutErrorDeviceFailure = static_cast<int>(0x802900FFu);
constexpr int VideoOutErrorNoDevice = static_cast<int>(0x80290018u);
constexpr int VideoOutErrorNoMemory = static_cast<int>(0x8029100Cu);
constexpr int VideoOutErrorPortUnsupported = static_cast<int>(0x8029001Bu);
constexpr std::uint64_t VideoOutMainOutputBus = 0x7000;
constexpr std::uint8_t VideoOutOutputModeEncodingRgb = 1;
constexpr std::uint8_t VideoOutOutputModeRangeLimited = 1;
constexpr std::uint8_t VideoOutOutputModeColorimetryBt709 = 1;
constexpr std::uint8_t VideoOutOutputModeColorimetryBt2020Pq = 12;
constexpr std::uint8_t VideoOutOutputModeDepth8 = 0x18;
constexpr std::uint8_t VideoOutOutputModeDepth10 = 0x1e;
constexpr std::uint64_t VideoOutOutputModeResolution1080p = 0x0b;
constexpr std::uint64_t VideoOutOutputModeResolution2160p = 0x0c;

struct VideoOutCurrentOutputMode {
    std::uint32_t size;
    std::uint8_t encoding;
    std::uint8_t range;
    std::uint8_t colorimetry;
    std::uint8_t depth;
    std::uint64_t refreshRate;
    std::uint64_t resolution;
    std::uint64_t reserved;
};
static_assert(sizeof(VideoOutCurrentOutputMode) == 0x20);

bool OpenPort(int handle) {
    return VideoOutDriver::Get().HasConfig(handle) && VideoOutDriver::Get().IsOpen(handle);
}

std::uint32_t ModeFlags(const void* mode) {
    std::uint32_t flags = 0;
    if (mode == nullptr || !GuestBytes(static_cast<const std::uint8_t*>(mode) + 0x20).CopyIn(&flags, sizeof(flags))) return 0;
    return flags;
}

int CurrentOutputMode(std::uint64_t bus, VideoOutCurrentOutputMode& record) {
    if (bus != VideoOutMainOutputBus) return VideoOutErrorNoDevice;
    auto& driver = VideoOutDriver::Get();
    std::uint64_t refreshRate = VIDEO_OUT_REFRESH_RATE_59_94HZ;
    const int mainHandle = VIDEO_OUT_BUS_TYPE_MAIN + 1;
    if (auto cfg = driver.FindConfig(mainHandle)) {
        std::lock_guard lock(cfg->mutex);
        refreshRate = cfg->QueryOutputModeRefreshRate();
    }
    const bool hdr = AgcDriver::CurrentHostHdr().available;
    const bool uhd = driver.GetDisplayResolution() == VIDEO_OUT_RESOLUTION_2160P;
    record = VideoOutCurrentOutputMode{
        static_cast<std::uint32_t>(sizeof(VideoOutCurrentOutputMode)),
        VideoOutOutputModeEncodingRgb,
        VideoOutOutputModeRangeLimited,
        static_cast<std::uint8_t>(hdr ? VideoOutOutputModeColorimetryBt2020Pq : VideoOutOutputModeColorimetryBt709),
        static_cast<std::uint8_t>(hdr ? VideoOutOutputModeDepth10 : VideoOutOutputModeDepth8),
        refreshRate,
        uhd ? VideoOutOutputModeResolution2160p : VideoOutOutputModeResolution1080p,
        std::numeric_limits<std::uint64_t>::max(),
    };
    return 0;
}
}

extern "C" {

int APS5_VABI sceVideoOutAddBuffer() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutAddBuffer4k2kPrivilege() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutAddBufferAnisoPrivilege() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutAddBufferHdrPrivilege() {
    return 0;
}

int APS5_VABI sceVideoOutAddBufferYccPrivilege() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutAddDisplayPositionEvent(KernelEqueue eq, int handle, void* udata) {
    (void)udata;
    if (!OpenPort(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    if (VideoOutDriver::Get().GetConfig(handle)->busType != VIDEO_OUT_BUS_TYPE_MAIN) NotImplemented_nid_no_patch(__func__);
    if (!EqueuePin_nid_postfix(eq)) return VIDEO_OUT_ERROR_INVALID_EVENT_QUEUE;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutAddDriver() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutAddS3dHmdPrivilege() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutAddStereoBuffer() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutAdjustColor2_() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutClearVrrMaster() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutConfigureLayout() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutConfigureOptionsInitialize_() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutConfigureOutputEx() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutConfigureOutputModeExSubmitDoneUnsafe_() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutConfigureOutputModeEx_() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutConfigureOutputMode_(int handle, std::uint32_t reserved, const void* mode, std::uint64_t forwarded, std::uint64_t unused, std::uint32_t size) {
    (void)unused;
    if (mode == nullptr || reserved != 0 || size != 0x10) return VIDEO_OUT_ERROR_INVALID_VALUE;
    if (!VideoOutDriver::Get().HasConfig(handle) || !VideoOutDriver::Get().IsOpen(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    if (VideoOutDriver::Get().GetConfig(handle)->busType != VIDEO_OUT_BUS_TYPE_MAIN) NotImplemented_nid_no_patch(__func__);
    std::array<std::uint8_t, 0x20> bytes{};
    if (!GuestBytes(mode).CopyIn(bytes.data(), bytes.size())) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    std::uint32_t recordSize;
    std::uint64_t field8;
    std::uint64_t field10;
    std::memcpy(&recordSize, bytes.data(), sizeof(recordSize));
    std::memcpy(&field8, bytes.data() + 8, sizeof(field8));
    std::memcpy(&field10, bytes.data() + 0x10, sizeof(field10));
    if (field10 == 0xffffffff21ffffffull && (field8 == 13 || field8 == 16 || field8 == 18)) NotImplemented_nid_no_patch(__func__);
    if (recordSize != 0x20) return VIDEO_OUT_ERROR_UNSUPPORTED_OUTPUT_MODE;
    bool anyMode = forwarded == 0;
    for (int offset = 4; anyMode && offset < 0x20; ++offset) anyMode = bytes[offset] == 0xff;
    if (anyMode) return 0;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutControlHdcpEncryption() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutCursorIsUpdatePending() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutCursorSetPositionStereo() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutCurveSamplePointsCalc_() {
    return VideoOutErrorCurveSamplePoints;
}

int APS5_VABI sceVideoOutDebugAddVrrPrivilege() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutDebugBlankPipe() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutDebugReadCrc() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutDebugSetDrr() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutDebugSetGlobalAlpha() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutDebugTriggerRefresh() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutDeleteDisplayPositionEvent(KernelEqueue eq, int handle) {
    if (!OpenPort(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    if (VideoOutDriver::Get().GetConfig(handle)->busType != VIDEO_OUT_BUS_TYPE_MAIN) NotImplemented_nid_no_patch(__func__);
    const int result = EqueueDeleteEvent_nid_postfix(eq, VideoOutEventIdent(VIDEO_OUT_EVENT_DISPLAY_POSITION, handle), EVFILT_VIDEO_OUT);
    if (result == 0) return 0;
    if (result == SCE_KERNEL_ERROR_ENOENT) return VIDEO_OUT_ERROR_INVALID_EVENT;
    if (result == SCE_KERNEL_ERROR_ENOMEM) return VideoOutErrorNoMemory;
    if (result == SCE_KERNEL_ERROR_EBADF) return VIDEO_OUT_ERROR_INVALID_EVENT_QUEUE;
    return VideoOutErrorDeviceFailure;
}

int APS5_VABI sceVideoOutDeleteDriver() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutDriverAddEvent() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutDriverDecrementBufferLabel() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutDriverDeleteEvent() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutDriverGetBufferLabelAddress() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutDriverGetEopHandle() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutDriverGetFinishedEopHandle() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutDriverGetLatestEopHandle() {
    return VideoOutErrorDeviceFailure;
}

int APS5_VABI sceVideoOutDriverIncrementBufferLabel() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutDriverResetBufferLabel() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutDriverTriggerEvent() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutGetBufferInformation() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutGetCoredumpOutputMode() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutGetCurrentOutputMode_(std::uint64_t bus, void* mode) try {
    if (mode == nullptr) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    VideoOutCurrentOutputMode record{};
    if (const int result = CurrentOutputMode(bus, record); result != 0) return result;
    if (!GuestBytes(mode).CopyOut(&record, sizeof(record))) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutGetDeviceInfoExOts_() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutGetDeviceInfoEx_(int handle, const void* reserved, void* info, std::uint32_t size) {
    if (size != 0x18) return VIDEO_OUT_ERROR_INVALID_VALUE;
    if (!VideoOutDriver::Get().HasConfig(handle) || !VideoOutDriver::Get().IsOpen(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    if (reserved != nullptr) return VIDEO_OUT_ERROR_INVALID_VALUE;
    if (info == nullptr) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutGetHdmiKsvList_() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutGetHdmiMonitorInfoNoMask_() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutGetHdmiMonitorInfo_() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutGetHdmiRawEdid_() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutGetMonitorInfo() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutGetOutputStatusEx(int handle, void* status) {
    if (status == nullptr) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    if (!OpenPort(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutGetPipelineStatus(std::uint32_t* out, std::uint64_t reserved) {
    if (out == nullptr || reserved != 0) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    return VideoOutErrorDeviceFailure;
}

int APS5_VABI sceVideoOutGetPortStatusInfoByBusSpecifier_() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutGetPortStatusInfo_() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutGetPortStatusInfo() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutGetStatusForWebcore() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutGetVideoOutModeByBusSpecifier_() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutHdmiMonitorInfoIsSupportedHdcpVersion() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutHdmiMonitorInfoIsSupportedVideoOutMode_() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutLockBuffer() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutRazorAddCallback() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutRazorRecallCallbacks() {
    return 0;
}

int APS5_VABI sceVideoOutRazorRemoveCallback() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutRegisterBufferAttribute() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutRegisterStereoBuffers() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutRemoveBuffer() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSetAlphaControl(int handle, int enable, std::uint32_t alpha, const std::uint32_t* control, void* reserved) {
    (void)enable;
    (void)alpha;
    (void)control;
    if (reserved != nullptr) return VIDEO_OUT_ERROR_INVALID_OPTION;
    if (!OpenPort(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    if (VideoOutDriver::Get().GetConfig(handle)->busType != VIDEO_OUT_BUS_TYPE_MAIN) NotImplemented_nid_no_patch(__func__);
    return VideoOutErrorPortUnsupported;
}

int APS5_VABI sceVideoOutSetBlankAfterResume() {
    NotImplemented_nid_no_patch(__func__);
}

static bool ValidContentRecord(const std::uint8_t* record) {
    static constexpr std::uint8_t reserved[0x30]{};
    std::uint16_t mode;
    std::uint32_t flags;
    std::memcpy(&mode, record, sizeof(mode));
    std::memcpy(&flags, record + 8, sizeof(flags));
    return mode <= 0x1c && (record[2] < 5 || record[2] == 0xff) &&
           (record[3] == 0 || record[3] == 2) && record[4] <= 1 && flags <= 0xf &&
           std::memcmp(record + 0x10, reserved, sizeof(reserved)) == 0;
}

int APS5_VABI sceVideoOutSetContentType(std::uint32_t type, void* record) {
    if (!record) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    std::uint8_t bytes[0x40];
    if (!GuestBytes(record).CopyIn(bytes, sizeof(bytes))) GuestFault_nid_no_patch(__func__);
    if (type > 4 || !ValidContentRecord(bytes)) return VIDEO_OUT_ERROR_INVALID_VALUE;
    auto* field = static_cast<std::uint8_t*>(record) + 2;
    if (!GuestWritable_nid_no_patch(field, 1)) GuestFault_nid_no_patch(__func__);
    const std::uint8_t value = static_cast<std::uint8_t>(type);
    if (!GuestBytes(field).CopyOut(&value, 1)) GuestFault_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceVideoOutSetDisplayEventPosition() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSetGamutMetadata_() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSetGlobalAlpha(int handle, int enable, std::uint32_t alpha) {
    (void)enable;
    (void)alpha;
    if (!OpenPort(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    if (VideoOutDriver::Get().GetConfig(handle)->busType != VIDEO_OUT_BUS_TYPE_MAIN) NotImplemented_nid_no_patch(__func__);
    return VideoOutErrorPortUnsupported;
}

int APS5_VABI sceVideoOutSetToneMap_() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSetVrrMaster() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysAddSetModeEvent() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysAddVblankEvent2() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysAddVblankEvent() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysChangePipelineLayout() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysClose() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysConfigureLayout() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysConfigureOutputMode() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysConfigureOutput() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysDeleteVblankEvent2() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysDeleteVblankEvent() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysFloatPort() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysGetBus(int handle) try {
    const int busType = VideoOutDriver::Get().GetBusType(handle);
    return busType < 0 ? VIDEO_OUT_ERROR_INVALID_HANDLE : busType;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutSysGetColorConversionStatus() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysGetCurrentOutputMode() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysGetDeviceInfo() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysGetFlipStatus() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysGetKsvList() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysGetMonitorInfo_() {
    return -1;
}

int APS5_VABI sceVideoOutSysGetOutputStatus() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysGetPipelineStatus() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysGetResolutionStatus2() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysGetResolutionStatus() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysGetVblankStatus2() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysGetVblankStatus() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysGetVideoOutModeByBusSpecifier() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysHdmiMonitorInfoIsMorpheus() {
    NotImplemented_nid_no_patch(__func__);
}

void APS5_VABI sceVideoOutSysInitMode(void* mode) {
    std::array<std::byte, 0x20> bytes{};
    bytes.fill(std::byte{0xFF});
    const std::uint32_t size = 0x20;
    std::memcpy(bytes.data(), &size, sizeof(size));
    if (!GuestBytes(mode).CopyOut(bytes.data(), bytes.size())) {
        throw std::runtime_error("sceVideoOutSysInitMode: VIDEO_OUT_ERROR_INVALID_ADDRESS");
    }
}

int APS5_VABI sceVideoOutSysIsModeS3d(const void* mode) {
    std::uint64_t value = 0;
    if (mode == nullptr || !GuestBytes(static_cast<const std::uint8_t*>(mode) + 0x10).CopyIn(&value, sizeof(value))) return 0;
    return value - 0xA0u < 2u || value == 0xFFFFFFFF81FFFFFFull ? 1 : 0;
}

int APS5_VABI sceVideoOutSysIsOutputSupported() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysIsSupportedByMonitorInfo_() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysIsUserStatusHdr() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysIsUserStatusSystemDefault() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysIsUserStatusVr() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysModeIsHdr(const void* mode) {
    std::uint8_t value = 0;
    if (mode == nullptr || !GuestBytes(static_cast<const std::uint8_t*>(mode) + 6).CopyIn(&value, sizeof(value))) return 0;
    return static_cast<std::uint8_t>(value - 12u) < 6u ? 1 : 0;
}

int APS5_VABI sceVideoOutSysModeIsSystemDefault(const void* mode) {
    return static_cast<int>(~ModeFlags(mode) & 1u);
}

int APS5_VABI sceVideoOutSysModeIsVrLegacy(const void* mode) {
    return (ModeFlags(mode) & 6u) == 6u ? 1 : 0;
}

int APS5_VABI sceVideoOutSysModeIsVrNative(const void* mode) {
    return (ModeFlags(mode) & 6u) == 2u ? 1 : 0;
}

int APS5_VABI sceVideoOutSysModeIsVr(const void* mode) {
    return static_cast<int>((ModeFlags(mode) >> 1) & 1u);
}

int APS5_VABI sceVideoOutSysOpenInternal() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysOpenVrNative() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysReadCrc64() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysReadCrc() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysResetAtGpuReset() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysSetColorMode() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysSetDcePipeMode() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysSetDimmer2() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysSetDimmer() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysSetHdcpEncryption() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysSetHdrMetadata() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysSetOverscanRatio() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysUpdateDisplayParameter() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysUpdatePrivilege() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysUpdateRenderingMode() {
    return 0;
}

int APS5_VABI sceVideoOutUnlockBuffer() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutUnregisterBufferAttribute() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI libSceVideoOutUnknown__minus_5AIEU9_plus_11g_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("-5AIEU9+11g", libSceVideoOutUnknown__minus_5AIEU9_plus_11g_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_0y3VgFMy99k_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("0y3VgFMy99k", libSceVideoOutUnknown_0y3VgFMy99k_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_1r0tse0IXgU_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("1r0tse0IXgU", libSceVideoOutUnknown_1r0tse0IXgU_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_32RkOEsOvQE_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("32RkOEsOvQE", libSceVideoOutUnknown_32RkOEsOvQE_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_3xrSV8U0Hsg_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("3xrSV8U0Hsg", libSceVideoOutUnknown_3xrSV8U0Hsg_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_7ZOVeum_minus_aAg_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("7ZOVeum-aAg", libSceVideoOutUnknown_7ZOVeum_minus_aAg_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_8nnuVJFfTaM_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("8nnuVJFfTaM", libSceVideoOutUnknown_8nnuVJFfTaM_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_99wK8O6hGtY_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("99wK8O6hGtY", libSceVideoOutUnknown_99wK8O6hGtY_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_9ho7J3ihMlg_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("9ho7J3ihMlg", libSceVideoOutUnknown_9ho7J3ihMlg_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_BIfepC2zRH4_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("BIfepC2zRH4", libSceVideoOutUnknown_BIfepC2zRH4_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_Ek7XQBAkFYA_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("Ek7XQBAkFYA", libSceVideoOutUnknown_Ek7XQBAkFYA_nid_no_patch);

int APS5_VABI sceVideoOutDebugReadCrc2() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI libSceVideoOutUnknown_IQMqDChUkMM_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("IQMqDChUkMM", libSceVideoOutUnknown_IQMqDChUkMM_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_InORxXcUzR8_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("InORxXcUzR8", libSceVideoOutUnknown_InORxXcUzR8_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_JDjWoYVTvdk_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("JDjWoYVTvdk", libSceVideoOutUnknown_JDjWoYVTvdk_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_Ji_plus_6MtHGDHU_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("Ji+6MtHGDHU", libSceVideoOutUnknown_Ji_plus_6MtHGDHU_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_LMgBlt8J_plus_8A_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("LMgBlt8J+8A", libSceVideoOutUnknown_LMgBlt8J_plus_8A_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_M4lTPTxoeN0_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("M4lTPTxoeN0", libSceVideoOutUnknown_M4lTPTxoeN0_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_MuM1bZDAvV8_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("MuM1bZDAvV8", libSceVideoOutUnknown_MuM1bZDAvV8_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_N0AyfJuu8_minus_w_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("N0AyfJuu8-w", libSceVideoOutUnknown_N0AyfJuu8_minus_w_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_NyVCSlocu3k_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("NyVCSlocu3k", libSceVideoOutUnknown_NyVCSlocu3k_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_OWn_plus_sZtXKbg_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("OWn+sZtXKbg", libSceVideoOutUnknown_OWn_plus_sZtXKbg_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_P5a32OulZQk_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("P5a32OulZQk", libSceVideoOutUnknown_P5a32OulZQk_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_P96_plus_z_minus_0vEqs_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("P96+z-0vEqs", libSceVideoOutUnknown_P96_plus_z_minus_0vEqs_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_QLfXO66LPcI_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("QLfXO66LPcI", libSceVideoOutUnknown_QLfXO66LPcI_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_RGGakYPkFIo_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("RGGakYPkFIo", libSceVideoOutUnknown_RGGakYPkFIo_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_UW7CnswVJFQ_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("UW7CnswVJFQ", libSceVideoOutUnknown_UW7CnswVJFQ_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_VKBIGfxIuAA_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("VKBIGfxIuAA", libSceVideoOutUnknown_VKBIGfxIuAA_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_Wu_plus_K43K3ToE_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("Wu+K43K3ToE", libSceVideoOutUnknown_Wu_plus_K43K3ToE_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_XGIE4BsuS6A_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("XGIE4BsuS6A", libSceVideoOutUnknown_XGIE4BsuS6A_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_aB6EqO5VB38_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("aB6EqO5VB38", libSceVideoOutUnknown_aB6EqO5VB38_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_d7eh3psk1J8_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("d7eh3psk1J8", libSceVideoOutUnknown_d7eh3psk1J8_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_fWJeR0LHh1s_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("fWJeR0LHh1s", libSceVideoOutUnknown_fWJeR0LHh1s_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_iUybgvm4EPM_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("iUybgvm4EPM", libSceVideoOutUnknown_iUybgvm4EPM_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_l_minus_NHggThj7U_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("l-NHggThj7U", libSceVideoOutUnknown_l_minus_NHggThj7U_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_nrZ1di4tauc_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("nrZ1di4tauc", libSceVideoOutUnknown_nrZ1di4tauc_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_oNJ4gsibB6c_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("oNJ4gsibB6c", libSceVideoOutUnknown_oNJ4gsibB6c_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_pTxsULu4Nh0_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("pTxsULu4Nh0", libSceVideoOutUnknown_pTxsULu4Nh0_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_q9HFykGcuWU_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("q9HFykGcuWU", libSceVideoOutUnknown_q9HFykGcuWU_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_qWRDqFaC9GE_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("qWRDqFaC9GE", libSceVideoOutUnknown_qWRDqFaC9GE_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_tHObJYt1qSM_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("tHObJYt1qSM", libSceVideoOutUnknown_tHObJYt1qSM_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_udcfTO7aAyM_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("udcfTO7aAyM", libSceVideoOutUnknown_udcfTO7aAyM_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_v9gmbZSAovI_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("v9gmbZSAovI", libSceVideoOutUnknown_v9gmbZSAovI_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_vXMpe7Murfc_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("vXMpe7Murfc", libSceVideoOutUnknown_vXMpe7Murfc_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_wKJpFhCTrX0_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("wKJpFhCTrX0", libSceVideoOutUnknown_wKJpFhCTrX0_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_wZI4fmUJMlw_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("wZI4fmUJMlw", libSceVideoOutUnknown_wZI4fmUJMlw_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_xqlbOlrMbBs_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("xqlbOlrMbBs", libSceVideoOutUnknown_xqlbOlrMbBs_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_yGMBA0AKcgQ_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("yGMBA0AKcgQ", libSceVideoOutUnknown_yGMBA0AKcgQ_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_yoK0AjkkBkI_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("yoK0AjkkBkI", libSceVideoOutUnknown_yoK0AjkkBkI_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_ys239q8VgXY_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("ys239q8VgXY", libSceVideoOutUnknown_ys239q8VgXY_nid_no_patch);

}

extern "C" {

int APS5_VABI sceVideoOutSysCursorObtain() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysCursorDisable() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysCursorRelease() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysCursorIsUpdatePending() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysCursorSetPosition() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI videoOutLegacyUnknown_spvjek0G4es_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("spvjek0G4es", videoOutLegacyUnknown_spvjek0G4es_nid_no_patch);

int APS5_VABI sceVideoOutSysCursorEnable() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSetConfigurationMode() {
    NotImplemented_nid_no_patch(__func__);
}

}

extern "C" {

int APS5_VABI libSceVideoOutUnknown__minus_7inAKRfvfE_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("-7inAKRfvfE", libSceVideoOutUnknown__minus_7inAKRfvfE_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_24GHCH4jyzU_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("24GHCH4jyzU", libSceVideoOutUnknown_24GHCH4jyzU_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_9jqDAT2tPAg_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("9jqDAT2tPAg", libSceVideoOutUnknown_9jqDAT2tPAg_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_DFNafp_plus_tWs8_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("DFNafp+tWs8", libSceVideoOutUnknown_DFNafp_plus_tWs8_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_G0FPxnpizUc_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("G0FPxnpizUc", libSceVideoOutUnknown_G0FPxnpizUc_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_JpVPYbAVxRQ_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("JpVPYbAVxRQ", libSceVideoOutUnknown_JpVPYbAVxRQ_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_KEOpdUvfQHQ_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("KEOpdUvfQHQ", libSceVideoOutUnknown_KEOpdUvfQHQ_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_koLWa3yaO_minus_8_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("koLWa3yaO-8", libSceVideoOutUnknown_koLWa3yaO_minus_8_nid_no_patch);

int APS5_VABI sceVideoOutLatencyMeasureSetStartPointAuto() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSetDrrMonitorCapability() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysAddFlipEvent() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysDeleteFlipEvent() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysSetBusTransfer() {
    NotImplemented_nid_no_patch(__func__);
}

}

extern "C" {

int APS5_VABI sceVideoOutDebugLatencyMeasureGetLatestLatency() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutGetHandleByBus() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutPostProcessorAddCallback() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutPostProcessorRemoveCallback() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSetContentDynamicRange(std::uint32_t range, void* record) {
    if (!record) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    std::uint8_t bytes[0x40];
    if (!GuestBytes(record).CopyIn(bytes, sizeof(bytes))) GuestFault_nid_no_patch(__func__);
    if (range > 1 || !ValidContentRecord(bytes)) return VIDEO_OUT_ERROR_INVALID_VALUE;
    auto* field = static_cast<std::uint8_t*>(record) + 4;
    if (!GuestWritable_nid_no_patch(field, 1)) GuestFault_nid_no_patch(__func__);
    const std::uint8_t value = static_cast<std::uint8_t>(range);
    if (!GuestBytes(field).CopyOut(&value, 1)) GuestFault_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceVideoOutSysCursorSetSize() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysGetCursorInfo() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysGetMonitorInfo() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysGetOutputStatusEx() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysOpenPostProcessor() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysSetDrrPeg() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysSetDrrPegRefreshRate() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysSetVrrSetting() {
    NotImplemented_nid_no_patch(__func__);
}

}

extern "C" {

int APS5_VABI libSceVideoOutUnknown__plus_ZuoGRI_plus_U_minus_g_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("+ZuoGRI+U-g", libSceVideoOutUnknown__plus_ZuoGRI_plus_U_minus_g_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_96hq3WwT3DE_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("96hq3WwT3DE", libSceVideoOutUnknown_96hq3WwT3DE_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_B8siTU85n8M_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("B8siTU85n8M", libSceVideoOutUnknown_B8siTU85n8M_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_IkyDS23qu4g_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("IkyDS23qu4g", libSceVideoOutUnknown_IkyDS23qu4g_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_gQwfLPPIZQ8_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("gQwfLPPIZQ8", libSceVideoOutUnknown_gQwfLPPIZQ8_nid_no_patch);

int APS5_VABI libSceVideoOutUnknown_rJmjlPlreu4_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("rJmjlPlreu4", libSceVideoOutUnknown_rJmjlPlreu4_nid_no_patch);

int APS5_VABI sceVideoOutGetFlipStatusNative(int handle, void* status) {
    if (status == nullptr) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    if (!OpenPort(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVideoOutSysLatencyMeasureGetLatestLatency() {
    NotImplemented_nid_no_patch(__func__);
}

}
