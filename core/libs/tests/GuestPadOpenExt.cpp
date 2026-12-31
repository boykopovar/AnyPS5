#include "SceTypes.hpp"
#include "GuardedBuffer.hpp"
#include "prx/libScePad/include/Pad.hpp"
#include "prx/libScePad/include/PadState.hpp"
#include <array>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <source_location>
#include <thread>
#include <vector>

namespace {

constexpr int kInvalidArg = static_cast<int>(0x80920001u);
constexpr int kInvalidHandle = static_cast<int>(0x80920003u);
constexpr int kAlreadyOpened = static_cast<int>(0x80920004u);
constexpr int kNotInitialized = static_cast<int>(0x80920005u);
constexpr int kDeviceNotConnected = static_cast<int>(0x80920007u);
constexpr int kNoHandle = static_cast<int>(0x80920008u);
constexpr int kNotPermitted = static_cast<int>(0x80920101u);
constexpr int kInvalidBufferLength = static_cast<int>(0x80920102u);
constexpr int kInvalidReportId = static_cast<int>(0x80920104u);
constexpr int kInvalidUserId = static_cast<int>(0x809b0001u);
constexpr int kUser = 0x10000000;
constexpr int kPort1User = 0x10000001;
constexpr std::uint8_t kFill = 0x5a;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "guest_pad_open_ext: check failed at line %u\n", location.line());
    std::fflush(stderr);
    std::abort();
}

PadData RestRecord() {
    PadData data{};
    data.left_stick_x = data.left_stick_y = data.right_stick_x = data.right_stick_y = 0x80;
    data.orientation_w = 1.0f;
    data.acceleration_y = 1.0f;
    return data;
}

void RequireExtHandle(int handle, std::source_location location = std::source_location::current()) {
    Require(handle >= PAD_EXT_HANDLE && handle < PAD_EXT_HANDLE + PAD_EXT_HANDLE_COUNT, location);
}

void RequireRest(const PadData& data) {
    const PadData rest = RestRecord();
    Require(std::memcmp(&data, &rest, sizeof(data)) == 0);
}

template <typename Call>
void RequireReportCall(Call call, int handle, int status) {
    std::array<std::uint8_t, 0x40> report{};
    const auto invoke = [&](std::uint8_t id, bool buffer, std::uint64_t size) {
        report.fill(kFill);
        const int result = call(handle, id, buffer ? report.data() : nullptr, size);
        for (const std::uint8_t byte : report) Require(byte == kFill);
        return result;
    };
    Require(invoke(0x30, false, 0) == kInvalidArg);
    Require(invoke(0x30, false, 0x40) == kInvalidArg);
    Require(invoke(0x00, false, 0x41) == kInvalidArg);
    Require(invoke(0x30, true, 0x41) == kInvalidBufferLength);
    Require(invoke(0x00, true, 0x41) == kInvalidBufferLength);
    for (const std::uint8_t id : {std::uint8_t{0x00}, std::uint8_t{0x2f}, std::uint8_t{0x50}, std::uint8_t{0xff}}) {
        Require(invoke(id, true, 0) == kInvalidReportId);
        Require(invoke(id, true, 0x40) == kInvalidReportId);
    }
    for (const std::uint8_t id : {std::uint8_t{0x30}, std::uint8_t{0x31}, std::uint8_t{0x4e}, std::uint8_t{0x4f}}) {
        Require(invoke(id, true, 0) == status);
        Require(invoke(id, true, 1) == status);
        Require(invoke(id, true, 0x40) == status);
    }
}

void RequireReport(int handle, int status) {
    RequireReportCall([](int h, std::uint8_t id, void* data, std::uint64_t size) {
        return scePadGetFeatureReport(h, id, data, static_cast<std::size_t>(size));
    }, handle, status);
    RequireReportCall([](int h, std::uint8_t id, const void* data, std::uint64_t size) {
        return scePadSetFeatureReport(h, id, data, static_cast<std::size_t>(size));
    }, handle, status);
    RequireReportCall([](int h, std::uint8_t id, const void* data, std::uint64_t size) {
        return scePadOutputReport(h, id, data, size);
    }, handle, status);
}

void RequireRestReadExt(int handle) {
    std::array<std::uint8_t, 0x100> bytes{};
    bytes.fill(kFill);
    Require(scePadReadExt(handle, nullptr, 1) == kInvalidArg);
    Require(scePadReadExt(handle, reinterpret_cast<PadDataExtended*>(bytes.data()), 0) == kInvalidArg);
    Require(scePadReadExt(handle, reinterpret_cast<PadDataExtended*>(bytes.data()), 65) == kInvalidArg);
    Require(scePadReadExt(handle, reinterpret_cast<PadDataExtended*>(bytes.data()), 2) == 1);
    const PadData rest = RestRecord();
    Require(std::memcmp(bytes.data(), &rest, sizeof(rest)) == 0);
    for (std::size_t index = sizeof(rest); index < bytes.size(); ++index) Require(bytes[index] == kFill);
}

void RequireRestReads(int handle) {
    PadData data;
    std::memset(&data, kFill, sizeof(data));
    Require(scePadReadState(handle, &data) == PAD_OK);
    RequireRest(data);
    std::array<PadData, 2> samples{};
    std::memset(samples.data(), kFill, sizeof(samples));
    Require(scePadRead_nid_postfix(handle, samples.data(), 2) == 1);
    RequireRest(samples[0]);
    Require(samples[1].buttons == 0x5a5a5a5au);
}

void TestBeforeInitialization(const std::uint8_t* valid, GuardedBuffer& prefix) {
    for (const int type : {PAD_PORT_TYPE_STANDARD, PAD_PORT_TYPE_SPECIAL}) {
        Require(scePadOpenExt(kUser, type, 0, valid) == kNotInitialized);
        Require(scePadOpenExt(kUser, type, 0, nullptr) == kNotInitialized);
        Require(scePadOpenExt(kUser, type, 1, valid) == kNotInitialized);
        Require(scePadOpenExt(kUser, type, 0, prefix.At(6)) == kNotInitialized);
        Require(scePadOpenExt(kUser, type, 0, prefix.At(7)) == kNotInitialized);
    }
    for (const int type : {1, PAD_PORT_TYPE_VR_FIRST, PAD_PORT_TYPE_VR_FIRST + 1, PAD_PORT_TYPE_REMOTE, -1}) {
        Require(scePadOpenExt(kUser, type, 0, valid) == kNotInitialized);
    }
    Require(scePadOpenExt(kUser, PAD_PORT_TYPE_STANDARD, 0, reinterpret_cast<const void*>(0x10)) == kNotInitialized);
}

void TestValidation(const std::array<std::uint8_t, 16>& valid, GuardedBuffer& prefix) {
    for (const int type : {1, PAD_PORT_TYPE_VR_FIRST, PAD_PORT_TYPE_VR_FIRST + 1, PAD_PORT_TYPE_REMOTE, -1}) {
        Require(scePadOpenExt(kUser, type, 0, valid.data()) == kInvalidArg);
    }
    for (const int type : {PAD_PORT_TYPE_STANDARD, PAD_PORT_TYPE_SPECIAL}) {
        Require(scePadOpenExt(kUser, type, 0, nullptr) == kInvalidArg);
        Require(scePadOpenExt(kUser, type, 1, valid.data()) == kInvalidArg);
        Require(scePadOpenExt(kUser, type, -1, valid.data()) == kInvalidArg);
        std::array<std::uint8_t, 16> reversed = valid;
        reversed[2] = 0x35;
        reversed[3] = 0x12;
        reversed[4] = 0x34;
        reversed[5] = 0x12;
        Require(scePadOpenExt(kUser, type, 0, reversed.data()) == kInvalidArg);
        std::array<std::uint8_t, 16> invalid = valid;
        for (const int kind : {4, 255}) {
            invalid[6] = static_cast<std::uint8_t>(kind);
            Require(scePadOpenExt(kUser, type, 0, invalid.data()) == kInvalidArg);
        }
        errno = 71;
        Require(scePadOpenExt(kUser, type, 0, prefix.At(6)) == kInvalidArg);
        Require(errno == 71);
        errno = 71;
        Require(scePadOpenExt(kUser, type, 0, reinterpret_cast<const void*>(0x10)) == kInvalidArg);
        Require(errno == 71);
    }
    Require(scePadOpenExt(0, PAD_PORT_TYPE_STANDARD, 0, valid.data()) == kInvalidArg);
    Require(scePadOpenExt(kUser + PAD_MAX_CONTROLLERS, PAD_PORT_TYPE_STANDARD, 0, valid.data()) == kInvalidArg);
    Require(scePadOpenExt(-1, PAD_PORT_TYPE_SPECIAL, 0, valid.data()) == kInvalidUserId);
    Require(scePadOpenExt(0, PAD_PORT_TYPE_SPECIAL, 0, valid.data()) == kNoHandle);
    Require(scePadOpenExt(PAD_USER_ID_SYSTEM, PAD_PORT_TYPE_REMOTE, 0, valid.data()) == kInvalidArg);
}

void TestStandardExtHandle(const std::array<std::uint8_t, 16>& valid, GuardedBuffer& prefix) {
    errno = 71;
    const int readOnlyExt = scePadOpenExt(kUser, PAD_PORT_TYPE_SPECIAL, 0, prefix.At(7));
    RequireExtHandle(readOnlyExt);
    Require(errno == 71);
    Require(scePadClose_nid_postfix(readOnlyExt) == PAD_OK);
    const std::array<std::uint8_t, 7> acrossSignBit{0, 0, 0xff, 0x7f, 0, 0x80, 1};
    const std::array<std::uint8_t, 16> acrossByteBoundary{0, 0, 0xff, 0, 0, 1, 2};
    std::array<std::uint8_t, 9> unaligned{};
    std::memcpy(unaligned.data() + 1, valid.data(), 7);
    for (const std::uint8_t* param : {acrossSignBit.data(), acrossByteBoundary.data(), static_cast<const std::uint8_t*>(unaligned.data() + 1)}) {
        const int handle = scePadOpenExt(kUser, PAD_PORT_TYPE_SPECIAL, 0, param);
        RequireExtHandle(handle);
        Require(scePadClose_nid_postfix(handle) == PAD_OK);
    }
    for (std::uint8_t kind = 0; kind <= 3; ++kind) {
        std::array<std::uint8_t, 7> prefixBytes{};
        std::memcpy(prefixBytes.data(), valid.data(), prefixBytes.size());
        prefixBytes[6] = kind;
        const int handle = scePadOpenExt(kPort1User, PAD_PORT_TYPE_STANDARD, 0, prefixBytes.data());
        RequireExtHandle(handle);
        Require(scePadClose_nid_postfix(handle) == PAD_OK);
    }
    PadSetPortConnected_nid_postfix(1, false);
    const int ext = scePadOpenExt(kPort1User, PAD_PORT_TYPE_STANDARD, 0, valid.data());
    RequireExtHandle(ext);
    Require(ext != PAD_HANDLE_BASE + 1);
    Require(scePadOpenExt(kPort1User, PAD_PORT_TYPE_STANDARD, 0, valid.data()) == kAlreadyOpened);
    Require(scePadGetHandle(kPort1User, PAD_PORT_TYPE_STANDARD, 0) == kNoHandle);
    Require(scePadIsValidHandle(ext, PAD_PORT_TYPE_STANDARD));
    Require(!scePadIsValidHandle(ext, PAD_PORT_TYPE_SPECIAL));
    RequireRestReads(ext);
    RequireRestReadExt(ext);
    RequireReport(ext, kDeviceNotConnected);
    PadControllerInformation info{};
    std::memset(&info, kFill, sizeof(info));
    Require(scePadGetControllerInformation(ext, &info) == PAD_OK);
    Require(!info.connected);
    Require(info.connectedCount == 0);
    Require(info.touchPadInfo.resolution.x == kTouchPadWidth);
    std::int32_t controllerType = -1;
    Require(scePadGetControllerType(ext, &controllerType) == PAD_OK);
    Require(controllerType == PAD_CONTROLLER_TYPE_UNKNOWN);
    int busType = -1;
    Require(scePadGetControllerBusType(ext, &busType) == kDeviceNotConnected);
    Require(busType == -1);
    GuardedBuffer output;
    output.NoAccess();
    errno = 71;
    Require(scePadReadExt(ext, reinterpret_cast<PadDataExtended*>(output.Front()), 1) == kInvalidArg);
    Require(errno == 71);
    GuardedBuffer page;
    PadData* end = reinterpret_cast<PadData*>(page.At(sizeof(PadData)));
    Require(scePadReadExt(ext, reinterpret_cast<PadDataExtended*>(end), 1) == 1);
    RequireRest(*end);
    errno = 71;
    Require(scePadReadExt(ext, reinterpret_cast<PadDataExtended*>(page.At(1)), 1) == kInvalidArg);
    Require(errno == 71);
    std::array<std::uint8_t, 16> otherVendor = valid;
    otherVendor[0] ^= 0x01;
    std::array<std::uint8_t, 16> otherProduct = valid;
    otherProduct[4] ^= 0x01;
    std::array<std::uint8_t, 16> otherKind = valid;
    otherKind[6] = 1;
    for (const int other : {
             scePadOpenExt(kPort1User, PAD_PORT_TYPE_STANDARD, 0, otherVendor.data()),
             scePadOpenExt(kPort1User, PAD_PORT_TYPE_STANDARD, 0, otherProduct.data()),
             scePadOpenExt(kPort1User, PAD_PORT_TYPE_STANDARD, 0, otherKind.data()),
             scePadOpenExt(kUser, PAD_PORT_TYPE_STANDARD, 0, valid.data()),
             scePadOpenExt(kPort1User, PAD_PORT_TYPE_SPECIAL, 0, valid.data()),
             scePadOpenExt(kPort1User, PAD_PORT_TYPE_STANDARD, 0, acrossByteBoundary.data())}) {
        RequireExtHandle(other);
        Require(other != ext);
        Require(scePadClose_nid_postfix(other) == PAD_OK);
    }
    Require(scePadOpenExt(kPort1User, PAD_PORT_TYPE_STANDARD, 0, valid.data()) == kAlreadyOpened);
    Require(scePadClose_nid_postfix(ext) == PAD_OK);
    Require(scePadGetHandle(kPort1User, PAD_PORT_TYPE_STANDARD, 0) == kNoHandle);
    Require(!scePadIsValidHandle(ext, PAD_PORT_TYPE_STANDARD));
    PadData data{};
    Require(scePadReadExt(ext, reinterpret_cast<PadDataExtended*>(&data), 1) == kInvalidHandle);
    Require(scePadReadState(ext, &data) == kInvalidHandle);
    const int reopenedExt = scePadOpenExt(kPort1User, PAD_PORT_TYPE_STANDARD, 0, valid.data());
    RequireExtHandle(reopenedExt);
    Require(scePadClose_nid_postfix(reopenedExt) == PAD_OK);
    const int normal = scePadOpen_nid_postfix(kPort1User, PAD_PORT_TYPE_STANDARD, 0, nullptr);
    Require(normal == PAD_HANDLE_BASE + 1);
    const int extAlongside = scePadOpenExt(kPort1User, PAD_PORT_TYPE_STANDARD, 0, valid.data());
    RequireExtHandle(extAlongside);
    Require(extAlongside != normal);
    Require(scePadGetHandle(kPort1User, PAD_PORT_TYPE_STANDARD, 0) == normal);
    PadSetPortConnected_nid_postfix(1, true);
    PadData state{};
    Require(scePadReadState(normal, &state) == PAD_OK);
    Require(state.connected);
    Require(scePadGetControllerInformation(normal, &info) == PAD_OK);
    Require(info.connected && info.connectedCount == 1);
    RequireRestReads(extAlongside);
    RequireRestReadExt(extAlongside);
    RequireReport(extAlongside, kDeviceNotConnected);
    std::array<std::uint8_t, 0x80> bytes{};
    bytes.fill(kFill);
    Require(scePadReadExt(normal, reinterpret_cast<PadDataExtended*>(bytes.data()), 1) == kNotPermitted);
    RequireReport(normal, kNotPermitted);
    Require(scePadClose_nid_postfix(normal) == PAD_OK);
    Require(scePadGetHandle(kPort1User, PAD_PORT_TYPE_STANDARD, 0) == kNoHandle);
    Require(scePadReadExt(extAlongside, reinterpret_cast<PadDataExtended*>(bytes.data()), 1) == 1);
    Require(scePadClose_nid_postfix(extAlongside) == PAD_OK);
    const int extFirst = scePadOpenExt(kPort1User, PAD_PORT_TYPE_STANDARD, 0, valid.data());
    RequireExtHandle(extFirst);
    const int normalAfter = scePadOpen_nid_postfix(kPort1User, PAD_PORT_TYPE_STANDARD, 0, nullptr);
    Require(normalAfter == PAD_HANDLE_BASE + 1);
    Require(scePadReadState(normalAfter, &state) == PAD_OK);
    Require(state.connected);
    RequireRestReadExt(extFirst);
    Require(scePadClose_nid_postfix(normalAfter) == PAD_OK);
    Require(scePadClose_nid_postfix(extFirst) == PAD_OK);
    PadSetPortConnected_nid_postfix(0, true);
    const int ext0 = scePadOpenExt(kUser, PAD_PORT_TYPE_STANDARD, 0, valid.data());
    RequireExtHandle(ext0);
    Require(ext0 != PAD_HANDLE_BASE);
    RequireRestReads(ext0);
    RequireRestReadExt(ext0);
    RequireReport(ext0, kDeviceNotConnected);
    const int normal0 = scePadOpen_nid_postfix(kUser, PAD_PORT_TYPE_STANDARD, 0, nullptr);
    Require(normal0 == PAD_HANDLE_BASE);
    Require(scePadReadState(normal0, &data) == PAD_OK);
    Require(data.connected);
    Require(scePadClose_nid_postfix(normal0) == PAD_OK);
    Require(scePadClose_nid_postfix(ext0) == PAD_OK);
}

void TestSpecialExtHandle(const std::array<std::uint8_t, 16>& valid) {
    const int specialExt = scePadOpenExt(kUser, PAD_PORT_TYPE_SPECIAL, 0, valid.data());
    RequireExtHandle(specialExt);
    Require(scePadOpenExt(kUser, PAD_PORT_TYPE_SPECIAL, 0, valid.data()) == kAlreadyOpened);
    Require(scePadGetHandle(kUser, PAD_PORT_TYPE_SPECIAL, 0) == kNoHandle);
    Require(scePadIsValidHandle(specialExt, PAD_PORT_TYPE_SPECIAL));
    Require(!scePadIsValidHandle(specialExt, PAD_PORT_TYPE_STANDARD));
    RequireRestReads(specialExt);
    RequireRestReadExt(specialExt);
    RequireReport(specialExt, kDeviceNotConnected);
    PadControllerInformation info{};
    std::memset(&info, kFill, sizeof(info));
    Require(scePadGetControllerInformation(specialExt, &info) == PAD_OK);
    const PadControllerInformation zeroInfo{};
    Require(std::memcmp(&info, &zeroInfo, sizeof(info)) == 0);
    PadDeviceClassExtendedInformation extended{};
    std::memset(&extended, kFill, sizeof(extended));
    Require(scePadDeviceClassGetExtendedInformation(specialExt, &extended) == PAD_OK);
    Require(extended.deviceClass == -1);
    const PadVibrationParam vibration{1, 2};
    Require(scePadSetVibration(specialExt, &vibration) == PAD_OK);
    const int normalSpecial = scePadOpen_nid_postfix(kUser, PAD_PORT_TYPE_SPECIAL, 0, nullptr);
    Require(normalSpecial >= PAD_SPECIAL_HANDLE);
    Require(normalSpecial != specialExt);
    Require(scePadGetHandle(kUser, PAD_PORT_TYPE_SPECIAL, 0) == normalSpecial);
    std::array<std::uint8_t, 0x80> bytes{};
    bytes.fill(kFill);
    Require(scePadReadExt(normalSpecial, reinterpret_cast<PadDataExtended*>(bytes.data()), 1) == kNotPermitted);
    RequireReport(normalSpecial, kNotPermitted);
    RequireRestReads(normalSpecial);
    Require(scePadClose_nid_postfix(normalSpecial) == PAD_OK);
    Require(scePadGetHandle(kUser, PAD_PORT_TYPE_SPECIAL, 0) == kNoHandle);
    bytes.fill(kFill);
    Require(scePadReadExt(specialExt, reinterpret_cast<PadDataExtended*>(bytes.data()), 1) == 1);
    const int reopenedNormal = scePadOpen_nid_postfix(kUser, PAD_PORT_TYPE_SPECIAL, 0, nullptr);
    Require(reopenedNormal >= PAD_SPECIAL_HANDLE);
    Require(scePadClose_nid_postfix(reopenedNormal) == PAD_OK);
    std::array<std::uint8_t, 16> otherKind = valid;
    otherKind[6] = 1;
    const int otherKey = scePadOpenExt(kUser, PAD_PORT_TYPE_SPECIAL, 0, otherKind.data());
    RequireExtHandle(otherKey);
    Require(otherKey != specialExt);
    const int otherRange = scePadOpenExt(kPort1User, PAD_PORT_TYPE_SPECIAL, 0, valid.data());
    RequireExtHandle(otherRange);
    Require(otherRange != specialExt);
    Require(scePadClose_nid_postfix(otherKey) == PAD_OK);
    Require(scePadClose_nid_postfix(otherRange) == PAD_OK);
    const int otherUserSpecial = scePadOpen_nid_postfix(kPort1User, PAD_PORT_TYPE_SPECIAL, 0, nullptr);
    Require(otherUserSpecial >= PAD_SPECIAL_HANDLE);
    Require(scePadClose_nid_postfix(otherUserSpecial) == PAD_OK);
    Require(scePadClose_nid_postfix(specialExt) == PAD_OK);
    Require(scePadGetHandle(kUser, PAD_PORT_TYPE_SPECIAL, 0) == kNoHandle);
    bytes.fill(kFill);
    Require(scePadReadExt(specialExt, reinterpret_cast<PadDataExtended*>(bytes.data()), 2) == kInvalidHandle);
    for (const std::uint8_t byte : bytes) Require(byte == kFill);
}

void TestConcurrentExtOpens(const std::array<std::uint8_t, 16>& valid) {
    constexpr int kThreads = 8;
    constexpr int kRounds = 50;
    for (int round = 0; round < kRounds; ++round) {
        std::array<int, kThreads> handles{};
        std::atomic<int> ready{0};
        std::vector<std::thread> workers;
        for (int index = 0; index < kThreads; ++index) {
            workers.emplace_back([&, index] {
                ready.fetch_add(1);
                while (ready.load() < kThreads) std::this_thread::yield();
                handles[index] = scePadOpenExt(kUser, PAD_PORT_TYPE_STANDARD, 0, valid.data());
            });
        }
        for (auto& worker : workers) worker.join();
        int opened = 0;
        for (const int handle : handles) {
            if (handle == kAlreadyOpened) continue;
            RequireExtHandle(handle);
            ++opened;
            Require(scePadClose_nid_postfix(handle) == PAD_OK);
        }
        Require(opened == 1);
    }
    for (int round = 0; round < kRounds; ++round) {
        std::array<int, kThreads> handles{};
        std::atomic<int> ready{0};
        std::vector<std::thread> workers;
        for (int index = 0; index < kThreads; ++index) {
            workers.emplace_back([&, index] {
                ready.fetch_add(1);
                while (ready.load() < kThreads) std::this_thread::yield();
                handles[index] = scePadOpen_nid_postfix(kUser, PAD_PORT_TYPE_SPECIAL, 0, nullptr);
            });
        }
        for (auto& worker : workers) worker.join();
        int opened = 0;
        for (const int handle : handles) {
            if (handle == kAlreadyOpened) continue;
            Require(handle >= PAD_SPECIAL_HANDLE);
            ++opened;
            Require(scePadClose_nid_postfix(handle) == PAD_OK);
        }
        Require(opened == 1);
    }
}

void TestExtHandleStateIsolation(const std::array<std::uint8_t, 16>& valid) {
    PadSetPortConnected_nid_postfix(1, true);
    const int normal = scePadOpen_nid_postfix(kPort1User, PAD_PORT_TYPE_STANDARD, 0, nullptr);
    Require(normal == PAD_HANDLE_BASE + 1);
    const int ext = scePadOpenExt(kPort1User, PAD_PORT_TYPE_STANDARD, 0, valid.data());
    RequireExtHandle(ext);
    const PadLightBarParam normalBar{20, 30, 40};
    const PadVibrationParam normalVibration{10, 20};
    const PadVolumeGain normalGain{11, 12, 0, 13};
    Require(scePadSetLightBar(normal, &normalBar) == PAD_OK);
    Require(scePadSetVibration(normal, &normalVibration) == PAD_OK);
    Require(scePadSetVibrationMode(normal, 2) == PAD_OK);
    Require(scePadSetAudioOutPath(normal, 1) == PAD_OK);
    Require(scePadSetVolumeGain(normal, &normalGain) == PAD_OK);
    std::uint32_t seen = 0xffffffffu;
    PadOutputState baseline{};
    Require(PadFetchOutputForPort_nid_postfix(1, &seen, &baseline));
    Require(baseline.lightBarValid && baseline.lightBar[0] == 20 && baseline.lightBar[1] == 30 && baseline.lightBar[2] == 40);
    Require(baseline.vibrationLarge == 10 && baseline.vibrationSmall == 20);
    Require(baseline.motionEnabled && baseline.vibrationMode == 2 && baseline.audioOutPath == 1);
    Require(baseline.volumeGainValid && baseline.speakerVolume == 11 && baseline.headsetVolume == 12 && baseline.micGain == 13);
    Require(!baseline.triggerDisabled);
    PadInputState motion;
    motion.hasMotion = true;
    motion.accel = {0.0f, 9.80665f, 0.0f};
    motion.gyro = {1.0f, 2.0f, 3.0f};
    PadPublishInputForPort_nid_postfix(1, motion);
    PadData data{};
    Require(scePadReadState(normal, &data) == PAD_OK);
    Require(data.angular_velocity_x == 1.0f && data.angular_velocity_y == 2.0f && data.angular_velocity_z == 3.0f);
    PadPublishTriggerStatus_nid_postfix(1, 1, 0, 2, 1);
    const PadLightBarParam extBar{200, 100, 50};
    const PadVibrationParam extVibration{30, 40};
    const PadVolumeGain extGain{21, 22, 0, 23};
    std::array<std::uint8_t, 120> trigger{};
    trigger[0] = 0x01;
    Require(scePadSetLightBar(ext, &extBar) == PAD_OK);
    Require(scePadSetLightBarForTracker(ext, &extBar) == PAD_OK);
    Require(scePadResetLightBar(ext) == PAD_OK);
    Require(scePadSetVibration(ext, &extVibration) == PAD_OK);
    Require(scePadSetVibrationForce(ext, &extVibration) == PAD_OK);
    Require(scePadDisableVibration(ext, true) == PAD_OK);
    Require(scePadSetVibrationMode(ext, 1) == PAD_OK);
    Require(scePadSetAudioOutPath(ext, 3) == PAD_OK);
    Require(scePadSetVolumeGain(ext, &extGain) == PAD_OK);
    Require(scePadDisableTriggerEffect(ext, true) == PAD_OK);
    Require(scePadSetTriggerEffect(ext, trigger.data()) == PAD_OK);
    Require(scePadSetMotionSensorState(ext, false) == PAD_OK);
    Require(scePadSetTiltCorrectionState(ext, true) == PAD_OK);
    Require(scePadSetAngularVelocityDeadbandState(ext, true) == PAD_OK);
    Require(scePadSetAngularVelocityBiasCorrectionState(ext, false) == PAD_OK);
    Require(scePadResetOrientation(ext) == PAD_OK);
    PadOutputState unchanged{};
    Require(!PadFetchOutputForPort_nid_postfix(1, &seen, &unchanged));
    std::uint32_t currentSeen = 0;
    PadOutputState current{};
    Require(PadFetchOutputForPort_nid_postfix(1, &currentSeen, &current));
    Require(current.sequence == baseline.sequence);
    Require(current.lightBarValid && current.lightBar[0] == 20 && current.lightBar[1] == 30 && current.lightBar[2] == 40);
    Require(current.vibrationLarge == 10 && current.vibrationSmall == 20);
    Require(current.motionEnabled && current.vibrationMode == 2 && current.audioOutPath == 1);
    Require(current.volumeGainValid && current.speakerVolume == 11 && current.headsetVolume == 12 && current.micGain == 13);
    Require(!current.triggerDisabled);
    Require(scePadReadState(normal, &data) == PAD_OK);
    Require(data.angular_velocity_x == 1.0f && data.angular_velocity_y == 2.0f && data.angular_velocity_z == 3.0f);
    PadInputState subThreshold;
    subThreshold.hasMotion = true;
    subThreshold.accel = {0.0f, 9.80665f, 0.0f};
    subThreshold.gyro = {0.01f, 0.0f, 0.0f};
    PadPublishInputForPort_nid_postfix(1, subThreshold);
    Require(scePadReadState(normal, &data) == PAD_OK);
    Require(data.angular_velocity_x == 0.01f);
    PadTriggerEffectStateInformation extState{};
    std::memset(&extState, 0x7f, sizeof(extState));
    Require(scePadGetTriggerEffectState(ext, &extState) == PAD_OK);
    Require(extState.state[0] == 0 && extState.state[1] == 0);
    PadTriggerEffectStateInformation normalState{};
    Require(scePadGetTriggerEffectState(normal, &normalState) == PAD_OK);
    Require(normalState.state[0] == 1 && normalState.state[1] == 4);
    PadVrControllerDeviceInformation vrInfo{};
    std::memset(&vrInfo, 0x5a, sizeof(vrInfo));
    Require(scePadVrControllerGetDeviceInformation(ext, &vrInfo) == PAD_OK);
    Require(vrInfo.connectedCount == 0 && vrInfo.connected == 0);
    Require(scePadClose_nid_postfix(ext) == PAD_OK);
    Require(scePadSetLightBar(ext, &extBar) == kInvalidHandle);
    Require(scePadResetLightBar(ext) == kInvalidHandle);
    Require(scePadSetVibration(ext, &extVibration) == kInvalidHandle);
    Require(scePadSetVibrationForce(ext, &extVibration) == kInvalidHandle);
    Require(scePadDisableVibration(ext, true) == kInvalidHandle);
    Require(scePadSetVibrationMode(ext, 1) == kInvalidHandle);
    Require(scePadSetAudioOutPath(ext, 3) == kInvalidHandle);
    Require(scePadSetVolumeGain(ext, &extGain) == kInvalidHandle);
    Require(scePadDisableTriggerEffect(ext, true) == kInvalidHandle);
    Require(scePadSetTriggerEffect(ext, trigger.data()) == kInvalidHandle);
    Require(scePadSetMotionSensorState(ext, false) == kInvalidHandle);
    Require(scePadSetTiltCorrectionState(ext, true) == kInvalidHandle);
    Require(scePadSetAngularVelocityDeadbandState(ext, true) == kInvalidHandle);
    Require(scePadSetAngularVelocityBiasCorrectionState(ext, false) == kInvalidHandle);
    Require(scePadResetOrientation(ext) == kInvalidHandle);
    Require(scePadGetTriggerEffectState(ext, &extState) == kInvalidHandle);
    PadPublishInputForPort_nid_postfix(1, PadInputState{});
    PadClearTriggerStatus_nid_postfix(1);
    Require(scePadClose_nid_postfix(normal) == PAD_OK);
}

}

int main() {
    const std::array<std::uint8_t, 16> valid{0x4c, 0x05, 0xe6, 0x0c, 0xe6, 0x0c, 0, 0};
    GuardedBuffer prefix;
    std::memset(prefix.At(7), 0, 7);
    prefix.ReadOnly();
    TestBeforeInitialization(valid.data(), prefix);
    Require(scePadInit_nid_postfix() == PAD_OK);
    TestValidation(valid, prefix);
    TestStandardExtHandle(valid, prefix);
    TestSpecialExtHandle(valid);
    TestConcurrentExtOpens(valid);
    TestExtHandleStateIsolation(valid);
    return 0;
}
