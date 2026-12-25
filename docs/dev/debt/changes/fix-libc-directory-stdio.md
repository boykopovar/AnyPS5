# libc

## add Functional

- [realpath on app0.zar entries](../../../core/libs/prx/libc/src/RealPath.cpp) (libc) - an archive-only file or directory resolves to the guest path as spelled, and an archived file with a component or a slash after it fails with `ENOTDIR`, as FreeBSD 11.4's [`realpath1`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/libc/stdlib/realpath.c#L131-L192) answers for a non-directory. The archive is searched case-insensitively and the result keeps the caller's case. Not measured on a console.
