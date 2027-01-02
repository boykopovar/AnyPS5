#include "prx/libSceNKWebKit/include/WtfSymbolExports.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

using NKWebKit::WtfAbi::AtomString;
using NKWebKit::WtfAbi::EqualsLiteral;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::StringImplIs8Bit;
using NKWebKit::WtfAbi::StringImplIsAtom;
using NKWebKit::WtfAbi::StringImplIsSymbol;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "atom string check failed at line %u\n", static_cast<unsigned>(location.line()));
    std::abort();
}

const unsigned char* Bytes(const char* text) {
    return reinterpret_cast<const unsigned char*>(text);
}

String Plain(std::string_view text) {
    return _ZN3WTF10StringImpl6createEPKhj(Bytes(text.data()), static_cast<unsigned>(text.size()));
}

bool IsAtom(const String& string, std::string_view text) {
    return EqualsLiteral(string.impl, text) && string.impl->hashAndFlags & StringImplIsAtom;
}

void TestAddFindsTheSameString() {
    const String latin1 = _ZN3WTF14AtomStringImpl3addEPKhj(Bytes("first atom"), 10);
    const String utf16 = _ZN3WTF14AtomStringImpl3addEPKDsj(u"first atom", 10);
    const String literal = _ZN3WTF14AtomStringImpl10addLiteralEPKcj("first atom", 10);
    Require(IsAtom(latin1, "first atom"));
    Require(latin1.impl == utf16.impl && latin1.impl == literal.impl);
    Require(latin1.impl->refCount == 6);
    Require(latin1.impl->hashAndFlags >> 8 == _ZNK3WTF10StringImpl12hashSlowCaseEv(Plain("first atom").impl));
    Require(!_ZN3WTF14AtomStringImpl3addEPKhj(nullptr, 3).impl);
    Require(!_ZN3WTF14AtomStringImpl3addEPKDsj(nullptr, 3).impl);
    const String wide = _ZN3WTF14AtomStringImpl3addEPKDsj(u"\u4e2d", 1);
    Require(!(wide.impl->hashAndFlags & StringImplIs8Bit) && wide.impl->hashAndFlags & StringImplIsAtom);
}

bool IsSharedEmptyString(const String& string) {
    return string.impl && string.impl == NKWebKit::WtfAbi::EmptyStringImpl();
}

void TestEmptyText() {
    Require(IsSharedEmptyString(_ZN3WTF14AtomStringImpl10addLiteralEPKcj("", 0)));
    Require(IsSharedEmptyString(_ZN3WTF14AtomStringImpl10addLiteralEPKcj(nullptr, 0)));
    Require(IsSharedEmptyString(_ZN3WTF14AtomStringImpl3addEPKhj(Bytes(""), 0)));
    Require(IsSharedEmptyString(_ZN3WTF14AtomStringImpl3addEPKDsj(u"", 0)));
    static const StringImpl latin1{1, 0, "", StringImplIs8Bit};
    static const StringImpl utf16{1, 0, u"", 0};
    static const StringImpl noCharacters{1, 0, nullptr, StringImplIs8Bit};
    Require(IsSharedEmptyString(_ZN3WTF14AtomStringImpl3addEPKNS_10StringImpl16StaticStringImplE(&latin1)));
    Require(IsSharedEmptyString(_ZN3WTF14AtomStringImpl3addEPKNS_10StringImpl16StaticStringImplE(&utf16)));
    Require(IsSharedEmptyString(_ZN3WTF14AtomStringImpl3addEPKNS_10StringImpl16StaticStringImplE(&noCharacters)));
    const char text[] = "text";
    Require(IsSharedEmptyString(_ZN3WTF10AtomString16fromUTF8InternalEPKcS2_(text, text).string));
    Require(IsSharedEmptyString(_ZN3WTF10AtomString16fromUTF8InternalEPKcS2_("", nullptr).string));
}

void TestAddExistingString() {
    const String plain = Plain("second atom");
    Require(!(plain.impl->hashAndFlags & StringImplIsAtom));
    Require(!_ZN3WTF14AtomStringImpl14lookUpSlowCaseERNS_10StringImplE(plain.impl).impl);
    const String atom = _ZN3WTF14AtomStringImpl11addSlowCaseERNS_10StringImplE(plain.impl);
    Require(atom.impl == plain.impl && IsAtom(atom, "second atom") && plain.impl->refCount == 4);
    const String copy = Plain("second atom");
    Require(_ZN3WTF14AtomStringImpl11addSlowCaseERNS_10StringImplE(copy.impl).impl == plain.impl);
    Require(_ZN3WTF14AtomStringImpl14lookUpSlowCaseERNS_10StringImplE(copy.impl).impl == plain.impl);
    Require(!(copy.impl->hashAndFlags & StringImplIsAtom) && copy.impl->refCount == 2);
    const String empty = _ZN3WTF14AtomStringImpl11addSlowCaseERNS_10StringImplE(Plain("").impl);
    Require(empty.impl && !empty.impl->length);
}

void TestSubstring() {
    const String whole = Plain("the whole string");
    Require(_ZN3WTF14AtomStringImpl3addEPNS_10StringImplEjj(whole.impl, 0, whole.impl->length).impl == whole.impl);
    Require(IsAtom(whole, "the whole string"));
    const String base = Plain("one two three");
    const String middle = _ZN3WTF14AtomStringImpl3addEPNS_10StringImplEjj(base.impl, 4, 3);
    Require(IsAtom(middle, "two"));
    const String rest = _ZN3WTF14AtomStringImpl3addEPNS_10StringImplEjj(base.impl, 8, 100);
    Require(IsAtom(rest, "three"));
    const String wide = _ZN3WTF10StringImpl6createEPKDsj(u"\u4e2d two", 5);
    Require(_ZN3WTF14AtomStringImpl3addEPNS_10StringImplEjj(wide.impl, 2, 3).impl == middle.impl);
    const String outside = _ZN3WTF14AtomStringImpl3addEPNS_10StringImplEjj(base.impl, 13, 1);
    Require(outside.impl && !outside.impl->length);
    Require(!_ZN3WTF14AtomStringImpl3addEPNS_10StringImplEjj(nullptr, 0, 1).impl);
}

void TestLookUpAndRelease() {
    Require(!_ZN3WTF14AtomStringImpl6lookUpEPKhj(Bytes("short lived"), 11).impl);
    {
        const String atom = _ZN3WTF14AtomStringImpl3addEPKhj(Bytes("short lived"), 11);
        Require(_ZN3WTF14AtomStringImpl6lookUpEPKhj(Bytes("short lived"), 11).impl == atom.impl);
        Require(_ZN3WTF14AtomStringImpl6lookUpEPKDsj(u"short lived", 11).impl == atom.impl);
        Require(atom.impl->refCount == 2);
    }
    Require(!_ZN3WTF14AtomStringImpl6lookUpEPKhj(Bytes("short lived"), 11).impl);
    Require(!_ZN3WTF14AtomStringImpl6lookUpEPKDsj(u"short lived", 11).impl);
    Require(!_ZN3WTF14AtomStringImpl6lookUpEPKhj(Bytes(""), 0).impl);
    Require(!_ZN3WTF14AtomStringImpl6lookUpEPKDsj(u"", 0).impl);
    const String empty = _ZN3WTF14AtomStringImpl14lookUpSlowCaseERNS_10StringImplE(Plain("").impl);
    Require(empty.impl && !empty.impl->length);
}

void TestReleaseOnAnotherThread() {
    constexpr unsigned Count = 5000;
    std::vector<String> atoms;
    for (unsigned index = 0; index < Count; ++index) atoms.push_back(_ZN3WTF10AtomString6numberEj(index).string);
    std::thread([&] { atoms.clear(); }).join();
    for (unsigned index = 0; index < Count; index += 2) {
        const std::string text = std::to_string(index);
        const String atom = _ZN3WTF14AtomStringImpl3addEPKhj(Bytes(text.c_str()), static_cast<unsigned>(text.size()));
        Require(IsAtom(atom, text) && atom.impl->refCount == 2);
    }
    for (unsigned index = Count; index < 4 * Count; ++index) atoms.push_back(_ZN3WTF10AtomString6numberEj(index).string);
    for (unsigned index = Count; index < 4 * Count; ++index) Require(IsAtom(atoms[index - Count], std::to_string(index)));
}

std::vector<String> AtomsHoldingTheirBase(unsigned first, unsigned count) {
    std::vector<String> parts;
    for (unsigned index = first; index < first + count; ++index) {
        const std::string text = "a base string that is long enough to be shared " + std::to_string(index);
        const String base = _ZN3WTF14AtomStringImpl3addEPKhj(Bytes(text.c_str()), static_cast<unsigned>(text.size()));
        parts.push_back(_ZN3WTF14AtomStringImpl3addEPNS_10StringImplEjj(base.impl, 1, base.impl->length - 1));
        Require(base.impl->refCount == 4);
    }
    return parts;
}

void TestReleaseOfAtomsHoldingAtoms() {
    std::vector<String> parts = AtomsHoldingTheirBase(0, 3000);
    std::thread([&] { parts.clear(); }).join();
    for (unsigned index = 0; index < 20000; ++index) parts.push_back(_ZN3WTF10AtomString6numberEj(index).string);
    Require(!_ZN3WTF14AtomStringImpl6lookUpEPKhj(Bytes("a base string that is long enough to be shared 7"), 48).impl);

    const std::string text = " base string that is long enough to be shared 7";
    const String own = _ZN3WTF14AtomStringImpl3addEPKhj(Bytes(text.c_str()), static_cast<unsigned>(text.size()));
    std::atomic<bool> isReleased{false};
    std::vector<String> remote;
    std::atomic<bool> isMade{false};
    std::thread owner([&] {
        remote = AtomsHoldingTheirBase(0, 500);
        isMade = true;
        isMade.notify_one();
        isReleased.wait(false);
    });
    isMade.wait(false);
    remote.clear();
    Require(_ZN3WTF14AtomStringImpl3addEPKhj(Bytes(text.c_str()), static_cast<unsigned>(text.size())).impl == own.impl);
    isReleased = true;
    isReleased.notify_one();
    owner.join();
}

void TestReleasedAtomIsUsedAgain() {
    String atom = _ZN3WTF14AtomStringImpl3addEPKhj(Bytes("used again"), 10);
    StringImpl* const impl = atom.impl;
    std::thread([&] { atom = String(); }).join();
    Require(impl->refCount == 0);
    const String first = _ZN3WTF14AtomStringImpl3addEPKhj(Bytes("used again"), 10);
    const String second = _ZN3WTF14AtomStringImpl3addEPKhj(Bytes("used again"), 10);
    Require(first.impl == impl && second.impl == impl && impl->refCount == 4);
}

void TestReleasedAtomsEndWithTheirThread() {
    const String base = Plain("a base string that is long enough to be shared");
    String part;
    std::atomic<int> step{0};
    std::thread owner([&] {
        part = _ZN3WTF14AtomStringImpl3addEPNS_10StringImplEjj(base.impl, 1, 40);
        step = 1;
        step.notify_one();
        step.wait(1);
    });
    step.wait(0);
    Require(base.impl->refCount == 4);
    part = String();
    Require(base.impl->refCount == 4);
    step = 2;
    step.notify_one();
    owner.join();
    Require(base.impl->refCount == 2);
}

void TestFoundWhileAnotherThreadReleases() {
    String released = _ZN3WTF14AtomStringImpl3addEPKhj(Bytes("found meanwhile"), 15);
    StringImpl* const impl = std::exchange(released.impl, nullptr);
    {
        const String found = _ZN3WTF14AtomStringImpl3addEPKhj(Bytes("found meanwhile"), 15);
        Require(found.impl == impl && impl->refCount == 4);
        std::thread([&] { _ZN3WTF10StringImpl7destroyEPS0_(impl); }).join();
        Require(impl->refCount == 2);
        Require(_ZN3WTF14AtomStringImpl6lookUpEPKhj(Bytes("found meanwhile"), 15).impl == impl);
    }
    Require(!_ZN3WTF14AtomStringImpl6lookUpEPKhj(Bytes("found meanwhile"), 15).impl);
}

struct AddingFree : NKWebKit::WtfAbi::ExternalStringFreeCallable {
    std::string text;
    String added;
};

void APS5_VABI DestroyAddingFree(NKWebKit::WtfAbi::ExternalStringFreeCallable*) {}

void APS5_VABI AddText(NKWebKit::WtfAbi::ExternalStringFreeCallable* self, NKWebKit::WtfAbi::ExternalStringImpl*, void*, unsigned) {
    auto& free = *static_cast<AddingFree*>(self);
    free.added = _ZN3WTF14AtomStringImpl3addEPKhj(Bytes(free.text.c_str()), static_cast<unsigned>(free.text.size()));
}

constexpr NKWebKit::WtfAbi::ExternalStringFreeVtable AddingFreeVtable{DestroyAddingFree, DestroyAddingFree, AddText};

void ReleaseAnAtomThatAdds(AddingFree& free) {
    NKWebKit::WtfAbi::ExternalStringFreeFunction function{&free};
    String external = _ZN3WTF18ExternalStringImpl6createEPKhjONS_8FunctionIFvPS0_PvjEEE(Bytes("external"), 8, &function);
    Require(_ZN3WTF14AtomStringImpl11addSlowCaseERNS_10StringImplE(external.impl).impl == external.impl);
    std::thread([&] { external = String(); }).join();
    Require(!free.added.impl);
}

void AddUntilTheSweepAddsToo() {
    AddingFree free{{&AddingFreeVtable}, {}, {}};
    ReleaseAnAtomThatAdds(free);
    std::vector<String> atoms;
    while (!free.added.impl && atoms.size() < 5000) {
        free.text = "swept " + std::to_string(atoms.size());
        atoms.push_back(_ZN3WTF14AtomStringImpl3addEPKhj(Bytes(free.text.c_str()), static_cast<unsigned>(free.text.size())));
    }
    Require(free.added.impl && atoms.back().impl == free.added.impl);
    Require(IsAtom(free.added, free.text) && free.added.impl->refCount == 4);
    atoms.clear();
    free.added = String();
    Require(!_ZN3WTF14AtomStringImpl6lookUpEPKhj(Bytes(free.text.c_str()), static_cast<unsigned>(free.text.size())).impl);
}

void TestReleaseThatAddsText() {
    std::thread(&AddUntilTheSweepAddsToo).join();

    AddingFree free{{&AddingFreeVtable}, "added at the end", {}};
    std::thread([&] { ReleaseAnAtomThatAdds(free); }).join();
    Require(EqualsLiteral(free.added.impl, "added at the end") && free.added.impl->refCount == 2);
    Require(!(free.added.impl->hashAndFlags & StringImplIsAtom));
}

struct CountedFree : NKWebKit::WtfAbi::ExternalStringFreeCallable {
    int frees;
    CountedFree* next;
};

String AtomWith(CountedFree& free, const char* text) {
    NKWebKit::WtfAbi::ExternalStringFreeFunction function{&free};
    String external = _ZN3WTF18ExternalStringImpl6createEPKhjONS_8FunctionIFvPS0_PvjEEE(Bytes(text), static_cast<unsigned>(std::strlen(text)), &function);
    Require(_ZN3WTF14AtomStringImpl11addSlowCaseERNS_10StringImplE(external.impl).impl == external.impl);
    return external;
}

void APS5_VABI CountAndReleaseNextElsewhere(NKWebKit::WtfAbi::ExternalStringFreeCallable* self, NKWebKit::WtfAbi::ExternalStringImpl*, void*, unsigned) {
    auto& free = *static_cast<CountedFree*>(self);
    ++free.frees;
    if (!free.next) return;
    String next = AtomWith(*free.next, "made at the end");
    std::thread([&] { next = String(); }).join();
}

constexpr NKWebKit::WtfAbi::ExternalStringFreeVtable CountedFreeVtable{DestroyAddingFree, DestroyAddingFree, CountAndReleaseNextElsewhere};

void TestReleaseAtTheEndOfTheThread() {
    CountedFree last{{&CountedFreeVtable}, 0, nullptr};
    CountedFree first{{&CountedFreeVtable}, 0, &last};
    std::thread([&] {
        String atom = AtomWith(first, "made before the end");
        std::thread([&] { atom = String(); }).join();
        Require(!first.frees);
    }).join();
    Require(first.frees == 1 && last.frees == 1);
}

void TestTooLongTexts() {
    static constexpr char16_t units[]{0x100};
    const auto isTooLong = [](const auto& make) {
        try {
            make();
        } catch (const std::length_error&) {
            return true;
        }
        return false;
    };
    for (const std::size_t length : {std::size_t{1} << 32, (std::size_t{1} << 32) + 1}) {
        Require(isTooLong([&] { NKWebKit::WtfAbi::MakeString({units, length}); }));
        Require(isTooLong([&] { NKWebKit::WtfAbi::AtomFrom(std::u16string_view(units, length)); }));
        Require(isTooLong([&] { NKWebKit::WtfAbi::AtomFrom(std::string_view("a", length)); }));
    }
}

class PageEnd {
public:
    PageEnd() {
#ifdef _WIN32
        SYSTEM_INFO info;
        GetSystemInfo(&info);
        size = info.dwPageSize;
        pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, 2 * size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        DWORD previous = 0;
        Require(pages && VirtualProtect(pages + size, size, PAGE_NOACCESS, &previous));
#else
        size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        void* mapped = mmap(nullptr, 2 * size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        pages = static_cast<unsigned char*>(mapped);
        Require(!mprotect(pages + size, size, PROT_NONE));
#endif
    }
    PageEnd(const PageEnd&) = delete;
    PageEnd& operator=(const PageEnd&) = delete;

    ~PageEnd() {
#ifdef _WIN32
        VirtualFree(pages, 0, MEM_RELEASE);
#else
        munmap(pages, 2 * size);
#endif
    }

    template <typename TUnit>
    const TUnit* Put(std::string_view text) {
        auto* units = reinterpret_cast<TUnit*>(pages + size) - text.size();
        for (std::size_t index = 0; index < text.size(); ++index) units[index] = static_cast<TUnit>(text[index]);
        return units;
    }

private:
    std::size_t size{};
    unsigned char* pages{};
};

template <typename TCall>
bool IsUnreadable(TCall&& call) {
    try {
        static_cast<void>(call());
    } catch (const std::invalid_argument& error) {
        return std::strstr(error.what(), ": unreadable characters");
    }
    return false;
}

void TestTextAtTheEndOfMemory(const std::string& text) {
    PageEnd latin1Page;
    PageEnd utf16Page;
    const auto* bytes = latin1Page.Put<unsigned char>(text);
    const auto* chars = reinterpret_cast<const char*>(bytes);
    const auto* units = utf16Page.Put<char16_t>(text);
    const auto length = static_cast<unsigned>(text.size());
    static StringImpl latin1;
    static StringImpl utf16;
    static StringImpl longLatin1;
    static StringImpl longUtf16;
    latin1 = {1, length, bytes, StringImplIs8Bit};
    utf16 = {1, length, units, 0};
    longLatin1 = {1, length + 1, bytes, StringImplIs8Bit};
    longUtf16 = {1, length + 1, units, 0};
    {
        const String atom = _ZN3WTF14AtomStringImpl3addEPKhj(bytes, length);
        Require(IsAtom(atom, text));
        Require(_ZN3WTF14AtomStringImpl3addEPKDsj(units, length).impl == atom.impl);
        Require(_ZN3WTF14AtomStringImpl10addLiteralEPKcj(chars, length).impl == atom.impl);
        Require(_ZN3WTF14AtomStringImpl3addEPKNS_10StringImpl16StaticStringImplE(&latin1).impl == atom.impl);
        Require(_ZN3WTF14AtomStringImpl3addEPKNS_10StringImpl16StaticStringImplE(&utf16).impl == atom.impl);
        Require(_ZN3WTF14AtomStringImpl11addSlowCaseERNS_10StringImplE(&utf16).impl == atom.impl);
        Require(_ZN3WTF14AtomStringImpl14lookUpSlowCaseERNS_10StringImplE(&utf16).impl == atom.impl);
        Require(_ZN3WTF14AtomStringImpl6lookUpEPKhj(bytes, length).impl == atom.impl);
        Require(_ZN3WTF14AtomStringImpl6lookUpEPKDsj(units, length).impl == atom.impl);
        Require(_ZN3WTF10AtomString16fromUTF8InternalEPKcS2_(chars, chars + length).string.impl == atom.impl);
        const String part = _ZN3WTF14AtomStringImpl3addEPNS_10StringImplEjj(&latin1, 1, length);
        Require(IsAtom(part, std::string_view(text).substr(1)));
        Require(_ZN3WTF14AtomStringImpl3addEPNS_10StringImplEjj(&longUtf16, 1, length - 1).impl == part.impl);
    }
    Require(IsUnreadable([&] { return _ZN3WTF14AtomStringImpl3addEPKhj(bytes, length + 1); }));
    Require(IsUnreadable([&] { return _ZN3WTF14AtomStringImpl3addEPKDsj(units, length + 1); }));
    Require(IsUnreadable([&] { return _ZN3WTF14AtomStringImpl3addEPKhj(bytes, std::numeric_limits<unsigned>::max()); }));
    Require(IsUnreadable([&] { return _ZN3WTF14AtomStringImpl10addLiteralEPKcj(chars, length + 1); }));
    for (StringImpl* string : {&longLatin1, &longUtf16}) {
        Require(IsUnreadable([&] { return _ZN3WTF14AtomStringImpl3addEPKNS_10StringImpl16StaticStringImplE(string); }));
        Require(IsUnreadable([&] { return _ZN3WTF14AtomStringImpl11addSlowCaseERNS_10StringImplE(string); }));
        Require(IsUnreadable([&] { return _ZN3WTF14AtomStringImpl14lookUpSlowCaseERNS_10StringImplE(string); }));
        Require(IsUnreadable([&] { return _ZN3WTF14AtomStringImpl3addEPNS_10StringImplEjj(string, 1, length); }));
        const AtomString mixed{String(string)};
        string->refCount += 2;
        Require(IsUnreadable([&] { return _ZNK3WTF10AtomString23convertToASCIILowercaseEv(&mixed); }));
        Require(IsUnreadable([&] { return _ZNK3WTF10AtomString23convertToASCIIUppercaseEv(&mixed); }));
    }
    Require(IsUnreadable([&] { return _ZN3WTF14AtomStringImpl6lookUpEPKhj(bytes, length + 1); }));
    Require(IsUnreadable([&] { return _ZN3WTF14AtomStringImpl6lookUpEPKDsj(units, length + 1); }));
    Require(IsUnreadable([&] { return _ZN3WTF14AtomStringImpl6lookUpEPKhj(nullptr, 1); }));
    Require(IsUnreadable([&] { return _ZN3WTF10AtomString16fromUTF8InternalEPKcS2_(chars, chars + length + 1); }));
}

struct ThreadExitMemory {
    ~ThreadExitMemory() {
        static std::vector<std::vector<unsigned char>> blocks;
        for (std::size_t size = 16; size <= 512; size += 8) {
            for (int index = 0; index < 400; ++index) blocks.emplace_back(size, static_cast<unsigned char>(0x55));
        }
    }
};

void TestThreadExit() {
    String survivor;
    std::thread([&] {
        Require(_ZN3WTF14AtomStringImpl3addEPKhj(Bytes("first"), 5).impl);
        static_cast<void>(HostThreadLocal<ThreadExitMemory, ThreadExitMemory>());
        survivor = _ZN3WTF14AtomStringImpl3addEPKhj(Bytes("survivor"), 8);
        Require(IsAtom(survivor, "survivor"));
    }).join();
    Require(EqualsLiteral(survivor.impl, "survivor") && survivor.impl->refCount == 2);
    Require(!(survivor.impl->hashAndFlags & StringImplIsAtom));
    Require(!_ZN3WTF14AtomStringImpl6lookUpEPKhj(Bytes("survivor"), 8).impl);
    const String atom = _ZN3WTF14AtomStringImpl11addSlowCaseERNS_10StringImplE(survivor.impl);
    Require(atom.impl == survivor.impl && IsAtom(atom, "survivor"));
}

struct AtomsAfterTheTable {
    ~AtomsAfterTheTable() {
        if (!late) return;
        static_cast<void>(ThreadExitMemory());
        for (int index = 0; index < 2000; ++index) {
            const auto text = "late" + std::to_string(index);
            const String atom = _ZN3WTF14AtomStringImpl3addEPKhj(Bytes(text.c_str()), text.size());
            Require(IsAtom(atom, text));
            Require(_ZN3WTF14AtomStringImpl6lookUpEPKhj(Bytes(text.c_str()), text.size()).impl == atom.impl);
        }
        *late = _ZN3WTF14AtomStringImpl3addEPKhj(Bytes("survivor"), 8);
        Require(late->impl != early.impl && IsAtom(*late, "survivor"));
    }

    String early;
    String* late = nullptr;
};

void TestAtomsAfterTheTable() {
    String late;
    std::thread([&] {
        auto& atoms = HostThreadLocal<AtomsAfterTheTable, AtomsAfterTheTable>();
        atoms.early = _ZN3WTF14AtomStringImpl3addEPKhj(Bytes("survivor"), 8);
        atoms.late = &late;
    }).join();
    Require(EqualsLiteral(late.impl, "survivor") && late.impl->refCount == 2);
}

void TestStaticString() {
    static const StringImpl literal{1, 12, "static atom!", StringImplIs8Bit};
    const String atom = _ZN3WTF14AtomStringImpl3addEPKNS_10StringImpl16StaticStringImplE(&literal);
    Require(IsAtom(atom, "static atom!") && atom.impl != &literal);
    Require(_ZN3WTF14AtomStringImpl3addEPKNS_10StringImpl16StaticStringImplE(&literal).impl == atom.impl);

    static StringImpl base{1, 14, "whole literal!", StringImplIs8Bit};
    const String whole = _ZN3WTF14AtomStringImpl3addEPNS_10StringImplEjj(&base, 0, 14);
    Require(IsAtom(whole, "whole literal!") && whole.impl != &base);
    Require(base.refCount == 1 && !(base.hashAndFlags & StringImplIsAtom));
}

void TestSymbol() {
    const String text = Plain("text of a symbol");
    const String symbol = _ZN3WTF10SymbolImpl6createERNS_10StringImplE(text.impl);
    const String atom = _ZN3WTF14AtomStringImpl11addSlowCaseERNS_10StringImplE(symbol.impl);
    Require(atom.impl != symbol.impl && IsAtom(atom, "text of a symbol"));
    Require(!(atom.impl->hashAndFlags & StringImplIsSymbol) && !(symbol.impl->hashAndFlags & StringImplIsAtom));
    Require(_ZN3WTF14AtomStringImpl3addEPNS_10StringImplEjj(symbol.impl, 0, symbol.impl->length).impl == atom.impl);
}

void TestNumbers() {
    Require(IsAtom(_ZN3WTF10AtomString6numberEi(std::numeric_limits<int>::min()).string, "-2147483648"));
    Require(IsAtom(_ZN3WTF10AtomString6numberEj(4294967295u).string, "4294967295"));
    Require(IsAtom(_ZN3WTF10AtomString6numberEm(std::numeric_limits<std::uint64_t>::max()).string, "18446744073709551615"));
    Require(IsAtom(_ZN3WTF10AtomString6numberEy(18446744073709551615ull).string, "18446744073709551615"));
    Require(IsAtom(_ZN3WTF10AtomString6numberEi(0).string, "0"));
}

void TestUtf8AndCase() {
    const char text[] = "caf\xc3\xa9 rest";
    const AtomString whole = _ZN3WTF10AtomString16fromUTF8InternalEPKcS2_(text, nullptr);
    const AtomString part = _ZN3WTF10AtomString16fromUTF8InternalEPKcS2_(text, text + 5);
    Require(whole.string.impl->length == 9 && part.string.impl->length == 4);
    Require(IsAtom(part.string, "caf\xe9"));
    const AtomString mixed{_ZN3WTF14AtomStringImpl3addEPKhj(Bytes("MiXed 1"), 7)};
    const AtomString lower = _ZNK3WTF10AtomString23convertToASCIILowercaseEv(&mixed);
    const AtomString upper = _ZNK3WTF10AtomString23convertToASCIIUppercaseEv(&mixed);
    Require(IsAtom(lower.string, "mixed 1") && IsAtom(upper.string, "MIXED 1"));
    Require(_ZNK3WTF10AtomString23convertToASCIILowercaseEv(&lower).string.impl == lower.string.impl);
    const AtomString null{String()};
    Require(!_ZNK3WTF10AtomString23convertToASCIILowercaseEv(&null).string.impl);
}

}

int main() {
    TestAddFindsTheSameString();
    TestEmptyText();
    TestAddExistingString();
    TestSubstring();
    TestLookUpAndRelease();
    TestReleaseOnAnotherThread();
    TestReleaseOfAtomsHoldingAtoms();
    TestReleasedAtomIsUsedAgain();
    TestReleasedAtomsEndWithTheirThread();
    TestFoundWhileAnotherThreadReleases();
    TestReleaseThatAddsText();
    TestReleaseAtTheEndOfTheThread();
    TestTooLongTexts();
    TestTextAtTheEndOfMemory("end of a page");
    TestTextAtTheEndOfMemory(std::string(300, 'x') + "end of a page");
    TestThreadExit();
    TestAtomsAfterTheTable();
    TestStaticString();
    TestSymbol();
    TestNumbers();
    TestUtf8AndCase();
    return 0;
}
