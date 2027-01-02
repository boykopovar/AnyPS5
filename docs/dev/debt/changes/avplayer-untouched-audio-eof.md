# libSceAvPlayer

## add Functional

- [AvPlayer end of playback](../../../core/libs/prx/libSceAvPlayer/src/Source.cpp) (libSceAvPlayer) - The console's stop timing when a title enables audio but never takes it is unmeasured. During normal synchronized playback, after the demuxer reaches the end, the pictures run out and the clock reaches the known movie duration, untouched audio no longer holds the movie open. Taking even one audio frame keeps the usual drain requirement.
