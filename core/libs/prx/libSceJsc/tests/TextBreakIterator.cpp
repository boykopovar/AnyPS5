#include "prx/libSceJsc/libSceJsc.hpp"

#include <unicode/ubrk.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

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

}

int main() {
    TestLineMode8BitAndLocaleRef();
    TestCaretAndDeleteModes16Bit();
    TestEmptyAndNullStrings();
    TestErrorPaths();
    return 0;
}
