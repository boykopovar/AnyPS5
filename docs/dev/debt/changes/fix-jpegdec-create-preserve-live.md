# libSceJpegDec

## add Functional

- [sceJpegDecCreate](../../../core/libs/prx/libSceJpegDec/Export.cpp) - console behavior for alignment overflow near `UINTPTR_MAX`, unwritable `handle` or context outputs, and failed re-creation over a live context is unmeasured. As a host-safety fallback, it rejects those inputs with `SCE_JPEG_DEC_ERROR_INVALID_ADDR` before modifying work memory or discarding an existing stream; if a write fails afterward, it attempts to restore the previous context (or clear it if unreadable) and discards the existing stream unless the previous context bytes are preserved.
