# libSceAppInstUtil

## change throw on every call

- [sceAppInstUtilAppGetIrremovableAppList2, sceAppInstUtilGetAddons2, sceAppInstUtilAppUnInstall3, sceAppInstUtilGetContentSize3](../../../core/libs/prx/libSceAppInstUtil/Export.cpp) throw on every call. Their names and NIDs are confirmed defined function exports in the pinned [PS5 13.60 inventory](https://github.com/xdCloudy/PS5-13.60-Function-Stub-Library/blob/bfec40deb4c47a17d7603ee2bc79aa6862c0c56b/data/firmware-13.60/libsceappinstutil-783ade3c34.jsonl); signatures and behavior remain unknown. Parameterless `int` declarations are import placeholders, not verified prototypes or working implementations.
