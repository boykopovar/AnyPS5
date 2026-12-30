# libSceSaveData.native

## remove [sceSaveDataPrepare, sceSaveDataCommit]

## add Functional

- [sceSaveDataPrepare, sceSaveDataCommit, sceSaveDataUmount2](../../../core/libs/prx/libSceSaveData.native/Export.cpp) (libSceSaveData.native) - unmeasured: open descriptors, combined unmount flags, empty resources, power loss and what `prepare_mode` bits ask for. Every mode acts as mode 0 (11 titles pass 1 to 3; the console refuses modes above 1 only up to 4.51 and from 6.02 one bit selects an extra path); Commit modes above 1 throw. Prepare redirects later opens, not open descriptors; Commit publishes copies and unmount mode 2 discards later changes. Chosen: a committed mount accepts another resource (PPSA18463, PPSA30630), else `SAVE_DATA_ERROR_BUSY`. Interrupted publication restores the previous state. A directory-flush error after retirement leaves the new state live and keeps the record. Processes sharing a save root do not share mount ownership. [Gotyourdetailz's PPSA38500 report](https://github.com/boykopovar/AnyPS5/discussions/27523#discussioncomment-20068872)

## change [sceSaveDataUmountWithBackup, sceSaveDataCheckBackupData, sceSaveDataRestoreBackupData]

- [sceSaveDataUmountWithBackup, sceSaveDataCheckBackupData, sceSaveDataRestoreBackupData](../../../core/libs/prx/libSceSaveData.native/Export.cpp) (libSceSaveData.native) - console backup recovery and power-loss behavior are unmeasured. Recovery reads every payload file and, when a block sidecar is present, requires one non-zero integer as `keep_save_blocks` writes it; a backup that fails those checks returns `SAVE_DATA_ERROR_INTERNAL` and keeps recovery material. Payload bytes are not checksummed: the host backup format stores no digest. A complete published backup is selected even after a failed rollback; otherwise the previous complete copy is recovered. Invalid layouts and unsafe paths preserve recovery material; incomplete plain staging is discarded.

## change [sceSaveDataLoadIcon, sceSaveDataSaveIcon]

- [sceSaveDataLoadIcon, sceSaveDataSaveIcon](../../../core/libs/prx/libSceSaveData.native/Export.cpp) (libSceSaveData.native) - PS5 icon format/size checks and error precedence are unmeasured. Buffer clipping and full length reporting follow [shadPS4](https://github.com/shadps4-emu/shadPS4/blob/8d50471b7dc141dd700b51276b8edd1f293bce26/src/core/libraries/save_data/savedata.cpp); icons use the mount's `sce_sys/icon0.png`. Mount-access enforcement is deferred until the PS5 preparation/transaction contract is established: rejecting every `RDONLY` mount breaks the [reported `Mount3(0x31)` followed by `Prepare` sequence](https://github.com/boykopovar/AnyPS5/pull/8630#issuecomment-6423409122). General guest file I/O still permits writes on a read-only mount.
