# libc

## add Functional

- [libc++ cout and cerr](../../../core/libs/prx/libc/src/StandardStreams.cpp) (libc) - The narrow streams write through the guest C stdout and stderr streams. The streambufs use the classic narrow byte conversion. Imbuing a streambuf with a locale whose `codecvt<char>` facet is not the classic one throws. Console behavior and RetroArch startup are unverified.
