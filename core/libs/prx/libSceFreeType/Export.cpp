#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include FT_OUTLINE_H
#include FT_SYNTHESIS_H
#include "prx/libc/include/AppArchive.hpp"
#include "prx/libc/include/FilesystemError.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/WindowsVerbatimPath.hpp"

#include FT_GASP_H
#include FT_CID_H
#include FT_SIZES_H
#include FT_MODULE_H
#include FT_PARAMETER_TAGS_H
#include <freetype/ftgxval.h>
#include <freetype/ftotval.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <vector>

using namespace FreeType;

static_assert(sizeof(FT_Bool) == 1 && sizeof(FT_Int) == 4 && sizeof(FT_UInt) == 4);

namespace {

unsigned long StreamRead(FT_Stream stream, unsigned long offset, unsigned char* buffer, unsigned long count) {
    auto* bridge = static_cast<GuestStreamBridge*>(stream->descriptor.pointer);
    bridge->guest->pos = stream->pos;
    const auto read = bridge->guest->read(bridge->guest, offset, buffer, count);
    if (!count) return read != 0;
    return static_cast<unsigned long>(std::min<std::uint64_t>(read, count));
}

void StreamClose(FT_Stream stream) {
    auto* bridge = static_cast<GuestStreamBridge*>(stream->descriptor.pointer);
    if (bridge->closed) return;
    bridge->closed = true;
    bridge->guest->pos = stream->pos;
    if (bridge->guest->close) bridge->guest->close(bridge->guest);
}

void FinalizeSlot(void* object) {
    auto* host = static_cast<FT_GlyphSlot>(object);
    auto* face = static_cast<GuestFace*>(host->generic.data);
    face->rec.glyph = nullptr;
    if (face->slot.generic.finalizer) face->slot.generic.finalizer(&face->slot);
}

void FinalizeSize(void* object) {
    auto* host = static_cast<FT_Size>(object);
    auto* rec = static_cast<GuestSizeRec*>(host->generic.data);
    auto* face = static_cast<GuestFace*>(host->face->generic.data);
    SyncSizeRecord_nid_no_patch(*face, *rec, host);
    SyncSizePointer_nid_no_patch(*face);
    if (rec->generic.finalizer) rec->generic.finalizer(rec);
}

void FinalizeFace(void* object) {
    auto* host = static_cast<FT_Face>(object);
    auto* face = static_cast<GuestFace*>(host->generic.data);
    SyncSizePointer_nid_no_patch(*face);
    if (face->rec.generic.finalizer) face->rec.generic.finalizer(&face->rec);
    face->finalized = true;
    auto& faces = face->library->faces;
    const auto entry = std::find_if(faces.begin(), faces.end(), [face](const auto& candidate) { return candidate.get() == face; });
    if (entry != faces.end()) faces.erase(entry);
}

static bool CopyGuestOut(void* dst, const void* src, std::size_t size);

FT_Error PublishFace(GuestLibrary* library, std::unique_ptr<GuestFace> face, FT_Face host, GuestFaceRec** aface, const char* exportName) {
    std::unique_ptr<FT_FaceRec, decltype(&FT_Done_Face)> hostOwner(host, &FT_Done_Face);
    face->library = library;
    face->host = host;
    SyncFace(*face);
    auto* owner = face.get();
    if (!GuestWritable_nid_no_patch(aface, sizeof(*aface))) GuestFault_nid_no_patch(exportName);
    library->faces.push_back(std::move(face));
    host->generic = {owner, FinalizeFace};
    if (host->glyph) host->glyph->generic = {owner, FinalizeSlot};
    if (host->size) host->size->generic = {&owner->size, FinalizeSize};
    GuestFaceRec* published = &owner->rec;
    if (!CopyGuestOut(aface, &published, sizeof(published))) {
        host->generic = {};
        if (host->glyph) host->glyph->generic = {};
        if (host->size) host->size->generic = {};
        auto& faces = library->faces;
        const auto entry = std::find_if(faces.begin(), faces.end(), [owner](const auto& candidate) { return candidate.get() == owner; });
        if (entry != faces.end()) {
            face = std::move(*entry);
            faces.erase(entry);
        }
        GuestFault_nid_no_patch(exportName);
    }
    hostOwner.release();
    return 0;
}

bool ReadFontFile(const char* path, std::vector<unsigned char>& bytes) {
    std::filesystem::path hostPath;
    if (ResolvePathError_nid_no_patch(path, hostPath, false, true) != 0) return false;
    if (AppArchiveOnly_nid_no_patch(hostPath)) {
        AppArchiveNode node{};
        if (!AppArchiveLookup_nid_no_patch(hostPath, &node) || node.Directory) return false;
        if (node.Size > static_cast<std::uint64_t>(std::numeric_limits<FT_Long>::max()))
            throw std::runtime_error("FreeType: a file larger than the host FT_Long range is not implemented");
        bytes.resize(static_cast<std::size_t>(node.Size));
        return bytes.empty() || AppArchiveRead_nid_no_patch(node.Handle, 0, bytes.data(), node.Size) == node.Size;
    }
    std::error_code error;
    const auto nativePath = NativeVerbatimPath_nid_no_patch(hostPath, error);
    if (error) return false;
    std::ifstream file(nativePath, std::ios::binary);
    if (!file) return false;
    bytes.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    return !file.bad();
}

std::int64_t OpenFaceIndex(std::int64_t faceIndex) {
    if (faceIndex > 0) return faceIndex & 0x7FFFFFFF;
    return -static_cast<std::int64_t>((0 - static_cast<std::uint64_t>(faceIndex)) & 0x7FFFFFFFu);
}

FT_Pos HostPosition(std::int64_t value) {
    if (value < std::numeric_limits<FT_Pos>::min() || value > std::numeric_limits<FT_Pos>::max()) {
        throw std::runtime_error("FreeType: a glyph slot value outside the host FT_Pos range is not implemented");
    }
    return static_cast<FT_Pos>(value);
}

void WriteBackMetrics(const GuestGlyphSlotRec& guest, FT_GlyphSlotRec& host) {
    const auto& metrics = guest.metrics;
    host.metrics = {HostPosition(metrics.width), HostPosition(metrics.height), HostPosition(metrics.horiBearingX), HostPosition(metrics.horiBearingY),
        HostPosition(metrics.horiAdvance), HostPosition(metrics.vertBearingX), HostPosition(metrics.vertBearingY), HostPosition(metrics.vertAdvance)};
    host.linearHoriAdvance = HostPosition(guest.linearHoriAdvance);
    host.linearVertAdvance = HostPosition(guest.linearVertAdvance);
    host.advance = {HostPosition(guest.advance.x), HostPosition(guest.advance.y)};
    host.bitmap_left = guest.bitmap_left;
    host.bitmap_top = guest.bitmap_top;
    host.lsb_delta = HostPosition(guest.lsb_delta);
    host.rsb_delta = HostPosition(guest.rsb_delta);
}

void WriteBackSlot(GuestFace& face) {
    const FT_GlyphSlot host = face.host->glyph;
    if (!host) return;
    WriteBackMetrics(face.slot, *host);
    if (host->format != FT_GLYPH_FORMAT_OUTLINE) return;
    const auto& guest = face.slot.outline;
    auto& outline = host->outline;
    if (guest.n_points != outline.n_points || guest.n_contours != outline.n_contours || guest.tags != outline.tags || guest.contours != outline.contours ||
        guest.points != (face.outlinePoints.empty() ? nullptr : face.outlinePoints.data())) {
        throw std::runtime_error("FT_Render_Glyph: an outline whose arrays the guest replaced is not implemented");
    }
    for (std::size_t index = 0; index < face.outlinePoints.size(); ++index) {
        outline.points[index].x = HostPosition(face.outlinePoints[index].x);
        outline.points[index].y = HostPosition(face.outlinePoints[index].y);
    }
    outline.flags = guest.flags;
}

static bool CopyGuestIn(void* dst, const void* src, std::size_t size) {
    const auto preserved = errno;
    const bool ok = GuestCopyIn_nid_no_patch(dst, src, size);
    errno = preserved;
    return ok;
}

static bool CopyGuestOut(void* dst, const void* src, std::size_t size) {
    const auto preserved = errno;
    const bool ok = GuestCopyOut_nid_no_patch(dst, src, size);
    errno = preserved;
    return ok;
}

template<typename TField>
void* GuestLibraryField(GuestLibrary* library, TField GuestLibrary::* field) {
    static const GuestLibrary layoutSample{};
    const auto offset = reinterpret_cast<std::uintptr_t>(&(layoutSample.*field)) - reinterpret_cast<std::uintptr_t>(&layoutSample);
    return reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(library) + offset);
}

void* GuestFaceField(GuestFaceRec* face, std::size_t offset) {
    return reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(face) + offset);
}

FT_Library ReadGuestLibraryHost(GuestLibrary* library, const char* function) {
    FT_Library host = nullptr;
    if (!CopyGuestIn(&host, GuestLibraryField(library, &GuestLibrary::host), sizeof(host))) GuestFault_nid_no_patch(function);
    return host;
}

std::uint64_t ReadGuestLibraryReferences(GuestLibrary* library, const char* function) {
    std::uint64_t references = 0;
    if (!CopyGuestIn(&references, GuestLibraryField(library, &GuestLibrary::references), sizeof(references))) GuestFault_nid_no_patch(function);
    return references;
}

GuestMemoryRec* ReadGuestLibraryMemory(GuestLibrary* library, const char* function) {
    GuestMemoryRec* guestMemory = nullptr;
    if (!CopyGuestIn(&guestMemory, GuestLibraryField(library, &GuestLibrary::guestMemory), sizeof(guestMemory))) GuestFault_nid_no_patch(function);
    return guestMemory;
}

void WriteGuestLibraryReferences(GuestLibrary* library, std::uint64_t references, const char* function) {
    if (!CopyGuestOut(GuestLibraryField(library, &GuestLibrary::references), &references, sizeof(references))) GuestFault_nid_no_patch(function);
}

void RequireGuestWritable(void* pointer, std::size_t size, const char* function) {
    const auto preserved = errno;
    const bool writable = GuestWritable_nid_no_patch(pointer, size);
    errno = preserved;
    if (!writable) GuestFault_nid_no_patch(function);
}

void RequireGuestReadable(const void* pointer, std::size_t size, const char* function) {
    const auto preserved = errno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(pointer, size);
    const bool readable = GuestReadable_nid_no_patch(pointer, size);
    errno = preserved;
    if (!readable) GuestFault_nid_no_patch(function);
}

void* GuestAlloc(FT_Memory memory, long size) {
    auto* guest = static_cast<GuestMemoryRec*>(memory->user);
    return guest->alloc(guest, size);
}

void GuestFree(FT_Memory memory, void* block) {
    auto* guest = static_cast<GuestMemoryRec*>(memory->user);
    guest->free(guest, block);
}

void* GuestRealloc(FT_Memory memory, long current, long size, void* block) {
    auto* guest = static_cast<GuestMemoryRec*>(memory->user);
    return guest->realloc(guest, current, size, block);
}

bool BindGuestStream(GuestStreamBridge& bridge, GuestStreamRec* guest) {
    if (guest->size > std::numeric_limits<FT_ULong>::max() || guest->pos > std::numeric_limits<FT_ULong>::max()) return false;
    if (!guest->read && !guest->base && guest->size != 0) {
        throw std::runtime_error("FreeType: a guest stream with no read callback, a null base and a nonzero size is not implemented");
    }
    bridge.guest = guest;
    bridge.host.base = guest->base;
    bridge.host.size = static_cast<FT_ULong>(guest->size);
    bridge.host.pos = static_cast<FT_ULong>(guest->pos);
    bridge.host.descriptor.pointer = &bridge;
    bridge.host.pathname.pointer = guest->pathname;
    bridge.host.read = guest->read ? StreamRead : nullptr;
    bridge.host.close = StreamClose;
    return true;
}

}

extern "C" {

int APS5_VABI FreeTypeInitFreeType_nid_no_patch(GuestLibrary** alibrary) {
    if (!alibrary) return FT_Err_Invalid_Argument;
    auto library = std::make_unique<GuestLibrary>();
    const FT_Error error = FT_Init_FreeType(&library->host);
    if (error != 0) return error;
    std::unique_ptr<FT_LibraryRec_, decltype(&FT_Done_FreeType)> native(library->host, &FT_Done_FreeType);
    GuestLibrary* result = library.get();
    if (!RegisterCacheLibrary_nid_no_patch(result)) return FT_Err_Out_Of_Memory;
    if (!CopyGuestOut(alibrary, &result, sizeof(result))) {
        DestroyCacheManagers_nid_no_patch(result);
        return FT_Err_Invalid_Argument;
    }
    native.release();
    library.release();
    return 0;
}

int APS5_VABI FT_Init_FreeType_nid_postfix(GuestLibrary** alibrary) {
    return FreeTypeInitFreeType_nid_no_patch(alibrary);
}

int APS5_VABI FreeTypeNewLibrary_nid_no_patch(GuestMemoryRec* memory, GuestLibrary** alibrary) {
    if (!memory || !alibrary) return FT_Err_Invalid_Argument;
    GuestMemoryRec record{};
    if (!CopyGuestIn(&record, memory, sizeof(record))) GuestFault_nid_no_patch("FT_New_Library");
    if (!record.alloc || !record.free || !record.realloc) {
        throw std::runtime_error("FT_New_Library: a guest FT_Memory with a null alloc, free or realloc callback is not implemented");
    }
    auto library = std::make_unique<GuestLibrary>();
    library->memory = std::make_unique<FT_MemoryRec_>(FT_MemoryRec_{memory, GuestAlloc, GuestFree, GuestRealloc});
    const FT_Error error = FT_New_Library(library->memory.get(), &library->host);
    if (error != 0) return error;
    std::unique_ptr<FT_LibraryRec_, decltype(&FT_Done_Library)> native(library->host, &FT_Done_Library);
    library->guestMemory = memory;
    GuestLibrary* result = library.get();
    if (!RegisterCacheLibrary_nid_no_patch(result)) return FT_Err_Out_Of_Memory;
    if (!CopyGuestOut(alibrary, &result, sizeof(result))) {
        DestroyCacheManagers_nid_no_patch(result);
        return FT_Err_Invalid_Argument;
    }
    native.release();
    library.release();
    return 0;
}

int APS5_VABI FreeTypeReferenceLibrary_nid_no_patch(GuestLibrary* library) {
    if (!library) return FT_Reference_Library(nullptr);
    const FT_Library host = ReadGuestLibraryHost(library, "FT_Reference_Library");
    std::uint64_t references = ReadGuestLibraryReferences(library, "FT_Reference_Library");
    RequireGuestWritable(GuestLibraryField(library, &GuestLibrary::references), sizeof(references), "FT_Reference_Library");
    const FT_Error error = FT_Reference_Library(host);
    if (error == 0) {
        ++references;
        WriteGuestLibraryReferences(library, references, "FT_Reference_Library");
    }
    return error;
}

int APS5_VABI FT_Done_FreeType_nid_postfix(GuestLibrary* library) {
    if (!library) return FT_Done_FreeType(nullptr);
    const FT_Library host = ReadGuestLibraryHost(library, "FT_Done_FreeType");
    std::uint64_t references = ReadGuestLibraryReferences(library, "FT_Done_FreeType");
    if (references > 1) {
        RequireGuestWritable(GuestLibraryField(library, &GuestLibrary::references), sizeof(references), "FT_Done_FreeType");
        const FT_Error error = FT_Done_Library(host);
        if (error == 0) {
            --references;
            WriteGuestLibraryReferences(library, references, "FT_Done_FreeType");
        }
        return error;
    }
    if (ReadGuestLibraryMemory(library, "FT_Done_FreeType")) NotImplemented_nid_no_patch("FT_Done_FreeType");
    RequireGuestWritable(library, sizeof(*library), "FT_Done_FreeType");
    if (!DestroyCacheManagers_nid_no_patch(library)) return FT_Err_Invalid_Library_Handle;
    const FT_Error error = FT_Done_FreeType(host);
    if (error == 0) delete library;
    return error;
}

extern const FT_Module_Class gxv_module_class;

#ifndef ANYPS5_FREETYPE_SYSTEM_DEPS
static void AddValidatorModule(FT_Library library, const char* name, const FT_Module_Class* moduleClass) {
    static std::mutex registration;
    std::lock_guard lock(registration);
    if (FT_Get_Module(library, name) == nullptr) static_cast<void>(FT_Add_Module(library, moduleClass));
}
#endif

int APS5_VABI FreeTypeClassicKernValidate_nid_no_patch(GuestFaceRec* face, std::uint32_t validationFlags, const std::uint8_t** ckernTable) {
    const GuestFace* owner = FaceOf(face);
    if (!owner || !ckernTable) return FT_ClassicKern_Validate(owner ? owner->host : nullptr, validationFlags, nullptr);
#ifndef ANYPS5_FREETYPE_SYSTEM_DEPS
    if (owner->library && owner->library->host) AddValidatorModule(owner->library->host, "gxvalid", &gxv_module_class);
#endif
    FT_Bytes table = nullptr;
    const FT_Error error = FT_ClassicKern_Validate(owner->host, validationFlags, &table);
    if (!CopyGuestOut(ckernTable, &table, sizeof(table))) {
        if (table) FT_ClassicKern_Free(owner->host, table);
        return FT_Err_Invalid_Argument;
    }
    return error;
}

void APS5_VABI FreeTypeClassicKernFree_nid_no_patch(GuestFaceRec* face, const std::uint8_t* table) {
    const GuestFace* owner = FaceOf(face);
    FT_ClassicKern_Free(owner ? owner->host : nullptr, reinterpret_cast<FT_Bytes>(table));
}

int APS5_VABI FT_ClassicKern_Validate_nid_postfix(GuestFaceRec* face, std::uint32_t validationFlags, const std::uint8_t** ckernTable) {
    return FreeTypeClassicKernValidate_nid_no_patch(face, validationFlags, ckernTable);
}

void APS5_VABI FT_ClassicKern_Free_nid_postfix(GuestFaceRec* face, const std::uint8_t* table) {
    FreeTypeClassicKernFree_nid_no_patch(face, table);
}

int APS5_VABI FT_TrueTypeGX_Validate_nid_postfix(GuestFaceRec* face, std::uint32_t validationFlags, const std::uint8_t** tables, std::uint32_t tableLength) {
    const GuestFace* owner = FaceOf(face);
#ifndef ANYPS5_FREETYPE_SYSTEM_DEPS
    if (owner && tables && owner->library && owner->library->host) AddValidatorModule(owner->library->host, "gxvalid", &gxv_module_class);
#endif
    std::array<FT_Bytes, FT_VALIDATE_GX_LENGTH> loaded{};
    const auto unset = reinterpret_cast<FT_Bytes>(&loaded);
    loaded.fill(unset);
    const auto count = static_cast<FT_UInt>(std::min<std::uint32_t>(tableLength, FT_VALIDATE_GX_LENGTH));
    const FT_Error error = FT_TrueTypeGX_Validate(owner ? owner->host : nullptr, validationFlags, tables ? loaded.data() : nullptr, count);
    if (count == 0 || loaded[0] == unset) return error;
    static constexpr std::array<FT_Bytes, FT_VALIDATE_GX_LENGTH> cleared{};
    bool written = CopyGuestOut(tables, loaded.data(), count * sizeof(FT_Bytes));
    for (std::uint64_t index = count; written && index < tableLength; index += cleared.size()) {
        written = CopyGuestOut(tables + index, cleared.data(), std::min<std::uint64_t>(cleared.size(), tableLength - index) * sizeof(FT_Bytes));
    }
    if (written) return error;
    for (FT_UInt index = 0; index < count; ++index) FT_TrueTypeGX_Free(owner->host, loaded[index]);
    GuestFault_nid_no_patch(__func__);
}

void APS5_VABI FT_TrueTypeGX_Free_nid_postfix(GuestFaceRec* face, const std::uint8_t* table) {
    const GuestFace* owner = FaceOf(face);
    FT_TrueTypeGX_Free(owner ? owner->host : nullptr, reinterpret_cast<FT_Bytes>(table));
}

extern const FT_Module_Class otv_module_class;

int APS5_VABI FT_OpenType_Validate_nid_postfix(GuestFaceRec* face, std::uint32_t validationFlags, const std::uint8_t** baseTable, const std::uint8_t** gdefTable,
                                              const std::uint8_t** gposTable, const std::uint8_t** gsubTable, const std::uint8_t** jstfTable) {
    const GuestFace* owner = FaceOf(face);
    const std::array<const std::uint8_t**, 5> outputs{baseTable, gdefTable, gposTable, gsubTable, jstfTable};
#ifndef ANYPS5_FREETYPE_SYSTEM_DEPS
    if (owner && std::find(outputs.begin(), outputs.end(), nullptr) == outputs.end() && owner->library && owner->library->host) {
        AddValidatorModule(owner->library->host, "otvalid", &otv_module_class);
    }
#endif
    std::array<FT_Bytes, outputs.size()> tables{};
    const FT_Error error = FT_OpenType_Validate(owner ? owner->host : nullptr, validationFlags, baseTable ? &tables[0] : nullptr, gdefTable ? &tables[1] : nullptr,
                                                gposTable ? &tables[2] : nullptr, gsubTable ? &tables[3] : nullptr, jstfTable ? &tables[4] : nullptr);
    if (error != 0) return error;
    for (std::size_t index = 0; index < outputs.size(); ++index) {
        if (CopyGuestOut(outputs[index], &tables[index], sizeof(tables[index]))) continue;
        for (const FT_Bytes table : tables) FT_OpenType_Free(owner->host, table);
        GuestFault_nid_no_patch(__func__);
    }
    return 0;
}

void APS5_VABI FT_OpenType_Free_nid_postfix(GuestFaceRec* face, const std::uint8_t* table) {
    const GuestFace* owner = FaceOf(face);
    FT_OpenType_Free(owner ? owner->host : nullptr, reinterpret_cast<FT_Bytes>(table));
}

int APS5_VABI FT_Select_Size_nid_postfix(GuestFaceRec* face, std::int32_t strikeIndex) {
    GuestFace* owner = FaceOf(face);
    const FT_Error error = FT_Select_Size(owner ? owner->host : nullptr, strikeIndex);
    if (owner) SyncSize(*owner);
    return error;
}

int APS5_VABI FreeTypeNewFace_nid_no_patch(GuestLibrary* library, const char* filepathname, std::int64_t face_index, GuestFaceRec** aface) {
    if (!filepathname) return FT_Err_Invalid_Argument;
    const std::int64_t faceIndex = OpenFaceIndex(face_index);
    if (!library) return FT_Err_Invalid_Library_Handle;
    auto face = std::make_unique<GuestFace>();
    if (!ReadFontFile(filepathname, face->bytes)) return FT_Err_Cannot_Open_Resource;
    if (face->bytes.size() > static_cast<std::size_t>(std::numeric_limits<FT_Long>::max())) {
        throw std::runtime_error("FT_New_Face: a font file larger than the host FT_Long range is not implemented");
    }
    FT_Face host = nullptr;
    const FT_Error error = FT_New_Memory_Face(ReadGuestLibraryHost(library, "FT_New_Face"), face->bytes.data(), static_cast<FT_Long>(face->bytes.size()), static_cast<FT_Long>(faceIndex), aface ? &host : nullptr);
    if (error != 0 || !aface) return error;
    return PublishFace(library, std::move(face), host, aface, "FT_New_Face");
}

int APS5_VABI FreeTypeNewMemoryFace_nid_no_patch(GuestLibrary* library, const unsigned char* fileBase, std::int64_t fileSize, std::int64_t faceIndex, GuestFaceRec** aface) {
    if (!fileBase) return FT_Err_Invalid_Argument;
    if (!library) return FT_Err_Invalid_Library_Handle;
    if (fileSize < std::numeric_limits<FT_Long>::min() || fileSize > std::numeric_limits<FT_Long>::max()) {
        throw std::runtime_error("FT_New_Memory_Face: a font buffer size outside the host FT_Long range is not implemented");
    }
    auto face = std::make_unique<GuestFace>();
    FT_Face host = nullptr;
    const FT_Library hostLibrary = ReadGuestLibraryHost(library, "FT_New_Memory_Face");
    if (fileSize > 0) RequireGuestReadable(fileBase, static_cast<std::size_t>(fileSize), "FT_New_Memory_Face");
    const FT_Error error = FT_New_Memory_Face(hostLibrary, fileBase, static_cast<FT_Long>(fileSize), static_cast<FT_Long>(OpenFaceIndex(faceIndex)), aface ? &host : nullptr);
    if (error != 0 || !aface) return error;
    return PublishFace(library, std::move(face), host, aface, "FT_New_Memory_Face");
}

int APS5_VABI FreeTypeOpenFace_nid_no_patch(GuestLibrary* library, const GuestOpenArgs* args, std::int64_t faceIndex, GuestFaceRec** aface) {
    if (!args) return FT_Err_Invalid_Argument;
    if (!library) return FT_Err_Invalid_Library_Handle;
    GuestOpenArgs guestArgs{};
    if (!CopyGuestIn(&guestArgs, args, sizeof(guestArgs))) GuestFault_nid_no_patch("FT_Open_Face");
    args = &guestArgs;
    if ((args->flags & FT_OPEN_MEMORY) && (args->flags & FT_OPEN_PATHNAME)) return FT_Err_Invalid_Argument;
    if (args->flags & FT_OPEN_DRIVER) {
        NotImplemented_nid_no_patch("FT_Open_Face_nid_postfix");
    }
    std::vector<FT_Parameter> parameters;
    if (args->flags & FT_OPEN_PARAMS) {
        const auto address = reinterpret_cast<std::uintptr_t>(args->params);
        if (args->num_params < 0 || (args->num_params > 0 && !address)) return FT_Err_Invalid_Argument;
        const auto count = static_cast<std::uintptr_t>(args->num_params);
        if (count > (std::numeric_limits<std::uintptr_t>::max() - address) / sizeof(GuestParameter)) return FT_Err_Invalid_Argument;
        for (std::uintptr_t i = 0; i < count; ++i) {
            GuestParameter parameter{};
            const auto* entry = reinterpret_cast<const void*>(address + i * sizeof(GuestParameter));
            if (!CopyGuestIn(&parameter, entry, sizeof(parameter))) return FT_Err_Invalid_Argument;
            if (parameter.tag != FT_PARAM_TAG_IGNORE_TYPOGRAPHIC_FAMILY && parameter.tag != FT_PARAM_TAG_IGNORE_TYPOGRAPHIC_SUBFAMILY) {
                NotImplemented_nid_no_patch("FT_Open_Face_nid_postfix");
            }
            parameters.push_back({static_cast<FT_ULong>(parameter.tag), nullptr});
        }
    }
    auto face = std::make_unique<GuestFace>();
    FT_Open_Args native{};
    if (args->flags & FT_OPEN_STREAM) {
        if (args->flags & (FT_OPEN_MEMORY | FT_OPEN_PATHNAME)) {
            throw std::runtime_error("FT_Open_Face: mixed stream and other source flags are not implemented");
        }
        if (!args->stream) return FT_Err_Invalid_Argument;
        face->stream = std::make_unique<GuestStreamBridge>();
        if (!BindGuestStream(*face->stream, static_cast<GuestStreamRec*>(args->stream))) {
            throw std::runtime_error("FT_Open_Face: a guest stream outside the host FT_ULong range is not implemented");
        }
        native.flags = FT_OPEN_STREAM;
        native.stream = &face->stream->host;
    } else if (args->flags & FT_OPEN_MEMORY) {
        if (args->memory_size < std::numeric_limits<FT_Long>::min() || args->memory_size > std::numeric_limits<FT_Long>::max()) {
            throw std::runtime_error("FT_Open_Face: a font buffer size outside the host FT_Long range is not implemented");
        }
        if (!args->memory_base && args->memory_size != 0) {
            throw std::runtime_error("FT_Open_Face: a memory source with a null base and a nonzero size is not implemented");
        }
        native.flags = FT_OPEN_MEMORY;
        native.memory_base = args->memory_base;
        native.memory_size = static_cast<FT_Long>(args->memory_size);
    } else if (args->flags & FT_OPEN_PATHNAME) {
        if (!args->pathname) return FT_Err_Invalid_Argument;
        if (!ReadFontFile(args->pathname, face->bytes)) return FT_Err_Cannot_Open_Resource;
        if (face->bytes.size() > static_cast<std::size_t>(std::numeric_limits<FT_Long>::max())) {
            throw std::runtime_error("FT_Open_Face: a font file larger than the host FT_Long range is not implemented");
        }
        native.flags = FT_OPEN_MEMORY;
        native.memory_base = face->bytes.data();
        native.memory_size = static_cast<FT_Long>(face->bytes.size());
    }
    if (args->flags & FT_OPEN_PARAMS) {
        native.flags |= FT_OPEN_PARAMS;
        native.num_params = args->num_params;
        native.params = parameters.data();
    }
    FT_Face host = nullptr;
    const FT_Error error = FT_Open_Face(ReadGuestLibraryHost(library, "FT_Open_Face"), &native, static_cast<FT_Long>(OpenFaceIndex(faceIndex)), aface ? &host : nullptr);
    if (error != 0 || !aface) return error;
    return PublishFace(library, std::move(face), host, aface, "FT_Open_Face");
}

int APS5_VABI FT_New_Face_nid_postfix(GuestLibrary* library, const char* filepathname, std::int64_t face_index, GuestFaceRec** aface) {
    return FreeTypeNewFace_nid_no_patch(library, filepathname, face_index, aface);
}

int APS5_VABI FT_New_Memory_Face_nid_postfix(GuestLibrary* library, const unsigned char* fileBase, std::int64_t fileSize, std::int64_t faceIndex, GuestFaceRec** aface) {
    return FreeTypeNewMemoryFace_nid_no_patch(library, fileBase, fileSize, faceIndex, aface);
}

int APS5_VABI FT_Open_Face_nid_postfix(GuestLibrary* library, const GuestOpenArgs* args, std::int64_t faceIndex, GuestFaceRec** aface) {
    return FreeTypeOpenFace_nid_no_patch(library, args, faceIndex, aface);
}

int APS5_VABI FT_Attach_File_nid_postfix(GuestFaceRec* face, const char* filepathname) {
    if (!filepathname) return FT_Err_Invalid_Argument;
    const GuestFace* owner = FaceOf(face);
    if (!owner) return FT_Attach_File(nullptr, filepathname);
    std::vector<unsigned char> bytes;
    if (!ReadFontFile(filepathname, bytes)) return FT_Err_Cannot_Open_Resource;
    if (bytes.size() > static_cast<std::size_t>(std::numeric_limits<FT_Long>::max())) {
        throw std::runtime_error("FT_Attach_File: a file larger than the host FT_Long range is not implemented");
    }
    FT_Open_Args native{};
    native.flags = FT_OPEN_MEMORY;
    native.memory_base = bytes.data();
    native.memory_size = static_cast<FT_Long>(bytes.size());
    const FT_Face host = owner->host;
    const FT_Error error = FT_Attach_Stream(host, &native);
    if (error == 0) {
        const std::int64_t faceFlags = host->face_flags;
        const GuestBBox bbox{host->bbox.xMin, host->bbox.yMin, host->bbox.xMax, host->bbox.yMax};
        const std::int16_t ascender = host->ascender;
        const std::int16_t descender = host->descender;
        void* const faceFlagsField = GuestFaceField(face, offsetof(GuestFaceRec, face_flags));
        void* const bboxField = GuestFaceField(face, offsetof(GuestFaceRec, bbox));
        void* const ascenderField = GuestFaceField(face, offsetof(GuestFaceRec, ascender));
        void* const descenderField = GuestFaceField(face, offsetof(GuestFaceRec, descender));
        RequireGuestWritable(faceFlagsField, sizeof(faceFlags), __func__);
        RequireGuestWritable(bboxField, sizeof(bbox), __func__);
        RequireGuestWritable(ascenderField, sizeof(ascender), __func__);
        RequireGuestWritable(descenderField, sizeof(descender), __func__);
        if (!CopyGuestOut(faceFlagsField, &faceFlags, sizeof(faceFlags)) ||
            !CopyGuestOut(bboxField, &bbox, sizeof(bbox)) ||
            !CopyGuestOut(ascenderField, &ascender, sizeof(ascender)) ||
            !CopyGuestOut(descenderField, &descender, sizeof(descender))) {
            GuestFault_nid_no_patch(__func__);
        }
    }
    return error;
}

int APS5_VABI FreeTypeAttachStream_nid_no_patch(GuestFaceRec* face, const GuestOpenArgs* parameters) {
    GuestFace* owner = FaceOf(face);
    if (!owner) return FT_Attach_Stream(nullptr, nullptr);
    if (!parameters) return FT_Attach_Stream(owner->host, nullptr);
    GuestOpenArgs args{};
    if (!CopyGuestIn(&args, parameters, sizeof(args))) GuestFault_nid_no_patch("FT_Attach_Stream");
    const std::uint32_t mode = args.flags & (FT_OPEN_MEMORY | FT_OPEN_STREAM | FT_OPEN_PATHNAME);
    auto* guestStream = static_cast<GuestStreamRec*>(args.stream);
    if (mode != FT_OPEN_MEMORY && mode != FT_OPEN_PATHNAME && (mode != FT_OPEN_STREAM || !guestStream)) {
        if ((args.flags & FT_OPEN_STREAM) && guestStream && guestStream->close) guestStream->close(guestStream);
        return FT_Err_Invalid_Argument;
    }
    FT_Open_Args native{};
    std::vector<unsigned char> bytes;
    GuestStreamBridge bridge;
    if (mode == FT_OPEN_MEMORY) {
        if (args.memory_size < std::numeric_limits<FT_Long>::min() || args.memory_size > std::numeric_limits<FT_Long>::max()) {
            NotImplemented_nid_no_patch("FT_Attach_Stream");
        }
        if (!args.memory_base && args.memory_size != 0) {
            throw std::runtime_error("FT_Attach_Stream: a memory source with a null base and a nonzero size is not implemented");
        }
        native.flags = FT_OPEN_MEMORY;
        native.memory_base = args.memory_base;
        native.memory_size = static_cast<FT_Long>(args.memory_size);
    } else if (mode == FT_OPEN_PATHNAME) {
        if (!args.pathname) NotImplemented_nid_no_patch("FT_Attach_Stream");
        if (!ReadFontFile(args.pathname, bytes)) return FT_Err_Cannot_Open_Resource;
        if (bytes.empty()) return FT_Err_Cannot_Open_Stream;
        if (bytes.size() > static_cast<std::size_t>(std::numeric_limits<FT_Long>::max())) NotImplemented_nid_no_patch("FT_Attach_Stream");
        native.flags = FT_OPEN_MEMORY;
        native.memory_base = bytes.data();
        native.memory_size = static_cast<FT_Long>(bytes.size());
    } else {
        if (!BindGuestStream(bridge, guestStream)) NotImplemented_nid_no_patch("FT_Attach_Stream");
        native.flags = FT_OPEN_STREAM;
        native.stream = &bridge.host;
    }
    const FT_Error error = FT_Attach_Stream(owner->host, &native);
    SyncFaceMetrics(*owner);
    return error;
}

int APS5_VABI FT_Reference_Face_nid_postfix(GuestFaceRec* face) {
    const GuestFace* owner = FaceOf(face);
    return FT_Reference_Face(owner ? owner->host : nullptr);
}

int APS5_VABI FT_Done_Face_nid_postfix(GuestFaceRec* face) {
    GuestFace* owner = FaceOf(face);
    return FT_Done_Face(owner ? owner->host : nullptr);
}

int APS5_VABI FT_New_Size_nid_postfix(GuestFaceRec* face, GuestSizeRec** asize) {
    GuestFace* owner = FaceOf(face);
    FT_Face hostFace = owner ? owner->host : nullptr;
    if (!hostFace || !asize || !hostFace->driver) {
        FT_Size unused = nullptr;
        return FT_New_Size(hostFace, asize ? &unused : nullptr);
    }
    const bool activates = asize == &owner->rec.size;
    GuestSizeRec* nullSize = nullptr;
    if (!CopyGuestOut(asize, &nullSize, sizeof(nullSize))) return FT_Err_Invalid_Argument;
    if (activates) hostFace->size = nullptr;
    try {
        owner->sizes.emplace_back();
    } catch (const std::bad_alloc&) {
        return FT_Err_Out_Of_Memory;
    }
    auto entry = std::prev(owner->sizes.end());
    FT_Size host = nullptr;
    const FT_Error error = FT_New_Size(hostFace, activates ? &hostFace->size : &host);
    if (activates) host = hostFace->size;
    if (error != 0) {
        owner->sizes.erase(entry);
        SyncSizePointer_nid_no_patch(*owner);
        return error;
    }
    entry->host = host;
    SyncSizeRecord_nid_no_patch(*owner, entry->rec, host);
    host->generic = {&entry->rec, FinalizeSize};
    GuestSizeRec* created = &entry->rec;
    if (!CopyGuestOut(asize, &created, sizeof(created))) {
        FT_Done_Size(host);
        owner->sizes.erase(entry);
        SyncSizePointer_nid_no_patch(*owner);
        return FT_Err_Invalid_Argument;
    }
    SyncSizePointer_nid_no_patch(*owner);
    return 0;
}

int APS5_VABI FT_Activate_Size_nid_postfix(GuestSizeRec* size) {
    GuestSizeRec guestSize{};
    if (size && !CopyGuestIn(&guestSize, size, sizeof(guestSize))) return FT_Err_Invalid_Size_Handle;
    FT_Size host = size ? static_cast<FT_Size>(guestSize.internal) : nullptr;
    const FT_Error error = FT_Activate_Size(host);
    if (error == 0) SyncSize(*static_cast<GuestFace*>(host->face->generic.data));
    return error;
}

int APS5_VABI FT_Done_Size_nid_postfix(GuestSizeRec* size) {
    GuestSizeRec guestSize{};
    if (size && !CopyGuestIn(&guestSize, size, sizeof(guestSize))) return FT_Err_Invalid_Size_Handle;
    FT_Size host = size ? static_cast<FT_Size>(guestSize.internal) : nullptr;
    auto* owner = host && host->face ? static_cast<GuestFace*>(host->face->generic.data) : nullptr;
    const FT_Error error = FT_Done_Size(host);
    if (error != 0) return error;
    if (host == owner->initialSize) {
        owner->initialSize = nullptr;
        owner->size.internal = nullptr;
    } else {
        owner->sizes.remove_if([host](const auto& entry) { return entry.host == host; });
    }
    SyncSize(*owner);
    return 0;
}

int APS5_VABI FreeTypeSetPixelSizes_nid_no_patch(GuestFaceRec* face, std::uint32_t pixel_width, std::uint32_t pixel_height) {
    GuestFace* owner = FaceOf(face);
    const FT_Error error = FT_Set_Pixel_Sizes(owner ? owner->host : nullptr, pixel_width, pixel_height);
    if (owner) SyncSize(*owner);
    return error;
}

int APS5_VABI FT_Set_Pixel_Sizes_nid_postfix(GuestFaceRec* face, std::uint32_t pixel_width, std::uint32_t pixel_height) {
    return FreeTypeSetPixelSizes_nid_no_patch(face, pixel_width, pixel_height);
}

int APS5_VABI FreeTypeSetCharSize_nid_no_patch(GuestFaceRec* face, std::int64_t charWidth, std::int64_t charHeight,
                                               std::uint32_t horizontalResolution, std::uint32_t verticalResolution) {
    GuestFace* owner = FaceOf(face);
    if (!owner) return FT_Err_Invalid_Face_Handle;
    if (!owner->host->size) return FT_Err_Invalid_Size_Handle;
    if (!charWidth) charWidth = charHeight;
    else if (!charHeight) charHeight = charWidth;
    if (charWidth < 64) charWidth = 64;
    if (charHeight < 64) charHeight = 64;
    if (!horizontalResolution) horizontalResolution = verticalResolution;
    else if (!verticalResolution) verticalResolution = horizontalResolution;
    if (!horizontalResolution) horizontalResolution = verticalResolution = 72;
    const auto maximum = std::numeric_limits<FT_Long>::max();
    if (charWidth > (maximum - 36) / horizontalResolution || charHeight > (maximum - 36) / verticalResolution) {
        throw std::runtime_error("FT_Set_Char_Size: a character size or resolution outside the host arithmetic range is not implemented");
    }
    const FT_Error error = FT_Set_Char_Size(owner->host, static_cast<FT_F26Dot6>(charWidth), static_cast<FT_F26Dot6>(charHeight),
                                          horizontalResolution, verticalResolution);
    SyncSize(*owner);
    return error;
}

int APS5_VABI FT_Set_Char_Size_nid_postfix(GuestFaceRec* face, std::int64_t charWidth, std::int64_t charHeight,
                                        std::uint32_t horizontalResolution, std::uint32_t verticalResolution) {
    return FreeTypeSetCharSize_nid_no_patch(face, charWidth, charHeight, horizontalResolution, verticalResolution);
}

std::uint32_t APS5_VABI FT_Get_Char_Index_nid_postfix(GuestFaceRec* face, std::uint64_t charcode) {
    const GuestFace* owner = FaceOf(face);
    return FT_Get_Char_Index(owner ? owner->host : nullptr, static_cast<FT_ULong>(static_cast<std::uint32_t>(charcode)));
}

int APS5_VABI FT_Get_Kerning_nid_postfix(GuestFaceRec* face, std::uint32_t leftGlyph, std::uint32_t rightGlyph, std::uint32_t kernMode, GuestVector* kerning) {
    const GuestFace* owner = FaceOf(face);
    if (!owner || !kerning) return FT_Get_Kerning(owner ? owner->host : nullptr, leftGlyph, rightGlyph, kernMode, nullptr);
    if (leftGlyph > std::numeric_limits<std::uint16_t>::max() && FT_IS_SFNT(owner->host)) {
        const GuestVector zero{0, 0};
        if (!CopyGuestOut(kerning, &zero, sizeof(zero))) return FT_Err_Invalid_Argument;
        return 0;
    }
    FT_Vector result{};
    const FT_Error error = FT_Get_Kerning(owner->host, leftGlyph, rightGlyph, kernMode, &result);
    const GuestVector out{result.x, result.y};
    if (!CopyGuestOut(kerning, &out, sizeof(out))) return FT_Err_Invalid_Argument;
    return error;
}

int APS5_VABI FreeTypeLoadGlyph_nid_no_patch(GuestFaceRec* face, std::uint32_t glyph_index, std::int32_t load_flags) {
    GuestFace* owner = FaceOf(face);
    const FT_Error error = FT_Load_Glyph(owner ? owner->host : nullptr, glyph_index, load_flags);
    if (owner) SyncSlot(*owner);
    return error;
}

int APS5_VABI FT_Load_Glyph_nid_postfix(GuestFaceRec* face, std::uint32_t glyph_index, std::int32_t load_flags) {
    return FreeTypeLoadGlyph_nid_no_patch(face, glyph_index, load_flags);
}

int APS5_VABI FT_Get_CID_Registry_Ordering_Supplement_nid_postfix(GuestFaceRec* face, const char** registry,
                                                               const char** ordering, std::int32_t* supplement) {
    const GuestFace* owner = FaceOf(face);
    return FT_Get_CID_Registry_Ordering_Supplement(owner ? owner->host : nullptr, registry, ordering, supplement);
}

int APS5_VABI FT_Get_CID_Is_Internally_CID_Keyed_nid_postfix(GuestFaceRec* face, std::uint8_t* isCid) {
    const GuestFace* owner = FaceOf(face);
    return FT_Get_CID_Is_Internally_CID_Keyed(owner ? owner->host : nullptr, isCid);
}

int APS5_VABI FT_Get_CID_From_Glyph_Index_nid_postfix(GuestFaceRec* face, std::uint32_t glyphIndex, std::uint32_t* cid) {
    const GuestFace* owner = FaceOf(face);
    return FT_Get_CID_From_Glyph_Index(owner ? owner->host : nullptr, glyphIndex, cid);
}

int APS5_VABI FT_Get_Gasp_nid_postfix(GuestFaceRec* face, std::uint32_t ppem) {
    const GuestFace* owner = FaceOf(face);
    return FT_Get_Gasp(owner ? owner->host : nullptr, ppem);
}

int APS5_VABI FreeTypeLoadChar_nid_no_patch(GuestFaceRec* face, std::uint64_t charCode, std::int32_t loadFlags) {
    GuestFace* owner = FaceOf(face);
    const FT_Error error = FT_Load_Char(owner ? owner->host : nullptr, static_cast<FT_ULong>(static_cast<std::uint32_t>(charCode)), loadFlags);
    if (owner) SyncSlot(*owner);
    return error;
}

int APS5_VABI FT_Load_Char_nid_postfix(GuestFaceRec* face, std::uint64_t charCode, std::int32_t loadFlags) {
    return FreeTypeLoadChar_nid_no_patch(face, charCode, loadFlags);
}

int APS5_VABI FT_Render_Glyph_nid_postfix(GuestGlyphSlotRec* slot, std::int32_t render_mode) {
    GuestFace* owner = FaceOf(slot);
    if (owner) WriteBackSlot(*owner);
    const FT_Error error = FT_Render_Glyph(owner ? owner->host->glyph : nullptr, static_cast<FT_Render_Mode>(render_mode));
    if (owner) SyncSlot(*owner);
    return error;
}

void APS5_VABI FT_GlyphSlot_Oblique_nid_postfix(GuestGlyphSlotRec* slot) {
    GuestFace* owner = FaceOf(slot);
    if (owner) WriteBackSlot(*owner);
    FT_GlyphSlot_Oblique(owner ? owner->host->glyph : nullptr);
    if (owner) SyncSlot(*owner);
}

void APS5_VABI FT_GlyphSlot_Embolden_nid_postfix(GuestGlyphSlotRec* slot) {
    GuestFace* owner = FaceOf(slot);
    if (owner) WriteBackSlot(*owner);
    FT_GlyphSlot_Embolden(owner ? owner->host->glyph : nullptr);
    if (owner) SyncSlot(*owner);
}

FT_GlyphSlot FreeTypeGlyphSlotHost_nid_no_patch(GuestGlyphSlotRec* slot) {
    GuestFace* owner = FaceOf(slot);
    if (!owner) return nullptr;
    WriteBackSlot(*owner);
    return owner->host->glyph;
}

void FreeTypeSyncGlyphSlot_nid_no_patch(GuestGlyphSlotRec* slot) {
    if (GuestFace* owner = FaceOf(slot)) SyncSlot(*owner);
}

int APS5_VABI FT_Select_Charmap_nid_postfix(GuestFaceRec* face, std::int32_t encoding) {
    GuestFace* owner = FaceOf(face);
    const FT_Error error = FT_Select_Charmap(owner ? owner->host : nullptr, static_cast<FT_Encoding>(encoding));
    if (error == 0) owner->rec.charmap = owner->charmapPointers.at(FT_Get_Charmap_Index(owner->host->charmap));
    return error;
}

int APS5_VABI FT_Get_SubGlyph_Info_nid_postfix(GuestGlyphSlotRec* slot, std::uint32_t subIndex, std::int32_t* index, std::uint32_t* flags,
                                              std::int32_t* arg1, std::int32_t* arg2, GuestMatrix* transform) {
    const GuestFace* owner = FaceOf(slot);
    FT_Int hostIndex = 0;
    FT_UInt hostFlags = 0;
    FT_Int hostArg1 = 0;
    FT_Int hostArg2 = 0;
    FT_Matrix hostTransform{};
    const FT_Error error = FT_Get_SubGlyph_Info(owner ? owner->host->glyph : nullptr, subIndex, &hostIndex, &hostFlags, &hostArg1, &hostArg2, &hostTransform);
    if (error != 0) return error;
    if (index && !CopyGuestOut(index, &hostIndex, sizeof(hostIndex))) return FT_Err_Invalid_Argument;
    if (flags && !CopyGuestOut(flags, &hostFlags, sizeof(hostFlags))) return FT_Err_Invalid_Argument;
    if (arg1 && !CopyGuestOut(arg1, &hostArg1, sizeof(hostArg1))) return FT_Err_Invalid_Argument;
    if (arg2 && !CopyGuestOut(arg2, &hostArg2, sizeof(hostArg2))) return FT_Err_Invalid_Argument;
    if (transform) {
        const GuestMatrix outTransform{hostTransform.xx, hostTransform.xy, hostTransform.yx, hostTransform.yy};
        if (!CopyGuestOut(transform, &outTransform, sizeof(outTransform))) return FT_Err_Invalid_Argument;
    }
    return error;
}

int APS5_VABI FT_Set_Charmap_nid_postfix(GuestFaceRec* face, GuestCharMapRec* charmap) {
    GuestFace* owner = FaceOf(face);
    if (!owner || !charmap || owner->charmapPointers.empty()) return FT_Set_Charmap(owner ? owner->host : nullptr, nullptr);
    for (std::size_t index = 0; index < owner->charmapPointers.size(); ++index) {
        if (owner->charmapPointers[index] != charmap) continue;
        const FT_Error error = FT_Set_Charmap(owner->host, owner->host->charmaps[index]);
        if (error == 0) owner->rec.charmap = charmap;
        return error;
    }
    return FT_Err_Invalid_Argument;
}

std::uint32_t APS5_VABI FT_Face_GetCharVariantIndex_nid_postfix(GuestFaceRec* face, std::uint64_t charcode, std::uint64_t variantSelector) {
    const GuestFace* owner = FaceOf(face);
    return FT_Face_GetCharVariantIndex(owner ? owner->host : nullptr, static_cast<FT_ULong>(static_cast<std::uint32_t>(charcode)),
                                       static_cast<FT_ULong>(static_cast<std::uint32_t>(variantSelector)));
}

int APS5_VABI FT_Face_GetCharVariantIsDefault_nid_postfix(GuestFaceRec* face, std::uint64_t charcode, std::uint64_t variantSelector) {
    const GuestFace* owner = FaceOf(face);
    return FT_Face_GetCharVariantIsDefault(owner ? owner->host : nullptr, static_cast<FT_ULong>(static_cast<std::uint32_t>(charcode)),
                                           static_cast<FT_ULong>(static_cast<std::uint32_t>(variantSelector)));
}

std::uint32_t* APS5_VABI FT_Face_GetVariantSelectors_nid_postfix(GuestFaceRec* face) {
    const GuestFace* owner = FaceOf(face);
    return FT_Face_GetVariantSelectors(owner ? owner->host : nullptr);
}

std::uint32_t* APS5_VABI FT_Face_GetVariantsOfChar_nid_postfix(GuestFaceRec* face, std::uint64_t charcode) {
    const GuestFace* owner = FaceOf(face);
    return FT_Face_GetVariantsOfChar(owner ? owner->host : nullptr, static_cast<FT_ULong>(static_cast<std::uint32_t>(charcode)));
}

std::uint32_t* APS5_VABI FT_Face_GetCharsOfVariant_nid_postfix(GuestFaceRec* face, std::uint64_t variantSelector) {
    const GuestFace* owner = FaceOf(face);
    return FT_Face_GetCharsOfVariant(owner ? owner->host : nullptr, static_cast<FT_ULong>(static_cast<std::uint32_t>(variantSelector)));
}

std::uint64_t APS5_VABI FT_Get_First_Char_nid_postfix(GuestFaceRec* face, std::uint32_t* glyphIndex) {
    const GuestFace* owner = FaceOf(face);
    return FT_Get_First_Char(owner ? owner->host : nullptr, glyphIndex);
}

std::uint64_t APS5_VABI FT_Get_Next_Char_nid_postfix(GuestFaceRec* face, std::uint64_t charcode, std::uint32_t* glyphIndex) {
    const GuestFace* owner = FaceOf(face);
    return FT_Get_Next_Char(owner ? owner->host : nullptr, static_cast<FT_ULong>(static_cast<std::uint32_t>(charcode)), glyphIndex);
}

void APS5_VABI FT_Set_Transform_nid_postfix(GuestFaceRec* face, const GuestMatrix* matrix, const GuestVector* delta) {
    GuestFace* owner = FaceOf(face);
    if (!owner) return;
    GuestMatrix guestMatrix{};
    GuestVector guestDelta{};
    if (matrix && !CopyGuestIn(&guestMatrix, matrix, sizeof(guestMatrix))) return;
    if (delta && !CopyGuestIn(&guestDelta, delta, sizeof(guestDelta))) return;
    const auto component = [](std::int64_t value) {
        if (value < std::numeric_limits<FT_Long>::min() || value > std::numeric_limits<FT_Long>::max()) {
            throw std::runtime_error("FT_Set_Transform: a component outside the host FT_Long range is not implemented");
        }
        return static_cast<FT_Long>(value);
    };
    FT_Matrix nativeMatrix{};
    FT_Vector nativeDelta{};
    if (matrix) nativeMatrix = {component(guestMatrix.xx), component(guestMatrix.xy), component(guestMatrix.yx), component(guestMatrix.yy)};
    if (delta) nativeDelta = {component(guestDelta.x), component(guestDelta.y)};
    FT_Set_Transform(owner->host, matrix ? &nativeMatrix : nullptr, delta ? &nativeDelta : nullptr);
}

}
