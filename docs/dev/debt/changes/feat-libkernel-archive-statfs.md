# libkernel_sys

## change [statfs and futimesat]

- [statfs and futimesat](../../../core/libs/prx/libkernel_sys/Export.Discovery.cpp) are not console-verified. `statfs` shares libkernel's host-volume statistics and incomplete guest mount identity fields with `_fstatfs`. On Linux, FIFO and socket paths report their containing filesystem. `futimesat` shares the timestamp implementation; a `/target` operand resolves from the guest root, a descriptor-relative path resolves from its guest directory through `ResolvePathInDirectory_nid_no_patch`, so `..` stops at the guest root, and a descriptor without a guest spelling resolves in its host directory, refusing a `..` climbing above it, lexically or after a symbolic link, though a link not followed by `..` can still follow the host outside, while `openat` and `fstatat` share it and `readlinkat`, `mkdirat`, `fchmodat`, `unlinkat`, `renameat` and `symlinkat` keep the host directory join; Windows rename-after-open limits still apply. A null path is `EFAULT` as in FreeBSD 11.4 `kern_utimesat`.

# libkernel

## add Functional

- [Filesystem statistics for app0.zar](../../../core/libs/prx/libkernel/File/src/Stdio.cpp) (libkernel) - archive-only entries report the host volume containing the archive with `MNT_RDONLY` added. Free space is the host volume's, even though the archive cannot grow. Merged directories use the loose directory's volume. Linux and macOS query that volume by path for merged directory descriptors, so renaming the directory can change the result. A directory opened through libc `fopen` on those two hosts still has an unregistered null-device descriptor. This is host packaging behavior, unmeasured on console.
