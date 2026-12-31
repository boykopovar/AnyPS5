#include "prx/libSceSaveDataDialog/include/Api.hpp"
#include "prx/libSceSaveDataDialog.native/include/Api.hpp"
#include "prx/libSceSaveDataDialog.native/SaveDataDialog.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <array>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif
#include <cstdio>
#include <cstdlib>
#include <cstring>

static void ClobberErrno(std::uintptr_t, std::size_t) { errno = 99; }

static std::uintptr_t g_trackedResultStart = 0;
static std::uintptr_t g_trackedResultEnd = 0;
static int g_trackedResultWrites = 0;

static void ClobberErrnoAndCountResultWrites(std::uintptr_t address, std::size_t size) {
    errno = 99;
    if (g_trackedResultStart != 0 && address < g_trackedResultEnd && address + size > g_trackedResultStart) {
        ++g_trackedResultWrites;
    }
}

static void Require(bool value, const char* message) {
    if (!value) {
        std::fprintf(stderr, "%s\n", message);
        std::abort();
    }
}

static void RequireRunning() {
    Require(sceSaveDataDialogGetStatus() == SAVE_DATA_DIALOG_STATUS_RUNNING,
            "save progress must remain running until closed");
    Require(sceSaveDataDialogUpdateStatus() == SAVE_DATA_DIALOG_STATUS_RUNNING,
            "polling save progress must not finish the dialog");
    Require(sceSaveDataDialogIsReadyToDisplay() == 1, "save progress must be ready");
}

struct SaveDataDialogParamOlderSdk {
    std::uint8_t base_param[48];
    std::int32_t size;
    std::int32_t mode;
    std::int32_t disp_type;
    std::uint32_t pad0;
    void* anim_param;
    void* items;
    void* user_msg_param;
    void* sys_msg_param;
    void* error_code_param;
    void* prog_bar_param;
    void* user_data;
};
static_assert(sizeof(SaveDataDialogParamOlderSdk) == 120);

struct RoundGate {
    std::atomic<int> arrived{0};
    std::atomic<int> released{0};
    std::atomic<int> finished{0};

    void WaitRelease(int round) {
        arrived.fetch_add(1);
        while (released.load() < round + 1) {
            std::this_thread::yield();
        }
    }

    void Finish() {
        finished.fetch_add(1);
    }

    void Release(int round) {
        while (arrived.load() < 2 * (round + 1)) {
            std::this_thread::yield();
        }
        released.store(round + 1);
    }

    void WaitFinished(int round) {
        while (finished.load() < 2 * (round + 1)) {
            std::this_thread::yield();
        }
    }
};

int main() {
    SaveDataDialogParam param{};
    param.size = sizeof(param);

    Require(sceSaveDataDialogGetStatus() == SAVE_DATA_DIALOG_STATUS_NONE, "initial status");
    Require(sceSaveDataDialogTerminate() == SAVE_DATA_DIALOG_ERROR_NOT_INITIALIZED, "terminate before init");
    Require(sceSaveDataDialogOpen(&param) == SAVE_DATA_DIALOG_ERROR_INVALID_STATE, "open before init");
    Require(sceSaveDataDialogClose(nullptr) == SAVE_DATA_DIALOG_ERROR_NOT_RUNNING, "close before init");
    SaveDataDialogResult uninitResult{};
    Require(sceSaveDataDialogGetResult(&uninitResult) == SAVE_DATA_DIALOG_ERROR_NOT_FINISHED, "get result before init");
    Require(sceSaveDataDialogProgressBarInc(0, 10) == SAVE_DATA_DIALOG_ERROR_NOT_RUNNING, "progress inc before init");
    Require(sceSaveDataDialogProgressBarSetValue(0, 50) == SAVE_DATA_DIALOG_ERROR_NOT_RUNNING, "progress set value before init");
    Require(sceSaveDataDialogIsReadyToDisplay() == 1, "isReadyToDisplay before init");

    Require(sceSaveDataDialogInitialize() == 0, "initialize");
    Require(sceSaveDataDialogInitialize() == SAVE_DATA_DIALOG_ERROR_ALREADY_INITIALIZED, "double init");
    Require(sceSaveDataDialogOpen(nullptr) == SAVE_DATA_DIALOG_ERROR_ARG_NULL, "open with null param");
    errno = 71;
    Require(sceSaveDataDialogOpen(reinterpret_cast<const void*>(0x10)) == SAVE_DATA_DIALOG_ERROR_ARG_NULL,
            "open with unreadable param");
    Require(errno == 71, "open preserved errno");
    Require(sceSaveDataDialogGetStatus() == SAVE_DATA_DIALOG_STATUS_INITIALIZED,
            "unreadable param must leave the dialog initialized");
    Require(sceSaveDataDialogClose(nullptr) == SAVE_DATA_DIALOG_ERROR_NOT_RUNNING, "close while initialized not running");
    Require(sceSaveDataDialogGetResult(&uninitResult) == SAVE_DATA_DIALOG_ERROR_NOT_FINISHED, "get result before open");
    Require(sceSaveDataDialogProgressBarInc(0, 10) == SAVE_DATA_DIALOG_ERROR_NOT_RUNNING, "progress inc while initialized not running");
    Require(sceSaveDataDialogProgressBarSetValue(0, 50) == SAVE_DATA_DIALOG_ERROR_NOT_RUNNING, "progress set value while initialized not running");

    SaveDataDirName names[2]{{}, {"SDU1"}};
    SaveDataDialogItems items{};
    items.dir_names = names;
    items.dir_names_num = 2;
    int context = 42;
    param = {};
    param.size = sizeof(param);
    param.mode = SAVE_DATA_DIALOG_MODE_PROGRESS_BAR;
    param.items = &items;
    param.user_data = &context;

    for (int save = 0; save < 2; ++save) {
        Require(sceSaveDataDialogOpen(&param) == 0, "open save progress");
        for (int poll = 0; poll < 8; ++poll) RequireRunning();
        Require(sceSaveDataDialogOpen(&param) == SAVE_DATA_DIALOG_ERROR_INVALID_STATE,
                "opening another dialog must not interrupt an active save");
        Require(sceSaveDataDialogProgressBarSetValue(1, 25) == SAVE_DATA_DIALOG_ERROR_PARAM, "set progress invalid target");
        Require(sceSaveDataDialogProgressBarSetValue(0, 101) == SAVE_DATA_DIALOG_ERROR_PARAM, "set progress rate > 100");
        Require(sceSaveDataDialogProgressBarSetValue(0, 25) == 0, "set progress");
        Require(sceSaveDataDialogProgressBarInc(1, 25) == SAVE_DATA_DIALOG_ERROR_PARAM, "inc progress invalid target");
        Require(sceSaveDataDialogProgressBarInc(0, 25) == 0, "increment progress");
        RequireRunning();
        Require(sceSaveDataDialogProgressBarInc(0, 10) == 0, "inc progress while running");
        Require(sceSaveDataDialogProgressBarSetValue(0, 100) == 0, "complete progress");
        RequireRunning();
        Require(sceSaveDataDialogGetResult(&uninitResult) == SAVE_DATA_DIALOG_ERROR_NOT_FINISHED,
                "get result while running");
        Require(sceSaveDataDialogClose(nullptr) == 0, "close save progress");
        Require(sceSaveDataDialogUpdateStatus() == SAVE_DATA_DIALOG_STATUS_FINISHED,
                "closing save progress must finish it");
        Require(sceSaveDataDialogProgressBarInc(0, 10) == SAVE_DATA_DIALOG_ERROR_NOT_RUNNING, "progress inc when finished");
        Require(sceSaveDataDialogProgressBarSetValue(0, 50) == SAVE_DATA_DIALOG_ERROR_NOT_RUNNING, "progress set value when finished");
        SaveDataDirName selected{};
        int callerParamSentinel = 7;
        SaveDataDialogResult result{};
        std::memset(&result, 0xA5, sizeof(result));
        result.pad0 = 0x12345678u;
        result.dir_name = &selected;
        result.param = &callerParamSentinel;
        g_trackedResultStart = reinterpret_cast<std::uintptr_t>(&result);
        g_trackedResultEnd = g_trackedResultStart + sizeof(result);
        g_trackedResultWrites = 0;
        GuestArena::GuestArenaSetHostReadHook_nid_no_patch(ClobberErrno);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ClobberErrnoAndCountResultWrites);
        errno = 71;
        Require(sceSaveDataDialogGetResult(&result) == 0, "read completed result");
        Require(errno == 71, "get result preserved errno");
        Require(g_trackedResultWrites == 1, "get result must write caller result struct in a single guest write");
        g_trackedResultStart = 0;
        g_trackedResultEnd = 0;
        Require(sceSaveDataDialogGetResult(nullptr) == SAVE_DATA_DIALOG_ERROR_ARG_NULL,
                "get result with null result pointer");
        errno = 71;
        Require(sceSaveDataDialogGetResult(reinterpret_cast<SaveDataDialogResult*>(0x10)) == SAVE_DATA_DIALOG_ERROR_ARG_NULL,
                "get result with invalid pointer");
        Require(errno == 71, "get result with invalid pointer preserved errno");
        SaveDataDialogResult invalidDirResult{};
        invalidDirResult.dir_name = reinterpret_cast<void*>(0x10);
        errno = 71;
        Require(sceSaveDataDialogGetResult(&invalidDirResult) == SAVE_DATA_DIALOG_ERROR_ARG_NULL,
                "get result with invalid directory name pointer");
        Require(errno == 71, "get result with invalid dir pointer preserved errno");
        Require(invalidDirResult.mode == 0 && invalidDirResult.result == 0 &&
                invalidDirResult.button_id == 0 && invalidDirResult.user_data == nullptr,
                "invalid directory name pointer must leave result unmutated");
        GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        SaveDataDialogResult nullDirResult{};
        nullDirResult.dir_name = nullptr;
        Require(sceSaveDataDialogGetResult(&nullDirResult) == 0, "get result with null directory name pointer");
        Require(nullDirResult.mode == param.mode && nullDirResult.result == SAVE_DATA_DIALOG_RESULT_OK &&
                nullDirResult.user_data == &context,
                "save result without directory name must preserve mode and context");
        Require(result.mode == param.mode && result.result == SAVE_DATA_DIALOG_RESULT_OK &&
                result.user_data == &context && std::strcmp(selected.data, "SDU1") == 0,
                "save result must preserve its mode, directory and caller context");
        Require(result.pad0 == 0x12345678u && result.param == &callerParamSentinel,
                "save result must preserve caller pad0 and param");
        const auto* resultReserved = reinterpret_cast<const unsigned char*>(result.reserved);
        bool reservedPreserved = true;
        for (std::size_t ri = 0; ri < sizeof(result.reserved); ++ri) reservedPreserved = reservedPreserved && resultReserved[ri] == 0xA5;
        Require(reservedPreserved, "save result must preserve caller reserved bytes");
    }

    Require(sceSaveDataDialogOpen(&param) == 0, "open save progress for terminate test");
    RequireRunning();
    Require(sceSaveDataDialogTerminate() == 0, "terminate while running");
    Require(sceSaveDataDialogGetStatus() == SAVE_DATA_DIALOG_STATUS_NONE, "terminated state");
    Require(sceSaveDataDialogTerminate() == SAVE_DATA_DIALOG_ERROR_NOT_INITIALIZED, "terminate after terminate");

    Require(sceSaveDataDialogInitialize() == 0, "re-initialize for unreadable items");
    SaveDataDialogParam selectionParam{};
    selectionParam.size = sizeof(selectionParam);
    selectionParam.mode = 1;
    selectionParam.items = &items;
    Require(sceSaveDataDialogOpen(&selectionParam) == 0, "open selection dialog with items");
    SaveDataDialogParam unreadableItemsParam{};
    unreadableItemsParam.size = sizeof(unreadableItemsParam);
    unreadableItemsParam.mode = 0;
    unreadableItemsParam.items = reinterpret_cast<void*>(0x10);
    Require(sceSaveDataDialogOpen(&unreadableItemsParam) == SAVE_DATA_DIALOG_ERROR_ARG_NULL,
            "open with unreadable items");
    Require(sceSaveDataDialogGetStatus() == SAVE_DATA_DIALOG_STATUS_FINISHED,
            "unreadable items must leave the previous result finished");
    SaveDataDirName keptDir{};
    SaveDataDialogResult keptResult{};
    keptResult.dir_name = &keptDir;
    Require(sceSaveDataDialogGetResult(&keptResult) == 0, "read result after unreadable items");
    Require(keptResult.mode == 1 && std::strcmp(keptDir.data, "SDU1") == 0,
            "unreadable items must not change the previous result");
    SaveDataDialogItems unreadableNameItems{};
    unreadableNameItems.dir_names = reinterpret_cast<const SaveDataDirName*>(0x10);
    unreadableNameItems.dir_names_num = 1;
    SaveDataDialogParam unreadableNameParam{};
    unreadableNameParam.size = sizeof(unreadableNameParam);
    unreadableNameParam.mode = 0;
    unreadableNameParam.items = &unreadableNameItems;
    Require(sceSaveDataDialogOpen(&unreadableNameParam) == SAVE_DATA_DIALOG_ERROR_ARG_NULL,
            "open with unreadable directory name entry");
    Require(sceSaveDataDialogGetStatus() == SAVE_DATA_DIALOG_STATUS_FINISHED,
            "unreadable directory name entry must leave the previous result finished");
    SaveDataDirName unterminatedName{};
    std::memset(unterminatedName.data, 'U', sizeof(unterminatedName.data));
    SaveDataDialogItems unterminatedItems{};
    unterminatedItems.dir_names = &unterminatedName;
    unterminatedItems.dir_names_num = 1;
    SaveDataDialogParam unterminatedParam{};
    unterminatedParam.size = sizeof(unterminatedParam);
    unterminatedParam.mode = 0;
    unterminatedParam.items = &unterminatedItems;
    Require(sceSaveDataDialogOpen(&unterminatedParam) == SAVE_DATA_DIALOG_ERROR_ARG_NULL,
            "open with a directory name that has no terminating NUL");
    Require(sceSaveDataDialogGetStatus() == SAVE_DATA_DIALOG_STATUS_FINISHED,
            "unterminated directory name must leave the previous result finished");
    Require(sceSaveDataDialogTerminate() == 0, "terminate after unreadable items");

    Require(sceSaveDataDialogInitialize() == 0, "re-initialize");
    param.mode = 1;
    Require(sceSaveDataDialogOpen(&param) == 0, "open selection dialog");
    Require(sceSaveDataDialogUpdateStatus() == SAVE_DATA_DIALOG_STATUS_FINISHED,
            "selection dialog must retain the existing automatic response");
    Require(sceSaveDataDialogProgressBarInc(0, 10) == SAVE_DATA_DIALOG_ERROR_NOT_RUNNING, "progress inc on non-progress dialog");
    Require(sceSaveDataDialogProgressBarSetValue(0, 50) == SAVE_DATA_DIALOG_ERROR_NOT_RUNNING, "progress set value on non-progress dialog");
    SaveDataDirName choices[]{{}, {"slot-10"}, {"slot-1"}};
    items.dir_names = choices;
    items.dir_names_num = 3;
    const auto select = [&](const char* expected) {
        Require(sceSaveDataDialogOpen(&param) == 0, "open a list of saves");
        SaveDataDirName selected{};
        SaveDataDialogResult result{};
        result.dir_name = &selected;
        Require(sceSaveDataDialogGetResult(&result) == 0 && std::strcmp(selected.data, expected) == 0,
                "select the exact preferred directory or the first available save");
    };
#ifdef _WIN32
    Require(_putenv("ANYPS5_SAVEDATA_DIALOG_DIR=slot-1") == 0, "set preferred directory");
#else
    Require(setenv("ANYPS5_SAVEDATA_DIALOG_DIR", "slot-1", 1) == 0, "set preferred directory");
#endif
    select("slot-1");
    items.dir_names_num = 2;
    select("slot-10");
    items.dir_names_num = 0;
    select("");
    items.dir_names_num = 3;
    param.mode = SAVE_DATA_DIALOG_MODE_PROGRESS_BAR;
    Require(sceSaveDataDialogOpen(&param) == 0, "open progress with a preferred directory");
    RequireRunning();
    Require(sceSaveDataDialogClose(nullptr) == 0, "close progress with a preferred directory");
    Require(sceSaveDataDialogGetResult(&keptResult) == 0 && std::strcmp(keptDir.data, "slot-10") == 0,
            "progress keeps the first nonempty directory");
#ifdef _WIN32
    Require(_putenv("ANYPS5_SAVEDATA_DIALOG_DIR=") == 0, "clear preferred directory");
#else
    Require(unsetenv("ANYPS5_SAVEDATA_DIALOG_DIR") == 0, "clear preferred directory");
#endif
    param.mode = 1;
    select("slot-10");
    items.dir_names = names;
    items.dir_names_num = 2;
    Require(sceSaveDataDialogTerminate() == 0, "terminate");
    Require(sceSaveDataDialogTerminate() == SAVE_DATA_DIALOG_ERROR_NOT_INITIALIZED, "terminate when already terminated");
    Require(sceSaveDataDialogGetStatus() == SAVE_DATA_DIALOG_STATUS_NONE, "terminated state");

    Require(sceSaveDataDialogInitialize() == 0, "re-initialize for older-SDK buffer");
    SaveDataDialogParamOlderSdk olderSdkParam{};
    olderSdkParam.size = sizeof(olderSdkParam);
    olderSdkParam.mode = 1;
    Require(sceSaveDataDialogOpen(&olderSdkParam) == 0, "open selection dialog with older-SDK short buffer");
    Require(sceSaveDataDialogGetStatus() == SAVE_DATA_DIALOG_STATUS_FINISHED, "older-SDK short buffer finishes immediately");
    Require(sceSaveDataDialogTerminate() == 0, "terminate older-SDK buffer dialog");

#ifdef _WIN32
    Require(sceSaveDataDialogInitialize() == 0, "re-initialize for boundary test");
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t pageSize = info.dwPageSize;
    auto* pages = static_cast<char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    if (pages != nullptr) {
        DWORD oldProtect = 0;
        Require(VirtualProtect(pages + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0, "protect guard page");
        auto* shortParam = reinterpret_cast<SaveDataDialogParamOlderSdk*>(pages + pageSize - sizeof(SaveDataDialogParamOlderSdk));
        std::memset(shortParam, 0, sizeof(*shortParam));
        shortParam->size = sizeof(SaveDataDialogParamOlderSdk);
        shortParam->mode = 1;
        Require(sceSaveDataDialogOpen(shortParam) == 0, "open with short older-SDK buffer at page boundary");
        Require(sceSaveDataDialogGetStatus() == SAVE_DATA_DIALOG_STATUS_FINISHED, "short buffer at page boundary finishes");
        Require(sceSaveDataDialogTerminate() == 0, "terminate short buffer at page boundary");
        Require(VirtualFree(pages, 0, MEM_RELEASE) != 0, "free guarded pages");
    }
#else
    const long pageSize = sysconf(_SC_PAGESIZE);
    if (pageSize > 0) {
        Require(sceSaveDataDialogInitialize() == 0, "re-initialize for boundary test");
        auto* pages = static_cast<char*>(mmap(nullptr, static_cast<std::size_t>(pageSize) * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        if (pages != MAP_FAILED) {
            Require(mprotect(pages + pageSize, static_cast<std::size_t>(pageSize), PROT_NONE) == 0, "protect guard page");
            auto* shortParam = reinterpret_cast<SaveDataDialogParamOlderSdk*>(pages + pageSize - sizeof(SaveDataDialogParamOlderSdk));
            std::memset(shortParam, 0, sizeof(*shortParam));
            shortParam->size = sizeof(SaveDataDialogParamOlderSdk);
            shortParam->mode = 1;
            Require(sceSaveDataDialogOpen(shortParam) == 0, "open with short older-SDK buffer at page boundary");
            Require(sceSaveDataDialogGetStatus() == SAVE_DATA_DIALOG_STATUS_FINISHED, "short buffer at page boundary finishes");
            Require(sceSaveDataDialogTerminate() == 0, "terminate short buffer at page boundary");
            Require(munmap(pages, static_cast<std::size_t>(pageSize) * 2) == 0, "unmap guarded pages");
        }
    }
#endif

    Require(sceSaveDataDialogInitialize() == 0, "re-initialize for empty selection");
    SaveDataDialogParam emptySelectionParam{};
    emptySelectionParam.size = sizeof(emptySelectionParam);
    emptySelectionParam.mode = 1;
    Require(sceSaveDataDialogOpen(&emptySelectionParam) == 0, "open selection dialog without items");
    Require(sceSaveDataDialogGetStatus() == SAVE_DATA_DIALOG_STATUS_FINISHED, "selection finishes immediately");
    SaveDataDirName emptySelectionDir{};
    std::memset(emptySelectionDir.data, 'X', sizeof(emptySelectionDir.data));
    SaveDataDialogResult emptySelectionResult{};
    emptySelectionResult.dir_name = &emptySelectionDir;
    errno = 71;
    Require(sceSaveDataDialogGetResult(reinterpret_cast<void*>(0x10)) == SAVE_DATA_DIALOG_ERROR_ARG_NULL, "get result on unmapped pointer");
    Require(errno == 71, "get result preserved errno on unmapped pointer");
    SaveDataDialogResult unmappedDirResult{};
    unmappedDirResult.dir_name = reinterpret_cast<SaveDataDirName*>(0x10);
    Require(sceSaveDataDialogGetResult(&unmappedDirResult) == SAVE_DATA_DIALOG_ERROR_ARG_NULL, "get result on unmapped dir_name");
    Require(errno == 71, "get result preserved errno on unmapped dir_name");
    Require(unmappedDirResult.mode == 0 && unmappedDirResult.result == 0 && unmappedDirResult.button_id == 0 && unmappedDirResult.user_data == nullptr, "refused unmapped dir_name leaves destination result unmutated");
    if (GuestArena::GuestArenaAvailable_nid_postfix()) {
        constexpr std::size_t kBlock = 0x10000;
        constexpr std::size_t kSpan = 2 * kBlock;
        auto* const watched = static_cast<unsigned char*>(GuestArena::GuestArenaAllocate_nid_postfix(kSpan, kBlock));
        Require(watched != nullptr, "allocate watched savedata dialog pages");
#ifdef _WIN32
        const HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, kSpan, nullptr);
        Require(section != nullptr, "create watched savedata dialog section");
        GuestArena::GuestArenaMap_nid_postfix(watched, kSpan, section, 0, PAGE_READWRITE);
        CloseHandle(section);
        const bool watchedWrites = GuestArena::GuestArenaWriteWatched_nid_postfix();
#else
        GuestArena::GuestArenaCommit_nid_postfix(watched, kSpan, 0x04, kBlock);
        const bool watchedWrites = GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix();
        if (watchedWrites) {
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(watched, kSpan);
        }
#endif
        const auto collectDirty = [&](void* base, std::size_t bytes) -> bool {
            if (!watchedWrites) {
                return true;
            }
#ifdef _WIN32
            bool any = false;
            for (;;) {
                std::array<void*, 64> pages{};
                std::size_t count = pages.size();
                Require(GuestArena::GuestArenaCollectWrites_nid_postfix(reinterpret_cast<std::uintptr_t>(base), bytes, pages.data(), &count, true),
                        "collect watched savedata dialog writes");
                if (count != 0) {
                    any = true;
                }
                if (count < pages.size()) {
                    break;
                }
            }
            return any;
#else
            bool dirty = false;
            Require(GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(base), bytes,
                [](void* context, std::uintptr_t, std::uintptr_t) { *static_cast<bool*>(context) = true; }, &dirty),
                "collect watched savedata dialog writes");
            return dirty;
#endif
        };
        auto* const watchedResult = reinterpret_cast<SaveDataDialogResult*>(watched);
        auto* const watchedDir = reinterpret_cast<SaveDataDirName*>(watched + kBlock);
        std::memset(watchedResult, 0, sizeof(*watchedResult));
        std::memset(watchedDir->data, 'Y', sizeof(watchedDir->data));
        watchedResult->dir_name = watchedDir;
        if (watchedWrites) {
            static_cast<void>(collectDirty(watched, kSpan));
            Require(!collectDirty(watched, kSpan), "clear watched savedata dialog writes");
#ifdef _WIN32
            MEMORY_BASIC_INFORMATION mbi{};
            Require(VirtualQuery(watchedResult, &mbi, sizeof(mbi)) == sizeof(mbi) && mbi.Protect == PAGE_READONLY, "arm watched result page");
            Require(VirtualQuery(watchedDir, &mbi, sizeof(mbi)) == sizeof(mbi) && mbi.Protect == PAGE_READONLY, "arm watched dir page");
#endif
        }
        errno = 71;
        Require(sceSaveDataDialogGetResult(watchedResult) == 0, "get result into write-watched result and dir_name");
        Require(errno == 71, "write-watched get result preserved errno");
        Require(watchedDir->data[0] == '\0' && watchedResult->mode == emptySelectionParam.mode &&
                watchedResult->result == SAVE_DATA_DIALOG_RESULT_OK, "write-watched result populated cleanly");
        Require(collectDirty(watched, kBlock), "write-watched result did not mark page dirty");
        Require(collectDirty(watched + kBlock, kBlock), "write-watched dir_name did not mark page dirty");

        GuestArena::GuestArenaSetProtection_nid_postfix(reinterpret_cast<std::uintptr_t>(watchedDir), kBlock, 0x02);
        SaveDataDialogResult roDirResult{};
        roDirResult.dir_name = watchedDir;
        errno = 71;
        Require(sceSaveDataDialogGetResult(&roDirResult) == SAVE_DATA_DIALOG_ERROR_ARG_NULL, "refuse read-only dir_name");
        Require(errno == 71, "read-only dir_name preserved errno");
        Require(roDirResult.mode == 0 && roDirResult.result == 0 && roDirResult.button_id == 0 && roDirResult.user_data == nullptr, "read-only dir_name leaves result unmutated");
        GuestArena::GuestArenaSetProtection_nid_postfix(reinterpret_cast<std::uintptr_t>(watchedDir), kBlock, 0x04);
#ifndef _WIN32
        if (watchedWrites) {
            GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(watched, kSpan);
        }
#endif
        GuestArena::GuestArenaReset_nid_postfix(watched, kSpan);
        GuestArena::GuestArenaRelease_nid_postfix(watched, kSpan);
    }
    Require(sceSaveDataDialogGetResult(&emptySelectionResult) == 0, "read empty selection result");
    Require(emptySelectionDir.data[0] == '\0', "empty selection directory name must be null-terminated");
    Require(emptySelectionResult.mode == emptySelectionParam.mode &&
            emptySelectionResult.result == SAVE_DATA_DIALOG_RESULT_OK, "selection result status");
    Require(sceSaveDataDialogTerminate() == 0, "terminate selection");

    Require(sceSaveDataDialogInitialize() == 0, "re-initialize for empty result");
    param = {};
    param.size = sizeof(param);
    param.mode = SAVE_DATA_DIALOG_MODE_PROGRESS_BAR;
    Require(sceSaveDataDialogOpen(&param) == 0, "open progress without items");
    Require(sceSaveDataDialogClose(nullptr) == 0, "close empty progress");
    Require(sceSaveDataDialogUpdateStatus() == SAVE_DATA_DIALOG_STATUS_FINISHED, "finish empty progress");
    SaveDataDirName emptySelected{};
    std::memset(emptySelected.data, 'X', sizeof(emptySelected.data));
    SaveDataDialogResult emptyResult{};
    emptyResult.dir_name = &emptySelected;
    Require(sceSaveDataDialogGetResult(&emptyResult) == 0, "read empty result");
    Require(emptySelected.data[0] == '\0', "empty directory name must be null-terminated");
    Require(sceSaveDataDialogTerminate() == 0, "terminate empty progress");

    Require(sceSaveDataDialogProgressBarInc(0, 10) == SAVE_DATA_DIALOG_ERROR_NOT_RUNNING, "progress inc after terminate");
    Require(sceSaveDataDialogProgressBarSetValue(0, 50) == SAVE_DATA_DIALOG_ERROR_NOT_RUNNING, "progress set value after terminate");
    Require(sceSaveDataDialogIsReadyToDisplay() == 1, "isReadyToDisplay after terminate");

    SaveDataDirName concurrentNames[2]{{}, {"SDU1"}};
    SaveDataDialogItems concurrentItems{};
    concurrentItems.dir_names = concurrentNames;
    concurrentItems.dir_names_num = 2;
    int concurrentContext = 42;
    SaveDataDialogParam concurrentParam{};
    concurrentParam.size = sizeof(concurrentParam);
    concurrentParam.mode = SAVE_DATA_DIALOG_MODE_PROGRESS_BAR;
    concurrentParam.items = &concurrentItems;
    concurrentParam.user_data = &concurrentContext;

    {
        constexpr int kRounds = 100000;
        RoundGate gate;
        std::vector<int> firstCodes(kRounds);
        std::vector<int> secondCodes(kRounds);
        std::thread first([&] {
            for (int round = 0; round < kRounds; ++round) {
                gate.WaitRelease(round);
                firstCodes[round] = sceSaveDataDialogInitialize();
                gate.Finish();
            }
        });
        std::thread second([&] {
            for (int round = 0; round < kRounds; ++round) {
                gate.WaitRelease(round);
                secondCodes[round] = sceSaveDataDialogInitialize();
                gate.Finish();
            }
        });
        for (int round = 0; round < kRounds; ++round) {
            Require(sceSaveDataDialogGetStatus() == SAVE_DATA_DIALOG_STATUS_NONE,
                    "concurrent initialize must start from the terminated state");
            gate.Release(round);
            gate.WaitFinished(round);
            const int firstCode = firstCodes[round];
            const int secondCode = secondCodes[round];
            Require((firstCode == 0 && secondCode == SAVE_DATA_DIALOG_ERROR_ALREADY_INITIALIZED) ||
                    (firstCode == SAVE_DATA_DIALOG_ERROR_ALREADY_INITIALIZED && secondCode == 0),
                    "exactly one concurrent initialize may succeed");
            Require(sceSaveDataDialogTerminate() == 0, "terminate after concurrent initialize");
            Require(sceSaveDataDialogGetStatus() == SAVE_DATA_DIALOG_STATUS_NONE,
                    "concurrent initialize must not survive terminate");
        }
        first.join();
        second.join();
    }

    {
        constexpr int kRounds = 20000;
        RoundGate gate;
        std::vector<int> firstCodes(kRounds);
        std::vector<int> secondCodes(kRounds);
        std::thread first([&] {
            for (int round = 0; round < kRounds; ++round) {
                gate.WaitRelease(round);
                firstCodes[round] = sceSaveDataDialogOpen(&concurrentParam);
                gate.Finish();
            }
        });
        std::thread second([&] {
            for (int round = 0; round < kRounds; ++round) {
                gate.WaitRelease(round);
                secondCodes[round] = sceSaveDataDialogOpen(&concurrentParam);
                gate.Finish();
            }
        });
        for (int round = 0; round < kRounds; ++round) {
            Require(sceSaveDataDialogGetStatus() == SAVE_DATA_DIALOG_STATUS_NONE,
                    "concurrent open must start from the terminated state");
            Require(sceSaveDataDialogInitialize() == 0, "initialize before concurrent open");
            gate.Release(round);
            gate.WaitFinished(round);
            const int firstCode = firstCodes[round];
            const int secondCode = secondCodes[round];
            Require((firstCode == 0 && secondCode == SAVE_DATA_DIALOG_ERROR_INVALID_STATE) ||
                    (firstCode == SAVE_DATA_DIALOG_ERROR_INVALID_STATE && secondCode == 0),
                    "opening another dialog must not interrupt an active save");
            Require(sceSaveDataDialogClose(nullptr) == 0, "close after concurrent open");
            Require(sceSaveDataDialogTerminate() == 0, "terminate after concurrent open");
        }
        first.join();
        second.join();
    }

    {
        constexpr int kRounds = 100000;
        RoundGate gate;
        std::vector<int> firstCodes(kRounds);
        std::vector<int> secondCodes(kRounds);
        std::thread first([&] {
            for (int round = 0; round < kRounds; ++round) {
                gate.WaitRelease(round);
                firstCodes[round] = sceSaveDataDialogTerminate();
                gate.Finish();
            }
        });
        std::thread second([&] {
            for (int round = 0; round < kRounds; ++round) {
                gate.WaitRelease(round);
                secondCodes[round] = sceSaveDataDialogTerminate();
                gate.Finish();
            }
        });
        for (int round = 0; round < kRounds; ++round) {
            Require(sceSaveDataDialogGetStatus() == SAVE_DATA_DIALOG_STATUS_NONE,
                    "concurrent terminate must start from the terminated state");
            Require(sceSaveDataDialogInitialize() == 0, "initialize before concurrent terminate");
            gate.Release(round);
            gate.WaitFinished(round);
            const int firstCode = firstCodes[round];
            const int secondCode = secondCodes[round];
            Require((firstCode == 0 && secondCode == SAVE_DATA_DIALOG_ERROR_NOT_INITIALIZED) ||
                    (firstCode == SAVE_DATA_DIALOG_ERROR_NOT_INITIALIZED && secondCode == 0),
                    "exactly one concurrent terminate may succeed");
            Require(sceSaveDataDialogGetStatus() == SAVE_DATA_DIALOG_STATUS_NONE,
                    "concurrent terminate must leave the module terminated");
        }
        first.join();
        second.join();
    }

    {
        constexpr int kRounds = 20000;
        RoundGate gate;
        std::vector<int> resultCodes(kRounds);
        std::vector<int> terminateCodes(kRounds);
        std::vector<SaveDataDialogResult> results(kRounds);
        std::vector<SaveDataDirName> directories(kRounds);
        for (int round = 0; round < kRounds; ++round) {
            results[round].dir_name = &directories[round];
            std::memset(directories[round].data, 'X', sizeof(directories[round].data));
        }
        std::thread reader([&] {
            for (int round = 0; round < kRounds; ++round) {
                gate.WaitRelease(round);
                resultCodes[round] = sceSaveDataDialogGetResult(&results[round]);
                gate.Finish();
            }
        });
        std::thread teardown([&] {
            for (int round = 0; round < kRounds; ++round) {
                gate.WaitRelease(round);
                terminateCodes[round] = sceSaveDataDialogTerminate();
                gate.Finish();
            }
        });
        for (int round = 0; round < kRounds; ++round) {
            Require(sceSaveDataDialogGetStatus() == SAVE_DATA_DIALOG_STATUS_NONE,
                    "result teardown race must start from the terminated state");
            Require(sceSaveDataDialogInitialize() == 0, "initialize before result teardown race");
            Require(sceSaveDataDialogOpen(&concurrentParam) == 0, "open before result teardown race");
            Require(sceSaveDataDialogClose(nullptr) == 0, "close before result teardown race");
            Require(sceSaveDataDialogGetStatus() == SAVE_DATA_DIALOG_STATUS_FINISHED,
                    "result teardown race must start from the finished state");
            gate.Release(round);
            gate.WaitFinished(round);
            Require(terminateCodes[round] == 0, "terminate must succeed from the finished state");
            Require(sceSaveDataDialogGetStatus() == SAVE_DATA_DIALOG_STATUS_NONE,
                    "terminate must leave the module terminated after a result read");
            if (resultCodes[round] == 0) {
                Require(results[round].mode == concurrentParam.mode &&
                        results[round].user_data == &concurrentContext &&
                        std::strcmp(directories[round].data, "SDU1") == 0,
                        "a successful result read must report the finished dialog, not the terminated one");
            } else {
                Require(resultCodes[round] == SAVE_DATA_DIALOG_ERROR_NOT_FINISHED,
                        "result read racing terminate must fail only as not finished");
            }
        }
        reader.join();
        teardown.join();
    }
}
