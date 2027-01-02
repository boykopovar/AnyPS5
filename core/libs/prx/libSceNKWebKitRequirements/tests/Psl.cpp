#include "prx/libSceNKWebKitRequirements/libSceNKWebKitRequirements.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "tests/GuardedBuffer.hpp"

#include <libpsl.h>

#include <cerrno>
#include <cstdint>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>
#if defined(__linux__)
#include <sys/mman.h>
#endif
#ifndef _WIN32
#include <arpa/inet.h>
#endif

namespace {

std::uintptr_t g_expectedHostWriteAddress = 0;
std::size_t g_expectedHostWriteHits = 0;

void ClobberErrnoHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_expectedHostWriteAddress && bytes == sizeof(FileStream)) ++g_expectedHostWriteHits;
    errno = EIO;
}

struct ScopedHostWriteHook {
    ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ClobberErrnoHostWriteHook);
    }
    ~ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    }
};

void AssertTrue(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "Assertion failed: %s\n", message);
        std::abort();
    }
}

void TestBuiltinMetadata() {
    const auto* psl = psl_builtin_nid_postfix();
    AssertTrue(psl != nullptr, "psl_builtin returned null");

    const char* version = psl_get_version_nid_postfix();
    AssertTrue(version != nullptr && std::strncmp(version, "0.21.5", 6) == 0, "psl_get_version mismatch");

    int verCheck = psl_check_version_number_nid_postfix(0x001505);
    AssertTrue(verCheck == 0x001505, "psl_check_version_number failed");
    AssertTrue(psl_check_version_number_nid_postfix(0x001000) == 0, "psl_check_version_number older version should return 0");

    int64_t fileTime = psl_builtin_file_time_nid_postfix();
    AssertTrue(fileTime >= 0, "psl_builtin_file_time negative");

    const char* fn = psl_builtin_filename_nid_postfix();
    AssertTrue(fn != nullptr, "psl_builtin_filename null");

    const char* sha = psl_builtin_sha1sum_nid_postfix();
    AssertTrue(sha != nullptr && std::strlen(sha) == 40 && std::strspn(sha, "0123456789abcdef") == 40, "psl_builtin_sha1sum should be 40 lowercase hex digits");

    const char* distFn = psl_dist_filename_nid_postfix();
    AssertTrue(distFn != nullptr && std::strcmp(distFn, "public_suffix_list.dat") == 0, "psl_dist_filename should be the configured PSL_DISTFILE");

    int outdated = psl_builtin_outdated_nid_postfix();
    AssertTrue(outdated == 0 || outdated == 1, "psl_builtin_outdated should be 0 or 1");

    int totalCount = psl_suffix_count_nid_postfix(psl);
    AssertTrue(totalCount > 1000, "psl_suffix_count unexpectedly small");

    int wildCount = psl_suffix_wildcard_count_nid_postfix(psl);
    AssertTrue(wildCount > 0, "the public suffix list has wildcard rules such as *.ck");

    int excCount = psl_suffix_exception_count_nid_postfix(psl);
    AssertTrue(excCount > 0, "the public suffix list has exception rules such as !www.ck");
}

void TestSuffixAndRegistrableDomain() {
    const auto* psl = psl_builtin_nid_postfix();
    AssertTrue(psl != nullptr, "psl_builtin returned null");

    AssertTrue(psl_is_public_suffix_nid_postfix(psl, "com") == 1, "'com' should be public suffix");
    AssertTrue(psl_is_public_suffix_nid_postfix(psl, "co.uk") == 1, "'co.uk' should be public suffix");
    AssertTrue(psl_is_public_suffix_nid_postfix(psl, "org") == 1, "'org' should be public suffix");
    AssertTrue(psl_is_public_suffix_nid_postfix(psl, "example.com") == 0, "'example.com' should not be public suffix");

    AssertTrue(psl_is_public_suffix2_nid_postfix(psl, "com", 1) == 1, "'com' should be public suffix type 1");
    AssertTrue(psl_is_public_suffix2_nid_postfix(psl, "example.com", 1) == 0, "'example.com' should not be public suffix type 1");

    const char* reg1 = psl_registrable_domain_nid_postfix(psl, "www.example.com");
    AssertTrue(reg1 != nullptr && std::strcmp(reg1, "example.com") == 0, "registrable domain of www.example.com mismatch");

    const char* reg2 = psl_registrable_domain_nid_postfix(psl, "sub.domain.co.uk");
    AssertTrue(reg2 != nullptr && std::strcmp(reg2, "domain.co.uk") == 0, "registrable domain of sub.domain.co.uk mismatch");

    const char* unreg1 = psl_unregistrable_domain_nid_postfix(psl, "www.example.com");
    AssertTrue(unreg1 != nullptr && std::strcmp(unreg1, "com") == 0, "unregistrable domain of www.example.com mismatch");

    AssertTrue(psl_is_cookie_domain_acceptable_nid_postfix(psl, "www.example.com", "example.com") == 1, "cookie domain example.com should be acceptable");
    AssertTrue(psl_is_cookie_domain_acceptable_nid_postfix(psl, "www.example.com", "com") == 0, "cookie domain com should not be acceptable");
    AssertTrue(psl_is_cookie_domain_acceptable_nid_postfix(psl, "www.example.com", "other.com") == 0, "cookie domain other.com should not be acceptable");

    AssertTrue(psl_is_cookie_domain_acceptable_nid_postfix(psl, "192.168.0.1", "192.168.0.1") == 1, "an IPv4 host should accept its own address");
    AssertTrue(psl_is_cookie_domain_acceptable_nid_postfix(psl, "192.168.0.1", "0.1") == 0, "an IPv4 host should reject a cookie domain that only ends it");
    AssertTrue(psl_is_cookie_domain_acceptable_nid_postfix(psl, "1.2.3", "2.3") == 1, "1.2.3 is a host name for inet_pton");
    AssertTrue(psl_is_cookie_domain_acceptable_nid_postfix(psl, "0x7f.0.0.1", "0.0.1") == 1, "0x7f.0.0.1 is a host name for inet_pton");

    const char* const names[][2]{{"WWW.Example.COM", "example.com"}, {"www.example.com", "EXAMPLE.COM"},
        {"www.example.com", "..example.com"}, {"remember.his.name", "his.name"}, {"forgot.his.name", "his.name"},
        {"sub.domain.co.uk", "domain.co.uk"}, {"example.com", "www.example.com"}, {"wwwexample.com", "example.com"}};
    for (const auto& name : names) {
        AssertTrue(psl_is_cookie_domain_acceptable_nid_postfix(psl, name[0], name[1]) == psl_is_cookie_domain_acceptable(psl_builtin(), name[0], name[1]),
            "psl_is_cookie_domain_acceptable should answer as libpsl for host names");
    }
    AssertTrue(psl_is_cookie_domain_acceptable_nid_postfix(psl, "WWW.Example.COM", "example.com") == 0, "libpsl compares names case-sensitively, as it expects lowercase input");
    errno = 37;
    AssertTrue(psl_is_cookie_domain_acceptable_nid_postfix(psl, reinterpret_cast<const char*>(0x10), "example.com") == 0, "an unreadable host should be rejected");
    AssertTrue(psl_is_cookie_domain_acceptable_nid_postfix(psl, "www.example.com", reinterpret_cast<const char*>(0x10)) == 0, "an unreadable cookie domain should be rejected");
    AssertTrue(errno == 37, "cookie domain checks should preserve errno");
}

void TestCookieDomainDifferential() {
    const auto* psl = psl_builtin_nid_postfix();
    const auto* nativePsl = psl_builtin();
    AssertTrue(psl != nullptr && nativePsl != nullptr, "psl_builtin returned null");

    const std::string label63(63, 'a');
    const std::string long255 = std::string(243, 'b') + ".example.com";
    const std::string long256 = std::string(244, 'b') + ".example.com";
    const std::string long512 = std::string(500, 'c') + ".example.com";
    const std::string long1023 = std::string(1011, 'd') + ".example.com";
    const std::string long1024 = std::string(1012, 'e') + ".example.com";

    const std::vector<std::pair<std::string, std::string>> pairs{
        {"", ""},
        {"", "."},
        {"", "..."},
        {"a.", ""},
        {"a.", "."},
        {"example.com", "example.com"},
        {"example.com", ".example.com"},
        {"example.com", "...example.com"},
        {"www.example.com", "example.com"},
        {"www.example.com", ".example.com"},
        {"www.example.com", "com"},
        {"a.b.c.example.co.uk", "example.co.uk"},
        {"a.b.c.example.co.uk", "co.uk"},
        {"foo.ck", "ck"},
        {"bar.foo.ck", "foo.ck"},
        {"www.ck", "www.ck"},
        {"sub.www.ck", "www.ck"},
        {"9.example.com", "example.com"},
        {"1234567890123456.com", "com"},
        {"1234567890123456.example.com", "example.com"},
        {"a:b.example.com", "example.com"},
        {label63 + ".example.com", "example.com"},
        {long255, "example.com"},
        {long255, long255},
        {long256, "example.com"},
        {long256, long256},
        {long512, "example.com"},
        {long1023, "example.com"},
        {long1023, long1023},
        {"sub." + long255, long255},
        {"sub." + long256, long256},
    };
    for (const auto& [host, cookie] : pairs) {
        const int expected = psl_is_cookie_domain_acceptable(nativePsl, host.c_str(), cookie.c_str());
        const int observed = psl_is_cookie_domain_acceptable_nid_postfix(psl, host.c_str(), cookie.c_str());
        AssertTrue(observed == expected, "differential cookie domain mismatch");
    }
    struct IpCookieCase {
        const char* host;
        const char* cookie;
        int expected;
        bool address;
    };
    const IpCookieCase ipCases[]{
        {"127.0.0.1", "127.0.0.1", 1, true},
        {"127.0.0.1", ".127.0.0.1", 1, true},
        {"127.0.0.1", "0.0.1", 0, true},
        {"255.255.255.255", "255.255", 0, true},
        {"256.0.0.1", "0.0.1", 1, false},
        {"01.2.3.4", "2.3.4", 1, false},
        {"::1", "::1", 1, true},
        {"::1", ".::1", 1, true},
        {"::ffff:192.168.0.1", "::ffff:192.168.0.1", 1, true},
        {"::ffff:192.168.0.1", "0.1", 0, true},
        {"::ffff:192.168.0.1", "168.0.1", 0, true},
        {"::ffff:1.2.3", "2.3", 1, false},
        {"ffff:ffff:ffff:ffff:ffff:ffff:255.255.255.255", "255.255", 0, true},
        {"ffff:ffff:ffff:ffff:ffff:ffff:255.255.255.255", "ffff:ffff:ffff:ffff:ffff:ffff:255.255.255.255", 1, true},
        {"0ffff:ffff:ffff:ffff:ffff:ffff:255.255.255.255", "255.255", 1, false},
    };
    for (const auto& ipCase : ipCases) {
        const int observed = psl_is_cookie_domain_acceptable_nid_postfix(psl, ipCase.host, ipCase.cookie);
        AssertTrue(observed == ipCase.expected, "IP cookie domain check mismatch");
#ifndef _WIN32
        in6_addr parsed{};
        const bool hostAddress = ::inet_pton(AF_INET, ipCase.host, &parsed) == 1 || ::inet_pton(AF_INET6, ipCase.host, &parsed) == 1;
        if (hostAddress == ipCase.address) {
            const int nativeExpected = psl_is_cookie_domain_acceptable(nativePsl, ipCase.host, ipCase.cookie);
            AssertTrue(nativeExpected == ipCase.expected, "native libpsl IP cookie domain check mismatch");
        }
#endif
    }
    AssertTrue(psl_is_cookie_domain_acceptable_nid_postfix(psl, long1024.c_str(), "example.com") == 0,
               "hostnames of 1024 bytes without terminator in window should be rejected");
    AssertTrue(psl_is_cookie_domain_acceptable_nid_postfix(psl, "www.example.com", long1024.c_str()) == 0,
               "cookie domains of 1024 bytes without terminator in window should be rejected");

    alignas(4096) char pages[8192]{};
    const std::string crossHost = "www.example.com";
    const std::string crossCookie = "example.com";
    for (std::size_t remain : {std::size_t{1}, std::size_t{5}, std::size_t{15}, std::size_t{16}, std::size_t{32}}) {
        char* hostPtr = pages + 4096 - remain;
        std::memcpy(hostPtr, crossHost.c_str(), crossHost.size() + 1);
        char* cookiePtr = pages + 4096 + 64;
        std::memcpy(cookiePtr, crossCookie.c_str(), crossCookie.size() + 1);
        AssertTrue(psl_is_cookie_domain_acceptable_nid_postfix(psl, hostPtr, cookiePtr) == 1,
                   "page-crossing host string should match");
        std::memcpy(pages + 4096 - remain, crossCookie.c_str(), crossCookie.size() + 1);
        AssertTrue(psl_is_cookie_domain_acceptable_nid_postfix(psl, crossHost.c_str(), pages + 4096 - remain) == 1,
                   "page-crossing cookie string should match");
    }

#if defined(__linux__)
    void* mapped = mmap(nullptr, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    AssertTrue(mapped != MAP_FAILED, "mmap failed for guard page test");
    AssertTrue(mprotect(static_cast<char*>(mapped) + 4096, 4096, PROT_NONE) == 0, "mprotect failed for guard page");
    char* endHost = static_cast<char*>(mapped) + 4096 - (crossHost.size() + 1);
    std::memcpy(endHost, crossHost.c_str(), crossHost.size() + 1);
    AssertTrue(psl_is_cookie_domain_acceptable_nid_postfix(psl, endHost, crossCookie.c_str()) == 1,
               "host ending right before unmapped page should succeed");
    char* unterminated = static_cast<char*>(mapped) + 4096 - 4;
    std::memcpy(unterminated, "abcd", 4);
    errno = 41;
    AssertTrue(psl_is_cookie_domain_acceptable_nid_postfix(psl, unterminated, crossCookie.c_str()) == 0,
               "unterminated host hitting guard page should fail cleanly");
    AssertTrue(errno == 41, "guard page rejection should preserve errno");
    munmap(mapped, 8192);
#endif
}

template<typename TAction>
void RequireGuestFault(TAction action, const char* exportName) {
    try {
        action();
    } catch (const GuestFaultError& error) {
        AssertTrue(std::string(error.what()).find(exportName) != std::string::npos, "guest fault should name the export");
        return;
    }
    AssertTrue(false, "expected GuestFaultError");
}

void TestGuestStringFaults() {
    const auto* psl = psl_builtin_nid_postfix();
    AssertTrue(psl != nullptr, "psl_builtin returned null");
    auto* unmapped = reinterpret_cast<const char*>(std::uintptr_t{0x10});

    AssertTrue(psl_is_public_suffix_nid_postfix(psl, nullptr) == 1, "null domain is a public suffix");
    AssertTrue(psl_is_public_suffix2_nid_postfix(psl, nullptr, 1) == 1, "null domain is a public suffix for type 1");
    AssertTrue(psl_registrable_domain_nid_postfix(psl, nullptr) == nullptr, "null domain has no registrable domain");
    AssertTrue(psl_unregistrable_domain_nid_postfix(psl, nullptr) == nullptr, "null domain has no unregistrable domain");
    char* lower = reinterpret_cast<char*>(std::uintptr_t{0x51});
    AssertTrue(psl_str_to_utf8lower_nid_postfix(nullptr, nullptr, nullptr, &lower) != 0, "null utf8lower input is rejected");
    AssertTrue(lower == reinterpret_cast<char*>(std::uintptr_t{0x51}), "null utf8lower input leaves the output unchanged");

    struct DomainCase {
        const char* domain;
        int publicSuffix;
        const char* registrable;
        const char* unregistrable;
    };
    const DomainCase valid[]{
        {"com", 1, nullptr, "com"},
        {"example.com", 0, "example.com", "com"},
        {"www.example.com", 0, "example.com", "com"},
    };
    for (const auto& entry : valid) {
        AssertTrue(psl_is_public_suffix_nid_postfix(psl, entry.domain) == entry.publicSuffix, "valid public suffix check");
        AssertTrue(psl_is_public_suffix2_nid_postfix(psl, entry.domain, 1) == entry.publicSuffix, "valid public suffix2 check");
        const char* registrable = psl_registrable_domain_nid_postfix(psl, entry.domain);
        if (entry.registrable == nullptr) AssertTrue(registrable == nullptr, "valid registrable domain is null");
        else AssertTrue(registrable != nullptr && std::strcmp(registrable, entry.registrable) == 0, "valid registrable domain");
        const char* unregistrable = psl_unregistrable_domain_nid_postfix(psl, entry.domain);
        AssertTrue(unregistrable != nullptr && std::strcmp(unregistrable, entry.unregistrable) == 0, "valid unregistrable domain");
        char* converted = nullptr;
        AssertTrue(psl_str_to_utf8lower_nid_postfix(entry.domain, nullptr, nullptr, &converted) == 0, "valid utf8lower");
        AssertTrue(converted != nullptr && std::strcmp(converted, entry.domain) == 0, "valid utf8lower result");
        psl_free_string_nid_postfix(converted);
    }

    errno = 37;
    RequireGuestFault([&] { psl_is_public_suffix_nid_postfix(psl, unmapped); }, "psl_is_public_suffix");
    RequireGuestFault([&] { psl_is_public_suffix2_nid_postfix(psl, unmapped, 1); }, "psl_is_public_suffix2");
    RequireGuestFault([&] { psl_registrable_domain_nid_postfix(psl, unmapped); }, "psl_registrable_domain");
    RequireGuestFault([&] { psl_unregistrable_domain_nid_postfix(psl, unmapped); }, "psl_unregistrable_domain");
    char* untouched = reinterpret_cast<char*>(std::uintptr_t{0x62});
    RequireGuestFault([&] { psl_str_to_utf8lower_nid_postfix(unmapped, nullptr, nullptr, &untouched); }, "psl_str_to_utf8lower");
    AssertTrue(untouched == reinterpret_cast<char*>(std::uintptr_t{0x62}), "unmapped utf8lower input leaves the output unchanged");
    RequireGuestFault([&] { psl_str_to_utf8lower_nid_postfix("EXAMPLE.COM", nullptr, nullptr, reinterpret_cast<char**>(std::uintptr_t{0x10})); },
        "psl_str_to_utf8lower");
    AssertTrue(errno == 37, "guest string faults preserve errno");

    {
        GuardedBuffer readOnly;
        std::memcpy(readOnly.Front<char>(), "www.example.com", 16);
        readOnly.ReadOnly();
        AssertTrue(psl_is_public_suffix_nid_postfix(psl, readOnly.Front<char>()) == 0, "read-only domain is readable");
        AssertTrue(std::strcmp(psl_registrable_domain_nid_postfix(psl, readOnly.Front<char>()), "example.com") == 0,
            "read-only registrable domain");
        char* converted = nullptr;
        AssertTrue(psl_str_to_utf8lower_nid_postfix(readOnly.Front<char>(), nullptr, nullptr, &converted) == 0, "read-only utf8lower input");
        psl_free_string_nid_postfix(converted);
    }
    {
        GuardedBuffer readOnlyOut;
        char* sentinel = reinterpret_cast<char*>(std::uintptr_t{0x73});
        std::memcpy(readOnlyOut.Front<char*>(), &sentinel, sizeof(sentinel));
        readOnlyOut.ReadOnly();
        RequireGuestFault([&] { psl_str_to_utf8lower_nid_postfix("EXAMPLE.COM", nullptr, nullptr, readOnlyOut.Front<char*>()); },
            "psl_str_to_utf8lower");
        char* observed = nullptr;
        std::memcpy(&observed, readOnlyOut.Front<char*>(), sizeof(observed));
        AssertTrue(observed == sentinel, "rejected utf8lower write leaves guest bytes intact");
    }

    const char straddled[] = "www.example.com";
    {
        GuardedBuffer crossing;
        crossing.ReadableAfter();
        char* place = crossing.At<char>(sizeof(straddled));
        std::memcpy(place, straddled, sizeof(straddled));
        AssertTrue(psl_is_public_suffix_nid_postfix(psl, place) == 0, "page-straddling public suffix");
        AssertTrue(std::strcmp(psl_registrable_domain_nid_postfix(psl, place), "example.com") == 0, "page-straddling registrable domain");
        AssertTrue(std::strcmp(psl_unregistrable_domain_nid_postfix(psl, place), "com") == 0, "page-straddling unregistrable domain");
        AssertTrue(psl_is_public_suffix2_nid_postfix(psl, place, 1) == 0, "page-straddling public suffix2");
        char* converted = nullptr;
        AssertTrue(psl_str_to_utf8lower_nid_postfix(place, nullptr, nullptr, &converted) == 0, "page-straddling utf8lower");
        AssertTrue(converted != nullptr && std::strcmp(converted, straddled) == 0, "page-straddling utf8lower result");
        psl_free_string_nid_postfix(converted);
    }
    {
        GuardedBuffer truncated;
        char* place = truncated.At<char>(4);
        std::memcpy(place, "abcd", 4);
        RequireGuestFault([&] { psl_is_public_suffix_nid_postfix(psl, place); }, "psl_is_public_suffix");
        RequireGuestFault([&] { psl_is_public_suffix2_nid_postfix(psl, place, 1); }, "psl_is_public_suffix2");
        RequireGuestFault([&] { psl_registrable_domain_nid_postfix(psl, place); }, "psl_registrable_domain");
        RequireGuestFault([&] { psl_unregistrable_domain_nid_postfix(psl, place); }, "psl_unregistrable_domain");
        RequireGuestFault([&] { psl_str_to_utf8lower_nid_postfix(place, nullptr, nullptr, &lower); }, "psl_str_to_utf8lower");
    }
}

void TestStringConversionAndFileLoading() {
    char* lower = nullptr;
    int ret = psl_str_to_utf8lower_nid_postfix("EXAMPLE.COM", nullptr, nullptr, &lower);
    AssertTrue(ret == 0, "psl_str_to_utf8lower failed");
    AssertTrue(lower != nullptr && std::strcmp(lower, "example.com") == 0, "lowercase mismatch");
    psl_free_string_nid_postfix(lower);

    const char* datPath = "guest_nk_req_psl.dat";
    FILE* out = std::fopen(datPath, "wb");
    AssertTrue(out != nullptr, "cannot create the test list");
    std::fputs("// ===BEGIN ICANN DOMAINS===\ncom\norg\nnet\n*.ck\n!www.ck\n// ===END ICANN DOMAINS===\n", out);
    std::fclose(out);

    NKWebKit::GuestPslCtx* loadedPsl = psl_load_file_nid_postfix(datPath);
    AssertTrue(loadedPsl != nullptr, "psl_load_file failed");
    AssertTrue(psl_is_public_suffix_nid_postfix(loadedPsl, "com") == 1, "loaded psl 'com' failed");
    AssertTrue(psl_is_public_suffix_nid_postfix(loadedPsl, "example.com") == 0, "loaded psl 'example.com' failed");
    AssertTrue(psl_is_public_suffix_nid_postfix(loadedPsl, "foo.ck") == 1, "loaded psl wildcard failed");
    AssertTrue(psl_is_public_suffix_nid_postfix(loadedPsl, "www.ck") == 0, "loaded psl exception failed");
    AssertTrue(psl_suffix_count_nid_postfix(loadedPsl) == 4, "loaded psl suffix count mismatch");
    AssertTrue(psl_suffix_exception_count_nid_postfix(loadedPsl) == 1, "loaded psl exception count mismatch");
    AssertTrue(psl_suffix_wildcard_count_nid_postfix(loadedPsl) == 1, "loaded psl wildcard count mismatch");
    psl_free_nid_postfix(loadedPsl);

    {
        const ScopedHostWriteHook hostWriteHook;
        auto* unmapped = reinterpret_cast<FileStream*>(std::uintptr_t{0x10});
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(unmapped);
        g_expectedHostWriteHits = 0;
        errno = 37;
        AssertTrue(psl_load_fp_nid_postfix(unmapped) == nullptr, "psl_load_fp of an unmapped stream should fail");
        AssertTrue(g_expectedHostWriteHits == 1, "unmapped psl_load_fp check should open HostWrite");
        AssertTrue(errno == 37, "rejected psl_load_fp should preserve errno");

        FileStream* fp = fopen_nid_postfix(datPath, "r");
        AssertTrue(fp != nullptr, "cannot reopen the test list through the guest stdio");
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(fp);
        g_expectedHostWriteHits = 0;
        errno = EBUSY;
        NKWebKit::GuestPslCtx* fpPsl = psl_load_fp_nid_postfix(fp);
        AssertTrue(errno == EBUSY, "psl_load_fp should preserve host errno");
        AssertTrue(g_expectedHostWriteHits == 1, "psl_load_fp should open HostWrite for the guest stream");
        AssertTrue(feof_nid_postfix(fp) != 0, "psl_load_fp should read the guest stream to its end");
        AssertTrue(fclose_nid_postfix(fp) == 0, "guest fclose failed");
        AssertTrue(psl_load_fp_nid_postfix(nullptr) == nullptr, "psl_load_fp of a null stream should fail");
        AssertTrue(fpPsl != nullptr, "psl_load_fp failed");
        AssertTrue(psl_is_public_suffix_nid_postfix(fpPsl, "org") == 1, "fp psl 'org' failed");
        psl_free_nid_postfix(fpPsl);
    }

    NKWebKit::GuestPslCtx* latestPsl = psl_latest_nid_postfix(datPath);
    AssertTrue(latestPsl != nullptr, "psl_latest failed");
    AssertTrue(psl_is_public_suffix_nid_postfix(latestPsl, "net") == 1, "latest psl 'net' failed");
    psl_free_nid_postfix(latestPsl);
    std::remove(datPath);
}

void SetListTime(const std::filesystem::path& path, int64_t seconds) {
    using Clock = std::filesystem::file_time_type::clock;
    std::filesystem::last_write_time(path, Clock::from_sys(std::chrono::sys_seconds{std::chrono::seconds{seconds}}));
}

bool TestGuestFilePaths() {
    std::filesystem::create_directories("app0");
    const std::string names[]{"guest-suffix-list.dat", "guest-suffix-\xC5\xBE-\xE6\xBC\xA2.dat"};
    int matched = 0;
    int checked = 0;
    for (const auto& name : names) {
        const auto disk = std::filesystem::path("app0") / std::filesystem::path(std::u8string(name.begin(), name.end()));
        {
            std::ofstream file(disk, std::ios::binary);
            file << "// ===BEGIN ICANN DOMAINS===\ncom\norg\n*.ck\n!www.ck\n// ===END ICANN DOMAINS===\n";
            AssertTrue(static_cast<bool>(file), "cannot create the guest PSL path fixture");
        }
        SetListTime(disk, psl_builtin_file_time_nid_postfix() + 3600);
        const std::string guest = "/app0/" + name;
        FileStream* stream = fopen_nid_postfix(guest.c_str(), "rb");
        AssertTrue(stream != nullptr, "the guest filesystem cannot open the PSL control path");
        auto* control = psl_load_fp_nid_postfix(stream);
        AssertTrue(fclose_nid_postfix(stream) == 0 && control != nullptr, "the guest PSL stream control failed");
        AssertTrue(psl_suffix_count_nid_postfix(control) == 3, "the guest PSL stream control loaded the wrong data");
        psl_free_nid_postfix(control);

        for (const bool latest : {false, true}) {
            ++checked;
            auto* loaded = latest ? psl_latest_nid_postfix(guest.c_str()) : psl_load_file_nid_postfix(guest.c_str());
            const bool passed = loaded && psl_suffix_count_nid_postfix(loaded) == 3
                && psl_suffix_wildcard_count_nid_postfix(loaded) == 1 && psl_suffix_exception_count_nid_postfix(loaded) == 1;
            if (passed) ++matched;
            else std::fprintf(stderr, "PSL %s failed for guest path %s\n", latest ? "latest" : "load_file", guest.c_str());
            psl_free_nid_postfix(loaded);
        }
        std::filesystem::remove(disk);
    }
    std::printf("PSL guest file paths: %d/%d cases passed\n", matched, checked);
    return matched == checked;
}

bool TestLatestSelection() {
    const char* input = "app0/guest-psl-order.dat";
    const char* guestInput = "/app0/guest-psl-order.dat";
    const char* distribution = psl_dist_filename();
    AssertTrue(std::strcmp(distribution, "public_suffix_list.dat") == 0, "unexpected configured PSL distribution path");
    const auto write = [](const char* path, const char* data) {
        std::ofstream file(path, std::ios::binary);
        file << data;
        AssertTrue(static_cast<bool>(file), "cannot write the PSL selection fixture");
    };
    const auto createInput = [&] { write(input, "com\norg\n*.ck\n!www.ck\n"); };
    const auto createDistribution = [&] { write(distribution, "net\nedu\n"); };
    int checked = 0;
    int matched = 0;
    const auto compare = [&](const char* name, const char* nativePath, const char* guestPath) {
        ++checked;
        auto* expected = psl_latest(nativePath);
        auto* observed = psl_latest_nid_postfix(guestPath);
        const bool passed = expected && observed
            && psl_suffix_count(expected) == psl_suffix_count_nid_postfix(observed)
            && psl_suffix_wildcard_count(expected) == psl_suffix_wildcard_count_nid_postfix(observed)
            && psl_suffix_exception_count(expected) == psl_suffix_exception_count_nid_postfix(observed);
        if (passed) ++matched;
        else std::fprintf(stderr, "PSL latest source selection differs from bundled libpsl: %s\n", name);
        psl_free(expected);
        psl_free_nid_postfix(observed);
    };
    const int64_t baseline = psl_builtin_file_time();
    createInput();
    createDistribution();
    SetListTime(input, baseline + 7200);
    SetListTime(distribution, baseline + 3600);
    compare("provided file is newest", input, guestInput);
    SetListTime(input, baseline + 3600);
    SetListTime(distribution, baseline + 7200);
    compare("distribution file is newest", input, guestInput);
    SetListTime(distribution, baseline + 3600);
    compare("equal times prefer provided file", input, guestInput);
    std::filesystem::remove(distribution);
    SetListTime(input, baseline - 1);
    compare("older file uses builtin", input, guestInput);
    SetListTime(input, baseline);
    compare("equal builtin time uses builtin", input, guestInput);
    std::filesystem::remove(input);
    compare("missing files use builtin", input, guestInput);
    createDistribution();
    SetListTime(distribution, baseline + 3600);
    compare("null input uses available defaults", nullptr, nullptr);
    compare("empty input uses available defaults", "", "");
    compare("missing input uses available defaults", input, guestInput);
    std::filesystem::remove(distribution);
    AssertTrue(psl_load_file_nid_postfix(nullptr) == nullptr, "null PSL filename should fail");
    AssertTrue(psl_load_file_nid_postfix("") == nullptr, "empty PSL filename should fail");
    AssertTrue(psl_load_file_nid_postfix(guestInput) == nullptr, "missing PSL filename should fail");
    std::printf("PSL latest source selection: %d/%d cases match bundled libpsl\n", matched, checked);
    return matched == checked;
}

} // namespace

int main() {
    const bool paths = TestGuestFilePaths();
    const bool selection = TestLatestSelection();
    if (!paths || !selection) return 1;
    TestBuiltinMetadata();
    TestSuffixAndRegistrableDomain();
    TestCookieDomainDifferential();
    TestGuestStringFaults();
    TestStringConversionAndFileLoading();
    std::printf("Psl tests passed.\n");
    return 0;
}
