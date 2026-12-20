#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool condition) {
    if (!condition) {
        std::fprintf(stderr, "uuid check failed\n");
        std::abort();
    }
}

static const char* const Sample = "01234567-89ab-cdef-0123-456789abcdef";

static GuestUuid Parse(const char* text, std::uint32_t expectedStatus) {
    GuestUuid uuid{};
    std::uint32_t status = 0xffffffffu;
    uuid_from_string_nid_postfix(text, &uuid, &status);
    Require(status == expectedStatus);
    return uuid;
}

template <typename Call>
static bool Throws(Call call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::strstr(error.what(), "faults on") != nullptr;
    }
    return false;
}

static std::size_t PageBytes() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    const long size = sysconf(_SC_PAGESIZE);
    Require(size > 0);
    return static_cast<std::size_t>(size);
#endif
}

static unsigned char* ProtectedPage(bool readable) {
    const std::size_t bytes = PageBytes();
#ifdef _WIN32
    auto* page = static_cast<unsigned char*>(VirtualAlloc(nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    Require(page != nullptr);
    std::memset(page, 0x5a, bytes);
    DWORD previous = 0;
    Require(VirtualProtect(page, bytes, readable ? PAGE_READONLY : PAGE_NOACCESS, &previous) != 0);
#else
    void* mapped = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED);
    auto* page = static_cast<unsigned char*>(mapped);
    std::memset(page, 0x5a, bytes);
    Require(mprotect(page, bytes, readable ? PROT_READ : PROT_NONE) == 0);
#endif
    return page;
}

static void ReleasePage(unsigned char* page) {
#ifdef _WIN32
    VirtualFree(page, 0, MEM_RELEASE);
#else
    munmap(page, PageBytes());
#endif
}

static unsigned char* WritableThenReadOnlyPages() {
    const std::size_t bytes = PageBytes();
#ifdef _WIN32
    auto* pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, bytes * 2, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    Require(pages != nullptr);
    std::memset(pages, 0x5a, bytes * 2);
    DWORD previous = 0;
    Require(VirtualProtect(pages + bytes, bytes, PAGE_READONLY, &previous) != 0);
#else
    void* mapped = mmap(nullptr, bytes * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED);
    auto* pages = static_cast<unsigned char*>(mapped);
    std::memset(pages, 0x5a, bytes * 2);
    Require(mprotect(pages + bytes, bytes, PROT_READ) == 0);
#endif
    return pages;
}

static void ReleasePages(unsigned char* pages) {
#ifdef _WIN32
    VirtualFree(pages, 0, MEM_RELEASE);
#else
    munmap(pages, PageBytes() * 2);
#endif
}

static void RequireFaultAtPageBoundary() {
    const std::size_t page = PageBytes();
    unsigned char* pages = WritableThenReadOnlyPages();
    unsigned char* edge = pages + page - 8;
    GuestUuid sample{};
    sample.time_low = 0x01020304u;
    std::uint8_t encoded[16];
    std::memset(encoded, 0xa5, sizeof(encoded));
    Require(Throws([&] { uuid_enc_le_nid_postfix(edge, &sample); }));
    Require(Throws([&] { uuid_enc_be_nid_postfix(edge, &sample); }));
    Require(Throws([&] { uuid_dec_le_nid_postfix(encoded, reinterpret_cast<GuestUuid*>(edge)); }));
    Require(Throws([&] { uuid_dec_be_nid_postfix(encoded, reinterpret_cast<GuestUuid*>(edge)); }));
    for (std::size_t i = 0; i < page - 8; ++i) Require(pages[i] == 0x5a);
    for (std::size_t i = page; i < 2 * page; ++i) Require(pages[i] == 0x5a);
    ReleasePages(pages);
}

static void RequireGuestAccessGuards() {
    auto* readOnly = ProtectedPage(true);
    auto* unreadable = ProtectedPage(false);
    GuestUuid sample{};
    sample.time_low = 0x01020304u;
    std::uint8_t encoded[16];
    std::memset(encoded, 0xa5, sizeof(encoded));
    GuestUuid decoded{};
    decoded.time_low = 0xdeadbeefu;
    errno = 1234;
    Require(Throws([&] { uuid_enc_le_nid_postfix(readOnly, &sample); }));
    Require(Throws([&] { uuid_enc_be_nid_postfix(readOnly, &sample); }));
    Require(Throws([&] { uuid_enc_le_nid_postfix(encoded, reinterpret_cast<const GuestUuid*>(unreadable)); }));
    Require(Throws([&] { uuid_enc_be_nid_postfix(encoded, reinterpret_cast<const GuestUuid*>(unreadable)); }));
    Require(Throws([&] { uuid_dec_le_nid_postfix(unreadable, &decoded); }));
    Require(Throws([&] { uuid_dec_be_nid_postfix(unreadable, &decoded); }));
    Require(Throws([&] { uuid_dec_le_nid_postfix(encoded, reinterpret_cast<GuestUuid*>(readOnly)); }));
    Require(Throws([&] { uuid_dec_be_nid_postfix(encoded, reinterpret_cast<GuestUuid*>(readOnly)); }));
    Require(Throws([&] { uuid_enc_le_nid_postfix(encoded, nullptr); }));
    Require(Throws([&] { uuid_dec_be_nid_postfix(nullptr, &decoded); }));
    Require(errno == 1234);
    for (std::size_t i = 0; i < sizeof(encoded); ++i) Require(encoded[i] == 0xa5);
    Require(decoded.time_low == 0xdeadbeefu);
    for (std::size_t i = 0; i < PageBytes(); ++i) Require(readOnly[i] == 0x5a);
    ReleasePage(readOnly);
    ReleasePage(unreadable);
}

static void RequireReadWriteGuards() {
    auto* readOnly = ProtectedPage(true);
    auto* unreadable = ProtectedPage(false);
    const auto* badRead = reinterpret_cast<const GuestUuid*>(unreadable);
    auto* badWrite = reinterpret_cast<GuestUuid*>(readOnly);
    auto* badStatus = reinterpret_cast<std::uint32_t*>(readOnly);
    GuestUuid sample = Parse(Sample, 0);
    GuestUuid local{};
    char* text = nullptr;
    errno = 4321;
    Require(Throws([&] { uuid_compare_nid_postfix(badRead, &sample, nullptr); }));
    Require(Throws([&] { uuid_compare_nid_postfix(&sample, badRead, nullptr); }));
    Require(Throws([&] { uuid_compare_nid_postfix(nullptr, badRead, nullptr); }));
    Require(Throws([&] { uuid_equal_nid_postfix(badRead, &sample, nullptr); }));
    Require(Throws([&] { uuid_equal_nid_postfix(&sample, badRead, nullptr); }));
    Require(Throws([&] { uuid_equal_nid_postfix(badRead, nullptr, nullptr); }));
    Require(Throws([&] { uuid_is_nil_nid_postfix(badRead, nullptr); }));
    Require(Throws([&] { uuid_hash_nid_postfix(badRead, nullptr); }));
    Require(Throws([&] { uuid_to_string_nid_postfix(badRead, &text, nullptr); }));
    Require(Throws([&] { uuid_to_string_nid_postfix(&sample, reinterpret_cast<char**>(readOnly), nullptr); }));
    Require(Throws([&] { uuid_create_nil_nid_postfix(badWrite, nullptr); }));
    Require(Throws([&] { uuid_create_nil_nid_postfix(&local, badStatus); }));
    Require(Throws([&] { uuid_from_string_nid_postfix(reinterpret_cast<const char*>(unreadable), &local, nullptr); }));
    Require(Throws([&] { uuid_from_string_nid_postfix(Sample, badWrite, nullptr); }));
    Require(Throws([&] { uuid_from_string_nid_postfix(Sample, &local, badStatus); }));
    Require(Throws([&] { uuid_is_nil_nid_postfix(nullptr, badStatus); }));
    Require(errno == 4321);
    Require(text == nullptr);
    for (std::size_t i = 0; i < PageBytes(); ++i) Require(readOnly[i] == 0x5a);
    ReleasePage(readOnly);
    ReleasePage(unreadable);

    const std::size_t page = PageBytes();
    unsigned char* pages = WritableThenReadOnlyPages();
    char* terminated = reinterpret_cast<char*>(pages + page - (std::strlen(Sample) + 1));
    std::memcpy(terminated, Sample, std::strlen(Sample) + 1);
    GuestUuid parsed{};
    std::uint32_t status = 0xffffffffu;
    uuid_from_string_nid_postfix(terminated, &parsed, &status);
    Require(status == 0 && uuid_equal_nid_postfix(&parsed, &sample, nullptr) == 1);
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(pages + page, page, PAGE_NOACCESS, &previous) != 0);
#else
    Require(mprotect(pages + page, page, PROT_NONE) == 0);
#endif
    char* unterminated = reinterpret_cast<char*>(pages + page - 4);
    std::memcpy(unterminated, "0123", 4);
    Require(Throws([&] { uuid_from_string_nid_postfix(unterminated, &parsed, nullptr); }));
    ReleasePages(pages);
}

static int mockUuidgenCalls = 0;
static int mockUuidgenLastCount = 0;

static int APS5_VABI MockUuidgen(GuestUuid* destination, int count) {
    ++mockUuidgenCalls;
    mockUuidgenLastCount = count;
    if (count != 1) {
        *__error_nid_postfix() = 22;
        return -1;
    }
    const GuestUuid stub{0x11223344u, 0x5566u, 0x1777u, 0x89u, 0xabu, {0x02u, 0x20u, 0x30u, 0x40u, 0x50u, 0x60u}};
    if (!GuestCopyOut_nid_no_patch(destination, &stub, sizeof(stub))) {
        *__error_nid_postfix() = 14;
        return -1;
    }
    return 0;
}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    const GuestUuid sample = Parse(Sample, 0);
    Require(sample.time_low == 0x01234567u && sample.time_mid == 0x89abu && sample.time_hi_and_version == 0xcdefu);
    Require(sample.clock_seq_hi_and_reserved == 0x01 && sample.clock_seq_low == 0x23);
    const std::uint8_t node[6] = {0x45, 0x67, 0x89, 0xab, 0xcd, 0xef};
    Require(std::memcmp(sample.node, node, sizeof(node)) == 0);

    char* text = nullptr;
    std::uint32_t status = 0xffffffffu;
    uuid_to_string_nid_postfix(&sample, &text, &status);
    Require(status == 0 && text != nullptr);
    Require(std::strcmp(text, Sample) == 0);
    free_nid_postfix(text);

    GuestUuid nil = sample;
    status = 0xffffffffu;
    uuid_create_nil_nid_postfix(&nil, &status);
    Require(status == 0 && uuid_is_nil_nid_postfix(&nil, nullptr) == 1);
    Require(uuid_is_nil_nid_postfix(nullptr, nullptr) == 1);
    Require(uuid_is_nil_nid_postfix(&sample, nullptr) == 0);

    text = nullptr;
    uuid_to_string_nid_postfix(nullptr, &text, nullptr);
    Require(std::strcmp(text, "00000000-0000-0000-0000-000000000000") == 0);
    free_nid_postfix(text);

    Require(uuid_hash_nid_postfix(&sample, nullptr) == 0x4567);
    Require(uuid_hash_nid_postfix(nullptr, nullptr) == 0);

    const std::uint8_t be[16] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef, 0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef};
    std::uint8_t encoded[16];
    uuid_enc_be_nid_postfix(encoded, &sample);
    Require(std::memcmp(encoded, be, sizeof(be)) == 0);
    GuestUuid decoded{};
    uuid_dec_be_nid_postfix(encoded, &decoded);
    Require(uuid_equal_nid_postfix(&decoded, &sample, nullptr) == 1);

    const std::uint8_t le[16] = {0x67, 0x45, 0x23, 0x01, 0xab, 0x89, 0xef, 0xcd, 0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef};
    uuid_enc_le_nid_postfix(encoded, &sample);
    Require(std::memcmp(encoded, le, sizeof(le)) == 0);
    GuestUuid decodedLe{};
    uuid_dec_le_nid_postfix(encoded, &decodedLe);
    Require(uuid_equal_nid_postfix(&decodedLe, &sample, nullptr) == 1);

    const GuestUuid variantBad = Parse("01234567-89ab-cdef-f123-456789abcdef", 1);
    Require(variantBad.clock_seq_hi_and_reserved == 0xf1);
    Parse("01234567-89ab-cdef-0123-456789abcde", 2);
    GuestUuid kept = sample;
    uuid_from_string_nid_postfix("01234567-89ab-cdef-0123-45678zabcdef", &kept, &status);
    Require(status == 2 && uuid_equal_nid_postfix(&kept, &sample, nullptr) == 1);
    GuestUuid untouched{};
    uuid_from_string_nid_postfix("0123456789ab.cd.ef.01.23.45.67.89.ab", &untouched, &status);
    Require(status == 2);
    Require(uuid_is_nil_nid_postfix(&untouched, nullptr) == 1);

    GuestUuid empty = Parse("", 0);
    Require(uuid_is_nil_nid_postfix(&empty, nullptr) == 1);

    status = 9;
    uuid_from_string_nid_postfix("01234567-89ab-cdef-0123-456789abcdef", nullptr, &status);
    Require(status == 0);
    uuid_from_string_nid_postfix("01234567-89ab-cdef-0123-45678zabcdef", nullptr, &status);
    Require(status == 2);
    Require(Throws([&] { uuid_create_nil_nid_postfix(nullptr, &status); }));
    Require(Throws([&] { uuid_from_string_nid_postfix("", nullptr, &status); }));
    Require(Throws([&] { uuid_from_string_nid_postfix(nullptr, nullptr, &status); }));

    Require(uuid_compare_nid_postfix(nullptr, nullptr, nullptr) == 0);
    Require(uuid_compare_nid_postfix(nullptr, &sample, nullptr) == -1);
    Require(uuid_compare_nid_postfix(&sample, nullptr, nullptr) == 1);
    GuestUuid later = sample;
    later.time_low += 1;
    Require(uuid_compare_nid_postfix(&sample, &later, nullptr) == -1);
    Require(uuid_compare_nid_postfix(&later, &sample, nullptr) == 1);
    Require(uuid_compare_nid_postfix(&sample, &decoded, nullptr) == 0);

    Require(uuid_equal_nid_postfix(nullptr, &nil, nullptr) == 1);
    Require(uuid_equal_nid_postfix(&sample, &later, nullptr) == 0);
    RequireGuestAccessGuards();
    RequireFaultAtPageBoundary();
    RequireReadWriteGuards();

    {
        struct HookGuard {
            ~HookGuard() { RegisterUuidgen_nid_no_patch(nullptr); }
        } guard;

        GuestUuid created = sample;
        status = 77;
        *__error_nid_postfix() = 19;
        bool unregisteredThrew = false;
        try {
            uuid_create_nid_postfix(&created, &status);
        } catch (const std::runtime_error&) {
            unregisteredThrew = true;
        }
        Require(unregisteredThrew);
        Require(status == 77);
        Require(uuid_equal_nid_postfix(&created, &sample, nullptr) == 1);
        Require(*__error_nid_postfix() == 19);

        mockUuidgenCalls = 0;
        mockUuidgenLastCount = 0;
        RegisterUuidgen_nid_no_patch(&MockUuidgen);

        status = 99;
        *__error_nid_postfix() = 123;
        uuid_create_nid_postfix(&created, &status);
        Require(mockUuidgenCalls == 1 && mockUuidgenLastCount == 1);
        Require(status == 0);
        Require(*__error_nid_postfix() == 123);
        Require(created.time_low == 0x11223344u && created.time_mid == 0x5566u && created.time_hi_and_version == 0x1777u);
        Require(created.clock_seq_hi_and_reserved == 0x89u && created.clock_seq_low == 0xabu);

        created = sample;
        *__error_nid_postfix() = 45;
        uuid_create_nid_postfix(&created, nullptr);
        Require(mockUuidgenCalls == 2 && mockUuidgenLastCount == 1);
        Require(*__error_nid_postfix() == 45);
        Require(created.time_low == 0x11223344u);

        created = sample;
        *__error_nid_postfix() = 31;
        bool faultThrew = false;
        try {
            uuid_create_nid_postfix(&created, reinterpret_cast<std::uint32_t*>(0x10));
        } catch (const std::runtime_error&) {
            faultThrew = true;
        }
        Require(faultThrew);
        Require(mockUuidgenCalls == 2);
        Require(*__error_nid_postfix() == 31);
        Require(uuid_equal_nid_postfix(&created, &sample, nullptr) == 1);

        status = 55;
        *__error_nid_postfix() = 0;
        uuid_create_nid_postfix(nullptr, &status);
        Require(mockUuidgenCalls == 3 && mockUuidgenLastCount == 1);
        Require(status == 0);
        Require(*__error_nid_postfix() == 14);

        status = 66;
        *__error_nid_postfix() = 0;
        uuid_create_nid_postfix(reinterpret_cast<GuestUuid*>(0x10), &status);
        Require(mockUuidgenCalls == 4 && mockUuidgenLastCount == 1);
        Require(status == 0);
        Require(*__error_nid_postfix() == 14);
    }
    return 0;
}
