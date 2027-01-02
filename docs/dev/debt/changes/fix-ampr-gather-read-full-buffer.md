# libSceAmpr

## change [AMPR ReadFile behind host-encoded commands]

- [AMPR ReadFile behind host-encoded commands](../../../core/libs/prx/libSceAmpr/Export.cpp) (libSceAmpr) - `ReadFile` keeps the console's 20/24-byte record, the gather and scatter reads keep the console's measured sizes, and all return `EBUSY` on a full buffer, but expand like the other appends once the buffer holds a host-encoded command since its last `Reset`, `SetBuffer`, `ClearBuffer` or constructor (AnyPS5 recording bit `HostEncoded`). The host records are larger than the console's, so a buffer sized for console records would otherwise run out early; when the console returns `EBUSY` in such a buffer is unknown. `GetBufferBaseAddress` returns the bound memory, not the expansion.
