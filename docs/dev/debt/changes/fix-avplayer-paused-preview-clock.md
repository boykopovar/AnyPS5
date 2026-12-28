# libSceAvPlayer

## add Functional

- The console's [paused clock behavior between picture timestamps](../../../core/libs/prx/libSceAvPlayer/src/Source.cpp) is unmeasured. When a paused preview starts the current seek epoch, the host keeps the later of the clock and picture time. A preview in an epoch already started by audio leaves the clock unchanged.
