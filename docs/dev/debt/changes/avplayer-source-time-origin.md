# libSceAvPlayer

## add Unknown function info

- [Source time origin](../../../core/libs/prx/libSceAvPlayer/src/Source.cpp) uses the demuxer's format-level first presentation time as playback time zero, preserves offsets between tracks and translates seeks back to the demuxer's timestamp domain. An unknown origin uses zero. This follows [FFmpeg's demux seeking contract](https://ffmpeg.org/doxygen/trunk/group__lavf__decoding.html) and the player's source-relative duration and position API. Console behavior for edited timelines and a retail run remain unverified.
