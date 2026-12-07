#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/PkeyMethod.hpp"
#include "prx/libSceLibreSsl/libSceLibreSsl.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <source_location>
#include <stdexcept>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 EVP_PKEY accessor check failed at line %u\n", location.line());
    std::abort();
}

class ReadOnlyPage {
public:
    ReadOnlyPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        bytes = info.dwPageSize;
        data = VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(data != nullptr);
#else
        const long page = sysconf(_SC_PAGESIZE);
        Require(page > 0);
        bytes = static_cast<std::size_t>(page);
        data = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(data != nullptr && data != MAP_FAILED);
#endif
    }

    ~ReadOnlyPage() {
#ifdef _WIN32
        VirtualFree(data, 0, MEM_RELEASE);
#else
        munmap(data, bytes);
#endif
    }

    LibreSsl3EvpPkey* Set(const LibreSsl3EvpPkey& value) {
        Require(sizeof(value) <= bytes);
        std::memcpy(data, &value, sizeof(value));
        return static_cast<LibreSsl3EvpPkey*>(data);
    }

    void Protect() {
#ifdef _WIN32
        DWORD previous{};
        Require(VirtualProtect(data, bytes, PAGE_READONLY, &previous) != 0);
#else
        Require(mprotect(data, bytes, PROT_READ) == 0);
#endif
    }

private:
    void* data = nullptr;
    std::size_t bytes = 0;
};

template <typename TCall>
void RejectsKeepingErrno(TCall call, std::source_location location = std::source_location::current()) {
    errno = 71;
    bool threw = false;
    try { call(); } catch (const std::invalid_argument&) { threw = true; }
    Require(threw && errno == 71, location);
}

void Set1RsaGuestPointers() {
    LibreSsl3Rsa held{};
    held.references = 2;
    LibreSsl3Rsa offered{};
    offered.references = 1;
    RejectsKeepingErrno([&] { EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(reinterpret_cast<LibreSsl3EvpPkey*>(0x10), &offered); });
    Require(offered.references == 1);

    LibreSsl3EvpPkey initial{};
    initial.type = 6;
    initial.references = 1;
    initial.key = &held;
    ReadOnlyPage page;
    LibreSsl3EvpPkey* readOnly = page.Set(initial);
    page.Protect();
    RejectsKeepingErrno([&] { EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(readOnly, &offered); });
    Require(std::memcmp(readOnly, &initial, sizeof(initial)) == 0);
    Require(held.references == 2 && offered.references == 1);
}

int customFreeCalls;

void APS5_VABI FreeCustom(LibreSsl3EvpPkey*) {
    ++customFreeCalls;
}

std::uintptr_t g_expectedHostWriteAddress = 0;
std::size_t g_expectedHostWriteHits = 0;

void ClobberErrnoHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_expectedHostWriteAddress && bytes == sizeof(LibreSsl3EvpPkey)) ++g_expectedHostWriteHits;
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

}

int main() {
    LibreSsl3EvpPkey key{};
    key.references = 1;
    LibreSsl3Rsa rsa{};
    rsa.references = 1;
    Require(EVP_PKEY_assign_nid_postfix(&key, 6, &rsa) == 1);
    Require(key.type == 6 && key.key == &rsa && key.method == nullptr);
    Require(EVP_PKEY_get1_RSA_nid_disambig1_nid_postfix(&key) == &rsa);
    Require(rsa.references == 2);
    Require(EVP_PKEY_get1_RSA_nid_disambig1_nid_postfix(&key) == &rsa);
    Require(rsa.references == 3);

    LibreSsl3EcKey ec{};
    ec.references = 1;
    LibreSsl3EvpPkey other{};
    other.references = 1;
    other.type = 408;
    other.key = &ec;
    Require(EVP_PKEY_get1_RSA_nid_disambig1_nid_postfix(&other) == nullptr);
    Require(ERR_get_error_nid_postfix() == 0x06fff07f);

    LibreSsl3EvpPkey assigned{};
    assigned.references = 1;
    Require(EVP_PKEY_set1_EC_KEY_nid_postfix(&assigned, &ec) == 1);
    Require(assigned.type == 408 && assigned.key == &ec && ec.references == 2);

    LibreSsl3EvpPkey empty{};
    empty.references = 1;
    Require(EVP_PKEY_set1_EC_KEY_nid_postfix(&empty, nullptr) == 0);
    Require(empty.type == 0 && empty.key == nullptr);

    LibreSsl3EvpPkey rsaKey{};
    rsaKey.references = 1;
    LibreSsl3Rsa firstRsa{};
    firstRsa.references = 1;
    LibreSsl3Rsa secondRsa{};
    secondRsa.references = 1;
    Require(EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(&rsaKey, &firstRsa) == 1);
    Require(rsaKey.type == 6 && rsaKey.key == &firstRsa && rsaKey.method != nullptr);
    Require(firstRsa.references == 2);
    Require(EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(&rsaKey, &secondRsa) == 1);
    Require(firstRsa.references == 1 && secondRsa.references == 2);
    Require(rsaKey.key == &secondRsa && rsaKey.method != nullptr);
    Require(EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(&rsaKey, &secondRsa) == 1);
    Require(secondRsa.references == 2 && rsaKey.key == &secondRsa);

    LibreSsl3EvpPkey nullRsaKey{};
    nullRsaKey.references = 1;
    Require(EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(&nullRsaKey, nullptr) == 0);
    Require(nullRsaKey.type == 6 && nullRsaKey.key == nullptr && nullRsaKey.method != nullptr);

    LibreSsl3EcKey replacedEc{};
    replacedEc.references = 1;
    LibreSsl3EvpPkey ecKey{};
    ecKey.references = 1;
    Require(EVP_PKEY_set1_EC_KEY_nid_postfix(&ecKey, &replacedEc) == 1);
    Require(replacedEc.references == 2);
    Require(EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(&ecKey, &firstRsa) == 1);
    Require(replacedEc.references == 1 && firstRsa.references == 2);

    LibreSsl3PkeyAsn1Method customMethod{};
    customMethod.keyFree = FreeCustom;
    LibreSsl3EvpPkey customKey{};
    customKey.references = 1;
    customKey.method = &customMethod;
    customKey.key = &customKey;
    Require(EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(&customKey, &firstRsa) == 1);
    Require(customFreeCalls == 1 && customKey.type == 6 && customKey.key == &firstRsa);
    Require(firstRsa.references == 3);

    LibreSsl3EvpPkey overflowKey{};
    overflowKey.references = 1;
    LibreSsl3Rsa overflowRsa{};
    overflowRsa.references = std::numeric_limits<std::int32_t>::max();
    bool overflowed = false;
    try {
        EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(&overflowKey, &overflowRsa);
    } catch (const std::overflow_error&) {
        overflowed = true;
    }
    Require(overflowed && overflowRsa.references == std::numeric_limits<std::int32_t>::max());
    Require(overflowKey.type == 6 && overflowKey.key == &overflowRsa && overflowKey.method != nullptr);

    bool threw = false;
    try {
        EVP_PKEY_assign_nid_postfix(&key, 408, &ec);
    } catch (const std::exception&) {
        threw = true;
    }
    Require(threw);
    threw = false;
    try {
        EVP_PKEY_get1_RSA_nid_disambig1_nid_postfix(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
    threw = false;
    try {
        EVP_PKEY_assign_nid_postfix(nullptr, 6, &rsa);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
    threw = false;
    try {
        EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(nullptr, &rsa);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    Set1RsaGuestPointers();
    {
        const ScopedHostWriteHook hostWriteHook;
        static const LibreSsl3EvpPkey readOnlyKey{1};
        const int ecRefsBefore = ec.references;
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(&readOnlyKey);
        g_expectedHostWriteHits = 0;
        errno = 71;
        threw = false;
        try {
            EVP_PKEY_assign_nid_postfix(const_cast<LibreSsl3EvpPkey*>(&readOnlyKey), 6, &rsa);
        } catch (const std::invalid_argument&) {
            threw = errno == 71;
        }
        Require(threw && g_expectedHostWriteHits == 1);

        g_expectedHostWriteHits = 0;
        errno = 71;
        threw = false;
        try {
            EVP_PKEY_set1_EC_KEY_nid_postfix(const_cast<LibreSsl3EvpPkey*>(&readOnlyKey), &ec);
        } catch (const std::invalid_argument&) {
            threw = errno == 71;
        }
        Require(threw && g_expectedHostWriteHits == 1 && ec.references == ecRefsBefore);

        LibreSsl3EvpPkey hostWriteAssignKey{};
        hostWriteAssignKey.references = 1;
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(&hostWriteAssignKey);
        g_expectedHostWriteHits = 0;
        errno = EBUSY;
        Require(EVP_PKEY_assign_nid_postfix(&hostWriteAssignKey, 6, &rsa) == 1);
        Require(errno == EBUSY && g_expectedHostWriteHits == 2 && hostWriteAssignKey.type == 6 && hostWriteAssignKey.key == &rsa);

        LibreSsl3EvpPkey hostWriteEcKey{};
        hostWriteEcKey.references = 1;
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(&hostWriteEcKey);
        g_expectedHostWriteHits = 0;
        errno = EBUSY;
        Require(EVP_PKEY_set1_EC_KEY_nid_postfix(&hostWriteEcKey, &ec) == 1);
        Require(errno == EBUSY && g_expectedHostWriteHits == 2 && hostWriteEcKey.type == 408 && hostWriteEcKey.key == &ec && ec.references == ecRefsBefore + 1);

        const int rsaRefsBefore = rsa.references;
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(&readOnlyKey);
        g_expectedHostWriteHits = 0;
        errno = 71;
        threw = false;
        try {
            EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(const_cast<LibreSsl3EvpPkey*>(&readOnlyKey), &rsa);
        } catch (const std::invalid_argument&) {
            threw = errno == 71;
        }
        Require(threw && g_expectedHostWriteHits == 1 && rsa.references == rsaRefsBefore);

        g_expectedHostWriteHits = 0;
        errno = 71;
        threw = false;
        try {
            EVP_PKEY_free_nid_disambig1_nid_postfix(const_cast<LibreSsl3EvpPkey*>(&readOnlyKey));
        } catch (const std::invalid_argument&) {
            threw = errno == 71;
        }
        Require(threw && g_expectedHostWriteHits == 1);

        ReadOnlyPage writablePage;
        LibreSsl3EvpPkey initialWritable{};
        initialWritable.references = 2;
        LibreSsl3EvpPkey* hostWriteRsaKey = writablePage.Set(initialWritable);
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(hostWriteRsaKey);
        g_expectedHostWriteHits = 0;
        errno = EBUSY;
        Require(EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(hostWriteRsaKey, &rsa) == 1);
        Require(errno == EBUSY && g_expectedHostWriteHits == 1 && hostWriteRsaKey->type == 6 && hostWriteRsaKey->key == &rsa && rsa.references == rsaRefsBefore + 1);

        g_expectedHostWriteHits = 0;
        errno = EBUSY;
        EVP_PKEY_free_nid_disambig1_nid_postfix(hostWriteRsaKey);
        Require(errno == EBUSY && g_expectedHostWriteHits == 1 && hostWriteRsaKey->references == 1 && rsa.references == rsaRefsBefore + 1);

        Require(EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(hostWriteRsaKey, nullptr) == 0);
        Require(rsa.references == rsaRefsBefore);
    }

    Require(ERR_get_error_nid_postfix() == 0);
    std::puts("libSceLibreSsl3 EVP_PKEY accessor tests passed");
}
