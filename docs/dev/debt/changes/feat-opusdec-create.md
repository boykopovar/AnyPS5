# libSceOpusDec

## change [sceOpusDecCancel, sceOpusDecCreate

- [sceOpusDecCancel, `-NcPFjTj5zU`, `EF6FftzF33M`, `I1ugumHd0+A`, `JZapTsLx0j0`, `VsujeTF0+xk`, `ZBx02KtHz2Y`, `ct42RpB2CaM`, `eJQx7Emrwb0`, `lFTdHt-AuKU`, `sr25irrwGBI` and `ygCoF49g3F0`](../../../core/libs/prx/libSceOpusDec/Export.cpp) (libSceOpusDec) - throw after the argument checks firmware 13.42's module makes before it tests the decoder state's magic at offset 0x88; that test and everything after it are not reproduced, as the state `main` creates does not carry that magic. The checks were read from disassembly and run under a CPU emulator on x86-64, not measured on a console; the NIDs' names are unknown and the parameter lists come from the module's register use, with neutral names. `JZapTsLx0j0` and `sr25irrwGBI` also check a channel mapping after these checks, which is not reproduced.

## add Functional

- [sceOpusDecCreate](../../../core/libs/prx/libSceOpusDec/Export.cpp) (libSceOpusDec) - the supplied PRX image (SHA-256 `723999389ee02c877bccc4cdd98eb41bf5548380b3a20bf0b95e099d935343b4`; firmware version unverified) shows `(state, sampleRate, channels)`, validation in that order, then the same worker as `sceOpusDecCreateEx` using a module-wide context. This implementation reuses `OpusDecoderLibrary::CreateEx` and a private shared context; unlike firmware's load-time initialization, the host creates it lazily. The load-time context creation error path is not established.
