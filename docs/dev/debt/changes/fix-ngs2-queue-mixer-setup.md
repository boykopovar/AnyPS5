# libSceNgs2.native

## add Functional

- [NGS2 mixer setup during rendering](../../../core/libs/prx/libSceNgs2.native/src/Voice.cpp) - Console timing is unverified for custom submixer setup, mastering setup and output selection during a render. Both host libraries apply accepted changes at the next grain. Channel queries and UserFx2 control callbacks see the queued setup immediately.
