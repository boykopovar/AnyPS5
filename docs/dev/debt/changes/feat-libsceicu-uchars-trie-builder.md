# libSceIcu

## add Functional

- [UCharsTrieBuilder objects](../../../core/libs/prx/libSceIcu/UCharsTrieBuilderObject.cpp) build `icu::StringTrieBuilder`, `icu::UCharsTrieBuilder`, their nodes and the built `UCharsTrie` in the guest's ICU 68.2 layout with ICU 68.2 virtual tables, which have no RTTI records; node `operator==` takes two nodes for the same class when they share a vtable or a non-null `type_info` pointer in it. The `strings` member keeps the 68.2 `UnicodeString` fields but no vtable pointer and is grown by the builder itself. Elements are sorted on the host. When `uhash_puti` fails, a node is deleted once, where 68.2 deletes it twice. Branch splits deeper than 14 levels, branch lists outside 2 to 5 units and capacity overflows throw or report a memory error, where 68.2 overruns arrays or integers. `buildUnicodeString` still throws, it needs `UnicodeString::setTo`. Unverified on a console. Closes when: compared with the console.
