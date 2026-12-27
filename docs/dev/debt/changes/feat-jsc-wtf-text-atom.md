# libSceJsc

## add Functional

- [WTF::AtomStringImpl::add(const LChar*) and add(const UChar*)](../../../core/libs/prx/libSceJsc/src/WtfAtomString.cpp) (libSceJsc) - not compared with a console module; the PS5 11.x tree lacks these overloads. They follow pinned [AtomStringImpl.cpp](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WTF/wtf/text/AtomStringImpl.cpp#L92-L239): equal 8-bit or 16-bit text returns the same `StringImpl`, its reference count raised by 2. A new one is allocated by libSceNKWebKit `fastMalloc`, 8-bit if all units are Latin-1, with the [StringHasher](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WTF/wtf/text/StringHasher.h#L246-L330) hash above the 8 flag bits and the atom flag. The table is per thread, as WTF `Thread` keeps it, and clears its atom flags at thread exit; no VM table replaces it. Empty text throws: `StringImpl::s_emptyAtomString` is not provided. Closes when: compared with a console module.

- [WTF atom string table](../../../core/libs/prx/libSceJsc/src/WtfAtomString.cpp) (libSceJsc) - atoms are never removed: WebKit removes one through [AtomStringImpl::remove](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WTF/wtf/text/AtomStringImpl.cpp#L465-L474) when guest code drops the last reference and `StringImpl::destroy` runs, but libSceJsc exports no `destroy`, and libSceNKWebKit's throws for a string with the atom flag, so a live thread's atoms are never freed. A `destroy` that freed one without removing it would leave a dangling entry here. Whether libSceJsc and libSceNKWebKit share one table on the console is unverified; the libSceNKWebKit atom exports still throw. Closes when: `StringImpl::destroy` removes atoms from this table.

- [WTF::Persistence::Coder<AtomString>::decode](../../../core/libs/prx/libSceJsc/src/WtfAtomString.cpp) (libSceJsc) - not compared with a console module; the `Optional<AtomString>` layout (flag at byte 0, pointer at byte 8, returned through the hidden result pointer) is unverified. It follows pinned [PersistentCoders.cpp](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WTF/wtf/persistence/PersistentCoders.cpp#L40-L49): it decodes with the `Coder<String>` model and adds the result as [addSlowCase](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WTF/wtf/text/AtomStringImpl.cpp#L409-L433) does. An equal atom takes the reference and the decoded string is freed; otherwise the decoded string, of either width, becomes the atom. A null string gives an engaged null atom, a short buffer an empty result. An empty string throws, as the static empty atom is not provided.

## remove | `_ZN3WTF11Persistence5CoderINS_10AtomStringEE6decodeERNS0_7DecoderE` | `4dtPhcCb76Y` |

## remove | `_ZN3WTF14AtomStringImpl3addEPKDs` | `CbzhOF12EMk` |

## remove | `_ZN3WTF14AtomStringImpl3addEPKh` | `HykcoTLLx5o` |
