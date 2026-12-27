# libScePngDec

## add Functional

- [scePngDecDecodeWithInputControl stream retention](../../../core/libs/prx/libScePngDec/Export.cpp) - console behavior for a failed `0x10` header parse over an already parsed stream or on a fresh handle is unmeasured. As host-side state retention, `0x10` keeps the handle's existing stream busy during parsing so concurrent `0x10` and `0x20` calls throw instead of bypassing `StreamUse`, publishes a replacement stream only after parsing and writing `imageInfo` succeed (leaving any prior stream intact and removing a failed first-parse stream), and skips publishing if the handle was deleted or replaced during the parse.
