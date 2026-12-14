# libSceFreeTypeOt

## add Unknown function info

- [FT_ClassicKern_Validate and FT_ClassicKern_Free](../../../core/libs/prx/libSceFreeTypeOt/src/Library.cpp) (libSceFreeTypeOt) - identified in the PS5 3.20 inventory and aerolib under those names (NIDs `pO0sA7m+UKY` and `exDiYq9Q1GM`); prototypes follow the bundled FreeType `ftgxval.h`, unverified for the provider version. Both throw through `NotImplemented_nid_no_patch`: the bundled FreeType is built without `FT_CONFIG_OPTION_GX_VALIDATION`, so the host `FT_ClassicKern_*` implementations are unavailable, and guest ownership of the returned kern table is unmodelled. `libSceFreeTypeOl` exports the same two names and is not yet declared there.
