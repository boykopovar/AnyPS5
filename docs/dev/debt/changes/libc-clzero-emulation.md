# libc

## add Unknown function info

- [clzero::Emulate](../../../core/libs/prx/libc/src/specifics/windows/ClzeroEmulation.hpp) (libc) zeroes the 64-byte aligned line containing rax and advances Rip past the instruction, per the AMD64 architecture manual encoding 0F 01 FC; the vectored handler is a host fallback for runtime-generated code the static conversion cannot cover, and its console fault behaviour for unwritable or misaligned-crossing lines is unverified. Only CLZERO is emulated; other AMD-only instructions in runtime-generated code still fault.
