# libSceJson2

## change [sce::Json::Value legacy mismatch map]

- [sce::Json::Value legacy mismatch map](../../../core/libs/prx/libSceJson2/Export.cpp) - legacy special-float/element registration and libc allocation exceptions remain incomplete. Map registration, lookup, copying and destruction follow `0x3b00`, `0x7230`, `0x22b0`, `0x1e40` and `0x1810`: a parsed root must already own auxiliary metadata; a shared 24-byte map header uses the supplied allocator, while its sentinel and entries use libc new/delete. Copies propagate callback records independently of auxiliary ownership. Empty map storage survives until termination; a value destroyed after `terminate` released the map erases nothing. Local SDK 5 tests cover replacement, null handlers, parent dispatch, null-recovery ordering, swap temporary cleanup, tree balance, erasure and both allocator domains. Sentinel/entry allocation exceptions and retry follow the reference contracts below; broader exception paths remain unverified.
