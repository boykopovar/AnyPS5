# libkernel

## change [AIO request ownership]

- [AIO request ownership](../../../core/libs/prx/libkernel/Aio/src/Aio.cpp) - pending cancel and delete throw while console behavior and native cancellation guarantees are unverified. A host worker runs accepted batches in queue order. The registry holds 511 undeleted IDs, reserves each Multiple batch as a unit, and assigns positive IDs without reuse. Console capacity, ID allocation and exhaustion are unmeasured. Submission retains file descriptors through guest close and replacement. AIO-held host descriptors cannot be closed or used as dup sources, and dup2 to them returns EBUSY. Guests must keep accepted buffers and result records valid through completion. A host transfer exception completes the ID normally with EIO in the command result. Submission refuses invalid completion records. If a record later becomes unwritable, the guest can still observe completion and delete the ID. Host failure rules and close during I/O are unmeasured on the console.

# libSceAppContent

## change [sceAppContentDownload0Expand, sceAppContentDownload0Shrink, sceAppContentDownload1Shrink and sceAppContentDownload2Shrink]

- [sceAppContentDownload0Expand, sceAppContentDownload0Shrink, sceAppContentDownload1Shrink and sceAppContentDownload2Shrink](../../../core/libs/prx/libSceAppContent/Export.cpp) (libSceAppContent) - how the system service treats the size is unverified on a console. The `libSceAppContent.sprx` in the `fakelib/` of a PPSA01649 01.055.000 dump (SHA-256 `b3e8cbe8f324ca1b`..., firmware unknown, read from disassembly) returns `NOT_INITIALIZED`, then forwards one 8-byte argument to the service; only the `/download2` pair answers `PARAMETER` for 0 first. PPSA01649 passes a size in GiB shifted left by 10 and retries after `0x80d90008`; [dlc_emu](https://github.com/drakmor/dlc_emu/blob/fcf69b16d46a9850578bce19dc2c1b4dc867cbb5/src/dlc_modules/sceappcontent_exports.cpp#L233-L247) declares a mount point instead and forwards it unchecked. `Download0Expand` raises the `/download0` quota to that many MiB, never answers `0x80d90008` and throws for 0; the shrink functions throw after their checks.
