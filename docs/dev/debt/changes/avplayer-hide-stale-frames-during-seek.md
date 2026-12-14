# libSceAvPlayer

## add Functional

- [sceAvPlayerJumpToTime](../../../core/libs/prx/libSceAvPlayer/src/Source.cpp) suppresses audio and video from the old playback position while an explicit jump is pending. A jump replaced during the demux seek does not publish its clock, flush queues or announce completion. The PS5 behavior for overlapping requests and calls made before the jump completion event remains unverified.
