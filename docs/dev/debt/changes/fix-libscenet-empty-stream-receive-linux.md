# libSceNet

## change zero-length TCP receives while connecting

- [sceNetRecv, sceNetRecvfrom and sceNetRecvmsg](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) - on Windows and Linux, zero-length TCP receives while connecting, after disconnect, or with a pending host error still use the host receive path; on macOS every zero-length TCP receive does. Error and output precedence in those states is unmeasured on a console. The established, error-free case follows FreeBSD 11.4's [`soreceive_generic`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/uipc_socket.c#L1568-L1583).
