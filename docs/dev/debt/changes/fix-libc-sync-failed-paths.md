# libc

## change flushes only the host files and directories recorded through

- [sceKernelSync](../../../core/libs/prx/libc/src/General.cpp) (libkernel) flushes only the host files and directories recorded through `RecordWrittenPath_nid_no_patch` (the libc, libkernel, save data and app content file functions), the direct parent of each path recorded since the last sync, and the parent directories above that changed since the last successful sync. A host write in a library that does not record its path is not flushed by `sceKernelSync`. When a library creates several nested directories but records only the deepest one, a sync that starts between the creation and the recording can leave the directories above its direct parent unflushed
