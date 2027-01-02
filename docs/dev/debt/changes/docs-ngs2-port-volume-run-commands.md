# libSceNgs2.native

## change [NGS2 port volume]

- [NGS2 port volume](../../../core/libs/prx/libSceNgs2.native/src/Voice.cpp) (libSceNgs2.native) - The PS4 library treats subnormal port volumes as zero when mixing. [PS4 11.00 measurements](https://github.com/boykopovar/AnyPS5/pull/13938) cover ±1e-40 with the default map. The exact threshold and explicit matrix cases are unverified. PS4 clamps param 0x2 to [-4, 4]. Command 6 is absent on PS4 and uses that range here. PS5 3.20 and 4.03 on PC clamp to [0, 32], keeping NaN and -0, also from a submixer user-fx handler. Command 6 takes the low 32 bits as a float, ignoring numValues and flags. A port past the count throws for param 0x2 and GetPortInfo. For a port volume or matrix command past the count, RunCommands returns 0x804A8357 and applies none of the batch.
