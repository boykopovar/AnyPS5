#include "FontFixture.hpp"
#include "GuardedBuffer.hpp"
#include "Type1Fixture.hpp"
#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include "prx/libSceFreeTypeOl/libSceFreeTypeOl.hpp"
#include "prx/libSceFreeTypeOt/libSceFreeTypeOt.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MODULE_H
#include FT_RENDER_H
#include <freetype/internal/ftobjs.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

#ifndef _WIN32
#include <sys/mman.h>
#include <unistd.h>
#endif

using namespace FreeType;

namespace {

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "FreeType library object check failed at line %d\n", line);
    std::abort();
}
#define Require(value) Check((value), __LINE__)

template <typename TFunction>
bool Throws(TFunction function) {
    try {
        function();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

template <typename TFunction>
bool RefusesAsFault(const char* function, TFunction call) {
    errno = 71;
    try {
        call();
    } catch (const std::runtime_error& error) {
        return errno == 71 && std::string(error.what()).starts_with(std::string(function) + " called with an input the console module faults on");
    }
    return false;
}

struct Recorder {
    GuestMemoryRec memory{};
    int selfFrees = 0;
    int otherFrees = 0;
    int allocs = 0;
    int reallocs = 0;
    bool refuse = false;
};

void* APS5_VABI RecordAlloc(GuestMemoryRec* memory, std::int64_t size) {
    auto* recorder = static_cast<Recorder*>(memory->user);
    if (recorder->refuse) return nullptr;
    ++recorder->allocs;
    return std::malloc(static_cast<std::size_t>(size));
}

void APS5_VABI RecordFree(GuestMemoryRec* memory, void* block) {
    auto* recorder = static_cast<Recorder*>(memory->user);
    if (block == memory) {
        Require(recorder->selfFrees == 0);
        ++recorder->selfFrees;
        return;
    }
    ++recorder->otherFrees;
    std::free(block);
}

void* APS5_VABI RecordRealloc(GuestMemoryRec* memory, std::int64_t, std::int64_t size, void* block) {
    ++static_cast<Recorder*>(memory->user)->reallocs;
    return std::realloc(block, static_cast<std::size_t>(size));
}

void InitRecorder(Recorder& recorder) {
    recorder.memory = {&recorder, RecordAlloc, RecordFree, RecordRealloc};
}

void* HostAlloc(FT_Memory, long size) {
    return std::malloc(static_cast<std::size_t>(size));
}

void HostFree(FT_Memory, void* block) {
    std::free(block);
}

void* HostRealloc(FT_Memory, long, long size, void* block) {
    return std::realloc(block, static_cast<std::size_t>(size));
}

void* RefusingAlloc(FT_Memory, long) {
    return nullptr;
}

void GuestAllocator() {
    Recorder refusing;
    InitRecorder(refusing);
    refusing.refuse = true;
    FT_MemoryRec_ refusingMemory{nullptr, RefusingAlloc, HostFree, HostRealloc};
    GuestLibrary* library = nullptr;
    FT_Library oracle = nullptr;
    const int refused = FT_New_Library(&refusingMemory, &oracle);
    Require(refused == FT_Err_Out_Of_Memory && !oracle);
    Require(FT_New_Library_nid_postfix(&refusing.memory, &library) == refused && !library);
    Require(refusing.allocs == 0 && refusing.otherFrees == 0 && refusing.selfFrees == 0);
    Recorder broken;
    InitRecorder(broken);
    broken.memory.realloc = nullptr;
    Require(Throws([&] { FT_New_Library_nid_postfix(&broken.memory, &library); }) && !library);
    Recorder recorder;
    InitRecorder(recorder);
    Require(FT_New_Library_nid_postfix(&recorder.memory, &library) == 0 && library);
    Require(recorder.allocs > 0 && recorder.otherFrees == 0);
    FT_Add_Default_Modules_nid_postfix(library);
    const int modules = recorder.allocs;
    const auto font = FontFixture::BuildFont(3, {});
    GuestFaceRec* face = nullptr;
    Require(FT_New_Memory_Face_nid_postfix(library, font.data(), static_cast<std::int64_t>(font.size()), 0, &face) == 0 && face);
    Require(recorder.allocs > modules);
    Require(FT_Load_Glyph_nid_postfix(face, 1, FT_LOAD_NO_SCALE) == 0);
    recorder.refuse = true;
    GuestFaceRec* second = nullptr;
    Require(FT_New_Memory_Face_nid_postfix(library, font.data(), static_cast<std::int64_t>(font.size()), 0, &second) == FT_Err_Out_Of_Memory && !second);
    recorder.refuse = false;
    Require(FT_Done_Face_nid_postfix(face) == 0);
    Require(FT_Done_Library(library->host) == 0);
    Require(DestroyCacheManagers_nid_no_patch(library));
    delete library;
    Require(recorder.otherFrees == recorder.allocs && recorder.selfFrees == 0);
}

int faceFinalizations = 0;

void APS5_VABI CountFaceFinalization(void*) {
    ++faceFinalizations;
}

void ReferenceFace() {
    GuestLibrary* library = nullptr;
    Require(FT_Init_FreeType_nid_postfix(&library) == 0);
    const auto font = FontFixture::BuildFont(3, {});
    GuestFaceRec* face = nullptr;
    Require(FT_New_Memory_Face_nid_postfix(library, font.data(), static_cast<std::int64_t>(font.size()), 0, &face) == 0 && face);
    face->generic.finalizer = CountFaceFinalization;
    faceFinalizations = 0;
    const std::uint32_t glyph = FT_Get_Char_Index_nid_postfix(face, 'A');
    Require(FT_Reference_Face_nid_postfix(face) == 0);
    Require(FT_Done_Face_nid_postfix(face) == 0);
    Require(faceFinalizations == 0 && library->faces.size() == 1 && FaceOf(face) && !FaceOf(face)->finalized);
    Require(FT_Get_Char_Index_nid_postfix(face, 'A') == glyph);
    Require(FT_Load_Glyph_nid_postfix(face, 1, FT_LOAD_NO_SCALE) == 0 && face->glyph && face->glyph->format != 0);
    Require(FT_Done_Face_nid_postfix(face) == 0);
    Require(faceFinalizations == 1 && library->faces.empty());
    Require(FT_Done_FreeType_nid_postfix(library) == 0 && faceFinalizations == 1);
}

void NewLibrary() {
    Recorder recorder;
    InitRecorder(recorder);
    FT_MemoryRec_ hostMemory{nullptr, HostAlloc, HostFree, HostRealloc};
    GuestLibrary* library = nullptr;
    FT_Library oracle = nullptr;
    Require(FT_New_Library_nid_postfix(nullptr, &library) == FT_New_Library(nullptr, &oracle));
    Require(FT_New_Library_nid_postfix(&recorder.memory, nullptr) == FT_New_Library(&hostMemory, nullptr));
    Require(FT_New_Library_nid_postfix(nullptr, &library) == FT_Err_Invalid_Argument && !library);
    Require(FT_New_Library_nid_postfix(&recorder.memory, &library) == 0 && library);
    Require(FT_New_Library(&hostMemory, &oracle) == 0);
    Require(!FT_Get_Renderer_nid_postfix(library, FT_GLYPH_FORMAT_OUTLINE) && !FT_Get_Renderer(oracle, FT_GLYPH_FORMAT_OUTLINE));
    const auto font = FontFixture::BuildFont(3, {});
    GuestFaceRec* face = nullptr;
    FT_Face oracleFace = nullptr;
    Require(FT_New_Memory_Face_nid_postfix(library, font.data(), static_cast<std::int64_t>(font.size()), 0, &face) ==
            FT_New_Memory_Face(oracle, font.data(), static_cast<FT_Long>(font.size()), 0, &oracleFace));
    Require(!face);
    FT_Add_Default_Modules_nid_postfix(library);
    FT_Add_Default_Modules(oracle);
    Require(FT_Get_Renderer_nid_postfix(library, FT_GLYPH_FORMAT_OUTLINE) && FT_Get_Renderer(oracle, FT_GLYPH_FORMAT_OUTLINE));
    Require(FT_New_Memory_Face_nid_postfix(library, font.data(), static_cast<std::int64_t>(font.size()), 0, &face) == 0 && face);
    Require(FT_New_Memory_Face(oracle, font.data(), static_cast<FT_Long>(font.size()), 0, &oracleFace) == 0);
    Require(face->num_glyphs == oracleFace->num_glyphs);
    Require(FT_Reference_Library_nid_postfix(library) == 0 && FT_Reference_Library(oracle) == 0);
    Require(FT_Reference_Library_nid_postfix(library) == 0 && FT_Reference_Library(oracle) == 0);
    Require(FT_Done_FreeType_nid_postfix(library) == 0 && recorder.selfFrees == 0);
    Require(FT_Done_Library(oracle) == 0);
    Require(FT_Done_FreeType_nid_postfix(library) == 0 && recorder.selfFrees == 0);
    Require(FT_Done_Library(oracle) == 0);
    Require(FT_Get_Char_Index_nid_postfix(face, 'A') == FT_Get_Char_Index(oracleFace, 'A'));
    Require(FT_Load_Glyph_nid_postfix(face, 1, FT_LOAD_NO_SCALE) == FT_Load_Glyph(oracleFace, 1, FT_LOAD_NO_SCALE));
    Require(FT_Get_Renderer_nid_postfix(library, FT_GLYPH_FORMAT_OUTLINE));
    Require(library->references == 1);
    Require(Throws([&] { FT_Done_FreeType_nid_postfix(library); }));
    Require(Throws([&] { FT_Done_FreeType_nid_postfix(library); }));
    Require(library->references == 1 && library->host && recorder.selfFrees == 0 && recorder.allocs > 0);
    Require(FT_Get_Char_Index_nid_postfix(face, 'A') == FT_Get_Char_Index(oracleFace, 'A'));
    Require(FT_Done_Library(library->host) == 0);
    Require(DestroyCacheManagers_nid_no_patch(library));
    delete library;
    Require(FT_Done_Library(oracle) == 0);
    Require(recorder.selfFrees == 0 && recorder.otherFrees == recorder.allocs);
}

void ReferenceLibrary() {
    Require(FT_Reference_Library_nid_postfix(nullptr) == FT_Reference_Library(nullptr));
    Require(FT_Reference_Library_nid_postfix(nullptr) == FT_Err_Invalid_Library_Handle);
    GuestLibrary* library = nullptr;
    Require(FT_Init_FreeType_nid_postfix(&library) == 0);
    const auto font = FontFixture::BuildFont(3, {});
    GuestFaceRec* face = nullptr;
    Require(FT_New_Memory_Face_nid_postfix(library, font.data(), static_cast<std::int64_t>(font.size()), 0, &face) == 0);
    const std::uint32_t glyph = FT_Get_Char_Index_nid_postfix(face, 'A');
    Require(FT_Reference_Library_nid_postfix(library) == 0);
    Require(FT_Reference_Library_nid_postfix(library) == 0);
    Require(FT_Done_FreeType_nid_postfix(library) == 0);
    Require(FT_Done_FreeType_nid_postfix(library) == 0);
    Require(FT_Get_Char_Index_nid_postfix(face, 'A') == glyph);
    Require(FT_Load_Glyph_nid_postfix(face, 1, FT_LOAD_NO_SCALE) == 0);
    GuestFaceRec* second = nullptr;
    Require(FT_New_Memory_Face_nid_postfix(library, font.data(), static_cast<std::int64_t>(font.size()), 0, &second) == 0);
    Require(FT_Done_Face_nid_postfix(second) == 0);
    Require(FT_Done_FreeType_nid_postfix(library) == 0);
    Require(FT_Done_FreeType_nid_postfix(nullptr) == FT_Done_FreeType(nullptr));
}

template <typename TFunction>
bool FaultsAs(const char* function, TFunction call) {
    errno = 71;
    try {
        call();
    } catch (const GuestFaultError& error) {
        return errno == 71 && std::string(error.what()).starts_with(std::string(function) + " called with an input the console module faults on");
    }
    return false;
}

std::size_t FieldOffset(const GuestLibrary* library, const void* field) {
    return static_cast<std::size_t>(static_cast<const unsigned char*>(field) - reinterpret_cast<const unsigned char*>(library));
}

void PlaceLibraryFields(unsigned char* dest, const GuestLibrary* library) {
    std::memcpy(dest + FieldOffset(library, &library->host), &library->host, sizeof(library->host));
    std::memcpy(dest + FieldOffset(library, &library->references), &library->references, sizeof(library->references));
    std::memcpy(dest + FieldOffset(library, &library->guestMemory), &library->guestMemory, sizeof(library->guestMemory));
}

void AllowFollowingPage(unsigned char* lastByte) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(lastByte + 1, 4096, PAGE_READWRITE, &previous) != 0);
#else
    const long page = sysconf(_SC_PAGESIZE);
    Require(page > 0);
    Require(mprotect(lastByte + 1, static_cast<std::size_t>(page), PROT_READ | PROT_WRITE) == 0);
#endif
}

void LibraryGuestPointers() {
    GuestLibrary* library = nullptr;
    Require(FT_Init_FreeType_nid_postfix(&library) == 0 && library);
    const auto font = FontFixture::BuildFont(3, {});
    {
        std::ofstream file("app0/face.ttf", std::ios::binary);
        file.write(reinterpret_cast<const char*>(font.data()), static_cast<std::streamsize>(font.size()));
        Require(static_cast<bool>(file));
    }
    const char* path = "/app0/face.ttf";
    GuestFaceRec* face = nullptr;
    Require(FT_New_Face_nid_postfix(library, path, 0, &face) == 0 && face);
    Require(FT_Done_Face_nid_postfix(face) == 0);
    face = nullptr;
    Require(FT_New_Memory_Face_nid_postfix(library, font.data(), static_cast<std::int64_t>(font.size()), 0, &face) == 0 && face);
    Require(FT_Done_Face_nid_postfix(face) == 0);
    Require(FT_New_Face_nid_postfix(nullptr, path, 0, &face) == FT_Err_Invalid_Library_Handle);
    Require(FT_New_Memory_Face_nid_postfix(nullptr, font.data(), static_cast<std::int64_t>(font.size()), 0, &face) == FT_Err_Invalid_Library_Handle);
    Require(FT_Reference_Library_nid_postfix(nullptr) == FT_Err_Invalid_Library_Handle);
    Require(FT_Done_FreeType_nid_postfix(nullptr) == FT_Done_FreeType(nullptr));

    auto* const unmapped = reinterpret_cast<GuestLibrary*>(std::uintptr_t{0x10});
    auto* const unmappedFont = reinterpret_cast<const unsigned char*>(std::uintptr_t{0x10});
    face = reinterpret_cast<GuestFaceRec*>(1);
    Require(FaultsAs("FT_Reference_Library", [&] { FT_Reference_Library_nid_postfix(unmapped); }));
    Require(FaultsAs("FT_Done_FreeType", [&] { FT_Done_FreeType_nid_postfix(unmapped); }));
    Require(FaultsAs("FT_New_Face", [&] { FT_New_Face_nid_postfix(unmapped, path, 0, nullptr); }));
    Require(FaultsAs("FT_New_Memory_Face", [&] { FT_New_Memory_Face_nid_postfix(unmapped, font.data(), static_cast<std::int64_t>(font.size()), 0, nullptr); }));
    Require(FaultsAs("FT_New_Memory_Face", [&] { FT_New_Memory_Face_nid_postfix(library, unmappedFont, static_cast<std::int64_t>(font.size()), 0, nullptr); }));
    Require(face == reinterpret_cast<GuestFaceRec*>(1) && library->references == 1);

    {
        GuardedBuffer guarded;
        auto* placed = guarded.Front<unsigned char>();
        PlaceLibraryFields(placed, library);
        auto* handle = reinterpret_cast<GuestLibrary*>(placed);
        std::array<unsigned char, 64> before{};
        std::memcpy(before.data(), placed, before.size());
        guarded.ReadOnly();
        Require(FaultsAs("FT_Reference_Library", [&] { FT_Reference_Library_nid_postfix(handle); }));
        Require(FaultsAs("FT_Done_FreeType", [&] { FT_Done_FreeType_nid_postfix(handle); }));
        Require(std::memcmp(before.data(), placed, before.size()) == 0);
        Require(FT_New_Face_nid_postfix(handle, path, 0, nullptr) == FT_Err_Invalid_Argument);
        Require(FT_New_Memory_Face_nid_postfix(handle, font.data(), static_cast<std::int64_t>(font.size()), 0, nullptr) == FT_Err_Invalid_Argument);
        Require(std::memcmp(before.data(), placed, before.size()) == 0);
    }

    {
        GuardedBuffer guarded;
        auto* hostBytes = guarded.At<unsigned char>(4);
        std::memcpy(hostBytes, &library->host, 4);
        auto* handle = reinterpret_cast<GuestLibrary*>(hostBytes);
        std::array<unsigned char, 4> before{};
        std::memcpy(before.data(), hostBytes, before.size());
        Require(FaultsAs("FT_Reference_Library", [&] { FT_Reference_Library_nid_postfix(handle); }));
        Require(FaultsAs("FT_Done_FreeType", [&] { FT_Done_FreeType_nid_postfix(handle); }));
        Require(FaultsAs("FT_New_Face", [&] { FT_New_Face_nid_postfix(handle, path, 0, nullptr); }));
        Require(FaultsAs("FT_New_Memory_Face", [&] { FT_New_Memory_Face_nid_postfix(handle, font.data(), static_cast<std::int64_t>(font.size()), 0, nullptr); }));
        Require(std::memcmp(before.data(), hostBytes, before.size()) == 0);
        AllowFollowingPage(guarded.At<unsigned char>(1));
        std::memcpy(hostBytes, &library->host, sizeof(library->host));
        Require(FT_New_Face_nid_postfix(handle, path, 0, nullptr) == FT_Err_Invalid_Argument);
        Require(FT_New_Memory_Face_nid_postfix(handle, font.data(), static_cast<std::int64_t>(font.size()), 0, nullptr) == FT_Err_Invalid_Argument);
    }

    {
        GuardedBuffer fontGuard;
        auto* straddling = fontGuard.At<unsigned char>(4);
        std::memcpy(straddling, font.data(), 4);
        Require(FaultsAs("FT_New_Memory_Face", [&] {
            FT_New_Memory_Face_nid_postfix(library, straddling, static_cast<std::int64_t>(font.size()), 0, nullptr);
        }));
        AllowFollowingPage(fontGuard.At<unsigned char>(1));
        Require(font.size() <= 4092);
        std::memcpy(straddling, font.data(), font.size());
        Require(FT_New_Memory_Face_nid_postfix(library, straddling, static_cast<std::int64_t>(font.size()), 0, nullptr) == FT_Err_Invalid_Argument);
    }

    {
        GuardedBuffer fontGuard;
        auto* placedFont = fontGuard.Front<unsigned char>();
        Require(font.size() < 4096);
        std::memcpy(placedFont, font.data(), font.size());
        fontGuard.ReadOnly();
        face = nullptr;
        Require(FT_New_Memory_Face_nid_postfix(library, placedFont, static_cast<std::int64_t>(font.size()), 0, &face) == 0 && face);
        Require(FT_Done_Face_nid_postfix(face) == 0);
    }

    Require(FT_Done_FreeType_nid_postfix(library) == 0);
}

std::vector<void*> Renderers(GuestLibrary* library, std::uint32_t format) {
    std::vector<void*> result;
    void* node = nullptr;
    for (;;) {
        void* renderer = FT_Lookup_Renderer_nid_postfix(library, format, &node);
        Require((renderer == nullptr) == (node == nullptr));
        if (!renderer) return result;
        result.push_back(renderer);
    }
}

std::size_t OracleCount(FT_Library library, FT_Glyph_Format format) {
    std::size_t count = 0;
    FT_ListNode node = nullptr;
    while (FT_Lookup_Renderer(library, format, &node)) ++count;
    Require(!node);
    return count;
}

void LookupRenderer() {
    void* sentinel = &sentinel;
    void* node = sentinel;
    Require(!FT_Lookup_Renderer_nid_postfix(nullptr, FT_GLYPH_FORMAT_OUTLINE, &node) && node == sentinel);
    Require(!FT_Lookup_Renderer_nid_postfix(nullptr, FT_GLYPH_FORMAT_OUTLINE, nullptr));
    GuestLibrary* library = nullptr;
    FT_Library oracle = nullptr;
    Require(FT_Init_FreeType_nid_postfix(&library) == 0 && FT_Init_FreeType(&oracle) == 0);
    for (const FT_Glyph_Format format : {FT_GLYPH_FORMAT_OUTLINE, FT_GLYPH_FORMAT_BITMAP, FT_GLYPH_FORMAT_COMPOSITE, FT_GLYPH_FORMAT_SVG}) {
        const auto renderers = Renderers(library, static_cast<std::uint32_t>(format));
        Require(renderers.size() == OracleCount(oracle, format));
        const void* first = renderers.empty() ? nullptr : renderers.front();
        Require(FT_Lookup_Renderer_nid_postfix(library, static_cast<std::uint32_t>(format), nullptr) == first);
        Require(FT_Get_Renderer_nid_postfix(library, static_cast<std::uint32_t>(format)) == first);
        for (std::size_t index = 0; index < renderers.size(); ++index) {
            for (std::size_t other = index + 1; other < renderers.size(); ++other) Require(renderers[index] != renderers[other]);
        }
    }
    Require(OracleCount(oracle, FT_GLYPH_FORMAT_OUTLINE) > 1);
    const auto outline = Renderers(library, FT_GLYPH_FORMAT_OUTLINE);
    for (const std::uint32_t format : {0x80000000u, 0xffffffffu}) {
        Require(!FT_Lookup_Renderer_nid_postfix(library, format, nullptr));
        Require(!FT_Get_Renderer_nid_postfix(library, format));
        Require(Renderers(library, format).empty());
        node = nullptr;
        Require(FT_Lookup_Renderer_nid_postfix(library, FT_GLYPH_FORMAT_OUTLINE, &node) && node);
        Require(!FT_Lookup_Renderer_nid_postfix(library, format, &node) && !node);
        node = sentinel;
        Require(Throws([&] { FT_Lookup_Renderer_nid_postfix(library, format, &node); }));
    }
    Require(FT_Set_Renderer_nid_postfix(library, outline.back(), 0, nullptr) == 0);
    Require(FT_Lookup_Renderer_nid_postfix(library, FT_GLYPH_FORMAT_OUTLINE, nullptr) == outline.back());
    node = sentinel;
    Require(Throws([&] { FT_Lookup_Renderer_nid_postfix(library, FT_GLYPH_FORMAT_OUTLINE, &node); }));
    Require(FT_Done_FreeType_nid_postfix(library) == 0 && FT_Done_FreeType(oracle) == 0);
}

struct AttachPair {
    std::vector<unsigned char> bytes;
    GuestLibrary* library = nullptr;
    GuestFaceRec* face = nullptr;
    FT_Library native = nullptr;
    FT_Face oracle = nullptr;

    explicit AttachPair(std::vector<unsigned char> font) : bytes(std::move(font)) {
        Require(FT_Init_FreeType_nid_postfix(&library) == 0 && FT_Init_FreeType(&native) == 0);
        Require(FT_New_Memory_Face_nid_postfix(library, bytes.data(), static_cast<std::int64_t>(bytes.size()), 0, &face) == 0);
        Require(FT_New_Memory_Face(native, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &oracle) == 0);
    }

    ~AttachPair() {
        Require(FT_Done_Face_nid_postfix(face) == 0 && FT_Done_Face(oracle) == 0);
        Require(FT_Done_FreeType_nid_postfix(library) == 0 && FT_Done_FreeType(native) == 0);
    }

    void Matches() const {
        Require(face->face_flags == oracle->face_flags && face->style_flags == oracle->style_flags);
        Require(face->bbox.xMin == oracle->bbox.xMin && face->bbox.yMin == oracle->bbox.yMin);
        Require(face->bbox.xMax == oracle->bbox.xMax && face->bbox.yMax == oracle->bbox.yMax);
        Require(face->ascender == oracle->ascender && face->descender == oracle->descender && face->height == oracle->height);
        const std::uint32_t glyph = FT_Get_Char_Index(oracle, 'A');
        GuestVector actual{7, 7};
        FT_Vector reference{7, 7};
        Require(FT_Get_Kerning_nid_postfix(face, glyph, glyph, FT_KERNING_UNSCALED, &actual) ==
                FT_Get_Kerning(oracle, glyph, glyph, FT_KERNING_UNSCALED, &reference));
        Require(actual.x == reference.x && actual.y == reference.y);
    }
};

int closes = 0;
int nativeCloses = 0;

std::uint64_t APS5_VABI GuestStreamRead(GuestStreamRec* stream, std::uint64_t offset, std::uint8_t* buffer, std::uint64_t count) {
    if (offset > stream->size) return 0;
    const std::uint64_t bytes = std::min(count, stream->size - offset);
    if (bytes) std::memcpy(buffer, static_cast<const std::uint8_t*>(stream->descriptor) + offset, bytes);
    return bytes;
}

void APS5_VABI GuestStreamClose(GuestStreamRec*) {
    ++closes;
}

unsigned long NativeStreamRead(FT_Stream stream, unsigned long offset, unsigned char* buffer, unsigned long count) {
    if (offset > stream->size) return 0;
    const unsigned long bytes = std::min(count, stream->size - offset);
    if (bytes) std::memcpy(buffer, static_cast<const unsigned char*>(stream->descriptor.pointer) + offset, bytes);
    return bytes;
}

void NativeStreamClose(FT_Stream) {
    ++nativeCloses;
}

void AttachStream(const std::filesystem::path& root) {
    const std::string afm = Type1Fixture::Afm();
    const std::string afmPath = (root / "app0" / "fixture.afm").string();
    const std::string emptyPath = (root / "app0" / "empty.afm").string();
    const std::string missingPath = (root / "app0" / "missing.afm").string();
    {
        AttachPair pair(Type1Fixture::Font());
        pair.Matches();
        Require(!(pair.face->face_flags & FT_FACE_FLAG_KERNING));
        GuestOpenArgs guest{};
        FT_Open_Args native{};
        guest.flags = native.flags = FT_OPEN_MEMORY;
        guest.memory_base = native.memory_base = reinterpret_cast<const unsigned char*>(afm.data());
        guest.memory_size = native.memory_size = static_cast<FT_Long>(afm.size());
        Require(FT_Attach_Stream_nid_postfix(pair.face, &guest) == 0 && FT_Attach_Stream(pair.oracle, &native) == 0);
        Require(pair.face->face_flags & FT_FACE_FLAG_KERNING);
        pair.Matches();
        guest.flags = native.flags = FT_OPEN_MEMORY | FT_OPEN_PATHNAME;
        Require(FT_Attach_Stream_nid_postfix(pair.face, &guest) == FT_Attach_Stream(pair.oracle, &native));
        Require(FT_Attach_Stream_nid_postfix(pair.face, &guest) == FT_Err_Invalid_Argument);
        guest.flags = native.flags = 0;
        Require(FT_Attach_Stream_nid_postfix(pair.face, &guest) == FT_Attach_Stream(pair.oracle, &native));
        Require(FT_Attach_Stream_nid_postfix(pair.face, &guest) == FT_Err_Invalid_Argument);
        GuestOpenArgs blank{};
        Require(FT_Attach_Stream_nid_postfix(pair.face, &blank) == FT_Err_Invalid_Argument);
        guest.flags = native.flags = FT_OPEN_STREAM;
        Require(FT_Attach_Stream_nid_postfix(pair.face, &guest) == FT_Attach_Stream(pair.oracle, &native));
        Require(FT_Attach_Stream_nid_postfix(pair.face, &guest) == FT_Err_Invalid_Argument);
        guest.flags = native.flags = FT_OPEN_STREAM | FT_OPEN_PATHNAME;
        Require(FT_Attach_Stream_nid_postfix(pair.face, &guest) == FT_Attach_Stream(pair.oracle, &native));
        Require(FT_Attach_Stream_nid_postfix(pair.face, &guest) == FT_Err_Invalid_Argument);
        GuestStreamRec stream{};
        FT_StreamRec nativeStream{};
        guest.stream = &stream;
        native.stream = &nativeStream;
        guest.flags = native.flags = FT_OPEN_MEMORY | FT_OPEN_STREAM;
        Require(FT_Attach_Stream_nid_postfix(pair.face, &guest) == FT_Attach_Stream(pair.oracle, &native));
        Require(FT_Attach_Stream_nid_postfix(pair.face, &guest) == FT_Err_Invalid_Argument && closes == 0);
        stream.close = GuestStreamClose;
        nativeStream.close = NativeStreamClose;
        for (const std::uint32_t flags : {FT_OPEN_MEMORY | FT_OPEN_STREAM, FT_OPEN_PATHNAME | FT_OPEN_STREAM, FT_OPEN_MEMORY | FT_OPEN_PATHNAME | FT_OPEN_STREAM}) {
            guest.flags = native.flags = flags;
            closes = nativeCloses = 0;
            Require(FT_Attach_Stream_nid_postfix(pair.face, &guest) == FT_Attach_Stream(pair.oracle, &native));
            Require(closes == 1 && nativeCloses == 1);
        }
        guest.flags = native.flags = FT_OPEN_MEMORY;
        closes = nativeCloses = 0;
        Require(FT_Attach_Stream_nid_postfix(pair.face, &guest) == 0 && FT_Attach_Stream(pair.oracle, &native) == 0);
        Require(closes == 0 && nativeCloses == 0);
        Require(RefusesAsFault("FT_Attach_Stream", [&] {
            FT_Attach_Stream_nid_postfix(pair.face, reinterpret_cast<const GuestOpenArgs*>(std::uintptr_t{0x10}));
        }));
        void* bogus = &bogus;
        guest.flags = native.flags = FT_OPEN_MEMORY | FT_OPEN_DRIVER | FT_OPEN_PARAMS;
        guest.driver = bogus;
        guest.num_params = native.num_params = 3;
        guest.params = bogus;
        native.driver = static_cast<FT_Module>(bogus);
        native.params = static_cast<FT_Parameter*>(bogus);
        Require(FT_Attach_Stream_nid_postfix(pair.face, &guest) == 0 && FT_Attach_Stream(pair.oracle, &native) == 0);
        Require(closes == 0 && nativeCloses == 0);
        pair.Matches();
        guest = {};
        guest.flags = FT_OPEN_MEMORY;
        guest.memory_size = 16;
        Require(Throws([&] { FT_Attach_Stream_nid_postfix(pair.face, &guest); }));
        GuestFaceRec* opened = nullptr;
        Require(Throws([&] { FT_Open_Face_nid_postfix(pair.library, &guest, 0, &opened); }) && !opened);
        native = {};
        native.flags = FT_OPEN_MEMORY;
        guest.memory_size = 0;
        Require(FT_Attach_Stream_nid_postfix(pair.face, &guest) == FT_Attach_Stream(pair.oracle, &native));
        FT_Face nativeOpened = nullptr;
        Require(FT_Open_Face_nid_postfix(pair.library, &guest, 0, &opened) == FT_Open_Face(pair.native, &native, 0, &nativeOpened));
        Require(!opened && !nativeOpened);
        pair.Matches();
        guest = {};
        guest.flags = FT_OPEN_PATHNAME;
        Require(Throws([&] { FT_Attach_Stream_nid_postfix(pair.face, &guest); }));
        Require(FT_Attach_Stream_nid_postfix(pair.face, nullptr) == FT_Attach_Stream(pair.oracle, nullptr));
        pair.Matches();
    }
    {
        AttachPair pair(Type1Fixture::Font());
        GuestOpenArgs guest{};
        FT_Open_Args native{};
        guest.flags = native.flags = FT_OPEN_PATHNAME;
        guest.pathname = const_cast<char*>("/app0/fixture.afm");
        native.pathname = const_cast<char*>(afmPath.c_str());
        Require(FT_Attach_Stream_nid_postfix(pair.face, &guest) == 0 && FT_Attach_Stream(pair.oracle, &native) == 0);
        pair.Matches();
        guest.pathname = const_cast<char*>("/app0/missing.afm");
        native.pathname = const_cast<char*>(missingPath.c_str());
        Require(FT_Attach_Stream_nid_postfix(pair.face, &guest) == FT_Attach_Stream(pair.oracle, &native));
        Require(FT_Attach_Stream_nid_postfix(pair.face, &guest) == FT_Err_Cannot_Open_Resource);
        guest.pathname = const_cast<char*>("/app0/empty.afm");
        native.pathname = const_cast<char*>(emptyPath.c_str());
        Require(FT_Attach_Stream_nid_postfix(pair.face, &guest) == FT_Attach_Stream(pair.oracle, &native));
        Require(FT_Attach_Stream_nid_postfix(pair.face, &guest) == FT_Err_Cannot_Open_Stream);
        pair.Matches();
    }
    for (const bool reader : {false, true}) {
        AttachPair pair(Type1Fixture::Font());
        auto* data = reinterpret_cast<std::uint8_t*>(const_cast<char*>(afm.data()));
        GuestStreamRec stream{};
        stream.base = reader ? nullptr : data;
        stream.size = afm.size();
        stream.descriptor = data;
        stream.read = reader ? GuestStreamRead : nullptr;
        stream.close = GuestStreamClose;
        FT_StreamRec nativeStream{};
        nativeStream.base = reader ? nullptr : data;
        nativeStream.size = afm.size();
        nativeStream.descriptor.pointer = data;
        nativeStream.read = reader ? NativeStreamRead : nullptr;
        nativeStream.close = NativeStreamClose;
        GuestOpenArgs guest{};
        FT_Open_Args native{};
        guest.flags = native.flags = FT_OPEN_STREAM;
        guest.stream = &stream;
        native.stream = &nativeStream;
        closes = nativeCloses = 0;
        Require(FT_Attach_Stream_nid_postfix(pair.face, &guest) == 0 && FT_Attach_Stream(pair.oracle, &native) == 0);
        Require(closes == 1 && nativeCloses == 1 && stream.pos == nativeStream.pos);
        Require(pair.face->face_flags & FT_FACE_FLAG_KERNING);
        pair.Matches();
    }
    {
        AttachPair pair(Type1Fixture::Font());
        auto* data = reinterpret_cast<std::uint8_t*>(const_cast<char*>(afm.data()));
        std::vector<std::uint8_t> decoy(afm.size());
        GuestStreamRec stream{};
        stream.size = afm.size();
        stream.close = GuestStreamClose;
        stream.cursor = data;
        stream.limit = data + afm.size();
        GuestOpenArgs guest{};
        guest.flags = FT_OPEN_STREAM;
        guest.stream = &stream;
        closes = 0;
        Require(Throws([&] { FT_Attach_Stream_nid_postfix(pair.face, &guest); }) && closes == 0);
        GuestFaceRec* opened = nullptr;
        Require(Throws([&] { FT_Open_Face_nid_postfix(pair.library, &guest, 0, &opened); }) && !opened && closes == 0);
        pair.Matches();
        FT_StreamRec nativeStream{};
        nativeStream.close = NativeStreamClose;
        FT_Open_Args native{};
        native.flags = FT_OPEN_STREAM;
        native.stream = &nativeStream;
        stream.size = 0;
        closes = nativeCloses = 0;
        const int empty = FT_Attach_Stream(pair.oracle, &native);
        Require(empty != 0 && FT_Attach_Stream_nid_postfix(pair.face, &guest) == empty && closes == nativeCloses);
        pair.Matches();
        stream.base = data;
        stream.size = afm.size();
        stream.cursor = decoy.data();
        stream.limit = decoy.data() + decoy.size();
        nativeStream.base = data;
        nativeStream.size = afm.size();
        closes = nativeCloses = 0;
        Require(FT_Attach_Stream_nid_postfix(pair.face, &guest) == 0 && FT_Attach_Stream(pair.oracle, &native) == 0);
        Require(closes == 1 && nativeCloses == 1 && stream.pos == nativeStream.pos);
        Require(pair.face->face_flags & FT_FACE_FLAG_KERNING);
        pair.Matches();
    }
    {
        AttachPair pair(FontFixture::BuildFont(3, {}));
        GuestOpenArgs guest{};
        FT_Open_Args native{};
        guest.flags = native.flags = FT_OPEN_MEMORY;
        guest.memory_base = native.memory_base = reinterpret_cast<const unsigned char*>(afm.data());
        guest.memory_size = native.memory_size = static_cast<FT_Long>(afm.size());
        Require(FT_Attach_Stream_nid_postfix(pair.face, &guest) == FT_Attach_Stream(pair.oracle, &native));
        Require(FT_Attach_Stream_nid_postfix(pair.face, &guest) == FT_Err_Unimplemented_Feature);
        Require(FT_Attach_Stream_nid_postfix(nullptr, &guest) == FT_Attach_Stream(nullptr, &native));
        GuestFaceRec empty{};
        Require(FT_Attach_Stream_nid_postfix(&empty, &guest) == FT_Err_Invalid_Face_Handle);
    }
}

}

int main() {
    NewLibrary();
    GuestAllocator();
    ReferenceFace();
    ReferenceLibrary();
    LookupRenderer();
    const auto root = std::filesystem::temp_directory_path() / ("anyps5-freetype-library-object-" + std::to_string(std::random_device{}()));
    Require(std::filesystem::create_directory(root));
    std::filesystem::create_directory(root / "app0");
    const std::string afm = Type1Fixture::Afm();
    {
        std::ofstream file(root / "app0" / "fixture.afm", std::ios::binary);
        file.write(afm.data(), static_cast<std::streamsize>(afm.size()));
        Require(static_cast<bool>(file));
        std::ofstream empty(root / "app0" / "empty.afm", std::ios::binary);
        Require(static_cast<bool>(empty));
    }
    const auto previous = std::filesystem::current_path();
    std::filesystem::current_path(root);
    AttachStream(root);
    LibraryGuestPointers();
    std::filesystem::current_path(previous);
    std::filesystem::remove_all(root);
    std::puts("FreeType library object tests passed");
}
