# libSceNpCommon

## add Unknown function info

- [sceNpAtomicCas32](../../../core/libs/prx/libSceNpCommon/Runtime.cpp) (libSceNpCommon) - not measured on a console: what `sceNpAtomicCas32`, `sceNpAtomicInc32` and `sceNpAtomicDec32` do for a counter pointer that is null, unmapped or read-only. The host now checks that the four bytes are writable before the atomic operation and, when they are not, leaves the counter untouched and returns 0; that value is a chosen one, not taken from firmware or an SDK header, and a console may fault instead. Readable and writable counters behave as before.
