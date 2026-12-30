# libSceVdecCore

## change GetDecodeOutput's pitch is the width rounded to 64

- [sceVdecCoreResetDecoder, sceVdecCoreSetDecodeInput, sceVdecCoreSyncDecode, sceVdecCoreGetDecodeOutput, sceVdecCoreFlushDecodeOutput, sceVdecCoreSyncDecodeWptr, sceVdecCoreTrySyncDecode and sceVdecCoreTrySyncDecodeWptr](../../../core/libs/prx/libSceVdecCore/Export.cpp) (libSceVdecCore) - console behaviour is unmeasured. The host decoder follows [shadPS4's `vdeccore.cpp`](https://github.com/shadps4-emu/shadPS4/blob/0614ce324be092791b758d79f93d9f1ca5b10a81/src/core/libraries/videodec/vdeccore.cpp#L118-L768) and runs FFmpeg on a worker. Slot sizing uses the larger of the requested pitch (256-byte alignment by default) and the actual 64-byte-aligned NV12 pitch. Without a caller buffer or mapped slot the decoder owns the output. Empty-queue fields follow shadPS4. Unlike shadPS4, oversized pictures throw, access units too large for FFmpeg are refused and NV12 copies run row by row.
