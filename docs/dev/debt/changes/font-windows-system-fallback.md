# libSceFont

## add Functional

- [Windows system font substitutions](../../../core/libs/prx/libSceFont/src/SystemFont.cpp) - when ANYPS5_SYSTEM_FONTS is unset and the runtime directory lacks a face, the library looks for the corresponding installed Windows font. The [Windows 11 font list](https://learn.microsoft.com/en-us/typography/fonts/windows_11_font_list) supplies the file names; available regional faces depend on the installation. Windows substitutions differ in metrics and glyph coverage from the console font sets. If neither the runtime directory nor Windows supplies the primary face, opening the set still fails.
