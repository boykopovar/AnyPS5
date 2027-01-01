# libSceNpCommon

## add Unknown function info

- [sceNpAtomicCas32](../../../core/libs/prx/libSceNpCommon/Runtime.cpp) (libSceNpCommon) - not measured on a console: how `sceNpAtomicCas32`, `sceNpAtomicInc32` and `sceNpAtomicDec32` treat a counter that is not aligned to four bytes, and what a title process does, because the probe ran in a payload process with prototypes taken as assumed. Measured on firmware 11.60: a valid counter returns its old value, and a null, an unmapped, a no-access and a read-only counter fault with SIGSEGV in all three functions, also for a compare-and-swap that would not store. The host raises the guest fault for an unwritable counter and leaves a writable one as before.
