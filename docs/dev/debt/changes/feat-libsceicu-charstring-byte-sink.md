# libSceIcu

## add Functional

- [CharStringByteSink objects](../../../core/libs/prx/libSceIcu/CharStringByteSinkObject.cpp) build `icu::CharStringByteSink` in the guest's ICU 68.2 layout (16 bytes) with the ICU 68.2 virtual table, which has no RTTI record, and append to the guest's `CharString` (64 bytes) the way 68.2's `CharString::append`, `getAppendBuffer` and `ensureCapacity` do, with buffers from `uprv_malloc`. `ByteSinkUtil::appendTwoBytes` calls the sink's own `Append`. The `CharString`, `MaybeStackArray` and `ByteSink` exports themselves still throw, `ByteSink::Flush` in the sink's virtual table included. Unverified on a console. Closes when: compared with the console.
