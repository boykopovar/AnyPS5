# libSceAvPlayer

## add Unknown function info

- [PS4 video frame pitch](../../../core/libs/prx/libSceAvPlayer/src/Source.cpp) (libSceAvPlayer) - the console's PS4 alignment was not measured. A PS4 process gets video rows aligned to 64 bytes, as in shadPS4, and a PS5 process rows aligned to 256. Batman: Return to Arkham (CUSA02000) reads its 1920-wide movie with 1920-byte rows, which rules out 256.
