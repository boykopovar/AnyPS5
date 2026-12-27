# libc

## change [Run report]

- [Run report](../../../core/libs/prx/libc/src/RunReport.cpp) (libc) - the report is written when the run ends through exit or _exit, and on Linux and macOS when the entry returns (an atexit hook). A run that ends in std::terminate (an exception nothing caught, such as a function that is not implemented) writes it with exit `abort` and reason `runtime-stop` before the terminate handler runs; a run that crashes on a signal, calls abort itself or is killed writes no report. The terminate-path child-process tests and the junction test have run on Windows; the other child-process tests are built on Linux and macOS only. On Windows the return-from-entry hook is not installed (exit handlers of a DLL run inside the loader lock) so only exit and _exit write a report there. The macOS code has not been run. `--aps5-report` stays in the guest's argv.
