#include "prx/libfontconfig/libfontconfig.hpp"

#include <array>
#include <cerrno>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <limits>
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

static void Require(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "Fontconfig object check failed at line %d\n", line);
    std::abort();
}

#define CHECK(value) Require((value), __LINE__)

static const FcChar8* Text(const char* text) {
    return reinterpret_cast<const FcChar8*>(text);
}

static void Languages() {
    FcLangSetDestroy(nullptr);
    auto* first = FcLangSetCreate();
    auto* second = FcLangSetCreate();
    CHECK(first && second);
    CHECK(FcLangSetHasLang(first, Text("en")) == FcLangDifferentLang);
    CHECK(FcLangSetAdd(first, Text("EN-us")) == 1);
    CHECK(FcLangSetAdd(first, Text("en-US")) == 1);
    CHECK(FcLangSetHasLang(first, Text("en-US")) == FcLangEqual);
    CHECK(FcLangSetHasLang(first, Text("en")) == FcLangDifferentTerritory);
    CHECK(FcLangSetHasLang(first, Text("en-GB")) == FcLangDifferentTerritory);
    CHECK(FcLangSetHasLang(first, Text("eng")) == FcLangDifferentLang);
    CHECK(FcLangSetHasLang(second, Text("en-US")) == FcLangDifferentLang);
    CHECK(FcLangSetAdd(first, Text("EN")) == 1);
    CHECK(FcLangSetHasLang(first, Text("en")) == FcLangEqual);
    CHECK(FcLangSetHasLang(first, Text("en_US")) == FcLangDifferentLang);
    CHECK(FcLangSetAdd(first, Text("zh-cn")) == 1);
    CHECK(FcLangSetHasLang(first, Text("zh-tw")) == FcLangDifferentTerritory);
    CHECK(FcLangSetAdd(first, Text("x-private-long-tag")) == 1);
    CHECK(FcLangSetHasLang(first, Text("X-PRIVATE-LONG-TAG")) == FcLangEqual);
    CHECK(FcLangSetHasLang(first, Text("x-another")) == FcLangDifferentTerritory);
    CHECK(FcLangSetAdd(first, Text("und")) == 1);
    CHECK(FcLangSetHasLang(first, Text("und")) == FcLangDifferentLang);
    CHECK(FcLangSetAdd(first, Text("und-Latn")) == 1);
    CHECK(FcLangSetHasLang(first, Text("und-latn")) == FcLangEqual);
    CHECK(FcLangSetAdd(first, Text("")) == 1);
    CHECK(FcLangSetHasLang(first, Text("")) == FcLangEqual);
    FcLangSetDestroy(first);
    CHECK(FcLangSetAdd(second, Text("fr")) == 1);
    CHECK(FcLangSetHasLang(second, Text("FR-ca")) == FcLangDifferentTerritory);
    FcLangSetDestroy(second);
}

static void Patterns() {
    CHECK(FcPatternDuplicate_nid_postfix(nullptr) == nullptr);
    auto* pattern = FcPatternCreate();
    auto* empty = FcPatternCreate();
    CHECK(pattern && empty);
    CHECK(FcPatternEqual(pattern, pattern) == 1);
    CHECK(FcPatternEqual(pattern, empty) == 0);
    CHECK(FcPatternEqual(nullptr, nullptr) == 1);
    FcValue value{};
    value.type = FcTypeRange;
    value.u.i = 123;
    CHECK(FcPatternGet_nid_postfix(nullptr, "family", 0, &value) == FcResultNoMatch);
    CHECK(FcPatternGet_nid_postfix(pattern, "missing", 0, &value) == FcResultNoMatch);
    CHECK(value.type == FcTypeRange && value.u.i == 123);
    char object[] = "family";
    FcChar8 original[] = "Example";
    CHECK(FcPatternAddString(pattern, object, original));
    object[0] = 'X';
    original[0] = 'Y';
    FcChar8* string = nullptr;
    CHECK(FcPatternGetString_nid_postfix(pattern, "family", 0, &string) == FcResultMatch);
    CHECK(std::strcmp(reinterpret_cast<const char*>(string), "Example") == 0);
    const auto* savedString = string;
    CHECK(FcPatternAddString(pattern, "family", Text("Second")));
    CHECK(std::strcmp(reinterpret_cast<const char*>(savedString), "Example") == 0);
    CHECK(FcPatternGetString_nid_postfix(pattern, "family", 1, &string) == FcResultMatch);
    CHECK(std::strcmp(reinterpret_cast<const char*>(string), "Second") == 0);
    CHECK(FcPatternGet_nid_postfix(pattern, "family", -1, &value) == FcResultNoId);
    CHECK(FcPatternGet_nid_postfix(pattern, "family", INT_MAX, &value) == FcResultNoId);
    CHECK(value.type == FcTypeRange && value.u.i == 123);
    int integer = 0x12345678;
    CHECK(FcPatternGetInteger_nid_postfix(pattern, "family", 0, &integer) == FcResultTypeMismatch);
    CHECK(integer == 0x12345678);
    CHECK(FcPatternAddInteger_nid_postfix(pattern, "family", 4) == 0);
    CHECK(FcPatternAddString(pattern, "family", nullptr) == 0);
    CHECK(FcPatternAddMatrix(pattern, "matrix", nullptr) == 0);
    CHECK(FcPatternAddInteger_nid_postfix(pattern, "slant", INT_MIN));
    CHECK(FcPatternAddDouble(pattern, "slant", -3.75));
    CHECK(FcPatternGetInteger_nid_postfix(pattern, "slant", 0, &integer) == FcResultMatch && integer == INT_MIN);
    CHECK(FcPatternGetInteger_nid_postfix(pattern, "slant", 1, &integer) == FcResultTypeMismatch);
    CHECK(integer == INT_MIN);
    CHECK(FcPatternAddDouble(pattern, "size", 2147483647.75));
    CHECK(FcPatternGetInteger_nid_postfix(pattern, "size", 0, &integer) == FcResultTypeMismatch);
    CHECK(integer == INT_MIN);
    CHECK(FcPatternAddBool_nid_postfix(pattern, "antialias", 7));
    CHECK(FcPatternGetBool_nid_postfix(pattern, "antialias", 0, &integer) == FcResultMatch && integer == 7);
    CHECK(FcPatternAddInteger_nid_postfix(pattern, "antialias", 1) == 0);
    CHECK(FcPatternAddString(pattern, "lang", Text("en")));
    CHECK(FcPatternAddBool_nid_postfix(pattern, "lang", 1) == 0);
    CHECK(FcPatternAddInteger_nid_postfix(pattern, "custom", 42));
    CHECK(FcPatternAddString(pattern, "custom", Text("mixed")));
    CHECK(FcPatternGet_nid_postfix(pattern, "custom", 0, &value) == FcResultMatch && value.type == FcTypeInteger && value.u.i == 42);
    CHECK(FcPatternGet_nid_postfix(pattern, "custom", 1, &value) == FcResultMatch && value.type == FcTypeString);
    CHECK(FcPatternAddString(pattern, "Family", Text("case-sensitive object name")));
    CHECK(FcPatternAddInteger_nid_postfix(pattern, "Family", 5));
    FcMatrix input{1, 2, 3, 4};
    CHECK(FcPatternAddMatrix(pattern, "matrix", &input));
    input.xx = 99;
    FcMatrix* matrix = nullptr;
    CHECK(FcPatternGetMatrix(pattern, "matrix", 0, &matrix) == FcResultMatch);
    CHECK(matrix->xx == 1 && matrix->xy == 2 && matrix->yx == 3 && matrix->yy == 4);
    CHECK(FcPatternAddMatrix(pattern, "matrix", matrix));
    CHECK(matrix->xx == 1);
    auto* copy = FcPatternDuplicate_nid_postfix(pattern);
    CHECK(copy && copy != pattern && FcPatternEqual(pattern, copy));
    FcChar8* copyString = nullptr;
    CHECK(FcPatternGetString_nid_postfix(copy, "family", 0, &copyString) == FcResultMatch);
    CHECK(copyString != savedString);
    CHECK(FcPatternGetMatrix(copy, "matrix", 0, &matrix) == FcResultMatch);
    matrix->xx = 9;
    CHECK(!FcPatternEqual(pattern, copy));
    matrix->xx = 1;
    CHECK(FcPatternEqual(pattern, copy));
    CHECK(!FcPatternRemove(pattern, "family", -1));
    CHECK(!FcPatternRemove(pattern, "family", 2));
    CHECK(FcPatternRemove(pattern, "family", 0));
    CHECK(FcPatternGetString_nid_postfix(pattern, "family", 0, &string) == FcResultMatch);
    CHECK(std::strcmp(reinterpret_cast<const char*>(string), "Second") == 0);
    CHECK(FcPatternRemove(pattern, "family", 0));
    CHECK(FcPatternGet_nid_postfix(pattern, "family", 0, &value) == FcResultNoMatch);
    CHECK(!FcPatternDel_nid_postfix(pattern, "family"));
    CHECK(FcPatternDel_nid_postfix(pattern, "custom"));
    CHECK(!FcPatternDel_nid_postfix(pattern, "custom"));
    FcPatternReference(copy);
    FcPatternDestroy_nid_postfix(copy);
    CHECK(FcPatternGetInteger_nid_postfix(copy, "slant", 0, &integer) == FcResultMatch && integer == INT_MIN);
    CHECK(FcPatternGet_nid_postfix(copy, "absent", 0, nullptr) == FcResultNoMatch);
    CHECK(FcPatternGet_nid_postfix(copy, "slant", 2, nullptr) == FcResultNoId);
    CHECK(FcPatternGetString_nid_postfix(copy, "slant", 0, nullptr) == FcResultTypeMismatch);
    FcPatternDestroy_nid_postfix(copy);
    FcPatternDestroy_nid_postfix(pattern);
    FcPatternDestroy_nid_postfix(empty);
}

static void IntegerGetters() {
    auto* pattern = FcPatternCreate();
    CHECK(pattern);
    const int integers[] = {INT_MIN, -1, 0, 1, INT_MAX};
    for (int i = 0; i < static_cast<int>(std::size(integers)); ++i) {
        CHECK(FcPatternAddInteger_nid_postfix(pattern, "integer", integers[i]));
        int output = 0x12345678;
        CHECK(FcPatternGetInteger_nid_postfix(pattern, "integer", i, &output) == FcResultMatch);
        CHECK(output == integers[i]);
    }
    const double doubles[] = {
        0.0, -0.0, 42.0, -3.75, 2147483647.75, -2147483649.0,
        std::numeric_limits<double>::max(), std::numeric_limits<double>::infinity(),
        -std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()
    };
    for (int i = 0; i < static_cast<int>(std::size(doubles)); ++i) {
        CHECK(FcPatternAddDouble(pattern, "double", doubles[i]));
        FcValue value{};
        CHECK(FcPatternGet_nid_postfix(pattern, "double", i, &value) == FcResultMatch);
        CHECK(value.type == FcTypeDouble);
        int output = 0x12345678;
        CHECK(FcPatternGetInteger_nid_postfix(pattern, "double", i, &output) == FcResultTypeMismatch);
        CHECK(output == 0x12345678);
    }
    int output = 0x12345678;
    CHECK(FcPatternGetInteger_nid_postfix(pattern, "missing", 0, &output) == FcResultNoMatch);
    CHECK(output == 0x12345678);
    CHECK(FcPatternGetInteger_nid_postfix(pattern, "double", -1, &output) == FcResultNoId);
    CHECK(output == 0x12345678);
    CHECK(FcPatternGetInteger_nid_postfix(pattern, "double", static_cast<int>(std::size(doubles)), &output) == FcResultNoId);
    CHECK(output == 0x12345678);
    FcPatternDestroy_nid_postfix(pattern);
}

static void Equality() {
    const struct { const char* first; const char* second; bool equal; } pairs[] = {
        {"Example", "eXAMPLE", true},
        {"Stra\xc3\x9f" "e", "STRASSE", true},
        {"\xce\xa3\xcf\x82\xcf\x83", "\xcf\x83\xcf\x83\xcf\x83", true},
        {"\xe2\x84\xaa", "k", true},
        {"\xc4\xb0", "i\xcc\x87", true},
        {"\xef\xac\x83", "ffi", true},
        {"\xc4\xb1", "i", false},
        {"\xe1\xb2\x88", "", true},
        {"\xe1\xb2\x88", "\xea\x99\x8b", false},
        {"\xc1\x81", "a", true},
        {"\xff" "A", "\xff" "a", true},
        {"\xc3", "\xc3", true},
        {"a b", "ab", false}
    };
    for (const auto& pair : pairs) {
        auto* first = FcPatternCreate();
        auto* second = FcPatternCreate();
        CHECK(first && second);
        CHECK(FcPatternAddString(first, "family", Text(pair.first)));
        CHECK(FcPatternAddString(second, "family", Text(pair.second)));
        CHECK((FcPatternEqual(first, second) != 0) == pair.equal);
        CHECK((FcPatternEqual(second, first) != 0) == pair.equal);
        FcPatternDestroy_nid_postfix(first);
        FcPatternDestroy_nid_postfix(second);
    }
    auto* first = FcPatternCreate();
    auto* second = FcPatternCreate();
    CHECK(first && second);
    CHECK(FcPatternAddInteger_nid_postfix(first, "custom", 42));
    CHECK(FcPatternAddDouble(second, "custom", 42));
    CHECK(FcPatternEqual(first, second));
    CHECK(FcPatternAddDouble(first, "nan", std::numeric_limits<double>::quiet_NaN()));
    CHECK(FcPatternAddDouble(second, "nan", std::numeric_limits<double>::quiet_NaN()));
    CHECK(!FcPatternEqual(first, second));
    CHECK(FcPatternEqual(first, first));
    FcPatternDestroy_nid_postfix(first);
    FcPatternDestroy_nid_postfix(second);
}

static int Count(const FcPattern* pattern, const char* object) {
    FcValue value{};
    int count = 0;
    while (FcPatternGet_nid_postfix(pattern, object, count, &value) == FcResultMatch) ++count;
    return count;
}

static bool HasInteger(const FcPattern* pattern, const char* object, int expected) {
    int value = 0;
    return Count(pattern, object) == 1 && FcPatternGetInteger_nid_postfix(pattern, object, 0, &value) == FcResultMatch
        && value == expected;
}

static bool HasBool(const FcPattern* pattern, const char* object, FcBool expected) {
    FcBool value = 2;
    return Count(pattern, object) == 1 && FcPatternGetBool_nid_postfix(pattern, object, 0, &value) == FcResultMatch
        && value == expected;
}

static bool HasDouble(const FcPattern* pattern, const char* object, double expected) {
    FcValue value{};
    return Count(pattern, object) == 1 && FcPatternGet_nid_postfix(pattern, object, 0, &value) == FcResultMatch
        && value.type == FcTypeDouble && value.u.d == expected;
}

static bool HasString(const FcPattern* pattern, const char* object, int id, const char* expected) {
    FcChar8* value = nullptr;
    return FcPatternGetString_nid_postfix(pattern, object, id, &value) == FcResultMatch
        && std::strcmp(reinterpret_cast<const char*>(value), expected) == 0;
}

static void DefaultSubstitute() {
    auto* pattern = FcPatternCreate();
    CHECK(pattern);
    FcDefaultSubstitute(pattern);
    CHECK(HasInteger(pattern, "weight", 80));
    CHECK(HasInteger(pattern, "slant", 0));
    CHECK(HasInteger(pattern, "width", 100));
    CHECK(HasBool(pattern, "hinting", 1));
    CHECK(HasBool(pattern, "verticallayout", 0));
    CHECK(HasBool(pattern, "autohint", 0));
    CHECK(HasBool(pattern, "globaladvance", 1));
    CHECK(HasBool(pattern, "embeddedbitmap", 1));
    CHECK(HasBool(pattern, "decorative", 0));
    CHECK(HasBool(pattern, "symbol", 0));
    CHECK(HasBool(pattern, "variable", 0));
    CHECK(HasDouble(pattern, "size", 12.0));
    CHECK(HasDouble(pattern, "scale", 1.0));
    CHECK(HasDouble(pattern, "dpi", 75.0));
    CHECK(HasDouble(pattern, "pixelsize", 12.0 * 1.0 * (75.0 / 72.0)));
    CHECK(HasInteger(pattern, "fontversion", 0x7fffffff));
    CHECK(HasInteger(pattern, "hintstyle", 3));
    CHECK(Count(pattern, "namelang") == 1 && HasString(pattern, "namelang", 0, "en"));
    for (const char* object : {"familylang", "stylelang", "fullnamelang"}) {
        CHECK(Count(pattern, object) == 2);
        CHECK(HasString(pattern, object, 0, "en") && HasString(pattern, object, 1, "en-us"));
    }
    CHECK(HasInteger(pattern, "order", 0));
    CHECK(Count(pattern, "prgname") == 0);
    CHECK(Count(pattern, "desktop") == 0);
    auto* again = FcPatternDuplicate_nid_postfix(pattern);
    CHECK(again);
    FcDefaultSubstitute(again);
    CHECK(FcPatternEqual(pattern, again));
    FcPatternDestroy_nid_postfix(again);
    FcPatternDestroy_nid_postfix(pattern);

    pattern = FcPatternCreate();
    CHECK(pattern);
    CHECK(FcPatternAddInteger_nid_postfix(pattern, "weight", 200));
    CHECK(FcPatternAddBool_nid_postfix(pattern, "hinting", 0));
    CHECK(FcPatternAddInteger_nid_postfix(pattern, "size", 20));
    CHECK(FcPatternAddDouble(pattern, "scale", 2.0));
    CHECK(FcPatternAddDouble(pattern, "dpi", 144.0));
    CHECK(FcPatternAddString(pattern, "namelang", Text("ja")));
    CHECK(FcPatternAddString(pattern, "stylelang", Text("de")));
    CHECK(FcPatternAddBool_nid_postfix(pattern, "variable", 1));
    CHECK(FcPatternAddInteger_nid_postfix(pattern, "order", 7));
    FcDefaultSubstitute(pattern);
    CHECK(HasBool(pattern, "variable", 1));
    CHECK(HasInteger(pattern, "order", 7));
    CHECK(HasInteger(pattern, "weight", 200));
    CHECK(HasBool(pattern, "hinting", 0));
    CHECK(HasDouble(pattern, "size", 20.0));
    CHECK(HasDouble(pattern, "scale", 2.0));
    CHECK(HasDouble(pattern, "dpi", 144.0));
    CHECK(HasDouble(pattern, "pixelsize", 80.0));
    CHECK(Count(pattern, "familylang") == 2);
    CHECK(HasString(pattern, "familylang", 0, "ja") && HasString(pattern, "familylang", 1, "en-us"));
    CHECK(Count(pattern, "stylelang") == 1 && HasString(pattern, "stylelang", 0, "de"));
    FcPatternDestroy_nid_postfix(pattern);

    pattern = FcPatternCreate();
    CHECK(pattern);
    CHECK(FcPatternAddDouble(pattern, "size", 50.0));
    CHECK(FcPatternAddDouble(pattern, "pixelsize", 30.0));
    CHECK(FcPatternAddDouble(pattern, "dpi", 96.0));
    FcDefaultSubstitute(pattern);
    CHECK(HasDouble(pattern, "pixelsize", 30.0));
    CHECK(HasDouble(pattern, "size", 30.0 / 96.0 * 72.0 / 1.0));
    CHECK(HasDouble(pattern, "dpi", 96.0));
    CHECK(Count(pattern, "scale") == 0);
    FcPatternDestroy_nid_postfix(pattern);
}

template <typename Fn>
static bool Faults(Fn&& fn) {
    try {
        fn();
    } catch (const std::runtime_error& error) {
        return std::strstr(error.what(), "called with an input the console module faults on") != nullptr;
    }
    return false;
}

template <typename Fn>
static bool FaultsNamed(const char* function, Fn&& fn) {
    constexpr const char* suffix = " called with an input the console module faults on";
    try {
        fn();
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        const std::size_t functionLength = std::strlen(function);
        return std::strncmp(message, function, functionLength) == 0
            && std::strncmp(message + functionLength, suffix, std::strlen(suffix)) == 0;
    }
    return false;
}

static void NullArgumentFaults() {
    auto* pattern = FcPatternCreate();
    auto* charset = FcCharSetCreate();
    auto* langset = FcLangSetCreate();
    CHECK(pattern && charset && langset);
    CHECK(FaultsNamed("FcPatternReference", [&] { FcPatternReference(nullptr); }));
    CHECK(FaultsNamed("FcPatternDestroy_nid_postfix", [&] { FcPatternDestroy_nid_postfix(nullptr); }));
    CHECK(FcCharSetAddChar(charset, 'A') && FcLangSetAdd(langset, Text("en")));
    const FcMatrix matrix{1, 0, 0, 1};
    CHECK(Faults([&] { FcPatternAddInteger_nid_postfix(nullptr, "weight", 80); }));
    CHECK(Faults([&] { FcPatternAddInteger_nid_postfix(pattern, nullptr, 80); }));
    CHECK(Faults([&] { FcPatternAddBool_nid_postfix(nullptr, "scalable", 1); }));
    CHECK(Faults([&] { FcPatternAddBool_nid_postfix(pattern, nullptr, 1); }));
    CHECK(Faults([&] { FcPatternAddDouble(nullptr, "size", 12.0); }));
    CHECK(Faults([&] { FcPatternAddDouble(pattern, nullptr, 12.0); }));
    CHECK(Faults([&] { FcPatternAddString(nullptr, "family", Text("Sans")); }));
    CHECK(Faults([&] { FcPatternAddString(nullptr, "family", nullptr); }));
    CHECK(Faults([&] { FcPatternAddString(pattern, nullptr, Text("Sans")); }));
    CHECK(Faults([&] { FcPatternAddCharSet(nullptr, "charset", charset); }));
    CHECK(Faults([&] { FcPatternAddCharSet(pattern, nullptr, nullptr); }));
    CHECK(Faults([&] { FcPatternAddLangSet(nullptr, "lang", langset); }));
    CHECK(Faults([&] { FcPatternAddLangSet(pattern, nullptr, nullptr); }));
    CHECK(Faults([&] { FcPatternAddMatrix(nullptr, "matrix", &matrix); }));
    CHECK(Faults([&] { FcPatternAddMatrix(pattern, nullptr, nullptr); }));
    FcValue value{};
    CHECK(FcPatternGet_nid_postfix(pattern, "weight", 0, &value) == FcResultNoMatch);

    CHECK(FcPatternAddInteger_nid_postfix(pattern, "weight", 80));
    CHECK(FcPatternAddBool_nid_postfix(pattern, "scalable", 1));
    CHECK(FcPatternAddString(pattern, "family", Text("Sans")));
    CHECK(FcPatternAddMatrix(pattern, "matrix", &matrix));
    CHECK(FcPatternAddCharSet(pattern, "charset", charset));
    CHECK(FcPatternAddLangSet(pattern, "lang", langset));
    int integer = 0;
    FcBool boolean = 0;
    FcChar8* string = nullptr;
    FcMatrix* storedMatrix = nullptr;
    FcCharSet* storedCharSet = nullptr;
    FcLangSet* storedLangSet = nullptr;
    void* face = nullptr;
    CHECK(Faults([&] { FcPatternGetInteger_nid_postfix(pattern, nullptr, 0, &integer); }));
    CHECK(Faults([&] { FcPatternGetInteger_nid_postfix(nullptr, nullptr, 0, &integer); }));
    CHECK(Faults([&] { FcPatternGetInteger_nid_postfix(pattern, "weight", 0, nullptr); }));
    CHECK(Faults([&] { FcPatternGetBool_nid_postfix(pattern, nullptr, 0, &boolean); }));
    CHECK(Faults([&] { FcPatternGetBool_nid_postfix(pattern, "scalable", 0, nullptr); }));
    CHECK(Faults([&] { FcPatternGetString_nid_postfix(pattern, nullptr, 0, &string); }));
    CHECK(Faults([&] { FcPatternGetString_nid_postfix(pattern, "family", 0, nullptr); }));
    CHECK(Faults([&] { FcPatternGetMatrix(pattern, nullptr, 0, &storedMatrix); }));
    CHECK(Faults([&] { FcPatternGetMatrix(pattern, "matrix", 0, nullptr); }));
    CHECK(Faults([&] { FcPatternGetCharSet(pattern, nullptr, 0, &storedCharSet); }));
    CHECK(Faults([&] { FcPatternGetCharSet(pattern, "charset", 0, nullptr); }));
    CHECK(Faults([&] { FcPatternGetLangSet(pattern, nullptr, 0, &storedLangSet); }));
    CHECK(Faults([&] { FcPatternGetLangSet(pattern, "lang", 0, nullptr); }));
    CHECK(Faults([&] { FcPatternGetFTFace_nid_postfix(pattern, nullptr, 0, &face); }));
    CHECK(Faults([&] { FcPatternGetFTFace_nid_postfix(nullptr, nullptr, 0, &face); }));
    CHECK(FcPatternGetInteger_nid_postfix(pattern, "slant", 0, nullptr) == FcResultNoMatch);
    CHECK(FcPatternGetInteger_nid_postfix(pattern, "weight", 1, nullptr) == FcResultNoId);
    CHECK(FcPatternGetBool_nid_postfix(pattern, "family", 0, nullptr) == FcResultTypeMismatch);
    CHECK(FcPatternGetString_nid_postfix(nullptr, "family", 0, nullptr) == FcResultNoMatch);
    CHECK(integer == 0 && boolean == 0 && !string && !storedMatrix && !storedCharSet && !storedLangSet && !face);
    CHECK(FcPatternGetInteger_nid_postfix(pattern, "weight", 0, &integer) == FcResultMatch && integer == 80);
    CHECK(FcPatternGet_nid_postfix(pattern, "weight", 1, &value) == FcResultNoId);

    CHECK(Faults([] { FcDefaultSubstitute(nullptr); }));
    CHECK(Faults([&] { FcPatternGet_nid_postfix(pattern, nullptr, 0, &value); }));
    CHECK(Faults([&] { FcPatternGet_nid_postfix(pattern, "weight", 0, nullptr); }));
    CHECK(Faults([] { FcPatternDel_nid_postfix(nullptr, "weight"); }));
    CHECK(Faults([&] { FcPatternDel_nid_postfix(pattern, nullptr); }));
    CHECK(Faults([] { FcPatternRemove(nullptr, "weight", 0); }));
    CHECK(Faults([&] { FcPatternRemove(pattern, nullptr, 0); }));
    CHECK(Faults([] { FcLangSetAdd(nullptr, Text("en")); }));
    CHECK(Faults([&] { FcLangSetAdd(langset, nullptr); }));
    CHECK(Faults([] { FcLangSetHasLang(nullptr, Text("en")); }));
    CHECK(Faults([&] { FcLangSetHasLang(langset, nullptr); }));
    FcLangSetDestroy(langset);
    FcCharSetDestroy(charset);
    FcPatternDestroy_nid_postfix(pattern);
}

static void FontSets() {
    auto* pattern = FcPatternCreate();
    auto* set = FcFontSetCreate();
    CHECK(pattern && set);
    CHECK(FcPatternAddInteger_nid_postfix(pattern, "weight", 80));
    CHECK(FcFontSetAdd(set, pattern));
    CHECK(set->nfont == 1);
    CHECK(set->fonts[0] != pattern);
    CHECK(FcPatternEqual(set->fonts[0], pattern));
    CHECK(FcPatternDel_nid_postfix(pattern, "weight"));
    CHECK(FcPatternAddInteger_nid_postfix(pattern, "weight", 200));
    CHECK(FcFontSetAdd(set, pattern));
    CHECK(set->nfont == 2);
    CHECK(set->fonts[1] != pattern && set->fonts[1] != set->fonts[0]);
    FcPatternDestroy_nid_postfix(pattern);
    int weight = 0;
    CHECK(FcPatternGetInteger_nid_postfix(set->fonts[0], "weight", 0, &weight) == FcResultMatch);
    CHECK(weight == 80);
    CHECK(FcPatternGetInteger_nid_postfix(set->fonts[1], "weight", 0, &weight) == FcResultMatch);
    CHECK(weight == 200);
    FcFontSetDestroy(set);
}

static void FreeTypeFaceGetter() {
    int sentinel = 0;
    void* face = &sentinel;
    CHECK(FcPatternGetFTFace_nid_postfix(nullptr, "ftface", 0, &face) == FcResultNoMatch && face == &sentinel);
    auto* pattern = FcPatternCreate();
    CHECK(pattern);
    CHECK(FcPatternGetFTFace_nid_postfix(pattern, "ftface", 0, &face) == FcResultNoMatch && face == &sentinel);
    CHECK(FcPatternAddString(pattern, "family", Text("Sans")) == 1);
    CHECK(FcPatternAddInteger_nid_postfix(pattern, "weight", 80) == 1);
    CHECK(FcPatternGetFTFace_nid_postfix(pattern, "family", 0, &face) == FcResultTypeMismatch && face == &sentinel);
    CHECK(FcPatternGetFTFace_nid_postfix(pattern, "weight", 0, &face) == FcResultTypeMismatch && face == &sentinel);
    CHECK(FcPatternGetFTFace_nid_postfix(pattern, "family", 0, nullptr) == FcResultTypeMismatch);
    CHECK(FcPatternGetFTFace_nid_postfix(pattern, "family", 1, &face) == FcResultNoId && face == &sentinel);
    CHECK(FcPatternGetFTFace_nid_postfix(pattern, "family", -1, &face) == FcResultNoId && face == &sentinel);
    FcPatternDestroy_nid_postfix(pattern);
}

static void CharSetValues() {
    auto* pattern = FcPatternCreate();
    auto* other = FcPatternCreate();
    auto* first = FcCharSetCreate();
    auto* second = FcCharSetCreate();
    CHECK(pattern && other && first && second);
    CHECK(FcCharSetAddChar(first, 'A'));
    CHECK(FcCharSetAddChar(second, 'A'));
    CHECK(!FcPatternAddCharSet(pattern, "family", first));
    CHECK(!FcPatternAddCharSet(pattern, "charset", nullptr));
    CHECK(FcPatternAddCharSet(pattern, "charset", first));
    CHECK(FcPatternAddCharSet(other, "charset", second));
    CHECK(FcPatternEqual(pattern, other));

    auto* borrowed = second;
    CHECK(FcPatternGetCharSet(pattern, "absent", 0, &borrowed) == FcResultNoMatch && borrowed == second);
    CHECK(FcPatternGetCharSet(pattern, "charset", -1, &borrowed) == FcResultNoId && borrowed == second);
    CHECK(FcPatternGetCharSet(pattern, "charset", INT_MAX, &borrowed) == FcResultNoId && borrowed == second);
    CHECK(FcPatternAddString(pattern, "family", Text("example")));
    CHECK(FcPatternGetCharSet(pattern, "family", 0, &borrowed) == FcResultTypeMismatch && borrowed == second);
    CHECK(FcPatternDel_nid_postfix(pattern, "family"));
    CHECK(FcPatternGetCharSet(pattern, "charset", 0, &borrowed) == FcResultMatch && borrowed == first);
    FcValue value{};
    CHECK(FcPatternGet_nid_postfix(pattern, "charset", 0, &value) == FcResultMatch && value.type == FcTypeCharSet && value.u.c == borrowed);
    FcCharSetDestroy(first);
    CHECK(FcCharSetAddChar(borrowed, 0x1f680));
    CHECK(!FcPatternEqual(pattern, other));
    CHECK(FcCharSetSubtractCount(borrowed, second) == 1);

    auto* copy = FcPatternDuplicate_nid_postfix(pattern);
    auto* select = FcObjectSetBuild("charset", "charset", static_cast<const char*>(nullptr));
    CHECK(copy && select && FcPatternEqual(pattern, copy));
    auto* filtered = FcPatternFilter(pattern, select);
    FcObjectSetDestroy(select);
    CHECK(filtered);
    CHECK(FcPatternRemove(pattern, "charset", 0));
    FcPatternDestroy_nid_postfix(pattern);
    FcPatternDestroy_nid_postfix(copy);
    CHECK(FcPatternRemove(filtered, "charset", 0));
    auto* retained = second;
    CHECK(FcPatternGetCharSet(filtered, "charset", 0, &retained) == FcResultMatch && retained == borrowed);
    CHECK(FcCharSetSubtractCount(retained, second) == 1);
    CHECK(FcCharSetAddChar(second, 0x1f680));
    CHECK(FcPatternEqual(filtered, other));
    FcCharSetDestroy(second);
    FcPatternDestroy_nid_postfix(other);
    FcPatternDestroy_nid_postfix(filtered);
}

static void LangSetValues() {
    auto* pattern = FcPatternCreate();
    auto* languages = FcLangSetCreate();
    CHECK(pattern && languages);
    CHECK(FcLangSetAdd(languages, Text("en")));
    CHECK(FcLangSetAdd(languages, Text("x-private-font")));
    CHECK(!FcPatternAddLangSet(pattern, "family", languages));
    CHECK(!FcPatternAddLangSet(pattern, "lang", nullptr));
    CHECK(FcPatternAddString(pattern, "lang", Text("en")));
    CHECK(FcPatternAddLangSet(pattern, "lang", languages));
    auto* borrowed = languages;
    CHECK(FcPatternGetLangSet(pattern, "absent", 0, &borrowed) == FcResultNoMatch && borrowed == languages);
    CHECK(FcPatternGetLangSet(pattern, "lang", 0, &borrowed) == FcResultTypeMismatch && borrowed == languages);
    CHECK(FcPatternGetLangSet(pattern, "lang", 2, &borrowed) == FcResultNoId && borrowed == languages);
    CHECK(FcPatternGetLangSet(pattern, "lang", 1, &borrowed) == FcResultMatch && borrowed != languages);
    FcValue value{};
    CHECK(FcPatternGet_nid_postfix(pattern, "lang", 1, &value) == FcResultMatch && value.type == FcTypeLangSet && value.u.l == borrowed);
    CHECK(FcLangSetAdd(languages, Text("fr")));
    CHECK(FcLangSetHasLang(borrowed, Text("fr")) == FcLangDifferentLang);
    FcLangSetDestroy(languages);
    CHECK(FcLangSetHasLang(borrowed, Text("en")) == FcLangEqual);
    CHECK(FcLangSetHasLang(borrowed, Text("x-private-font")) == FcLangEqual);

    auto* copy = FcPatternFilter(pattern, nullptr);
    auto* select = FcObjectSetBuild("lang", "lang", static_cast<const char*>(nullptr));
    CHECK(copy && copy != pattern && select && FcPatternEqual(pattern, copy));
    auto* filtered = FcPatternFilter(pattern, select);
    FcObjectSetDestroy(select);
    CHECK(filtered);
    FcLangSet* copyLanguages = nullptr;
    FcLangSet* selectedFirst = nullptr;
    FcLangSet* selectedSecond = nullptr;
    CHECK(FcPatternGetLangSet(copy, "lang", 1, &copyLanguages) == FcResultMatch && copyLanguages != borrowed);
    CHECK(FcPatternGetLangSet(filtered, "lang", 1, &selectedFirst) == FcResultMatch && selectedFirst != borrowed);
    CHECK(FcPatternGetLangSet(filtered, "lang", 3, &selectedSecond) == FcResultMatch && selectedSecond != selectedFirst);
    CHECK(FcLangSetAdd(borrowed, Text("de")));
    CHECK(!FcPatternEqual(pattern, copy));
    CHECK(FcLangSetHasLang(copyLanguages, Text("de")) == FcLangDifferentLang);
    CHECK(FcLangSetAdd(copyLanguages, Text("de")));
    CHECK(FcPatternEqual(pattern, copy));
    CHECK(FcLangSetAdd(selectedFirst, Text("it")));
    CHECK(FcLangSetHasLang(selectedSecond, Text("it")) == FcLangDifferentLang);
    CHECK(FcPatternDel_nid_postfix(pattern, "lang"));
    FcPatternDestroy_nid_postfix(pattern);
    FcPatternDestroy_nid_postfix(copy);
    CHECK(FcLangSetHasLang(selectedFirst, Text("it")) == FcLangEqual);
    CHECK(FcLangSetHasLang(selectedSecond, Text("x-private-font")) == FcLangEqual);
    FcPatternDestroy_nid_postfix(filtered);
}

static void PatternFiltering() {
    auto* source = FcPatternCreate();
    CHECK(source);
    CHECK(FcPatternAddString(source, "family", Text("First")));
    CHECK(FcPatternAddString(source, "family", Text("Second")));
    CHECK(FcPatternAddInteger_nid_postfix(source, "weight", 180));
    CHECK(FcPatternAddDouble(source, "size", 12.5));
    auto* select = FcObjectSetBuild("family", "missing", "family", "size", static_cast<const char*>(nullptr));
    auto* selectNone = FcObjectSetBuild(nullptr);
    CHECK(select && selectNone);
    auto* filtered = FcPatternFilter(source, select);
    auto* empty = FcPatternFilter(source, selectNone);
    FcObjectSetDestroy(select);
    FcObjectSetDestroy(selectNone);
    CHECK(filtered && empty && !FcPatternEqual(source, filtered));
    FcPatternDestroy_nid_postfix(source);
    FcValue value{};
    CHECK(FcPatternGet_nid_postfix(empty, "family", 0, &value) == FcResultNoMatch);
    CHECK(FcPatternGet_nid_postfix(filtered, "missing", 0, &value) == FcResultNoMatch);
    CHECK(FcPatternGet_nid_postfix(filtered, "weight", 0, &value) == FcResultNoMatch);
    CHECK(FcPatternGet_nid_postfix(filtered, "size", 0, &value) == FcResultMatch && value.type == FcTypeDouble && value.u.d == 12.5);
    const char* expected[] = {"First", "Second", "First", "Second"};
    for (int index = 0; index < static_cast<int>(std::size(expected)); ++index) {
        FcChar8* text = nullptr;
        CHECK(FcPatternGetString_nid_postfix(filtered, "family", index, &text) == FcResultMatch);
        CHECK(std::strcmp(reinterpret_cast<const char*>(text), expected[index]) == 0);
    }
    CHECK(FcPatternGet_nid_postfix(filtered, "family", 4, &value) == FcResultNoId);
    FcPatternDestroy_nid_postfix(empty);
    FcPatternDestroy_nid_postfix(filtered);
}

template <typename Fn>
static void ExpectFaultPreservingErrno(Fn&& fn, int line) {
    errno = 71;
    const bool faulted = Faults(fn);
    Require(faulted && errno == 71, line);
}

#define EXPECT_FAULT(...) ExpectFaultPreservingErrno([&] { __VA_ARGS__; }, __LINE__)

template <typename Fn>
static bool RejectsHandle(Fn&& fn) {
    errno = 71;
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return errno == 71;
    }
    return false;
}

static void ForeignHandles() {
    auto* pattern = FcPatternCreate();
    auto* languages = FcLangSetCreate();
    CHECK(pattern && languages);
    alignas(16) std::array<unsigned char, 256> memory{};
    auto* foreignPattern = reinterpret_cast<FcPattern*>(memory.data());
    auto* foreignLanguages = reinterpret_cast<FcLangSet*>(memory.data());
    CHECK(RejectsHandle([&] { FcPatternDestroy_nid_postfix(foreignPattern); }));
    CHECK(RejectsHandle([&] { FcPatternReference(foreignPattern); }));
    CHECK(RejectsHandle([&] { FcPatternDuplicate_nid_postfix(foreignPattern); }));
    CHECK(RejectsHandle([&] { FcPatternEqual(pattern, foreignPattern); }));
    CHECK(RejectsHandle([&] { FcPatternAddInteger_nid_postfix(foreignPattern, "weight", 80); }));
    CHECK(RejectsHandle([&] { FcPatternAddLangSet(pattern, "lang", foreignLanguages); }));
    CHECK(RejectsHandle([&] { FcPatternAddCharSet(pattern, "charset", reinterpret_cast<const FcCharSet*>(memory.data() + 1)); }));
    CHECK(RejectsHandle([&] { FcLangSetAdd(foreignLanguages, Text("en")); }));
    CHECK(RejectsHandle([&] { FcLangSetDestroy(foreignLanguages); }));

    CHECK(FcPatternAddLangSet(pattern, "lang", languages));
    FcLangSet* borrowed = nullptr;
    CHECK(FcPatternGetLangSet(pattern, "lang", 0, &borrowed) == FcResultMatch);
    CHECK(RejectsHandle([&] { FcLangSetDestroy(borrowed); }));
    CHECK(memory == decltype(memory){});
    FcLangSetDestroy(languages);
    FcPatternDestroy_nid_postfix(pattern);
}

static void GuestPointerChecks() {
    auto* pattern = FcPatternCreate();
    CHECK(pattern != nullptr);
    CHECK(FcPatternAddInteger_nid_postfix(pattern, "weight", 80));
    CHECK(FcPatternAddBool_nid_postfix(pattern, "scalable", 1));
    CHECK(FcPatternAddString(pattern, "family", Text("Mono")));
    const FcMatrix matrix{1.0, 0.0, 0.0, 1.0};
    CHECK(FcPatternAddMatrix(pattern, "matrix", &matrix));
    auto* charset = FcCharSetCreate();
    CHECK(charset != nullptr && FcCharSetAddChar(charset, 'A'));
    CHECK(FcPatternAddCharSet(pattern, "charset", charset));
    FcCharSetDestroy(charset);
    auto* langset = FcLangSetCreate();
    CHECK(langset != nullptr && FcLangSetAdd(langset, Text("en")));
    CHECK(FcPatternAddLangSet(pattern, "lang", langset));
    FcLangSetDestroy(langset);

    EXPECT_FAULT(FcPatternAddMatrix(pattern, "matrix", reinterpret_cast<const FcMatrix*>(std::uintptr_t{0x10})));

    void* roPage = nullptr;
    void* guardedPages = nullptr;
    std::size_t pageSize = 0;
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    pageSize = info.dwPageSize;
    roPage = VirtualAlloc(nullptr, pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    CHECK(roPage != nullptr);
    DWORD previous = 0;
    CHECK(VirtualProtect(roPage, pageSize, PAGE_READONLY, &previous) != 0);
    guardedPages = VirtualAlloc(nullptr, pageSize * 2, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    CHECK(guardedPages != nullptr);
    CHECK(VirtualProtect(static_cast<char*>(guardedPages) + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0);
#else
    const long size = sysconf(_SC_PAGESIZE);
    CHECK(size > 0);
    pageSize = static_cast<std::size_t>(size);
    roPage = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(roPage != MAP_FAILED);
    CHECK(mprotect(roPage, pageSize, PROT_READ) == 0);
    guardedPages = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(guardedPages != MAP_FAILED);
    CHECK(mprotect(static_cast<char*>(guardedPages) + pageSize, pageSize, PROT_NONE) == 0);
#endif
    auto* guardedBase = static_cast<char*>(guardedPages);
    auto* noAccessPage = guardedBase + pageSize;
    auto* badString = reinterpret_cast<const char*>(std::uintptr_t{0x10});
    auto* badText = reinterpret_cast<const FcChar8*>(std::uintptr_t{0x10});

    char* validBoundary = noAccessPage - 7;
    std::memcpy(validBoundary, "family", 7);
    FcChar8* boundaryOut = nullptr;
    CHECK(FcPatternGetString_nid_postfix(pattern, validBoundary, 0, &boundaryOut) == FcResultMatch);
    CHECK(std::strcmp(reinterpret_cast<const char*>(boundaryOut), "Mono") == 0);
    const char* boundaryEntryPtrs[] = {validBoundary};
    FcObjectSet boundaryEntrySet{1, 1, boundaryEntryPtrs};
    auto* boundaryFiltered = FcPatternFilter(pattern, &boundaryEntrySet);
    CHECK(boundaryFiltered != nullptr);
    FcChar8* filteredFamily = nullptr;
    CHECK(FcPatternGetString_nid_postfix(boundaryFiltered, "family", 0, &filteredFamily) == FcResultMatch);
    CHECK(std::strcmp(reinterpret_cast<const char*>(filteredFamily), "Mono") == 0);
    FcPatternDestroy_nid_postfix(boundaryFiltered);

    auto* testLang = FcLangSetCreate();
    CHECK(testLang != nullptr);
    char* validLang = noAccessPage - 3;
    std::memcpy(validLang, "en", 3);
    CHECK(FcLangSetAdd(testLang, reinterpret_cast<const FcChar8*>(validLang)) == 1);
    CHECK(FcLangSetHasLang(testLang, reinterpret_cast<const FcChar8*>(validLang)) == FcLangEqual);

    char* unterminated = noAccessPage - 4;
    std::memcpy(unterminated, "fami", 4);

    EXPECT_FAULT(FcLangSetAdd(testLang, badText));
    EXPECT_FAULT(FcLangSetAdd(testLang, reinterpret_cast<const FcChar8*>(noAccessPage)));
    EXPECT_FAULT(FcLangSetAdd(testLang, reinterpret_cast<const FcChar8*>(unterminated)));
    EXPECT_FAULT(FcLangSetHasLang(testLang, badText));
    EXPECT_FAULT(FcLangSetHasLang(testLang, reinterpret_cast<const FcChar8*>(noAccessPage)));
    EXPECT_FAULT(FcLangSetHasLang(testLang, reinterpret_cast<const FcChar8*>(unterminated)));

    EXPECT_FAULT(FcPatternAddInteger_nid_postfix(pattern, badString, 1));
    EXPECT_FAULT(FcPatternAddInteger_nid_postfix(pattern, unterminated, 1));
    EXPECT_FAULT(FcPatternAddBool_nid_postfix(pattern, badString, 1));
    EXPECT_FAULT(FcPatternAddBool_nid_postfix(pattern, unterminated, 1));
    EXPECT_FAULT(FcPatternAddDouble(pattern, badString, 1.5));
    EXPECT_FAULT(FcPatternAddDouble(pattern, unterminated, 1.5));
    EXPECT_FAULT(FcPatternAddString(pattern, badString, Text("x")));
    EXPECT_FAULT(FcPatternAddString(pattern, unterminated, Text("x")));
    EXPECT_FAULT(FcPatternAddString(pattern, "family", badText));
    EXPECT_FAULT(FcPatternAddString(pattern, "family", reinterpret_cast<const FcChar8*>(unterminated)));
    auto* tempCharSet = FcCharSetCreate();
    CHECK(tempCharSet != nullptr);
    EXPECT_FAULT(FcPatternAddCharSet(pattern, badString, tempCharSet));
    EXPECT_FAULT(FcPatternAddCharSet(pattern, unterminated, tempCharSet));
    FcCharSetDestroy(tempCharSet);
    EXPECT_FAULT(FcPatternAddLangSet(pattern, badString, testLang));
    EXPECT_FAULT(FcPatternAddLangSet(pattern, unterminated, testLang));
    FcLangSetDestroy(testLang);
    EXPECT_FAULT(FcPatternAddMatrix(pattern, badString, &matrix));
    EXPECT_FAULT(FcPatternAddMatrix(pattern, unterminated, &matrix));

    FcValue foundValue{};
    int foundInt = 0;
    EXPECT_FAULT(FcPatternGet_nid_postfix(pattern, badString, 0, &foundValue));
    EXPECT_FAULT(FcPatternGet_nid_postfix(pattern, unterminated, 0, &foundValue));
    EXPECT_FAULT(FcPatternGet_nid_postfix(nullptr, badString, 0, &foundValue));
    EXPECT_FAULT(FcPatternGetInteger_nid_postfix(pattern, badString, 0, &foundInt));
    EXPECT_FAULT(FcPatternGetInteger_nid_postfix(pattern, unterminated, 0, &foundInt));
    EXPECT_FAULT(FcPatternDel_nid_postfix(pattern, badString));
    EXPECT_FAULT(FcPatternDel_nid_postfix(pattern, unterminated));
    EXPECT_FAULT(FcPatternRemove(pattern, badString, 0));
    EXPECT_FAULT(FcPatternRemove(pattern, unterminated, 0));

    EXPECT_FAULT(FcPatternFilter(pattern, reinterpret_cast<const FcObjectSet*>(std::uintptr_t{0x10})));
    EXPECT_FAULT(FcPatternFilter(pattern, reinterpret_cast<const FcObjectSet*>(noAccessPage)));
    FcObjectSet negativeSet{-1, 0, nullptr};
    for (auto* source : {pattern, static_cast<FcPattern*>(nullptr)}) {
        auto* none = FcPatternFilter(source, &negativeSet);
        CHECK(none != nullptr);
        for (const char* object : {"weight", "scalable", "family", "matrix", "charset", "lang"}) {
            FcValue value{};
            CHECK(FcPatternGet_nid_postfix(pattern, object, 0, &value) == FcResultMatch);
            CHECK(FcPatternGet_nid_postfix(none, object, 0, &value) == FcResultNoMatch);
        }
        FcPatternDestroy_nid_postfix(none);
    }
    EXPECT_FAULT(FcPatternFilter(nullptr, &boundaryEntrySet));
    FcObjectSet nullArraySet{1, 1, nullptr};
    EXPECT_FAULT(FcPatternFilter(pattern, &nullArraySet));
    FcObjectSet badArraySet{1, 1, reinterpret_cast<const char**>(noAccessPage)};
    EXPECT_FAULT(FcPatternFilter(pattern, &badArraySet));
    const char* badEntryPtrs[] = {unterminated};
    FcObjectSet badEntrySet{1, 1, badEntryPtrs};
    EXPECT_FAULT(FcPatternFilter(pattern, &badEntrySet));
    const char* nullEntryPtrs[] = {nullptr};
    FcObjectSet nullEntrySet{1, 1, nullEntryPtrs};
    EXPECT_FAULT(FcPatternFilter(pattern, &nullEntrySet));

    EXPECT_FAULT(FcPatternGet_nid_postfix(pattern, "weight", 0, reinterpret_cast<FcValue*>(std::uintptr_t{0x10})));
    EXPECT_FAULT(FcPatternGet_nid_postfix(pattern, "weight", 0, static_cast<FcValue*>(roPage)));
    EXPECT_FAULT(FcPatternGetInteger_nid_postfix(pattern, "weight", 0, reinterpret_cast<int*>(std::uintptr_t{0x10})));
    EXPECT_FAULT(FcPatternGetInteger_nid_postfix(pattern, "weight", 0, static_cast<int*>(roPage)));
    EXPECT_FAULT(FcPatternGetBool_nid_postfix(pattern, "scalable", 0, static_cast<FcBool*>(roPage)));
    EXPECT_FAULT(FcPatternGetString_nid_postfix(pattern, "family", 0, static_cast<FcChar8**>(roPage)));
    EXPECT_FAULT(FcPatternGetMatrix(pattern, "matrix", 0, static_cast<FcMatrix**>(roPage)));
    EXPECT_FAULT(FcPatternGetCharSet(pattern, "charset", 0, static_cast<FcCharSet**>(roPage)));
    EXPECT_FAULT(FcPatternGetLangSet(pattern, "lang", 0, static_cast<FcLangSet**>(roPage)));

    auto* badLang = reinterpret_cast<FcLangSet*>(noAccessPage);
    auto* badPattern = reinterpret_cast<FcPattern*>(noAccessPage);
    auto* badCharSet = reinterpret_cast<FcCharSet*>(noAccessPage);
    EXPECT_FAULT(FcLangSetAdd(badLang, Text("en")));
    EXPECT_FAULT(FcLangSetHasLang(badLang, Text("en")));
    EXPECT_FAULT(FcLangSetDestroy(badLang));
    EXPECT_FAULT(FcPatternDestroy_nid_postfix(badPattern));
    EXPECT_FAULT(FcPatternReference(badPattern));
    EXPECT_FAULT(FcPatternDuplicate_nid_postfix(badPattern));
    EXPECT_FAULT(FcPatternFilter(badPattern, &boundaryEntrySet));
    EXPECT_FAULT(FcPatternEqual(badPattern, pattern));
    EXPECT_FAULT(FcPatternEqual(pattern, badPattern));
    EXPECT_FAULT(FcPatternDel_nid_postfix(badPattern, "family"));
    EXPECT_FAULT(FcPatternRemove(badPattern, "family", 0));
    EXPECT_FAULT(FcPatternGet_nid_postfix(badPattern, "family", 0, &foundValue));
    EXPECT_FAULT(FcPatternAddInteger_nid_postfix(badPattern, "weight", 80));
    EXPECT_FAULT(FcPatternAddLangSet(pattern, "lang", badLang));
    EXPECT_FAULT(FcPatternAddCharSet(pattern, "charset", badCharSet));
    EXPECT_FAULT(FcFontRenderPrepare(nullptr, badPattern, pattern));
    EXPECT_FAULT(FcFontRenderPrepare(nullptr, pattern, badPattern));
#ifdef _WIN32
    VirtualFree(guardedPages, 0, MEM_RELEASE);
    VirtualFree(roPage, 0, MEM_RELEASE);
#else
    munmap(guardedPages, pageSize * 2);
    munmap(roPage, pageSize);
#endif
    FcPatternDestroy_nid_postfix(pattern);
}

int main() {
    CharSetValues();
    LangSetValues();
    PatternFiltering();
    Languages();
    Patterns();
    IntegerGetters();
    Equality();
    FontSets();
    FreeTypeFaceGetter();
    GuestPointerChecks();
    ForeignHandles();
    DefaultSubstitute();
    NullArgumentFaults();
}
