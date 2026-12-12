# libSceFont

## add Functional

- [Arabic layout](../../../core/libs/prx/libSceFont/src/Text.cpp): console cluster boundaries, mixed-direction spacing and diacritic placement are unverified. On Windows the host uses system ICU for strings containing basic Arabic letters, with one logical slot per input character and an invisible slot for the consumed alef in a lam-alef ligature. Supplementary symbols participate as neutral objects. Other platforms and hosts without the required ICU functions retain the existing text path. Cached visual selections, including the full line, are limited to twice the parser character limit.
