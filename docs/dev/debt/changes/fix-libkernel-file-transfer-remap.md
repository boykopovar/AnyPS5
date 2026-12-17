# libkernel

## add Functional

- [Pipe and socket transfers during a mapping change](../../../core/libs/prx/libkernel/File/src/Stdio.cpp) (libkernel, Windows) - a mapping call that moves a block of shared memory waits for disk reads and writes using that block (`HostTransfer`), because the host call fails while the pages are absent. Pipe and socket transfers are not covered: they can block for as long as the peer likes, and waiting for them would hang the mapping call, so one that overlaps a move can still fail. A buffer given to `setvbuf` is not covered either.
