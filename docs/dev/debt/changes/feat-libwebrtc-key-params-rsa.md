# libwebrtc

## change [Source revision]

- [Source revision](../../../core/libs/prx/libwebrtc/Export.cpp) (libwebrtc) - the module's exact WebRTC revision is not identified. The `webrtc::EcnMarking` in its `rtc::ReceivedPacket` constructor name places it at or after [3073c4809c](https://webrtc.googlesource.com/src/+/3073c4809cd41081b08f8f2aed61d18df9612360) (October 2024), which moved `EcnMarking` from `rtc` to `webrtc`; its `rtc::` names and `InterleavedView` resampler overloads place it at or before M134 ([branch-heads/6998](https://webrtc.googlesource.com/src/+/8d78f5de6c27b2c793039989ea381f1428fb0100)). The exports below follow code that is the same at M127 ([branch-heads/6533](https://webrtc.googlesource.com/src/+/e0b28a6a81a989c1f5c89e30fcd247870047390d)) and M134 unless their entry says otherwise. Nothing is checked on the console. Closes when: the revision is identified and the exports are compared with the console.
