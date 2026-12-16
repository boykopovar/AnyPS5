# libSceSrcUtl

## add Functional

- [sceSrcUtilityTerminateEx](../../../core/libs/prx/libSceSrcUtl/Export.cpp) (libSceSrcUtl) - reads the 32-bit AJM context its argument points to, unregisters AJM codec 19 (0x13) from it and returns that result if it is not 0, and otherwise finalizes the context and returns that result, as firmware 13.42 does ([disassembly](https://github.com/boykopovar/AnyPS5/issues/21839#issuecomment-6939058941), not measured on a console). A null pointer throws through `NotImplemented_nid_no_patch`, because the firmware returns there without setting a result; an unreadable one calls `GuestFault_nid_no_patch`, as the console faults on it. The firmware repeats either call after `sceKernelUsleep(1000)` while it returns `0x80931007`; AJM here never returns that code, so no retry is made.
