# libSceAppContent

## add Functional

- [Download partition shrink](../../../core/libs/prx/libSceAppContent/Export.cpp) (libSceAppContent) - `sceAppContentDownload0Shrink` (called by PPSA01649 at `0x195233a`, #18116) lowers the tracked `/download0` (MiB) quota monotonically without creating directories or deleting existing files; shrinking to a size above the current quota leaves it unchanged, and `sceAppContentDownload0Shrink(0)` throws. `sceAppContentDownload1Shrink` and `sceAppContentDownload2Shrink` still throw after their checks. Console shrink error codes when files exceed the requested quota are unverified. Closes when: measured on a PS5.
