# libkernel

## change [sceKernelGetLibkernelTextLocation]

- [sceKernelGetLibkernelTextLocation](../../../core/libs/prx/libkernel/Module/src/ModuleInfo.cpp) (libkernel) - what a title process gets is not measured. This returns 0 and the main program's first segment, as [fpPS4](https://github.com/red-prig/fpPS4/blob/04cefd43e6fddd1ab033e7980cd356d14c964905/kernel/ps4_libkernel.pas#L338-L348) does. A payload process on PS5 firmware 13.60 and on firmware 11.60 (two runs) got 0 with address 0 and size 0, though libkernel's text was at 0x800000000 on 13.60. A null address or size faulted on 13.60. On 11.60 a null address and a null size each raised signal 11; with the size null, `address` read 0 after the call (it had been preset to 0xaaaaaaaaaaaaaaaa), and with the address null, `size` kept its preset. Here a null argument throws. libkernel.sprx and libkernel_sys.sprx export the function at the same address.
