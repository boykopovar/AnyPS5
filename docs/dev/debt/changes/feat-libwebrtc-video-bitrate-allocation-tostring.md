# libwebrtc

## add Public source implementations

- [webrtc::VideoBitrateAllocation::ToString](../../../core/libs/prx/libwebrtc/src/VideoBitrateAllocation.cpp) (libwebrtc) - follows [video_bitrate_allocation.cc](https://webrtc.googlesource.com/src/+/8d78f5de6c27b2c793039989ea381f1428fb0100/api/video/video_bitrate_allocation.cc), the same at M127 and M134, and returns the text as a guest `std::string`. The object is read as `video_bitrate_allocation.h` declares it: `uint32_t sum_` at 0, the 5 × 4 `optional<uint32_t>` bitrates from 4 with the engaged flag at +4 of each, `is_bw_limited_` at 164, 168 bytes in all; unverified on the console. An unreadable object faults and a null or unwritable result throws, where upstream would write through it. Closes when: the layout is compared with the console.
