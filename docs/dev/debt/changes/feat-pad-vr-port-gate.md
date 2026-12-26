# libScePad

## change types 3 and 4 return `INVALID_ARG` for a valid user as a compatibility fallback

- [scePadOpen and scePadGetHandle for VR controller ports](../../../core/libs/prx/libScePad/Export.cpp) (libScePad) - types 3 and 4 follow bit 0x400 of param.json's `attribute3`. Without it they return `INVALID_ARG` (0x80920001) before the user and index are checked, as AC Mirage (PPSA07231, `attribute3` 0x00400000) answered in its own process on firmware 14.42 for users -1, 0x7ffffff0 and its own, and for index 1. With it, each logged-in user's port of each type opens once and reads as a disconnected controller: Resident Evil Village (PPSA01557, 0x08460440) held handles for both types in its own process on 14.42, and GT7 (PPSA01317) gave the user, index, reopen and close answers on 13.40 ([evidence](https://github.com/boykopovar/AnyPS5/pull/10935#issuecomment-6408526250)). An unknown user returns 0x809b0081, a payload's answer; the order of the user and index checks is not measured. Other pad and VR calls on these handles keep their old answers and are unmeasured

# libkernel

## change [sceKernelGetAppInfo](../../../core/libs/prx/libkernel/System/src/Process.cpp) (libkernel) - a pid other

- [sceKernelGetAppInfo](../../../core/libs/prx/libkernel/System/src/Process.cpp) (libkernel) - a pid other than the caller's and 0 throws, because AnyPS5 cannot know which other processes exist: a payload process (system software 13.09) got a record for pid 1 and 0x80020003 (`ESRCH`, errno 3) for its own pid + 1. Offset 0x4c holds param.json's `attribute3`, as two titles read it in their own processes on firmware 14.42 (PPSA01557, PPSA07231). `app_id` (offset 0) is 1, a guess; every other field is 0 except 0xffffffff at 0x50, although those titles read 0x2018 or 0x4018 at 0, 1 at 4 and 0x1d, 0x120 at 0x2c, 0x92 at 0x30, 0x20 at 0x3a, 2 at 0x49 and 0 at 0x50. The 0x58-byte extent was measured in a payload process only. Pid 0 gets the zeroed record without a title ID; a game's pid 0 record was not measured. An unwritable destination returns `SCE_KERNEL_ERROR_EFAULT` (0x8002000e) as a host-safety fallback, leaving errno as the caller had it
