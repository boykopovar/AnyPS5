# libScePosixForWebKit

## add Functional

- [ttyname and ttyname_r](../../../core/libs/prx/libScePosixForWebKit/Filesystem.cpp) (libScePosixForWebKit) - Terminal names on a console module are unverified. Only Windows console handles recognized by `GetConsoleMode` still throw `NotImplemented` for a name lookup. Other platforms use the host's `ttyname_r` with a 1024-byte buffer. Descriptor checks follow guest `isatty` on all hosts, including `ENOTTY` for files, pipes and open guest sockets and `EBADF` for invalid or closed descriptors. The [FreeBSD check order](https://github.com/freebsd/freebsd-src/blob/releng/11.4/lib/libc/gen/ttyname.c#L60-L81) puts zero length before descriptor validation. Preserving guest errno in `ttyname_r` and leaving the buffer untouched on a descriptor error are bridge choices. FreeBSD clears the first byte for a nonzero length before it checks the descriptor.
