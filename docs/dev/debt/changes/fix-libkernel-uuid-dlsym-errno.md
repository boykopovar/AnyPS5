# libkernel

## change [sceKernelDlsym]
- [sceKernelDlsym](../../../core/libs/prx/libkernel/Module/src/Module.cpp) (libkernel) - a failed lookup returns ESRCH (0x80020003). For handles 0 and -1 it also sets errno to 3, as measured on firmware 11.60 in a payload process (handle 0 in two runs, -1 in one; a title process may differ). No handle in that process gave a valid lookup, so errno for a missing name in a loaded module is not measured and stays unset here. An unreadable name is treated like a missing one, and an unreadable non-null result pointer returns EFAULT from a guarded write; both are host-safety choices, the console's handling of either invalid pointer is unmeasured.
