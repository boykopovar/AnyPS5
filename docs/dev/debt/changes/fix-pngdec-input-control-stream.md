# libScePngDec

## add Functional

- [scePngDecDecodeWithInputControl stream retention](../../../core/libs/prx/libScePngDec/Export.cpp) - console behavior for a failed `0x10` header parse over an already parsed stream or on a fresh handle is unmeasured. As host-side state retention, `0x10` checks the existing stream's `busy` flag under `streamMutex` and replaces it with a new busy stream before parsing, and `0x20` looks up and marks the stream `busy` under `streamMutex`, so concurrent `0x10` and `0x20` calls throw instead of bypassing `StreamUse` or claiming a detached stream. A failed `0x10` drops the registered stream (matching `sceJpegDecDecodeWithInputControl`) so a subsequent `0x20` throws; cleanup skips erasing if the handle was deleted or replaced during the parse.
