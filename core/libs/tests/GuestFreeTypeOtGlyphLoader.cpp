#include "prx/libSceFreeTypeOt/include/GlyphLoader.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif
#include <stdexcept>
#include <string_view>

namespace {

using FreeType::GuestGlyphLoaderRec;
using FreeType::GuestMemoryRec;
using FreeType::GuestSubGlyphRec;
using FreeType::GuestVector;

struct Recorder {
    GuestMemoryRec memory{};
    int allocs = 0;
    int frees = 0;
    int reallocs = 0;
    int calls = 0;
    int failCall = 0;
    int live = 0;
    std::int64_t lastSize = 0;
    std::int64_t lastCurrent = 0;
    std::int64_t lastNew = 0;
    bool fail = false;
    int freeErrno = 0;
    void* protectOnAlloc = nullptr;
    std::size_t protectSize = 0;
    void* lastBlock = nullptr;
};

Recorder* Owner(GuestMemoryRec* memory) {
    return static_cast<Recorder*>(memory->user);
}

void* APS5_VABI RecordAlloc(GuestMemoryRec* memory, std::int64_t size) {
    auto* recorder = Owner(memory);
    ++recorder->allocs;
    recorder->lastSize = size;
    if (recorder->fail || ++recorder->calls == recorder->failCall) return nullptr;
    ++recorder->live;
    void* block = std::malloc(static_cast<std::size_t>(size));
    std::memset(block, 0xAA, static_cast<std::size_t>(size));
    recorder->lastBlock = block;
    if (recorder->protectOnAlloc != nullptr) {
#ifdef _WIN32
        DWORD oldProtect = 0;
        VirtualProtect(recorder->protectOnAlloc, recorder->protectSize, PAGE_NOACCESS, &oldProtect);
#else
        mprotect(recorder->protectOnAlloc, recorder->protectSize, PROT_NONE);
#endif
    }
    return block;
}

void APS5_VABI RecordFree(GuestMemoryRec* memory, void* block) {
    auto* recorder = Owner(memory);
    ++recorder->frees;
    --recorder->live;
    std::free(block);
    if (recorder->freeErrno != 0) errno = recorder->freeErrno;
}

void* APS5_VABI RecordRealloc(GuestMemoryRec* memory, std::int64_t current, std::int64_t size, void* block) {
    auto* recorder = Owner(memory);
    ++recorder->reallocs;
    recorder->lastCurrent = current;
    recorder->lastNew = size;
    if (recorder->fail || ++recorder->calls == recorder->failCall) return nullptr;
    auto* resized = static_cast<unsigned char*>(std::realloc(block, static_cast<std::size_t>(size)));
    if (size > current) std::memset(resized + current, 0xAA, static_cast<std::size_t>(size - current));
    return resized;
}

void Reset(Recorder& recorder) {
    recorder = Recorder{};
    recorder.memory = {&recorder, RecordAlloc, RecordFree, RecordRealloc};
}

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "FreeType Ot glyph loader: %s\n", message);
    std::exit(1);
}

bool Zero(const void* block, std::size_t size) {
    const auto* bytes = static_cast<const unsigned char*>(block);
    for (std::size_t i = 0; i < size; ++i) {
        if (bytes[i] != 0) return false;
    }
    return true;
}

GuestSubGlyphRec* Subs(void* block) {
    return static_cast<GuestSubGlyphRec*>(block);
}

GuestGlyphLoaderRec* Create(Recorder& recorder) {
    GuestGlyphLoaderRec* loader = nullptr;
    Require(FT_GlyphLoader_New_nid_postfix(&recorder.memory, &loader) == 0 && loader, "New succeeds");
    return loader;
}

void Creation() {
    Recorder recorder;
    Reset(recorder);
    GuestGlyphLoaderRec* loader = Create(recorder);
    Require(recorder.allocs == 1 && recorder.lastSize == 176, "New allocates a 176-byte FT_GlyphLoaderRec");
    Require(loader->memory == &recorder.memory, "New stores the memory object");
    Require(Zero(reinterpret_cast<unsigned char*>(loader) + 8, sizeof(GuestGlyphLoaderRec) - 8), "New zeroes the rest of the record");
    FT_GlyphLoader_Done_nid_postfix(loader);
    Require(recorder.frees == 1, "Done of an empty loader frees only the record");

    recorder.fail = true;
    auto* sentinel = reinterpret_cast<GuestGlyphLoaderRec*>(&recorder);
    GuestGlyphLoaderRec* untouched = sentinel;
    Require(FT_GlyphLoader_New_nid_postfix(&recorder.memory, &untouched) == 0x40 && untouched == sentinel, "New reports Out_Of_Memory and leaves the output alone");

    FT_GlyphLoader_Done_nid_postfix(nullptr);
    FT_GlyphLoader_Add_nid_postfix(nullptr);
}

void PointsAndContours() {
    Recorder recorder;
    Reset(recorder);
    GuestGlyphLoaderRec* loader = Create(recorder);

    Require(FT_GlyphLoader_CheckPoints_nid_postfix(loader, 5, 2) == 0, "CheckPoints grows empty tables");
    Require(loader->max_points == 8 && loader->max_contours == 4, "CheckPoints pads points to 8 and contours to 4");
    Require(loader->base.outline.points && loader->base.outline.tags && loader->base.outline.contours, "CheckPoints allocates points, tags and contours");
    Require(Zero(loader->base.outline.points, 8 * sizeof(GuestVector)) && Zero(loader->base.outline.tags, 8) && Zero(loader->base.outline.contours, 8), "CheckPoints zeroes new entries");
    Require(loader->current.outline.points == loader->base.outline.points && loader->current.outline.contours == loader->base.outline.contours, "current tables start at the base end");
    Require(loader->base.outline.n_points == 0 && loader->current.outline.n_points == 0, "CheckPoints does not change counts");

    const int reallocs = recorder.reallocs;
    const int allocs = recorder.allocs;
    Require(FT_GlyphLoader_CheckPoints_nid_postfix(loader, 8, 4) == 0 && recorder.reallocs == reallocs && recorder.allocs == allocs, "CheckPoints within capacity does not allocate");

    loader->current.outline.n_points = 5;
    loader->current.outline.n_contours = 2;
    loader->current.outline.points[4] = {40, 41};
    loader->current.outline.tags[4] = 1;
    loader->current.outline.contours[0] = 1;
    loader->current.outline.contours[1] = 4;
    FT_GlyphLoader_Add_nid_postfix(loader);
    Require(loader->base.outline.n_points == 5 && loader->base.outline.n_contours == 2, "Add moves current counts into the base");
    Require(loader->base.outline.contours[0] == 1 && loader->base.outline.contours[1] == 4, "Add keeps the first glyph's contour ends");
    Require(loader->current.outline.n_points == 0 && loader->current.outline.n_contours == 0, "Add prepares an empty current glyph");
    Require(loader->current.outline.points == loader->base.outline.points + 5 && loader->current.outline.tags == loader->base.outline.tags + 5, "Add moves the current points past the base");
    Require(loader->current.outline.contours == loader->base.outline.contours + 2, "Add moves the current contours past the base");

    Require(FT_GlyphLoader_CheckPoints_nid_postfix(loader, 3, 1) == 0 && loader->max_points == 8 && loader->max_contours == 4, "CheckPoints counts the base glyph");
    loader->current.outline.n_points = 3;
    loader->current.outline.n_contours = 1;
    loader->current.outline.contours[0] = 2;
    FT_GlyphLoader_Add_nid_postfix(loader);
    Require(loader->base.outline.n_points == 8 && loader->base.outline.n_contours == 3 && loader->base.outline.contours[2] == 7, "Add offsets new contour ends by the base point count");

    Require(FT_GlyphLoader_CheckPoints_nid_postfix(loader, 1, 0) == 0 && loader->max_points == 16 && loader->max_contours == 4, "CheckPoints grows points by padding the total to 8");
    Require(recorder.lastSize == 16 && recorder.live == 4, "CheckPoints replaces points and tags with 16-entry tables and frees the old ones");
    Require(loader->base.outline.points[4].x == 40 && loader->base.outline.points[4].y == 41 && loader->base.outline.tags[4] == 1, "CheckPoints keeps existing points and tags");
    Require(loader->current.outline.points == loader->base.outline.points + 8, "CheckPoints readjusts the current points after growing");

    const std::uint32_t maxPoints = loader->max_points;
    Require(FT_GlyphLoader_CheckPoints_nid_postfix(loader, 0x7FF8, 0) == 0x0A && loader->max_points == maxPoints, "CheckPoints over 0x7FFF points returns Array_Too_Large");
    Require(FT_GlyphLoader_CheckPoints_nid_postfix(loader, 0, 0x7FFD) == 0x0A && loader->max_contours == 4, "CheckPoints over 0x7FFF contours returns Array_Too_Large");
    const int pointReallocs = recorder.reallocs;
    const int pointAllocs = recorder.allocs;
    Require(FT_GlyphLoader_CheckPoints_nid_postfix(loader, 0xFFFFFFF8, 0) == 0x0A && loader->max_points == maxPoints, "CheckPoints rejects a point count that wraps the total to zero");
    Require(FT_GlyphLoader_CheckPoints_nid_postfix(loader, 0xFFFFFFFF, 0) == 0x0A && loader->max_points == maxPoints, "CheckPoints rejects the largest point count");
    Require(FT_GlyphLoader_CheckPoints_nid_postfix(loader, 0, 0xFFFFFFFD) == 0x0A && loader->max_contours == 4, "CheckPoints rejects a contour count that wraps the total to zero");
    Require(FT_GlyphLoader_CheckPoints_nid_postfix(loader, 9, 0x7FFD) == 0x0A && loader->max_points == maxPoints && loader->max_contours == 4, "CheckPoints grows nothing when the contours are too large");
    const std::uint16_t basePoints = loader->base.outline.n_points;
    const std::uint16_t baseContours = loader->base.outline.n_contours;
    loader->base.outline.n_points = 0x7FFF;
    loader->current.outline.n_points = 0x7FFF;
    Require(FT_GlyphLoader_CheckPoints_nid_postfix(loader, 0xFFFFFFFF, 0) == 0x0A && loader->max_points == maxPoints, "CheckPoints rejects two 0x7FFF point counts plus the largest request");
    loader->base.outline.n_points = basePoints;
    loader->current.outline.n_points = 0;
    loader->base.outline.n_contours = 0x7FFF;
    loader->current.outline.n_contours = 0x7FFF;
    Require(FT_GlyphLoader_CheckPoints_nid_postfix(loader, 0, 0xFFFFFFFF) == 0x0A && loader->max_contours == 4, "CheckPoints rejects two 0x7FFF contour counts plus the largest request");
    loader->base.outline.n_contours = baseContours;
    loader->current.outline.n_contours = 0;
    Require(recorder.reallocs == pointReallocs && recorder.allocs == pointAllocs, "rejected point and contour counts do not allocate");

    recorder.fail = true;
    Require(FT_GlyphLoader_CheckPoints_nid_postfix(loader, 9, 0) == 0x40 && loader->max_points == maxPoints && loader->base.outline.points, "a failed resize reports Out_Of_Memory and keeps the tables");
    recorder.fail = false;

    FT_GlyphLoader_Rewind_nid_postfix(loader);
    Require(loader->base.outline.n_points == 0 && loader->base.outline.n_contours == 0 && loader->base.num_subglyphs == 0, "Rewind clears the base counts");
    Require(std::memcmp(&loader->current, &loader->base, sizeof(loader->base)) == 0, "Rewind copies the base into current");
    Require(loader->max_points == maxPoints && loader->base.outline.points, "Rewind keeps the tables");

    FT_GlyphLoader_Done_nid_postfix(loader);
    Require(recorder.live == 0, "Done frees points, tags, contours and the record");
}

void ExtraPoints() {
    Recorder recorder;
    Reset(recorder);
    GuestGlyphLoaderRec* loader = Create(recorder);
    Require(FT_GlyphLoader_CheckPoints_nid_postfix(loader, 4, 1) == 0 && loader->max_points == 8, "CheckPoints sets 8 points");
    const int allocs = recorder.allocs;
    Require(FT_GlyphLoader_CreateExtra_nid_postfix(loader) == 0 && recorder.allocs == allocs + 1 && recorder.lastSize == 16 * sizeof(GuestVector), "CreateExtra allocates two tables of max_points vectors");
    Require(loader->use_extra == 1 && loader->base.extra_points2 == loader->base.extra_points + 8, "CreateExtra sets use_extra and the second table");
    Require(Zero(loader->base.extra_points, 16 * sizeof(GuestVector)), "CreateExtra zeroes both tables");
    Require(loader->current.extra_points == loader->base.extra_points && loader->current.extra_points2 == loader->base.extra_points2, "CreateExtra adjusts the current tables");

    loader->base.extra_points[3] = {3, 4};
    loader->base.extra_points2[3] = {5, 6};
    loader->base.outline.n_points = 4;
    Require(FT_GlyphLoader_CheckPoints_nid_postfix(loader, 5, 0) == 0 && loader->max_points == 16, "CheckPoints grows with extra tables");
    Require(loader->base.extra_points2 == loader->base.extra_points + 16, "CheckPoints moves the second extra table");
    Require(loader->base.extra_points[3].x == 3 && loader->base.extra_points2[3].x == 5 && loader->base.extra_points2[3].y == 6, "CheckPoints keeps both extra tables");
    Require(loader->current.extra_points == loader->base.extra_points + 4 && loader->current.extra_points2 == loader->base.extra_points2 + 4, "CheckPoints adjusts the current extra tables");

    GuestGlyphLoaderRec* target = Create(recorder);
    Require(FT_GlyphLoader_CreateExtra_nid_postfix(target) == 0 && target->use_extra == 1 && !target->base.extra_points, "CreateExtra with no points allocates nothing");
    loader->base.outline.n_contours = 1;
    loader->base.outline.points[3] = {7, 8};
    loader->base.outline.tags[3] = 1;
    loader->base.outline.contours[0] = 3;
    Require(FT_GlyphLoader_CopyPoints_nid_postfix(target, loader) == 0, "CopyPoints succeeds");
    Require(target->base.outline.n_points == 4 && target->base.outline.n_contours == 1 && target->max_points == 8, "CopyPoints sets the target counts");
    Require(target->base.outline.points[3].x == 7 && target->base.outline.tags[3] == 1 && target->base.outline.contours[0] == 3, "CopyPoints copies points, tags and contours");
    Require(target->base.extra_points2 == target->base.extra_points + 8 && target->base.extra_points[3].x == 3 && target->base.extra_points2[3].y == 6, "CopyPoints copies both extra tables when both loaders use them");
    Require(target->current.outline.points == target->base.outline.points + 4, "CopyPoints adjusts the target current points");

    FT_GlyphLoader_Reset_nid_postfix(loader);
    Require(!loader->base.outline.points && !loader->base.outline.tags && !loader->base.outline.contours && !loader->base.extra_points && !loader->base.extra_points2, "Reset frees and clears every table");
    Require(loader->max_points == 0 && loader->max_contours == 0 && loader->max_subglyphs == 0 && loader->base.outline.n_points == 0, "Reset clears maxima and counts");
    Require(loader->use_extra == 1, "Reset keeps use_extra");
    FT_GlyphLoader_Done_nid_postfix(loader);
    FT_GlyphLoader_Done_nid_postfix(target);
    Require(recorder.frees == recorder.allocs, "every allocation is freed");
}

struct Snapshot {
    GuestVector* points;
    unsigned char* tags;
    std::uint16_t* contours;
    GuestVector* extra;
    GuestVector* extra2;
    std::uint32_t maxPoints;
    std::uint32_t maxContours;
    int live;
};

Snapshot Take(const GuestGlyphLoaderRec* loader, const Recorder& recorder) {
    const auto& base = loader->base;
    return {base.outline.points, base.outline.tags, base.outline.contours, base.extra_points, base.extra_points2, loader->max_points, loader->max_contours, recorder.live};
}

void RequireUnchanged(const GuestGlyphLoaderRec* loader, const Recorder& recorder, const Snapshot& before, const char* message) {
    const auto& base = loader->base;
    const auto& current = loader->current;
    Require(base.outline.points == before.points && base.outline.tags == before.tags && base.outline.contours == before.contours, message);
    Require(base.extra_points == before.extra && base.extra_points2 == before.extra2, message);
    Require(loader->max_points == before.maxPoints && loader->max_contours == before.maxContours && recorder.live == before.live, message);
    Require(current.outline.points == base.outline.points + 5 && current.outline.tags == base.outline.tags + 5 && current.outline.contours == base.outline.contours + 2, message);
    Require(!loader->use_extra || (current.extra_points == base.extra_points + 5 && current.extra_points2 == base.extra_points2 + 5), message);
    Require(base.outline.points[4].x == 40 && base.outline.tags[4] == 1 && base.outline.contours[1] == 4, message);
    Require(!loader->use_extra || (base.extra_points[4].x == 50 && base.extra_points2[4].x == 60), message);
}

void PartialFailures() {
    Recorder recorder;
    Reset(recorder);
    GuestGlyphLoaderRec* loader = Create(recorder);
    Require(FT_GlyphLoader_CheckPoints_nid_postfix(loader, 5, 2) == 0 && loader->max_points == 8 && loader->max_contours == 4, "CheckPoints sets 8 points and 4 contours");
    loader->base.outline.n_points = 5;
    loader->base.outline.n_contours = 2;
    loader->base.outline.points[4] = {40, 41};
    loader->base.outline.tags[4] = 1;
    loader->base.outline.contours[1] = 4;
    FT_GlyphLoader_Prepare_nid_postfix(loader);

    const char* const outline[] = {"a failed points table leaves the loader unchanged", "a failed tags table frees the new points and leaves the loader unchanged",
                                   "a failed contours table frees the new points and tags and leaves the loader unchanged"};
    for (int call = 1; call <= 3; ++call) {
        const Snapshot before = Take(loader, recorder);
        recorder.calls = 0;
        recorder.failCall = call;
        Require(FT_GlyphLoader_CheckPoints_nid_postfix(loader, 4, 3) == 0x40, "a failed table reports Out_Of_Memory");
        recorder.failCall = 0;
        RequireUnchanged(loader, recorder, before, outline[call - 1]);
    }

    Require(FT_GlyphLoader_CreateExtra_nid_postfix(loader) == 0 && loader->base.extra_points2 == loader->base.extra_points + 8, "CreateExtra allocates the extra tables");
    loader->base.extra_points[4] = {50, 51};
    loader->base.extra_points2[4] = {60, 61};
    const char* const extra[] = {"a failed extra table frees the new points and tags and leaves the loader unchanged",
                                 "a failed contours table frees the new extra tables and leaves the loader unchanged"};
    for (int call = 3; call <= 4; ++call) {
        const Snapshot before = Take(loader, recorder);
        recorder.calls = 0;
        recorder.failCall = call;
        Require(FT_GlyphLoader_CheckPoints_nid_postfix(loader, 4, 3) == 0x40, "a failed extra or contours table reports Out_Of_Memory");
        recorder.failCall = 0;
        RequireUnchanged(loader, recorder, before, extra[call - 3]);
    }

    const Snapshot extraBefore = Take(loader, recorder);
    recorder.calls = 0;
    recorder.failCall = 1;
    Require(FT_GlyphLoader_CreateExtra_nid_postfix(loader) == 0x40, "a failed CreateExtra reports Out_Of_Memory");
    recorder.failCall = 0;
    RequireUnchanged(loader, recorder, extraBefore, "a failed CreateExtra keeps the extra tables");
    Require(FT_GlyphLoader_CreateExtra_nid_postfix(loader) == 0 && recorder.live == extraBefore.live && Zero(loader->base.extra_points, 16 * sizeof(GuestVector)),
            "a second CreateExtra replaces the extra tables without leaking them");
    loader->base.extra_points[4] = {50, 51};
    loader->base.extra_points2[4] = {60, 61};

    GuestGlyphLoaderRec* target = Create(recorder);
    const int targetLive = recorder.live;
    recorder.calls = 0;
    recorder.failCall = 2;
    Require(FT_GlyphLoader_CopyPoints_nid_postfix(target, loader) == 0x40, "a failed CopyPoints reports Out_Of_Memory");
    recorder.failCall = 0;
    Require(!target->base.outline.points && target->max_points == 0 && target->base.outline.n_points == 0 && recorder.live == targetLive, "a failed CopyPoints leaves the target empty");
    FT_GlyphLoader_Done_nid_postfix(target);

    const int selfAllocs = recorder.allocs;
    const int selfReallocs = recorder.reallocs;
    loader->current.outline.points = nullptr;
    Require(FT_GlyphLoader_CopyPoints_nid_postfix(loader, loader) == 0 && loader->base.outline.n_points == 5 && loader->base.outline.n_contours == 2 && loader->base.outline.points[4].x == 40, "CopyPoints onto itself keeps the outline");
    Require(recorder.allocs == selfAllocs && recorder.reallocs == selfReallocs && loader->max_points == 8 && loader->max_contours == 4, "CopyPoints onto itself does not allocate");
    Require(loader->base.extra_points[4].x == 50 && loader->base.extra_points2[4].x == 60, "CopyPoints onto itself keeps the extra tables");
    Require(loader->current.outline.points == loader->base.outline.points + 5, "CopyPoints onto itself adjusts the current points");

    Require(FT_GlyphLoader_CheckPoints_nid_postfix(loader, 12, 3) == 0 && loader->max_points == 24 && loader->max_contours == 8, "CheckPoints succeeds after the failures");
    Require(loader->base.outline.points[4].x == 40 && loader->base.outline.tags[4] == 1 && loader->base.outline.contours[1] == 4, "CheckPoints keeps points, tags and contours");
    Require(loader->base.extra_points2 == loader->base.extra_points + 24 && loader->base.extra_points[4].x == 50 && loader->base.extra_points2[4].x == 60, "CheckPoints keeps both extra tables");
    Require(Zero(loader->base.outline.points + 8, 16 * sizeof(GuestVector)) && Zero(loader->base.extra_points2 + 8, 16 * sizeof(GuestVector)), "CheckPoints zeroes the grown entries");
    Require(loader->current.outline.points == loader->base.outline.points + 5 && loader->current.extra_points2 == loader->base.extra_points2 + 5, "CheckPoints adjusts the current tables");
    FT_GlyphLoader_Done_nid_postfix(loader);
    Require(recorder.live == 0, "Done frees every table once");
}

void EmptyTables() {
    Recorder recorder;
    Reset(recorder);
    GuestGlyphLoaderRec* loader = Create(recorder);
    loader->base.outline.n_points = 3;
    loader->base.outline.n_contours = 1;
    loader->base.num_subglyphs = 2;
    loader->use_extra = 1;
    FT_GlyphLoader_Prepare_nid_postfix(loader);
    const auto& current = loader->current;
    Require(!current.outline.points && !current.outline.tags && !current.outline.contours, "Prepare keeps absent outline tables null");
    Require(!current.extra_points && !current.extra_points2 && !current.subglyphs, "Prepare keeps absent extra and subglyph tables null");
    loader->base.outline.n_points = 0;
    loader->base.outline.n_contours = 0;
    loader->base.num_subglyphs = 0;
    loader->use_extra = 0;

    Require(FT_GlyphLoader_CheckPoints_nid_postfix(loader, 0, 3) == 0 && loader->max_points == 0 && loader->max_contours == 4, "CheckPoints allocates only contours");
    Require(!loader->base.outline.points && !loader->base.outline.tags && !current.outline.points && !current.outline.tags, "CheckPoints keeps the absent point tables null");
    Require(current.outline.contours == loader->base.outline.contours && loader->base.outline.contours, "CheckPoints adjusts the contour table");

    loader->base.outline.n_points = 2;
    Require(FT_GlyphLoader_CreateExtra_nid_postfix(loader) == 0 && !loader->base.extra_points && !loader->base.extra_points2 && !current.extra_points && !current.extra_points2, "CreateExtra with no points keeps the extra tables null");
    Require(!current.outline.points && !current.outline.tags, "CreateExtra keeps the absent point tables null");
    loader->base.outline.n_points = 0;

    GuestGlyphLoaderRec* source = Create(recorder);
    GuestGlyphLoaderRec* target = Create(recorder);
    source->use_extra = 1;
    target->use_extra = 1;
    const int allocs = recorder.allocs;
    Require(FT_GlyphLoader_CopyPoints_nid_postfix(target, source) == 0 && recorder.allocs == allocs, "CopyPoints of an empty outline allocates nothing");
    Require(!target->base.outline.points && !target->base.outline.contours && !target->current.outline.points && !target->current.extra_points, "CopyPoints of an empty outline keeps the tables null");
    Require(FT_GlyphLoader_CopyPoints_nid_postfix(loader, source) == 0 && loader->base.outline.n_contours == 0 && !loader->base.outline.points, "CopyPoints of an empty outline onto contours only keeps the point tables null");

    FT_GlyphLoader_Add_nid_postfix(target);
    Require(!target->current.outline.points && !target->current.subglyphs, "Add on an empty loader keeps the tables null");
    FT_GlyphLoader_Rewind_nid_postfix(target);
    Require(FT_GlyphLoader_CheckSubGlyphs_nid_postfix(target, 0) == 0 && !target->base.subglyphs && !target->current.subglyphs, "CheckSubGlyphs of nothing keeps the subglyph table null");
    FT_GlyphLoader_Done_nid_postfix(source);
    FT_GlyphLoader_Done_nid_postfix(target);
    FT_GlyphLoader_Done_nid_postfix(loader);
    Require(recorder.live == 0, "Done frees every table once");
}

void SelfCopy() {
    Recorder recorder;
    Reset(recorder);
    GuestGlyphLoaderRec* loader = Create(recorder);
    Require(FT_GlyphLoader_CheckPoints_nid_postfix(loader, 0x4000, 1) == 0 && loader->max_points == 0x4000, "CheckPoints sets 0x4000 points");
    loader->base.outline.n_points = 0x4000;
    loader->base.outline.n_contours = 1;
    FT_GlyphLoader_Prepare_nid_postfix(loader);
    const int allocs = recorder.allocs;
    Require(FT_GlyphLoader_CopyPoints_nid_postfix(loader, loader) == 0 && recorder.allocs == allocs && loader->max_points == 0x4000, "CopyPoints onto itself succeeds for an outline that fits but could not be appended");
    loader->base.outline.n_points = 0x8000;
    Require(FT_GlyphLoader_CopyPoints_nid_postfix(loader, loader) == 0x0A && loader->max_points == 0x4000, "CopyPoints onto itself rejects a negative point count like other copies");
    loader->base.outline.n_points = 0;
    FT_GlyphLoader_Done_nid_postfix(loader);
    Require(recorder.live == 0, "Done frees every table once");
}

void Subglyphs() {
    Recorder recorder;
    Reset(recorder);
    GuestGlyphLoaderRec* loader = Create(recorder);
    Require(FT_GlyphLoader_CheckSubGlyphs_nid_postfix(loader, 3) == 0 && loader->max_subglyphs == 4 && recorder.lastSize == 4 * sizeof(GuestSubGlyphRec), "CheckSubGlyphs pads to 2 and allocates subglyph records");
    Require(Zero(loader->base.subglyphs, 4 * sizeof(GuestSubGlyphRec)), "CheckSubGlyphs zeroes new records");
    Require(loader->current.subglyphs == loader->base.subglyphs, "CheckSubGlyphs adjusts the current records");
    loader->current.num_subglyphs = 3;
    Subs(loader->current.subglyphs)[2].index = 9;
    FT_GlyphLoader_Add_nid_postfix(loader);
    Require(loader->base.num_subglyphs == 3 && loader->current.num_subglyphs == 0 && Subs(loader->current.subglyphs) == Subs(loader->base.subglyphs) + 3, "Add moves subglyphs into the base");
    Require(FT_GlyphLoader_CheckSubGlyphs_nid_postfix(loader, 1) == 0 && loader->max_subglyphs == 4, "CheckSubGlyphs within capacity keeps the table");
    Require(FT_GlyphLoader_CheckSubGlyphs_nid_postfix(loader, 2) == 0 && loader->max_subglyphs == 6 && recorder.lastCurrent == 4 * sizeof(GuestSubGlyphRec), "CheckSubGlyphs grows from the old maximum");
    Require(Subs(loader->base.subglyphs)[2].index == 9 && Subs(loader->current.subglyphs) == Subs(loader->base.subglyphs) + 3, "CheckSubGlyphs keeps records and readjusts");
    const int subReallocs = recorder.reallocs;
    const int subAllocs = recorder.allocs;
    void* const subTable = loader->base.subglyphs;
    Require(FT_GlyphLoader_CheckSubGlyphs_nid_postfix(loader, 0xFFFFFFFD) == 0x0A && loader->max_subglyphs == 6, "CheckSubGlyphs rejects a count that wraps the total to zero");
    Require(FT_GlyphLoader_CheckSubGlyphs_nid_postfix(loader, 0xFFFFFFFF) == 0x0A && loader->max_subglyphs == 6, "CheckSubGlyphs rejects the largest count");
    Require(FT_GlyphLoader_CheckSubGlyphs_nid_postfix(loader, static_cast<std::uint32_t>(0x7FFFFFFF / sizeof(GuestSubGlyphRec))) == 0x0A && loader->max_subglyphs == 6, "CheckSubGlyphs rejects a table larger than 0x7FFFFFFF bytes");
    Require(recorder.reallocs == subReallocs && recorder.allocs == subAllocs && loader->base.subglyphs == subTable, "rejected subglyph counts keep the table");
    recorder.fail = true;
    Require(FT_GlyphLoader_CheckSubGlyphs_nid_postfix(loader, 4) == 0x40 && loader->max_subglyphs == 6, "a failed subglyph resize reports Out_Of_Memory");
    recorder.fail = false;
    loader->current.num_subglyphs = 2;
    FT_GlyphLoader_Prepare_nid_postfix(loader);
    Require(loader->current.num_subglyphs == 0 && Subs(loader->current.subglyphs) == Subs(loader->base.subglyphs) + 3, "Prepare empties the current glyph");
    FT_GlyphLoader_Done_nid_postfix(loader);
    Require(recorder.frees == 2, "Done frees the subglyphs and the record");
}

void CreationGuestOutput() {
    Recorder recorder;
    Reset(recorder);
    bool threwNull = false;
    try {
        (void)FT_GlyphLoader_New_nid_postfix(&recorder.memory, nullptr);
    } catch (const std::exception&) {
        threwNull = true;
    }
    Require(threwNull && recorder.allocs == 0 && recorder.live == 0, "New rejects a null output without allocating");

#ifdef _WIN32
    SYSTEM_INFO sysInfo{};
    GetSystemInfo(&sysInfo);
    const std::size_t pageSize = sysInfo.dwPageSize;
    void* readOnlyPage = VirtualAlloc(nullptr, pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Require(readOnlyPage != nullptr, "VirtualAlloc allocates a test page");
    DWORD oldProtect = 0;
    Require(VirtualProtect(readOnlyPage, pageSize, PAGE_READONLY, &oldProtect) != 0, "VirtualProtect makes the test page read-only");
#else
    const std::size_t pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    void* readOnlyPage = mmap(nullptr, pageSize, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(readOnlyPage != MAP_FAILED, "mmap allocates a read-only test page");
#endif

    Reset(recorder);
    errno = ENOENT;
    bool threwReadOnly = false;
    try {
        (void)FT_GlyphLoader_New_nid_postfix(&recorder.memory, static_cast<GuestGlyphLoaderRec**>(readOnlyPage));
    } catch (const std::exception&) {
        threwReadOnly = true;
    }
    Require(threwReadOnly, "New rejects an unwritable output pointer");
    Require(errno == ENOENT, "New preserves errno on unwritable output");
    Require(recorder.allocs == 1 && recorder.frees == 1 && recorder.live == 0, "New frees the allocated loader when copying out fails");

    Reset(recorder);
    recorder.freeErrno = EACCES;
    errno = ENOENT;
    bool threwReadOnlyWithFreeErrno = false;
    try {
        (void)FT_GlyphLoader_New_nid_postfix(&recorder.memory, static_cast<GuestGlyphLoaderRec**>(readOnlyPage));
    } catch (const std::exception&) {
        threwReadOnlyWithFreeErrno = true;
    }
    Require(threwReadOnlyWithFreeErrno, "New rejects an unwritable output pointer when free modifies errno");
    Require(errno == ENOENT, "New preserves errno across cleanup free callback on unwritable output");
    Require(recorder.allocs == 1 && recorder.frees == 1 && recorder.live == 0, "New frees the allocated loader when free modifies errno");

#ifdef _WIN32
    void* memoryPage = VirtualAlloc(nullptr, pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Require(memoryPage != nullptr, "VirtualAlloc allocates a guest memory record page");
#else
    void* memoryPage = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(memoryPage != MAP_FAILED, "mmap allocates a guest memory record page");
#endif
    Reset(recorder);
    auto* guestMemory = static_cast<GuestMemoryRec*>(memoryPage);
    *guestMemory = recorder.memory;
    recorder.protectOnAlloc = memoryPage;
    recorder.protectSize = pageSize;
    errno = ENOENT;
    bool threwUnreadableMemory = false;
    try {
        (void)FT_GlyphLoader_New_nid_postfix(guestMemory, static_cast<GuestGlyphLoaderRec**>(readOnlyPage));
    } catch (const std::exception&) {
        threwUnreadableMemory = true;
    }
    Require(threwUnreadableMemory, "New rejects an unwritable output pointer without terminating when memory record becomes unreadable");
    Require(errno == ENOENT, "New preserves errno when cleanup free throws on unreadable memory record");
    Require(recorder.allocs == 1 && recorder.frees == 0 && recorder.lastBlock != nullptr, "cleanup skipped free callback when memory record became unreadable");
    std::free(recorder.lastBlock);
#ifdef _WIN32
    VirtualFree(memoryPage, 0, MEM_RELEASE);
#else
    munmap(memoryPage, pageSize);
#endif

#ifdef _WIN32
    VirtualFree(readOnlyPage, 0, MEM_RELEASE);
#else
    munmap(readOnlyPage, pageSize);
#endif

    if (GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
#ifdef _WIN32
        void* watchedPage = VirtualAlloc(nullptr, pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Require(watchedPage != nullptr, "VirtualAlloc allocates a watched page");
#else
        void* watchedPage = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(watchedPage != MAP_FAILED, "mmap allocates a watched page");
#endif
        const auto base = reinterpret_cast<std::uintptr_t>(watchedPage);
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(watchedPage, pageSize);
        if (GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(base, pageSize)) {
            const auto markDirty = [](void* context, std::uintptr_t, std::uintptr_t) {
                *static_cast<bool*>(context) = true;
            };
            bool dirty = false;
            Require(GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(base, pageSize, markDirty, &dirty), "initial write-watch collect arms the page");
            dirty = false;
            Require(GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(base, pageSize, markDirty, &dirty) && !dirty, "watched page starts clean");

            Reset(recorder);
            errno = EAGAIN;
            auto** slot = static_cast<GuestGlyphLoaderRec**>(watchedPage);
            Require(FT_GlyphLoader_New_nid_postfix(&recorder.memory, slot) == 0 && *slot != nullptr, "New writes to a watched guest page");
            Require(errno == EAGAIN, "New preserves errno on watched output");
            dirty = false;
            Require(GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(base, pageSize, markDirty, &dirty) && dirty, "New marks the watched output page dirty via GuestCopyOut");
            FT_GlyphLoader_Done_nid_postfix(*slot);
            Require(recorder.live == 0, "Done frees the watched loader");
            Require(GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(watchedPage, pageSize), "write-watch unregister succeeds");
        }
#ifdef _WIN32
        VirtualFree(watchedPage, 0, MEM_RELEASE);
#else
        munmap(watchedPage, pageSize);
#endif
    }
}

}

template <typename Action>
void RequireFault(Action action, const char* what) {
    bool faulted = false;
    try {
        action();
    } catch (const std::runtime_error& error) {
        faulted = std::string_view(error.what()).find("faults on") != std::string_view::npos;
    }
    Require(faulted, what);
}

void NullLoaders() {
    Recorder recorder;
    recorder.memory.user = &recorder;
    recorder.memory.alloc = RecordAlloc;
    recorder.memory.free = RecordFree;
    recorder.memory.realloc = RecordRealloc;
    GuestGlyphLoaderRec* loader = nullptr;
    Require(FT_GlyphLoader_New_nid_postfix(&recorder.memory, &loader) == 0 && loader, "New creates a loader");
    RequireFault([] { FT_GlyphLoader_Rewind_nid_postfix(nullptr); }, "Rewind faults on a null loader");
    RequireFault([] { FT_GlyphLoader_Reset_nid_postfix(nullptr); }, "Reset faults on a null loader");
    RequireFault([] { FT_GlyphLoader_CreateExtra_nid_postfix(nullptr); }, "CreateExtra faults on a null loader");
    RequireFault([] { FT_GlyphLoader_CheckPoints_nid_postfix(nullptr, 1, 1); }, "CheckPoints faults on a null loader");
    RequireFault([] { FT_GlyphLoader_CheckSubGlyphs_nid_postfix(nullptr, 1); }, "CheckSubGlyphs faults on a null loader");
    RequireFault([] { FT_GlyphLoader_Prepare_nid_postfix(nullptr); }, "Prepare faults on a null loader");
    RequireFault([&] { FT_GlyphLoader_CopyPoints_nid_postfix(nullptr, loader); }, "CopyPoints faults on a null target");
    RequireFault([&] { FT_GlyphLoader_CopyPoints_nid_postfix(loader, nullptr); }, "CopyPoints faults on a null source");
    Require(recorder.allocs == 1 && recorder.frees == 0, "the faults allocate and free nothing");
    FT_GlyphLoader_Done_nid_postfix(loader);
    Require(recorder.live == 0, "Done releases the loader");
}

void UnmappedAndReadOnlyLoaders() {
    Recorder recorder;
    recorder.memory.user = &recorder;
    recorder.memory.alloc = RecordAlloc;
    recorder.memory.free = RecordFree;
    recorder.memory.realloc = RecordRealloc;
    GuestGlyphLoaderRec* loader = nullptr;
    Require(FT_GlyphLoader_New_nid_postfix(&recorder.memory, &loader) == 0 && loader, "New creates a loader");
    auto* unmapped = reinterpret_cast<GuestGlyphLoaderRec*>(std::uintptr_t{0x10});
    static const GuestGlyphLoaderRec readOnly{};
    auto* roLoader = const_cast<GuestGlyphLoaderRec*>(&readOnly);
    for (GuestGlyphLoaderRec* bad : {unmapped, roLoader}) {
        RequireFault([&] { FT_GlyphLoader_Rewind_nid_postfix(bad); }, "Rewind faults on an invalid loader");
        RequireFault([&] { FT_GlyphLoader_Reset_nid_postfix(bad); }, "Reset faults on an invalid loader");
        RequireFault([&] { FT_GlyphLoader_Done_nid_postfix(bad); }, "Done faults on an invalid loader");
        RequireFault([&] { FT_GlyphLoader_CreateExtra_nid_postfix(bad); }, "CreateExtra faults on an invalid loader");
        RequireFault([&] { FT_GlyphLoader_CheckPoints_nid_postfix(bad, 1, 1); }, "CheckPoints faults on an invalid loader");
        RequireFault([&] { FT_GlyphLoader_CheckSubGlyphs_nid_postfix(bad, 1); }, "CheckSubGlyphs faults on an invalid loader");
        RequireFault([&] { FT_GlyphLoader_Prepare_nid_postfix(bad); }, "Prepare faults on an invalid loader");
        RequireFault([&] { FT_GlyphLoader_Add_nid_postfix(bad); }, "Add faults on an invalid loader");
        RequireFault([&] { FT_GlyphLoader_CopyPoints_nid_postfix(bad, loader); }, "CopyPoints faults on an invalid target");
    }
    RequireFault([&] { FT_GlyphLoader_CopyPoints_nid_postfix(loader, unmapped); }, "CopyPoints faults on an unmapped source");
    Require(recorder.allocs == 1 && recorder.frees == 0, "invalid loader faults allocate and free nothing");
    FT_GlyphLoader_Done_nid_postfix(loader);
    Require(recorder.live == 0, "Done releases the loader");
}

int main() {
    Creation();
    CreationGuestOutput();
    PointsAndContours();
    ExtraPoints();
    PartialFailures();
    EmptyTables();
    SelfCopy();
    Subglyphs();
    NullLoaders();
    UnmappedAndReadOnlyLoaders();
    std::puts("Guest FreeType Ot glyph loader tests passed");
    return 0;
}
