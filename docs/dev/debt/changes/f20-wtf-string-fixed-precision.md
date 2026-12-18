# libSceNKWebKit

## add Functional

- [WTF::String fixed-precision formatting](../../../core/libs/prx/libSceNKWebKit/src/WtfStringFixedPrecision.cpp) - console ABI and execution are unverified. The nontrivial String return and formatter delegation follow pinned [WTFString.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/text/WTFString.cpp) and dtoa.cpp at the same revision. Formatting reuses this library's existing host numeric conversion helpers and its guest StringImpl allocator; host standard-library shortest conversion may differ from the console dtoa implementation on unmeasured inputs. Closes when: compared with a console module.
