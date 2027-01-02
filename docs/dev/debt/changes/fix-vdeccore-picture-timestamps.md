# libSceVdecCore

## add Functional

- [sceVdecCoreSetDecodeInput and sceVdecCoreGetDecodeOutput](../../../core/libs/prx/libSceVdecCore/Export.cpp) (libSceVdecCore) - the host associates PTS and DTS with the access unit FFmpeg selects for the picture's user data, including missing timestamps. If FFmpeg supplies no packet reference, the host uses the frame's own timestamps and reports absent values as invalid. Console behaviour for reordered pictures, missing timestamps and access units containing multiple pictures is unmeasured.
