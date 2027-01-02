#include "prx/libSceFreeTypeOt/include/Stroker.hpp"
#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"

#include FT_OUTLINE_H
#include FT_STROKER_H

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <vector>

using namespace FreeType;

namespace {

constexpr std::int32_t CapButt = FT_STROKER_LINECAP_BUTT;
constexpr std::int32_t CapRound = FT_STROKER_LINECAP_ROUND;
constexpr std::int32_t CapSquare = FT_STROKER_LINECAP_SQUARE;
constexpr std::int32_t JoinRound = FT_STROKER_LINEJOIN_ROUND;
constexpr std::int32_t JoinBevel = FT_STROKER_LINEJOIN_BEVEL;
constexpr std::int32_t JoinMiterVariable = FT_STROKER_LINEJOIN_MITER_VARIABLE;
constexpr std::int32_t JoinMiterFixed = FT_STROKER_LINEJOIN_MITER_FIXED;

struct Point {
    std::int64_t x;
    std::int64_t y;
    unsigned char tag;

    bool operator==(const Point&) const = default;
};

using Points = std::vector<Point>;

const Points Mixed{{0, 0, 1}, {640, 0, 1}, {960, 320, 0}, {640, 640, 1}, {500, 900, 2}, {100, 900, 2}, {0, 640, 1}};
const Points Triangle{{0, 0, 1}, {640, 0, 1}, {40, 120, 1}};
const Points ConicArc{{0, 0, 1}, {100, 300, 0}, {200, 0, 1}};
const Points CubicArc{{0, 0, 1}, {60, 300, 2}, {140, 300, 2}, {200, 0, 1}};

struct Case {
    const char* name;
    const Points& source;
    std::int64_t radius;
    std::int32_t cap;
    std::int32_t join;
    std::int64_t miterLimit;
    std::uint8_t opened;
    std::uint32_t leftPoints;
    std::vector<std::uint16_t> ends;
    Points points;
};

const std::vector<Case> Cases{
    {"rounded outline with round joins", Mixed, 64, CapRound, JoinRound, 0x10000, 0, 27, {26, 58},
     {
         {64, 64, 1}, {640, 64, 1}, {595, 45, 1}, {667, 118, 0}, {703, 189, 1}, {736, 255, 0}, {736, 320, 1}, {736, 385, 0}, {703, 451, 1},
         {667, 522, 0}, {595, 595, 1}, {591, 599, 2}, {587, 605, 2}, {584, 610, 1}, {554, 665, 2}, {516, 701, 2}, {463, 729, 1}, {412, 758, 2},
         {362, 771, 2}, {305, 771, 1}, {248, 771, 2}, {202, 758, 2}, {155, 730, 1}, {109, 703, 2}, {80, 671, 2}, {60, 617, 1}, {64, 640, 1},
         {0, -64, 1}, {-35, -64, 2}, {-64, -35, 2}, {-64, 0, 1}, {-64, 640, 1}, {-64, 648, 2}, {-63, 656, 2}, {-60, 663, 1}, {-30, 739, 2},
         {27, 803, 2}, {89, 840, 1}, {150, 878, 2}, {232, 899, 2}, {305, 899, 1}, {378, 899, 2}, {460, 878, 2}, {525, 841, 1}, {590, 805, 2},
         {656, 745, 2}, {696, 670, 1}, {685, 685, 1}, {773, 598, 0}, {817, 509, 1}, {864, 415, 0}, {864, 320, 1}, {864, 225, 0}, {817, 131, 1},
         {773, 42, 0}, {685, -45, 1}, {673, -57, 2}, {657, -64, 2}, {640, -64, 1},
     }},
    {"open outline with butt caps and bevel joins", Mixed, 48, CapButt, JoinBevel, 0x10000, 1, 49, {48},
     {
         {0, 48, 1}, {640, 48, 1}, {606, 34, 1}, {680, 109, 0}, {717, 181, 1}, {752, 251, 0}, {752, 320, 1}, {752, 389, 0}, {717, 459, 1},
         {680, 531, 0}, {606, 606, 1}, {598, 617, 1}, {566, 675, 2}, {525, 714, 2}, {471, 743, 1}, {418, 774, 2}, {364, 787, 2}, {305, 787, 1},
         {246, 787, 2}, {195, 773, 2}, {147, 744, 1}, {99, 715, 2}, {67, 679, 2}, {45, 623, 1}, {-45, 657, 1}, {-45, 657, 1}, {-17, 731, 2},
         {37, 791, 2}, {97, 826, 1}, {157, 863, 2}, {234, 883, 2}, {305, 883, 1}, {376, 883, 2}, {454, 862, 2}, {517, 827, 1}, {581, 792, 2},
         {644, 735, 2}, {682, 663, 1}, {674, 674, 1}, {760, 589, 0}, {803, 501, 1}, {848, 411, 0}, {848, 320, 1}, {848, 229, 0}, {803, 139, 1},
         {760, 51, 0}, {674, -34, 1}, {640, -48, 1}, {0, -48, 1},
     }},
    {"open outline with square caps and fixed miters", Mixed, 48, CapSquare, JoinMiterFixed, 0x20000, 1, 52, {51},
     {
         {-48, 48, 1}, {640, 48, 1}, {606, 34, 1}, {680, 109, 0}, {717, 181, 1}, {752, 251, 0}, {752, 320, 1}, {752, 389, 0}, {717, 459, 1},
         {680, 531, 0}, {606, 606, 1}, {601, 611, 1}, {598, 617, 1}, {566, 675, 2}, {525, 714, 2}, {471, 743, 1}, {418, 774, 2}, {364, 787, 2},
         {305, 787, 1}, {246, 787, 2}, {195, 773, 2}, {147, 744, 1}, {99, 715, 2}, {67, 679, 2}, {45, 623, 1}, {28, 578, 1}, {-62, 612, 1},
         {-45, 657, 1}, {-17, 731, 2}, {37, 791, 2}, {97, 826, 1}, {157, 863, 2}, {234, 883, 2}, {305, 883, 1}, {376, 883, 2}, {454, 862, 2},
         {517, 827, 1}, {581, 792, 2}, {644, 735, 2}, {682, 663, 1}, {674, 674, 1}, {760, 589, 0}, {803, 501, 1}, {848, 411, 0}, {848, 320, 1},
         {848, 229, 0}, {803, 139, 1}, {760, 51, 0}, {674, -34, 1}, {660, -48, 1}, {0, -48, 1}, {-48, -48, 1},
     }},
    {"open triangle with round caps and joins", Triangle, 64, CapRound, JoinRound, 0x10000, 1, 24, {23},
     {
         {0, 64, 1}, {640, 64, 1}, {627, -63, 1}, {27, 57, 1}, {-7, 64, 2}, {-30, 99, 2}, {-23, 133, 1}, {-16, 167, 2}, {19, 190, 2},
         {53, 183, 1}, {53, 183, 1}, {653, 63, 1}, {683, 57, 2}, {704, 31, 2}, {704, 0, 1}, {704, -35, 2}, {675, -64, 2}, {640, -64, 1},
         {0, -64, 1}, {-35, -64, 2}, {-64, -35, 2}, {-64, 0, 1}, {-64, 35, 2}, {-35, 64, 2},
     }},
    {"triangle with variable miters past the limit", Triangle, 64, CapButt, JoinMiterVariable, 0x18000, 0, 4, {3, 8},
     {
         {88, 64, 1}, {640, 64, 1}, {627, -63, 1}, {83, 46, 1}, {-72, -64, 1}, {-84, -48, 1}, {-3, 194, 1}, {741, 46, 1}, {731, -64, 1},
     }},
    {"open triangle with square caps and bevel joins", Triangle, 64, CapSquare, JoinBevel, 0x10000, 1, 10, {9},
     {
         {-64, 64, 1}, {640, 64, 1}, {627, -63, 1}, {-36, 70, 1}, {-10, 196, 1}, {53, 183, 1}, {653, 63, 1}, {640, -64, 1}, {0, -64, 1},
         {-64, -64, 1},
     }},
    {"triangle with fixed miters inside the limit", Triangle, 40, CapButt, JoinMiterFixed, 0x80000, 0, 3, {2, 6},
     {
         {55, 40, 1}, {236, 40, 1}, {67, 74, 1}, {-55, -40, 1}, {13, 166, 1}, {648, 39, 1}, {640, -40, 1},
     }},
    {"conic arc narrower than the stroke", ConicArc, 200, CapButt, JoinRound, 0x10000, 1, 57, {56},
     {
         {-190, 63, 1}, {-156, 164, 0}, {-116, 224, 1}, {-87, 269, 0}, {-46, 300, 1}, {-19, 323, 0}, {23, 337, 1}, {52, 350, 0}, {100, 350, 1},
         {153, 350, 0}, {201, 326, 1}, {175, 337, 1}, {217, 323, 0}, {252, 294, 1}, {281, 274, 0}, {315, 225, 1}, {356, 164, 0}, {390, 63, 1},
         {10, -63, 1}, {10, -63, 1}, {-6, -14, 0}, {-15, -1, 1}, {-4, -14, 1}, {-7, -12, 0}, {-15, -1, 1}, {36, 34, 1}, {-4, -14, 1},
         {49, -43, 1}, {19, -33, 0}, {-4, -14, 1}, {100, 110, 1}, {49, -43, 1}, {40, -40, 2}, {31, -36, 2}, {23, -32, 1}, {100, -50, 1},
         {59, -50, 0}, {23, -32, 1}, {100, 123, 1}, {100, -50, 1}, {149, -43, 1}, {134, -50, 0}, {100, -50, 1}, {101, 103, 1}, {149, -43, 1},
         {194, -20, 1}, {179, -33, 0}, {149, -43, 1}, {99, 107, 1}, {194, -20, 1}, {216, 0, 1}, {211, -7, 0}, {194, -20, 1}, {141, 51, 1},
         {216, 0, 1}, {206, -14, 0}, {190, -63, 1},
     }},
    {"cubic arc narrower than the stroke", CubicArc, 150, CapButt, JoinMiterFixed, 0x20000, 1, 90, {89},
     {
         {-147, 29, 1}, {-131, 110, 2}, {-110, 181, 2}, {-91, 228, 1}, {-79, 257, 2}, {-54, 296, 2}, {-33, 316, 1}, {-44, 304, 1},
         {-28, 323, 2}, {2, 346, 2}, {18, 354, 1}, {23, 357, 2}, {66, 375, 2}, {100, 375, 1}, {101, 375, 2}, {102, 374, 2}, {103, 373, 1},
         {104, 373, 2}, {105, 373, 2}, {106, 373, 1}, {129, 373, 2}, {152, 367, 2}, {173, 357, 1}, {175, 356, 2}, {177, 355, 2}, {179, 354, 1},
         {195, 346, 2}, {225, 323, 2}, {241, 304, 1}, {230, 316, 1}, {251, 296, 2}, {273, 260, 2}, {287, 232, 1}, {308, 184, 2}, {330, 112, 2},
         {347, 29, 1}, {53, -29, 1}, {53, -29, 1}, {40, 38, 2}, {28, 78, 2}, {15, 104, 1}, {18, 104, 1}, {15, 106, 2}, {11, 114, 2},
         {15, 104, 1}, {21, 107, 1}, {18, 104, 1}, {14, 108, 2}, {11, 111, 2}, {7, 116, 1}, {45, 86, 1}, {37, 90, 2}, {15, 107, 2}, {7, 116, 1},
         {95, 186, 1}, {45, 86, 1}, {43, 87, 2}, {41, 88, 2}, {39, 89, 1}, {106, 73, 1}, {105, 73, 2}, {104, 73, 2}, {103, 73, 1}, {102, 74, 2},
         {101, 75, 2}, {100, 75, 1}, {152, 86, 1}, {157, 89, 2}, {124, 75, 2}, {100, 75, 1}, {100, 190, 1}, {152, 86, 1}, {190, 116, 1},
         {182, 107, 2}, {160, 90, 2}, {152, 86, 1}, {102, 187, 1}, {190, 116, 1}, {186, 111, 2}, {183, 108, 2}, {179, 104, 1}, {185, 108, 1},
         {189, 117, 2}, {182, 106, 2}, {179, 104, 1}, {168, 116, 1}, {185, 108, 1}, {172, 81, 2}, {161, 40, 2}, {147, -29, 1},
     }},
};

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "FreeType Ot stroker: %s\n", message);
    std::exit(1);
}

template <typename TCall> bool Throws(TCall call, std::string_view text = "faults on") {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::string_view(error.what()).find(text) != std::string_view::npos;
    }
    return false;
}

struct Outline {
    std::vector<GuestVector> points;
    std::vector<unsigned char> tags;
    std::vector<std::uint16_t> ends;
    GuestOutline guest{};

    explicit Outline(const Points& source) : ends{static_cast<std::uint16_t>(source.size() - 1)} {
        for (const auto& point : source) {
            points.push_back({point.x, point.y});
            tags.push_back(point.tag);
        }
        guest = {1, static_cast<std::uint16_t>(source.size()), points.data(), tags.data(), ends.data(), 0};
    }

    Outline(std::uint32_t pointCount, std::uint32_t contourCount) : points(pointCount), tags(pointCount), ends(contourCount) {
        guest = {0, 0, points.data(), tags.data(), ends.data(), 0};
    }

    Points All() const {
        Points all;
        for (std::size_t index = 0; index < points.size(); ++index) all.push_back({points[index].x, points[index].y, tags[index]});
        return all;
    }
};

struct Counts {
    std::uint32_t points = 77;
    std::uint32_t contours = 77;
};

struct Stroker {
    void* handle = nullptr;

    explicit Stroker(GuestLibrary& library, std::int64_t radius = 64, std::int32_t cap = CapRound, std::int32_t join = JoinRound,
                     std::int64_t miterLimit = 0x10000) {
        Require(sceFreeTypeOtStrokerNew_nid_no_patch(&library, &handle) == 0 && handle, "create a stroker");
        sceFreeTypeOtStrokerSet_nid_no_patch(handle, radius, cap, join, miterLimit);
    }

    ~Stroker() { sceFreeTypeOtStrokerDone_nid_no_patch(handle); }

    int Parse(const Points& source, std::uint8_t opened = 0) const {
        const Outline outline(source);
        return sceFreeTypeOtStrokerParseOutline_nid_no_patch(handle, &outline.guest, opened);
    }

    Counts Border(std::uint32_t border) const {
        Counts counts;
        Require(sceFreeTypeOtStrokerGetBorderCounts_nid_no_patch(handle, border, &counts.points, &counts.contours) == 0, "count a border");
        return counts;
    }

    Counts Total() const {
        Counts counts;
        Require(sceFreeTypeOtStrokerGetCounts_nid_no_patch(handle, &counts.points, &counts.contours) == 0, "count both borders");
        return counts;
    }

    Outline Export() const {
        const Counts counts = Total();
        Outline exported(counts.points, counts.contours);
        sceFreeTypeOtStrokerExport_nid_no_patch(handle, &exported.guest);
        Require(exported.guest.n_points == counts.points && exported.guest.n_contours == counts.contours, "the export adds the counted points");
        return exported;
    }
};

void Outlines(GuestLibrary& library) {
    for (const auto& test : Cases) {
        const Stroker stroker(library, test.radius, test.cap, test.join, test.miterLimit);
        Require(stroker.Parse(test.source, test.opened) == 0, test.name);
        const auto left = stroker.Border(0);
        const auto right = stroker.Border(1);
        Require(left.points == test.leftPoints && left.points + right.points == test.points.size(), test.name);
        Require(left.contours == 1 && left.contours + right.contours == test.ends.size(), test.name);
        const Outline exported = stroker.Export();
        Require(exported.All() == test.points && exported.ends == test.ends, test.name);
        const Points leftPoints(test.points.begin(), test.points.begin() + left.points);
        const Points rightPoints(test.points.begin() + left.points, test.points.end());
        Outline single(left.points, left.contours);
        sceFreeTypeOtStrokerExportBorder_nid_no_patch(stroker.handle, 0, &single.guest);
        Require(single.All() == leftPoints, "the left border exports alone");
        single = Outline(right.points, right.contours);
        sceFreeTypeOtStrokerExportBorder_nid_no_patch(stroker.handle, 1, &single.guest);
        Require(single.All() == rightPoints, "the right border exports alone");
        Require(stroker.Parse(test.source, test.opened) == 0 && stroker.Export().All() == test.points, "a second parse starts over");
    }
}

std::vector<unsigned char> Render(FT_Library library, FT_Outline& outline) {
    constexpr int Size = 48;
    std::vector<unsigned char> pixels(Size * Size);
    FT_Bitmap bitmap{};
    bitmap.rows = Size;
    bitmap.width = Size;
    bitmap.pitch = Size;
    bitmap.buffer = pixels.data();
    bitmap.num_grays = 256;
    bitmap.pixel_mode = FT_PIXEL_MODE_GRAY;
    FT_Outline_Translate(&outline, 800, 800);
    Require(FT_Outline_Get_Bitmap(library, &outline, &bitmap) == 0, "render a stroke");
    return pixels;
}

FT_Outline Host(std::vector<FT_Vector>& points, std::vector<unsigned char>& tags, std::vector<std::uint16_t>& ends) {
    FT_Outline outline{};
    outline.n_points = static_cast<decltype(outline.n_points)>(points.size());
    outline.n_contours = static_cast<decltype(outline.n_contours)>(ends.size());
    outline.points = points.data();
    outline.tags = reinterpret_cast<decltype(outline.tags)>(tags.data());
    outline.contours = reinterpret_cast<decltype(outline.contours)>(ends.data());
    return outline;
}

std::vector<FT_Vector> HostPoints(const std::vector<GuestVector>& points) {
    std::vector<FT_Vector> host;
    for (const auto& point : points) host.push_back({static_cast<FT_Pos>(point.x), static_cast<FT_Pos>(point.y)});
    return host;
}

void CoversTheHostStroke(GuestLibrary& library, const Points& source, std::int64_t radius, std::int32_t cap, std::int32_t join, std::uint8_t opened) {
    const Stroker stroker(library, radius, cap, join, 0x20000);
    Require(stroker.Parse(source, opened) == 0, "stroke for the host comparison");
    Outline guest = stroker.Export();
    auto guestPoints = HostPoints(guest.points);
    FT_Outline actual = Host(guestPoints, guest.tags, guest.ends);

    Outline input(source);
    auto inputPoints = HostPoints(input.points);
    FT_Outline hostInput = Host(inputPoints, input.tags, input.ends);
    FT_Stroker host = nullptr;
    Require(FT_Stroker_New(library.host, &host) == 0, "create the host stroker");
    FT_Stroker_Set(host, static_cast<FT_Fixed>(radius), static_cast<FT_Stroker_LineCap>(cap), static_cast<FT_Stroker_LineJoin>(join), 0x20000);
    FT_UInt pointCount = 0;
    FT_UInt contourCount = 0;
    Require(FT_Stroker_ParseOutline(host, &hostInput, opened) == 0 && FT_Stroker_GetCounts(host, &pointCount, &contourCount) == 0, "host stroke");
    std::vector<FT_Vector> hostPoints(pointCount);
    std::vector<unsigned char> hostTags(pointCount);
    std::vector<std::uint16_t> hostEnds(contourCount);
    FT_Outline expected = Host(hostPoints, hostTags, hostEnds);
    expected.n_points = 0;
    expected.n_contours = 0;
    FT_Stroker_Export(host, &expected);
    FT_Stroker_Done(host);

    const auto actualPixels = Render(library.host, actual);
    const auto expectedPixels = Render(library.host, expected);
    std::int64_t difference = 0;
    std::int64_t ink = 0;
    for (std::size_t index = 0; index < actualPixels.size(); ++index) {
        difference += std::abs(actualPixels[index] - expectedPixels[index]);
        ink += expectedPixels[index];
    }
    Require(ink > 0 && difference * 50 < ink, "the stroke covers the area of the host FreeType stroke");
}

void HostCoverage(GuestLibrary& library) {
    for (const auto cap : {CapButt, CapRound, CapSquare}) {
        for (const auto join : {JoinRound, JoinBevel, JoinMiterVariable, JoinMiterFixed}) {
            for (const std::uint8_t opened : {std::uint8_t{0}, std::uint8_t{1}}) {
                CoversTheHostStroke(library, Mixed, 64, cap, join, opened);
                CoversTheHostStroke(library, Triangle, 64, cap, join, opened);
                CoversTheHostStroke(library, ConicArc, 100, cap, join, opened);
                CoversTheHostStroke(library, CubicArc, 80, cap, join, opened);
            }
        }
    }
}

void SubPaths(GuestLibrary& library) {
    const Stroker parsed(library);
    Require(parsed.Parse(Mixed, 1) == 0, "parse the outline");
    const Stroker drawn(library);
    std::vector<GuestVector> at;
    for (const auto& point : Mixed) at.push_back({point.x, point.y});
    Require(sceFreeTypeOtStrokerBeginSubPath_nid_no_patch(drawn.handle, &at[0], 1) == 0 &&
                sceFreeTypeOtStrokerLineTo_nid_no_patch(drawn.handle, &at[1]) == 0 &&
                sceFreeTypeOtStrokerConicTo_nid_no_patch(drawn.handle, &at[2], &at[3]) == 0 &&
                sceFreeTypeOtStrokerCubicTo_nid_no_patch(drawn.handle, &at[4], &at[5], &at[6]) == 0 &&
                sceFreeTypeOtStrokerEndSubPath_nid_no_patch(drawn.handle) == 0,
            "draw the outline");
    Require(drawn.Export().All() == parsed.Export().All(), "drawing a subpath strokes like parsing it");

    const GuestVector origin{0, 0};
    Require(sceFreeTypeOtStrokerBeginSubPath_nid_no_patch(drawn.handle, &origin, 0) == 0 && drawn.Total().points == 63,
            "an unfinished subpath keeps the finished contours");
    Require(sceFreeTypeOtStrokerLineTo_nid_no_patch(drawn.handle, &at[1]) == 0 && drawn.Total().points == 0 && drawn.Total().contours == 0,
            "an open border counts as empty with no error");
    sceFreeTypeOtStrokerRewind_nid_no_patch(drawn.handle);
    Require(drawn.Total().points == 0, "a rewind empties the borders");
}

void Appends(GuestLibrary& library) {
    const auto& test = Cases[4];
    const Stroker stroker(library, test.radius, test.cap, test.join, test.miterLimit);
    Require(stroker.Parse(test.source) == 0 && stroker.Total().points == 9, "stroke the triangle");
    Outline target(12, 3);
    target.guest.n_points = 3;
    target.guest.n_contours = 1;
    target.guest.flags = 5;
    target.ends[0] = 2;
    target.tags[2] = 9;
    sceFreeTypeOtStrokerExport_nid_no_patch(stroker.handle, &target.guest);
    const Points all = target.All();
    Require(target.guest.n_points == 12 && target.guest.n_contours == 3 && target.guest.flags == 5, "the export appends to the outline counts");
    Require(Points(all.begin() + 3, all.end()) == test.points && all[2].tag == 9, "the export writes behind the present points");
    Require(target.ends == std::vector<std::uint16_t>{2, 6, 11}, "the contour ends follow the present points");

    Outline uncounted(9, 2);
    Require(stroker.Parse(test.source) == 0, "stroke again");
    sceFreeTypeOtStrokerExport_nid_no_patch(stroker.handle, &uncounted.guest);
    Require(uncounted.guest.n_points == 0 && uncounted.guest.n_contours == 0, "borders export only after they were counted");
}

void Errors(GuestLibrary& library) {
    const Stroker stroker(library);
    const Outline triangle(Triangle);
    void* created = &library;
    Require(sceFreeTypeOtStrokerNew_nid_no_patch(nullptr, &created) == 6 && created == &library, "a null library is an invalid argument");
    Require(sceFreeTypeOtStrokerParseOutline_nid_no_patch(nullptr, &triangle.guest, 0) == 6 &&
                sceFreeTypeOtStrokerParseOutline_nid_no_patch(stroker.handle, nullptr, 0) == 6,
            "a null stroker or outline is an invalid argument");
    Require(stroker.Parse({{0, 0, 2}, {64, 0, 1}, {64, 64, 1}}) == 0x14, "a contour starting with a cubic control is an invalid outline");
    Require(stroker.Parse({{0, 0, 1}, {64, 0, 2}, {64, 64, 1}}) == 0x14, "a single cubic control is an invalid outline");
    Require(stroker.Parse({{0, 0, 1}, {64, 0, 0}, {64, 64, 2}}) == 0x14, "a cubic control after a conic one is an invalid outline");
    Require(stroker.Parse({{5, 5, 1}}) == 0 && stroker.Total().points == 0, "a single point is skipped");
    Require(stroker.Parse({{5, 5, 1}, {5, 5, 1}}) == 0 && stroker.Total().points == 0, "a contour without length is skipped");
    for (const std::uint32_t border : {2u, 0xFFFFFFFFu}) {
        Counts counts;
        Require(sceFreeTypeOtStrokerGetBorderCounts_nid_no_patch(stroker.handle, border, &counts.points, &counts.contours) == 6 && counts.points == 0 &&
                    counts.contours == 0,
                "an unknown border is an invalid argument with zero counts");
        sceFreeTypeOtStrokerExportBorder_nid_no_patch(stroker.handle, border, nullptr);
    }
    Counts counts;
    Require(sceFreeTypeOtStrokerGetBorderCounts_nid_no_patch(nullptr, 0, &counts.points, nullptr) == 6 && counts.points == 0,
            "a null stroker has zero counts");
    Require(sceFreeTypeOtStrokerGetBorderCounts_nid_no_patch(stroker.handle, 0, nullptr, nullptr) == 0, "border counts are optional");
    sceFreeTypeOtStrokerRewind_nid_no_patch(stroker.handle);
    sceFreeTypeOtStrokerExportBorder_nid_no_patch(stroker.handle, 0, nullptr);
    sceFreeTypeOtStrokerRewind_nid_no_patch(nullptr);
    sceFreeTypeOtStrokerDone_nid_no_patch(nullptr);
}

void Faults(GuestLibrary& library) {
    const Stroker stroker(library);
    void* const handle = stroker.handle;
    const GuestVector origin{0, 0};
    const GuestVector far{1LL << 40, 1};
    const auto* unreadable = reinterpret_cast<const GuestVector*>(0x10);
    std::uint32_t count = 0;
    Require(Throws([&] { sceFreeTypeOtStrokerNew_nid_no_patch(&library, nullptr); }), "a null stroker output faults");
    Require(Throws([] { sceFreeTypeOtStrokerSet_nid_no_patch(nullptr, 64, 0, 0, 0); }), "setting a null stroker faults");
    Require(Throws([&] { sceFreeTypeOtStrokerBeginSubPath_nid_no_patch(nullptr, &origin, 0); }) &&
                Throws([&] { sceFreeTypeOtStrokerBeginSubPath_nid_no_patch(handle, nullptr, 0); }),
            "a subpath needs a stroker and a start");
    Require(sceFreeTypeOtStrokerBeginSubPath_nid_no_patch(handle, &origin, 1) == 0, "begin a subpath");
    Require(Throws([&] { sceFreeTypeOtStrokerLineTo_nid_no_patch(nullptr, &origin); }) &&
                Throws([&] { sceFreeTypeOtStrokerLineTo_nid_no_patch(handle, unreadable); }),
            "a line needs a stroker and an end");
    Require(Throws([&] { sceFreeTypeOtStrokerConicTo_nid_no_patch(handle, nullptr, &origin); }) &&
                Throws([&] { sceFreeTypeOtStrokerConicTo_nid_no_patch(handle, &origin, nullptr); }),
            "a conic arc needs both points");
    Require(Throws([&] { sceFreeTypeOtStrokerCubicTo_nid_no_patch(handle, nullptr, &origin, &origin); }) &&
                Throws([&] { sceFreeTypeOtStrokerCubicTo_nid_no_patch(handle, &origin, nullptr, &origin); }) &&
                Throws([&] { sceFreeTypeOtStrokerCubicTo_nid_no_patch(handle, &origin, &origin, nullptr); }),
            "a cubic arc needs all three points");
    Require(Throws([&] { sceFreeTypeOtStrokerLineTo_nid_no_patch(handle, &far); }, "signed 64-bit overflow"), "a length whose product overflows 64 bits throws");
    Require(Throws([&] { sceFreeTypeOtStrokerEndSubPath_nid_no_patch(nullptr); }), "ending needs a stroker");
    sceFreeTypeOtStrokerRewind_nid_no_patch(handle);
    Require(Throws([&] { sceFreeTypeOtStrokerEndSubPath_nid_no_patch(handle); }), "ending an open subpath without a segment faults");
    Require(Throws([&] { sceFreeTypeOtStrokerGetCounts_nid_no_patch(nullptr, &count, &count); }) &&
                Throws([&] { sceFreeTypeOtStrokerGetCounts_nid_no_patch(handle, nullptr, &count); }) &&
                Throws([&] { sceFreeTypeOtStrokerGetCounts_nid_no_patch(handle, &count, nullptr); }),
            "both total counts are required");
    Outline outline(Triangle);
    outline.guest.points = nullptr;
    Require(Throws([&] { sceFreeTypeOtStrokerParseOutline_nid_no_patch(handle, &outline.guest, 0); }), "an outline without points faults");
    Require(stroker.Parse(Triangle) == 0 && stroker.Total().points > 0, "stroke a triangle");
    Require(Throws([&] { sceFreeTypeOtStrokerExport_nid_no_patch(handle, nullptr); }), "exporting to a null outline faults");
    Outline target(stroker.Total().points, 0);
    target.guest.contours = nullptr;
    Require(Throws([&] { sceFreeTypeOtStrokerExport_nid_no_patch(handle, &target.guest); }) && target.guest.n_points == 0,
            "exporting without contour storage faults");
}

struct Pool {
    int live = 0;
    int allocations = 0;
    int remaining = std::numeric_limits<int>::max();
};

void* APS5_VABI PoolAlloc(GuestMemoryRec* memory, std::int64_t size) {
    auto& pool = *static_cast<Pool*>(memory->user);
    if (pool.remaining-- <= 0) return nullptr;
    ++pool.live;
    ++pool.allocations;
    return std::malloc(static_cast<std::size_t>(size));
}

void APS5_VABI PoolFree(GuestMemoryRec* memory, void* block) {
    --static_cast<Pool*>(memory->user)->live;
    std::free(block);
}

void* APS5_VABI PoolRealloc(GuestMemoryRec* memory, std::int64_t, std::int64_t size, void* block) {
    return static_cast<Pool*>(memory->user)->remaining-- > 0 ? std::realloc(block, static_cast<std::size_t>(size)) : nullptr;
}

void Memory(GuestLibrary& library) {
    Pool pool;
    GuestMemoryRec memory{&pool, PoolAlloc, PoolFree, PoolRealloc};
    library.guestMemory = &memory;
    {
        const Stroker stroker(library);
        Require(stroker.Parse(Mixed) == 0 && stroker.Export().All() == Cases[0].points, "the library memory serves the stroker");
        Require(pool.allocations == 5 && pool.live == 5, "the stroker, points and tags come from the library memory");
    }
    Require(pool.live == 0, "the stroker returns its memory");
    for (int budget = 0; budget < 12; ++budget) {
        pool.remaining = budget;
        void* handle = &pool;
        const int error = sceFreeTypeOtStrokerNew_nid_no_patch(&library, &handle);
        Require(error == (budget ? 0 : 0x40) && (handle != nullptr) == (budget != 0), "a failed stroker allocation is out of memory");
        if (error) continue;
        sceFreeTypeOtStrokerSet_nid_no_patch(handle, 64, CapRound, JoinRound, 0);
        const Outline outline(Mixed);
        const int parsed = sceFreeTypeOtStrokerParseOutline_nid_no_patch(handle, &outline.guest, 0);
        Require(parsed == (budget < 9 ? 0x40 : 0), "a failed border allocation is out of memory");
        sceFreeTypeOtStrokerDone_nid_no_patch(handle);
        Require(pool.live == 0, "a failed stroke leaks nothing");
    }
    library.guestMemory = nullptr;
}

}

int main() {
    GuestLibrary library{};
    Require(FT_Init_FreeType(&library.host) == 0, "initialize FreeType");
    Outlines(library);
    HostCoverage(library);
    SubPaths(library);
    Appends(library);
    Errors(library);
    Faults(library);
    Memory(library);
    Require(FT_Done_FreeType(library.host) == 0, "release FreeType");
    std::puts("FreeType Ot stroker follows FreeType 2.4.11");
    return 0;
}
