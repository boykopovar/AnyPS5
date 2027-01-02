#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"
#include "tests/GuardedBuffer.hpp"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

void Check(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "MimeTypeRegistry test failed at line %d\n", line);
        std::abort();
    }
}

#define Require(condition) Check((condition), __LINE__)

using String = NKWebKit::WtfAbi::String;
using StringView = NKWebKit::WtfAbi::StringView;
template <typename T>
using Vector = NKWebKit::WtfAbi::Vector<T>;
template <typename T>
using FixedVector = NKWebKit::WtfAbi::FixedVector<T>;
using ASCIILiteral = NKWebKit::WtfAbi::ASCIILiteral;

String MakeString(const char* s) {
    if (!s) {
        return String{};
    }
    return _ZN3WTF6String8fromUTF8EPKh(reinterpret_cast<const unsigned char*>(s));
}

StringView MakeView(const char* s) {
    if (!s) {
        return StringView{nullptr, 0, true};
    }
    return StringView{s, static_cast<unsigned>(std::strlen(s)), true};
}

bool Equals(const String& s, const char* expected) {
    if (!s.impl) {
        return expected == nullptr;
    }
    if (!expected) {
        return false;
    }
    std::size_t len = std::strlen(expected);
    if (s.impl->length != len) {
        return false;
    }
    bool is8Bit = (s.impl->hashAndFlags & 4) != 0;
    if (is8Bit) {
        return std::memcmp(s.impl->data, expected, len) == 0;
    }
    const auto* p16 = static_cast<const char16_t*>(s.impl->data);
    for (std::size_t i = 0; i < len; ++i) {
        if (p16[i] != static_cast<char16_t>(expected[i])) {
            return false;
        }
    }
    return true;
}

bool Contains(const Vector<String>& vec, const char* str) {
    for (unsigned i = 0; i < vec.size; ++i) {
        if (Equals(vec[i], str)) {
            return true;
        }
    }
    return false;
}

using ListFunction = const void*(APS5_VABI*)(void* result);

constexpr std::uint32_t sdkVersionsWithSets[] = {0x03000000, 0x03200000, 0x04000000, 0x05000000, 0x05ffffff};
constexpr std::uint32_t sdkVersionsWithVectors[] = {0x06000000, 0x08600000, 0x09000000, 0x13400000, 0};

class MimeTypeVector {
public:
    explicit MimeTypeVector(ListFunction function) {
        const void* const returned = function(words);
        Require(returned == words);
        Require(words[1] == untouched);
    }

    ~MimeTypeVector() {
        std::destroy_at(&List());
    }

    MimeTypeVector(const MimeTypeVector&) = delete;
    MimeTypeVector& operator=(const MimeTypeVector&) = delete;

    const FixedVector<ASCIILiteral>& List() const { return *std::launder(reinterpret_cast<const FixedVector<ASCIILiteral>*>(words)); }

private:
    static constexpr std::uint64_t untouched = 0x5a5a5a5a5a5a5a5a;
    std::uint64_t words[2]{untouched, untouched};
};

unsigned CaseFoldedHash(std::string_view text) {
    const auto lower = [](char character) { return static_cast<unsigned>(character >= 'A' && character <= 'Z' ? character | 0x20 : character); };
    unsigned hash = 0x9e3779b9;
    std::size_t index = 0;
    for (; index + 1 < text.size(); index += 2) {
        hash += lower(text[index]);
        hash = (hash << 16) ^ ((lower(text[index + 1]) << 11) ^ hash);
        hash += hash >> 11;
    }
    if (index < text.size()) {
        hash += lower(text[index]);
        hash ^= hash << 11;
        hash += hash >> 17;
    }
    hash ^= hash << 3;
    hash += hash >> 5;
    hash ^= hash << 2;
    hash += hash >> 15;
    hash ^= hash << 10;
    hash &= 0xffffff;
    return hash ? hash : 0x800000;
}

unsigned SecondHash(unsigned key) {
    key = ~key + (key >> 23);
    key ^= key << 12;
    key ^= key >> 7;
    key ^= key << 2;
    key ^= key >> 20;
    return key;
}

struct MimeTypeSet {
    const String* table;

    explicit MimeTypeSet(ListFunction function) {
        const auto* const returned = static_cast<const MimeTypeSet*>(function(nullptr));
        Require(returned && returned == function(reinterpret_cast<void*>(std::uintptr_t{1})));
        table = returned->table;
        Require(table);
    }

    unsigned Metadata(int index) const { return reinterpret_cast<const unsigned*>(table)[index]; }

    bool Contains(std::string_view text) const {
        const unsigned mask = Metadata(-2);
        const unsigned hash = CaseFoldedHash(text);
        unsigned slot = hash & mask;
        while (table[slot].impl) {
            const auto* const impl = table[slot].impl;
            const std::string_view entry(static_cast<const char*>(impl->data), impl->length);
            if (entry.size() == text.size() && CaseFoldedHash(entry) == hash) return true;
            slot = (slot + (1 | SecondHash(hash))) & mask;
        }
        return false;
    }

    void Expect(unsigned tableSize, std::initializer_list<const char*> namesInTableOrder) const {
        Require(Metadata(-1) == tableSize);
        Require(Metadata(-2) == tableSize - 1);
        Require(Metadata(-3) == namesInTableOrder.size());
        Require(Metadata(-4) == 0);
        const auto* expected = namesInTableOrder.begin();
        for (unsigned slot = 0; slot < tableSize; ++slot) {
            const auto* const impl = table[slot].impl;
            if (!impl) continue;
            Require(impl->hashAndFlags & 4);
            Require(expected != namesInTableOrder.end());
            Require(std::string_view(static_cast<const char*>(impl->data), impl->length) == *expected++);
        }
        Require(expected == namesInTableOrder.end());
        for (const std::string_view name : namesInTableOrder) {
            std::string upper(name);
            for (char& character : upper)
                if (character >= 'a' && character <= 'z') character = static_cast<char>(character & ~0x20);
            Require(Contains(name));
            Require(Contains(upper));
        }
    }
};

void TestVectors(bool listsImageJpg) {
    const MimeTypeVector pdfResult(_ZN7WebCore16MIMETypeRegistry12pdfMIMETypesEv);
    const auto& pdfTypes = pdfResult.List();
    Require(pdfTypes.size() == 2);
    Require(std::strcmp(pdfTypes[0].characters, "application/pdf") == 0);
    Require(std::strcmp(pdfTypes[1].characters, "text/pdf") == 0);

    const MimeTypeVector imageResult(_ZN7WebCore16MIMETypeRegistry23supportedImageMIMETypesEv);
    const auto& imgTypes = imageResult.List();
    unsigned index = 0;
    for (const char* type : {"image/apng", "image/bmp", "image/gif", "image/jpeg", "image/jpg", "image/png", "image/vnd.microsoft.icon", "image/webp", "image/x-icon", "image/x-xbitmap"}) {
        if (!listsImageJpg && std::strcmp(type, "image/jpg") == 0) continue;
        Require(index < imgTypes.size());
        Require(std::strcmp(imgTypes[index++].characters, type) == 0);
    }
    Require(index == imgTypes.size());

    const MimeTypeVector textResult(_ZN7WebCore16MIMETypeRegistry24unsupportedTextMIMETypesEv);
    const auto& unsuppText = textResult.List();
    Require(unsuppText.size() == 13);
    Require(std::strcmp(unsuppText[0].characters, "text/calendar") == 0);
    Require(std::strcmp(unsuppText[4].characters, "text/rtf") == 0);
    Require(std::strcmp(unsuppText[12].characters, "text/x-vcf") == 0);
}

void TestSets(bool hasWebP) {
    const MimeTypeSet pdfTypes(_ZN7WebCore16MIMETypeRegistry12pdfMIMETypesEv);
    pdfTypes.Expect(8, {"application/pdf", "text/pdf"});
    Require(!pdfTypes.Contains("application/postscript"));

    const MimeTypeSet imageTypes(_ZN7WebCore16MIMETypeRegistry23supportedImageMIMETypesEv);
    if (hasWebP)
        imageTypes.Expect(16, {"image/webp", "image/x-icon", "image/gif", "image/x-xbitmap", "image/jpeg", "image/apng", "image/bmp", "image/png", "image/vnd.microsoft.icon"});
    else
        imageTypes.Expect(16, {"image/x-icon", "image/gif", "image/x-xbitmap", "image/jpeg", "image/apng", "image/bmp", "image/png", "image/vnd.microsoft.icon"});
    Require(imageTypes.Contains("image/webp") == hasWebP);
    Require(!imageTypes.Contains("image/svg+xml"));

    const MimeTypeSet textTypes(_ZN7WebCore16MIMETypeRegistry24unsupportedTextMIMETypesEv);
    textTypes.Expect(32, {"text/x-vcalendar", "text/x-calendar", "text/rtf", "text/qif", "text/vcard", "text/x-qif", "text/ldif", "text/x-vcard", "text/calendar", "text/x-csv", "text/vcalendar", "text/x-vcf", "text/directory"});
    Require(!textTypes.Contains("text/plain"));
}

void TestNonImageSet(std::uint32_t sdkVersion) {
    const bool quadratic = sdkVersion >= 0x09000000;
    auto& types = _ZN7WebCore16MIMETypeRegistry26supportedNonImageMIMETypesEv;
    auto& supports = _ZN7WebCore16MIMETypeRegistry27isSupportedNonImageMIMETypeERKN3WTF6StringE;
    auto& canShow = _ZN7WebCore16MIMETypeRegistry15canShowMIMETypeERKN3WTF6StringE;
    auto* const set = types();
    Require(set && set == types() && set->table);
    auto** const table = set->table;
    using NKWebKit::WtfAbi::CaseInsensitiveStringSet608;
    auto* legacy = sdkVersion && sdkVersion < 0x03000000 ? reinterpret_cast<CaseInsensitiveStringSet608*>(set) : nullptr;
    auto* const metadata = reinterpret_cast<unsigned*>(table);
    auto& count = legacy ? legacy->count : metadata[-3];
    auto& deleted = legacy ? legacy->deleted : metadata[-4];
    Require((legacy ? legacy->size : metadata[-1]) == 64 && (legacy ? legacy->mask : metadata[-2]) == 63);
    Require(count == 29 && deleted == 0);
    const auto findSlot = [&](std::string_view name) {
        const unsigned hash = CaseFoldedHash(name);
        unsigned slot = hash & 63;
        for (unsigned i = 0; i < 64; ++i) {
            const auto* key = table[slot];
            if (!key) return slot;
            Require((key->hashAndFlags & 4) != 0);
            if (std::string_view(static_cast<const char*>(key->data), key->length) == name) return slot;
            slot = (slot + (quadratic ? i + 1 : 1 | SecondHash(hash))) & 63;
        }
        Require(false);
        return 0u;
    };
    for (const char* name : {"text/html", "text/xml", "text/xsl", "text/plain", "text/", "application/xml",
                             "application/xhtml+xml", "application/vnd.wap.xhtml+xml", "application/rss+xml",
                             "application/atom+xml", "application/json", "image/svg+xml", "multipart/x-mixed-replace",
                             "application/ecmascript", "application/javascript", "application/x-ecmascript", "application/x-javascript",
                             "text/ecmascript", "text/javascript", "text/javascript1.0", "text/javascript1.1", "text/javascript1.2",
                             "text/javascript1.3", "text/javascript1.4", "text/javascript1.5", "text/jscript", "text/livescript",
                             "text/x-ecmascript", "text/x-javascript"}) {
        Require(table[findSlot(name)] && supports(MakeString(name)));
    }
    for (const char* name : {"application/pdf", "image/png", "application/x-ftp-directory", "text/calendar"})
        Require(!table[findSlot(name)] && !supports(MakeString(name)));

    if (legacy) {
        Require(findSlot("text/html") == 7 && findSlot("text/xml") == 56 && findSlot("text/javascript") == 52);
    } else {
        Require(findSlot("text/xml") == (quadratic ? 14u : 13u));
        if (!quadratic) Require(findSlot("text/html") == (sdkVersion && sdkVersion < 0x06000000 ? 56u : 41u));
    }
    const auto html = _ZN3WTF10StringImpl6createEPKDsj(u"TeXt/HTML", 9);
    Require(supports(html));
    auto& entry = table[findSlot("text/html")];
    auto* const original = entry;
    entry = reinterpret_cast<NKWebKit::WtfAbi::StringImpl*>(~std::uintptr_t{0});
    --count;
    ++deleted;
    Require(types() == set && types()->table == table && !supports(html));
    entry = original;
    ++count;
    --deleted;
    Require(supports(html));

    const String calendar = MakeString("text/calendar");
    const String upper = MakeString("TEXT/CALENDAR");
    Require(!canShow(upper));
    auto& freeSlot = table[findSlot("text/calendar")];
    freeSlot = calendar.impl;
    ++count;
    Require(supports(upper) && canShow(upper));
    freeSlot = nullptr;
    --count;
    Require(!supports(upper) && !canShow(upper));

    if (legacy) {
        const auto apng = MakeString("image/apng");
        const auto query = _ZN3WTF10StringImpl6createEPKDsj(u"ImAgE/ApNg", 10);
        auto& slot = table[findSlot("image/apng")];
        Require(!slot && !supports(query) && !canShow(query));
        slot = apng.impl;
        ++count;
        Require(supports(query) && canShow(query));
        Require(!_ZN7WebCore16MIMETypeRegistry24isSupportedImageMIMETypeERKN3WTF6StringE(query));
        Require(!_ZN7WebCore16MIMETypeRegistry34isSupportedImageVideoOrSVGMIMETypeERKN3WTF6StringE(query));
        slot = nullptr;
        --count;
        Require(!supports(query) && !canShow(query));
    }
}

void TestLegacyMimeTypes() {
    using NKWebKit::WtfAbi::CaseInsensitiveStringSet608;
    using NKWebKit::WtfAbi::StringImpl;
    auto& types = _ZN7WebCore16MIMETypeRegistry26supportedNonImageMIMETypesEv;
    auto& supports = _ZN7WebCore16MIMETypeRegistry27isSupportedNonImageMIMETypeERKN3WTF6StringE;
    auto& canShow = _ZN7WebCore16MIMETypeRegistry15canShowMIMETypeERKN3WTF6StringE;
    auto& set = *reinterpret_cast<CaseInsensitiveStringSet608*>(types());
    const auto original = set;
    const auto html = MakeString("text/html");
    const auto upper = MakeString("TEXT/HTML");
    auto** slots = static_cast<StringImpl**>(_ZN3WTF16fastZeroedMallocEm(128 * sizeof(StringImpl*)));
    set = {{slots}, 128, 127, 1, 1};
    const auto hash = CaseFoldedHash("text/html");
    const unsigned first = hash & 127;
    const unsigned next = (first + (1 | SecondHash(hash))) & 127;
    slots[first] = reinterpret_cast<StringImpl*>(~std::uintptr_t{0});
    slots[next] = html.impl;
    Require(types()->table == slots && supports(upper) && canShow(upper));
    set.mask = 63;
    Require(!supports(upper));
    Require(canShow(upper));
    set.mask = 127;
    slots[first] = nullptr;
    Require(!supports(upper));
    for (unsigned i = 0; i < 128; ++i) slots[i] = reinterpret_cast<StringImpl*>(~std::uintptr_t{0});
    set.count = 0;
    set.deleted = 128;
    Require(!supports(upper));
    set = original;
    _ZN3WTF8fastFreeEPv(slots);
    Require(supports(upper));
}

void TestNonImageGuestReads() {
    using NKWebKit::WtfAbi::StringImpl;
    auto* const set = _ZN7WebCore16MIMETypeRegistry26supportedNonImageMIMETypesEv();
    auto& supports = _ZN7WebCore16MIMETypeRegistry27isSupportedNonImageMIMETypeERKN3WTF6StringE;
    auto& canShow = _ZN7WebCore16MIMETypeRegistry15canShowMIMETypeERKN3WTF6StringE;
    const auto rejects = [](auto function, const String& query) {
        try {
            function(query);
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    GuardedBuffer page;
    const String html = MakeString("text/html");
    struct BorrowedString final : String {
        explicit BorrowedString(StringImpl* value) : String(value) {}
        ~BorrowedString() { impl = nullptr; }
        BorrowedString(const BorrowedString&) = delete;
        BorrowedString& operator=(const BorrowedString&) = delete;
    };
    const auto checkInput = [&](StringImpl* impl) {
        const BorrowedString query(impl);
        Require(rejects(supports, query) && rejects(canShow, query));
    };
    Require(!supports(String{}) && !canShow(String{}));
    Require(!supports(MakeString("")) && !canShow(MakeString("")));
    checkInput(page.At<StringImpl>(1) + 1);
    char* narrow = page.At<char>(8);
    std::memcpy(narrow, "text/htm", 8);
    StringImpl key{1, 9, narrow, 4};
    checkInput(&key);
    auto* wide = page.At<char16_t>(8);
    std::memcpy(wide, u"text/htm", 8 * sizeof(char16_t));
    key = {1, 9, wide, 0};
    checkInput(&key);

    auto** const original = set->table;
    struct RestoreTable {
        StringImpl**& current;
        StringImpl** saved;
        ~RestoreTable() { current = saved; }
    } restore{set->table, original};
    set->table = nullptr;
    Require(!supports(html));
    auto* const end = page.At<char>(1) + 1;
    set->table = reinterpret_cast<StringImpl**>(end + 16);
    Require(rejects(supports, html) && rejects(canShow, html));
    std::memcpy(end - 16, reinterpret_cast<const char*>(original) - 16, 16);
    set->table = reinterpret_cast<StringImpl**>(end);
    Require(rejects(supports, html) && rejects(canShow, html));

    struct Table {
        unsigned metadata[4];
        StringImpl* slots[8];
    } table{{0, 8, 7, 8}, {}};
    set->table = table.slots;
    for (auto& slot : table.slots) slot = reinterpret_cast<StringImpl*>(~std::uintptr_t{0});
    Require(!supports(html));
    auto& first = table.slots[CaseFoldedHash("text/html") & 7];
    first = page.At<StringImpl>(1) + 1;
    Require(rejects(supports, html) && rejects(canShow, html));
    first = &key;
    Require(rejects(supports, html) && rejects(canShow, html));
    first = html.impl;
    Require(supports(html));
    table.metadata[2] = 3;
    Require(!supports(html));

    table.metadata[2] = 7;
    const auto checkLong = [&](auto* data, unsigned length, unsigned flags) {
        std::string name(length, 'x');
        name.replace(0, 5, "text/");
        name.back() = 'z';
        for (unsigned i = 0; i < length; ++i) data[i] = name[i];
        StringImpl payload{1, length, data, flags};
        const BorrowedString query(&payload);
        const String owned = MakeString(name.c_str());
        auto& slot = table.slots[CaseFoldedHash(name) & 7];
        auto* const saved = slot;
        slot = &payload;
        Require(supports(query) && canShow(query));
        Require(supports(owned) && canShow(owned));
        data[length - 1] = 'y';
        Require(!supports(owned));
        payload.data = data + 1;
        checkInput(&payload);
        Require(rejects(supports, owned) && rejects(canShow, owned));
        slot = saved;
    };
    checkLong(page.At<char>(129), 129, 4);
    checkLong(page.At<char16_t>(65), 65, 0);
    set->table = original;
    Require(supports(html) && canShow(html));
}

void TestEarlyMimeLists() {
    struct Slot {
        unsigned index;
        std::string_view text;
    };
    const auto expect = [](ListFunction getter, unsigned capacity, std::initializer_list<Slot> expected) {
        ProgramSdkVersion::Set(0x03000000);
        const void* const later = getter(nullptr);
        ProgramSdkVersion::Set(0x01000000);
        const void* const early = getter(nullptr);
        Require(early && later && early != later);
        for (auto version : {0x01000000u, 0x02000000u, 0x02200000u, 0x02300000u, 0x02ffffffu}) {
            ProgramSdkVersion::Set(version);
            std::uint64_t untouched = 0xA5A5A5A5A5A5A5A5ull;
            Require(getter(&untouched) == early && untouched == 0xA5A5A5A5A5A5A5A5ull);
            const auto* set = static_cast<const NKWebKit::WtfAbi::CaseInsensitiveStringSet608*>(early);
            Require(set->keys.table && set->size == capacity && set->mask == capacity - 1);
            Require(set->count == expected.size() && set->deleted == 0);
            auto next = expected.begin();
            for (unsigned slot = 0; slot < capacity; ++slot) {
                const auto* key = set->keys.table[slot];
                if (!key) continue;
                Require(next != expected.end() && next->index == slot);
                Require((key->hashAndFlags & 4) && std::string_view(static_cast<const char*>(key->data), key->length) == next->text);
                ++next;
            }
            Require(next == expected.end());
        }
        ProgramSdkVersion::Set(0x03000000);
        Require(getter(nullptr) == later);
    };
    expect(_ZN7WebCore16MIMETypeRegistry12pdfMIMETypesEv, 8, {{0, "application/pdf"}, {5, "text/pdf"}});
    expect(_ZN7WebCore16MIMETypeRegistry23supportedImageMIMETypesEv, 16, {
        {2, "image/x-icon"}, {3, "image/gif"}, {4, "image/x-xbitmap"}, {7, "image/jpeg"},
        {11, "image/bmp"}, {12, "image/png"}, {14, "image/vnd.microsoft.icon"}
    });
    expect(_ZN7WebCore16MIMETypeRegistry24unsupportedTextMIMETypesEv, 32, {
        {0, "text/x-qif"}, {2, "text/x-calendar"}, {4, "text/rtf"}, {12, "text/qif"}, {13, "text/vcard"},
        {15, "text/vcalendar"}, {19, "text/x-vcf"}, {20, "text/ldif"}, {21, "text/x-vcard"}, {22, "text/calendar"},
        {27, "text/x-csv"}, {30, "text/x-vcalendar"}, {31, "text/directory"}
    });
    const auto apng = _ZN3WTF10StringImpl6createEPKDsj(u"ImAgE/ApNg", 10);
    const auto png = MakeString("image/png");
    const auto svg = MakeString("IMAGE/SVG+XML");
    const auto video = MakeString("video/mp4");
    auto& supportsImageVideoOrSVG = _ZN7WebCore16MIMETypeRegistry34isSupportedImageVideoOrSVGMIMETypeERKN3WTF6StringE;
    for (auto version : {0x01000000u, 0x02ffffffu, 0x03000000u, 0x06000000u, 0x09000000u, 0u}) {
        ProgramSdkVersion::Set(version);
        const bool expected = !version || version >= 0x03000000;
        Require(_ZN7WebCore16MIMETypeRegistry24isSupportedImageMIMETypeERKN3WTF6StringE(apng) == expected);
        Require(supportsImageVideoOrSVG(apng) == expected);
        Require(supportsImageVideoOrSVG(png));
        Require(supportsImageVideoOrSVG(svg));
        if (version && version < 0x03000000) Require(!supportsImageVideoOrSVG(video));
        Require(_ZN7WebCore16MIMETypeRegistry15canShowMIMETypeERKN3WTF6StringE(apng) == expected);
        Require(_ZN7WebCore16MIMETypeRegistry24isSupportedImageMIMETypeERKN3WTF6StringE(png));
    }
}

void TestLists() {
    TestEarlyMimeLists();
    for (const auto sdkVersion : {0x01000000u, 0x02300000u, 0x02ffffffu}) {
        ProgramSdkVersion::Set(sdkVersion);
        TestNonImageSet(sdkVersion);
        TestLegacyMimeTypes();
    }
    for (const auto sdkVersion : sdkVersionsWithSets) {
        ProgramSdkVersion::Set(sdkVersion);
        TestNonImageSet(sdkVersion);
        TestNonImageGuestReads();
        TestSets(sdkVersion >= 0x05000000);
    }
    for (const auto sdkVersion : sdkVersionsWithVectors) {
        ProgramSdkVersion::Set(sdkVersion);
        TestNonImageSet(sdkVersion);
        TestNonImageGuestReads();
        TestVectors(sdkVersion >= 0x09000000);
    }
}

void TestTypePredicates() {
    Require(_ZN7WebCore16MIMETypeRegistry13isXMLMIMETypeERKN3WTF6StringE(MakeString("text/xml")));
    Require(_ZN7WebCore16MIMETypeRegistry13isXMLMIMETypeERKN3WTF6StringE(MakeString("TEXT/XML")));
    Require(_ZN7WebCore16MIMETypeRegistry13isXMLMIMETypeERKN3WTF6StringE(MakeString("application/xml")));
    Require(_ZN7WebCore16MIMETypeRegistry13isXMLMIMETypeERKN3WTF6StringE(MakeString("image/svg+xml")));
    Require(_ZN7WebCore16MIMETypeRegistry13isXMLMIMETypeERKN3WTF6StringE(MakeString("application/xhtml+xml")));
    Require(!_ZN7WebCore16MIMETypeRegistry13isXMLMIMETypeERKN3WTF6StringE(MakeString("text/html")));
    Require(!_ZN7WebCore16MIMETypeRegistry13isXMLMIMETypeERKN3WTF6StringE(MakeString("image/png")));
    Require(!_ZN7WebCore16MIMETypeRegistry13isXMLMIMETypeERKN3WTF6StringE(MakeString("")));
    Require(!_ZN7WebCore16MIMETypeRegistry13isXMLMIMETypeERKN3WTF6StringE(MakeString(nullptr)));
    Require(!_ZN7WebCore16MIMETypeRegistry13isXMLMIMETypeERKN3WTF6StringE(MakeString("+xml")));
    Require(!_ZN7WebCore16MIMETypeRegistry13isXMLMIMETypeERKN3WTF6StringE(MakeString("a/+xml")));

    Require(!_ZN7WebCore16MIMETypeRegistry14isTextMIMETypeERKN3WTF6StringE(MakeString("text/html")));
    Require(!_ZN7WebCore16MIMETypeRegistry14isTextMIMETypeERKN3WTF6StringE(MakeString("text/xml")));
    Require(!_ZN7WebCore16MIMETypeRegistry14isTextMIMETypeERKN3WTF6StringE(MakeString("text/xsl")));
    Require(_ZN7WebCore16MIMETypeRegistry14isTextMIMETypeERKN3WTF6StringE(MakeString("text/plain")));
    Require(_ZN7WebCore16MIMETypeRegistry14isTextMIMETypeERKN3WTF6StringE(MakeString("text/css")));
    Require(_ZN7WebCore16MIMETypeRegistry14isTextMIMETypeERKN3WTF6StringE(MakeString("application/json")));
    Require(_ZN7WebCore16MIMETypeRegistry14isTextMIMETypeERKN3WTF6StringE(MakeString("text/json")));
    Require(_ZN7WebCore16MIMETypeRegistry14isTextMIMETypeERKN3WTF6StringE(MakeString("application/javascript")));
    Require(!_ZN7WebCore16MIMETypeRegistry14isTextMIMETypeERKN3WTF6StringE(MakeString("image/png")));
    Require(!_ZN7WebCore16MIMETypeRegistry14isTextMIMETypeERKN3WTF6StringE(MakeString("")));
    Require(!_ZN7WebCore16MIMETypeRegistry14isTextMIMETypeERKN3WTF6StringE(MakeString(nullptr)));
    Require(!_ZN7WebCore16MIMETypeRegistry14isTextMIMETypeERKN3WTF6StringE(MakeString("tex\xC5\xB4/plain")));
    Require(!_ZN7WebCore16MIMETypeRegistry23isSupportedJSONMIMETypeERKN3WTF6StringE(MakeString("a/b+\xC5\xAA\xC5\xB3\xC5\xAF\xC5\xAE")));

    Require(!_ZN7WebCore16MIMETypeRegistry19isXMLEntityMIMETypeEN3WTF10StringViewE(MakeView("text/xml")));
    Require(!_ZN7WebCore16MIMETypeRegistry19isXMLEntityMIMETypeEN3WTF10StringViewE(MakeView("application/xml")));
    Require(_ZN7WebCore16MIMETypeRegistry19isXMLEntityMIMETypeEN3WTF10StringViewE(MakeView("text/xml-external-parsed-entity")));
    Require(_ZN7WebCore16MIMETypeRegistry19isXMLEntityMIMETypeEN3WTF10StringViewE(MakeView("TEXT/XML-EXTERNAL-PARSED-ENTITY")));
    Require(_ZN7WebCore16MIMETypeRegistry19isXMLEntityMIMETypeEN3WTF10StringViewE(MakeView("application/xml-external-parsed-entity")));
    Require(!_ZN7WebCore16MIMETypeRegistry19isXMLEntityMIMETypeEN3WTF10StringViewE(MakeView("text/html")));
    Require(!_ZN7WebCore16MIMETypeRegistry19isXMLEntityMIMETypeEN3WTF10StringViewE(MakeView("")));
    Require(!_ZN7WebCore16MIMETypeRegistry19isXMLEntityMIMETypeEN3WTF10StringViewE(MakeView(nullptr)));

    Require(_ZN7WebCore16MIMETypeRegistry23isSupportedJSONMIMETypeERKN3WTF6StringE(MakeString("application/json")));
    Require(_ZN7WebCore16MIMETypeRegistry23isSupportedJSONMIMETypeERKN3WTF6StringE(MakeString("APPLICATION/JSON")));
    Require(!_ZN7WebCore16MIMETypeRegistry23isSupportedJSONMIMETypeERKN3WTF6StringE(MakeString("text/json")));
    Require(_ZN7WebCore16MIMETypeRegistry23isSupportedJSONMIMETypeERKN3WTF6StringE(MakeString("application/problem+json")));
    Require(!_ZN7WebCore16MIMETypeRegistry23isSupportedJSONMIMETypeERKN3WTF6StringE(MakeString("application/javascript")));
    Require(!_ZN7WebCore16MIMETypeRegistry23isSupportedJSONMIMETypeERKN3WTF6StringE(MakeString("image/png")));
    Require(!_ZN7WebCore16MIMETypeRegistry23isSupportedJSONMIMETypeERKN3WTF6StringE(MakeString("+json")));
    Require(!_ZN7WebCore16MIMETypeRegistry23isSupportedJSONMIMETypeERKN3WTF6StringE(MakeString("")));
    Require(!_ZN7WebCore16MIMETypeRegistry23isSupportedJSONMIMETypeERKN3WTF6StringE(MakeString(nullptr)));

    Require(_ZN7WebCore16MIMETypeRegistry29isSupportedJavaScriptMIMETypeERKN3WTF6StringE(MakeString("text/javascript")));
    Require(_ZN7WebCore16MIMETypeRegistry29isSupportedJavaScriptMIMETypeERKN3WTF6StringE(MakeString("TEXT/JAVASCRIPT")));
    Require(_ZN7WebCore16MIMETypeRegistry29isSupportedJavaScriptMIMETypeERKN3WTF6StringE(MakeString("application/javascript")));
    Require(_ZN7WebCore16MIMETypeRegistry29isSupportedJavaScriptMIMETypeERKN3WTF6StringE(MakeString("application/x-javascript")));
    Require(_ZN7WebCore16MIMETypeRegistry29isSupportedJavaScriptMIMETypeERKN3WTF6StringE(MakeString("text/livescript")));
    Require(!_ZN7WebCore16MIMETypeRegistry29isSupportedJavaScriptMIMETypeERKN3WTF6StringE(MakeString("application/json")));
    Require(!_ZN7WebCore16MIMETypeRegistry29isSupportedJavaScriptMIMETypeERKN3WTF6StringE(MakeString("")));
    Require(!_ZN7WebCore16MIMETypeRegistry29isSupportedJavaScriptMIMETypeERKN3WTF6StringE(MakeString(nullptr)));

    Require(_ZN7WebCore16MIMETypeRegistry24isSupportedImageMIMETypeERKN3WTF6StringE(MakeString("image/apng")));
    Require(_ZN7WebCore16MIMETypeRegistry24isSupportedImageMIMETypeERKN3WTF6StringE(MakeString("IMAGE/APNG")));
    Require(_ZN7WebCore16MIMETypeRegistry24isSupportedImageMIMETypeERKN3WTF6StringE(MakeString("image/png")));
    Require(_ZN7WebCore16MIMETypeRegistry24isSupportedImageMIMETypeERKN3WTF6StringE(MakeString("image/jpeg")));
    Require(_ZN7WebCore16MIMETypeRegistry24isSupportedImageMIMETypeERKN3WTF6StringE(MakeString("image/gif")));
    Require(_ZN7WebCore16MIMETypeRegistry24isSupportedImageMIMETypeERKN3WTF6StringE(MakeString("image/webp")));
    Require(_ZN7WebCore16MIMETypeRegistry24isSupportedImageMIMETypeERKN3WTF6StringE(MakeString("image/x-icon")));
    Require(_ZN7WebCore16MIMETypeRegistry24isSupportedImageMIMETypeERKN3WTF6StringE(MakeString("image/vnd.microsoft.icon")));
    Require(!_ZN7WebCore16MIMETypeRegistry24isSupportedImageMIMETypeERKN3WTF6StringE(MakeString("application/ico")));
    Require(!_ZN7WebCore16MIMETypeRegistry24isSupportedImageMIMETypeERKN3WTF6StringE(MakeString("text/ico")));
    Require(!_ZN7WebCore16MIMETypeRegistry24isSupportedImageMIMETypeERKN3WTF6StringE(MakeString("image/jpg")));
    Require(!_ZN7WebCore16MIMETypeRegistry24isSupportedImageMIMETypeERKN3WTF6StringE(MakeString("image/x-ms-bmp")));
    Require(!_ZN7WebCore16MIMETypeRegistry24isSupportedImageMIMETypeERKN3WTF6StringE(MakeString("text/html")));
    Require(!_ZN7WebCore16MIMETypeRegistry24isSupportedImageMIMETypeERKN3WTF6StringE(MakeString("video/mp4")));
    Require(!_ZN7WebCore16MIMETypeRegistry24isSupportedImageMIMETypeERKN3WTF6StringE(MakeString("")));
    Require(!_ZN7WebCore16MIMETypeRegistry24isSupportedImageMIMETypeERKN3WTF6StringE(MakeString(nullptr)));

    Require(_ZN7WebCore16MIMETypeRegistry25isPDFOrPostScriptMIMETypeERKN3WTF6StringE(MakeString("application/pdf")));
    Require(_ZN7WebCore16MIMETypeRegistry25isPDFOrPostScriptMIMETypeERKN3WTF6StringE(MakeString("APPLICATION/PDF")));
    Require(_ZN7WebCore16MIMETypeRegistry25isPDFOrPostScriptMIMETypeERKN3WTF6StringE(MakeString("text/pdf")));
    Require(_ZN7WebCore16MIMETypeRegistry25isPDFOrPostScriptMIMETypeERKN3WTF6StringE(MakeString("application/postscript")));
    Require(!_ZN7WebCore16MIMETypeRegistry25isPDFOrPostScriptMIMETypeERKN3WTF6StringE(MakeString("image/png")));
    Require(!_ZN7WebCore16MIMETypeRegistry25isPDFOrPostScriptMIMETypeERKN3WTF6StringE(MakeString("")));
    Require(!_ZN7WebCore16MIMETypeRegistry25isPDFOrPostScriptMIMETypeERKN3WTF6StringE(MakeString(nullptr)));

    Require(_ZN7WebCore16MIMETypeRegistry27isSupportedNonImageMIMETypeERKN3WTF6StringE(MakeString("text/html")));
    Require(_ZN7WebCore16MIMETypeRegistry27isSupportedNonImageMIMETypeERKN3WTF6StringE(MakeString("TEXT/HTML")));
    Require(_ZN7WebCore16MIMETypeRegistry27isSupportedNonImageMIMETypeERKN3WTF6StringE(MakeString("text/plain")));
    Require(_ZN7WebCore16MIMETypeRegistry27isSupportedNonImageMIMETypeERKN3WTF6StringE(MakeString("application/xhtml+xml")));
    Require(_ZN7WebCore16MIMETypeRegistry27isSupportedNonImageMIMETypeERKN3WTF6StringE(MakeString("image/svg+xml")));
    Require(_ZN7WebCore16MIMETypeRegistry27isSupportedNonImageMIMETypeERKN3WTF6StringE(MakeString("application/json")));
    Require(_ZN7WebCore16MIMETypeRegistry27isSupportedNonImageMIMETypeERKN3WTF6StringE(MakeString("application/javascript")));
    Require(!_ZN7WebCore16MIMETypeRegistry27isSupportedNonImageMIMETypeERKN3WTF6StringE(MakeString("application/x-ftp-directory")));
    Require(!_ZN7WebCore16MIMETypeRegistry27isSupportedNonImageMIMETypeERKN3WTF6StringE(MakeString("APPLICATION/X-FTP-DIRECTORY")));
    Require(_ZN7WebCore16MIMETypeRegistry27isSupportedNonImageMIMETypeERKN3WTF6StringE(MakeString("multipart/x-mixed-replace")));
    Require(!_ZN7WebCore16MIMETypeRegistry27isSupportedNonImageMIMETypeERKN3WTF6StringE(MakeString("application/pdf")));
    Require(!_ZN7WebCore16MIMETypeRegistry27isSupportedNonImageMIMETypeERKN3WTF6StringE(MakeString("image/png")));
    Require(!_ZN7WebCore16MIMETypeRegistry27isSupportedNonImageMIMETypeERKN3WTF6StringE(MakeString("")));
    Require(!_ZN7WebCore16MIMETypeRegistry27isSupportedNonImageMIMETypeERKN3WTF6StringE(MakeString(nullptr)));

    Require(_ZN7WebCore16MIMETypeRegistry28isSupportedTextTrackMIMETypeERKN3WTF6StringE(MakeString("text/vtt")));
    Require(_ZN7WebCore16MIMETypeRegistry28isSupportedTextTrackMIMETypeERKN3WTF6StringE(MakeString("TEXT/VTT")));
    Require(!_ZN7WebCore16MIMETypeRegistry28isSupportedTextTrackMIMETypeERKN3WTF6StringE(MakeString("text/html")));
    Require(!_ZN7WebCore16MIMETypeRegistry28isSupportedTextTrackMIMETypeERKN3WTF6StringE(MakeString("")));
    Require(!_ZN7WebCore16MIMETypeRegistry28isSupportedTextTrackMIMETypeERKN3WTF6StringE(MakeString(nullptr)));

    Require(_ZN7WebCore16MIMETypeRegistry34isSupportedImageVideoOrSVGMIMETypeERKN3WTF6StringE(MakeString("image/apng")));
    Require(_ZN7WebCore16MIMETypeRegistry34isSupportedImageVideoOrSVGMIMETypeERKN3WTF6StringE(MakeString("image/png")));
    Require(_ZN7WebCore16MIMETypeRegistry34isSupportedImageVideoOrSVGMIMETypeERKN3WTF6StringE(MakeString("image/svg+xml")));
    Require(_ZN7WebCore16MIMETypeRegistry34isSupportedImageVideoOrSVGMIMETypeERKN3WTF6StringE(MakeString("IMAGE/SVG+XML")));
    Require(_ZN7WebCore16MIMETypeRegistry34isSupportedImageVideoOrSVGMIMETypeERKN3WTF6StringE(MakeString("image/webp")));
    Require(!_ZN7WebCore16MIMETypeRegistry34isSupportedImageVideoOrSVGMIMETypeERKN3WTF6StringE(MakeString("text/plain")));
    Require(!_ZN7WebCore16MIMETypeRegistry34isSupportedImageVideoOrSVGMIMETypeERKN3WTF6StringE(MakeString("")));
    Require(!_ZN7WebCore16MIMETypeRegistry34isSupportedImageVideoOrSVGMIMETypeERKN3WTF6StringE(MakeString(nullptr)));
}

void TestExtensions() {
    Require(Equals(_ZN7WebCore16MIMETypeRegistry29preferredExtensionForMIMETypeERKN3WTF6StringE(MakeString("image/png")), "png"));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry29preferredExtensionForMIMETypeERKN3WTF6StringE(MakeString("IMAGE/PNG")), "png"));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry29preferredExtensionForMIMETypeERKN3WTF6StringE(MakeString("image/jpeg")), "jpeg"));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry29preferredExtensionForMIMETypeERKN3WTF6StringE(MakeString("image/webp")), "webp"));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry29preferredExtensionForMIMETypeERKN3WTF6StringE(MakeString("text/html")), "htm"));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry29preferredExtensionForMIMETypeERKN3WTF6StringE(MakeString("text/plain")), "text"));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry29preferredExtensionForMIMETypeERKN3WTF6StringE(MakeString("video/mp4")), "mp4"));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry29preferredExtensionForMIMETypeERKN3WTF6StringE(MakeString("audio/mp4")), ""));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry29preferredExtensionForMIMETypeERKN3WTF6StringE(MakeString("video/webm")), ""));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry29preferredExtensionForMIMETypeERKN3WTF6StringE(MakeString("application/pdf")), "pdf"));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry29preferredExtensionForMIMETypeERKN3WTF6StringE(MakeString("application/x-javascript")), "js"));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry29preferredExtensionForMIMETypeERKN3WTF6StringE(MakeString("unknown/type")), ""));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry29preferredExtensionForMIMETypeERKN3WTF6StringE(MakeString(nullptr)), ""));

    Require(Equals(_ZN7WebCore16MIMETypeRegistry30appendFileExtensionIfNecessaryERKN3WTF6StringES4_(
        MakeString("test"), MakeString("text/html")), "test.htm"));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry30appendFileExtensionIfNecessaryERKN3WTF6StringES4_(
        MakeString("test.html"), MakeString("text/html")), "test.html"));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry30appendFileExtensionIfNecessaryERKN3WTF6StringES4_(
        MakeString("test.png"), MakeString("text/html")), "test.png"));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry30appendFileExtensionIfNecessaryERKN3WTF6StringES4_(
        MakeString("test"), MakeString("application/octet-stream")), "test"));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry30appendFileExtensionIfNecessaryERKN3WTF6StringES4_(
        MakeString("test"), MakeString("unknown/type")), "test"));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry30appendFileExtensionIfNecessaryERKN3WTF6StringES4_(
        MakeString("test"), MakeString("image/png")), "test.png"));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry30appendFileExtensionIfNecessaryERKN3WTF6StringES4_(
        MakeString(""), MakeString("image/png")), ""));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry30appendFileExtensionIfNecessaryERKN3WTF6StringES4_(
        MakeString(nullptr), MakeString("image/png")), nullptr));

    const unsigned char latin[] = {'c', 'a', 'f', 0xE9};
    const unsigned char latinNamed[] = {'c', 'a', 'f', 0xE9, '.', 'p', 'n', 'g'};
    const String narrow = _ZN7WebCore16MIMETypeRegistry30appendFileExtensionIfNecessaryERKN3WTF6StringES4_(
        _ZN3WTF10StringImpl6createEPKhj(latin, sizeof(latin)), MakeString("image/png"));
    Require(narrow.impl && (narrow.impl->hashAndFlags & 4) != 0 && narrow.impl->length == sizeof(latinNamed));
    Require(std::memcmp(narrow.impl->data, latinNamed, sizeof(latinNamed)) == 0);

    const char16_t kana[] = {0x30B2, 0x30FC, 0x30E0};
    const char16_t kanaNamed[] = {0x30B2, 0x30FC, 0x30E0, u'.', u'h', u't', u'm'};
    const String wide = _ZN7WebCore16MIMETypeRegistry30appendFileExtensionIfNecessaryERKN3WTF6StringES4_(
        _ZN3WTF10StringImpl6createEPKDsj(kana, 3), MakeString("text/html"));
    Require(wide.impl && (wide.impl->hashAndFlags & 4) == 0 && wide.impl->length == 7);
    Require(std::memcmp(wide.impl->data, kanaNamed, sizeof(kanaNamed)) == 0);

    const char16_t plain[] = {u't', u'e', u's', u't'};
    const char16_t plainNamed[] = {u't', u'e', u's', u't', u'.', u'p', u'n', u'g'};
    const String plainWide = _ZN7WebCore16MIMETypeRegistry30appendFileExtensionIfNecessaryERKN3WTF6StringES4_(
        _ZN3WTF10StringImpl6createEPKDsj(plain, 4), MakeString("image/png"));
    Require(plainWide.impl && (plainWide.impl->hashAndFlags & 4) == 0 && plainWide.impl->length == 8);
    Require(std::memcmp(plainWide.impl->data, plainNamed, sizeof(plainNamed)) == 0);

    const char16_t dotted[] = {0x30B2, u'.', u'x'};
    const String kept = _ZN7WebCore16MIMETypeRegistry30appendFileExtensionIfNecessaryERKN3WTF6StringES4_(
        _ZN3WTF10StringImpl6createEPKDsj(dotted, 3), MakeString("image/png"));
    Require(kept.impl && kept.impl->length == 3 && std::memcmp(kept.impl->data, dotted, sizeof(dotted)) == 0);
}

void TestAllowedAndEncoding() {
    Vector<String> emptyMimes;
    Vector<String> emptyExts;

    auto allMimes = _ZN7WebCore16MIMETypeRegistry16allowedMIMETypesERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEES8_(emptyMimes, emptyExts);
    Require(allMimes.size == 0);
    Require(!_ZN7WebCore16MIMETypeRegistry32containsImageMIMETypeForEncodingERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEES8_(emptyMimes, emptyExts));
    Require(_ZN7WebCore16MIMETypeRegistry33preferredImageMIMETypeForEncodingERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEES8_(emptyMimes, emptyExts).impl == nullptr);

    Vector<String> sampleExts;
    sampleExts.append(MakeString("png"));
    sampleExts.append(MakeString(".html"));
    sampleExts.append(MakeString("unknown_ext"));
    auto convertedMimes = _ZN7WebCore16MIMETypeRegistry16allowedMIMETypesERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEES8_(emptyMimes, sampleExts);
    Require(convertedMimes.size == 2);
    Require(Contains(convertedMimes, "image/png"));
    Require(Contains(convertedMimes, "text/html"));
    Require(_ZN7WebCore16MIMETypeRegistry32containsImageMIMETypeForEncodingERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEES8_(emptyMimes, sampleExts));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry33preferredImageMIMETypeForEncodingERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEES8_(emptyMimes, sampleExts), "image/png"));

    Vector<String> sampleMimes;
    sampleMimes.append(MakeString("IMAGE/PNG"));
    sampleMimes.append(MakeString("image/jpeg"));
    auto combinedMimes = _ZN7WebCore16MIMETypeRegistry16allowedMIMETypesERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEES8_(sampleMimes, emptyExts);
    Require(combinedMimes.size == 2);
    Require(Contains(combinedMimes, "image/png"));
    Require(Contains(combinedMimes, "image/jpeg"));
    Require(_ZN7WebCore16MIMETypeRegistry32containsImageMIMETypeForEncodingERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEES8_(sampleMimes, emptyExts));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry33preferredImageMIMETypeForEncodingERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEES8_(sampleMimes, emptyExts), "image/png"));

    const auto units = [](const String& value) {
        std::u16string text;
        if (!value.impl) return text;
        for (unsigned i = 0; i < value.impl->length; ++i)
            text.push_back((value.impl->hashAndFlags & 4) ? static_cast<const unsigned char*>(value.impl->data)[i] : static_cast<const char16_t*>(value.impl->data)[i]);
        return text;
    };
    Vector<String> accentedMimes;
    accentedMimes.append(MakeString("A/\xC3\x89t\xC3\xA9"));
    accentedMimes.append(MakeString("a/\xC3\xA8"));
    accentedMimes.append(MakeString(nullptr));
    accentedMimes.append(MakeString("a/\xC3\x89T\xC3\xA9"));
    accentedMimes.append(MakeString("a/\xE2\x82\xAC"));
    accentedMimes.append(MakeString(""));
    accentedMimes.append(MakeString(nullptr));
    accentedMimes.append(MakeString("a/\xC3\xA9t\xC3\xA9"));
    auto accented = _ZN7WebCore16MIMETypeRegistry16allowedMIMETypesERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEES8_(accentedMimes, sampleExts);
    Require(accented.size == 8);
    Require(units(accented[0]) == u"a/\u00C9t\u00E9");
    Require(units(accented[1]) == u"a/\u00E8");
    Require(!accented[2].impl);
    Require(units(accented[3]) == u"a/\u20AC");
    Require(accented[4].impl && !accented[4].impl->length);
    Require(units(accented[5]) == u"a/\u00E9t\u00E9");
    Require(Equals(accented[6], "image/png"));
    Require(Equals(accented[7], "text/html"));

    Vector<String> nonPngMimes;
    nonPngMimes.append(MakeString("image/jpeg"));
    Require(!_ZN7WebCore16MIMETypeRegistry32containsImageMIMETypeForEncodingERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEES8_(nonPngMimes, emptyExts));
    Require(_ZN7WebCore16MIMETypeRegistry33preferredImageMIMETypeForEncodingERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEES8_(nonPngMimes, emptyExts).impl == nullptr);
}

void TestLegacySchemeRegistry() {
    Require(_ZN7WebCore20LegacySchemeRegistry15isBuiltinSchemeERKN3WTF6StringE(MakeString("http")));
    Require(_ZN7WebCore20LegacySchemeRegistry15isBuiltinSchemeERKN3WTF6StringE(MakeString("HTTP")));
    Require(_ZN7WebCore20LegacySchemeRegistry15isBuiltinSchemeERKN3WTF6StringE(MakeString("https")));
    Require(_ZN7WebCore20LegacySchemeRegistry15isBuiltinSchemeERKN3WTF6StringE(MakeString("ftp")));
    Require(_ZN7WebCore20LegacySchemeRegistry15isBuiltinSchemeERKN3WTF6StringE(MakeString("file")));
    Require(_ZN7WebCore20LegacySchemeRegistry15isBuiltinSchemeERKN3WTF6StringE(MakeString("data")));
    Require(_ZN7WebCore20LegacySchemeRegistry15isBuiltinSchemeERKN3WTF6StringE(MakeString("about")));
    Require(_ZN7WebCore20LegacySchemeRegistry15isBuiltinSchemeERKN3WTF6StringE(MakeString("blob")));
    Require(_ZN7WebCore20LegacySchemeRegistry15isBuiltinSchemeERKN3WTF6StringE(MakeString("ws")));
    Require(_ZN7WebCore20LegacySchemeRegistry15isBuiltinSchemeERKN3WTF6StringE(MakeString("wss")));
    Require(_ZN7WebCore20LegacySchemeRegistry15isBuiltinSchemeERKN3WTF6StringE(MakeString("javascript")));
    Require(_ZN7WebCore20LegacySchemeRegistry15isBuiltinSchemeERKN3WTF6StringE(MakeString("webkit-fake-url")));
    Require(!_ZN7WebCore20LegacySchemeRegistry15isBuiltinSchemeERKN3WTF6StringE(MakeString("unknown-scheme")));
    Require(!_ZN7WebCore20LegacySchemeRegistry15isBuiltinSchemeERKN3WTF6StringE(MakeString("")));
    Require(!_ZN7WebCore20LegacySchemeRegistry15isBuiltinSchemeERKN3WTF6StringE(MakeString(nullptr)));

    _ZN7WebCore20LegacySchemeRegistry24registerURLSchemeAsLocalERKN3WTF6StringE(MakeString("custom-local"));
    _ZN7WebCore20LegacySchemeRegistry24registerURLSchemeAsLocalERKN3WTF6StringE(MakeString(nullptr));

    _ZN7WebCore20LegacySchemeRegistry25registerURLSchemeAsSecureERKN3WTF6StringE(MakeString("custom-secure"));
    _ZN7WebCore20LegacySchemeRegistry25registerURLSchemeAsSecureERKN3WTF6StringE(MakeString(nullptr));

    _ZN7WebCore20LegacySchemeRegistry27registerURLSchemeAsNoAccessERKN3WTF6StringE(MakeString("custom-noaccess"));
    _ZN7WebCore20LegacySchemeRegistry27registerURLSchemeAsNoAccessERKN3WTF6StringE(MakeString(nullptr));

    _ZN7WebCore20LegacySchemeRegistry32registerURLSchemeAsEmptyDocumentERKN3WTF6StringE(MakeString("custom-emptydoc"));
    _ZN7WebCore20LegacySchemeRegistry32registerURLSchemeAsEmptyDocumentERKN3WTF6StringE(MakeString(nullptr));

    _ZN7WebCore20LegacySchemeRegistry34registerURLSchemeAsDisplayIsolatedERKN3WTF6StringE(MakeString("custom-isolated"));
    _ZN7WebCore20LegacySchemeRegistry34registerURLSchemeAsDisplayIsolatedERKN3WTF6StringE(MakeString(nullptr));

    _ZN7WebCore20LegacySchemeRegistry35registerURLSchemeAsCachePartitionedERKN3WTF6StringE(MakeString("custom-cachepart"));
    _ZN7WebCore20LegacySchemeRegistry35registerURLSchemeAsCachePartitionedERKN3WTF6StringE(MakeString(nullptr));

    _ZN7WebCore20LegacySchemeRegistry36registerAsCanDisplayOnlyIfCanRequestERKN3WTF6StringE(MakeString("custom-candisplay"));
    _ZN7WebCore20LegacySchemeRegistry36registerAsCanDisplayOnlyIfCanRequestERKN3WTF6StringE(MakeString(nullptr));

    _ZN7WebCore20LegacySchemeRegistry36registerURLSchemeAsAlwaysRevalidatedERKN3WTF6StringE(MakeString("custom-reval"));
    _ZN7WebCore20LegacySchemeRegistry36registerURLSchemeAsAlwaysRevalidatedERKN3WTF6StringE(MakeString(nullptr));

    _ZN7WebCore20LegacySchemeRegistry40setDomainRelaxationForbiddenForURLSchemeEbRKN3WTF6StringE(true, MakeString("custom-domain"));
    _ZN7WebCore20LegacySchemeRegistry40setDomainRelaxationForbiddenForURLSchemeEbRKN3WTF6StringE(false, MakeString("custom-domain"));
    _ZN7WebCore20LegacySchemeRegistry40setDomainRelaxationForbiddenForURLSchemeEbRKN3WTF6StringE(true, MakeString(nullptr));

    _ZN7WebCore20LegacySchemeRegistry49registerURLSchemeAsBypassingContentSecurityPolicyERKN3WTF6StringE(MakeString("custom-csp"));
    _ZN7WebCore20LegacySchemeRegistry49registerURLSchemeAsBypassingContentSecurityPolicyERKN3WTF6StringE(MakeString(nullptr));
    _ZN7WebCore20LegacySchemeRegistry57removeURLSchemeRegisteredAsBypassingContentSecurityPolicyERKN3WTF6StringE(MakeString("custom-csp"));
    _ZN7WebCore20LegacySchemeRegistry57removeURLSchemeRegisteredAsBypassingContentSecurityPolicyERKN3WTF6StringE(MakeString(nullptr));

    _ZN7WebCore20LegacySchemeRegistry58registerURLSchemeAsAllowingDatabaseAccessInPrivateBrowsingERKN3WTF6StringE(MakeString("custom-privatedb"));
    _ZN7WebCore20LegacySchemeRegistry58registerURLSchemeAsAllowingDatabaseAccessInPrivateBrowsingERKN3WTF6StringE(MakeString(nullptr));

    Require(_ZN7WebCore20LegacySchemeRegistry33shouldTreatURLSchemeAsCORSEnabledERKN3WTF6StringE(MakeString("http")));
    Require(_ZN7WebCore20LegacySchemeRegistry33shouldTreatURLSchemeAsCORSEnabledERKN3WTF6StringE(MakeString("HTTP")));
    Require(_ZN7WebCore20LegacySchemeRegistry33shouldTreatURLSchemeAsCORSEnabledERKN3WTF6StringE(MakeString("https")));
    Require(!_ZN7WebCore20LegacySchemeRegistry33shouldTreatURLSchemeAsCORSEnabledERKN3WTF6StringE(MakeString("data")));
    Require(!_ZN7WebCore20LegacySchemeRegistry33shouldTreatURLSchemeAsCORSEnabledERKN3WTF6StringE(MakeString("custom-cors")));
    Require(!_ZN7WebCore20LegacySchemeRegistry33shouldTreatURLSchemeAsCORSEnabledERKN3WTF6StringE(MakeString("")));
    Require(!_ZN7WebCore20LegacySchemeRegistry33shouldTreatURLSchemeAsCORSEnabledERKN3WTF6StringE(MakeString(nullptr)));

    _ZN7WebCore20LegacySchemeRegistry30registerURLSchemeAsCORSEnabledERKN3WTF6StringE(MakeString("custom-cors"));
    _ZN7WebCore20LegacySchemeRegistry30registerURLSchemeAsCORSEnabledERKN3WTF6StringE(MakeString(nullptr));
    Require(_ZN7WebCore20LegacySchemeRegistry33shouldTreatURLSchemeAsCORSEnabledERKN3WTF6StringE(MakeString("custom-cors")));
    Require(_ZN7WebCore20LegacySchemeRegistry33shouldTreatURLSchemeAsCORSEnabledERKN3WTF6StringE(MakeString("CUSTOM-CORS")));

    auto corsSchemes = _ZN7WebCore20LegacySchemeRegistry36allURLSchemesRegisteredAsCORSEnabledEv();
    Require(corsSchemes.size >= 3);
    Require(Contains(corsSchemes, "http"));
    Require(Contains(corsSchemes, "https"));
    Require(!Contains(corsSchemes, "data"));
    Require(Contains(corsSchemes, "custom-cors"));
}

void TestLegacyLookups() {
    String png = _ZN7WebCore16MIMETypeRegistry20mimeTypeForExtensionERKN3WTF6StringE(MakeString("PNG"));
    Require(Equals(png, "image/png"));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry20mimeTypeForExtensionERKN3WTF6StringE(MakeString("txt")), "text/plain"));
    String unknown = _ZN7WebCore16MIMETypeRegistry20mimeTypeForExtensionERKN3WTF6StringE(MakeString("unknownext"));
    Require(unknown.impl && unknown.impl->length == 0);
    String fromNull = _ZN7WebCore16MIMETypeRegistry20mimeTypeForExtensionERKN3WTF6StringE(MakeString(nullptr));
    Require(fromNull.impl && fromNull.impl->length == 0);

    Require(Equals(_ZN7WebCore16MIMETypeRegistry15mimeTypeForPathERKN3WTF6StringE(MakeString("a/b.Jpg")), "image/jpeg"));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry15mimeTypeForPathERKN3WTF6StringE(MakeString("archive.tar.HTML")), "text/html"));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry15mimeTypeForPathERKN3WTF6StringE(MakeString("noext")), "application/octet-stream"));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry15mimeTypeForPathERKN3WTF6StringE(MakeString("x.unknown")), "application/octet-stream"));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry15mimeTypeForPathERKN3WTF6StringE(MakeString("x.png.")), "application/octet-stream"));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry15mimeTypeForPathERKN3WTF6StringE(MakeString("")), "application/octet-stream"));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry15mimeTypeForPathERKN3WTF6StringE(MakeString(nullptr)), "application/octet-stream"));

    Require(Equals(_ZN7WebCore16MIMETypeRegistry25mediaMIMETypeForExtensionERKN3WTF6StringE(MakeString("ogg")), "audio/ogg"));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry25mediaMIMETypeForExtensionERKN3WTF6StringE(MakeString("MPA")), "audio/mpeg"));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry25mediaMIMETypeForExtensionERKN3WTF6StringE(MakeString("webm")), "video/webm"));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry25mediaMIMETypeForExtensionERKN3WTF6StringE(MakeString("m4a")), "audio/x-m4a"));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry25mediaMIMETypeForExtensionERKN3WTF6StringE(MakeString("m3u8")), "application/vnd.apple.mpegurl"));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry25mediaMIMETypeForExtensionERKN3WTF6StringE(MakeString("wav")), "audio/x-wav"));
    Require(Equals(_ZN7WebCore16MIMETypeRegistry25mediaMIMETypeForExtensionERKN3WTF6StringE(MakeString("png")), "image/png"));
    String mediaUnknown = _ZN7WebCore16MIMETypeRegistry25mediaMIMETypeForExtensionERKN3WTF6StringE(MakeString("unknownext"));
    Require(mediaUnknown.impl && mediaUnknown.impl->length == 0);

    Require(_ZN7WebCore16MIMETypeRegistry20isJavaAppletMIMETypeERKN3WTF6StringE(MakeString("application/x-java-applet;version=1.5")));
    Require(_ZN7WebCore16MIMETypeRegistry20isJavaAppletMIMETypeERKN3WTF6StringE(MakeString("APPLICATION/X-JAVA-VM")));
    Require(_ZN7WebCore16MIMETypeRegistry20isJavaAppletMIMETypeERKN3WTF6StringE(MakeString("application/x-java-bean")));
    Require(!_ZN7WebCore16MIMETypeRegistry20isJavaAppletMIMETypeERKN3WTF6StringE(MakeString("application/java")));
    Require(!_ZN7WebCore16MIMETypeRegistry20isJavaAppletMIMETypeERKN3WTF6StringE(MakeString("application/x-java")));
    Require(!_ZN7WebCore16MIMETypeRegistry20isJavaAppletMIMETypeERKN3WTF6StringE(MakeString("")));
    Require(!_ZN7WebCore16MIMETypeRegistry20isJavaAppletMIMETypeERKN3WTF6StringE(MakeString(nullptr)));

    Require(_ZN7WebCore16MIMETypeRegistry23isSystemPreviewMIMETypeERKN3WTF6StringE(MakeString("model/usd")));
    Require(_ZN7WebCore16MIMETypeRegistry23isSystemPreviewMIMETypeERKN3WTF6StringE(MakeString("model/vnd.pixar.usd")));
    Require(_ZN7WebCore16MIMETypeRegistry23isSystemPreviewMIMETypeERKN3WTF6StringE(MakeString("model/vnd.reality")));
    Require(_ZN7WebCore16MIMETypeRegistry23isSystemPreviewMIMETypeERKN3WTF6StringE(MakeString("Model/VND.usdz+zip")));
    Require(!_ZN7WebCore16MIMETypeRegistry23isSystemPreviewMIMETypeERKN3WTF6StringE(MakeString("model/gltf")));
    Require(!_ZN7WebCore16MIMETypeRegistry23isSystemPreviewMIMETypeERKN3WTF6StringE(MakeString("model/usdz")));
    Require(!_ZN7WebCore16MIMETypeRegistry23isSystemPreviewMIMETypeERKN3WTF6StringE(MakeString("model/us")));
    Require(!_ZN7WebCore16MIMETypeRegistry23isSystemPreviewMIMETypeERKN3WTF6StringE(MakeString("")));
    Require(!_ZN7WebCore16MIMETypeRegistry23isSystemPreviewMIMETypeERKN3WTF6StringE(MakeString(nullptr)));
}

void RequireThrowsNotImplemented(const std::function<void()>& fn) {
    bool threw = false;
    try {
        fn();
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Require(threw);
}

void TestLettersComparison() {
    auto& textTrack = _ZN7WebCore16MIMETypeRegistry28isSupportedTextTrackMIMETypeERKN3WTF6StringE;
    Require(textTrack(MakeString("text\x0Fvtt")));
    Require(textTrack(MakeString("TEXT\x0FVTT")));
    Require(!textTrack(MakeString("text\x1Fvtt")));
    Require(!textTrack(MakeString("text\x2Evtt")));
    Require(!textTrack(MakeString("tex\x14\x0Fvtt")));
    auto& text = _ZN7WebCore16MIMETypeRegistry14isTextMIMETypeERKN3WTF6StringE;
    Require(text(MakeString("text\x0Fplain")));
    Require(text(MakeString("text\x0Fjavascript")));
    Require(text(MakeString("application\x0Fjson")));
    Require(text(MakeString("text\x0Fjson")));
    Require(!text(MakeString("text\x0Fhtml")));
    Require(!text(MakeString("text\x0Fxml")));
    Require(!text(MakeString("text\x0Fxsl")));
    Require(_ZN7WebCore16MIMETypeRegistry29isSupportedJavaScriptMIMETypeERKN3WTF6StringE(MakeString("text\x0Fjavascript")));
    Require(_ZN7WebCore16MIMETypeRegistry29isSupportedJavaScriptMIMETypeERKN3WTF6StringE(MakeString("application/x\x0D" "ecmascript")));
    Require(_ZN7WebCore16MIMETypeRegistry23isSupportedJSONMIMETypeERKN3WTF6StringE(MakeString("application\x0Fjson")));
    auto& xml = _ZN7WebCore16MIMETypeRegistry13isXMLMIMETypeERKN3WTF6StringE;
    Require(xml(MakeString("text\x0Fxml")));
    Require(xml(MakeString("application\x0Fxml")));
    auto& entity = _ZN7WebCore16MIMETypeRegistry19isXMLEntityMIMETypeEN3WTF10StringViewE;
    Require(entity(MakeView("text\x0Fxml-external-parsed-entity")));
    Require(entity(MakeView("application/xml\x0D" "external\x0Dparsed\x0D" "entity")));
    Require(!entity(MakeView("text/xml\x1D" "external-parsed-entity")));
    auto& pdf = _ZN7WebCore16MIMETypeRegistry25isPDFOrPostScriptMIMETypeERKN3WTF6StringE;
    Require(pdf(MakeString("application\x0Fpdf")));
    Require(pdf(MakeString("text\x0Fpdf")));
    Require(pdf(MakeString("application\x0Fpostscript")));
    auto& svg = _ZN7WebCore16MIMETypeRegistry34isSupportedImageVideoOrSVGMIMETypeERKN3WTF6StringE;
    Require(svg(MakeString("image\x0Fsvg+xml")));
    Require(svg(MakeString("image/svg\x0Bxml")));
    Require(!svg(MakeString("image\x0Fpng")));
    auto& preview = _ZN7WebCore16MIMETypeRegistry23isSystemPreviewMIMETypeERKN3WTF6StringE;
    Require(preview(MakeString("model\x0Fusd")));
    Require(preview(MakeString("model/vnd\x0Ereality")));
    Require(preview(MakeString("model/vnd\x0Epixar\x0Eusd")));
    Require(preview(MakeString("model/vnd.usdz\x0Bzip")));
    Require(!preview(MakeString("model/vnd\x1Ereality")));
    auto& canShow = _ZN7WebCore16MIMETypeRegistry15canShowMIMETypeERKN3WTF6StringE;
    Require(canShow(MakeString("text\x0Fplain")));
    Require(canShow(MakeString("text\x0Funknown")));
    Require(!canShow(MakeString("text\x0F" "calendar")));
    Require(!canShow(MakeString("text/x\x0D" "vcard")));
    Require(canShow(MakeString("application\x0Fjavascript")));
    auto& nonImage = _ZN7WebCore16MIMETypeRegistry27isSupportedNonImageMIMETypeERKN3WTF6StringE;
    Require(nonImage(MakeString("TEXT/JavaScript")));
    Require(!nonImage(MakeString("text\x0Fjavascript")));
    Require(!nonImage(MakeString("text\x0Fhtml")));
}

void TestCanShowMIMEType() {
    auto& canShow = _ZN7WebCore16MIMETypeRegistry15canShowMIMETypeERKN3WTF6StringE;
    Require(canShow(MakeString("image/png")));
    Require(canShow(MakeString("IMAGE/PNG")));
    Require(!canShow(MakeString("image/jpg")));
    Require(canShow(MakeString("image/svg+xml")));
    Require(canShow(MakeString("text/html")));
    Require(canShow(MakeString("TEXT/PLAIN")));
    Require(canShow(MakeString("application/xhtml+xml")));
    Require(canShow(MakeString("application/javascript")));
    Require(canShow(MakeString("application/ecmascript")));
    Require(canShow(MakeString("text/javascript")));
    Require(canShow(MakeString("application/json")));
    Require(canShow(MakeString("application/vnd.api+json")));
    Require(canShow(MakeString("text/anything-else")));
    Require(canShow(MakeString("text/")));
    Require(!canShow(MakeString("text/rtf")));
    Require(!canShow(MakeString("TEXT/RTF")));
    Require(!canShow(MakeString("text/vcard")));
    Require(!canShow(MakeString("text/calendar")));
    Require(!canShow(MakeString("")));
    Require(!canShow(MakeString(nullptr)));
    RequireThrowsNotImplemented([&] { (void)canShow(MakeString("video/mp4")); });
    RequireThrowsNotImplemented([&] { (void)canShow(MakeString("application/octet-stream")); });
    RequireThrowsNotImplemented([&] { (void)canShow(MakeString("application/x-ftp-directory")); });
    RequireThrowsNotImplemented([&] { (void)canShow(MakeString("application/x-mpegurl")); });
}

void TestExtensionsForMIMEType() {
    auto& extensionsForMIMEType = _ZN7WebCore16MIMETypeRegistry21extensionsForMIMETypeERKN3WTF6StringE;
    auto fromType = extensionsForMIMEType(MakeString("image/png"));
    Require(fromType.size == 0);
    Require(fromType.buffer == nullptr);
    auto fromNull = extensionsForMIMEType(MakeString(nullptr));
    Require(fromNull.size == 0);
    auto fromEmpty = extensionsForMIMEType(MakeString(""));
    Require(fromEmpty.size == 0);
}

void TestAllowedFileExtensions() {
    auto& allowedFileExtensions = _ZN7WebCore16MIMETypeRegistry21allowedFileExtensionsERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEES8_;
    Vector<String> noMimes;
    Vector<String> noExts;
    auto empty = allowedFileExtensions(noMimes, noExts);
    Require(empty.size == 0);

    Vector<String> pngMimes;
    pngMimes.append(MakeString("image/png"));
    auto fromMimes = allowedFileExtensions(pngMimes, noExts);
    Require(fromMimes.size == 0);

    Vector<String> nullMimes;
    nullMimes.append(MakeString(nullptr));
    auto fromNullMime = allowedFileExtensions(nullMimes, noExts);
    Require(fromNullMime.size == 0);

    Vector<String> exts;
    exts.append(MakeString("png"));
    exts.append(MakeString(".html"));
    exts.append(MakeString("unknown"));
    exts.append(MakeString("PNG"));
    exts.append(MakeString("png"));
    exts.append(MakeString(".png"));
    exts.append(MakeString("."));
    exts.append(MakeString(".x"));
    auto trimmed = allowedFileExtensions(noMimes, exts);
    Require(trimmed.size == 6);
    Require(Equals(trimmed[0], "png"));
    Require(Equals(trimmed[1], "html"));
    Require(Equals(trimmed[2], "unknown"));
    Require(Equals(trimmed[3], "PNG"));
    Require(trimmed[4].impl != nullptr && trimmed[4].impl->length == 0);
    Require(Equals(trimmed[5], "x"));

    Vector<String> nullExts;
    nullExts.append(MakeString(nullptr));
    nullExts.append(MakeString(nullptr));
    auto nullResult = allowedFileExtensions(noMimes, nullExts);
    Require(nullResult.size == 1);
    Require(nullResult[0].impl == nullptr);

    Vector<String> emptyExts;
    emptyExts.append(MakeString(""));
    emptyExts.append(MakeString(""));
    auto emptyResult = allowedFileExtensions(noMimes, emptyExts);
    Require(emptyResult.size == 1);
    Require(emptyResult[0].impl != nullptr && emptyResult[0].impl->length == 0);

    Vector<String> pngExtPair;
    pngExtPair.append(MakeString("png"));
    pngExtPair.append(MakeString(".png"));
    auto combined = allowedFileExtensions(pngMimes, pngExtPair);
    Require(combined.size == 1);
    Require(Equals(combined[0], "png"));
}

void TestIsSupportedMediaMIMEType() {
    auto& isSupportedMedia = _ZN7WebCore16MIMETypeRegistry24isSupportedMediaMIMETypeERKN3WTF6StringE;
    Require(!isSupportedMedia(MakeString("")));
    Require(!isSupportedMedia(MakeString(nullptr)));
    RequireThrowsNotImplemented([&] { (void)isSupportedMedia(MakeString("video/mp4")); });
    RequireThrowsNotImplemented([&] { (void)isSupportedMedia(MakeString("audio/mpeg")); });
}

}  // namespace

int main() {
    ProgramSdkVersion::Set(0);
    TestLists();
    TestTypePredicates();
    TestExtensions();
    TestAllowedAndEncoding();
    TestLegacySchemeRegistry();
    TestLegacyLookups();
    TestCanShowMIMEType();
    TestExtensionsForMIMEType();
    TestAllowedFileExtensions();
    TestIsSupportedMediaMIMEType();
    TestLettersComparison();
    std::printf("All libSceNKWebKit MimeTypeRegistry tests passed!\n");
    return 0;
}