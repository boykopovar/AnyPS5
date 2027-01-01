# libkernel

## change [sceKernelHasTrinityMode](

- [sceKernelHasTrinityMode](../../../core/libs/prx/libkernel/System/src/Process.cpp) (libkernel) - a PS5 Pro and a title process remain unmeasured. A base PS5 payload (firmware 13.590.001) returned 0 in three calls, with `sceKernelGetMainSocId` 0x840f80, matching the host. A payload process on firmware 11.60 also returned 0 with errno 0 in two calls; its console model was not recorded. [Backport](https://github.com/danthespal/Backport/blob/5ba843c5ea51caad30ac05e830302bc1b8707f3c/FINDINGS.md?plain=1#L246) says it reads `hw.sce_main_socid`; [OpenAGC](https://github.com/OpenAGC/OpenAGC/blob/03484809c29fee4dc9fc3a4d61743749899ef5ca/src/driver_prospero.c#L333-L340) compares that id with its low five bits cleared to 0x840fc0. The `int (void)` prototype comes from PPSA34114 01.000.005: no argument is set and the result is tested for nonzero.
