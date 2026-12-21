#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libfontconfig/libfontconfig.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "fontconfig check failed at line %d\n", line);
        std::abort();
    }
}
#define Check(value) Require((value), __LINE__)

static bool Same(const FcMatrix& matrix, double xx, double xy, double yx, double yy) {
    return matrix.xx == xx && matrix.xy == xy && matrix.yx == yx && matrix.yy == yy;
}

static void CheckMatrix() {
    const FcMatrix first = {1, 2, 3, 4};
    const FcMatrix second = {5, 6, 7, 8};
    FcMatrix result = {};
    FcMatrixMultiply(&result, &first, &second);
    Check(Same(result, 19, 22, 43, 50));
    FcMatrixMultiply(&result, &second, &first);
    Check(Same(result, 23, 34, 31, 46));

    FcMatrix left = first;
    FcMatrixMultiply(&left, &left, &second);
    Check(Same(left, 19, 22, 43, 50));
    FcMatrix right = second;
    FcMatrixMultiply(&right, &first, &right);
    Check(Same(right, 19, 22, 43, 50));
    FcMatrix both = first;
    FcMatrixMultiply(&both, &both, &both);
    Check(Same(both, 7, 10, 15, 22));

    errno = 71;
    FcMatrixMultiply(nullptr, &first, &second);
    FcMatrixMultiply(&result, nullptr, &second);
    FcMatrixMultiply(&result, &first, nullptr);
    FcMatrixMultiply(reinterpret_cast<FcMatrix*>(0x10), &first, &second);
    FcMatrixMultiply(&result, reinterpret_cast<const FcMatrix*>(0x10), &second);
    FcMatrixMultiply(&result, &first, reinterpret_cast<const FcMatrix*>(0x10));
    Check(errno == 71);
}

static void CheckNullSets() {
    FcCharSetDestroy(nullptr);
    FcCharSet* set = FcCharSetCreate();
    Check(set != nullptr);
    int changed = 7;
    Check(FcCharSetAddChar(nullptr, 'a') == 0);
    Check(FcCharSetMerge(nullptr, set, &changed) == 0);
    Check(FcCharSetMerge(set, nullptr, &changed) == 0);
    Check(changed == 7);
    Check(FcCharSetSubtractCount(nullptr, set) == 0);
    Check(FcCharSetSubtractCount(set, nullptr) == 0);
    FcCharSetDestroy(set);
}

static void CheckSubtract() {
    FcCharSet* first = FcCharSetCreate();
    FcCharSet* second = FcCharSetCreate();
    Check(FcCharSetSubtractCount(first, second) == 0);
    for (uint32_t character : {0x0u, 0x1Fu, 0x20u, 0xFFu, 0x100u, 0x10FFFFu}) {
        Check(FcCharSetAddChar(first, character) == 1);
    }
    Check(FcCharSetAddChar(first, 0x20) == 1);
    Check(FcCharSetSubtractCount(first, second) == 6);
    Check(FcCharSetSubtractCount(second, first) == 0);
    Check(FcCharSetSubtractCount(first, first) == 0);
    Check(FcCharSetAddChar(second, 0x1F) == 1);
    Check(FcCharSetAddChar(second, 0x100) == 1);
    Check(FcCharSetAddChar(second, 'a') == 1);
    Check(FcCharSetSubtractCount(first, second) == 4);
    Check(FcCharSetSubtractCount(second, first) == 1);
    FcCharSetDestroy(second);
    FcCharSetDestroy(first);
}

static void CheckCharacterRange() {
    FcCharSet* set = FcCharSetCreate();
    FcCharSet* empty = FcCharSetCreate();
    Check(FcCharSetAddChar(set, 0x01000000) == 0);
    Check(FcCharSetAddChar(set, 0x01000041) == 0);
    Check(FcCharSetAddChar(set, 0xFFFFFFFF) == 0);
    Check(FcCharSetSubtractCount(set, empty) == 0);
    Check(FcCharSetAddChar(set, 0x00FFFFFF) == 1);
    Check(FcCharSetSubtractCount(set, empty) == 1);
    Check(FcCharSetAddChar(set, 0x01000041) == 0);
    Check(FcCharSetSubtractCount(set, empty) == 1);
    Check(FcCharSetAddChar(set, 0x41) == 1);
    Check(FcCharSetSubtractCount(set, empty) == 2);
    FcCharSetDestroy(empty);
    FcCharSetDestroy(set);
}

static void CheckCharacterAliasesExistingLeaf() {
    FcCharSet* set = FcCharSetCreate();
    FcCharSet* low = FcCharSetCreate();
    Check(FcCharSetAddChar(set, 0x42) == 1);
    Check(FcCharSetAddChar(set, 0x01000041) == 1);
    Check(FcCharSetAddChar(low, 0x41) == 1);
    Check(FcCharSetAddChar(low, 0x42) == 1);
    Check(FcCharSetSubtractCount(set, low) == 0);
    Check(FcCharSetSubtractCount(low, set) == 0);
    FcCharSetDestroy(low);
    FcCharSetDestroy(set);
}

static void CheckMerge() {
    FcCharSet* target = FcCharSetCreate();
    FcCharSet* source = FcCharSetCreate();
    Check(FcCharSetAddChar(target, 'a') == 1);
    Check(FcCharSetAddChar(source, 'a') == 1);
    Check(FcCharSetAddChar(source, 0x3042) == 1);

    int changed = 0;
    errno = 71;
    Check(FcCharSetMerge(target, source, reinterpret_cast<int*>(0x10)) == 0);
    Check(errno == 71);
    Check(FcCharSetMerge(target, source, &changed) == 1);
    Check(changed == 1);
    Check(FcCharSetSubtractCount(source, target) == 0);
    Check(FcCharSetSubtractCount(target, source) == 0);

    changed = 7;
    Check(FcCharSetMerge(target, source, &changed) == 1);
    Check(changed == 0);
    Check(FcCharSetMerge(target, target, &changed) == 1);
    Check(changed == 0);

    Check(FcCharSetAddChar(source, 'b') == 1);
    Check(FcCharSetMerge(target, source, nullptr) == 1);
    Check(FcCharSetSubtractCount(source, target) == 0);
    Check(FcCharSetMerge(target, target, nullptr) == 1);
    Check(FcCharSetSubtractCount(target, source) == 0);
    FcCharSetDestroy(source);
    FcCharSetDestroy(target);
}

static bool ThrowsWith(void (*action)(), const char* message) {
    try {
        action();
    } catch (const std::exception& error) {
        return std::strstr(error.what(), message) != nullptr;
    }
    return false;
}

static bool Faults(void (*action)()) {
    return ThrowsWith(action, "called with an input the console module faults on");
}

static bool Unimplemented(void (*action)()) {
    return ThrowsWith(action, "not implemented");
}

static FcPattern* queryPattern = nullptr;

static void CheckConfigurationQueries() {
    FcPattern* pattern = FcPatternCreate();
    queryPattern = pattern;
    Check(pattern != nullptr);
    FcObjectSet* objects = FcObjectSetBuild("family", "style", nullptr);
    Check(objects != nullptr);
    Check(FcFontList(nullptr, nullptr, nullptr) == nullptr);
    Check(FcFontList(nullptr, pattern, objects) == nullptr);
    Check(FcFontList(FcConfigCreate(), pattern, nullptr) == nullptr);
    FcFontSet* set = FcFontSetCreate();
    Check(set != nullptr);
    FcFontSet* sets[] = {set};
    for (const int count : {0, 1}) {
        FcResult result = FcResultMatch;
        Check(FcFontSetMatch(nullptr, sets, count, pattern, &result) == nullptr);
        Check(result == FcResultNoMatch);
    }
    FcResult result = FcResultOutOfMemory;
    Check(FcFontSetMatch(FcConfigGetCurrent(), sets, 1, pattern, &result) == nullptr && result == FcResultNoMatch);
    Check(Faults([] { FcFontSet* none[] = {nullptr}; FcFontSetMatch(nullptr, none, 1, queryPattern, nullptr); }));
    Check(Faults([] { FcFontSetMatch(nullptr, nullptr, 0, nullptr, nullptr); }));
    Check(Unimplemented([] { FcResult unused; FcFontSetMatch(nullptr, nullptr, 0, queryPattern, &unused); }));
    Check(Unimplemented([] { FcFontSet* none[] = {nullptr}; FcResult unused; FcFontSetMatch(nullptr, none, 1, nullptr, &unused); }));
    {
        FcResult initial = FcResultMatch;
        void* page = nullptr;
        std::size_t pageSize = 0;
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        page = VirtualAlloc(nullptr, pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Check(page != nullptr);
        std::memcpy(page, &initial, sizeof(initial));
        DWORD previous = 0;
        Check(VirtualProtect(page, pageSize, PAGE_READONLY, &previous) != 0);
#else
        const long size = sysconf(_SC_PAGESIZE);
        Check(size > 0);
        pageSize = static_cast<std::size_t>(size);
        page = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Check(page != MAP_FAILED);
        std::memcpy(page, &initial, sizeof(initial));
        Check(mprotect(page, pageSize, PROT_READ) == 0);
#endif
        auto* roResult = static_cast<FcResult*>(page);
        auto* badResult = reinterpret_cast<FcResult*>(std::uintptr_t{0x10});
        for (FcResult* target : {badResult, roResult}) {
            errno = 71;
            bool threw = false;
            try { FcFontSetMatch(nullptr, sets, 1, queryPattern, target); } catch (const std::runtime_error&) { threw = true; }
            Check(threw && errno == 71);
            errno = 71;
            threw = false;
            try { FcFontMatch(nullptr, queryPattern, target); } catch (const std::runtime_error&) { threw = true; }
            Check(threw && errno == 71);
            errno = 71;
            threw = false;
            try { FcFontSort(nullptr, queryPattern, 1, nullptr, target); } catch (const std::runtime_error&) { threw = true; }
            Check(threw && errno == 71);
        }
#ifdef _WIN32
        VirtualFree(page, 0, MEM_RELEASE);
#else
        munmap(page, pageSize);
#endif
    }
    for (FcConfig* config : {static_cast<FcConfig*>(nullptr), FcConfigCreate()}) {
        FcResult matched = FcResultMatch;
        Check(FcFontMatch(config, pattern, &matched) == nullptr && matched == FcResultNoMatch);
        FcCharSet* coverage = reinterpret_cast<FcCharSet*>(&matched);
        for (const FcBool trim : {0, 1}) {
            FcResult sorted = FcResultTypeMismatch;
            Check(FcFontSort(config, pattern, trim, &coverage, &sorted) == nullptr && sorted == FcResultNoMatch);
            Check(coverage == reinterpret_cast<FcCharSet*>(&matched));
            sorted = FcResultMatch;
            Check(FcFontSort(config, pattern, trim, nullptr, &sorted) == nullptr && sorted == FcResultNoMatch);
        }
    }
    Check(Faults([] { FcFontMatch(nullptr, queryPattern, nullptr); }));
    Check(Faults([] { FcFontMatch(nullptr, nullptr, nullptr); }));
    Check(Unimplemented([] { FcResult unused; FcFontMatch(nullptr, nullptr, &unused); }));
    Check(Faults([] { FcFontSort(nullptr, queryPattern, 1, nullptr, nullptr); }));
    Check(Faults([] { FcFontSort(nullptr, nullptr, 0, nullptr, nullptr); }));
    Check(Unimplemented([] { FcResult unused; FcFontSort(nullptr, nullptr, 1, nullptr, &unused); }));
    for (const int kind : {-1, 0, 1, 2, 3, 0x7fffffff}) {
        Check(FcConfigSubstitute(nullptr, pattern, kind) == 0);
        Check(FcConfigSubstitute(nullptr, nullptr, kind) == 0);
    }
    FcFontSetDestroy(set);
    FcObjectSetDestroy(objects);
    FcPatternDestroy_nid_postfix(pattern);
}

static void CheckFaultedCharSets() {
    FcCharSet* valid = FcCharSetCreate();
    Check(valid != nullptr);
    Check(FcCharSetAddChar(valid, 'a') == 1);
    auto* bad = reinterpret_cast<FcCharSet*>(0x10);
    int changed = 7;
    errno = 71;
    FcCharSetDestroy(bad);
    Check(FcCharSetAddChar(bad, 'a') == 0);
    Check(FcCharSetSubtractCount(bad, valid) == 0);
    Check(FcCharSetSubtractCount(valid, bad) == 0);
    Check(FcCharSetMerge(bad, valid, &changed) == 0 && changed == 7);
    Check(FcCharSetMerge(valid, bad, &changed) == 0 && changed == 7);
    Check(FcCharSetMerge(valid, valid, reinterpret_cast<int*>(0x10)) == 0);
    Check(errno == 71);
    FcCharSetDestroy(valid);
    errno = 71;
    FcCharSetDestroy(valid);
    Check(FcCharSetAddChar(valid, 'b') == 0);
    Check(errno == 71);
}

int main() {
    CheckMatrix();
    CheckNullSets();
    CheckSubtract();
    CheckCharacterRange();
    CheckCharacterAliasesExistingLeaf();
    CheckMerge();
    CheckConfigurationQueries();
    CheckFaultedCharSets();
    return 0;
}
