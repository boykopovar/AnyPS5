#include "prx/libSceLibcInternal/include/ErrExports.hpp"
#include "prx/libSceLibcInternal/libSceLibcInternal.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestErrno.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "tests/CommandLineArgument.hpp"
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

extern "C" {
extern GuestLocale::Implementation* _ZSt21_sceLibcClassicLocale_nid_postfix;
extern std::int32_t _ZNSt6locale2id7_Id_cntE_nid_postfix;
extern std::uint64_t _ZNSt8numpunctIcE2idE_nid_postfix;
extern std::uint64_t _ZNSt8numpunctIwE2idE_nid_postfix;
extern std::uint64_t _ZNSt5ctypeIwE2idE_nid_postfix;
extern std::uint64_t _ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE2idE_nid_postfix;
}

namespace {

constexpr std::int32_t EofBit = 0x1;
constexpr std::int32_t FailBit = 0x2;
constexpr std::int32_t DecFlag = 0x10;
constexpr std::int32_t OctFlag = 0x20;
constexpr std::int32_t HexFlag = 0x40;
constexpr std::int32_t BoolAlphaFlag = 0x8000;
constexpr std::int32_t ShowBaseFlag = 0x80;
constexpr std::int32_t UppercaseFlag = 0x200;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "num_get do_get: %s\n", message);
    std::exit(1);
}

void* APS5_VABI TestAllocate(std::size_t size) { return std::malloc(size); }
void APS5_VABI TestFree(void* pointer) { std::free(pointer); }
void* APS5_VABI TestCalloc(std::size_t count, std::size_t size) { return std::calloc(count, size); }
void* APS5_VABI TestReallocate(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
void* APS5_VABI TestAlign(std::size_t, std::size_t size) { return std::malloc(size); }
void* APS5_VABI TestRealign(void* pointer, std::size_t size, std::size_t) { return std::realloc(pointer, size); }
int APS5_VABI TestPosixAlign(void** pointer, std::size_t, std::size_t size) {
    *pointer = std::malloc(size);
    return *pointer ? 0 : 12;
}

#ifdef _WIN32
HMODULE g_library = nullptr;
#else
void* g_library = nullptr;
#endif

template<typename TFunction>
TFunction Symbol(const std::string& name) {
#ifdef _WIN32
    auto* address = reinterpret_cast<void*>(GetProcAddress(g_library, name.c_str()));
#else
    void* address = dlsym(g_library, name.c_str());
#endif
    Require(address != nullptr, "missing export");
    return reinterpret_cast<TFunction>(address);
}

template<typename TFunction>
TFunction Export(const char* nid) {
    return Symbol<TFunction>(std::string(nid) + "_nid_no_patch_cut");
}

template<typename TValue>
using NumGetExport = GuestLocale::InputIterator (APS5_VABI*)(const GuestLocale::Facet*, GuestLocale::InputIterator, GuestLocale::InputIterator, GuestLocale::IosBase*, std::int32_t*, TValue*);

struct GuestStreambufVtable {
    void* destroy;
    void* deleteObject;
    void* lock;
    void* unlock;
    void* overflow;
    void* pbackfail;
    void* showmanyc;
    int (APS5_VABI *underflow)(GuestLocale::Streambuf* self);
    int (APS5_VABI *uflow)(GuestLocale::Streambuf* self);
};

struct CharTestStreambuf {
    GuestLocale::Streambuf base;
    std::string storage;
    const char* data;
    std::size_t size;
    std::size_t pos;
    char* gnext;
    char* gend;
    bool useBuffer;
};

int APS5_VABI CharUnderflow(GuestLocale::Streambuf* self) {
    auto* sb = reinterpret_cast<CharTestStreambuf*>(self);
    if (sb->useBuffer || sb->pos >= sb->size) return -1;
    return static_cast<unsigned char>(sb->data[sb->pos]);
}

int APS5_VABI CharUflow(GuestLocale::Streambuf* self) {
    auto* sb = reinterpret_cast<CharTestStreambuf*>(self);
    if (sb->useBuffer || sb->pos >= sb->size) return -1;
    return static_cast<unsigned char>(sb->data[sb->pos++]);
}

const GuestStreambufVtable g_charStreambufVtable{nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, CharUnderflow, CharUflow};

CharTestStreambuf MakeCharStreambuf(std::string input, bool buffered) {
    CharTestStreambuf sb{};
    sb.base.vtable = reinterpret_cast<const GuestLocale::StreambufVtable*>(&g_charStreambufVtable);
    sb.storage = std::move(input);
    sb.pos = 0;
    sb.useBuffer = buffered;
    return sb;
}

void AttachCharStreambuf(CharTestStreambuf& sb) {
    sb.data = sb.storage.data();
    sb.size = sb.storage.size();
    if (sb.useBuffer) {
        sb.gnext = const_cast<char*>(sb.data);
        sb.gend = const_cast<char*>(sb.data + sb.size);
    }
    sb.base.reserved[6] = &sb.gnext;
    sb.base.reservedCounts[2] = &sb.gend;
}

struct WideTestStreambuf {
    GuestLocale::Streambuf base;
    std::u16string storage;
    const std::uint16_t* data;
    std::size_t size;
    std::size_t pos;
    char* gnext;
    char* gend;
    bool useBuffer;
};

int APS5_VABI WideUnderflow(GuestLocale::Streambuf* self) {
    auto* sb = reinterpret_cast<WideTestStreambuf*>(self);
    if (sb->useBuffer || sb->pos >= sb->size) return -1;
    return static_cast<int>(sb->data[sb->pos]);
}

int APS5_VABI WideUflow(GuestLocale::Streambuf* self) {
    auto* sb = reinterpret_cast<WideTestStreambuf*>(self);
    if (sb->useBuffer || sb->pos >= sb->size) return -1;
    return static_cast<int>(sb->data[sb->pos++]);
}

const GuestStreambufVtable g_wideStreambufVtable{nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, WideUnderflow, WideUflow};

WideTestStreambuf MakeWideStreambuf(std::u16string input, bool buffered) {
    WideTestStreambuf sb{};
    sb.base.vtable = reinterpret_cast<const GuestLocale::StreambufVtable*>(&g_wideStreambufVtable);
    sb.storage = std::move(input);
    sb.pos = 0;
    sb.useBuffer = buffered;
    return sb;
}

void AttachWideStreambuf(WideTestStreambuf& sb) {
    sb.data = reinterpret_cast<const std::uint16_t*>(sb.storage.data());
    sb.size = sb.storage.size();
    if (sb.useBuffer) {
        sb.gnext = reinterpret_cast<char*>(const_cast<char16_t*>(sb.storage.data()));
        sb.gend = reinterpret_cast<char*>(const_cast<char16_t*>(sb.storage.data() + sb.size));
    }
    sb.base.reserved[6] = &sb.gnext;
    sb.base.reservedCounts[2] = &sb.gend;
}

struct ChunkedCharStreambuf {
    GuestLocale::Streambuf base;
    const char* part1;
    std::size_t len1;
    const char* part2;
    std::size_t len2;
    char* gnext;
    char* gend;
    int stage;
};

int APS5_VABI ChunkedUnderflow(GuestLocale::Streambuf* self) {
    auto* sb = reinterpret_cast<ChunkedCharStreambuf*>(self);
    if (sb->stage == 0 && sb->len2 > 0) {
        sb->gnext = const_cast<char*>(sb->part2);
        sb->gend = const_cast<char*>(sb->part2 + sb->len2);
        sb->stage = 1;
        return static_cast<unsigned char>(sb->gnext[0]);
    }
    return -1;
}

int APS5_VABI ChunkedUflow(GuestLocale::Streambuf* self) {
    const int ch = ChunkedUnderflow(self);
    if (ch == -1) return -1;
    auto* sb = reinterpret_cast<ChunkedCharStreambuf*>(self);
    ++sb->gnext;
    return ch;
}

const GuestStreambufVtable g_chunkedStreambufVtable{nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, ChunkedUnderflow, ChunkedUflow};

GuestLocale::InputIterator BeginIterator(GuestLocale::Streambuf* sb) {
    GuestLocale::InputIterator it{};
    it.words[0] = reinterpret_cast<std::uintptr_t>(sb);
    return it;
}

GuestLocale::InputIterator EndIterator() {
    GuestLocale::InputIterator it{};
    it.words[1] = 1;
    return it;
}

template<typename TChar>
struct IteratorView {
    GuestLocale::Streambuf* buffer;
    bool got;
    TChar value;
};

template<typename TChar>
IteratorView<TChar> ViewOf(GuestLocale::InputIterator it) {
    IteratorView<TChar> view{};
    std::memcpy(&view, &it, sizeof(view));
    return view;
}

void APS5_VABI TestFacetNop(GuestLocale::Facet*) {}
GuestLocale::Facet* APS5_VABI TestFacetRelease(GuestLocale::Facet*) { return nullptr; }
const GuestLocale::FacetVtable g_testFacetVtable{TestFacetNop, TestFacetNop, TestFacetNop, TestFacetRelease};

struct CustomCharNumpunct {
    GuestLocale::NumpunctFacet base;
};

char APS5_VABI CustomCharDecimal(const GuestLocale::NumpunctFacet* self) { return self->decimalPoint; }
char APS5_VABI CustomCharThousands(const GuestLocale::NumpunctFacet* self) { return self->thousandsSep; }
GuestLocale::String* APS5_VABI CustomCharString(GuestLocale::String* result, const char* text) {
    return LibcAssignCString_nid_no_patch(result, text);
}
GuestLocale::String* APS5_VABI CustomCharGrouping(GuestLocale::String* result, const GuestLocale::NumpunctFacet* self) {
    return CustomCharString(result, self->grouping);
}
GuestLocale::String* APS5_VABI CustomCharFalsename(GuestLocale::String* result, const GuestLocale::NumpunctFacet* self) {
    return CustomCharString(result, self->falsename);
}
GuestLocale::String* APS5_VABI CustomCharTruename(GuestLocale::String* result, const GuestLocale::NumpunctFacet* self) {
    return CustomCharString(result, self->truename);
}

const GuestLocale::NumpunctVtable g_customCharNumpunctVtable{
    g_testFacetVtable, CustomCharDecimal, CustomCharThousands, CustomCharGrouping, CustomCharFalsename, CustomCharTruename};

struct CustomWideNumpunct {
    GuestLocale::WideNumpunctFacet base;
};

std::uint16_t APS5_VABI CustomWideDecimal(const GuestLocale::WideNumpunctFacet* self) { return self->decimalPoint; }
std::uint16_t APS5_VABI CustomWideThousands(const GuestLocale::WideNumpunctFacet* self) { return self->thousandsSep; }
GuestLocale::String* APS5_VABI CustomWideGrouping(GuestLocale::String* result, const GuestLocale::WideNumpunctFacet* self) {
    return LibcAssignCString_nid_no_patch(result, self->grouping);
}
GuestLocale::String* APS5_VABI CustomWideFalsename(GuestLocale::String* result, const GuestLocale::WideNumpunctFacet* self) {
    return LibcAssignWideCString_nid_no_patch(result, self->falsename);
}
GuestLocale::String* APS5_VABI CustomWideTruename(GuestLocale::String* result, const GuestLocale::WideNumpunctFacet* self) {
    return LibcAssignWideCString_nid_no_patch(result, self->truename);
}

const GuestLocale::WideNumpunctVtable g_customWideNumpunctVtable{
    g_testFacetVtable, CustomWideDecimal, CustomWideThousands, CustomWideGrouping, CustomWideFalsename, CustomWideTruename};

std::uint16_t APS5_VABI CustomWideCtypeWiden(const GuestLocale::Facet*, char ch) {
    return static_cast<std::uint16_t>(0x4000u + static_cast<unsigned char>(ch));
}

const char* APS5_VABI CustomWideCtypeWidenRange(const GuestLocale::Facet*, const char* first, const char* last, std::uint16_t* dest) {
    for (; first != last; ++first, ++dest) *dest = static_cast<std::uint16_t>(0x4000u + static_cast<unsigned char>(*first));
    return first;
}

GuestLocale::IosBase MakeIos(std::int32_t flags, GuestLocale::Implementation** locale) {
    GuestLocale::IosBase ios{};
    ios.flags = flags;
    ios.locale = locale;
    return ios;
}

template<typename TValue, typename TFn>
GuestLocale::InputIterator RunCharGet(TFn fn, const std::string& text, std::int32_t flags, GuestLocale::Implementation** locale, std::int32_t& state, TValue& value, bool buffered = true, const GuestLocale::Facet* facet = nullptr) {
    auto sb = MakeCharStreambuf(text, buffered);
    AttachCharStreambuf(sb);
    auto ios = MakeIos(flags, locale);
    GuestLocale::Facet dummy{};
    return fn(facet != nullptr ? facet : &dummy, BeginIterator(&sb.base), EndIterator(), &ios, &state, &value);
}

template<typename TValue, typename TFn>
GuestLocale::InputIterator RunWideGet(TFn fn, const std::u16string& text, std::int32_t flags, GuestLocale::Implementation** locale, std::int32_t& state, TValue& value, bool buffered = true, const GuestLocale::Facet* facet = nullptr) {
    auto sb = MakeWideStreambuf(text, buffered);
    AttachWideStreambuf(sb);
    auto ios = MakeIos(flags, locale);
    GuestLocale::Facet dummy{};
    return fn(facet != nullptr ? facet : &dummy, BeginIterator(&sb.base), EndIterator(), &ios, &state, &value);
}

void CheckCharIntegers() {
    auto* const classic = &_ZSt21_sceLibcClassicLocale_nid_postfix;

    {
        std::int32_t state = 0;
        std::uint16_t val = 99;
        auto it = RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERt_nid_postfix,
            "65535", DecFlag, classic, state, val, true);
        Require(val == 65535 && state == EofBit && ViewOf<char>(it).buffer == nullptr, "ushort max buffered");

        state = 0;
        val = 99;
        it = RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERt_nid_postfix,
            "65535", DecFlag, classic, state, val, false);
        Require(val == 65535 && state == EofBit && ViewOf<char>(it).buffer == nullptr, "ushort max unbuffered");

        state = 0;
        val = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERt_nid_postfix,
            "-1", DecFlag, classic, state, val);
        Require(val == 65535 && state == EofBit, "ushort negative -1");

        state = 0;
        val = 123;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERt_nid_postfix,
            "65536", DecFlag, classic, state, val);
        Require(val == 65535 && state == (FailBit | EofBit), "ushort overflow");

        state = 0;
        val = 123;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERt_nid_postfix,
            "-65536", DecFlag, classic, state, val);
        Require(val == 65535 && state == (FailBit | EofBit), "ushort negative overflow");

        state = 0;
        val = 77;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERt_nid_postfix,
            "", DecFlag, classic, state, val);
        Require(val == 0 && state == (FailBit | EofBit), "ushort empty");
    }

    {
        std::int32_t state = 0;
        std::uint32_t val = 0;
        auto it = RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERj_nid_postfix,
            "0xdeadbeefZ", 0, classic, state, val);
        Require(val == 0xdeadbeefu && state == 0 && ViewOf<char>(it).buffer != nullptr && ViewOf<char>(it).value == 'Z', "uint auto hex prefix stops at Z");

        state = 0;
        val = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERj_nid_postfix,
            "4294967296", DecFlag, classic, state, val);
        Require(val == std::numeric_limits<std::uint32_t>::max() && state == (FailBit | EofBit), "uint 32-bit overflow");

        state = 0;
        val = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERj_nid_postfix,
            "0777", 0, classic, state, val);
        Require(val == 0777u && state == EofBit, "uint auto octal");

        state = 0;
        val = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERj_nid_postfix,
            "ff", HexFlag, classic, state, val);
        Require(val == 0xffu && state == EofBit, "uint hex without 0x");

        state = 0;
        val = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERj_nid_postfix,
            "377", OctFlag, classic, state, val);
        Require(val == 0377u && state == EofBit, "uint oct");
    }

    {
        std::int32_t state = 0;
        std::int64_t val = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERl_nid_postfix,
            "9223372036854775807", DecFlag, classic, state, val);
        Require(val == std::numeric_limits<std::int64_t>::max() && state == EofBit, "long max 64-bit");

        state = 0;
        val = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERl_nid_postfix,
            "-9223372036854775808", DecFlag, classic, state, val);
        Require(val == std::numeric_limits<std::int64_t>::min() && state == EofBit, "long min 64-bit");

        state = 0;
        val = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERl_nid_postfix,
            "9223372036854775808", DecFlag, classic, state, val);
        Require(val == std::numeric_limits<std::int64_t>::max() && state == (FailBit | EofBit), "long overflow");

        state = 0;
        val = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERl_nid_postfix,
            "-9223372036854775809", DecFlag, classic, state, val);
        Require(val == std::numeric_limits<std::int64_t>::min() && state == (FailBit | EofBit), "long underflow");

        state = 0;
        val = 42;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERl_nid_postfix,
            "+", DecFlag, classic, state, val);
        Require(val == 0 && state == (FailBit | EofBit), "long bare sign");
    }

    {
        std::int32_t state = 0;
        std::uint64_t val = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERm_nid_postfix,
            "18446744073709551615", DecFlag, classic, state, val);
        Require(val == std::numeric_limits<std::uint64_t>::max() && state == EofBit, "ulong max");

        state = 0;
        val = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERm_nid_postfix,
            "18446744073709551616", DecFlag, classic, state, val);
        Require(val == std::numeric_limits<std::uint64_t>::max() && state == (FailBit | EofBit), "ulong overflow");
    }

    {
        std::int32_t state = 0;
        std::int64_t val = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERx_nid_postfix,
            "+0x7fffffffffffffff", 0, classic, state, val);
        Require(val == std::numeric_limits<std::int64_t>::max() && state == EofBit, "llong auto +0x max");

        std::uint64_t uval = 0;
        state = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERy_nid_postfix,
            "0xffffffffffffffff", 0, classic, state, uval);
        Require(uval == std::numeric_limits<std::uint64_t>::max() && state == EofBit, "ullong auto 0x max");
    }

    {
        CustomCharNumpunct punct{{{&g_customCharNumpunctVtable.facet, 1, 0}, "\3", '.', ',', "false", "true"}};
        std::int32_t initState = 0;
        std::int64_t initVal = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERl_nid_postfix,
            "0", DecFlag, classic, initState, initVal);
        Require(_ZNSt8numpunctIcE2idE_nid_postfix != 0, "numpunct<char>::id initialized");

        std::vector<GuestLocale::Facet*> facets(_ZNSt8numpunctIcE2idE_nid_postfix + 1);
        facets[_ZNSt8numpunctIcE2idE_nid_postfix] = &punct.base.base;
        GuestLocale::Implementation customLoc{{nullptr, 1, 0}, facets.data(), facets.size(), 0, false, "C"};
        GuestLocale::Implementation* customPtr = &customLoc;

        std::int32_t state = 0;
        std::int64_t val = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERl_nid_postfix,
            "1,234,567", DecFlag, &customPtr, state, val);
        Require(val == 1234567 && state == EofBit, "valid char grouping");

        state = 0;
        val = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERl_nid_postfix,
            "1,23,456", DecFlag, &customPtr, state, val);
        Require(val == 123456 && state == (FailBit | EofBit), "bad char grouping sets failbit and keeps value");

        state = 0;
        val = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERl_nid_postfix,
            "1,,234", DecFlag, &customPtr, state, val);
        Require(val == 1234 && state == (FailBit | EofBit), "adjacent char separators fail");
    }

    {
        GuestLocale::Facet* pointerFacet = nullptr;
        const GuestLocale::Implementation* pointerLocale = *classic;
        Require(_ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix(
                    &pointerFacet, &pointerLocale)
                == 4
                && pointerFacet != nullptr
                && pointerFacet->vtable != nullptr,
            "num_get::get(pointer) obtains a callable facet");
        bool rejectedSlot = false;
        try {
            _ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix(
                reinterpret_cast<GuestLocale::Facet**>(std::uintptr_t{0x10}), &pointerLocale);
        } catch (const std::invalid_argument&) {
            rejectedSlot = true;
        }
        Require(rejectedSlot, "num_get::_Getcat rejects an unreadable facet slot");

        const auto getPointer = Export<NumGetExport<void*>>("my9ujasm6-0");
        std::int32_t state = 0;
        void* value = nullptr;
        auto result = RunCharGet(getPointer, "1f", DecFlag, classic, state, value, true, pointerFacet);
        Require(reinterpret_cast<std::uintptr_t>(value) == 0x1f && state == EofBit,
            "num_get::get(pointer) always parses hexadecimal");

        state = 0;
        value = nullptr;
        result = RunCharGet(getPointer, "0x1F ", 0, classic, state, value, true, pointerFacet);
        Require(reinterpret_cast<std::uintptr_t>(value) == 0x1f && state == 0
                && ViewOf<char>(result).buffer != nullptr && ViewOf<char>(result).value == ' ',
            "num_get::get(pointer) accepts a prefix and stops before trailing text");

        state = 0;
        value = reinterpret_cast<void*>(0x1234);
        RunCharGet(getPointer, "zz", HexFlag, classic, state, value, true, pointerFacet);
        Require(value == nullptr && state == FailBit,
            "num_get::get(pointer) rejects input without hexadecimal digits");

        state = 0;
        value = reinterpret_cast<void*>(0x1234);
        RunCharGet(getPointer, "0x", HexFlag, classic, state, value, true, pointerFacet);
        Require(value == nullptr && state == (FailBit | EofBit),
            "num_get::get(pointer) rejects a bare hexadecimal prefix");

        state = 0;
        value = reinterpret_cast<void*>(0x1234);
        RunCharGet(getPointer, "10000000000000000", HexFlag, classic, state, value, true, pointerFacet);
        Require(value == nullptr && state == (FailBit | EofBit),
            "num_get::get(pointer) rejects values above uintptr_t");

        const auto doGetPointer = Export<NumGetExport<void*>>("VKdXFE7ualw");
        state = 0;
        value = nullptr;
        result = RunCharGet(doGetPointer, "2a", DecFlag, classic, state, value);
        Require(reinterpret_cast<std::uintptr_t>(value) == 0x2a && state == EofBit,
            "num_get::do_get(pointer) is callable directly and parses hexadecimal");
    }
}

void CheckCharFloats() {
    auto* const classic = &_ZSt21_sceLibcClassicLocale_nid_postfix;

    {
        std::int32_t state = 0;
        float fval = 0.0f;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERf_nid_postfix,
            "1e10", 0, classic, state, fval);
        Require(fval == 1e10f && state == EofBit, "float 1e10");

        state = 0;
        fval = 0.0f;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERf_nid_postfix,
            ".5", 0, classic, state, fval);
        Require(fval == 0.5f && state == EofBit, "float .5");

        state = 0;
        fval = 1.0f;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERf_nid_postfix,
            "-0.0", 0, classic, state, fval);
        Require(fval == 0.0f && std::signbit(fval) && state == EofBit, "float -0.0 preserves signbit");

        state = 0;
        fval = 0.0f;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERf_nid_postfix,
            "1e50", 0, classic, state, fval);
        Require(std::isinf(fval) && fval > 0.0f && state == (FailBit | EofBit), "float overflow");

        state = 0;
        fval = 1.0f;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERf_nid_postfix,
            "1e-50", 0, classic, state, fval);
        Require(fval == 0.0f && state == (FailBit | EofBit), "float underflow");

        state = 0;
        fval = 5.0f;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERf_nid_postfix,
            "1e+", 0, classic, state, fval);
        Require(fval == 0.0f && state == (FailBit | EofBit), "float incomplete exponent");
    }

    {
        std::int32_t state = 0;
        double dval = 0.0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERd_nid_postfix,
            "0x1.8p2", 0, classic, state, dval);
        Require(dval == 6.0 && state == EofBit, "double hex float");

        state = 0;
        dval = 9.0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERd_nid_postfix,
            "0x.0p0", 0, classic, state, dval);
        Require(dval == 0.0 && state == EofBit, "double hex 0x.0p0");

        state = 0;
        dval = 0.0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERd_nid_postfix,
            "1e400", 0, classic, state, dval);
        Require(std::isinf(dval) && state == (FailBit | EofBit), "double overflow");

        state = 0;
        dval = 1.0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERd_nid_postfix,
            "1e-400", 0, classic, state, dval);
        Require(dval == 0.0 && state == (FailBit | EofBit), "double underflow");
    }

    {
        std::int32_t state = 0;
        long double ldval = 0.0L;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix,
            "1.234567890123456789L", 0, classic, state, ldval);
        Require(std::fabs(ldval - 1.234567890123456789L) <= 1e-18L && state == 0, "long double 80-bit precision");

        state = 0;
        ldval = 0.0L;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix,
            "1e2000", 0, classic, state, ldval);
        Require(std::isfinite(ldval) && std::fabs(ldval - 1e2000L) / 1e2000L < 1e-17L && state == EofBit, "long double 1e2000 exceeds double range without overflow");

        state = 0;
        ldval = 0.0L;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix,
            "1e5000", 0, classic, state, ldval);
        Require(std::isinf(ldval) && state == (FailBit | EofBit), "long double overflow at 1e5000");

        state = 0;
        ldval = 1.0L;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix,
            "-1e-5000", 0, classic, state, ldval);
        Require(ldval == 0.0L && std::signbit(ldval) && state == (FailBit | EofBit), "long double underflow at -1e-5000");

        state = 0;
        ldval = 1.0L;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix,
            "0x1p-20000", 0, classic, state, ldval);
        Require(ldval == 0.0L && state == (FailBit | EofBit), "long double hex underflow");

        state = 0;
        ldval = 0.0L;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix,
            "0x1p20000", 0, classic, state, ldval);
        Require(std::isinf(ldval) && state == (FailBit | EofBit), "long double hex overflow");
    }

    {
        CustomCharNumpunct punct{{{&g_customCharNumpunctVtable.facet, 1, 0}, "\3", ',', '.', "false", "true"}};
        std::vector<GuestLocale::Facet*> facets(_ZNSt8numpunctIcE2idE_nid_postfix + 1);
        facets[_ZNSt8numpunctIcE2idE_nid_postfix] = &punct.base.base;
        GuestLocale::Implementation customLoc{{nullptr, 1, 0}, facets.data(), facets.size(), 0, false, "C"};
        GuestLocale::Implementation* customPtr = &customLoc;

        std::int32_t state = 0;
        double dval = 0.0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERd_nid_postfix,
            "1.234,5", 0, &customPtr, state, dval);
        Require(dval == 1234.5 && state == EofBit, "double custom decimal comma and grouping dot");

        state = 0;
        dval = 0.0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERd_nid_postfix,
            "0.123,5", 0, &customPtr, state, dval);
        Require(dval == 123.5 && state == EofBit, "double leading 0 with valid grouping");

        state = 0;
        dval = 0.0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERd_nid_postfix,
            "1.23,5", 0, &customPtr, state, dval);
        Require(dval == 123.5 && state == (FailBit | EofBit), "double bad grouping sets failbit and converts");
    }

    {
        auto sb = MakeCharStreambuf("0x1.8p2", true);
        AttachCharStreambuf(sb);
        auto first = BeginIterator(&sb.base);
        auto last = EndIterator();
        auto ios = MakeIos(0, classic);
        GuestLocale::Facet dummy{};
        char buf[800]{};
        std::int32_t hexExp = 1000000000;
        const int pten = _ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE8_GetffldEPcRS3_S6_RSt8ios_basePi_nid_postfix(
            &dummy, buf, &first, &last, &ios, &hexExp);
        Require(pten == 0 && hexExp == 0 && std::strcmp(buf, "0x1.8p2") == 0, "char _Getffld V2 hex");

        auto sbBad = MakeCharStreambuf("+", true);
        AttachCharStreambuf(sbBad);
        first = BeginIterator(&sbBad.base);
        hexExp = 0;
        buf[0] = 'X';
        _ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE8_GetffldEPcRS3_S6_RSt8ios_basePi_nid_postfix(
            &dummy, buf, &first, &last, &ios, &hexExp);
        Require(buf[0] == '\0', "char _Getffld clears buffer on invalid field");
    }

    {
        ChunkedCharStreambuf sb{};
        sb.base.vtable = reinterpret_cast<const GuestLocale::StreambufVtable*>(&g_chunkedStreambufVtable);
        sb.part1 = "123";
        sb.len1 = 3;
        sb.part2 = "456";
        sb.len2 = 3;
        sb.gnext = const_cast<char*>(sb.part1);
        sb.gend = const_cast<char*>(sb.part1 + sb.len1);
        sb.base.reserved[6] = &sb.gnext;
        sb.base.reservedCounts[2] = &sb.gend;
        auto ios = MakeIos(DecFlag, classic);
        GuestLocale::Facet dummy{};
        std::int32_t state = 0x4;
        std::int64_t val = 0;
        _ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERl_nid_postfix(
            &dummy, BeginIterator(&sb.base), EndIterator(), &ios, &state, &val);
        Require(val == 123456 && state == (0x4 | EofBit), "chunked refill preserves badbit on success and hits eof");
    }
}

void CheckWideNumGetFacet(GuestLocale::Implementation** locale, const std::u16string& digits) {
    using Constructor = void (APS5_VABI*)(GuestLocale::Facet*, std::size_t);
    using LocinfoConstructor = void (APS5_VABI*)(GuestLocale::Facet*, const GuestLocale::LocinfoStorage*, std::size_t);
    using Category = std::size_t (APS5_VABI*)(GuestLocale::Facet**, const GuestLocale::Implementation* const*);
    const auto category = Symbol<Category>("_ZNSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix");
    Require(category(nullptr, nullptr) == 4, "wide num_get numeric category");
    GuestLocale::Facet* facet = nullptr;
    Require(category(&facet, locale) == 4 && facet && facet->vtable && facet->references == 0 && facet->reserved == 0,
        "wide num_get allocates an unreferenced facet");
    auto* existing = facet;
    Require(category(&existing, nullptr) == 4 && existing == facet && facet->references == 0, "wide num_get preserves an existing facet");
    bool rejected = false;
    try {
        category(reinterpret_cast<GuestLocale::Facet**>(std::uintptr_t{0x10}), nullptr);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(rejected, "wide num_get rejects an unreadable facet slot");

    const auto faults = [](auto call) {
        try {
            call();
        } catch (const std::runtime_error& error) {
            return std::strstr(error.what(), "faults on") != nullptr;
        }
        return false;
    };
    const auto getPointer = Export<NumGetExport<void*>>("zomvAQ5RFdA");
    for (const auto construct : {Export<Constructor>("18rLbEV-NQs"), Export<Constructor>("-+RKa3As0gE")}) {
        GuestLocale::Facet local{nullptr, 9, 9};
        construct(&local, 0x200000001ULL);
        Require(local.vtable == facet->vtable && local.references == 1 && local.reserved == 2, "wide num_get constructor stores both reference words");
        Require(faults([&] { construct(nullptr, 0); }), "wide num_get faults on a null object");
        auto input = MakeWideStreambuf(u"0x2A\u03a9", true);
        AttachWideStreambuf(input);
        auto ios = MakeIos(DecFlag, &_ZSt21_sceLibcClassicLocale_nid_postfix);
        std::int32_t state = 0;
        void* pointer = nullptr;
        const auto next = ViewOf<char16_t>(getPointer(&local, BeginIterator(&input.base), EndIterator(), &ios, &state, &pointer));
        Require(reinterpret_cast<std::uintptr_t>(pointer) == 42 && state == 0 && ios.flags == DecFlag &&
                next.buffer == &input.base && next.got && next.value == u'\u03a9',
            "wide num_get pointer uses hexadecimal and preserves the wide delimiter and flags");
        local.vtable->destroy(&local);
    }
    const GuestLocale::LocinfoStorage info{};
    const auto getDouble = Export<NumGetExport<double>>("+hjXHfvy1Mg");
    for (const auto construct : {Export<LocinfoConstructor>("0UPU3kvxWb0"), Export<LocinfoConstructor>("e3shgCIZxRc")}) {
        GuestLocale::Facet local{nullptr, 9, 9};
        construct(&local, &info, 5);
        Require(local.vtable == facet->vtable && local.references == 5 && local.reserved == 0, "wide num_get _Locinfo constructor");
        Require(faults([&] { construct(&local, nullptr, 0); }), "wide num_get faults on a null _Locinfo");
        std::int32_t state = 0;
        double value = 0;
        RunWideGet(getDouble, digits, 0, locale, state, value, false, &local);
        Require(value == -12345.0 && state == EofBit, "wide num_get dispatches unbuffered widened digits and locale punctuation");
        local.vtable->destroy(&local);
    }

    std::int32_t state = 0;
    bool value = false;
    RunWideGet(Export<NumGetExport<bool>>("vW-nnV62ea4"), u"1", DecFlag, &_ZSt21_sceLibcClassicLocale_nid_postfix, state, value, true, facet);
    Require(value && state == EofBit, "wide num_get allocated facet parses bool");
    facet->vtable->retain(facet);
    facet->vtable->retain(facet);
    Require(facet->references == 2 && facet->vtable->release(facet) == nullptr && facet->references == 1, "wide num_get retains a shared facet");
    Require(facet->vtable->release(facet) == facet && facet->references == 0, "wide num_get releases its last reference");
    facet->vtable->deleteObject(facet);
}

void CheckWideNumbers() {
    auto* const classic = &_ZSt21_sceLibcClassicLocale_nid_postfix;

    {
        std::int32_t state = 0;
        std::uint16_t u16 = 0;
        RunWideGet(_ZNKSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERt_nid_postfix,
            u"-1", DecFlag, classic, state, u16, true);
        Require(u16 == 65535 && state == EofBit, "wide ushort negative -1 buffered");

        state = 0;
        u16 = 0;
        RunWideGet(_ZNKSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERt_nid_postfix,
            u"65536", DecFlag, classic, state, u16, false);
        Require(u16 == 65535 && state == (FailBit | EofBit), "wide ushort overflow unbuffered");
    }

    {
        std::int32_t state = 0;
        std::uint32_t u32 = 0;
        RunWideGet(_ZNKSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERj_nid_postfix,
            u"0x1234abcd", 0, classic, state, u32);
        Require(u32 == 0x1234abcdu && state == EofBit, "wide uint auto hex");

        state = 0;
        u32 = 0;
        RunWideGet(_ZNKSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERj_nid_postfix,
            u"4294967296", DecFlag, classic, state, u32);
        Require(u32 == std::numeric_limits<std::uint32_t>::max() && state == (FailBit | EofBit), "wide uint overflow");
    }

    {
        std::int32_t state = 0;
        std::int64_t lval = 0;
        RunWideGet(_ZNKSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERl_nid_postfix,
            u"-9223372036854775808", DecFlag, classic, state, lval);
        Require(lval == std::numeric_limits<std::int64_t>::min() && state == EofBit, "wide long min");

        state = 0;
        std::uint64_t ulval = 0;
        RunWideGet(_ZNKSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERm_nid_postfix,
            u"01777777777777777777777", OctFlag, classic, state, ulval);
        Require(ulval == std::numeric_limits<std::uint64_t>::max() && state == EofBit, "wide ulong oct max");

        state = 0;
        std::int64_t llval = 0;
        RunWideGet(_ZNKSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERx_nid_postfix,
            u"9223372036854775808", DecFlag, classic, state, llval);
        Require(llval == std::numeric_limits<std::int64_t>::max() && state == (FailBit | EofBit), "wide llong overflow");

        state = 0;
        std::uint64_t ullval = 0;
        RunWideGet(_ZNKSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERy_nid_postfix,
            u"", DecFlag, classic, state, ullval);
        Require(ullval == 0 && state == (FailBit | EofBit), "wide ullong empty");
    }

    {
        std::int32_t state = 0;
        float fval = 0.0f;
        RunWideGet(_ZNKSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERf_nid_postfix,
            u"1e10", 0, classic, state, fval);
        Require(fval == 1e10f && state == EofBit, "wide float 1e10");

        state = 0;
        double dval = 0.0;
        RunWideGet(_ZNKSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERd_nid_postfix,
            u"-0.0", 0, classic, state, dval);
        Require(dval == 0.0 && std::signbit(dval) && state == EofBit, "wide double -0.0");

        state = 0;
        long double ldval = 0.0L;
        RunWideGet(_ZNKSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix,
            u"1e2000", 0, classic, state, ldval);
        Require(std::isfinite(ldval) && std::fabs(ldval - 1e2000L) / 1e2000L < 1e-17L && state == EofBit, "wide long double 1e2000");

        state = 0;
        ldval = 0.0L;
        RunWideGet(_ZNKSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix,
            u"1e5000", 0, classic, state, ldval);
        Require(std::isinf(ldval) && state == (FailBit | EofBit), "wide long double overflow");
    }

    {
        GuestLocale::WideCtypeVtable ctypeVtable{};
        ctypeVtable.facet = g_testFacetVtable;
        ctypeVtable.widenMethods[0] = reinterpret_cast<const void*>(CustomWideCtypeWiden);
        ctypeVtable.widenMethods[1] = reinterpret_cast<const void*>(CustomWideCtypeWidenRange);
        GuestLocale::Facet customCtype{&ctypeVtable.facet, 1, 0};

        static const std::uint16_t kFalseName[] = {'f', 'a', 'l', 's', 'e', 0};
        static const std::uint16_t kTrueName[] = {'t', 'r', 'u', 'e', 0};
        CustomWideNumpunct punct{{{&g_customWideNumpunctVtable.facet, 1, 0}, "\3", u',', u'_', kFalseName, kTrueName}};

        const std::size_t maxId = std::max(_ZNSt8numpunctIwE2idE_nid_postfix, _ZNSt5ctypeIwE2idE_nid_postfix);
        std::vector<GuestLocale::Facet*> facets(maxId + 1);
        facets[_ZNSt8numpunctIwE2idE_nid_postfix] = &punct.base.base;
        facets[_ZNSt5ctypeIwE2idE_nid_postfix] = &customCtype;
        GuestLocale::Implementation customLoc{{nullptr, 1, 0}, facets.data(), facets.size(), 0, false, "C"};
        GuestLocale::Implementation* customPtr = &customLoc;

        std::u16string shiftedNum;
        for (char c : std::string("-1_234,5e1")) {
            shiftedNum.push_back(c == '_' || c == ',' ? static_cast<char16_t>(c) : static_cast<char16_t>(0x4000u + static_cast<unsigned char>(c)));
        }
        std::int32_t state = 0;
        double dval = 0.0;
        RunWideGet(_ZNKSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERd_nid_postfix,
            shiftedNum, 0, &customPtr, state, dval);
        Require(dval == -12345.0 && state == EofBit, "wide custom ctype widen and numpunct grouping/decimal");
        CheckWideNumGetFacet(&customPtr, shiftedNum);

        std::u16string badGrouped;
        for (char c : std::string("12_34")) {
            badGrouped.push_back(c == '_' ? u'_' : static_cast<char16_t>(0x4000u + static_cast<unsigned char>(c)));
        }
        state = 0;
        std::int64_t lval = 0;
        RunWideGet(_ZNKSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERl_nid_postfix,
            badGrouped, DecFlag, &customPtr, state, lval);
        Require(lval == 1234 && state == (FailBit | EofBit), "wide custom ctype bad grouping");
    }

    {
        auto sb = MakeWideStreambuf(u"2.5e-1", true);
        AttachWideStreambuf(sb);
        auto first = BeginIterator(&sb.base);
        auto last = EndIterator();
        auto ios = MakeIos(0, classic);
        GuestLocale::Facet dummy{};
        char buf[800]{};
        std::int32_t hexExp = 1000000000;
        const int pten = _ZNKSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE8_GetffldEPcRS3_S6_RSt8ios_basePi_nid_postfix(
            &dummy, buf, &first, &last, &ios, &hexExp);
        Require(pten == 0 && std::strcmp(buf, "02.5e-1") == 0, "wide _Getffld V2 decimal");
    }
}

void CheckPointerDoGet() {
    auto* const classic = &_ZSt21_sceLibcClassicLocale_nid_postfix;
    const auto wideGet = Export<NumGetExport<void*>>("BNZq-mRvDS8");

    {
        std::int32_t state = 0;
        void* value = reinterpret_cast<void*>(1);
        auto it = RunWideGet(wideGet, u"0x1234Z", DecFlag, classic, state, value);
        Require(reinterpret_cast<std::uintptr_t>(value) == 0x1234u && state == 0 && ViewOf<std::uint16_t>(it).value == u'Z',
            "wide num_get::get(void*) forces hexadecimal regardless of the base field");
    }
    {
        std::int32_t state = 0;
        void* value = nullptr;
        RunWideGet(wideGet, u"1234", DecFlag, classic, state, value);
        Require(reinterpret_cast<std::uintptr_t>(value) == 0x1234u && state == EofBit,
            "wide num_get::get(void*) parses a bare hexadecimal field");
    }
    {
        std::int32_t state = 0;
        void* value = nullptr;
        auto it = RunWideGet(wideGet, u"0X1f ", ShowBaseFlag | UppercaseFlag | HexFlag, classic, state, value);
        Require(reinterpret_cast<std::uintptr_t>(value) == 0x1fu && state == 0 && ViewOf<std::uint16_t>(it).value == u' ',
            "wide num_get::get(void*) accepts an uppercase prefix with showbase");
    }
    {
        std::int32_t state = 0;
        void* value = reinterpret_cast<void*>(1);
        auto it = RunWideGet(wideGet, u"xyz", DecFlag, classic, state, value);
        Require(value == nullptr && state == FailBit && ViewOf<std::uint16_t>(it).value == u'x',
            "wide num_get::get(void*) leaves invalid input unread");
    }
    {
        std::int32_t state = 0;
        void* value = reinterpret_cast<void*>(1);
        RunWideGet(wideGet, u"0x", HexFlag, classic, state, value);
        Require(value == nullptr && state == (FailBit | EofBit),
            "wide num_get::get(void*) rejects a bare prefix");
    }
    {
        std::int32_t state = 0;
        void* value = reinterpret_cast<void*>(1);
        RunWideGet(wideGet, u"10000000000000000", HexFlag, classic, state, value);
        Require(value == nullptr && state == (FailBit | EofBit),
            "wide num_get::get(void*) rejects values above uintptr_t");
    }
    {
        std::int32_t state = 0;
        void* value = reinterpret_cast<void*>(1);
        RunWideGet(wideGet, u"", DecFlag, classic, state, value);
        Require(value == nullptr && state == (FailBit | EofBit),
            "wide num_get::get(void*) rejects an empty field");
    }
    {
        GuestLocale::WideCtypeVtable ctypeVtable{};
        ctypeVtable.facet = g_testFacetVtable;
        ctypeVtable.widenMethods[0] = reinterpret_cast<const void*>(CustomWideCtypeWiden);
        ctypeVtable.widenMethods[1] = reinterpret_cast<const void*>(CustomWideCtypeWidenRange);
        GuestLocale::Facet customCtype{&ctypeVtable.facet, 1, 0};
        static const std::uint16_t kFalseName[] = {'f', 'a', 'l', 's', 'e', 0};
        static const std::uint16_t kTrueName[] = {'t', 'r', 'u', 'e', 0};
        CustomWideNumpunct punct{{{&g_customWideNumpunctVtable.facet, 1, 0}, "\3", u',', u'_', kFalseName, kTrueName}};
        const std::size_t maxId = std::max(_ZNSt8numpunctIwE2idE_nid_postfix, _ZNSt5ctypeIwE2idE_nid_postfix);
        std::vector<GuestLocale::Facet*> facets(maxId + 1);
        facets[_ZNSt8numpunctIwE2idE_nid_postfix] = &punct.base.base;
        facets[_ZNSt5ctypeIwE2idE_nid_postfix] = &customCtype;
        GuestLocale::Implementation customLoc{{nullptr, 1, 0}, facets.data(), facets.size(), 0, false, "C"};
        GuestLocale::Implementation* customPtr = &customLoc;
        std::u16string grouped;
        for (char c : std::string("12_34")) {
            grouped.push_back(c == '_' ? u'_' : static_cast<char16_t>(0x4000u + static_cast<unsigned char>(c)));
        }
        std::int32_t state = 0;
        void* value = nullptr;
        RunWideGet(wideGet, grouped, HexFlag, &customPtr, state, value);
        Require(value == reinterpret_cast<void*>(0x1234) && state == (FailBit | EofBit),
            "wide num_get::get(void*) sets failbit on bad grouping and keeps the pointer");
    }
    {
        int& guestErrno = *__error_nid_postfix();
        const int savedErrno = guestErrno;
        guestErrno = 123;
        std::int32_t state = 0;
        void* value = nullptr;
        RunWideGet(wideGet, u"0x10", DecFlag, classic, state, value);
        Require(reinterpret_cast<std::uintptr_t>(value) == 0x10u && state == EofBit && guestErrno == 123,
            "wide num_get::get(void*) preserves errno");
        guestErrno = savedErrno;
    }
    {
        auto sb = MakeWideStreambuf(u"1", true);
        AttachWideStreambuf(sb);
        auto ios = MakeIos(DecFlag, classic);
        GuestLocale::Facet dummy{};
        std::int32_t state = 0;
        void* value = nullptr;
        auto rejectsNull = [&](GuestLocale::IosBase* stream, std::int32_t* stateOut, void** valueOut) {
            try {
                wideGet(&dummy, BeginIterator(&sb.base), EndIterator(), stream, stateOut, valueOut);
            } catch (const std::invalid_argument&) {
                return true;
            }
            return false;
        };
        Require(rejectsNull(nullptr, &state, &value) && rejectsNull(&ios, nullptr, &value) && rejectsNull(&ios, &state, nullptr),
            "wide num_get::get(void*) rejects null arguments");
    }
}

void CheckGetcat() {
    auto* const classic = _ZSt21_sceLibcClassicLocale_nid_postfix;
    Require(_ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix(nullptr, nullptr) == 4, "_Getcat category with null args");

    GuestLocale::Facet sentinel{};
    GuestLocale::Facet* existing = &sentinel;
    Require(_ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix(&existing, &classic) == 4 && existing == &sentinel, "_Getcat leaves non-null facet untouched");

    GuestLocale::Facet* facet = nullptr;
    Require(_ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix(&facet, &classic) == 4 && facet != nullptr, "_Getcat allocates facet");
    Require(facet->references == 0 && facet->vtable != nullptr, "_Getcat initializes references to 0 and installs vtable");

    facet->vtable->destroy(facet);
    facet->vtable->retain(facet);
    Require(facet->references == 1, "num_get facet retain increments references");
    facet->vtable->retain(facet);
    Require(facet->references == 2, "num_get facet second retain increments references");
    Require(facet->vtable->release(facet) == nullptr && facet->references == 1, "num_get facet release returns nullptr while references > 0");
    Require(facet->vtable->release(facet) == facet && facet->references == 0, "num_get facet release returns facet on 0");

    GuestLocale::Implementation copy{};
    _ZNSt6locale7_LocimpC1ERKS0__nid_postfix(&copy, classic);
    if (_ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE2idE_nid_postfix == 0) {
        _ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE2idE_nid_postfix =
            static_cast<std::uint64_t>(++_ZNSt6locale2id7_Id_cntE_nid_postfix);
    }
    const std::size_t id = _ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE2idE_nid_postfix;
    _ZNSt6locale7_Locimp7_AddfacEPNS_5facetEm_nid_postfix(&copy, facet, id);
    Require(copy.facetCount > id && copy.facets[id] == facet, "facet registered in locale _Locimp");

    CustomCharNumpunct boolPunct{{{&g_customCharNumpunctVtable.facet, 1, 0}, "", '.', ',', "false", "true"}};
    _ZNSt6locale7_Locimp7_AddfacEPNS_5facetEm_nid_postfix(
        &copy, &boolPunct.base.base, _ZNSt8numpunctIcE2idE_nid_postfix);
    Require(
        copy.facetCount > _ZNSt8numpunctIcE2idE_nid_postfix &&
            copy.facets[_ZNSt8numpunctIcE2idE_nid_postfix] == &boolPunct.base.base,
        "bool tests register the numpunct facet");

    GuestLocale::Implementation* copyPtr = &copy;
    auto ios = MakeIos(DecFlag, &copyPtr);

    {
        auto sb = MakeCharStreambuf("0", true);
        AttachCharStreambuf(sb);
        std::int32_t state = 0;
        bool value = true;
        Export<NumGetExport<bool>>("OWO5cpNw3NA")(facet, BeginIterator(&sb.base), EndIterator(), &ios, &state, &value);
        Require(!value && state == EofBit, "num_get::get(bool) parses numeric false");
    }
    {
        auto sb = MakeCharStreambuf("1", true);
        AttachCharStreambuf(sb);
        std::int32_t state = 0;
        bool value = false;
        Export<NumGetExport<bool>>("OWO5cpNw3NA")(facet, BeginIterator(&sb.base), EndIterator(), &ios, &state, &value);
        Require(value && state == EofBit, "num_get::get(bool) parses numeric true");
    }
    {
        auto sb = MakeCharStreambuf("2", true);
        AttachCharStreambuf(sb);
        std::int32_t state = 0;
        bool value = false;
        Export<NumGetExport<bool>>("OWO5cpNw3NA")(facet, BeginIterator(&sb.base), EndIterator(), &ios, &state, &value);
        Require(value && state == (FailBit | EofBit), "num_get::get(bool) rejects numeric values above one");
    }
    {
        auto boolIos = MakeIos(BoolAlphaFlag, &copyPtr);
        auto sb = MakeCharStreambuf("false", true);
        AttachCharStreambuf(sb);
        std::int32_t state = 0;
        bool value = true;
        Export<NumGetExport<bool>>("OWO5cpNw3NA")(facet, BeginIterator(&sb.base), EndIterator(), &boolIos, &state, &value);
        Require(!value && state == EofBit, "num_get::get(bool) parses boolalpha false");
    }
    {
        auto boolIos = MakeIos(BoolAlphaFlag, &copyPtr);
        auto sb = MakeCharStreambuf("true", true);
        AttachCharStreambuf(sb);
        std::int32_t state = 0;
        bool value = false;
        Export<NumGetExport<bool>>("OWO5cpNw3NA")(facet, BeginIterator(&sb.base), EndIterator(), &boolIos, &state, &value);
        Require(value && state == EofBit, "num_get::get(bool) parses boolalpha true");
    }
    {
        auto boolIos = MakeIos(BoolAlphaFlag, &copyPtr);
        auto sb = MakeCharStreambuf("truX", true);
        AttachCharStreambuf(sb);
        std::int32_t state = 0;
        bool value = true;
        const auto result = Export<NumGetExport<bool>>("OWO5cpNw3NA")(
            facet, BeginIterator(&sb.base), EndIterator(), &boolIos, &state, &value);
        Require(!value && state == FailBit && ViewOf<char>(result).value == 'X',
            "num_get::get(bool) stops at a failed boolalpha match");
    }

    {
        auto sb = MakeCharStreambuf("-1", true);
        AttachCharStreambuf(sb);
        std::int32_t state = 0;
        bool value = false;
        Export<NumGetExport<bool>>("OWO5cpNw3NA")(
            facet, BeginIterator(&sb.base), EndIterator(), &ios, &state, &value);
        Require(value && state == (FailBit | EofBit),
            "num_get::get(bool) rejects numeric minus one");
    }
    {
        boolPunct.base.grouping = "\3";

        for (const auto& [text, expected] : {std::pair{"0,00", false}, std::pair{"0,01", true}}) {
            auto sb = MakeCharStreambuf(text, true);
            AttachCharStreambuf(sb);
            std::int32_t state = 0;
            bool value = !expected;
            Export<NumGetExport<bool>>("OWO5cpNw3NA")(
                facet, BeginIterator(&sb.base), EndIterator(), &ios, &state, &value);
            Require(value == expected && state == (FailBit | EofBit),
                "num_get::get(bool) keeps the converted value on bad grouping");
        }

        boolPunct.base.grouping = "";
    }
    {
        auto sb = MakeCharStreambuf("X", true);
        AttachCharStreambuf(sb);
        std::int32_t state = 0;
        bool value = true;
        const auto result = Export<NumGetExport<bool>>("OWO5cpNw3NA")(
            facet, BeginIterator(&sb.base), EndIterator(), &ios, &state, &value);
        Require(!value && state == FailBit && ViewOf<char>(result).value == 'X',
            "num_get::get(bool) leaves invalid numeric input unread");
    }
    {
        auto boolIos = MakeIos(BoolAlphaFlag, &copyPtr);
        auto sb = MakeCharStreambuf("true!", true);
        AttachCharStreambuf(sb);
        std::int32_t state = 0;
        bool value = false;
        const auto result = Export<NumGetExport<bool>>("OWO5cpNw3NA")(
            facet, BeginIterator(&sb.base), EndIterator(), &boolIos, &state, &value);
        Require(value && state == 0 && ViewOf<char>(result).value == '!',
            "num_get::get(bool) leaves text after boolalpha true unread");
    }
    {
        auto boolIos = MakeIos(BoolAlphaFlag, &copyPtr);
        auto sb = MakeCharStreambuf("false", false);
        AttachCharStreambuf(sb);
        std::int32_t state = 0;
        bool value = true;
        Export<NumGetExport<bool>>("OWO5cpNw3NA")(
            facet, BeginIterator(&sb.base), EndIterator(), &boolIos, &state, &value);
        Require(!value && state == EofBit,
            "num_get::get(bool) parses boolalpha through virtual stream reads");
    }
    {
        boolPunct.base.falsename = "a";
        boolPunct.base.truename = "ab";

        auto boolIos = MakeIos(BoolAlphaFlag, &copyPtr);
        auto sb = MakeCharStreambuf("ab", true);
        AttachCharStreambuf(sb);
        std::int32_t state = 0;
        bool value = false;
        Export<NumGetExport<bool>>("OWO5cpNw3NA")(
            facet, BeginIterator(&sb.base), EndIterator(), &boolIos, &state, &value);
        Require(value && state == EofBit,
            "num_get::get(bool) prefers the continuing true name");
    }
    {
        auto boolIos = MakeIos(BoolAlphaFlag, &copyPtr);
        auto sb = MakeCharStreambuf("aX", true);
        AttachCharStreambuf(sb);
        std::int32_t state = 0;
        bool value = true;
        const auto result = Export<NumGetExport<bool>>("OWO5cpNw3NA")(
            facet, BeginIterator(&sb.base), EndIterator(), &boolIos, &state, &value);
        Require(!value && state == 0 && ViewOf<char>(result).value == 'X',
            "num_get::get(bool) accepts a completed false prefix");
    }
    {
        boolPunct.base.falsename = "";
        boolPunct.base.truename = "yes";

        auto boolIos = MakeIos(BoolAlphaFlag, &copyPtr);
        auto sb = MakeCharStreambuf("", true);
        AttachCharStreambuf(sb);
        std::int32_t state = 0;
        bool value = true;
        Export<NumGetExport<bool>>("OWO5cpNw3NA")(
            facet, BeginIterator(&sb.base), EndIterator(), &boolIos, &state, &value);
        Require(!value && state == EofBit,
            "num_get::get(bool) accepts an empty false name");
    }
    {
        boolPunct.base.falsename = "same";
        boolPunct.base.truename = "same";

        auto boolIos = MakeIos(BoolAlphaFlag, &copyPtr);
        auto sb = MakeCharStreambuf("same", true);
        AttachCharStreambuf(sb);
        std::int32_t state = 0;
        bool value = true;
        Export<NumGetExport<bool>>("OWO5cpNw3NA")(
            facet, BeginIterator(&sb.base), EndIterator(), &boolIos, &state, &value);
        Require(!value && state == (FailBit | EofBit),
            "num_get::get(bool) rejects ambiguous equal names");

        boolPunct.base.falsename = "false";
        boolPunct.base.truename = "true";
    }

    {
        auto sb = MakeCharStreambuf("65535", true);
        AttachCharStreambuf(sb);
        std::int32_t state = 0;
        std::uint16_t u16 = 0;
        Export<NumGetExport<std::uint16_t>>("gozsp4urvq8")(facet, BeginIterator(&sb.base), EndIterator(), &ios, &state, &u16);
        Require(u16 == 65535 && state == EofBit, "num_get::get(ushort) dispatches through _Getcat facet");
    }
    {
        auto sb = MakeCharStreambuf("4294967295", true);
        AttachCharStreambuf(sb);
        std::int32_t state = 0;
        std::uint32_t u32 = 0;
        Export<NumGetExport<std::uint32_t>>("N1VqUWz2OEI")(facet, BeginIterator(&sb.base), EndIterator(), &ios, &state, &u32);
        Require(u32 == 4294967295u && state == EofBit, "num_get::get(uint) dispatches through _Getcat facet");
    }
    {
        auto sb = MakeCharStreambuf("-1234567890123", true);
        AttachCharStreambuf(sb);
        std::int32_t state = 0;
        std::int64_t lval = 0;
        Export<NumGetExport<std::int64_t>>("I2UzwkwwEPs")(facet, BeginIterator(&sb.base), EndIterator(), &ios, &state, &lval);
        Require(lval == -1234567890123ll && state == EofBit, "num_get::get(long) dispatches through _Getcat facet");
    }
    {
        auto sb = MakeCharStreambuf("18446744073709551615", true);
        AttachCharStreambuf(sb);
        std::int32_t state = 0;
        std::uint64_t ulval = 0;
        Export<NumGetExport<std::uint64_t>>("2bfL3yIBi5k")(facet, BeginIterator(&sb.base), EndIterator(), &ios, &state, &ulval);
        Require(ulval == std::numeric_limits<std::uint64_t>::max() && state == EofBit, "num_get::get(ulong) dispatches through _Getcat facet");
    }
    {
        auto sb = MakeCharStreambuf("-99", true);
        AttachCharStreambuf(sb);
        std::int32_t state = 0;
        std::int64_t llval = 0;
        Export<NumGetExport<std::int64_t>>("4hiQK82QuLc")(facet, BeginIterator(&sb.base), EndIterator(), &ios, &state, &llval);
        Require(llval == -99 && state == EofBit, "num_get::get(llong) dispatches through _Getcat facet");
    }
    {
        auto sb = MakeCharStreambuf("99", true);
        AttachCharStreambuf(sb);
        std::int32_t state = 0;
        std::uint64_t ullval = 0;
        Export<NumGetExport<std::uint64_t>>("eZfFLyWCkvg")(facet, BeginIterator(&sb.base), EndIterator(), &ios, &state, &ullval);
        Require(ullval == 99 && state == EofBit, "num_get::get(ullong) dispatches through _Getcat facet");
    }
    {
        auto sb = MakeCharStreambuf("1.5", true);
        AttachCharStreambuf(sb);
        std::int32_t state = 0;
        float fval = 0.0f;
        Export<NumGetExport<float>>("6RGkooTERsE")(facet, BeginIterator(&sb.base), EndIterator(), &ios, &state, &fval);
        Require(fval == 1.5f && state == EofBit, "num_get::get(float) dispatches through _Getcat facet");
    }
    {
        auto sb = MakeCharStreambuf("2.25", true);
        AttachCharStreambuf(sb);
        std::int32_t state = 0;
        double dval = 0.0;
        Export<NumGetExport<double>>("mAwXCpkWaYc")(facet, BeginIterator(&sb.base), EndIterator(), &ios, &state, &dval);
        Require(dval == 2.25 && state == EofBit, "num_get::get(double) dispatches through _Getcat facet");
    }
    {
        auto sb = MakeCharStreambuf("1e2000", true);
        AttachCharStreambuf(sb);
        std::int32_t state = 0;
        long double ldval = 0.0L;
        Export<NumGetExport<long double>>("wUCRGap1j0U")(facet, BeginIterator(&sb.base), EndIterator(), &ios, &state, &ldval);
        Require(std::isfinite(ldval) && std::fabs(ldval - 1e2000L) / 1e2000L < 1e-17L && state == EofBit, "num_get::get(long double) dispatches through _Getcat facet");
    }

    facet->vtable->deleteObject(facet);
}

void CheckAdditionalEdgeCases() {
    auto* const classic = &_ZSt21_sceLibcClassicLocale_nid_postfix;

    {
        std::int32_t state = 0;
        std::int64_t lval = 0;
        auto it = RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERl_nid_postfix,
            "1,234", DecFlag, classic, state, lval);
        Require(lval == 1 && state == 0 && ViewOf<char>(it).value == ',', "classic C locale stops before comma in integer");

        state = 0;
        lval = 0;
        auto wit = RunWideGet(_ZNKSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERl_nid_postfix,
            u"1,234", DecFlag, classic, state, lval);
        Require(lval == 1 && state == 0 && ViewOf<std::uint16_t>(wit).value == u',', "classic C locale stops before wide comma in integer");

        double dval = 0.0;
        state = 0;
        auto fit = RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERd_nid_postfix,
            "1,234", 0, classic, state, dval);
        Require(dval == 1.0 && state == 0 && ViewOf<char>(fit).value == ',', "classic C locale stops before comma in float");
    }

    {
        CustomCharNumpunct punct{{{&g_customCharNumpunctVtable.facet, 1, 0}, "\3", '.', ',', "false", "true"}};
        std::vector<GuestLocale::Facet*> facets(_ZNSt8numpunctIcE2idE_nid_postfix + 1);
        facets[_ZNSt8numpunctIcE2idE_nid_postfix] = &punct.base.base;
        GuestLocale::Implementation customLoc{{nullptr, 1, 0}, facets.data(), facets.size(), 0, false, "C"};
        GuestLocale::Implementation* customPtr = &customLoc;

        std::int32_t state = 0;
        std::int64_t lval = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERl_nid_postfix,
            ",123", DecFlag, &customPtr, state, lval);
        Require(lval == 123 && state == (FailBit | EofBit), "leading separator before sign fails");

        state = 0;
        lval = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERl_nid_postfix,
            "+,123", DecFlag, &customPtr, state, lval);
        Require(lval == 123 && state == (FailBit | EofBit), "leading separator after sign fails");

        state = 0;
        lval = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERl_nid_postfix,
            "1,234,", DecFlag, &customPtr, state, lval);
        Require(lval == 1234 && state == (FailBit | EofBit), "trailing separator at eof fails");

        state = 0;
        lval = 0;
        auto it = RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERl_nid_postfix,
            "1,234,Z", DecFlag, &customPtr, state, lval);
        Require(lval == 1234 && state == FailBit && ViewOf<char>(it).value == 'Z', "trailing separator stops at Z");

        state = 0;
        lval = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERl_nid_postfix,
            "1234,567", DecFlag, &customPtr, state, lval);
        Require(lval == 1234567 && state == (FailBit | EofBit), "first group exceeding 3 fails");

        std::uint16_t u16 = 0;
        state = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERt_nid_postfix,
            "12,34", DecFlag, &customPtr, state, u16);
        Require(u16 == 1234 && state == (FailBit | EofBit), "ushort bad grouping");

        std::uint32_t u32 = 0;
        state = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERj_nid_postfix,
            "12,34", DecFlag, &customPtr, state, u32);
        Require(u32 == 1234 && state == (FailBit | EofBit), "uint bad grouping");

        std::uint64_t ul = 0;
        state = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERm_nid_postfix,
            "12,34", DecFlag, &customPtr, state, ul);
        Require(ul == 1234 && state == (FailBit | EofBit), "ulong bad grouping");

        std::int64_t ll = 0;
        state = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERx_nid_postfix,
            "12,34", DecFlag, &customPtr, state, ll);
        Require(ll == 1234 && state == (FailBit | EofBit), "llong bad grouping");

        std::uint64_t ull = 0;
        state = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERy_nid_postfix,
            "12,34", DecFlag, &customPtr, state, ull);
        Require(ull == 1234 && state == (FailBit | EofBit), "ullong bad grouping");

        auto sb = MakeCharStreambuf("12,34", true);
        AttachCharStreambuf(sb);
        auto first = BeginIterator(&sb.base);
        auto last = EndIterator();
        auto ios = MakeIos(0, &customPtr);
        GuestLocale::Facet dummy{};
        char buf[800]{};
        std::int32_t hexExp = 1000000000;
        buf[0] = 'X';
        _ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE8_GetffldEPcRS3_S6_RSt8ios_basePi_nid_postfix(
            &dummy, buf, &first, &last, &ios, &hexExp);
        Require(buf[0] == '\0', "char _Getffld clears buffer on bad grouping");
    }

    {
        const std::string longGrouping(24, '\3');
        CustomCharNumpunct pMulti{{{&g_customCharNumpunctVtable.facet, 1, 0}, "\3\2", '.', ',', "false", "true"}};
        CustomCharNumpunct pOpen{{{&g_customCharNumpunctVtable.facet, 1, 0}, "\3\xff", '.', ',', "false", "true"}};
        CustomCharNumpunct pMax{{{&g_customCharNumpunctVtable.facet, 1, 0}, "\3\x7f", '.', ',', "false", "true"}};
        CustomCharNumpunct pHeap{{{&g_customCharNumpunctVtable.facet, 1, 0}, longGrouping.c_str(), '.', ',', "false", "true"}};

        std::vector<GuestLocale::Facet*> facets(_ZNSt8numpunctIcE2idE_nid_postfix + 1);
        GuestLocale::Implementation customLoc{{nullptr, 1, 0}, facets.data(), facets.size(), 0, false, "C"};
        GuestLocale::Implementation* customPtr = &customLoc;

        facets[_ZNSt8numpunctIcE2idE_nid_postfix] = &pMulti.base.base;
        std::int32_t state = 0;
        std::int64_t lval = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERl_nid_postfix,
            "1,23,456", DecFlag, &customPtr, state, lval);
        Require(lval == 123456 && state == EofBit, "multi-byte grouping 3,2");

        facets[_ZNSt8numpunctIcE2idE_nid_postfix] = &pOpen.base.base;
        state = 0;
        lval = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERl_nid_postfix,
            "1234,567", DecFlag, &customPtr, state, lval);
        Require(lval == 1234567 && state == EofBit, "grouping terminated by <= 0 permits ungrouped upper digits");

        facets[_ZNSt8numpunctIcE2idE_nid_postfix] = &pMax.base.base;
        state = 0;
        lval = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERl_nid_postfix,
            "1234,567", DecFlag, &customPtr, state, lval);
        Require(lval == 1234567 && state == EofBit, "CHAR_MAX grouping disables upper separators");

        facets[_ZNSt8numpunctIcE2idE_nid_postfix] = &pHeap.base.base;
        state = 0;
        lval = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERl_nid_postfix,
            "1,234,567", DecFlag, &customPtr, state, lval);
        Require(lval == 1234567 && state == EofBit, "heap-allocated grouping string");
    }

    {
        std::int32_t state = 0;
        std::uint16_t u16 = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERt_nid_postfix,
            "18446744073709551616", DecFlag, classic, state, u16);
        Require(u16 == 65535 && state == (FailBit | EofBit), "ushort uint64 overflow");

        std::uint32_t u32 = 0;
        state = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERj_nid_postfix,
            "18446744073709551616", DecFlag, classic, state, u32);
        Require(u32 == std::numeric_limits<std::uint32_t>::max() && state == (FailBit | EofBit), "uint uint64 overflow");

        state = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERj_nid_postfix,
            "-1", DecFlag, classic, state, u32);
        Require(u32 == std::numeric_limits<std::uint32_t>::max() && state == EofBit, "uint -1 wraps mod 2^32");

        state = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERj_nid_postfix,
            "-4294967296", DecFlag, classic, state, u32);
        Require(u32 == std::numeric_limits<std::uint32_t>::max() && state == (FailBit | EofBit), "uint -4294967296 overflows");

        std::uint64_t ul = 0;
        state = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERm_nid_postfix,
            "-1", DecFlag, classic, state, ul);
        Require(ul == std::numeric_limits<std::uint64_t>::max() && state == EofBit, "ulong -1 wraps");

        std::uint64_t ull = 0;
        state = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERy_nid_postfix,
            "-1", DecFlag, classic, state, ull);
        Require(ull == std::numeric_limits<std::uint64_t>::max() && state == EofBit, "ullong -1 wraps");

        std::int64_t lval = 0;
        state = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERl_nid_postfix,
            "0X1A", 0, classic, state, lval);
        Require(lval == 26 && state == EofBit, "long uppercase 0X prefix");

        lval = 77;
        state = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERl_nid_postfix,
            "0x", 0, classic, state, lval);
        Require(lval == 0 && state == (FailBit | EofBit), "bare 0x sets failbit and zeroes value");

        lval = 0;
        state = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERl_nid_postfix,
            "0777", DecFlag, classic, state, lval);
        Require(lval == 777 && state == EofBit, "explicit dec ignores leading zero");

        lval = 99;
        state = 0;
        auto it = RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERl_nid_postfix,
            "0x10", DecFlag, classic, state, lval);
        Require(lval == 0 && state == 0 && ViewOf<char>(it).value == 'x', "explicit dec stops at x");

        lval = 0;
        state = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERl_nid_postfix,
            "111111111111111111111111111111111", DecFlag, classic, state, lval);
        Require(lval == std::numeric_limits<std::int64_t>::max() && state == (FailBit | EofBit), "over 31 nonzero int digits fails");
    }

    {
        std::int32_t state = 0;
        double dval = 42.0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERd_nid_postfix,
            "+1.5", 0, classic, state, dval);
        Require(dval == 1.5 && state == EofBit, "double leading plus");

        state = 0;
        dval = 42.0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERd_nid_postfix,
            "0", 0, classic, state, dval);
        Require(dval == 0.0 && state == EofBit, "double bare 0 at eof");

        for (const char* bad : {"", ".", "0x.", "1eZ"}) {
            state = 0;
            dval = 42.0;
            RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERd_nid_postfix,
                bad, 0, classic, state, dval);
            Require((state & FailBit) != 0 && dval == 0.0, "invalid float sets failbit and zeroes value");
        }

        state = 0;
        dval = 0.0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERd_nid_postfix,
            "0X1.8P2", 0, classic, state, dval);
        Require(dval == 6.0 && state == EofBit, "double uppercase 0X...P2");

        state = 0;
        dval = 0.0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERd_nid_postfix,
            "0x1.8", 0, classic, state, dval);
        Require(dval == 1.5 && state == EofBit, "double hex float without exponent");

        state = 0;
        dval = 0.0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERd_nid_postfix,
            ".0001", 0, classic, state, dval);
        Require(std::fabs(dval - 1e-4) < 1e-12 && state == EofBit, "double leading fraction zeros");

        const std::string v2Sticky = "1." + std::string(770, '0') + "1";
        state = 0;
        dval = 0.0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERd_nid_postfix,
            v2Sticky, 0, classic, state, dval);
        Require(dval == 1.0 && state == EofBit, "double sticky digit >768 digits");

        float fval = 0.0f;
        state = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERf_nid_postfix,
            "0x1p200", 0, classic, state, fval);
        Require(std::isinf(fval) && state == (FailBit | EofBit), "float hex overflow");

        state = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERf_nid_postfix,
            "0x1p-200", 0, classic, state, fval);
        Require(fval == 0.0f && state == (FailBit | EofBit), "float hex underflow");

        state = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERf_nid_postfix,
            "1e-40", 0, classic, state, fval);
        Require(fval > 0.0f && fval < 1e-37f && state == EofBit, "float nonzero subnormal succeeds without failbit");

        state = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERd_nid_postfix,
            "0x1p2000", 0, classic, state, dval);
        Require(std::isinf(dval) && state == (FailBit | EofBit), "double hex overflow");

        state = 0;
        RunCharGet(_ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERd_nid_postfix,
            "0x1p-2000", 0, classic, state, dval);
        Require(dval == 0.0 && state == (FailBit | EofBit), "double hex underflow");
    }

    {
        auto sb = MakeCharStreambuf("1.25e2", true);
        AttachCharStreambuf(sb);
        auto first = BeginIterator(&sb.base);
        auto last = EndIterator();
        auto ios = MakeIos(0, classic);
        GuestLocale::Facet dummy{};
        char buf[64]{};
        std::int32_t hexExp = 0;
        const int pten = _ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE8_GetffldEPcRS3_S6_RSt8ios_basePi_nid_postfix(
            &dummy, buf, &first, &last, &ios, &hexExp);
        Require(pten == 0 && std::strcmp(buf, "01.25e2") == 0, "char _Getffld V1");

        auto sbLong = MakeCharStreambuf("1." + std::string(40, '5'), true);
        AttachCharStreambuf(sbLong);
        first = BeginIterator(&sbLong.base);
        hexExp = 0;
        _ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE8_GetffldEPcRS3_S6_RSt8ios_basePi_nid_postfix(
            &dummy, buf, &first, &last, &ios, &hexExp);
        Require(std::strlen(buf) == 38 && buf[37] == '6', "char _Getffld V1 rounds at 36 digits");
    }

    {
        auto sbHex = MakeWideStreambuf(u"0x1.8p2", true);
        AttachWideStreambuf(sbHex);
        auto first = BeginIterator(&sbHex.base);
        auto last = EndIterator();
        auto ios = MakeIos(0, classic);
        GuestLocale::Facet dummy{};
        char buf[800]{};
        std::int32_t hexExp = 1000000000;
        const int pten = _ZNKSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE8_GetffldEPcRS3_S6_RSt8ios_basePi_nid_postfix(
            &dummy, buf, &first, &last, &ios, &hexExp);
        Require(pten == 0 && hexExp == 0 && std::strcmp(buf, "0x1.8p2") == 0, "wide _Getffld V2 hex");

        auto sbV1 = MakeWideStreambuf(u"1.25e2", true);
        AttachWideStreambuf(sbV1);
        first = BeginIterator(&sbV1.base);
        hexExp = 0;
        _ZNKSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE8_GetffldEPcRS3_S6_RSt8ios_basePi_nid_postfix(
            &dummy, buf, &first, &last, &ios, &hexExp);
        Require(std::strcmp(buf, "01.25e2") == 0, "wide _Getffld V1 decimal");

        auto sbEmpty = MakeWideStreambuf(u"", true);
        AttachWideStreambuf(sbEmpty);
        first = BeginIterator(&sbEmpty.base);
        hexExp = 1000000000;
        buf[0] = 'X';
        _ZNKSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE8_GetffldEPcRS3_S6_RSt8ios_basePi_nid_postfix(
            &dummy, buf, &first, &last, &ios, &hexExp);
        Require(buf[0] == '\0', "wide _Getffld empty clears buffer");

        static const std::uint16_t kFalseName[] = {'f', 'a', 'l', 's', 'e', 0};
        static const std::uint16_t kTrueName[] = {'t', 'r', 'u', 'e', 0};
        CustomWideNumpunct wp{{{&g_customWideNumpunctVtable.facet, 1, 0}, "\3", u'.', u',', kFalseName, kTrueName}};
        std::vector<GuestLocale::Facet*> facets(_ZNSt8numpunctIwE2idE_nid_postfix + 1);
        facets[_ZNSt8numpunctIwE2idE_nid_postfix] = &wp.base.base;
        GuestLocale::Implementation customLoc{{nullptr, 1, 0}, facets.data(), facets.size(), 0, false, "C"};
        GuestLocale::Implementation* customPtr = &customLoc;
        auto sbBadGroup = MakeWideStreambuf(u"12,34", true);
        AttachWideStreambuf(sbBadGroup);
        first = BeginIterator(&sbBadGroup.base);
        auto iosGroup = MakeIos(0, &customPtr);
        buf[0] = 'X';
        _ZNKSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE8_GetffldEPcRS3_S6_RSt8ios_basePi_nid_postfix(
            &dummy, buf, &first, &last, &iosGroup, &hexExp);
        Require(buf[0] == '\0', "wide _Getffld bad grouping clears buffer");
    }
}

constexpr auto CharDoGetBool = _ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERb_nid_postfix;
constexpr auto WideDoGetBool = _ZNKSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateERb_nid_postfix;
constexpr auto CharGetifld = _ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE8_GetifldEPcRS3_S6_NSt5_IosbIiE9_FmtflagsERKSt6locale_nid_postfix;
constexpr auto WideGetifld = _ZNKSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE8_GetifldEPcRS3_S6_NSt5_IosbIiE9_FmtflagsERKSt6locale_nid_postfix;
constexpr auto CharGetffldx = _ZNKSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE9_GetffldxEPcRS3_S6_RSt8ios_basePi_nid_postfix;
constexpr auto WideGetffldx = _ZNKSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE9_GetffldxEPcRS3_S6_RSt8ios_basePi_nid_postfix;

void CheckDoGetBool() {
    auto* const classic = &_ZSt21_sceLibcClassicLocale_nid_postfix;
    std::int32_t state = 0;
    bool value = false;
    RunCharGet(CharDoGetBool, "1", DecFlag, classic, state, value);
    Require(value && state == EofBit, "do_get(bool) numeric one");
    state = 0;
    RunCharGet(CharDoGetBool, "7", DecFlag, classic, state, value);
    Require(value && state == (FailBit | EofBit), "do_get(bool) numeric above one");
    state = 0;
    RunWideGet(WideDoGetBool, u"0", DecFlag, classic, state, value);
    Require(!value && state == EofBit, "wide do_get(bool) numeric zero");

    static const std::uint16_t falseName[] = {'n', 'i', 'c', 'h', 't', ' ', 'w', 'a', 'h', 'r', 0};
    static const std::uint16_t trueName[] = {'j', 'a', 0};
    CustomWideNumpunct punct{{{&g_customWideNumpunctVtable.facet, 1, 0}, "", u'.', u',', falseName, trueName}};
    std::vector<GuestLocale::Facet*> facets(_ZNSt8numpunctIwE2idE_nid_postfix + 1);
    facets[_ZNSt8numpunctIwE2idE_nid_postfix] = &punct.base.base;
    GuestLocale::Implementation custom{{nullptr, 1, 0}, facets.data(), facets.size(), 0, false, "C"};
    GuestLocale::Implementation* customPointer = &custom;
    state = 0;
    value = true;
    RunWideGet(WideDoGetBool, u"nicht wahr", BoolAlphaFlag, &customPointer, state, value, false);
    Require(!value && state == EofBit, "wide do_get(bool) long false name");
    state = 0;
    RunWideGet(WideDoGetBool, u"ja", BoolAlphaFlag, &customPointer, state, value);
    Require(value && state == EofBit, "wide do_get(bool) true name");
    state = 0;
    value = true;
    const auto rest = RunWideGet(WideDoGetBool, u"nein", BoolAlphaFlag, &customPointer, state, value);
    Require(!value && state == FailBit && ViewOf<std::uint16_t>(rest).value == u'e', "wide do_get(bool) mismatch");
    punct.base.grouping = "\3";
    state = 0;
    value = true;
    RunWideGet(WideDoGetBool, u"0,00", DecFlag, &customPointer, state, value);
    Require(!value && state == (FailBit | EofBit), "wide do_get(bool) keeps zero on bad grouping");
}

template<typename TStreambuf, typename TGet>
int RunGetifld(TGet get, TStreambuf& sb, std::int32_t flags, char (&digits)[32]) {
    auto first = BeginIterator(&sb.base);
    auto last = EndIterator();
    return get(nullptr, digits, &first, &last, flags, &_ZSt21_sceLibcClassicLocale_nid_postfix);
}

void CheckGetifld() {
    char digits[32]{};
    auto hex = MakeCharStreambuf("-0x1F", true);
    AttachCharStreambuf(hex);
    Require(RunGetifld(CharGetifld, hex, 0, digits) == 16 && std::strcmp(digits, "-1F") == 0, "_Getifld detects hex");
    auto octal = MakeCharStreambuf("017", true);
    AttachCharStreambuf(octal);
    Require(RunGetifld(CharGetifld, octal, 0, digits) == 8 && std::strcmp(digits, "17") == 0, "_Getifld detects octal");
    auto none = MakeCharStreambuf("x", true);
    AttachCharStreambuf(none);
    digits[0] = 'q';
    Require(RunGetifld(CharGetifld, none, DecFlag, digits) == 10 && digits[0] == '\0', "_Getifld clears the field without digits");
    auto wide = MakeWideStreambuf(u"42;", true);
    AttachWideStreambuf(wide);
    Require(RunGetifld(WideGetifld, wide, DecFlag, digits) == 10 && std::strcmp(digits, "42") == 0, "wide _Getifld decimal");
}

void CheckGetffldx() {
    auto* const classic = &_ZSt21_sceLibcClassicLocale_nid_postfix;
    GuestLocale::Facet facet{};
    char buffer[800]{};
    auto narrow = MakeCharStreambuf("0x1.8p2", true);
    AttachCharStreambuf(narrow);
    auto first = BeginIterator(&narrow.base);
    auto last = EndIterator();
    auto ios = MakeIos(HexFlag, classic);
    std::int32_t hexExp = 1000000000;
    Require(CharGetffldx(&facet, buffer, &first, &last, &ios, &hexExp) == 0 && hexExp == 0 && std::strcmp(buffer, "0x1.8p2") == 0, "_Getffldx hex field");
    auto wide = MakeWideStreambuf(u"-0XAp-1", true);
    AttachWideStreambuf(wide);
    first = BeginIterator(&wide.base);
    hexExp = 1000000000;
    Require(WideGetffldx(&facet, buffer, &first, &last, &ios, &hexExp) == 0 && hexExp == 0 && std::strcmp(buffer, "-0xAp-1") == 0, "wide _Getffldx hex field");
}

}

int main(int argc, char** argv) {
    Require(argc == 2, "expected libSceLibcInternal path");
#ifdef _WIN32
    g_library = LoadLibraryW(ArgumentPath(argv, 1).c_str());
#else
    g_library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
#endif
    Require(g_library != nullptr, "load libSceLibcInternal");
    const std::array<void*, 10> api{
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());

    CheckCharIntegers();
    CheckCharFloats();
    CheckWideNumbers();
    CheckPointerDoGet();
    CheckGetcat();
    CheckAdditionalEdgeCases();
    CheckDoGetBool();
    CheckGetifld();
    CheckGetffldx();
    std::puts("libc internal num_get do_get checks passed");
    return 0;
}
