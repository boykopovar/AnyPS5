# libSceFreeTypeOt

## add Functional

- [sceFreeTypeOtGlyphSlotOwnBitmap](../../../core/libs/prx/libSceFreeTypeOt/src/Bitmap.cpp) uses the host FreeType ownership flag for bitmap slots published by a registered library. The slot must belong to the live face and its bitmap must still match the host. Mismatched registrations and replaced records throw. The [2.4.11 ownership rule](https://github.com/freetype/freetype/blob/c6a66b49e64e9a21c013f23c867d238cf1aa98cb/src/base/ftbitmap.c#L621-L640) copies a borrowed bitmap once. Console behavior is unverified. When neither address is registered, the caller must supply live Ot slot-internal and library records with valid memory callbacks for any required allocation. This path preserves errno on guest copies, rolls back failed writes and rejects inaccessible slot records through `NotImplemented_nid_no_patch`.
