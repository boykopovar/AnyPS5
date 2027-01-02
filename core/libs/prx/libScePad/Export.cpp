#include <algorithm>
#include <cerrno>
#include <cstddef>
#include "prx/libc/include/General.hpp"
#include <cstdint>
#include <array>
#include <atomic>
#include <cstring>
#include <iterator>
#include <mutex>
#include <stdexcept>
#include <chrono>
#include <thread>

#include "SceTypes.hpp"
#include "prx//libc/include/General.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libkernel/AppMetadata/include/AppMetadata.hpp"
#include "prx/libkernel_sys/libkernel_sys.hpp"
#include "prx/libScePad/include/Pad.hpp"
#include "prx/libScePad/include/PadState.hpp"
#include "prx/libScePad/include/VrControllerState.hpp"
#include "prx/libSceAgcDriver/Execution/include/OpenXrSession.hpp"

static_assert(sizeof(PadVrControllerData) == 104);
static_assert(offsetof(PadVrControllerData, triggers) == 8);
static_assert(offsetof(PadVrControllerData, touchButtons) == 12);
static_assert(offsetof(PadVrControllerData, acceleration) == 20);
static_assert(offsetof(PadVrControllerData, angularVelocity) == 32);
static_assert(offsetof(PadVrControllerData, orientation) == 44);
static_assert(offsetof(PadVrControllerData, connected) == 64);
static_assert(offsetof(PadVrControllerData, timestamp) == 72);

static_assert(sizeof(PadVrControllerDeviceInformation) == 0x20);
static_assert(offsetof(PadVrControllerDeviceInformation, connectedCount) == 6);
static_assert(offsetof(PadVrControllerDeviceInformation, connected) == 7);

static_assert(sizeof(PadVirtualTriggerInternalState) == 12);
static_assert(offsetof(PadVirtualTriggerInternalState, mode) == 8);
static_assert(offsetof(PadVirtualTriggerInternalState, flags) == 9);

static_assert(sizeof(PadLightBarBlinkingParameter) == 3);
static_assert(sizeof(PadContainerIdInformation) == 0x2004);
static_assert(sizeof(PadVolumeGain) == 4);
static_assert(offsetof(PadVolumeGain, micGain) == 3);
static_assert(sizeof(PadButtonRemappingInfo) == 16);
static_assert(offsetof(PadButtonRemappingInfo, mode) == 15);

namespace {

constexpr int PAD_ERROR_DEVICE_NOT_CONNECTED = static_cast<int>(0x80920007);
constexpr int PAD_ERROR_DEVICE_NO_HANDLE = static_cast<int>(0x80920008);
constexpr int PAD_ERROR_ALREADY_OPENED = static_cast<int>(0x80920004);
constexpr int PAD_ERROR_UNKNOWN_USER = static_cast<int>(0x809b0081);
constexpr int PAD_ERROR_INVALID_USER_ID = static_cast<int>(0x809b0001);
constexpr int PAD_ERROR_INVALID_PORT_INDEX = static_cast<int>(0x809b0003);
constexpr int PAD_ERROR_INVALID_COLOR = static_cast<int>(0x80920006);
constexpr int PAD_ERROR_NOT_PERMITTED = static_cast<int>(0x80920101);
constexpr int PAD_ERROR_INVALID_BUFFER_LENGTH = static_cast<int>(0x80920102);
constexpr int PAD_ERROR_INVALID_REPORT_ID = static_cast<int>(0x80920104);
constexpr int PAD_ERROR_DRIVER_NO_DEVICE = static_cast<int>(0x803b0003);
constexpr int PAD_ERROR_DRIVER_NOT_SUPPORTED = static_cast<int>(0x803b0004);
constexpr int PAD_DEVICE_ID_BASE = 0x10300;
constexpr int DUAL_SENSE_MODEL = 11;
constexpr std::uint32_t DUAL_SENSE_CAPABILITY = 0x80017fb7;
constexpr PadVersionInfo DUAL_SENSE_VERSION{
    "Jul  4 2025", "10:10:32", {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 4}, 0x313, 0x0110002a,
    {0x41, 0x0a, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0, 0, 0x41, 0, 0, 0x30, 6, 0, 0, 0, 0, 0x0a, 0, 2, 0, 6, 0, 0, 0, 0x2a, 0, 1, 0}};

std::array<std::atomic_bool, PAD_MAX_CONTROLLERS * PAD_VR_PORT_TYPE_COUNT> g_vrOpened{};
std::atomic_bool g_remoteOpened{false};
std::array<std::atomic<int>, PAD_SPECIAL_HANDLE_COUNT> g_specialUsers{};
struct ExtHandleEntry {
    std::atomic_bool open{false};
    std::atomic<int> userId{0};
    std::atomic<int> type{0};
    std::atomic<int> vendor{0};
    std::atomic<int> firstProduct{0};
    std::atomic<int> lastProduct{0};
    std::atomic<int> kind{0};
};
std::array<ExtHandleEntry, PAD_EXT_HANDLE_COUNT> g_extHandles{};
std::atomic_bool g_initialized{false};
std::atomic_bool g_particularMode{false};
std::mutex g_settingsMutex;

bool SpecialHandle(int handle) {
    if (handle < PAD_SPECIAL_HANDLE || handle >= PAD_SPECIAL_HANDLE + PAD_SPECIAL_HANDLE_COUNT) return false;
    const int slot = handle - PAD_SPECIAL_HANDLE;
    return g_specialUsers[slot] != 0;
}

int SpecialHandleOf(int userId) {
    if (userId <= 0) return PAD_ERROR_DEVICE_NO_HANDLE;
    for (int slot = 0; slot < PAD_SPECIAL_HANDLE_COUNT; ++slot) {
        if (g_specialUsers[slot] == userId) return PAD_SPECIAL_HANDLE + slot;
    }
    return PAD_ERROR_DEVICE_NO_HANDLE;
}

int OpenSpecialSlot(int userId) {
    if (userId < 0) return PAD_ERROR_INVALID_USER_ID;
    if (userId == 0) return PAD_ERROR_DEVICE_NO_HANDLE;
    std::lock_guard lock(g_settingsMutex);
    if (SpecialHandleOf(userId) != PAD_ERROR_DEVICE_NO_HANDLE) return PAD_ERROR_ALREADY_OPENED;
    for (int slot = 0; slot < PAD_SPECIAL_HANDLE_COUNT; ++slot) {
        int free = 0;
        if (g_specialUsers[slot].compare_exchange_strong(free, userId)) return PAD_SPECIAL_HANDLE + slot;
    }
    return PAD_ERROR_UNKNOWN_USER;
}

int ExtSlot(int handle) {
    if (handle < PAD_EXT_HANDLE || handle >= PAD_EXT_HANDLE + PAD_EXT_HANDLE_COUNT) return -1;
    const int slot = handle - PAD_EXT_HANDLE;
    return g_extHandles[slot].open.load(std::memory_order_acquire) ? slot : -1;
}

bool ExtHandle(int handle) {
    return ExtSlot(handle) >= 0;
}

int ExtType(int handle) {
    const int slot = ExtSlot(handle);
    return slot >= 0 ? g_extHandles[slot].type.load(std::memory_order_relaxed) : -1;
}

bool SpecialPortHandle(int handle) {
    return SpecialHandle(handle) || ExtType(handle) == PAD_PORT_TYPE_SPECIAL;
}

int OpenExtHandle(int userId, int type, int vendor, int firstProduct, int lastProduct, int kind) {
    std::lock_guard lock(g_settingsMutex);
    for (int slot = 0; slot < PAD_EXT_HANDLE_COUNT; ++slot) {
        const ExtHandleEntry& entry = g_extHandles[slot];
        if (!entry.open.load(std::memory_order_relaxed)) continue;
        if (entry.userId.load(std::memory_order_relaxed) == userId &&
            entry.type.load(std::memory_order_relaxed) == type &&
            entry.vendor.load(std::memory_order_relaxed) == vendor &&
            entry.firstProduct.load(std::memory_order_relaxed) == firstProduct &&
            entry.lastProduct.load(std::memory_order_relaxed) == lastProduct &&
            entry.kind.load(std::memory_order_relaxed) == kind) {
            return PAD_ERROR_ALREADY_OPENED;
        }
    }
    for (int slot = 0; slot < PAD_EXT_HANDLE_COUNT; ++slot) {
        ExtHandleEntry& entry = g_extHandles[slot];
        if (entry.open.load(std::memory_order_relaxed)) continue;
        entry.userId.store(userId, std::memory_order_relaxed);
        entry.type.store(type, std::memory_order_relaxed);
        entry.vendor.store(vendor, std::memory_order_relaxed);
        entry.firstProduct.store(firstProduct, std::memory_order_relaxed);
        entry.lastProduct.store(lastProduct, std::memory_order_relaxed);
        entry.kind.store(kind, std::memory_order_relaxed);
        entry.open.store(true, std::memory_order_release);
        return PAD_EXT_HANDLE + slot;
    }
    return PAD_ERROR_DEVICE_NO_HANDLE;
}

int PortOf(int handle) {
    if (handle < PAD_HANDLE_BASE || handle >= PAD_HANDLE_BASE + PAD_MAX_CONTROLLERS) return -1;
    const int port = handle - PAD_HANDLE_BASE;
    return Pad::IsPortOpen(port) ? port : -1;
}

bool VrPortType(int type) {
    return type >= PAD_PORT_TYPE_VR_FIRST && type < PAD_PORT_TYPE_VR_FIRST + PAD_VR_PORT_TYPE_COUNT;
}

bool VrPortsAllowed() {
    return (GetAppAttribute3_nid_no_patch() & PAD_VR_PORT_ATTRIBUTE3) != 0;
}

int VrHandleFor(int port, int type) {
    return PAD_VR_HANDLE + port * PAD_VR_PORT_TYPE_COUNT + (type - PAD_PORT_TYPE_VR_FIRST);
}

int VrSlotIndex(int handle) {
    if (handle < PAD_VR_HANDLE || handle >= PAD_VR_HANDLE + PAD_MAX_CONTROLLERS * PAD_VR_PORT_TYPE_COUNT) return -1;
    return handle - PAD_VR_HANDLE;
}

int VrSlotOf(int handle) {
    const int slot = VrSlotIndex(handle);
    return slot >= 0 && g_vrOpened[slot] ? slot : -1;
}

bool VrHandle(int handle) {
    return VrSlotOf(handle) >= 0;
}

bool KnownHandle(int handle) {
    return PortOf(handle) >= 0 || SpecialHandle(handle) || ExtHandle(handle);
}

int DeviceOf(int handle) {
    if (!KnownHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
    if (SpecialHandle(handle) || ExtHandle(handle)) return PAD_ERROR_DEVICE_NOT_CONNECTED;
    return Pad::IsConnected(PortOf(handle)) ? PAD_OK : PAD_ERROR_DEVICE_NOT_CONNECTED;
}

int PortOfDevice(int deviceId) {
    const int port = deviceId >= PAD_DEVICE_ID_BASE && deviceId < PAD_DEVICE_ID_BASE + PAD_MAX_CONTROLLERS ? deviceId - PAD_DEVICE_ID_BASE : -1;
    return Pad::IsConnected(port) ? port : -1;
}

template <typename Answer>
int CopyAnswer(Answer* output, const Answer& answer) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(output, &answer, sizeof(answer));
    errno = savedErrno;
    return copied ? PAD_OK : PAD_ERROR_INVALID_ARG;
}

PadDeviceInfo DualSenseInfo(int deviceId, int port) {
    PadDeviceInfo info{};
    info.busType = 1;
    info.reserved0[0] = 1;
    info.deviceId = deviceId;
    std::reverse_copy(std::begin(PAD_BD_ADDRESS), std::end(PAD_BD_ADDRESS), info.bluetoothAddress);
    info.bluetoothAddress[0] = static_cast<std::uint8_t>(info.bluetoothAddress[0] + port);
    info.vendorId = 0x054c;
    info.productId = 0x0ce6;
    info.reserved2[1] = 1;
    info.version = DUAL_SENSE_VERSION;
    info.capability = DUAL_SENSE_CAPABILITY;
    info.touchPixelDensity = 4486;
    info.touchWidth = kTouchPadWidth;
    info.touchHeight = kTouchPadHeight;
    info.stickDeadZone[0] = info.stickDeadZone[1] = 13;
    return info;
}

template <typename Change>
int ChangeSetting(int handle, Change change) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    std::lock_guard lock(g_settingsMutex);
    if (!KnownHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
    const int port = PortOf(handle);
    if (port >= 0) change(port);
    return PAD_OK;
}

constexpr std::size_t PAD_LEONARDO_UNIQUE_DATA_SIZE = 0x18;
constexpr std::uint32_t PAD_HISTORY_BUFFER_SIZE = 0x960;
constexpr std::int32_t PAD_OPEN_EXT2_PARAM_SIZE = 0x10;

void WriteDefaultData(PadData* data) {
    std::memset(data, 0, sizeof(*data));
    data->left_stick_x = data->left_stick_y = data->right_stick_x = data->right_stick_y = 0x80;
    data->orientation_w = 1.0f;
    data->acceleration_y = 1.0f;
}

bool SystemRemote(int userId, int type) {
    return userId == PAD_USER_ID_SYSTEM && type == PAD_PORT_TYPE_REMOTE;
}

bool RemoteHandle(int handle) {
    return g_remoteOpened && handle == PAD_REMOTE_HANDLE;
}

int OpenPortType(int handle) {
    const int extType = ExtType(handle);
    if (extType >= 0) return extType;
    if (SpecialHandle(handle)) return PAD_PORT_TYPE_SPECIAL;
    if (RemoteHandle(handle)) return PAD_PORT_TYPE_REMOTE;
    return PortOf(handle) >= 0 ? PAD_PORT_TYPE_STANDARD : -1;
}

constexpr std::uint64_t PAD_REPORT_MAX_SIZE = 0x40;
constexpr std::uint8_t PAD_REPORT_ID_FIRST = 0x30;
constexpr std::uint8_t PAD_REPORT_ID_LAST = 0x4f;

int ReportStatus(int handle, std::uint8_t reportId, const void* data, std::uint64_t size) {
    if (data == nullptr) return PAD_ERROR_INVALID_ARG;
    if (size > PAD_REPORT_MAX_SIZE) return PAD_ERROR_INVALID_BUFFER_LENGTH;
    if (reportId < PAD_REPORT_ID_FIRST || reportId > PAD_REPORT_ID_LAST) return PAD_ERROR_INVALID_REPORT_ID;
    if (ExtHandle(handle)) return PAD_ERROR_DEVICE_NOT_CONNECTED;
    return KnownHandle(handle) || RemoteHandle(handle) ? PAD_ERROR_NOT_PERMITTED : PAD_OK;
}

int PortForUser(int userId, int type, int index) {
    if (index != 0 || type != PAD_PORT_TYPE_STANDARD || userId < 0x10000000 ||
        userId >= 0x10000000 + PAD_MAX_CONTROLLERS) return -1;
    return userId - 0x10000000;
}

bool ValidPort(int userId, int type, int index) {
    if (index != 0) return false;
    if (type == PAD_PORT_TYPE_SPECIAL || SystemRemote(userId, type)) return true;
    return PortForUser(userId, type, index) >= 0;
}

constexpr std::uint32_t PAD_THREE_VIBRATION_MODES_SDK_VERSION = 0x03000000;
constexpr std::uint32_t PAD_FIVE_VIBRATION_MODES_SDK_VERSION = 0x08000000;
constexpr std::uint32_t PAD_TRIGGER_EFFECT_MODES_SDK_VERSION = 0x04000000;
constexpr std::uint16_t PAD_PS4_TOUCH_PAD_HEIGHT = 942;
constexpr float PAD_PS4_TOUCH_SCALE = 0.87222224f;
constexpr std::uint8_t PAD_PS4_LIGHT_BAR_MINIMUM = 13;

bool Ps4Process() {
    static const bool ps4 = [] {
        const int savedErrno = errno;
        const bool result = sceKernelIsPs4Process() != 0;
        errno = savedErrno;
        return result;
    }();
    return ps4;
}

bool AllowedVibrationMode(int mode) {
    if (mode < 1 || mode > 5) return false;
    if (mode < 3 || Ps4Process()) return true;
    return ApplicationCompiledSdkVersion() >= (mode == 3 ? PAD_THREE_VIBRATION_MODES_SDK_VERSION : PAD_FIVE_VIBRATION_MODES_SDK_VERSION);
}

void FitTouchPad(PadData* data, int count) {
    if (!Ps4Process()) return;
    for (int index = 0; index < count; ++index) {
        data[index].touch_data_touch0_y = static_cast<std::uint16_t>(data[index].touch_data_touch0_y * PAD_PS4_TOUCH_SCALE);
        data[index].touch_data_touch1_y = static_cast<std::uint16_t>(data[index].touch_data_touch1_y * PAD_PS4_TOUCH_SCALE);
    }
}

int VrControllerHandleStatus() {
    return Pad::IsInitialized() ? PAD_ERROR_INVALID_HANDLE : PAD_ERROR_NOT_INITIALIZED;
}

int HeadsetHand(int handle) {
    const int slot = VrSlotOf(handle);
    return slot >= 0 && slot < PAD_VR_PORT_TYPE_COUNT && Pad::IsInitialized() && AgcDriverOpenXrSessionActive_nid_no_patch() ? slot : -1;
}

PadVrControllerData HeadsetControllerData(int hand) {
    PadVrControllerData state{};
    state.stick[0] = state.stick[1] = 0x80;
    state.acceleration[1] = 1.0f;
    state.orientation[3] = 1.0f;
    state.connected = 1;
    state.connectedCount = 2;
    state.timestamp = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    AgcDriverHmdController controller{};
    if (!AgcDriverHmdController_nid_no_patch(static_cast<std::uint32_t>(hand), &controller)) return state;
    AgcDriverHmdController other{};
    static_cast<void>(AgcDriverHmdController_nid_no_patch(static_cast<std::uint32_t>(1 - hand), &other));
    Pad::FillVrController(state, hand == 0, controller, other);
    return state;
}

int VrTriggerEffectStates(int leftHandle, int rightHandle, PadTriggerEffectStateInformation* states) {
    if (HeadsetHand(leftHandle) < 0 && HeadsetHand(rightHandle) < 0) return VrControllerHandleStatus();
    const PadTriggerEffectStateInformation off{};
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(states, &off, sizeof(off));
    errno = savedErrno;
    return copied ? PAD_OK : PAD_ERROR_INVALID_ARG;
}

}

static_assert(sizeof(PadUpdateData) == 32776);
static_assert(offsetof(PadUpdateData, data) == 8);

static_assert(sizeof(PadMotionSensorPosition) == 12);

extern "C" {

int APS5_VABI scePadClose_nid_postfix(int handle) {
 if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
 if (const int slot = VrSlotIndex(handle); slot >= 0 && g_vrOpened[slot].exchange(false)) return PAD_OK;
 if (RemoteHandle(handle)) {
  g_remoteOpened = false;
  return PAD_OK;
 }
 std::lock_guard lock(g_settingsMutex);
 if (SpecialHandle(handle)) {
  const int slot = handle - PAD_SPECIAL_HANDLE;
  g_specialUsers[slot] = 0;
  return PAD_OK;
 }
 if (const int slot = ExtSlot(handle); slot >= 0) {
  g_extHandles[slot].open.store(false, std::memory_order_release);
  return PAD_OK;
 }
 const int port = PortOf(handle);
 if (port < 0) return PAD_ERROR_INVALID_HANDLE;
 Pad::ClosePort(port);
 return PAD_OK;
}

int APS5_VABI scePadVrControllerSetVibration(std::int32_t handle, std::uint8_t intensity) {
    const int hand = HeadsetHand(handle);
    if (hand < 0) return VrControllerHandleStatus();
    AgcDriverHmdHaptic_nid_no_patch(static_cast<std::uint32_t>(hand), static_cast<float>(intensity) / 255.0f);
    return PAD_OK;
}

int APS5_VABI scePadVrControllerSetVibrationMode(std::int32_t handle, std::uint32_t mode) {
    if (mode < 1 || mode > 5) return PAD_ERROR_INVALID_ARG;
    if (mode > 3 && ApplicationCompiledSdkVersion() < PAD_FIVE_VIBRATION_MODES_SDK_VERSION) return PAD_ERROR_INVALID_ARG;
    return HeadsetHand(handle) >= 0 ? PAD_OK : VrControllerHandleStatus();
}

int APS5_VABI scePadVrControllerReadCombinedState(std::int32_t leftHandle, std::int32_t rightHandle, PadVrControllerCombinedState* state) {
    if (state == nullptr) return PAD_ERROR_INVALID_ARG;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI scePadDeviceClassGetExtendedInformation(int handle, PadDeviceClassExtendedInformation* info) {
 if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
 if (info == nullptr) return PAD_ERROR_INVALID_ARG;
 if (!KnownHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
 PadDeviceClassExtendedInformation localInfo{};
 localInfo.deviceClass = SpecialPortHandle(handle) ? -1 : PAD_DEVICE_CLASS_STANDARD;
 const int savedErrno = errno;
 const bool copied = GuestCopyOut_nid_no_patch(info, &localInfo, sizeof(localInfo));
 errno = savedErrno;
 if (!copied) return PAD_ERROR_INVALID_ARG;
 return PAD_OK;
}

int APS5_VABI scePadDeviceClassParseData(int handle, const PadData* data, PadDeviceClassData* class_data) {
 if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
 if (data == nullptr || class_data == nullptr) return PAD_ERROR_INVALID_ARG;
 if (!KnownHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
 PadDeviceClassData local{};
 if (!SpecialPortHandle(handle) && !ExtHandle(handle)) {
  local.deviceClass = PAD_DEVICE_CLASS_STANDARD;
  bool connected = false;
  const int savedErrno = errno;
  const bool copiedIn = GuestCopyIn_nid_no_patch(&connected, &data->connected, sizeof(connected));
  errno = savedErrno;
  if (!copiedIn) GuestFault_nid_no_patch(__func__);
  local.dataValid = connected;
 }
 const int savedErrno = errno;
 const bool copied = GuestCopyOut_nid_no_patch(class_data, &local, sizeof(local));
 errno = savedErrno;
 if (!copied) GuestFault_nid_no_patch(__func__);
 return PAD_OK;
}

int APS5_VABI scePadGetControllerInformation(int handle, PadControllerInformation* info) {
 if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
 if (info == nullptr) return PAD_ERROR_INVALID_ARG;
 if (!KnownHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
 PadControllerInformation localInfo{};
 if (SpecialPortHandle(handle)) {
  const int savedErrno = errno;
  const bool copied = GuestCopyOut_nid_no_patch(info, &localInfo, sizeof(localInfo));
  errno = savedErrno;
  if (!copied) return PAD_ERROR_INVALID_ARG;
  return PAD_OK;
 }
 localInfo.touchPadInfo.pixelDensity = 44.86f;
 localInfo.touchPadInfo.resolution.x = kTouchPadWidth;
 localInfo.touchPadInfo.resolution.y = Ps4Process() ? PAD_PS4_TOUCH_PAD_HEIGHT : kTouchPadHeight;
 localInfo.stickInfo.deadZoneLeft = 13;
 localInfo.stickInfo.deadZoneRight = 13;
 localInfo.connectionType = PAD_CONNECTION_TYPE_LOCAL;
 const bool ext = ExtHandle(handle);
 const PadConnection connection = ext ? PadConnection{} : Pad::Connection(PortOf(handle));
 localInfo.connected = connection.connected;
 localInfo.connectedCount = connection.count;
 localInfo.deviceClass = PAD_DEVICE_CLASS_STANDARD;
 const int savedErrno = errno;
 const bool copied = GuestCopyOut_nid_no_patch(info, &localInfo, sizeof(localInfo));
 errno = savedErrno;
 if (!copied) return PAD_ERROR_INVALID_ARG;
 return PAD_OK;
}

int APS5_VABI scePadGetHandle(int user_id, int type, int index) {
 if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
 if (VrPortType(type)) {
  const int port = PortForUser(user_id, PAD_PORT_TYPE_STANDARD, index);
  if (port < 0) return PAD_ERROR_DEVICE_NO_HANDLE;
  const int handle = VrHandleFor(port, type);
  return VrHandle(handle) ? handle : PAD_ERROR_DEVICE_NO_HANDLE;
 }
 if (!ValidPort(user_id, type, index)) return PAD_ERROR_DEVICE_NO_HANDLE;
 if (type == PAD_PORT_TYPE_SPECIAL) return SpecialHandleOf(user_id);
 if (SystemRemote(user_id, type)) return g_remoteOpened ? PAD_REMOTE_HANDLE : PAD_ERROR_DEVICE_NO_HANDLE;
 const int port = PortForUser(user_id, type, index);
 if (port < 0 || !Pad::IsPortOpen(port)) return PAD_ERROR_DEVICE_NO_HANDLE;
 return PAD_HANDLE_BASE + port;
}

int APS5_VABI scePadGetInfo_nid_postfix(PadInfo* info) {
 if (info == nullptr) return PAD_ERROR_INVALID_ARG;
 PadInfo local{};
 local.maxConnectCount = PAD_MAX_CONTROLLERS;
 std::uint8_t count = 0;
 for (int port = 0; port < PAD_MAX_CONTROLLERS; ++port) {
  if (Pad::IsConnected(port)) {
   PadInfo::PadTypeInfo& slot = local.padTypeInfo[count];
   slot.connectPort = static_cast<std::uint8_t>(port);
   slot.status = 1;
   slot.deviceType = PAD_DEVICE_TYPE_DUAL_SENSE;
   slot.connectType = PAD_CONNECT_TYPE_BLUETOOTH;
   std::uint8_t mac[6];
   std::memcpy(mac, PAD_BD_ADDRESS, sizeof(mac));
   mac[5] = static_cast<std::uint8_t>(mac[5] + port);
   std::memcpy(slot.bluetoothMacAddress, mac, sizeof(slot.bluetoothMacAddress));
   ++count;
  }
 }
 local.connectedCount[0] = count;
 local.connectedCount[1] = 0;
 const int savedErrno = errno;
 const bool copied = GuestCopyOut_nid_no_patch(info, &local, sizeof(local));
 errno = savedErrno;
 return copied ? PAD_OK : PAD_ERROR_INVALID_ARG;
}

int APS5_VABI scePadGetTriggerEffectState(int handle, PadTriggerEffectStateInformation* info) {
 if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
 if (info == nullptr) return PAD_ERROR_INVALID_ARG;
 if (!KnownHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
 PadTriggerEffectStateInformation localInfo{};
 const int port = PortOf(handle);
 if (port >= 0) PadGetTriggerEffectState_nid_postfix(port, localInfo.state);
 const int savedErrno = errno;
 const bool copied = GuestCopyOut_nid_no_patch(info, &localInfo, sizeof(localInfo));
 errno = savedErrno;
 if (!copied) return PAD_ERROR_INVALID_ARG;
 return PAD_OK;
}

int APS5_VABI scePadGetExtControllerInformation(int handle, void* info) {
 if (info == nullptr) return PAD_ERROR_INVALID_ARG;
 if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
 if (!KnownHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
 if (!SpecialPortHandle(handle)) return PAD_ERROR_NOT_PERMITTED;
 constexpr std::array<std::uint8_t, 0x2c> zeroed{};
 const int savedErrno = errno;
 const bool copied = GuestCopyOut_nid_no_patch(info, zeroed.data(), zeroed.size());
 errno = savedErrno;
 return copied ? PAD_OK : PAD_ERROR_INVALID_ARG;
}

int APS5_VABI scePadSetProcessPrivilege(int privilege) {
 (void)privilege;
 return PAD_OK;
}

int APS5_VABI scePadSetParticularMode(bool mode) {
 g_particularMode.store(mode, std::memory_order_release);
 return PAD_OK;
}

int APS5_VABI scePadGetParticularMode(void) {
 if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
 return g_particularMode.load(std::memory_order_acquire) ? 1 : 0;
}

int APS5_VABI scePadGetControllerBusType(int handle, int* busType) {
 if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
 if (busType == nullptr) return PAD_ERROR_INVALID_ARG;
 const int device = DeviceOf(handle);
 if (device != PAD_OK) return device;
 const int type = PAD_CONNECT_TYPE_BLUETOOTH;
 const int savedErrno = errno;
 const bool copied = GuestCopyOut_nid_no_patch(busType, &type, sizeof(type));
 errno = savedErrno;
 if (!copied) return PAD_ERROR_INVALID_ARG;
 return PAD_OK;
}

int APS5_VABI scePadGetJackState(int handle, int* state) {
 if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
 if (state == nullptr) return PAD_ERROR_INVALID_ARG;
 const int device = DeviceOf(handle);
 if (device != PAD_OK) return device;
 const int jackState = 0;
 const int savedErrno = errno;
 const bool copied = GuestCopyOut_nid_no_patch(state, &jackState, sizeof(jackState));
 errno = savedErrno;
 if (!copied) return PAD_ERROR_INVALID_ARG;
 return PAD_OK;
}

int APS5_VABI scePadIsControllerUpdateRequired(int handle) {
 if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
 return DeviceOf(handle);
}

int APS5_VABI scePadGetContainerIdInformation(int handle, PadContainerIdInformation* info) {
 if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
 if (info == nullptr) return PAD_ERROR_INVALID_ARG;
 const int device = DeviceOf(handle);
 if (device != PAD_OK) return device;
 PadContainerIdInformation localInfo{};
 localInfo.size = 0;
 localInfo.id[0] = '\0';
 const int savedErrno = errno;
 const bool copied = GuestCopyOut_nid_no_patch(info, &localInfo, offsetof(PadContainerIdInformation, id) + 1);
 errno = savedErrno;
 if (!copied) return PAD_ERROR_INVALID_ARG;
 return PAD_OK;
}

int APS5_VABI scePadInit_nid_postfix(void) {
 Pad::Initialize();
 g_initialized.store(true, std::memory_order_release);
 return PAD_OK;
}

int APS5_VABI scePadOpen_nid_postfix(int userId, int type, int index, const void* param) {
 (void)param;
 if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
 const bool vrType = VrPortType(type);
 const bool knownType = type == PAD_PORT_TYPE_STANDARD || type == PAD_PORT_TYPE_SPECIAL || SystemRemote(userId, type);
 if (!vrType && !knownType) return PAD_ERROR_INVALID_ARG;
 if (vrType && !VrPortsAllowed()) return PAD_ERROR_INVALID_ARG;
 if (userId < 0) return PAD_ERROR_INVALID_USER_ID;
 if (index != 0) return PAD_ERROR_INVALID_PORT_INDEX;
 if (vrType) {
  const int port = PortForUser(userId, PAD_PORT_TYPE_STANDARD, index);
  if (port < 0) return PAD_ERROR_UNKNOWN_USER;
  const int handle = VrHandleFor(port, type);
  return g_vrOpened[handle - PAD_VR_HANDLE].exchange(true) ? PAD_ERROR_ALREADY_OPENED : handle;
 }
 if (type == PAD_PORT_TYPE_SPECIAL) {
  return OpenSpecialSlot(userId);
 }
 if (SystemRemote(userId, type)) {
  g_remoteOpened = true;
  return PAD_REMOTE_HANDLE;
 }
 const int port = PortForUser(userId, type, index);
 if (port < 0) {
  return PAD_ERROR_INVALID_ARG;
 }
 std::lock_guard lock(g_settingsMutex);
 if (!Pad::OpenPort(port)) return PAD_ERROR_ALREADY_OPENED;
 return PAD_HANDLE_BASE + port;
}

int APS5_VABI scePadOpenExt(int userId, int type, int index, const void* param) {
 if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
 if (type != PAD_PORT_TYPE_STANDARD && type != PAD_PORT_TYPE_SPECIAL) return PAD_ERROR_INVALID_ARG;
 if (!ValidPort(userId, type, index) || param == nullptr) return PAD_ERROR_INVALID_ARG;
 std::array<std::uint8_t, 7> prefix{};
 const int savedErrno = errno;
 const bool copied = GuestCopyIn_nid_no_patch(prefix.data(), param, prefix.size());
 errno = savedErrno;
 if (!copied) return PAD_ERROR_INVALID_ARG;
 const int vendor = prefix[0] | (prefix[1] << 8);
 const int firstProduct = prefix[2] | (prefix[3] << 8);
 const int lastProduct = prefix[4] | (prefix[5] << 8);
 const auto kind = prefix[6];
 if (firstProduct > lastProduct || kind > 3) return PAD_ERROR_INVALID_ARG;
 if (type == PAD_PORT_TYPE_SPECIAL) {
  if (userId < 0) return PAD_ERROR_INVALID_USER_ID;
  if (userId == 0) return PAD_ERROR_DEVICE_NO_HANDLE;
 }
 return OpenExtHandle(userId, type, vendor, firstProduct, lastProduct, kind);
}

int APS5_VABI scePadReadExt(std::int32_t handle, PadDataExtended* data, std::int32_t count) {
 if (data == nullptr || count < 1 || count > 64) return PAD_ERROR_INVALID_ARG;
 if (ExtHandle(handle)) {
  PadData rest;
  WriteDefaultData(&rest);
  const int savedErrno = errno;
  const bool copied = GuestCopyOut_nid_no_patch(data, &rest, sizeof(rest));
  errno = savedErrno;
  return copied ? 1 : PAD_ERROR_INVALID_ARG;
 }
 return KnownHandle(handle) || RemoteHandle(handle) ? PAD_ERROR_NOT_PERMITTED : PAD_ERROR_INVALID_HANDLE;
}

int APS5_VABI scePadGetFeatureReport(std::int32_t handle, std::uint8_t reportId, void* data, std::size_t size) {
 return ReportStatus(handle, reportId, data, size);
}

int APS5_VABI scePadSetFeatureReport(std::int32_t handle, std::uint8_t reportId, const void* data, std::size_t size) {
 return ReportStatus(handle, reportId, data, size);
}

int APS5_VABI scePadOutputReport(std::int32_t handle, std::uint8_t reportId, const void* data, std::uint64_t size) {
 return ReportStatus(handle, reportId, data, size);
}

int APS5_VABI scePadRead_nid_postfix(int handle, PadData* data, int num) {
 if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
 if (data == nullptr || num < 1 || num > 64) return PAD_ERROR_INVALID_ARG;
 std::unique_lock lock(g_settingsMutex);
 const int port = PortOf(handle);
 const bool special = SpecialHandle(handle);
 const bool remote = RemoteHandle(handle);
 const bool ext = ExtHandle(handle);
 if (port < 0 && !special && !remote && !ext) return PAD_ERROR_INVALID_HANDLE;
 std::array<PadData, 64> localData;
 int count = 1;
 if (remote) std::memset(&localData[0], 0, sizeof(PadData));
 else if (special || ext) WriteDefaultData(&localData[0]);
 else count = Pad::Read(localData.data(), num, port);
 lock.unlock();
 FitTouchPad(localData.data(), count);
 if (count <= 0) return count;
 const int savedErrno = errno;
 const bool copied = GuestCopyOut_nid_no_patch(data, localData.data(), static_cast<std::size_t>(count) * sizeof(PadData));
 errno = savedErrno;
 if (!copied) return PAD_ERROR_INVALID_ARG;
 return count;
}

int APS5_VABI scePadReadState(int handle, PadData* data) {
 if (data == nullptr) return PAD_ERROR_INVALID_ARG;
 PadData localData;
 WriteDefaultData(&localData);
 const int savedErrno = errno;
 if (!GuestCopyOut_nid_no_patch(data, &localData, sizeof(localData))) {
  errno = savedErrno;
  return PAD_ERROR_INVALID_ARG;
 }
 errno = savedErrno;
 if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
 std::unique_lock lock(g_settingsMutex);
 const int port = PortOf(handle);
 const bool special = SpecialHandle(handle);
 const bool remote = RemoteHandle(handle);
 const bool ext = ExtHandle(handle);
 if (port < 0 && !special && !remote && !ext) return PAD_ERROR_INVALID_HANDLE;

 if (remote) std::memset(&localData, 0, sizeof(localData));
 else if (special || ext) WriteDefaultData(&localData);
 else Pad::ReadState(port, localData);
 lock.unlock();
 FitTouchPad(&localData, 1);
 const int savedErrno2 = errno;
 if (!GuestCopyOut_nid_no_patch(data, &localData, sizeof(localData))) {
  errno = savedErrno2;
  return PAD_ERROR_INVALID_ARG;
 }
 errno = savedErrno2;

 return 0;
}

int APS5_VABI scePadResetLightBar(int handle) {
 if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
 if (!KnownHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
 if (SpecialPortHandle(handle)) return PAD_OK;
 const int port = PortOf(handle);
 if (port >= 0) Pad::SetLightBar(port, false, 0, 0, 0);
 return PAD_OK;
}

int APS5_VABI scePadResetOrientation(int handle) {
 return ChangeSetting(handle, [](int port) { Pad::ResetOrientation(port); });
}

int APS5_VABI scePadSetAngularVelocityDeadbandState(int handle, bool enable) {
 return ChangeSetting(handle, [enable](int port) { Pad::SetAngularVelocityDeadband(port, enable); });
}

int APS5_VABI scePadSetConnection(std::int32_t handle, bool connected) {
 if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
 NotImplemented_nid_no_patch(__func__);
 return 0;
}

int APS5_VABI scePadSetLightBar(int handle, const PadLightBarParam* param) {
 if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
 if (param == nullptr) return PAD_ERROR_INVALID_ARG;
 if (!KnownHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
 PadLightBarParam local{};
 const int savedErrno = errno;
 const bool copied = GuestCopyIn_nid_no_patch(&local, param, sizeof(local));
 errno = savedErrno;
 if (!copied) GuestFault_nid_no_patch(__func__);
 if (Ps4Process() && std::max({local.r, local.g, local.b}) < PAD_PS4_LIGHT_BAR_MINIMUM) return PAD_ERROR_INVALID_COLOR;
 if (SpecialPortHandle(handle)) return PAD_OK;
 const int port = PortOf(handle);
 if (port >= 0) Pad::SetLightBar(port, true, local.r, local.g, local.b);
 return PAD_OK;
}

int APS5_VABI scePadSetMotionSensorState(int handle, bool enable) {
 return ChangeSetting(handle, [enable](int port) { Pad::SetMotionEnabled(port, enable); });
}

int APS5_VABI scePadSetTiltCorrectionState(int handle, bool enabled) {
 return ChangeSetting(handle, [enabled](int port) { Pad::SetTiltCorrection(port, enabled); });
}

static bool ValidTriggerCommand(const std::uint8_t* command) {
 std::uint32_t mode = 0;
 std::memcpy(&mode, command, sizeof(mode));
 const std::uint8_t* p = command + 8;
 const auto level = [](std::uint8_t value) { return value <= 8; };
 switch (mode) {
  case 0: return true;
  case 1:
  case 3: return p[0] <= 9 && level(p[1]);
  case 2: return p[0] >= 2 && p[1] > p[0] && p[1] <= 8 && level(p[2]);
  case 4: return std::all_of(p, p + 10, level);
  case 5: return p[1] > p[0] && p[1] <= 9 && p[2] >= 1 && level(p[2]) && p[3] >= 1 && level(p[3]);
  case 6: return std::all_of(p + 1, p + 11, level);
  default: return false;
 }
}

int APS5_VABI scePadSetTriggerEffect(int handle, const void* param) {
 if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
 if (param == nullptr) return PAD_ERROR_INVALID_ARG;
 std::array<std::uint8_t, 120> local{};
 const int savedErrno = errno;
 const bool copied = GuestCopyIn_nid_no_patch(local.data(), param, local.size());
 errno = savedErrno;
 if (!copied) return PAD_ERROR_INVALID_ARG;
 const std::uint8_t* bytes = local.data();
 const std::uint8_t mask = bytes[0];
 if (mask == 0 || (mask & ~0x3u) != 0) {
  return PAD_ERROR_INVALID_ARG;
 }
 for (int trigger = 0; trigger < 2; ++trigger) {
  if ((mask & (1u << trigger)) == 0) continue;
  const std::uint8_t* command = bytes + 8 + 56 * trigger;
  if (!ValidTriggerCommand(command)) return PAD_ERROR_INVALID_ARG;
  std::uint32_t mode = 0;
  std::memcpy(&mode, command, sizeof(mode));
  if (mode > 3 && !Ps4Process() && ApplicationCompiledSdkVersion() < PAD_TRIGGER_EFFECT_MODES_SDK_VERSION) return PAD_ERROR_INVALID_ARG;
 }
 if (!KnownHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
 if (SpecialPortHandle(handle)) return PAD_OK;
 const int port = PortOf(handle);
 if (port >= 0) {
  for (int trigger = 0; trigger < 2; ++trigger) {
   if ((mask & (1u << trigger)) != 0) Pad::SetTriggerCommand(port, trigger, bytes + 8 + 56 * trigger);
  }
 }
 return PAD_OK;
}

int APS5_VABI scePadSetVibration(int handle, const PadVibrationParam* param) {
 if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
 if (param == nullptr) return PAD_ERROR_INVALID_ARG;
 if (!KnownHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
 if (SpecialPortHandle(handle)) return PAD_OK;
 PadVibrationParam local{};
 const int savedErrno = errno;
 const bool copied = GuestCopyIn_nid_no_patch(&local, param, sizeof(local));
 errno = savedErrno;
 if (!copied) GuestFault_nid_no_patch(__func__);
 const int port = PortOf(handle);
 if (port >= 0) Pad::SetVibration(port, local.large_motor, local.small_motor);
 return PAD_OK;
}

int APS5_VABI scePadSetVibrationMode(int handle, int mode) {
 if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
 if (!AllowedVibrationMode(mode)) return PAD_ERROR_INVALID_ARG;
 return ChangeSetting(handle, [mode](int port) { Pad::SetVibrationMode(port, mode); });
}

int APS5_VABI scePadIsSupportedAudioFunction(int handle) {
 if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
 const int device = DeviceOf(handle);
 if (device != PAD_OK) return device;
 return 1;
}

int APS5_VABI scePadSetAudioOutPath(int handle, int path) {
 if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
 if (static_cast<unsigned>(path) > 4u) return PAD_ERROR_INVALID_ARG;
 if (!KnownHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
 if (SpecialPortHandle(handle)) return PAD_OK;
 const int port = PortOf(handle);
 if (port >= 0) Pad::SetAudioOutPath(port, path);
 return PAD_OK;
}

int APS5_VABI scePadSetVolumeGain(int handle, const PadVolumeGain* gain) {
 if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
 if (gain == nullptr) return PAD_ERROR_INVALID_ARG;
 if (!KnownHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
 if (SpecialPortHandle(handle)) return PAD_OK;
 PadVolumeGain local{};
 const int savedErrno = errno;
 const bool copied = GuestCopyIn_nid_no_patch(&local, gain, sizeof(local));
 errno = savedErrno;
 if (!copied) GuestFault_nid_no_patch(__func__);
 const int port = PortOf(handle);
 if (port >= 0) Pad::SetVolumeGain(port, local.speakerVolume, local.headsetVolume, local.micGain);
 return PAD_OK;
}

int APS5_VABI scePadSetVibrationTriggerEffectWeakWhileEmbeddedMicInUse(bool enabled) {
 (void)enabled;
 return PAD_OK;
}

int APS5_VABI scePadVrControllerGetDeviceInformation(std::int32_t handle, PadVrControllerDeviceInformation* info) {
 if (info == nullptr) return PAD_ERROR_INVALID_ARG;
 if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
 if (!KnownHandle(handle) && !RemoteHandle(handle) && !VrHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
 if (!VrHandle(handle) && DeviceOf(handle) == PAD_OK) NotImplemented_nid_no_patch("scePadVrControllerGetDeviceInformation: a handle whose controller is connected");
 PadVrControllerDeviceInformation local{};
 local.connectedCount = Pad::Connection(PortOf(handle)).count;
 if (HeadsetHand(handle) >= 0) {
  local.connectedCount = 2;
  local.connected = 1;
 }
 const int savedErrno = errno;
 const bool copied = GuestCopyOut_nid_no_patch(info, &local, sizeof(local));
 errno = savedErrno;
 return copied ? PAD_OK : PAD_ERROR_INVALID_ARG;
}

int APS5_VABI scePadVrControllerRead(std::int32_t handle, PadVrControllerData* data, std::int32_t count) {
 if (data == nullptr || count < 1 || count > 64) return PAD_ERROR_INVALID_ARG;
 const int hand = HeadsetHand(handle);
 if (hand < 0) return VrControllerHandleStatus();
 const PadVrControllerData state = HeadsetControllerData(hand);
 const int savedErrno = errno;
 const bool copied = GuestCopyOut_nid_no_patch(data, &state, sizeof(state));
 errno = savedErrno;
 return copied ? 1 : PAD_ERROR_INVALID_ARG;
}

int APS5_VABI scePadVrControllerGetTriggerEffectState(std::int32_t leftHandle, std::int32_t rightHandle, PadTriggerEffectStateInformation* states) {
 if (states == nullptr) return PAD_ERROR_INVALID_ARG;
 return VrTriggerEffectStates(leftHandle, rightHandle, states);
}

int APS5_VABI scePadVrControllerReadState(int handle, PadVrControllerData* state) {
 if (state == nullptr) return PAD_ERROR_INVALID_ARG;
 const int hand = HeadsetHand(handle);
 PadVrControllerData rest{};
 rest.stick[0] = rest.stick[1] = 0x80;
 rest.acceleration[1] = 1.0f;
 if (hand >= 0) rest = HeadsetControllerData(hand);
 const int savedErrno = errno;
 const bool copied = GuestCopyOut_nid_no_patch(state, &rest, sizeof(rest));
 errno = savedErrno;
 if (!copied) return PAD_ERROR_INVALID_ARG;
 return Pad::IsInitialized() && VrHandle(handle) ? PAD_OK : VrControllerHandleStatus();
}

int APS5_VABI scePadVrControllerSetTriggerEffect(std::int32_t handle, const PadVrTriggerEffect* effect) {
 if (HeadsetHand(handle) < 0) NotImplemented_nid_no_patch(__func__);
 return PAD_OK;
}

int APS5_VABI scePadVrControllerSetTriggerEffects(std::int32_t leftHandle, std::int32_t rightHandle, const PadVrTriggerEffects* effects) {
 if (effects == nullptr) return PAD_ERROR_INVALID_ARG;
 std::uint8_t mask = 0;
 const int savedErrno = errno;
 const bool copied = GuestCopyIn_nid_no_patch(&mask, effects, sizeof(mask));
 errno = savedErrno;
 if (!copied || mask < 1 || mask > 3) return PAD_ERROR_INVALID_ARG;
 return HeadsetHand(leftHandle) >= 0 || HeadsetHand(rightHandle) >= 0 ? PAD_OK : VrControllerHandleStatus();
}

int APS5_VABI scePadIsRemoteController(int handle, bool* remote) {
 if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
 if (remote == nullptr) return PAD_ERROR_INVALID_ARG;
 if (!KnownHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
 const bool isRemote = false;
 const int savedErrno = errno;
 const bool copied = GuestCopyOut_nid_no_patch(remote, &isRemote, sizeof(isRemote));
 errno = savedErrno;
 if (!copied) return PAD_ERROR_INVALID_ARG;
 return 0;
}

int APS5_VABI scePadSetAngularVelocityBiasCorrectionState(int handle, bool enabled) {
 return ChangeSetting(handle, [enabled](int port) { Pad::SetAngularVelocityBiasCorrection(port, enabled); });
}

APS5_EXPORT("n3kSX62fgNo", scePadUnknown_n3kSX62fgNo);
int APS5_VABI scePadUnknown_n3kSX62fgNo() {
    return g_initialized.load(std::memory_order_acquire) ? PAD_OK : PAD_ERROR_NOT_INITIALIZED;
}

int APS5_VABI scePadVrControllerGetTriggerEffectStates(std::int32_t leftHandle, std::int32_t rightHandle, PadTriggerEffectStateInformation* states) {
    if (states == nullptr) return PAD_ERROR_INVALID_ARG;
    return VrTriggerEffectStates(leftHandle, rightHandle, states);
}

int APS5_VABI scePadGetAccessibilityControllerState(int handle, std::uint32_t* state) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (state == nullptr) return PAD_ERROR_INVALID_ARG;
    if (!KnownHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
    const std::uint32_t controllerState = 0;
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(state, &controllerState, sizeof(controllerState));
    errno = savedErrno;
    if (!copied) return PAD_ERROR_INVALID_ARG;
    return PAD_OK;
}

int APS5_VABI scePadSetTriggerEffectExt(std::int32_t handle, const PadTriggerEffectExtended* effect) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadLastLotusButtonData(std::int32_t handle, std::uint32_t parameter, PadLotusButtonData* data) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadReadStateExt(std::int32_t handle, PadDataExtended* data) {
    if (data == nullptr) return PAD_ERROR_INVALID_ARG;
    PadData localData;
    WriteDefaultData(&localData);
    std::array<std::uint8_t, sizeof(PadData) + 8> record{};
    std::memcpy(record.data(), &localData, sizeof(localData));
    const int savedErrno = errno;
    if (!GuestCopyOut_nid_no_patch(data, record.data(), record.size())) {
        errno = savedErrno;
        return PAD_ERROR_INVALID_ARG;
    }
    errno = savedErrno;
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (ExtHandle(handle)) return PAD_OK;
    return KnownHandle(handle) || RemoteHandle(handle) || VrHandle(handle) ? PAD_ERROR_NOT_PERMITTED : PAD_ERROR_INVALID_HANDLE;
}

int APS5_VABI scePadSetExtensionReport(std::int32_t handle, const PadExtensionReport* report) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadGetExtensionUnitInfo(std::int32_t handle, PadExtensionUnitInfo* info) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (info == nullptr) return PAD_ERROR_INVALID_ARG;
    static_cast<void>(handle);
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI scePadEnableExtensionPort(bool enabled) {
    return 0;
}

int APS5_VABI scePadEnableSpecificDeviceClass(std::int32_t deviceClass) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (deviceClass != 9) return PAD_ERROR_INVALID_ARG;
    return PAD_OK;
}

int APS5_VABI scePadOpenExt2(std::int32_t userId, std::int32_t paramSize, const void* param) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (paramSize != PAD_OPEN_EXT2_PARAM_SIZE || param == nullptr) return PAD_ERROR_INVALID_ARG;
    static_cast<void>(userId);
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI scePadDeviceOpen(std::uint64_t deviceId, std::int32_t type, std::int32_t index) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadGetDataInternal(std::uint8_t port, PadData* data) {
    if (data == nullptr) return PAD_ERROR_INVALID_ARG;
    const int savedErrno = errno;
    if (!GuestWritable_nid_no_patch(data, sizeof(*data))) {
        errno = savedErrno;
        return PAD_ERROR_INVALID_ARG;
    }
    errno = savedErrno;
    if (!Pad::IsInitialized()) {
        PadData localData;
        WriteDefaultData(&localData);
        const int copyErrno = errno;
        if (!GuestCopyOut_nid_no_patch(data, &localData, sizeof(localData))) {
            errno = copyErrno;
            return PAD_ERROR_INVALID_ARG;
        }
        errno = copyErrno;
        return PAD_ERROR_NOT_INITIALIZED;
    }
    if (port >= PAD_MAX_CONTROLLERS) return PAD_ERROR_INVALID_ARG;

    PadData localData;
    try {
        Pad::ReadState(port, localData);
    } catch (const std::invalid_argument&) {
        PadData empty;
        std::memset(&empty, 0, sizeof(empty));
        const int copyErrno = errno;
        GuestCopyOut_nid_no_patch(data, &empty, sizeof(empty));
        errno = copyErrno;
        return PAD_ERROR_INVALID_ARG;
    } catch (const std::exception&) {
        PadData empty;
        std::memset(&empty, 0, sizeof(empty));
        const int copyErrno = errno;
        GuestCopyOut_nid_no_patch(data, &empty, sizeof(empty));
        errno = copyErrno;
        return PAD_ERROR_NOT_INITIALIZED;
    }
    const int savedErrno2 = errno;
    if (!GuestCopyOut_nid_no_patch(data, &localData, sizeof(localData))) {
        errno = savedErrno2;
        return PAD_ERROR_INVALID_ARG;
    }
    errno = savedErrno2;
    return PAD_OK;
}

int APS5_VABI scePadSetUserColor(std::int32_t handle, std::uint32_t color) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadDisableVibration(std::int32_t handle, bool disabled) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (!KnownHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
    if (SpecialPortHandle(handle)) return PAD_OK;
    if (disabled) {
        const int port = PortOf(handle);
        if (port >= 0) Pad::SetVibration(port, 0, 0);
    }
    return PAD_OK;
}

int APS5_VABI scePadSetVibrationStrength(std::int32_t handle, std::uint32_t strength) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadSetLightBarBaseBrightness(std::int32_t handle, std::uint32_t brightness) {
    (void)brightness;
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (!KnownHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
    return PAD_OK;
}

int APS5_VABI scePadSetLightBarBlinking(std::int32_t handle, const PadLightBarBlinkingParameter* parameter) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (parameter == nullptr) return PAD_ERROR_INVALID_ARG;
    if (!KnownHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

std::uint64_t APS5_VABI scePadGetIdleCount(std::int32_t userId) {
    static_cast<void>(userId);
    return Pad::IsInitialized() ? Pad::IdleTime() : 0;
}

int APS5_VABI scePadGetControllerIdleCount(std::int32_t deviceId, std::uint64_t* count) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (deviceId == 0 || count == nullptr) return PAD_ERROR_INVALID_ARG;
    return PortOfDevice(deviceId) < 0 ? PAD_ERROR_DRIVER_NO_DEVICE : PAD_ERROR_DRIVER_NOT_SUPPORTED;
}

int APS5_VABI scePadSetPowerSavingState(std::int32_t handle, std::uint8_t state) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadSetAutoPowerOffCount(std::int32_t count) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadEnableUsbConnection(bool enabled) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (enabled) NotImplemented_nid_no_patch(__func__);
    return PAD_OK;
}

int APS5_VABI scePadEnableAutoDetect(bool enabled) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (enabled) NotImplemented_nid_no_patch(__func__);
    return PAD_OK;
}

int APS5_VABI scePadEnablePlayPauseEmulation(bool enabled) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (enabled) NotImplemented_nid_no_patch(__func__);
    return PAD_OK;
}

int APS5_VABI scePadDisableTrackingLedBatterySaver(bool disabled) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (disabled) NotImplemented_nid_no_patch(__func__);
    return PAD_OK;
}

int APS5_VABI scePadSetLoginUserNumber(std::int32_t number) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadGetCapability(std::int32_t deviceId, std::uint32_t* capability) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (capability == nullptr) return PAD_ERROR_INVALID_ARG;
    if (PortOfDevice(deviceId) < 0) return PAD_ERROR_DRIVER_NO_DEVICE;
    return CopyAnswer(capability, DUAL_SENSE_CAPABILITY);
}

int APS5_VABI scePadShareOutputData(std::int32_t source, std::int32_t destination) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadShareOutputDataWithFunctionType(std::int32_t source, std::int32_t destination, std::uint32_t functionType) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadSetVibrationForce(std::int32_t handle, const PadVibrationParam* param) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (param == nullptr) return PAD_ERROR_INVALID_ARG;
    if (SpecialPortHandle(handle) || ExtHandle(handle)) return PAD_OK;
    const int port = PortOf(handle);
    if (port < 0) return PAD_ERROR_INVALID_HANDLE;
    PadVibrationParam local{};
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&local, param, sizeof(local));
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(__func__);
    Pad::SetVibration(port, local.large_motor, local.small_motor);
    return PAD_OK;
}

int APS5_VABI scePadGetVersionInfo(std::int32_t deviceId, PadVersionInfo* info) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (info == nullptr) return PAD_ERROR_INVALID_ARG;
    if (PortOfDevice(deviceId) < 0) return PAD_ERROR_DRIVER_NO_DEVICE;
    return CopyAnswer(info, DUAL_SENSE_VERSION);
}

int APS5_VABI scePadGetControllerType(std::int32_t handle, std::int32_t* type) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (type == nullptr) return PAD_ERROR_INVALID_ARG;
    if (!KnownHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
    const std::int32_t controllerType = SpecialHandle(handle) || ExtHandle(handle) ? PAD_CONTROLLER_TYPE_UNKNOWN : PAD_CONTROLLER_TYPE_DUAL_SENSE;
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(type, &controllerType, sizeof(controllerType));
    errno = savedErrno;
    if (!copied) return PAD_ERROR_INVALID_ARG;
    return PAD_OK;
}

int APS5_VABI scePadDisableDataConversion(std::int32_t handle, bool disabled) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (!KnownHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
    if (disabled) NotImplemented_nid_no_patch(__func__);
    return PAD_OK;
}

int APS5_VABI scePadSetButtonRemappingInfo(std::int32_t handle, const PadButtonRemappingInfo* info) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadSetProcessPrivilegeOfButtonRemapping(bool enabled) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadSetForceIntercepted(bool enabled) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadIsLightBarBaseBrightnessControllable(std::int32_t handle) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (!KnownHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
    if (SpecialPortHandle(handle)) return 0;
    return 1;
}

int APS5_VABI scePadSwitchConnection(std::int32_t handle, std::uint32_t flags) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadDisableTriggerEffect(std::int32_t handle, bool disabled) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (!KnownHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
    if (SpecialPortHandle(handle)) return PAD_OK;
    const int port = PortOf(handle);
    if (port >= 0) Pad::SetTriggerEffectsDisabled(port, disabled);
    return PAD_OK;
}

int APS5_VABI scePadSetTriggerEffectStrength(std::int32_t handle, std::uint32_t strength) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadGetTriggerEffectInternalState(std::int32_t handle, PadTriggerInternalState* state) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadSetUserNumber(std::int32_t handle, std::int32_t number) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadDisableTransportButtons(bool disabled) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (disabled) NotImplemented_nid_no_patch(__func__);
    return PAD_OK;
}

int APS5_VABI scePadSetLotusIrCodeSetStart(std::int32_t handle, std::uint8_t codeSet, std::uint16_t code, std::size_t dataSize) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadSetLotusIrCodeSetData(std::int32_t handle, std::uint8_t packetIndex, const void* data, std::size_t dataSize) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadSetLotusIrCodeSetEnd(std::int32_t handle) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadGetLotusIrCodeSetResult(std::int32_t handle, std::int32_t* result, std::uint8_t* deviceResult) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadSetLotusEnableIrKey(std::int32_t handle) {
    (void)handle;
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadSetLotusDisableIrKey(std::int32_t handle) {
    (void)handle;
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadGetUsbDetectionState(std::int32_t deviceId, PadUsbDetectionState* state) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (state == nullptr) return PAD_ERROR_INVALID_ARG;
    if (PortOfDevice(deviceId) < 0) return PAD_ERROR_DEVICE_NOT_CONNECTED;
    return CopyAnswer(state, PadUsbDetectionState{});
}

int APS5_VABI scePadUiReadState(std::int32_t handle, PadUiData* data) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadUiReadStateForTuning(std::int32_t handle, PadUiTuningData* data) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadSetStickTriggerTuningMode(std::int32_t handle, std::uint32_t mode) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadSetStickTuningParam(std::int32_t handle, std::uint32_t stick, const PadStickTuningParameter* parameter) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadSetTriggerTuningParam(std::int32_t handle, const PadTriggerTuningParameter* parameter) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadGetProfileHunt(std::int32_t handle, std::int32_t profileId, PadHuntProfile* profile) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadSetProfileHunt(std::int32_t handle, std::int32_t profileId, PadHuntProfile* profile, std::uint32_t* result) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadResetHunt(std::int32_t handle) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadGetProfileInfo(std::int32_t deviceId, std::int32_t profileId, PadProfileInfo* info) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (info == nullptr) return PAD_ERROR_INVALID_ARG;
    static_cast<void>(profileId);
    return PortOfDevice(deviceId) < 0 ? PAD_ERROR_DEVICE_NOT_CONNECTED : PAD_ERROR_DRIVER_NOT_SUPPORTED;
}

int APS5_VABI scePadGetActiveProfileInfo(std::int32_t handle, PadActiveProfileInfo* info) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadDisableActiveProfileChange(std::int32_t handle, bool disabled) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (!KnownHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
    if (disabled) NotImplemented_nid_no_patch(__func__);
    return PAD_OK;
}

int APS5_VABI scePadDisableActiveProfileChangeByDeviceId(std::int32_t deviceId, bool disabled) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (disabled) NotImplemented_nid_no_patch(__func__);
    return PAD_OK;
}

int APS5_VABI scePadSetActiveProfileSlot(std::int32_t deviceId, std::uint32_t slot) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadGetSavedSettingInfo(std::int32_t handle, PadSavedSettingInfo* info) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadSetSavedSettingInfo(std::int32_t handle, const PadSavedSettingInfo* info) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadVrControllerGetPhysicalUsbConnectionStatus(PadVrUsbConnectionStatus* status) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (status == nullptr) return PAD_ERROR_INVALID_ARG;
    return CopyAnswer(status, PadVrUsbConnectionStatus{});
}

int APS5_VABI scePadParseUniqueDataLeonardo(std::int32_t handle, const PadLeonardoData* data, PadLeonardoUniqueData* uniqueData) {
    (void)handle;
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (data == nullptr || uniqueData == nullptr) return PAD_ERROR_INVALID_ARG;
    const std::uint8_t zeroData[PAD_LEONARDO_UNIQUE_DATA_SIZE]{};
    const int savedErrno = errno;
    const bool copiedOut = GuestCopyOut_nid_no_patch(uniqueData, zeroData, sizeof(zeroData));
    errno = savedErrno;
    std::uint8_t probe = 0;
    const bool copiedIn = GuestCopyIn_nid_no_patch(&probe, data, 1);
    errno = savedErrno;
    if (!copiedOut || !copiedIn) return PAD_ERROR_INVALID_ARG;
    return PAD_ERROR_INVALID_HANDLE;
}

int APS5_VABI scePadGetControllerTypeLeonardo(std::int32_t deviceId, std::int32_t* controllerType) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (controllerType == nullptr) return PAD_ERROR_INVALID_ARG;
    return PortOfDevice(deviceId) < 0 ? PAD_ERROR_DRIVER_NO_DEVICE : PAD_ERROR_DRIVER_NOT_SUPPORTED;
}

int APS5_VABI scePadSetControllerTypeLeonardo(std::int32_t deviceId, std::int32_t controllerType) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadGetProfileLeonardo(std::int32_t handle, std::int32_t profileId, PadLeonardoProfile* profile) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadSetProfileLeonardo(std::int32_t handle, std::int32_t profileId, PadLeonardoProfile* profile, std::uint32_t* result) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadResetLeonardo(std::int32_t handle) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadSetProfileEditMode(std::int32_t handle, bool enabled, std::uint32_t profile) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadGetProfileEditMode(std::int32_t handle, std::int32_t* mode) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadGetProfileEditModeLeonardo(std::int32_t handle) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadSetSelectButtonCustomizeMode(std::int32_t handle, bool enabled) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadGetSelectButtonCustomizeMode(std::int32_t handle) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadSetToggleAllReleaseLeonardo(std::int32_t handle) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadEnableControllerIndicator(std::int32_t handle) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (!KnownHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadEnableProfileIndicator(std::int32_t handle) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (!KnownHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadSetProfileIndicatorAnimation(std::int32_t handle, std::uint8_t animation) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadIsCoPilot(std::int32_t handle) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    (void)handle;
    return 0;
}

int APS5_VABI scePadSetIsCoPilot(std::int32_t handle, bool enabled) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadRegisterCollaboInputMgrProcess(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadGetTelemetryInfo(std::int32_t handle, PadTelemetryInfo* info) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadGetActiveTime(std::int32_t deviceId, std::int32_t type, std::uint64_t* activeTime) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (activeTime == nullptr) return PAD_ERROR_INVALID_ARG;
    static_cast<void>(deviceId);
    static_cast<void>(type);
    return CopyAnswer(activeTime, std::uint64_t{0});
}

int APS5_VABI scePadGetDeviceId(std::int32_t handle, std::int32_t* deviceId) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (deviceId == nullptr) return PAD_ERROR_INVALID_ARG;
    const int port = PortOf(handle);
    const int result = CopyAnswer(deviceId, Pad::IsConnected(port) ? PAD_DEVICE_ID_BASE + port : -1);
    if (result != PAD_OK) return result;
    return KnownHandle(handle) ? PAD_OK : PAD_ERROR_INVALID_HANDLE;
}

int APS5_VABI scePadGetInfoByPortType(std::int32_t type, PadPortInfo* info) {
    if (info == nullptr) return PAD_ERROR_INVALID_ARG;
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if ((static_cast<std::uint32_t>(type) & ~2u) != 0) return PAD_ERROR_INVALID_ARG;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI scePadResetLightBarAll(void) {
    return scePadResetLightBarAllByPortType(PAD_PORT_TYPE_STANDARD);
}

int APS5_VABI scePadResetLightBarAllByPortType(std::uint32_t portType) {
    if (portType != PAD_PORT_TYPE_STANDARD && portType != 1 && portType != PAD_PORT_TYPE_SPECIAL) return PAD_ERROR_INVALID_ARG;
    if (!Pad::IsInitialized()) return PAD_OK;
    const int type = static_cast<int>(portType);
    for (int port = 0; port < PAD_MAX_CONTROLLERS; ++port) if (OpenPortType(PAD_HANDLE_BASE + port) == type) scePadResetLightBar(PAD_HANDLE_BASE + port);
    for (int slot = 0; slot < PAD_SPECIAL_HANDLE_COUNT; ++slot) if (OpenPortType(PAD_SPECIAL_HANDLE + slot) == type) scePadResetLightBar(PAD_SPECIAL_HANDLE + slot);
    for (int slot = 0; slot < PAD_EXT_HANDLE_COUNT; ++slot) if (OpenPortType(PAD_EXT_HANDLE + slot) == type) scePadResetLightBar(PAD_EXT_HANDLE + slot);
    return PAD_OK;
}

int APS5_VABI scePadSetLightBarForTracker(std::int32_t handle, const PadLightBarParam* color) {
    return scePadSetLightBar(handle, color);
}

int APS5_VABI scePadReadForTracker(std::int32_t handle, PadTrackerData* data, std::int32_t count) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadReadBlasterForTracker(std::int32_t handle, PadBlasterTrackerData* data, std::int32_t count) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadResetOrientationForTracker(std::int32_t handle) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadGetMotionTimerUnit(std::int32_t handle, float* unit) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (unit == nullptr) return PAD_ERROR_INVALID_ARG;
    const float localUnit = 0.0f;
    const int savedErrno = errno;
    if (!GuestCopyOut_nid_no_patch(unit, &localUnit, sizeof(localUnit))) {
        errno = savedErrno;
        return PAD_ERROR_INVALID_ARG;
    }
    errno = savedErrno;
    if (!KnownHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
    return PAD_ERROR_DEVICE_NOT_CONNECTED;
}

int APS5_VABI scePadSetVrTrackingMode(std::uint8_t mode) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadGetMotionSensorPosition(std::int32_t handle, PadMotionSensorPosition* position) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (position == nullptr) return PAD_ERROR_INVALID_ARG;
    const GuestArena::HostWrite write(position, sizeof(*position));
    if (!write.Open() || !GuestWritable_nid_no_patch(position, sizeof(*position))) return PAD_ERROR_INVALID_ARG;
    if (!KnownHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
    return PAD_ERROR_DEVICE_NOT_CONNECTED;
}

int APS5_VABI scePadGetSphereRadius(std::int32_t handle, float* radius) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (radius == nullptr) return PAD_ERROR_INVALID_ARG;
    const GuestArena::HostWrite write(radius, sizeof(*radius));
    if (!write.Open() || !GuestWritable_nid_no_patch(radius, sizeof(*radius))) return PAD_ERROR_INVALID_ARG;
    if (OpenPortType(handle) != PAD_PORT_TYPE_SPECIAL) return PAD_ERROR_INVALID_HANDLE;
    return PAD_ERROR_DEVICE_NOT_CONNECTED;
}

bool APS5_VABI scePadIsValidHandle(std::int32_t handle, std::int32_t portType) {
    const int type = OpenPortType(handle);
    return Pad::IsInitialized() && type >= 0 && type == portType;
}

bool APS5_VABI scePadIsDS4Connected(std::int32_t handle) {
    (void)handle;
    return false;
}

bool APS5_VABI scePadIsBlasterConnected(std::int32_t handle) {
    (void)handle;
    return false;
}

bool APS5_VABI scePadIsMoveConnected(std::int32_t handle) {
    (void)handle;
    return false;
}

int APS5_VABI scePadGetBluetoothAddress(std::int32_t handle, std::uint64_t* address) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (address == nullptr) return PAD_ERROR_INVALID_ARG;
    const GuestArena::HostWrite write(address, sizeof(*address));
    if (!write.Open() || !GuestWritable_nid_no_patch(address, sizeof(*address))) return PAD_ERROR_INVALID_ARG;
    if (!KnownHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
    return PAD_ERROR_DEVICE_NOT_CONNECTED;
}

int APS5_VABI scePadIsMoveReproductionModel(std::int32_t handle) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    (void)handle;
    return 0;
}

int APS5_VABI scePadReadAstonForTracker(std::int32_t handle, PadAstonTrackerData* data, std::int32_t count) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadGetAstonModel(std::int32_t deviceId) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    return PortOfDevice(deviceId) < 0 ? PAD_ERROR_DRIVER_NO_DEVICE : DUAL_SENSE_MODEL;
}

int APS5_VABI scePadMbusInit(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadMbusTerm(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadConnectPort(std::int32_t userId, std::int32_t portType) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadDisconnectPort(std::int32_t userId, std::int32_t portType) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadDisconnectDevice(std::int32_t deviceId) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadGetDeviceInfo(std::int32_t deviceId, PadDeviceInfo* info) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (info == nullptr) return PAD_ERROR_INVALID_ARG;
    const int port = PortOfDevice(deviceId);
    if (port < 0) return PAD_ERROR_DRIVER_NO_DEVICE;
    return CopyAnswer(info, DualSenseInfo(deviceId, port));
}

int APS5_VABI scePadSetProcessFocus(const PadProcessFocusParameter* parameter) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadVertualDeviceAddDevice(const PadVirtualDeviceParameter* parameter, PadVirtualDeviceId* deviceId) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadVirtualDeviceAddDevice(const PadVirtualDeviceParameter* parameter, PadVirtualDeviceId* deviceId) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadVirtualDeviceDeleteDevice(std::int32_t deviceId) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadVirtualDeviceInsertData(std::int32_t deviceId, const PadData* data) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadVirtualDeviceInsertTriggerInternalState(std::int32_t deviceId, const PadVirtualTriggerInternalState* state) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadVirtualDeviceGetRemoteSetting(std::int32_t deviceId, PadRemoteSetting* setting) {
    (void)deviceId;
    (void)setting;
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadVirtualDeviceSetTriggerEffectSetting(std::int32_t handle, const PadVirtualTriggerSetting* setting) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadVirtualDeviceDisableButtonRemapping(bool disabled) {
    (void)disabled;
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadSetShareButtonMaskForRemotePlay(std::uint8_t mask) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadSetPS4BcVibrationMode(std::uint8_t mode) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    static_cast<void>(mode);
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI scePadSetVirtualDeviceComponentInformation(std::int32_t deviceId, const PadVirtualDeviceComponentInformation* info) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadEnablePs4CompatibleMode(std::int32_t handle, bool enabled) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (!KnownHandle(handle)) return PAD_ERROR_INVALID_HANDLE;
    if (enabled) NotImplemented_nid_no_patch(__func__);
    return PAD_OK;
}

int APS5_VABI scePadGetLicenseControllerInformation(std::int32_t handle, PadLicenseControllerInformation* info) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadReadHistory(std::int32_t handle, PadHistoryData* data, std::uint32_t size) {
    if (!Pad::IsInitialized()) return PAD_ERROR_NOT_INITIALIZED;
    if (size != PAD_HISTORY_BUFFER_SIZE) return PAD_ERROR_INVALID_ARG;
    static_cast<void>(handle);
    static_cast<void>(data);
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI scePadStartRecording(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadStopRecording(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadRemoteControlInsertData(const std::uint8_t* data) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadRemoteControlInsertDataForAston(const std::uint8_t* data) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadGetFeatureReport2(std::int32_t handle, std::uint8_t reportId, void* data, std::size_t size) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadSetFeatureReport2(std::int32_t handle, std::uint8_t reportId, const void* data, std::size_t size) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadSetMuteLed(std::int32_t handle, std::uint32_t mode) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI scePadBondUpdateInit(void) {
    if (!g_initialized.load(std::memory_order_acquire)) return PAD_ERROR_NOT_INITIALIZED;
    NotImplemented_nid_no_patch("scePadBondUpdateInit: the bond-update ioctl");
    return 0;
}

int APS5_VABI scePadBondUpdateIsReady(std::int32_t deviceId, std::int32_t* ready) {
    (void)deviceId;
    if (!g_initialized.load(std::memory_order_acquire)) return PAD_ERROR_NOT_INITIALIZED;
    if (ready == nullptr) return PAD_ERROR_INVALID_ARG;
    NotImplemented_nid_no_patch("scePadBondUpdateIsReady: the driver answer behind the bond-update ioctl");
    return 0;
}

int APS5_VABI scePadBondUpdateStart(std::int32_t handle, const PadUpdateParameter* parameter) {
    (void)handle;
    if (!g_initialized.load(std::memory_order_acquire)) return PAD_ERROR_NOT_INITIALIZED;
    if (parameter == nullptr) return PAD_ERROR_INVALID_ARG;
    NotImplemented_nid_no_patch("scePadBondUpdateStart: the bond-update ioctl");
    return 0;
}

int APS5_VABI scePadBondUpdateGetStatus(std::int32_t deviceId, std::int32_t* status) {
    (void)deviceId;
    if (!g_initialized.load(std::memory_order_acquire)) return PAD_ERROR_NOT_INITIALIZED;
    if (status == nullptr) return PAD_ERROR_INVALID_ARG;
    NotImplemented_nid_no_patch("scePadBondUpdateGetStatus: the driver answer behind the bond-update ioctl");
    return 0;
}

int APS5_VABI scePadBondUpdateSendData(std::int32_t deviceId, const PadUpdateData* data) {
    (void)deviceId;
    if (!g_initialized.load(std::memory_order_acquire)) return PAD_ERROR_NOT_INITIALIZED;
    if (data == nullptr) return PAD_ERROR_INVALID_ARG;
    std::size_t size = 0;
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&size, data, sizeof(size));
    errno = savedErrno;
    if (!copied || size != 0x8000) return PAD_ERROR_INVALID_ARG;
    NotImplemented_nid_no_patch("scePadBondUpdateSendData: the bond-update ioctl");
    return 0;
}

int APS5_VABI scePadBondUpdateResetBond(std::int32_t deviceId) {
    (void)deviceId;
    if (!g_initialized.load(std::memory_order_acquire)) return PAD_ERROR_NOT_INITIALIZED;
    NotImplemented_nid_no_patch("scePadBondUpdateResetBond: the bond-update ioctl");
    return 0;
}

int APS5_VABI scePadBondUpdateGetReconnectStatus(std::int32_t* status) {
    if (!g_initialized.load(std::memory_order_acquire)) return PAD_ERROR_NOT_INITIALIZED;
    if (status == nullptr) return PAD_ERROR_INVALID_ARG;
    NotImplemented_nid_no_patch("scePadBondUpdateGetReconnectStatus: the driver answer behind the bond-update ioctl");
    return 0;
}

int APS5_VABI scePadBondUpdateTerm(void) {
    if (!g_initialized.load(std::memory_order_acquire)) return PAD_ERROR_NOT_INITIALIZED;
    NotImplemented_nid_no_patch("scePadBondUpdateTerm: the bond-update ioctl");
    return 0;
}

int APS5_VABI scePadControllerUpdateInit(void) {
    if (!g_initialized.load(std::memory_order_acquire)) return PAD_ERROR_NOT_INITIALIZED;
    NotImplemented_nid_no_patch("scePadControllerUpdateInit: the controller-update ioctl");
    return 0;
}

int APS5_VABI scePadControllerUpdateIsUpdateNeeded2(std::int32_t deviceId, const std::uint32_t* version, std::uint16_t* status) {
    (void)deviceId;
    if (status == nullptr) return PAD_ERROR_INVALID_ARG;
    const std::uint16_t value = 0;
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(status, &value, sizeof(value));
    errno = savedErrno;
    if (!copied) return PAD_ERROR_INVALID_ARG;
    if (version == nullptr) return PAD_ERROR_INVALID_ARG;
    NotImplemented_nid_no_patch("scePadControllerUpdateIsUpdateNeeded2: the driver answer behind the controller-update ioctl");
    return 0;
}

int APS5_VABI scePadControllerUpdateIsReady(std::int32_t deviceId, std::int32_t* ready) {
    (void)deviceId;
    if (!g_initialized.load(std::memory_order_acquire)) return PAD_ERROR_NOT_INITIALIZED;
    if (ready == nullptr) return PAD_ERROR_INVALID_ARG;
    NotImplemented_nid_no_patch("scePadControllerUpdateIsReady: the driver answer behind the controller-update ioctl");
    return 0;
}

int APS5_VABI scePadControllerUpdateStart(std::int32_t handle, const PadUpdateParameter* parameter) {
    (void)handle;
    if (!g_initialized.load(std::memory_order_acquire)) return PAD_ERROR_NOT_INITIALIZED;
    if (parameter == nullptr) return PAD_ERROR_INVALID_ARG;
    NotImplemented_nid_no_patch("scePadControllerUpdateStart: the controller-update ioctl");
    return 0;
}

int APS5_VABI scePadControllerUpdateGetStatus(std::int32_t deviceId, std::int32_t* status) {
    (void)deviceId;
    if (!g_initialized.load(std::memory_order_acquire)) return PAD_ERROR_NOT_INITIALIZED;
    if (status == nullptr) return PAD_ERROR_INVALID_ARG;
    NotImplemented_nid_no_patch("scePadControllerUpdateGetStatus: the driver answer behind the controller-update ioctl");
    return 0;
}

int APS5_VABI scePadControllerUpdateSendData(std::int32_t deviceId, const PadUpdateData* data) {
    (void)deviceId;
    if (!g_initialized.load(std::memory_order_acquire)) return PAD_ERROR_NOT_INITIALIZED;
    if (data == nullptr) return PAD_ERROR_INVALID_ARG;
    std::size_t size = 0;
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&size, data, sizeof(size));
    errno = savedErrno;
    if (!copied || size != 0x8000) return PAD_ERROR_INVALID_ARG;
    NotImplemented_nid_no_patch("scePadControllerUpdateSendData: the controller-update ioctl");
    return 0;
}

int APS5_VABI scePadControllerUpdateResetController(std::int32_t deviceId) {
    (void)deviceId;
    if (!g_initialized.load(std::memory_order_acquire)) return PAD_ERROR_NOT_INITIALIZED;
    NotImplemented_nid_no_patch("scePadControllerUpdateResetController: the controller-update ioctl");
    return 0;
}

int APS5_VABI scePadControllerUpdateGetReconnectStatus(std::int32_t* status) {
    if (!g_initialized.load(std::memory_order_acquire)) return PAD_ERROR_NOT_INITIALIZED;
    if (status == nullptr) return PAD_ERROR_INVALID_ARG;
    NotImplemented_nid_no_patch("scePadControllerUpdateGetReconnectStatus: the driver answer behind the controller-update ioctl");
    return 0;
}

int APS5_VABI scePadControllerUpdateTerm(void) {
    if (!g_initialized.load(std::memory_order_acquire)) return PAD_ERROR_NOT_INITIALIZED;
    NotImplemented_nid_no_patch("scePadControllerUpdateTerm: the controller-update ioctl");
    return 0;
}

}
