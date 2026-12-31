# libSceAvPlayer

## add Functional

- When video starts playback between picture timestamps, the host [keeps the playback clock at or after the requested position](../../../core/libs/prx/libSceAvPlayer/src/Source.cpp) while returning the overlapping picture with its original timestamp. Console clock behavior for a video-first start, seek or stream change remains unmeasured.
