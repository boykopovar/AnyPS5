# libSceAvPlayer

## add Functional

- [Trick speed without video](../../../core/libs/prx/libSceAvPlayer/src/Source.cpp) (libSceAvPlayer) - whether a console accepts trick speed for a source with only audio enabled, and when it then ends, is unmeasured. Here no sound is handed out, as with video, and a request for audio drops what the clock has passed, so the source ends. Reverse speed and a looping source are left as they were.
