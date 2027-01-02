# libSceSaveData.native

## add Functional

- [sceSaveDataCommit](../../../core/libs/prx/libSceSaveData.native/Export.cpp) (libSceSaveData.native) - `commit_mode` 1 is chosen, not measured. PPSA21480 commits its one prepared save with it, and its eboot imports neither `sceSaveDataGetEventResult` nor `sceSaveDataRegisterEventCallback`. What bit 0 asks for follows [KytyPS5](https://github.com/KytyPS5/KytyPS5/blob/d3e325159e5ce6cdb580c6f6b360430489fd0cda/src/libs/libSaveData.cpp#L1016), which names it an asynchronous backup and posts event type 4 without a user or a directory. Here a successful commit then copies the backup of each committed save, as `sceSaveDataUmount2` does for bit 16, and posts one event of type 4 per save with its user, title and directory. A failed backup is reported in the event, not in the result. Other modes throw. Closes when: measured on a PS5. Labels: console, tested.
