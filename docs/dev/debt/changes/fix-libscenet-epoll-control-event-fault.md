# libSceNet

## change a [firmware 13.590.001 payload probe](https://github.com/boykopovar/AnyPS5/pull/19164#issuecomment-6849708727)

- [sceNetEpollControl](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) - an ADD or MOD whose event cannot be read calls `GuestFault_nid_no_patch`: a [firmware 13.590.001 payload probe](https://github.com/boykopovar/AnyPS5/pull/19164#issuecomment-6849708727) with a valid epoll, a kernel UDP socket and an unreadable ADD event at 0x1000 raised SIGSEGV before returning, and a separate [MOD probe on the same firmware](https://github.com/boykopovar/AnyPS5/pull/19164#issuecomment-6876123195) reported the same after a successful ADD and MOD with valid events. An unreadable event with an invalid epoll or socket id was not measured; here it faults too, as the event is read first. ADD on an existing registration returns `EADDRINUSE` and MOD on a missing one `ENOENT`. DEL ignores the event pointer; DEL with an unreadable event was not measured.
