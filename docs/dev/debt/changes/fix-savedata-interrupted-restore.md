# libSceSaveData.native

## change a crash during a restore is not recovered at the next start

- [sceSaveDataRestoreBackupData](../../../core/libs/prx/libSceSaveData.native/Export.cpp) (libSceSaveData.native) - what the console leaves after a crash during a restore is not measured. Here a restore is published through the `_sd_transaction/publication` journal, as `sceSaveDataCommit` is: a failed or interrupted one puts the previous save, its `.param` and its blocks file back, at the latest when the next call looks saves up. A crash during the copy leaves the live save untouched. The copies a killed run leaves in `_sd_transaction/<number>` are removed when a later run makes its first copy, unless another process holds `_sd_transaction/working.lock`. A run that cannot lock that file works in `_sd_transaction/unlocked-<number>`, which no run removes after a crash. `_sd_restore_old/<dir name>`, where an earlier version left the save after a crash, is not read or removed.
