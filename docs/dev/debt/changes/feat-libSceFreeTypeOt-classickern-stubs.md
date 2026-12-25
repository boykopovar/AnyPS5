# libSceFreeTypeOt

## add Unknown function info

- [FT_ClassicKern_Validate and FT_ClassicKern_Free](../../../core/libs/prx/libSceFreeTypeOt/ForwardExports.cpp) (libSceFreeTypeOt) - identified in the PS5 3.20 inventory and aerolib under those names (NIDs `pO0sA7m+UKY` and `exDiYq9Q1GM`); prototypes follow the bundled FreeType `ftgxval.h`, unverified for the provider version. Implemented in libSceFreeType over the bundled FreeType; validation registers the gxvalid module on the face's library on first use (bundled builds only), leaving library defaults unchanged. The kern table is allocated and freed through the face memory like the host, and validation surfaces `Unimplemented_Feature` when the gxvalid service is unavailable (e.g. system FreeType builds). `libSceFreeTypeOl` declares and forwards the matching exports through `libSceFreeType`.
