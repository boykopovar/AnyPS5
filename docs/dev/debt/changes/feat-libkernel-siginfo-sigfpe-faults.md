# libkernel

## add Functional

- [SA_SIGINFO SIGFPE fault handlers](../../../core/libs/prx/libkernel/System/src/Exception.cpp) (libkernel) - an x87 or SIMD floating-point exception in guest code does not run an `SA_SIGINFO` handler on `SIGFPE`; only a divide error (`#DE`, trapno 18) runs it, with `FPE_INTDIV`, under the conditions of `SA_SIGINFO fault handlers`. On Linux and Windows a `SIGFPE` handler installed with `sceKernelInstallExceptionHandler` receives the exception instead. Without one, Windows ends the process, and Linux passes it to the host `SIGFPE` action saved when the host fault handler was first installed: normally libc's crash reporter, which reports and passes it to the action it saved, the default action unless another host handler came first. A saved guest dispatcher, left by an earlier `SIGFPE` handler without `SA_SIGINFO`, is replaced by the default action. macOS installs no host fault handler, so there the exception, and a `#DE` too, ends the process.
