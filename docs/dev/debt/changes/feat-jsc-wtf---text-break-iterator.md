# libSceJsc

## add Functional

- [WTF::TextBreakIterator](../../../core/libs/prx/libSceJsc/src/TextBreakIterator.cpp) (libSceJsc) - not compared with a console module; console WTF version, 32-byte layout (`Variant<TextBreakIteratorICU, NullTextBreakIterator>` at 0, `Mode` at 16, `AtomString` at 24), and `StringView` error cases are unverified. Follows pinned [TextBreakIterator.cpp](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WTF/wtf/text/TextBreakIterator.cpp#L69-L77) and [UTextProviderLatin1.cpp](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WTF/wtf/text/icu/UTextProviderLatin1.cpp#L47-L234): `Line` uses `UBRK_LINE` and `Caret`/`Delete` use `UBRK_CHARACTER`, with a Latin-1 `UText` provider for 8-bit and direct UTF-16 for 16-bit. Null/unwritable `self`, null/unreadable `locale`, invalid `Mode`, unreadable text span, or ICU failure throw. Closes when: compared with a console module.

## remove | `_ZN3WTF17TextBreakIteratorC1ENS_10StringViewENS0_4ModeERKNS_10AtomStringE` | `E0+yxDU5iW8` |

## remove | `_ZN3WTF17TextBreakIteratorC2ENS_10StringViewENS0_4ModeERKNS_10AtomStringE` | `Up0zYyxuRLQ` |
