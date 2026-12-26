# libSceFreeTypeOt

## add Functional

- [FT_Get_Advance and FT_Get_Advances](../../../core/libs/prx/libSceFreeTypeOt/src/Advances.cpp) (libSceFreeTypeOt) - not measured on a console. For an unscaled, unhinted or light-hinted vertical query of a TrueType font without vertical metrics they return the em height, as FreeType 2.4.11 [ttgload.c](https://github.com/freetype/freetype/blob/c6a66b49e64e9a21c013f23c867d238cf1aa98cb/src/truetype/ttgload.c#L95-L109) does. Every other query runs the bundled FreeType 2.15.0 and was not compared with 2.4.11 for fonts with active variations. Closes when: the results are measured on a console.
