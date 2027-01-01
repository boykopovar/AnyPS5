---
file: docs/dev/debt/libSceNet.md
section: Unknown function info
entry: sceNetRecv, sceNetRecvfrom and sceNetRecvmsg
action: change
---

Replace the entry with:

- [sceNetRecv, sceNetRecvfrom and sceNetRecvmsg](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) - zero-length TCP receives while connecting, after disconnect, or with a pending host error still use the host receive path. Error and output precedence in those states is unmeasured on a console. The established, error-free case follows FreeBSD 11.4's [`soreceive_generic`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/uipc_socket.c#L1568-L1583). A `MSG_WAITALL` receive that gets data in steps now returns what it has when `SO_RCVTIMEO` passes, as the libkernel side does after PR #33055, instead of giving each step its own full timeout. The per-step `receive_remainder` timeout still applies within the total; a sender that delivers one byte just before each step's timeout can no longer stall the call.
