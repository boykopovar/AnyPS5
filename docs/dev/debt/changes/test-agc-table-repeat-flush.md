# libSceAgcDriver

## add Functional

- [Profile output](../../../core/libs/prx/libSceAgcDriver/Execution/src/ProfileOutput.cpp) (libSceAgcDriver) - the writer is never destroyed, so that a DLL detach cannot deadlock on its thread. An exit without `StopProfileOutput_nid_no_patch` or `Flush` loses the lines still queued; the driver's shutdown stops it. A failed write to stderr ends the writer thread, and only the next `Write` or `Flush` reports it.
