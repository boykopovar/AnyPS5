# libkernel_sys

## change [statfs and futimesat]

- [statfs and futimesat](../../../core/libs/prx/libkernel_sys/Export.Discovery.cpp) are not console-verified. `statfs` shares libkernel's host-volume statistics and incomplete guest mount identity fields with `_fstatfs`. On Linux, FIFO and socket paths report their containing filesystem. `futimesat` shares the existing timestamp implementation; a descriptor-relative path resolves against the descriptor's guest directory through `ResolvePathInDirectory_nid_no_patch`, so `..` stops at the guest root and a descriptor whose host directory maps to no guest spelling resolves against that directory, refusing a rooted path or a `..` above it counted lexically though a symbolic link there can still follow the host outside it, while `openat` and `fstatat` share that helper and `readlinkat`, `mkdirat`, `fchmodat`, `unlinkat`, `renameat` and `symlinkat` keep the host directory join; Windows rename-after-open limits still apply. A null path is `EFAULT` as in FreeBSD 11.4 `kern_utimesat`.

# libkernel

## add Functional

- [Filesystem statistics for app0.zar](../../../core/libs/prx/libkernel/File/src/Stdio.cpp) (libkernel) - archive-only entries report the host volume containing the archive with `MNT_RDONLY` added. Free space is the host volume's, even though the archive cannot grow. Merged directories use the loose directory's volume. Linux and macOS query that volume by path for merged directory descriptors, so renaming the directory can change the result. A directory opened through libc `fopen` on those two hosts still has an unregistered null-device descriptor. This is host packaging behavior, unmeasured on console.
