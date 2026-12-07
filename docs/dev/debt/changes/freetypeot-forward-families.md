# libSceFreeTypeOt

## add Unknown function info

- [FT_Alloc, FT_Free, FT_Get_PS_Font_Info, FT_Get_PS_Font_Private and FT_Get_PS_Font_Value](../../../core/libs/prx/libSceFreeTypeOt/ForwardExports.cpp) (`Uw+BZJpflxk`, `fHMsRluEMfI`, `JQyLCevN3aM`, `+yNEa4OFH1M`, `Ik17GQynFpw`) resolve to the libSceFreeType wrappers like the module's other forwarded exports, so the provider's prototypes are assumed to be FreeType's public ones, unverified for the provider's version. Results, limits and throws are those of [the libSceFreeType wrappers](libSceFreeType.md) over the bundled FreeType 2.15.0, not of the provider's 2.4.11-2.4.12 code, and are not compared with a console. The allocator thunks complete the set alongside the already-forwarded FT_QAlloc, FT_QRealloc and FT_Realloc.
