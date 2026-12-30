#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/DirectMemory/DirectMemory.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestErrno.hpp"
#include "SceTypes.hpp"
#include "tests/CommandLineArgument.hpp"
#include <cerrno>
#include <chrono>
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

static void Require(bool value) { if (!value) std::abort(); }

template<typename TCall>
static bool Faults(TCall call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::string_view(error.what()).find("faults on") != std::string_view::npos;
    }
    return false;
}

struct AppInfo {
    std::uint32_t appId;
    std::uint64_t unknown1;
    char titleId[14];
    char unknown2[0x3c];
};

static void WriteParamSfo(const std::filesystem::path& path) {
    const char title[] = "Example";
    const char titleId[] = "CUSA00000";
    const char keys[16] = "TITLE\0TITLE_ID";
    unsigned char bytes[86] = {0, 'P', 'S', 'F', 1, 1, 0, 0, 52, 0, 0, 0, 68, 0, 0, 0, 2, 0, 0, 0,
                               0, 0, 4, 2, 8, 0, 0, 0, 8, 0, 0, 0, 0, 0, 0, 0,
                               6, 0, 4, 2, 10, 0, 0, 0, 10, 0, 0, 0, 8, 0, 0, 0};
    std::memcpy(bytes + 52, keys, sizeof(keys));
    std::memcpy(bytes + 68, title, sizeof(title));
    std::memcpy(bytes + 76, titleId, sizeof(titleId));
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes), sizeof(bytes));
}

static int RunSelf(const std::filesystem::path& program, std::string_view mode, const std::filesystem::path& directory) {
#ifdef _WIN32
    const std::wstring arguments = L"\"" + program.native() + L"\" " + std::filesystem::path(std::string(mode)).native() + L" \"" + directory.native() + L"\"";
    return _wsystem((L"\"" + arguments + L"\"").c_str());
#else
    return std::system(("\"" + program.string() + "\" " + std::string(mode) + " \"" + directory.string() + "\"").c_str());
#endif
}

static std::filesystem::path EnterTemporaryRoot(std::string_view name) {
    auto root = std::filesystem::temp_directory_path() / (std::string(name) + std::to_string(getpid_nid_postfix()));
    root += u8"_\u00e9\u6e2c";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    std::filesystem::current_path(root);
    return root;
}

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--without-param-json") {
        std::filesystem::current_path(ArgumentPath(argv, 2));
        AppInfo info;
        std::memset(&info, 0x5a, sizeof(info));
        *__error_nid_postfix() = 71;
        Require(sceKernelGetAppInfo(getpid_nid_postfix(), &info) == 0);
        Require(*__error_nid_postfix() == 71);
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(&info);
        for (std::size_t index = 0; index < 0x58; ++index) {
            if (index >= 0x50 && index < 0x54) continue;
            Require(bytes[index] == 0);
        }
        std::uint32_t marker = 0;
        std::memcpy(&marker, bytes + 0x50, sizeof(marker));
        Require(marker == 0xffffffffu);
        for (std::size_t index = 0x58; index < sizeof(info); ++index) Require(bytes[index] == 0x5a);
        return 0;
    }
    if (argc == 3 && std::string_view(argv[1]) == "--with-param-sfo") {
        std::filesystem::current_path(ArgumentPath(argv, 2));
        AppInfo info{};
        Require(sceKernelGetAppInfo(getpid_nid_postfix(), &info) == 0);
        Require(std::strcmp(info.titleId, "CUSA00000") == 0);
        return 0;
    }
    const auto previous = std::filesystem::current_path();
    const auto root = EnterTemporaryRoot("guest_app_info_");
    std::filesystem::create_directories(root / "app0" / "sce_sys");
    WriteParamSfo(root / "app0" / "sce_sys" / "param.sfo");
    std::ofstream(root / "app0" / "sce_sys" / "param.json") << "{\n  \"contentId\": \"IV0000-PPSA97358_00-XPSEMU0000000000\",\n  \"localizedParameters\": {\"defaultLanguage\": \"en-US\", \"en-US\": {\"titleName\": \"XPSemu\"}},\n  \"titleId\": \"PPSA97358\",\n  \"attribute3\": 138806336\n}\n";
    AppInfo info;
    std::memset(&info, 0x5a, sizeof(info));
    const int self = getpid_nid_postfix();
    *__error_nid_postfix() = 71;
    Require(sceKernelGetAppInfo(self, &info) == 0);
    Require(*__error_nid_postfix() == 71);
    Require(info.appId == 1);
    Require(std::strcmp(info.titleId, "PPSA97358") == 0);
    Require(info.unknown1 == 0);
    std::uint32_t attribute3 = 0;
    std::memcpy(&attribute3, reinterpret_cast<const std::uint8_t*>(&info) + 0x4c, sizeof(attribute3));
    Require(attribute3 == 0x08460440u);
    Require(static_cast<std::uint8_t>(info.unknown2[0x3a]) == 0x5a);
    std::uint8_t wide[0x100];
    std::memset(wide, 0xff, sizeof(wide));
    Require(sceKernelGetAppInfo(self, wide) == 0);
    std::uint8_t expected[0x100];
    std::memset(expected, 0xff, sizeof(expected));
    std::memset(expected, 0, 0x58);
    const std::uint32_t appId = 1;
    std::memcpy(expected, &appId, sizeof(appId));
    std::memcpy(expected + 0x10, "PPSA97358", 10);
    const std::uint32_t expectedAttribute3 = 0x08460440u;
    std::memcpy(expected + 0x4c, &expectedAttribute3, sizeof(expectedAttribute3));
    std::memset(expected + 0x50, 0xff, 4);
    Require(std::memcmp(wide, expected, sizeof(wide)) == 0);
    std::memset(wide, 0xff, sizeof(wide));
    *__error_nid_postfix() = 71;
    Require(sceKernelGetAppInfo(-1, wide) == 0);
    Require(*__error_nid_postfix() == 71);
    Require(std::memcmp(wide, expected, sizeof(wide)) == 0);
    Require(sceKernelGetAppInfo(-1, nullptr) == 0);
    std::memset(wide, 0xff, sizeof(wide));
    Require(sceKernelGetAppInfo(0, wide) == 0);
    std::memset(expected, 0xff, sizeof(expected));
    std::memset(expected, 0, 0x58);
    std::memset(expected + 0x50, 0xff, 4);
    Require(std::memcmp(wide, expected, sizeof(wide)) == 0);
    const int parent = getppid_nid_postfix();
    const auto modeled = [&](int pid) {
        if (pid == self || pid == parent || pid == 0 || pid == -1) return true;
        for (const int known : {1, 50, 2, 3, 4, 5, 10}) {
            if (pid == known) return true;
        }
        return false;
    };
    std::uint8_t generic[0x100];
    std::memset(generic, 0x5a, sizeof(generic));
    std::memset(generic, 0, 0x58);
    std::memset(generic + 0x50, 0xff, 4);
    const auto checkOther = [&](int pid) {
        std::uint8_t record[0x100];
        std::memset(record, 0x5a, sizeof(record));
        *__error_nid_postfix() = 71;
        Require(sceKernelGetAppInfo(pid, record) == 0);
        Require(*__error_nid_postfix() == 71);
        Require(std::memcmp(record, generic, sizeof(record)) == 0);
        Require(sceKernelGetAppInfo(pid, nullptr) == 0);
    };
    for (const int pid : {1, 50, 2, 3, 4, 5, 10}) {
        if (pid != self && pid != parent) checkOther(pid);
    }
    if (parent > 0 && parent != self && parent != 0) checkOther(parent);
    if (parent > 0 && parent != self && parent != 0 && parent != -1) {
        errno = 71;
        Require(sceKernelGetAppInfo(parent, reinterpret_cast<void*>(0x10)) == SCE_KERNEL_ERROR_EFAULT);
        Require(errno == 71);
    }
    int nonexistentChecked = 0;
    std::vector<int> nonexistent{77777, 999999, INT_MAX, INT_MIN, -2, -7};
    if (self < INT_MAX - 1) nonexistent.push_back(self + 1);
    if (self < INT_MAX - 2) nonexistent.push_back(self + 2);
    for (const int pid : nonexistent) {
        if (modeled(pid)) continue;
        std::uint8_t record[0x100];
        std::memset(record, 0x5a, sizeof(record));
        *__error_nid_postfix() = 0;
        Require(sceKernelGetAppInfo(pid, record) == SCE_KERNEL_ERROR_ESRCH);
        Require(*__error_nid_postfix() == 3);
        for (const std::uint8_t byte : record) Require(byte == 0x5a);
        *__error_nid_postfix() = 0;
        Require(sceKernelGetAppInfo(pid, nullptr) == SCE_KERNEL_ERROR_ESRCH);
        Require(*__error_nid_postfix() == 3);
        ++nonexistentChecked;
    }
    Require(nonexistentChecked > 0);
    Require(sceKernelGetAppInfo(self, nullptr) == 0);
    Require(sceKernelGetAppInfo(0, nullptr) == 0);
    errno = 71;
    Require(sceKernelGetAppInfo(self, reinterpret_cast<void*>(0x10)) == SCE_KERNEL_ERROR_EFAULT);
    Require(errno == 71);
    errno = 71;
    Require(sceKernelGetAppInfo(0, reinterpret_cast<void*>(0x10)) == SCE_KERNEL_ERROR_EFAULT);
    Require(errno == 71);
    std::filesystem::current_path(previous);
    std::filesystem::remove_all(root);
    auto empty = std::filesystem::temp_directory_path() / ("guest_app_info_empty_" + std::to_string(self));
    empty += u8"_\u00e9\u6e2c";
    std::filesystem::remove_all(empty);
    std::filesystem::create_directories(empty);
    Require(RunSelf(ArgumentPath(argv, 0), "--without-param-json", empty) == 0);
    std::filesystem::remove_all(empty);
    auto sfo = std::filesystem::temp_directory_path() / ("guest_app_info_sfo_" + std::to_string(self));
    sfo += u8"_\u00e9\u6e2c";
    std::filesystem::remove_all(sfo);
    std::filesystem::create_directories(sfo / "app0" / "sce_sys");
    WriteParamSfo(sfo / "app0" / "sce_sys" / "param.sfo");
    Require(RunSelf(ArgumentPath(argv, 0), "--with-param-sfo", sfo) == 0);
    std::filesystem::remove_all(sfo);

    Require(sceKernelUuidCreate(nullptr) == SCE_KERNEL_ERROR_EINVAL);
    *__error_nid_postfix() = 77;
    Require(sceKernelUuidCreate(reinterpret_cast<std::uint32_t*>(0x10)) == SCE_KERNEL_ERROR_EFAULT);
    Require(*__error_nid_postfix() == 14);
    const auto hostTime = [] {
        return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch()).count() / 100) + 12219292800ull * 10000000ull;
    };
    std::uint32_t first[4]{};
    std::uint32_t second[4]{};
    const std::uint64_t timeBefore = hostTime();
    *__error_nid_postfix() = 77;
    Require(sceKernelUuidCreate(first) == 0 && sceKernelUuidCreate(second) == 0);
    Require(*__error_nid_postfix() == 77);
    const std::uint64_t timeAfter = hostTime();
    for (const std::uint32_t* uuid : {first, second}) Require((uuid[1] >> 28) == 1u && (uuid[2] & 0xc0u) == 0x80u);
    Require(std::memcmp(first, second, sizeof(first)) != 0);
    const auto uuidTime = [](const std::uint32_t* uuid) {
        return (static_cast<std::uint64_t>((uuid[1] >> 16) & 0x0fffu) << 48) | (static_cast<std::uint64_t>(uuid[1] & 0xffffu) << 32) | uuid[0];
    };
    Require(uuidTime(first) + 10000000ull >= timeBefore && uuidTime(first) <= timeAfter + 10000000ull);
    std::uint32_t lastUuid[4]{};
    Require(sceKernelUuidCreate(lastUuid) == 0);
    for (int i = 0; i < 1000; ++i) {
        std::uint32_t nextUuid[4]{};
        Require(sceKernelUuidCreate(nextUuid) == 0);
        Require(uuidTime(nextUuid) > uuidTime(lastUuid));
        Require((nextUuid[1] >> 28) == 1u && (nextUuid[2] & 0xc0u) == 0x80u);
        Require(((nextUuid[2] >> 16) & 1u) == 1u);
        Require((nextUuid[2] & 0xffffff3fu) == (lastUuid[2] & 0xffffff3fu) && nextUuid[3] == lastUuid[3]);
        std::memcpy(lastUuid, nextUuid, sizeof(lastUuid));
    }

    Require(sceKernelCreateUuidV4(nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Require(Faults([] { sceKernelCreateUuidV4(reinterpret_cast<std::uint8_t*>(0x10)); }));
    std::uint8_t third[16]{};
    std::uint8_t fourth[16]{};
    Require(sceKernelCreateUuidV4(third) == 0 && sceKernelCreateUuidV4(fourth) == 0);
    for (const std::uint8_t* uuid : {third, fourth}) Require((uuid[6] >> 4) == 4u && (uuid[8] & 0xc0u) == 0x80u);
    Require(std::memcmp(third, fourth, sizeof(third)) != 0);

    int jitFd = -1;
    Require(sceKernelJitCreateSharedMemory("", 16384, 0x7, &jitFd) == 0);
    Require(jitFd >= 0);
    Require(IsJitSharedMemory(jitFd));
    DuplicateJitSharedMemory(jitFd, jitFd);
    Require(IsJitSharedMemory(jitFd));
    void* mapped = nullptr;
    Require(sceKernelJitMapSharedMemory(jitFd, 0x3, &mapped) == 0);
    Require(mapped != nullptr);
    sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), 16384);
    Require(dup2_nid_postfix(jitFd, jitFd) == jitFd);
    Require(IsJitSharedMemory(jitFd));
    DuplicateJitSharedMemory(-1, jitFd);
    Require(!IsJitSharedMemory(jitFd));
    Require(close_nid_postfix(jitFd) == 0);
}
