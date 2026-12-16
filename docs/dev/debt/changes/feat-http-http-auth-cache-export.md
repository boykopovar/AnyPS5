# libSceHttp

## add Functional

- [sceHttpAuthCacheExport](../../../core/libs/prx/libSceHttp/Export.cpp) (libSceHttp) - the offline backend never stores authentication credentials, so export writes a host-defined 12-byte empty-cache blob (`APS5AC1` plus a zero 32-bit count) instead of a console-measured format. Returns `ERROR_BEFORE_INIT` (0x80431001) when no context is alive, `ERROR_INVALID_ID` (0x80431100) for an unknown or non-context id, `ERROR_INVALID_VALUE` (0x804311FE) for a null or unwritable `requiredSize` or unwritable `buffer`, and `ERROR_OUT_OF_SIZE` (0x80431104) when `size` is smaller than 12; a null `buffer` queries `requiredSize`. The format and error codes are host choices, not PS5 measurements.
