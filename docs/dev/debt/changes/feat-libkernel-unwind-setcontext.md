# libkernel

## remove [__Ux86_64_setcontext]

## add Unknown function info

- [__Ux86_64_setcontext](../../../core/libs/prx/libkernel/System/src/UserContext.cpp) (libkernel) - follows the FreeBSD branch of libunwind v1.1's [`setcontext.S`](https://github.com/libunwind/libunwind/blob/v1.1/src/x86_64/setcontext.S#L63-L106), which firmware 13.42's `libkernel.sprx` matches with every context offset 0x30 higher, as [disassembled and emulated](https://github.com/boykopovar/AnyPS5/pull/11215#issuecomment-6417262909); not run on a console. So the FXSAVE image is read at +0x120, where `getcontext` stores `mc_lbrfrom`. `r11` gets the flags of the `sigprocmask` syscall as FreeBSD's `sysret` returns them, with AF clear where `xor` leaves it undefined. A reserved MXCSR bit faults by the host's MXCSR mask, not the console's. Faults go through `GuestFault_nid_no_patch` instead of raising SIGSEGV or SIGBUS.
