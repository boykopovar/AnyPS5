# libkernel

## add Functional

- [waitpid with WNOWAIT](../../../core/libs/prx/libkernel/System/src/Process.cpp) (libkernel) - on Linux and macOS guest `WNOWAIT` (8) runs through the host `waitid`, which leaves the child waitable as FreeBSD 11's `kern_wait6` does. macOS's `waitid` reports no resource usage, so there `wait4` with `WNOWAIT` and a usage pointer throws once a child is found. On Windows `WNOWAIT` is ignored and the wait reaps the child. Not measured on a console.
