# libSceAudiodec.native

## add Functional

- [Decoder output validation](../../../core/libs/prx/libSceAudiodec.native/Export.cpp) - output capacity and result structures are checked before consuming decoder input. The existing bad-pointer errors are used for unwritable destinations as a host-safety fallback. The console's handling of read-only output and an output mapping changed during decode is unmeasured.
