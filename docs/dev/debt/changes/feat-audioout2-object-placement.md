# libSceAudioOut

## add Functional

- [AudioOut2 object port placement](../../../core/libs/prx/libSceAudioOut/src/AudioOut2Port.cpp) (libSceAudioOut) - what a console plays on two speakers is not measured. Spread (4), reset state (6), restricted (9), mix-to-main gain (10) and the height-aware context attributes are ignored, and so is every placement attribute on other port types. A mono object port (type `0x1xx`) uses passthrough (5, 1 left, 2 right), else ambisonics (8, `0x40` + ACN 0 to 35 in SN3D or FuMa 0 to 15, decoded with the projection of the pan law), else position (3, X right, Y up, Z front), panned with equal power between speakers at +30 and -30 degrees without regard to distance. The ids follow SharpProspero, the FuMa range KytyPS5 and SharpEmu. A port without any of the three plays at full level on both sides. Closes when: the levels are compared with a PS5 and spread is applied.
