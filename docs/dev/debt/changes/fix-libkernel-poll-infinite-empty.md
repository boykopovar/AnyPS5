# libkernel

## add Functional

- [Infinite poll without waitable descriptors](../../../core/libs/prx/libkernel/Socket/src/Udp.cpp) (libkernel) - an infinite wait with no immediately ready descriptor or socket, pipe or kqueue waits for a guest signal through `pause` and returns `EINTR` when a handler runs, following [FreeBSD 11 poll(2)](https://man.freebsd.org/cgi/man.cgi?manpath=FreeBSD+11.0-RELEASE&query=poll&sektion=2). A cancellation request ends this wait, but not `poll`'s other waits, which are cancellation points in FreeBSD's libthr too. Console signal delivery and cancellation are unmeasured. Finite waits retain their existing timing behavior. PPSA59322 and PPSA99621 import `poll`.
