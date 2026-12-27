# libc

## add Functional

- [Windows crash report](../../../core/libs/prx/libc/src/specifics/windows/CrashReport.cpp) (libc) - the abort report and timed dump have no deadline under an attached debugger, while the loader lock prevents starting the watchdog, after process exit stops the watchdog, or when watchdog setup or termination fails. Attaching a debugger after the deadline is armed does not cancel it.
- [Windows crash report](../../../core/libs/prx/libc/src/specifics/windows/CrashReport.cpp) (libc) - flushes made by the guest `abort()` or a chained SIGABRT handler before the report can still hang. The deadline starts when the abort report starts.
