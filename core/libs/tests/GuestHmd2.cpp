#include "prx/libSceHmd2/include/Api.hpp"
#include "ProcessParametersFixture.hpp"
#include "prx/libSceAgcDriver/Execution/include/HmdOutput.hpp"
#include "prx/libSceHmd/Hmd.hpp"
#include "prx/libSceHmd2/Hmd2.hpp"
#include "prx/libSceUserService/UserService.hpp"

#include <cerrno>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>

namespace Hmd2 {

}

namespace {

alignas(16) std::array<std::byte, 0x40> process{};

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "HMD2: %s\n", message);
        std::abort();
    }
}

constexpr std::array<std::uint32_t, 4> bufferSetIds{0, 1, 16, ~0u};
constexpr std::array<std::uint64_t, 4> frameIds{0, 1, 0x123456789, ~0ull};

void TestParameterSubmissionWithoutSession() {
    Hmd2::ReprojectionParameter parameter{};
    const std::array<std::uint8_t, 328> layer{};
    const Hmd2::ReprojectionBufferedParameter buffered{};
    for (const std::uint32_t bufferSetId : bufferSetIds) {
        for (const std::uint64_t frameId : frameIds) {
            Require(sceHmd2ReprojectionSetParam(bufferSetId, frameId, nullptr, 0) == Hmd2::VideoOutInvalidAddress, "parameter submission with a null parameter without a reprojection session");
            Require(sceHmd2ReprojectionSetParam(bufferSetId, frameId, &parameter, 0) == Hmd2::VideoOutInvalidIndex, "parameter submission with a zeroed parameter without a reprojection session");
            Require(sceHmd2ReprojectionSetParam(bufferSetId, frameId, &parameter, 1) == Hmd2::VideoOutInvalidIndex, "parameter submission with a nonzero reserved argument without a reprojection session");
            Require(sceHmd2ReprojectionSetParamWithBuffer(bufferSetId, frameId, nullptr, 0) == Hmd2::ParameterNull, "buffered parameter submission with a null parameter without a reprojection session");
            Require(sceHmd2ReprojectionSetParamWithBuffer(bufferSetId, frameId, nullptr, 1) == Hmd2::ParameterNull, "buffered parameter submission with a null parameter and a nonzero reserved argument without a reprojection session");
            Require(sceHmd2ReprojectionSetParamWithBuffer(bufferSetId, frameId, &buffered, 0) == Hmd2::VideoOutInvalidIndex, "buffered parameter submission without a reprojection session");
            Require(sceHmd2ReprojectionSetParamWithBuffer(bufferSetId, frameId, &buffered, 1) == Hmd2::VideoOutInvalidIndex, "buffered parameter submission with a nonzero reserved argument without a reprojection session");
        }
    }
    parameter.layers = reinterpret_cast<const Hmd2::ReprojectionLayer*>(layer.data());
    parameter.layerCount = 1;
    Require(sceHmd2ReprojectionSetParam(16, 1, &parameter, 0) == Hmd2::VideoOutInvalidIndex, "parameter submission with one layer without a reprojection session");
}

void TestLayerHeadPose() {
    namespace Hmd = AgcDriver::Hmd;
    constexpr std::array<float, 7> pose{1.0f, 2.0f, 3.0f, 0.0f, 0.6f, 0.0f, 0.8f};
    alignas(8) std::array<std::uint8_t, 328> layer{};
    std::memcpy(layer.data() + 0x68, pose.data(), sizeof(pose));
    Hmd::SetSession(true);
    Hmd::SetVrMode(true);
    AgcDriverHmdTrackHead_nid_no_patch(true);
    Require(Hmd::RegisterBuffer(0, {0x10000, 0x8000000000000000ull, 64, 64}), "the headset buffer was not registered");
    std::uint64_t frame = 0;
    const auto shown = [&](const void* layers, std::int32_t count) {
        Hmd2::ReprojectionParameter parameter{};
        parameter.layers = static_cast<const Hmd2::ReprojectionLayer*>(layers);
        parameter.layerCount = count;
        ++frame;
        errno = 71;
        Require(sceHmd2ReprojectionSetParam(0, frame, &parameter, 0) == 0 && errno == 71, "parameter submission of a registered buffer set");
        Hmd::Flip(0, frame);
        const auto current = Hmd::Current();
        Require(current.has_value(), "a submitted buffer set is not shown after its flip");
        return current->head;
    };
    const auto head = shown(layer.data(), 1);
    Require(head && std::memcmp(head->position, pose.data(), sizeof(head->position)) == 0 && std::memcmp(head->orientation, pose.data() + 3, sizeof(head->orientation)) == 0, "the head pose is not the one at 0x68 of the first layer");
    Require(!shown(layer.data(), 0), "a head pose was read without a layer");
    Require(!shown(reinterpret_cast<const void*>(std::uintptr_t{0x10}), 1), "an unreadable layer gave a head pose");
    Hmd::UnregisterBuffer(0);
    AgcDriverHmdTrackHead_nid_no_patch(false);
    Hmd::SetVrMode(false);
    Hmd::SetSession(false);
}

void TestCallsWithoutReprojectionSession() {
    TestParameterSubmissionWithoutSession();
    std::array<std::uint8_t, 64> memory;
    memory.fill(0xaa);
    const auto untouched = memory;
    const Hmd2::MirroringParameter mirroring{memory.data(), memory.data() + 32};
    Require(sceHmd2ReprojectionEnableMirroring(nullptr) == Hmd2::ReprojectionNotInitialized, "mirroring with a null parameter without a reprojection session");
    Require(sceHmd2ReprojectionEnableMirroring(&mirroring) == Hmd2::ReprojectionNotInitialized, "mirroring without a reprojection session");
    Require(memory == untouched, "mirroring memory was written without a reprojection session");
    for (const std::uint64_t frameId : frameIds) {
        std::uint64_t time = 0xaaaaaaaaaaaaaaaa;
        Require(sceHmd2ReprojectionGetPredictedDisplayTime(frameId, nullptr) == Hmd2::ReprojectionNotInitialized, "predicted display time into a null output without a reprojection session");
        Require(sceHmd2ReprojectionGetPredictedDisplayTime(frameId, &time) == Hmd2::ReprojectionNotInitialized, "predicted display time without a reprojection session");
        Require(time == 0xaaaaaaaaaaaaaaaa, "predicted display time was written without a reprojection session");
    }
    std::array<std::uint8_t, 0x68> status{};
    status.fill(0xaa);
    const auto statusBefore = status;
    Require(sceHmd2ReprojectionGetStatus(nullptr) == Hmd2::ReprojectionNotInitialized, "status into a null output without a reprojection session");
    Require(sceHmd2ReprojectionGetStatus(reinterpret_cast<Hmd2::ReprojectionStatus*>(status.data())) == Hmd2::ReprojectionNotInitialized, "status without a reprojection session");
    Require(status == statusBefore, "status was written without a reprojection session");
    constexpr std::array<std::uint64_t, 5> flags{0, 1, 1ull << 32, 2, ~0ull};
    for (const std::uint64_t flag : flags) {
        Require(sceHmd2ReprojectionSetRenderConfig(flag, 0, 0) == Hmd2::ReprojectionNotInitialized, "render config without a reprojection session");
        Require(sceHmd2ReprojectionSetRenderConfig(flag, 1, 1) == Hmd2::ReprojectionNotInitialized, "render config with nonzero reserved arguments without a reprojection session");
    }
    for (const std::uint64_t frameId : frameIds) {
        Require(sceHmd2ReprojectionBeginFrame(frameId) == Hmd2::ReprojectionNotInitialized, "begin frame without a reprojection session");
    }
    Require(sceHmd2ReprojectionBeginFrame(0x7fffffffffffffffull) == Hmd2::ReprojectionNotInitialized, "begin frame with the largest signed frame id without a reprojection session");
    Hmd2::MirroringOption option;
    std::memset(&option, 0xaa, sizeof(option));
    const Hmd2::MirroringOption optionBefore = option;
    for (int call = 0; call < 2; ++call) {
        Require(sceHmd2ReprojectionDisableMirroring() == Hmd2::ReprojectionNotInitialized, "disabling mirroring without a reprojection session");
        Require(sceHmd2ReprojectionDisableVrMode() == Hmd2::ReprojectionNotInitialized, "disabling VR mode without a reprojection session");
        Require(sceHmd2ReprojectionSetMirroringOption(nullptr) == Hmd2::ReprojectionNotInitialized, "mirroring option with a null option without a reprojection session");
        Require(sceHmd2ReprojectionSetMirroringOption(&option) == Hmd2::ReprojectionNotInitialized, "mirroring option without a reprojection session");
    }
    Require(std::memcmp(&option, &optionBefore, sizeof(option)) == 0, "mirroring option was written without a reprojection session");
}

void InstallProcessParameters() {
    const std::uint64_t size = process.size();
    const std::uint32_t magic = 0x4942524f;
    std::memcpy(process.data(), &size, sizeof(size));
    std::memcpy(process.data() + 8, &magic, sizeof(magic));
    Require(ProcessParametersFixture::Install(process.data(), process.size()), "process parameters were not installed");
}

void TestNamedCallsBeforeInitialize() {
    Require(sceHmd2SetIpdOffset(1, 0.5f) == 0, "IPD offset before initialization");
    Require(sceHmd2GazeStartUserCalibration() == Hmd2::Error0004, "gaze calibration start before initialization");
    Require(sceHmd2GazeStopUserCalibration() == Hmd2::Error0004, "gaze calibration stop before initialization");
    Require(sceHmd2GazeSetUserCalibrationPoint(Hmd2::CalibrationPoint{}) == Hmd2::Error0004, "gaze calibration point before initialization");
    Require(sceHmd2GazeSetEnabledEye(0) == Hmd2::Error0004, "gaze eye before initialization");
    Require(sceHmd2GazeGetCalibrationData(0, nullptr) == Hmd2::ParameterNull, "gaze calibration data before initialization");
    Require(sceHmd2GazeSetUserCalibrationData(nullptr) == Hmd2::ParameterNull, "gaze user calibration data before initialization");
    Require(sceHmd2GazeObjectSelectionInitialize(nullptr) == Hmd2::ParameterNull, "gaze object selection before initialization");
    Require(sceHmd2GazeObjectSelectionTerminate() == Hmd2::Error002C, "gaze object selection terminate before initialization");
    Require(sceHmd2ReprojectionSetUserEventStart(0, 0) == Hmd2::ReprojectionNotInitialized, "reprojection user event start before initialization");
    Require(sceHmd2ReprojectionSetUserEventEnd(0, 0) == Hmd2::ReprojectionNotInitialized, "reprojection user event end before initialization");
    Require(sceHmd2ReprojectionClearUserEventStart() == Hmd2::ReprojectionNotInitialized, "reprojection user event start clear before initialization");
    Require(sceHmd2ReprojectionClearUserEventEnd() == Hmd2::ReprojectionNotInitialized, "reprojection user event end clear before initialization");
    Require(sceHmd2InternalTrackingOpen() == 0 && sceHmd2InternalTrackingClose() == 0, "tracking open and close before initialization");
    Require(sceHmd2InternalLedDetectorOpen() == 0 && sceHmd2InternalLedDetectorClose() == 0, "LED detector open and close before initialization");
    Require(sceHmd2InternalTrackingStart() == -1 && sceHmd2InternalTrackingStop() == -1, "tracking start and stop before initialization");
    Require(sceHmd2InternalLedDetectorStart() == -1 && sceHmd2InternalLedDetectorStop() == -1, "LED detector start and stop before initialization");
    Require(sceHmd2InternalRegisterVibrationCallback() == 0 && sceHmd2InternalUnregisterVibrationCallback() == 0, "vibration callback register and unregister before initialization");
    Require(sceHmd2InternalPowerEventInitialize() == 0, "power event initialization before initialization");
    Require(sceHmd2InternalDfuOpen() == 0 && sceHmd2InternalDfuClose() == 0, "DFU open and close before initialization");
    Require(sceHmd2InternalCrashReportOpen() == 0 && sceHmd2InternalCrashReportClose() == 0, "crash report open and close before initialization");
    Require(sceHmd2InternalRelocalizerOpen() == 0 && sceHmd2InternalRelocalizerClose() == 0, "relocalizer open and close before initialization");
    Require(sceHmd2InternalImageOpen() == 0 && sceHmd2InternalImageClose() == 0, "image open and close before initialization");
    Require(sceHmd2InternalGenDataOpen() == 0 && sceHmd2InternalGenDataClose() == 0, "generated data open and close before initialization");
    Require(sceHmd2InternalSlamTraceOpen() == 0 && sceHmd2InternalSlamTraceClose() == 0, "SLAM trace open and close before initialization");
    Require(sceHmd2InternalGazeOpen() == 0 && sceHmd2InternalGazeClose() == 0, "gaze open and close before initialization");
    Require(sceHmd2InternalGazeStart() == 0 && sceHmd2InternalGazeStop() == 0, "gaze start and stop before initialization");
}

void TestBeforeInitialize() {
    Hmd2::DeviceInformation info;
    std::memset(&info, 0xcc, sizeof(info));
    Require(sceHmd2GetDeviceInformation(&info) == Hmd2::NotInitialized, "device information before initialization");
    const Hmd2::DeviceInformation cleared{};
    Require(std::memcmp(&info, &cleared, sizeof(info)) == 0, "device information was not cleared before the initialization check");
    Require(sceHmd2GetDeviceInformation(nullptr) == Hmd2::ParameterNull, "null device information before initialization");
    Hmd2::FieldOfView fieldOfView{};
    Require(sceHmd2GetFieldOfViewWithoutHandle(&fieldOfView) == Hmd2::NotInitialized, "field of view before initialization");
    Require(sceHmd2GetFieldOfView(0, &fieldOfView) == Hmd2::InvalidHandle, "field of view of handle 0 before initialization");
    errno = 0;
    Require(sceHmd2GetDeviceInformation(reinterpret_cast<Hmd2::DeviceInformation*>(0x10)) == Hmd2::ParameterNull, "unwritable device info rejects");
    Require(errno == 0, "preserves errno");
    Require(sceHmd2GetDeviceInformationByHandle(0, &info) == Hmd2::NotInitialized, "device information of handle 0 before initialization");
    Require(sceHmd2Open(USER_SERVICE_INITIAL_USER_ID, 0, 0, nullptr) == Hmd2::NotInitialized, "open before initialization");
    Require(sceHmd2Close(0) == Hmd2::NotInitialized, "close before initialization");
    Require(sceHmd2Terminate() == Hmd2::NotInitialized, "terminate before initialization");
    {
        std::uint8_t out[64];
        std::uint64_t words[2];
        Require(Hmd2WriteStateTwo(nullptr) == Hmd2::ParameterNull, "Hmd2WriteStateTwo null before initialization");
        errno = 71;
        Require(Hmd2WriteStateTwo(reinterpret_cast<void*>(0x10)) == Hmd2::ParameterNull && errno == 71, "Hmd2WriteStateTwo unwritable pointer");
        std::memset(out, 0xaa, sizeof out);
        Require(Hmd2WriteStateTwo(out) == 0 && out[0] == 2 && out[1] == 0 && out[4] == 0 && out[5] == 0xaa, "Hmd2WriteStateTwo bytes before initialization");
        Require(Hmd2WriteSize0x2000Align0x100(nullptr, words) == Hmd2::ParameterNull && Hmd2WriteSize0x2000Align0x100(words, nullptr) == Hmd2::ParameterNull, "Hmd2WriteSize0x2000Align0x100 null before initialization");
        errno = 71;
        Require(Hmd2WriteSize0x2000Align0x100(reinterpret_cast<std::uint64_t*>(0x10), words) == Hmd2::ParameterNull && errno == 71, "Hmd2WriteSize0x2000Align0x100 unwritable first pointer");
        errno = 71;
        Require(Hmd2WriteSize0x2000Align0x100(words, reinterpret_cast<std::uint64_t*>(0x10)) == Hmd2::ParameterNull && errno == 71, "Hmd2WriteSize0x2000Align0x100 unwritable second pointer");
        words[0] = words[1] = ~0ull;
        Require(Hmd2WriteSize0x2000Align0x100(words, words + 1) == 0 && words[0] == 0x2000 && words[1] == 0x100, "Hmd2WriteSize0x2000Align0x100 values before initialization");
        Require(Hmd2WriteFourConstants(nullptr) == Hmd2::ParameterNull, "Hmd2WriteFourConstants null before initialization");
        errno = 71;
        Require(Hmd2WriteFourConstants(reinterpret_cast<void*>(0x10)) == Hmd2::ParameterNull && errno == 71, "Hmd2WriteFourConstants unwritable pointer");
        std::memset(out, 0xaa, sizeof out);
        Require(Hmd2WriteFourConstants(out) == 0 && out[0] == 0xe1 && out[15] == 0x3c && out[16] == 0xaa, "Hmd2WriteFourConstants bytes before initialization");
        Require(Hmd2WriteSixHalvesThenInvalidHandle(0, nullptr) == Hmd2::ParameterNull, "Hmd2WriteSixHalvesThenInvalidHandle null before initialization");
        errno = 71;
        Require(Hmd2WriteSixHalvesThenInvalidHandle(0, reinterpret_cast<void*>(0x10)) == Hmd2::ParameterNull && errno == 71, "Hmd2WriteSixHalvesThenInvalidHandle unwritable pointer");
        std::memset(out, 0xaa, sizeof out);
        Require(Hmd2WriteSixHalvesThenInvalidHandle(0, out) == Hmd2::InvalidHandle && out[7] == 0x3f && out[20] == 0x00 && out[23] == 0x3f && out[24] == 0xaa, "Hmd2WriteSixHalvesThenInvalidHandle bytes before initialization");
        Require(Hmd2WriteTwelveHalvesThenInvalidHandle(0, nullptr) == Hmd2::ParameterNull, "Hmd2WriteTwelveHalvesThenInvalidHandle null before initialization");
        errno = 71;
        Require(Hmd2WriteTwelveHalvesThenInvalidHandle(0, reinterpret_cast<void*>(0x10)) == Hmd2::ParameterNull && errno == 71, "Hmd2WriteTwelveHalvesThenInvalidHandle unwritable pointer");
        std::memset(out, 0xaa, sizeof out);
        Require(Hmd2WriteTwelveHalvesThenInvalidHandle(0, out) == Hmd2::InvalidHandle && out[7] == 0x3f && out[31] == 0x3f && out[47] == 0x00 && out[48] == 0xaa, "Hmd2WriteTwelveHalvesThenInvalidHandle bytes before initialization");
        Require(Hmd2SlotUpTo3CheckSecondThirdThenZero(9, nullptr, out) == Hmd2::ParameterNull && Hmd2SlotUpTo3CheckSecondThirdThenZero(0, out, nullptr) == Hmd2::ParameterNull, "Hmd2SlotUpTo3CheckSecondThirdThenZero null before initialization");
        Require(Hmd2SlotUpTo3CheckSecondThirdThenZero(3, out, out) == 0 && Hmd2SlotUpTo3CheckSecondThirdThenZero(4, out, out) == Hmd2::ParameterInvalid && Hmd2SlotUpTo3CheckSecondThirdThenZero(~0ull, out, out) == Hmd2::ParameterInvalid, "Hmd2SlotUpTo3CheckSecondThirdThenZero slots before initialization");
        Require(Hmd2SlotUpTo1ThenError1002(1) == Hmd2::Error1002 && Hmd2SlotUpTo1ThenError1002(2) == Hmd2::ParameterInvalid, "Hmd2SlotUpTo1ThenError1002 before initialization");
        Require(Hmd2SlotUpTo1CheckSecondThenError1002(5, nullptr) == Hmd2::ParameterNull && Hmd2SlotUpTo1CheckSecondThenError1002(0, out) == Hmd2::Error1002 && Hmd2SlotUpTo1CheckSecondThenError1002(2, out) == Hmd2::ParameterInvalid, "Hmd2SlotUpTo1CheckSecondThenError1002 before initialization");
        Require(Hmd2SlotUpTo1ThenMinusOne(1) == -1 && Hmd2SlotUpTo1ThenMinusOne(2) == Hmd2::ParameterInvalid, "Hmd2SlotUpTo1ThenMinusOne before initialization");
        Require(Hmd2SlotUpTo2ThenMinusOne(2) == -1 && Hmd2SlotUpTo2ThenMinusOne(3) == Hmd2::ParameterInvalid, "Hmd2SlotUpTo2ThenMinusOne before initialization");
        Require(Hmd2SlotUpTo2ThenError1002(2) == Hmd2::Error1002 && Hmd2SlotUpTo2ThenError1002(3) == Hmd2::ParameterInvalid, "Hmd2SlotUpTo2ThenError1002 before initialization");
        Require(Hmd2SlotUpTo2ThenError1003(0) == Hmd2::Error1003 && Hmd2SlotUpTo2ThenError1003(16) == Hmd2::ParameterInvalid, "Hmd2SlotUpTo2ThenError1003 before initialization");
        Require(Hmd2SlotUpTo2CheckSecondThenError002C(8, nullptr) == Hmd2::ParameterNull && Hmd2SlotUpTo2CheckSecondThenError002C(2, out) == Hmd2::Error002C && Hmd2SlotUpTo2CheckSecondThenError002C(3, out) == Hmd2::ParameterInvalid, "Hmd2SlotUpTo2CheckSecondThenError002C before initialization");
        Require(Hmd2IndexZeroCheckSecondThenZero(1, nullptr) == Hmd2::ParameterNull && Hmd2IndexZeroCheckSecondThenZero(0, out) == 0 && Hmd2IndexZeroCheckSecondThenZero(1, out) == Hmd2::Error100F, "Hmd2IndexZeroCheckSecondThenZero before initialization");
    }
    const std::uint8_t dummyBytes[16]{};
    const void* dummy = dummyBytes;
    Require(Hmd2CheckFirstThenError0004(dummy) == Hmd2::Error0004, "Hmd2CheckFirstThenError0004 with every pointer present before initialization");
    Require(Hmd2CheckFirstThenError0004(nullptr) == Hmd2::ParameterNull, "Hmd2CheckFirstThenError0004 with pointer 0 null before initialization");
    Require(Hmd2CheckFirstThenZero(dummy) == 0, "Hmd2CheckFirstThenZero with every pointer present before initialization");
    Require(Hmd2CheckFirstThenZero(nullptr) == Hmd2::ParameterNull, "Hmd2CheckFirstThenZero with pointer 0 null before initialization");
    Require(Hmd2CheckFirstThenError1002(dummy) == Hmd2::Error1002, "Hmd2CheckFirstThenError1002 with every pointer present before initialization");
    Require(Hmd2CheckFirstThenError1002(nullptr) == Hmd2::ParameterNull, "Hmd2CheckFirstThenError1002 with pointer 0 null before initialization");
    Require(Hmd2CheckFirstThenMinusOne(dummy) == -1, "Hmd2CheckFirstThenMinusOne with every pointer present before initialization");
    Require(Hmd2CheckFirstThenMinusOne(nullptr) == Hmd2::ParameterNull, "Hmd2CheckFirstThenMinusOne with pointer 0 null before initialization");
    Require(Hmd2CheckFirstTwoThenParameterInvalid(dummy, dummy) == Hmd2::ParameterInvalid, "Hmd2CheckFirstTwoThenParameterInvalid with every pointer present before initialization");
    Require(Hmd2CheckFirstTwoThenParameterInvalid(nullptr, dummy) == Hmd2::ParameterNull, "Hmd2CheckFirstTwoThenParameterInvalid with pointer 0 null before initialization");
    Require(Hmd2CheckFirstTwoThenParameterInvalid(dummy, nullptr) == Hmd2::ParameterNull, "Hmd2CheckFirstTwoThenParameterInvalid with pointer 1 null before initialization");
    Require(Hmd2CheckSecondThenError002C(dummy, dummy) == Hmd2::Error002C, "Hmd2CheckSecondThenError002C with every pointer present before initialization");
    Require(Hmd2CheckSecondThenError002C(dummy, nullptr) == Hmd2::ParameterNull, "Hmd2CheckSecondThenError002C with pointer 1 null before initialization");
    Require(Hmd2CheckFirstThenParameterInvalid(dummy) == Hmd2::ParameterInvalid, "Hmd2CheckFirstThenParameterInvalid with every pointer present before initialization");
    Require(Hmd2CheckFirstThenParameterInvalid(nullptr) == Hmd2::ParameterNull, "Hmd2CheckFirstThenParameterInvalid with pointer 0 null before initialization");
    Require(Hmd2CheckAllSixThenZero(dummy, dummy, dummy, dummy, dummy, dummy) == 0, "Hmd2CheckAllSixThenZero with every pointer present before initialization");
    Require(Hmd2CheckAllSixThenZero(nullptr, dummy, dummy, dummy, dummy, dummy) == Hmd2::ParameterNull, "Hmd2CheckAllSixThenZero with pointer 0 null before initialization");
    Require(Hmd2CheckAllSixThenZero(dummy, nullptr, dummy, dummy, dummy, dummy) == Hmd2::ParameterNull, "Hmd2CheckAllSixThenZero with pointer 1 null before initialization");
    Require(Hmd2CheckAllSixThenZero(dummy, dummy, nullptr, dummy, dummy, dummy) == Hmd2::ParameterNull, "Hmd2CheckAllSixThenZero with pointer 2 null before initialization");
    Require(Hmd2CheckAllSixThenZero(dummy, dummy, dummy, nullptr, dummy, dummy) == Hmd2::ParameterNull, "Hmd2CheckAllSixThenZero with pointer 3 null before initialization");
    Require(Hmd2CheckAllSixThenZero(dummy, dummy, dummy, dummy, nullptr, dummy) == Hmd2::ParameterNull, "Hmd2CheckAllSixThenZero with pointer 4 null before initialization");
    Require(Hmd2CheckAllSixThenZero(dummy, dummy, dummy, dummy, dummy, nullptr) == Hmd2::ParameterNull, "Hmd2CheckAllSixThenZero with pointer 5 null before initialization");
    Require(Hmd2CheckSecondThenParameterInvalid(dummy, dummy) == Hmd2::ParameterInvalid, "Hmd2CheckSecondThenParameterInvalid with every pointer present before initialization");
    Require(Hmd2CheckSecondThenParameterInvalid(dummy, nullptr) == Hmd2::ParameterNull, "Hmd2CheckSecondThenParameterInvalid with pointer 1 null before initialization");
    Require(Hmd2CheckFirstThenError800d0203(dummy) == Hmd2::Error800d0203, "Hmd2CheckFirstThenError800d0203 with every pointer present before initialization");
    Require(Hmd2CheckFirstThenError800d0203(nullptr) == Hmd2::ParameterNull, "Hmd2CheckFirstThenError800d0203 with pointer 0 null before initialization");
    Require(Hmd2CheckFirstThenError1003(dummy) == Hmd2::Error1003, "Hmd2CheckFirstThenError1003 with every pointer present before initialization");
    Require(Hmd2CheckFirstThenError1003(nullptr) == Hmd2::ParameterNull, "Hmd2CheckFirstThenError1003 with pointer 0 null before initialization");
    Require(Hmd2CheckFirstThenError1010(dummy) == Hmd2::Error1010, "Hmd2CheckFirstThenError1010 with every pointer present before initialization");
    Require(Hmd2CheckFirstThenError1010(nullptr) == Hmd2::ParameterNull, "Hmd2CheckFirstThenError1010 with pointer 0 null before initialization");
    Require(Hmd2CheckFirstTwoThenError1002(dummy, dummy) == Hmd2::Error1002, "Hmd2CheckFirstTwoThenError1002 with every pointer present before initialization");
    Require(Hmd2CheckFirstTwoThenError1002(nullptr, dummy) == Hmd2::ParameterNull, "Hmd2CheckFirstTwoThenError1002 with pointer 0 null before initialization");
    Require(Hmd2CheckFirstTwoThenError1002(dummy, nullptr) == Hmd2::ParameterNull, "Hmd2CheckFirstTwoThenError1002 with pointer 1 null before initialization");
    Require(Hmd2CheckFirstTwoThenError1003(dummy, dummy) == Hmd2::Error1003, "Hmd2CheckFirstTwoThenError1003 with every pointer present before initialization");
    Require(Hmd2CheckFirstTwoThenError1003(nullptr, dummy) == Hmd2::ParameterNull, "Hmd2CheckFirstTwoThenError1003 with pointer 0 null before initialization");
    Require(Hmd2CheckFirstTwoThenError1003(dummy, nullptr) == Hmd2::ParameterNull, "Hmd2CheckFirstTwoThenError1003 with pointer 1 null before initialization");
    Require(Hmd2CheckFirstAndThirdThenZero(dummy, dummy, dummy) == 0, "Hmd2CheckFirstAndThirdThenZero with every pointer present before initialization");
    Require(Hmd2CheckFirstAndThirdThenZero(nullptr, dummy, dummy) == Hmd2::ParameterNull, "Hmd2CheckFirstAndThirdThenZero with pointer 0 null before initialization");
    Require(Hmd2CheckFirstAndThirdThenZero(dummy, dummy, nullptr) == Hmd2::ParameterNull, "Hmd2CheckFirstAndThirdThenZero with pointer 2 null before initialization");
    Require(Hmd2CheckFirstAndThirdThenError1003(dummy, dummy, dummy) == Hmd2::Error1003, "Hmd2CheckFirstAndThirdThenError1003 with every pointer present before initialization");
    Require(Hmd2CheckFirstAndThirdThenError1003(nullptr, dummy, dummy) == Hmd2::ParameterNull, "Hmd2CheckFirstAndThirdThenError1003 with pointer 0 null before initialization");
    Require(Hmd2CheckFirstAndThirdThenError1003(dummy, dummy, nullptr) == Hmd2::ParameterNull, "Hmd2CheckFirstAndThirdThenError1003 with pointer 2 null before initialization");
    Require(Hmd2CheckSecondThenInvalidHandle(dummy, dummy) == Hmd2::InvalidHandle, "Hmd2CheckSecondThenInvalidHandle with every pointer present before initialization");
    Require(Hmd2CheckSecondThenInvalidHandle(dummy, nullptr) == Hmd2::ParameterNull, "Hmd2CheckSecondThenInvalidHandle with pointer 1 null before initialization");
    Require(Hmd2CheckSecondThenError1002(dummy, dummy) == Hmd2::Error1002, "Hmd2CheckSecondThenError1002 with every pointer present before initialization");
    Require(Hmd2CheckSecondThenError1002(dummy, nullptr) == Hmd2::ParameterNull, "Hmd2CheckSecondThenError1002 with pointer 1 null before initialization");
    Require(Hmd2BeforeInitializeZero() == 0, "Hmd2BeforeInitializeZero before initialization");
    Require(Hmd2BeforeInitializeNotInitialized() == Hmd2::NotInitialized, "Hmd2BeforeInitializeNotInitialized before initialization");
    Require(Hmd2BeforeInitializeError0004() == Hmd2::Error0004, "Hmd2BeforeInitializeError0004 before initialization");
    Require(Hmd2BeforeInitializeParameterNull() == Hmd2::ParameterNull, "Hmd2BeforeInitializeParameterNull before initialization");
    Require(Hmd2BeforeInitializeParameterInvalid() == Hmd2::ParameterInvalid, "Hmd2BeforeInitializeParameterInvalid before initialization");
    Require(Hmd2BeforeInitializeReprojectionNotInitialized() == Hmd2::ReprojectionNotInitialized, "Hmd2BeforeInitializeReprojectionNotInitialized before initialization");
    Require(Hmd2BeforeInitializeError002C() == Hmd2::Error002C, "Hmd2BeforeInitializeError002C before initialization");
    Require(Hmd2BeforeInitializeError1002() == Hmd2::Error1002, "Hmd2BeforeInitializeError1002 before initialization");
    Require(Hmd2BeforeInitializeError1003() == Hmd2::Error1003, "Hmd2BeforeInitializeError1003 before initialization");
    Require(Hmd2BeforeInitializeMinusOne() == -1, "Hmd2BeforeInitializeMinusOne before initialization");
    Require(Hmd2BeforeInitializeValue0400() == 0x400, "Hmd2BeforeInitializeValue0400 before initialization");
    Require(Hmd2BeforeInitializeValue20000() == 0x20000, "Hmd2BeforeInitializeValue20000 before initialization");
    Require(sceHmd2SetVibration(0, 0) == 0, "vibration of the unopened handle 0 failed");
    TestCallsWithoutReprojectionSession();
}

void TestWithoutHeadset() {
    const std::uint8_t param[16]{};
    Require(sceHmd2Initialize(param) == Hmd::UnsupportedFeature, "initialization without a headset did not fail");
    Require(sceHmd2Initialize(nullptr) == Hmd::UnsupportedFeature, "initialization without a param did not fail as unsupported");
    Require(sceHmd2Open(USER_SERVICE_INITIAL_USER_ID, 0, 0, nullptr) == Hmd2::NotInitialized, "open without a headset did not fail");
    Hmd2::DeviceInformation info;
    Require(sceHmd2GetDeviceInformation(&info) == Hmd2::NotInitialized, "device information without a headset");
    Require(sceHmd2Terminate() == Hmd2::NotInitialized, "terminate after the failed initialization");
    {
        std::uint8_t out[64];
        std::uint64_t words[2];
        Require(Hmd2WriteStateTwo(nullptr) == Hmd2::ParameterNull, "Hmd2WriteStateTwo null after the failed initialization");
        std::memset(out, 0xaa, sizeof out);
        Require(Hmd2WriteStateTwo(out) == 0 && out[0] == 2 && out[1] == 0 && out[4] == 0 && out[5] == 0xaa, "Hmd2WriteStateTwo bytes after the failed initialization");
        Require(Hmd2WriteSize0x2000Align0x100(nullptr, words) == Hmd2::ParameterNull && Hmd2WriteSize0x2000Align0x100(words, nullptr) == Hmd2::ParameterNull, "Hmd2WriteSize0x2000Align0x100 null after the failed initialization");
        words[0] = words[1] = ~0ull;
        Require(Hmd2WriteSize0x2000Align0x100(words, words + 1) == 0 && words[0] == 0x2000 && words[1] == 0x100, "Hmd2WriteSize0x2000Align0x100 values after the failed initialization");
        Require(Hmd2WriteFourConstants(nullptr) == Hmd2::ParameterNull, "Hmd2WriteFourConstants null after the failed initialization");
        std::memset(out, 0xaa, sizeof out);
        Require(Hmd2WriteFourConstants(out) == 0 && out[0] == 0xe1 && out[15] == 0x3c && out[16] == 0xaa, "Hmd2WriteFourConstants bytes after the failed initialization");
        Require(Hmd2WriteSixHalvesThenInvalidHandle(0, nullptr) == Hmd2::ParameterNull, "Hmd2WriteSixHalvesThenInvalidHandle null after the failed initialization");
        std::memset(out, 0xaa, sizeof out);
        Require(Hmd2WriteSixHalvesThenInvalidHandle(0, out) == Hmd2::InvalidHandle && out[7] == 0x3f && out[20] == 0x00 && out[23] == 0x3f && out[24] == 0xaa, "Hmd2WriteSixHalvesThenInvalidHandle bytes after the failed initialization");
        Require(Hmd2WriteTwelveHalvesThenInvalidHandle(0, nullptr) == Hmd2::ParameterNull, "Hmd2WriteTwelveHalvesThenInvalidHandle null after the failed initialization");
        std::memset(out, 0xaa, sizeof out);
        Require(Hmd2WriteTwelveHalvesThenInvalidHandle(0, out) == Hmd2::InvalidHandle && out[7] == 0x3f && out[31] == 0x3f && out[47] == 0x00 && out[48] == 0xaa, "Hmd2WriteTwelveHalvesThenInvalidHandle bytes after the failed initialization");
        Require(Hmd2SlotUpTo3CheckSecondThirdThenZero(9, nullptr, out) == Hmd2::ParameterNull && Hmd2SlotUpTo3CheckSecondThirdThenZero(0, out, nullptr) == Hmd2::ParameterNull, "Hmd2SlotUpTo3CheckSecondThirdThenZero null after the failed initialization");
        Require(Hmd2SlotUpTo3CheckSecondThirdThenZero(3, out, out) == 0 && Hmd2SlotUpTo3CheckSecondThirdThenZero(4, out, out) == Hmd2::ParameterInvalid && Hmd2SlotUpTo3CheckSecondThirdThenZero(~0ull, out, out) == Hmd2::ParameterInvalid, "Hmd2SlotUpTo3CheckSecondThirdThenZero slots after the failed initialization");
        Require(Hmd2SlotUpTo1ThenError1002(1) == Hmd2::Error1002 && Hmd2SlotUpTo1ThenError1002(2) == Hmd2::ParameterInvalid, "Hmd2SlotUpTo1ThenError1002 after the failed initialization");
        Require(Hmd2SlotUpTo1CheckSecondThenError1002(5, nullptr) == Hmd2::ParameterNull && Hmd2SlotUpTo1CheckSecondThenError1002(0, out) == Hmd2::Error1002 && Hmd2SlotUpTo1CheckSecondThenError1002(2, out) == Hmd2::ParameterInvalid, "Hmd2SlotUpTo1CheckSecondThenError1002 after the failed initialization");
        Require(Hmd2SlotUpTo1ThenMinusOne(1) == -1 && Hmd2SlotUpTo1ThenMinusOne(2) == Hmd2::ParameterInvalid, "Hmd2SlotUpTo1ThenMinusOne after the failed initialization");
        Require(Hmd2SlotUpTo2ThenMinusOne(2) == -1 && Hmd2SlotUpTo2ThenMinusOne(3) == Hmd2::ParameterInvalid, "Hmd2SlotUpTo2ThenMinusOne after the failed initialization");
        Require(Hmd2SlotUpTo2ThenError1002(2) == Hmd2::Error1002 && Hmd2SlotUpTo2ThenError1002(3) == Hmd2::ParameterInvalid, "Hmd2SlotUpTo2ThenError1002 after the failed initialization");
        Require(Hmd2SlotUpTo2ThenError1003(0) == Hmd2::Error1003 && Hmd2SlotUpTo2ThenError1003(16) == Hmd2::ParameterInvalid, "Hmd2SlotUpTo2ThenError1003 after the failed initialization");
        Require(Hmd2SlotUpTo2CheckSecondThenError002C(8, nullptr) == Hmd2::ParameterNull && Hmd2SlotUpTo2CheckSecondThenError002C(2, out) == Hmd2::Error002C && Hmd2SlotUpTo2CheckSecondThenError002C(3, out) == Hmd2::ParameterInvalid, "Hmd2SlotUpTo2CheckSecondThenError002C after the failed initialization");
        Require(Hmd2IndexZeroCheckSecondThenZero(1, nullptr) == Hmd2::ParameterNull && Hmd2IndexZeroCheckSecondThenZero(0, out) == 0 && Hmd2IndexZeroCheckSecondThenZero(1, out) == Hmd2::Error100F, "Hmd2IndexZeroCheckSecondThenZero after the failed initialization");
    }
    const std::uint8_t dummyBytes[16]{};
    const void* dummy = dummyBytes;
    Require(Hmd2CheckFirstThenError0004(dummy) == Hmd2::Error0004, "Hmd2CheckFirstThenError0004 with every pointer present after the failed initialization");
    Require(Hmd2CheckFirstThenError0004(nullptr) == Hmd2::ParameterNull, "Hmd2CheckFirstThenError0004 with pointer 0 null after the failed initialization");
    Require(Hmd2CheckFirstThenZero(dummy) == 0, "Hmd2CheckFirstThenZero with every pointer present after the failed initialization");
    Require(Hmd2CheckFirstThenZero(nullptr) == Hmd2::ParameterNull, "Hmd2CheckFirstThenZero with pointer 0 null after the failed initialization");
    Require(Hmd2CheckFirstThenError1002(dummy) == Hmd2::Error1002, "Hmd2CheckFirstThenError1002 with every pointer present after the failed initialization");
    Require(Hmd2CheckFirstThenError1002(nullptr) == Hmd2::ParameterNull, "Hmd2CheckFirstThenError1002 with pointer 0 null after the failed initialization");
    Require(Hmd2CheckFirstThenMinusOne(dummy) == -1, "Hmd2CheckFirstThenMinusOne with every pointer present after the failed initialization");
    Require(Hmd2CheckFirstThenMinusOne(nullptr) == Hmd2::ParameterNull, "Hmd2CheckFirstThenMinusOne with pointer 0 null after the failed initialization");
    Require(Hmd2CheckFirstTwoThenParameterInvalid(dummy, dummy) == Hmd2::ParameterInvalid, "Hmd2CheckFirstTwoThenParameterInvalid with every pointer present after the failed initialization");
    Require(Hmd2CheckFirstTwoThenParameterInvalid(nullptr, dummy) == Hmd2::ParameterNull, "Hmd2CheckFirstTwoThenParameterInvalid with pointer 0 null after the failed initialization");
    Require(Hmd2CheckFirstTwoThenParameterInvalid(dummy, nullptr) == Hmd2::ParameterNull, "Hmd2CheckFirstTwoThenParameterInvalid with pointer 1 null after the failed initialization");
    Require(Hmd2CheckSecondThenError002C(dummy, dummy) == Hmd2::Error002C, "Hmd2CheckSecondThenError002C with every pointer present after the failed initialization");
    Require(Hmd2CheckSecondThenError002C(dummy, nullptr) == Hmd2::ParameterNull, "Hmd2CheckSecondThenError002C with pointer 1 null after the failed initialization");
    Require(Hmd2CheckFirstThenParameterInvalid(dummy) == Hmd2::ParameterInvalid, "Hmd2CheckFirstThenParameterInvalid with every pointer present after the failed initialization");
    Require(Hmd2CheckFirstThenParameterInvalid(nullptr) == Hmd2::ParameterNull, "Hmd2CheckFirstThenParameterInvalid with pointer 0 null after the failed initialization");
    Require(Hmd2CheckAllSixThenZero(dummy, dummy, dummy, dummy, dummy, dummy) == 0, "Hmd2CheckAllSixThenZero with every pointer present after the failed initialization");
    Require(Hmd2CheckAllSixThenZero(nullptr, dummy, dummy, dummy, dummy, dummy) == Hmd2::ParameterNull, "Hmd2CheckAllSixThenZero with pointer 0 null after the failed initialization");
    Require(Hmd2CheckAllSixThenZero(dummy, nullptr, dummy, dummy, dummy, dummy) == Hmd2::ParameterNull, "Hmd2CheckAllSixThenZero with pointer 1 null after the failed initialization");
    Require(Hmd2CheckAllSixThenZero(dummy, dummy, nullptr, dummy, dummy, dummy) == Hmd2::ParameterNull, "Hmd2CheckAllSixThenZero with pointer 2 null after the failed initialization");
    Require(Hmd2CheckAllSixThenZero(dummy, dummy, dummy, nullptr, dummy, dummy) == Hmd2::ParameterNull, "Hmd2CheckAllSixThenZero with pointer 3 null after the failed initialization");
    Require(Hmd2CheckAllSixThenZero(dummy, dummy, dummy, dummy, nullptr, dummy) == Hmd2::ParameterNull, "Hmd2CheckAllSixThenZero with pointer 4 null after the failed initialization");
    Require(Hmd2CheckAllSixThenZero(dummy, dummy, dummy, dummy, dummy, nullptr) == Hmd2::ParameterNull, "Hmd2CheckAllSixThenZero with pointer 5 null after the failed initialization");
    Require(Hmd2CheckSecondThenParameterInvalid(dummy, dummy) == Hmd2::ParameterInvalid, "Hmd2CheckSecondThenParameterInvalid with every pointer present after the failed initialization");
    Require(Hmd2CheckSecondThenParameterInvalid(dummy, nullptr) == Hmd2::ParameterNull, "Hmd2CheckSecondThenParameterInvalid with pointer 1 null after the failed initialization");
    Require(Hmd2CheckFirstThenError800d0203(dummy) == Hmd2::Error800d0203, "Hmd2CheckFirstThenError800d0203 with every pointer present after the failed initialization");
    Require(Hmd2CheckFirstThenError800d0203(nullptr) == Hmd2::ParameterNull, "Hmd2CheckFirstThenError800d0203 with pointer 0 null after the failed initialization");
    Require(Hmd2CheckFirstThenError1003(dummy) == Hmd2::Error1003, "Hmd2CheckFirstThenError1003 with every pointer present after the failed initialization");
    Require(Hmd2CheckFirstThenError1003(nullptr) == Hmd2::ParameterNull, "Hmd2CheckFirstThenError1003 with pointer 0 null after the failed initialization");
    Require(Hmd2CheckFirstThenError1010(dummy) == Hmd2::Error1010, "Hmd2CheckFirstThenError1010 with every pointer present after the failed initialization");
    Require(Hmd2CheckFirstThenError1010(nullptr) == Hmd2::ParameterNull, "Hmd2CheckFirstThenError1010 with pointer 0 null after the failed initialization");
    Require(Hmd2CheckFirstTwoThenError1002(dummy, dummy) == Hmd2::Error1002, "Hmd2CheckFirstTwoThenError1002 with every pointer present after the failed initialization");
    Require(Hmd2CheckFirstTwoThenError1002(nullptr, dummy) == Hmd2::ParameterNull, "Hmd2CheckFirstTwoThenError1002 with pointer 0 null after the failed initialization");
    Require(Hmd2CheckFirstTwoThenError1002(dummy, nullptr) == Hmd2::ParameterNull, "Hmd2CheckFirstTwoThenError1002 with pointer 1 null after the failed initialization");
    Require(Hmd2CheckFirstTwoThenError1003(dummy, dummy) == Hmd2::Error1003, "Hmd2CheckFirstTwoThenError1003 with every pointer present after the failed initialization");
    Require(Hmd2CheckFirstTwoThenError1003(nullptr, dummy) == Hmd2::ParameterNull, "Hmd2CheckFirstTwoThenError1003 with pointer 0 null after the failed initialization");
    Require(Hmd2CheckFirstTwoThenError1003(dummy, nullptr) == Hmd2::ParameterNull, "Hmd2CheckFirstTwoThenError1003 with pointer 1 null after the failed initialization");
    Require(Hmd2CheckFirstAndThirdThenZero(dummy, dummy, dummy) == 0, "Hmd2CheckFirstAndThirdThenZero with every pointer present after the failed initialization");
    Require(Hmd2CheckFirstAndThirdThenZero(nullptr, dummy, dummy) == Hmd2::ParameterNull, "Hmd2CheckFirstAndThirdThenZero with pointer 0 null after the failed initialization");
    Require(Hmd2CheckFirstAndThirdThenZero(dummy, dummy, nullptr) == Hmd2::ParameterNull, "Hmd2CheckFirstAndThirdThenZero with pointer 2 null after the failed initialization");
    Require(Hmd2CheckFirstAndThirdThenError1003(dummy, dummy, dummy) == Hmd2::Error1003, "Hmd2CheckFirstAndThirdThenError1003 with every pointer present after the failed initialization");
    Require(Hmd2CheckFirstAndThirdThenError1003(nullptr, dummy, dummy) == Hmd2::ParameterNull, "Hmd2CheckFirstAndThirdThenError1003 with pointer 0 null after the failed initialization");
    Require(Hmd2CheckFirstAndThirdThenError1003(dummy, dummy, nullptr) == Hmd2::ParameterNull, "Hmd2CheckFirstAndThirdThenError1003 with pointer 2 null after the failed initialization");
    Require(Hmd2CheckSecondThenInvalidHandle(dummy, dummy) == Hmd2::InvalidHandle, "Hmd2CheckSecondThenInvalidHandle with every pointer present after the failed initialization");
    Require(Hmd2CheckSecondThenInvalidHandle(dummy, nullptr) == Hmd2::ParameterNull, "Hmd2CheckSecondThenInvalidHandle with pointer 1 null after the failed initialization");
    Require(Hmd2CheckSecondThenError1002(dummy, dummy) == Hmd2::Error1002, "Hmd2CheckSecondThenError1002 with every pointer present after the failed initialization");
    Require(Hmd2CheckSecondThenError1002(dummy, nullptr) == Hmd2::ParameterNull, "Hmd2CheckSecondThenError1002 with pointer 1 null after the failed initialization");
    Require(Hmd2BeforeInitializeZero() == 0, "Hmd2BeforeInitializeZero after the failed initialization");
    Require(Hmd2BeforeInitializeNotInitialized() == Hmd2::NotInitialized, "Hmd2BeforeInitializeNotInitialized after the failed initialization");
    Require(Hmd2BeforeInitializeError0004() == Hmd2::Error0004, "Hmd2BeforeInitializeError0004 after the failed initialization");
    Require(Hmd2BeforeInitializeParameterNull() == Hmd2::ParameterNull, "Hmd2BeforeInitializeParameterNull after the failed initialization");
    Require(Hmd2BeforeInitializeParameterInvalid() == Hmd2::ParameterInvalid, "Hmd2BeforeInitializeParameterInvalid after the failed initialization");
    Require(Hmd2BeforeInitializeReprojectionNotInitialized() == Hmd2::ReprojectionNotInitialized, "Hmd2BeforeInitializeReprojectionNotInitialized after the failed initialization");
    Require(Hmd2BeforeInitializeError002C() == Hmd2::Error002C, "Hmd2BeforeInitializeError002C after the failed initialization");
    Require(Hmd2BeforeInitializeError1002() == Hmd2::Error1002, "Hmd2BeforeInitializeError1002 after the failed initialization");
    Require(Hmd2BeforeInitializeError1003() == Hmd2::Error1003, "Hmd2BeforeInitializeError1003 after the failed initialization");
    Require(Hmd2BeforeInitializeMinusOne() == -1, "Hmd2BeforeInitializeMinusOne after the failed initialization");
    Require(Hmd2BeforeInitializeValue0400() == 0x400, "Hmd2BeforeInitializeValue0400 after the failed initialization");
    Require(Hmd2BeforeInitializeValue20000() == 0x20000, "Hmd2BeforeInitializeValue20000 after the failed initialization");
    TestCallsWithoutReprojectionSession();
}

}

void SizeQueriesReturnTheConsoleSizes() {
    const auto display = sceHmd2ReprojectionQueryDisplayBufferSizeAlign();
    Require(display.size == 0x6000000 && display.align == 0x10000, "display buffer size");
    const auto seeThrough = sceHmd2ReprojectionQuerySeeThroughBufferSizeAlign();
    Require(seeThrough.size == 0x1106000 && seeThrough.align == 0x100, "see-through buffer size");
    const auto mirroring = sceHmd2ReprojectionGetMirroringDisplayBufferSizeAlign();
    Require(mirroring.size == 0x5FA0000 && mirroring.align == 0x10000, "mirroring display buffer size");
    const auto work = sceHmd2ReprojectionGetMirroringWorkMemorySizeAlign();
    Require(work.size == 0x4000 && work.align == 0x100, "mirroring work memory size");
}

template <typename Call>
bool AnswersNoSession(Call call) {
    try {
        return call() == Hmd2::ReprojectionNotInitialized;
    } catch (const std::exception&) {
        return false;
    }
}

template <typename Call>
bool Throws(Call call) {
    try {
        call();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

void TestGatedCallsInsideReprojectionSession() {
    std::array<std::uint8_t, 64> memory;
    memory.fill(0xaa);
    const Hmd2::MirroringParameter mirroring{memory.data(), memory.data() + 32};
    std::uint64_t time = 0xaaaaaaaaaaaaaaaa;
    Require(!AnswersNoSession([&] { return sceHmd2ReprojectionEnableMirroring(&mirroring); }), "mirroring inside a reprojection session answered as without one");
    Require(!AnswersNoSession([&] { return sceHmd2ReprojectionSetRenderConfig(1, 0, 0); }), "render config inside a reprojection session answered as without one");
    Require(!AnswersNoSession([&] { return sceHmd2ReprojectionSetRenderConfig(1ull << 32, 0, 0); }), "render config with the second accepted bit inside a reprojection session answered as without one");
    const Hmd2::MirroringOption option{};
    Require(!AnswersNoSession([] { return sceHmd2ReprojectionBeginFrame(1); }), "begin frame inside a reprojection session answered as without one");
    Require(!AnswersNoSession([] { return sceHmd2ReprojectionDisableMirroring(); }), "disabling mirroring inside a reprojection session answered as without one");
    Require(!AnswersNoSession([] { return sceHmd2ReprojectionDisableVrMode(); }), "disabling VR mode inside a reprojection session answered as without one");
    Require(!AnswersNoSession([&] { return sceHmd2ReprojectionSetMirroringOption(&option); }), "mirroring option inside a reprojection session answered as without one");
    for (const std::uint64_t frameId : {0ull, 1ull, 0x123456789ull}) {
        Require(sceHmd2ReprojectionGetPredictedDisplayTime(frameId, nullptr) == Hmd2::ParameterNull, "predicted display time into a null output inside a reprojection session");
        Require(sceHmd2ReprojectionGetPredictedDisplayTime(frameId, &time) == static_cast<std::int32_t>(0x8A720019),
            "predicted display time did not report the missing headset inside a reprojection session");
        Require(time == 0xaaaaaaaaaaaaaaaa, "predicted display time was written without a headset");
    }
    Require(sceHmd2ReprojectionSetRenderConfig(0, 1, 1) == Hmd2::ParameterInvalid, "render config with nonzero reserved arguments inside a reprojection session");
    Require(sceHmd2ReprojectionSetRenderConfig(2, 0, 0) == Hmd2::ParameterInvalid, "render config with a bit outside the accepted ones inside a reprojection session");
    Require(sceHmd2ReprojectionSetRenderConfig(1, 1, 0) == Hmd2::ParameterInvalid && sceHmd2ReprojectionSetRenderConfig(1, 0, 1) == Hmd2::ParameterInvalid, "render config with one nonzero reserved argument inside a reprojection session");
    Require(sceHmd2ReprojectionSetRenderConfig(~0ull, 0, 0) == Hmd2::ParameterInvalid && sceHmd2ReprojectionSetRenderConfig(3, 0, 0) == Hmd2::ParameterInvalid, "render config with several bits inside a reprojection session");
    Require(sceHmd2ReprojectionSetParam(0, 0, nullptr, 0) == Hmd2::VideoOutInvalidAddress, "parameter submission with a null parameter inside a reprojection session");
    const Hmd2::ReprojectionParameter parameter{};
    Require(sceHmd2ReprojectionSetParam(16, 0, &parameter, 0) == Hmd2::VideoOutInvalidIndex, "parameter submission of buffer set 16 inside a reprojection session");
    const Hmd2::ReprojectionBufferedParameter buffered{};
    Require(Throws([&] { sceHmd2ReprojectionSetParamWithBuffer(0, 1, &buffered, 0); }), "buffered parameter submission inside a reprojection session did not throw");
    Require(Throws([] { sceHmd2ReprojectionSetParamWithBuffer(16, 0, nullptr, 0); }), "buffered parameter submission with a null parameter inside a reprojection session did not throw");
}

void TestReprojection() {
    Require(sceHmd2ReprojectionSetAllowPositionalReprojection(2) == 0,
            "the positional setting without a session did not succeed");
    Hmd2::SizeAlign early = sceHmd2ReprojectionQueryBufferSizeAlign();
    Require(early.size == Hmd2::ReprojectionPositionalBufferSize + 2 * Hmd2::ReprojectionPositionalBufferSizeStep
                && early.align == Hmd2::ReprojectionPositionalBufferAlign,
            "the positional setting without a session did not change the work-size answer");
    Require(sceHmd2ReprojectionSetAllowPositionalReprojection(6) == Hmd2::ParameterInvalid,
            "a positional setting above the range did not report invalid parameter");
    early = sceHmd2ReprojectionQueryBufferSizeAlign();
    Require(early.size == Hmd2::ReprojectionPositionalBufferSize + 2 * Hmd2::ReprojectionPositionalBufferSizeStep
                && early.align == Hmd2::ReprojectionPositionalBufferAlign,
            "a rejected positional setting did not keep the previous non-zero setting");
    Require(sceHmd2ReprojectionSetAllowPositionalReprojection(0) == 0,
            "clearing the positional setting without a session did not succeed");
    Require(sceHmd2ReprojectionEnableVrMode(Hmd2::OutputMode89_91Hz) == Hmd2::ReprojectionNotInitialized,
            "enabling VR mode without a session");
    Require(sceHmd2ReprojectionSetTiming(3000) == Hmd2::ReprojectionNotInitialized, "setting the timing without a session");
    const Hmd2::SizeAlign sizeAlign = sceHmd2ReprojectionQueryBufferSizeAlign();
    Require(sizeAlign.size == Hmd2::ReprojectionBufferSize && sizeAlign.align == Hmd2::ReprojectionBufferAlign,
            "the reprojection work size did not answer the console's requirement");
    alignas(Hmd2::ReprojectionBufferAlign) static std::uint8_t work[Hmd2::ReprojectionBufferSize]{};
    std::uint8_t display[64]{};
    Hmd2::ReprojectionInitializeParameter initParam{};
    Require(sceHmd2ReprojectionInitialize(nullptr, nullptr) == Hmd2::ParameterNull, "initialization without a param");
    errno = 71;
    Require(sceHmd2ReprojectionInitialize(reinterpret_cast<const Hmd2::ReprojectionInitializeParameter*>(0x10), nullptr) == Hmd2::ParameterNull, "initialization with unmapped param");
    Require(errno == 71, "errno preserved");
    Require(sceHmd2ReprojectionInitialize(&initParam, nullptr) == Hmd2::ParameterNull, "initialization without buffers");
    initParam.workMemory = work;
    Require(sceHmd2ReprojectionInitialize(&initParam, nullptr) == Hmd2::ParameterNull, "initialization without a display memory");
    initParam.displayMemory = display;
    initParam.workMemory = reinterpret_cast<void*>(std::uintptr_t{0x10});
    errno = 71;
    Require(sceHmd2ReprojectionInitialize(&initParam, nullptr) == Hmd2::ParameterNull && errno == 71,
            "initialization with an unwritable work memory did not report a null parameter");
    std::array<std::uint8_t, 0x68> statusAfterFailedInit{};
    Require(sceHmd2ReprojectionGetStatus(reinterpret_cast<Hmd2::ReprojectionStatus*>(statusAfterFailedInit.data())) == Hmd2::ReprojectionNotInitialized,
            "an unwritable work memory left a reprojection session initialized");
    initParam.workMemory = work;
    initParam.timingInterval = 0;
    Require(sceHmd2ReprojectionInitialize(&initParam, nullptr) == 0, "initialization did not succeed");
    const auto* state = reinterpret_cast<const Hmd2::ReprojectionState*>(work);
    Require(state->outputMode == 0 && state->timingUs == 3000, "the initial state did not carry the default timing");
    Require(sceHmd2ReprojectionInitialize(&initParam, nullptr) == Hmd2::ReprojectionAlreadyInitialized, "a second initialization");
    Require(sceHmd2ReprojectionSetTiming(2500) == 0, "setting the timing did not succeed");
    Require(state->timingUs == 2500, "the timing was not recorded in the work memory");
    Require(sceHmd2ReprojectionSetTiming(2001) == 0 && state->timingUs == 2100, "the timing was not rounded up to hundreds");
    Require(sceHmd2ReprojectionSetTiming(2100) == 0 && state->timingUs == 2100,
            "a timing equal to the current setting did not answer zero at once");
    Require(sceHmd2ReprojectionSetTiming(1999) == Hmd2::ParameterInvalid,
            "a timing below the range did not report invalid parameter");
    Require(state->timingUs == 2100, "a rejected timing changed the recorded setting");
    Require(sceHmd2ReprojectionSetTiming(7001) == Hmd2::ParameterInvalid,
            "a timing above the range did not report invalid parameter");
    Require(state->timingUs == 2100, "a rejected upper timing changed the recorded setting");
    Require(sceHmd2ReprojectionSetTiming(2000) == 0 && state->timingUs == 2000, "the range's lower end did not succeed");
    Require(sceHmd2ReprojectionSetTiming(7000) == 0 && state->timingUs == 7000, "the range's upper end did not succeed");
    std::array<std::uint8_t, 0x68> status{};
    status.fill(0xaa);
    Require(sceHmd2ReprojectionGetStatus(nullptr) == Hmd2::ParameterNull, "status into a null output inside a reprojection session");
    errno = EBUSY;
    Require(sceHmd2ReprojectionGetStatus(reinterpret_cast<Hmd2::ReprojectionStatus*>(std::uintptr_t{0x10})) == Hmd2::ParameterNull && errno == EBUSY, "status into unwritable output inside a reprojection session");
    Require(sceHmd2ReprojectionGetStatus(reinterpret_cast<Hmd2::ReprojectionStatus*>(status.data())) == 0, "status inside a reprojection session");
    std::array<std::uint64_t, 4> timestamps{};
    std::memcpy(timestamps.data(), status.data() + 0x28, sizeof(timestamps));
    for (std::size_t index = 0; index < 4; ++index) {
        Require(timestamps[index] != 0xaaaaaaaaaaaaaaaa, "status timestamp was not written");
        if (index > 0) Require(timestamps[index] > timestamps[index - 1], "status timestamps do not advance");
    }
    for (std::size_t index = 0; index < 0x28; ++index) Require(status[index] == 0, "status prefix was not cleared");
    for (std::size_t index = 0x48; index < status.size(); ++index) Require(status[index] == 0, "status suffix was not cleared");
    Require(sceHmd2ReprojectionEnableVrMode(0x2000C) == Hmd2::VideoOutNoDevice, "enabling VR mode did not report no device");
    Require(sceHmd2ReprojectionEnableVrMode(0x2000F) == Hmd2::VideoOutNoDevice, "enabling the second VR mode did not report no device");
    Require(sceHmd2ReprojectionEnableVrMode(0) == Hmd2::VideoOutInvalidValue, "an unknown output mode did not report invalid value");
    Require(state->outputMode == 0, "the output mode changed without a VR runtime");
    Require(sceHmd2ReprojectionSetAllowPositionalReprojection(6) == Hmd2::ParameterInvalid,
            "a positional setting above the range did not report invalid parameter");
    Require(sceHmd2ReprojectionSetAllowPositionalReprojection(0xFF) == Hmd2::ParameterInvalid,
            "an out-of-range positional setting did not report invalid parameter");
    Hmd2::SizeAlign positional = sceHmd2ReprojectionQueryBufferSizeAlign();
    Require(positional.size == Hmd2::ReprojectionBufferSize && positional.align == Hmd2::ReprojectionBufferAlign,
            "a rejected positional setting changed the work-size answer");
    Require(sceHmd2ReprojectionSetAllowPositionalReprojection(2) == 0,
            "the positional setting did not succeed");
    positional = sceHmd2ReprojectionQueryBufferSizeAlign();
    Require(positional.size == Hmd2::ReprojectionPositionalBufferSize + 2 * Hmd2::ReprojectionPositionalBufferSizeStep
                && positional.align == Hmd2::ReprojectionPositionalBufferAlign,
            "the accepted positional setting did not change the work-size answer");
    Require(sceHmd2ReprojectionSetAllowPositionalReprojection(1) == 0,
            "the lowest positional setting did not succeed");
    positional = sceHmd2ReprojectionQueryBufferSizeAlign();
    Require(positional.size == Hmd2::ReprojectionPositionalBufferSize + Hmd2::ReprojectionPositionalBufferSizeStep
                && positional.align == Hmd2::ReprojectionPositionalBufferAlign,
            "the lowest positional work size did not answer the console's requirement");
    Require(sceHmd2ReprojectionSetAllowPositionalReprojection(5) == 0,
            "the highest positional setting did not succeed");
    positional = sceHmd2ReprojectionQueryBufferSizeAlign();
    Require(positional.size == Hmd2::ReprojectionPositionalBufferSize + 5 * Hmd2::ReprojectionPositionalBufferSizeStep
                && positional.align == Hmd2::ReprojectionPositionalBufferAlign,
            "the highest positional work size did not answer the console's requirement");
    Require(sceHmd2ReprojectionSetAllowPositionalReprojection(0) == 0,
            "clearing the positional setting did not succeed");
    const Hmd2::SizeAlign cleared = sceHmd2ReprojectionQueryBufferSizeAlign();
    Require(cleared.size == Hmd2::ReprojectionBufferSize && cleared.align == Hmd2::ReprojectionBufferAlign,
            "clearing the positional setting did not restore the work-size answer");
    TestGatedCallsInsideReprojectionSession();
    AgcDriverHmdSetMonoscopic_nid_no_patch(true);
    Require(sceHmd2ReprojectionTerminate() == 0, "terminate did not succeed");
    TestCallsWithoutReprojectionSession();
    Require(sceHmd2ReprojectionSetTiming(3000) == Hmd2::ReprojectionNotInitialized,
            "setting the timing after terminate");
    Require(sceHmd2ReprojectionEnableVrMode(Hmd2::OutputMode89_91Hz) == Hmd2::ReprojectionNotInitialized,
            "enabling VR mode after terminate");
    Require(sceHmd2ReprojectionInitialize(&initParam, nullptr) == 0, "re-initialization after terminate");
    Require(!AgcDriver::Hmd::Monoscopic(), "a new reprojection session kept the previous monoscopic setting");
    Require(state->outputMode == 0 && state->timingUs == Hmd2::ReprojectionTimingDefault,
            "the re-initialized state carries the default timing");
}

void TestNamedErrorAnswersBeforeInitialize() {
    Require(sceHmd2InternalSetVolume() == Hmd2::Error0004 && sceHmd2InternalResetViewPosition() == Hmd2::Error0004, "volume and view position before initialization");
    Require(sceHmd2InternalClearTrackerFts() == Hmd2::Error0004 && sceHmd2InternalSetSlamCommand() == Hmd2::Error0004, "tracker FTS and SLAM command before initialization");
    Require(sceHmd2InternalDfuStart() == Hmd2::Error0004, "DFU start before initialization");
    Require(sceHmd2InternalDecryptData() == Hmd2::ParameterNull && sceHmd2InternalGetMirroringMode() == Hmd2::ParameterNull, "decrypt and mirroring mode before initialization");
    Require(sceHmd2InternalRelocalizerSetResultData() == Hmd2::ParameterNull && sceHmd2InternalGetFlipInfo() == Hmd2::ParameterNull, "relocalizer result data and flip info before initialization");
    Require(sceHmd2InternalSetPositionResetIcon() == Hmd2::ParameterInvalid && sceHmd2InternalSetPowerOff() == Hmd2::ParameterInvalid, "position reset icon and power off before initialization");
    Require(sceHmd2InternalSetBudgetMode() == Hmd2::ParameterInvalid && sceHmd2InternalSetForceIcon() == Hmd2::ParameterInvalid, "budget mode and force icon before initialization");
    Require(sceHmd2InternalBindDeviceWithUserId() == Hmd2::ParameterInvalid, "device bind by user id before initialization");
    Require(sceHmd2InternalRelocalizerStart() == -1 && sceHmd2InternalRelocalizerStop() == -1, "relocalizer start and stop before initialization");
    Require(sceHmd2InternalImageStart() == -1 && sceHmd2InternalImageStop() == -1, "image start and stop before initialization");
    Require(sceHmd2InternalGenDataStart() == -1 && sceHmd2InternalGenDataStop() == -1, "generated data start and stop before initialization");
    Require(sceHmd2InternalSlamTraceStart() == -1 && sceHmd2InternalSlamTraceStop() == -1, "SLAM trace start and stop before initialization");
}

void TestRemainingNamedHandlersBeforeInitialize() {
    alignas(16) std::uint8_t probe[16384] = {};
    Require(sceHmd2InternalCreateSharedMemory() == 0 && sceHmd2InternalMapSharedMemory() == 0, "shared memory create and map before initialization");
    Require(sceHmd2InternalIsGameVr2d() == 0 && sceHmd2InternalIsMiniAppVr2d() == 0, "game and mini-app VR2D queries before initialization");
    Require(sceHmd2InternalIsCommonDlgVr2d() == 0 && sceHmd2InternalIsCommonDlgMiniAppVr2d() == 0, "common dialog VR2D queries before initialization");
    Require(sceHmd2InternalOpen() == Hmd2::NotInitialized && sceHmd2InternalGetDeviceInformation() == Hmd2::NotInitialized,
            "internal open and device information before initialization");
    Require(sceHmd2InternalGetStatus() == Hmd2::Error0004, "internal status before initialization");

    using FirstPointerCall = std::int32_t(APS5_VABI*)(const void*);
    const FirstPointerCall error0004Calls[] = {sceHmd2GazeGetEnabledEye, sceHmd2InternalDfuCheckAfterPvt, sceHmd2InternalDfuGetStatus,
                                               sceHmd2InternalDfuGetUpdateStatus, sceHmd2InternalGazeReadStatus, sceHmd2InternalGetFwVersion,
                                               sceHmd2InternalGetOpticalParam, sceHmd2InternalGetRequiredPUPVersion, sceHmd2InternalGetSlamCommand,
                                               sceHmd2InternalGetTrackerFtsData, sceHmd2InternalRelocalizerGetVersion,
                                               sceHmd2InternalSetCameraSeeThroughParam, sceHmd2InternalSetHomeCalibration};
    for (FirstPointerCall call : error0004Calls) {
        Require(call(nullptr) == Hmd2::ParameterNull, "a first-pointer export accepted a null argument before initialization");
        Require(call(probe) == Hmd2::Error0004, "a first-pointer export answered differently before initialization");
    }
    const FirstPointerCall zeroCalls[] = {sceHmd2InternalGetFakeLensSeparationDistance, sceHmd2InternalGetVrMode};
    for (FirstPointerCall call : zeroCalls) {
        Require(call(nullptr) == Hmd2::ParameterNull, "a zero-answer export accepted a null argument before initialization");
        Require(call(probe) == 0, "a zero-answer export answered differently before initialization");
    }
    const FirstPointerCall error1002Calls[] = {sceHmd2InternalImageReadData, sceHmd2InternalRelocalizerReadData, sceHmd2InternalRelocalizerReadData2,
                                               sceHmd2InternalRelocalizerReadDataAsync, sceHmd2InternalTrackingReadData, sceHmd2InternalTrackingReadData2};
    for (FirstPointerCall call : error1002Calls) {
        Require(call(nullptr) == Hmd2::ParameterNull, "a read-data export accepted a null argument before initialization");
        Require(call(probe) == Hmd2::Error1002, "a read-data export answered differently before initialization");
    }
    const FirstPointerCall minusOneCalls[] = {sceHmd2InternalImageSetConfig, sceHmd2InternalImageStart2};
    for (FirstPointerCall call : minusOneCalls) {
        Require(call(nullptr) == Hmd2::ParameterNull, "a minus-one export accepted a null argument before initialization");
        Require(call(probe) == -1, "a minus-one export answered differently before initialization");
    }
    Require(sceHmd2InternalImageGetMemoryLayout(nullptr) == Hmd2::ParameterNull && sceHmd2InternalImageGetMemoryLayout(probe) == Hmd2::Error1003,
            "image memory layout before initialization");
    Require(sceHmd2InternalSetVirtualDisplaySize(nullptr) == Hmd2::ParameterNull &&
                sceHmd2InternalSetVirtualDisplaySize(probe) == Hmd2::ParameterInvalid,
            "virtual display size before initialization");

    Require(sceHmd2InternalImageGetFrameData(nullptr, probe) == Hmd2::ParameterNull && sceHmd2InternalImageGetFrameData(probe, nullptr) == Hmd2::ParameterNull &&
                sceHmd2InternalImageGetFrameData(probe, probe) == Hmd2::Error1002,
            "image frame data before initialization");
    Require(sceHmd2InternalImageGetAverageLuminance(nullptr, probe) == Hmd2::ParameterNull &&
                sceHmd2InternalImageGetAverageLuminance(probe, nullptr) == Hmd2::ParameterNull &&
                sceHmd2InternalImageGetAverageLuminance(probe, probe) == Hmd2::Error1003,
            "image average luminance before initialization");
    Require(sceHmd2InternalPushVr2dData(nullptr, probe, probe, probe, probe, probe) == Hmd2::ParameterNull &&
                sceHmd2InternalPushVr2dData(probe, probe, probe, probe, probe, nullptr) == Hmd2::ParameterNull &&
                sceHmd2InternalPushVr2dData(probe, probe, probe, probe, probe, probe) == 0,
            "VR2D data push before initialization");

    Require(sceHmd2InternalLedDetectorSetIrCameraConfigBySlot(0) == -1 && sceHmd2InternalLedDetectorSetIrCameraConfigBySlot(1) == -1 &&
                sceHmd2InternalLedDetectorSetIrCameraConfigBySlot(2) == Hmd2::ParameterInvalid &&
                sceHmd2InternalLedDetectorSetIrCameraConfigBySlot(~0ull) == Hmd2::ParameterInvalid,
            "LED detector IR camera configuration by slot before initialization");
    Require(sceHmd2InternalLedDetectorSetPriorityConfigBySlot(0) == -1 && sceHmd2InternalLedDetectorSetPriorityConfigBySlot(1) == -1 &&
                sceHmd2InternalLedDetectorSetPriorityConfigBySlot(5) == Hmd2::ParameterInvalid,
            "LED detector priority configuration by slot before initialization");
    Require(sceHmd2InternalImageSetConfigBySlot(0) == -1 && sceHmd2InternalImageSetConfigBySlot(2) == -1 &&
                sceHmd2InternalImageSetConfigBySlot(3) == Hmd2::ParameterInvalid,
            "image configuration by slot before initialization");
}

int main() {
    SizeQueriesReturnTheConsoleSizes();
    InstallProcessParameters();
    TestBeforeInitialize();
    TestNamedCallsBeforeInitialize();
    TestNamedErrorAnswersBeforeInitialize();
    TestRemainingNamedHandlersBeforeInitialize();
    TestWithoutHeadset();
    TestLayerHeadPose();
    TestReprojection();
    Require(sceHmd2GazeActivateGazeTracking(0) == 0, "gaze activation before initialization");
    Require(sceHmd2ReprojectionGetCurrentOutput(nullptr) == Hmd2::ReprojectionNotInitialized, "reprojection before initialization");
    Require(sceHmd2SetFieldOfView(nullptr) == Hmd2::ParameterNull, "null field of view");
    std::puts("HMD2 tests passed");
    return 0;
}
