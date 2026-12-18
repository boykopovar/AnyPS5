#include "prx/libSceJsc/libSceJsc.hpp"

#include <unicode/ubrk.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

using Jsc::WtfAbi::AtomString;
using Jsc::WtfAbi::StringImpl;
using Jsc::WtfAbi::StringImplFlag8Bit;
using Jsc::WtfAbi::StringView;
using Jsc::WtfAbi::TextBreakIterator;
using Jsc::WtfAbi::TextBreakIteratorMode;

namespace {

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "WTF::TextBreakIterator check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

template<typename Exception, typename Function>
bool Throws(Function function) {
    try {
        function();
    } catch (const Exception&) {
        return true;
    }
    return false;
}

StringView View8(const char* text) {
    return {text, static_cast<unsigned>(std::strlen(text)), true};
}

StringView View16(const std::u16string& text) {
    return {text.data(), static_cast<unsigned>(text.size()), false};
}

StringImpl Make8(const char* text, unsigned refCount = 2u) {
    return {refCount, static_cast<unsigned>(std::strlen(text)), text, StringImplFlag8Bit | 0x10u};
}

StringImpl Make16(const std::u16string& text, unsigned refCount = 2u) {
    return {refCount, static_cast<unsigned>(text.size()), text.data(), 0x10u};
}

void TestLineMode8BitAndLocaleRef() {
    StringImpl localeImpl = Make8("en-US", 4u);
    AtomString locale{&localeImpl};
    TextBreakIterator iterator{};
    std::memset(&iterator, 0xA5, sizeof(iterator));

    _ZN3WTF17TextBreakIteratorC1ENS_10StringViewENS0_4ModeERKNS_10AtomStringE(
        &iterator, View8("hello world"), TextBreakIteratorMode::Line, &locale);

    Require(iterator.backing.iterator != nullptr);
    Require(iterator.backing.index == 0);
    Require(iterator.mode == TextBreakIteratorMode::Line);
    Require(iterator.locale.impl == &localeImpl);
    Require(localeImpl.refCount == 6u);

    auto* ubrk = static_cast<UBreakIterator*>(iterator.backing.iterator);
    Require(ubrk_first(ubrk) == 0);
    Require(ubrk_next(ubrk) == 6);
    Require(ubrk_next(ubrk) == 11);
    Require(ubrk_next(ubrk) == UBRK_DONE);
    ubrk_close(ubrk);
}

void TestCaretAndDeleteModes16Bit() {
    const std::u16string text = u"a\U0001F600b";
    AtomString nullLocale{nullptr};

    TextBreakIterator caret{};
    _ZN3WTF17TextBreakIteratorC2ENS_10StringViewENS0_4ModeERKNS_10AtomStringE(
        &caret, View16(text), TextBreakIteratorMode::Caret, &nullLocale);
    Require(caret.backing.iterator != nullptr);
    Require(caret.backing.index == 0);
    Require(caret.mode == TextBreakIteratorMode::Caret);
    Require(caret.locale.impl == nullptr);

    auto* caretUbrk = static_cast<UBreakIterator*>(caret.backing.iterator);
    Require(ubrk_first(caretUbrk) == 0);
    Require(ubrk_next(caretUbrk) == 1);
    Require(ubrk_next(caretUbrk) == 3);
    Require(ubrk_next(caretUbrk) == 4);
    Require(ubrk_next(caretUbrk) == UBRK_DONE);
    ubrk_close(caretUbrk);

    const std::u16string locale16Text = u"en";
    StringImpl staticLocaleImpl = Make16(locale16Text, 1u);
    AtomString staticLocale{&staticLocaleImpl};
    TextBreakIterator del{};
    _ZN3WTF17TextBreakIteratorC1ENS_10StringViewENS0_4ModeERKNS_10AtomStringE(
        &del, View16(text), TextBreakIteratorMode::Delete, &staticLocale);
    Require(del.backing.iterator != nullptr);
    Require(del.backing.index == 0);
    Require(del.mode == TextBreakIteratorMode::Delete);
    Require(del.locale.impl == &staticLocaleImpl);
    Require(staticLocaleImpl.refCount == 1u);

    auto* delUbrk = static_cast<UBreakIterator*>(del.backing.iterator);
    Require(ubrk_first(delUbrk) == 0);
    Require(ubrk_next(delUbrk) == 1);
    ubrk_close(delUbrk);
}

void TestEmptyAndNullStrings() {
    AtomString nullLocale{nullptr};
    TextBreakIterator empty8{};
    _ZN3WTF17TextBreakIteratorC1ENS_10StringViewENS0_4ModeERKNS_10AtomStringE(
        &empty8, StringView{nullptr, 0, true}, TextBreakIteratorMode::Caret, &nullLocale);
    Require(empty8.backing.iterator != nullptr);
    auto* ubrk8 = static_cast<UBreakIterator*>(empty8.backing.iterator);
    Require(ubrk_first(ubrk8) == 0);
    Require(ubrk_next(ubrk8) == UBRK_DONE);
    ubrk_close(ubrk8);

    TextBreakIterator empty16{};
    _ZN3WTF17TextBreakIteratorC2ENS_10StringViewENS0_4ModeERKNS_10AtomStringE(
        &empty16, StringView{nullptr, 0, false}, TextBreakIteratorMode::Line, &nullLocale);
    Require(empty16.backing.iterator != nullptr);
    auto* ubrk16 = static_cast<UBreakIterator*>(empty16.backing.iterator);
    Require(ubrk_first(ubrk16) == 0);
    Require(ubrk_next(ubrk16) == UBRK_DONE);
    ubrk_close(ubrk16);
}

void TestLongLatin1ChunkingAndBounds() {
    std::string longText;
    longText.reserve(300);
    for (int i = 0; i < 50; ++i) {
        longText += "hello ";
    }
    Require(longText.size() == 300);

    AtomString nullLocale{nullptr};
    TextBreakIterator iterator{};
    _ZN3WTF17TextBreakIteratorC1ENS_10StringViewENS0_4ModeERKNS_10AtomStringE(
        &iterator, View8(longText.c_str()), TextBreakIteratorMode::Line, &nullLocale);
    Require(iterator.backing.iterator != nullptr);

    auto* ubrk = static_cast<UBreakIterator*>(iterator.backing.iterator);
    Require(ubrk_first(ubrk) == 0);
    int32_t expected = 6;
    while (expected <= 300) {
        Require(ubrk_next(ubrk) == expected);
        expected += 6;
    }
    Require(ubrk_next(ubrk) == UBRK_DONE);

    Require(ubrk_first(ubrk) == 0);
    Require(ubrk_following(ubrk, 301) == UBRK_DONE);
    Require(ubrk_following(ubrk, 300) == UBRK_DONE);
    Require(ubrk_following(ubrk, -5) == 0);
    Require(ubrk_preceding(ubrk, 301) == 300);
    Require(ubrk_preceding(ubrk, 300) == 294);
    Require(ubrk_preceding(ubrk, -5) == UBRK_DONE);
    Require(ubrk_isBoundary(ubrk, 300) == 1);
    Require(ubrk_isBoundary(ubrk, 301) == 0);
    Require(ubrk_isBoundary(ubrk, -5) == 0);
    ubrk_close(ubrk);

    std::string nonAscii(300, '\xE9');
    TextBreakIterator caret{};
    _ZN3WTF17TextBreakIteratorC2ENS_10StringViewENS0_4ModeERKNS_10AtomStringE(
        &caret, StringView{nonAscii.data(), static_cast<unsigned>(nonAscii.size()), true},
        TextBreakIteratorMode::Caret, &nullLocale);
    auto* caretUbrk = static_cast<UBreakIterator*>(caret.backing.iterator);
    Require(ubrk_first(caretUbrk) == 0);
    Require(ubrk_following(caretUbrk, 305) == UBRK_DONE);
    Require(ubrk_preceding(caretUbrk, 305) == 300);
    Require(ubrk_preceding(caretUbrk, 300) == 299);
    Require(ubrk_preceding(caretUbrk, -1) == UBRK_DONE);
    ubrk_close(caretUbrk);
}

void TestReadOnlySelfPreservesLocaleRef() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    void* page = VirtualAlloc(nullptr, info.dwPageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Require(page != nullptr);
    std::memset(page, 0, info.dwPageSize);
    DWORD oldProtect = 0;
    Require(VirtualProtect(page, info.dwPageSize, PAGE_READONLY, &oldProtect) != 0);
#else
    const long pageSize = sysconf(_SC_PAGESIZE);
    Require(pageSize > 0);
    void* page = mmap(nullptr, static_cast<std::size_t>(pageSize), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(page != MAP_FAILED);
    Require(mprotect(page, static_cast<std::size_t>(pageSize), PROT_READ) == 0);
#endif

    StringImpl localeImpl = Make8("en-US", 4u);
    AtomString locale{&localeImpl};
    auto* readOnlySelf = static_cast<TextBreakIterator*>(page);
    Require(Throws<std::invalid_argument>([&]() {
        _ZN3WTF17TextBreakIteratorC1ENS_10StringViewENS0_4ModeERKNS_10AtomStringE(
            readOnlySelf, View8("abc"), TextBreakIteratorMode::Line, &locale);
    }));
    Require(localeImpl.refCount == 4u);

#ifdef _WIN32
    VirtualFree(page, 0, MEM_RELEASE);
#else
    munmap(page, static_cast<std::size_t>(pageSize));
#endif
}

void TestErrorPaths() {
    AtomString nullLocale{nullptr};
    TextBreakIterator iterator{};

    Require(Throws<std::invalid_argument>([&]() {
        _ZN3WTF17TextBreakIteratorC1ENS_10StringViewENS0_4ModeERKNS_10AtomStringE(
            nullptr, View8("abc"), TextBreakIteratorMode::Line, &nullLocale);
    }));
    Require(Throws<std::invalid_argument>([&]() {
        _ZN3WTF17TextBreakIteratorC1ENS_10StringViewENS0_4ModeERKNS_10AtomStringE(
            &iterator, View8("abc"), TextBreakIteratorMode::Line, nullptr);
    }));
    Require(Throws<std::invalid_argument>([&]() {
        _ZN3WTF17TextBreakIteratorC1ENS_10StringViewENS0_4ModeERKNS_10AtomStringE(
            &iterator, View8("abc"), static_cast<TextBreakIteratorMode>(99), &nullLocale);
    }));
    Require(Throws<std::invalid_argument>([&]() {
        _ZN3WTF17TextBreakIteratorC2ENS_10StringViewENS0_4ModeERKNS_10AtomStringE(
            &iterator, StringView{nullptr, 3, true}, TextBreakIteratorMode::Caret, &nullLocale);
    }));
    Require(Throws<std::invalid_argument>([&]() {
        StringImpl badLocaleImpl{2u, 2u, nullptr, StringImplFlag8Bit};
        AtomString badLocale{&badLocaleImpl};
        _ZN3WTF17TextBreakIteratorC1ENS_10StringViewENS0_4ModeERKNS_10AtomStringE(
            &iterator, View8("abc"), TextBreakIteratorMode::Line, &badLocale);
    }));
}

void TestPartiallyReadableSpanRejected() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t pageSize = info.dwPageSize;
    auto* base = static_cast<char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    Require(base != nullptr);
    std::memset(base, 'a', pageSize);
    DWORD oldProtect = 0;
    Require(VirtualProtect(base, pageSize, PAGE_READONLY, &oldProtect) != 0);
    Require(VirtualProtect(base + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
#else
    const long rawPageSize = sysconf(_SC_PAGESIZE);
    Require(rawPageSize > 0);
    const std::size_t pageSize = static_cast<std::size_t>(rawPageSize);
    auto* base = static_cast<char*>(mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(base != MAP_FAILED);
    std::memset(base, 'a', pageSize);
    Require(mprotect(base, pageSize, PROT_READ) == 0);
    Require(mprotect(base + pageSize, pageSize, PROT_NONE) == 0);
#endif

    AtomString nullLocale{nullptr};
    TextBreakIterator iterator{};
    const char* tail8 = base + pageSize - 4;
    Require(Throws<std::invalid_argument>([&]() {
        _ZN3WTF17TextBreakIteratorC1ENS_10StringViewENS0_4ModeERKNS_10AtomStringE(
            &iterator, StringView{tail8, 8, true}, TextBreakIteratorMode::Line, &nullLocale);
    }));
    const char* tail16 = base + pageSize - 4;
    Require(Throws<std::invalid_argument>([&]() {
        _ZN3WTF17TextBreakIteratorC1ENS_10StringViewENS0_4ModeERKNS_10AtomStringE(
            &iterator, StringView{tail16, 4, false}, TextBreakIteratorMode::Line, &nullLocale);
    }));

#ifdef _WIN32
    VirtualFree(base, 0, MEM_RELEASE);
#else
    munmap(base, pageSize * 2);
#endif
}

void TestDictionaryLineBreaks() {
    const std::u16string thai = u"\u0E20\u0E32\u0E29\u0E32\u0E44\u0E17\u0E22\u0E20\u0E32\u0E29\u0E32\u0E44\u0E17\u0E22";
    AtomString nullLocale{nullptr};
    TextBreakIterator iterator{};
    _ZN3WTF17TextBreakIteratorC1ENS_10StringViewENS0_4ModeERKNS_10AtomStringE(
        &iterator, View16(thai), TextBreakIteratorMode::Line, &nullLocale);
    Require(iterator.backing.iterator != nullptr);

    auto* ubrk = static_cast<UBreakIterator*>(iterator.backing.iterator);
    Require(ubrk_first(ubrk) == 0);
    const int32_t firstBreak = ubrk_next(ubrk);
    Require(firstBreak > 0 && firstBreak < static_cast<int32_t>(thai.size()));
    int32_t current = firstBreak;
    while (current < static_cast<int32_t>(thai.size())) {
        const int32_t next = ubrk_next(ubrk);
        Require(next > current && next <= static_cast<int32_t>(thai.size()));
        current = next;
    }
    Require(current == static_cast<int32_t>(thai.size()));
    Require(ubrk_next(ubrk) == UBRK_DONE);
    ubrk_close(ubrk);
}

}

int main() {
    TestLineMode8BitAndLocaleRef();
    TestCaretAndDeleteModes16Bit();
    TestEmptyAndNullStrings();
    TestLongLatin1ChunkingAndBounds();
    TestReadOnlySelfPreservesLocaleRef();
    TestErrorPaths();
    TestPartiallyReadableSpanRejected();
    TestDictionaryLineBreaks();
    return 0;
}
