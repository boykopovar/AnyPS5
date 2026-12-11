# libSceAvPlayer

## add Functional

- [AvPlayer demux read failures](../../../core/libs/prx/libSceAvPlayer/src/Source.cpp) follow the host player error transition even when FFmpeg reports end of input over an I/O failure. The console's read-error state and callback ordering are unverified.
