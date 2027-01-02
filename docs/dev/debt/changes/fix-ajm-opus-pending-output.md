# libSceAjm.native

## add Functional

- [Opus drain result](../../../core/libs/prx/libSceAjm.native/src/Ajm.cpp) - console result flags when queued PCM exhausts the output before the next packet are unmeasured. With input available, a drain that fills the output counts as progress, as in the MP3 path. If no queued frame fits, the job reports insufficient room as it does for a fresh packet.
