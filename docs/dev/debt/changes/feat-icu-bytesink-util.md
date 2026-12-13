# libSceIcu

## add Functional

- [ByteSinkUtil](../../../core/libs/prx/libSceIcu/ByteSinkUtil.cpp) (libSceIcu) - the six `icu_68::ByteSinkUtil` exports (`appendChange` overloads, `appendCodePoint`, `appendTwoBytes`, `appendNonEmptyUnchanged`, and `appendUnchanged`) follow ICU 78.1 [bytesinkutil.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/bytesinkutil.cpp) and write into guest `ByteSink` objects via `Icu::AppendGuestSink`. Non-null `Edits*` pointers call `NotImplemented_nid_no_patch` until guest `Edits` support lands; invalid counts, code points, null sinks, or unreadable guest memory throw `std::invalid_argument` preserving `errno`. Unverified on a console. Closes when: compared with the console.
