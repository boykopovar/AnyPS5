# libSceLibcInternal

## add Functional

- [`std::ios_base::clear(iostate, bool)`](../../../core/libs/prx/libSceLibcInternal/IosBase.cpp) (libSceLibcInternal, NID `QXJCcrXoqpU`) masks the requested state with Dinkumware `_Statmask` (`0x17`), validates guest read/write access on `exceptions` and `state` before mutating the stream, reraises the active exception via `__cxa_rethrow_nid_no_patch` when `reraise` is true, and throws `std::ios_base::failure` via `_ZNKSt8ios_base7failure8_DoraiseEv_nid_postfix` with `iostream_category` when `(state & exceptions) != 0`.
