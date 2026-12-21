#include "prx/libSceSystemService/include/SystemService.hpp"
#include "prx/libSceSystemService/SystemService.hpp"
#include "prx/libSceSystemService/libSceSystemService.hpp"
#include "SceTypes.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string_view>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Check(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "SystemService bounds check failed at line %d\n", line);
    std::abort();
}

#define Require(cond) Check((cond), __LINE__)

template<typename TCall>
bool Faults(TCall call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::string_view(error.what()).find("faults on") != std::string_view::npos;
    }
    return false;
}

struct GuardSpan {
    void* base = nullptr;
    std::size_t mappedSize = 0;
    std::size_t pageSize = 0;
    char* page = nullptr;

    GuardSpan() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize ? info.dwPageSize : 4096;
        mappedSize = pageSize * 2;
        base = VirtualAlloc(nullptr, mappedSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(base != nullptr);
        DWORD oldProtect = 0;
        Require(VirtualProtect(static_cast<char*>(base) + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
#else
        const long sysPage = sysconf(_SC_PAGESIZE);
        pageSize = sysPage > 0 ? static_cast<std::size_t>(sysPage) : 4096;
        mappedSize = pageSize * 2;
        base = mmap(nullptr, mappedSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(base != MAP_FAILED);
        Require(mprotect(static_cast<char*>(base) + pageSize, pageSize, PROT_NONE) == 0);
#endif
        page = static_cast<char*>(base);
        std::memset(page, 0x5A, pageSize);
    }

    ~GuardSpan() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, mappedSize);
#endif
    }

    char* end() const { return page + pageSize; }
};

struct ReadOnlySpan {
    void* base = nullptr;
    std::size_t pageSize = 0;

    explicit ReadOnlySpan(std::uint8_t fill) {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize ? info.dwPageSize : 4096;
        base = VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(base != nullptr);
        std::memset(base, fill, pageSize);
        DWORD oldProtect = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
        const long sysPage = sysconf(_SC_PAGESIZE);
        pageSize = sysPage > 0 ? static_cast<std::size_t>(sysPage) : 4096;
        base = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(base != MAP_FAILED);
        std::memset(base, fill, pageSize);
        Require(mprotect(base, pageSize, PROT_READ) == 0);
#endif
    }

    ~ReadOnlySpan() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize);
#endif
    }

    char* ptr() const { return static_cast<char*>(base); }
};

}

int main() {
    GuardSpan span;
    ReadOnlySpan ro(0x04);

    Require(sceSystemServiceGetDisplaySafeAreaInfo(nullptr) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(sceSystemServiceGetDisplaySafeAreaInfo(reinterpret_cast<SystemServiceDisplaySafeAreaInfo*>(span.end() - 2)) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(sceSystemServiceGetDisplaySafeAreaInfo(reinterpret_cast<SystemServiceDisplaySafeAreaInfo*>(ro.ptr())) == SYSTEM_SERVICE_ERROR_PARAMETER);
    SystemServiceDisplaySafeAreaInfo safeArea{};
    Require(sceSystemServiceGetDisplaySafeAreaInfo(&safeArea) == SYSTEM_SERVICE_OK);
    Require(safeArea.ratio == 1.0f);

    Require(sceSystemServiceGetHdrToneMapLuminance(nullptr) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(sceSystemServiceGetHdrToneMapLuminance(reinterpret_cast<SystemServiceHdrToneMapLuminance*>(span.end() - 4)) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(sceSystemServiceGetHdrToneMapLuminance(reinterpret_cast<SystemServiceHdrToneMapLuminance*>(ro.ptr())) == SYSTEM_SERVICE_ERROR_PARAMETER);
    SystemServiceHdrToneMapLuminance hdr{};
    Require(sceSystemServiceGetHdrToneMapLuminance(&hdr) == SYSTEM_SERVICE_OK);

    Require(Faults([] { sceSystemServiceGetStatus(nullptr); }));
    Require(Faults([&] { sceSystemServiceGetStatus(reinterpret_cast<SystemServiceStatus*>(span.end() - 4)); }));
    Require(Faults([&] { sceSystemServiceGetStatus(reinterpret_cast<SystemServiceStatus*>(ro.ptr())); }));
    SystemServiceStatus status{};
    Require(sceSystemServiceGetStatus(&status) == SYSTEM_SERVICE_OK);

    Require(sceSystemServiceParamGetInt(103, nullptr) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(sceSystemServiceParamGetInt(103, reinterpret_cast<int*>(span.end() - 2)) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(sceSystemServiceParamGetInt(103, reinterpret_cast<int*>(ro.ptr())) == SYSTEM_SERVICE_ERROR_PARAMETER);
    int paramVal = -1;
    Require(sceSystemServiceParamGetInt(103, &paramVal) == SYSTEM_SERVICE_OK);
    Require(paramVal == 100);

    char sysName[SYSTEM_SERVICE_MAX_SYSTEM_NAME_LENGTH]{};
    Require(sceSystemServiceParamGetString(SYSTEM_SERVICE_PARAM_ID_SYSTEM_NAME, nullptr, SYSTEM_SERVICE_MAX_SYSTEM_NAME_LENGTH) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(sceSystemServiceParamGetString(SYSTEM_SERVICE_PARAM_ID_SYSTEM_NAME, sysName, 64) == SYSTEM_SERVICE_ERROR_PARAMETER);
    errno = 73;
    Require(sceSystemServiceParamGetString(SYSTEM_SERVICE_PARAM_ID_SYSTEM_NAME, span.end() - 16, SYSTEM_SERVICE_MAX_SYSTEM_NAME_LENGTH) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(errno == 73);
    errno = 73;
    Require(sceSystemServiceParamGetString(SYSTEM_SERVICE_PARAM_ID_SYSTEM_NAME, ro.ptr(), SYSTEM_SERVICE_MAX_SYSTEM_NAME_LENGTH) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(errno == 73);
    Require(sceSystemServiceParamGetString(SYSTEM_SERVICE_PARAM_ID_SYSTEM_NAME, sysName, sizeof(sysName)) == SYSTEM_SERVICE_OK);
    Require(std::strcmp(sysName, "PS5") == 0);

    static SystemServiceEvent validEvent{};
    validEvent.event_type = 0x20000001;
    std::uint32_t splitPsType = 0x20000001u;
    std::memcpy(span.end() - 8, &splitPsType, sizeof(splitPsType));
    SystemServicePSButtonEvent buttonOut{};
    errno = 73;
    Require(sceSystemServiceGetPSButtonEvent(reinterpret_cast<const SystemServiceEvent*>(span.end() - 8), &buttonOut) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(errno == 73);
    errno = 73;
    Require(sceSystemServiceGetPSButtonEvent(&validEvent, reinterpret_cast<SystemServicePSButtonEvent*>(span.end() - 8)) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(errno == 73);
    errno = 73;
    Require(sceSystemServiceGetPSButtonEvent(&validEvent, reinterpret_cast<SystemServicePSButtonEvent*>(ro.ptr())) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(errno == 73);
    Require(sceSystemServiceGetPSButtonEvent(&validEvent, &buttonOut) == SYSTEM_SERVICE_OK);
    Require(buttonOut.eventType == 0x20000001);

    Require(sceSystemServiceOpenChallengeActivity(reinterpret_cast<const SystemServiceChallengeActivityParam*>(span.end() - 4)) == SYSTEM_SERVICE_ERROR_PARAMETER);
    const std::uint64_t challengeSize = sizeof(SystemServiceChallengeActivityParam);
    std::memcpy(span.end() - 16, &challengeSize, sizeof(challengeSize));
    errno = 73;
    Require(sceSystemServiceOpenChallengeActivity(reinterpret_cast<const SystemServiceChallengeActivityParam*>(span.end() - 16)) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(errno == 73);
    SystemServiceChallengeActivityParam challengeValid{sizeof(challengeValid), "act", 0, 0, 0, 0};
    Require(sceSystemServiceOpenChallengeActivity(&challengeValid) == SYSTEM_SERVICE_OK);

    const std::uint64_t tourSize = sizeof(SystemServiceTournamentOccurrenceParam);
    std::memcpy(span.end() - 16, &tourSize, sizeof(tourSize));
    errno = 73;
    Require(sceSystemServiceOpenTournamentOccurrence(reinterpret_cast<const SystemServiceTournamentOccurrenceParam*>(span.end() - 16)) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(errno == 73);
    SystemServiceTournamentOccurrenceParam tourBadId{sizeof(tourBadId), span.end(), 0, 0, nullptr};
    errno = 73;
    Require(sceSystemServiceOpenTournamentOccurrence(&tourBadId) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(errno == 73);
    SystemServiceTournamentOccurrenceParam tourValid{sizeof(tourValid), "tour", 0, 0, nullptr};
    Require(sceSystemServiceOpenTournamentOccurrence(&tourValid) == SYSTEM_SERVICE_OK);

    std::memcpy(span.end() - 4, "app0", 4);
    Require(sceSystemServiceLoadExec(span.end() - 4, nullptr) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(sceLncUtilLoadExec(span.end() - 4, nullptr) == LNC_UTIL_ERROR_INVALID_ARGUMENT);

    std::memcpy(span.end() - 4, "http", 4);
    Require(sceSystemServiceLaunchWebBrowser(span.end() - 4) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(sceSystemServiceLaunchWebBrowser("ftp://x") == static_cast<int>(0x80a10008u));

    std::memcpy(span.end() - 4, "PPSA", 4);
    errno = 73;
    Require(sceSystemServiceGetAppId(span.end() - 4) == SYSTEM_SERVICE_INVALID_TITLE_APP_ID);
    Require(errno == 73);
    errno = 73;
    Require(sceLncUtilGetAppId(span.end() - 4) == SYSTEM_SERVICE_INVALID_TITLE_APP_ID);
    Require(errno == 73);
    bool launched = false;
    errno = 73;
    Require(sceLncUtilIsAppLaunched(span.end() - 4, &launched) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(errno == 73);

    std::int32_t appIdBuf[2]{};
    std::uint32_t appCount = 0;
    Require(sceLncUtilInitialize() == SYSTEM_SERVICE_OK);
    errno = 73;
    Require(sceLncUtilGetAppIdListOfBigApp(reinterpret_cast<std::int32_t*>(span.end() - 2), 1, &appCount) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(errno == 73);
    errno = 73;
    Require(sceLncUtilGetAppIdListOfBigApp(reinterpret_cast<std::int32_t*>(ro.ptr()), 1, &appCount) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(errno == 73);
    errno = 73;
    Require(sceSystemServiceGetAppIdListOfBigApp(appIdBuf, 1, reinterpret_cast<std::uint32_t*>(span.end() - 2)) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(errno == 73);
    errno = 73;
    Require(sceSystemServiceGetAppIdListOfBigApp(appIdBuf, 1, reinterpret_cast<std::uint32_t*>(ro.ptr())) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(errno == 73);
    Require(sceLncUtilGetAppIdListOfBigApp(appIdBuf, 4, &appCount) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    appCount = 99;
    Require(sceLncUtilGetAppIdListOfBigApp(appIdBuf, 0, &appCount) == SYSTEM_SERVICE_OK);
    Require(appCount == 0);
    appIdBuf[0] = 0;
    Require(sceSystemServiceGetAppIdListOfBigApp(appIdBuf, 1, &appCount) == SYSTEM_SERVICE_OK);
    Require(appCount == 1);
    Require(appIdBuf[0] == SYSTEM_SERVICE_RUNNING_APP_ID);

    Require(sceLncUtilGetAppLaunchedUser(SYSTEM_SERVICE_RUNNING_APP_ID, reinterpret_cast<std::int32_t*>(span.end() - 2)) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(sceLncUtilGetAppLaunchedUser(SYSTEM_SERVICE_RUNNING_APP_ID, reinterpret_cast<std::int32_t*>(ro.ptr())) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(sceSystemServiceGetAppLaunchedUser(SYSTEM_SERVICE_RUNNING_APP_ID, reinterpret_cast<std::int32_t*>(span.end() - 2)) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(sceSystemServiceGetAppLaunchedUser(SYSTEM_SERVICE_RUNNING_APP_ID, reinterpret_cast<std::int32_t*>(ro.ptr())) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(sceShellCoreUtilGetUserFocus(SYSTEM_SERVICE_RUNNING_APP_ID, reinterpret_cast<std::int32_t*>(span.end() - 2)) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(sceShellCoreUtilGetUserFocus(SYSTEM_SERVICE_RUNNING_APP_ID, reinterpret_cast<std::int32_t*>(ro.ptr())) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    std::int32_t initialUserId = 0;
    Require(sceLncUtilGetAppLaunchedUser(SYSTEM_SERVICE_RUNNING_APP_ID, &initialUserId) == SYSTEM_SERVICE_OK);
    std::int32_t sysUserId = 0;
    Require(sceSystemServiceGetAppLaunchedUser(SYSTEM_SERVICE_RUNNING_APP_ID, &sysUserId) == SYSTEM_SERVICE_OK);
    Require(sysUserId == initialUserId);
    std::int32_t focusUserId = 0;
    Require(sceShellCoreUtilGetUserFocus(SYSTEM_SERVICE_RUNNING_APP_ID, &focusUserId) == SYSTEM_SERVICE_OK);
    Require(focusUserId == initialUserId);

    Require(sceLncUtilIsAppSuspended(SYSTEM_SERVICE_RUNNING_APP_ID, reinterpret_cast<bool*>(span.end())) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(sceLncUtilIsAppSuspended(SYSTEM_SERVICE_RUNNING_APP_ID, reinterpret_cast<bool*>(ro.ptr())) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(sceSystemServiceIsAppSuspended(SYSTEM_SERVICE_RUNNING_APP_ID, reinterpret_cast<bool*>(span.end())) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(sceSystemServiceIsAppSuspended(SYSTEM_SERVICE_RUNNING_APP_ID, reinterpret_cast<bool*>(ro.ptr())) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    bool suspended = true;
    Require(sceLncUtilIsAppSuspended(SYSTEM_SERVICE_RUNNING_APP_ID, &suspended) == SYSTEM_SERVICE_OK);
    Require(!suspended);
    suspended = true;
    Require(sceSystemServiceIsAppSuspended(SYSTEM_SERVICE_RUNNING_APP_ID, &suspended) == SYSTEM_SERVICE_OK);
    Require(!suspended);

    Require(sceShellCoreUtilGetRemotePlayStatus(reinterpret_cast<bool*>(span.end())) == SHELL_CORE_UTIL_ERROR_INVALID_ARGUMENT);
    Require(sceShellCoreUtilGetRemotePlayStatus(reinterpret_cast<bool*>(ro.ptr())) == SHELL_CORE_UTIL_ERROR_INVALID_ARGUMENT);
    Require(sceSystemServiceGetRemoteplayStatus(reinterpret_cast<bool*>(span.end())) == SHELL_CORE_UTIL_ERROR_INVALID_ARGUMENT);
    Require(sceSystemServiceGetRemoteplayStatus(reinterpret_cast<bool*>(ro.ptr())) == SHELL_CORE_UTIL_ERROR_INVALID_ARGUMENT);
    Require(sceShellCoreUtilGetSharePlayStatus(reinterpret_cast<bool*>(span.end())) == SHELL_CORE_UTIL_ERROR_INVALID_ARGUMENT);
    Require(sceShellCoreUtilGetSharePlayStatus(reinterpret_cast<bool*>(ro.ptr())) == SHELL_CORE_UTIL_ERROR_INVALID_ARGUMENT);
    Require(sceShellCoreUtilGetGameLiveStreamingStatus(reinterpret_cast<bool*>(span.end())) == SHELL_CORE_UTIL_ERROR_INVALID_ARGUMENT);
    Require(sceShellCoreUtilGetGameLiveStreamingStatus(reinterpret_cast<bool*>(ro.ptr())) == SHELL_CORE_UTIL_ERROR_INVALID_ARGUMENT);
    Require(Faults([&] { sceShellCoreUtilGetSocialScreenStatus(reinterpret_cast<bool*>(span.end())); }));
    Require(Faults([&] { sceShellCoreUtilGetSocialScreenStatus(reinterpret_cast<bool*>(ro.ptr())); }));
    bool active = true;
    Require(sceShellCoreUtilGetRemotePlayStatus(&active) == SYSTEM_SERVICE_OK && !active);
    active = true;
    Require(sceSystemServiceGetRemoteplayStatus(&active) == SYSTEM_SERVICE_OK && !active);
    active = true;
    Require(sceShellCoreUtilGetSharePlayStatus(&active) == SYSTEM_SERVICE_OK && !active);
    active = true;
    Require(sceShellCoreUtilGetGameLiveStreamingStatus(&active) == SYSTEM_SERVICE_OK && !active);
    active = true;
    Require(sceShellCoreUtilGetSocialScreenStatus(&active) == SYSTEM_SERVICE_OK && !active);

    Require(sceLncUtilIsPs2Emu(reinterpret_cast<bool*>(span.end())) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(sceLncUtilIsPs2Emu(reinterpret_cast<bool*>(ro.ptr())) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    bool emulated = true;
    Require(sceLncUtilIsPs2Emu(&emulated) == SYSTEM_SERVICE_OK && !emulated);

    Require(sceSystemServiceIsEyeToEyeDistanceAdjusted(static_cast<std::uint32_t>(initialUserId), reinterpret_cast<std::uint8_t*>(span.end())) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(sceSystemServiceIsEyeToEyeDistanceAdjusted(static_cast<std::uint32_t>(initialUserId), reinterpret_cast<std::uint8_t*>(ro.ptr())) == SYSTEM_SERVICE_ERROR_PARAMETER);
    std::uint8_t adjusted = 1;
    Require(sceSystemServiceIsEyeToEyeDistanceAdjusted(static_cast<std::uint32_t>(initialUserId), &adjusted) == SYSTEM_SERVICE_OK && adjusted == 0);

    sceShellCoreUtilLaunchByUriParamInit(span.end() - 4);
    sceShellCoreUtilLaunchByUriParamInit(ro.ptr());
    ShellCoreLaunchByUriParam uriParam{0x1234u, 7};
    sceShellCoreUtilLaunchByUriParamInit(&uriParam);
    Require(uriParam.option == 0 && uriParam.userId == -1);

    std::puts("guest_system_service_bounds ok");
    return 0;
}
