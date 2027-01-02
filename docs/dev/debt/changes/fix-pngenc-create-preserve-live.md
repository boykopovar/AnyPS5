# libScePngEnc

## add Functional

- [scePngEncCreate](../../../core/libs/prx/libScePngEnc/Export.cpp) - console behavior for alignment overflow near `UINTPTR_MAX`, unwritable `handle` or context outputs, and failed re-creation over a live context is unmeasured. As a host-safety fallback, it rejects those inputs with `PNG_ENC_ERROR_INVALID_ADDR` before modifying work memory; if a write fails afterward, it attempts to restore the previous context (or clear it if unreadable).
