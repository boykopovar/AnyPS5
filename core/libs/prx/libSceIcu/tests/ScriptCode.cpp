#include "prx/libSceIcu/ScriptCode.hpp"
#include "prx/libSceIcu/include/Availability.hpp"
#include "ucmndata.h"
#include "udataswp.h"
#include "unicode/udata.h"
#include "unicode/uscript.h"
#include "uresdata.h"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr std::int32_t Success = 0;
constexpr std::int32_t BufferOverflow = 15;
constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t MemoryAllocation = 7;
constexpr std::int32_t Sentinel = -7;
constexpr std::int32_t Common = 0;
constexpr std::int32_t Latin = 25;
constexpr std::int32_t Han = 17;
constexpr std::int32_t Hangul = 18;
constexpr std::int32_t Hiragana = 20;
constexpr std::int32_t Katakana = 22;
constexpr std::int32_t Bopomofo = 5;
constexpr std::int32_t Cyrillic = 8;
constexpr std::int32_t SimplifiedHan = 73;

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::abort();
}

void ExpectInt(std::int64_t actual, std::int64_t expected, const char* what) {
    if (actual == expected) return;
    std::fprintf(stderr, "%s returned %lld, expected %lld\n", what, static_cast<long long>(actual), static_cast<long long>(expected));
    std::abort();
}

template <typename Exception, typename Function>
void ExpectThrow(Function function, const char* what) {
    try {
        function();
    } catch (const Exception&) {
        return;
    }
    Expect(false, what);
}

void ExpectCodes(const char* name, std::int32_t capacity, std::int32_t expectedLength, const std::int32_t* expected,
                 std::int32_t expectedStatus, const char* what) {
    std::int32_t buffer[4] = {Sentinel, Sentinel, Sentinel, Sentinel};
    std::int32_t status = Success;
    ExpectInt(uscript_getCode_nid_postfix(name, buffer, capacity, &status), expectedLength, what);
    ExpectInt(status, expectedStatus, what);
    for (std::int32_t i = 0; i < capacity; ++i) {
        ExpectInt(buffer[i], expected[i], what);
    }
    for (std::int32_t i = capacity; i < 4; ++i) {
        ExpectInt(buffer[i], Sentinel, what);
    }
}

void CheckScriptNames() {
    std::int32_t buffer[2] = {Sentinel, Sentinel};
    std::int32_t status = Success;
    ExpectInt(uscript_getCode_nid_postfix("Latn", buffer, 1, &status), 1, "Latn");
    ExpectInt(status, Success, "Latn status");
    ExpectInt(buffer[0], Latin, "Latn code");
    ExpectInt(buffer[1], Sentinel, "Latn untouched");

    status = Success;
    ExpectInt(uscript_getCode_nid_postfix("Latin", buffer, 2, &status), 1, "Latin");
    ExpectInt(status, Success, "Latin status");
    ExpectInt(buffer[0], Latin, "Latin code");
    ExpectInt(buffer[1], Sentinel, "Latin untouched after capacity 2");

    status = Success;
    buffer[0] = Sentinel;
    ExpectInt(uscript_getCode_nid_postfix("Common", buffer, 1, &status), 1, "Common");
    ExpectInt(status, Success, "Common status");
    ExpectInt(buffer[0], Common, "Common code");

    status = Success;
    buffer[0] = Sentinel;
    ExpectInt(uscript_getCode_nid_postfix("Hani", buffer, 1, &status), 1, "Hani");
    ExpectInt(buffer[0], Han, "Hani code");

    status = Success;
    buffer[0] = Sentinel;
    ExpectInt(uscript_getCode_nid_postfix("Hans", buffer, 1, &status), 1, "Hans");
    ExpectInt(status, Success, "Hans status");
    ExpectInt(buffer[0], SimplifiedHan, "Hans code is not folded for a direct name");

    status = Success;
    buffer[0] = Sentinel;
    ExpectInt(uscript_getCode_nid_postfix("Latn", buffer, 0, &status), 1, "Latn capacity zero");
    ExpectInt(status, BufferOverflow, "Latn capacity zero status");
    ExpectInt(buffer[0], Sentinel, "Latn capacity zero untouched");

    status = Success;
    ExpectInt(uscript_getCode_nid_postfix("Latn", nullptr, 0, &status), 1, "Latn null destination");
    ExpectInt(status, BufferOverflow, "Latn null destination status");
}

void CheckLocaleNames() {
    constexpr std::int32_t japanese[] = {Katakana, Hiragana, Han};
    constexpr std::int32_t korean[] = {Hangul, Han};
    constexpr std::int32_t hanBopomofo[] = {Han, Bopomofo};
    constexpr std::int32_t latinOnly[] = {Latin};
    constexpr std::int32_t hanOnly[] = {Han};

    ExpectCodes("ja", 3, 3, japanese, Success, "ja");
    ExpectCodes("ko", 2, 2, korean, Success, "ko");
    ExpectCodes("zh_Hant", 2, 2, hanBopomofo, Success, "zh_Hant");
    ExpectCodes("en_Latn", 1, 1, latinOnly, Success, "en_Latn");
    ExpectCodes("zh_Hans", 1, 1, hanOnly, Success, "zh_Hans folds to Han");
    ExpectCodes("ja-JP", 3, 3, japanese, Success, "ja-JP");

    std::int32_t buffer[4] = {Sentinel, Sentinel, Sentinel, Sentinel};
    std::int32_t status = Success;
    ExpectInt(uscript_getCode_nid_postfix("ja", buffer, 2, &status), 3, "ja short capacity");
    ExpectInt(status, BufferOverflow, "ja short capacity status");
    ExpectInt(buffer[0], Sentinel, "ja short capacity untouched");
    ExpectInt(buffer[1], Sentinel, "ja short capacity untouched");

    status = Success;
    ExpectInt(uscript_getCode_nid_postfix("zh-Hant-TW", buffer, 1, &status), 2, "zh-Hant-TW short capacity");
    ExpectInt(status, BufferOverflow, "zh-Hant-TW short capacity status");
    ExpectInt(buffer[0], Sentinel, "zh-Hant-TW short capacity untouched");

    status = Success;
    ExpectInt(uscript_getCode_nid_postfix("ko", nullptr, 0, &status), 2, "ko null destination");
    ExpectInt(status, BufferOverflow, "ko null destination status");
}

void CheckArgumentErrors() {
    std::int32_t buffer[2] = {Sentinel, Sentinel};
    std::int32_t status = Success;
    ExpectInt(uscript_getCode_nid_postfix(nullptr, buffer, 1, &status), 0, "null name");
    ExpectInt(status, IllegalArgument, "null name status");
    ExpectInt(buffer[0], Sentinel, "null name untouched");

    status = Success;
    ExpectInt(uscript_getCode_nid_postfix("Latn", nullptr, 1, &status), 0, "null destination with capacity");
    ExpectInt(status, IllegalArgument, "null destination with capacity status");

    status = Success;
    ExpectInt(uscript_getCode_nid_postfix("Latn", buffer, -1, &status), 0, "negative capacity");
    ExpectInt(status, IllegalArgument, "negative capacity status");
    ExpectInt(buffer[0], Sentinel, "negative capacity untouched");

    status = IllegalArgument;
    ExpectInt(uscript_getCode_nid_postfix("Latn", buffer, 1, &status), 0, "incoming failure");
    ExpectInt(status, IllegalArgument, "incoming failure status unchanged");
    ExpectInt(buffer[0], Sentinel, "incoming failure untouched");

    status = MemoryAllocation;
    ExpectInt(uscript_getCode_nid_postfix("ja", buffer, 2, &status), 0, "incoming failure with locale");
    ExpectInt(status, MemoryAllocation, "incoming failure with locale status unchanged");
    ExpectInt(buffer[0], Sentinel, "incoming failure with locale untouched");

    ExpectThrow<std::invalid_argument>([] { uscript_getCode_nid_postfix("Latn", nullptr, 0, nullptr); }, "null error pointer");
}

void ExpectNative(const char* name) {
    for (const std::int32_t capacity : {0, 1, 2, 3, 4}) {
        std::int32_t guest[4] = {Sentinel, Sentinel, Sentinel, Sentinel};
        std::int32_t native[4] = {Sentinel, Sentinel, Sentinel, Sentinel};
        std::int32_t guestStatus = Success;
        UErrorCode nativeStatus = U_ZERO_ERROR;
        const auto guestLength = uscript_getCode_nid_postfix(name, capacity ? guest : nullptr, capacity, &guestStatus);
        const auto nativeLength =
            uscript_getCode(name, capacity ? reinterpret_cast<UScriptCode*>(native) : nullptr, capacity, &nativeStatus);
        ExpectInt(guestLength, nativeLength, name);
        ExpectInt(guestStatus, nativeStatus, name);
        for (std::int32_t i = 0; i < 4; ++i) ExpectInt(guest[i], native[i], name);
    }
}

void CheckAgainstNative() {
    for (const char* name : {"en_US", "en", "sr", "zh_TW", "Hans_CN", "und", "", "xx_YY", "ar-EG", "Latn_US"}) {
        ExpectNative(name);
    }
}

bool RegisterLanguageInfo(const char* path) {
    struct SingleResourcePackage {
        DataHeader header;
        std::uint32_t count;
        std::uint32_t reserved;
        const char* name;
        const void* resource;
    };
    std::ifstream input(path, std::ios::binary);
    static std::vector<char> resource{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    if (resource.empty()) return false;
    const auto length = static_cast<std::int32_t>(resource.size());
    UErrorCode status = U_ZERO_ERROR;
    auto* swapper = udata_openSwapperForInputData(resource.data(), length, U_IS_BIG_ENDIAN, U_CHARSET_FAMILY, &status);
    if (U_SUCCESS(status)) {
        ures_swap(swapper, resource.data(), length, resource.data(), &status);
        udata_closeSwapper(swapper);
    }
    if (U_FAILURE(status)) return false;
    alignas(16) static const SingleResourcePackage package{
        {{sizeof(DataHeader), 0xda, 0x27}, {sizeof(UDataInfo), 0, U_IS_BIG_ENDIAN, U_CHARSET_FAMILY, U_SIZEOF_UCHAR,
          0, {'T', 'o', 'C', 'P'}, {1, 0, 0, 0}, {}}},
        1, 0, U_ICUDATA_NAME "/langInfo.res", resource.data()
    };
    UErrorCode nativeStatus = U_ZERO_ERROR;
    udata_setCommonData(&package, &nativeStatus);
    std::int32_t guestStatus = Success;
    udata_setCommonData_nid_postfix(&package, &guestStatus);
    return nativeStatus == U_ZERO_ERROR && guestStatus == Success;
}

void CheckWithLikelySubtags(const char* path) {
    Expect(RegisterLanguageInfo(path), "could not register langInfo.res");
    constexpr std::int32_t latinOnly[] = {Latin};
    constexpr std::int32_t cyrillicOnly[] = {Cyrillic};
    constexpr std::int32_t hanBopomofo[] = {Han, Bopomofo};
    ExpectCodes("en_US", 1, 1, latinOnly, Success, "en_US with likely subtags");
    ExpectCodes("en", 1, 1, latinOnly, Success, "en with likely subtags");
    ExpectCodes("sr", 1, 1, cyrillicOnly, Success, "sr with likely subtags");
    ExpectCodes("zh_TW", 2, 2, hanBopomofo, Success, "zh_TW with likely subtags");
    std::int32_t buffer[4] = {Sentinel, Sentinel, Sentinel, Sentinel};
    std::int32_t status = Success;
    ExpectInt(uscript_getCode_nid_postfix("zh_TW", buffer, 1, &status), 2, "zh_TW short capacity");
    ExpectInt(status, BufferOverflow, "zh_TW short capacity status");
    ExpectInt(buffer[0], Sentinel, "zh_TW short capacity untouched");
    ExpectCodes("Old_Italic", 1, 1, latinOnly, Success, "Old_Italic resolves as a locale in ICU 68.2");
    for (const char* name : {"en_US", "en", "sr", "zh_TW", "Hans_CN", "und", "", "xx_YY", "ar-EG", "mn_MN", "ks", "pa_PK",
                             "uz_AF", "az_IR"}) {
        ExpectNative(name);
    }
}

struct GuardedPages {
    unsigned char* base = nullptr;
    std::size_t pageSize = 4096;

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 3, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Expect(base != nullptr, "VirtualAlloc");
        DWORD previous = 0;
        Expect(VirtualProtect(base, pageSize, PAGE_READONLY, &previous) != 0, "VirtualProtect readonly");
        Expect(VirtualProtect(base + pageSize * 2, pageSize, PAGE_NOACCESS, &previous) != 0, "VirtualProtect guard");
#else
        const long size = sysconf(_SC_PAGESIZE);
        pageSize = size > 0 ? static_cast<std::size_t>(size) : 4096;
        void* mapped = mmap(nullptr, pageSize * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Expect(mapped != MAP_FAILED, "mmap");
        base = static_cast<unsigned char*>(mapped);
        Expect(mprotect(base, pageSize, PROT_READ) == 0, "mprotect readonly");
        Expect(mprotect(base + pageSize * 2, pageSize, PROT_NONE) == 0, "mprotect guard");
#endif
    }

    ~GuardedPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 3);
#endif
    }

    unsigned char* ReadOnly() const { return base; }
    unsigned char* Guard() const { return base + pageSize * 2; }
};

void CheckGuardedPointers() {
    GuardedPages pages;
    auto* guardText = reinterpret_cast<const char*>(pages.Guard());
    auto* guardInt = reinterpret_cast<std::int32_t*>(pages.Guard());
    auto* roInt = reinterpret_cast<std::int32_t*>(pages.ReadOnly());
    auto* straddlingInt = reinterpret_cast<std::int32_t*>(pages.Guard() - 2);
    unsigned char* unterminated = pages.Guard() - 4;
    std::memcpy(unterminated, "Latn", 4);

    std::int32_t buffer[4] = {Sentinel, Sentinel, Sentinel, Sentinel};
    std::int32_t status = Success;

    errno = EAGAIN;
    ExpectThrow<std::invalid_argument>([&] { uscript_getCode_nid_postfix(guardText, buffer, 4, &status); }, "guard name");
    ExpectThrow<std::invalid_argument>([&] { uscript_getCode_nid_postfix(reinterpret_cast<const char*>(unterminated), buffer, 4, &status); }, "unterminated name");
    ExpectThrow<std::invalid_argument>([&] { uscript_getCode_nid_postfix("Latn", buffer, 4, guardInt); }, "guard error");
    ExpectThrow<std::invalid_argument>([&] { uscript_getCode_nid_postfix("Latn", buffer, 4, straddlingInt); }, "straddling error");
    ExpectThrow<std::invalid_argument>([&] { uscript_getCode_nid_postfix("Latn", guardInt, 1, &status); }, "guard fillIn");
    ExpectThrow<std::invalid_argument>([&] { uscript_getCode_nid_postfix("Latn", roInt, 1, &status); }, "readonly fillIn");
    ExpectThrow<std::invalid_argument>([&] { uscript_getCode_nid_postfix("Latn", straddlingInt, 1, &status); }, "straddling fillIn");
    ExpectThrow<std::invalid_argument>([&] { uscript_getCode_nid_postfix(nullptr, buffer, 1, roInt); }, "readonly error on illegal argument");
    ExpectThrow<std::invalid_argument>([&] { uscript_getCode_nid_postfix("Latn", buffer, 0, roInt); }, "readonly error on overflow");
    Expect(errno == EAGAIN, "guarded rejections preserve errno");
    ExpectInt(status, Success, "guarded rejections preserve status");
    ExpectInt(buffer[0], Sentinel, "guarded rejections leave buffer untouched");

    unsigned char* boundaryLatn = pages.Guard() - 5;
    std::memcpy(boundaryLatn, "Latn", 5);
    ExpectInt(uscript_getCode_nid_postfix(reinterpret_cast<const char*>(boundaryLatn), buffer, 1, &status), 1, "boundary-terminated Latn");
    ExpectInt(status, Success, "boundary-terminated status");
    ExpectInt(buffer[0], Latin, "boundary-terminated code");
    Expect(errno == EAGAIN, "boundary-terminated preserves errno");
}

}

int main(int argc, char** argv) {
    if (argc == 2) {
        CheckWithLikelySubtags(argv[1]);
        return 0;
    }
    CheckScriptNames();
    CheckLocaleNames();
    CheckArgumentErrors();
    CheckAgainstNative();
    CheckGuardedPointers();
    return 0;
}
