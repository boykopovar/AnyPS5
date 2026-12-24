# libc

## change [Guest file names on Windows]

- [Guest file names on Windows](../../../core/libs/prx/libc/include/GuestFileName.hpp) (libc) - a host file whose name already holds one of the characters U+F001 to U+F01F, U+F022, U+F02A, U+F03A, U+F03C, U+F03E, U+F03F or U+F07C is listed under, and opened by, the guest name with the character that code stands for: Windows refuses `" * : < > ? |` and the bytes 1 to 31, and path resolution stores them there, as [Cygwin](https://cygwin.com/cygwin-ug-net/using-specialnames.html) does. A path of a drive letter and a colon without a leading slash names a host drive, and a symbolic link target of that form throws. Save data directory names are not mapped. A backslash becomes `/` on every host. `realpath` fails with `ENOENT` through a directory whose name ends in a dot or a space; `chdir` and `realpath` fail through a directory named `NUL`, and a lookup through a missing one gives `ENOTDIR` (seen on Windows 11). Not measured on a console

## remove [HostOpenName, fopen, opendir, rename]

## remove [Colons in guest names]

# libkernel

## remove [NativeMetadataPath, OpenNative, sceKernelUnlink, OpenPlaceholder]

# libSceUsbStorage

## change [the map requests]

- [the map requests](../../../core/libs/prx/libSceUsbStorage/Export.cpp) (libSceUsbStorage) - `sceUsbStorageRequestMap` and `sceUsbStorageRequestMapWSB` follow [shadPS4](https://github.com/shadps4-emu/shadPS4/blob/f68923fe807f657348e6719ce658bcbd0a2b1c72/src/core/libraries/usbd/usbstorage.cpp#L245-L279): the mount point is `/mnt/usb<id>` followed by the requested directory (the device root for a null or empty one), the last argument receives 0 and null outputs are skipped. The directory must exist on the device; a missing one, a `.` or `..` component, a backslash, a mount point longer than 127 bytes, a second map of the same host directory, nonzero flags or volume size, and a nonzero fourth `RequestMapWSB` argument throw, as their answers are unknown. Two names for one host directory, by letter case on a case-insensitive file system or through a symbolic link, count as the same directory. Unlike shadPS4, a directory that starts with `/mnt/usb` is not returned unchanged. The mapping limit SharpProspero names (0x80f40015) is not enforced. Closes when: measured on a PS5

# libkernel_sys

## change [symlinkat]

- [symlinkat](../../../core/libs/prx/libkernel_sys/Export.cpp) shares `symlink`'s target restrictions: absolute targets throw; a parent-directory target throws when the host would not follow it to the guest path it names, and also a valid one when the link is relative to a descriptor other than the current directory, because the check resolves the target against the current directory. Descriptor-relative destination paths have the same guest-root limitations as `mkdirat`; Windows requires symbolic-link privileges. Console behaviour is unverified.
