#include "prx/libfontconfig/libfontconfig.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <stdexcept>
#include <string>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "Fontconfig match check failed at line %d\n", line);
    std::abort();
}

#define CHECK(value) Require((value), __LINE__)

static const FcChar8* Text(const char* text) {
    return reinterpret_cast<const FcChar8*>(text);
}

static bool StringIs(const FcPattern* pattern, const char* object, int id, const char* expected) {
    FcChar8* value = nullptr;
    return FcPatternGetString_nid_postfix(pattern, object, id, &value) == FcResultMatch &&
        std::strcmp(reinterpret_cast<const char*>(value), expected) == 0;
}

static FcPattern* MakeFont(const char* family, const char* style, int weight, int slant, int width, const char* lang,
                           std::initializer_list<std::uint32_t> codepoints, const char* file = nullptr) {
    auto* pat = FcPatternCreate();
    CHECK(pat != nullptr);
    if (family) CHECK(FcPatternAddString(pat, "family", Text(family)));
    if (style) CHECK(FcPatternAddString(pat, "style", Text(style)));
    CHECK(FcPatternAddInteger_nid_postfix(pat, "weight", weight));
    CHECK(FcPatternAddInteger_nid_postfix(pat, "slant", slant));
    CHECK(FcPatternAddInteger_nid_postfix(pat, "width", width));
    if (lang) {
        auto* ls = FcLangSetCreate();
        CHECK(ls != nullptr);
        CHECK(FcLangSetAdd(ls, Text(lang)));
        CHECK(FcPatternAddLangSet(pat, "lang", ls));
        FcLangSetDestroy(ls);
    }
    auto* cs = FcCharSetCreate();
    CHECK(cs != nullptr);
    for (std::uint32_t cp : codepoints) CHECK(FcCharSetAddChar(cs, cp));
    CHECK(FcPatternAddCharSet(pat, "charset", cs));
    FcCharSetDestroy(cs);
    if (file) CHECK(FcPatternAddString(pat, "file", Text(file)));
    return pat;
}

template <typename Fn>
static void ExpectThrowsPreservingErrno(Fn&& fn, int line) {
    errno = 71;
    bool threw = false;
    try {
        fn();
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Require(threw && errno == 71, line);
}

#define EXPECT_REJECTED(...) ExpectThrowsPreservingErrno([&] { __VA_ARGS__; }, __LINE__)

static void TestScoringAndFallbacks() {
    auto* set1 = FcFontSetCreate();
    auto* set2 = FcFontSetCreate();
    CHECK(set1 && set2);

    auto* fSerif = MakeFont("Serif", "Regular", 80, 0, 100, "en", {'a', 'b'}, "/fonts/serif.ttf");
    auto* fLight = MakeFont("DejaVu Sans", "Light", 50, 0, 100, "en-us", {'a', 'b'}, "/fonts/sans-light.ttf");
    auto* fBold = MakeFont("DejaVu Sans", "Bold", 200, 0, 100, "en-us", {'a', 'b', 'c'}, "/fonts/sans-bold.ttf");
    auto* fMedium = MakeFont("DejaVu Sans", "Medium", 100, 0, 100, "en", {'a', 'b'}, "/fonts/sans-med.ttf");
    auto* fItalic = MakeFont("DejaVu Sans", "Italic", 80, 100, 100, "en", {'a', 'b'}, "/fonts/sans-it.ttf");
    auto* fCondensed = MakeFont("DejaVu Sans", "Condensed", 80, 0, 75, "en", {'a', 'b'}, "/fonts/sans-cond.ttf");
    auto* fJa = MakeFont("Noto Sans CJK", "Regular", 80, 0, 100, "ja", {0x3042, 'a'}, "/fonts/cjk.ttf");
    CHECK(FcPatternAddString(fBold, "family", Text("DejaVu Sans Alt")));
    CHECK(FcPatternAddString(fBold, "postscriptname", Text("DejaVu Sans Bold")));
    CHECK(FcPatternAddString(fLight, "postscriptname", Text("Arial")));
    CHECK(FcPatternAddString(fSerif, "postscriptname", Text("Serif")));
    CHECK(FcPatternAddString(fMedium, "postscriptname", Text("DejaVuSans-Medium")));
    CHECK(FcPatternAddString(fItalic, "postscriptname", Text("DejaVuSans-Italic")));
    CHECK(FcPatternAddString(fCondensed, "postscriptname", Text("DejaVuSans-Condensed")));
    CHECK(FcPatternAddString(fJa, "postscriptname", Text("NotoSansCJK-Regular")));
    for (FcPattern* p : {fSerif, fBold, fMedium, fItalic, fCondensed, fJa}) CHECK(FcPatternAddBool_nid_postfix(p, "scalable", 1));
    CHECK(FcPatternAddBool_nid_postfix(fLight, "scalable", 0));

    for (FcPattern* p : {fSerif, fLight, fBold}) CHECK(FcFontSetAdd(set1, p));
    for (FcPattern* p : {fMedium, fItalic, fCondensed, fJa}) CHECK(FcFontSetAdd(set2, p));
    for (FcPattern* p : {fSerif, fLight, fBold, fMedium, fItalic, fCondensed, fJa}) FcPatternDestroy_nid_postfix(p);

    FcFontSet* sets[] = {set1, nullptr, set2};

    auto* query = FcPatternCreate();
    CHECK(query != nullptr);
    CHECK(FcPatternAddString(query, "family", Text("deja vu sans")));
    CHECK(FcPatternAddInteger_nid_postfix(query, "weight", 160));
    CHECK(FcPatternAddInteger_nid_postfix(query, "slant", 0));
    CHECK(FcPatternAddDouble(query, "dpi", 96.0));
    FcResult result = FcResultNoMatch;
    auto* matched = FcFontSetMatch(nullptr, sets, 3, query, &result);
    CHECK(matched != nullptr && result == FcResultMatch);
    CHECK(StringIs(matched, "family", 0, "DejaVu Sans"));
    CHECK(StringIs(matched, "style", 0, "Bold"));
    CHECK(StringIs(matched, "file", 0, "/fonts/sans-bold.ttf"));
    FcValue dpi{};
    CHECK(FcPatternGet_nid_postfix(matched, "dpi", 0, &dpi) == FcResultMatch && dpi.type == FcTypeDouble && dpi.u.d == 96.0);
    FcPatternDestroy_nid_postfix(matched);

    auto* nonnullConfig = reinterpret_cast<FcConfig*>(std::uintptr_t{0x1234});
    result = FcResultNoMatch;
    matched = FcFontSetMatch(nonnullConfig, sets, 3, query, &result);
    CHECK(matched != nullptr && result == FcResultMatch && StringIs(matched, "style", 0, "Bold"));
    FcPatternDestroy_nid_postfix(matched);
    FcPatternDestroy_nid_postfix(query);

    query = FcPatternCreate();
    CHECK(query != nullptr);
    CHECK(FcPatternAddString(query, "family", Text("Missing")));
    CHECK(FcPatternAddString(query, "family", Text("DejaVu Sans")));
    CHECK(FcPatternAddInteger_nid_postfix(query, "weight", 95));
    CHECK(FcPatternAddInteger_nid_postfix(query, "slant", 0));
    CHECK(FcPatternAddInteger_nid_postfix(query, "width", 100));
    result = FcResultNoMatch;
    matched = FcFontSetMatch(nullptr, sets, 3, query, &result);
    CHECK(matched != nullptr && result == FcResultMatch && StringIs(matched, "style", 0, "Medium"));
    FcPatternDestroy_nid_postfix(matched);
    FcPatternDestroy_nid_postfix(query);

    query = FcPatternCreate();
    CHECK(query != nullptr);
    CHECK(FcPatternAddString(query, "family", Text("DejaVu Sans")));
    CHECK(FcPatternAddInteger_nid_postfix(query, "slant", 105));
    result = FcResultNoMatch;
    matched = FcFontSetMatch(nullptr, sets, 3, query, &result);
    CHECK(matched != nullptr && result == FcResultMatch && StringIs(matched, "style", 0, "Italic"));
    FcPatternDestroy_nid_postfix(matched);
    FcPatternDestroy_nid_postfix(query);

    query = FcPatternCreate();
    CHECK(query != nullptr);
    CHECK(FcPatternAddString(query, "family", Text("DejaVu Sans")));
    CHECK(FcPatternAddInteger_nid_postfix(query, "weight", 80));
    CHECK(FcPatternAddInteger_nid_postfix(query, "slant", 0));
    CHECK(FcPatternAddInteger_nid_postfix(query, "width", 80));
    result = FcResultNoMatch;
    matched = FcFontSetMatch(nullptr, sets, 3, query, &result);
    CHECK(matched != nullptr && result == FcResultMatch && StringIs(matched, "style", 0, "Condensed"));
    FcPatternDestroy_nid_postfix(matched);
    FcPatternDestroy_nid_postfix(query);

    query = FcPatternCreate();
    CHECK(query != nullptr);
    CHECK(FcPatternAddString(query, "family", Text("Unknown")));
    CHECK(FcPatternAddString(query, "lang", Text("ja")));
    result = FcResultNoMatch;
    matched = FcFontSetMatch(nullptr, sets, 3, query, &result);
    CHECK(matched != nullptr && result == FcResultMatch && StringIs(matched, "family", 0, "Noto Sans CJK"));
    FcPatternDestroy_nid_postfix(matched);
    FcPatternDestroy_nid_postfix(query);

    auto* wantedCs = FcCharSetCreate();
    CHECK(wantedCs != nullptr && FcCharSetAddChar(wantedCs, 'a') && FcCharSetAddChar(wantedCs, 'b') && FcCharSetAddChar(wantedCs, 'c'));
    query = FcPatternCreate();
    CHECK(query != nullptr && FcPatternAddCharSet(query, "charset", wantedCs));
    result = FcResultNoMatch;
    matched = FcFontSetMatch(nullptr, sets, 3, query, &result);
    CHECK(matched != nullptr && result == FcResultMatch && StringIs(matched, "style", 0, "Bold"));
    FcPatternDestroy_nid_postfix(matched);
    FcPatternDestroy_nid_postfix(query);
    FcCharSetDestroy(wantedCs);

    query = FcPatternCreate();
    CHECK(query != nullptr);
    CHECK(FcPatternAddString(query, "postscriptname", Text("DejaVuSans-Bold")));
    result = FcResultNoMatch;
    matched = FcFontSetMatch(nullptr, sets, 3, query, &result);
    CHECK(matched != nullptr && result == FcResultMatch && StringIs(matched, "style", 0, "Bold"));
    FcPatternDestroy_nid_postfix(matched);
    FcPatternDestroy_nid_postfix(query);

    query = FcPatternCreate();
    CHECK(query != nullptr);
    CHECK(FcPatternAddString(query, "family", Text("DejaVu Sans")));
    CHECK(FcPatternAddBool_nid_postfix(query, "scalable", 1));
    CHECK(FcPatternAddInteger_nid_postfix(query, "weight", 50));
    result = FcResultNoMatch;
    matched = FcFontSetMatch(nullptr, sets, 3, query, &result);
    CHECK(matched != nullptr && result == FcResultMatch && StringIs(matched, "style", 0, "Italic"));
    FcPatternDestroy_nid_postfix(matched);
    FcPatternDestroy_nid_postfix(query);

    query = FcPatternCreate();
    CHECK(query != nullptr);
    CHECK(FcPatternAddString(query, "family", Text("DejaVu Sans")));
    CHECK(FcPatternAddString(query, "style", Text("medium")));
    result = FcResultNoMatch;
    matched = FcFontSetMatch(nullptr, sets, 3, query, &result);
    CHECK(matched != nullptr && result == FcResultMatch && StringIs(matched, "style", 0, "Medium"));
    FcPatternDestroy_nid_postfix(matched);
    FcPatternDestroy_nid_postfix(query);

    FcFontSetDestroy(set1);
    FcFontSetDestroy(set2);
}

static void TestLangAndTieBreaking() {
    auto* set = FcFontSetCreate();
    CHECK(set != nullptr);

    auto* fFr = MakeFont("LangFont", "French", 80, 0, 100, "fr", {'a'}, "/fonts/fr.ttf");
    auto* fEnUs = MakeFont("LangFont", "US", 80, 0, 100, "en-us", {'a'}, "/fonts/us.ttf");
    auto* fEnGb = MakeFont("LangFont", "GB", 80, 0, 100, "en-gb", {'a'}, "/fonts/gb.ttf");
    auto* fFirst = MakeFont("TieFont", "First", 80, 0, 100, "en", {'a'}, "/fonts/first.ttf");
    auto* fSecond = MakeFont("TieFont", "Second", 80, 0, 100, "en", {'a'}, "/fonts/second.ttf");

    for (FcPattern* p : {fFr, fEnUs, fFirst, fSecond}) CHECK(FcFontSetAdd(set, p));
    for (FcPattern* p : {fFr, fEnUs, fFirst, fSecond}) FcPatternDestroy_nid_postfix(p);

    FcFontSet* sets[] = {set};

    auto* query = FcPatternCreate();
    CHECK(query != nullptr);
    CHECK(FcPatternAddString(query, "family", Text("LangFont")));
    CHECK(FcPatternAddString(query, "lang", Text("en-gb")));
    FcResult result = FcResultNoMatch;
    auto* matched = FcFontSetMatch(nullptr, sets, 1, query, &result);
    CHECK(matched != nullptr && result == FcResultMatch && StringIs(matched, "style", 0, "US"));
    FcPatternDestroy_nid_postfix(matched);

    CHECK(FcFontSetAdd(set, fEnGb));
    FcPatternDestroy_nid_postfix(fEnGb);
    result = FcResultNoMatch;
    matched = FcFontSetMatch(nullptr, sets, 1, query, &result);
    CHECK(matched != nullptr && result == FcResultMatch && StringIs(matched, "style", 0, "GB"));
    FcPatternDestroy_nid_postfix(matched);
    FcPatternDestroy_nid_postfix(query);

    query = FcPatternCreate();
    CHECK(query != nullptr && FcPatternAddString(query, "family", Text("TieFont")));
    result = FcResultNoMatch;
    matched = FcFontSetMatch(nullptr, sets, 1, query, &result);
    CHECK(matched != nullptr && result == FcResultMatch && StringIs(matched, "style", 0, "First"));
    FcPatternDestroy_nid_postfix(matched);
    FcPatternDestroy_nid_postfix(query);

    FcFontSetDestroy(set);
}

static void TestEmptyAndGuestPointers() {
    auto* empty = FcFontSetCreate();
    auto* populated = FcFontSetCreate();
    auto* query = FcPatternCreate();
    CHECK(empty && populated && query);
    CHECK(FcPatternAddString(query, "family", Text("Sans")));
    auto* font = MakeFont("Sans", "Regular", 80, 0, 100, "en", {'a'});
    CHECK(FcFontSetAdd(populated, font));
    FcPatternDestroy_nid_postfix(font);

    FcFontSet* emptySets[] = {empty};
    FcFontSet* nullSlotSets[] = {nullptr};
    FcFontSet* validSets[] = {populated};
    FcResult result = FcResultMatch;
    CHECK(FcFontSetMatch(nullptr, emptySets, 1, query, &result) == nullptr && result == FcResultNoMatch);
    result = FcResultMatch;
    CHECK(FcFontSetMatch(nullptr, nullSlotSets, 1, query, &result) == nullptr && result == FcResultNoMatch);
    result = FcResultMatch;
    CHECK(FcFontSetMatch(nullptr, validSets, 0, query, &result) == nullptr && result == FcResultNoMatch);
    result = FcResultMatch;
    CHECK(FcFontSetMatch(nullptr, validSets, -1, query, &result) == nullptr && result == FcResultNoMatch);

    EXPECT_REJECTED(FcFontSetMatch(nullptr, validSets, 1, query, nullptr));
    EXPECT_REJECTED(FcFontSetMatch(nullptr, nullptr, 1, query, &result));
    EXPECT_REJECTED(FcFontSetMatch(nullptr, validSets, 1, nullptr, &result));
    FcFontSet* badSets[] = {reinterpret_cast<FcFontSet*>(std::uintptr_t{0x10})};
    EXPECT_REJECTED(FcFontSetMatch(nullptr, badSets, 1, query, &result));
    FcFontSet negativeSet{-1, 0, nullptr};
    FcFontSet* negSets[] = {&negativeSet};
    EXPECT_REJECTED(FcFontSetMatch(nullptr, negSets, 1, query, &result));
    FcFontSet nullFontsSet{1, 8, nullptr};
    FcFontSet* nullFontsSets[] = {&nullFontsSet};
    EXPECT_REJECTED(FcFontSetMatch(nullptr, nullFontsSets, 1, query, &result));
    FcPattern* nullEntry = nullptr;
    FcFontSet nullEntrySet{1, 8, &nullEntry};
    FcFontSet* nullEntrySets[] = {&nullEntrySet};
    EXPECT_REJECTED(FcFontSetMatch(nullptr, nullEntrySets, 1, query, &result));

    void* roPage = nullptr;
    std::size_t pageSize = 0;
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    pageSize = info.dwPageSize;
    roPage = VirtualAlloc(nullptr, pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    CHECK(roPage != nullptr);
    DWORD prev = 0;
    CHECK(VirtualProtect(roPage, pageSize, PAGE_READONLY, &prev) != 0);
#else
    const long sz = sysconf(_SC_PAGESIZE);
    CHECK(sz > 0);
    pageSize = static_cast<std::size_t>(sz);
    roPage = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(roPage != MAP_FAILED);
    CHECK(mprotect(roPage, pageSize, PROT_READ) == 0);
#endif
    EXPECT_REJECTED(FcFontSetMatch(nullptr, validSets, 1, query, reinterpret_cast<FcResult*>(std::uintptr_t{0x10})));
    EXPECT_REJECTED(FcFontSetMatch(nullptr, validSets, 1, query, static_cast<FcResult*>(roPage)));

#ifdef _WIN32
    VirtualFree(roPage, 0, MEM_RELEASE);
#else
    munmap(roPage, pageSize);
#endif
    FcPatternDestroy_nid_postfix(query);
    FcFontSetDestroy(populated);
    FcFontSetDestroy(empty);
}

static void TestGlobAndNonStringFamily() {
    auto* set = FcFontSetCreate();
    CHECK(set != nullptr);

    std::string pathologicalGlob;
    for (int i = 0; i < 32; ++i) pathologicalGlob += "*a";
    pathologicalGlob += "*b";
    const std::string mismatchFile = "/fonts/" + std::string(32, 'a');
    const std::string matchFile = mismatchFile + 'b';

    auto* fMismatch = MakeFont("GlobFont", "NoMatch", 80, 0, 100, "en", {'a'}, mismatchFile.c_str());
    FcFontSet* soleSets[] = {set};
    CHECK(FcFontSetAdd(set, fMismatch));
    FcPatternDestroy_nid_postfix(fMismatch);

    auto* query = FcPatternCreate();
    CHECK(query != nullptr && FcPatternAddString(query, "file", Text(pathologicalGlob.c_str())));
    FcResult result = FcResultNoMatch;
    auto* matched = FcFontSetMatch(nullptr, soleSets, 1, query, &result);
    CHECK(matched != nullptr && result == FcResultMatch && StringIs(matched, "style", 0, "NoMatch"));
    FcPatternDestroy_nid_postfix(matched);

    auto* fMatch = MakeFont("GlobFont", "Match", 80, 0, 100, "en", {'a'}, matchFile.c_str());
    CHECK(FcFontSetAdd(set, fMatch));
    FcPatternDestroy_nid_postfix(fMatch);

    result = FcResultNoMatch;
    matched = FcFontSetMatch(nullptr, soleSets, 1, query, &result);
    CHECK(matched != nullptr && result == FcResultMatch && StringIs(matched, "style", 0, "Match"));
    FcPatternDestroy_nid_postfix(matched);
    FcPatternDestroy_nid_postfix(query);
    FcFontSetDestroy(set);

    set = FcFontSetCreate();
    CHECK(set != nullptr);
    auto* fLiteralStarMismatch = MakeFont("StarFont", "NoMatch", 80, 0, 100, "en", {'a'}, "*b");
    auto* fLiteralStarMatch = MakeFont("StarFont", "Match", 80, 0, 100, "en", {'a'}, "*ba");
    CHECK(FcFontSetAdd(set, fLiteralStarMismatch) && FcFontSetAdd(set, fLiteralStarMatch));
    FcPatternDestroy_nid_postfix(fLiteralStarMismatch);
    FcPatternDestroy_nid_postfix(fLiteralStarMatch);

    query = FcPatternCreate();
    CHECK(query != nullptr && FcPatternAddString(query, "file", Text("*a")));
    FcFontSet* starSets[] = {set};
    result = FcResultNoMatch;
    matched = FcFontSetMatch(nullptr, starSets, 1, query, &result);
    CHECK(matched != nullptr && result == FcResultMatch && StringIs(matched, "style", 0, "Match"));
    FcPatternDestroy_nid_postfix(matched);
    FcPatternDestroy_nid_postfix(query);
    FcFontSetDestroy(set);

    set = FcFontSetCreate();
    CHECK(set != nullptr);
    auto* fNonString = MakeFont("Other", "BadFamily", 80, 0, 100, "en", {'a'}, "/fonts/bad.ttf");
    CHECK(!FcPatternAddInteger_nid_postfix(fNonString, "family", 42));
    auto* fValid = MakeFont("Sans", "ValidFamily", 80, 0, 100, "en", {'a'}, "/fonts/valid.ttf");
    CHECK(FcFontSetAdd(set, fNonString) && FcFontSetAdd(set, fValid));
    FcPatternDestroy_nid_postfix(fNonString);
    FcPatternDestroy_nid_postfix(fValid);

    query = FcPatternCreate();
    CHECK(query != nullptr && FcPatternAddString(query, "family", Text("Sans")));
    FcFontSet* familySets[] = {set};
    result = FcResultNoMatch;
    matched = FcFontSetMatch(nullptr, familySets, 1, query, &result);
    CHECK(matched != nullptr && result == FcResultMatch && StringIs(matched, "style", 0, "ValidFamily"));
    FcPatternDestroy_nid_postfix(matched);
    FcPatternDestroy_nid_postfix(query);
    FcFontSetDestroy(set);
}

int main() {
    TestScoringAndFallbacks();
    TestLangAndTieBreaking();
    TestEmptyAndGuestPointers();
    TestGlobAndNonStringFamily();
    std::puts("Fontconfig FcFontSetMatch tests passed");
    return 0;
}
