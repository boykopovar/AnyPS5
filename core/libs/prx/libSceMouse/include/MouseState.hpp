#ifndef CORE_LIBS_PRX_LIBSCEMOUSE_MOUSESTATE_HPP
#define CORE_LIBS_PRX_LIBSCEMOUSE_MOUSESTATE_HPP

#include "prx/libSceMouse/include/mouse_structs.h"

struct MouseInputEvent {
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t countsX = 0;
    std::int32_t countsY = 0;
    std::int32_t wheel = 0;
    std::int32_t tilt = 0;
    std::uint32_t button = 0;
    bool pressed = false;
    bool resetButtons = false;
    bool connectionChange = false;
    bool connected = true;
};

namespace Mouse {
bool IsOpen();
int Initialize();
int Open(int userId, std::int32_t type, std::int32_t index, const MouseOpenParam* param);
int Close(std::int32_t handle);
int Read(std::int32_t handle, MouseData* data, std::int32_t num);
int CheckRead(std::int32_t handle, const void* data, std::int32_t num);
int CheckHandle(std::int32_t handle);
bool IsInitialized();
int GetHandle(int userId, std::int32_t type);
int SetExtensionConfig(std::int32_t handle, const std::uint8_t* config);
int SetCursor(std::int32_t handle, std::int32_t cursor);
int GetCursor(std::int32_t handle, std::int32_t* cursor);
int SetHandType(std::int32_t handle, std::uint32_t type);
int SetPointerSpeed(std::int32_t handle, std::uint32_t speed);
int ResetAbsolutePosition(std::int32_t handle, std::uint16_t x, std::uint16_t y);
int SetAbsoluteVirtualScreenSize(std::int32_t handle, std::int32_t size);
int SetAbsoluteHighPrecisionMode(std::int32_t handle, std::int32_t mode);
int ReadAbsolutePosition(std::int32_t handle, MouseAbsoluteData* data, std::int32_t num);
int DebugGetDeviceId(std::int32_t handle, std::int32_t* deviceId);
int DisconnectAll();
int VirtualDeviceAddDevice(const void* param, void* out);
int VirtualDeviceDeleteDevice(std::int32_t id);
int VirtualDeviceGetCursor(std::int32_t id, void* cursor);
void Publish(const MouseInputEvent& event);
}

extern "C" void MousePublishInput_nid_no_patch(const MouseInputEvent& event);
extern "C" bool MouseIsOpen_nid_no_patch();

#endif
