# libSceXml

## change [Initializer::initialize]

- [Initializer::initialize](../../../core/libs/prx/libSceXml/Export.cpp) (libSceXml) does not model the module's internal vtable pointer or its own state, and keeps neither module global: a flag set when the allocator changes and a status that `initialize` records; no export reads them yet. It does allocate the 16-byte allocator wrapper and the 200-byte engine block that `libSceXml.sprx` of firmware 13.42 allocates, through the same allocator and in the same order: the wrapper records the owning initializer's implementation block and a host-side registry keyed by that block, so a preserved wrapper is returned to the allocator that allocated it when its owner terminates, and the engine block stays zeroed. Safely copies parameter memory via GuestCopyIn_nid_no_patch; returning 0x80850003 for unreadable parameter memory while preserving errno is a host safety fallback. Run under an emulator, not measured on a console.
