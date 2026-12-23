#include "prx/libSceFreeTypeOt/include/Library.hpp"
#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include "prx/libc/include/General.hpp"

#include <ft2build.h>
#include FT_DRIVER_H
#include FT_MODULE_H
#include FT_RENDER_H

#include <cerrno>
#include <cstddef>

extern "C" {

int APS5_VABI FT_Reference_Library_nid_postfix(FreeType::GuestLibrary* library) {
    return FreeTypeReferenceLibrary_nid_no_patch(library);
}

int APS5_VABI FT_New_Library_nid_postfix(FreeType::GuestMemoryRec* memory, FreeType::GuestLibrary** alibrary) {
    return FreeTypeNewLibrary_nid_no_patch(memory, alibrary);
}

int APS5_VABI FT_Done_Library_nid_postfix(FreeType::GuestLibrary* library) {
    if (!library) return FT_Done_Library(nullptr);
    if (library->references > 1) {
        const FT_Error error = FT_Done_Library(library->host);
        if (error == 0) --library->references;
        return error;
    }
    if (!DestroyCacheManagers_nid_no_patch(library)) return FT_Err_Invalid_Library_Handle;
    const FT_Error error = FT_Done_Library(library->host);
    if (error == 0) delete library;
    return error;
}

}

namespace {

bool CopyIn(void* destination, const void* source, std::size_t bytes) {
    const int saved = errno;
    const bool ok = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = saved;
    return ok;
}

FT_Library ReadLibrary(FreeType::GuestLibrary* library) {
    FT_Library host = nullptr;
    if (!CopyIn(&host, &library->host, sizeof(host)) || !host) GuestFault_nid_no_patch("FT_Lookup_Renderer");
    return host;
}

void SelectClassicInterpreter(FreeType::GuestLibrary* library, const char* caller) {
    FT_Library host = nullptr;
    if (!CopyIn(&host, &library->host, sizeof(host))) GuestFault_nid_no_patch(caller);
    const FT_UInt version = TT_INTERPRETER_VERSION_35;
    static_cast<void>(FT_Property_Set(host, "truetype", "interpreter-version", &version));
}

}

extern "C" {

int APS5_VABI sceFreeTypeOtInitFreeType_nid_no_patch(FreeType::GuestLibrary** alibrary) {
    const int error = FreeTypeInitFreeType_nid_no_patch(alibrary);
    if (error != 0) return error;
    FreeType::GuestLibrary* library = nullptr;
    if (!CopyIn(&library, alibrary, sizeof(library))) GuestFault_nid_no_patch(__func__);
    SelectClassicInterpreter(library, __func__);
    return 0;
}
APS5_EXPORT("GNsiLzm4SH8", sceFreeTypeOtInitFreeType_nid_no_patch);

void APS5_VABI sceFreeTypeOtAddDefaultModules_nid_no_patch(FreeType::GuestLibrary* library) {
    FreeTypeAddDefaultModules_nid_no_patch(library);
    if (library) SelectClassicInterpreter(library, __func__);
}
APS5_EXPORT("pSgOzwkzx4Y", sceFreeTypeOtAddDefaultModules_nid_no_patch);

}

#if defined(ANYPS5_FREETYPEOT_SYSTEM_DEPS)
extern "C" void* APS5_VABI FT_Lookup_Renderer_nid_postfix(FreeType::GuestLibrary* library, std::uint32_t format, void** node) {
    if (!library) return nullptr;
    if (node) NotImplemented_nid_no_patch("FT_Lookup_Renderer");
    const FT_Library host = ReadLibrary(library);
    if (!FreeType::InGlyphFormatRange(format)) return nullptr;
    return FT_Get_Renderer(host, static_cast<FT_Glyph_Format>(format));
}
#else
#include <freetype/internal/ftobjs.h>

namespace {

FT_ListNode ReadNode(FT_Library library, void** node) {
    FT_ListNode current = nullptr;
    if (!CopyIn(&current, node, sizeof(current))) GuestFault_nid_no_patch("FT_Lookup_Renderer");
    if (!current) return nullptr;
    FT_ListNode entry = library->renderers.head;
    while (entry && entry != current) entry = entry->next;
    if (!entry) NotImplemented_nid_no_patch("FT_Lookup_Renderer");
    return current;
}

void WriteNode(void** node, FT_ListNode value) {
    const int saved = errno;
    const bool ok = GuestCopyOut_nid_no_patch(node, &value, sizeof(value));
    errno = saved;
    if (!ok) GuestFault_nid_no_patch("FT_Lookup_Renderer");
}

}

extern "C" void* APS5_VABI FT_Lookup_Renderer_nid_postfix(FreeType::GuestLibrary* library, std::uint32_t format, void** node) {
    if (!library) return nullptr;
    const FT_Library host = ReadLibrary(library);
    if (!FreeType::InGlyphFormatRange(format)) {
        if (node) {
            ReadNode(host, node);
            WriteNode(node, nullptr);
        }
        return nullptr;
    }
    const auto glyphFormat = static_cast<FT_Glyph_Format>(format);
    if (!node) return FT_Lookup_Renderer(host, glyphFormat, nullptr);
    FT_ListNode current = ReadNode(host, node);
    const FT_Renderer renderer = FT_Lookup_Renderer(host, glyphFormat, &current);
    WriteNode(node, current);
    return renderer;
}
#endif
