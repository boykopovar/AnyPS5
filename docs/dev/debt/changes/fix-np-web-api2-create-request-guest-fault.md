# libSceNpWebApi2

## change [sceNpWebApi2CreateRequest]

- [sceNpWebApi2CreateRequest](../../../core/libs/prx/libSceNpWebApi2/Export.cpp) (libSceNpWebApi2) - before creating the request, as firmware 13.42 does, it returns `SCE_NP_WEBAPI2_ERROR_INVALID_ARGUMENT` for a null API group, path or method and `0x80553408` for a content parameter whose first word is set and second word is 0. That module reads the content parameter unchecked, so a non-null content parameter whose first word, or second word when the first is set, is unreadable calls `GuestFault_nid_no_patch`. Read from the module's disassembly, not measured on a console.
