# libSceNKWebKitRequirements

## change [zlib exports]

- [zlib exports](../../../core/libs/prx/libSceNKWebKitRequirements/Zlib.cpp) - console ABI, version and exact compressed bytes remain unverified. The named NIDs and upstream prototypes imply an LP64 112-byte stream; Linux and Windows use an explicit host-stream bridge. The backend is pinned upstream zlib 1.3.2, including gzip and automatic format detection. Bounds and compressed bytes can differ from older console versions. Host bookkeeping does not use guest `zalloc`; Windows clears a guest-set upper half of `adler` when synchronizing the host checksum.
