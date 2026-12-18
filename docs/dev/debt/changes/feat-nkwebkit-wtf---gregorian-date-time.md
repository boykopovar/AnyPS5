# libSceNKWebKit

## add Additional callable exports

- [WTF::GregorianDateTime(double, LocalTimeOffset)](../../../core/libs/prx/libSceNKWebKit/src/GregorianDateTime.cpp) (libSceNKWebKit) - implements the `C1` and `C2` constructors from pinned [`GregorianDateTime.cpp`](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/GregorianDateTime.cpp#L43-L60) using `GuestCopyOut_nid_no_patch` for guest pointer validation. Closes when: compared with a console module.

## remove `_ZN3WTF17GregorianDateTimeC1EdNS_15LocalTimeOffsetE`

## remove `_ZN3WTF17GregorianDateTimeC2EdNS_15LocalTimeOffsetE`
