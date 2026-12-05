# libSceFont

## add Unknown function info

- [sceFontControl](../../../core/libs/prx/libSceFont/src/Control.cpp) (libSceFont) - follows the PS5 4.03 libSceFont.sprx body (SHA-256 3c67846f50ed3bf844efdc274f83c7f0043581b607154f3946499b72a3bfa086, 0x9b20): commands 0x460000/0x460100 store the argument at library +0x90/+0x98, 0x460001 sets bit 0x80 at +0xb for "all", unknown commands return 0, and 0x46fa00 answers a 24-byte request {destination, end, fontId, written} by writing the font path into [destination, end) with byte count in written. Only flag-1 fontIds resolve; others answer 0x80460031, short buffers 0x8046005c with a lone NUL. Exact-fit and init-dependent tail bytes are unmeasured. Pinned by guest_font_control.
