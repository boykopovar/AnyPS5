# libfontconfig

## add Functional

- [Pattern string, object-set and format guest pointer checks](../../../core/libs/prx/libfontconfig/Objects.cpp) (libfontconfig) - Console behavior on faulted guest pointers is unverified. `FcLangSetAdd`, `FcLangSetHasLang`, `FcPatternFilter`, `FcPatternDel`, `FcPatternRemove`, `FcPatternGet*`, `FcPatternAdd*`, and `FcPatternFormat` copy guest C-strings and `FcObjectSet` headers and entry pointers through `GuestCopyIn_nid_no_patch` while preserving `errno`, calling `GuestFault_nid_no_patch` for invalid pointers and null-backed object sets, which Fontconfig 2.15.0 reads unchecked. A negative object count filters to an empty pattern, as its loop never runs.
