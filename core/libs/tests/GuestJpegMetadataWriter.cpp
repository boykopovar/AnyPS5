#include "Decoder/Jpeg.hpp"
#include "prx/libSceJpegParser/libSceJpegParser.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace {

using Bytes = std::vector<std::uint8_t>;
using BytesView = std::span<const std::uint8_t>;
using Field = std::variant<std::int64_t, std::string>;
using MakerFrames = std::vector<std::pair<std::string_view, std::string_view>>;
constexpr std::array<std::string_view, 5> kKeys{"title", "appli_title", "comment", "appli_title_id", "appli_content_id"};
constexpr std::string_view kOldDate("2001:02:03 04:05:06\0", 20);
constexpr std::string_view kCaptureDate("2019:05:06 07:08:09\0", 20);
constexpr std::string_view kUserComment("ASCII\0\0\0hello", 13);
constexpr std::string_view kExifSig("Exif\0\0", 6);
constexpr std::string_view kMakerSig("SONY PS\0\0\0\0\0SCE", 15);
constexpr std::string_view kTempPath = "user/av_contents/content_tmp/CE37BC08-A1B8-44AF-8AAD-08372EB06B5A.jpg";

void Require(bool ok, const char* msg) { if (!ok) throw std::runtime_error(msg); }
struct GuestString { union { char bytes[16]; const char* pointer; }; std::uint64_t size, capacity; };
struct GuestValue { std::int32_t type; std::int64_t size; union { std::int64_t number; const char* text; }; };
static_assert(sizeof(GuestString) == 32 && sizeof(GuestValue) == 24);
struct WriterMeta {
    const std::uintptr_t* table;
    std::map<std::string, std::string> values;
    std::array<int, 5> results{1, 1, 1, 1, 1};
    std::vector<std::string> order;
    bool clearPathScratch = false;
    std::string expectedPath;
    std::string chdirTarget;
};
struct ReaderMeta {
    const std::uintptr_t* table;
    std::uint32_t reserved = 0, format = 0;
    std::map<std::string, Field> fields;
};
GuestString MakeGuestString(const std::string& text) {
    GuestString out{};
    out.size = text.size();
    out.capacity = std::max<std::size_t>(15, text.size());
    if (text.size() < 16) std::memcpy(out.bytes, text.data(), text.size());
    else out.pointer = text.c_str();
    return out;
}
std::string ReadGuestString(const GuestString* v, const char* msg) {
    Require(v && v->size <= v->capacity && (v->capacity < 16 || v->pointer), msg);
    return {v->capacity < 16 ? v->bytes : v->pointer, static_cast<std::size_t>(v->size)};
}
std::size_t g_allocs = 0, g_zeroAllocs = 0, g_frees = 0;
void* g_pathScratch = nullptr;
std::size_t g_pathScratchSize = 0;
bool g_armPathScratch = false, g_pathScratchCleared = false;
int APS5_VABI CountKeys(void*) { return 0; }
void* APS5_VABI Allocate(std::size_t n) {
    ++g_allocs;
    void* p = std::malloc(n);
    if (g_armPathScratch) {
        g_pathScratch = p;
        g_pathScratchSize = p ? n : 0;
        g_armPathScratch = false;
    }
    return p;
}
void* APS5_VABI ZeroAllocate(std::size_t c, std::size_t n) { ++g_zeroAllocs; return std::calloc(c, n); }
void APS5_VABI Release(void* p) {
    ++g_frees;
    if (p && p == g_pathScratch) {
        g_pathScratch = nullptr;
        g_pathScratchSize = 0;
    }
    std::free(p);
}
int APS5_VABI GetField(WriterMeta* meta, const GuestString* key, GuestValue* value) {
    Require(meta && value && value->type == 2, "getter preset text type");
    const auto name = ReadGuestString(key, "getter guest key");
    meta->order.push_back(name);
    if (meta->clearPathScratch && meta->order.size() == 1) {
        Require(g_pathScratch && g_pathScratchSize == meta->expectedPath.size() + 1 &&
                std::memcmp(g_pathScratch, meta->expectedPath.c_str(), g_pathScratchSize) == 0,
                "live path scratch before clear");
        std::memset(g_pathScratch, 0, g_pathScratchSize);
        g_pathScratchCleared = true;
    }
    if (meta->order.size() == 1 && !meta->chdirTarget.empty())
        Require(chdir_nid_postfix(meta->chdirTarget.c_str()) == 0, "getter chdir");
    const auto it = std::find(kKeys.begin(), kKeys.end(), name);
    Require(it != kKeys.end(), "unexpected getter key");
    if (const int rc = meta->results[static_cast<std::size_t>(it - kKeys.begin())]) return rc;
    const auto entry = meta->values.find(name);
    Require(entry != meta->values.end(), "missing configured value");
    value->size = static_cast<std::int64_t>(entry->second.size());
    value->text = entry->second.c_str();
    return 0;
}
void APS5_VABI SetField(ReaderMeta* out, const GuestString* key, const GuestValue* value) {
    Require(out && value, "setter arguments");
    const auto name = ReadGuestString(key, "setter guest key");
    if (value->type == 0) {
        Require(value->size == 8, "setter integer size");
        out->fields[name] = value->number;
    } else {
        Require(value->type == 2 && value->size >= 0, "setter text record");
        out->fields[name] = std::string(value->text, static_cast<std::size_t>(value->size));
    }
}
struct ScratchDir {
    std::filesystem::path prev = std::filesystem::current_path(), path;
    ScratchDir() {
        std::random_device dev;
        for (int i = 0; i < 64; ++i) {
            const auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
            const auto dir = prev / ("jpeg_writer_" + std::to_string(tick) + "_" + std::to_string(dev()));
            std::error_code ec;
            if (std::filesystem::create_directory(dir, ec)) {
                path = dir;
                std::filesystem::current_path(path);
                return;
            }
            Require(!ec, "create scratch directory");
        }
        throw std::runtime_error("allocate scratch directory");
    }
    ~ScratchDir() {
        std::error_code ec;
        if (!prev.empty()) std::filesystem::current_path(prev, ec);
        if (!ec && !path.empty()) std::filesystem::remove_all(path, ec);
    }
    ScratchDir(const ScratchDir&) = delete;
    ScratchDir& operator=(const ScratchDir&) = delete;
};
struct ParserGuard {
    bool active = true;
    ~ParserGuard() { if (active) static_cast<void>(_ZN23sceMetadataReaderWriter10jpegParser18jpegParserFinalizeEv()); }
};
void Put(Bytes& dst, std::uint32_t v, unsigned n, bool le) {
    for (unsigned i = 0; i < n; ++i) dst.push_back(static_cast<std::uint8_t>(v >> (8 * (le ? i : n - 1 - i))));
}
std::uint32_t ReadInt(BytesView b, bool le) {
    std::uint32_t v = 0;
    for (std::size_t i = 0; i < b.size(); ++i) v = (v << 8) | b[le ? b.size() - 1 - i : i];
    return v;
}
Bytes Raw(std::string_view s) { return {s.begin(), s.end()}; }
Bytes ZRaw(std::string_view s) { Bytes b(s.begin(), s.end()); b.push_back(0); return b; }
Bytes Short(unsigned v, bool le) { Bytes b; Put(b, v, 2, le); return b; }
unsigned UnitSize(unsigned t) { return t == 3 ? 2u : t == 4 ? 4u : 1u; }
void AppendSegment(Bytes& out, std::uint8_t marker, BytesView payload) {
    Require(payload.size() + 2 <= 0xffff, "JPEG segment length");
    out.insert(out.end(), {0xff, marker});
    Put(out, static_cast<std::uint32_t>(payload.size() + 2), 2, false);
    out.insert(out.end(), payload.begin(), payload.end());
}
Bytes MakeMakerNote(const MakerFrames& frames, bool terminate) {
    Require(frames.size() <= 0xffff, "MakerNote frame count");
    Bytes note(kMakerSig.begin(), kMakerSig.end());
    note.insert(note.end(), {1, 0, 0, 0, 0, 0, 0, 0, 0});
    for (const auto& [id, text] : frames) {
        Require(id.size() == 4, "MakerNote id length");
        note.insert(note.end(), {'T', 'X', 'X', 'X'});
        Put(note, static_cast<std::uint32_t>(text.size() + (terminate ? 10 : 9)), 4, false);
        note.insert(note.end(), {0, 0, 3, 'X', 'X', 'X'});
        note.insert(note.end(), id.begin(), id.end());
        note.push_back(0);
        note.insert(note.end(), text.begin(), text.end());
        if (terminate) note.push_back(0);
    }
    const auto body = static_cast<std::uint32_t>(note.size() - 22);
    for (unsigned i = 0; i < 4; ++i) note[18 + i] = static_cast<std::uint8_t>(body >> (8 * (3 - i)));
    note[22] = static_cast<std::uint8_t>(frames.size() >> 8);
    note[23] = static_cast<std::uint8_t>(frames.size());
    return note;
}
Bytes MakeExif(bool le, BytesView title, unsigned orient, std::string_view copy, BytesView maker, bool withDate = true) {
    const unsigned primaryCount = 3u + (withDate ? 1u : 0u) + (copy.empty() ? 0u : 1u);
    const unsigned detailCount = 3u + (maker.empty() ? 0u : 1u);
    const std::uint32_t subOff = 14u + primaryCount * 12u;
    const std::uint32_t dataStart = subOff + 6u + detailCount * 12u;
    Bytes out(2, static_cast<std::uint8_t>(le ? 'I' : 'M')), data;
    Put(out, 42, 2, le);
    Put(out, 8, 4, le);
    const auto putTag = [&](std::uint16_t id, std::uint16_t type, BytesView v) {
        Put(out, id, 2, le);
        Put(out, type, 2, le);
        Put(out, static_cast<std::uint32_t>(v.size() / UnitSize(type)), 4, le);
        if (v.size() > 4) {
            Put(out, dataStart + static_cast<std::uint32_t>(data.size()), 4, le);
            data.insert(data.end(), v.begin(), v.end());
        } else {
            out.insert(out.end(), v.begin(), v.end());
            out.insert(out.end(), 4 - v.size(), 0);
        }
    };
    const auto orientBytes = Short(orient, le);
    const auto copyBytes = copy.empty() ? Bytes{} : ZRaw(copy);
    Bytes subPtr;
    Put(subPtr, subOff, 4, le);
    Put(out, primaryCount, 2, le);
    putTag(0x010e, 2, title);
    putTag(0x0112, 3, orientBytes);
    if (withDate) putTag(0x0132, 2, Raw(kOldDate));
    if (!copy.empty()) putTag(0x8298, 2, copyBytes);
    putTag(0x8769, 4, subPtr);
    Put(out, 0, 4, le);
    Put(out, detailCount, 2, le);
    putTag(0x9000, 7, Raw("0230"));
    putTag(0x9003, 2, Raw(kCaptureDate));
    if (!maker.empty()) putTag(0x927c, 7, maker);
    putTag(0x9286, 7, Raw(kUserComment));
    Put(out, 0, 4, le);
    out.insert(out.end(), data.begin(), data.end());
    return out;
}
Bytes MakeJpeg(BytesView suffix, BytesView tiff) {
    Bytes out{0xff, 0xd8};
    if (!tiff.empty()) {
        Bytes exif(kExifSig.begin(), kExifSig.end());
        exif.insert(exif.end(), tiff.begin(), tiff.end());
        AppendSegment(out, 0xe1, exif);
    }
    out.insert(out.end(), suffix.begin(), suffix.end());
    return out;
}
void CheckDateTime(BytesView v, std::int64_t before, std::int64_t after) {
    Require(v.size() == 20 && v[19] == 0 && before >= 0 && after >= before && after - before <= 600, "DateTime window");
    const std::string_view text(reinterpret_cast<const char*>(v.data()), 20);
    Require(text != kOldDate, "DateTime updated");
    for (std::int64_t t = std::max<std::int64_t>(0, before - 1); t <= after + 1; ++t) {
        GuestTm tm{};
        Require(localtime_r_nid_postfix(&t, &tm) != nullptr, "localtime");
        char buf[20]{};
        Require(std::snprintf(buf, sizeof(buf), "%04d:%02d:%02d %02d:%02d:%02d", tm.tm_year + 1900,
                              tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec) == 19, "format time");
        if (text == std::string_view(buf, 20)) return;
    }
    throw std::runtime_error("DateTime matches local RTC");
}
void CheckExif(BytesView suffix, const Bytes& out, bool le, BytesView title, unsigned orient,
               std::string_view copy, BytesView maker, std::int64_t before, std::int64_t after) {
    Require(out.size() >= 12 && out[0] == 0xff && out[1] == 0xd8 && out[2] == 0xff && out[3] == 0xe1,
            "Exif APP1 follows SOI");
    const std::size_t len = ReadInt({out.data() + 4, 2}, false);
    Require(len >= 8 && 4 + len <= out.size() && std::memcmp(out.data() + 6, kExifSig.data(), 6) == 0, "Exif bounds");
    Require(out.size() - (4 + len) == suffix.size() &&
            std::equal(suffix.begin(), suffix.end(), out.begin() + static_cast<std::ptrdiff_t>(4 + len)),
            "non-Exif suffix preserved");
    const BytesView tiff(out.data() + 12, len - 8);
    Require(tiff.size() >= 8 && tiff[0] == tiff[1] && tiff[0] == (le ? 'I' : 'M') &&
            ReadInt(tiff.subspan(2, 2), le) == 42, "TIFF header");
    const auto openIfd = [&](std::uint32_t off, unsigned expected) {
        Require(off <= tiff.size() && tiff.size() - off >= 2, "IFD bounds");
        const auto count = ReadInt(tiff.subspan(off, 2), le);
        const std::size_t table = static_cast<std::size_t>(count) * 12;
        Require(count == expected && tiff.size() - (off + 2) >= table + 4 &&
                ReadInt(tiff.subspan(off + 2 + table, 4), le) == 0, "IFD layout");
    };
    const auto readEntry = [&](std::uint32_t off, unsigned idx, std::uint16_t& id, std::uint16_t& type, std::uint32_t& n) {
        const auto e = tiff.subspan(off + 2 + static_cast<std::size_t>(idx) * 12, 12);
        id = static_cast<std::uint16_t>(ReadInt(e.subspan(0, 2), le));
        type = static_cast<std::uint16_t>(ReadInt(e.subspan(2, 2), le));
        n = ReadInt(e.subspan(4, 4), le);
        Require(type == 2 || type == 3 || type == 4 || type == 7, "TIFF type");
        const std::uint64_t size = std::uint64_t{n} * UnitSize(type);
        if (size <= 4) return e.subspan(8, static_cast<std::size_t>(size));
        const auto pos = ReadInt(e.subspan(8, 4), le);
        Require((pos & 1u) == 0, "IFD value alignment");
        Require(pos <= tiff.size() && size <= tiff.size() - pos, "IFD value bounds");
        return tiff.subspan(pos, static_cast<std::size_t>(size));
    };
    const auto eq = [](std::uint16_t type, std::uint32_t n, BytesView val, std::uint16_t wt, BytesView exp) {
        Require(type == wt && exp.size() % UnitSize(wt) == 0 && n == exp.size() / UnitSize(wt) &&
                std::equal(val.begin(), val.end(), exp.begin()), "TIFF tag value");
    };
    const std::uint32_t ifd0 = ReadInt(tiff.subspan(4, 4), le);
    const unsigned want0 = copy.empty() ? 4u : 5u;
    openIfd(ifd0, want0);
    const std::uint16_t ids[5]{0x010e, 0x0112, 0x0132, 0x8298, 0x8769};
    const auto orientBytes = Short(orient, le);
    const auto copyBytes = copy.empty() ? Bytes{} : ZRaw(copy);
    std::uint32_t subOff = 0;
    for (unsigned i = 0; i < want0; ++i) {
        std::uint16_t id = 0, type = 0;
        std::uint32_t n = 0;
        const BytesView val = readEntry(ifd0, i, id, type, n);
        const std::uint16_t want = ids[copy.empty() && i >= 3 ? i + 1 : i];
        Require(id == want, "IFD0 sorted tag mismatch");
        if (id == 0x010e) eq(type, n, val, 2, title);
        else if (id == 0x0112) eq(type, n, val, 3, orientBytes);
        else if (id == 0x0132) { Require(type == 2 && n == 20, "DateTime tag"); CheckDateTime(val, before, after); }
        else if (id == 0x8298) eq(type, n, val, 2, copyBytes);
        else { Require(type == 4 && n == 1 && (subOff = ReadInt(val, le)) != 0, "Exif SubIFD pointer"); }
    }
    openIfd(subOff, 4);
    unsigned seen = 0;
    for (unsigned i = 0; i < 4; ++i) {
        std::uint16_t id = 0, type = 0;
        std::uint32_t n = 0;
        const BytesView val = readEntry(subOff, i, id, type, n);
        unsigned bit = 0;
        if (id == 0x9000) { bit = 1; eq(type, n, val, 7, Raw("0230")); }
        else if (id == 0x9003) { bit = 2; eq(type, n, val, 2, Raw(kCaptureDate)); }
        else if (id == 0x927c) { bit = 4; eq(type, n, val, 7, maker); }
        else if (id == 0x9286) { bit = 8; eq(type, n, val, 7, Raw(kUserComment)); }
        Require(bit && !(seen & bit), "SubIFD tag mismatch");
        seen |= bit;
    }
    Require(seen == 15, "SubIFD completeness");
}
void SaveFile(const std::filesystem::path& path, BytesView bytes) {
    std::ofstream s(path, std::ios::binary | std::ios::trunc);
    s.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    s.close();
    Require(s.good(), "write fixture");
}
Bytes ReadFile(const std::filesystem::path& path) {
    std::ifstream s(path, std::ios::binary);
    Require(s.good(), "open fixture");
    return Bytes(std::istreambuf_iterator<char>(s), std::istreambuf_iterator<char>());
}

}

int main() {
    try {
        ScratchDir scratch;
        const std::filesystem::path tempPath(kTempPath);
        std::array<std::uintptr_t, 11> config{}, slots{};
        config[0] = reinterpret_cast<std::uintptr_t>(Allocate);
        config[1] = reinterpret_cast<std::uintptr_t>(ZeroAllocate);
        config[3] = reinterpret_cast<std::uintptr_t>(Release);
        slots[2] = reinterpret_cast<std::uintptr_t>(GetField);
        slots[3] = reinterpret_cast<std::uintptr_t>(SetField);
        slots[10] = reinterpret_cast<std::uintptr_t>(CountKeys);
        Require(libSceJpegParserUnknown_v3aOHSEXfjo_nid_no_patch(config.data()) == 0, "parser initialize");
        ParserGuard parser;
        const auto baseJpeg = Decoder::Jpeg::Encode(Bytes(11 * 9 * 3, 93), 11, 9, 3, 72);
        Require(baseJpeg.size() > 4 && baseJpeg[0] == 0xff && baseJpeg[1] == 0xd8, "encoded JPEG");
        Bytes suffix;
        AppendSegment(suffix, 0xe1, Raw({"http://ns.adobe.com/xap/1.0/\0<xmp/>", 35}));
        AppendSegment(suffix, 0xe2, Raw({"TESTAPP2\x01\x02", 10}));
        AppendSegment(suffix, 0xfe, Raw("keep-comment"));
        suffix.insert(suffix.end(), baseJpeg.begin() + 2, baseJpeg.end());
        std::int64_t before = 0, after = 0;
        const auto callWriter = [&](const std::string& guest, WriterMeta& meta) {
            const auto path = MakeGuestString(guest);
            meta.order.clear();
            before = time_nid_postfix(nullptr);
            const int rc = libSceJpegParserUnknown_947b0wgy_plus_oo_nid_no_patch(&path, &meta);
            after = time_nid_postfix(nullptr);
            return rc;
        };
        const auto checkOrder = [](const WriterMeta& meta) {
            Require(meta.order.size() == kKeys.size() && std::equal(kKeys.begin(), kKeys.end(), meta.order.begin()),
                    "getter key order");
        };
        const auto readFields = [&](const std::string& guest) {
            const auto path = MakeGuestString(guest);
            ReaderMeta req{slots.data()}, out{slots.data(), 0x33};
            Require(libSceJpegParserReadMetadata_nid_no_patch(&path, &req, &out) == 0 &&
                    out.format == 0x20001 && out.reserved == 0x33, "reader roundtrip");
            return out.fields;
        };
        const auto expectThrow = [&](const std::string& guest, WriterMeta& meta, const char* msg) {
            bool threw = false;
            try { static_cast<void>(callWriter(guest, meta)); } catch (const std::exception&) { threw = true; }
            Require(threw, msg);
        };
        GuestTm capture{};
        capture.tm_year = 119; capture.tm_mon = 4; capture.tm_mday = 6;
        capture.tm_hour = 7; capture.tm_min = 8; capture.tm_sec = 9; capture.tm_isdst = -1;
        const auto captureTime = mktime_nid_postfix(&capture);
        for (bool le : {false, true}) {
            const std::string guest = le ? "/jpeg_metadata_writer_le.jpg" : "/be.jpg";
            const std::filesystem::path host(guest.substr(1));
            const auto run = [&](const Bytes& src, WriterMeta& meta, BytesView t, unsigned o, std::string_view c, BytesView m) {
                SaveFile(host, src);
                Require(callWriter(guest, meta) == 0, "writer succeeded");
                checkOrder(meta);
                Require(!std::filesystem::exists(tempPath), "temp removed");
                CheckExif(suffix, ReadFile(host), le, t, o, c, m, before, after);
            };
            WriterMeta full{slots.data(), {
                {"title", "Updated Title"}, {"appli_title", "Album Name"}, {"comment", "Shot note"},
                {"appli_title_id", "PPSA12345"}, {"appli_content_id", "UP0001-PPSA12345_00-CONTENT000000001"}},
                {0, 0, 0, 0, 0}};
            run(MakeJpeg(suffix, MakeExif(le, ZRaw("old"), 6, "Copy Test",
                MakeMakerNote({{"DISP", {"1\0", 2}}, {"ALBM", {"old album\0", 10}},
                               {"GDSC", {"old comment\0", 12}}, {"CUST", "keep"}}, false))),
                full, ZRaw("Updated Title"), 6, "Copy Test",
                MakeMakerNote({{"DISP", "1"}, {"CUST", "keep"}, {"ALBM", "Album Name"}, {"GDSC", "Shot note"},
                               {"GPNM", "PPSA12345"}, {"GCID", "UP0001-PPSA12345_00-CONTENT000000001"}}, true));
            const auto f = readFields(guest);
            Require(f.at("width") == Field{11} && f.at("height") == Field{9} && f.at("orientation_type") == Field{6} &&
                    f.at("title") == Field{std::string("Updated Title\0", 14)} && f.at("embedded_title") == f.at("title") &&
                    f.at("copyright") == Field{std::string("Copy Test\0", 10)} && f.at("exif_version") == Field{"0230"} &&
                    f.at("description") == Field{"hello"} && f.at("created_time") == Field{captureTime} &&
                    f.at("appli_title") == Field{std::string("Album Name\0", 11)} &&
                    f.at("comment") == Field{std::string("Shot note\0", 10)} &&
                    f.at("appli_title_id") == Field{std::string("PPSA12345\0", 10)} &&
                    f.at("appli_content_id") == Field{std::string("UP0001-PPSA12345_00-CONTENT000000001\0", 37)} &&
                    f.at("vrhmd") == Field{1}, "full reader roundtrip");
            WriterMeta partial{slots.data(), {{"comment", "New comment"}}, {1, 1, 0, 1, 1}};
            run(MakeJpeg(suffix, MakeExif(le, ZRaw("KeepMe"), 3, "KeepCopy",
                MakeMakerNote({{"DISP", {"1\0", 2}}, {"GPNM", {"OLDID\0", 6}}, {"GDSC", {"old\0", 4}}}, false), false)),
                partial, ZRaw("KeepMe"), 3, "KeepCopy",
                MakeMakerNote({{"DISP", "1"}, {"GPNM", "OLDID"}, {"GDSC", "New comment"}}, true));
            const auto p = readFields(guest);
            Require(p.at("title") == Field{std::string("KeepMe\0", 7)} && p.at("orientation_type") == Field{3} &&
                    p.at("appli_title_id") == Field{std::string("OLDID\0", 6)} &&
                    p.at("comment") == Field{std::string("New comment\0", 12)} && p.at("vrhmd") == Field{1},
                    "partial reader roundtrip");
            const auto note = MakeMakerNote({{"DISP", "1"}, {"ALBM", "stay"}}, false);
            auto notePlusZero = note;
            notePlusZero.push_back(0);
            auto notePlusTwoZeros = notePlusZero;
            notePlusTwoZeros.push_back(0);
            WriterMeta titleOnly{slots.data(), {{"title", "Hi"}}, {0, 1, 1, 1, 1}};
            run(MakeJpeg(suffix, MakeExif(le, ZRaw("Original"), 1, {}, note)), titleOnly, ZRaw("Hi"), 1, {}, notePlusZero);
            Require(callWriter(guest, titleOnly) == 0, "second titleOnly succeeded");
            checkOrder(titleOnly);
            Require(!std::filesystem::exists(tempPath), "temp removed");
            CheckExif(suffix, ReadFile(host), le, ZRaw("Hi"), 1, {}, notePlusTwoZeros, before, after);
            const auto noNote = MakeJpeg(suffix, MakeExif(le, ZRaw("Old"), 1, {}, {}));
            WriterMeta empty{slots.data(), {{"title", ""}, {"comment", ""}}, {0, 1, 0, 1, 1}};
            run(noNote, empty, Bytes{0, 0}, 1, {}, Bytes{});
            WriterMeta created{slots.data(), {{"appli_title", "Fresh"}}, {1, 0, 1, 1, 1}};
            run(noNote, created, ZRaw("Old"), 1, {}, MakeMakerNote({{"ALBM", "Fresh"}}, true));
        }
        const std::string checkGuest = "/writer_checks.jpg";
        const std::filesystem::path checkHost(checkGuest.substr(1));
        const auto origTiff = MakeExif(true, ZRaw("Keep"), 1, {}, {});
        const auto orig = MakeJpeg(suffix, origTiff);
        const Bytes sentinel{0x13, 0x25};
        std::filesystem::create_directories(tempPath.parent_path());
        SaveFile(tempPath, sentinel);
        SaveFile(checkHost, orig);
        for (int code : {1, 2, static_cast<int>(0x80001234u)}) {
            WriterMeta meta{slots.data(), {}, {code, code, code, code, code}};
            Require(callWriter(checkGuest, meta) == code, "uniform nonzero returned");
            checkOrder(meta);
            Require(ReadFile(checkHost) == orig && ReadFile(tempPath) == sentinel, "uniform nonzero untouched");
        }
        WriterMeta blocked{slots.data(), {{"title", "Blocked"}}, {0, 1, 1, 1, 1}};
        expectThrow(checkGuest, blocked, "temp collision throws");
        Require(ReadFile(checkHost) == orig && ReadFile(tempPath) == sentinel, "temp collision preserves files");
        Require(std::filesystem::remove(tempPath), "remove sentinel temp");
        for (const auto results : {std::array<int, 5>{1, 2, 1, 1, 1}, std::array<int, 5>{0, 2, 1, 1, 1}}) {
            WriterMeta mixed{slots.data(), {{"title", "Partial"}}, results};
            expectThrow(checkGuest, mixed, "mixed failure throws");
            Require(ReadFile(checkHost) == orig && !std::filesystem::exists(tempPath), "mixed failure preserves source");
        }
        for (std::size_t size : {std::size_t{65520}, std::size_t{65535}}) {
            WriterMeta oversize{slots.data(), {{"title", std::string(size, 'x')}}, {0, 1, 1, 1, 1}};
            expectThrow(checkGuest, oversize, "oversize value throws");
            Require(ReadFile(checkHost) == orig && !std::filesystem::exists(tempPath), "oversize value preserves source");
        }
        for (const auto& noExif : {baseJpeg, MakeJpeg(suffix, {})}) {
            SaveFile(checkHost, noExif);
            WriterMeta meta{slots.data(), {{"title", "No Exif"}}, {0, 1, 1, 1, 1}};
            expectThrow(checkGuest, meta, "no-Exif throws");
            Require(ReadFile(checkHost) == noExif && !std::filesystem::exists(tempPath), "no-Exif preserves source");
        }
        const Bytes notJpeg{'t', 'e', 'x', 't', '\n'};
        SaveFile(checkHost, notJpeg);
        WriterMeta unread{slots.data(), {{"title", "Unread"}}, {0, 1, 1, 1, 1}};
        Require(callWriter(checkGuest, unread) == static_cast<int>(0x809D4038u), "text file result");
        Require(ReadFile(checkHost) == notJpeg && !std::filesystem::exists(tempPath), "text file untouched");
        Require(callWriter("/missing.jpg", unread) == static_cast<int>(0x809D4038u), "missing file result");
        Require(!std::filesystem::exists("missing.jpg") && !std::filesystem::exists(tempPath), "missing file not created");
        Bytes dupSuffix;
        Bytes dupPayload(kExifSig.begin(), kExifSig.end());
        dupPayload.insert(dupPayload.end(), origTiff.begin(), origTiff.end());
        AppendSegment(dupSuffix, 0xe1, dupPayload);
        dupSuffix.insert(dupSuffix.end(), suffix.begin(), suffix.end());
        const auto dupExif = MakeJpeg(dupSuffix, origTiff);
        SaveFile(checkHost, dupExif);
        WriterMeta dupMeta{slots.data(), {{"title", "Dup"}}, {0, 1, 1, 1, 1}};
        expectThrow(checkGuest, dupMeta, "duplicate Exif throws");
        Require(ReadFile(checkHost) == dupExif && !std::filesystem::exists(tempPath), "duplicate Exif preserves source");
        const std::string lifetimeGuest = "/writer_path_lifetime.jpg";
        const std::filesystem::path lifetimeHost(lifetimeGuest.substr(1));
        SaveFile(lifetimeHost, orig);
        WriterMeta lifetimeMeta{slots.data(),
            {{"title", "Lifetime Title"}, {"comment", "Still updated"}}, {0, 1, 0, 1, 1}, {}, true, lifetimeGuest};
        g_pathScratch = nullptr;
        g_pathScratchSize = 0;
        g_pathScratchCleared = false;
        g_armPathScratch = true;
        Require(callWriter(lifetimeGuest, lifetimeMeta) == 0, "writer succeeded after path scratch clear");
        checkOrder(lifetimeMeta);
        Require(g_pathScratchCleared && !g_pathScratch && !g_armPathScratch, "path scratch lifecycle");
        Require(!std::filesystem::exists(tempPath), "temp removed");
        CheckExif(suffix, ReadFile(lifetimeHost), true, ZRaw("Lifetime Title"), 1, {},
                  MakeMakerNote({{"GDSC", "Still updated"}}, true), before, after);
        const auto lifetimeFields = readFields(lifetimeGuest);
        Require(lifetimeFields.at("title") == Field{std::string("Lifetime Title\0", 15)} &&
                lifetimeFields.at("comment") == Field{std::string("Still updated\0", 14)},
                "path scratch roundtrip");
        const auto getGuestCwd = [] {
            std::array<char, 1024> buffer{};
            Require(getcwd_nid_postfix(buffer.data(), buffer.size()) == buffer.data(), "get guest cwd");
            return std::string(buffer.data());
        };
        const std::string prevGuestCwd = getGuestCwd();
        struct GuestCwdGuard {
            std::string path;
            bool active = true;
            ~GuestCwdGuard() {
                if (active) static_cast<void>(chdir_nid_postfix(path.c_str()));
            }
        } cwdGuard{prevGuestCwd};
        const std::filesystem::path dirA("writer_cwd_a");
        const std::filesystem::path dirB("writer_cwd_b");
        const std::filesystem::path fileA = dirA / "same.jpg";
        const std::filesystem::path fileB = dirB / "same.jpg";
        Require(std::filesystem::create_directory(dirA) && std::filesystem::create_directory(dirB),
                "create cwd test directories");
        const auto srcA = MakeJpeg(suffix, MakeExif(true, ZRaw("DirA"), 1, {}, {}));
        const auto srcB = MakeJpeg(suffix, MakeExif(true, ZRaw("DirB"), 3, "KeepB", {}));
        SaveFile(fileA, srcA);
        SaveFile(fileB, srcB);
        Require(chdir_nid_postfix("/writer_cwd_a") == 0, "enter guest dir A");
        Require(getGuestCwd() == "/writer_cwd_a", "guest cwd is A");
        WriterMeta cwdMeta{slots.data(),
            {{"title", "Moved Title"}, {"comment", "Moved comment"}}, {0, 1, 0, 1, 1}, {}, false, {}, "/writer_cwd_b"};
        Require(callWriter("same.jpg", cwdMeta) == 0, "writer succeeded after getter chdir");
        checkOrder(cwdMeta);
        Require(getGuestCwd() == "/writer_cwd_b", "getter changed guest cwd to B");
        Require(!std::filesystem::exists(tempPath), "temp removed");
        CheckExif(suffix, ReadFile(fileA), true, ZRaw("Moved Title"), 1, {},
                  MakeMakerNote({{"GDSC", "Moved comment"}}, true), before, after);
        Require(ReadFile(fileB) == srcB, "dir B fixture unchanged");
        const auto movedFields = readFields("/writer_cwd_a/same.jpg");
        Require(movedFields.at("title") == Field{std::string("Moved Title\0", 12)} &&
                movedFields.at("comment") == Field{std::string("Moved comment\0", 14)},
                "cwd chdir roundtrip");
        Require(chdir_nid_postfix("/writer_cwd_a") == 0, "return to guest dir A");
        const auto relativeName = [](std::size_t length) {
            return "." + std::string(length - 1 - std::string_view("same.jpg").size(), '/') + "same.jpg";
        };
        const auto relative = relativeName(1024 - getGuestCwd().size() - 1);
        Require(relative.size() < 1024 && (getGuestCwd() + "/" + relative).size() == 1024,
                "expanded path at guest limit");
        Require(std::filesystem::remove(fileA), "remove A for missing file check");
        Require(callWriter(relative, cwdMeta) == static_cast<int>(0x809D4038u) && cwdMeta.order.empty(),
                "missing relative file at expanded path limit");
        Require(!std::filesystem::exists(fileA) && !std::filesystem::exists(tempPath), "no files created");
        SaveFile(fileA, srcA);
        expectThrow(relativeName(1024), cwdMeta, "overlong guest input rejected");
        Require(cwdMeta.order.empty() && ReadFile(fileA) == srcA, "overlong input leaves A unchanged");
        Require(callWriter(relative, cwdMeta) == 0, "relative write at expanded path limit");
        checkOrder(cwdMeta);
        Require(getGuestCwd() == "/writer_cwd_b" && !std::filesystem::exists(tempPath), "cwd after getter");
        CheckExif(suffix, ReadFile(fileA), true, ZRaw("Moved Title"), 1, {},
                  MakeMakerNote({{"GDSC", "Moved comment"}}, true), before, after);
        Require(ReadFile(fileB) == srcB && readFields("same.jpg").at("title") == Field{std::string("DirB\0", 5)},
                "relative reads use the getter's cwd after the write");
        cwdGuard.active = false;
        Require(chdir_nid_postfix(prevGuestCwd.c_str()) == 0 && getGuestCwd() == prevGuestCwd,
                "restore guest cwd");
        const std::string fallbackGuest = "/fallback_only.jpg";
        const std::filesystem::path fallbackHost("fallback_only.jpg");
        const std::string fallbackModuleGuest = "/fallback_only.jpg.guest.prx";
        const std::filesystem::path fallbackModuleHost("fallback_only.jpg.guest.prx");
        SaveFile(fallbackModuleHost, orig);
        WriterMeta fileMeta{slots.data(), {{"title", "Selected"}, {"comment", "New"}}, {0, 1, 0, 1, 1}};
        const auto checkFile = [&](const std::filesystem::path& file) {
            checkOrder(fileMeta);
            Require(!std::filesystem::exists(tempPath), "temp removed");
            CheckExif(suffix, ReadFile(file), true, ZRaw("Selected"), 1, {},
                      MakeMakerNote({{"GDSC", "New"}}, true), before, after);
        };
        Require(callWriter(fallbackGuest, fileMeta) == static_cast<int>(0x809D4038u) && fileMeta.order.empty(),
                "missing exact destination ignores relinked module fallback");
        Require(!std::filesystem::exists(fallbackHost) && !std::filesystem::exists(tempPath) &&
                ReadFile(fallbackModuleHost) == orig, "fallback file unchanged and exact file not created");
        Require(callWriter(fallbackModuleGuest, fileMeta) == 0, "direct .guest.prx write succeeded");
        Require(!std::filesystem::exists(fallbackHost) && !std::filesystem::exists(tempPath),
                "direct .guest.prx write leaves no alias or temp");
        checkFile(fallbackModuleHost);
#ifndef _WIN32
        const std::filesystem::path symlinkTarget("symlink_target.jpg");
        const std::filesystem::path symlinkHost("symlink_entry.jpg");
        SaveFile(symlinkTarget, orig);
        std::filesystem::create_symlink(symlinkTarget, symlinkHost);
        expectThrow("/symlink_entry.jpg", fileMeta, "final symlink destination rejected");
        Require(fileMeta.order.empty() && std::filesystem::is_symlink(symlinkHost) &&
                std::filesystem::read_symlink(symlinkHost) == symlinkTarget &&
                ReadFile(symlinkTarget) == orig && !std::filesystem::exists(tempPath),
                "final symlink and target unchanged");
        const std::filesystem::path danglingHost("dangling_entry.jpg");
        std::filesystem::create_symlink("missing_link_target.jpg", danglingHost);
        Require(callWriter("/dangling_entry.jpg", fileMeta) == static_cast<int>(0x809D4038u) && fileMeta.order.empty(),
                "dangling symlink rejected");
        Require(std::filesystem::is_symlink(danglingHost) &&
                std::filesystem::read_symlink(danglingHost) == "missing_link_target.jpg" &&
                !std::filesystem::exists("missing_link_target.jpg") && !std::filesystem::exists(tempPath),
                "dangling symlink unchanged");
        const std::string modeGuest = "/mode_check.jpg";
        const std::filesystem::path modeHost("mode_check.jpg");
        for (const std::uint16_t mode : {std::uint16_t{0644}, std::uint16_t{0444}}) {
            SaveFile(modeHost, orig);
            Require(sceKernelChmod_nid_postfix(modeGuest.c_str(), mode) == 0, "set source mode");
            Require(callWriter(modeGuest, fileMeta) == 0, "writer succeeded preserving mode");
            FileStat modeStat{};
            Require(lstat_nid_postfix(modeGuest.c_str(), &modeStat) == 0 &&
                    (modeStat.st_mode & 0170000) == 0100000 &&
                    (modeStat.st_mode & 07777) == mode, "POSIX mode preserved");
            checkFile(modeHost);
            Require(sceKernelChmod_nid_postfix(modeGuest.c_str(), 0644) == 0, "restore writable mode");
        }
#endif
        parser.active = false;
        Require(_ZN23sceMetadataReaderWriter10jpegParser18jpegParserFinalizeEv() == 0, "parser finalize");
        Require(g_zeroAllocs > 0 && g_allocs + g_zeroAllocs == g_frees, "allocator balance");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "JPEG metadata writer: %s\n", error.what());
        return 1;
    }
}
