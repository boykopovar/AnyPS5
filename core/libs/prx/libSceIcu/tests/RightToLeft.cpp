#include "prx/libSceIcu/libSceIcu.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <stdexcept>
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

using UErrorCode = std::int32_t;
constexpr UErrorCode U_ZERO_ERROR = 0;
constexpr UErrorCode U_ILLEGAL_ARGUMENT_ERROR = 1;

using ULayoutType = std::int32_t;
constexpr ULayoutType ULOC_LAYOUT_LTR = 0;
constexpr ULayoutType ULOC_LAYOUT_RTL = 1;
constexpr ULayoutType ULOC_LAYOUT_TTB = 2;
constexpr ULayoutType ULOC_LAYOUT_BTT = 3;
constexpr ULayoutType ULOC_LAYOUT_UNKNOWN = 4;

struct Case {
    const char* locale;
    bool rightToLeft;
};

struct OrientationCase {
    const char* locale;
    ULayoutType expected;
};

void Expect(const Case& item) {
    const auto result = uloc_isRightToLeft_nid_postfix(item.locale);
    if (result == (item.rightToLeft ? 1 : 0)) return;
    std::fprintf(stderr, "uloc_isRightToLeft(\"%s\") returned %d, expected %d\n", item.locale, result, item.rightToLeft ? 1 : 0);
    std::abort();
}

void ExpectThrows(const char* locale) {
    try {
        uloc_isRightToLeft_nid_postfix(locale);
    } catch (const std::exception&) {
        return;
    }
    std::fprintf(stderr, "uloc_isRightToLeft(\"%s\") did not throw\n", locale ? locale : "null");
    std::abort();
}

void ExpectOrientation(const OrientationCase& item) {
    UErrorCode status = U_ZERO_ERROR;
    const auto result = uloc_getCharacterOrientation(item.locale, &status);
    if (result == item.expected && status == U_ZERO_ERROR) return;
    std::fprintf(stderr, "uloc_getCharacterOrientation(\"%s\") returned %d, status %d, expected %d\n",
                 item.locale ? item.locale : "null", static_cast<int>(result), static_cast<int>(status), static_cast<int>(item.expected));
    std::abort();
}

void Scripts() {
    for (const Case& item : std::initializer_list<Case>{
             {"ar_Arab", true}, {"en_Arab", true}, {"en-Arab", true}, {"en_arab", true}, {"en_ARAB_US", true},
             {"en_Hebr", true}, {"en_Thaa", true}, {"en_Syrc", true}, {"en_Adlm", true}, {"en_Nkoo", true},
             {"en_Rohg", true}, {"en_Aran", false}, {"en_Ougr", true}, {"en_Gara", true}, {"en_Sidt", true},
             {"ar_Latn", false}, {"he_Latn_IL", false}, {"fa_Cyrl", false}, {"ur_Hans", false},
             {"ar_Abcd", false}, {"he_Zzzz", false}, {"fa_Zyyy", false}, {"ar_Qaaa", false},
             {"en_Arab1", true}, {"en_Arab.UTF-8", true}, {"en_Arab@calendar=islamic", true}, {"en_Arab_IR", true},
             {"_Arab", true}, {"-Hebr", true}, {"und_Arab", true}, {"und-Hebr", true}, {"UND_HEBR_IL", true},
             {"x-foo_Arab", true}, {"abcdefghijk_Arab", true}, {"root-Arab", true}, {"root_Latn", false}}) {
        Expect(item);
    }
}

void CommonLanguages() {
    for (const Case& item : std::initializer_list<Case>{
             {"ar", true}, {"he", true}, {"fa", true}, {"AR", true}, {"He_IL", true}, {"fa-IR", true},
             {"ar.UTF-8", true}, {"ar@calendar=islamic", true}, {"ar-u-nu-arab", true}, {"ar_", true},
             {"en", false}, {"es", false}, {"pt", false}, {"zh", false}, {"ja", false}, {"ko", false},
             {"de", false}, {"fr", false}, {"it", false}, {"ru", false}, {"nl", false}, {"pl", false},
             {"th", false}, {"tr", false}, {"en-u-nu-arab", false}, {"ru_Arabic", false},
             {"ara", true}, {"HEB", true}, {"fas_IR", true}, {"eng", false}, {"zho_CN", false}, {"deu", false},
             {"ar_Arabx", true}, {"ar_Ara", true}, {"ar__Arab", true}, {"ar_EG_Arab", true}, {"en_US_Arab", false},
             {"root_US", false}, {"t", false}, {"ot", false}, {"n", false}, {"h", false}}) {
        Expect(item);
    }
}

void LikelySubtags() {
    for (const char* locale : {"", "ur", "ps_AF", "yi", "dv", "und", "und_", "und@x", "und.x", "root", "ROOT",
                               "r", "e", "oo", "iw", "per", "x-foo", "i_klingon", "abcdefgh", "abcdefghijk_",
                               "abcdefghijkl_Arab", "ur_Arabx", "@x", ".x", "_US"}) {
        ExpectThrows(locale);
    }
    try {
        const auto expected = uloc_isRightToLeft_nid_postfix(uloc_getDefault());
        if (uloc_isRightToLeft_nid_postfix(nullptr) != expected) {
            std::fprintf(stderr, "uloc_isRightToLeft(null) differs from the default locale\n");
            std::abort();
        }
    } catch (const std::exception&) {
        ExpectThrows(nullptr);
    }
}

void CharacterOrientation() {
    for (const OrientationCase& item : std::initializer_list<OrientationCase>{
             {"en", ULOC_LAYOUT_LTR},
             {"en_US", ULOC_LAYOUT_LTR},
             {"fr", ULOC_LAYOUT_LTR},
             {"ja", ULOC_LAYOUT_LTR},
             {"zh_Hans", ULOC_LAYOUT_LTR},
             {"hi", ULOC_LAYOUT_LTR},
             {"sv", ULOC_LAYOUT_LTR},
             {"und", ULOC_LAYOUT_LTR},
             {"ar", ULOC_LAYOUT_RTL},
             {"he", ULOC_LAYOUT_RTL},
             {"fa", ULOC_LAYOUT_RTL},
             {"ur", ULOC_LAYOUT_RTL},
             {"ps_AF", ULOC_LAYOUT_RTL},
             {"ar_EG", ULOC_LAYOUT_RTL},
             {"iw", ULOC_LAYOUT_RTL},
             {"sr_Latn", ULOC_LAYOUT_LTR},
             {"sr_Arab", ULOC_LAYOUT_RTL},
             {"az_Arab", ULOC_LAYOUT_RTL},
             {"", ULOC_LAYOUT_LTR},
             {nullptr, ULOC_LAYOUT_LTR}}) {
        ExpectOrientation(item);
    }
    if (uloc_getCharacterOrientation("en", nullptr) != ULOC_LAYOUT_UNKNOWN) {
        std::fprintf(stderr, "uloc_getCharacterOrientation with null status did not return ULOC_LAYOUT_UNKNOWN\n");
        std::abort();
    }
    if (uloc_getCharacterOrientation("ar", nullptr) != ULOC_LAYOUT_UNKNOWN) {
        std::fprintf(stderr, "uloc_getCharacterOrientation with null status and RTL locale did not return ULOC_LAYOUT_UNKNOWN\n");
        std::abort();
    }
    UErrorCode status = U_ILLEGAL_ARGUMENT_ERROR;
    const auto preset = uloc_getCharacterOrientation("en", &status);
    if (preset != ULOC_LAYOUT_UNKNOWN || status != U_ILLEGAL_ARGUMENT_ERROR) {
        std::fprintf(stderr, "uloc_getCharacterOrientation with preset failure status failed\n");
        std::abort();
    }
    status = U_ILLEGAL_ARGUMENT_ERROR;
    const auto presetRtl = uloc_getCharacterOrientation("ar", &status);
    if (presetRtl != ULOC_LAYOUT_UNKNOWN || status != U_ILLEGAL_ARGUMENT_ERROR) {
        std::fprintf(stderr, "uloc_getCharacterOrientation with preset failure status for RTL failed\n");
        std::abort();
    }
    status = U_ZERO_ERROR;
    if (uloc_getCharacterOrientation("abcdefghijkl_Arab", &status) != ULOC_LAYOUT_UNKNOWN) {
        std::fprintf(stderr, "uloc_getCharacterOrientation with invalid locale did not return ULOC_LAYOUT_UNKNOWN\n");
        std::abort();
    }
}

template <typename TAction>
void ExpectInvalidArgument(TAction action, const char* label) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    std::fprintf(stderr, "RightToLeft guarded check did not throw invalid_argument: %s\n", label);
    std::abort();
}

struct GuardedPages {
    unsigned char* base = nullptr;
    std::size_t pageSize = 4096;

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        if (!base) std::abort();
        DWORD previous = 0;
        if (VirtualProtect(base + pageSize, pageSize, PAGE_NOACCESS, &previous) == 0) std::abort();
#else
        const long size = sysconf(_SC_PAGESIZE);
        pageSize = size > 0 ? static_cast<std::size_t>(size) : 4096;
        void* mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped == MAP_FAILED) std::abort();
        base = static_cast<unsigned char*>(mapped);
        if (mprotect(base + pageSize, pageSize, PROT_NONE) != 0) std::abort();
#endif
    }

    ~GuardedPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 2);
#endif
    }

    unsigned char* Guard() const { return base + pageSize; }
};

void GuardedPointers() {
    GuardedPages pages;
    auto* guardText = reinterpret_cast<const char*>(pages.Guard());
    auto* guardStatus = reinterpret_cast<std::int32_t*>(pages.Guard());
    auto* straddlingStatus = reinterpret_cast<std::int32_t*>(pages.Guard() - 2);
    unsigned char* unterminated = pages.Guard() - 4;
    std::memcpy(unterminated, "en_A", 4);

    errno = EAGAIN;
    ExpectInvalidArgument([&] { (void)uloc_isRightToLeft_nid_postfix(guardText); }, "isRightToLeft guard locale");
    ExpectInvalidArgument([&] { (void)uloc_isRightToLeft_nid_postfix(reinterpret_cast<const char*>(unterminated)); }, "isRightToLeft unterminated locale");

    std::int32_t status = 0;
    ExpectInvalidArgument([&] { (void)uloc_getCharacterOrientation("en", guardStatus); }, "orientation guard status");
    ExpectInvalidArgument([&] { (void)uloc_getCharacterOrientation("en", straddlingStatus); }, "orientation straddling status");
    ExpectInvalidArgument([&] { (void)uloc_getCharacterOrientation(guardText, &status); }, "orientation guard locale");
    ExpectInvalidArgument([&] { (void)uloc_getCharacterOrientation(reinterpret_cast<const char*>(unterminated), &status); }, "orientation unterminated locale");

    if (errno != EAGAIN || status != 0) {
        std::fprintf(stderr, "RightToLeft guarded check altered errno or status\n");
        std::abort();
    }

    unsigned char* boundaryRtl = pages.Guard() - 3;
    boundaryRtl[0] = 'a';
    boundaryRtl[1] = 'r';
    boundaryRtl[2] = '\0';
    if (uloc_isRightToLeft_nid_postfix(reinterpret_cast<const char*>(boundaryRtl)) != 1 ||
        uloc_getCharacterOrientation(reinterpret_cast<const char*>(boundaryRtl), &status) != 1 ||
        status != 0) {
        std::fprintf(stderr, "RightToLeft boundary-terminated locale failed\n");
        std::abort();
    }
}

}

int main() {
    Scripts();
    CommonLanguages();
    LikelySubtags();
    CharacterOrientation();
    GuardedPointers();
    return 0;
}
