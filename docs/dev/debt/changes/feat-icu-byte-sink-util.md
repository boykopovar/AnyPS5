# libSceIcu

## add Functional

- [ByteSinkUtil](../../../core/libs/prx/libSceIcu/ByteSinkUtil.cpp) bridges six [ICU 68.2](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/bytesinkutil.cpp) exports to [ICU 78.1](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/bytesinkutil.cpp). Calls requiring guest `Edits`, invalid scalar values, malformed UTF-16, values outside U+0080..U+07FF for `appendTwoBytes`, nonpositive lengths for `appendNonEmptyUnchanged` and invalid buffer capacities throw `NotImplemented`. Unreadable status, UTF-16 input, sink or vtable slots, non-executable callbacks, null buffers and unwritable output or changed status raise `GuestFault`. UTF-16 input is copied before callbacks. Unchanged bytes pass directly to the guest sink. Console behavior is unmeasured.
