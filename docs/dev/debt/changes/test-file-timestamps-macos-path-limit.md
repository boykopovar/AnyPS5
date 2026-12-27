# libkernel

## add Functional

- [futimesat](../../../core/libs/prx/libkernel/File/src/Stdio.cpp) (libkernel_sys) - on macOS a descriptor-relative path fails with `ENAMETOOLONG` once the joined host path reaches the host's 1024-byte `PATH_MAX`, even when the guest argument alone is within the guest limit. `guest_file_timestamps` checks those lengths only on Linux.
