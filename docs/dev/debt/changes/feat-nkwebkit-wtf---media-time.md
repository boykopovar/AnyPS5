# libSceNKWebKit

## add Unknown function info

- [WTF::MediaTime JSON exports](../../../core/libs/prx/libSceNKWebKit/src/MediaTime.cpp) (libSceNKWebKit) - not compared with a console module. `MediaTime::toJSONObject` and `MediaTime::toJSONString` follow the pinned [MediaTime.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/MediaTime.cpp#L482-L518) and the 16-byte `WTF::MediaTime` layout of [MediaTime.h](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/MediaTime.h#L143-L149), returning a `WTF::JSONImpl::Object` with `value`/`invalid`, `numerator`, `denominator`, and `flags` (or only `value` for `DoubleValue`) and its JSON string serialization; a null `this` pointer throws `std::invalid_argument`, and an unreadable receiver throws `NotImplemented_nid_no_patch`. Closes when: compared with a console module.

## remove `_ZNK3WTF9MediaTime12toJSONObjectEv`

## remove `_ZNK3WTF9MediaTime12toJSONStringEv`
