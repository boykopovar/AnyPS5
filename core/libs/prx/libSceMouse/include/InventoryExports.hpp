#pragma once

#include "SceTypes.hpp"

extern "C" {

int APS5_VABI sceMouseDisconnectAll();
int APS5_VABI sceMouseVirtualDeviceAddDevice(const void* param, void* output);
int APS5_VABI sceMouseVirtualDeviceDeleteDevice(std::int32_t id);
int APS5_VABI sceMouseVirtualDeviceGetCursor(std::int32_t id, void* cursor);

}
