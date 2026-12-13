#include "prx/libSceSystemService/HostUrl.hpp"
#include "prx/libSceSystemService/include/SystemService.hpp"

#include <cstdint>
#include <cerrno>
#include <cstdlib>
#include <string_view>

namespace {

void Require(bool value) { if (!value) std::abort(); }

}

int main() {
    constexpr int shellCoreInvalidArgument = static_cast<int>(0x80e30005u);
    std::uint64_t freeSize = 0x1122334455667788ULL;
    std::uint64_t totalSize = 0x8877665544332211ULL;
    errno = 71;
    Require(sceShellCoreUtilGetFreeSizeOfUserPartition(&freeSize, reinterpret_cast<std::uint64_t*>(0x10)) == shellCoreInvalidArgument);
    Require(freeSize == 0x1122334455667788ULL);
    Require(errno == 71);
    Require(sceShellCoreUtilGetFreeSizeOfUserPartition(reinterpret_cast<std::uint64_t*>(0x10), &totalSize) == shellCoreInvalidArgument);
    Require(totalSize == 0x8877665544332211ULL);
    Require(errno == 71);
    Require(sceShellCoreUtilGetFreeSizeOfUserPartition(&freeSize, &totalSize) == 0);
    Require(errno == 71);
    Require(freeSize != 0 && totalSize != 0 && freeSize <= totalSize);
    Require(sceShellCoreUtilGetFreeSizeOfAvContentsTmp() != 0);

    std::intptr_t handle = 0;
    errno = 73;
    Require(sceShellCoreUtilActivateInit(3, reinterpret_cast<std::intptr_t*>(0x10)) == shellCoreInvalidArgument);
    Require(errno == 73);
    Require(sceShellCoreUtilActivateInit(3, &handle) == 0);
    Require(handle != 0);
    Require(errno == 73);
    std::int32_t status = 0x5A5A5A5A;
    std::int32_t result = 0x3C3C3C3C;
    Require(sceShellCoreUtilActivateGetStatus(handle, &status, reinterpret_cast<std::int32_t*>(0x10)) == shellCoreInvalidArgument);
    Require(status == 0x5A5A5A5A);
    Require(errno == 73);
    Require(sceShellCoreUtilActivateGetStatus(handle, reinterpret_cast<std::int32_t*>(0x10), &result) == shellCoreInvalidArgument);
    Require(result == 0x3C3C3C3C);
    Require(errno == 73);
    Require(sceShellCoreUtilActivateIsActivated(3, reinterpret_cast<bool*>(0x10)) == shellCoreInvalidArgument);
    Require(errno == 73);
    Require(sceShellCoreUtilActivateGetStatus(handle, &status, &result) == 0);
    Require(status == 2 && result == 0);
    Require(errno == 73);
    bool activated = false;
    Require(sceShellCoreUtilActivateIsActivated(3, &activated) == 0);
    Require(activated);
    Require(errno == 73);

    const std::string_view invalidIpv6Urls[] = {
        "http://[abc]/",
        "http://[:::]/",
        "http://[1::2::3]/",
        "http://[12345::1]/",
        "http://[1:2:3:4:5:6:7:8:9]/",
        "http://[1:2:3]/",
        "http://[:1]/",
        "http://[1:]/",
        "http://[::ffff:999.0.0.1]/",
        "http://[::ffff:01.0.0.1]/",
        "http://[1:2:3:4:5:6:7:1.2.3.4]/",
        "http://[1:2:3:4::5:6:7:8]/",
        "http://[1.2.3.4::1]/",
        "http://[::ffff:192.0.2]/",
        "http://[::ffff:1.2.3.4.5]/",
    };
    for (const std::string_view url : invalidIpv6Urls)
        Require(ValidateHostUrl(url) == HostUrlVerdict::BadAuthority);

    const std::string_view validIpv6Urls[] = {
        "http://[::1]/",
        "http://[::1]:8080/path",
        "https://[2001:db8::1]/",
        "http://[::ffff:192.0.2.1]/",
        "http://[1:2:3:4:5:6:192.0.2.1]/",
        "http://[1:2:3::5:6:7:8]/",
        "http://[::192.0.2.1]/",
        "http://[0:0:0:0:0:ffff:0.0.0.0]/",
        "http://[2001:0db8:85a3:0000:0000:8a2e:0370:7334]/",
    };
    for (const std::string_view url : validIpv6Urls)
        Require(ValidateHostUrl(url) == HostUrlVerdict::Ok);

    return 0;
}
