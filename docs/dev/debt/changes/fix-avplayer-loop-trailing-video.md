# libSceAvPlayer

## add Functional

- [Loop boundary](../../../core/libs/prx/libSceAvPlayer/src/Source.cpp) - in default sync mode at normal speed, when a looping movie's audio ends before its video, the next pass's audio is held back until at most 100 ms of the current pass's video remain. That tolerance keeps the audio of titles that buffer ahead of the clock gapless; a video tail shorter than it is still dropped. The console's exact behavior at this boundary is unmeasured.
