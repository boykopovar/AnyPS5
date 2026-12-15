# relinker

## add Functional

- [Executable preinitializers](../../../core/relinker/elfpatcher/src/linux/LinuxElfPatcher.cpp) remain unsupported on Windows and macOS and for the SCE tags and FreeBSD startup protocol on Linux. Linux passes the standard tags for System V and GNU `ET_DYN` inputs to the host loader. The array must fit within a readable load segment. Main executable init and fini metadata remains unsupported.
