# libc

## change [sceLibcBacktraceGetBufferSize, sceLibcBacktraceSelf](../../../core/libs/prx/libc/src/Backtrace.cpp)

- [sceLibcBacktraceGetBufferSize, sceLibcBacktraceSelf](../../../core/libs/prx/libc/src/Backtrace.cpp) (libc) - not measured on a console. The record layout (next pointer, u32 offset, name at +0x10, zero u32 at +0xC, names padded to 8 bytes) and the result 1 for a null buffer or output follow the `libc.prx` bundled with PPSA04264 v01.011.001; that module merges frames outside any loaded module into one record with offset 0 and an empty name, which these skip. Module names drop the `.guest.prx` suffix, so their case may differ. Linux and macOS use `backtrace` and `dladdr`; Windows uses `_Unwind_Backtrace` and stops at a frame without `.ehmeta` or `.ehfram` tables whose PE unwind data has a handler, still returning 0; Emscripten sizes its trace from a first `emscripten_get_callstack` call, drops the two innermost entries and keeps entries with a `0x` offset, writing an empty module name. An unwritable non-null guest output throws `invalid_argument`; the console response is unmeasured

## add Functional

- [GuestCopyIn_nid_no_patch, GuestCopyOut_nid_no_patch](../../../core/libs/prx/libc/src/General.cpp) (libc) - on a host that defines none of `_WIN32`, `__linux__` or `__APPLE__` the two copies are the plain `std::memcpy` of the region the null and overflow checks already accepted, because such a host (Emscripten) has one flat guest-visible memory and no per-page host mapping to query. A zero `bytes` still returns true before those checks. `GuestReadable_nid_no_patch` and `GuestWritable_nid_no_patch` still throw there. Not measured on a console.
