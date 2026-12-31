#include "ProcessParametersFixture.hpp"
#include "prx/libSceSystemService/include/SystemService.hpp"
#include "SceTypes.hpp"
#include "prx/libSceSystemService/SystemService.hpp"
#include "prx/libSceUserService/UserService.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <initializer_list>
#include <limits>
#include <stdexcept>
#include <thread>
#include <vector>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <spawn.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#ifndef _WIN32
extern char** environ;
#endif

namespace {

constexpr int browserUnavailable = static_cast<int>(0x8002002Du);
constexpr int appMessagingNullPointer = static_cast<int>(0x80C50004u);
constexpr int appMessagingNoMessage = static_cast<int>(0x80C50005u);
constexpr std::size_t appMessageSize = 8216;
constexpr std::uint32_t LastSdkWithSplashHideSuspendConfirmation = 0x024FFFFFu;
constexpr std::uint32_t FirstSdkWithoutSplashHideSuspendConfirmation = 0x02500000u;

alignas(16) std::array<std::byte, 0x40> process{};

void SetSdkVersion(std::uint32_t version) {
    std::memcpy(process.data() + 0x10, &version, sizeof(version));
}

void Require(bool value) { if (!value) std::abort(); }

template<typename TCall>
bool Faults(TCall call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::string_view(error.what()).find("faults on") != std::string_view::npos;
    }
    return false;
}

template<typename TCall>
bool Throws(TCall call) {
    try {
        static_cast<void>(call());
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

class PageBeforeHole {
public:
    PageBeforeHole() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        memory = static_cast<char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(memory != nullptr);
        DWORD previous;
        Require(VirtualProtect(memory + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0);
#else
        const long nativePageSize = sysconf(_SC_PAGESIZE);
        Require(nativePageSize > 0);
        pageSize = static_cast<std::size_t>(nativePageSize);
        void* allocation = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(allocation != MAP_FAILED);
        memory = static_cast<char*>(allocation);
        Require(mprotect(memory + pageSize, pageSize, PROT_NONE) == 0);
#endif
    }

    PageBeforeHole(const PageBeforeHole&) = delete;
    PageBeforeHole& operator=(const PageBeforeHole&) = delete;

    ~PageBeforeHole() {
#ifdef _WIN32
        VirtualFree(memory, 0, MEM_RELEASE);
#else
        munmap(memory, pageSize * 2);
#endif
    }

    char* Tail(std::size_t length) const {
        Require(length <= pageSize);
        return memory + pageSize - length;
    }

private:
    char* memory = nullptr;
    std::size_t pageSize = 0;
};

bool LaunchAppThrows(const char* titleId, const char* const* arguments, const void* param) {
    try {
        static_cast<void>(sceSystemServiceLaunchApp(titleId, arguments, param));
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

}

namespace {

template<typename TList>
void TestBigAppList(TList list) {
    const int runningAppId = sceSystemServiceGetAppIdOfRunningBigApp();
    constexpr std::int32_t Sentinel = 0x5a5a5a5a;
    {
        std::int32_t appIds[4] = {Sentinel, Sentinel, Sentinel, Sentinel};
        std::uint32_t count = 0xdeadbeefu;
        Require(list(appIds, 1, &count) == SYSTEM_SERVICE_OK);
        Require(count == 1 && appIds[0] == runningAppId);
        for (std::size_t index = 1; index < 4; ++index) Require(appIds[index] == Sentinel);
    }
    {
        std::int32_t appIds[4] = {Sentinel, Sentinel, Sentinel, Sentinel};
        std::uint32_t count = 0xdeadbeefu;
        Require(list(appIds, 0, &count) == SYSTEM_SERVICE_OK && count == 0);
        for (std::size_t index = 0; index < 4; ++index) Require(appIds[index] == Sentinel);
    }
    for (const std::uint32_t capacity : {4u, 8u, 16u}) {
        std::int32_t appIds[16];
        for (std::int32_t& value : appIds) value = Sentinel;
        std::uint32_t count = 0xdeadbeefu;
        Require(list(appIds, capacity, &count) == LNC_UTIL_ERROR_INVALID_ARGUMENT && count == 0xdeadbeefu);
        for (const std::int32_t value : appIds) Require(value == Sentinel);
    }
    std::int32_t appIds[2] = {Sentinel, Sentinel};
    std::uint32_t count = 0xdeadbeefu;
    Require(list(nullptr, 2, &count) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(list(appIds, 2, nullptr) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(list(nullptr, 0, nullptr) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    errno = 71;
    Require(list(reinterpret_cast<std::int32_t*>(0x10), 2, &count) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(errno == 71);
    errno = 71;
    Require(list(appIds, 2, reinterpret_cast<std::uint32_t*>(0x10)) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(errno == 71);
    Require(appIds[0] == Sentinel && appIds[1] == Sentinel && count == 0xdeadbeefu);
}

template<typename TStatus, typename TList>
void TestLocalProcessStatusList(TList list) {
    std::array<TStatus, 17> statuses{};
    std::memset(statuses.data(), 0x5a, sizeof(statuses));
    for (const std::uint32_t capacity : {0u, 1u, 16u}) {
        std::uint32_t count = 0xdeadbeefu;
        Require(list(statuses.data(), capacity, &count) == SYSTEM_SERVICE_OK && count == 0);
    }
    for (const std::uint32_t capacity : {17u, 64u, 0xffffffffu}) {
        std::uint32_t count = 0xdeadbeefu;
        Require(list(statuses.data(), capacity, &count) == LNC_UTIL_ERROR_INVALID_ARGUMENT && count == 0xdeadbeefu);
    }
    std::uint32_t count = 0xdeadbeefu;
    Require(list(nullptr, 16, &count) == LNC_UTIL_ERROR_INVALID_ARGUMENT && count == 0xdeadbeefu);
    Require(list(nullptr, 0, &count) == LNC_UTIL_ERROR_INVALID_ARGUMENT && count == 0xdeadbeefu);
    Require(list(statuses.data(), 16, nullptr) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    errno = 71;
    Require(list(statuses.data(), 16, reinterpret_cast<std::uint32_t*>(0x10)) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(errno == 71);
    const auto* bytes = reinterpret_cast<const unsigned char*>(statuses.data());
    for (std::size_t index = 0; index < sizeof(statuses); ++index) Require(bytes[index] == 0x5a);
}

template<typename TValue, typename TQuery>
void TestRunningAppAnswer(TQuery query, TValue expected, TValue sentinel, int nullOutputResult) {
    const std::int32_t runningAppId = sceSystemServiceGetAppIdOfRunningBigApp();
    TValue value = sentinel;
    Require(query(runningAppId, &value) == SYSTEM_SERVICE_OK && value == expected);
    Require(query(runningAppId, nullptr) == nullOutputResult);
    for (const std::int32_t other : {runningAppId + 1, runningAppId - 1, -1, std::numeric_limits<std::int32_t>::min(), std::numeric_limits<std::int32_t>::max()}) {
        Require(query(other, nullptr) == nullOutputResult);
    }
}

void TestRunningAppUser() {
    constexpr std::int32_t Sentinel = 0x5a5a5a5a;
    TestRunningAppAnswer<std::int32_t>(sceLncUtilGetAppLaunchedUser, USER_SERVICE_INITIAL_USER_ID, Sentinel, LNC_UTIL_ERROR_INVALID_ARGUMENT);
    TestRunningAppAnswer<std::int32_t>(sceSystemServiceGetAppLaunchedUser, USER_SERVICE_INITIAL_USER_ID, Sentinel, LNC_UTIL_ERROR_INVALID_ARGUMENT);
    TestRunningAppAnswer<std::int32_t>(sceShellCoreUtilGetUserFocus, USER_SERVICE_INITIAL_USER_ID, Sentinel, SHELL_CORE_UTIL_ERROR_INVALID_ARGUMENT);
    const std::int32_t runningAppId = sceSystemServiceGetAppIdOfRunningBigApp();
    errno = 71;
    Require(sceLncUtilGetAppLaunchedUser(runningAppId, reinterpret_cast<std::int32_t*>(0x10)) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(sceSystemServiceGetAppLaunchedUser(runningAppId, reinterpret_cast<std::int32_t*>(0x10)) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(errno == 71);
}

void TestShellCoreUtilLeafCalls() {
    sceShellCoreUtilLaunchByUriParamInit(nullptr);
    errno = 71;
    sceShellCoreUtilLaunchByUriParamInit(reinterpret_cast<void*>(0x10));
    Require(errno == 71);
    Require(sceShellCoreUtilDebugGetNumberOfCffItems(nullptr) == static_cast<int>(0x80e30005u));
    errno = 71;
    Require(sceShellCoreUtilDebugGetNumberOfCffItems(reinterpret_cast<std::uint32_t*>(0x10)) == static_cast<int>(0x80e30005u));
    Require(errno == 71);
    for (const unsigned char fill : {static_cast<unsigned char>(0xaa), static_cast<unsigned char>(0x00), static_cast<unsigned char>(0xff)}) {
        unsigned char buffer[24];
        std::memset(buffer, fill, sizeof(buffer));
        sceShellCoreUtilLaunchByUriParamInit(buffer + 8);
        const unsigned char launched[8] = {0, 0, 0, 0, 0xff, 0xff, 0xff, 0xff};
        Require(std::memcmp(buffer + 8, launched, sizeof(launched)) == 0);
        for (std::size_t i = 0; i < sizeof(buffer); ++i) Require(i >= 8 && i < 16 ? true : buffer[i] == fill);

        std::memset(buffer, fill, sizeof(buffer));
        Require(sceShellCoreUtilDebugGetNumberOfCffItems(reinterpret_cast<std::uint32_t*>(buffer + 8)) == 0);
        std::uint32_t count = 0;
        std::memcpy(&count, buffer + 8, sizeof(count));
        Require(count == 50);
        for (std::size_t i = 0; i < sizeof(buffer); ++i) Require(i >= 8 && i < 12 ? true : buffer[i] == fill);
    }
}

constexpr const char* titleContextMode = "--title-context";
constexpr const char* titleContextTitleId = "PPSA97358";

unsigned long CurrentProcessId() {
#ifdef _WIN32
    return GetCurrentProcessId();
#else
    return static_cast<unsigned long>(getpid());
#endif
}

#ifdef _WIN32
std::wstring QuoteWindowsArgument(const std::wstring& argument) {
    std::wstring quoted = L"\"";
    std::size_t backslashes = 0;
    for (const wchar_t character : argument) {
        if (character == L'\\') {
            ++backslashes;
            continue;
        }
        if (character == L'"') quoted.append(backslashes * 2 + 1, L'\\');
        else quoted.append(backslashes, L'\\');
        backslashes = 0;
        quoted += character;
    }
    quoted.append(backslashes * 2, L'\\');
    quoted += L'"';
    return quoted;
}
#endif

int RunTitleContext(const char* program, const std::filesystem::path& directory) {
#ifdef _WIN32
    (void)program;
    wchar_t executable[MAX_PATH] = {};
    if (GetModuleFileNameW(nullptr, executable, MAX_PATH) == 0) return -1;
    std::wstring command = QuoteWindowsArgument(executable) + L' ' + QuoteWindowsArgument(L"--title-context") + L' ' + QuoteWindowsArgument(directory.wstring());
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION child{};
    if (CreateProcessW(executable, command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &child) == 0) return -1;
    DWORD code = static_cast<DWORD>(-1);
    if (WaitForSingleObject(child.hProcess, INFINITE) == WAIT_OBJECT_0) GetExitCodeProcess(child.hProcess, &code);
    else TerminateProcess(child.hProcess, code);
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    return static_cast<int>(code);
#else
    char* arguments[] = {const_cast<char*>(program), const_cast<char*>(titleContextMode), const_cast<char*>(directory.c_str()), nullptr};
    pid_t child = 0;
    if (posix_spawnp(&child, program, nullptr, nullptr, arguments, environ) != 0) return -1;
    int status = 0;
    if (waitpid(child, &status, 0) != child || !WIFEXITED(status)) return -1;
    return WEXITSTATUS(status);
#endif
}

int TitleContextChecks(const char* directory) {
    std::filesystem::current_path(directory);
    Require(sceLncUtilInitialize() == SYSTEM_SERVICE_OK);
    Require(sceLncUtilGetAppId(titleContextTitleId) == SYSTEM_SERVICE_RUNNING_APP_ID);
    bool launched = false;
    Require(sceLncUtilIsAppLaunched(titleContextTitleId, &launched) == SYSTEM_SERVICE_OK && launched);
    return 0;
}

void TestLncUtilInitialize(const char* program) {
    constexpr std::int32_t Sentinel = 0x5a5a5a5a;
    bool launched = true;
    std::int32_t appIds[2] = {Sentinel, Sentinel};
    std::uint32_t count = 0xdeadbeefu;
    Require(sceLncUtilGetAppId("PPSA00001") == LNC_UTIL_ERROR_NOT_INITIALIZED);
    Require(sceLncUtilGetAppId(nullptr) == SYSTEM_SERVICE_INVALID_TITLE_APP_ID);
    Require(sceLncUtilGetAppId("PPSA0000") == SYSTEM_SERVICE_INVALID_TITLE_APP_ID);
    Require(sceLncUtilIsAppLaunched("PPSA00001", &launched) == LNC_UTIL_ERROR_NOT_INITIALIZED && launched);
    Require(sceLncUtilIsAppLaunched(nullptr, &launched) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(sceLncUtilIsAppLaunched("PPSA00001", nullptr) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(sceLncUtilGetAppIdListOfBigApp(appIds, 1, &count) == LNC_UTIL_ERROR_NOT_INITIALIZED);
    Require(sceSystemServiceGetAppIdListOfBigApp(appIds, 1, &count) == LNC_UTIL_ERROR_NOT_INITIALIZED);
    Require(appIds[0] == Sentinel && appIds[1] == Sentinel && count == 0xdeadbeefu);
    Require(sceLncUtilGetAppIdListOfBigApp(nullptr, 1, &count) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(sceSystemServiceGetAppIdListOfBigApp(appIds, 4, &count) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(appIds[0] == Sentinel && appIds[1] == Sentinel && count == 0xdeadbeefu);
    LncLocalProcessStatus statuses[1]{};
    Require(sceLncUtilGetLocalProcessStatusList(statuses, 1, &count) == LNC_UTIL_ERROR_NOT_INITIALIZED);
    Require(sceSystemServiceGetLocalProcessStatusList(reinterpret_cast<SystemServiceLocalProcessStatus*>(statuses), 1, &count) == LNC_UTIL_ERROR_NOT_INITIALIZED);
    Require(sceLncUtilGetLocalProcessStatusList(statuses, 17, &count) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(count == 0xdeadbeefu);
    Require(sceLncUtilInitialize() == SYSTEM_SERVICE_OK);
    Require(sceLncUtilInitialize() == SYSTEM_SERVICE_OK);
    Require(sceLncUtilInitialize() == SYSTEM_SERVICE_OK);
    Require(sceLncUtilGetAppIdListOfBigApp(appIds, 1, &count) == SYSTEM_SERVICE_OK);
    Require(count == 1 && appIds[0] == sceSystemServiceGetAppIdOfRunningBigApp());
    appIds[0] = Sentinel;
    count = 0xdeadbeefu;
    Require(sceSystemServiceGetAppIdListOfBigApp(appIds, 1, &count) == SYSTEM_SERVICE_OK);
    Require(count == 1 && appIds[0] == sceSystemServiceGetAppIdOfRunningBigApp());
    const auto root = std::filesystem::temp_directory_path() / ("guest system service title " + std::to_string(CurrentProcessId()));
    std::filesystem::remove_all(root);
    Require(std::filesystem::create_directories(root / "app0" / "sce_sys"));
    {
        std::ofstream param(root / "app0" / "sce_sys" / "param.json", std::ios::binary);
        param << "{\n  \"contentId\": \"IV0000-PPSA97358_00-XPSEMU0000000000\",\n  \"localizedParameters\": {\"defaultLanguage\": \"en-US\", \"en-US\": {\"titleName\": \"XPSemu\"}},\n  \"titleId\": \"" << titleContextTitleId << "\"\n}\n";
        Require(static_cast<bool>(param));
    }
    Require(RunTitleContext(program, root) == 0);
    std::filesystem::remove_all(root);
}
void TestAppMessagingTryReceiveMsg() {
    Require(sceAppMessagingTryReceiveMsg(nullptr) == appMessagingNullPointer);
    alignas(8) unsigned char message[appMessageSize];
    std::memset(message, 0x5a, sizeof(message));
    Require(sceAppMessagingTryReceiveMsg(reinterpret_cast<AppMessagingMessage*>(message)) == appMessagingNoMessage);
    Require(sceAppMessagingTryReceiveMsg(reinterpret_cast<AppMessagingMessage*>(message)) == appMessagingNoMessage);
    for (unsigned char byte : message) Require(byte == 0x5a);
}

void TestRunningAppState() {
    TestRunningAppAnswer<bool>(sceLncUtilIsAppSuspended, false, true, LNC_UTIL_ERROR_INVALID_ARGUMENT);
    TestRunningAppAnswer<bool>(sceSystemServiceIsAppSuspended, false, true, LNC_UTIL_ERROR_INVALID_ARGUMENT);
    TestRunningAppAnswer<bool>(sceLncUtilIsSpeculativeLaunch, false, true, LNC_UTIL_ERROR_INVALID_ARGUMENT);
    const std::int32_t runningAppId = sceSystemServiceGetAppIdOfRunningBigApp();
    errno = 71;
    Require(sceLncUtilIsAppSuspended(runningAppId, reinterpret_cast<bool*>(0x10)) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(sceSystemServiceIsAppSuspended(runningAppId, reinterpret_cast<bool*>(0x10)) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(errno == 71);
    errno = 71;
    Require(sceLncUtilIsSpeculativeLaunch(sceSystemServiceGetAppIdOfRunningBigApp(), reinterpret_cast<bool*>(0x10)) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(errno == 71);
}

template <typename Error>
bool LncLaunchAppThrows(const char* titleId, const char* const* arguments, const LncLaunchParam* param) {
    try {
        static_cast<void>(sceLncUtilLaunchApp(titleId, arguments, param));
    } catch (const Error&) {
        return true;
    } catch (const std::exception&) {
        return false;
    }
    return false;
}

void TestLncUtilLaunchApp() {
    LncLaunchParam param{};
    param.size = sizeof(param);
    Require(sceLncUtilLaunchApp(nullptr, nullptr, &param) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(sceLncUtilLaunchApp("PPSA0000", nullptr, &param) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(sceLncUtilLaunchApp("PPSA000000", nullptr, &param) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(sceLncUtilLaunchApp("PPSA0000000000000000", nullptr, &param) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(sceLncUtilLaunchApp("", nullptr, &param) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    Require(sceLncUtilLaunchApp("PPSA00000", nullptr, nullptr) == LNC_UTIL_ERROR_INVALID_ARGUMENT);
    errno = 71;
    Require(LncLaunchAppThrows<std::logic_error>(reinterpret_cast<const char*>(0x10), nullptr, &param));
    Require(errno == 71);
    Require(LncLaunchAppThrows<std::runtime_error>("PPSA00000", nullptr, &param));
    const char* arguments[] = {"--backup", nullptr};
    Require(LncLaunchAppThrows<std::runtime_error>("PPSA00001", arguments, &param));
}

void TestRunningBigApp() {
    Require(sceLncUtilGetAppIdOfRunningBigApp() == sceSystemServiceGetAppIdOfRunningBigApp());
    TestBigAppList(sceLncUtilGetAppIdListOfBigApp);
    TestBigAppList(sceSystemServiceGetAppIdListOfBigApp);
    TestLocalProcessStatusList<LncLocalProcessStatus>(sceLncUtilGetLocalProcessStatusList);
    TestLocalProcessStatusList<LncLocalProcessStatus>([](LncLocalProcessStatus* statuses, std::uint32_t capacity, std::uint32_t* count) {
        return sceSystemServiceGetLocalProcessStatusList(reinterpret_cast<SystemServiceLocalProcessStatus*>(statuses), capacity, count);
    });
}

void TestRemoteSharePlayCpuBudget() {
    Require(Throws(sceShellCoreUtilAcquireRemotePlayCpuBudget));
    Require(Throws(sceShellCoreUtilReleaseRemotePlayCpuBudget));
    for (int call = 0; call < 2; ++call) {
        const int remote = sceShellCoreUtilIsRemotePlayCpuBudgetAcquired();
        Require(remote == static_cast<int>(0x80020000u) && (remote & 0xff) == 0);
    }
    Require(Throws(sceShellCoreUtilAcquireSharePlayCpuBudget));
    Require(Throws(sceShellCoreUtilReleaseSharePlayCpuBudget));
    for (int call = 0; call < 2; ++call) {
        const int share = sceShellCoreUtilIsSharePlayCpuBudgetAcquired();
        Require(share == static_cast<int>(0x80020000u) && (share & 0xff) == 0);
    }
}

void TestBgmCpuBudget() {
    Require(!sceShellCoreUtilIsBgmCpuBudgetAcquired());
    Require(!sceShellCoreUtilIsBgmCpuBudgetAvailable());
    Require(!sceSystemServiceIsBgmCpuBudgetAvailable());
}

void TestPlayerDialogParam() {
    alignas(8) unsigned char buffer[0x100];
    std::memset(buffer, 0xab, sizeof(buffer));
    sceSystemServiceInitializePlayerDialogParam(reinterpret_cast<SystemServicePlayerDialogParam*>(buffer));
    unsigned char expected[0x40] = {0x40};
    std::memset(expected + 0xc, 0xff, 4);
    Require(std::memcmp(buffer, expected, sizeof(expected)) == 0);
    for (std::size_t i = sizeof(expected); i < sizeof(buffer); ++i) Require(buffer[i] == 0xab);
    bool faulted = false;
    try {
        sceSystemServiceInitializePlayerDialogParam(nullptr);
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        faulted = std::strncmp(message, "sceSystemServiceInitializePlayerDialogParam", 43) == 0
            && std::strstr(message, "faults on") != nullptr;
    }
    Require(faulted);
    errno = 71;
    bool threw = false;
    try {
        sceSystemServiceInitializePlayerDialogParam(reinterpret_cast<SystemServicePlayerDialogParam*>(0x10));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw && errno == 71);
    Require(sceSystemServiceLaunchPlayerDialog(nullptr) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(sceSystemServiceLaunchPlayerDialog(buffer) == SYSTEM_SERVICE_OK);
}

void TestSuspendConfirmationDialog() {
    const int runningAppId = sceSystemServiceGetAppIdOfRunningBigApp();
    Require(sceShellCoreUtilGetSuspendConfirmationDialogFlag(runningAppId));
    Require(sceSystemServiceDisableSuspendConfirmationDialog() == SYSTEM_SERVICE_OK);
    Require(!sceShellCoreUtilGetSuspendConfirmationDialogFlag(runningAppId));
    Require(sceSystemServiceDisableSuspendConfirmationDialog() == SYSTEM_SERVICE_OK);
    Require(!sceShellCoreUtilGetSuspendConfirmationDialogFlag(runningAppId));
    Require(sceSystemServiceEnableSuspendConfirmationDialog() == SYSTEM_SERVICE_OK);
    Require(sceShellCoreUtilGetSuspendConfirmationDialogFlag(runningAppId));
    std::vector<std::thread> threads;
    for (unsigned index = 0; index < 4; ++index) {
        threads.emplace_back([index] {
            for (unsigned round = 0; round < 1000; ++round) {
                const int result = ((index + round) & 1u) ? sceSystemServiceEnableSuspendConfirmationDialog() : sceSystemServiceDisableSuspendConfirmationDialog();
                Require(result == SYSTEM_SERVICE_OK);
            }
        });
    }
    for (std::thread& thread : threads) thread.join();
    Require(sceSystemServiceEnableSuspendConfirmationDialog() == SYSTEM_SERVICE_OK);
    Require(sceShellCoreUtilGetSuspendConfirmationDialogFlag(runningAppId));
}

void TestHideSplashScreen() {
    const int runningAppId = sceSystemServiceGetAppIdOfRunningBigApp();
    SetSdkVersion(LastSdkWithSplashHideSuspendConfirmation);
    Require(sceSystemServiceDisableSuspendConfirmationDialog() == SYSTEM_SERVICE_OK);
    Require(sceSystemServiceHideSplashScreen() == SYSTEM_SERVICE_OK);
    Require(sceShellCoreUtilGetSuspendConfirmationDialogFlag(runningAppId));
    Require(sceSystemServiceHideSplashScreen() == SYSTEM_SERVICE_OK);
    Require(sceShellCoreUtilGetSuspendConfirmationDialogFlag(runningAppId));
    SetSdkVersion(FirstSdkWithoutSplashHideSuspendConfirmation);
    Require(sceSystemServiceDisableSuspendConfirmationDialog() == SYSTEM_SERVICE_OK);
    Require(sceSystemServiceHideSplashScreen() == SYSTEM_SERVICE_OK);
    Require(!sceShellCoreUtilGetSuspendConfirmationDialogFlag(runningAppId));
    Require(sceSystemServiceEnableSuspendConfirmationDialog() == SYSTEM_SERVICE_OK);
    Require(sceSystemServiceHideSplashScreen() == SYSTEM_SERVICE_OK);
    Require(sceShellCoreUtilGetSuspendConfirmationDialogFlag(runningAppId));
}

void TestGpuLoadEmulationMode() {
    const int runningAppId = sceSystemServiceGetAppIdOfRunningBigApp();
    Require(sceSystemServiceGetGpuLoadEmulationMode() == 1);
    Require(sceShellCoreUtilGetGpuLoadEmulationMode() == 1);
    Require(sceSystemServiceSetGpuLoadEmulationMode(0) == SYSTEM_SERVICE_OK);
    Require(sceSystemServiceGetGpuLoadEmulationMode() == 0);
    Require(sceShellCoreUtilGetGpuLoadEmulationMode() == 0);
    Require(sceShellCoreUtilGetGpuLoadEmulationModeByAppId(runningAppId) == 0);
    Require(sceShellCoreUtilSetGpuLoadEmulationMode(1) == SYSTEM_SERVICE_OK);
    Require(sceSystemServiceGetGpuLoadEmulationMode() == 1);
    Require(sceShellCoreUtilSetGpuLoadEmulationModeByAppId(runningAppId, 0) == SYSTEM_SERVICE_OK);
    Require(sceSystemServiceGetGpuLoadEmulationMode() == 0);
    Require(sceShellCoreUtilGetGpuLoadEmulationModeByAppId(runningAppId) == 0);
    Require(sceSystemServiceGetGpuLoadEmulationMode() == 0);
    std::vector<std::thread> threads;
    for (unsigned index = 0; index < 4; ++index) {
        threads.emplace_back([index] {
            for (unsigned round = 0; round < 1000; ++round) {
                Require(sceSystemServiceSetGpuLoadEmulationMode((index + round) & 1u) == SYSTEM_SERVICE_OK);
                const int mode = sceSystemServiceGetGpuLoadEmulationMode();
                Require(mode == 0 || mode == 1);
            }
        });
    }
    for (std::thread& thread : threads) thread.join();
    Require(sceSystemServiceSetGpuLoadEmulationMode(1) == SYSTEM_SERVICE_OK);
}

void TestOpenChallengeActivity() {
    Require(sceSystemServiceOpenChallengeActivity(nullptr) == SYSTEM_SERVICE_ERROR_PARAMETER);
    SystemServiceChallengeActivityParam param{sizeof(param), "activity", USER_SERVICE_INITIAL_USER_ID, 0, 0, 0};
    Require(sceSystemServiceOpenChallengeActivity(&param) == SYSTEM_SERVICE_OK);
    param.screen = 1;
    param.cohort = -3;
    Require(sceSystemServiceOpenChallengeActivity(&param) == SYSTEM_SERVICE_OK);
    param.screen = 2;
    Require(sceSystemServiceOpenChallengeActivity(&param) == SYSTEM_SERVICE_ERROR_PARAMETER);
    param.screen = 0xffffffffu;
    Require(sceSystemServiceOpenChallengeActivity(&param) == SYSTEM_SERVICE_ERROR_PARAMETER);
    param.screen = 0;
    param.activityId = "";
    Require(sceSystemServiceOpenChallengeActivity(&param) == SYSTEM_SERVICE_OK);
    param.activityId = nullptr;
    Require(sceSystemServiceOpenChallengeActivity(&param) == SYSTEM_SERVICE_ERROR_PARAMETER);
    param.activityId = "activity";
    for (const std::uint64_t size : {std::uint64_t{0}, std::uint64_t{0x18}, std::uint64_t{0x21}, ~std::uint64_t{0}}) {
        param.size = size;
        Require(sceSystemServiceOpenChallengeActivity(&param) == SYSTEM_SERVICE_ERROR_PARAMETER);
    }
    PageBeforeHole page;
    char* sizeOnly = page.Tail(sizeof(std::uint64_t));
    const std::uint64_t wrongSize = 0x18;
    std::memcpy(sizeOnly, &wrongSize, sizeof(wrongSize));
    Require(sceSystemServiceOpenChallengeActivity(reinterpret_cast<const SystemServiceChallengeActivityParam*>(sizeOnly)) == SYSTEM_SERVICE_ERROR_PARAMETER);
    const std::uint64_t rightSize = sizeof(SystemServiceChallengeActivityParam);
    std::memcpy(sizeOnly, &rightSize, sizeof(rightSize));
    errno = 71;
    Require(sceSystemServiceOpenChallengeActivity(reinterpret_cast<const SystemServiceChallengeActivityParam*>(sizeOnly)) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(errno == 71);
}

void TestOpenTournamentOccurrence() {
    Require(sceSystemServiceOpenTournamentOccurrence(nullptr) == SYSTEM_SERVICE_ERROR_PARAMETER);
    SystemServiceTournamentOccurrenceParam param{sizeof(param), "tournament", USER_SERVICE_INITIAL_USER_ID, 0, "occurrence"};
    Require(sceSystemServiceOpenTournamentOccurrence(&param) == SYSTEM_SERVICE_OK);
    param.occurrenceId = nullptr;
    Require(sceSystemServiceOpenTournamentOccurrence(&param) == SYSTEM_SERVICE_OK);
    param.occurrenceId = "occurrence";
    param.tournamentId = "";
    Require(sceSystemServiceOpenTournamentOccurrence(&param) == SYSTEM_SERVICE_ERROR_PARAMETER);
    param.tournamentId = nullptr;
    Require(sceSystemServiceOpenTournamentOccurrence(&param) == SYSTEM_SERVICE_ERROR_PARAMETER);
    param.tournamentId = "tournament";
    for (const std::uint64_t size : {std::uint64_t{0}, std::uint64_t{0x18}, std::uint64_t{0x21}, ~std::uint64_t{0}}) {
        param.size = size;
        Require(sceSystemServiceOpenTournamentOccurrence(&param) == SYSTEM_SERVICE_ERROR_PARAMETER);
    }
    param.size = sizeof(param);
    PageBeforeHole page;
    param.tournamentId = page.Tail(0);
    errno = 71;
    Require(sceSystemServiceOpenTournamentOccurrence(&param) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(errno == 71);
    char* last = page.Tail(1);
    *last = 'T';
    param.tournamentId = last;
    Require(sceSystemServiceOpenTournamentOccurrence(&param) == SYSTEM_SERVICE_OK);
}

}

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "abnormal-termination-without-info") == 0) {
        static_cast<void>(sceSystemServiceReportAbnormalTermination(nullptr));
        std::puts("sceSystemServiceReportAbnormalTermination returned");
        return 0;
    }
    if (argc == 3 && std::string_view(argv[1]) == titleContextMode) return TitleContextChecks(argv[2]);
    const std::uint64_t processSize = process.size();
    const std::uint32_t processMagic = 0x4942524f;
    std::memcpy(process.data(), &processSize, sizeof(processSize));
    std::memcpy(process.data() + 8, &processMagic, sizeof(processMagic));
    SetSdkVersion(FirstSdkWithoutSplashHideSuspendConfirmation);
    Require(ProcessParametersFixture::Install(process.data(), process.size()));
    TestShellCoreUtilLeafCalls();
    TestLncUtilInitialize(argv[0]);
    TestAppMessagingTryReceiveMsg();
    Require(sceSystemServicePowerTick() == SYSTEM_SERVICE_OK);
    Require(sceSystemServicePowerTick() == SYSTEM_SERVICE_OK);
    int info = 0;
    Require(sceSystemServiceReportAbnormalTermination(&info) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(sceSystemServiceReportAbnormalTermination(reinterpret_cast<const void*>(0x10)) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(sceSystemServiceDisableMusicPlayer() == SYSTEM_SERVICE_OK);
    Require(sceSystemServiceDisableMusicPlayer() == SYSTEM_SERVICE_OK);
    Require(sceSystemServiceReenableMusicPlayer() == SYSTEM_SERVICE_OK);
    Require(sceSystemServiceIsBgmPlaying() == 0 && sceShellCoreUtilIsBgmPlaying() == 0);
    Require(sceSystemServiceReenableMusicPlayer() == SYSTEM_SERVICE_OK);
    Require(sceSystemServiceDisableMediaPlay() == SYSTEM_SERVICE_OK);
    Require(sceSystemServiceDisableMediaPlay() == SYSTEM_SERVICE_OK);
    Require(sceSystemServiceReenableMediaPlay() == SYSTEM_SERVICE_OK);
    Require(sceSystemServiceReenableMediaPlay() == SYSTEM_SERVICE_OK);
    Require(sceSystemServiceShowControllerSettings() == SYSTEM_SERVICE_OK);
    Require(sceSystemServiceShowDisplaySafeAreaSettings() == SYSTEM_SERVICE_OK);
    TestOpenChallengeActivity();
    TestOpenTournamentOccurrence();
    Require(sceSystemServiceLaunchWebBrowser("http:") == browserUnavailable);
    Require(sceSystemServiceLaunchWebBrowser("https:") == browserUnavailable);
    Require(sceSystemServiceLaunchWebBrowser("psno:") == browserUnavailable);
    Require(sceSystemServiceLaunchWebBrowser("") == static_cast<int>(0x80a10008));
    Require(sceSystemServiceLaunchWebBrowser("HTTP:") == static_cast<int>(0x80a10008));
    Require(sceSystemServiceLaunchWebBrowser(nullptr) == static_cast<int>(0x80a10003));
    std::string browserUri = "http:" + std::string(6010, 'a');
    Require(sceSystemServiceLaunchWebBrowser(browserUri.c_str()) == browserUnavailable);
    browserUri += 'a';
    Require(sceSystemServiceLaunchWebBrowser(browserUri.c_str()) == static_cast<int>(0x80a10007));
    TestLncUtilLaunchApp();
    constexpr int gameProcess = static_cast<int>(0x8094000fu);
    Require(sceSystemServiceLaunchApp("PPSA99109", nullptr, nullptr) == gameProcess);
    Require(LaunchAppThrows(nullptr, nullptr, nullptr));
    for (const char* malformed : {"", "PPSA9910", "PPSA991090"}) Require(LaunchAppThrows(malformed, nullptr, nullptr));
    const char* launchArguments[] = {"--backup", nullptr};
    unsigned char launchParam[0x20];
    std::memset(launchParam, 0x5a, sizeof(launchParam));
    errno = 71;
    Require(sceSystemServiceLaunchApp("PPSA99110", launchArguments, launchParam) == gameProcess);
    Require(errno == 71);
    for (unsigned char byte : launchParam) Require(byte == 0x5a);
    Require(std::strcmp(launchArguments[0], "--backup") == 0 && launchArguments[1] == nullptr);
    const char* childArguments[] = {"/app0/child.bin", nullptr};
    unsigned char processParam[0x90];
    std::memset(processParam, 0x5a, sizeof(processParam));
    Require(Throws([&] { return sceSystemServiceAddLocalProcessForPsmKit("/app0/child.bin", childArguments, processParam); }));
    for (unsigned char byte : processParam) Require(byte == 0x5a);
    Require(Throws([] { return sceSystemServiceAddLocalProcessForPsmKit(nullptr, nullptr, nullptr); }));
    Require(Throws([] { return sceSystemServiceKillLocalProcessForPsmKit(1); }));
    Require(sceSystemServiceGetHdrToneMapLuminance(nullptr) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(Faults([] { sceSystemServiceGetHdrToneMapLuminance(reinterpret_cast<SystemServiceHdrToneMapLuminance*>(0x10)); }));
    SystemServiceHdrToneMapLuminance luminance{-1.0f, -1.0f, -1.0f};
    Require(sceSystemServiceGetHdrToneMapLuminance(&luminance) == SYSTEM_SERVICE_OK);
    Require(luminance.max_full_frame_tone_map_luminance == 100.0f);
    Require(luminance.max_tone_map_luminance == 100.0f);
    Require(luminance.min_tone_map_luminance == 0.0f);

    char name[SYSTEM_SERVICE_MAX_SYSTEM_NAME_LENGTH * 2];
    const auto untouched = [&name] {
        for (const char byte : name) {
            if (byte != 'x') return false;
        }
        return true;
    };
    std::memset(name, 'x', sizeof(name));
    Require(sceSystemServiceParamGetString(SYSTEM_SERVICE_PARAM_ID_SYSTEM_NAME, nullptr, SYSTEM_SERVICE_MAX_SYSTEM_NAME_LENGTH) == SYSTEM_SERVICE_ERROR_PARAMETER);
    errno = 71;
    Require(sceSystemServiceParamGetString(SYSTEM_SERVICE_PARAM_ID_SYSTEM_NAME, reinterpret_cast<char*>(0x10), SYSTEM_SERVICE_MAX_SYSTEM_NAME_LENGTH) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(errno == 71);
    for (std::size_t size = 0; size < SYSTEM_SERVICE_MAX_SYSTEM_NAME_LENGTH; ++size) {
        Require(sceSystemServiceParamGetString(SYSTEM_SERVICE_PARAM_ID_SYSTEM_NAME, name, size) == SYSTEM_SERVICE_ERROR_PARAMETER);
    }
    for (const int paramId : {-1, 0, 1, 5, 7, 40, 100, 1000, 0x7fffffff}) {
        Require(sceSystemServiceParamGetString(paramId, name, sizeof(name)) == SYSTEM_SERVICE_ERROR_PARAMETER);
    }
    Require(sceSystemServiceParamGetString(SYSTEM_SERVICE_PARAM_ID_LANG, name, sizeof(name)) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(untouched());
    Require(sceSystemServiceParamGetString(SYSTEM_SERVICE_PARAM_ID_SYSTEM_NAME, name, SYSTEM_SERVICE_MAX_SYSTEM_NAME_LENGTH + 3) == SYSTEM_SERVICE_OK);
    Require(std::strcmp(name, "PS5") == 0);
    for (std::size_t index = 4; index < SYSTEM_SERVICE_MAX_SYSTEM_NAME_LENGTH + 3; ++index) Require(name[index] == '\0');
    for (std::size_t index = SYSTEM_SERVICE_MAX_SYSTEM_NAME_LENGTH + 3; index < sizeof(name); ++index) Require(name[index] == 'x');
    char large[608];
    std::memset(large, 'x', sizeof(large));
    Require(sceSystemServiceParamGetString(SYSTEM_SERVICE_PARAM_ID_SYSTEM_NAME, large, 600) == SYSTEM_SERVICE_OK);
    Require(std::strcmp(large, "PS5") == 0);
    for (std::size_t index = 4; index < 600; ++index) Require(large[index] == '\0');
    for (std::size_t index = 600; index < sizeof(large); ++index) Require(large[index] == 'x');
    const PageBeforeHole page;
    char* const tail = page.Tail(300);
    std::memset(tail, 'x', 300);
    errno = 71;
    Require(sceSystemServiceParamGetString(SYSTEM_SERVICE_PARAM_ID_SYSTEM_NAME, tail, 600) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(errno == 71);

    Require(Faults([] { sceSystemServiceGetStatus(nullptr); }));
    Require(Faults([] { sceSystemServiceGetStatus(reinterpret_cast<SystemServiceStatus*>(0x10)); }));
    SystemServiceStatus status;
    std::memset(&status, 0x5a, sizeof(status));
    Require(sceSystemServiceGetStatus(&status) == SYSTEM_SERVICE_OK);
    Require(status.event_num == 0 && !status.is_system_ui_overlaid && !status.is_in_background_execution && !status.is_vr_play_area_overlaid);
    for (unsigned char byte : status.reserved) Require(byte == 0);
    Require(sceSystemServiceGetDisplaySafeAreaInfo(nullptr) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(Faults([] { sceSystemServiceGetDisplaySafeAreaInfo(reinterpret_cast<SystemServiceDisplaySafeAreaInfo*>(0x10)); }));
    SystemServiceDisplaySafeAreaInfo safeArea;
    std::memset(&safeArea, 0x5a, sizeof(safeArea));
    Require(sceSystemServiceGetDisplaySafeAreaInfo(&safeArea) == SYSTEM_SERVICE_OK);
    Require(safeArea.ratio == 1.0f);
    for (unsigned char byte : safeArea.reserved) Require(byte == 0x5a);
    Require(sceSystemServiceGetNoticeScreenSkipFlag(nullptr) == SYSTEM_SERVICE_ERROR_PARAMETER);
    errno = 71;
    Require(sceSystemServiceGetNoticeScreenSkipFlag(reinterpret_cast<bool*>(0x10)) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(errno == 71);
    bool skip = true;
    Require(sceSystemServiceGetNoticeScreenSkipFlag(&skip) == SYSTEM_SERVICE_OK && !skip);
    Require(sceSystemServiceSetNoticeScreenSkipFlag() == SYSTEM_SERVICE_OK);
    Require(sceSystemServiceDisableNoticeScreenSkipFlagAutoSet() == SYSTEM_SERVICE_OK);
    Require(sceSystemServiceHideSplashScreen() == SYSTEM_SERVICE_OK);
    Require(sceSystemServiceReceiveEvent(nullptr) == SYSTEM_SERVICE_ERROR_NO_EVENT);
    SystemServiceEvent event;
    event.event_type = 7;
    Require(sceSystemServiceReceiveEvent(&event) == SYSTEM_SERVICE_ERROR_NO_EVENT && event.event_type == 7);
    TestRunningBigApp();
    TestRunningAppUser();
    TestRunningAppState();
    TestRemoteSharePlayCpuBudget();
    TestBgmCpuBudget();
    TestPlayerDialogParam();
    TestGpuLoadEmulationMode();
    TestSuspendConfirmationDialog();
    TestHideSplashScreen();
}
