# libSceIcu

## add Functional

- [Implement uprv_itou integer formatting](../../../core/libs/prx/libSceIcu/LegacyExports.cpp) uses the bundled [ICU 78.1](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/ustrfmt.cpp). Radices outside 2 through 36, capacities below one and minimum widths larger than capacity throw because their console behavior is unknown. The guest ABI and results have not been compared with the console. Closes when: verified on PS5.
