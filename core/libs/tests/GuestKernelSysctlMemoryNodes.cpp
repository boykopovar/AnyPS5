#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <string>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "assertion failed at line %u\n", static_cast<unsigned>(location.line()));
    std::abort();
}

template <class Read> void RequireAbsent(Read read) {
    std::uint64_t value = 0x5a5a5a5a5a5a5a5a;
    for (const std::size_t given : {sizeof(value), std::size_t{4}, std::size_t{0}}) {
        std::size_t length = given;
        *__error_nid_postfix() = 13;
        Require(read(&value, &length, nullptr, 0) == -1);
        Require(*__error_nid_postfix() == 2);
        Require(value == 0x5a5a5a5a5a5a5a5a && length == given);
    }

    std::size_t length = 77;
    *__error_nid_postfix() = 13;
    Require(read(nullptr, &length, nullptr, 0) == -1);
    Require(*__error_nid_postfix() == 2);
    Require(length == 77);

    *__error_nid_postfix() = 13;
    Require(read(nullptr, nullptr, nullptr, 0) == -1);
    Require(*__error_nid_postfix() == 2);

    const std::uint64_t written = 12345;
    length = sizeof(value);
    *__error_nid_postfix() = 13;
    Require(read(&value, &length, &written, sizeof(written)) == -1);
    Require(*__error_nid_postfix() == 1);
    Require(value == 0x5a5a5a5a5a5a5a5a && length == sizeof(value));
}

void CheckAbsentMemorySysctl(const char* name, int number) {
    int mib[4] = {};
    std::size_t mibLen = 4;
    Require(sysctlnametomib_nid_postfix(name, mib, &mibLen) == 0);
    Require(mibLen == 2);
    Require(mib[0] == 6 && mib[1] == number);

    mibLen = 1;
    *__error_nid_postfix() = 0;
    Require(sysctlnametomib_nid_postfix(name, mib, &mibLen) == -1);
    Require(*__error_nid_postfix() == 12);

    const std::string dotted = std::string(name) + '.';
    mibLen = 4;
    Require(sysctlnametomib_nid_postfix(dotted.c_str(), mib, &mibLen) == 0);
    Require(mibLen == 2);
    Require(mib[0] == 6 && mib[1] == number);

    RequireAbsent([&](auto... arguments) { return sysctlbyname_nid_postfix(name, arguments...); });
    RequireAbsent([&](auto... arguments) { return sysctlbyname_nid_postfix(dotted.c_str(), arguments...); });
    RequireAbsent([&](auto... arguments) { return sysctl_nid_postfix(mib, 2, arguments...); });

    std::uint64_t value = 0;
    std::size_t length = sizeof(value);
    *__error_nid_postfix() = 0;
    Require(sysctl_nid_postfix(mib, 1, &value, &length, nullptr, 0) == -1);
    Require(*__error_nid_postfix() == 22);

    *__error_nid_postfix() = 0;
    Require(sysctl_nid_postfix(mib, 25, &value, &length, nullptr, 0) == -1);
    Require(*__error_nid_postfix() == 22);
}

void CheckVmOvercommitSysctl() {
    int mib[4] = {};
    std::size_t mibLen = 4;
    *__error_nid_postfix() = 77;
    Require(sysctlnametomib_nid_postfix("vm.overcommit", mib, &mibLen) == -1);
    Require(*__error_nid_postfix() == 2);
    Require(mibLen == 4);

    std::size_t length = 77;
    *__error_nid_postfix() = 13;
    Require(sysctlbyname_nid_postfix("vm.overcommit", nullptr, &length, nullptr, 0) == -1);
    Require(*__error_nid_postfix() == 2);
    Require(length == 77);

    int value = 0x5a5a5a5a;
    length = sizeof(value);
    *__error_nid_postfix() = 13;
    Require(sysctlbyname_nid_postfix("vm.overcommit", &value, &length, nullptr, 0) == -1);
    Require(*__error_nid_postfix() == 2);
    Require(value == 0x5a5a5a5a && length == sizeof(value));

    value = 0x5a5a5a5a;
    length = sizeof(value);
    Require(sysctlbyname_nid_postfix("vm.overcommit.", &value, &length, nullptr, 0) == -1);
    Require(*__error_nid_postfix() == 2);
    Require(value == 0x5a5a5a5a && length == sizeof(value));

    unsigned char bytes[4] = {0xaa, 0xaa, 0xaa, 0xaa};
    length = 2;
    *__error_nid_postfix() = 13;
    Require(sysctlbyname_nid_postfix("vm.overcommit", bytes, &length, nullptr, 0) == -1);
    Require(*__error_nid_postfix() == 2);
    Require(length == 2 && bytes[0] == 0xaa && bytes[1] == 0xaa && bytes[2] == 0xaa && bytes[3] == 0xaa);

    int written = 1;
    value = 0x5a5a5a5a;
    length = sizeof(value);
    *__error_nid_postfix() = 13;
    Require(sysctlbyname_nid_postfix("vm.overcommit", &value, &length, &written, sizeof(written)) == -1);
    Require(*__error_nid_postfix() == 2);
    Require(value == 0x5a5a5a5a && length == sizeof(value));

    *__error_nid_postfix() = 13;
    Require(sysctlbyname_nid_postfix("vm.overcommit", nullptr, nullptr, nullptr, 0) == -1);
    Require(*__error_nid_postfix() == 2);

    length = sizeof(value);
    *__error_nid_postfix() = 0;
    Require(sysctlbyname_nid_postfix(nullptr, &value, &length, nullptr, 0) == -1);
    Require(*__error_nid_postfix() == 14);

    *__error_nid_postfix() = 0;
    Require(sysctlbyname_nid_postfix("hw", &value, &length, nullptr, 0) == -1);
    Require(*__error_nid_postfix() == 22);

    *__error_nid_postfix() = 0;
    Require(sysctlbyname_nid_postfix("vm", &value, &length, nullptr, 0) == -1);
    Require(*__error_nid_postfix() == 22);
}

} // namespace

int main() {
    CheckAbsentMemorySysctl("hw.physmem", 5);
    CheckAbsentMemorySysctl("hw.realmem", 12);
    CheckVmOvercommitSysctl();
    return 0;
}
