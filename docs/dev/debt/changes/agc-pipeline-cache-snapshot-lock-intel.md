# libSceAgcDriver

## change [Periodic pipeline cache saves skip busy intervals]

- [Periodic pipeline cache saves skip busy intervals](../../../core/libs/prx/libSceAgcDriver/Graphics/src/PipelineCache.cpp) (libSceAgcDriver) - on the Intel proprietary Windows driver only (`PipelineCacheSnapshotsExcludeCreation`, issue #4781: its `vkGetPipelineCacheData` crashes during a concurrent pipeline creation), creations hold the snapshot lock and the saver thread snapshots the cache only when no creation holds it (`TryLockForSnapshot`), skipping that 10 s interval otherwise; a blocking snapshot would hold every later creation behind a compile that runs for minutes. While creations overlap without a gap no periodic save happens, so a crash loses the pipelines built since the last save; `SaveNow` and the teardown save still wait. Other drivers take no lock. Other Intel driver versions and Mesa's Intel driver are not checked.
