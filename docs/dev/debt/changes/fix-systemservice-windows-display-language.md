# libSceSystemService

## change reads the host language through

- [sceSystemServiceParamGetInt](../../../core/libs/prx/libSceSystemService/Export.cpp) (libSceSystemService) - `auto` reads `LC_ALL`, `LC_MESSAGES`, `LANG` and `LANGUAGE` on Linux, `GetUserPreferredUILanguages` followed by the regional locale from `GetUserDefaultLocaleName` on Windows, and `CFLocaleCopyPreferredLanguages` on macOS. The Windows source was tested with simulated API responses on Linux. Native Windows and macOS results are unverified. Separate copies of the inline resolver can resolve the host again and print their own fallback notices.
