# libSceNgs2.native

## add Functional

- [NGS2 reverb and loop controls sent during a render](../../../core/libs/prx/libSceNgs2.native/src/Voice.cpp) (libSceNgs2.native) - events and I3DL2 parameters of a reverb rack voice, and EXIT_LOOP of a sampler, take effect at the next grain, as the other buffered controls do. The console's timing is not measured. A reverb setup sent during a render still throws.
