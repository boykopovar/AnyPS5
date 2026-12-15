# libSceFreeTypeOt

## remove The 136 `sceFreeTypeOtUnknown_*_nid_no_patch` exports

## change The import-resolution helpers in [Export.cpp]

- The import-resolution helpers in [Export.cpp](../../../core/libs/prx/libSceFreeTypeOt/Export.cpp) retain the PS5 3.20 NIDs from [PS5-3.20_Libs](https://github.com/DNNDHH/PS5-3.20_Libs) under their identified names. Their provider-specific prototypes and behavior are unverified. Each uses the no-parameter import-resolution convention and throws through `NotImplemented_nid_no_patch`; these declarations make no ABI or behavior claim.

## add Unknown function info

- [FT_OpenType_Validate, FT_OpenType_Free, FT_TrueTypeGX_Validate and FT_TrueTypeGX_Free](../../../core/libs/prx/libSceFreeTypeOt/ForwardExports.cpp) (libSceFreeTypeOt, `g8eLxL9VAhU`, `C-PpdS5zris`, `4+SScYDT5Pg`, `4xG87W9dTSg`) - prototypes follow the bundled `ftotval.h` and `ftgxval.h`, unverified for the provider. Implemented in libSceFreeType over the bundled FreeType 2.15.0, whose validators also accept GSUB and GPOS 1.1, GDEF 1.2 and 1.3 and BASE 1.1 tables that 2.4.11 rejects; no result is compared with a console. Validation registers otvalid or gxvalid on the face's library on first use (bundled builds only); whether the provider's libraries have them without the libSceFreeTypeOl add-module calls is unverified. An unwritable output or table array faults after the tables are freed. On 64-bit MinGW a rejected table leaves through `ft_longjmp`, which crashed in about one run in five in [#10897](https://github.com/boykopovar/AnyPS5/pull/10897); not re-measured.
