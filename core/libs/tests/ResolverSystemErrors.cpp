#include "prx/libScePosixForWebKit/include/Api.hpp"
#include "prx/libScePosixForWebKit/GuestResolver.hpp"
#include "prx/libc/include/General.hpp"
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <netdb.h>
#include <sys/socket.h>

namespace {
int hostResult = EAI_SYSTEM;
int hostError = EMFILE;
int calls = 0;
int nameLookups = 0;
int copyError = 0;

void Require(bool condition, const char* operation, int result, int expectedResult, int expectedError) {
    if (condition) return;
    std::fprintf(stderr, "%s: result %d (expected %d), errno %d (expected %d)\n",
                 operation, result, expectedResult, errno, expectedError);
    std::abort();
}

int Fail() {
    ++calls;
    if (hostResult == EAI_SYSTEM) errno = hostError;
    return hostResult;
}
}

extern "C" int __wrap_getaddrinfo(const char*, const char*, const addrinfo*, addrinfo**) {
    return Fail();
}

extern "C" int __wrap_getnameinfo(const sockaddr*, socklen_t, char*, socklen_t, char*, socklen_t, int flags) {
    if (!(flags & NI_NUMERICHOST)) ++nameLookups;
    return Fail();
}

extern "C" bool GuestCopyOut_nid_no_patch(void* destination, const void* source, std::size_t bytes) {
    std::memcpy(destination, source, bytes);
    return true;
}

extern "C" bool GuestCopyIn_nid_no_patch(void* destination, const void* source, std::size_t bytes) {
    std::memcpy(destination, source, bytes);
    return true;
}

extern "C" bool GuestWritable_nid_no_patch(void*, std::size_t) {
    return true;
}

extern "C" [[noreturn]] void GuestFaultAt_nid_no_patch(const char*, const char*, int) {
    std::abort();
}

extern "C" int CopyGuestString_nid_no_patch(const char* source, std::size_t maximum, std::string& destination) {
    if (copyError != 0) {
        errno = EINVAL;
        return copyError;
    }
    const auto length = strnlen(source, maximum);
    if (length == maximum) return 63;
    destination.assign(source, length);
    return 0;
}

static void CheckNumericHostPolicy() {
    hostResult = EAI_NONAME;
    const auto check = [](const auto& address, int expectedLookups) {
        char host[64]{};
        nameLookups = 0;
        errno = 77;
        const int result = getnameinfo_nid_postfix(address.data(), address.size(), host, sizeof(host), nullptr, 0, 0);
        Require(result == 8 && errno == 77, "getnameinfo", result, 8, 77);
        Require(nameLookups == expectedLookups, "getnameinfo reverse lookups", nameLookups, expectedLookups, 77);
    };
    std::array<unsigned char, 16> v4{16, 2};
    for (const int first : {0, 224, 239, 240, 255}) {
        v4[4] = first;
        check(v4, 0);
    }
    for (const int first : {1, 127, 223}) {
        v4[4] = first;
        check(v4, 1);
    }
    std::array<unsigned char, 28> v6{28, 28};
    check(v6, 0);
    v6[23] = 1;
    check(v6, 1);
    v6[20] = 127;
    check(v6, 0);
    v6[18] = v6[19] = 0xff;
    check(v6, 1);
    v6[8] = 0xfe;
    for (const int second : {0x7f, 0x80, 0xbf, 0xc0}) {
        v6[9] = second;
        check(v6, second == 0x80 || second == 0xbf ? 0 : 1);
    }
    v6[8] = 0xff;
    check(v6, 0);
}

int main() {
    CheckNumericHostPolicy();
    struct Scenario {
        int hostResult;
        int hostError;
        int guestResult;
        int guestError;
    };
    const Scenario scenarios[]{
        {EAI_SYSTEM, EMFILE, 11, 24},
        {EAI_SYSTEM, EAGAIN, 11, 35},
        {EAI_SYSTEM, ELOOP, 11, 62},
        {EAI_SYSTEM, ENOMEM, 11, 12},
        {EAI_SYSTEM, EACCES, 11, 13},
        {EAI_SYSTEM, ECONNREFUSED, 11, 61},
        {EAI_SYSTEM, ENETUNREACH, 11, 51},
        {EAI_SYSTEM, ETIMEDOUT, 11, 60},
        {EAI_SYSTEM, EOVERFLOW, 11, 84},
        {EAI_AGAIN, 0, 2, 77},
        {EAI_FAIL, 0, 4, 77},
        {EAI_NONAME, 0, 8, 77},
        {EAI_ADDRFAMILY, 0, 8, 77},
        {EAI_NODATA, 0, 8, 77},
    };
    const std::array<unsigned char, 16> address{16, 2, 0, 80, 127, 0, 0, 1};
    for (const auto& scenario : scenarios) {
        hostResult = scenario.hostResult;
        hostError = scenario.hostError;
        auto* output = reinterpret_cast<GuestResolver::AddressInfo*>(std::uintptr_t{1});
        int before = calls;
        errno = 77;
        int result = getaddrinfo_nid_postfix("127.0.0.1", "80", nullptr, &output);
        Require(result == scenario.guestResult && errno == scenario.guestError && !output && calls == before + 1,
                "getaddrinfo", result, scenario.guestResult, scenario.guestError);
        std::array<char, 64> host;
        std::array<char, 64> service;
        host.fill('H');
        service.fill('S');
        const auto originalHost = host;
        const auto originalService = service;
        before = calls;
        errno = 77;
        result = getnameinfo_nid_postfix(address.data(), address.size(), host.data(), host.size(),
                                       service.data(), service.size(), 2 | 8);
        Require(result == scenario.guestResult && errno == scenario.guestError && calls == before + 1 &&
                host == originalHost && service == originalService,
                "getnameinfo", result, scenario.guestResult, scenario.guestError);
    }
    for (const int error : {12, 14, 63}) {
        copyError = error;
        auto* output = reinterpret_cast<GuestResolver::AddressInfo*>(std::uintptr_t{1});
        const int before = calls;
        errno = 77;
        const int expected = error == 12 ? 6 : 4;
        const int result = getaddrinfo_nid_postfix("127.0.0.1", "80", nullptr, &output);
        Require(result == expected && errno == 77 && !output && calls == before,
                "getaddrinfo string copy", result, expected, 77);
    }
    std::printf("%zu resolver error cases passed\n", std::size(scenarios) * 2 + 3);
}
