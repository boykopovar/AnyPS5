#include "ProcessParametersFixture.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceSsl/include/Ssl.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int kErrorNotFound = static_cast<int>(0x8095F004u);
constexpr int kErrorInvalidId = static_cast<int>(0x8095F006u);
constexpr int kErrorInvalidValue = static_cast<int>(0x8095F007u);
constexpr int kErrorInvalidArg = static_cast<int>(0x8095177Au);
constexpr int kErrorBadLength = static_cast<int>(0x80951773u);
constexpr int kErrorNullDataPtr = static_cast<int>(0x80951771u);
constexpr std::uint8_t kSentinel = 0xA5;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "Ssl bounds check failed at line %u\n", location.line());
        std::abort();
    }
}

template <typename TCall>
bool Faults(TCall call, const char* function) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        return std::strstr(message, function) != nullptr && std::strstr(message, "faults on") != nullptr;
    }
    return false;
}

std::size_t PageSize() {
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
        std::memset(base, kSentinel, pageSize);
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

    std::byte* Guard() const {
        return base + pageSize;
    }
};

struct ReadOnlyPage {
    std::byte* base = nullptr;
    std::size_t pageSize = PageSize();

    explicit ReadOnlyPage(const void* initialData, std::size_t initialSize) {
        Require(initialSize <= pageSize);
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        base = static_cast<std::byte*>(region);
        std::memset(base, kSentinel, pageSize);
        if (initialData && initialSize > 0) std::memcpy(base, initialData, initialSize);
        DWORD oldProtect = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
        void* region = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        base = static_cast<std::byte*>(region);
        std::memset(base, kSentinel, pageSize);
        if (initialData && initialSize > 0) std::memcpy(base, initialData, initialSize);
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

    ReadOnlyPage(const ReadOnlyPage&) = delete;
    ReadOnlyPage& operator=(const ReadOnlyPage&) = delete;
};

alignas(16) std::array<std::byte, 64> process{};

void InstallProcessParameters() {
    const std::uint64_t processSize = process.size();
    const std::uint32_t processMagic = 0x4942524f;
    std::memcpy(process.data(), &processSize, sizeof(processSize));
    std::memcpy(process.data() + 8, &processMagic, sizeof(processMagic));
    Require(ProcessParametersFixture::Install(process.data(), process.size()));
}

void TestMemoryPoolStatsBounds(int context) {
    GuardSpan span;
    ReadOnlyPage roPage(nullptr, 0);

    errno = 71;
    Require(sceSslGetMemoryPoolStats(context, nullptr) == kErrorInvalidValue);
    Require(errno == 71);

    errno = 71;
    Require(sceSslGetMemoryPoolStats(context, reinterpret_cast<SceSsl::MemoryPoolStats*>(span.Guard())) == kErrorInvalidValue);
    Require(errno == 71);

    errno = 71;
    Require(sceSslGetMemoryPoolStats(context, reinterpret_cast<SceSsl::MemoryPoolStats*>(span.Guard() - sizeof(SceSsl::MemoryPoolStats) + 1)) == kErrorInvalidValue);
    Require(errno == 71);

    errno = 71;
    Require(sceSslGetMemoryPoolStats(context, reinterpret_cast<SceSsl::MemoryPoolStats*>(roPage.base)) == kErrorInvalidValue);
    Require(errno == 71);
    Require(roPage.base[0] == std::byte{kSentinel});

    auto* exactStats = reinterpret_cast<SceSsl::MemoryPoolStats*>(span.Guard() - sizeof(SceSsl::MemoryPoolStats));
    errno = 71;
    Require(sceSslGetMemoryPoolStats(context + 1000, reinterpret_cast<SceSsl::MemoryPoolStats*>(span.Guard() - 16)) == kErrorInvalidValue);
    Require(errno == 71);

    errno = 71;
    Require(sceSslGetMemoryPoolStats(context + 1000, exactStats) == kErrorInvalidId);
    Require(errno == 71);
    SceSsl::MemoryPoolStats out{};
    std::memcpy(&out, exactStats, sizeof(out));
    Require(out.poolSize == 0);

    errno = 71;
    Require(sceSslGetMemoryPoolStats(context, exactStats) == 0);
    Require(errno == 71);
    std::memcpy(&out, exactStats, sizeof(out));
    Require(out.poolSize == 0x10000);
}

void TestCaListAndCertsBounds(int context) {
    GuardSpan span;
    int marker = 1;
    SceSsl::CaCerts initialCerts{nullptr, 1, &marker};
    ReadOnlyPage roEmptyPage(nullptr, 0);
    ReadOnlyPage roCertsPage(&initialCerts, sizeof(initialCerts));

    errno = 71;
    Require(sceSslGetCaList(context, reinterpret_cast<SceSsl::CaList*>(span.Guard())) == kErrorInvalidValue);
    Require(errno == 71);

    errno = 71;
    Require(sceSslGetCaList(context, reinterpret_cast<SceSsl::CaList*>(span.Guard() - sizeof(SceSsl::CaList) + 1)) == kErrorInvalidValue);
    Require(errno == 71);

    errno = 71;
    Require(sceSslGetCaList(context, reinterpret_cast<SceSsl::CaList*>(roEmptyPage.base)) == kErrorInvalidValue);
    Require(errno == 71);
    Require(roEmptyPage.base[0] == std::byte{kSentinel});

    auto* exactList = reinterpret_cast<SceSsl::CaList*>(span.Guard() - sizeof(SceSsl::CaList));
    errno = 71;
    Require(sceSslGetCaList(context, exactList) == kErrorNotFound);
    Require(errno == 71);

    errno = 71;
    Require(sceSslFreeCaList(context, reinterpret_cast<SceSsl::CaList*>(span.Guard())) == kErrorInvalidArg);
    Require(errno == 71);

    errno = 71;
    Require(sceSslFreeCaList(context, reinterpret_cast<SceSsl::CaList*>(span.Guard() - sizeof(SceSsl::CaList) + 1)) == kErrorInvalidArg);
    Require(errno == 71);

    errno = 71;
    Require(sceSslFreeCaList(context, exactList) == 0);
    Require(errno == 71);

    errno = 71;
    Require(sceSslGetCaCerts(context, reinterpret_cast<SceSsl::CaCerts*>(span.Guard())) == kErrorInvalidValue);
    Require(errno == 71);

    errno = 71;
    Require(sceSslGetCaCerts(context, reinterpret_cast<SceSsl::CaCerts*>(span.Guard() - sizeof(SceSsl::CaCerts) + 1)) == kErrorInvalidValue);
    Require(errno == 71);

    errno = 71;
    Require(sceSslGetCaCerts(context, reinterpret_cast<SceSsl::CaCerts*>(roEmptyPage.base)) == kErrorInvalidValue);
    Require(errno == 71);
    Require(roEmptyPage.base[0] == std::byte{kSentinel});

    auto* exactCerts = reinterpret_cast<SceSsl::CaCerts*>(span.Guard() - sizeof(SceSsl::CaCerts));
    errno = 71;
    Require(sceSslGetCaCerts(context, exactCerts) == kErrorNotFound);
    Require(errno == 71);

    errno = 71;
    Require(sceSslFreeCaCerts(context, reinterpret_cast<SceSsl::CaCerts*>(span.Guard())) == kErrorInvalidArg);
    Require(errno == 71);

    errno = 71;
    Require(sceSslFreeCaCerts(context, reinterpret_cast<SceSsl::CaCerts*>(span.Guard() - sizeof(SceSsl::CaCerts) + 1)) == kErrorInvalidArg);
    Require(errno == 71);

    errno = 71;
    Require(sceSslFreeCaCerts(context, reinterpret_cast<SceSsl::CaCerts*>(roCertsPage.base)) == kErrorInvalidArg);
    Require(errno == 71);
    SceSsl::CaCerts roCheck{};
    std::memcpy(&roCheck, roCertsPage.base, sizeof(roCheck));
    Require(roCheck.num == 1 && roCheck.pool == &marker);

    SceSsl::CaCerts filledCerts{reinterpret_cast<SceSsl::Data*>(&marker), 2, &marker};
    std::memcpy(exactCerts, &filledCerts, sizeof(filledCerts));
    errno = 71;
    Require(sceSslFreeCaCerts(context, exactCerts) == 0);
    Require(errno == 71);
    std::memcpy(&filledCerts, exactCerts, sizeof(filledCerts));
    Require(filledCerts.certs == nullptr && filledCerts.num == 0 && filledCerts.pool == nullptr);
}

void TestLoadCertBounds(int context) {
    GuardSpan descSpan;
    GuardSpan keyBytesSpan;

    errno = 71;
    Require(sceSslLoadCert(context, 0, nullptr, reinterpret_cast<SceSsl::Data*>(descSpan.Guard()), nullptr) == kErrorInvalidValue);
    Require(errno == 71);

    errno = 71;
    Require(sceSslLoadCert(context, 0, nullptr, reinterpret_cast<SceSsl::Data*>(descSpan.Guard() - sizeof(SceSsl::Data) + 1), nullptr) == kErrorInvalidValue);
    Require(errno == 71);

    SceSsl::Data nullPtrDesc{nullptr, 0};
    auto* exactDesc = descSpan.Guard() - sizeof(SceSsl::Data);
    std::memcpy(exactDesc, &nullPtrDesc, sizeof(nullPtrDesc));
    errno = 71;
    Require(sceSslLoadCert(context, 0, nullptr, reinterpret_cast<SceSsl::Data*>(exactDesc), nullptr) == kErrorNullDataPtr);
    Require(errno == 71);

    errno = 71;
    Require(sceSslLoadCert(context, 0, nullptr, nullptr, reinterpret_cast<SceSsl::Data*>(descSpan.Guard())) == kErrorInvalidValue);
    Require(errno == 71);

    errno = 71;
    Require(sceSslLoadCert(context, 0, nullptr, nullptr, reinterpret_cast<SceSsl::Data*>(descSpan.Guard() - sizeof(SceSsl::Data) + 1)) == kErrorInvalidValue);
    Require(errno == 71);

    errno = 71;
    Require(sceSslLoadCert(context, 0, nullptr, nullptr, reinterpret_cast<SceSsl::Data*>(exactDesc)) == kErrorNullDataPtr);
    Require(errno == 71);

    SceSsl::Data badKeyPayload{reinterpret_cast<std::uint8_t*>(keyBytesSpan.Guard()), 16};
    std::memcpy(exactDesc, &badKeyPayload, sizeof(badKeyPayload));
    errno = 71;
    Require(sceSslLoadCert(context, 0, nullptr, nullptr, reinterpret_cast<SceSsl::Data*>(exactDesc)) == kErrorInvalidValue);
    Require(errno == 71);

    SceSsl::Data straddlingKeyPayload{reinterpret_cast<std::uint8_t*>(keyBytesSpan.Guard() - 8), 16};
    std::memcpy(exactDesc, &straddlingKeyPayload, sizeof(straddlingKeyPayload));
    errno = 71;
    Require(sceSslLoadCert(context, 0, nullptr, nullptr, reinterpret_cast<SceSsl::Data*>(exactDesc)) == kErrorInvalidValue);
    Require(errno == 71);

    SceSsl::Data exactKeyPayload{reinterpret_cast<std::uint8_t*>(keyBytesSpan.Guard() - 4), 4};
    std::memcpy(exactDesc, &exactKeyPayload, sizeof(exactKeyPayload));
    errno = 71;
    Require(sceSslLoadCert(context, 0, nullptr, nullptr, reinterpret_cast<SceSsl::Data*>(exactDesc)) == 0);
    Require(errno == 71);
    Require(sceSslUnloadCert(context) == 0);
}

void TestAlpnAndModuleIdBounds(int context) {
    const int connection = sceSslCreateConnection(context, 0, "example.com");
    Require(connection > 0);

    GuardSpan strSpan;
    GuardSpan modSpan;
    ReadOnlyPage roPage(nullptr, 0);

    errno = 71;
    Require(sceSslSetAlpn(connection, reinterpret_cast<const char*>(strSpan.Guard())) == kErrorBadLength);
    Require(errno == 71);

    auto* unterminated = strSpan.Guard() - 4;
    std::memset(unterminated, 'a', 4);
    errno = 71;
    Require(sceSslSetAlpn(connection, reinterpret_cast<const char*>(unterminated)) == kErrorBadLength);
    Require(errno == 71);

    constexpr char kProto[] = "h2";
    auto* exactProto = strSpan.Guard() - sizeof(kProto);
    std::memcpy(exactProto, kProto, sizeof(kProto));
    errno = 71;
    Require(sceSslSetAlpn(connection, reinterpret_cast<const char*>(exactProto)) == 0);
    Require(errno == 71);

    errno = 71;
    Require(sceSslGetNanoSSLModuleId(context, nullptr) == 0);
    Require(errno == 71);

    errno = 71;
    Require(Faults([&] { sceSslGetNanoSSLModuleId(context, reinterpret_cast<int*>(modSpan.Guard())); }, "sceSslGetNanoSSLModuleId"));
    Require(errno == 71);

    errno = 71;
    Require(Faults([&] { sceSslGetNanoSSLModuleId(context, reinterpret_cast<int*>(modSpan.Guard() - sizeof(int) + 1)); }, "sceSslGetNanoSSLModuleId"));
    Require(errno == 71);

    errno = 71;
    Require(Faults([&] { sceSslGetNanoSSLModuleId(context, reinterpret_cast<int*>(roPage.base)); }, "sceSslGetNanoSSLModuleId"));
    Require(errno == 71);
    Require(roPage.base[0] == std::byte{kSentinel});

    auto* exactMod = reinterpret_cast<int*>(modSpan.Guard() - sizeof(int));
    errno = 71;
    Require(sceSslGetNanoSSLModuleId(context, exactMod) == 0);
    Require(errno == 71);
    int outId = 0;
    std::memcpy(&outId, exactMod, sizeof(outId));
    Require(outId == context);

    Require(sceSslDeleteConnection(connection) == 0);
}

void TestCreateConnectionHostBounds(int context) {
    GuardSpan hostSpan;

    errno = 71;
    Require(sceSslCreateConnection(context, 0, reinterpret_cast<const char*>(hostSpan.Guard())) == kErrorInvalidValue);
    Require(errno == 71);

    errno = 71;
    Require(sceSslCreateSslConnection(context, 0, reinterpret_cast<const char*>(hostSpan.Guard())) == kErrorInvalidValue);
    Require(errno == 71);

    errno = 71;
    Require(sceSslCreateConnection(context, 0, reinterpret_cast<const char*>(0x10)) == kErrorInvalidValue);
    Require(errno == 71);

    errno = 71;
    Require(sceSslCreateConnection(context + 1000, 0, reinterpret_cast<const char*>(0x10)) == kErrorInvalidId);
    Require(errno == 71);

    auto* unterminated = hostSpan.Guard() - 4;
    std::memset(unterminated, 'a', 4);
    errno = 71;
    Require(sceSslCreateConnection(context, 0, reinterpret_cast<const char*>(unterminated)) == kErrorInvalidValue);
    Require(errno == 71);

    constexpr char kHost[] = "example.com";
    auto* exactHost = hostSpan.Guard() - sizeof(kHost);
    std::memcpy(exactHost, kHost, sizeof(kHost));
    errno = 71;
    const int connection = sceSslCreateConnection(context, 0, reinterpret_cast<const char*>(exactHost));
    Require(connection > 0);
    Require(errno == 71);
    Require(sceSslDeleteConnection(connection) == 0);

    errno = 71;
    const int single = sceSslCreateSslConnection(context, 0, reinterpret_cast<const char*>(exactHost));
    Require(single > 0);
    Require(errno == 71);
    Require(sceSslDeleteSslConnection(single) == 0);

    errno = 71;
    const int empty = sceSslCreateConnection(context, 0, "");
    Require(empty > 0);
    Require(errno == 71);
    Require(sceSslDeleteConnection(empty) == 0);
}

}

int main() {
    InstallProcessParameters();
    const int context = sceSslInit_nid_postfix(0x10000);
    Require(context > 0);

    TestMemoryPoolStatsBounds(context);
    TestCaListAndCertsBounds(context);
    TestLoadCertBounds(context);
    TestAlpnAndModuleIdBounds(context);
    TestCreateConnectionHostBounds(context);

    Require(sceSslTerm_nid_postfix(context) == 0);
    return 0;
}
