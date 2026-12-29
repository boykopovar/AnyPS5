# libs

## add Functional

- [Windows library build](../../../core/libs/CMakeLists.txt) (libs) - compiled with `-mno-red-zone`: GCC otherwise keeps the locals of a System V leaf function below RSP (Clang 23 does not for a Windows target), and Windows writes its exception frame there before a handler that resumes the fault runs. Hand-written assembly is not covered. FFmpeg's resampling routines and its fast horizontal scalers, linked into libSceAjm, libSceAudiodec, libSceAvPlayer, libSceVdecCore and libSceVideodec2, keep pointers at `[rsp-8]` and `[rsp-0x10]`; they store to FFmpeg's own buffers and to the host buffers that [`Ajm.cpp`](../../../core/libs/prx/libSceAjm.native/src/Ajm.cpp) and [`Source.cpp`](../../../core/libs/prx/libSceAvPlayer/src/Source.cpp) pass to `swr_convert`, which take no resumed fault. Guest leaf functions are the relinker's `--frame-red-zone`.
