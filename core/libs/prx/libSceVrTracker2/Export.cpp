#include "prx/libSceVrTracker2/include/Api.hpp"
#include "prx/libSceHmd2/libSceHmd2.hpp"
#include "prx/libSceAgcDriver/Execution/include/OpenXrSession.hpp"
#include "prx/libSceAgcDriver/Execution/include/HmdOutput.hpp"
#include <array>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

static_assert(sizeof(VrTracker2InitializeParameter) == 72);
static_assert(offsetof(VrTracker2InitializeParameter, threadAffinityMasks) == 16);
static_assert(offsetof(VrTracker2InitializeParameter, workMemory) == 32);
static_assert(offsetof(VrTracker2InitializeParameter, coordinateSystem) == 52);
static_assert(offsetof(VrTracker2InitializeParameter, reserved) == 58);
static_assert(sizeof(VrTracker2MemoryParameter) == 32);
static_assert(sizeof(VrTracker2MemoryRequirement) == 32);

static_assert(sizeof(VrTracker2LegacyParameter12) == 12);
static_assert(sizeof(VrTracker2LegacyParameter20) == 20);

static_assert(sizeof(VrTracker2MeshRequirement) == 16);
static_assert(sizeof(VrTracker2Pose) == 32);
static_assert(offsetof(VrTracker2Pose, orientation) == 16);

struct VrTracker2LegacyResultParameter {
    std::uint32_t size;
    std::int32_t deviceHandle;
    std::uint32_t reserved;
    std::uint8_t padding[4];
    std::uint64_t timestamp;
    std::uint32_t userTag;
    std::uint8_t padding2[4];
};

static_assert(sizeof(VrTracker2ResultParameter) == 48);
static_assert(offsetof(VrTracker2ResultParameter, timestamp) == 16);
static_assert(offsetof(VrTracker2ResultParameter, userTag) == 32);
static_assert(sizeof(VrTracker2LegacyResultParameter) == 32);
static_assert(offsetof(VrTracker2LegacyResultParameter, userTag) == 24);

static_assert(sizeof(VrTracker2BoundaryGeometry) == 3080);
static_assert(offsetof(VrTracker2BoundaryGeometry, points) == 8);
static_assert(sizeof(VrTracker2OrientedBoundingBox) == 80);
static_assert(offsetof(VrTracker2OrientedBoundingBox, transform) == 4);
static_assert(offsetof(VrTracker2OrientedBoundingBox, extents) == 68);

namespace {

constexpr std::int32_t SCE_OK = 0;
constexpr std::int32_t VR_TRACKER2_ERROR_NOT_INITIALIZED = static_cast<std::int32_t>(0x8A740001u);
constexpr std::int32_t VR_TRACKER2_ERROR_ALREADY_INITIALIZED = static_cast<std::int32_t>(0x8A740002u);
constexpr std::int32_t VR_TRACKER2_ERROR_INVALID_ARGUMENT = static_cast<std::int32_t>(0x8A740006u);

constexpr std::uint32_t TrackerMode = 0;
constexpr std::uint32_t SystemTrackingMode = 1000;
constexpr std::uint32_t SystemClientMode = 1001;
constexpr std::uint32_t MinimumWorkMemoryAlignment = 0x10000;
constexpr std::int32_t MinimumThreadPriority = 256;
constexpr std::int32_t MaximumThreadPriority = 767;
constexpr std::uint64_t TrackerAffinityLimit = 0x2000;
constexpr std::uint64_t SystemAffinityMask = 0xEA00;
constexpr std::uint32_t OptionModeSdkVersion = 0x7000000;

std::atomic<std::uint32_t> state{0};
constexpr std::uint32_t HeadsetReady = 2;
constexpr std::int32_t HeadHandle = 0x0e010000;
constexpr std::array<std::int32_t, 2> ControllerHandles{0x40, 0x41};
constexpr std::size_t ResultBytes = 0x1a8;
constexpr std::size_t PoseBlock = 0x40;
constexpr std::size_t FirstPose = 0x60;
std::atomic<std::uint32_t> coordinateSystem{0};

std::int32_t NotReady(const char* function) {
    if (state.load() == HeadsetReady) NotImplemented_nid_no_patch(function);
    return VR_TRACKER2_ERROR_NOT_INITIALIZED;
}

std::int32_t Recenter(std::int32_t deviceHandle) {
    if (state.load() != HeadsetReady) return VR_TRACKER2_ERROR_NOT_INITIALIZED;
    if (deviceHandle == HeadHandle) AgcDriverHmdRecenter_nid_no_patch();
    return SCE_OK;
}

std::uint32_t WorkMemorySize(std::uint32_t mode) {
    if (mode == SystemTrackingMode) return 7u << 20;
    if (mode == SystemClientMode) return 3u << 20;
    return 32u << 20;
}

std::int32_t ValidateMode(std::uint32_t mode) {
    if (mode == SystemTrackingMode || mode == SystemClientMode) NotImplemented_nid_no_patch("sceVrTracker2Initialize: application category of a system mode");
    return mode == TrackerMode ? SCE_OK : VR_TRACKER2_ERROR_INVALID_ARGUMENT;
}

bool PriorityAllowed(std::int32_t priority) {
    return priority >= MinimumThreadPriority && priority <= MaximumThreadPriority;
}

bool AffinityAllowed(std::uint32_t mode, std::uint64_t mask) {
    if (mode == TrackerMode) return mask < TrackerAffinityLimit;
    return (mask & ~SystemAffinityMask) == 0;
}

bool OptionModeAllowed(std::int8_t optionMode) {
    if (optionMode == -1 || optionMode == 0) return true;
    return optionMode == 1 && ApplicationCompiledSdkVersion() >= OptionModeSdkVersion;
}

class InitializeSession {
public:
    std::int32_t OpenTracking() {
        return track(sceHmd2InternalTrackingOpen(), trackingOpened);
    }

    std::int32_t StartTracking() {
        return track(sceHmd2InternalTrackingStart(), trackingStarted);
    }

    std::int32_t OpenLedDetector() {
        return track(sceHmd2InternalLedDetectorOpen(), ledDetectorOpened);
    }

    std::int32_t StartLedDetector() {
        return track(sceHmd2InternalLedDetectorStart(), ledDetectorStarted);
    }

    void Rollback() {
        if (ledDetectorStarted) sceHmd2InternalLedDetectorStop();
        if (ledDetectorOpened) sceHmd2InternalLedDetectorClose();
        if (trackingStarted) sceHmd2InternalTrackingStop();
        if (trackingOpened) sceHmd2InternalTrackingClose();
        state.store(0);
    }

    std::int32_t Abort(std::int32_t result) {
        Rollback();
        return result;
    }

private:
    static std::int32_t track(std::int32_t result, bool& done) {
        done = result == SCE_OK;
        return result;
    }

    bool trackingOpened = false;
    bool trackingStarted = false;
    bool ledDetectorOpened = false;
    bool ledDetectorStarted = false;
};

bool ClearWorkMemory(void* workMemory, std::size_t size) {
    const auto address = reinterpret_cast<std::uintptr_t>(workMemory);
    if (address == 0 || size > UINTPTR_MAX - address) return false;
    static constexpr std::array<std::byte, 0x10000> zeros{};
    for (std::size_t done = 0; done < size;) {
        const std::size_t step = std::min(zeros.size(), size - done);
        if (!GuestCopyOut_nid_no_patch(reinterpret_cast<void*>(address + done), zeros.data(), step)) return false;
        done += step;
    }
    return true;
}

std::int32_t ClearThenReportNotInitialized(void* output, std::size_t size) {
    if (output == nullptr) return VR_TRACKER2_ERROR_INVALID_ARGUMENT;
    const std::array<std::byte, 24> cleared{};
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(output, cleared.data(), size);
    errno = savedErrno;
    if (!copied) return VR_TRACKER2_ERROR_INVALID_ARGUMENT;
    return VR_TRACKER2_ERROR_NOT_INITIALIZED;
}

}

static_assert(sizeof(VrTracker2RelativePoseResult) == 64);

static_assert(sizeof(VrTracker2ScalarResult) == 8);
static_assert(sizeof(VrTracker2TrackingOptions) == 28);
static_assert(offsetof(VrTracker2TrackingOptions, vector) == 16);
static_assert(sizeof(VrTracker2TrackingOptionsResult) == 40);
static_assert(offsetof(VrTracker2TrackingOptionsResult, position) == 28);

static_assert(sizeof(VrTracker2ModeParameter) == 12);
static_assert(sizeof(VrTracker2DiagnosticText) == 3072);

static_assert(offsetof(VrTracker2CameraFrame, pixels) == 24);
static_assert(offsetof(VrTracker2CameraFrame, bufferIndex) == 32);
static_assert(sizeof(VrTracker2CameraFrame) == 40);

static_assert(sizeof(VrTracker2SpatialQueryResult) == 36);
static_assert(offsetof(VrTracker2SpatialQueryResult, vectors) == 8);
static_assert(offsetof(VrTracker2SpatialQueryResult, value) == 32);

static_assert(sizeof(VrTracker2CoordinateResultParameter) == 56);
static_assert(offsetof(VrTracker2CoordinateResultParameter, parameter) == 8);
static_assert(sizeof(VrTracker2BoundaryFitResult) == 20);
static_assert(sizeof(VrTracker2VectorResult) == 16);

extern "C" {

std::int32_t APS5_VABI sceVrTracker2Finalize() {
    std::uint32_t expected = HeadsetReady;
    if (!state.compare_exchange_strong(expected, 0)) return VR_TRACKER2_ERROR_NOT_INITIALIZED;
    AgcDriverHmdTrackHead_nid_no_patch(false);
    return SCE_OK;
}

std::int32_t APS5_VABI sceVrTracker2GetCoordinateSystem(std::uint32_t* system) {
    if (state.load() != HeadsetReady) return VR_TRACKER2_ERROR_NOT_INITIALIZED;
    if (system == nullptr) return VR_TRACKER2_ERROR_INVALID_ARGUMENT;
    const std::uint32_t value = coordinateSystem;
    return GuestCopyOut_nid_no_patch(system, &value, sizeof(value)) ? SCE_OK : VR_TRACKER2_ERROR_INVALID_ARGUMENT;
}

std::int32_t APS5_VABI sceVrTracker2GetPlayAreaBoundaryGeometry(VrTracker2BoundaryGeometry* geometry) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2GetPlayAreaOrientedBoundingBox(VrTracker2OrientedBoundingBox* box) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2GetResult(const VrTracker2ResultParameter* parameter, VrTracker2Result* result) {
    if (state.load() != HeadsetReady) return VR_TRACKER2_ERROR_NOT_INITIALIZED;
    if (parameter == nullptr || result == nullptr) return VR_TRACKER2_ERROR_INVALID_ARGUMENT;
    VrTracker2ResultParameter request{};
    const int savedErrno = errno;
    const bool copiedRequest = GuestCopyIn_nid_no_patch(&request, parameter, sizeof(request));
    errno = savedErrno;
    if (!copiedRequest) return VR_TRACKER2_ERROR_INVALID_ARGUMENT;
    std::array<std::byte, ResultBytes> out{};
    const auto put = [&](std::size_t offset, const void* data, std::size_t size) { std::memcpy(out.data() + offset, data, size); };
    float poses[21] = {};
    AgcDriverHmdController controller{};
    const bool controllerHandle = request.deviceHandle == ControllerHandles[0] || request.deviceHandle == ControllerHandles[1];
    if (controllerHandle && AgcDriverHmdController_nid_no_patch(request.deviceHandle == ControllerHandles[0] ? 0 : 1, &controller) && controller.tracked != 0) {
        const std::uint32_t tracked = 2;
        const std::uint32_t valid = 1;
        const std::uint32_t quality = 100;
        const std::uint64_t timestamp = request.timestamp;
        put(0x0c, &tracked, sizeof(tracked));
        put(0x10, &timestamp, sizeof(timestamp));
        put(0x18, &valid, sizeof(valid));
        put(0x1c, &quality, sizeof(quality));
        put(0x20, &quality, sizeof(quality));
        for (std::size_t block = 0; block < 5; ++block) {
            put(FirstPose + block * PoseBlock, controller.grip, 3 * sizeof(float));
            put(FirstPose + block * PoseBlock + 0x10, controller.grip + 3, 4 * sizeof(float));
        }
    } else if (request.deviceHandle == HeadHandle && AgcDriverHmdHeadPoses_nid_no_patch(poses)) {
        const std::uint32_t tracked = 2;
        const std::uint32_t valid = 1;
        const std::uint32_t quality = 100;
        const std::uint64_t timestamp = request.timestamp;
        put(0x0c, &tracked, sizeof(tracked));
        put(0x10, &timestamp, sizeof(timestamp));
        put(0x18, &valid, sizeof(valid));
        put(0x1c, &quality, sizeof(quality));
        put(0x20, &quality, sizeof(quality));
        const int source[5] = {0, 1, 2, 1, 2};
        for (int block = 0; block < 5; ++block) {
            const float* pose = poses + source[block] * 7;
            put(FirstPose + block * PoseBlock, pose, 3 * sizeof(float));
            put(FirstPose + block * PoseBlock + 0x10, pose + 3, 4 * sizeof(float));
        }
    }
    const bool copied = GuestCopyOut_nid_no_patch(result, out.data(), out.size());
    errno = savedErrno;
    return copied ? SCE_OK : VR_TRACKER2_ERROR_INVALID_ARGUMENT;
}

std::int32_t APS5_VABI sceVrTracker2LocateCoordinateSystem(std::uint32_t coordinateSystem, VrTracker2CoordinateLocation* location) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2RegisterDevice(std::uint32_t deviceType, std::int32_t deviceHandle) {
    if (state.load() != HeadsetReady) return VR_TRACKER2_ERROR_NOT_INITIALIZED;
    if (deviceHandle == HeadHandle) AgcDriverHmdTrackHead_nid_no_patch(true);
    return SCE_OK;
}

std::int32_t APS5_VABI sceVrTracker2ResetLocalCoordinate(std::int32_t deviceHandle) {
    return Recenter(deviceHandle);
}

std::int32_t APS5_VABI sceVrTracker2SetCoordinateSystem(std::uint32_t system) {
    if (state.load() != HeadsetReady) return VR_TRACKER2_ERROR_NOT_INITIALIZED;
    coordinateSystem = system;
    return SCE_OK;
}

std::int32_t APS5_VABI sceVrTracker2UnregisterDevice(std::int32_t deviceHandle) {
    if (state.load() != HeadsetReady) return VR_TRACKER2_ERROR_NOT_INITIALIZED;
    if (deviceHandle == HeadHandle) AgcDriverHmdTrackHead_nid_no_patch(false);
    return SCE_OK;
}

std::int32_t APS5_VABI sceVrTracker2QueryMemory(const VrTracker2MemoryParameter* parameter, VrTracker2MemoryRequirement* requirement) {
    if (parameter == nullptr || requirement == nullptr) return VR_TRACKER2_ERROR_INVALID_ARGUMENT;
    VrTracker2MemoryParameter localParam{};
    const int savedErrnoParam = errno;
    const bool copiedParam = GuestCopyIn_nid_no_patch(&localParam, parameter, sizeof(localParam));
    errno = savedErrnoParam;
    if (!copiedParam) return VR_TRACKER2_ERROR_INVALID_ARGUMENT;
    if (localParam.size != sizeof(VrTracker2MemoryParameter)) return VR_TRACKER2_ERROR_INVALID_ARGUMENT;
    if (localParam.mode == SystemTrackingMode || localParam.mode == SystemClientMode) {
        if (ApplicationCompiledSdkVersion() < 0x1000000) return VR_TRACKER2_ERROR_INVALID_ARGUMENT;
    } else if (localParam.mode != TrackerMode) {
        return VR_TRACKER2_ERROR_INVALID_ARGUMENT;
    }
    const std::uint32_t memorySize = WorkMemorySize(localParam.mode);
    for (const auto value : localParam.reserved)
        if (value != 0) return VR_TRACKER2_ERROR_INVALID_ARGUMENT;
    const VrTracker2MemoryRequirement req{sizeof(VrTracker2MemoryRequirement), memorySize, 64u << 10, {}};
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(requirement, &req, sizeof(req));
    errno = savedErrno;
    if (!copied) return VR_TRACKER2_ERROR_INVALID_ARGUMENT;
    return SCE_OK;
}

std::int32_t APS5_VABI sceVrTracker2Initialize(const VrTracker2InitializeParameter* parameter) {
    if (parameter == nullptr) return VR_TRACKER2_ERROR_INVALID_ARGUMENT;
    VrTracker2InitializeParameter localParam{};
    const int savedErrnoParam = errno;
    const bool copiedParam = GuestCopyIn_nid_no_patch(&localParam, parameter, sizeof(localParam));
    errno = savedErrnoParam;
    if (!copiedParam || localParam.size != sizeof(VrTracker2InitializeParameter)) return VR_TRACKER2_ERROR_INVALID_ARGUMENT;
    const std::uint32_t mode = localParam.mode;
    if (const std::int32_t result = ValidateMode(mode); result != SCE_OK) return result;
    if (localParam.workMemory == nullptr) return VR_TRACKER2_ERROR_INVALID_ARGUMENT;
    if (localParam.workMemorySize < WorkMemorySize(mode)) return VR_TRACKER2_ERROR_INVALID_ARGUMENT;
    if (localParam.workMemoryAlignment < MinimumWorkMemoryAlignment) return VR_TRACKER2_ERROR_INVALID_ARGUMENT;
    for (const auto value : localParam.reserved)
        if (value != 0) return VR_TRACKER2_ERROR_INVALID_ARGUMENT;
    for (const auto priority : localParam.threadPriorities)
        if (!PriorityAllowed(priority)) return VR_TRACKER2_ERROR_INVALID_ARGUMENT;
    for (const auto mask : localParam.threadAffinityMasks)
        if (!AffinityAllowed(mode, mask)) return VR_TRACKER2_ERROR_INVALID_ARGUMENT;
    std::uint32_t expected = 0;
    if (!state.compare_exchange_strong(expected, 1)) return VR_TRACKER2_ERROR_ALREADY_INITIALIZED;
    if (AgcDriverOpenXrSessionActive_nid_no_patch()) {
        if (!OptionModeAllowed(localParam.optionMode)) {
            state.store(0);
            return VR_TRACKER2_ERROR_INVALID_ARGUMENT;
        }
        coordinateSystem = localParam.coordinateSystem;
        state.store(HeadsetReady);
        return SCE_OK;
    }
    InitializeSession session;
    if (mode == TrackerMode && !ClearWorkMemory(localParam.workMemory, WorkMemorySize(mode)))
        return session.Abort(VR_TRACKER2_ERROR_INVALID_ARGUMENT);
    if (mode != SystemClientMode) {
        if (!OptionModeAllowed(localParam.optionMode)) return session.Abort(VR_TRACKER2_ERROR_INVALID_ARGUMENT);
        if (const std::int32_t result = session.OpenTracking(); result != SCE_OK) return session.Abort(result);
        if (const std::int32_t result = session.StartTracking(); result != SCE_OK) return session.Abort(result);
        if (const std::int32_t result = session.OpenLedDetector(); result != SCE_OK) return session.Abort(result);
        if (const std::int32_t result = session.StartLedDetector(); result != SCE_OK) return session.Abort(result);
    }
    session.Rollback();
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

std::int32_t APS5_VABI sceVrTracker2LocateCoordinateSystemEx(std::uint32_t firstCoordinateSystem, std::uint32_t secondCoordinateSystem, VrTracker2RelativePoseResult* result) {
    return NotReady(__func__);
}

APS5_EXPORT("SgunslIO-C0", VrTracker2GetDiagnosticResult);
std::int32_t APS5_VABI VrTracker2GetDiagnosticResult(VrTracker2DiagnosticResult* result) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2SetSlamConfig(const VrTracker2TrackingOptions* options) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2GetSlamConfig(VrTracker2TrackingOptionsResult* result) {
    return NotReady(__func__);
}

APS5_EXPORT("y79S3-zrJKg", VrTracker2GetExtendedResult);
std::int32_t APS5_VABI VrTracker2GetExtendedResult(VrTracker2ExtendedResult* result) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2GetSlamResult(const VrTracker2ResultParameter* parameter, VrTracker2CompositePoseResult* result) {
    return NotReady(__func__);
}

APS5_EXPORT("UfUYgiT7VK0", VrTracker2GetCounter);
std::int32_t APS5_VABI VrTracker2GetCounter(std::uint64_t* counter, std::uint32_t selector) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2SetControllerConfig(const VrTracker2TrackingConfiguration* configuration) {
    return NotReady(__func__);
}

APS5_EXPORT("H2Mnx7gz4ac", VrTracker2NotInitialized);
std::int32_t APS5_VABI sceVrTracker2GetControllerConfig(VrTracker2TrackingConfiguration* configuration) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2GetControllerImage(VrTracker2CameraImages* images) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2IrGetDebugRawImage(void* image, std::uint32_t size, std::uint32_t* frameId) {
    return NotReady(__func__);
}

APS5_EXPORT("qnCmEbUGqWY", VrTracker2GetDiagnosticText);
std::int32_t APS5_VABI VrTracker2GetDiagnosticText(VrTracker2DiagnosticText* text) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2GetIrTrackerResult(VrTracker2SensorFrame* frame) {
    return NotReady(__func__);
}

APS5_EXPORT("80IxOn8swIA", VrTracker2NotInitialized);
std::int32_t APS5_VABI sceVrTracker2GetPlayAreaResult(VrTracker2TrackingStatus* status) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2GetPlayAreaData(VrTracker2BoundaryParameter* parameter) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2SetPlayAreaData(const VrTracker2BoundaryParameter* parameter) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2SetPlayAreaConfig(const VrTracker2ModeParameter* parameter) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2GetPlayAreaConfig(VrTracker2ScalarResult* result) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2SetRelocalizerConfig(const VrTracker2LegacyParameter12* parameter) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2GetRelocalizerConfig(const VrTracker2LegacyParameter20* parameter) {
    return NotReady(__func__);
}

APS5_EXPORT("73zcxAFawYk", VrTracker2NotInitialized);
APS5_EXPORT("vegrWFNiQwc", VrTracker2NotInitialized);
APS5_EXPORT("6r01IawmypA", VrTracker2NotInitialized);
APS5_EXPORT("zeof7sF2fqE", VrTracker2UnsupportedCoordinateOperation);
std::int32_t APS5_VABI VrTracker2UnsupportedCoordinateOperation(const VrTracker2UnsupportedCoordinateParameter* parameter) {
    return NotReady(__func__);
}

APS5_EXPORT("Z0rfHOHQV1w", VrTracker2NotInitialized);
APS5_EXPORT("4l7x+uy3dWw", VrTracker2NotInitialized);
APS5_EXPORT("ZXlt-Xb3da4", VrTracker2NotInitialized);
APS5_EXPORT("BSwAdB3GM3o", VrTracker2NotInitialized);
APS5_EXPORT("9ATuhVfn9Dw", VrTracker2NotInitialized);
APS5_EXPORT("wjmVbmf58rE", VrTracker2NotInitialized);
APS5_EXPORT("4+B+TcHEHks", VrTracker2NotInitialized);
APS5_EXPORT("cjDz4kYJKTw", VrTracker2NotInitialized);
APS5_EXPORT("BjVg0fKV9VA", VrTracker2NotInitialized);
APS5_EXPORT("oDV5j-2Luic", VrTracker2NotInitialized);
APS5_EXPORT("t+86o9sCZ-Y", VrTracker2AcquireCameraFrame);
std::int32_t APS5_VABI VrTracker2AcquireCameraFrame(std::uint32_t selector, VrTracker2CameraFrame* frame) {
    return NotReady(__func__);
}
;
APS5_EXPORT("TIpYP35JzUs", VrTracker2AcquireCameraFrameWithMetadata);
std::int32_t APS5_VABI VrTracker2AcquireCameraFrameWithMetadata(std::uint32_t selector, VrTracker2CameraFrame* frame, VrTracker2CameraFrameMetadata* metadata) {
    return NotReady(__func__);
}
;
APS5_EXPORT("LrSc+KuxIkg", VrTracker2ReleaseCameraFrame);
std::int32_t APS5_VABI VrTracker2ReleaseCameraFrame(const VrTracker2CameraFrame* frame) {
    return NotReady(__func__);
}
;
APS5_EXPORT("Ur+M5wy+QBY", VrTracker2SetScalarOption);
std::int32_t APS5_VABI VrTracker2SetScalarOption(float value) {
    return NotReady(__func__);
}
;
APS5_EXPORT("OvKC351Udqo", VrTracker2GetScalarOption);
std::int32_t APS5_VABI VrTracker2GetScalarOption(float* value) {
    return NotReady(__func__);
}
;
APS5_EXPORT("LQV4nz6wteY", VrTracker2NotInitialized);
APS5_EXPORT("x0pGthEwf88", VrTracker2NotInitialized);
std::int32_t APS5_VABI sceVrTracker2SetCoordinateSystemEx(std::uint32_t coordinateSystem) {
    return NotReady(__func__);
}
;
std::int32_t APS5_VABI sceVrTracker2GetCoordinateSystemEx(std::uint32_t* coordinateSystem) {
    return NotReady(__func__);
}
;
std::int32_t APS5_VABI sceVrTracker2ResetLocalCoordinateEx(std::int32_t deviceHandle) {
    return Recenter(deviceHandle);
}

std::int32_t APS5_VABI sceVrTracker2ResetLocalCoordinateWithPose(const sceVrTracker2ResetLocalCoordinateWithPoseParameter* parameter) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2CheckPointIsInsidePlayAreaBoundary(const float* position, VrTracker2SpatialQueryResult* result) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2CheckDeviceIsInsidePlayAreaBoundary(std::int32_t deviceHandle, VrTracker2SpatialQueryResult* result) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2GetPlayAreaOrientedBoundingBoxEx(VrTracker2OrientedBoundingBox* bounds) {
    return NotReady(__func__);
}

APS5_EXPORT("ZwnIsDe1eNE", VrTracker2GetDeviceState);
std::int32_t APS5_VABI VrTracker2GetDeviceState(std::int32_t deviceHandle, std::int32_t* state) {
    return NotReady(__func__);
}

APS5_EXPORT("B2vw+s-0Dfo", VrTracker2GetDeviceCalibrationStatus);
std::int32_t APS5_VABI VrTracker2GetDeviceCalibrationStatus(std::int32_t deviceHandle, VrTracker2DeviceCalibrationStatus* status) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2SetPlayAreaData2(std::int32_t deviceHandle, std::int32_t selector, const VrTracker2DeviceBoundaryParameter* parameter) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2GetPlayAreaData2(std::int32_t deviceHandle, std::int32_t selector, VrTracker2DeviceBoundaryParameter* parameter) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2SetCurrentPlayAreaId(std::int32_t deviceHandle, std::int32_t selector) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2GetCurrentPlayAreaId(std::int32_t deviceHandle, std::int32_t* state) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2InitializeMap(std::int32_t deviceHandle, const float* parameter) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2GetResultForPlayAreaEx(const VrTracker2CoordinateResultParameter* parameter, VrTracker2ExtendedTrackingResult* result) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2GetResultForPlayArea(const VrTracker2ResultParameter* parameter, VrTracker2ExtendedTrackingResult* result) {
    return NotReady(__func__);
}

APS5_EXPORT("a1kWSTYGBxg", VrTracker2FitBoundary);
std::int32_t APS5_VABI VrTracker2FitBoundary(const VrTracker2BoundaryGeometry* boundary, VrTracker2BoundaryFitResult* result) {
    return NotReady(__func__);
}

APS5_EXPORT("zUwxBEKr3fc", VrTracker2FitBoundaryWithBounds);
std::int32_t APS5_VABI VrTracker2FitBoundaryWithBounds(const VrTracker2BoundaryGeometry* boundary, VrTracker2OrientedBoundingBox* firstBounds, VrTracker2OrientedBoundingBox* secondBounds, VrTracker2BoundaryFitResult* result) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2GetHeadPosFromEye(std::int32_t deviceHandle, VrTracker2VectorResult* result) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2GetPlayAreaInformation(VrTracker2RuntimeStatus* status) {
    return NotReady(__func__);
}

APS5_EXPORT("wwbt4s8cbMQ", VrTracker2GetTrackingFlags);
std::int32_t APS5_VABI VrTracker2GetTrackingFlags(bool* active, std::uint8_t* flags) {
    return NotReady(__func__);
}

APS5_EXPORT("eGxBJ0IolOA", VrTracker2GetDiagnosticState);
std::int32_t APS5_VABI VrTracker2GetDiagnosticState(VrTracker2DiagnosticState* state) {
    return NotReady(__func__);
}

APS5_EXPORT("9BaFhspHF+E", VrTracker2GetExtendedDiagnosticState);
std::int32_t APS5_VABI VrTracker2GetExtendedDiagnosticState(VrTracker2ExtendedDiagnosticState* state) {
    return NotReady(__func__);
}

APS5_EXPORT("lb9q5nJ4vzk", VrTracker2GetSensorDiagnostics);
std::int32_t APS5_VABI VrTracker2GetSensorDiagnostics(VrTracker2SensorDiagnostics* diagnostics) {
    return NotReady(__func__);
}

APS5_EXPORT("ZsD1-thjXS4", VrTracker2GetDeviceDiagnostics);
std::int32_t APS5_VABI VrTracker2GetDeviceDiagnostics(VrTracker2DeviceDiagnostics* diagnostics) {
    return NotReady(__func__);
}

APS5_EXPORT("QdHQnM0XICI", VrTracker2GetTimingDiagnostics);
std::int32_t APS5_VABI VrTracker2GetTimingDiagnostics(VrTracker2TimingDiagnostics* diagnostics) {
    return NotReady(__func__);
}

APS5_EXPORT("Ek4WMOvwv6g", VrTracker2GetMapConfiguration);
std::int32_t APS5_VABI VrTracker2GetMapConfiguration(VrTracker2MapConfiguration* configuration) {
    return NotReady(__func__);
}

APS5_EXPORT("W1YAO6G+hNc", VrTracker2SetMapConfiguration);
std::int32_t APS5_VABI VrTracker2SetMapConfiguration(const VrTracker2MapConfiguration* configuration) {
    return NotReady(__func__);
}

APS5_EXPORT("HAJB7irjl+0", VrTracker2GetMapStatus);
std::int32_t APS5_VABI VrTracker2GetMapStatus(VrTracker2MapStatus* status) {
    return NotReady(__func__);
}

APS5_EXPORT("x2mN50nKScs", VrTracker2NotInitialized);
APS5_EXPORT("cCKExge5d3A", VrTracker2NotInitialized);
APS5_EXPORT("gn6e5I4g9bw", VrTracker2NotInitialized);
APS5_EXPORT("OYTKt9diFOY", VrTracker2NotInitialized);
APS5_EXPORT("loU5lT92Zrw", VrTracker2NotInitialized);
std::int32_t APS5_VABI sceVrTracker2GetRawCameraMesh(VrTracker2MeshVertex* vertices, std::uint16_t* indices, std::uint32_t format) {
    return NotReady(__func__);
}

APS5_EXPORT("oOLE62H66z0", VrTracker2GetMapScalar);
std::int32_t APS5_VABI VrTracker2GetMapScalar(float* value, const VrTracker2MapData* data) {
    return NotReady(__func__);
}

APS5_EXPORT("MHekhnRBKAw", VrTracker2GetTimedPose);
std::int32_t APS5_VABI VrTracker2GetTimedPose(VrTracker2TimedPoseResult* result, std::uint64_t timestamp, std::uint64_t userTag) {
    return NotReady(__func__);
}

APS5_EXPORT("JnSmj+5E8WY", VrTracker2GetMapData);
std::int32_t APS5_VABI VrTracker2GetMapData(VrTracker2MapData* data, std::uint32_t size) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2GetNearObjectDepth(float* value) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI SceVrTracker2DepthCubeMapUpdate(const VrTracker2ImageFrame* frame) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI SceVrTracker2DepthCubeMapGetData(VrTracker2ImagePoseResult* result) {
    return NotReady(__func__);
}

APS5_EXPORT("DsOfryhbm4U", VrTracker2GetSensorSummary);
std::int32_t APS5_VABI VrTracker2GetSensorSummary(VrTracker2SensorSummary* summary) {
    return NotReady(__func__);
}

std::int32_t APS5_VABI VrTracker2NotInitialized() {
    return NotReady(__func__);
}

std::int32_t APS5_VABI sceVrTracker2GetControllerTraceResult() {
    return NotReady(__func__);
}
std::int32_t APS5_VABI sceVrTracker2RemoveMap() {
    return NotReady(__func__);
}
std::int32_t APS5_VABI sceVrTracker2RefineMap() {
    return NotReady(__func__);
}
std::int32_t APS5_VABI sceVrTracker2ActivateMap() {
    return NotReady(__func__);
}

APS5_EXPORT("XknY0IDcOwU", VrTracker2ClearWideResult);
std::int32_t APS5_VABI VrTracker2ClearWideResult(void* result) {
    return ClearThenReportNotInitialized(result, 24);
}

std::int32_t APS5_VABI sceVrTracker2GetRelocalizerResult(void* result) {
    return ClearThenReportNotInitialized(result, 16);
}

std::int32_t APS5_VABI sceVrTracker2GetMapQuality(const void* first, const void* second) {
    (void)first;
    return second == nullptr ? VR_TRACKER2_ERROR_INVALID_ARGUMENT : VR_TRACKER2_ERROR_NOT_INITIALIZED;
}

APS5_EXPORT("QyZvFyf-QEk", VrTracker2Accept);
APS5_EXPORT("fTYZOZepkqE", VrTracker2Accept);
std::int32_t APS5_VABI VrTracker2Accept() {
    return SCE_OK;
}

std::int32_t APS5_VABI SceVrTracker2DepthCubeMapInit(void* output) {
    const auto address = reinterpret_cast<std::uintptr_t>(output);
    if (output == nullptr || address > UINTPTR_MAX - 4) APS5_INVALID_ARG_EX;
    std::array<std::uint8_t, 12> bytes{};
    const std::uint32_t first = 0xC000;
    const std::uint32_t second = 0;
    const std::uint16_t third = 0x40;
    std::memcpy(bytes.data(), &first, sizeof first);
    std::memcpy(bytes.data() + 4, &second, sizeof second);
    std::memcpy(bytes.data() + 8, &third, sizeof third);
    std::memcpy(bytes.data() + 10, &third, sizeof third);
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(reinterpret_cast<void*>(address + 4), bytes.data(), bytes.size());
    errno = savedErrno;
    if (!copied) APS5_INVALID_ARG_EX;
    return SCE_OK;
}

APS5_EXPORT("IB0qcDVu8vU", VrTracker2ClearWord);
std::int32_t APS5_VABI VrTracker2ClearWord(void* output) {
    if (output == nullptr) APS5_INVALID_ARG_EX;
    const std::uint32_t zero = 0;
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(output, &zero, sizeof(zero));
    errno = savedErrno;
    if (!copied) APS5_INVALID_ARG_EX;
    return SCE_OK;
}

APS5_EXPORT("jRmuXjsknsI", VrTracker2Unknown01);
std::int32_t APS5_VABI VrTracker2Unknown01(VrTracker2CalibrationResult* result, std::uint32_t capacity) {
    NotImplemented_nid_no_patch("jRmuXjsknsI");
    return 0;
}

std::int32_t APS5_VABI sceVrTracker2GetRawCameraMeshSize(VrTracker2MeshRequirement* requirement, std::uint32_t format) {
    return NotReady(__func__);
}

APS5_EXPORT("9R6W33Au4B4", VrTracker2Unknown03);
std::int32_t APS5_VABI VrTracker2Unknown03(std::uint32_t mode, void* output, std::size_t capacity, std::size_t* writtenSize) {
    NotImplemented_nid_no_patch("9R6W33Au4B4");
    return 0;
}

APS5_EXPORT("O8ZkTFtvUL4", VrTracker2Unknown04);
std::int32_t APS5_VABI VrTracker2Unknown04(const VrTracker2ResultParameter* parameter, VrTracker2Result* result) {
    NotImplemented_nid_no_patch("O8ZkTFtvUL4");
    return 0;
}

APS5_EXPORT("940WPg+WwIk", VrTracker2Unknown05);
std::int32_t APS5_VABI VrTracker2Unknown05(VrTracker2Pose* pose, std::uint64_t coordinateId) {
    NotImplemented_nid_no_patch("940WPg+WwIk");
    return 0;
}

APS5_EXPORT("oZDm1bynCaA", VrTracker2Unknown06);
std::int32_t APS5_VABI VrTracker2Unknown06(const VrTracker2TelemetryData* data) {
    NotImplemented_nid_no_patch("oZDm1bynCaA");
    return 0;
}

APS5_EXPORT("U1VYczwqukY", VrTracker2Unknown07);
std::int32_t APS5_VABI VrTracker2Unknown07(const VrTracker2PoseParameter* parameter, VrTracker2PoseResult* result) {
    NotImplemented_nid_no_patch("U1VYczwqukY");
    return 0;
}

}
