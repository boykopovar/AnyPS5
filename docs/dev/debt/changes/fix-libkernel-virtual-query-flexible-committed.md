# libkernel

## change [sceKernelVirtualQuery size and flags]

- [sceKernelVirtualQuery size and flags](../../../core/libs/prx/libkernel/DirectMemory/Export.cpp) (libkernel) - a thread's stack is reported in the host's range, not its own, and only the main thread sees its stack as one; unnamed ranges have no name (console: `anon:000`, `(NoName)`); pooled memory was not measured. All but reservations are committed, code and stacks are flexible, as in [an app](https://github.com/project-oops/obSCEne/blob/de5efc406319ade18df00654025494804405a7fb/reports/hardware/report-20261013-172400.log) (PS5 firmware 12.40); a payload process (13.590.001) reported them uncommitted. The rest follows that payload: flags other than 0 and 1 are `EINVAL`, then an address from 0x800000004000 up, then an unmapped one is `EACCES` (so is the 16 KiB window at `0x800000000000`), then `min(info_size, 72)` bytes are copied out, none for size 0; an unwritable `info` is `EFAULT`.
