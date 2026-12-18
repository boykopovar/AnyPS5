# libSceJsc

## add Functional

- [WTF::TextBreakIterator](../../../core/libs/prx/libSceJsc/src/TextBreakIterator.cpp) (libSceJsc) - not compared with a console module; the console WTF version and layout are unverified. Follows pinned [TextBreakIterator.cpp](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WTF/wtf/text/TextBreakIterator.cpp#L69-L77), [TextBreakIterator.h](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WTF/wtf/text/TextBreakIterator.h#L56-L120), [TextBreakIteratorICU.h](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WTF/wtf/text/icu/TextBreakIteratorICU.h#L42-L108) and [UTextProviderLatin1.cpp](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WTF/wtf/text/icu/UTextProviderLatin1.cpp#L47-L234) on the 32-byte layout (`Variant<TextBreakIteratorICU, NullTextBreakIterator>` at 0, `Mode` at 16, `AtomString` at 24). `Line` opens an ICU `UBRK_LINE` iterator and `Caret` and `Delete` open `UBRK_CHARACTER`; 8-bit `StringView` uses a Latin-1 `UText` provider and 16-bit uses UTF-16 directly. Null or unwritable `self`, null or unreadable `locale`, invalid `Mode`, nonzero length with null characters, or ICU open failure throw. Closes when: compared with a console module.

## remove | `_ZN3WTF17TextBreakIteratorC1ENS_10StringViewENS0_4ModeERKNS_10AtomStringE` | `E0+yxDU5iW8` |

## remove | `_ZN3WTF17TextBreakIteratorC2ENS_10StringViewENS0_4ModeERKNS_10AtomStringE` | `Up0zYyxuRLQ` |
