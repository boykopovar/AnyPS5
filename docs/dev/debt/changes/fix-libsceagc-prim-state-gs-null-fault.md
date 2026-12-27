# libSceAgc

## change [sceAgcCreatePrimState]

- [sceAgcCreatePrimState](../../../core/libs/prx/libSceAgc/Shader/src/PrimState.cpp) (libSceAgc) - `ge_user_vgpr_en` is written at whatever offset the shader header stores, as the SPRX does according to [OpenAGC](https://github.com/OpenAGC/OpenAGC/blob/3c7e8072f0d7684e930454794fd5c02056946d73/src/game_compat.c#L1181-L1252), which copies all four specials verbatim. PPSA99039, PPSA99505, PPSA99515 and PPSA99997 build headers with it at 0x25c (`GE_USER_VGPR1`), value 0, and run on the console; the driver reads neither register. `ge_cntl`, `vgt_shader_stages_en` and a used `vgt_gs_out_prim_type` at another offset throw, because the driver reads them there. A PS5 (firmware 11.60, payload process, two runs, `hs` null) raised SIGSEGV for a null or 0x10 `gs` with an output array, as here, after writing register offsets; here nothing is written. An unreadable `hs` or special register block is not measured and throws
