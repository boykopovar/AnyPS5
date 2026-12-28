# libSceIcu

## add Functional

- [BytesTrie](../../../core/libs/prx/libSceIcu/BytesTrie.cpp) (libSceIcu) - 24 exports, including `BytesTrie::Iterator::operator=`, have no console ABI or behavior verification. The object layouts and behavior follow ICU 68.2's [bytestrie.h](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unicode/bytestrie.h) and [bytestrie.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/bytestrie.cpp). Two effects of that source are kept: text given to `next(const char*, int32_t)` is compared as signed bytes, so a byte above 0x7f never matches, and the unique value search does not compare the halves of a branch of more than 5 bytes. A trie, object or text that cannot be read or written throws, and malformed trie data is followed as ICU does. Closes when: compared with the console.
