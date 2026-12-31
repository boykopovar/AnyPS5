# libfontconfig

## add Functional

- [Pattern and configuration query guest pointer checks](../../../core/libs/prx/libfontconfig/Objects.cpp) (libfontconfig) - `FcPatternGet`, `FcPatternGetInteger`, `FcPatternGetBool`, `FcPatternGetString`, `FcPatternGetFTFace`, `FcPatternGetMatrix`, `FcPatternGetCharSet`, `FcPatternGetLangSet`, `FcPatternAddMatrix`, `FcFontSetMatch`, `FcFontMatch`, and `FcFontSort` transfer guest `FcValue`, scalar/pointer outputs, `FcMatrix` inputs, and `FcResult` outputs through `GuestCopyIn_nid_no_patch` and `GuestCopyOut_nid_no_patch` while preserving `errno`, calling `GuestFault_nid_no_patch` for invalid or unwritable pointers (`NotImplemented_nid_no_patch` in the last three); console behavior on faulted pointers is unverified.
