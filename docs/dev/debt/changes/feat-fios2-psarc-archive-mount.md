# libSceFios2

## add Functional

- [PSARC archive mounting](../../../core/libs/prx/libSceFios2/src/Archive.cpp) (libSceFios2) - implements `sceFiosArchiveGetMountBufferSize`, `sceFiosArchiveMount`, `sceFiosArchiveMountWithOrder`, `sceFiosArchiveUnmount` and their `Sync` variants for PSARC v1.x archives using zlib and raw blocks; valid LZMA archives and non-null `mountParams` throw `NotImplemented_nid_no_patch`, and encrypted or unknown-compression archives return `SCE_FIOS_ERROR_BAD_ARCHIVE`. Mount buffer size reports the archive TOC length and mount order accepts 0 to 0x7f; console-exact mount buffer overhead and error precedence are unverified. Closes when: measured on a PS5.
