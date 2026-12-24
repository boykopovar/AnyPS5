# libkernel

## add Functional

- [Stacks of ended threads](../../../core/libs/prx/libkernel/Pthread/src/Thread.cpp) (libkernel) - on Windows an ended thread's stack is not handed to a later thread of the same size, where [a payload process on firmware 12.70](https://github.com/boykopovar/AnyPS5/issues/7700) got an old one back, and `sceKernelVirtualQuery` and `sceKernelQueryMemoryProtection` do not report it. As measured there it stays readable after a join or detach: the host thread ends on a stack of its own, and the oldest guest stacks are freed once all kept ones exceed 64 MiB. A stack of 1 MiB so stays readable until 64 more threads with stacks of that size have ended; one larger than 64 MiB is freed at once together with all older ones, and a failed thread creation frees them all. The initial thread's stack lies in the guest arena and is never freed. How long the console keeps one is not known. The topmost part holds host frames, so its contents differ from the console's.
