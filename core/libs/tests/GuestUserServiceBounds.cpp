#include "SceTypes.hpp"
#include "prx/libSceUserService/UserService.hpp"
#include <cerrno>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <limits>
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

void Require(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "GuestUserServiceBounds failed: %s\n", what);
    std::abort();
}

template <typename Fn>
int RequireErrno(int expectedErrno, Fn&& fn, const char* what) {
    errno = expectedErrno;
    try {
        const int rc = fn();
        Require(errno == expectedErrno, what);
        return rc;
    } catch (...) {
        Require(errno == expectedErrno, what);
        throw;
    }
}

template <typename Fn>
void RequireThrows(Fn&& fn, const char* what) {
    bool threw = false;
    try {
        fn();
    } catch (const std::exception&) {
        threw = true;
    }
    Require(threw, what);
}

template<typename TCall>
bool Faults(TCall call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::string_view(error.what()).find("faults on") != std::string_view::npos;
    }
    return false;
}

class GuardedPage {
public:
    std::size_t size = 0;
    unsigned char* data = nullptr;

    GuardedPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        data = static_cast<unsigned char*>(VirtualAlloc(nullptr, size * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(data != nullptr, "VirtualAlloc failed");
        DWORD prev = 0;
        Require(VirtualProtect(data + size, size, PAGE_NOACCESS, &prev) != 0, "VirtualProtect NOACCESS failed");
#else
        const long pageSize = sysconf(_SC_PAGESIZE);
        Require(pageSize > 0, "sysconf(_SC_PAGESIZE) failed");
        size = static_cast<std::size_t>(pageSize);
        void* mapped = mmap(nullptr, size * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED, "mmap failed");
        data = static_cast<unsigned char*>(mapped);
        Require(mprotect(data + size, size, PROT_NONE) == 0, "mprotect PROT_NONE failed");
#endif
        std::memset(data, 0xA5, size);
    }

    GuardedPage(const GuardedPage&) = delete;
    GuardedPage& operator=(const GuardedPage&) = delete;

    ~GuardedPage() {
        if (!data) return;
#ifdef _WIN32
        VirtualFree(data, 0, MEM_RELEASE);
#else
        munmap(data, size * 2);
#endif
    }

    void SetFirstPageReadOnly(bool readOnly) {
#ifdef _WIN32
        DWORD prev = 0;
        const DWORD protect = readOnly ? PAGE_READONLY : PAGE_READWRITE;
        Require(VirtualProtect(data, size, protect, &prev) != 0, "VirtualProtect toggle failed");
#else
        const int prot = readOnly ? PROT_READ : (PROT_READ | PROT_WRITE);
        Require(mprotect(data, size, prot) == 0, "mprotect toggle failed");
#endif
    }

    template <typename T>
    T* FirstPagePtr() {
        return reinterpret_cast<T*>(data);
    }

    template <typename T>
    T* UnmappedPtr() {
        return reinterpret_cast<T*>(data + size);
    }

    template <typename T>
    T* StraddlingPtr(std::size_t bytesInFirstPage) {
        return reinterpret_cast<T*>(data + size - bytesInFirstPage);
    }
};

void CheckPreInit() {
    SceUserServiceEvent ev{};
    UserServiceLoginUserIdList loginList{};

    Require(sceUserServiceTerminate() == USER_SERVICE_ERROR_NOT_INITIALIZED, "pre-init Terminate");
    Require(sceUserServiceGetEvent(&ev) == USER_SERVICE_ERROR_NOT_INITIALIZED, "pre-init GetEvent");
    Require(sceUserServiceGetLoginUserIdList(&loginList) == USER_SERVICE_ERROR_NOT_INITIALIZED, "pre-init GetLoginUserIdList");
    Require(sceUserServiceRegisterEventCallback(nullptr, nullptr) == USER_SERVICE_ERROR_NOT_INITIALIZED, "pre-init RegisterEventCallback");
    Require(sceUserServiceUnregisterEventCallback(nullptr, nullptr) == USER_SERVICE_ERROR_NOT_INITIALIZED, "pre-init UnregisterEventCallback");
}

void CheckInitAndLifecycle(GuardedPage& guard) {
    Require(Faults([&] { sceUserServiceInitialize(guard.UnmappedPtr<UserServiceInitParam>()); }), "Initialize unmapped");
    Require(Faults([&] { sceUserServiceInitialize(guard.StraddlingPtr<UserServiceInitParam>(2)); }), "Initialize straddling");

    const UserServiceInitParam lowPrio{USER_SERVICE_THREAD_PRIORITY_MIN - 1};
    const UserServiceInitParam highPrio{USER_SERVICE_THREAD_PRIORITY_MAX + 1};
    Require(RequireErrno(0x1103, [&] { return sceUserServiceInitialize(&lowPrio); }, "Initialize low prio errno") == USER_SERVICE_ERROR_INVALID_ARGUMENT, "Initialize low prio");
    Require(RequireErrno(0x1104, [&] { return sceUserServiceInitialize(&highPrio); }, "Initialize high prio errno") == USER_SERVICE_ERROR_INVALID_ARGUMENT, "Initialize high prio");
    Require(sceUserServiceInitialize2(USER_SERVICE_THREAD_PRIORITY_MIN - 1, 0) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "Initialize2 low prio");
    Require(sceUserServiceInitialize2(USER_SERVICE_THREAD_PRIORITY_MAX + 1, 0) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "Initialize2 high prio");

    Require(sceUserServiceInitialize2(USER_SERVICE_THREAD_PRIORITY_MIN, 0) == USER_SERVICE_OK, "Initialize2 min prio");
    Require(sceUserServiceInitialize(nullptr) == USER_SERVICE_ERROR_ALREADY_INITIALIZED, "re-Initialize null");
    Require(sceUserServiceInitialize2(USER_SERVICE_THREAD_PRIORITY_MAX, 0) == USER_SERVICE_ERROR_ALREADY_INITIALIZED, "re-Initialize2 max prio");

    Require(sceUserServiceRegisterEventCallback(nullptr, nullptr) == USER_SERVICE_OK, "RegisterEventCallback null");
    Require(sceUserServiceUnregisterEventCallback(nullptr, nullptr) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "UnregisterEventCallback null");

    Require(sceUserServiceGetLoginUserIdList(nullptr) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetLoginUserIdList null");
    Require(RequireErrno(0x1105, [&] { return sceUserServiceGetLoginUserIdList(guard.UnmappedPtr<UserServiceLoginUserIdList>()); }, "GetLoginUserIdList unmapped errno") == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetLoginUserIdList unmapped");
    guard.SetFirstPageReadOnly(true);
    Require(RequireErrno(0x1106, [&] { return sceUserServiceGetLoginUserIdList(guard.FirstPagePtr<UserServiceLoginUserIdList>()); }, "GetLoginUserIdList ro errno") == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetLoginUserIdList ro");
    guard.SetFirstPageReadOnly(false);

    UserServiceLoginUserIdList loginList{};
    Require(RequireErrno(0x1107, [&] { return sceUserServiceGetLoginUserIdList(&loginList); }, "GetLoginUserIdList valid errno") == USER_SERVICE_OK, "GetLoginUserIdList valid");
    Require(loginList.user_id[0] == USER_SERVICE_INITIAL_USER_ID, "GetLoginUserIdList slot 0");
}

void CheckEventQueue(GuardedPage& guard) {
    Require(sceUserServiceGetEvent(nullptr) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetEvent null");
    Require(Faults([&] {
        RequireErrno(0x1201, [&] { return sceUserServiceGetEvent(guard.UnmappedPtr<SceUserServiceEvent>()); }, "GetEvent unmapped errno");
    }), "GetEvent unmapped faults");

    guard.SetFirstPageReadOnly(true);
    Require(Faults([&] {
        RequireErrno(0x1202, [&] { return sceUserServiceGetEvent(guard.FirstPagePtr<SceUserServiceEvent>()); }, "GetEvent ro errno");
    }), "GetEvent ro faults");
    guard.SetFirstPageReadOnly(false);

    SceUserServiceEvent ev{};
    Require(RequireErrno(0x1203, [&] { return sceUserServiceGetEvent(&ev); }, "GetEvent valid errno") == USER_SERVICE_OK, "GetEvent valid");
    Require(ev.event_type == 0u && ev.user_id == USER_SERVICE_INITIAL_USER_ID, "GetEvent initial payload");

    Require(sceUserServiceGetEvent(nullptr) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetEvent empty null");
    Require(sceUserServiceGetEvent(guard.UnmappedPtr<SceUserServiceEvent>()) == USER_SERVICE_ERROR_NO_EVENT, "GetEvent empty unmapped");
    guard.SetFirstPageReadOnly(true);
    Require(sceUserServiceGetEvent(guard.FirstPagePtr<SceUserServiceEvent>()) == USER_SERVICE_ERROR_NO_EVENT, "GetEvent empty ro");
    guard.SetFirstPageReadOnly(false);
    Require(sceUserServiceGetEvent(&ev) == USER_SERVICE_ERROR_NO_EVENT, "GetEvent empty valid");
}

void CheckAccessibilityAndPresets(GuardedPage& guard) {
    std::int32_t value = -1;
    for (auto fn : {sceUserServiceGetAccessibilityKeyremapEnable, sceUserServiceGetAccessibilityZoom}) {
        Require(fn(USER_SERVICE_USER_ID_INVALID, nullptr) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "standalone setting null before user");
        Require(fn(USER_SERVICE_INITIAL_USER_ID, nullptr) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "standalone setting null");
        value = 99;
        Require(fn(USER_SERVICE_INITIAL_USER_ID + 1, &value) == USER_SERVICE_ERROR_UNKNOWN_USER && value == 99, "standalone setting unlogged user");
        Require(RequireErrno(0x1311, [&] { return fn(USER_SERVICE_INITIAL_USER_ID, guard.UnmappedPtr<std::int32_t>()); }, "standalone setting unmapped errno") == USER_SERVICE_ERROR_INVALID_ARGUMENT, "standalone setting unmapped");
        Require(RequireErrno(0x1314, [&] { return fn(USER_SERVICE_INITIAL_USER_ID, guard.StraddlingPtr<std::int32_t>(2)); }, "standalone setting straddling errno") == USER_SERVICE_ERROR_INVALID_ARGUMENT, "standalone setting straddling");
        guard.SetFirstPageReadOnly(true);
        Require(RequireErrno(0x1312, [&] { return fn(USER_SERVICE_INITIAL_USER_ID, guard.FirstPagePtr<std::int32_t>()); }, "standalone setting ro errno") == USER_SERVICE_ERROR_INVALID_ARGUMENT, "standalone setting ro");
        guard.SetFirstPageReadOnly(false);
        Require(RequireErrno(0x1313, [&] { return fn(USER_SERVICE_INITIAL_USER_ID, &value); }, "standalone setting valid errno") == USER_SERVICE_OK && value == 0, "standalone setting valid");
    }

    for (auto fn : {sceUserServiceGetAccessibilityPressAndHoldDelay, sceUserServiceGetAccessibilityZoomEnabled, sceUserServiceGetPlatformPrivacyWs1}) {
        Require(fn(USER_SERVICE_USER_ID_INVALID, nullptr) == (fn == sceUserServiceGetPlatformPrivacyWs1 ? USER_SERVICE_ERROR_INVALID_ARGUMENT : USER_SERVICE_ERROR_NOT_LOGGED_IN), "setting invalid user before null");
        Require(fn(USER_SERVICE_INITIAL_USER_ID + 1, &value) == USER_SERVICE_ERROR_NOT_LOGGED_IN, "setting unlogged user");
        Require(fn(USER_SERVICE_INITIAL_USER_ID, nullptr) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "setting null");
        Require(RequireErrno(0x1301, [&] { return fn(USER_SERVICE_INITIAL_USER_ID, guard.UnmappedPtr<std::int32_t>()); }, "setting unmapped errno") == USER_SERVICE_ERROR_INVALID_ARGUMENT, "setting unmapped");
        guard.SetFirstPageReadOnly(true);
        Require(RequireErrno(0x1302, [&] { return fn(USER_SERVICE_INITIAL_USER_ID, guard.FirstPagePtr<std::int32_t>()); }, "setting ro errno") == USER_SERVICE_ERROR_INVALID_ARGUMENT, "setting ro");
        guard.SetFirstPageReadOnly(false);
        value = 99;
        Require(RequireErrno(0x1303, [&] { return fn(USER_SERVICE_INITIAL_USER_ID, &value); }, "setting valid errno") == USER_SERVICE_OK && value == 0, "setting valid");
    }

    UserServiceGamePresets presets{};
    Require(sceUserServiceGetGamePresets(USER_SERVICE_USER_ID_INVALID, nullptr) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GamePresets null before login");
    Require(sceUserServiceGetGamePresets(USER_SERVICE_USER_ID_INVALID, guard.UnmappedPtr<UserServiceGamePresets>()) == USER_SERVICE_ERROR_NOT_LOGGED_IN, "GamePresets invalid user");
    Require(sceUserServiceGetGamePresets(USER_SERVICE_INITIAL_USER_ID + 1, &presets) == USER_SERVICE_ERROR_NOT_LOGGED_IN, "GamePresets unlogged user");
    Require(RequireErrno(0x1304, [&] { return sceUserServiceGetGamePresets(USER_SERVICE_INITIAL_USER_ID, guard.UnmappedPtr<UserServiceGamePresets>()); }, "GamePresets unmapped errno") == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GamePresets unmapped");
    guard.SetFirstPageReadOnly(true);
    Require(RequireErrno(0x1305, [&] { return sceUserServiceGetGamePresets(USER_SERVICE_INITIAL_USER_ID, guard.FirstPagePtr<UserServiceGamePresets>()); }, "GamePresets ro errno") == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GamePresets ro");
    guard.SetFirstPageReadOnly(false);
    std::memset(&presets, 0x5A, sizeof(presets));
    Require(RequireErrno(0x1306, [&] { return sceUserServiceGetGamePresets(USER_SERVICE_INITIAL_USER_ID, &presets); }, "GamePresets valid errno") == USER_SERVICE_OK, "GamePresets valid");
    Require(presets.this_size == 0x5A5A5A5A5A5A5A5Aull, "GamePresets other size kept");
    Require(presets.display_sub_titles <= 2u, "GamePresets subtitles preset");
    std::memset(&presets, 0x5A, sizeof(presets));
    presets.this_size = sizeof(presets);
    Require(sceUserServiceGetGamePresets(USER_SERVICE_INITIAL_USER_ID, &presets) == USER_SERVICE_OK, "GamePresets sized");
    Require(presets.this_size == sizeof(presets), "GamePresets size field kept");
    Require(presets.difficulty == 0u && presets.priority == 0u && presets.audio_language == 0u, "GamePresets other fields");

    const char* priorPtr = std::getenv("ANYPS5_SUBTITLES");
    const bool hadPrior = priorPtr != nullptr;
    const std::string_view priorText = hadPrior ? std::string_view(priorPtr) : std::string_view();
    char saved[64]{};
    if (hadPrior && priorText.size() < sizeof(saved)) std::memcpy(saved, priorText.data(), priorText.size());
    auto setSubtitles = [](const char* value) {
#ifdef _WIN32
        _putenv_s("ANYPS5_SUBTITLES", value ? value : "");
#else
        if (value) ::setenv("ANYPS5_SUBTITLES", value, 1);
        else ::unsetenv("ANYPS5_SUBTITLES");
#endif
    };
    setSubtitles(nullptr);
    std::memset(&presets, 0x5A, sizeof(presets));
    Require(sceUserServiceGetGamePresets(USER_SERVICE_INITIAL_USER_ID, &presets) == USER_SERVICE_OK && presets.display_sub_titles == 0u, "GamePresets subtitles unset");
    setSubtitles("");
    std::memset(&presets, 0x5A, sizeof(presets));
    Require(sceUserServiceGetGamePresets(USER_SERVICE_INITIAL_USER_ID, &presets) == USER_SERVICE_OK && presets.display_sub_titles == 0u, "GamePresets subtitles empty");
    setSubtitles("ON");
    std::memset(&presets, 0x5A, sizeof(presets));
    Require(sceUserServiceGetGamePresets(USER_SERVICE_INITIAL_USER_ID, &presets) == USER_SERVICE_OK && presets.display_sub_titles == 2u, "GamePresets subtitles on");
    setSubtitles("off");
    std::memset(&presets, 0x5A, sizeof(presets));
    Require(sceUserServiceGetGamePresets(USER_SERVICE_INITIAL_USER_ID, &presets) == USER_SERVICE_OK && presets.display_sub_titles == 1u, "GamePresets subtitles off");
    setSubtitles("maybe");
    bool threw = false;
    try {
        static_cast<void>(sceUserServiceGetGamePresets(USER_SERVICE_INITIAL_USER_ID, &presets));
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Require(threw, "GamePresets subtitles invalid throws");
    setSubtitles(hadPrior ? saved : nullptr);
}

void CheckUserNameBounds(GuardedPage& guard) {
    char buf[USER_SERVICE_MAX_USER_NAME_LENGTH + 2]{};
    std::memset(buf, 0x5A, sizeof(buf));

    Require(sceUserServiceGetUserName(USER_SERVICE_USER_ID_INVALID, nullptr, sizeof(buf)) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetUserName null before user");
    Require(sceUserServiceGetUserName(USER_SERVICE_USER_ID_INVALID, buf, 0) == USER_SERVICE_ERROR_UNKNOWN_USER, "GetUserName invalid user size 0");
    Require(sceUserServiceGetUserName(USER_SERVICE_INITIAL_USER_ID - 1, guard.UnmappedPtr<char>(), 17) == USER_SERVICE_ERROR_UNKNOWN_USER, "GetUserName invalid user unmapped");

    Require(sceUserServiceGetUserName(USER_SERVICE_INITIAL_USER_ID, guard.UnmappedPtr<char>(), 0) == USER_SERVICE_ERROR_BUFFER_TOO_SHORT, "GetUserName size 0 unmapped");
    guard.SetFirstPageReadOnly(true);
    Require(sceUserServiceGetUserName(USER_SERVICE_INITIAL_USER_ID, guard.FirstPagePtr<char>(), 0) == USER_SERVICE_ERROR_BUFFER_TOO_SHORT, "GetUserName size 0 ro");
    Require(RequireErrno(0x1401, [&] { return sceUserServiceGetUserName(USER_SERVICE_INITIAL_USER_ID, guard.FirstPagePtr<char>(), 1); }, "GetUserName size 1 ro errno") == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetUserName size 1 ro");
    Require(RequireErrno(0x1402, [&] { return sceUserServiceGetUserName(USER_SERVICE_INITIAL_USER_ID, guard.FirstPagePtr<char>(), USER_SERVICE_MAX_USER_NAME_LENGTH); }, "GetUserName size 16 ro errno") == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetUserName size 16 ro");
    guard.SetFirstPageReadOnly(false);

    Require(sceUserServiceGetUserName(USER_SERVICE_INITIAL_USER_ID, guard.UnmappedPtr<char>(), 1) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetUserName size 1 unmapped");
    Require(sceUserServiceGetUserName(USER_SERVICE_INITIAL_USER_ID, guard.StraddlingPtr<char>(1), 4) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetUserName size 4 straddling");

    std::memset(buf, 0x5A, sizeof(buf));
    Require(RequireErrno(0x1403, [&] { return sceUserServiceGetUserName(USER_SERVICE_INITIAL_USER_ID, buf, 1); }, "GetUserName size 1 short errno") == USER_SERVICE_ERROR_BUFFER_TOO_SHORT, "GetUserName size 1 short");
    Require(buf[0] == '\0' && buf[1] == 0x5A, "GetUserName size 1 zeroed");

    std::memset(buf, 0x5A, sizeof(buf));
    Require(RequireErrno(0x1404, [&] { return sceUserServiceGetUserName(USER_SERVICE_INITIAL_USER_ID, buf, USER_SERVICE_MAX_USER_NAME_LENGTH); }, "GetUserName size 16 short errno") == USER_SERVICE_ERROR_BUFFER_TOO_SHORT, "GetUserName size 16 short");
    for (std::size_t i = 0; i < USER_SERVICE_MAX_USER_NAME_LENGTH; ++i) {
        Require(buf[i] == '\0', "GetUserName size 16 zeroed");
    }
    Require(buf[USER_SERVICE_MAX_USER_NAME_LENGTH] == 0x5A, "GetUserName size 16 preserved sentinel");

    Require(sceUserServiceGetUserName(USER_SERVICE_INITIAL_USER_ID, buf, (1ULL << 47) + 1) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetUserName above 1<<47");
    Require(sceUserServiceGetUserName(USER_SERVICE_INITIAL_USER_ID, buf, std::numeric_limits<std::size_t>::max()) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetUserName SIZE_MAX");
    Require(RequireErrno(0x1405, [&] { return sceUserServiceGetUserName(USER_SERVICE_INITIAL_USER_ID, guard.StraddlingPtr<char>(8), USER_SERVICE_MAX_USER_NAME_LENGTH + 1); }, "GetUserName size 17 straddling errno") == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetUserName size 17 straddling");

    std::memset(buf, 0x5A, sizeof(buf));
    Require(RequireErrno(0x1406, [&] { return sceUserServiceGetUserName(USER_SERVICE_INITIAL_USER_ID, buf, USER_SERVICE_MAX_USER_NAME_LENGTH + 1); }, "GetUserName size 17 valid errno") == USER_SERVICE_OK, "GetUserName size 17 valid");
    Require(std::strcmp(buf, USER_SERVICE_INITIAL_USER_NAME) == 0, "GetUserName exact text");
    for (std::size_t i = std::strlen(USER_SERVICE_INITIAL_USER_NAME); i < USER_SERVICE_MAX_USER_NAME_LENGTH + 1; ++i) {
        Require(buf[i] == '\0', "GetUserName padded zeros");
    }
    Require(buf[USER_SERVICE_MAX_USER_NAME_LENGTH + 1] == 0x5A, "GetUserName exact end sentinel");
}

void CheckUserQueriesAndGroups(GuardedPage& guard) {
    std::int32_t i32 = -1;
    int numOrColor = -1;
    Require(sceUserServiceGetUserNumber(USER_SERVICE_INITIAL_USER_ID, nullptr) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetUserNumber null");
    Require(sceUserServiceGetUserNumber(USER_SERVICE_USER_ID_INVALID, &i32) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetUserNumber invalid user");
    Require(RequireErrno(0x1501, [&] { return sceUserServiceGetUserNumber(USER_SERVICE_INITIAL_USER_ID, guard.UnmappedPtr<std::int32_t>()); }, "GetUserNumber unmapped errno") == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetUserNumber unmapped");

    Require(Faults([&] { sceUserServiceGetUserColor(USER_SERVICE_INITIAL_USER_ID, nullptr); }), "GetUserColor null");
    Require(Faults([&] { sceUserServiceGetUserColor(USER_SERVICE_USER_ID_INVALID, &numOrColor); }), "GetUserColor invalid user");
    Require(Faults([&] { sceUserServiceGetUserColor(USER_SERVICE_INITIAL_USER_ID, guard.UnmappedPtr<int>()); }), "GetUserColor unmapped");

    Require(sceUserServiceGetForegroundUser(nullptr) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetForegroundUser null");
    Require(RequireErrno(0x1503, [&] { return sceUserServiceGetForegroundUser(guard.UnmappedPtr<int>()); }, "GetForegroundUser unmapped errno") == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetForegroundUser unmapped");
    Require(sceUserServiceGetRegisteredUserIdList(nullptr) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetRegisteredUserIdList null");
    Require(RequireErrno(0x1504, [&] { return sceUserServiceGetRegisteredUserIdList(guard.UnmappedPtr<UserServiceRegisteredUserIdList>()); }, "GetRegisteredUserIdList unmapped errno") == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetRegisteredUserIdList unmapped");

    guard.SetFirstPageReadOnly(true);
    Require(sceUserServiceGetUserNumber(USER_SERVICE_INITIAL_USER_ID, guard.FirstPagePtr<std::int32_t>()) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetUserNumber ro");
    Require(Faults([&] { sceUserServiceGetUserColor(USER_SERVICE_INITIAL_USER_ID, guard.FirstPagePtr<int>()); }), "GetUserColor ro");
    Require(sceUserServiceGetForegroundUser(guard.FirstPagePtr<int>()) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetForegroundUser ro");
    Require(sceUserServiceGetRegisteredUserIdList(guard.FirstPagePtr<UserServiceRegisteredUserIdList>()) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetRegisteredUserIdList ro");
    guard.SetFirstPageReadOnly(false);

    Require(RequireErrno(0x1505, [&] { return sceUserServiceGetUserNumber(USER_SERVICE_INITIAL_USER_ID, &i32); }, "GetUserNumber valid errno") == USER_SERVICE_OK && i32 == 1, "GetUserNumber valid");
    Require(RequireErrno(0x1506, [&] { return sceUserServiceGetUserColor(USER_SERVICE_INITIAL_USER_ID, &numOrColor); }, "GetUserColor valid errno") == USER_SERVICE_OK && numOrColor == 0, "GetUserColor valid");
    numOrColor = -1;
    Require(RequireErrno(0x1507, [&] { return sceUserServiceGetForegroundUser(&numOrColor); }, "GetForegroundUser valid errno") == USER_SERVICE_OK && numOrColor == USER_SERVICE_INITIAL_USER_ID, "GetForegroundUser valid");
    UserServiceRegisteredUserIdList regList{};
    Require(RequireErrno(0x1508, [&] { return sceUserServiceGetRegisteredUserIdList(&regList); }, "GetRegisteredUserIdList valid errno") == USER_SERVICE_OK && regList.user_id[0] == USER_SERVICE_INITIAL_USER_ID, "GetRegisteredUserIdList valid");

    for (auto fn : {sceUserServiceGetKeyboardType, sceUserServiceGetJapaneseInputType, sceUserServiceGetTraditionalChineseInputType}) {
        Require(fn(USER_SERVICE_USER_ID_INVALID, nullptr) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "keyboard null before user");
        Require(fn(USER_SERVICE_USER_ID_INVALID, &i32) == USER_SERVICE_ERROR_UNKNOWN_USER, "keyboard unknown user");
        Require(fn(USER_SERVICE_INITIAL_USER_ID, guard.UnmappedPtr<std::int32_t>()) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "keyboard unmapped");
        guard.SetFirstPageReadOnly(true);
        Require(fn(USER_SERVICE_INITIAL_USER_ID, guard.FirstPagePtr<std::int32_t>()) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "keyboard ro");
        guard.SetFirstPageReadOnly(false);
        Require(fn(USER_SERVICE_INITIAL_USER_ID, &i32) == USER_SERVICE_OK, "keyboard valid");
    }

    std::uint64_t npAccount = 99;
    Require(sceUserServiceGetNpAccountId(USER_SERVICE_USER_ID_INVALID, nullptr) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetNpAccountId null");
    Require(sceUserServiceGetNpAccountId(USER_SERVICE_USER_ID_INVALID, &npAccount) == USER_SERVICE_ERROR_UNKNOWN_USER, "GetNpAccountId invalid user");
    Require(sceUserServiceGetNpAccountId(USER_SERVICE_INITIAL_USER_ID + 1, &npAccount) == USER_SERVICE_ERROR_UNKNOWN_USER, "GetNpAccountId unlogged user");
    Require(RequireErrno(0x150C, [&] { return sceUserServiceGetNpAccountId(USER_SERVICE_INITIAL_USER_ID, guard.UnmappedPtr<std::uint64_t>()); }, "GetNpAccountId unmapped errno") == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetNpAccountId unmapped");
    guard.SetFirstPageReadOnly(true);
    Require(RequireErrno(0x150D, [&] { return sceUserServiceGetNpAccountId(USER_SERVICE_INITIAL_USER_ID, guard.FirstPagePtr<std::uint64_t>()); }, "GetNpAccountId ro errno") == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetNpAccountId ro");
    guard.SetFirstPageReadOnly(false);
    Require(RequireErrno(0x150E, [&] { return sceUserServiceGetNpAccountId(USER_SERVICE_INITIAL_USER_ID, &npAccount); }, "GetNpAccountId valid errno") == USER_SERVICE_OK && npAccount == 0, "GetNpAccountId valid");

    int kratos = 777;
    RequireThrows([&] { sceUserServiceGetKratosPrimaryUser(nullptr); }, "GetKratosPrimaryUser null throws");
    Require(sceUserServiceGetKratosPrimaryUser(&kratos) == USER_SERVICE_ERROR_NOT_SUPPORTED && kratos == 777, "GetKratosPrimaryUser valid");

    std::int32_t count = -1;
    Require(sceUserServiceGetUserGroupNum(nullptr) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetUserGroupNum null");
    Require(sceUserServiceGetUserGroupNum(guard.UnmappedPtr<std::int32_t>()) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetUserGroupNum unmapped");
    Require(sceUserServiceGetCurrentUserGroupIndex(nullptr) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetCurrentUserGroupIndex null");
    Require(RequireErrno(0x1510, [&] { return sceUserServiceGetCurrentUserGroupIndex(guard.UnmappedPtr<std::int32_t>()); }, "GetCurrentUserGroupIndex unmapped errno") == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetCurrentUserGroupIndex unmapped");

    bool spartacus = false;
    Require(sceUserServiceGetIsSpartacusEnabled(USER_SERVICE_INITIAL_USER_ID, nullptr) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetIsSpartacusEnabled null");
    Require(RequireErrno(0x1511, [&] { return sceUserServiceGetIsSpartacusEnabled(USER_SERVICE_INITIAL_USER_ID, guard.UnmappedPtr<bool>()); }, "GetIsSpartacusEnabled unmapped errno") == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetIsSpartacusEnabled unmapped");

    guard.SetFirstPageReadOnly(true);
    Require(sceUserServiceGetUserGroupNum(guard.FirstPagePtr<std::int32_t>()) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetUserGroupNum ro");
    Require(sceUserServiceGetCurrentUserGroupIndex(guard.FirstPagePtr<std::int32_t>()) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetCurrentUserGroupIndex ro");
    Require(sceUserServiceGetIsSpartacusEnabled(USER_SERVICE_INITIAL_USER_ID, guard.FirstPagePtr<bool>()) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "GetIsSpartacusEnabled ro");
    guard.SetFirstPageReadOnly(false);

    Require(sceUserServiceGetUserGroupNum(&count) == USER_SERVICE_OK && count >= 0, "GetUserGroupNum valid");
    Require(RequireErrno(0x1513, [&] { return sceUserServiceGetIsSpartacusEnabled(USER_SERVICE_INITIAL_USER_ID, &spartacus); }, "GetIsSpartacusEnabled valid errno") == USER_SERVICE_OK && spartacus, "GetIsSpartacusEnabled valid");

    for (const int badGroup : {-2, 129, INT_MIN, INT_MAX}) {
        Require(sceUserServiceSetUserGroupIndex(badGroup) == USER_SERVICE_ERROR_INVALID_ARGUMENT, "SetUserGroupIndex out of range");
    }
}

void CheckTeardown() {
    SceUserServiceEvent ev{};
    Require(sceUserServiceTerminate() == USER_SERVICE_OK, "Terminate");
    Require(sceUserServiceTerminate() == USER_SERVICE_ERROR_NOT_INITIALIZED, "double Terminate");
    Require(sceUserServiceGetEvent(&ev) == USER_SERVICE_ERROR_NOT_INITIALIZED, "post-term GetEvent");
}

}

int main() {
    GuardedPage guard;
    CheckPreInit();
    CheckInitAndLifecycle(guard);
    CheckEventQueue(guard);
    CheckAccessibilityAndPresets(guard);
    CheckUserNameBounds(guard);
    CheckUserQueriesAndGroups(guard);
    CheckTeardown();
    return 0;
}
