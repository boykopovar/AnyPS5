#include "tests/AppArchiveFixture.hpp"
#include "FontFixture.hpp"
#include "GuardedBuffer.hpp"
#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include FT_MODULE_H
#include FT_PARAMETER_TAGS_H

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#ifdef _WIN32
#include <process.h>
#endif
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <sys/mman.h>
#include <unistd.h>
#endif

using namespace FreeType;

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "FreeType open face check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

static void SameFace(const GuestFaceRec* guest, FT_Face native, bool externalStream = false) {
    Require(guest->num_faces == native->num_faces && guest->face_index == native->face_index);
    const auto expectedFlags = native->face_flags | (externalStream ? FT_FACE_FLAG_EXTERNAL_STREAM : 0);
    Require(guest->face_flags == expectedFlags && guest->num_glyphs == native->num_glyphs);
    Require(guest->units_per_EM == native->units_per_EM && guest->ascender == native->ascender && guest->descender == native->descender);
}

static int streamReads = 0;
static int streamCloses = 0;

static std::uint64_t APS5_VABI ReadStream(GuestStreamRec* stream, std::uint64_t offset, unsigned char* output, std::uint64_t count) {
    ++streamReads;
    if (!count || offset >= stream->size) return 0;
    const auto length = std::min(count, stream->size - offset);
    std::memcpy(output, stream->base + offset, static_cast<std::size_t>(length));
    stream->pos = offset + length;
    return length;
}

static void APS5_VABI CloseStream(GuestStreamRec*) {
    ++streamCloses;
}

static void AllowFollowingPage(unsigned char* lastByte) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(lastByte + 1, 4096, PAGE_READWRITE, &previous) != 0);
#else
    const long page = sysconf(_SC_PAGESIZE);
    Require(page > 0);
    Require(mprotect(lastByte + 1, static_cast<std::size_t>(page), PROT_READ | PROT_WRITE) == 0);
#endif
}

static bool FaultsAs(const char* function, auto call) {
    errno = 71;
    try {
        call();
    } catch (const GuestFaultError& error) {
        return errno == 71 && std::string(error.what()).starts_with(std::string(function) + " called with an input the console module faults on");
    }
    return false;
}

static void CheckLibraryPointers(GuestLibrary& library, const GuestOpenArgs& memory) {
    GuestFaceRec* face = reinterpret_cast<GuestFaceRec*>(1);
    auto* const unmapped = reinterpret_cast<GuestLibrary*>(std::uintptr_t{0x10});
    Require(FaultsAs("FT_Open_Face", [&] { FT_Open_Face_nid_postfix(unmapped, &memory, 0, &face); }));
    Require(face == reinterpret_cast<GuestFaceRec*>(1));
    Require(FT_Open_Face_nid_postfix(nullptr, &memory, 0, &face) == FT_Err_Invalid_Library_Handle);

    {
        GuardedBuffer guarded;
        auto* placed = guarded.Front<unsigned char>();
        std::memcpy(placed, &library.host, sizeof(library.host));
        auto* handle = reinterpret_cast<GuestLibrary*>(placed);
        std::array<unsigned char, 64> before{};
        std::memcpy(before.data(), placed, before.size());
        guarded.ReadOnly();
        face = nullptr;
        Require(FT_Open_Face_nid_postfix(handle, &memory, 0, nullptr) == FT_Err_Invalid_Argument);
        Require(std::memcmp(before.data(), placed, before.size()) == 0);
        Require(face == nullptr);
    }

    {
        GuardedBuffer guarded;
        auto* hostBytes = guarded.At<unsigned char>(4);
        std::memcpy(hostBytes, &library.host, 4);
        auto* handle = reinterpret_cast<GuestLibrary*>(hostBytes);
        std::array<unsigned char, 4> before{};
        std::memcpy(before.data(), hostBytes, before.size());
        Require(FaultsAs("FT_Open_Face", [&] { FT_Open_Face_nid_postfix(handle, &memory, 0, nullptr); }));
        Require(std::memcmp(before.data(), hostBytes, before.size()) == 0);
        AllowFollowingPage(guarded.At<unsigned char>(1));
        std::memcpy(hostBytes, &library.host, sizeof(library.host));
        Require(FT_Open_Face_nid_postfix(handle, &memory, 0, nullptr) == FT_Err_Invalid_Argument);
    }
}

static FT_Error OpensAsNative(GuestLibrary& library, FT_Library native, const std::vector<unsigned char>& font, std::uint32_t flags, const char* driver, std::vector<GuestParameter> parameters = {}) {
    std::vector<FT_Parameter> nativeParameters;
    for (const auto& parameter : parameters)
        if (std::in_range<FT_ULong>(parameter.tag)) nativeParameters.push_back({static_cast<FT_ULong>(parameter.tag), parameter.data});
    void* guestDriver = driver ? FT_Get_Module_nid_postfix(&library, driver) : nullptr;
    const FT_Module nativeDriver = driver ? FT_Get_Module(native, driver) : nullptr;
    Require(!driver || (guestDriver && nativeDriver));
    GuestOpenArgs guest{FT_OPEN_MEMORY | flags, font.data(), static_cast<std::int64_t>(font.size()), nullptr, nullptr, guestDriver,
                        static_cast<std::int32_t>(parameters.size()), parameters.data()};
    FT_Open_Args host{FT_OPEN_MEMORY | flags, font.data(), static_cast<FT_Long>(font.size()), nullptr, nullptr, nativeDriver,
                      static_cast<FT_Int>(nativeParameters.size()), nativeParameters.data()};
    GuestFaceRec* face = nullptr;
    FT_Face expected = nullptr;
    const FT_Error error = FT_Open_Face(native, &host, 0, &expected);
    Require(FT_Open_Face_nid_postfix(&library, &guest, 0, &face) == error);
    Require((error == 0) == (face != nullptr) && (error == 0) == (expected != nullptr));
    if (face) {
        SameFace(face, expected);
        Require(FT_Done_Face_nid_postfix(face) == 0 && FT_Done_Face(expected) == 0);
    }
    return error;
}

static bool NotImplementedOpen(GuestLibrary& library, const GuestOpenArgs& args) {
    const auto before = NotImplementedCalls_nid_no_patch();
    GuestFaceRec* face = nullptr;
    try {
        FT_Open_Face_nid_postfix(&library, &args, 0, &face);
    } catch (const std::runtime_error&) {
        return !face && NotImplementedCalls_nid_no_patch() == before + 1;
    }
    return false;
}

static void CheckOpenDriver(GuestLibrary& library, FT_Library native, const std::vector<unsigned char>& font) {
    Require(OpensAsNative(library, native, font, FT_OPEN_DRIVER, nullptr) == 0);
#if ANYPS5_FREETYPE_BUNDLED
    Require(OpensAsNative(library, native, font, FT_OPEN_DRIVER, "truetype") == 0);
    Require(OpensAsNative(library, native, font, FT_OPEN_DRIVER, "pcf") == FT_Err_Unknown_File_Format);
    Require(OpensAsNative(library, native, font, FT_OPEN_DRIVER, "sfnt") == FT_Err_Invalid_Handle);
    Require(OpensAsNative(library, native, font, FT_OPEN_DRIVER | FT_OPEN_PARAMS, "truetype", {{FT_PARAM_TAG_IGNORE_SBIX, nullptr}}) == 0);
#endif
    GuestOpenArgs foreign{FT_OPEN_MEMORY | FT_OPEN_DRIVER, font.data(), static_cast<std::int64_t>(font.size()), nullptr, nullptr,
                          FT_Get_Module(native, "truetype"), 0, nullptr};
    Require(NotImplementedOpen(library, foreign));
}

static void CheckOtherParameterTags(GuestLibrary& library, FT_Library native) {
    const auto font = FontFixture::BuildFont(3, {{"sbix", FontFixture::Words({1, 1, 0, 1, 0, 12, 16, 72, 0, 20, 0, 20, 0, 20, 0, 20})}});
    int data = 1;
    const auto flags = [&](std::vector<GuestParameter> parameters) {
        GuestOpenArgs args{FT_OPEN_MEMORY | FT_OPEN_PARAMS, font.data(), static_cast<std::int64_t>(font.size()), nullptr, nullptr, nullptr,
                           static_cast<std::int32_t>(parameters.size()), parameters.data()};
        GuestFaceRec* face = nullptr;
        Require(OpensAsNative(library, native, font, FT_OPEN_PARAMS, nullptr, parameters) == 0);
        Require(FT_Open_Face_nid_postfix(&library, &args, 0, &face) == 0 && face);
        const auto result = face->face_flags;
        Require(FT_Done_Face_nid_postfix(face) == 0);
        return result;
    };
    const auto plain = flags({});
    Require((plain & FT_FACE_FLAG_SBIX) != 0);
    Require((flags({{FT_PARAM_TAG_IGNORE_SBIX, nullptr}}) & FT_FACE_FLAG_SBIX) == 0);
    Require((flags({{FT_MAKE_TAG('a', 'b', 'c', 'd'), &data}, {FT_PARAM_TAG_IGNORE_SBIX, &data}}) & FT_FACE_FLAG_SBIX) == 0);
    Require(flags({{FT_MAKE_TAG('a', 'b', 'c', 'd'), &data}, {FT_PARAM_TAG_UNPATENTED_HINTING, nullptr}, {FT_PARAM_TAG_INCREMENTAL, nullptr}}) == plain);
    Require(flags({{(std::uint64_t{1} << 32) | FT_PARAM_TAG_IGNORE_SBIX, nullptr}}) == plain);
    GuestParameter incremental{FT_PARAM_TAG_INCREMENTAL, &data};
    GuestOpenArgs args{FT_OPEN_MEMORY | FT_OPEN_PARAMS, font.data(), static_cast<std::int64_t>(font.size()), nullptr, nullptr, nullptr, 1, &incremental};
    Require(NotImplementedOpen(library, args));
}

static void CheckOpenParameters(GuestLibrary& library, FT_Library native) {
    constexpr int nameIds[] = {1, 2, 16, 17};
    constexpr std::string_view names[] = {"Legacy Family", "Regular", "Typographic Family", "Typographic Style"};
    auto nameTable = FontFixture::Words({0, 4, 54});
    std::vector<unsigned char> strings;
    for (std::size_t i = 0; i < std::size(nameIds); ++i) {
        const auto record = FontFixture::Words({3, 1, 0x0409, nameIds[i], static_cast<int>(2 * names[i].size()), static_cast<int>(strings.size())});
        nameTable.insert(nameTable.end(), record.begin(), record.end());
        for (const unsigned char c : names[i]) FontFixture::Put16(strings, c);
    }
    nameTable.insert(nameTable.end(), strings.begin(), strings.end());
    const auto font = FontFixture::BuildFont(3, {{"name", nameTable}});
    GuestParameter guestParameters[] = {{FT_PARAM_TAG_IGNORE_TYPOGRAPHIC_FAMILY, nullptr}, {FT_PARAM_TAG_IGNORE_TYPOGRAPHIC_SUBFAMILY, nullptr}};
    FT_Parameter nativeParameters[] = {{FT_PARAM_TAG_IGNORE_TYPOGRAPHIC_FAMILY, nullptr}, {FT_PARAM_TAG_IGNORE_TYPOGRAPHIC_SUBFAMILY, nullptr}};
    for (const int count : {1, 2, 0, -1}) {
        const auto flags = FT_OPEN_MEMORY | (count >= 0 ? FT_OPEN_PARAMS : 0u);
        GuestOpenArgs guest{flags, font.data(), static_cast<std::int64_t>(font.size()), nullptr, nullptr, nullptr, count, guestParameters};
        FT_Open_Args host{flags, font.data(), static_cast<FT_Long>(font.size()), nullptr, nullptr, nullptr, count, nativeParameters};
        GuestFaceRec* face = nullptr;
        FT_Face expected = nullptr;
        Require(FT_Open_Face(native, &host, 0, &expected) == 0);
        Require(expected->family_name && std::string_view(expected->family_name) == names[count >= 1 ? 0 : 2]);
        Require(expected->style_name && std::string_view(expected->style_name) == names[count >= 2 ? 1 : 3]);
        Require(FT_Open_Face_nid_postfix(&library, &guest, 0, &face) == 0 && face);
        Require(face->family_name && std::string_view(face->family_name) == expected->family_name);
        Require(face->style_name && std::string_view(face->style_name) == expected->style_name);
        Require(FT_Done_Face_nid_postfix(face) == 0 && FT_Done_Face(expected) == 0);
    }

    GuestOpenArgs invalid{FT_OPEN_MEMORY | FT_OPEN_PARAMS, font.data(), static_cast<std::int64_t>(font.size()), nullptr, nullptr, nullptr, 1, nullptr};
    GuestFaceRec* face = nullptr;
    errno = 71;
    Require(FT_Open_Face_nid_postfix(&library, &invalid, 0, &face) == FT_Err_Invalid_Argument);
    Require(!face && errno == 71);
    invalid.params = reinterpret_cast<void*>(std::uintptr_t{0x10});
    Require(FT_Open_Face_nid_postfix(&library, &invalid, 0, &face) == FT_Err_Invalid_Argument);
    Require(!face && errno == 71);
    invalid.params = guestParameters;
    invalid.num_params = -1;
    Require(FT_Open_Face_nid_postfix(&library, &invalid, 0, &face) == FT_Err_Invalid_Argument);
    Require(!face && errno == 71);
}

struct SeekScript {
    int seeks = 0;
    int reads = 0;
    int rejected = -1;
    std::uint64_t failure = 1;
};

static std::uint64_t ScriptedRead(SeekScript& script, const unsigned char* data, std::uint64_t size, std::uint64_t offset, unsigned char* output, std::uint64_t count) {
    if (!count) return script.seeks++ == script.rejected ? script.failure : 0;
    ++script.reads;
    if (offset >= size) return 0;
    const auto length = std::min(count, size - offset);
    std::memcpy(output, data + offset, static_cast<std::size_t>(length));
    return length;
}

static std::uint64_t APS5_VABI GuestScriptedRead(GuestStreamRec* stream, std::uint64_t offset, unsigned char* output, std::uint64_t count) {
    return ScriptedRead(*static_cast<SeekScript*>(stream->descriptor), static_cast<const unsigned char*>(stream->pathname), stream->size, offset, output, count);
}

static unsigned long NativeScriptedRead(FT_Stream stream, unsigned long offset, unsigned char* output, unsigned long count) {
    return static_cast<unsigned long>(ScriptedRead(*static_cast<SeekScript*>(stream->descriptor.pointer), static_cast<const unsigned char*>(stream->pathname.pointer),
                                                   stream->size, offset, output, count));
}

static bool OpensWithSameSeekResult(GuestLibrary& library, FT_Library native, const std::vector<unsigned char>& font, int rejected, std::uint64_t failure, int& seeks) {
    SeekScript guestScript{0, 0, rejected, failure};
    SeekScript nativeScript{0, 0, rejected, 1};
    GuestStreamRec guestStream{};
    guestStream.size = font.size();
    guestStream.descriptor = &guestScript;
    guestStream.pathname = const_cast<unsigned char*>(font.data());
    guestStream.read = GuestScriptedRead;
    FT_StreamRec nativeStream{};
    nativeStream.size = static_cast<unsigned long>(font.size());
    nativeStream.descriptor.pointer = &nativeScript;
    nativeStream.pathname.pointer = const_cast<unsigned char*>(font.data());
    nativeStream.read = NativeScriptedRead;
    GuestOpenArgs guestArgs{FT_OPEN_STREAM, nullptr, 0, nullptr, &guestStream, nullptr, 0, nullptr};
    FT_Open_Args nativeArgs{FT_OPEN_STREAM, nullptr, 0, nullptr, &nativeStream, nullptr, 0, nullptr};
    GuestFaceRec* face = nullptr;
    FT_Face expected = nullptr;
    const FT_Error error = FT_Open_Face(native, &nativeArgs, 0, &expected);
    Require(FT_Open_Face_nid_postfix(&library, &guestArgs, 0, &face) == error);
    Require((face != nullptr) == (expected != nullptr) && (error == 0) == (face != nullptr));
    if (face) {
        SameFace(face, expected, true);
        const FT_Error loadError = FT_Load_Glyph(expected, 1, FT_LOAD_NO_SCALE);
        Require(rejected >= 0 || loadError == 0);
        Require(FT_Load_Glyph_nid_postfix(face, 1, FT_LOAD_NO_SCALE) == loadError);
        Require(FT_Done_Face_nid_postfix(face) == 0 && FT_Done_Face(expected) == 0);
    }
    Require(guestScript.seeks == nativeScript.seeks && guestScript.reads == nativeScript.reads && guestScript.reads > 0);
    seeks = nativeScript.seeks;
    return error == 0;
}

static void CheckStreamSeeks(GuestLibrary& library, FT_Library native, const std::vector<unsigned char>& font) {
    int total = 0;
    Require(OpensWithSameSeekResult(library, native, font, -1, 1, total) && total > 0);
    for (const std::uint64_t failure : {std::uint64_t{1}, std::uint64_t{1} << 32, ~std::uint64_t{0}}) {
        int openFailures = 0;
        for (int rejected = 0; rejected < total; ++rejected) {
            int seeks = 0;
            if (!OpensWithSameSeekResult(library, native, font, rejected, failure, seeks)) ++openFailures;
            Require(seeks > rejected);
        }
        Require(openFailures > 0);
    }
}

int main([[maybe_unused]] int argc, [[maybe_unused]] char** argv) {
    const auto previous = std::filesystem::current_path();
#ifdef _WIN32
    if (argc == 1) {
        const auto executable = std::filesystem::absolute(argv[0]);
        const auto directory = AppArchiveFixture::EnterFreshRoot("GuestFreeTypeOpenFace");
        const wchar_t* arguments[] = {L"GuestFreeTypeOpenFace", L"--archive", nullptr};
        const auto status = _wspawnv(_P_WAIT, executable.c_str(), arguments);
        std::filesystem::current_path(previous);
        std::filesystem::remove_all(directory);
        return status == 0 ? 0 : 1;
    }
    if (argc != 2 || std::strcmp(argv[1], "--archive") != 0) return 2;
    const auto root = previous / "fixture";
    if (!std::filesystem::create_directory(root)) return 2;
    std::filesystem::create_directory(root / "app0");
    std::filesystem::current_path(root);
#else
    const auto root = AppArchiveFixture::EnterFreshRoot("GuestFreeTypeOpenFace");
#endif
    const std::vector<unsigned char> font = FontFixture::BuildFont(3, {});
    {
        std::ofstream file(root / "app0" / "open.ttf", std::ios::binary);
        file.write(reinterpret_cast<const char*>(font.data()), static_cast<std::streamsize>(font.size()));
        Require(static_cast<bool>(file));
    }

    AppArchiveFixture::WriteArchive(root / "app0.zar", {
        {"fonts/packed.ttf", {font.begin(), font.end()}},
        {"open.ttf", {'x'}},
    });
    GuestLibrary library{};
    FT_Library native = nullptr;
    Require(FT_Init_FreeType(&library.host) == 0 && FT_Init_FreeType(&native) == 0);

    GuestOpenArgs memory{FT_OPEN_MEMORY, font.data(), static_cast<std::int64_t>(font.size()), nullptr, nullptr, nullptr, 0, nullptr};
    FT_Open_Args nativeMemory{FT_OPEN_MEMORY, font.data(), static_cast<FT_Long>(font.size()), nullptr, nullptr, nullptr, 0, nullptr};
    GuestFaceRec* face = nullptr;
    FT_Face expected = nullptr;
    Require(FT_Open_Face_nid_postfix(&library, &memory, 0, &face) == FT_Open_Face(native, &nativeMemory, 0, &expected));
    Require(face && expected);
    SameFace(face, expected);
    Require(FT_Done_Face_nid_postfix(face) == 0 && FT_Done_Face(expected) == 0);

    GuestStreamRec memoryStream{};
    memoryStream.base = const_cast<unsigned char*>(font.data());
    memoryStream.size = font.size();
    memoryStream.close = CloseStream;
    GuestOpenArgs memoryStreamArgs{FT_OPEN_STREAM, nullptr, 0, nullptr, &memoryStream, nullptr, 0, nullptr};
    face = nullptr;
    expected = nullptr;
    Require(FT_Open_Face_nid_postfix(&library, &memoryStreamArgs, 0, &face) == FT_Open_Face(native, &nativeMemory, 0, &expected));
    Require(face && expected && streamCloses == 0);
    SameFace(face, expected, true);
    Require(FT_Done_Face_nid_postfix(face) == 0 && FT_Done_Face(expected) == 0);
    Require(streamCloses == 1);

    GuestStreamRec callbackStream{};
    callbackStream.base = const_cast<unsigned char*>(font.data());
    callbackStream.size = font.size();
    callbackStream.read = ReadStream;
    callbackStream.close = CloseStream;
    GuestOpenArgs callbackArgs{FT_OPEN_STREAM, nullptr, 0, nullptr, &callbackStream, nullptr, 0, nullptr};
    face = nullptr;
    expected = nullptr;
    Require(FT_Open_Face_nid_postfix(&library, &callbackArgs, 0, &face) == FT_Open_Face(native, &nativeMemory, 0, &expected));
    Require(face && expected && streamReads > 0 && streamCloses == 1);
    SameFace(face, expected, true);
    Require(FT_Done_Face_nid_postfix(face) == 0 && FT_Done_Face(expected) == 0);
    Require(streamCloses == 2);

    unsigned char invalidBytes[4]{};
    GuestStreamRec invalidStream{};
    invalidStream.base = invalidBytes;
    invalidStream.size = sizeof(invalidBytes);
    invalidStream.close = CloseStream;
    GuestOpenArgs invalidStreamArgs{FT_OPEN_STREAM, nullptr, 0, nullptr, &invalidStream, nullptr, 0, nullptr};
    face = nullptr;
    Require(FT_Open_Face_nid_postfix(&library, &invalidStreamArgs, 0, &face) != 0);
    Require(face == nullptr && streamCloses == 3);

    char path[] = "/app0/open.ttf";
    GuestOpenArgs byPath{FT_OPEN_PATHNAME, nullptr, 0, path, nullptr, nullptr, 0, nullptr};
    FT_Open_Args nativePath{FT_OPEN_MEMORY, font.data(), static_cast<FT_Long>(font.size()), nullptr, nullptr, nullptr, 0, nullptr};
    face = nullptr;
    expected = nullptr;
    Require(FT_Open_Face_nid_postfix(&library, &byPath, 0, &face) == FT_Open_Face(native, &nativePath, 0, &expected));
    Require(face && expected);
    SameFace(face, expected);
    Require(FT_Done_Face_nid_postfix(face) == 0 && FT_Done_Face(expected) == 0);

    char packed[] = "/app0/fonts/packed.ttf";
    GuestOpenArgs byArchive{FT_OPEN_PATHNAME, nullptr, 0, packed, nullptr, nullptr, 0, nullptr};
    Require(FT_Open_Face(native, &nativePath, 0, &expected) == 0);
    Require(FT_Open_Face_nid_postfix(&library, &byArchive, 0, &face) == 0 && face);
    SameFace(face, expected);
    Require(FT_Done_Face_nid_postfix(face) == 0);
    Require(FT_New_Face_nid_postfix(&library, packed, 0, &face) == 0 && face);
    SameFace(face, expected);
    Require(FT_Done_Face_nid_postfix(face) == 0 && FT_Done_Face(expected) == 0);

    char missing[] = "/app0/missing.ttf";
    GuestOpenArgs byMissingPath{FT_OPEN_PATHNAME, nullptr, 0, missing, nullptr, nullptr, 0, nullptr};
    face = reinterpret_cast<GuestFaceRec*>(1);
    Require(FT_Open_Face_nid_postfix(&library, &byMissingPath, 0, &face) == FT_Err_Cannot_Open_Resource);
    GuestOpenArgs nullPath{FT_OPEN_PATHNAME, nullptr, 0, nullptr, nullptr, nullptr, 0, nullptr};
    Require(FT_Open_Face_nid_postfix(&library, &nullPath, 0, &face) == FT_Err_Invalid_Argument);

    GuestOpenArgs both{FT_OPEN_MEMORY | FT_OPEN_PATHNAME, font.data(), static_cast<std::int64_t>(font.size()), path, nullptr, nullptr, 0, nullptr};
    FT_Open_Args nativeBoth{FT_OPEN_MEMORY | FT_OPEN_PATHNAME, font.data(), static_cast<FT_Long>(font.size()), path, nullptr, nullptr, 0, nullptr};
    face = reinterpret_cast<GuestFaceRec*>(1);
    expected = nullptr;
    Require(FT_Open_Face_nid_postfix(&library, &both, 0, &face) == FT_Err_Invalid_Argument);
    Require(FT_Open_Face(native, &nativeBoth, 0, &expected) == FT_Err_Invalid_Argument);
    Require(face == reinterpret_cast<GuestFaceRec*>(1));

    FT_Open_Args nativeNullMemory{FT_OPEN_MEMORY, nullptr, 0, nullptr, nullptr, nullptr, 0, nullptr};
    GuestOpenArgs nullMemory{FT_OPEN_MEMORY, nullptr, 0, nullptr, nullptr, nullptr, 0, nullptr};
    expected = nullptr;
    Require(FT_Open_Face_nid_postfix(&library, &nullMemory, 0, &face) == FT_Open_Face(native, &nativeNullMemory, 0, &expected));
    GuestOpenArgs noSource{0, nullptr, 0, nullptr, nullptr, nullptr, 0, nullptr};
    FT_Open_Args nativeNoSource{};
    Require(FT_Open_Face_nid_postfix(&library, &noSource, 0, &face) == FT_Open_Face(native, &nativeNoSource, 0, &expected));

    face = nullptr;
    expected = nullptr;
    Require(FT_Open_Face_nid_postfix(&library, &memory, -1, nullptr) == FT_Open_Face(native, &nativeMemory, -1, nullptr));
    Require(FT_Open_Face_nid_postfix(&library, &memory, 0, nullptr) == FT_Open_Face(native, &nativeMemory, 0, nullptr));
    Require(FT_Open_Face_nid_postfix(&library, &memory, 1, &face) == FT_Open_Face(native, &nativeMemory, 1, &expected));
    Require(face == nullptr && expected == nullptr);
    Require(FT_Open_Face_nid_postfix(&library, nullptr, 0, &face) == FT_Open_Face(native, nullptr, 0, &expected));
    face = nullptr;
    errno = 71;
    bool faulted = false;
    try {
        FT_Open_Face_nid_postfix(&library, reinterpret_cast<const GuestOpenArgs*>(std::uintptr_t{0x10}), 0, &face);
    } catch (const std::runtime_error& error) {
        faulted = std::string(error.what()).starts_with("FT_Open_Face called with an input the console module faults on");
    }
    Require(faulted && errno == 71 && face == nullptr);
    Require(FT_Open_Face_nid_postfix(nullptr, &memory, 0, &face) == FT_Open_Face(nullptr, &nativeMemory, 0, &expected));
    CheckLibraryPointers(library, memory);
    const FT_Long maskedIndex = static_cast<FT_Long>(0x80000000ll);
    GuestFaceRec* masked = nullptr;
    FT_Face nativeMasked = nullptr;
    Require(FT_Open_Face_nid_postfix(&library, &memory, 0x180000000ll, &masked) == FT_Open_Face(native, &nativeMemory, maskedIndex, &nativeMasked));
    Require(masked && nativeMasked);
    Require(FT_Done_Face_nid_postfix(masked) == 0 && FT_Done_Face(nativeMasked) == 0);

    CheckOpenParameters(library, native);
    CheckOpenDriver(library, native, font);
    CheckOtherParameterTags(library, native);
    CheckStreamSeeks(library, native, font);
    Require(FT_Done_FreeType(library.host) == 0 && FT_Done_FreeType(native) == 0);
#ifndef _WIN32
    std::filesystem::current_path(previous);
    std::filesystem::remove_all(root);
#endif
}
