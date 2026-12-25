# libSceVideoOut

## add Functional

- [Repeated events on an undrained queue](../../../core/libs/prx/libSceVideoOut/src/Event.cpp) (libSceVideoOut) - flip, vblank, pre-vblank and output-mode events that fire before the title collects them are counted in the one undelivered event, up to 15, and it carries the latest payload. [KytyPS5](https://github.com/KytyPS5/KytyPS5/blob/d3e325159e5ce6cdb580c6f6b360430489fd0cda/src/graphics/presentation/videoOut.cpp) and [shadPS4](https://github.com/shadps4-emu/shadPS4/blob/620a7e1348746cca129265ced1e489e5c127bc5a/src/core/libraries/kernel/equeue.h) do the same, and FreeBSD's `kqueue` reports one event per registration. The event has room for one count, which `sceVideoOutGetEventCount` reads. Not measured on a console. This replaces what the `sceKernelWaitEqueue` entry of libkernel says about VideoOut events; AMPR completions are still returned separately.
