#include "prx/libc/include/Api.hpp"
#include "prx/libSceAppContent/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/FileStream.hpp"
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <stdexcept>
#include <source_location>
#include <string>
#include <cstdio>
#include <system_error>
#include <utility>
#include "ProcessParametersFixture.hpp"
#include "prx/libSceNpEntitlementAccess/EntitlementsIni.hpp"
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static constexpr int ErrorParameter = static_cast<int>(0x80D90002);
static constexpr int ErrorBusy = static_cast<int>(0x80D90003);
static constexpr int ErrorNotFound = static_cast<int>(0x80D90005);
static constexpr int ErrorDrmNoEntitlement = static_cast<int>(0x80D90007);

static void Require(bool value, const std::source_location location = std::source_location::current()) {
    if (!value) {
        std::fprintf(stderr, "%s:%u: AppContent assertion failed\n", location.file_name(), location.line());
        std::abort();
    }
}

static void SetEntitlements(const std::filesystem::path& file) {
#ifdef _WIN32
    Require(_wputenv_s(L"ANYPS5_ENTITLEMENTS", file.wstring().c_str()) == 0);
#else
    Require(::setenv("ANYPS5_ENTITLEMENTS", file.c_str(), 1) == 0);
#endif
}

struct EntitlementsTestGuard {
    std::filesystem::path root;
#ifdef _WIN32
    bool hadEnv{false};
    std::wstring prevEnv;
#else
    bool hadEnv{false};
    std::string prevEnv;
#endif

    explicit EntitlementsTestGuard(std::filesystem::path dir) : root(std::move(dir)) {
#ifdef _WIN32
        if (const auto* existing = ::_wgetenv(L"ANYPS5_ENTITLEMENTS")) {
            hadEnv = true;
            prevEnv = existing;
        }
#else
        if (const auto* existing = std::getenv("ANYPS5_ENTITLEMENTS")) {
            hadEnv = true;
            prevEnv = existing;
        }
#endif
    }

    ~EntitlementsTestGuard() {
#ifdef _WIN32
        if (hadEnv) {
            ::_wputenv_s(L"ANYPS5_ENTITLEMENTS", prevEnv.c_str());
        } else {
            ::_wputenv_s(L"ANYPS5_ENTITLEMENTS", L"");
        }
#else
        if (hadEnv) {
            ::setenv("ANYPS5_ENTITLEMENTS", prevEnv.c_str(), 1);
        } else {
            ::unsetenv("ANYPS5_ENTITLEMENTS");
        }
#endif
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    }
};

static void WriteBinaryFile(const std::filesystem::path& path, const std::string& content) {
    std::ofstream out(path, std::ios::binary);
    Require(static_cast<bool>(out));
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    out.close();
    Require(static_cast<bool>(out));
}

static std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return static_cast<std::size_t>(info.dwPageSize);
#else
    const long size = sysconf(_SC_PAGESIZE);
    return size > 0 ? static_cast<std::size_t>(size) : 4096;
#endif
}

struct GuardSpan {
    std::byte* base = nullptr;
    std::size_t pageSize = PageSize();

    GuardSpan() {
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        DWORD oldProtect = 0;
        Require(VirtualProtect(static_cast<std::byte*>(region) + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
        base = static_cast<std::byte*>(region);
#else
        void* region = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        Require(mprotect(static_cast<std::byte*>(region) + pageSize, pageSize, PROT_NONE) == 0);
        base = static_cast<std::byte*>(region);
#endif
    }

    ~GuardSpan() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 2);
#endif
    }

    GuardSpan(const GuardSpan&) = delete;
    GuardSpan& operator=(const GuardSpan&) = delete;
};

struct ReadOnlyPage {
    std::byte* base = nullptr;
    std::size_t pageSize = PageSize();
    std::uint8_t fill = 0xA5;

    explicit ReadOnlyPage(std::uint8_t byteFill = 0xA5) : fill(byteFill) {
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        base = static_cast<std::byte*>(region);
#else
        void* region = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        base = static_cast<std::byte*>(region);
#endif
        std::memset(base, fill, pageSize);
#ifdef _WIN32
        DWORD oldProtect = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
        Require(mprotect(base, pageSize, PROT_READ) == 0);
#endif
    }

    ~ReadOnlyPage() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize);
#endif
    }

    bool IsFilled(std::size_t bytes) const {
        for (std::size_t i = 0; i < bytes; ++i) {
            if (static_cast<std::uint8_t>(base[i]) != fill) return false;
        }
        return true;
    }

    ReadOnlyPage(const ReadOnlyPage&) = delete;
    ReadOnlyPage& operator=(const ReadOnlyPage&) = delete;
};

static bool BytesEqual(const void* data, std::uint8_t expected, std::size_t bytes) {
    const auto* cursor = static_cast<const std::uint8_t*>(data);
    for (std::size_t i = 0; i < bytes; ++i) {
        if (cursor[i] != expected) return false;
    }
    return true;
}

static void CheckAddcontInfoListOutputs() {
    constexpr std::uint8_t Sentinel = 0xA5;
    GuardSpan span;
    ReadOnlyPage ro(Sentinel);
    Require(sizeof(AppContentAddcontInfo) * 2 < span.pageSize);
    Require(sizeof(std::uint32_t) > 1);

    AppContentAddcontInfo sentinelList[3]{};
    std::memset(sentinelList, Sentinel, sizeof(sentinelList));
    errno = EBUSY;
    Require(sceAppContentGetAddcontInfoList(0, sentinelList, 3, reinterpret_cast<std::uint32_t*>(ro.base)) == ErrorParameter);
    Require(errno == EBUSY);
    Require(BytesEqual(sentinelList, Sentinel, sizeof(sentinelList)));
    Require(ro.IsFilled(sizeof(std::uint32_t)));

    std::memset(sentinelList, Sentinel, sizeof(sentinelList));
    errno = EBUSY;
    Require(sceAppContentGetAddcontInfoList(0, sentinelList, 0, reinterpret_cast<std::uint32_t*>(ro.base)) == ErrorParameter);
    Require(errno == EBUSY);
    Require(BytesEqual(sentinelList, Sentinel, sizeof(sentinelList)));
    Require(ro.IsFilled(sizeof(std::uint32_t)));

    auto* straddleHitNum = reinterpret_cast<std::uint32_t*>(span.base + span.pageSize - 1);
    std::memset(straddleHitNum, Sentinel, 1);
    std::memset(sentinelList, Sentinel, sizeof(sentinelList));
    errno = EBUSY;
    Require(sceAppContentGetAddcontInfoList(0, sentinelList, 3, straddleHitNum) == ErrorParameter);
    Require(errno == EBUSY);
    Require(BytesEqual(sentinelList, Sentinel, sizeof(sentinelList)));
    Require(BytesEqual(straddleHitNum, Sentinel, 1));

    const std::size_t listPrefixBytes = sizeof(AppContentAddcontInfo) + 1;
    auto* straddleList = reinterpret_cast<AppContentAddcontInfo*>(span.base + span.pageSize - listPrefixBytes);
    std::memset(straddleList, Sentinel, listPrefixBytes);
    std::uint32_t hitNum = 0x5a5a5a5au;
    errno = EBUSY;
    Require(sceAppContentGetAddcontInfoList(0, straddleList, 2, &hitNum) == ErrorParameter);
    Require(errno == EBUSY);
    Require(hitNum == 0x5a5a5a5au);
    Require(BytesEqual(straddleList, Sentinel, listPrefixBytes));

    auto* exactList = reinterpret_cast<AppContentAddcontInfo*>(span.base + span.pageSize - sizeof(AppContentAddcontInfo) * 2);
    std::memset(exactList, 0, sizeof(AppContentAddcontInfo) * 2);
    hitNum = 0;
    Require(sceAppContentGetAddcontInfoList(0, exactList, 2, &hitNum) == 0);
    Require(hitNum == 2);
    Require(std::strcmp(exactList[0].entitlement_label.data, "ADDON00000000001") == 0);
    Require(exactList[0].status == 4);
    Require(std::strcmp(exactList[1].entitlement_label.data, "ADDON00000000002") == 0);
    Require(exactList[1].status == 4);
}

static void CheckEntitlementsIni() {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto root = std::filesystem::temp_directory_path() / ("anyps5_entitlements_test_" + std::to_string(stamp));
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    Require(std::filesystem::create_directories(root));
    EntitlementsTestGuard guard(root);

    const auto emptyLabelFile = root / "empty_label.ini";
    WriteBinaryFile(emptyLabelFile, "=addcont0\n");
    SetEntitlements(emptyLabelFile);
    bool threwEmptyLabel = false;
    try {
        (void)AnyPS5::Entitlements::ParseEntries();
    } catch (const std::runtime_error&) {
        threwEmptyLabel = true;
    }
    Require(threwEmptyLabel);

    const auto dirPath = root / "dir_target";
    Require(std::filesystem::create_directories(dirPath));
    SetEntitlements(dirPath);
    bool threwDirectory = false;
    try {
        (void)AnyPS5::Entitlements::ParseEntries();
    } catch (const std::runtime_error&) {
        threwDirectory = true;
    }
    Require(threwDirectory);

    const auto bomFile = root / "bom.ini";
    WriteBinaryFile(bomFile, "\xEF\xBB\xBF" "DLC0000000000001=addcont0\n");
    SetEntitlements(bomFile);
    const auto entries = AnyPS5::Entitlements::ParseEntries();
    Require(entries.size() == 1);
    Require(entries[0].label == "DLC0000000000001");
    Require(entries[0].target == "addcont0");

#ifndef _WIN32
    Require(::setenv("ANYPS5_ENTITLEMENTS", "", 1) == 0);
    const auto defaultPath = AnyPS5::Entitlements::EntitlementsPath();
    const auto emptyEnvEntries = AnyPS5::Entitlements::ParseEntries();
    if (!std::filesystem::exists(defaultPath, ec)) {
        Require(emptyEnvEntries.empty());
    }
#endif
}

static void RequireConfigResolved(const std::source_location location = std::source_location::current()) {
    try {
        uint32_t count = 0;
        Require(sceAppContentGetAddcontInfoList(0, nullptr, 0, &count) == 0);
        Require(count == 3);
    } catch (const std::filesystem::filesystem_error& error) {
        std::fprintf(stderr, "Equivalent add-on aliases failed to resolve at %s:%u: %s\n", location.file_name(), location.line(), error.what());
        std::abort();
    }
}

static void RequireCollisionContents() {
    auto* stream = fopen_nid_postfix("/addcont0/sample.txt", "rb");
    Require(stream != nullptr);
    constexpr char expected[] = "collision-content";
    std::array<char, sizeof(expected)> contents{};
    Require(fread_nid_postfix(contents.data(), 1, contents.size(), stream) == sizeof(expected) - 1);
    Require(std::memcmp(contents.data(), expected, sizeof(expected) - 1) == 0);
    Require(fclose_nid_postfix(stream) == 0);
}

static int RunAliasCollision() {
    const auto original = std::filesystem::current_path();
    const auto root = std::filesystem::temp_directory_path() / ("anyps5-appcontent-alias-collision-" + std::to_string(std::random_device{}()));
    Require(std::filesystem::create_directories(root));
    std::filesystem::current_path(root);
    Require(std::filesystem::create_directories("addcont0"));
    {
        std::ofstream sample("addcont0/sample.txt");
        sample << "collision-content";
        Require(static_cast<bool>(sample));
    }
    const auto iniFile = root / "anyps5-entitlements.ini";
    {
        std::ofstream ini(iniFile);
        ini << "COLLIDEADDON0001 = /addcont0\n";
        ini << "COLLIDEADDON0002 = /addcont0/\n";
        ini << "COLLIDEADDON0003 = /ADDCONT0/\n";
        Require(static_cast<bool>(ini));
    }
    SetEntitlements(iniFile);

    static std::array<std::byte, 64> process{};
    Require(ProcessParametersFixture::Install(process.data(), process.size()));
    std::uint32_t sdkVersion = 0x01500000;
    std::memcpy(process.data() + 16, &sdkVersion, sizeof(sdkVersion));
    AppContentInitParam init{};
    AppContentBootParam boot{};
    Require(sceAppContentInitialize(&init, &boot) == 0);
    RequireConfigResolved();

    NpUnifiedEntitlementLabel firstLabel{};
    NpUnifiedEntitlementLabel secondLabel{};
    NpUnifiedEntitlementLabel thirdLabel{};
    std::memcpy(firstLabel.data, "COLLIDEADDON0001", 16);
    std::memcpy(secondLabel.data, "COLLIDEADDON0002", 16);
    std::memcpy(thirdLabel.data, "COLLIDEADDON0003", 16);
    AppContentMountPoint firstMount{};
    Require(sceAppContentAddcontMount(0, &firstLabel, &firstMount) == 0);
    Require(std::strcmp(firstMount.data, "/addcont0") == 0);
    RequireCollisionContents();

    AppContentMountPoint secondMount{};
    std::memset(&secondMount, 0x5a, sizeof(secondMount));
    const auto untouchedSecondMount = secondMount;
    Require(sceAppContentAddcontMount(0, &secondLabel, &secondMount) == ErrorBusy);
    Require(std::memcmp(&secondMount, &untouchedSecondMount, sizeof(secondMount)) == 0);
    RequireCollisionContents();

    AppContentMountPoint thirdMount{};
    std::memset(&thirdMount, 0x5a, sizeof(thirdMount));
    const auto untouchedThirdMount = thirdMount;
    Require(sceAppContentAddcontMount(0, &thirdLabel, &thirdMount) == ErrorBusy);
    Require(std::memcmp(&thirdMount, &untouchedThirdMount, sizeof(thirdMount)) == 0);
    RequireCollisionContents();

    Require(sceAppContentAddcontUnmount(&firstMount) == 0);
    Require(access_nid_postfix("/addcont0/sample.txt", 0) == -1);
    Require(sceAppContentAddcontMount(0, &thirdLabel, &thirdMount) == 0);
    Require(std::strcmp(thirdMount.data, "/ADDCONT0/") == 0);
    RequireCollisionContents();
    Require(sceAppContentAddcontUnmount(&thirdMount) == 0);
    Require(access_nid_postfix("/addcont0/sample.txt", 0) == -1);
    Require(sceAppContentAddcontMount(0, &secondLabel, &secondMount) == 0);
    Require(std::strcmp(secondMount.data, "/addcont0/") == 0);
    RequireCollisionContents();
    Require(sceAppContentAddcontUnmount(&secondMount) == 0);
    Require(access_nid_postfix("/addcont0/sample.txt", 0) == -1);
    std::filesystem::current_path(original);
    std::filesystem::remove_all(root);
    return 0;
}

int main(int argc, char** argv) {
    if (argc == 2 && std::strcmp(argv[1], "alias-collision") == 0) return RunAliasCollision();
    const auto original = std::filesystem::current_path();
    const auto root = std::filesystem::temp_directory_path() / ("anyps5-appcontent-entitlements-" + std::to_string(std::random_device{}()));
    Require(std::filesystem::create_directories(root));
    std::filesystem::current_path(root);

    Require(std::filesystem::create_directories("addcont0"));
    {
        std::ofstream sample("addcont0/sample.txt");
        sample << "content0";
        Require(static_cast<bool>(sample));
    }
    Require(std::filesystem::create_directories("custom_dlc1"));
    {
        std::ofstream sample("custom_dlc1/sample1.txt");
        sample << "content1";
        Require(static_cast<bool>(sample));
    }

    const auto iniFile = root / "anyps5-entitlements.ini";
    {
        std::ofstream ini(iniFile);
        ini << "ADDON00000000001\n";
        ini << "ADDON00000000002 = /custom_dlc1\n";
        ini << "ADDONNODIR000001 = /dlc_missing\n";
        Require(static_cast<bool>(ini));
    }
    SetEntitlements(iniFile);

    static std::array<std::byte, 64> process{};
    Require(ProcessParametersFixture::Install(process.data(), process.size()));
    std::uint32_t sdkVersion = 0x01500000;
    std::memcpy(process.data() + 16, &sdkVersion, sizeof(sdkVersion));

    AppContentInitParam init{};
    AppContentBootParam boot{};
    boot.attr = 0xffffffffu;
    Require(sceAppContentInitialize(&init, &boot) == 0);

    uint32_t count = 0;
    Require(sceAppContentGetAddcontInfoList(0, nullptr, 0, &count) == 0);
    Require(count == 3);

    AppContentAddcontInfo list[3]{};
    uint32_t hitNum = 0;
    Require(sceAppContentGetAddcontInfoList(0, list, 1, &hitNum) == 0);
    Require(hitNum == 1);
    Require(std::strcmp(list[0].entitlement_label.data, "ADDON00000000001") == 0);
    Require(list[0].status == 4);

    hitNum = 0;
    Require(sceAppContentGetAddcontInfoList(0, list, 3, &hitNum) == 0);
    Require(hitNum == 3);
    Require(std::strcmp(list[0].entitlement_label.data, "ADDON00000000001") == 0);
    Require(list[0].status == 4);
    Require(std::strcmp(list[1].entitlement_label.data, "ADDON00000000002") == 0);
    Require(list[1].status == 4);
    Require(std::strcmp(list[2].entitlement_label.data, "ADDONNODIR000001") == 0);
    Require(list[2].status == 4);

    hitNum = 0x5a5a5a5au;
    errno = EBUSY;
    Require(sceAppContentGetAddcontInfoList(0, reinterpret_cast<AppContentAddcontInfo*>(std::uintptr_t{0x10}), 1, &hitNum) == ErrorParameter);
    Require(hitNum == 0x5a5a5a5au && errno == EBUSY);
    Require(sceAppContentGetAddcontInfoList(0, nullptr, 0, reinterpret_cast<std::uint32_t*>(std::uintptr_t{0x10})) == ErrorParameter);
    Require(errno == EBUSY);
    CheckAddcontInfoListOutputs();

    NpUnifiedEntitlementLabel label0{};
    std::memcpy(label0.data, "ADDON00000000001", 16);
    AppContentAddcontInfo info{};
    Require(sceAppContentGetAddcontInfo(0, &label0, &info) == 0);
    Require(std::strcmp(info.entitlement_label.data, "ADDON00000000001") == 0);
    Require(info.status == 4);
    errno = EBUSY;
    Require(sceAppContentGetAddcontInfo(0, &label0, reinterpret_cast<AppContentAddcontInfo*>(std::uintptr_t{0x10})) == ErrorParameter);
    Require(errno == EBUSY);

    NpUnifiedEntitlementLabel label1{};
    std::memcpy(label1.data, "ADDON00000000002", 16);
    Require(sceAppContentGetAddcontInfo(0, &label1, &info) == 0);
    Require(std::strcmp(info.entitlement_label.data, "ADDON00000000002") == 0);
    Require(info.status == 4);

    NpUnifiedEntitlementLabel labelNoDir{};
    std::memcpy(labelNoDir.data, "ADDONNODIR000001", 16);
    Require(sceAppContentGetAddcontInfo(0, &labelNoDir, &info) == 0);
    Require(std::strcmp(info.entitlement_label.data, "ADDONNODIR000001") == 0);
    Require(info.status == 4);

    NpUnifiedEntitlementLabel unlisted{};
    std::memcpy(unlisted.data, "UNLISTED00000001", 16);
    Require(sceAppContentGetAddcontInfo(0, &unlisted, &info) == ErrorDrmNoEntitlement);

    Require(access_nid_postfix("/addcont0/sample.txt", 0) == -1);
    Require(access_nid_postfix("/custom_dlc1/sample1.txt", 0) == -1);

    AppContentMountPoint mountPointNoDir{};
    Require(sceAppContentAddcontMount(0, &labelNoDir, &mountPointNoDir) == ErrorNotFound);

    errno = EBUSY;
    Require(sceAppContentAddcontMount(0, &label0, reinterpret_cast<AppContentMountPoint*>(std::uintptr_t{0x10})) == ErrorParameter);
    Require(errno == EBUSY);
    Require(access_nid_postfix("/addcont0/sample.txt", 0) == -1);

    AppContentMountPoint mountPoint0{};
    Require(sceAppContentAddcontMount(0, &label0, &mountPoint0) == 0);
    Require(std::strcmp(mountPoint0.data, "/addcont0") == 0);
    Require(access_nid_postfix("/addcont0/sample.txt", 0) == 0);

    AppContentMountPoint busyMount{};
    Require(sceAppContentAddcontMount(0, &label0, &busyMount) == ErrorBusy);

    AppContentMountPoint mountPoint1{};
    Require(sceAppContentAddcontMount(0, &label1, &mountPoint1) == 0);
    Require(std::strcmp(mountPoint1.data, "/custom_dlc1") == 0);
    Require(access_nid_postfix("/custom_dlc1/sample1.txt", 0) == 0);

    Require(sceAppContentAddcontMount(0, &unlisted, &busyMount) == ErrorNotFound);

    Require(sceAppContentAddcontUnmount(&mountPoint0) == 0);
    Require(access_nid_postfix("/addcont0/sample.txt", 0) == -1);
    Require(sceAppContentAddcontUnmount(&mountPoint0) == ErrorNotFound);

    Require(sceAppContentAddcontUnmount(&mountPoint1) == 0);
    Require(access_nid_postfix("/custom_dlc1/sample1.txt", 0) == -1);
    Require(sceAppContentAddcontUnmount(&mountPoint1) == ErrorNotFound);

    AppContentMountPoint idMount{};
    Require(sceAppContentAddcontMountByEntitlemetId("ADDON00000000001", &idMount) == 0);
    Require(std::strcmp(idMount.data, "/addcont0") == 0);
    Require(access_nid_postfix("/addcont0/sample.txt", 0) == 0);
    Require(sceAppContentAddcontMount(0, &label0, &busyMount) == ErrorBusy);
    Require(sceAppContentAddcontMountByEntitlemetId("ADDON00000000001", &busyMount) == ErrorBusy);
    Require(sceAppContentAddcontUnmount(&idMount) == 0);
    Require(access_nid_postfix("/addcont0/sample.txt", 0) == -1);
    Require(sceAppContentAddcontMountByEntitlemetId("ADDONNODIR000001", &idMount) == ErrorNotFound);
    Require(sceAppContentAddcontMountByEntitlemetId("UNLISTED00000001", &idMount) == ErrorNotFound);
    errno = EBUSY;
    Require(sceAppContentAddcontMountByEntitlemetId(reinterpret_cast<const char*>(std::uintptr_t{0x10}), &idMount) == ErrorParameter);
    Require(sceAppContentAddcontMountByEntitlemetId("ADDON00000000001", reinterpret_cast<AppContentMountPoint*>(std::uintptr_t{0x10})) == ErrorParameter);
    Require(errno == EBUSY);

    std::uint32_t playable = 9;
    Require(sceAppContentGetPlayableStatus(0, &label1, &playable) == 0);
    Require(playable == 1);
    playable = 9;
    Require(sceAppContentGetPlayableStatus(0, &unlisted, &playable) == ErrorNotFound);
    Require(playable == 9);
    errno = EBUSY;
    Require(sceAppContentGetPlayableStatus(0, &label1, reinterpret_cast<std::uint32_t*>(std::uintptr_t{0x10})) == ErrorParameter);
    Require(errno == EBUSY);

    std::uint64_t progress[2]{};
    Require(sceAppContentGetAddcontDownloadProgress(0, &label1, progress) == 0);
    Require(progress[0] == 1 && progress[1] == 1);
    progress[0] = 7;
    progress[1] = 3;
    Require(sceAppContentGetAddcontDownloadProgress(0, &unlisted, progress) == ErrorNotFound);
    Require(progress[0] == 7 && progress[1] == 3);
    errno = EBUSY;
    Require(sceAppContentGetAddcontDownloadProgress(0, &label1, reinterpret_cast<void*>(std::uintptr_t{0x10})) == ErrorParameter);
    Require(errno == EBUSY);

    Require(sceAppContentGetAddcontInfoByEntitlementId("UP0000-PPSA00000_00-ADDCONT000000001", &info) == ErrorDrmNoEntitlement);

    AppContentAddcontInfo byId{};
    Require(sceAppContentGetAddcontInfoByEntitlementId("ADDON00000000002", &byId) == 0);
    Require(std::strcmp(byId.entitlement_label.data, "ADDON00000000002") == 0);
    Require(byId.status == 4);
    Require(sceAppContentGetAddcontInfoByEntitlementId("UNLISTED00000001", &byId) == ErrorDrmNoEntitlement);
    Require(sceAppContentGetAddcontInfoByEntitlementId("ADDON00000000002X", &byId) == ErrorDrmNoEntitlement);
    errno = EBUSY;
    Require(sceAppContentGetAddcontInfoByEntitlementId(reinterpret_cast<const char*>(std::uintptr_t{0x10}), &byId) == ErrorParameter);
    Require(sceAppContentGetAddcontInfoByEntitlementId("ADDON00000000002", reinterpret_cast<AppContentAddcontInfo*>(std::uintptr_t{0x10})) == ErrorParameter);
    Require(errno == EBUSY);
    uint32_t iroHits = 0x5a5a5a5a;
    Require(sceAppContentGetAddcontInfoListByIroTag(1, nullptr, 0, &iroHits) == 0);
    Require(iroHits == 0);

    std::filesystem::current_path(original);
    std::filesystem::remove_all(root);

    CheckEntitlementsIni();
    return 0;
}
