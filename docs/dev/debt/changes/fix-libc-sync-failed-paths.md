# libc

## change flushes only the host files and directories recorded through

- [sceKernelSync](../../../core/libs/prx/libc/src/General.cpp) (libkernel) flushes only the host files and directories recorded through `RecordWrittenPath_nid_no_patch` (the libc, libkernel, save data and app content file functions), the direct parent of each path recorded since the last sync, and then each directory above it up to the first one that has not changed since the last successful sync. A filesystem root is never flushed. A host write in a library that does not record its path is not flushed by `sceKernelSync`, except for a directory it changed that is reached this way. When a library creates several nested directories but records only the deepest one, a sync that starts between the creation and the recording, or a first recording in the process, can leave the directories above its direct parent unflushed
