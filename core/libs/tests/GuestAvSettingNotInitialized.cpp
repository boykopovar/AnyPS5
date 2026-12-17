#include "prx/libSceAvSetting/libSceAvSetting.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestHeap.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string_view>

namespace {

constexpr int Error0001 = static_cast<int>(0x802A0001u);
constexpr int Error0002 = static_cast<int>(0x802A0002u);
constexpr int Error0007 = static_cast<int>(0x802A0007u);
constexpr int NotInitialized = static_cast<int>(0x802A001Au);

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "AVSETTING NOT INITIALIZED: %s\n", message);
    std::abort();
}

std::uint32_t* Word(std::uint32_t value) {
    constexpr std::size_t Allocation = 4 * sizeof(std::uint32_t);
    auto* memory = static_cast<std::uint32_t*>(GuestHeap::GuestHeapAllocate_nid_postfix(Allocation));
    Require(memory != nullptr, "guest fixture allocation failed");
    const GuestArena::HostWrite access(memory, Allocation);
    Require(access.Open(), "guest fixture memory was not writable");
    std::memset(memory, 0, Allocation);
    std::memcpy(memory, &value, sizeof(value));
    return memory;
}

std::uint32_t* Filled(std::uint32_t value) {
    constexpr std::size_t Allocation = 4 * sizeof(std::uint32_t);
    auto* memory = static_cast<std::uint32_t*>(GuestHeap::GuestHeapAllocate_nid_postfix(Allocation));
    Require(memory != nullptr, "guest fixture allocation failed");
    const GuestArena::HostWrite access(memory, Allocation);
    Require(access.Open(), "guest fixture memory was not writable");
    std::memset(memory, 0x5A, Allocation);
    std::memcpy(memory, &value, sizeof(value));
    return memory;
}

void RequireFirstByteUntouched(void* memory, const char* message) {
    Require(reinterpret_cast<unsigned char*>(memory)[0] == 0x5A, message);
}

void RequireSixteenBytesUntouched(void* memory, const char* message) {
    const unsigned char* bytes = reinterpret_cast<const unsigned char*>(memory);
    for (int i = 0; i < 16; ++i) Require(bytes[i] == 0x5A, message);
}

template<typename TCall>
bool Faults(TCall call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::string_view(error.what()).find("faults on") != std::string_view::npos;
    }
    return false;
}

void Expect(int result, int expected, const char* message) {
    Require(result == expected, message);
}

void CheckGetters(void* buffer) {
    Expect(sceAvControlGetRawMonitorInfo(0x7001, nullptr), Error0007, "GetRawMonitorInfo checks the first argument first");
    Expect(sceAvControlGetRawMonitorInfo(0x7000, nullptr), Error0002, "GetRawMonitorInfo checks the output pointer");
    Expect(sceAvControlGetRawMonitorInfo(0x7000, buffer), NotInitialized, "GetRawMonitorInfo reports not initialized");
    Expect(sceAvControlGetRawEdid(0, buffer), Error0007, "GetRawEdid checks the first argument");
    Expect(sceAvControlGetRawEdid(0x7000, nullptr), Error0002, "GetRawEdid checks the output pointer");
    Expect(sceAvControlGetRawEdid(0x7000, buffer), NotInitialized, "GetRawEdid reports not initialized");
    Expect(sceAvControlGetKsvList(5, nullptr), Error0001, "GetKsvList checks the output pointer");
    Expect(sceAvControlGetKsvList(5, buffer), NotInitialized, "GetKsvList reports not initialized");
    Expect(sceAvControlGetCurrentDeviceId(0, nullptr), Error0002, "GetCurrentDeviceId checks the selector first");
    Expect(sceAvControlGetCurrentDeviceId(4, buffer), Error0002, "GetCurrentDeviceId refuses selector 4");
    Expect(sceAvControlGetCurrentDeviceId(3, nullptr), Error0001, "GetCurrentDeviceId checks the output pointer");
    Expect(sceAvControlGetCurrentDeviceId(1, buffer), NotInitialized, "GetCurrentDeviceId reports not initialized");
    Expect(sceAvControlGetDetailHdcpStatus(0, buffer), Error0002, "GetDetailHdcpStatus checks the selector");
    Expect(sceAvControlGetDetailHdcpStatus(2, nullptr), Error0002, "GetDetailHdcpStatus checks the output pointer");
    Expect(sceAvControlGetDetailHdcpStatus(3, buffer), NotInitialized, "GetDetailHdcpStatus reports not initialized");
    Expect(sceAvControlGetDeviceInfo(1, nullptr), Error0002, "GetDeviceInfo checks the output pointer");
    Expect(sceAvControlGetDeviceInfo(1, buffer), NotInitialized, "GetDeviceInfo reports not initialized");
    Expect(sceAvControlGetHdcpStatus(2, buffer), Error0002, "GetHdcpStatus accepts selector 1 only");
    Expect(sceAvControlGetHdcpStatus(1, nullptr), Error0002, "GetHdcpStatus checks the output pointer");
    Expect(sceAvControlGetHdcpStatus(1, buffer), NotInitialized, "GetHdcpStatus reports not initialized");
    Expect(sceAvControlGetMonitorInfo(1, nullptr), Error0001, "GetMonitorInfo checks the output pointer");
    Expect(sceAvControlGetMonitorInfo(1, buffer), NotInitialized, "GetMonitorInfo reports not initialized");
    Expect(sceAvControlGetNativeMonitorInfo(1, nullptr), Error0001, "GetNativeMonitorInfo checks the output pointer");
    Expect(sceAvControlGetNativeMonitorInfo(1, buffer), NotInitialized, "GetNativeMonitorInfo reports not initialized");
    Expect(sceAvControlGetPuStatus(nullptr), Error0002, "GetPuStatus checks the output pointer");
    Expect(sceAvControlGetPuStatus(buffer), NotInitialized, "GetPuStatus reports not initialized");
    Expect(sceAvControlGetPuType(nullptr), Error0002, "GetPuType checks the output pointer");
    Expect(sceAvControlGetPuType(buffer), NotInitialized, "GetPuType reports not initialized");
}

void CheckConsoleMeasuredGetters(void* buffer) {
    Expect(sceAvSettingGetDetailedHdcpStatus(nullptr), Error0002, "SettingGetDetailedHdcpStatus checks the output pointer");
    std::uint32_t* detailed = Filled(0x5A5A5A5Au);
    Expect(sceAvSettingGetDetailedHdcpStatus(detailed), NotInitialized, "SettingGetDetailedHdcpStatus reports not initialized");
    RequireSixteenBytesUntouched(detailed, "SettingGetDetailedHdcpStatus does not write to the destination");
    Expect(sceAvSettingGetDeviceInfo(0, nullptr), Error0002, "SettingGetDeviceInfo checks the output pointer");
    Expect(sceAvSettingGetDeviceInfo(0, buffer), NotInitialized, "SettingGetDeviceInfo ignores its first argument and reports not initialized");
    Expect(sceAvSettingGetHdcpStatus(nullptr), Error0002, "SettingGetHdcpStatus checks the output pointer");
    std::uint32_t* hdcp = Filled(0x5A5A5A5Au);
    Expect(sceAvSettingGetHdcpStatus(hdcp), NotInitialized, "SettingGetHdcpStatus reports not initialized");
    Require(*hdcp == 7u, "SettingGetHdcpStatus writes 7 to the destination before reporting not initialized");
    const unsigned char* hdcp_bytes = reinterpret_cast<const unsigned char*>(hdcp);
    for (int i = 4; i < 16; ++i) Require(hdcp_bytes[i] == 0x5A, "SettingGetHdcpStatus writes only its first four bytes");
    Expect(sceAvSettingGetHdmiConnectDisconnectNum(nullptr), Error0002, "GetHdmiConnectDisconnectNum checks the output pointer");
    Expect(sceAvSettingGetHdmiConnectDisconnectNum(buffer), NotInitialized, "GetHdmiConnectDisconnectNum reports not initialized");
    Expect(sceAvSettingGetHdmiKsvList(0, nullptr), Error0002, "SettingGetHdmiKsvList checks the output pointer");
    std::uint32_t* ksv = Filled(0x5A5A5A5Au);
    Expect(sceAvSettingGetHdmiKsvList(0, ksv), NotInitialized, "SettingGetHdmiKsvList ignores its first argument and reports not initialized");
    RequireSixteenBytesUntouched(ksv, "SettingGetHdmiKsvList does not write to the destination");
    Expect(sceAvControlGetCurrentOutputSysMode(), NotInitialized, "GetCurrentOutputSysMode reports not initialized");
    Expect(sceAvControlGetNativeHdmiMonitorInfo(0, nullptr), Error0001, "GetNativeHdmiMonitorInfo checks the output pointer");
    Expect(sceAvControlGetNativeHdmiMonitorInfo(reinterpret_cast<std::uint64_t>(buffer), nullptr), Error0001, "GetNativeHdmiMonitorInfo checks the output pointer whatever the first argument is");
    Expect(sceAvControlGetNativeHdmiMonitorInfo(0, buffer), NotInitialized, "GetNativeHdmiMonitorInfo ignores its first argument and reports not initialized");
    std::uint32_t* native_output = Filled(0x5A5A5A5Au);
    Expect(sceAvControlGetNativeHdmiMonitorInfo(0, native_output), NotInitialized, "GetNativeHdmiMonitorInfo reports not initialized with a writable output");
    RequireFirstByteUntouched(native_output, "GetNativeHdmiMonitorInfo does not write through the output pointer");
    std::uint32_t* native_second = Filled(0x5A5A5A5Au);
    Expect(sceAvControlGetNativeHdmiMonitorInfo(reinterpret_cast<std::uint64_t>(native_output), native_second), NotInitialized, "GetNativeHdmiMonitorInfo reports not initialized with two buffers");
    RequireFirstByteUntouched(native_second, "GetNativeHdmiMonitorInfo does not write with a non-null first argument");
    Expect(sceAvControlGetPuTypeByMonitorInfo(nullptr, buffer), Error0002, "GetPuTypeByMonitorInfo checks its first pointer");
    Expect(sceAvControlGetPuTypeByMonitorInfo(buffer, nullptr), Error0002, "GetPuTypeByMonitorInfo checks its output pointer");
    std::uint32_t* puType = Word(0x5A5A5A5Au);
    Expect(sceAvControlGetPuTypeByMonitorInfo(buffer, puType), 0, "GetPuTypeByMonitorInfo succeeds before initialization");
    Require(*puType == 0u, "GetPuTypeByMonitorInfo writes 0 to the destination");
    Expect(sceAvSettingGetHdmiMonitorInfo(0, nullptr), Error0002, "SettingGetHdmiMonitorInfo checks the second argument");
    Expect(sceAvSettingGetHdmiMonitorInfo(0, buffer), NotInitialized, "SettingGetHdmiMonitorInfo ignores its first argument and reports not initialized");
    Expect(sceAvSettingGetHdmiRawEdid(nullptr), Error0002, "SettingGetHdmiRawEdid checks the first argument");
    Expect(sceAvSettingGetHdmiRawEdid(buffer), NotInitialized, "SettingGetHdmiRawEdid reports not initialized");
    Expect(sceAvSettingGetMorpheusPuStatus(), NotInitialized, "GetMorpheusPuStatus reports not initialized without checking arguments");
    Expect(sceAvSettingGetNativeHdmiMonitorInfo(0, nullptr), Error0002, "SettingGetNativeHdmiMonitorInfo checks the second argument");
    Expect(sceAvSettingGetNativeHdmiMonitorInfo(0, buffer), NotInitialized, "SettingGetNativeHdmiMonitorInfo ignores its first argument and reports not initialized");
    Expect(sceAvSettingGetRawHdmiMonitorInfo(nullptr), Error0002, "SettingGetRawHdmiMonitorInfo checks the first argument");
    Expect(sceAvSettingGetRawHdmiMonitorInfo(buffer), NotInitialized, "SettingGetRawHdmiMonitorInfo reports not initialized");
    Expect(sceAvControlIsSuspendedProcessOutputModeAvailable(), static_cast<int>(0x802A00FFu), "IsSuspendedProcessOutputModeAvailable answers its constant");
    Expect(sceAvControlCheckCallback(), static_cast<int>(0x802A0011u), "CheckCallback answers its constant");
    Expect(sceAvControlIsVideoOutModeSupportedByMonitorInfo(), NotInitialized, "IsVideoOutModeSupportedByMonitorInfo reports not initialized for any arguments");
    Expect(sceAvControlGetCurrentOutputMode(0, nullptr, nullptr, nullptr), NotInitialized, "GetCurrentOutputMode reports not initialized with nulls");
    Expect(sceAvControlGetCurrentOutputMode(reinterpret_cast<std::uint64_t>(buffer), buffer, buffer, nullptr), NotInitialized, "GetCurrentOutputMode ignores its first three arguments");
    Expect(sceAvControlGetCurrentOutputMode(0, nullptr, nullptr, buffer), Error0002, "GetCurrentOutputMode rejects a non-null fourth argument before initialization");
    Expect(sceAvControlGetCurrentOutputMode(0, nullptr, nullptr, reinterpret_cast<const void*>(static_cast<std::uintptr_t>(7))), Error0002, "GetCurrentOutputMode rejects any non-null fourth argument");
    Expect(sceAvControlGetCurrentOutputModeWithSync(0, nullptr, nullptr, nullptr), NotInitialized, "GetCurrentOutputModeWithSync reports not initialized with nulls");
    Expect(sceAvControlGetCurrentOutputModeWithSync(reinterpret_cast<std::uint64_t>(buffer), buffer, buffer, nullptr), NotInitialized, "GetCurrentOutputModeWithSync ignores its first three arguments");
    Expect(sceAvControlGetCurrentOutputModeWithSync(0, buffer, nullptr, nullptr), NotInitialized, "GetCurrentOutputModeWithSync accepts a non-null second argument");
    Expect(sceAvControlGetCurrentOutputModeWithSync(0, nullptr, buffer, nullptr), NotInitialized, "GetCurrentOutputModeWithSync accepts a non-null third argument");
    Expect(sceAvControlGetCurrentOutputModeWithSync(0, nullptr, nullptr, buffer), Error0002, "GetCurrentOutputModeWithSync rejects a non-null fourth argument");
    Expect(sceAvControlSetCheckoutputMode(), NotInitialized, "SetCheckoutputMode reports not initialized for arguments 0 to 3");
    Expect(sceAvSettingChangeOutputMode(), NotInitialized, "SettingChangeOutputMode reports not initialized");
    Expect(sceAvSettingChangeOutputMode2(), NotInitialized, "SettingChangeOutputMode2 reports not initialized");
    Expect(sceAvSettingChangeOutputMode3(), NotInitialized, "SettingChangeOutputMode3 reports not initialized");
    Expect(sceAvSettingChangeOutputModeForDiag(), NotInitialized, "SettingChangeOutputModeForDiag reports not initialized");
    Expect(sceAvSettingSetHdmiGamutMetadata_(), NotInitialized, "SettingSetHdmiGamutMetadata_ reports not initialized");
    Expect(sceAvControlRemoveProcessOutputMode(), static_cast<int>(0x802A00FFu), "ControlRemoveProcessOutputMode answers its constant");
    Expect(sceAvSettingRemoveProcessOutputMode(), static_cast<int>(0x802A00FFu), "SettingRemoveProcessOutputMode answers its constant");
    Expect(sceAvSettingIsSuspendedProcessOutputModeAvailable(), static_cast<int>(0x802A00FFu), "SettingIsSuspendedProcessOutputModeAvailable answers its constant");
    Expect(sceAvControlRemoveCallbacks(), static_cast<int>(0x802A0011u), "ControlRemoveCallbacks answers the no-callback constant");
    Expect(sceAvSettingRemoveCallbacks(), static_cast<int>(0x802A0011u), "SettingRemoveCallbacks answers the no-callback constant");
    Expect(sceAvControlWaitCallback(), static_cast<int>(0x802A0011u), "ControlWaitCallback answers the no-callback constant without blocking");
    Expect(sceAvControlAddCallbacksForLnc(), Error0001, "ControlAddCallbacksForLnc answers its constant");
    Expect(sceAvSettingAddCallbacksForLnc(), Error0001, "SettingAddCallbacksForLnc answers its constant");
    Expect(sceAvSettingAddCallbacksForSocialScreen(), Error0001, "SettingAddCallbacksForSocialScreen answers its constant");
    Expect(sceAvControlDebugAddCallbacks(), Error0001, "ControlDebugAddCallbacks answers its constant");
    Expect(sceAvControlSetSystemVideoMode(2), Error0002, "SetSystemVideoMode accepts 0 and 1");
    Expect(sceAvControlSetSystemVideoMode(1), NotInitialized, "SetSystemVideoMode reports not initialized");
    Expect(sceAvControlSetColorEffect(2), Error0002, "SetColorEffect accepts 0 and 1");
    Expect(sceAvControlSetColorEffect(0), NotInitialized, "SetColorEffect reports not initialized");
    Expect(sceAvControlSetColorEffect(1), NotInitialized, "SetColorEffect reports not initialized for the upper accepted value");
    Expect(sceAvControlSetLayoutModeForDiag(3), Error0002, "SetLayoutModeForDiag accepts modes up to 2");
    Expect(sceAvControlSetLayoutModeForDiag(2), NotInitialized, "SetLayoutModeForDiag reports not initialized");
    Expect(sceAvControlSetMonitorFakeMode(3), Error0002, "SetMonitorFakeMode accepts modes up to 2");
    Expect(sceAvControlSetMonitorFakeMode(1), NotInitialized, "SetMonitorFakeMode reports not initialized for 1 and 2");
    Expect(sceAvControlSetMonitorFakeMode(2), NotInitialized, "SetMonitorFakeMode reports not initialized for the upper accepted value");
    Expect(sceAvControlSetMonitorFakeMode(0), 0, "SetMonitorFakeMode succeeds with mode 0 before initialization");
    Expect(sceAvControlUpdateDriverStatus(nullptr), Error0002, "ControlUpdateDriverStatus checks its pointer");
    Expect(sceAvControlUpdateDriverStatus(buffer), static_cast<int>(0x802A0011u), "ControlUpdateDriverStatus answers the no-callback constant");
    Expect(sceAvSettingDriverUpdateStatus(nullptr), Error0002, "SettingDriverUpdateStatus checks its pointer");
    Expect(sceAvSettingDriverUpdateStatus(buffer), static_cast<int>(0x802A0011u), "SettingDriverUpdateStatus answers the no-callback constant");
    Expect(sceAvSettingDriverChangeConnectionStatus(nullptr, nullptr, nullptr, nullptr), static_cast<int>(0x802A00FFu), "SettingDriverChangeConnectionStatus answers 0x802A00FF for four nulls");
    Expect(sceAvSettingDriverChangeConnectionStatus(buffer, buffer, buffer, buffer), static_cast<int>(0x802A0011u), "SettingDriverChangeConnectionStatus answers 0x802A0011 for four buffers");
    Expect(sceAvSettingIsSupportedVideoOutModeByHdmiMonitorInfo(nullptr), Error0002, "IsSupportedVideoOutMode checks the monitor-info pointer");
    Expect(sceAvSettingIsSupportedVideoOutModeByHdmiMonitorInfo(buffer), NotInitialized, "IsSupportedVideoOutMode reports not initialized");
    Expect(sceAvControlSetColorMode(1), Error0002, "SetColorMode rejects 1");
    Expect(sceAvControlSetColorMode(6), Error0002, "SetColorMode accepts 0 and 2 to 5 only");
    Expect(sceAvControlSetColorMode(2), NotInitialized, "SetColorMode reports not initialized");
    Expect(sceAvControlSetColorMode(0), NotInitialized, "SetColorMode accepts 0");
    Expect(sceAvControlSetColorMode(5), NotInitialized, "SetColorMode accepts the upper bound 5");
}

void CheckControlSetters() {
    Expect(sceAvControlSetDitherModeForDiag(4), Error0002, "SetDitherModeForDiag accepts modes up to 3");
    Expect(sceAvControlSetDitherModeForDiag(3), NotInitialized, "SetDitherModeForDiag reports not initialized");
    Expect(sceAvControlSet2dVrMode(2), Error0002, "Set2dVrMode accepts 0 and 1");
    Expect(sceAvControlSet2dVrMode(1), NotInitialized, "Set2dVrMode reports not initialized");
    Expect(sceAvControlSetAudioMuteForShutdown(2), Error0002, "SetAudioMuteForShutdown accepts 0 and 1");
    Expect(sceAvControlSetAudioMuteForShutdown(0), NotInitialized, "SetAudioMuteForShutdown reports not initialized");
    Expect(sceAvControlSetAvOutputMode(2, nullptr), Error0002, "SetAvOutputMode accepts modes 0 and 1");
    Expect(sceAvControlSetAvOutputMode(0, Word(0)), Error0002, "SetAvOutputMode refuses a second argument");
    Expect(sceAvControlSetAvOutputMode(1, nullptr), NotInitialized, "SetAvOutputMode reports not initialized");
    Expect(sceAvControlSetDispclk(), NotInitialized, "SetDispclk reports not initialized");
    Expect(sceAvControlSetGamutMetadata(0x6FFF), Error0007, "SetGamutMetadata checks the first argument");
    Expect(sceAvControlSetGamutMetadata(0x7000), NotInitialized, "SetGamutMetadata reports not initialized");
    Expect(sceAvControlSetHdmiGamutMetadata(), NotInitialized, "SetHdmiGamutMetadata reports not initialized");
    Expect(sceAvControlSetHdcpEncryption(0, 2), Error0007, "SetHdcpEncryption checks the first argument first");
    Expect(sceAvControlSetHdcpEncryption(0x7000, 2), Error0002, "SetHdcpEncryption accepts 0 and 1");
    Expect(sceAvControlSetHdcpEncryption(0x7000, 1), NotInitialized, "SetHdcpEncryption reports not initialized");
    Expect(sceAvControlSetHdcpStatus(2, 0), Error0002, "SetHdcpStatus accepts selector 1 only");
    Expect(sceAvControlSetHdcpStatus(1, 2), Error0002, "SetHdcpStatus accepts 0 and 1");
    Expect(sceAvControlSetHdcpStatus(1, 1), NotInitialized, "SetHdcpStatus reports not initialized");
    Expect(sceAvControlSimulateProcessOutputModeArbitration(), NotInitialized,
           "SimulateProcessOutputModeArbitration reports not initialized");
}

void CheckSettingCalls() {
    Expect(sceAvSettingSet2dVrMode(2), Error0002, "sceAvSettingSet2dVrMode accepts 0 and 1");
    Expect(sceAvSettingSet2dVrMode(0), NotInitialized, "sceAvSettingSet2dVrMode reports not initialized");
    Expect(sceAvSettingEnterAudioMuteForShutdown(2), Error0002, "EnterAudioMuteForShutdown accepts 0 and 1");
    Expect(sceAvSettingEnterAudioMuteForShutdown(1), NotInitialized, "EnterAudioMuteForShutdown reports not initialized");
    Expect(sceAvSettingSetAvOutputMode(0, Word(1)), Error0002, "sceAvSettingSetAvOutputMode refuses a second argument");
    Expect(sceAvSettingSetAvOutputMode(0, nullptr), NotInitialized, "sceAvSettingSetAvOutputMode reports not initialized");
    Expect(sceAvSettingSetDispclk(), NotInitialized, "sceAvSettingSetDispclk reports not initialized");
    Expect(sceAvSettingControlHdcpEncryption(0, 0, 2), Error0002, "ControlHdcpEncryption accepts 0 and 1");
    Expect(sceAvSettingControlHdcpEncryption(0, 0, 1), NotInitialized, "ControlHdcpEncryption reports not initialized");
    Expect(sceAvSettingSetHdcpStatus(2), Error0002, "sceAvSettingSetHdcpStatus accepts 0 and 1");
    Expect(sceAvSettingSetHdcpStatus(1), NotInitialized, "sceAvSettingSetHdcpStatus reports not initialized");
    Expect(sceAvSettingDebugSetProcessAttribute(0, 0x10000000), Error0002, "DebugSetProcessAttribute checks its range");
    Expect(sceAvSettingDebugSetProcessAttribute(0, 0x0FFFFFFF), NotInitialized,
           "DebugSetProcessAttribute reports not initialized");
    Expect(sceAvSettingNotifyAudioOutMode(0, 2), Error0002, "NotifyAudioOutMode accepts 0 and 1");
    Expect(sceAvSettingNotifyAudioOutMode(0, 1), NotInitialized, "NotifyAudioOutMode reports not initialized");
    Expect(sceAvSettingNotifyVideoOutMode(0, 0, 2), Error0002, "NotifyVideoOutMode accepts 0 and 1");
    Expect(sceAvSettingNotifyVideoOutMode(0, 0, 0), NotInitialized, "NotifyVideoOutMode reports not initialized");
}

void CheckNidBound(void* buffer) {
    Expect(libSceAvSettingUnknown_V_minus_IcK9eokeE_nid_no_patch(0, 0x10000000), Error0002, "V-IcK9eokeE checks its range");
    Expect(libSceAvSettingUnknown_V_minus_IcK9eokeE_nid_no_patch(0, 0), NotInitialized, "V-IcK9eokeE reports not initialized");
    Expect(libSceAvSettingUnknown_xVRs9kzSP7I_nid_no_patch(0, 2), Error0002, "xVRs9kzSP7I accepts 0 and 1");
    Expect(libSceAvSettingUnknown_xVRs9kzSP7I_nid_no_patch(0, 0), NotInitialized, "xVRs9kzSP7I reports not initialized");
    Expect(libSceAvSettingUnknown_m1Wi0Yp38v0_nid_no_patch(0, 0, 2), Error0002, "m1Wi0Yp38v0 accepts 0 and 1");
    Expect(libSceAvSettingUnknown_m1Wi0Yp38v0_nid_no_patch(0, 0, 1), NotInitialized, "m1Wi0Yp38v0 reports not initialized");
    Expect(libSceAvSettingUnknown_7kywfNahIbw_nid_no_patch(nullptr), Error0002, "7kywfNahIbw checks its pointer");
    Expect(libSceAvSettingUnknown_7kywfNahIbw_nid_no_patch(buffer), NotInitialized, "7kywfNahIbw reports not initialized");
    Expect(libSceAvSettingUnknown_Dxe4ybR_minus_NaM_nid_no_patch(0, nullptr), Error0001, "Dxe4ybR-NaM checks its pointer");
    Expect(libSceAvSettingUnknown_Dxe4ybR_minus_NaM_nid_no_patch(9, buffer), NotInitialized,
           "Dxe4ybR-NaM ignores its first argument and reports not initialized");
    Expect(libSceAvSettingUnknown_JUxonNYB9xk_nid_no_patch(nullptr), Error0002, "JUxonNYB9xk checks its pointer");
    Expect(libSceAvSettingUnknown_JUxonNYB9xk_nid_no_patch(Word(3)), Error0002, "JUxonNYB9xk checks the value it reads");
    Expect(libSceAvSettingUnknown_JUxonNYB9xk_nid_no_patch(Word(2)), NotInitialized, "JUxonNYB9xk reports not initialized");
    Expect(libSceAvSettingUnknown_bXmd6MGBaNI_nid_no_patch(3), Error0002, "bXmd6MGBaNI accepts up to 2");
    Expect(libSceAvSettingUnknown_bXmd6MGBaNI_nid_no_patch(2), NotInitialized, "bXmd6MGBaNI reports not initialized");
    Expect(libSceAvSettingUnknown_ftQASJeHi6M_nid_no_patch(1, nullptr), Error0002, "ftQASJeHi6M checks its pointer");
    Expect(libSceAvSettingUnknown_ftQASJeHi6M_nid_no_patch(0, Word(0)), Error0002, "ftQASJeHi6M refuses selector 0");
    Expect(libSceAvSettingUnknown_ftQASJeHi6M_nid_no_patch(3, Word(0)), Error0002, "ftQASJeHi6M refuses selector 3");
    Expect(libSceAvSettingUnknown_ftQASJeHi6M_nid_no_patch(2, Word(3)), Error0002, "ftQASJeHi6M checks the value it reads");
    Expect(libSceAvSettingUnknown_ftQASJeHi6M_nid_no_patch(1, Word(2)), NotInitialized, "ftQASJeHi6M reports not initialized");
    const void* unreadable = reinterpret_cast<const void*>(std::uintptr_t{16});
    Require(Faults([&] { libSceAvSettingUnknown_JUxonNYB9xk_nid_no_patch(unreadable); }), "JUxonNYB9xk faults on an unreadable pointer");
    Require(Faults([&] { libSceAvSettingUnknown_ftQASJeHi6M_nid_no_patch(1, unreadable); }), "ftQASJeHi6M faults on an unreadable pointer");
}

} // namespace

int main() {
    void* buffer = Word(0);
    for (int pass = 0; pass < 2; ++pass) {
        CheckGetters(buffer);
        CheckConsoleMeasuredGetters(buffer);
        CheckControlSetters();
        CheckSettingCalls();
        CheckNidBound(buffer);
    }
}
