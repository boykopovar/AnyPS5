# libc

## add Functional

- [GuestFaultCopy handler installation](../../../core/libs/prx/libc/src/specifics/linux/GuestFaultCopy.cpp) (libc, Linux x86-64) - the checked copies install `SIGSEGV` and `SIGBUS` handlers on first use. When `Install(AllSlots)` installs `SIGSEGV` and the `SIGBUS` `sigaction` then fails, `InstallOwned` returns false with the `SIGSEGV` handler already replaced and `g_active` advanced to the new generation; `Ready()` caches false, so later copies use `process_vm_readv`/`process_vm_writev`, and `Reinstall()` is gated on that cached value, so it never completes or rolls back the partial install. A signal through the replaced handler still chains to its saved previous action. `sigaction` for these two valid signals has not been observed to fail, and the failure branch is untested; a failed installation should restore the handlers it replaced, or the partial state needs a recovery path. Windows does not use this file.
