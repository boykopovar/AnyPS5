# libSceNpGameIntent

## change [sceNpGameIntentGetPropertyValueString]

- [sceNpGameIntentGetPropertyValueString](../../../core/libs/prx/libSceNpGameIntent/Export.cpp) (libSceNpGameIntent) - returning `0x80553804` for an unreadable non-null `intentData`, unreadable non-null `key`, or unwritable non-null output buffer is a host-safety fallback; the console's invalid-address behavior has not been measured.
