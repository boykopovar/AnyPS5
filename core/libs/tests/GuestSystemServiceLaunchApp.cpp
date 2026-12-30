#include "prx/libSceSystemService/include/SystemService.hpp"
#include "prx/libSceSystemService/SystemService.hpp"
#include "SceTypes.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

namespace {

constexpr int GameProcess = static_cast<int>(0x8094000Fu);
constexpr const char* RunningTitle = "PPSA00000";

struct LaunchAppParam {
    std::uint32_t size;
    std::uint32_t userId;
    std::uint32_t appOpt;
    std::uint32_t reserved;
    std::uint64_t crashReport;
    std::uint32_t checkFlag;
    std::uint32_t reserved2;
};

static_assert(sizeof(LaunchAppParam) == 0x20);
static_assert(offsetof(LaunchAppParam, size) == 0);
static_assert(offsetof(LaunchAppParam, crashReport) == 0x10);
static_assert(offsetof(LaunchAppParam, checkFlag) == 0x18);

void Require(bool value) { if (!value) std::abort(); }

template<typename TCall>
bool Throws(TCall call) {
    try {
        static_cast<void>(call());
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

void CheckTitleIds() {
    const char* const malformed[] = {nullptr, "", "PPSA0000", "PPSA000000", "PPSA00000 ", " PPSA00000"};
    for (const char* titleId : malformed) {
        errno = 71;
        Require(Throws([&] { return sceSystemServiceLaunchApp(titleId, nullptr, nullptr); }));
        Require(errno == 71);
    }
    char unterminated[10];
    std::memset(unterminated, 'A', sizeof(unterminated));
    errno = 71;
    Require(Throws([&] { return sceSystemServiceLaunchApp(unterminated, nullptr, nullptr); }));
    Require(errno == 71);
    errno = 71;
    Require(Throws([] { return sceSystemServiceLaunchApp(reinterpret_cast<const char*>(0x10), nullptr, nullptr); }));
    Require(errno == 71);
    errno = 71;
    Require(sceSystemServiceLaunchApp("PPSA00001", nullptr, nullptr) == GameProcess);
    Require(errno == 71);
    errno = 71;
    Require(sceSystemServiceLaunchApp("PPSA99109", nullptr, nullptr) == GameProcess);
    Require(errno == 71);
    errno = 71;
    Require(sceSystemServiceLaunchApp("PPSA99110", nullptr, nullptr) == GameProcess);
    Require(errno == 71);
    LaunchAppParam param{};
    param.size = sizeof(param);
    const char* arguments[] = {"--backup", nullptr};
    errno = 71;
    Require(Throws([&] { return sceSystemServiceLaunchApp(RunningTitle, nullptr, nullptr); }));
    Require(errno == 71);
    errno = 71;
    Require(Throws([&] { return sceSystemServiceLaunchApp(RunningTitle, arguments, &param); }));
    Require(errno == 71);
}

void CheckArguments() {
    errno = 71;
    Require(sceSystemServiceLaunchApp("PPSA00001", nullptr, nullptr) == GameProcess);
    Require(errno == 71);
    const char* empty[] = {nullptr};
    errno = 71;
    Require(sceSystemServiceLaunchApp("PPSA00001", empty, nullptr) == GameProcess);
    Require(errno == 71);
    const char* arguments[] = {"--backup", "", "value", nullptr};
    errno = 71;
    Require(sceSystemServiceLaunchApp("PPSA00001", arguments, nullptr) == GameProcess);
    Require(errno == 71);
    Require(std::strcmp(arguments[0], "--backup") == 0 && arguments[1][0] == '\0' && std::strcmp(arguments[2], "value") == 0 && arguments[3] == nullptr);
    errno = 71;
    Require(Throws([] { return sceSystemServiceLaunchApp("PPSA00001", reinterpret_cast<const char* const*>(0x10), nullptr); }));
    Require(errno == 71);
    const char* unreadable[] = {reinterpret_cast<const char*>(0x10), nullptr};
    errno = 71;
    Require(Throws([&] { return sceSystemServiceLaunchApp("PPSA00001", unreadable, nullptr); }));
    Require(errno == 71);
    const std::string longest(0xFFF, 'a');
    const char* longestArguments[] = {longest.c_str(), nullptr};
    errno = 71;
    Require(sceSystemServiceLaunchApp("PPSA00001", longestArguments, nullptr) == GameProcess);
    Require(errno == 71);
    const std::string tooLong(0x1000, 'a');
    const char* tooLongArguments[] = {tooLong.c_str(), nullptr};
    errno = 71;
    Require(Throws([&] { return sceSystemServiceLaunchApp("PPSA00001", tooLongArguments, nullptr); }));
    Require(errno == 71);
}

void CheckContext() {
    LaunchAppParam param{};
    param.size = sizeof(param);
    param.userId = 0x10000000u;
    param.appOpt = 7;
    param.crashReport = 0x1122334455667788ull;
    param.checkFlag = 3;
    const LaunchAppParam expected = param;
    errno = 71;
    Require(sceSystemServiceLaunchApp("PPSA00001", nullptr, &param) == GameProcess);
    Require(errno == 71);
    Require(std::memcmp(&param, &expected, sizeof(param)) == 0);
    const char* arguments[] = {"--backup", nullptr};
    errno = 71;
    Require(sceSystemServiceLaunchApp("PPSA00001", arguments, &param) == GameProcess);
    Require(errno == 71);
    Require(std::memcmp(&param, &expected, sizeof(param)) == 0);
    for (const std::uint32_t size : {0u, 0x18u, 0x1Cu, 0x28u, 0xFFFFFFFFu}) {
        param.size = size;
        errno = 71;
        Require(Throws([&] { return sceSystemServiceLaunchApp("PPSA00001", nullptr, &param); }));
        Require(errno == 71);
    }
    param.size = sizeof(param);
    errno = 71;
    Require(Throws([] { return sceSystemServiceLaunchApp("PPSA00001", nullptr, reinterpret_cast<const void*>(0x10)); }));
    Require(errno == 71);
}

}

int main() {
    Require(sceSystemServiceGetAppId(RunningTitle) == SYSTEM_SERVICE_RUNNING_APP_ID);
    CheckTitleIds();
    CheckArguments();
    CheckContext();
    return 0;
}
