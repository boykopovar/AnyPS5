# libSceMoveTracker

## add Silent stubs

- [Not-initialized early returns](../../../core/libs/prx/libSceMoveTracker/Export.cpp) (`sceMoveTrackerCalibrateReset`, `sceMoveTrackerCalibrateYaw`, `sceMoveTrackerCameraUpdate`, `sceMoveTrackerControllersUpdate`, `sceMoveTrackerGetState`, `sceMoveTrackerTerm`): constant pre-initialization guards returning `0x80ef0001` (`MoveTrackerNotInitialized`) without reading input pointers or changing state while `sceMoveTrackerInit` stops before setting initialized state; documented rather than throwing because callers query state or tear down before initialization. Closes when: `sceMoveTrackerInit` and runtime tracker state are implemented.
