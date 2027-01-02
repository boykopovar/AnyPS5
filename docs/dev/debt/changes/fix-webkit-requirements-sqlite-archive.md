# libSceNKWebKitRequirements

## change [`sqlite3_open_v2`]

- [`sqlite3_open_v2`](../../../core/libs/prx/libSceNKWebKitRequirements/src/Sqlite.cpp) ignores the guest VFS argument. `file:` URIs, whether passed to the export with `SQLITE_OPEN_URI` or evaluated by SQL, see only the wrapped host default VFS and its memory-only `memdb` VFS. Other native VFS names are unavailable. A database that exists only inside `app0.zar` opens read-only and immutable, whatever the open flags ask for, without extracting it; one with a non-empty `-wal` or `-journal` file beside it, archived or loose, fails with `SQLITE_CANTOPEN`, because its pending changes are not read. SQLite uses host sync calls rather than the guest file layer. Read-write opens record the database and its `-wal`, `-shm` and `-journal` paths for `sceKernelSync`.
