# libSceAudiodec.native

## change [libSceAudiodec.native pending exports]

- [libSceAudiodec.native pending exports](../../../core/libs/prx/libSceAudiodec.native/Export.cpp) - the argument checks for caller-owned context initialization and termination, decoder creation and clearing, and the seven decode variants follow [firmware 13.42](https://github.com/boykopovar/AnyPS5/issues/19399#issuecomment-6848182372). Initialization of a caller-owned context is complete: both service IDs, the lock and the cleared codec flags, returning the Ajm initialization result, with an unwritable context returning the service error where the console would fault. Termination, decoder creation and clearing, and the seven decode variants call the services for ATRAC9, MP3 and M4AAC (see below); decoder creation for codec types 4, 6, 10, 11 and 12 still throws, as does a Decode2 variant given an access unit declared larger than 1 MiB and any other decode variant whose decoder asks for more than 1 MiB of input.

## add Functional

- [Module context and decoder deletion](../../../core/libs/prx/libSceAudiodec.native/Export.cpp) - the 32-byte snapshot includes both service IDs and the rwlock at offset 12 in the module context at 0xc014. The host opens the services and guest lock on first use. Firmware initializes them on load. The module uses the shared native AJM backend to finalize both IDs; it currently releases no service state. DeleteDecoderEx dispatch and its busy retry follow the [13.42 reading](https://github.com/boykopovar/AnyPS5/issues/19399#issuecomment-6848182372); only existing AJM/AJMI instances can be released. Unreadable input or unwritable output returns 0x807F0002 as a host fallback. Hardware results and busy service responses remain unmeasured.
