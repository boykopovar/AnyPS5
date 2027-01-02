# libSceFios2

## add Functional

- [PSARC archive mounting](../../../core/libs/prx/libSceFios2/src/Archive.cpp) (libSceFios2) - non-null `mountParams` throw `NotImplemented_nid_no_patch`. The mount buffer size, error precedence and LZMA block framing are unverified on PS5. The 13-byte LZMA header follows [LibreFios](https://github.com/neptuwunium/LibreFios/blob/290f353be1ebe2d268463099c78385b93199bb6d/LibreFios/PSARC.cs), with decoding by [7-Zip](https://github.com/ip7z/7zip/blob/c1cca6e5e2f62b5db537c5ab7c2d918e6718cc9b/C/LzmaDec.c). Closes when: compared with PS5 measurements.
