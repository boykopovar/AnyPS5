# libSceOpusCeltEnc

## add Functional

- [sceOpusCeltMultistreamEncCreate and sceOpusCeltMultistreamEncCreateEx](../../../core/libs/prx/libSceOpusCeltEnc/Export.cpp) keep the firmware 13.42 argument checks, then zero a 0x2A0-byte state (the size of the first post-check call in that disassembly), write the 0x17B2 marker at +0x98, and create a libopus multistream encoder as `OPUS_APPLICATION_RESTRICTED_CELT`. The remaining state words, CreateEx context validation, replacement after a failed create, and whether packets match the console are unmeasured. `sceOpusCeltMultistreamEncCtl` still throws through `NotImplemented_nid_no_patch` past its checks. There is no multistream Destroy or Encode export in this library, so a created encoder is retired only by a later create over the same state pointer. Closes when: a console run records the created state and Ctl answers
