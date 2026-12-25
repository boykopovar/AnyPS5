# libSceFreeTypeOt

## add Functional

- [`ft_validator_init`](../../../core/libs/prx/libSceFreeTypeOt/Export.cpp) (NID `2WLueaP8Qyc`) follows [FreeType 2.4.12](https://github.com/freetype/freetype/blob/cecf93ef90c660a8b0b45e5adbbfb5ea443fb6b9/src/base/ftobjs.c#L81-L91). It stores the two bounds and level and clears the error in the LP64 prefix, leaving the jump buffer untouched. The PS5 3.20 inventory identifies the export. The console ABI and behavior are unmeasured. A null or unwritable validator calls `GuestFault_nid_no_patch`: FreeType 2.4.11, the version the console reported in [#15865](https://github.com/boykopovar/AnyPS5/pull/15865), stores the four fields without a check ([ftobjs.c](https://github.com/freetype/freetype/blob/c6a66b49e64e9a21c013f23c867d238cf1aa98cb/src/base/ftobjs.c#L71-L81)).
