# libSceAgc

## add Unknown function info

- [sceAgcSetNop](../../../core/libs/prx/libSceAgc/Patch/src/Nop.cpp) (libSceAgc) - the SDK prototype, optional end-pointer parameter, console return value, payload clearing (including `cmd[2..]`), and predicate handling remain unverified. In all 117 direct PPSA38500 calls, `rdi` points to an empty 5-dword `COND_EXEC`, `rsi` holds its end, and `rax` is unused. Non-empty ranges call `sceAgcCondExecPatchSetEnd` or `sceAgcAsyncCondExecPatchSetEnd` with the same registers. This implementation returns 0 and rewrites `cmd[0]` as a same-size type-3 NOP (`0xffff1000` for 1 dword, opcode `0x10` up to `0x4000` dwords), keeping bit 0. For multi-dword packets, it clears `cmd[1]` to `0` to prevent `0x68750000..0x6875ffff` from being interpreted as typed user-data or legacy flip markers. Null, misaligned, unreadable or unwritable pointers, non-type-3 headers, and 16,385-dword packets throw
