# libSceIcu

## remove `yc1XEzBopCw`

## remove `o9+yMOok2Zs`

## remove `sEKpfqARKPI`

## add Functional

- [UText providers](../../../core/libs/prx/libSceIcu/TextProviders.cpp) have no console ABI or behavior verification. `utext_setup`, `utext_openUChars`, `utext_openConstUnicodeString` and their `const UChar*` and `UnicodeString` providers follow ICU 68.2 [utext.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/utext.cpp) over the 144-byte `UText` of [Text.cpp](../../../core/libs/prx/libSceIcu/Text.cpp) and the 64-byte `UnicodeString` of [UnicodeString.cpp](../../../core/libs/prx/libSceIcu/UnicodeString.cpp). A heap `UText` comes from `uprv_malloc` with its extra space at byte 144, the `ExtendedUText` offset under a 16-byte `max_align_t`. `utext_close` still throws, so these texts are not closed through it. A null text, string or provider table that ICU dereferences throws `std::invalid_argument`, and a null `UErrorCode` throws `NotImplemented_nid_no_patch`. Closes when: compared with the console.

## change [Trie2 access and serialization]

- [Trie2 access and serialization](../../../core/libs/prx/libSceIcu/Trie2.cpp) have no console behavior or ABI verification. Frozen and mutable lookup, lead-surrogate lookup, UTF-8 index helpers, dummy tries, binary opening, closing and serialization follow ICU 68.2 `utrie2.cpp`, `utrie2.h` and `utrie2_impl.h`, with the LP64 UTrie2 and UNewTrie2 layouts asserted. Serialized index and data words are read through byte copies. Accessed null pointers, invalid internal array accesses and overflowing arithmetic throw `std::invalid_argument` instead of reproducing undefined behavior. `utrie2_enum` and `utrie2_enumForLeadSurrogate` remain stubs pending exact callback traversal; `utrie2_swap` and `utrie_swapAnyVersion` remain stubs pending the data swapper and version-specific swapping implementations. Closes when: compared with the console.
