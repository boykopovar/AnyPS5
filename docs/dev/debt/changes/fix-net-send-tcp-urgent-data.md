# libSceNet

## add Functional

- [sceNetSend](../../../core/libs/prx/libSceNet/Export.cpp) - connected TCP sockets support the `MSG_OOB` flag (`0x1`) through the host urgent-data send operation, with one successful host transfer so chunking cannot introduce intermediate urgent marks. The flag and protocol restriction follow [FreeBSD send(2)](https://man.freebsd.org/cgi/man.cgi?query=sendmsg&sektion=2&manpath=FreeBSD+12.0-RELEASE+and+Ports) and native TCP; the libSceNet 13.42 wrapper was observed to forward flags to the kernel ([#11037](https://github.com/boykopovar/AnyPS5/pull/11037#issuecomment-6400759240)). Console urgent-pointer, large-send and error-ordering equivalence remain unmeasured, as do the non-Windows host implementations. The other send and receive entry points still do not support this flag. PPSA38500 imports sceNetSend ([#27523](https://github.com/boykopovar/AnyPS5/discussions/27523)).
