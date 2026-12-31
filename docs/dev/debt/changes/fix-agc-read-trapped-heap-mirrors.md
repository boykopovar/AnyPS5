# libSceAgcDriver

## add Functional

- [Copied heap regions over read-trapped pages](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GuestBufferMemory.cpp) (libSceAgcDriver): a heap range that is copied instead of served by a mirror reads a page closed by a label read trap as zero when its page state is not cached. The heap mirrors ask for `GuestMemory::Protection::Logical`; the copied regions (`addCopiedRange`, descriptor regions, `EvictMirror`) still ask for the host protection, because their pieces are read with `ReadCommitted`, which skips such pages too. Seen for a descriptor region on Linux with llvmpipe and `APS5_NO_LEASE_MIRROR=1` (0x0 for a page that holds 0x404); the other two are read from the code. No title is known to need it.
