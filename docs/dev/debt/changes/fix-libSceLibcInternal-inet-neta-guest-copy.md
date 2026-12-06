# libSceLibcInternal

## add Unknown function info

- [inet_neta](../../../core/libs/prx/libSceLibcInternal/InetNeta.cpp) (libSceLibcInternal) - formats the dotted-quad prefix into a local buffer before `GuestCopyOut_nid_no_patch`, leaving the destination untouched on `EMSGSIZE` and returning null with `EFAULT` for a null or unwritable destination as a host-safety fallback where FreeBSD and the console fault.
