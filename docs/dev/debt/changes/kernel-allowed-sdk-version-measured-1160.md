# libkernel

## add Functional

- [sceKernelGetAllowedSdkVersionOnSystem on firmware 11.60](../../../core/libs/prx/libkernel/System/src/SoftwareVersion.cpp) (libkernel) - a payload process on a PS5 (firmware 11.60, two runs of three calls at 01:06 and 01:07 UTC on 2026-12-12 by the console's own clock, about 23:24 UTC on 2026-12-11 by the host's) got 0 and errno 0 from every call and wrote `0x11600fff` in 4 bytes: bytes 16 to 19 of a 64-byte buffer filled with 0xAB changed and no other byte did, so the count is a lower bound. That is the kernel firmware version that `kernel_get_fw_version` reported (`0x11600005`) with the 12 patch bits set, as on 12.70 and 13.60 in this file, while `sceKernelGetSystemSwVersion` reported "12.590.001" on this firmware. AnyPS5 writes the configured firmware version with the 12 patch bits set, `0x01000fff` by default. A title process was not measured.
