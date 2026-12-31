# libSceAgcDriver

## change [Compressed FMASK reads]

- [Compressed FMASK reads](../../../core/libs/prx/libSceAgcDriver/Graphics/src/MultisampleTarget.cpp) without an exact resident native owner throw, as do other layouts, standalone compressed decoding, guest publication and recipe reuse. Console equivalence is unmeasured. Native reads require two or eight fragments, one per sample, one slice and mip, pipe-aligned DCC/CMASK, Z_64KB_X FMASK and unchanged, disjoint planes, each watched or in a host import that stays compared (on Linux by the write-watch probe, on Windows on a device that settles no import). Metadata writes invalidate the native view, except a same-value CPU store to a compared plane. The view holds the packed value of a fully expanded surface, `0x76543210` for eight samples and `0x02` for two (AMD PAL `c5e80007`, `Gfx9Fmask::GetPackedExpandedValue`), read as four bits per sample like Mesa `mesa-25.0.0` `nir_lower_ms_txf_to_fragment_fetch`.
