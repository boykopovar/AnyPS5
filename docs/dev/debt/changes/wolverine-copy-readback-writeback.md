# libSceAgcDriver

## add Functional

- [Copy write-back through a GPU readback](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GuestBufferMemory.cpp) - a writable copy region of at least `APS5_COPY_READBACK_MIN_KIB` (64 KiB) whose buffer is not in `HOST_CACHED` memory is GPU-copied at completion into `HOST_CACHED` staging (`copyReadbacks`) that write-back diffs instead of the copy buffer, so a large descriptor write-back does not read write-combined memory at ~10 MiB/s. A device without such a memory type keeps the direct read. The readback is recorded only while the cached type's heap has budget for it; otherwise write-back reads the copy buffer directly, so a high `APS5_HOST_IMPORT_MIB` that fills GTT keeps the slow read. Reserving GTT headroom is unimplemented. The effect on PPSA03671 (stalled at frame ~490 at 6000 MiB, fast at 5000) was measured before this condition. Console equivalence unmeasured.
