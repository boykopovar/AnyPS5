# libSceAjm.native

## add Functional

- [MP3 initialize](../../../core/libs/prx/libSceAjm.native/src/Ajm.cpp) (libSceAjm.native) - not measured on a console: an initialize job, or a control job with INITIALIZE, starts a new MP3 stream: it restarts the gapless segment with the total and skip counts the title set, as [KytyPS5](https://github.com/KytyPS5/KytyPS5/blob/d3e325159e5ce6cdb580c6f6b360430489fd0cda/src/libs/ajm.cpp#L572-L574) does for every codec, and also clears the decoded total and the decoder's history, as initialization does here for the other codecs. shadPS4 restarts the segment only on RESET.
