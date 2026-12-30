#pragma once

#include "SceTypes.hpp"
#include "prx/libSceCommonDialog/CommonDialog.hpp"
#include <cstdint>

struct PlayGoDialogChunkListItem {
    const char* label;
    const std::uint16_t* chunkIds;
    std::uint32_t numberOfEntries;
    std::uint8_t reserved[36];
};

struct PlayGoDialogProgressBarParam {
    std::int32_t barType;
    std::uint32_t reserved0;
    const PlayGoDialogChunkListItem* chunkList;
    std::uint32_t numberOfEntries;
    std::uint8_t reserved1[60];
};

struct PlayGoDialogDiscChangeParam {
    std::int32_t type;
    std::uint32_t padding;
    std::uint64_t languageMask;
    std::uint8_t reserved[48];
};

struct PlayGoDialogRequestInstallParam {
    std::int32_t type;
    std::uint32_t reserved0;
    const PlayGoOptionalChunk* option;
    std::uint8_t reserved1[56];
};

struct PlayGoDialogParam {
    CommonDialogBaseParam base;
    std::uint64_t size;
    std::int32_t handle;
    std::int32_t mode;
    const PlayGoDialogProgressBarParam* progBarParam;
    const PlayGoDialogDiscChangeParam* discChangeParam;
    const PlayGoDialogRequestInstallParam* requestInstallParam;
    std::uint8_t reserved[16];
};

static_assert(sizeof(PlayGoDialogChunkListItem) == 56);
static_assert(sizeof(PlayGoDialogProgressBarParam) == 80);
static_assert(sizeof(PlayGoDialogDiscChangeParam) == 64);
static_assert(sizeof(PlayGoDialogRequestInstallParam) == 72);
static_assert(sizeof(PlayGoDialogParam) == 104);
static_assert(offsetof(PlayGoDialogParam, size) == 48);
static_assert(offsetof(PlayGoDialogParam, handle) == 56);
static_assert(offsetof(PlayGoDialogParam, mode) == 60);
static_assert(offsetof(PlayGoDialogParam, progBarParam) == 64);
static_assert(offsetof(PlayGoDialogParam, reserved) == 88);

extern "C" {

int APS5_VABI scePlayGoDialogInitialize(void);
int APS5_VABI scePlayGoDialogTerminate(void);
int APS5_VABI scePlayGoDialogOpen(const PlayGoDialogParam* param);
int APS5_VABI scePlayGoDialogClose(void);
int APS5_VABI scePlayGoDialogUpdateStatus(void);
int APS5_VABI scePlayGoDialogGetResult(PlayGoDialogResult* result);
int APS5_VABI scePlayGoDialogGetStatus(void);

}
