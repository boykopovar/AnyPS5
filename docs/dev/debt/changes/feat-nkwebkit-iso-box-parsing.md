# libSceNKWebKit

## add Functional

- [ISO boxes](../../../core/libs/prx/libSceNKWebKit/src/IsoBoxParsing.cpp) (libSceNKWebKit) - not compared with a console module. `ISOBox`, `ISOFullBox` and `ISOWebVTTCue` follow 613.1.17 [ISOBox.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/iso/ISOBox.cpp) and its subclasses, for the names of the 3.20 list too. Below 9.00 a string box smaller than its header or with a payload of 4 GiB and more calls `GuestFault_nid_no_patch` (upstream reserves that memory and ends); a smaller payload beyond the view returns false. A `uuid` box calls it in every version (no 16-byte swap upstream). `DataView`, the optional of `peekBox` and the order of a cue's strings follow the title's version. From 9.00 a size beyond the view is cut and a too small string box ends the cue; a resizable buffer stops by name. Objects are checked once per call. Closes when: compared with a console module, and a cue's `iden` is an atom string from 9.00.

## remove `_ZN7WebCore10ISOFullBoxC1ERKS0_`

## remove `_ZN7WebCore10ISOFullBoxC1Ev`

## remove `_ZN7WebCore10ISOFullBoxC2ERKS0_`

## remove `_ZN7WebCore10ISOFullBoxC2Ev`

## remove `_ZN7WebCore12ISOWebVTTCue5parseERN3JSC8DataViewERj`

## remove `_ZN7WebCore12ISOWebVTTCueD0Ev`

## remove `_ZN7WebCore12ISOWebVTTCueD2Ev`

## remove `_ZN7WebCore6ISOBox4readERN3JSC8DataViewE`

## remove `_ZN7WebCore6ISOBoxC1ERKS0_`

## remove `_ZN7WebCore6ISOBoxC1Ev`

## remove `_ZN7WebCore6ISOBoxC2ERKS0_`

## remove `_ZN7WebCore6ISOBoxC2Ev`

## remove `_ZN7WebCore6ISOBoxD0Ev`

## remove `_ZN7WebCore6ISOBoxD1Ev`

## remove `_ZN7WebCore6ISOBoxD2Ev`
