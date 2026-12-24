# libSceAjm.native

## add Functional

- [DTS encoder setup](../../../core/libs/prx/libSceAjm.native/src/Ajm.cpp) (libSceAjm.native) - codec 0xa supports the setup job observed in [libSceDtsEnc on firmware 13.42](https://github.com/boykopovar/AnyPS5/issues/21863#issuecomment-6940149738): job 0x6001 with a 0x10-byte record (channels 6, rate 48000, mode 0 or 2, reserved zero). FFmpeg has no DTS encoder, so every setup job reports a fatal codec error and the instance is released by `sceDtsEncCreateEncoder`; encoding and other codec 0xa jobs throw.

# libSceDtsEnc

## change [sceDtsEncCreateEncoder, sceDtsEncDeleteEncoder]

- [sceDtsEncCreateEncoder and sceDtsEncDeleteEncoder](../../../core/libs/prx/libSceDtsEnc/Export.cpp) (libSceDtsEnc) - after the argument checks create runs the AJMI setup job and keeps one encoder per process; delete releases the instance and accepts only the live handle. The check chain and the delete codes were measured on a PS5 Pro at firmware 13.60 ([reading](https://github.com/boykopovar/AnyPS5/issues/28574#issuecomment-8025950310)); the AJMI call sequence and the setup record follow the 13.42 disassembly. Encode, EncodeAsync, Flush, WaitEncode and IsEncoding keep their no-encoder answers; their live-handle semantics stay unread.