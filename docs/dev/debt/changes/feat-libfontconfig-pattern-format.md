# libfontconfig

## change [Language sets and pattern core]

- [Language sets and pattern core](../../../core/libs/prx/libfontconfig/Objects.cpp) follow Fontconfig 2.15.0 except for the integer getter below, not a measured console module. The console Fontconfig version, opaque object layouts, allocation-failure behavior and compatibility with externally created objects are unverified. The guest uses the public LP64 `FcMatrix` and `FcValue` layouts; pattern and language-set handles belong to this adapter. Language names, built-in property types and Unicode 15.1 case-fold data are generated from the pinned Fontconfig submodule. Font discovery and configuration still throw.

## add Functional

- [Pattern formatting](../../../core/libs/prx/libfontconfig/src/PatternFormat.cpp) follows pinned [Fontconfig 2.15.0 fcformat.c](https://github.com/fontconfig/fontconfig/blob/72b9a48f57de6204d99ce1c217b5609ee92ece9b/src/fcformat.c) and its name, character-set, language-set and string helpers. The console version, signature and formatting behavior remain unmeasured. Only adapter-owned patterns and values are supported; foreign handles and inaccessible pointers are unverified. A null format throws instead of reproducing upstream's pointer fault. The five builtins operate on the supplied pattern without configuration or matching. Range and FreeType-face values cannot be inserted by the existing pattern adapter. Allocation-failure injection is untested.

## remove [Remaining callable exports]

## remove | `FcPatternFormat` | `zqe0Dw9BCpc` |
