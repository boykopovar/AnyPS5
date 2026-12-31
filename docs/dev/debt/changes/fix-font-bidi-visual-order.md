# libSceFont

## add Functional

- [Bidirectional text without basic Arabic letters](../../../core/libs/prx/libSceFont/src/Text.cpp) (libSceFont) uses ICU levels, visual order and mirroring when the string has right-to-left text or a right-to-left form. The host retains one logical slot per input character, including supplementary characters. It keeps consecutive combining marks with the base in reversed runs, but does not position marks or shape complete grapheme clusters. Paragraph order, visual selections and level values have not been measured on a console. The separate Arabic shaping path still treats supplementary symbols as neutral objects.
