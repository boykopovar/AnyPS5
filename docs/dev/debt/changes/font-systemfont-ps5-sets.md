# libSceFont

## add Functional

- [PS5-only system font sets](../../../core/libs/prx/libSceFont/src/SystemFont.cpp) (libSceFont) - the 67 set IDs missing from the host list are added from the PS5 4.03 fontId table, with family rules verified against its 42 console names: existing bit rules hold except region 0x0A (Arabic unless Thai scripts) and region 0x00 with the Hangul script bit. The 0x1C/0x4C/0x5C SSTCC sets follow the existing Vietnamese-bit rule; their CJK scope is unmeasured. JG2 0x1A sets are absent from the 4.03 table. Pinned by guest_system_font.
