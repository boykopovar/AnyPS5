# libScePad

## add Unknown function info

- [scePadReadExt](../../../core/libs/prx/libScePad/Export.cpp) (libScePad) - not measured on a console. Follows `scePadRead`'s validation order (initialisation, null/count bounds `1..64`, handle) and reads `PadData` samples via `Pad::Read` into a host buffer copied out with `GuestCopyOut_nid_no_patch`, returning `PAD_ERROR_INVALID_ARG` with caller `errno` preserved for unwritable non-null `data` and dropping the read samples. Special-port and remote-port handles throw because extended-device sample semantics on PS5 are unknown.
