# libSceVideoOut

## add Functional

- [sceVideoOutSubmitEopFlip](../../../core/libs/prx/libSceVideoOut/src/Buffer.cpp) rejects an unwritable token output with `INVALID_ADDRESS` before taking a reservation; what the console returns there, and where that check falls among the handle, mode, index and queue-capacity checks, is unmeasured. A token that turns unwritable before the write keeps its reservation until the port closes, as the driver cannot release one. The probe and the copy each run the host-write hook under `VideoOutDriver::mutex`, which can take the GPU mutex and sync pending GPU writes, so a token overlapping a pending GPU write can hold up vblank and presentation; no stall or deadlock was observed.
