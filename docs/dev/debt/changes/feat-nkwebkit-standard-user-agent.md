# libSceNKWebKit

## add Functional

- [standardUserAgent and standardUserAgentForURL](../../../core/libs/prx/libSceNKWebKit/src/WebCoreUserAgent.cpp) (libSceNKWebKit) - not compared with a console module. The browser version is `Version/14.0` for programs built for system versions before 6.00, `Version/15.4` for 6.00 to 8.xx and for programs without a version, and `Version/17.0` from 9.00, as in the WebKit sources on [Sony's page](https://www.playstation.com/en-us/oss/ps5/webkit/) for 3.00 to 5.00, 6.00 to 8.00 and 9.00 to 14.00. Programs built before 3.00 also get `Version/14.0`, where Sony's sources for 1.00 to 2.30 say `Version/13.0`. All are built without `HAS_GETENV_NP`, so the platform part is always `PlayStation/0.00`; a console build that reads `SYSTEM_SOFTWARE_NAME` and `SYSTEM_SOFTWARE_VERSION` through `getenv_np` would differ. The strings are created once and never freed; null `String` pointers throw instead of faulting. Closes when: compared with a console module.

## remove `_ZN7WebCore17standardUserAgentERKN3WTF6StringES3_`

## remove `_ZN7WebCore23standardUserAgentForURLERKN3WTF3URLE`
