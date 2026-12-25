# libScePngDec

## add Functional

- [scePngDecCreate](../../../core/libs/prx/libScePngDec/Export.cpp) - console behavior for alignment overflow near `UINTPTR_MAX`, unwritable `handle` or context outputs, and failed re-creation over a live context is unmeasured. As a host-safety fallback, it rejects those inputs with `SCE_PNG_DEC_ERROR_INVALID_ADDR` before modifying work memory or discarding an existing stream, and restores the previous context (or clears it if unreadable) if the final `handle` write fails.
