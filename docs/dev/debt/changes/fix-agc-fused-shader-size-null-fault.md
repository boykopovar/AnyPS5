# libSceAgc

## change The firmware dereferences null pointers

- [sceAgcGetFusedShaderSize](../../../core/libs/prx/libSceAgc/Misc/src/ShaderFusion.cpp) (libSceAgc) - follows the firmware body (read from disassembly, not measured on a console): it checks the halves and writes `back->num_sh_registers * 8` and a 32-bit alignment of 4 itself, without the geometry layout `sceAgcGetFusedShaderSize_0080` computes. The firmware dereferences null pointers, so a null front or back half, or a null output with valid halves, calls `GuestFault_nid_no_patch`; a null output with invalid halves still returns `0x8a6c0008` without being written. Not measured: whether the firmware reads a null back half when the front half's type alone already makes the pair invalid; here a null half faults before either type is checked.
