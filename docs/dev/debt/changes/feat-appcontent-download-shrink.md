# libSceAppContent

## add Functional

- [Download partition shrink](../../../core/libs/prx/libSceAppContent/Export.cpp) (libSceAppContent) - `sceAppContentDownload0Shrink` (called by PPSA01649 at `0x195233a`, #18116), `sceAppContentDownload1Shrink` and `sceAppContentDownload2Shrink` lower the tracked `/download0` (MiB), `/download1` (bytes) and `/download2` (bytes) quotas monotonically without creating directories or deleting existing files; shrinking to a size above the current quota leaves it unchanged, and a zero size answers `SCE_APP_CONTENT_ERROR_PARAMETER` without changing the quota, as the `/download2` pair and `sceAppContentDownload1Expand` do while the module forwards zero from the other shrink exports. Console shrink error codes when files exceed the requested quota are unverified. Closes when: measured on a PS5.
