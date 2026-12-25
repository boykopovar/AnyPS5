#pragma once

#include "SceTypes.hpp"

extern "C" {

int APS5_VABI sceVoiceChatRegisterMicEventHandler2(std::int32_t userId, void* handler, void* userArg);
int APS5_VABI sceVoiceChatUnregisterMicEventHandler2(std::int32_t userId);

}
