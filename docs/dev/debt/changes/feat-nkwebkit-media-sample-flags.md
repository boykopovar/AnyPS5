# libSceNKWebKit

## add Functional

- [WebCore::MediaSample flag queries](../../../core/libs/prx/libSceNKWebKit/src/MediaSampleFlags.cpp) (libSceNKWebKit) - console slots and SDK mapping unverified. For isSync, isNonDisplaying and hasAlpha the inferred flags slot is 17 before SDK 3 ([608](https://github.com/WebKit/WebKit/blob/5a12c04a0d361b7501778a0f172752d340be2795/Source/WebCore/platform/MediaSample.h#L57-L100)), 15 for SDK 3–8 ([610](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/MediaSample.h#L57-L98), [613](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/MediaSample.h#L61-L114)) and 13 from SDK 9 ([PS5 11.x](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/MediaSample.h#L78-L123)). SDK zero uses 613.
