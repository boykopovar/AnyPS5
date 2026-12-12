# libSceAgcDriver

## add Functional

- [Sample counting per draw](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (libSceAgcDriver) - a draw adds to the occlusion counter only while `DB_COUNT_CONTROL` (context `0x001`) has a `ZPASS_ENABLE` bit set and `ZPASS_INCREMENT_DISABLE` clear. The register starts, and returns after `CLEAR_STATE`, at zero, the value of Linux's GFX10 clear-state table (`clearstate_gfx10.h`, `gfx10_SECT_CONTEXT_def_1`); the console's reset value is not measured. The public [register-default tables](../../../core/libs/prx/libSceAgc/Command/include/RegisterDefaultsData.hpp) write `0x11000100` (counting) and the internal ones `0x3` (not counting). The driver counts covered samples exactly, whatever `PERFECT_ZPASS_COUNTS` says. Without the GPU-side sample counter one query spans a batch, so a draw that leaves the counter off is still counted.
