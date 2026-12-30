# libSceNKWebKit

## add Functional

- [WebCore::MediaSample::toJSONString](../../../core/libs/prx/libSceNKWebKit/src/MediaSampleFlags.cpp) (libSceNKWebKit) - slot numbers, return ABI and invalid inputs unverified on console. Below SDK 3 the [608 base method](https://github.com/WebKit/WebKit/blob/5a12c04a0d361b7501778a0f172752d340be2795/Source/WebCore/platform/MediaSample.h#L112) returns a null String. Later versions use slots 2–4 for times and 8 for [presentation size](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/graphics/FloatSize.cpp#L69-L76) (7 from SDK 9). Only 613 returns a [12-byte size](../../../core/libs/prx/libSceNKWebKit/src/ProgramFloatTypes.hpp). The serializer and flag queries throw std::invalid_argument for unreadable receivers or slots, missing vtables and non-executable methods.
