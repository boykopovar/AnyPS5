#pragma once

#include "SceTypes.hpp"

extern "C" {

int APS5_VABI sceSocialScreenCloseSeparateMode();
int APS5_VABI sceSocialScreenConfigureSeparateMode(const void* parameter);
int APS5_VABI sceSocialScreenCrashDaemon();
int APS5_VABI sceSocialScreenGetIgnoreSeparateMode(std::int32_t* ignore);
int APS5_VABI sceSocialScreenInitialize();
int APS5_VABI sceSocialScreenInitializeSeparateModeParameter(void* parameter);
int APS5_VABI sceSocialScreenOpenSeparateMode();
int APS5_VABI sceSocialScreenReserveHighFrameRateVideoCaptureRequest();
int APS5_VABI sceSocialScreenSetIgnoreSeparateMode(std::int32_t ignore);
int APS5_VABI sceSocialScreenSetMode(std::int32_t mode);
int APS5_VABI sceSocialScreenTerminate();

}
