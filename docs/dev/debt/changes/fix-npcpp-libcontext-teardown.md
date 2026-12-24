# libSceNpCppWebApi

## add Functional

- [Common::LibContext arena lifetime](../../../core/libs/prx/libSceNpCppWebApi/Export.cpp) (libSceNpCppWebApi) - Console behavior for an object used after `terminate` is unverified: the module bundled with PPSA21564/PPSA23732 releases the context arena on terminate, so a `String`, `Vector` body or title-provided object that outlives it finds no context record when released and touching the released arena memory faults on the host; what the console does with such an object is unmeasured. On the host, a handle whose object lived in a released arena is cleared on release without reading that arena, and copy operations hold a reference to every distinct source arena they read.

## change [sce::Np::CppWebApi::Common::String]

- [sce::Np::CppWebApi::Common::String](../../../core/libs/prx/libSceNpCppWebApi/Export.cpp) (libSceNpCppWebApi) - the 0x20-byte layout (32-bit reference count, buffer at 0x08, used size including the terminator at 0x10, `LibContext*` at 0x18), `+0x10` semantics and `0x80553503`/`0x80553504` results follow PPSA21564/PPSA23732 (J03093737/J03341606): `append`, `copyFrom`, `clear`, `size`, `length`, `operator==`, `setContext`, intrusive refs. Allocation and release use the `LibContext` mspace when held; a contextless `String` uses the host allocator, one with an uninitialized or terminated context throws, and a buffer released after termination finds no context record; whether the console uses its heap without a context is unverified; `find`, `replace` and `npos` remain unimplemented. `pushBack` into `Vector<String>` deep-copies into the vector's context, so a destroyed temporary cannot invalidate it; byte-copying a live `String` would still double-free, as nothing increments the count
