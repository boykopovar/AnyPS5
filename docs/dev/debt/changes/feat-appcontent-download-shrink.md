# libSceAppContent

## add Functional

- [Download partition shrink](../../../core/libs/prx/libSceAppContent/Export.cpp) (libSceAppContent) - `sceAppContentDownload0Shrink`, `sceAppContentDownload1Shrink` and `sceAppContentDownload2Shrink` lower the tracked `/download0` (MiB), `/download1` (bytes) and `/download2` (bytes) quotas monotonically without deleting existing files; shrinking to a size above the current quota leaves it unchanged. `sceAppContentDownload0Shrink(0)` still throws and `sceAppContentDownload1Shrink(0)` / `sceAppContentDownload2Shrink(0)` return `SCE_APP_CONTENT_ERROR_PARAMETER`; console shrink error codes when files exceed the requested quota are unverified. Closes when: measured on a PS5.
