# libSceAgc

## change [sceAgcGetGsOversubscription]

- [sceAgcGetGsOversubscription](../../../core/libs/prx/libSceAgc/Shader/src/GsOversubscription.cpp) (libSceAgc) - signature and occupancy formula (base and expanded vertex/export capacities, budget shift, `GE_PC_ALLOC` / `SPI_SHADER_PGM_RSRC4_GS` encoding) follow KytyPS5 only, no result computed from a shader is confirmed on hardware or a title. A PS5 (firmware 11.60, payload process) returned 0 for a null shader and wrote the same two values as here: 0 and 0 for budget 0 (three runs), 0x7FF and 0x7F0000 for budget 0xFFFFFFFF (one run). Both register offsets were 0x10000000 there, 0x260 and 0x081 here; why is unknown. A null or 0x10 `regs`, and a null shader with budget 0x10000, raised SIGSEGV there (two runs) and fault here. A negative or NaN factor that gives a negative target, a missing GS context register or a zero `GE_MAX_OUTPUT_PER_SUBGROUP` throws
