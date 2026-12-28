# libSceAvPlayer

## add Functional

- [AvPlayer video seeks](../../../core/libs/prx/libSceAvPlayer/src/Source.cpp) keep the picture whose presentation interval contains the requested time. When FFmpeg supplies no picture duration or presentation timestamp, the player still estimates the interval from the stream rate. The console's exact selection at a seek boundary is unmeasured.
