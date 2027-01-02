# libSceIcu

## remove `yc1XEzBopCw`

## remove `o9+yMOok2Zs`

## remove `sEKpfqARKPI`

## add Functional

- [UnicodeString UText provider](../../../core/libs/prx/libSceIcu/TextProviders.cpp) has no console ABI or behavior verification. `utext_openConstUnicodeString` and its provider follow ICU 68.2 [utext.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/utext.cpp#L2088-L2330) over the 64-byte LP64 `UnicodeString` layout. A deep clone throws `NotImplemented_nid_no_patch`, and so do the provider's `replace`, `copy` and owned-text `close`, which only a deep clone reaches: they need the `UnicodeString` copy constructor, destructor and mutators, which still throw. A null string with a successful status calls `GuestFault_nid_no_patch`; a null `UErrorCode` throws. Closes when: `UnicodeString` is implemented and the provider is compared with the console.
