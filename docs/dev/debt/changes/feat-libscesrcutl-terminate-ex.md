# libSceSrcUtl

## add Functional

- [sceSrcUtilityTerminateEx](../../../core/libs/prx/libSceSrcUtl/Export.cpp) (libSceSrcUtl) - reads the 32-bit AJM context its argument points to, finalizes it and returns that result. Firmware 13.42 first unregisters AJM codec 19 (0x13) through libSceAjmi and returns that result if it is not 0 ([disassembly](https://github.com/boykopovar/AnyPS5/issues/21839#issuecomment-6939058941), not measured on a console); AJM here creates codec 19 unregistered, so that call is not made. A null pointer throws through `NotImplemented_nid_no_patch`, because the firmware returns there without setting a result; an unreadable one calls `GuestFault_nid_no_patch`, as the console faults on it. The firmware repeats either call after `sceKernelUsleep(1000)` while it returns `0x80931007`; AJM here never returns that code, so no retry is made.
