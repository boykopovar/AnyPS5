# libSceNKWebKit

## add Functional

- [WebCore::SecurityOriginData equality](../../../core/libs/prx/libSceNKWebKit/src/SecurityOriginDataEquality.cpp) (libSceNKWebKit) - not compared with a console module. `operator==` follows [SecurityOriginData.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/page/SecurityOriginData.cpp#L158-L164) and, for programs built for SDK version 9.00 or later, `std::variant` equality over the tuple/opaque layout: two valueless values are equal, a port that is not engaged is ignored, and a variant index other than 0, 1 or valueless throws unless both arguments are the same object. Older programs have the tuple alone. A null argument throws.

## remove `_ZN7WebCoreeqERKNS_18SecurityOriginDataES2_`
