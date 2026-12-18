# libSceNKWebKit

## add Unknown function info

- [WTF::AtomStringTable destructors](../../../core/libs/prx/libSceNKWebKit/src/AtomStringTable.cpp) (libSceNKWebKit) - console ABI and layout are unverified. The 8-byte `AtomStringTable` (`HashSet<PackedPtr<StringImpl>>`), 6-byte `PackedPtr<StringImpl>` with 48-bit effective address sign extension, and 16-byte `HashTable` metadata header follow [AtomStringTable.h](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/text/AtomStringTable.h), [AtomStringTable.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/text/AtomStringTable.cpp), `Packed.h`, `HashTable.h` and `PlatformHave.h` (`static_assert`), clearing `StringImpl` bit 4 (`s_hashFlagStringKindIsAtom`) on live entries when `keyCount` is nonzero and freeing the table via `fastFree`. Null pointers, unreadable/unwritable guest storage, static or symbol entries and size overflow throw `std::invalid_argument` or `std::length_error`. Closes when: compared with a console module.

## remove `_ZN3WTF15AtomStringTableD1Ev`

## remove `_ZN3WTF15AtomStringTableD2Ev`
