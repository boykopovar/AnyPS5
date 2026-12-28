# libSceJxr

## change [Factories]

- [Factories](../../../core/libs/prx/libSceJxr/Export.cpp) (libSceJxr) follow [JXRGlue.c](https://github.com/4creators/jxrlib/blob/f7521879862b9085318e814c6157490dd9dbbdb4/jxrgluelib/JXRGlue.c#L334-L480) with LP64 layouts of `PKFactory`, `PKCodecFactory` and `PKFormatConverter`; console layouts, slot order and the ignored `uVersion` are unverified except that `PKCodecFactory` is 40 bytes with `Release` at offset 0x20, as reported by BunnyFl from the firmware 13.42 disassembly of `PKCreateCodecFactory`. Slots hold the guest-ABI exports of the same names. Null output pointers throw `std::invalid_argument`. Closes when: the console's factory structures are disassembled or measured on a PS5

## change [PKCodecFactory_CreateDecoderFromFile]

- [PKCodecFactory_CreateDecoderFromFile](../../../core/libs/prx/libSceJxr/Export.cpp) (libSceJxr) - not compared with a console module. Every name that reaches `PKCodecFactory_CreateCodec` gets the WMP decoder IID, so an openable file goes on to `Initialize` of the decoder `PKImageDecode_Create_WMP` makes. The prototype and LP64 `PKImageDecode` head (`Initialize` at 0, `fStreamOwner` at 96) are inferred from [JXRGlue.c](https://github.com/4creators/jxrlib/blob/f7521879862b9085318e814c6157490dd9dbbdb4/jxrgluelib/JXRGlue.c#L401-L431). Same order: no `.` returns -106, then `GetImageDecodeIID`, the private `rb` file stream, `PKCodecFactory_CreateCodec`, `Initialize` and `fStreamOwner`. A stream opened before a later failure is not closed, as in jxrlib. A null name throws. Closes when: compared with the console's libSceJxr.
