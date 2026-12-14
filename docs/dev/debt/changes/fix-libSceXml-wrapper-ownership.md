# libSceXml

## change [Initializer::initialize]

- [Initializer::initialize](../../../core/libs/prx/libSceXml/Export.cpp) (libSceXml) allocates the 16-byte allocator wrapper and the 200-byte engine block that `libSceXml.sprx` of firmware 13.42 allocates, through the same allocator and in the same order. The wrapper is `{owning initializer's implementation block (host bookkeeping), allocator}`; the engine block stays zeroed. The module's internal vtable pointer and its own state are not modelled, and no export reads them yet. Two module globals are not kept either: a flag set when the allocator changes, and a status that `initialize` records; only internal code reads them. Safely copies parameter memory via GuestCopyIn_nid_no_patch; returning 0x80850003 for unreadable parameter memory while preserving errno is a host safety fallback. Run under an emulator, not measured on a console.
