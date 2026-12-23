# libkernel

## change [hw.realmem]

- [hw.realmem](../../../core/libs/prx/libkernel/System/src/SystemConfiguration.cpp) (libkernel) - `hw.physmem` and `hw.realmem`, by name and as {`CTL_HW`, 5} and {`CTL_HW`, 12}, return -1 with `ENOENT` for a read and a size query and leave the buffer and length alone; a write returns `EPERM`. Payload processes on PS5 firmware 12.70 and a PS5 Pro on 13.60 measured the reads, and the 13.60 one the write. For a title process, [PS5Term's notes](https://github.com/phantomptr/ps5term/blob/00.001.005/docs/superpowers/plans/2026-11-07-native-system-tools.md) say both names do not exist on a 13.60 console, without the errno. Dolphin (RetroArch's `dolphin_libretro` core) reads `hw.realmem` without checking the result.

## change [vm.overcommit]

- [vm.overcommit](../../../core/libs/prx/libkernel/System/src/SystemConfiguration.cpp) (libkernel) - `sysctlbyname` returns -1 with `ENOENT` without changing the caller buffer or length for reads, size queries, a null length and writes. A payload process on a PS5 (firmware 12.70) measured the read, size-query and null-length cases; a PS5 Pro payload process (13.60) reproduced them and measured the write as `ENOENT` too. `sysctlnametomib` also returns `ENOENT`. A title process was not measured. Firmware 10.01 kernel data contains a read-write node holding 0, so the missing name appears to be process/namespace visibility rather than absence from the kernel. PS5MC (PPSA99420) probes the name in mimalloc's overcommit detection.
