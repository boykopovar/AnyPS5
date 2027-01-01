# libkernel

## add Functional

- [poll on a number that is reused during the call](../../../core/libs/prx/libkernel/Socket/src/Udp.cpp) (libkernel) - on Linux and macOS `poll` can still throw that a descriptor is neither a socket, a pipe, a file, a directory nor a kqueue when another thread closes it and a new socket or kqueue takes its number while the call looks it up; Windows looks it up again. Read from the code, not run
