# libScePad

## change [scePadReadStateExt and scePadGetDeviceId]

- [scePadReadStateExt](../../../core/libs/prx/libScePad/Export.cpp) (libScePad) - writes the rest record (zeros, sticks 0x80, `orientation_w` and `acceleration_y` 1.0) over 0x00-0x77 and zeros over 0x78-0x7f before the initialisation and handle checks, as the 13.60 module does and as a PS5 on firmware 13.60 did before `scePadInit` and for an unknown handle, with the bytes past 0x80 untouched. A handle of `scePadOpen` then gets `NOT_PERMITTED` (0x80920101), read from the disassembly of the 13.60 module, which serves only extended handles; an open `scePadOpenExt` handle, always without a controller here, gets `PAD_OK` and the rest record. Neither is measured. An unwritable output returns `PAD_ERROR_INVALID_ARG` with caller errno preserved (host-safety fallback)
