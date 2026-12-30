# libSceLibcInternal

## change [posix_spawn and posix_spawnp]

- [posix_spawn and posix_spawnp](../../../core/libs/prx/libSceLibcInternal/Spawn.cpp) (libSceLibcInternal) have unverified console sandbox and error equivalence; POSIX errors missing from the shared translator fall back to `EIO`. Converted programs under `/app0/` run (`/app0/eboot.bin` uses the running image); relative and dotted paths resolve against the guest cwd before the `/app0/` check, lookup returns path errors (`ELOOP`, `ENAMETOOLONG`, `ENOTDIR`) and `EACCES` for non-regular files, and paths outside `/app0/` or unconverted programs throw. POSIX hosts implement `POSIX_SPAWN_RESETIDS`, `SETPGROUP`, `SETSIGDEF` and `SETSIGMASK`; Linux also implements `SETSCHEDPARAM` and `SETSCHEDULER`, macOS throws them, and unknown flags throw. Guest IDs are host IDs, a null `argv` returns `EFAULT`, null or uninitialized objects throw where FreeBSD dereferences them, and a null `envp` inherits the parent environment. `posix_spawnp` follows FreeBSD 11 `_execvpe`; PPSA99305 and PPSA99869 reach it

## add Functional

- [POSIX posix_spawn lookups, file actions and scheduling](../../../core/libs/prx/libSceLibcInternal/Spawn.cpp) (libSceLibcInternal) - POSIX file actions are host `posix_spawn` actions, so any descriptor redirects. An `addopen` action resolves guest paths and the devices (`/dev/random` and `/dev/urandom` as host `/dev/urandom`), returns `EMLINK` for `O_NOFOLLOW` on a symlink, maps guest open flags (including `O_NONBLOCK`, `O_SYNC`, `O_DSYNC` and `O_DIRECTORY`) and ignores `O_CLOEXEC`, as FreeBSD clears `FD_CLOEXEC`; Linux throws for `O_SHLOCK`/`O_EXLOCK`, macOS maps them. `SETSCHEDPARAM` and `SETSCHEDULER` use the measured int32 parameter at offset 8 and policy at offset 12; Linux passes them to host attributes (both set behaves as `SETSCHEDULER`, as in FreeBSD), returning policy validation, while macOS throws them because its `posix_spawn` has no scheduling flags. Signal sets map guest signals 1..31 and 65..126 and ignore bits without a host equivalent. Unverified on a console.

## add Functional

- [Windows posix_spawn file actions and flags](../../../core/libs/prx/libSceLibcInternal/Spawn.cpp) (libSceLibcInternal) - open and duplication actions redirect only descriptors 0 to 2; `POSIX_SPAWN_SETSIGDEF` and an empty-mask `POSIX_SPAWN_SETSIGMASK` pass, while a non-empty mask and other flags throw.
