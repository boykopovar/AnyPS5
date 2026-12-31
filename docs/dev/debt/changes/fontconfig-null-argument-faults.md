# libfontconfig

## change [Faulting arguments]

- [Faulting arguments](../../../core/libs/prx/libfontconfig/Objects.cpp) - a null, unreadable or unwritable argument that Fontconfig 2.15.0 dereferences calls `GuestFault_nid_no_patch`: patterns, language sets, object names, languages, matrices, object sets with entries, and outputs on a match. `FcFontRenderPrepare` throws through `NotImplemented_nid_no_patch` for the null patterns 2.15.0 only asserts against. `FcPatternReference(nullptr)` and `FcPatternDestroy(nullptr)` call `GuestFault_nid_no_patch`, because the firmware 13.42 disassembly in the review above dereferences both at `0x9f0` and `0x7e0` respectively. A readable pattern or language-set pointer this library did not return, or has freed, throws `std::invalid_argument`, where 2.15.0 would use whatever is stored there; not measured on a console.

## change [FcFontList, FcFontSetMatch, FcFontMatch, FcFontSort and FcConfigSubstitute]

- [FcFontList, FcFontSetMatch, FcFontMatch, FcFontSort and FcConfigSubstitute](../../../core/libs/prx/libfontconfig/Export.cpp) (libfontconfig) - not measured or disassembled on a console. They follow the public prototypes and Fontconfig 2.15.0's entry sequence run against this module's `FcInitBringUptoDate` and `FcConfigReference`: null font list, `FcResultNoMatch` with a null match or sort (the coverage output untouched), false substitution. Whether the console's copies call the same `FcConfigReference` is unverified. A non-null reference throws. A null result calls `GuestFault_nid_no_patch`, because 2.15.0 stores `FcResultNoMatch` through it after asserting against it; a null set array or pattern throws, because 2.15.0 only asserts against them and whether the console module keeps its assertions is unknown
