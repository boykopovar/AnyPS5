# libScePad

## add Unknown function info

- [scePadReadExt and the report calls without an ext handle](../../../core/libs/prx/libScePad/Export.cpp) (libScePad) - `scePadReadExt` and the three report calls answer as firmware 13.40 does in PPSA01317 ([measured](https://github.com/boykopovar/AnyPS5/pull/5038#issuecomment-6408526452)). `ReadExt` refuses a null output or a count outside 1 to 64 (`INVALID_ARG`), then an unknown handle (`INVALID_HANDLE`) or an open one (`NOT_PERMITTED`). The report calls refuse a null buffer (`INVALID_ARG`), a size above 0x40 (0x80920102) and an ID outside 0x30 to 0x4f (0x80920104), then return 0 for an unknown handle and `NOT_PERMITTED` for an open one, leaving the buffer untouched. Closed handles are not measured and are answered like unknown ones. Before `scePadInit` every handle is unknown. `scePadOpenExt` opens no ext handles, so their paths are not modelled. Closes when: `scePadOpenExt` opens handles.
