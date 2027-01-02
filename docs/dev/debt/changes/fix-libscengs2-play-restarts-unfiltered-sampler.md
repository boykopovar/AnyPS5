# libSceNgs2.native

## change [sceNgs2VoiceControl sampler filter]

- [sceNgs2VoiceControl sampler filter](../../../core/libs/prx/libSceNgs2.native/src/Filter.cpp) (libSceNgs2.native) - throws: a filter param sent during a render (PS4 11.00 and PS5 accept it from the next render), PRE_SEND 2+k with another port patched, RunCommands filter commands (not run), a rate change under a filter. PLAY on a playing or paused custom sampler voice without an enabled filter plays on; the PS5 restarts a sampler voice either way, and the custom sampler was not measured. Not run: non-DC PAUSE. Measured on the PS5 libSceNgs2.native, firmware 3.20 and 4.03, run on a PC, not a console (ngs2-oracle-m12, m18): its sinf/cosf came from the PC's libm (console libm not run); this takes double sin/cos
