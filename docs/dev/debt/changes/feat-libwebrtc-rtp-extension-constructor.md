# libwebrtc

## add Public source implementations

- [webrtc::RtpExtension::RtpExtension(string_view, int)](../../../core/libs/prx/libwebrtc/src/RtpExtension.cpp) (libwebrtc) - follow [rtp_parameters.cc](https://webrtc.googlesource.com/src/+/8d78f5de6c27b2c793039989ea381f1428fb0100/api/rtp_parameters.cc), the same at M127: `uri` from the `string_view` (taken as data and size), `id`, and `encrypt` false. The `uri` takes 15 bytes inline or `size | 15` from the guest `operator new` as `RtpExtension.cpp` frees it; neither is checked on the console. An unreadable `uri` or an unwritable object faults. Closes when: compared with the console.
