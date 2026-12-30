# libSceNet

## add Functional

- [sceNetEpollWait](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) - when more sockets are ready than `maxevents`, successive waits go round robin through them, as [Linux epoll_wait(2)](https://man7.org/linux/man-pages/man2/epoll_wait.2.html) documents and as FreeBSD 11.4's `kqueue_scan` (`sys/kern/kern_event.c`) does by putting a reported level-triggered event back at the tail of its queue. Here the order is ascending descriptors starting after the last one reported by that epoll, not the order in which the sockets became ready. The order on a console is not measured. Completed resolver lookups take their turn in the same order under their resolver IDs, as shadPS4 waits on both through [one host epoll](https://github.com/shadps4-emu/shadPS4/blob/d4d90f3e2d2ae4fe396c881f36c6590278020256/src/core/net/guest_net.cpp#L1485-L1622).
