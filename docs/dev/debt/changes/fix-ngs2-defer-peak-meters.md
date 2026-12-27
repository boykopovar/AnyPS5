# libSceNgs2.native

## add Unknown function info

- [NGS2 peak meter controls during rendering](../../../core/libs/prx/libSceNgs2.native/src/Voice.cpp) - The host validates sampler and submixer meter modes at submission and applies them on the next grain. The timing of mode changes and invalid-mode errors during a UserFx callback is unverified on hardware.
