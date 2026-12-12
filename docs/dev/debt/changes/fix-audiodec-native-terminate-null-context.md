# libSceAudiodec.native

## add Unknown function info

- [sceAudiodecTerminate](../../../core/libs/prx/libSceAudiodec.native/Export.cpp) (libSceAudiodec.native) - firmware 13.42 disassembly shows a null context returns before any service call and without writing the return register, so the console return value is unknown; the host shim returns 0 as a deterministic fallback. A non-null context that `sceAudiodecInitialize` set up has its decoder instances destroyed, then its rwlock, then its Ajmi and Ajm IDs finalized, and the first failing status is returned; a context whose Ajm ID cannot be read returns 0x807F0002, and one whose readable ID it did not set up returns 0.
