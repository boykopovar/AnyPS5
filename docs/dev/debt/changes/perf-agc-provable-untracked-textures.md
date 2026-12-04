# libSceAgcDriver

## add Functional

- [Untracked sampled ranges returned to the write watch](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) (libSceAgcDriver) - `APS5_RECLAIM_UNTRACKED=1` enables restoration of write tracking on Windows. The driver requires one pinned readable allocation piece and declines shared views, unwatched imports, live storage images and pending GPU or depth writes in the affected tracking blocks. Refused ranges keep the existing comparison path. The attempt cache bounds retries on recurring ranges. Linux and macOS continue using their existing proofs. Closes when: representative measurements establish whether to enable restoration by default and shared or refused ranges have a tracked proof.
