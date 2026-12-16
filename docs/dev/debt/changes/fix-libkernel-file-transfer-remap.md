# libkernel

## add Functional

- [Pipe and socket transfers during a mapping change](../../../core/libs/prx/libkernel/File/src/Stdio.cpp) (libkernel, Windows) - a mapping call can move a whole block of shared memory, and a host call that uses the block at that moment fails. Disk reads and writes are retried (`RetryWhileReplaced`). Pipe and socket transfers are not, because a failed one may already have taken data from the peer, so one that overlaps a move can still fail.
