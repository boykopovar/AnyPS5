# libkernel

## add Functional

- [sceKernelHasTrinityMode on firmware 11.60](../../../core/libs/prx/libkernel/System/src/Process.cpp) (libkernel) - a payload process on a PS5 (firmware 11.60, 2026-11-08 06:15 UTC) returned 0 with errno 0 in two calls, without a fault, as AnyPS5 does. The console model was not recorded in that run; a PS5 Pro and a title process remain unmeasured.
- [sceKernelGetProsperoSystemSwVersion on firmware 11.60](../../../core/libs/prx/libkernel/System/src/SoftwareVersion.cpp) (libkernel) - a payload process on a PS5 (firmware 11.60, 2026-11-06 20:38 UTC) called with the leading size field set to 0x28 got 0 and errno 0, the string "11.600.005" at offset 8 and `0x11600005` at 0x24, which is the kernel firmware version that `kernel_get_fw_version` reported, while `sceKernelGetSystemSwVersion` reported "12.590.001" in the same run. The leading field stayed 0x28 and the 24 bytes from 0x28 on kept their fill. AnyPS5 writes the configured firmware version instead, `0x01000000` ("01.000.000") by default, in the same text format. Only this one size was measured on firmware 11.60.
