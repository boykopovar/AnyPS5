# libSceSaveData.native

## remove [sceSaveDataPrepare, sceSaveDataCommit]

## add Functional

- [sceSaveDataPrepare, sceSaveDataCommit, sceSaveDataUmount2](../../../core/libs/prx/libSceSaveData.native/Export.cpp) (libSceSaveData.native) - preparing a mount gives the title a private working copy. A commit publishes prepared mounts for the specified resource, and unmount mode 2 discards subsequent changes. [Gotyourdetailz's PPSA38500 report](https://github.com/boykopovar/AnyPS5/discussions/27523#discussioncomment-20068872) describes both the rollback probe and the committed control. Interrupted host publication restores the previous committed state before reuse. After all live replacements have been flushed, retiring the rollback record commits the new state. A subsequent directory-flush error preserves the retired record for diagnostics while the commit remains successful. Mode values other than zero for Prepare and Commit are unsupported. An already-open descriptor still refers to its original file after Prepare changes the alias for future opens. The console's behavior for such descriptors, combined invalidation flags, empty resources and host power-loss durability remains unmeasured. Separate processes sharing a save root do not share mount ownership or check for conflicting snapshots.

## change [sceSaveDataUmountWithBackup, sceSaveDataCheckBackupData, sceSaveDataRestoreBackupData]

- [sceSaveDataUmountWithBackup, sceSaveDataCheckBackupData, sceSaveDataRestoreBackupData](../../../core/libs/prx/libSceSaveData.native/Export.cpp) (libSceSaveData.native) - console backup recovery and power-loss behavior are unmeasured. Recovery checks directory layout, metadata length and path types, not payload or block-sidecar content integrity. A complete published backup is selected even after a failed rollback; otherwise the previous complete copy is recovered. Invalid layouts and unsafe paths preserve recovery material; incomplete plain staging is discarded. Interrupted restores remain unsupported.

## change [sceSaveDataLoadIcon, sceSaveDataSaveIcon]

- [sceSaveDataLoadIcon, sceSaveDataSaveIcon](../../../core/libs/prx/libSceSaveData.native/Export.cpp) (libSceSaveData.native) - PS5 icon format/size checks and error precedence are unmeasured. Buffer clipping and full length reporting follow [shadPS4](https://github.com/shadps4-emu/shadPS4/blob/8d50471b7dc141dd700b51276b8edd1f293bce26/src/core/libraries/save_data/savedata.cpp); icons use the mount's `sce_sys/icon0.png`. Mount-access enforcement is deferred until the PS5 preparation/transaction contract is established: rejecting every `RDONLY` mount breaks the [reported `Mount3(0x31)` followed by `Prepare` sequence](https://github.com/boykopovar/AnyPS5/pull/8630#issuecomment-6423409122). General guest file I/O still permits writes on a read-only mount.
