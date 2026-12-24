# libc

## change [Guest file names on Windows]

- [Guest file names on Windows](../../../core/libs/prx/libc/include/GuestFileName.hpp) (libc) - Windows refuses `" * : < > ? |` and the bytes 1 to 31, so path resolution stores each as U+F000 plus its code, as [Cygwin](https://cygwin.com/cygwin-ug-net/using-specialnames.html) does, and listings, `getcwd`, `realpath`, `readlink` and the `app0.zar` lookup turn it back. Left: a host name that already holds such a character is listed as the special one; a path of a drive letter and a colon without a leading slash names a host drive, and a symbolic link target of that form throws; save data directory names are not mapped; a backslash becomes `/` on every host. `realpath` fails with `ENOENT` through a directory whose name ends in a dot or a space; `chdir` and `realpath` fail through a directory named `NUL`, and a lookup through a missing one gives `ENOTDIR` (seen on Windows 11). Not measured on a console

## change [HostOpenName, fopen, opendir, rename]

- [HostOpenName, fopen, opendir, rename](../../../core/libs/prx/libc/src/FileAndHeap.cpp) (libc) - on Windows, paths with DOS device names (CON, PRN, AUX, NUL, COM1-9, COM¹-³, LPT1-9, LPT¹-³, CONIN$, CONOUT$) or trailing dots/spaces are prefixed with the `\\?\` verbatim prefix to prevent Win32 normalization from rewriting or stripping them. Characters that Windows refuses in a name are mapped before that (see Guest file names on Windows), and relative paths are normalized against the process current directory before verbatim prefixing.

## remove [Colons in guest names]

# libkernel

## change [NativeMetadataPath, OpenNative, sceKernelUnlink, OpenPlaceholder]

- [NativeMetadataPath, OpenNative, sceKernelUnlink, OpenPlaceholder](../../../core/libs/prx/libkernel/File/src/Open.cpp) (libkernel) - on Windows, paths with DOS device names (CON, PRN, AUX, NUL, COM1-9, COM¹-³, LPT1-9, LPT¹-³, CONIN$, CONOUT$) or trailing dots/spaces are prefixed with the `\\?\` verbatim prefix to prevent Win32 normalization from rewriting or stripping them. Characters that Windows refuses in a name, the colon of a stream name included, are mapped before that (see Guest file names on Windows in [libc](libc.md)).
