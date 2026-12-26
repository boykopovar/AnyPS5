# libc

## add Functional

- [__gxx_personality_v0 and __gcc_personality_v0](../../../core/libs/prx/libc/src/exception/Personality.cpp) (libc) - validate unwind action flag combinations, null exception pointers, missing type tables for positive/negative action filters, and non-terminating action chains (4096-step bound), returning the phase-specific fatal code. Because `_Unwind_Context` supplies `lsda` without a byte extent, LSDA header, call-site, type-table, and action-record operand readers (`Sleb`, `Uleb`, `Encoded`) remain unbounded and rely on valid guest memory rather than checked bounds. Closes when: LSDA decoding is bounded by mapped module section extents or checked guest reads
