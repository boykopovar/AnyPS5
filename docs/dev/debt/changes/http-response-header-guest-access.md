# libSceHttp

## change [sceHttpGetCookie]

- [sceHttpGetCookie](../../../core/libs/prx/libSceHttp/src/Cookies.cpp) and [Aps5HttpClient_Read](../../../core/libs/prx/libSceHttp/src/Client.cpp) still read or write guest buffers in place, so an unmapped buffer crashes the host instead of returning `ERROR_INVALID_VALUE`. `sceHttpGetCookie` needs a stored cookie, which the tests cannot create offline. The Client functions overlap open pull requests. `sceHttpUriBuild` copies its `SceHttpUriElement` and each requested field string through `GuestCopyIn_nid_no_patch`, and `sceHttpUriMerge` validates both URI strings with chunked `GuestCopyIn_nid_no_patch` reads and parses the validated views in place without copying them into host strings; an unreadable input returns `ERROR_INVALID_URL`, and option-gated fields are not read when the matching build option is absent.

## add Functional

- [sceHttpParseResponseHeader guest access](../../../core/libs/prx/libSceHttp/Export.cpp) (libSceHttp) - analyzes host copies of the field name (at most 4095 bytes) and the header, but returns a value pointer into the original guest header. Returning parser `INVALID_RESPONSE` (`0x80432060`) for unreadable header bytes or parser `INVALID_VALUE` (`0x804321FE`) for an unreadable field name or unwritable output is a host-safety fallback; console behavior on unmapped memory is unmeasured. Copies preserve caller `errno`. Output writes keep their order, so the value pointer can already be written when the length write fails. Header staging grows as readable chunks are copied. An invalid address range, a staging allocation failure or an unrepresentable end offset returns `INVALID_RESPONSE` without writing the outputs. Native allocation behavior is unmeasured.
