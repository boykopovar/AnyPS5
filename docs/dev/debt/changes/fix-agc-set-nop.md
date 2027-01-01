# libSceAgc

## add Unknown function info

- [sceAgcSetNop](../../../core/libs/prx/libSceAgc/Patch/src/Nop.cpp) (libSceAgc) - no SDK prototype or console measurement is known. At all 117 direct call sites in PPSA38500, the caller passes the start of an emitted 5-dword COND_EXEC packet in `rdi` when its range is empty (calling `sceAgcCondExecPatchSetEnd` or `sceAgcAsyncCondExecPatchSetEnd` with the same registers otherwise), leaves the end pointer in `rsi`, and does not read `rax`. Whether a second end-pointer parameter exists, what the console returns (0 is returned here, like the other patch exports), whether payload words are cleared or left in place, and whether the predicate bit is kept are unverified. Only `cmd[0]` is rewritten to a type-3 NOP of the packet's size (`0xffff1000` for 1 dword, opcode `0x10` up to `0x4000` dwords) keeping bit 0; null, misaligned, unreadable or unwritable pointers, non-type-3 headers, and 16,385-dword packets throw
