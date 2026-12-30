#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>

#include "prx/libSceIcu/include/InventoryExports.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <string_view>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

using LocaleFunction = std::int32_t (APS5_VABI*)(const char*, char*, std::int32_t, std::int32_t*);

struct Case {
    const char* locale;
    const char* expected;
};

void Check(LocaleFunction function, bool wholeOnly, std::initializer_list<Case> cases) {
    for (const auto& item : cases) {
        const std::string_view expected(item.expected);
        for (const std::int32_t capacity : {0, 1, 2, 3, 4, 5, 8, 16, 64}) {
            std::array<char, 80> buffer{};
            buffer.fill('Q');
            std::int32_t status = 0;
            const auto length = function(item.locale, buffer.data(), capacity, &status);
            assert(length == static_cast<std::int32_t>(expected.size()));
            assert(status == (capacity < length ? 15 : capacity == length ? -124 : 0));
            const auto copied = wholeOnly && capacity < length ? 0 :
                                std::min(capacity, length);
            for (std::int32_t index = 0; index < copied; ++index)
                assert(buffer[index] == expected[static_cast<std::size_t>(index)]);
            if (capacity > length) assert(buffer[length] == '\0');
            for (std::size_t index = static_cast<std::size_t>(
                     capacity > length ? length + 1 : copied); index < buffer.size(); ++index) {
                assert(buffer[index] == 'Q');
            }
        }
    }
}

void CheckLongLanguageTag() {
    for (const LocaleFunction function : {uloc_getBaseName, uloc_canonicalize}) {
        for (const int groups : {16, 17, 20}) {
            std::string tag = "en-a";
            std::string unconverted = "A";
            for (int group = 0; group < groups; ++group) {
                tag += "-abcdefgh";
                unconverted += "_ABCDEFGH";
            }
            const bool fits = groups == 16;
            const std::string expected = !fits ? unconverted : function == uloc_getBaseName ? "en" : "en@a=" + tag.substr(5);
            for (const std::int32_t capacity : {0, 8, 240}) {
                std::array<char, 256> buffer{};
                buffer.fill('Q');
                std::int32_t status = 0;
                const auto length = function(tag.c_str(), buffer.data(), capacity, &status);
                assert(length == static_cast<std::int32_t>(expected.size()));
                assert(status == (!fits || capacity < length ? 15 : 0));
                const auto copied = static_cast<std::size_t>(std::min(capacity, length));
                assert(std::memcmp(buffer.data(), expected.data(), copied) == 0);
                if (fits && capacity > length) assert(buffer[copied] == '\0');
                for (std::size_t index = copied + (fits && capacity > length ? 1 : 0); index < buffer.size(); ++index)
                    assert(buffer[index] == 'Q');
            }
        }
    }
}

void CheckKeywordFailure(const std::string& locale, std::int32_t expectedStatus) {
    const std::string expected = locale.substr(0, locale.find('@') + 1);
    for (const std::int32_t capacity : {0, 2, 64}) {
        std::array<char, 80> buffer{};
        buffer.fill('Q');
        std::int32_t status = 0;
        const auto length = uloc_canonicalize(locale.c_str(), buffer.data(), capacity, &status);
        assert(length == static_cast<std::int32_t>(expected.size()));
        assert(status == expectedStatus);
        const auto copied = static_cast<std::size_t>(std::min(capacity, length));
        assert(std::memcmp(buffer.data(), expected.data(), copied) == 0);
        for (std::size_t index = copied; index < buffer.size(); ++index) assert(buffer[index] == 'Q');
    }
}

void CheckKeywordFailures() {
    for (const char* locale : {"en@a=", "en@a= ;b=c", "en@=b", "en@ =b", "en@a=b;;c=d", "en@a=b;c", "en@a=b;c;d=e"})
        CheckKeywordFailure(locale, 3);
    CheckKeywordFailure("en@abcdefghijklmnopqrstuvwxy=1", 5);
    CheckKeywordFailure("en@a                        =1", 5);
    std::string many = "en@";
    for (char name = 'a'; name < 'a' + 25; ++name) many += std::string(1, name) + "=1;";
    std::array<char, 160> buffer{};
    std::int32_t status = 0;
    assert(uloc_canonicalize(many.c_str(), buffer.data(), 160, &status) == static_cast<std::int32_t>(many.size()) - 1);
    assert(status == 0 && many.compare(0, many.size() - 1, buffer.data()) == 0);
    CheckKeywordFailure(many + "a=2", 5);
    CheckKeywordFailure(many + "z=2", 5);
}

void CheckKeyword(const char* locale, const char* keyword, const char* expected,
                  std::int32_t expectedStatus = 0) {
    for (const std::int32_t capacity : {0, 1, 2, 3, 4, 5, 8, 64}) {
        std::array<char, 80> buffer{};
        buffer.fill('Q');
        std::int32_t status = 0;
        const auto length = uloc_getKeywordValue(locale, keyword, buffer.data(), capacity, &status);
        if (expectedStatus) {
            assert(length == 0 && status == expectedStatus);
            assert(buffer[0] == 'Q');
            continue;
        }
        const auto required = static_cast<std::int32_t>(std::strlen(expected));
        assert(length == required);
        assert(status == (capacity < required ? 15 : capacity == required ? -124 : 0));
        for (std::int32_t index = 0; index < std::min(capacity, required); ++index)
            assert(buffer[index] == expected[index]);
        if (capacity > required) assert(buffer[required] == '\0');
    }
}

struct GuardedPage {
    char* page = nullptr;
    std::size_t size = 0;

    GuardedPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        page = static_cast<char*>(VirtualAlloc(nullptr, 3 * size, MEM_RESERVE, PAGE_NOACCESS));
        assert(page != nullptr && VirtualAlloc(page, 2 * size, MEM_COMMIT, PAGE_READWRITE) != nullptr);
#else
        size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        void* mapping = mmap(nullptr, 3 * size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        assert(mapping != MAP_FAILED);
        page = static_cast<char*>(mapping);
        assert(mprotect(page + 2 * size, size, PROT_NONE) == 0);
#endif
    }

    void ReadOnly() {
#ifdef _WIN32
        DWORD old = 0;
        assert(VirtualProtect(page + size, size, PAGE_READONLY, &old) != 0);
#else
        assert(mprotect(page + size, size, PROT_READ) == 0);
#endif
    }

    char* Writable() const { return page; }
    char* ReadOnlyPage() const { return page + size; }
    char* Unmapped() const { return page + 2 * size; }
};

template<typename TAction>
void RequireRejected(TAction action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

void CheckGuestPointers() {
    GuardedPage guard;
    const char* edge = guard.ReadOnlyPage() - 6;
    std::memcpy(guard.ReadOnlyPage() - 6, "en_US", 6);
    std::memcpy(guard.ReadOnlyPage() + guard.size - 16, "de_DE@x=y", 10);
    auto* readOnlyStatus = reinterpret_cast<std::int32_t*>(guard.ReadOnlyPage());
    *readOnlyStatus = 0;
    const char* readOnlyLocale = guard.ReadOnlyPage() + guard.size - 16;
    std::memcpy(guard.Unmapped() - 4, "en_U", 4);
    guard.ReadOnly();
    auto* unmappedStatus = reinterpret_cast<std::int32_t*>(guard.Unmapped());
    const char* unmapped = guard.Unmapped();
    const char* straddling = guard.Unmapped() - 4;
    std::array<char, 16> output{};
    std::int32_t status = 0;

    output.fill('Q');
    assert(uloc_getParent(edge, output.data(), 16, &status) == 2 && status == 0);
    assert(std::string_view(output.data()) == "en");
    output.fill('Q');
    assert(uloc_getParent(readOnlyLocale, output.data(), 16, readOnlyStatus) == 2 && *readOnlyStatus == 0);
    assert(std::string_view(output.data()) == "de");
    output.fill('Q');
    assert(uloc_getKeywordValue(readOnlyLocale, "x", output.data(), 16, &status) == 1 && status == 0);
    assert(std::string_view(output.data()) == "y");

    RequireRejected([&] { uloc_getParent(unmapped, output.data(), 16, &status); });
    RequireRejected([&] { uloc_getParent(straddling, output.data(), 16, &status); });
    RequireRejected([&] { uloc_getParent("en_US", guard.Unmapped(), 16, &status); });
    RequireRejected([&] { uloc_getParent("en_US", guard.ReadOnlyPage(), 16, &status); });
    RequireRejected([&] { uloc_getParent("en_US", output.data(), 16, unmappedStatus); });
    RequireRejected([&] { uloc_getParent("en_US", output.data(), 2, readOnlyStatus); });
    RequireRejected([&] { uloc_getParent("en_US", output.data(), -1, readOnlyStatus); });
    assert(status == 0 && *readOnlyStatus == 0);

    const struct {
        LocaleFunction function;
        std::string_view value;
    } components[] = {{uloc_getLanguage, "en"}, {uloc_getScript, "Latn"}, {uloc_getCountry, "US"}};
    char* const shortResult = guard.Unmapped() - 8;
    for (const auto& [function, value] : components) {
        const auto length = static_cast<std::int32_t>(value.size());
        output.fill('Q');
        assert(function("en_Latn_US", output.data(), 16, readOnlyStatus) == length && *readOnlyStatus == 0);
        assert(std::string_view(output.data()) == value);
        output.fill('Q');
        assert(function("en_Latn_US", output.data(), length - 1, &status) == length && status == 15);
        assert(output[0] == 'Q');
        status = 0;
        assert(function("en_Latn_US", shortResult, length - 1, &status) == length && status == 15);
        status = 0;
        RequireRejected([&] { function(unmapped, output.data(), 16, &status); });
        RequireRejected([&] { function(straddling, output.data(), 16, &status); });
        RequireRejected([&] { function("en_Latn_US", guard.Unmapped(), 16, &status); });
        RequireRejected([&] { function("en_Latn_US", guard.ReadOnlyPage(), 16, &status); });
        RequireRejected([&] { function("en_Latn_US", output.data(), 16, unmappedStatus); });
        RequireRejected([&] { function("en_Latn_US", output.data(), length, readOnlyStatus); });
        RequireRejected([&] { function("en_Latn_US", output.data(), -1, readOnlyStatus); });
        assert(status == 0 && *readOnlyStatus == 0);
    }

    RequireRejected([&] { uloc_getKeywordValue(unmapped, "x", output.data(), 16, &status); });
    RequireRejected([&] { uloc_getKeywordValue(straddling, "x", output.data(), 16, &status); });
    RequireRejected([&] { uloc_getKeywordValue("de@x=y", unmapped, output.data(), 16, &status); });
    RequireRejected([&] { uloc_getKeywordValue("de@x=y", "x", guard.Unmapped(), 16, &status); });
    RequireRejected([&] { uloc_getKeywordValue("de@x=y", "x", guard.ReadOnlyPage(), 16, &status); });
    RequireRejected([&] { uloc_getKeywordValue("de@x=y", "x", output.data(), 16, unmappedStatus); });
    RequireRejected([&] { uloc_getKeywordValue("de@x=y", "x", output.data(), 1, readOnlyStatus); });
    assert(status == 0 && *readOnlyStatus == 0);

    output.fill('Q');
    assert(uloc_getBaseName("en_US", output.data(), 16, readOnlyStatus) == 5 && *readOnlyStatus == 0);
    assert(std::string_view(output.data()) == "en_US");
    output.fill('Q');
    assert(uloc_canonicalize("en_US", output.data(), 16, readOnlyStatus) == 5 && *readOnlyStatus == 0);
    assert(std::string_view(output.data()) == "en_US");
    RequireRejected([&] { uloc_getBaseName(unmapped, output.data(), 16, &status); });
    RequireRejected([&] { uloc_getBaseName("en_US", output.data(), 16, unmappedStatus); });
    RequireRejected([&] { uloc_getBaseName("en_US", output.data(), 1, readOnlyStatus); });
    RequireRejected([&] { uloc_canonicalize(unmapped, output.data(), 16, &status); });
    RequireRejected([&] { uloc_canonicalize("en_US", output.data(), 16, unmappedStatus); });
    RequireRejected([&] { uloc_canonicalize("en_US", output.data(), 1, readOnlyStatus); });
    assert(status == 0 && *readOnlyStatus == 0);

    RequireRejected([&] { uloc_getBaseName("en_US", guard.ReadOnlyPage(), 16, &status); });
    RequireRejected([&] { uloc_canonicalize("en@a=", guard.ReadOnlyPage(), 16, &status); });
    assert(status == 0 && *readOnlyStatus == 0);

    status = 15;
    assert(uloc_getBaseName(unmapped, guard.Unmapped(), 16, &status) == 0 && status == 15);
    assert(uloc_canonicalize(unmapped, guard.Unmapped(), 16, &status) == 0 && status == 15);
    status = 0;

    status = 15;
    assert(uloc_getParent(unmapped, guard.Unmapped(), 16, &status) == 0 && status == 15);
    assert(uloc_getKeywordValue(unmapped, unmapped, guard.Unmapped(), 16, &status) == 0 && status == 15);
    status = 0;
    assert(uloc_getKeywordValue("de@x=y", "x-y", guard.Unmapped(), 16, &status) == 0 && status == 1);
    status = 0;
    assert(uloc_getParent(unmapped, guard.Unmapped(), -1, &status) == 0 && status == 1);
}

}

int main() {
    CheckGuestPointers();
    Check(uloc_getLanguage, true, {
        {"en", "en"}, {"EN-us", "en"}, {"sr_Latn_RS@currency=EUR", "sr"},
        {"root", ""}, {"und", ""}, {"_US", ""}, {"i-klingon", "i-klingon"},
        {"x-private", "x-private"}, {"zh_Hans_CN", "zh"}, {"eng_USA", "en"},
        {"DEU", "de"}, {"zho_Hant_TWN", "zh"}, {"tlh", "tlh"}, {"xyz_US", "xyz"},
        {"x-foo", "x-foo"}, {"I_Enochian", "i-enochian"}, {"x-foo_US", "x-foo"}, {"X-", "x-"},
        {"i-klingon-Latn-DE", "i-klingon"}, {"x", "x"}, {"i.utf8", "i"},
        {"i-hakka_MT_XEMXIJA", "i-hakka"}, {"I-hakka_MX", "i-hakka"}, {"X-KLINGON_us_SANJOSE", "x-klingon"},
        {"ROOT", ""}, {"root@kw=foo", "root"}, {"root_US", "root"}, {"Root-Latn", "root"}, {"root.utf8", "root"},
        {"UND", ""}, {"und_US", ""}, {"Und-Latn", ""}, {"und@kw=foo", ""}, {"und.utf8", "und"}, {"undx", "undx"},
    });
    Check(uloc_getCountry, true, {
        {"en", ""}, {"en_US", "US"}, {"en-US", "US"}, {"zh_Hant_TW", "TW"},
        {"_US", "US"}, {"en_419", "419"}, {"en_001", "001"},
        {"en__POSIX", ""}, {"sr_Latn_RS@currency=EUR", "RS"}, {"eng_USA", "US"},
        {"de-deu", "DE"}, {"zho_Hant_TWN", "TW"}, {"sr_Latn_SRB", "RS"}, {"en_XYZ", "XYZ"},
        {"en_XEA", "XEA"}, {"en_a1", "A1"}, {"en_12", "12"}, {"en_1ab", "1AB"},
        {"en__US", ""}, {"en_Latn__US", ""}, {"x-foo_US", "US"}, {"i-klingon-Latn-DE", "DE"}, {"root_US", "US"}, {"und_US", "US"},
        {"I-hakka_MX", "MX"}, {"X-KLINGON_us_SANJOSE", "US"},
    });
    Check(uloc_getScript, true, {
        {"en_US", ""}, {"zh_Hant_TW", "Hant"}, {"eN_LatN_us", "Latn"},
        {"sr_Latn_RS@currency=EUR", "Latn"}, {"_US", ""}, {"i-klingon-Latn-DE", "Latn"},
    });
    Check(uloc_getBaseName, false, {
        {"en-US", "en_US"}, {"en_US_POSIX", "en_US_POSIX"},
        {"zh_Hant_TW", "zh_Hant_TW"}, {"en__POSIX", "en__POSIX"},
        {"fr_FR.utf8", "fr_FR.utf8"}, {"sr_Latn_RS@currency=EUR", "sr_Latn_RS"},
        {"i-klingon", "tlh"}, {"x-private", ""}, {"root", ""}, {"und", ""},
        {"eng_USA_POSIX", "en_US_POSIX"}, {"fra-can", "fr_CA"},
        {"en_a1_POSIX", "en_A1_POSIX"}, {"en__US", "en__US"},
        {"en-u-attr2-attr1", "en"}, {"de-DE-x-ab", "de_DE"}, {"sr-Latn-RS-a-bbb", "sr_Latn_RS"},
        {"en-u-ca-buddhist", "en"}, {"en-u-ca-gregory-nu-thai", "en"}, {"de-DE-u-co-phonebk", "de_DE"},
        {"en-US-u-va-posix", "en_US_POSIX"}, {"sr-Latn-RS-u-attr1-ca-islamic-civil", "sr_Latn_RS"},
        {"i-default", "en"}, {"i-hakka_MT_XEMXIJA", "i-hakka_MT_XEMXIJA"}, {"x-piglatin_ML.MBE", "x-piglatin_ML.MBE"},
        {"x-elmer", ""}, {"en-a-bbb-x-foo", "en"}, {"i-klingon@currency=EUR", "i-klingon"},
        {"x-private@currency=EUR", "x-private"}, {"x_foo", "x-foo"}, {"i-klingon.utf8", "i-klingon.utf8"},
        {"zh_YUE", "zh_YUE"}, {"art_LOJBAN", "art__LOJBAN"},
        {"root@kw=foo", "root"}, {"root_US", "root_US"}, {"root.utf8", "root.utf8"}, {"und.utf8", "und.utf8"},
        {"und_US", "_US"}, {"und@kw=foo", ""},
        {"en_", "en__"}, {"en_US_", "en_US_"}, {"fr_FR_foo_", "fr_FR_FOO_"}, {"en_US_FOO__BAR", "en_US_FOO__BAR"},
        {"_", "__"}, {"en_Latn_", "en_Latn__"}, {"en_US__POSIX", "en_US_POSIX"}, {"x-foo_", "x-foo__"},
        {"en_US_FOO___", "en_US_FOO___"}, {"en___POSIX", "en___POSIX"},
        {"no@ny", "no@ny"}, {"no-no.utf32@B", "no_NO.utf32@B"}, {"qz-qz@Euro", "qz_QZ@Euro"},
        {"en_GB@EURO", "en_GB@EURO"}, {"no-no-ny.utf8@B", "no_NO_NY.utf8@B"}, {"mr@", "mr@"},
        {"en@a;b", "en@a;b"}, {"en@a;b=c", "en"}, {"en@currency=EUR", "en"},
    });
    Check(uloc_canonicalize, false, {
        {"EN-us", "en_US"}, {"eN_LatN_us", "en_Latn_US"},
        {"fr_FR.utf8", "fr_FR"}, {"i-klingon", "tlh"},
        {"x-private", "@x=private"}, {"root", ""},
        {"de_DE@currency=EUR;collation=phonebook", "de_DE@collation=phonebook;currency=EUR"},
        {"fr@collation=phonebook", "fr@collation=phonebook"},
        {"deu_DEU@currency=EUR", "de_DE@currency=EUR"},
        {"en_Hant_IL_VALLEY_GIRL@ currency = EUR; calendar = Japanese ;", "en_Hant_IL_VALLEY_GIRL@calendar=Japanese;currency=EUR"},
        {"es_ES_PREEURO@CALendar=Japanese", "es_ES_PREEURO@calendar=Japanese"},
        {"es_ES_EURO@SHOUT=zipeedeedoodah", "es_ES_EURO@shout=zipeedeedoodah"},
        {"en@currency=USD;currency=EUR", "en@currency=USD"}, {"en@b=1;a=2;B=3", "en@a=2;b=1"},
        {"en@a1=x;a=y", "en@a=y;a1=x"}, {"en@c u r=U S", "en@cur=U S"}, {"en@a=1;", "en@a=1"},
        {"en@a=1;  ", "en@a=1"}, {"en@a;b=c", "en"}, {"en@a=b=c;d==", "en@a=b=c;d=="},
        {"en@abcdefghijklmnopqrstuvwx=1", "en@abcdefghijklmnopqrstuvwx=1"},
        {"no@ny", "no__NY"}, {"no-no.utf32@B", "no_NO_B"}, {"qz-qz@Euro", "qz_QZ_EURO"},
        {"root@kw=foo", "root@kw=foo"}, {"ROOT@kw=foo", "root@kw=foo"}, {"root_US", "root_US"}, {"root.utf8", "root"},
        {"und.utf8", "und"}, {"und_US", "_US"}, {"und@kw=foo", "@kw=foo"}, {"@calendar=gregorian", "@calendar=gregorian"},
        {"en_", "en__"}, {"en_US_", "en_US_"}, {"fr_FR_foo_", "fr_FR_FOO_"}, {"en_US_FOO__BAR", "en_US_FOO__BAR"},
        {"_", "__"}, {"en_Latn_", "en_Latn__"}, {"en_US__POSIX", "en_US_POSIX"}, {"en_.utf8", "en__"},
        {"en_US_@", "en_US_"}, {"en_US_@foo", "en_US_FOO"},
        {"en_GB@EURO", "en_GB_EURO"}, {"no-no-ny.utf8@B", "no_NO_NY_B"}, {"en@", "en__"},
        {"en_Latn@FOO", "en_Latn_FOO"}, {"en_Latn_US@FOO", "en_Latn_US_FOO"},
        {"art@lojban", "jbo"}, {"zh@yue", "zh__YUE"}, {"en@a;b", "en__A;B"},
        {"en@a-b,c", "en__A_B_C"}, {"en@foo.bar", "en__FOO"}, {"en@foo@bar", "en__FOO"}, {"@FOO", "__FOO"},
        {"en-12", "en_12"}, {"en__US", "en__US"},
        {"en-u-attr2-attr1", "en@attribute=attr1-attr2"}, {"de-DE-x-ab", "de_DE@x=ab"},
        {"en-u-ca-buddhist", "en@calendar=buddhist"}, {"en-u-ca-gregory-nu-thai", "en@calendar=gregorian;numbers=thai"},
        {"de-DE-u-co-phonebk", "de_DE@collation=phonebook"}, {"en-US-u-va-posix", "en_US_POSIX"},
        {"sr-Latn-RS-u-attr1-ca-islamic-civil", "sr_Latn_RS@attribute=attr1;calendar=islamic-civil"},
        {"i-default", "en@x=i-default"}, {"x-piglatin_ML.MBE", "x-piglatin_ML"},
        {"i-cherokee_US.utf7", "i-cherokee_US"}, {"x-filfli_MT_FILFLA.gb-18030", "x-filfli_MT_FILFLA"},
        {"X-KLINGON_us_SANJOSE", "x-klingon_US_SANJOSE"},
        {"sr-Latn-RS-a-bbb", "sr_Latn_RS@a=bbb"}, {"x-elmer", "@x=elmer"},
        {"en-a-bbb-x-foo", "en@a=bbb;x=foo"}, {"i-klingon@currency=EUR", "i-klingon@currency=EUR"},
        {"x_foo", "x-foo"},
        {"zh_YUE", "yue"}, {"zh-yue", "yue"}, {"ZH_gan", "gan"}, {"zh_MIN_NAN", "nan"}, {"zh_WUU", "wuu"},
        {"zh_GUOYU", "zh"}, {"zh__HAKKA", "hak"}, {"zh_XIANG", "hsn"}, {"art_LOJBAN", "jbo"},
        {"art-lojban", "jbo"}, {"hy_AREVELA", "hy"}, {"hy__AREVMDA", "hyw"}, {"zh_YUE.utf8", "yue"},
        {"zh_min_nan@collation=pinyin", "nan@collation=pinyin"}, {"zh_Hant_YUE", "zh_Hant_YUE"},
        {"zh_YUE_FOO", "zh_YUE_FOO"}, {"zh_MIN", "zh_MIN"}, {"yue", "yue"},
    });
    CheckLongLanguageTag();
    CheckKeywordFailures();
    const std::string defaultName(uloc_getDefault());
    const std::string defaultWithEncoding = defaultName + ".utf8";
    const std::string defaultWithKeyword = defaultName + "@currency=EUR";
    const std::string defaultWithKeywords = defaultName + "@collation=phonebook;currency=EUR";
    const std::string defaultWithVariant = defaultName + "@foo";
    const std::string defaultCanonicalVariant = defaultName + "__FOO";
    Check(uloc_getBaseName, false, {
        {"i-default_US", defaultName.c_str()},
        {"i-default-extra", "en"},
        {"i-default.utf8", defaultWithEncoding.c_str()},
        {"i-default@currency=EUR", defaultName.c_str()},
        {"i-default@foo", defaultWithVariant.c_str()},
        {"i-default-extra@currency=EUR", defaultName.c_str()},
        {"i-default_US.utf8@currency=EUR", defaultWithEncoding.c_str()},
    });
    Check(uloc_canonicalize, false, {
        {"i-default_US", defaultName.c_str()},
        {"i-default-extra", "en@x=i-default-extra"},
        {"i-default.utf8", defaultName.c_str()},
        {"i-default@currency=EUR", defaultWithKeyword.c_str()},
        {"i-default@foo", defaultCanonicalVariant.c_str()},
        {"i-default-extra@currency=EUR", defaultWithKeyword.c_str()},
        {"i-default@currency=EUR;collation=phonebook", defaultWithKeywords.c_str()},
    });
    std::array<char, 64> boundary{};
    std::int32_t boundaryStatus = 0;
    const auto boundaryLength = uloc_getBaseName(
        "i-defaults", boundary.data(), static_cast<std::int32_t>(boundary.size()), &boundaryStatus);
    assert(boundaryStatus == 0);
    assert(std::string_view(boundary.data(), static_cast<std::size_t>(boundaryLength)) !=
           std::string_view(defaultName));
    boundaryStatus = 0;
    const auto upperLength = uloc_canonicalize(
        "I-DEFAULT_US", boundary.data(), static_cast<std::int32_t>(boundary.size()), &boundaryStatus);
    assert(boundaryStatus == 0);
    assert(std::string_view(boundary.data(), static_cast<std::size_t>(upperLength)) !=
           std::string_view(defaultName));
    CheckKeyword("en_US@currency=USD", "currency", "USD");
    CheckKeyword("de_DE@currency=EUR;collation=phonebook", "collation", "phonebook");
    CheckKeyword("en@Currency=USD", "CURRENCY", "USD");
    CheckKeyword("en@currency=USD;currency=EUR", "currency", "USD");
    CheckKeyword("en@calendar=buddhist", "calendar", "buddhist");
    CheckKeyword("en_US", "currency", "");
    CheckKeyword("en@currency=USD;badstuff", "calendar", "", 1);
    CheckKeyword("en@currency=", "currency", "", 1);
    CheckKeyword("en@ currency = USD ", "currency", "USD");
    CheckKeyword("en@currency=USD; calendar = buddhist ", "calendar", "buddhist");
    CheckKeyword("en@currency=a+b/c_d-e", "currency", "a+b/c_d-e");
    CheckKeyword("en@cur.rency=USD;calendar=buddhist", "calendar", "", 1);
    CheckKeyword("en@badstuff;currency=USD", "currency", "", 1);
    CheckKeyword("en@currency=USD", "cur-rency", "", 1);
    CheckKeyword("en_US@currency=USD", "cur rency", "", 1);
    CheckKeyword("en@currency= ", "currency", "", 1);
    CheckKeyword("en@currency=USD;", "calendar", "", 1);
    CheckKeyword("en@", "currency", "", 1);
    CheckKeyword("en@currency=.US", "currency", "", 1);
    CheckKeyword("en@currency= .S", "currency", "", 1);
    CheckKeyword("en-x-foo", "x", "foo");
    CheckKeyword("EN-X-FOO", "X", "foo");
    CheckKeyword("de-DE-1901-x-ab", "x", "ab");
    CheckKeyword("en-a-bbb-x-foo-bar", "a", "bbb");
    CheckKeyword("en-a-bbb-x-foo-bar", "x", "foo-bar");
    CheckKeyword("und-x-priv", "x", "priv");
    CheckKeyword("en-u-attr2-attr1", "attribute", "attr1-attr2");
    CheckKeyword("en-x-foo", "calendar", "");
    CheckKeyword("C", "currency", "");
    CheckKeyword("en-x", "x", "");
    CheckKeyword("en_x_foo", "x", "");
    CheckKeyword("en-u-ca-buddhist", "cur-rency", "", 1);
    CheckKeyword("en-u-abcdefg1-abcdefg2-abcdefg3-abcdefg4-abcdefg5-abcdefg6-abcdefg7-abcdefg8-abcdefg9-abcdefga-abcdefgb-abcdefgc",
                 "attribute", "", 1);

    std::array<char, 16> output{};
    output.fill('Q');
    std::int32_t status = 0;
    for (const LocaleFunction function : std::array<LocaleFunction, 5>{
             uloc_getLanguage, uloc_getCountry, uloc_getScript, uloc_getBaseName, uloc_canonicalize}) {
        status = 0;
        std::array<char, 32> expected{};
        const std::int32_t expectedLength = function(uloc_getDefault(), expected.data(), 32, &status);
        assert(status <= 0);
        status = 0;
        output.fill('Q');
        assert(function(nullptr, output.data(), 16, &status) == expectedLength);
        assert(status <= 0 && std::string_view(output.data(), static_cast<std::size_t>(std::min(expectedLength, 16))) ==
                                  std::string_view(expected.data(), static_cast<std::size_t>(std::min(expectedLength, 16))));
        output.fill('Q');
        status = 15;
        assert(function(nullptr, output.data(), 16, &status) == 0);
        assert(status == 15 && output[0] == 'Q');
        status = -124;
        output.fill('Q');
        const std::int32_t length = function("en_Latn_US", output.data(), 16, &status);
        assert(length > 0 && length < 16 && output[static_cast<std::size_t>(length)] == '\0' && status == 0);
        status = -128;
        assert(function("en_Latn_US", output.data(), 16, &status) == length && status == -128);
        status = 0;
        assert(function("en_Latn_US", output.data(), length, &status) == length && status == -124);
        assert(function("en_Latn_US", output.data(), length, &status) == length && status == -124);
        output.fill('Q');
    }
    status = 0;
    assert(uloc_getKeywordValue("en-u-ca-buddhist", "calendar", output.data(), 16, &status) == 8);
    assert(status == 0 && std::string_view(output.data()) == "buddhist");
    output.fill('Q');
    assert(uloc_getKeywordValue("en-u-ca-gregory-nu-thai", "numbers", output.data(), 16, &status) == 4);
    assert(status == 0 && std::string_view(output.data()) == "thai");
    output.fill('Q');
    status = 15;
    assert(uloc_getKeywordValue("en-u-ca-buddhist", "calendar", output.data(), 16, &status) == 0);
    assert(status == 15 && output[0] == 'Q');
    status = 0;
    assert(uloc_getScript("sr_Latn", nullptr, 8, &status) == 0);
    assert(status == 1);
    status = 0;
    assert(uloc_getCountry("en_US", output.data(), -1, &status) == 0);
    assert(status == 1);
    status = 15;
    assert(uloc_getBaseName("en_US", output.data(), 16, &status) == 0);
    assert(status == 15 && output[0] == 'Q');

    Check(uloc_getParent, false, {
        {"en_US", "en"}, {"en_US_POSIX", "en_US"}, {"en-US", ""}, {"EN-us", ""},
        {"en", ""}, {"a", ""}, {"_US", ""}, {"und", ""}, {"und_US", ""}, {"und_", ""},
        {"und_Latn_US", "_Latn"}, {"sr_Latn_RS@currency=EUR", "sr_Latn"},
        {"en_US.utf8", "en"}, {"en@x_y", "en@x"},
    });
    status = 0;
    std::array<char, 32> defaultParent{};
    const std::int32_t defaultLength = uloc_getParent(uloc_getDefault(), defaultParent.data(), 32, &status);
    assert(status == 0);
    output.fill('Q');
    assert(uloc_getParent(nullptr, output.data(), 16, &status) == defaultLength);
    assert(status == 0 && std::string_view(output.data()) == std::string_view(defaultParent.data()));
    output.fill('Q');
    status = 15;
    assert(uloc_getParent(nullptr, output.data(), 16, &status) == 0);
    assert(status == 15 && output[0] == 'Q');
    status = 0;
    assert(uloc_getParent("en_US", output.data(), -1, &status) == 0);
    assert(status == 1);
    status = 0;
    assert(uloc_getParent("en_US", nullptr, 16, &status) == 0);
    assert(status == 1);
    status = 0;
    assert(uloc_getParent("en_US", nullptr, 0, &status) == 2);
    assert(status == 15);

    const auto checkIso3Language = [](const char* locale, const char* expected) {
        const std::string_view wanted(expected);
        const char* answer = uloc_getISO3Language(locale);
        assert(answer != nullptr && wanted == answer);
    };
    const auto checkIso3Country = [](const char* locale, const char* expected) {
        const std::string_view wanted(expected);
        const char* answer = uloc_getISO3Country(locale);
        assert(answer != nullptr && wanted == answer);
    };
    checkIso3Language("en", "eng");
    checkIso3Language("EN-us", "eng");
    checkIso3Language("eng_USA", "eng");
    checkIso3Language("deu_DEU", "deu");
    checkIso3Language("zho_Hant_TWN", "zho");
    checkIso3Language("ace", "ace");
    checkIso3Language("tlh", "tlh");
    checkIso3Language("xyz_US", "");
    checkIso3Language("ger_DEU", "");
    checkIso3Language("in", "ind");
    checkIso3Language("iw", "heb");
    checkIso3Language("ji", "yid");
    checkIso3Language("jw", "jaw");
    checkIso3Language("sh", "srp");
    checkIso3Language("ind", "ind");
    checkIso3Language("heb", "heb");
    checkIso3Language("yid", "yid");
    checkIso3Language("srp", "srp");
    checkIso3Language("root", "");
    checkIso3Language("und", "");
    checkIso3Language("i-klingon", "");
    checkIso3Language("en@x=y", "eng");
    checkIso3Country("en_US", "USA");
    checkIso3Country("eng_USA", "USA");
    checkIso3Country("de_DEU", "DEU");
    checkIso3Country("deu_DEU", "DEU");
    checkIso3Country("zh_Hant_TWN", "TWN");
    checkIso3Country("nl_AN", "ANT");
    checkIso3Country("fr_YMD", "YMD");
    checkIso3Country("fr_YD", "YMD");
    checkIso3Country("en_419", "");
    checkIso3Country("en_XYZ", "");
    checkIso3Country("en_XEA", "");
    checkIso3Country("en@x=y", "");
    checkIso3Country("root", "");
    for (const auto function : std::array{&uloc_getISO3Language, &uloc_getISO3Country})
        assert(std::string_view(function(nullptr)) == std::string_view(function(uloc_getDefault())));

    const char* const* languages = uloc_getISOLanguages();
    assert(languages[0] == std::string_view("aa") && languages[1] == std::string_view("ab"));
    assert(languages[597] == nullptr);
    assert(languages[598] == std::string_view("in") && languages[599] == std::string_view("iw"));
    assert(languages[600] == std::string_view("ji") && languages[601] == std::string_view("jw"));
    assert(languages[602] == std::string_view("sh") && languages[603] == nullptr);
    std::size_t languageCount = 0;
    while (languages[languageCount] != nullptr) ++languageCount;
    assert(languageCount == 597);
    const char* const* countries = uloc_getISOCountries();
    assert(countries[0] == std::string_view("AD") && countries[1] == std::string_view("AE"));
    assert(countries[249] == nullptr);
    assert(countries[250] == std::string_view("AN") && countries[259] == std::string_view("ZR"));
    assert(countries[260] == nullptr);
    std::size_t countryCount = 0;
    while (countries[countryCount] != nullptr) ++countryCount;
    assert(countryCount == 249);
    for (std::size_t index = 0; index < languageCount; ++index) {
        if (std::string_view(languages[index]) == "und") continue;
        const char* three = uloc_getISO3Language(languages[index]);
        assert(three != nullptr && std::strlen(three) == 3);
        assert(std::strcmp(uloc_getISO3Language(three), three) == 0);
    }
    for (std::size_t index = 0; index < countryCount; ++index) {
        const std::string locale = std::string("en_") + countries[index];
        const char* three = uloc_getISO3Country(locale.c_str());
        assert(three != nullptr && std::strlen(three) == 3);
    }
}
