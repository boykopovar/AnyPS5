#pragma once

#include "SceTypes.hpp"

extern "C" {

int APS5_VABI sceUgcServiceS3Unknown00(void);
int APS5_VABI sceUgcServiceS3Unknown01(void);
int APS5_VABI sceUgcServiceS3CreateRequest(void);
int APS5_VABI sceUgcServiceS3DeleteRequest(void);
int APS5_VABI sceUgcServiceS3CancelRequest(void);
int APS5_VABI sceUgcServiceS3Unknown03(void);
int APS5_VABI sceUgcServiceS3Unknown04(void);
int APS5_VABI sceUgcServiceS3Unknown05(void);
int APS5_VABI sceUgcServiceS3Unknown06(void);
int APS5_VABI sceUgcServiceS3UploadFileWithGmsResponse(void);
int APS5_VABI sceUgcServiceS3Unknown07(void);
int APS5_VABI sceUgcServiceS3Unknown08(void);
int APS5_VABI sceUgcServiceS3DownloadFileWithGmsResponse(void);
int APS5_VABI sceUgcServiceS3Unknown09(void);

}
