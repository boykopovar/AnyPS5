# libSceSaveData.native

## remove [sceSaveDataPrepare, sceSaveDataCommit]

## add Functional

- [sceSaveDataPrepare, sceSaveDataCommit, sceSaveDataUmount2](../../../core/libs/prx/libSceSaveData.native/Export.cpp) (libSceSaveData.native) - unmeasured: open descriptors, combined unmount flags, empty resources, power loss and what Prepare modes 1 to 3 ask for. Those act as mode 0 (11 titles pass one, such as PPSA01443 and PPSA31246); other modes and Commit modes above 1 throw. Prepare redirects later opens, not existing descriptors. Commit publishes prepared copies; unmount mode 2 discards later changes. Chosen: a committed mount accepts another resource, which takes over the working copy (PPSA18463, PPSA30630), else Prepare returns `SAVE_DATA_ERROR_BUSY`. Interrupted publication restores the previous state. A directory-flush error after retirement leaves the new state live and preserves the record. Processes sharing a save root do not share mount ownership. [Gotyourdetailz's PPSA38500 report](https://github.com/boykopovar/AnyPS5/discussions/27523#discussioncomment-20068872)

## change [sceSaveDataUmountWithBackup, sceSaveDataCheckBackupData, sceSaveDataRestoreBackupData]

- [sceSaveDataUmountWithBackup, sceSaveDataCheckBackupData, sceSaveDataRestoreBackupData](../../../core/libs/prx/libSceSaveData.native/Export.cpp) (libSceSaveData.native) - console backup recovery and power-loss behavior are unmeasured. Recovery reads every payload file and, when a block sidecar is present, requires one non-zero integer as `keep_save_blocks` writes it; a backup that fails those checks returns `SAVE_DATA_ERROR_INTERNAL` and keeps recovery material. Payload bytes are not checksummed: the host backup format stores no digest. A complete published backup is selected even after a failed rollback; otherwise the previous complete copy is recovered. Invalid layouts and unsafe paths preserve recovery material; incomplete plain staging is discarded.

## change [sceSaveDataLoadIcon, sceSaveDataSaveIcon]

- [sceSaveDataLoadIcon, sceSaveDataSaveIcon](../../../core/libs/prx/libSceSaveData.native/Export.cpp) (libSceSaveData.native) - PS5 icon format/size checks and error precedence are unmeasured. Buffer clipping and full length reporting follow [shadPS4](https://github.com/shadps4-emu/shadPS4/blob/8d50471b7dc141dd700b51276b8edd1f293bce26/src/core/libraries/save_data/savedata.cpp); icons use the mount's `sce_sys/icon0.png`. On an existing save opened with RDONLY without RDWR or a create flag, SaveIcon, SaveIconByPath and SetParam return BAD_MOUNTED until Prepare supplies a working copy. This host policy extends the shadPS4 icon result to path and metadata writes. The PS5 error and access rules are unmeasured. Rejecting every `RDONLY` mount breaks the [reported `Mount3(0x31)` followed by `Prepare` sequence](https://github.com/boykopovar/AnyPS5/pull/8630#issuecomment-6423409122). General guest file I/O still permits writes on a read-only mount.
