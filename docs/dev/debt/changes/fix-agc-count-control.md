# libSceAgcDriver

## add Functional

- [Sample counting per draw](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (libSceAgcDriver) - a draw adds to the occlusion counter only while `DB_COUNT_CONTROL` (context `0x001`) has a `ZPASS_ENABLE` bit set and `ZPASS_INCREMENT_DISABLE` clear. The register starts, and returns after `CLEAR_STATE`, at zero, the value of Linux's GFX10 clear-state table (`clearstate_gfx10.h`, `gfx10_SECT_CONTEXT_def_1`); the console's reset value is not measured. The public [register-default tables](../../../core/libs/prx/libSceAgc/Command/include/RegisterDefaultsData.hpp) write `0x11000100` (counting) and the internal ones `0x3` (not counting). The driver counts covered samples exactly, whatever `PERFECT_ZPASS_COUNTS` says. Without the GPU-side sample counter one query spans a batch, so a draw that leaves the counter off is still counted.

## change [CONTEXT_REG_RMW]

- [CONTEXT_REG_RMW](../../../core/libs/prx/libSceAgcDriver/Execution/src/Pm4.cpp) (libSceAgcDriver, opcode 0x51) throws `CONTEXT_REG_RMW register has no known value` for a context register the queue holds no value for, since the result keeps the old value's unmasked bits. Of the registers PAL c5e80007 modifies with this packet, `CB_COLORn_INFO`, `DB_RENDER_OVERRIDE`, `DB_Z_INFO` and `DB_COUNT_CONTROL` (0x001) have a starting and `CLEAR_STATE` value in the model; `CB_COLORn_DCC_CONTROL` (0x31e + 0xf * n) and `DB_RESERVED_REG_2` (0x00f) have none, so an RMW of one of them throws until the queue writes it. Their console reset values have not been measured.
