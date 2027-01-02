#include "prx/libScePlayGoDialog/include/Api.hpp"
#include "prx/libSceCommonDialog/CommonDialog.hpp"
#include "prx/libScePlayGo/include/Api.hpp"
#include <atomic>
#include <algorithm>
#include <iterator>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <mutex>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"

static_assert(sizeof(PlayGoDialogResult) == 40);
static_assert(offsetof(PlayGoDialogResult, result) == 4);
static_assert(offsetof(PlayGoDialogResult, reserved) == 8);

namespace {

constexpr std::int32_t STATUS_NONE = 0;
constexpr std::int32_t STATUS_INITIALIZED = 1;
constexpr std::int32_t STATUS_RUNNING = 2;
constexpr std::int32_t STATUS_FINISHED = 3;

constexpr std::int32_t RESULT_OK = 0;
constexpr std::int32_t ERROR_ARG_NULL = static_cast<std::int32_t>(0x80B8000Du);
constexpr std::int32_t ERROR_NOT_RUNNING = static_cast<std::int32_t>(0x80B8000Bu);

constexpr std::int32_t ERROR_NOT_INITIALIZED = static_cast<std::int32_t>(0x80B80003);
constexpr std::int32_t ERROR_ALREADY_INITIALIZED = static_cast<std::int32_t>(0x80B80004);
constexpr std::int32_t ERROR_PARAM_INVALID = static_cast<std::int32_t>(0x80B8000A);
constexpr std::int32_t ERROR_INVALID_STATE = static_cast<std::int32_t>(0x80B80007);

constexpr std::int32_t MODE_PROGRESS_BAR = 1;
constexpr std::int32_t MODE_DISC_CHANGE = 2;
constexpr std::int32_t MODE_REQUEST_INSTALL = 3;
constexpr std::int32_t BAR_SINGLE = 0;
constexpr std::int32_t BAR_ENUMERATED = 1;
constexpr std::int32_t PLAYGO_HANDLE = 1;
constexpr std::uint32_t CHUNK_LIST_ITEM_MAX = 10;
constexpr std::uint32_t CHUNK_ID_MAX = 1000;
constexpr std::size_t MESSAGE_SIZE = 512;
constexpr std::size_t CHUNK_LIST_ITEM_LABEL_SIZE = 128;

std::atomic<int> g_status{STATUS_NONE};
std::mutex g_mutex;
std::int32_t g_handle = 0;
std::uint32_t g_rowCount = 0;
std::uint32_t g_chunkCounts[CHUNK_LIST_ITEM_MAX]{};
std::uint16_t g_chunkIds[CHUNK_LIST_ITEM_MAX][CHUNK_ID_MAX]{};

bool AllZero(const std::uint8_t* bytes, std::size_t count) {
    return std::all_of(bytes, bytes + count, [](std::uint8_t value) { return value == 0; });
}

bool CopyLabel(const char* label, std::size_t maxBytes, const char* function) {
    if (label == nullptr) return false;
    for (std::size_t index = 0; index < maxBytes; ++index) {
        char ch = 0;
        if (!GuestCopyIn_nid_no_patch(&ch, label + index, sizeof(ch))) return false;
        if (ch == 0) return true;
    }
    NotImplemented_nid_no_patch(function);
}

bool QueryProgressComplete(const char* function) {
    if (g_rowCount == 0) return true;
    for (std::uint32_t row = 0; row < g_rowCount; ++row) {
        PlayGoProgress progress{};
        if (scePlayGoGetProgress(g_handle, g_chunkIds[row], g_chunkCounts[row], &progress) != 0) {
            NotImplemented_nid_no_patch(function);
        }
        if (progress.total_size == 0 || progress.progress_size < progress.total_size) return false;
    }
    return true;
}

void RefreshRunningStatus(const char* function) {
    if (g_status.load() != STATUS_RUNNING) return;
    if (QueryProgressComplete(function)) g_status.store(STATUS_FINISHED);
}

int CopyProgressBar(const PlayGoDialogParam& local) {
    if (local.progBarParam == nullptr) return ERROR_PARAM_INVALID;
    if (local.discChangeParam != nullptr || local.requestInstallParam != nullptr) NotImplemented_nid_no_patch("scePlayGoDialogOpen");
    PlayGoDialogProgressBarParam bar{};
    if (!GuestCopyIn_nid_no_patch(&bar, local.progBarParam, sizeof(bar))) return ERROR_ARG_NULL;
    if (bar.barType != BAR_SINGLE && bar.barType != BAR_ENUMERATED) NotImplemented_nid_no_patch("scePlayGoDialogOpen");
    if (bar.reserved0 != 0 || !AllZero(bar.reserved1, sizeof(bar.reserved1))) return ERROR_PARAM_INVALID;
    if (bar.numberOfEntries == 0 || bar.numberOfEntries > CHUNK_LIST_ITEM_MAX) return ERROR_PARAM_INVALID;
    if (bar.chunkList == nullptr) return ERROR_PARAM_INVALID;
    if (bar.barType == BAR_SINGLE && bar.numberOfEntries != 1) return ERROR_PARAM_INVALID;
    g_rowCount = bar.numberOfEntries;
    const std::size_t labelMax = bar.barType == BAR_SINGLE ? MESSAGE_SIZE : CHUNK_LIST_ITEM_LABEL_SIZE;
    for (std::uint32_t row = 0; row < bar.numberOfEntries; ++row) {
        PlayGoDialogChunkListItem item{};
        if (!GuestCopyIn_nid_no_patch(&item, bar.chunkList + row, sizeof(item))) return ERROR_ARG_NULL;
        if (!AllZero(item.reserved, sizeof(item.reserved))) return ERROR_PARAM_INVALID;
        if (item.numberOfEntries == 0 || item.numberOfEntries > CHUNK_ID_MAX) {
            if (item.numberOfEntries > CHUNK_ID_MAX) NotImplemented_nid_no_patch("scePlayGoDialogOpen");
            return ERROR_PARAM_INVALID;
        }
        if (item.chunkIds == nullptr) return ERROR_PARAM_INVALID;
        if (!CopyLabel(item.label, labelMax, "scePlayGoDialogOpen")) return item.label == nullptr ? ERROR_PARAM_INVALID : ERROR_ARG_NULL;
        g_chunkCounts[row] = item.numberOfEntries;
        for (std::uint32_t index = 0; index < item.numberOfEntries; ++index) {
            std::uint16_t chunkId = 0;
            if (!GuestCopyIn_nid_no_patch(&chunkId, item.chunkIds + index, sizeof(chunkId))) return ERROR_ARG_NULL;
            g_chunkIds[row][index] = chunkId;
        }
    }
    return 0;
}

int CopyDiscChange(const PlayGoDialogParam& local) {
    if (local.discChangeParam == nullptr) return ERROR_PARAM_INVALID;
    if (local.progBarParam != nullptr || local.requestInstallParam != nullptr) NotImplemented_nid_no_patch("scePlayGoDialogOpen");
    PlayGoDialogDiscChangeParam disc{};
    if (!GuestCopyIn_nid_no_patch(&disc, local.discChangeParam, sizeof(disc))) return ERROR_ARG_NULL;
    if (disc.type != 0) NotImplemented_nid_no_patch("scePlayGoDialogOpen");
    if (disc.padding != 0 || !AllZero(disc.reserved, sizeof(disc.reserved))) return ERROR_PARAM_INVALID;
    g_rowCount = 0;
    return 0;
}

int CopyRequestInstall(const PlayGoDialogParam& local) {
    if (local.requestInstallParam == nullptr) return ERROR_PARAM_INVALID;
    if (local.progBarParam != nullptr || local.discChangeParam != nullptr) NotImplemented_nid_no_patch("scePlayGoDialogOpen");
    PlayGoDialogRequestInstallParam request{};
    if (!GuestCopyIn_nid_no_patch(&request, local.requestInstallParam, sizeof(request))) return ERROR_ARG_NULL;
    if (request.type < 0 || request.type > 2) NotImplemented_nid_no_patch("scePlayGoDialogOpen");
    if (request.reserved0 != 0 || !AllZero(request.reserved1, sizeof(request.reserved1))) return ERROR_PARAM_INVALID;
    if (request.option == nullptr) return ERROR_PARAM_INVALID;
    PlayGoOptionalChunk option{};
    if (!GuestCopyIn_nid_no_patch(&option, request.option, sizeof(option))) return ERROR_ARG_NULL;
    g_rowCount = 0;
    return 0;
}

}

extern "C" {

int APS5_VABI scePlayGoDialogInitialize(void) {
    int expected = STATUS_NONE;
    if (!g_status.compare_exchange_strong(expected, STATUS_INITIALIZED)) return ERROR_ALREADY_INITIALIZED;
    return 0;
}

int APS5_VABI scePlayGoDialogTerminate(void) {
    int expected = STATUS_INITIALIZED;
    if (!g_status.compare_exchange_strong(expected, STATUS_NONE)) {
        expected = STATUS_FINISHED;
        if (!g_status.compare_exchange_strong(expected, STATUS_NONE)) return ERROR_NOT_INITIALIZED;
    }
    std::lock_guard lock(g_mutex);
    g_handle = 0;
    g_rowCount = 0;
    return 0;
}

int APS5_VABI scePlayGoDialogOpen(const PlayGoDialogParam* param) try {
    if (!param) return ERROR_ARG_NULL;
    if (g_status.load() == STATUS_NONE) return ERROR_NOT_INITIALIZED;
    PlayGoDialogParam local{};
    if (!GuestCopyIn_nid_no_patch(&local, param, sizeof(local))) return ERROR_ARG_NULL;
    if (!ValidateCommonDialogBaseParam(local.base, reinterpret_cast<std::uintptr_t>(param))) return ERROR_PARAM_INVALID;
    if (local.size != sizeof(local) || !AllZero(local.reserved, sizeof(local.reserved))) return ERROR_PARAM_INVALID;
    if (local.handle != PLAYGO_HANDLE) NotImplemented_nid_no_patch("scePlayGoDialogOpen");
    if (local.mode != MODE_PROGRESS_BAR && local.mode != MODE_DISC_CHANGE && local.mode != MODE_REQUEST_INSTALL) {
        NotImplemented_nid_no_patch("scePlayGoDialogOpen");
    }
    std::lock_guard lock(g_mutex);
    int copyError = 0;
    if (local.mode == MODE_PROGRESS_BAR) copyError = CopyProgressBar(local);
    else if (local.mode == MODE_DISC_CHANGE) copyError = CopyDiscChange(local);
    else copyError = CopyRequestInstall(local);
    if (copyError != 0) return copyError;
    g_handle = local.handle;
    const int next = QueryProgressComplete("scePlayGoDialogOpen") ? STATUS_FINISHED : STATUS_RUNNING;
    int expected = STATUS_INITIALIZED;
    if (!g_status.compare_exchange_strong(expected, next)) {
        expected = STATUS_FINISHED;
        if (!g_status.compare_exchange_strong(expected, next)) return ERROR_INVALID_STATE;
    }
    return 0;
} catch (...) {
    throw;
}

int APS5_VABI scePlayGoDialogClose(void) {
    if (g_status.load() == STATUS_NONE) return ERROR_NOT_INITIALIZED;
    if (g_status.load() != STATUS_RUNNING) return ERROR_NOT_RUNNING;
    g_status.store(STATUS_FINISHED);
    return 0;
}

int APS5_VABI scePlayGoDialogUpdateStatus(void) try {
    std::lock_guard lock(g_mutex);
    RefreshRunningStatus("scePlayGoDialogUpdateStatus");
    return g_status.load();
} catch (...) {
    throw;
}

int APS5_VABI scePlayGoDialogGetResult(PlayGoDialogResult* result) {
    if (result == nullptr) return ERROR_ARG_NULL;

    PlayGoDialogResult guestResult{};
    if (!GuestCopyIn_nid_no_patch(
            &guestResult, result, sizeof(guestResult))) {
        return ERROR_ARG_NULL;
    }

    if (!std::all_of(
            std::begin(guestResult.reserved),
            std::end(guestResult.reserved),
            [](std::uint8_t value) { return value == 0; })) {
        return ERROR_PARAM_INVALID;
    }

    if (g_status.load() == STATUS_NONE)
        return ERROR_NOT_INITIALIZED;

    if (g_status.load() != STATUS_FINISHED)
        return COMMON_DIALOG_ERROR_NOT_FINISHED;

    PlayGoDialogResult completed{};
    completed.result = RESULT_OK;

    if (!GuestCopyOut_nid_no_patch(
            result, &completed, sizeof(completed))) {
        return ERROR_ARG_NULL;
    }

    return 0;
}

int APS5_VABI scePlayGoDialogGetStatus(void) try {
    std::lock_guard lock(g_mutex);
    RefreshRunningStatus("scePlayGoDialogGetStatus");
    return g_status.load();
} catch (...) {
    throw;
}

}
