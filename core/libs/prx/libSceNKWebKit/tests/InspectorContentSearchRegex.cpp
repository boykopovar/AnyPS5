#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include "prx/libSceNKWebKit/src/WtfJsonAccess.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdk.hpp"

#include "prx/libSceNKWebKit/tests/CutGuest.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <optional>
#include <set>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

using Jsc::WtfAbi::StringImpl;
using Jsc::YarrAbi::RegularExpression;
using Jsc::YarrAbi::StringReference;

namespace {

const auto Create = &_ZN9Inspector22ContentSearchUtilities38createRegularExpressionForSearchStringERKN3WTF6StringEbNS0_16SearchStringTypeE;
const auto SearchLines = &_ZN9Inspector22ContentSearchUtilities19searchInTextByLinesERKN3WTF6StringES4_bb;
const auto Count = &_ZN9Inspector22ContentSearchUtilities29countRegularExpressionMatchesERKN3JSC4Yarr17RegularExpressionERKN3WTF6StringE;
const auto Match = &_ZNK3JSC4Yarr17RegularExpression5matchERKN3WTF6StringEiPi;
const auto IsValid = &_ZNK3JSC4Yarr17RegularExpression7isValidEv;
const auto Destroy = &_ZN3JSC4Yarr17RegularExpressionD1Ev;

constexpr int Regex = NKWebKit::InspectorAbi::SearchStringTypeRegex;
constexpr int ExactString = NKWebKit::InspectorAbi::SearchStringTypeExactString;
constexpr int ContainsString = NKWebKit::InspectorAbi::SearchStringTypeContainsString;

std::set<void*> live;

void* APS5_VABI TestAllocate(std::size_t size) {
    void* pointer = std::malloc(size ? size : 1);
    if (pointer) live.insert(pointer);
    return pointer;
}

void APS5_VABI TestFree(void* pointer) {
    if (!pointer) return;
    if (live.erase(pointer) != 1) std::abort();
    std::free(pointer);
}

void* APS5_VABI TestCalloc(std::size_t count, std::size_t size) {
    void* pointer = TestAllocate(count * size);
    if (pointer) std::memset(pointer, 0, count * size);
    return pointer;
}

void* APS5_VABI TestReallocate(void*, std::size_t) { std::abort(); }
void* APS5_VABI TestAlign(std::size_t, std::size_t size) { return TestAllocate(size); }
void* APS5_VABI TestRealign(void*, std::size_t, std::size_t) { std::abort(); }
int APS5_VABI TestPosixAlign(void** pointer, std::size_t, std::size_t size) {
    *pointer = TestAllocate(size);
    return *pointer ? 0 : 12;
}

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "Inspector content search regex check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

template<typename TCall>
bool ThrowsInvalid(TCall call) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

StringImpl Latin1(const std::string& text) {
    return StringImpl{2, static_cast<unsigned>(text.size()), text.data(), 4};
}

StringImpl Utf16(const std::u16string& text) {
    return StringImpl{2, static_cast<unsigned>(text.size()), text.data(), 0};
}

RegularExpression CreateFrom(const StringImpl* impl, bool caseSensitive, int type) {
    const StringReference reference{const_cast<StringImpl*>(impl)};
    RegularExpression result{};
    Require(Create(&result, &reference, caseSensitive, type) == &result);
    Require(result.d != nullptr);
    return result;
}

RegularExpression Make(const std::string& search, bool caseSensitive, int type) {
    const StringImpl impl = Latin1(search);
    return CreateFrom(&impl, caseSensitive, type);
}

int MatchIn(const RegularExpression& expression, const StringImpl& impl) {
    const StringReference reference{const_cast<StringImpl*>(&impl)};
    return Match(&expression, &reference, 0, nullptr);
}

int MatchIn(const RegularExpression& expression, const std::string& text) {
    return MatchIn(expression, Latin1(text));
}

int CountIn(const RegularExpression& expression, const StringImpl& impl) {
    const StringReference reference{const_cast<StringImpl*>(&impl)};
    return Count(&expression, &reference);
}

int CountIn(const RegularExpression& expression, const std::string& text) {
    return CountIn(expression, Latin1(text));
}

struct ExpectedLine {
    unsigned number;
    std::u16string_view content;
};

void CheckLines(StringImpl text, StringImpl query, bool sensitive, bool regex, std::initializer_list<ExpectedLine> expected) {
    using namespace NKWebKit::JsonAbi;
    const StringReference source{&text};
    const StringReference pattern{&query};
    const auto matches = SearchLines(&source, &pattern, sensitive, regex);
    Require(matches.Get() && matches->valueType == ValueType::Array && matches->refCount == 1);
    Require(matches->elements.size == expected.size());
    unsigned index = 0;
    for (const auto& line : expected) {
        const auto& item = matches->elements.buffer[index++];
        Require(item.Get() && item->valueType == ValueType::Object);
        const auto& object = static_cast<const ObjectBase&>(*item);
        Require(object.order.size == 2);
        const auto number = GetValue(object, MakeString({"lineNumber"}));
        const auto content = GetValue(object, MakeString({"lineContent"}));
        Require(number && number->valueType == ValueType::Double && number->data.number == line.number);
        Require(content && content->valueType == ValueType::String && content->data.string);
        const auto view = NKWebKit::WtfAbi::ViewOf(content->data.string);
        Require(view.length == line.content.size());
        for (unsigned i = 0; i < view.length; ++i) Require(NKWebKit::WtfAbi::CodeUnitAt(view, i) == line.content[i]);
    }
}

void TestSearchLines() {
    const std::string text = "skip\nA.B a.b\r\naxb\na.b";
    CheckLines(Latin1(text), Latin1("A.B"), true, false, {{1, u"A.B a.b\r\n"}});
    CheckLines(Latin1(text), Latin1("A.B"), false, false, {{1, u"A.B a.b\r\n"}, {3, u"a.b"}});
    CheckLines(Latin1(text), Latin1("^a.b"), false, true, {{1, u"A.B a.b\r\n"}, {2, u"axb\n"}, {3, u"a.b"}});
    CheckLines(Latin1(text), Latin1("("), true, true, {});
    CheckLines(Latin1("a\nb"), Latin1("a\\nb"), true, true, {});
    CheckLines(Latin1("a\n\nb"), Latin1("^"), true, true, {{0, u"a\n"}, {1, u"\n"}, {2, u"b"}, {3, u""}});
    CheckLines(Latin1("x\n"), Latin1(""), true, false, {{0, u"x\n"}, {1, u""}});
    CheckLines(Latin1(""), Latin1("^"), true, true, {});
    CheckLines(Utf16(u"x\n\u4e2d\r\u2028\u4e2d\nz"), Utf16(u"\u4e2d"), true, false, {{1, u"\u4e2d\r\u2028\u4e2d\n"}});
    CheckLines(Latin1(std::string("a\0b\n", 4)), Utf16(u"b"), true, false, {{0, std::u16string_view(u"a\0b\n", 4)}});
    const StringReference empty{nullptr};
    Require(SearchLines(&empty, &empty, true, false)->elements.size == 0);
    StringImpl missing{2, 1, nullptr, 4};
    const StringReference broken{&missing};
    Require(ThrowsInvalid([&] { SearchLines(&broken, &empty, true, false); }));
    Require(ThrowsInvalid([&] { SearchLines(&empty, &broken, true, true); }));
    Require(ThrowsInvalid([&] { SearchLines(nullptr, &empty, true, false); }));
    Require(ThrowsInvalid([&] { SearchLines(&empty, nullptr, true, false); }));
}

void TestSearchStringTypes() {
    RegularExpression contains = Make("a.b", true, ContainsString);
    Require(MatchIn(contains, "axb") == -1);
    Require(MatchIn(contains, "za.b") == 1);
    Require(MatchIn(contains, "a.bz") == 0);
    Destroy(&contains);

    RegularExpression exact = Make("a.b", true, ExactString);
    Require(MatchIn(exact, "a.b") == 0);
    Require(MatchIn(exact, "xa.b") == -1);
    Require(MatchIn(exact, "a.bx") == -1);
    Require(MatchIn(exact, "axb") == -1);
    Destroy(&exact);

    RegularExpression regex = Make("a.b", true, Regex);
    Require(MatchIn(regex, "zaxb") == 1);
    Require(MatchIn(regex, "a.b") == 0);
    Destroy(&regex);

    RegularExpression anchored = Make("^b+$", true, Regex);
    Require(MatchIn(anchored, "bbb") == 0);
    Require(MatchIn(anchored, "abbb") == -1);
    Destroy(&anchored);
}

void TestCaseSensitivity() {
    RegularExpression insensitive = Make("ABC", false, ContainsString);
    Require(MatchIn(insensitive, "xabc") == 1);
    Require(MatchIn(insensitive, "xAbC") == 1);
    Destroy(&insensitive);

    RegularExpression sensitive = Make("ABC", true, ContainsString);
    Require(MatchIn(sensitive, "xabc") == -1);
    Require(MatchIn(sensitive, "xABC") == 1);
    Destroy(&sensitive);

    RegularExpression exact = Make("Ab", false, ExactString);
    Require(MatchIn(exact, "aB") == 0);
    Require(MatchIn(exact, "aBc") == -1);
    Destroy(&exact);

    RegularExpression regex = Make("a+", false, Regex);
    Require(MatchIn(regex, "xxAA") == 2);
    Destroy(&regex);
}

void TestEscaping() {
    const std::string specials = "[](){}+-*.,?\\^$|";
    RegularExpression all = Make(specials, true, ContainsString);
    Require(IsValid(&all));
    Require(MatchIn(all, "x" + specials) == 1);
    Require(MatchIn(all, specials.substr(1)) == -1);
    Destroy(&all);

    RegularExpression exactAll = Make(specials, true, ExactString);
    Require(MatchIn(exactAll, specials) == 0);
    Require(MatchIn(exactAll, specials + "x") == -1);
    Destroy(&exactAll);

    for (const char special : specials) {
        RegularExpression single = Make(std::string(1, special), true, ContainsString);
        Require(IsValid(&single));
        Require(MatchIn(single, std::string("ab") + special) == 2);
        Require(MatchIn(single, "ab") == -1);
        Destroy(&single);
    }

    RegularExpression plain = Make("a/b:c'd\"e", true, ExactString);
    Require(MatchIn(plain, "a/b:c'd\"e") == 0);
    Destroy(&plain);

    RegularExpression unescaped = Make("(", true, Regex);
    Require(!IsValid(&unescaped));
    Require(MatchIn(unescaped, "(") == -1);
    Destroy(&unescaped);
}

void TestWideAndNullSearchStrings() {
    const std::u16string search = u"é.中";
    const StringImpl wide = Utf16(search);
    RegularExpression contains = CreateFrom(&wide, true, ContainsString);
    Require(MatchIn(contains, Utf16(u"xé.中")) == 1);
    Require(MatchIn(contains, Utf16(u"xéz中")) == -1);
    Destroy(&contains);

    const std::string latin = "\xe9.";
    RegularExpression latinExact = Make(latin, false, ExactString);
    Require(MatchIn(latinExact, Utf16(u"é.")) == 0);
    Require(MatchIn(latinExact, Utf16(u"éx")) == -1);
    Destroy(&latinExact);

    RegularExpression nullContains = CreateFrom(nullptr, true, ContainsString);
    Require(IsValid(&nullContains));
    Require(MatchIn(nullContains, "abc") == 0);
    Destroy(&nullContains);

    RegularExpression nullExact = CreateFrom(nullptr, true, ExactString);
    Require(MatchIn(nullExact, "") == 0);
    Require(MatchIn(nullExact, "abc") == -1);
    Destroy(&nullExact);

    RegularExpression nullRegex = CreateFrom(nullptr, true, Regex);
    Require(IsValid(&nullRegex));
    Require(MatchIn(nullRegex, "abc") == 0);
    Destroy(&nullRegex);

    const StringImpl broken{2, 3, nullptr, 4};
    for (const int type : {ExactString, ContainsString}) {
        Require(ThrowsInvalid([&] {
            const StringReference reference{const_cast<StringImpl*>(&broken)};
            RegularExpression result{};
            Create(&result, &reference, true, type);
        }));
    }
}

void TestCreateRejectsBadArguments() {
    const std::string text = "a";
    const StringImpl impl = Latin1(text);
    const StringReference reference{const_cast<StringImpl*>(&impl)};
    for (const int type : {-1, 3, 255}) {
        RegularExpression result{};
        Require(ThrowsInvalid([&] { Create(&result, &reference, true, type); }));
        Require(result.d == nullptr);
    }
    RegularExpression result{};
    Require(ThrowsInvalid([&] { Create(nullptr, &reference, true, ContainsString); }));
    Require(ThrowsInvalid([&] { Create(&result, nullptr, true, ContainsString); }));
    Require(result.d == nullptr);
    Require(live.empty());
}

void TestCount() {
    RegularExpression a = Make("a", true, Regex);
    Require(CountIn(a, "banana") == 3);
    Require(CountIn(a, "bnn") == 0);
    Require(CountIn(a, "a") == 1);
    Destroy(&a);

    RegularExpression pair = Make("aa", true, Regex);
    Require(CountIn(pair, "aaa") == 2);
    Require(CountIn(pair, "aaaa") == 3);
    Require(CountIn(pair, "aba") == 0);
    Destroy(&pair);

    RegularExpression star = Make("a*", true, Regex);
    Require(CountIn(star, "baaa") == 3);
    Require(CountIn(star, "bbb") == 0);
    Require(CountIn(star, "") == 0);
    Destroy(&star);

    RegularExpression end = Make("$", true, Regex);
    Require(CountIn(end, "ab") == 0);
    Destroy(&end);

    RegularExpression an = Make("AN", false, ContainsString);
    Require(CountIn(an, "banana") == 2);
    Require(CountIn(an, "BANANA") == 2);
    Destroy(&an);

    RegularExpression dot = Make(".", true, ContainsString);
    Require(CountIn(dot, "a.b.c") == 2);
    Destroy(&dot);

    const std::u16string widePatternText = u"中";
    const StringImpl widePattern = Utf16(widePatternText);
    RegularExpression wide = CreateFrom(&widePattern, true, Regex);
    Require(CountIn(wide, Utf16(u"中中x中")) == 3);
    Destroy(&wide);

    RegularExpression invalid = Make("(", true, Regex);
    Require(CountIn(invalid, "((") == 0);
    Destroy(&invalid);
}

void TestCountEmptyAndBadArguments() {
    RegularExpression star = Make("a*", true, Regex);
    const StringReference nullContent{nullptr};
    Require(Count(&star, &nullContent) == 0);
    const std::string emptyText;
    const StringImpl empty = Latin1(emptyText);
    Require(CountIn(star, empty) == 0);

    RegularExpression unset{};
    Require(Count(&unset, &nullContent) == 0);
    Require(CountIn(unset, empty) == 0);
    Require(ThrowsInvalid([&] { CountIn(unset, "a"); }));
    Require(ThrowsInvalid([&] { Count(nullptr, &nullContent); }));
    Require(ThrowsInvalid([&] { Count(&star, nullptr); }));
    Destroy(&star);
}

struct GuardedPages {
    unsigned char* base = nullptr;
    std::size_t pageSize = 0;

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 3, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
        DWORD previous = 0;
        Require(VirtualProtect(base + pageSize * 2, pageSize, PAGE_NOACCESS, &previous) != 0);
#else
        const long size = sysconf(_SC_PAGESIZE);
        Require(size > 0);
        pageSize = static_cast<std::size_t>(size);
        void* mapped = mmap(nullptr, pageSize * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<unsigned char*>(mapped);
        Require(mprotect(base + pageSize * 2, pageSize, PROT_NONE) == 0);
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

    void ProtectReadOnly() {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(base + pageSize, pageSize, PAGE_READONLY, &previous) != 0);
#else
        Require(mprotect(base + pageSize, pageSize, PROT_READ) == 0);
#endif
    }

    unsigned char* Writable() const { return base; }
    unsigned char* ReadOnly() const { return base + pageSize; }
    unsigned char* Guard() const { return base + pageSize * 2; }
};

template<typename TCall>
void RequireNotImplemented(TCall&& call) {
    const auto before = NotImplementedCalls_nid_no_patch();
    bool threw = false;
    try {
        call();
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Require(threw);
    Require(NotImplementedCalls_nid_no_patch() == before + 1);
}

const auto Find = &_ZN9Inspector22ContentSearchUtilities26findStylesheetSourceMapURLERKN3WTF6StringE;

void RequireMap(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "Stylesheet source map check failed at line %u\n", location.line());
    std::abort();
}

template<typename Character, std::size_t N>
void CheckSourceMap(const Character (&text)[N], std::optional<std::u16string_view> expected = std::nullopt,
           std::source_location location = std::source_location::current()) {
    constexpr bool narrow = sizeof(Character) == 1;
    StringImpl input{2, static_cast<unsigned>(N - 1), text, narrow ? 4u : 0u};
    const StringReference source{&input};
    const auto result = Find(&source);
    RequireMap(source.impl == &input && input.refCount == 2 && input.data == text, location);
    RequireMap((result.impl != nullptr) == expected.has_value(), location);
    if (!expected) return;
    const auto view = NKWebKit::WtfAbi::ViewOf(result.impl);
    RequireMap(view.length == expected->size(), location);
    if (view.length) RequireMap(view.is8Bit == narrow && result.impl->refCount == 2, location);
    for (unsigned i = 0; i < view.length; ++i)
        RequireMap(NKWebKit::WtfAbi::CodeUnitAt(view, i) == (*expected)[i], location);
}

void TestSourceMaps() {
    CheckSourceMap("body{} /*# sourceMappingURL=style.css.map */", u"style.css.map");
    CheckSourceMap("/*@\tsourceMappingURL=  \tdata:application/json;base64,YQ==\t*/", u"data:application/json;base64,YQ==");
    CheckSourceMap("/*# sourceMappingURL=a*/ /*# sourceMappingURL=b*/", u"a");
    CheckSourceMap("/*# sourceMappingURL=a*/b*/", u"a*/b");
    CheckSourceMap("/*# sourceMappingURL=a*/b  */", u"a*/b");
    CheckSourceMap("/*# sourceMappingURL=bad value */\n/*@ sourceMappingURL=good*/", u"good");
    CheckSourceMap("/*# sourceMappingURL= */ /*# sourceMappingURL=b*/", u"");
    CheckSourceMap("/*# sourceMappingURL=*/", u"");
    CheckSourceMap("/*# sourceMappingURL=a\0b*/", std::u16string_view(u"a\0b", 3));
    CheckSourceMap("/*# sourceMappingURL=caf\xe9.map*/", u"caf\u00e9.map");
    CheckSourceMap(u"\u4e2d/*# sourceMappingURL=ascii.map*/", u"ascii.map");
    CheckSourceMap(u"/*# sourceMappingURL=\u4e2d/\U0001f600.map */", u"\u4e2d/\U0001f600.map");
    CheckSourceMap(u"/*# sourceMappingURL=a\u0085\u200bb*/", u"a\u0085\u200bb");
    CheckSourceMap("");
    CheckSourceMap("//# sourceMappingURL=ignored");
    CheckSourceMap("/*#  sourceMappingURL=ignored */");
    CheckSourceMap("/*#\nsourceMappingURL=ignored */");
    CheckSourceMap("/*# sourcemappingURL=ignored */");
    CheckSourceMap("/*# sourceMappingURL =ignored */");
    CheckSourceMap("/*# sourceMappingURL='ignored' */");
    CheckSourceMap("/*# sourceMappingURL=\"ignored\" */");
    CheckSourceMap("/*# sourceMappingURL=a\n*/");
    CheckSourceMap("/*# sourceMappingURL=unterminated");
    CheckSourceMap("/*# sourceMappingURL=a\xa0" "b*/");
    CheckSourceMap(u"/*# sourceMappingURL=a\u2028b*/");
    CheckSourceMap(u"/*# sourceMappingURL=a\ufeffb*/");
}

void TestSourceMapGuestReads() {
    const StringReference empty{};
    RequireMap(!Find(&empty).impl);
    StringImpl missing{2, 1, nullptr, 4};
    const StringReference broken{&missing};
    for (const auto* input : std::initializer_list<const StringReference*>{nullptr, &broken}) {
        bool rejected = false;
        try {
            Find(input);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        RequireMap(rejected);
    }

    GuestPages pages;
    constexpr char16_t text[] = u"/*# sourceMappingURL=x*/";
    constexpr auto length = sizeof(text) / sizeof(char16_t) - 1;
    auto* data = pages.LastBytes(length * sizeof(char16_t));
    std::memcpy(data, text, length * sizeof(char16_t));
    pages.MakeReadOnly();
    StringImpl wide{2, length, data, 0};
    const StringReference source{&wide};
    const auto result = Find(&source);
    RequireMap(result.impl && result.impl->length == 1);
    RequireMap(NKWebKit::WtfAbi::CodeUnitAt(NKWebKit::WtfAbi::ViewOf(result.impl), 0) == u'x');
    ++wide.length;
    RequireMap(RefusesGuest([&] { Find(&source); }));
    const StringReference badImpl{reinterpret_cast<StringImpl*>(pages.LastBytes(0))};
    RequireMap(RefusesGuest([&] { Find(&badImpl); }));
    RequireMap(RefusesGuest([&] { Find(reinterpret_cast<const StringReference*>(pages.LastBytes(0))); }));
}

void TestGuestPointers() {
    GuardedPages pages;
    const std::string text = "a.b";
    const StringImpl impl = Latin1(text);
    const StringReference ref{const_cast<StringImpl*>(&impl)};
    const StringReference nullContent{nullptr};
    RegularExpression valid = Make("a", true, Regex);

    std::memcpy(pages.ReadOnly(), &ref, sizeof(ref));
    std::memcpy(pages.ReadOnly() + 64, &valid, sizeof(valid));
    pages.ProtectReadOnly();

    RegularExpression created{};
    Require(Create(&created, reinterpret_cast<const StringReference*>(pages.ReadOnly()), true, ContainsString) == &created);
    Require(created.d != nullptr);
    Destroy(&created);

    Require(Count(reinterpret_cast<const RegularExpression*>(pages.ReadOnly() + 64), reinterpret_cast<const StringReference*>(pages.ReadOnly())) == 1);

    for (const int type : {Regex, ExactString, ContainsString}) {
        RequireNotImplemented([&] {
            Create(reinterpret_cast<RegularExpression*>(pages.Guard()), &ref, true, type);
        });
        RequireNotImplemented([&] {
            Create(reinterpret_cast<RegularExpression*>(pages.ReadOnly()), &ref, true, type);
        });
        unsigned char* const splitResult = pages.ReadOnly() - 4;
        std::memset(splitResult, 0x5A, 4);
        RequireNotImplemented([&] {
            Create(reinterpret_cast<RegularExpression*>(splitResult), &ref, true, type);
        });
        for (std::size_t i = 0; i < 4; ++i) Require(splitResult[i] == 0x5A);

        RegularExpression out{};
        RequireNotImplemented([&] {
            Create(&out, reinterpret_cast<const StringReference*>(pages.Guard()), true, type);
        });
        Require(out.d == nullptr);

        const StringReference badImplRef{reinterpret_cast<StringImpl*>(pages.Guard())};
        RequireNotImplemented([&] {
            Create(&out, &badImplRef, true, type);
        });
        Require(out.d == nullptr);

        StringImpl badCharsImpl{2, 4, pages.Guard(), 4};
        const StringReference badCharsRef{&badCharsImpl};
        RequireNotImplemented([&] {
            Create(&out, &badCharsRef, true, type);
        });
        Require(out.d == nullptr);

        StringImpl splitCharsImpl{2, 4, pages.Guard() - 2, 0};
        const StringReference splitCharsRef{&splitCharsImpl};
        RequireNotImplemented([&] {
            Create(&out, &splitCharsRef, true, type);
        });
        Require(out.d == nullptr);
    }

    RequireNotImplemented([&] {
        Count(reinterpret_cast<const RegularExpression*>(pages.Guard()), &nullContent);
    });
    RequireNotImplemented([&] {
        Count(reinterpret_cast<const RegularExpression*>(pages.Guard() - 4), &ref);
    });

    const RegularExpression guardPrivate{reinterpret_cast<Jsc::YarrAbi::RegularExpressionPrivate*>(pages.Guard())};
    RequireNotImplemented([&] {
        Count(&guardPrivate, &ref);
    });
    const RegularExpression roPrivate{reinterpret_cast<Jsc::YarrAbi::RegularExpressionPrivate*>(pages.ReadOnly())};
    RequireNotImplemented([&] {
        Count(&roPrivate, &ref);
    });

    RequireNotImplemented([&] {
        Count(&valid, reinterpret_cast<const StringReference*>(pages.Guard()));
    });
    const StringReference badContentImplRef{reinterpret_cast<StringImpl*>(pages.Guard())};
    RequireNotImplemented([&] {
        Count(&valid, &badContentImplRef);
    });
    StringImpl badContentChars{2, 4, pages.Guard(), 4};
    const StringReference badContentCharsRef{&badContentChars};
    RequireNotImplemented([&] {
        Count(&valid, &badContentCharsRef);
    });
    StringImpl splitContentChars{2, 4, pages.Guard() - 2, 4};
    const StringReference splitContentCharsRef{&splitContentChars};
    RequireNotImplemented([&] {
        Count(&valid, &splitContentCharsRef);
    });

    const auto* unreadable = reinterpret_cast<const StringReference*>(pages.Guard());
    for (const auto* bad : {unreadable, &badContentImplRef, &splitContentCharsRef}) {
        RequireNotImplemented([&] { SearchLines(bad, &ref, true, false); });
        RequireNotImplemented([&] { SearchLines(&ref, bad, true, true); });
    }
    Destroy(&valid);
    Require(live.empty());
}

}

int main() {
    const std::array<void*, 10> api {
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ProgramSdk::Install();
    ApplicationHeapRegister_nid_no_patch(api.data());
    TestSearchStringTypes();
    TestCaseSensitivity();
    TestEscaping();
    TestWideAndNullSearchStrings();
    TestCreateRejectsBadArguments();
    TestCount();
    TestCountEmptyAndBadArguments();
    for (const auto sdk : {0x01000000u, ProgramSdk::Sdk300, ProgramSdk::Sdk800, ProgramSdk::Sdk900, 0u}) {
        ProgramSdk::Use(sdk);
        TestSearchLines();
        TestSourceMaps();
        Require(live.empty());
    }
    TestSourceMapGuestReads();
    TestGuestPointers();
    Require(live.empty());
    return 0;
}
