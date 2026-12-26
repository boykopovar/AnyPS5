# libSceAjm.native

## add Functional

- [DTS encoder setup](../../../core/libs/prx/libSceAjm.native/src/Ajm.cpp) (libSceAjm.native) - codec 0xa supports the setup job observed in [libSceDtsEnc on firmware 13.42](https://github.com/boykopovar/AnyPS5/issues/21863#issuecomment-6940149738): job 0x6001 with a 0x10-byte record (channels 6, rate 48000, mode 0 or 2, reserved zero). FFmpeg has a DTS encoder named `dca`, but it is experimental and the stock recipe leaves it out as it leaves out `ac3`, so every setup job reports a fatal codec error and the instance is released by `sceDtsEncCreateEncoder`; encoding and other codec 0xa jobs throw.