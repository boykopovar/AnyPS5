#pragma once

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceJsc/src/WtfStringAbi.hpp"

#include <cstddef>
#include <type_traits>

namespace Jsc::WtfAbi {

struct AtomString {
    StringImpl* impl;
};

enum class TextBreakIteratorMode : int {
    Line,
    Caret,
    Delete,
};

struct TextBreakIteratorBacking {
    void* iterator;
    signed char index;
};

struct TextBreakIterator {
    TextBreakIteratorBacking backing;
    TextBreakIteratorMode mode;
    AtomString locale;
};

static_assert(sizeof(AtomString) == 8);
static_assert(alignof(AtomString) == 8);
static_assert(offsetof(AtomString, impl) == 0);
static_assert(sizeof(TextBreakIteratorMode) == 4);
static_assert(sizeof(TextBreakIteratorBacking) == 16);
static_assert(alignof(TextBreakIteratorBacking) == 8);
static_assert(offsetof(TextBreakIteratorBacking, iterator) == 0);
static_assert(offsetof(TextBreakIteratorBacking, index) == 8);
static_assert(sizeof(TextBreakIterator) == 32);
static_assert(alignof(TextBreakIterator) == 8);
static_assert(offsetof(TextBreakIterator, backing) == 0);
static_assert(offsetof(TextBreakIterator, mode) == 16);
static_assert(offsetof(TextBreakIterator, locale) == 24);
static_assert(!std::is_trivially_copyable_v<TextBreakIterator> || sizeof(TextBreakIterator) == 32);

} // namespace Jsc::WtfAbi

extern "C" {

void APS5_VABI _ZN3WTF17TextBreakIteratorC1ENS_10StringViewENS0_4ModeERKNS_10AtomStringE(
    Jsc::WtfAbi::TextBreakIterator* self,
    Jsc::WtfAbi::StringView string,
    Jsc::WtfAbi::TextBreakIteratorMode mode,
    const Jsc::WtfAbi::AtomString* locale);
void APS5_VABI _ZN3WTF17TextBreakIteratorC2ENS_10StringViewENS0_4ModeERKNS_10AtomStringE(
    Jsc::WtfAbi::TextBreakIterator* self,
    Jsc::WtfAbi::StringView string,
    Jsc::WtfAbi::TextBreakIteratorMode mode,
    const Jsc::WtfAbi::AtomString* locale);

}
