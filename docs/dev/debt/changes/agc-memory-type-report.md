# libSceAgcDriver

## add Functional

- [memory type report](../../../core/libs/prx/libSceAgcDriver/Execution/src/MemoryTypes.cpp) (libSceAgcDriver) - `APS5_TRACE_MEMTYPE` counts CPU writes only where the driver collects from the write watch, not where it assumes them (private, rewatched). `cpu unproven` lacks proof of a store: aliased changes without a guest write fault (host and driver writes too), host-written ranges, refused walks, zero pages only read, stores during imports with no hash change. On already collected pages such import stores are not counted. Remap restore copies count as CPU. An import's collect loses a store of zeros to a never-collected page. A store before `MarkWritten` on a collected page, collected after it, counts as CPU after GPU. `gpu wrote` is an upper bound (includes `Mark*Written`). Writes are kept per 4 KiB page, not per alias. The type is read at print time: retyped ranges count under the new type, unmapped ones outside direct memory. Windows only.
