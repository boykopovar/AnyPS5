#include "FontFixture.hpp"
#include "GuardedBuffer.hpp"
#include "Type1Fixture.hpp"
#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

using namespace FreeType;

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "FreeType attach file check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

struct FacePair {
    std::vector<unsigned char> bytes;
    GuestLibrary library{};
    FT_Library native = nullptr;
    GuestFace guest;
    FT_Face oracle = nullptr;

    explicit FacePair(std::vector<unsigned char> font) : bytes(std::move(font)) {
        Require(FT_Init_FreeType(&library.host) == 0 && FT_Init_FreeType(&native) == 0);
        guest.library = &library;
        Require(FT_New_Memory_Face(library.host, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &guest.host) == 0);
        Require(FT_New_Memory_Face(native, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &oracle) == 0);
        SyncFace(guest);
    }

    ~FacePair() {
        Require(FT_Done_Face(guest.host) == 0 && FT_Done_Face(oracle) == 0);
        Require(FT_Done_FreeType(library.host) == 0 && FT_Done_FreeType(native) == 0);
    }

    void KerningMatches(std::uint32_t left, std::uint32_t right, FT_Pos expected) const {
        FT_Vector actual{7, 7};
        FT_Vector reference{7, 7};
        Require(FT_Get_Kerning(guest.host, left, right, FT_KERNING_UNSCALED, &actual) == FT_Get_Kerning(oracle, left, right, FT_KERNING_UNSCALED, &reference));
        Require(actual.x == reference.x && actual.y == reference.y && reference.x == expected);
    }

    void FaceMetricsMatch() const {
        Require(guest.rec.face_flags == oracle->face_flags);
        Require(guest.rec.bbox.xMin == oracle->bbox.xMin && guest.rec.bbox.yMin == oracle->bbox.yMin);
        Require(guest.rec.bbox.xMax == oracle->bbox.xMax && guest.rec.bbox.yMax == oracle->bbox.yMax);
        Require(guest.rec.ascender == oracle->ascender && guest.rec.descender == oracle->descender);
    }
};

static bool FaultsAs(const char* function, auto call) {
    errno = 71;
    try {
        call();
    } catch (const GuestFaultError& error) {
        return errno == 71 && std::string(error.what()).starts_with(std::string(function) + " called with an input the console module faults on");
    }
    return false;
}

static std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    const long size = sysconf(_SC_PAGESIZE);
    Require(size > 0);
    return static_cast<std::size_t>(size);
#endif
}

static void ProtectPage(void* address, std::size_t size, bool writable) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(address, size, writable ? PAGE_READWRITE : PAGE_READONLY, &previous) != 0);
#else
    Require(mprotect(address, size, writable ? (PROT_READ | PROT_WRITE) : PROT_READ) == 0);
#endif
}

static void CheckSplitFacePage(std::size_t pageOffset) {
    Require(pageOffset % alignof(GuestFaceRec) == 0);
    FacePair pair(Type1Fixture::Font());
    GuardedBuffer guarded;
    guarded.ReadableAfter();
    const std::size_t page = PageSize();
    auto* const boundary = guarded.At<unsigned char>(1) + 1;
    auto* const writableHalf = boundary - pageOffset;
    auto* const copy = reinterpret_cast<GuestFaceRec*>(writableHalf);
    ProtectPage(boundary, page, true);
    std::memcpy(writableHalf, &pair.guest.rec, sizeof(GuestFaceRec));
    std::array<unsigned char, sizeof(GuestFaceRec)> before{};
    std::memcpy(before.data(), writableHalf, before.size());
    ProtectPage(boundary, page, false);
    Require(FaultsAs("FT_Attach_File_nid_postfix", [&] { FT_Attach_File_nid_postfix(copy, "/app0/fixture.afm"); }));
    Require(std::memcmp(before.data(), writableHalf, pageOffset) == 0);
    Require(std::memcmp(before.data() + pageOffset, boundary, sizeof(GuestFaceRec) - pageOffset) == 0);
}

static void CheckGuardedFaceWrites(const std::string& nativePath) {
    {
        FacePair pair(Type1Fixture::Font());
        GuardedBuffer guarded;
        auto* copy = guarded.Front<GuestFaceRec>();
        *copy = pair.guest.rec;
        std::array<unsigned char, sizeof(GuestFaceRec)> before{};
        std::memcpy(before.data(), copy, before.size());
        guarded.ReadOnly();
        Require(FT_Attach_File_nid_postfix(copy, "/app0/missing.afm") == FT_Err_Cannot_Open_Resource);
        Require(std::memcmp(before.data(), copy, before.size()) == 0);
        Require(FaultsAs("FT_Attach_File_nid_postfix", [&] { FT_Attach_File_nid_postfix(copy, "/app0/fixture.afm"); }));
        Require(std::memcmp(before.data(), copy, before.size()) == 0);
    }
    {
        FacePair pair(FontFixture::BuildFont(3, {}));
        GuardedBuffer guarded;
        auto* copy = guarded.Front<GuestFaceRec>();
        *copy = pair.guest.rec;
        std::array<unsigned char, sizeof(GuestFaceRec)> before{};
        std::memcpy(before.data(), copy, before.size());
        guarded.ReadOnly();
        Require(FT_Attach_File_nid_postfix(copy, "/app0/fixture.afm") == FT_Attach_File(pair.oracle, nativePath.c_str()));
        Require(std::memcmp(before.data(), copy, before.size()) == 0);
    }
    static_assert(offsetof(GuestFaceRec, units_per_EM) % alignof(GuestFaceRec) == 0);
    static_assert(offsetof(GuestFaceRec, bbox) + sizeof(GuestBBox) <= offsetof(GuestFaceRec, units_per_EM));
    static_assert(offsetof(GuestFaceRec, ascender) >= offsetof(GuestFaceRec, units_per_EM));
    CheckSplitFacePage(offsetof(GuestFaceRec, units_per_EM));
    static_assert((offsetof(GuestFaceRec, bbox) + sizeof(std::int64_t)) % alignof(GuestFaceRec) == 0);
    CheckSplitFacePage(offsetof(GuestFaceRec, bbox) + sizeof(std::int64_t));
    {
        FacePair pair(Type1Fixture::Font());
        GuardedBuffer guarded;
        auto* copy = guarded.Front<GuestFaceRec>();
        *copy = pair.guest.rec;
        errno = 71;
        const FT_Error actual = FT_Attach_File_nid_postfix(copy, "/app0/fixture.afm");
        Require(errno == 71);
        Require(actual == FT_Attach_File(pair.oracle, nativePath.c_str()));
        Require(copy->face_flags == pair.oracle->face_flags);
        Require(copy->bbox.xMin == pair.oracle->bbox.xMin && copy->bbox.yMin == pair.oracle->bbox.yMin);
        Require(copy->bbox.xMax == pair.oracle->bbox.xMax && copy->bbox.yMax == pair.oracle->bbox.yMax);
        Require(copy->ascender == pair.oracle->ascender && copy->descender == pair.oracle->descender);
    }
}

int main() {
    const auto root = std::filesystem::temp_directory_path() / ("anyps5-freetype-attach-" + std::to_string(std::random_device{}()));
    Require(std::filesystem::create_directory(root));
    std::filesystem::create_directory(root / "app0");
    std::string afm = Type1Fixture::Afm();
    const std::string originalMetrics = "FontBBox 0 0 600 700\nUnderlinePosition -100\nUnderlineThickness 50\nAscender 700\nDescender 0\n";
    const auto metricsOffset = afm.find(originalMetrics);
    Require(metricsOffset != std::string::npos);
    afm.replace(metricsOffset, originalMetrics.size(), "FontBBox -30 -90 620 810\nAscender 790\nDescender -85\n");
    {
        std::ofstream file(root / "app0" / "fixture.afm", std::ios::binary);
        file.write(afm.data(), static_cast<std::streamsize>(afm.size()));
        Require(static_cast<bool>(file));
    }
    const auto previous = std::filesystem::current_path();
    std::filesystem::current_path(root);
    const std::string nativePath = (root / "app0" / "fixture.afm").string();
    {
        FacePair pair(Type1Fixture::Font());
        const std::uint32_t glyph = FT_Get_Char_Index(pair.oracle, 'A');
        Require(glyph != 0 && glyph == FT_Get_Char_Index(pair.guest.host, 'A'));
        pair.KerningMatches(glyph, glyph, 0);
        pair.FaceMetricsMatch();
        Require(FT_Attach_File_nid_postfix(&pair.guest.rec, "/app0/fixture.afm") == FT_Attach_File(pair.oracle, nativePath.c_str()));
        pair.KerningMatches(glyph, glyph, -50);
        Require(FT_HAS_KERNING(pair.oracle) && pair.oracle->bbox.yMin == -90);
        Require(pair.oracle->ascender == 790 && pair.oracle->descender == -85);
        pair.FaceMetricsMatch();
        Require(FT_Attach_File_nid_postfix(&pair.guest.rec, "/app0/fixture.afm") == FT_Attach_File(pair.oracle, nativePath.c_str()));
        pair.KerningMatches(glyph, glyph, -50);
        Require(FT_Attach_File_nid_postfix(&pair.guest.rec, "/app0/missing.afm") == FT_Err_Cannot_Open_Resource);
        Require(FT_Attach_File(pair.oracle, (root / "app0" / "missing.afm").string().c_str()) == FT_Err_Cannot_Open_Resource);
        Require(FT_Attach_File_nid_postfix(&pair.guest.rec, nullptr) == FT_Attach_File(pair.oracle, nullptr));
        pair.FaceMetricsMatch();
    }
    {
        FacePair pair(FontFixture::BuildFont(3, {}));
        Require(FT_Attach_File_nid_postfix(&pair.guest.rec, "/app0/fixture.afm") == FT_Attach_File(pair.oracle, nativePath.c_str()));
    }
    Require(FT_Attach_File_nid_postfix(nullptr, "/app0/fixture.afm") == FT_Attach_File(nullptr, nativePath.c_str()));
    GuestFaceRec empty{};
    Require(FT_Attach_File_nid_postfix(&empty, "/app0/fixture.afm") == FT_Attach_File(nullptr, nativePath.c_str()));
    CheckGuardedFaceWrites(nativePath);
    std::filesystem::current_path(previous);
    std::filesystem::remove_all(root);
}
