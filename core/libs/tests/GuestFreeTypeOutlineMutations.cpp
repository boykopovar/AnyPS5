#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceFreeType/include/Api.hpp"
#include "FreeTypeFontFixture.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include FT_OUTLINE_H

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

using namespace FreeType;

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "FreeType outline mutation check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

static std::uintptr_t g_expectedHostWriteAddress = 0;
static std::size_t g_expectedHostWriteSize = 0;
static std::size_t g_expectedHostWriteHits = 0;

static void ClobberErrnoHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_expectedHostWriteAddress && bytes == g_expectedHostWriteSize)
        ++g_expectedHostWriteHits;
    errno = EIO;
}

struct ScopedHostWriteHook {
    ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ClobberErrnoHostWriteHook);
    }
    ~ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    }
};

template <typename T>
class MappedObject {
public:
    MappedObject() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        const std::size_t page = info.dwPageSize;
        size_ = ((sizeof(T) + page - 1) / page) * page;
        base_ = VirtualAlloc(nullptr, size_, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Require(base_ != nullptr);
#else
        const std::size_t page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        size_ = ((sizeof(T) + page - 1) / page) * page;
        base_ = mmap(nullptr, size_, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(base_ != MAP_FAILED);
#endif
        new (base_) T{};
    }
    ~MappedObject() {
        if (!base_)
            return;
        get()->~T();
#ifdef _WIN32
        VirtualFree(base_, 0, MEM_RELEASE);
#else
        munmap(base_, size_);
#endif
    }
    MappedObject(const MappedObject&) = delete;
    MappedObject& operator=(const MappedObject&) = delete;
    T* get() const { return static_cast<T*>(base_); }
    T& ref() const { return *get(); }

private:
    void* base_ = nullptr;
    std::size_t size_ = 0;
};

static bool Equal(const GuestVector& left, const GuestVector& right) {
    return left.x == right.x && left.y == right.y;
}

static void ReverseOracle(std::size_t count, std::vector<std::uint16_t> contours, std::int32_t flags) {
    std::vector<GuestVector> storage(count + 2);
    storage.front() = {991, 992};
    storage.back() = {-993, -994};
    std::vector<unsigned char> tags(count + 2, 0xA5);
    for (std::size_t index = 0; index < count; ++index) {
        storage[index + 1] = {(std::int64_t{1} << 40) + static_cast<std::int64_t>(index) * 3,
                              -(std::int64_t{1} << 41) + static_cast<std::int64_t>(index) * 7};
        tags[index + 1] = static_cast<unsigned char>(index * 73);
    }
    const auto original = storage;
    const auto originalTags = tags;
    const auto originalContours = contours;
    MappedObject<GuestOutline> guestObj;
    auto& guest = guestObj.ref();
    guest = {static_cast<std::uint16_t>(contours.size()), static_cast<std::uint16_t>(count), storage.data() + 1,
             tags.data() + 1, contours.data(), flags};
    FT_Outline_Reverse_nid_postfix(&guest);

    Require(guest.flags == (flags ^ FT_OUTLINE_REVERSE_FILL));
    Require(guest.n_points == count && guest.n_contours == contours.size() && contours == originalContours);
    std::vector<std::size_t> begins(contours.size());
    for (std::size_t contour = 0, first = 0; contour < contours.size(); first = contours[contour++] + std::size_t{1}) {
        bool onCurveOnly = true;
        for (std::size_t other = first; other <= contours[contour]; ++other) onCurveOnly = onCurveOnly && (originalTags[other + 1] & 3) == 1;
        begins[contour] = first < contours[contour] && !onCurveOnly && (originalTags[first + 1] & 3) != 2 ? first + 1 : first;
    }
    for (std::size_t index = 0; index < count; ++index) {
        const auto contour = std::lower_bound(contours.begin(), contours.end(), index);
        const std::size_t begin = begins[static_cast<std::size_t>(contour - contours.begin())];
        const std::size_t source = index < begin ? index : begin + *contour - index;
        Require(source < count && Equal(storage[index + 1], original[source + 1]));
        Require(tags[index + 1] == originalTags[source + 1]);
    }
    Require(Equal(storage.front(), original.front()) && Equal(storage.back(), original.back()));
    Require(tags.front() == 0xA5 && tags.back() == 0xA5);
}

static void TranslateOracle(std::size_t count, FT_Pos xOffset, FT_Pos yOffset) {
    std::vector<GuestVector> storage(count + 2, {991, -992});
    std::vector<FT_Vector> nativePoints;
    for (std::size_t index = 0; index < count; ++index) {
        const auto value = static_cast<FT_Pos>(index % 101);
        storage[index + 1] = {value - 50, 25 - value};
        nativePoints.push_back({value - 50, 25 - value});
    }
    GuestOutline guest{65535, static_cast<std::uint16_t>(count), storage.data() + 1, nullptr, nullptr, 0x71};
    FT_Outline native{guest.n_contours, guest.n_points, nativePoints.data(), nullptr, nullptr, guest.flags};
    FT_Outline_Translate(&native, xOffset, yOffset);
    FT_Outline_Translate_nid_postfix(&guest, xOffset, yOffset);

    for (std::size_t index = 0; index < count; ++index) {
        Require(storage[index + 1].x == nativePoints[index].x && storage[index + 1].y == nativePoints[index].y);
    }
    Require(Equal(storage.front(), {991, -992}) && Equal(storage.back(), {991, -992}));
    Require(guest.n_contours == 65535 && guest.n_points == count && guest.flags == 0x71);
    Require(guest.tags == nullptr && guest.contours == nullptr);
}

static void WideTranslation() {
    const auto low = std::numeric_limits<std::int64_t>::min();
    const auto high = std::numeric_limits<std::int64_t>::max();
    const auto wide = std::int64_t{1} << 40;
    std::array<GuestVector, 6> points = {{{high, low}, {low, high}, {-1, 0}, {1, -1}, {wide, -wide}, {high - 5, low + 5}}};
    const auto original = points;
    const std::array<GuestVector, 6> expected = {{{low, high}, {low + 1, high - 1}, {0, -1}, {2, -2}, {wide + 1, -wide - 1}, {high - 4, low + 4}}};
    GuestOutline guest{0, static_cast<std::uint16_t>(points.size()), points.data(), nullptr, nullptr, 0};
    FT_Outline_Translate_nid_postfix(&guest, 1, -1);

    for (std::size_t index = 0; index < points.size(); ++index) Require(Equal(points[index], expected[index]));
    FT_Outline_Translate_nid_postfix(&guest, -1, 1);

    for (std::size_t index = 0; index < points.size(); ++index) Require(Equal(points[index], original[index]));
    GuestVector point{7, -9};
    guest.n_points = 1;
    guest.points = &point;
    FT_Outline_Translate_nid_postfix(&guest, wide, -wide);

    Require(Equal(point, {wide + 7, -wide - 9}));
    point = {low, 1};
    FT_Outline_Translate_nid_postfix(&guest, low, high);

    Require(Equal(point, {0, low}));
}

static void ConsoleMeasuredReverse() {
    for (const std::int32_t flags : {0, 4}) {
        std::array<GuestVector, 6> points = {{{0, 0}, {100, 0}, {100, 100}, {0, 100}, {200, 200}, {300, 200}}};
        std::array<unsigned char, 6> tags{1, 1, 1, 1, 1, 1};
        std::array<std::uint16_t, 2> ends{3, 5};
        GuestOutline guest{2, 6, points.data(), tags.data(), ends.data(), flags};
        FT_Outline_Reverse_nid_postfix(&guest);

        const std::array<GuestVector, 6> expected = {{{0, 100}, {100, 100}, {100, 0}, {0, 0}, {300, 200}, {200, 200}}};
        for (std::size_t index = 0; index < points.size(); ++index) Require(Equal(points[index], expected[index]));
        Require(guest.flags == (flags ^ FT_OUTLINE_REVERSE_FILL) && ends == (std::array<std::uint16_t, 2>{3, 5}));
    }
}


struct ZoneCounts {
    int move = 0;
    int line = 0;
    int conic = 0;
    int cubic = 0;
};

static int APS5_VABI CountMove(const GuestVector*, void* user) {
    ++static_cast<ZoneCounts*>(user)->move;
    return 0;
}

static int APS5_VABI CountLine(const GuestVector*, void* user) {
    ++static_cast<ZoneCounts*>(user)->line;
    return 0;
}

static int APS5_VABI CountConic(const GuestVector*, const GuestVector*, void* user) {
    ++static_cast<ZoneCounts*>(user)->conic;
    return 0;
}

static int APS5_VABI CountCubic(const GuestVector*, const GuestVector*, const GuestVector*, void* user) {
    ++static_cast<ZoneCounts*>(user)->cubic;
    return 0;
}

static int DecomposeCounts(GuestOutline& guest, ZoneCounts& counts) {
    const GuestOutlineFuncs functions{CountMove, CountLine, CountConic, CountCubic, 0, 0};
    counts = {};
    return FT_Outline_Decompose_nid_postfix(&guest, &functions, &counts);
}

static void OffCurveReverse(std::vector<unsigned char> tags, std::vector<std::uint16_t> ends, bool cubicStart = false) {
    std::vector<GuestVector> points;
    for (std::size_t index = 0; index < tags.size(); ++index) points.push_back({static_cast<std::int64_t>(index) * 10, static_cast<std::int64_t>(index * index)});
    std::vector<FT_Vector> nativePoints;
    for (const auto point : points) nativePoints.push_back({static_cast<FT_Pos>(point.x), static_cast<FT_Pos>(point.y)});
    std::vector<unsigned char> nativeTags = tags;
    std::vector<unsigned short> nativeEnds(ends.begin(), ends.end());
    GuestOutline guest{static_cast<std::uint16_t>(ends.size()), static_cast<std::uint16_t>(points.size()), points.data(), tags.data(), ends.data(), 0};
    FT_Outline native{guest.n_contours, guest.n_points, nativePoints.data(), nativeTags.data(), nativeEnds.data(), 0};
    ZoneCounts before;
    ZoneCounts after;
    const int decomposedBefore = DecomposeCounts(guest, before);
    FT_Outline_Reverse(&native);
    FT_Outline_Reverse_nid_postfix(&guest);
    for (std::size_t index = 0; index < points.size(); ++index) {
        Require(points[index].x == nativePoints[index].x && points[index].y == nativePoints[index].y);
        Require(tags[index] == nativeTags[index]);
    }
    const int decomposedAfter = DecomposeCounts(guest, after);
    if (cubicStart) {
        Require(decomposedBefore == FT_Err_Invalid_Outline && decomposedAfter == 0);
        return;
    }
    Require(decomposedAfter == decomposedBefore);
    Require(after.move == before.move && after.line == before.line && after.conic == before.conic && after.cubic == before.cubic);
}

static void OffCurveReverseCases() {
    OffCurveReverse({1, 2, 2, 1, 2, 2}, {5});
    OffCurveReverse({2, 2, 1, 2, 2, 1}, {5}, true);
    OffCurveReverse({1, 0, 1, 0}, {3});
    OffCurveReverse({1, 1, 2, 2, 1, 0, 1, 1, 1}, {4, 8});
}


static std::size_t OutlinePageBytes() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    return static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#endif
}

static void* AllocateOutlinePage(std::size_t bytes) {
#ifdef _WIN32
    return VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
    void* page = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return page == MAP_FAILED ? nullptr : page;
#endif
}

static void ReadOnlyOutlinePage(void* page, std::size_t bytes) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(page, bytes, PAGE_READONLY, &previous) != 0);
#else
    Require(mprotect(page, bytes, PROT_READ) == 0);
#endif
}

static void ReleaseOutlinePage(void* page, std::size_t bytes) {
#ifdef _WIN32
    (void)bytes;
    Require(VirtualFree(page, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(page, bytes) == 0);
#endif
}

static bool ReverseReadOnly(std::array<unsigned char, 2> tags, std::int32_t flags) {
    const std::size_t bytes = OutlinePageBytes();
    void* pointPage = AllocateOutlinePage(bytes);
    void* tagPage = AllocateOutlinePage(bytes);
    Require(pointPage != nullptr && tagPage != nullptr);
    auto* points = static_cast<GuestVector*>(pointPage);
    auto* tagBytes = static_cast<unsigned char*>(tagPage);
    points[0] = {1, 2};
    points[1] = {3, 4};
    tagBytes[0] = tags[0];
    tagBytes[1] = tags[1];
    ReadOnlyOutlinePage(pointPage, bytes);
    ReadOnlyOutlinePage(tagPage, bytes);
    std::array<std::uint16_t, 1> ends{1};
    GuestOutline guest{1, 2, points, tagBytes, ends.data(), flags};
    bool threw = false;
    try {
        FT_Outline_Reverse_nid_postfix(&guest);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Require(Equal(points[0], {1, 2}) && Equal(points[1], {3, 4}) && tagBytes[0] == tags[0] && tagBytes[1] == tags[1]);
    Require(threw ? guest.flags == flags : guest.flags == (flags ^ FT_OUTLINE_REVERSE_FILL));
    ReleaseOutlinePage(pointPage, bytes);
    ReleaseOutlinePage(tagPage, bytes);
    return threw;
}

static void ReverseUnchangedTail() {
    Require(!ReverseReadOnly({1, 0}, 0));
    Require(!ReverseReadOnly({1, 2}, FT_OUTLINE_REVERSE_FILL));
    Require(ReverseReadOnly({1, 1}, 0));
}

static void ConsoleMeasuredCheck() {
    std::array<GuestVector, 6> points{};
    std::array<unsigned char, 6> tags{1, 1, 1, 1, 1, 1};
    std::array<unsigned char, 6> badTags{1, 1, 7, 1, 1, 1};
    std::array<std::uint16_t, 2> ends{3, 5};
    std::array<std::uint16_t, 2> endsBeyond{3, 9};
    std::array<std::uint16_t, 2> endsDescending{5, 3};
    GuestOutline valid{2, 6, points.data(), tags.data(), ends.data(), 0};
    GuestOutline beyond{2, 6, points.data(), tags.data(), endsBeyond.data(), 0};
    GuestOutline empty{0, 0, points.data(), tags.data(), ends.data(), 0};
    GuestOutline descending{2, 6, points.data(), tags.data(), endsDescending.data(), 0};
    GuestOutline badTag{2, 6, points.data(), badTags.data(), ends.data(), 0};

    Require(FT_Outline_Check_nid_postfix(&valid) == 0);
    Require(FT_Outline_Check_nid_postfix(&beyond) == FT_Err_Invalid_Argument);
    Require(FT_Outline_Check_nid_postfix(&empty) == 0);
    Require(FT_Outline_Check_nid_postfix(&descending) == FT_Err_Invalid_Argument);
    Require(FT_Outline_Check_nid_postfix(&badTag) == 0);
}

static void RenderModifiedOutline() {
    const auto bytes = SquareGlyphFont('A', 700);
    GuestLibrary library{};
    FT_Library nativeLibrary = nullptr;
    Require(FT_Init_FreeType(&library.host) == 0 && FT_Init_FreeType(&nativeLibrary) == 0);
    {
        auto guestPtr = std::make_unique<GuestFace>();
        auto& guest = *guestPtr;
        guest.library = &library;
        FT_Face native = nullptr;
        Require(FT_New_Memory_Face(library.host, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &guest.host) == 0);
        Require(FT_New_Memory_Face(nativeLibrary, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &native) == 0);
        Require(FT_Set_Pixel_Sizes(guest.host, 18, 18) == 0 && FT_Set_Pixel_Sizes(native, 18, 18) == 0);
        Require(FT_Load_Glyph(guest.host, 1, FT_LOAD_DEFAULT) == 0 && FT_Load_Glyph(native, 1, FT_LOAD_DEFAULT) == 0);
        SyncFace(guest);
        FT_Outline_Reverse_nid_postfix(&guest.slot.outline);
        FT_Outline_Translate_nid_postfix(&guest.slot.outline, 77, -129);

        FT_Outline_Reverse(&native->glyph->outline);
        FT_Outline_Translate(&native->glyph->outline, 77, -129);
        Require(FT_Render_Glyph_nid_postfix(&guest.slot, FT_RENDER_MODE_NORMAL) == FT_Render_Glyph(native->glyph, FT_RENDER_MODE_NORMAL));
        const auto& actual = guest.slot.bitmap;
        const auto& expected = native->glyph->bitmap;
        Require(actual.width > 0 && actual.rows > 0 && actual.width == expected.width && actual.rows == expected.rows);
        Require(actual.pitch == expected.pitch && actual.pixel_mode == expected.pixel_mode && actual.num_grays == expected.num_grays);
        Require(guest.slot.bitmap_left == native->glyph->bitmap_left && guest.slot.bitmap_top == native->glyph->bitmap_top);
        const auto pitch = static_cast<std::size_t>(expected.pitch < 0 ? -expected.pitch : expected.pitch);
        Require(std::memcmp(actual.buffer, expected.buffer, pitch * expected.rows) == 0);
        Require(FT_Done_Face(guest.host) == 0 && FT_Done_Face(native) == 0);
    }
    Require(FT_Done_FreeType(library.host) == 0 && FT_Done_FreeType(nativeLibrary) == 0);
}

static void CheckGuestPointers() {
    auto rejectsRuntime = [](auto&& call) {
        errno = 71;
        bool threw = false;
        try {
            call();
        } catch (const std::runtime_error&) {
            threw = true;
        }
        Require(threw && errno == 71);
    };

    auto* badOutline = reinterpret_cast<GuestOutline*>(std::uintptr_t{0x10});
    auto* badPoints = reinterpret_cast<GuestVector*>(std::uintptr_t{0x10});
    auto* badTags = reinterpret_cast<unsigned char*>(std::uintptr_t{0x10});
    auto* badContours = reinterpret_cast<std::uint16_t*>(std::uintptr_t{0x10});
    auto* badBox = reinterpret_cast<GuestBBox*>(std::uintptr_t{0x10});
    static const GuestBBox readOnlyBox{1, 2, 3, 4};
    static const std::array<GuestVector, 3> readOnlyPoints{{{5, 6}, {7, 8}, {9, 10}}};
    static const std::array<unsigned char, 3> readOnlyTags{4, 5, 6};
    GuestBBox box{11, 12, 13, 14};

    rejectsRuntime([&] { FT_Outline_Check_nid_postfix(badOutline); });
    rejectsRuntime([&] { FT_Outline_Get_CBox_nid_postfix(badOutline, &box); });
    rejectsRuntime([&] { FT_Outline_Translate_nid_postfix(badOutline, 1, 2); });
    rejectsRuntime([&] { FT_Outline_Reverse_nid_postfix(badOutline); });
    FT_Outline_Get_CBox_nid_postfix(badOutline, nullptr);
    Require(box.xMin == 11 && box.yMin == 12 && box.xMax == 13 && box.yMax == 14);

    GuestOutline empty{1, 0, badPoints, badTags, badContours, 0};
    Require(FT_Outline_Check_nid_postfix(&empty) == FT_Err_Invalid_Outline);
    GuestOutline unreadable{1, 3, badPoints, badTags, badContours, 0x40};
    rejectsRuntime([&] { FT_Outline_Check_nid_postfix(&unreadable); });
    rejectsRuntime([&] { FT_Outline_Get_CBox_nid_postfix(&unreadable, &box); });
    rejectsRuntime([&] { FT_Outline_Translate_nid_postfix(&unreadable, 1, 2); });
    rejectsRuntime([&] { FT_Outline_Reverse_nid_postfix(&unreadable); });
    Require(box.xMin == 11 && box.yMin == 12 && box.xMax == 13 && box.yMax == 14);

    std::array<std::uint16_t, 1> contours{2};
    std::array<unsigned char, 3> tags{1, 2, 3};
    std::array<GuestVector, 3> points{{{-1, 4}, {6, -3}, {2, 9}}};
    GuestOutline badArrays{1, 3, badPoints, tags.data(), contours.data(), 0x40};
    rejectsRuntime([&] { FT_Outline_Reverse_nid_postfix(&badArrays); });
    badArrays.points = points.data();
    badArrays.tags = badTags;
    rejectsRuntime([&] { FT_Outline_Reverse_nid_postfix(&badArrays); });
    Require(badArrays.flags == 0x40 && tags == (std::array<unsigned char, 3>{1, 2, 3}));
    Require(Equal(points[0], {-1, 4}) && Equal(points[1], {6, -3}) && Equal(points[2], {2, 9}));

    GuestOutline valid{1, 3, points.data(), tags.data(), contours.data(), 0x40};
    rejectsRuntime([&] { FT_Outline_Get_CBox_nid_postfix(&valid, badBox); });
    rejectsRuntime([&] { FT_Outline_Get_CBox_nid_postfix(&valid, const_cast<GuestBBox*>(&readOnlyBox)); });
    Require(readOnlyBox.xMin == 1 && readOnlyBox.yMin == 2 && readOnlyBox.xMax == 3 && readOnlyBox.yMax == 4);
    FT_Outline_Get_CBox_nid_postfix(&valid, &box);
    Require(box.xMin == -1 && box.yMin == -3 && box.xMax == 6 && box.yMax == 9);

    MappedObject<GuestOutline> readOnlyObj;
    auto& readOnly = readOnlyObj.ref();
    readOnly = {1, 3, const_cast<GuestVector*>(readOnlyPoints.data()), tags.data(), contours.data(), 0x40};
    rejectsRuntime([&] { FT_Outline_Translate_nid_postfix(&readOnly, 1, 2); });
    {
        const ScopedHostWriteHook hook;
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(readOnlyPoints.data());
        g_expectedHostWriteSize = readOnlyPoints.size() * sizeof(GuestVector);
        g_expectedHostWriteHits = 0;
        rejectsRuntime([&] { FT_Outline_Reverse_nid_postfix(&readOnly); });
        Require(g_expectedHostWriteHits == 1);
    }
    Require(Equal(readOnlyPoints[0], {5, 6}) && Equal(readOnlyPoints[1], {7, 8}) && Equal(readOnlyPoints[2], {9, 10}));

    MappedObject<std::array<GuestVector, 3>> mappedPointsObj;
    mappedPointsObj.ref() = points;
    MappedObject<GuestOutline> readOnlyTagOutlineObj;
    auto& readOnlyTagOutline = readOnlyTagOutlineObj.ref();
    readOnlyTagOutline = {1, 3, mappedPointsObj.ref().data(), const_cast<unsigned char*>(readOnlyTags.data()), contours.data(), 0x40};
    {
        const ScopedHostWriteHook hook;
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(readOnlyTags.data());
        g_expectedHostWriteSize = readOnlyTags.size();
        g_expectedHostWriteHits = 0;
        rejectsRuntime([&] { FT_Outline_Reverse_nid_postfix(&readOnlyTagOutline); });
        Require(g_expectedHostWriteHits == 1);
    }
    Require(readOnlyTagOutline.flags == 0x40 && readOnlyTags == (std::array<unsigned char, 3>{4, 5, 6}));
    Require(Equal(mappedPointsObj.ref()[0], {-1, 4}) && Equal(mappedPointsObj.ref()[1], {6, -3}) && Equal(mappedPointsObj.ref()[2], {2, 9}));

    const std::vector<std::pair<std::uint16_t, std::vector<std::uint16_t>>> malformedContours = {
        {3, {3}}, {3, {5}}, {3, {65535}}, {3, {2, 1}}, {3, {1, 1}}, {3, {0, 2, 1}}, {3, {0, 5, 2}}, {0, {0}}};
    for (const auto& [pointCount, endpoints] : malformedContours) {
        std::array<GuestVector, 6> spanPoints{{{1, 2}, {3, 4}, {5, 6}, {7, 8}, {9, 10}, {11, 12}}};
        std::array<unsigned char, 6> spanTags{1, 2, 3, 4, 5, 6};
        const auto originalPoints = spanPoints;
        const auto originalTags = spanTags;
        std::vector<std::uint16_t> contourEnds = endpoints;
        GuestOutline malformed{static_cast<std::uint16_t>(contourEnds.size()), pointCount, spanPoints.data(), spanTags.data(), contourEnds.data(), 0x40};
        rejectsRuntime([&] { FT_Outline_Reverse_nid_postfix(&malformed); });
        Require(malformed.flags == 0x40 && spanTags == originalTags && contourEnds == endpoints);
        for (std::size_t index = 0; index < spanPoints.size(); ++index) Require(Equal(spanPoints[index], originalPoints[index]));
    }
}

int main() {
    FT_Outline_Reverse_nid_postfix(nullptr);
    FT_Outline_Translate_nid_postfix(nullptr, std::numeric_limits<std::int64_t>::min(), std::numeric_limits<std::int64_t>::max());

    OffCurveReverseCases();
    ReverseUnchangedTail();
    ReverseOracle(0, {}, FT_OUTLINE_REVERSE_FILL);
    for (std::size_t count = 1; count <= 8; ++count) {
        for (unsigned mask = 0; mask < (1u << (count - 1)); ++mask) {
            std::vector<std::uint16_t> contours;
            for (std::size_t index = 0; index < count; ++index) {
                if (index + 1 == count || (mask & (1u << index))) contours.push_back(static_cast<std::uint16_t>(index));
            }
            ReverseOracle(count, contours, static_cast<std::int32_t>(mask) | 0x31);
        }
    }
    ReverseOracle(65535, {65534}, 0);
    std::vector<std::uint16_t> maximumContours(65535);
    for (std::size_t index = 0; index < maximumContours.size(); ++index) maximumContours[index] = static_cast<std::uint16_t>(index);
    ReverseOracle(65535, maximumContours, FT_OUTLINE_REVERSE_FILL);
    for (std::size_t count = 0; count <= 6; ++count) {
        for (const FT_Pos xOffset : {-65, 0, 64, 127}) {
            for (const FT_Pos yOffset : {-99, 0, 101}) TranslateOracle(count, xOffset, yOffset);
        }
    }
    TranslateOracle(65535, 99, -17);
    WideTranslation();
    ConsoleMeasuredReverse();
    ConsoleMeasuredCheck();
    RenderModifiedOutline();
    CheckGuestPointers();
}
