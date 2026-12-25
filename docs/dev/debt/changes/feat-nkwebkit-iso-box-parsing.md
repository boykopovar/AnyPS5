# libSceNKWebKit

## add Functional

- [ISO boxes](../../../core/libs/prx/libSceNKWebKit/src/IsoBoxParsing.cpp) (libSceNKWebKit) - not compared with a console module. Constructors, destructors, `read`, `peekBox` and `parse` of `ISOBox`, `ISOFullBox` and `ISOWebVTTCue` follow 613.1.17 [ISOBox.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/iso/ISOBox.cpp) and its subclasses, for the names of the 3.20 list too. The `DataView` they read has the form of the title's version, and so have the optional of `peekBox` and the order of the five strings of a cue. From 9.00 a size beyond the end of the view is cut; `id` should be an atom string there; a resizable buffer stops by name. A `uuid` box calls `GuestFault_nid_no_patch`, where upstream has no 16-byte swap, and before 9.00 so does a string box smaller than its header (an impossible allocation upstream); from 9.00 it ends the cue. Objects are checked once per call. Closes when: compared with a console module.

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
