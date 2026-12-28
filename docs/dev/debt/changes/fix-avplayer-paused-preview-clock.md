# libSceAvPlayer

## add Functional

- [AvPlayer paused preview timing](../../../core/libs/prx/libSceAvPlayer/src/Source.cpp) preserves the paused clock when the first picture after a seek starts before the requested position. The console's exact clock behavior when polling a preview between picture timestamps is unmeasured.
