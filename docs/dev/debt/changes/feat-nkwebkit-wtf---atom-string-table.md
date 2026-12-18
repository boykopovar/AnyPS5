# libSceNKWebKit

## add Unknown function info

- [WTF::AtomStringTable destructors](../../../core/libs/prx/libSceNKWebKit/src/AtomStringTable.cpp) (libSceNKWebKit) - console ABI and layout are unverified; follows [AtomStringTable.h](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/text/AtomStringTable.h), [AtomStringTable.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/text/AtomStringTable.cpp), `Packed.h` and `HashTable.h` (8-byte table, 6-byte 48-bit sign-extended `PackedPtr`, 16-byte metadata, `tableSize <= 1u << 31`, `keyCount <= tableSize`, clears `StringImpl` bit 4, frees via `fastFree`). Bad inputs, header/metadata mismatches, static/symbol entries and inaccessible guest storage throw `std::invalid_argument` or `std::length_error`. Closes when: compared with a console module.

## remove `_ZN3WTF15AtomStringTableD1Ev`

## remove `_ZN3WTF15AtomStringTableD2Ev`
