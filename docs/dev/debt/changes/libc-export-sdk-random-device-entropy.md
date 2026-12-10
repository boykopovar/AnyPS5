# libSceLibcInternal

## remove `_ZSt22_Random_device_entropyv`

# libc

## add Unknown function info

- [Random-device entropy](../../../core/libs/prx/libc/src/RuntimeSupport.cpp) (`mDIHE-aaRaI`, `std::_Random_device_entropy()`) reports positive double zero without requesting random bytes, matching the title-shipped SDK modules examined in [#21521](https://github.com/boykopovar/AnyPS5/pull/21521). Stray (PPSA02101) imports it from `libc.prx` without supplying that module, as reported in [#22713](https://github.com/boykopovar/AnyPS5/discussions/22713) and [the import-fix commit](https://github.com/simnJS/AnyPS5/commit/1ef83853428bb06ca82343e1e9492dcf483da5d7). Other SDK variants and a retail run with this change remain unverified.
