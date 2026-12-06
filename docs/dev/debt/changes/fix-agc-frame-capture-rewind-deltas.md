# libSceAgcDriver

## change [Frame capture deltas]

- [Frame capture deltas](../../../core/libs/prx/libSceAgcDriver/Execution/src/FrameRecorder.cpp) (libSceAgcDriver) - a capture stops when GPU work in flight at a delta neither completes nor parks every busy queue on a later CPU store and makes no progress for `APS5_FRAME_CAPTURE_STALL_MS` (60 s by default). A queue parked at a REWIND writes a delta from its worker when the title releases the REWIND, unless a title call holds the recorder at that moment; such releases are counted in the capture's warnings and their memory waits for the next recorded call, as does a REWIND the title released before its queue reached it.
