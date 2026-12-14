# libSceAgcDriver

## add Alpha-to-coverage with the enable bit clear

- [An alpha-to-mask register with its enable bit clear](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (AGC driver) - `DB_ALPHA_TO_MASK` with bit 0 clear is alpha-to-coverage off however its quad offset and a2m ramp bits are set, so any such word is accepted and the ramp attributes it names are inert; the checks on those attributes therefore apply only to a word with bit 0 set. Gran Turismo 7 (PPSA01317) renders a depth-only draw with `0x16c00` while it loads its Music Rally entry, and a race-loading draw with `0x16c01` (bit 16 `OFFSET_ROUND` and a ramp of `0x6c`) still throws, a value whose console coverage remains unmeasured.
