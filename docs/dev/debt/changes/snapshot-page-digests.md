# libSceAgcDriver

## change [Committed reads of released pages]

- [Committed reads of released pages](../../../core/libs/prx/libSceAgcDriver/Execution/src/GuestMemory.cpp) (libSceAgcDriver) - `ReadCommitted`, `EqualsCommitted` and `EqualsCommittedDigests` find the readable pages of a range first and read them afterwards. On Windows they read through `ReadProcessMemory`, so a page released in between reads as zero and is left out of the comparison instead of faulting: Demon's Souls (PPSA01342) samples a texture at 0x38400 of 352 MiB while it loads the tutorial level, a range that holds no guest allocation and on Windows covers host heap pages other threads release, which stopped it with an access violation. A texture outside every registered guest allocation still takes the host bytes found there, as it did before; what the console returns for it is not measured. On Linux the pages are read directly, so a page released between the check and the read still faults.

## add Functional

- [Sampled snapshot page digests](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) (libSceAgcDriver) - a guest page whose content changes to content with the same XXH64 digest is taken as unchanged, so the sampled texture stays stale until the page changes again or the entry is evicted; XXH64 is not cryptographic, so guest content built to collide is missed. This applies to sampled-texture snapshots of 16 KiB or more that the write watch does not cover, which keep one digest per 4 KiB page instead of their guest bytes. `APS5_NO_SNAPSHOT_DIGEST` keeps the byte compare.
