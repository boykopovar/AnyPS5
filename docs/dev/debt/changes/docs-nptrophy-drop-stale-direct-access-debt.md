# libSceNpTrophy

## change still accesses its input and output directly.

- [sceNpTrophyNumInfoGetTotal, sceNpTrophyGroupArrayGetNum, sceNpTrophySetInfoGetTrophyNum, sceNpTrophySetInfoGetTrophyFlagArray and sceNpTrophyConfigHasGroupFeature](../../../core/libs/prx/libSceNpTrophy/Export.cpp) (libSceNpTrophy) - read only their arguments in firmware 13.42 ([disassembly, the first four also run natively](https://github.com/boykopovar/AnyPS5/pull/12957#issuecomment-6507951946)): the wrapping sum of four counts, the set bits of the first group word, the set bits of the four 16-byte trophy flag arrays and their OR into a 16-byte output, and bit 0 of the config byte at +0x90 (0 for a null config). The flag-array call returns the set bits of its output, 0 to 128 ([run and read](https://github.com/boykopovar/AnyPS5/pull/13005#issuecomment-6510415052))

## remove The other four fault on null as the module does.
