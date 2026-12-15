# libSceFont

## add Functional

- [Arabic layout](../../../core/libs/prx/libSceFont/src/Text.cpp): console cluster boundaries, mixed-direction spacing and diacritic placement are unverified. The host uses the bundled ICU library for strings containing basic Arabic letters, with one logical slot per input character and an invisible slot for the consumed alef in a lam-alef ligature. Supplementary symbols participate as neutral objects. Distinct selections that cannot reuse the full visual buffer retain their own glyph storage in the string’s `FontMemory` until the string is destroyed, so memory usage grows with the total length of those selections.
