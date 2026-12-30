#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"
#include "prx/libSceNKWebKit/tests/CutGuest.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace NKWebKit::IsoAbi;
using NKWebKit::ProgramWebKitVersion;
using NKWebKit::WebKitVersion;
using NKWebKit::JscAbi::DataView;
using NKWebKit::MediaAbi::MediaTime;
using NKWebKit::WtfAbi::String;

static void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "IsoBoxParsing check failed at line %d\n", line);
    std::abort();
}
#define Require(value) Check((value), __LINE__)

static std::string BigEndian(std::uint64_t value, int bytes) {
    std::string text;
    while (bytes--) text += static_cast<char>(value >> (8 * bytes));
    return text;
}

static std::string BoxBytes(std::string_view type, std::string_view content, int sizeError = 0) {
    return BigEndian(8 + content.size() + sizeError, 4).append(type).append(content);
}

struct View {
    std::string bytes;
    alignas(8) unsigned char storage[48];
    DataView& data{reinterpret_cast<DataView&>(storage)};

    explicit View(std::string content) : bytes(std::move(content)) {
        std::memset(storage, 0xA5, sizeof(storage));
        const char* const address = bytes.data();
        std::memcpy(storage + (ProgramWebKitVersion() == WebKitVersion::V613 ? 32 : 24), &address, sizeof(address));
        if (ProgramWebKitVersion() == WebKitVersion::V616) std::memset(storage, 0, 8);
        SetLength(bytes.size());
    }
    View(const View&) = delete;

    void SetLength(std::size_t length) {
        const bool isLegacy = ProgramWebKitVersion() == WebKitVersion::V610;
        std::memcpy(storage + (ProgramWebKitVersion() == WebKitVersion::V613 ? 24 : 16), &length, isLegacy ? 4 : 8);
    }
};

template<typename TFunction>
static bool Throws(TFunction function) {
    try {
        function();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

static bool Same(const String& string, std::string_view text) {
    return string.impl && string.impl->length == text.size() && (string.impl->hashAndFlags & 4) && !std::memcmp(string.impl->data, text.data(), text.size());
}

static bool Same(const ByteVector& vector, std::string_view text) {
    return vector.size == text.size() && !std::memcmp(vector.buffer, text.data(), text.size());
}

using ParseFunction = bool(APS5_VABI*)(void* self, void* view, std::uint32_t& offset);
using DestroyFunction = void(APS5_VABI*)(void* self);

static bool ParseVirtually(void* box, void* view, std::uint32_t& offset) {
    return reinterpret_cast<ParseFunction>(const_cast<void*>(static_cast<Box*>(box)->vtable[2]))(box, view, offset);
}

template<typename TBox>
struct Storage {
    alignas(TBox) unsigned char bytes[sizeof(TBox) + 8];

    Storage() { std::memset(bytes, 0xA5, sizeof(bytes)); }
    TBox* Get() { return reinterpret_cast<TBox*>(bytes); }
    bool IsTailUntouched() const {
        return std::all_of(bytes + sizeof(TBox), std::end(bytes), [](unsigned char byte) { return byte == 0xA5; });
    }
};

static void TestBox() {
    Storage<Box> storage;
    Box* const box = storage.Get();
    _ZN7WebCore6ISOBoxC1Ev(box);
    Require(storage.IsTailUntouched() && !box->size && !box->boxType && !box->extendedType.buffer && !box->extendedType.size);

    View plain(BoxBytes("abcd", "12345"));
    Require(_ZN7WebCore6ISOBox4readERN3JSC8DataViewE(box, plain.data) && box->size == 13 && box->boxType == 0x61626364);
    View tooLong(BoxBytes("abcd", "12345", 100));
    Require(_ZN7WebCore6ISOBox4readERN3JSC8DataViewE(box, tooLong.data) && box->size == 113);
    View toEnd(BigEndian(0, 4) + "free1234");
    Require(_ZN7WebCore6ISOBox4readERN3JSC8DataViewE(box, toEnd.data) && box->size == 12 && box->boxType == 0x66726565);
    std::uint32_t offset = 4;
    View shifted("...." + BigEndian(0, 4) + "free12");
    Require(ParseVirtually(box, &shifted.data, offset) && offset == 12 && box->size == 14);

    View large(BigEndian(1, 4) + "mdat" + BigEndian(18, 8) + "12");
    Require(_ZN7WebCore6ISOBox4readERN3JSC8DataViewE(box, large.data) && box->size == 18);
    View cut(BigEndian(1, 4) + "mdat" + BigEndian(18, 7));
    Require(!_ZN7WebCore6ISOBox4readERN3JSC8DataViewE(box, cut.data) && box->size == 1);
    cut.SetLength(7);
    offset = 0;
    Require(!ParseVirtually(box, &cut.data, offset) && offset == 4);

    View extended(BoxBytes("uuid", "0123456789abcdef"));
    Require(Throws([&] { _ZN7WebCore6ISOBox4readERN3JSC8DataViewE(box, extended.data); }) && box->size == 24 && !box->extendedType.buffer);
    extended.SetLength(23);
    offset = 0;
    Require(!ParseVirtually(box, &extended.data, offset) && offset == 8 && box->boxType == 0x75756964);
    box->extendedType = ByteVector(4);
    box->extendedType.size = 3;
    std::memcpy(box->extendedType.buffer, "xyz", 3);

    Storage<Box> copyStorage;
    Box* const copy = copyStorage.Get();
    _ZN7WebCore6ISOBoxC2ERKS0_(copy, *box);
    Require(copyStorage.IsTailUntouched() && copy->vtable == box->vtable && copy->size == 24 && copy->boxType == box->boxType);
    Require(copy->extendedType.buffer != box->extendedType.buffer && Same(copy->extendedType, "xyz"));
    _ZN7WebCore6ISOBoxD1Ev(box);
    Require(Same(copy->extendedType, "xyz"));
    _ZN7WebCore6ISOBoxD2Ev(copy);

    auto* const allocated = static_cast<Box*>(_ZN3WTF10fastMallocEm(sizeof(Box)));
    _ZN7WebCore6ISOBoxC2Ev(allocated);
    reinterpret_cast<DestroyFunction>(const_cast<void*>(allocated->vtable[1]))(allocated);
}

static void TestFullBox() {
    Storage<FullBox> storage;
    FullBox* const box = storage.Get();
    _ZN7WebCore10ISOFullBoxC1Ev(box);
    Require(storage.IsTailUntouched() && !box->box.size && !box->version && !box->flags);
    View view(BoxBytes("sidx", "\x01\x23\x45\x67rest"));
    std::uint32_t offset = 0;
    Require(ParseVirtually(box, &view.data, offset) && offset == 12 && box->version == 1 && box->flags == 0x234567);
    view.SetLength(11);
    Require(!_ZN7WebCore6ISOBox4readERN3JSC8DataViewE(&box->box, view.data) && box->box.size == 16 && box->version == 1);
    Storage<FullBox> copyStorage;
    _ZN7WebCore10ISOFullBoxC1ERKS0_(copyStorage.Get(), *box);
    Require(copyStorage.Get()->version == 1 && copyStorage.Get()->flags == 0x234567 && copyStorage.Get()->box.vtable == box->box.vtable);
    _ZN7WebCore10ISOFullBoxD1Ev(copyStorage.Get());
    _ZN7WebCore10ISOFullBoxD2Ev(box);
}

static void TestOriginalFormat(std::uint32_t version) {
    ProgramSdkVersion::Set(version);
    Storage<OriginalFormatBox> storage;
    auto* const format = storage.Get();
    _ZN7WebCore20ISOOriginalFormatBoxC1Ev(format);
    Require(storage.IsTailUntouched() && !format->box.size && !format->box.extendedType.buffer);
    Require(!_ZNK7WebCore20ISOOriginalFormatBox10dataFormatEv(format));

    View view("??" + BoxBytes("frma", "avc1tail", 100));
    std::uint32_t offset = 2;
    Require(_ZN7WebCore6ISOBox4readERN3JSC8DataViewERj(&format->box, view.data, offset));
    Require(offset == (ProgramWebKitVersion() == WebKitVersion::V616 ? 18U : 118U));
    Require(format->box.boxType == 0x66726d61 && _ZNK7WebCore20ISOOriginalFormatBox10dataFormatEv(format) == 0x61766331);
    View large(BigEndian(1, 4) + "frma" + BigEndian(20, 8) + "mp4a");
    offset = 0;
    Require(_ZN7WebCore20ISOOriginalFormatBox5parseERN3JSC8DataViewERj(format, large.data, offset));
    Require(offset == 20 && format->box.size == 20 && format->dataFormat == 0x6d703461);

    view.SetLength(13);
    offset = 2;
    Require(!ParseVirtually(format, &view.data, offset) && offset == 10 && format->dataFormat == 0x6d703461);
    offset = 2;
    Require(!_ZN7WebCore6ISOBox4readERN3JSC8DataViewERj(&format->box, view.data, offset) && offset == 2);
    view.SetLength(9);
    Require(!_ZN7WebCore20ISOOriginalFormatBox5parseERN3JSC8DataViewERj(format, view.data, offset));
    Require(offset == 6 && format->dataFormat == 0x6d703461 && storage.IsTailUntouched());
    _ZN7WebCore20ISOOriginalFormatBoxD1Ev(format);
}

static void TestOriginalFormatCopies() {
    Storage<OriginalFormatBox> storage;
    auto* const source = storage.Get();
    _ZN7WebCore20ISOOriginalFormatBoxC2Ev(source);
    View view(BoxBytes("frma", "hvc1"));
    Require(_ZN7WebCore6ISOBox4readERN3JSC8DataViewE(&source->box, view.data));
    source->box.extendedType = ByteVector(3);
    source->box.extendedType.size = 3;
    std::memcpy(source->box.extendedType.buffer, "xyz", 3);
    for (const auto construct : {&_ZN7WebCore20ISOOriginalFormatBoxC1ERKS0_, &_ZN7WebCore20ISOOriginalFormatBoxC2ERKS0_}) {
        Storage<OriginalFormatBox> other;
        auto* const copy = other.Get();
        construct(copy, *source);
        Require(copy->box.size == 12 && copy->dataFormat == 0x68766331 && copy->box.vtable == source->box.vtable);
        Require(copy->box.extendedType.buffer != source->box.extendedType.buffer && Same(copy->box.extendedType, "xyz"));
        copy->box.extendedType.buffer[1] = 0;
        copy->dataFormat = 0;
        Require(&_ZN7WebCore20ISOOriginalFormatBoxaSERKS0_(copy, *source) == copy);
        Require(&_ZN7WebCore20ISOOriginalFormatBoxaSERKS0_(copy, *copy) == copy);
        Require(copy->dataFormat == 0x68766331 && Same(copy->box.extendedType, "xyz") && other.IsTailUntouched());
        _ZN7WebCore20ISOOriginalFormatBoxD2Ev(copy);
    }
    auto* const heap = static_cast<OriginalFormatBox*>(_ZN3WTF10fastMallocEm(sizeof(OriginalFormatBox)));
    _ZN7WebCore20ISOOriginalFormatBoxC1ERKS0_(heap, *source);
    _ZN7WebCore20ISOOriginalFormatBoxD0Ev(heap);
    CutGuest<OriginalFormatBox> cut;
    std::uint32_t offset = 0;
    Require(RefusesGuest([&] { _ZN7WebCore20ISOOriginalFormatBoxC1Ev(cut.Get()); }));
    Require(RefusesGuest([&] { _ZN7WebCore20ISOOriginalFormatBoxaSERKS0_(source, *cut); }));
    Require(RefusesGuest([&] { _ZN7WebCore20ISOOriginalFormatBox5parseERN3JSC8DataViewERj(cut.Get(), view.data, offset); }));
    Require(cut.IsUntouched() && !offset && Same(source->box.extendedType, "xyz"));
    CutGuest<OriginalFormatBox> shortBox(*source);
    Require(RefusesGuest([&] { _ZN7WebCore6ISOBox4readERN3JSC8DataViewERj(&shortBox.Get()->box, view.data, offset); }) && !offset);
    _ZN7WebCore20ISOOriginalFormatBoxD1Ev(source);
}

static void TestParse() {
    Storage<FullBox> storage;
    FullBox* const box = storage.Get();
    _ZN7WebCore10ISOFullBoxC2Ev(box);
    View view("??" + BoxBytes("tfdt", BigEndian(0x02000005, 4) + "...", 1000));
    std::uint32_t offset = 2;
    Require(_ZN7WebCore10ISOFullBox5parseERN3JSC8DataViewERj(box, view.data, offset));
    Require(offset == 14 && box->box.size == 1015 && box->version == 2 && box->flags == 5);
    offset = 2;
    Require(_ZN7WebCore6ISOBox5parseERN3JSC8DataViewERj(&box->box, view.data, offset) && offset == 10);
    offset = 12;
    Require(!_ZN7WebCore6ISOBox5parseERN3JSC8DataViewERj(&box->box, view.data, offset) && offset == 16);

    PeekResult peeked{};
    Require(_ZN7WebCore6ISOBox7peekBoxERN3JSC8DataViewEj(&peeked, view.data, 2) == &peeked);
    Require(peeked.engaged && peeked.boxType == 0x74666474 && peeked.size == 1015);
    _ZN7WebCore6ISOBox7peekBoxERN3JSC8DataViewEj(&peeked, view.data, 10);
    Require(!peeked.engaged);
    View toEnd("??" + BigEndian(0, 4) + "free");
    _ZN7WebCore6ISOBox7peekBoxERN3JSC8DataViewEj(&peeked, toEnd.data, 2);
    Require(peeked.engaged && peeked.size == 10);
    View large(BigEndian(1, 4) + "mdat" + BigEndian(0x123456789AULL, 8));
    _ZN7WebCore6ISOBox7peekBoxERN3JSC8DataViewEj(&peeked, large.data, 0);
    Require(peeked.engaged && peeked.size == 0x123456789AULL);
    for (const std::uint32_t start : {0U, 100U}) Require(Throws([&] { _ZN7WebCore6ISOBox7peekBoxERN3JSC8DataViewEj(nullptr, large.data, start); }));

    Storage<FullBox> other;
    _ZN7WebCore10ISOFullBoxC1Ev(other.Get());
    other.Get()->box.extendedType = ByteVector(4);
    other.Get()->box.extendedType.size = 2;
    std::memcpy(other.Get()->box.extendedType.buffer, "ab", 2);
    const auto* const buffer = other.Get()->box.extendedType.buffer;
    box->box.extendedType = ByteVector(3);
    box->box.extendedType.size = 3;
    std::memcpy(box->box.extendedType.buffer, "xyz", 3);
    Require(&_ZN7WebCore10ISOFullBoxaSERKS0_(other.Get(), *box) == other.Get());
    Require(other.Get()->version == 2 && other.Get()->flags == 5 && other.Get()->box.extendedType.buffer == buffer && Same(other.Get()->box.extendedType, "xyz"));
    Require(&_ZN7WebCore10ISOFullBoxaSERKS0_(box, *box) == box && Same(box->box.extendedType, "xyz"));
    _ZN7WebCore10ISOFullBoxD2Ev(other.Get());
    _ZN7WebCore10ISOFullBoxD1Ev(box);
}

static void TestWebVTTCue() {
    const MediaTime start(90, 30, 1);
    const MediaTime duration(5, 1, 1);
    Storage<WebVTTCue> storage;
    WebVTTCue* const cue = storage.Get();
    _ZN7WebCore12ISOWebVTTCueC1ERKN3WTF9MediaTimeES4_(cue, start, duration);
    Require(storage.IsTailUntouched() && cue->presentationTime.m_timeValue == 90 && cue->duration.m_timeValue == 5 && !cue->identifier.impl);

    const std::string content = BoxBytes("vsid", "source") + BoxBytes("iden", "cue 1") + BoxBytes("ctim", "00:01.000") + BoxBytes("xxxx", "skipped") + BoxBytes("sttg", "") + BoxBytes("payl", "text");
    View view(BoxBytes("vttc", content) + BoxBytes("vttc", ""));
    std::uint32_t offset = 0;
    Require(_ZN7WebCore6ISOBox4readERN3JSC8DataViewERj(&cue->box, view.data, offset) && offset == view.bytes.size() - 8 && cue->box.size == offset);
    Require(Same(cue->sourceID, "source") && Same(cue->identifier, "cue 1") && Same(cue->originalStartTime, "00:01.000") && Same(cue->settings, "") && Same(cue->cueText, "text"));

    View broken(BoxBytes("vttc", BoxBytes("payl", "new") + BoxBytes("iden", "lost", 1)));
    offset = 0;
    Require(_ZN7WebCore12ISOWebVTTCue5parseERN3JSC8DataViewERj(cue, broken.data, offset) && offset == 19 && Same(cue->cueText, "new") && Same(cue->identifier, "cue 1"));
    View invalid(BoxBytes("vttc", BoxBytes("payl", "\xFF")));
    offset = 0;
    Require(ParseVirtually(cue, &invalid.data, offset) && offset == 17 && !cue->cueText.impl);

    Storage<WebVTTCue> copyStorage;
    WebVTTCue* const copy = copyStorage.Get();
    _ZN7WebCore12ISOWebVTTCueC1ERKS0_(copy, *cue);
    Require(copyStorage.IsTailUntouched() && copy->box.vtable == cue->box.vtable && copy->sourceID.impl == cue->sourceID.impl && cue->sourceID.impl->refCount == 4);
    Require(copy->presentationTime.m_timeValue == 90 && copy->box.size == cue->box.size);

    MediaTime movedStart(1, 2, 1);
    MediaTime movedDuration(3, 4, 1);
    String source = cue->sourceID;
    String identifier = cue->identifier;
    String original;
    String settings = cue->settings;
    String text = cue->originalStartTime;
    Storage<WebVTTCue> movedStorage;
    WebVTTCue* const moved = movedStorage.Get();
    _ZN7WebCore12ISOWebVTTCueC1EON3WTF9MediaTimeES3_ONS1_6StringES5_S5_S5_S5_(moved, std::move(movedStart), std::move(movedDuration), std::move(identifier), std::move(text),
        std::move(settings), std::move(source), std::move(original));
    Require(movedStorage.IsTailUntouched() && !source.impl && !identifier.impl && !settings.impl && !text.impl && !moved->box.size);
    Require(moved->presentationTime.m_timeScale == 2 && moved->duration.m_timeScale == 4 && Same(moved->sourceID, "source") && Same(moved->identifier, "cue 1"));
    Require(!moved->originalStartTime.impl && Same(moved->settings, "") && Same(moved->cueText, "00:01.000"));

    Require(&_ZN7WebCore12ISOWebVTTCueaSERKS0_(copy, *moved) == copy);
    Require(copy->presentationTime.m_timeValue == 1 && copy->duration.m_timeValue == 3 && !copy->box.size && Same(copy->cueText, "00:01.000") && !copy->originalStartTime.impl);
    _ZN7WebCore12ISOWebVTTCueD2Ev(copy);
    _ZN7WebCore12ISOWebVTTCueD2Ev(moved);
    Require(cue->sourceID.impl->refCount == 2);

    auto* const allocated = static_cast<WebVTTCue*>(_ZN3WTF10fastMallocEm(sizeof(WebVTTCue)));
    _ZN7WebCore12ISOWebVTTCueC2ERKS0_(allocated, *cue);
    Require(cue->sourceID.impl->refCount == 4);
    _ZN7WebCore12ISOWebVTTCueD0Ev(allocated);
    Require(cue->sourceID.impl->refCount == 2);
    _ZN7WebCore12ISOWebVTTCueD2Ev(cue);
}

static void TestReadOfVersion(std::uint32_t version) {
    ProgramSdkVersion::Set(version);
    const bool isLimited = ProgramWebKitVersion() == WebKitVersion::V616;
    Storage<Box> storage;
    Box* const box = storage.Get();
    _ZN7WebCore6ISOBoxC1Ev(box);
    View view("??" + BoxBytes("abcd", "12345", 100));
    std::uint32_t offset = 2;
    Require(_ZN7WebCore6ISOBox4readERN3JSC8DataViewERj(box, view.data, offset) && box->size == (isLimited ? 13 : 113) && offset == 2 + box->size);
    View toEnd("??" + BigEndian(0, 4) + "free");
    offset = 2;
    Require(_ZN7WebCore6ISOBox5parseERN3JSC8DataViewERj(box, toEnd.data, offset) && offset == 10 && box->size == (isLimited ? 8 : 10));
    toEnd.SetLength(9);
    offset = 2;
    Require(!_ZN7WebCore6ISOBox5parseERN3JSC8DataViewERj(box, toEnd.data, offset) && offset == 6);
    _ZN7WebCore6ISOBoxD1Ev(box);
}

static void TestShortStringBox(std::uint32_t version) {
    ProgramSdkVersion::Set(version);
    Storage<WebVTTCue> storage;
    WebVTTCue* const cue = storage.Get();
    const MediaTime time(90, 30, 1);
    _ZN7WebCore12ISOWebVTTCueC1ERKN3WTF9MediaTimeES4_(cue, time, time);
    View view(BoxBytes("vttc", BoxBytes("payl", "new") + BoxBytes("iden", "", -3) + BoxBytes("sttg", "lost")));
    std::uint32_t offset = 0;
    const auto parse = [&] { return _ZN7WebCore12ISOWebVTTCue5parseERN3JSC8DataViewERj(cue, view.data, offset); };
    if (ProgramWebKitVersion() == WebKitVersion::V616) Require(parse());
    else Require(Throws(parse));
    Require(offset == 19 && Same(cue->cueText, "new") && !cue->identifier.impl && !cue->settings.impl);
    _ZN7WebCore12ISOWebVTTCueD2Ev(cue);
}

static void TestPeekBefore6() {
    ProgramSdkVersion::Set(0x05000000);
    alignas(8) unsigned char result[25];
    std::memset(result, 0xA5, sizeof(result));
    View view(BoxBytes("tfdt", "1234"));
    Require(_ZN7WebCore6ISOBox7peekBoxERN3JSC8DataViewEj(result, view.data, 0) == result);
    std::uint64_t size;
    std::memcpy(&size, result + 16, sizeof(size));
    Require(result[0] == 1 && !std::memcmp(result + 8, "tdft", 4) && size == 12 && result[24] == 0xA5);
    _ZN7WebCore6ISOBox7peekBoxERN3JSC8DataViewEj(result, view.data, 6);
    Require(!result[0]);
}

static void TestCueBefore6() {
    ProgramSdkVersion::Set(0x05000000);
    View view(BoxBytes("vttc", BoxBytes("vsid", "1") + BoxBytes("iden", "2") + BoxBytes("ctim", "3") + BoxBytes("sttg", "4") + BoxBytes("payl", "5")));
    Storage<WebVTTCue> storage;
    WebVTTCue* const cue = storage.Get();
    const MediaTime time(90, 30, 1);
    _ZN7WebCore12ISOWebVTTCueC1ERKN3WTF9MediaTimeES4_(cue, time, time);
    std::uint32_t offset = 0;
    Require(_ZN7WebCore12ISOWebVTTCue5parseERN3JSC8DataViewERj(cue, view.data, offset));
    for (const auto construct : {&_ZN7WebCore12ISOWebVTTCueC1EON3WTF9MediaTimeES3_ONS1_6StringES5_S5_S5_S5_, &_ZN7WebCore12ISOWebVTTCueC2EON3WTF9MediaTimeES3_ONS1_6StringES5_S5_S5_S5_}) {
        String values[5]{cue->sourceID, cue->identifier, cue->originalStartTime, cue->settings, cue->cueText};
        MediaTime start = time;
        MediaTime duration = time;
        Storage<WebVTTCue> movedStorage;
        WebVTTCue* const moved = movedStorage.Get();
        construct(moved, std::move(start), std::move(duration), std::move(values[0]), std::move(values[1]), std::move(values[2]), std::move(values[3]), std::move(values[4]));
        Require(Same(moved->sourceID, "1") && Same(moved->identifier, "2") && Same(moved->originalStartTime, "3") && Same(moved->settings, "4") && Same(moved->cueText, "5"));
        _ZN7WebCore12ISOWebVTTCueD2Ev(moved);
    }
    _ZN7WebCore12ISOWebVTTCueD2Ev(cue);
}

static void TestResizableView() {
    ProgramSdkVersion::Set(0x09000000);
    View view(BoxBytes("free", ""));
    view.storage[6] = 1;
    PeekResult peeked{};
    Require(Throws([&] { _ZN7WebCore6ISOBox7peekBoxERN3JSC8DataViewEj(&peeked, view.data, 0); }));
}

static void TestUnreachableViews(std::uint32_t version) {
    ProgramSdkVersion::Set(version);
    struct Raw {
        unsigned char bytes[40];
    };
    struct Raw613 {
        unsigned char bytes[48];
    };
    Storage<Box> storage;
    Box* const box = storage.Get();
    _ZN7WebCore6ISOBoxC1Ev(box);
    View view(BoxBytes("abcd", "12345"));
    PeekResult peeked{};
    std::uint32_t offset = 0;
    const auto refuses = [&](DataView& data, std::uint32_t& position) {
        Require(RefusesGuest([&] { _ZN7WebCore6ISOBox4readERN3JSC8DataViewERj(box, data, position); }));
        Require(RefusesGuest([&] { _ZN7WebCore6ISOBox5parseERN3JSC8DataViewERj(box, data, position); }));
        Require(RefusesGuest([&] { ParseVirtually(box, &data, position); }) && !offset && !box->size);
    };
    const auto refusesView = [&]<typename TRaw>(const TRaw& raw) {
        CutGuest<TRaw> cut(raw);
        auto& data = reinterpret_cast<DataView&>(*cut);
        refuses(data, offset);
        Require(RefusesGuest([&] { _ZN7WebCore6ISOBox4readERN3JSC8DataViewE(box, data); }));
        Require(RefusesGuest([&] { _ZN7WebCore6ISOBox7peekBoxERN3JSC8DataViewEj(&peeked, data, 0); }) && !peeked.engaged);
    };
    if (ProgramWebKitVersion() == WebKitVersion::V613) refusesView(reinterpret_cast<const Raw613&>(view.storage));
    else refusesView(reinterpret_cast<const Raw&>(view.storage));
    for (const auto read : {&_ZN7WebCore6ISOBox4readERN3JSC8DataViewERj, &_ZN7WebCore6ISOBox5parseERN3JSC8DataViewERj}) {
        const auto readPointers = reinterpret_cast<bool (APS5_VABI*)(Box*, DataView*, std::uint32_t*)>(read);
        Require(RefusesGuest([&] { readPointers(box, nullptr, &offset); }) && RefusesGuest([&] { readPointers(box, &view.data, nullptr); }));
    }
    CutGuest<std::uint32_t> cutOffset(0);
    refuses(view.data, *cutOffset);
    GuestPages pages;
    auto* const lockedOffset = reinterpret_cast<std::uint32_t*>(pages.LastBytes(4));
    *lockedOffset = 0;
    pages.MakeReadOnly();
    refuses(view.data, *lockedOffset);
    _ZN7WebCore6ISOBoxD1Ev(box);

    Storage<WebVTTCue> cueStorage;
    WebVTTCue* const cue = cueStorage.Get();
    const MediaTime time(90, 30, 1);
    _ZN7WebCore12ISOWebVTTCueC1ERKN3WTF9MediaTimeES4_(cue, time, time);
    Require(RefusesGuest([&] { _ZN7WebCore12ISOWebVTTCue5parseERN3JSC8DataViewERj(cue, view.data, *cutOffset); }));
    const std::string content = BoxBytes("vttc", BoxBytes("payl", "text"));
    for (const std::size_t reachable : {content.size(), content.size() - 1, std::size_t{12}, std::size_t{7}}) {
        GuestPages data;
        View placed(content);
        unsigned char* const bytes = data.LastBytes(reachable);
        std::memcpy(bytes, content.data(), reachable);
        std::memcpy(placed.storage + (ProgramWebKitVersion() == WebKitVersion::V613 ? 32 : 24), &bytes, sizeof(bytes));
        offset = 0;
        const auto parse = [&] { return _ZN7WebCore12ISOWebVTTCue5parseERN3JSC8DataViewERj(cue, placed.data, offset); };
        Require(reachable == content.size() ? parse() && Same(cue->cueText, "text") : RefusesGuest(parse));
    }
    _ZN7WebCore12ISOWebVTTCueD2Ev(cue);
}

static void TestUnreachableObjects() {
    ProgramSdkVersion::Set(0x08000000);
    Storage<FullBox> storage;
    FullBox* const full = storage.Get();
    Box* const box = &full->box;
    _ZN7WebCore10ISOFullBoxC1Ev(full);
    CutGuest<Box> cutBox;
    CutGuest<FullBox> cutFull;
    for (const auto construct : {&_ZN7WebCore6ISOBoxC1Ev, &_ZN7WebCore6ISOBoxC2Ev, &_ZN7WebCore6ISOBoxD0Ev, &_ZN7WebCore6ISOBoxD1Ev, &_ZN7WebCore6ISOBoxD2Ev}) Require(RefusesGuest([&] { construct(cutBox.Get()); }));
    for (const auto copy : {&_ZN7WebCore6ISOBoxC1ERKS0_, &_ZN7WebCore6ISOBoxC2ERKS0_}) Require(RefusesGuest([&] { copy(cutBox.Get(), *box); }) && RefusesGuest([&] { copy(box, *cutBox); }));
    for (const auto construct : {&_ZN7WebCore10ISOFullBoxC1Ev, &_ZN7WebCore10ISOFullBoxC2Ev, &_ZN7WebCore10ISOFullBoxD0Ev, &_ZN7WebCore10ISOFullBoxD1Ev, &_ZN7WebCore10ISOFullBoxD2Ev}) Require(RefusesGuest([&] { construct(cutFull.Get()); }));
    for (const auto copy : {&_ZN7WebCore10ISOFullBoxC1ERKS0_, &_ZN7WebCore10ISOFullBoxC2ERKS0_}) Require(RefusesGuest([&] { copy(cutFull.Get(), *full); }) && RefusesGuest([&] { copy(full, *cutFull); }));
    Require(RefusesGuest([&] { _ZN7WebCore10ISOFullBoxaSERKS0_(cutFull.Get(), *full); }) && RefusesGuest([&] { _ZN7WebCore10ISOFullBoxaSERKS0_(full, *cutFull); }));
    Require(cutBox.IsUntouched() && cutFull.IsUntouched());

    const MediaTime time(90, 30, 1);
    Storage<WebVTTCue> cueStorage;
    WebVTTCue* const cue = cueStorage.Get();
    CutGuest<WebVTTCue> cutCue;
    CutGuest<MediaTime> cutTime(time);
    for (const auto construct : {&_ZN7WebCore12ISOWebVTTCueC1ERKN3WTF9MediaTimeES4_, &_ZN7WebCore12ISOWebVTTCueC2ERKN3WTF9MediaTimeES4_}) {
        Require(RefusesGuest([&] { construct(cutCue.Get(), time, time); }) && RefusesGuest([&] { construct(cue, *cutTime, time); }) && RefusesGuest([&] { construct(cue, time, *cutTime); }));
    }
    _ZN7WebCore12ISOWebVTTCueC1ERKN3WTF9MediaTimeES4_(cue, time, time);
    View view(BoxBytes("vttc", BoxBytes("payl", "text")));
    std::uint32_t offset = 0;
    Require(_ZN7WebCore12ISOWebVTTCue5parseERN3JSC8DataViewERj(cue, view.data, offset));
    for (const auto copy : {&_ZN7WebCore12ISOWebVTTCueC1ERKS0_, &_ZN7WebCore12ISOWebVTTCueC2ERKS0_}) Require(RefusesGuest([&] { copy(cutCue.Get(), *cue); }) && RefusesGuest([&] { copy(cue, *cutCue); }));
    Require(RefusesGuest([&] { _ZN7WebCore12ISOWebVTTCueaSERKS0_(cutCue.Get(), *cue); }) && RefusesGuest([&] { _ZN7WebCore12ISOWebVTTCueaSERKS0_(cue, *cutCue); }));
    for (const auto destroy : {&_ZN7WebCore12ISOWebVTTCueD0Ev, &_ZN7WebCore12ISOWebVTTCueD2Ev}) Require(RefusesGuest([&] { destroy(cutCue.Get()); }));
    for (const auto construct : {&_ZN7WebCore12ISOWebVTTCueC1EON3WTF9MediaTimeES3_ONS1_6StringES5_S5_S5_S5_, &_ZN7WebCore12ISOWebVTTCueC2EON3WTF9MediaTimeES3_ONS1_6StringES5_S5_S5_S5_}) {
        MediaTime start = time;
        Storage<WebVTTCue> other;
        for (int i = 0; i < 6; ++i) {
            String values[5]{cue->cueText, cue->cueText, cue->cueText, cue->cueText, cue->cueText};
            CutGuest<String> cutString;
            const auto value = [&](int position) -> String&& { return std::move(position == i ? *cutString : values[position]); };
            const auto call = [&] { construct(i < 5 ? other.Get() : cutCue.Get(), std::move(start), std::move(start), value(0), value(1), value(2), value(3), value(4)); };
            Require(RefusesGuest(call) && cutString.IsUntouched() && cue->cueText.impl->refCount == 12);
        }
        String value;
        const auto call = [&] { construct(other.Get(), std::move(*cutTime), std::move(start), std::move(value), std::move(value), std::move(value), std::move(value), std::move(value)); };
        Require(RefusesGuest(call));
    }
    Require(cutCue.IsUntouched() && Same(cue->cueText, "text"));
    _ZN7WebCore12ISOWebVTTCueD2Ev(cue);
    _ZN7WebCore10ISOFullBoxD1Ev(full);
}

int main() {
    ProgramSdkVersion::Set(0x08000000);
    TestBox();
    TestFullBox();
    TestOriginalFormatCopies();
    TestParse();
    TestWebVTTCue();
    for (const std::uint32_t version : {0x05000000U, 0x08000000U, 0x09000000U}) {
        TestReadOfVersion(version);
        TestOriginalFormat(version);
        TestShortStringBox(version);
        TestUnreachableViews(version);
    }
    TestPeekBefore6();
    TestCueBefore6();
    TestResizableView();
    TestUnreachableObjects();
    return 0;
}
