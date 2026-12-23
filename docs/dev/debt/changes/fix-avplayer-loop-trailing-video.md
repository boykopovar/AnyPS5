# libSceAvPlayer

## add Functional

- [Loop boundary](../../../core/libs/prx/libSceAvPlayer/src/Source.cpp) - in default sync mode at normal speed, when a looping movie's audio ends before its video, the next pass's audio is held back until the last decoded video frame of the current pass has been shown for its duration. The console's exact behavior at this boundary is unmeasured.
