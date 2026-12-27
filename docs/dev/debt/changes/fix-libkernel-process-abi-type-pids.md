# libkernel

## change [sceKernelGetProcessAbiType]

- [sceKernelGetProcessAbiType](../../../core/libs/prx/libkernel/System/src/Process.cpp) (libkernel) answers as payload processes on a PS5 did: 1 for the own pid, -1, the parent and pids 1 and 50, 0 for pids 0, 2, 3, 4, 5 and 10, and `0x80020003` with errno 3 (`ESRCH`) for -2, 100, 77777, 999999, `INT_MAX` and `INT_MIN` (firmware 11.60, two runs; 12.70 and 13.60 agree where they were tried). Every other pid gets `ESRCH`, because no other process exists here; on the console it may name a system process, which would read 0 or 1. What the values mean, which process pid 0 names, whether the export uses a second argument (a 16-byte buffer was not written) and what a title process reads are unknown. PS5_MihawkOS (`mihawk-99/PS5_MihawkOS`, PPSA99170) imports it.
