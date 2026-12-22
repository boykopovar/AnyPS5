# libSceAgcDriver

## add Opt-in draw paths

- [Draw input mirrors kept across stores](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Recorder.cpp) (`APS5_KEEP_INPUT_MIRRORS`, Windows only) - opt-in, off by default. A changed vertex or index snapshot copies only its differing 64 KiB blocks into its device-local mirror, in place, so the switch is ignored with `APS5_DRAW_PIPELINE`. A host copy an unfinished batch still holds is dropped as before. The mapping check uses `GuestMemory::ForgetStamp` of the snapshot's range, which misses split-range remainders and image registration (contents unchanged) and falls back to the global allocation generation when the libc invalidator is not installed; slots are hashed per 64 KiB block, so an unrelated change can drop a snapshot. Storage snapshots, padded vertex inputs and owned draw inputs keep their own rules. Closes when: the switch is on by default.
