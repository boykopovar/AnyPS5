#include "prx/libSceLibcInternal/include/ErrExports.hpp"
#include "prx/libc/GuestStringStorage.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

extern "C" {
extern GuestLocale::Implementation* _ZSt21_sceLibcClassicLocale_nid_postfix;
extern std::uint64_t _ZNSt8numpunctIwE2idE_nid_postfix;
extern std::uint64_t _ZNSt5ctypeIwE2idE_nid_postfix;
}

namespace {

constexpr std::int32_t Left = 0x2;
constexpr std::int32_t Internal = 0x8;
constexpr std::int32_t Hex = 0x40;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "wide num_put field: %s\n", message);
    std::abort();
}

template <typename Function>
bool Throws(Function&& function) {
    try {
        function();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

struct WideOutStreambuf {
    GuestLocale::Streambuf buffer{};
    char* putNext = nullptr;
    char* putEnd = nullptr;
    std::u16string accepted;
    bool fail = false;
};

int APS5_VABI WideOverflow(GuestLocale::Streambuf* buffer, int value) {
    auto* stream = reinterpret_cast<WideOutStreambuf*>(buffer);
    if (stream->fail) return -1;
    stream->accepted.push_back(static_cast<char16_t>(value));
    return value & 0xffff;
}

const GuestLocale::StreambufVtable g_wideOutVtable{{}, WideOverflow};

void ResetWide(WideOutStreambuf& stream, bool fail = false) {
    stream = WideOutStreambuf{};
    stream.buffer.vtable = &g_wideOutVtable;
    stream.buffer.putNext = &stream.putNext;
    stream.buffer.putEnd = &stream.putEnd;
    stream.fail = fail;
}

void APS5_VABI FacetNop(GuestLocale::Facet*) {}
void APS5_VABI FacetDelete(GuestLocale::Facet*) {}
void APS5_VABI FacetRetain(GuestLocale::Facet*) {}
GuestLocale::Facet* APS5_VABI FacetRelease(GuestLocale::Facet*) { return nullptr; }

std::string g_grouping;

std::uint16_t APS5_VABI GroupDecimalPoint(const GuestLocale::WideNumpunctFacet*) { return u'.'; }
std::uint16_t APS5_VABI GroupThousandsSep(const GuestLocale::WideNumpunctFacet*) { return u'\''; }
GuestLocale::String* APS5_VABI GroupGrouping(GuestLocale::String* result, const GuestLocale::WideNumpunctFacet*) { return LibcAssignCString_nid_no_patch(result, g_grouping.c_str()); }
GuestLocale::String* APS5_VABI GroupFalse(GuestLocale::String* result, const GuestLocale::WideNumpunctFacet*) { return LibcAssignCString_nid_no_patch(result, "false"); }
GuestLocale::String* APS5_VABI GroupTrue(GuestLocale::String* result, const GuestLocale::WideNumpunctFacet*) { return LibcAssignCString_nid_no_patch(result, "true"); }

const GuestLocale::WideNumpunctVtable g_wideGroupVtable{{FacetNop, FacetDelete, FacetRetain, FacetRelease}, GroupDecimalPoint, GroupThousandsSep, GroupGrouping, GroupFalse, GroupTrue};

const char* APS5_VABI CustomWidenRange(const GuestLocale::Facet*, const char* first, const char* last, std::uint16_t* destination) {
    for (; first != last; ++first, ++destination) {
        *destination = static_cast<std::uint16_t>(*first == 'a' ? u'A' : static_cast<unsigned char>(*first));
    }
    return last;
}

using WideIput = GuestLocale::OutputIterator (APS5_VABI*)(const GuestLocale::Facet*, GuestLocale::OutputIterator, GuestLocale::IosBase*, std::uint16_t, char*, std::size_t);
const WideIput WideIntegerPut = _ZNKSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE5_IputES3_RSt8ios_basewPcm_nid_postfix;

std::u16string PutWideInteger(GuestLocale::Implementation** locale, std::int32_t flags, std::int32_t width, const char* digits) {
    GuestLocale::IosBase ios{};
    ios.flags = flags;
    ios.width = width;
    ios.locale = locale;
    WideOutStreambuf stream;
    ResetWide(stream);
    std::string buffer(digits);
    const GuestLocale::OutputIterator out = WideIntegerPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, &ios, u'*', buffer.data(), buffer.size());
    Require(!out.failed && out.buffer == &stream.buffer, "wide _Iput returns the iterator it wrote through");
    Require(ios.width == 0, "wide _Iput resets the stream width");
    return stream.accepted;
}

void CheckAdjustment() {
    GuestLocale::Implementation** classic = &_ZSt21_sceLibcClassicLocale_nid_postfix;
    Require(PutWideInteger(classic, 0, 6, "-42") == u"***-42", "wide _Iput pads on the left by default");
    Require(PutWideInteger(classic, Internal, 6, "-42") == u"-***42", "wide _Iput pads after the sign for internal");
    Require(PutWideInteger(classic, Left, 6, "-42") == u"-42***", "wide _Iput pads on the right for left");
    Require(PutWideInteger(classic, Left | Internal, 6, "+7") == u"****+7", "wide _Iput treats a mixed adjustfield as right");
    Require(PutWideInteger(classic, Hex | Internal, 8, "0x1f") == u"0x****1f", "wide _Iput keeps the hex prefix before internal fill");
    Require(PutWideInteger(classic, Hex | Internal, 8, "-0X1F") == u"-0X***1F", "wide _Iput keeps the sign and hex prefix before internal fill");
    Require(PutWideInteger(classic, Internal, 6, "0x1f") == u"**0x1f", "wide _Iput sees no hex prefix without the hex base");
    Require(PutWideInteger(classic, 0, 2, "12345") == u"12345", "wide _Iput does not truncate to the width");
    Require(PutWideInteger(classic, 0, -3, "9") == u"9", "wide _Iput ignores a negative width");
    Require(PutWideInteger(classic, 0, 3, "") == u"***", "wide _Iput fills an empty field");
}

void CheckGroupingAndWiden() {
    const std::uint64_t savedPunctId = _ZNSt8numpunctIwE2idE_nid_postfix;
    const std::uint64_t savedCtypeId = _ZNSt5ctypeIwE2idE_nid_postfix;
    if (_ZNSt8numpunctIwE2idE_nid_postfix == 0) _ZNSt8numpunctIwE2idE_nid_postfix = 1;
    if (_ZNSt5ctypeIwE2idE_nid_postfix == 0) _ZNSt5ctypeIwE2idE_nid_postfix = 2;
    const std::uint64_t punctId = _ZNSt8numpunctIwE2idE_nid_postfix;
    const std::uint64_t ctypeId = _ZNSt5ctypeIwE2idE_nid_postfix;
    GuestLocale::WideNumpunctFacet punct{{&g_wideGroupVtable.facet, 1, 0}, nullptr, u'.', u'\'', nullptr, nullptr};
    GuestLocale::WideCtypeVtable ctypeVtable{};
    ctypeVtable.facet = {FacetNop, FacetDelete, FacetRetain, FacetRelease};
    ctypeVtable.widenMethods[1] = reinterpret_cast<const void*>(CustomWidenRange);
    GuestLocale::Facet ctypeFacet{&ctypeVtable.facet, 1, 0};
    const std::size_t maxId = punctId > ctypeId ? punctId : ctypeId;
    std::vector<GuestLocale::Facet*> facets(maxId + 1, nullptr);
    facets[punctId] = &punct.base;
    facets[ctypeId] = &ctypeFacet;
    GuestLocale::Implementation implementation{{nullptr, 1, 0}, facets.data(), facets.size(), 0, false, "C"};
    GuestLocale::Implementation* locale = &implementation;
    g_grouping = "\3";
    Require(PutWideInteger(&locale, 0, 0, "1234567") == u"1'234'567", "wide _Iput repeats the last group");
    Require(PutWideInteger(&locale, 0, 0, "-1234") == u"-1'234", "wide _Iput does not group the sign");
    Require(PutWideInteger(&locale, 0, 0, "123") == u"123", "wide _Iput inserts no separator in a single group");
    Require(PutWideInteger(&locale, Hex, 0, "0x12a45") == u"0x12'A45", "wide _Iput widens through ctype<wchar_t> and does not group hex prefix");
    Require(PutWideInteger(&locale, Internal, 10, "-12345") == u"-***12'345", "wide _Iput pads the grouped field");
    g_grouping = "\1\2";
    Require(PutWideInteger(&locale, 0, 0, "12345") == u"12'34'5", "wide _Iput follows each group in turn");
    g_grouping = "\2\x7f";
    Require(PutWideInteger(&locale, 0, 0, "12345") == u"123'45", "wide _Iput stops at CHAR_MAX");
    Require(PutWideInteger(&locale, 0, 0, "1234567") == u"12345'67", "wide _Iput does not repeat after CHAR_MAX");
    g_grouping = "\x7f";
    Require(PutWideInteger(&locale, 0, 0, "12345") == u"12345", "wide _Iput does not group when first group is CHAR_MAX");
    g_grouping = "";
    _ZNSt8numpunctIwE2idE_nid_postfix = 0;
    _ZNSt5ctypeIwE2idE_nid_postfix = 0;
    GuestLocale::Implementation emptyImpl{{nullptr, 1, 0}, nullptr, 0, 0, false, "C"};
    GuestLocale::Implementation* emptyLocale = &emptyImpl;
    Require(PutWideInteger(&emptyLocale, 0, 0, "12345") == u"12345", "wide _Iput initializes zero facet IDs lazily");
    Require(_ZNSt8numpunctIwE2idE_nid_postfix != 0 && _ZNSt5ctypeIwE2idE_nid_postfix != 0, "wide _Iput assigns nonzero facet IDs");
    _ZNSt8numpunctIwE2idE_nid_postfix = savedPunctId;
    _ZNSt5ctypeIwE2idE_nid_postfix = savedCtypeId;
}

void CheckErrors() {
    GuestLocale::Implementation** classic = &_ZSt21_sceLibcClassicLocale_nid_postfix;
    GuestLocale::IosBase ios{};
    ios.locale = classic;
    WideOutStreambuf stream;
    ResetWide(stream, true);
    char digit = '7';
    const GuestLocale::OutputIterator out = WideIntegerPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, &ios, u'*', &digit, 1);
    Require(out.failed, "wide _Iput marks iterator failed when overflow fails");
    Require(Throws([&] { WideIntegerPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, nullptr, u'*', &digit, 1); }), "wide _Iput rejects null stream");
    GuestLocale::IosBase noLocale{};
    Require(Throws([&] { WideIntegerPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, &noLocale, u'*', &digit, 1); }), "wide _Iput rejects stream without locale");
    Require(Throws([&] { WideIntegerPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, &ios, u'*', nullptr, 1); }), "wide _Iput rejects null digits with positive count");
}

GuestLocale::String g_malformedGrouping{};
unsigned g_freeCalls = 0;
std::set<void*> g_live;
void* g_trappedDigitsPage = nullptr;
std::size_t g_trappedDigitsPageSize = 0;
unsigned g_trappedDigitsReadCalls = 0;

void ResolveTrappedDigitsHook(std::uintptr_t address, std::size_t) {
    if (g_trappedDigitsPage) {
        const auto base = reinterpret_cast<std::uintptr_t>(g_trappedDigitsPage);
        if (address >= base && address < base + g_trappedDigitsPageSize) {
            ++g_trappedDigitsReadCalls;
#ifdef _WIN32
            DWORD previous = 0;
            Require(VirtualProtect(g_trappedDigitsPage, g_trappedDigitsPageSize, PAGE_READWRITE, &previous) != 0, "unprotect trapped digits");
#else
            Require(mprotect(g_trappedDigitsPage, g_trappedDigitsPageSize, PROT_READ | PROT_WRITE) == 0, "unprotect trapped digits");
#endif
        }
    }
    errno = 96;
}

GuestLocale::String* APS5_VABI MalformedGrouping(GuestLocale::String* result, const GuestLocale::WideNumpunctFacet*) {
    *result = g_malformedGrouping;
    return result;
}

template <typename Function>
bool ThrowsInvalidArgument(Function&& function) {
    errno = 79;
    try {
        function();
    } catch (const std::invalid_argument&) {
        return errno == 79;
    }
    return false;
}

void CheckGuestPointers() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t page = static_cast<std::size_t>(info.dwPageSize);
    auto* region = static_cast<unsigned char*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(region != nullptr, "allocate test pages");
#else
    const std::size_t page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    auto* region = static_cast<unsigned char*>(mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(region != MAP_FAILED, "allocate test pages");
#endif
    auto* roPage = region;
    auto* guard = region + page;

    GuestLocale::Implementation** classic = &_ZSt21_sceLibcClassicLocale_nid_postfix;
    GuestLocale::IosBase roIosInit{};
    roIosInit.locale = classic;
    roIosInit.width = 4;
    std::memcpy(roPage, &roIosInit, sizeof(roIosInit));
    auto* roLargePtr = roPage + 256;
    void* roLargeRaw = roPage + 256 - GuestStringStorage::AllocationAlignment;
    std::memcpy(roLargePtr - sizeof(void*), &roLargeRaw, sizeof(roLargeRaw));
    roLargePtr[0] = 3;
    roLargePtr[1] = 0;
    GuestLocale::Facet* builtinPunct = nullptr;
    _ZNSt8numpunctIwE7_GetcatEPPKNSt6locale5facetEPKS1__nid_postfix(&builtinPunct, nullptr);
    Require(builtinPunct != nullptr, "resolve built-in wide numpunct facet");
    auto* straddlingPunct = reinterpret_cast<GuestLocale::Facet*>(guard - sizeof(GuestLocale::Facet));
    std::memcpy(straddlingPunct, builtinPunct, sizeof(GuestLocale::Facet));
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(roPage, page, PAGE_READONLY, &previous) != 0, "protect readonly page");
    Require(VirtualProtect(guard, page, PAGE_NOACCESS, &previous) != 0, "protect guard page");
#else
    Require(mprotect(roPage, page, PROT_READ) == 0, "protect readonly page");
    Require(mprotect(guard, page, PROT_NONE) == 0, "protect guard page");
#endif

    WideOutStreambuf stream;

    ResetWide(stream);
    char digit = '7';
    Require(ThrowsInvalidArgument([&] {
        WideIntegerPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, reinterpret_cast<GuestLocale::IosBase*>(guard), u'*', &digit, 1);
    }), "rejects guard-page stream");
    Require(stream.accepted.empty(), "guard-page stream emits no output");

    Require(ThrowsInvalidArgument([&] {
        WideIntegerPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, reinterpret_cast<GuestLocale::IosBase*>(roPage), u'*', &digit, 1);
    }), "rejects read-only stream");
    Require(stream.accepted.empty(), "read-only stream emits no output");

    GuestLocale::IosBase badLocalePtr{};
    badLocalePtr.locale = reinterpret_cast<GuestLocale::Implementation**>(guard);
    Require(ThrowsInvalidArgument([&] {
        WideIntegerPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, &badLocalePtr, u'*', &digit, 1);
    }), "rejects guard-page locale pointer");

    GuestLocale::Implementation* guardImpl = reinterpret_cast<GuestLocale::Implementation*>(guard);
    GuestLocale::IosBase badLocaleImpl{};
    badLocaleImpl.locale = &guardImpl;
    Require(ThrowsInvalidArgument([&] {
        WideIntegerPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, &badLocaleImpl, u'*', &digit, 1);
    }), "rejects guard-page locale implementation");

    GuestLocale::Implementation badFacetsImpl{{nullptr, 1, 0}, reinterpret_cast<GuestLocale::Facet**>(guard), 64, 0, false, "C"};
    GuestLocale::Implementation* badFacetsPtr = &badFacetsImpl;
    GuestLocale::IosBase badFacetsIos{};
    badFacetsIos.locale = &badFacetsPtr;
    Require(ThrowsInvalidArgument([&] {
        WideIntegerPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, &badFacetsIos, u'*', &digit, 1);
    }), "rejects guard-page facets table");

    GuestLocale::IosBase validIos{};
    validIos.locale = classic;
    Require(ThrowsInvalidArgument([&] {
        WideIntegerPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, &validIos, u'*', reinterpret_cast<char*>(guard), 4);
    }), "rejects guard-page digits");
    Require(ThrowsInvalidArgument([&] {
        WideIntegerPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, &validIos, u'*', reinterpret_cast<char*>(guard), std::size_t{1} << 40);
    }), "rejects huge guard-page digit count without bad_alloc");

    const std::size_t prefixPages = 16;
#ifdef _WIN32
    auto* prefixRegion = static_cast<unsigned char*>(VirtualAlloc(nullptr, page * (prefixPages + 1), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(prefixRegion != nullptr, "allocate prefix test pages");
    std::memset(prefixRegion, '5', page * prefixPages);
    Require(VirtualProtect(prefixRegion + page * prefixPages, page, PAGE_NOACCESS, &previous) != 0, "protect prefix guard page");
#else
    auto* prefixRegion = static_cast<unsigned char*>(mmap(nullptr, page * (prefixPages + 1), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(prefixRegion != MAP_FAILED, "allocate prefix test pages");
    std::memset(prefixRegion, '5', page * prefixPages);
    Require(mprotect(prefixRegion + page * prefixPages, page, PROT_NONE) == 0, "protect prefix guard page");
#endif
    Require(ThrowsInvalidArgument([&] {
        WideIntegerPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, &validIos, u'*', reinterpret_cast<char*>(prefixRegion), page * prefixPages + 16);
    }), "rejects large readable prefix followed by guard page before allocation");
    Require(stream.accepted.empty(), "rejected prefix-plus-guard digits emit no output");

    prefixRegion[0] = '4';
    prefixRegion[1] = '2';
#ifdef _WIN32
    Require(VirtualProtect(prefixRegion, page, PAGE_NOACCESS, &previous) != 0, "arm trapped digits page");
#else
    Require(mprotect(prefixRegion, page, PROT_NONE) == 0, "arm trapped digits page");
#endif
    g_trappedDigitsPage = prefixRegion;
    g_trappedDigitsPageSize = page;
    g_trappedDigitsReadCalls = 0;
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(ResolveTrappedDigitsHook);
    ResetWide(stream);
    validIos.width = 4;
    errno = 74;
    const GuestLocale::OutputIterator trappedOut = WideIntegerPut(
        nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, &validIos, u'*', reinterpret_cast<char*>(prefixRegion), 2);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    g_trappedDigitsPage = nullptr;
    Require(errno == 74 && g_trappedDigitsReadCalls == 1, "read-trapped digits prepared once and preserved errno");
    Require(!trappedOut.failed && stream.accepted == u"**42" && validIos.width == 0, "read-trapped digits formatted cleanly");
    ResetWide(stream);
#ifdef _WIN32
    Require(VirtualFree(prefixRegion, 0, MEM_RELEASE) != 0, "release prefix test pages");
#else
    Require(munmap(prefixRegion, page * (prefixPages + 1)) == 0, "release prefix test pages");
#endif

    const std::uint64_t savedPunctId = _ZNSt8numpunctIwE2idE_nid_postfix;
    const std::uint64_t savedCtypeId = _ZNSt5ctypeIwE2idE_nid_postfix;
    if (_ZNSt8numpunctIwE2idE_nid_postfix == 0) _ZNSt8numpunctIwE2idE_nid_postfix = 1;
    if (_ZNSt5ctypeIwE2idE_nid_postfix == 0) _ZNSt5ctypeIwE2idE_nid_postfix = 2;
    const std::uint64_t punctId = _ZNSt8numpunctIwE2idE_nid_postfix;
    const std::uint64_t ctypeId = _ZNSt5ctypeIwE2idE_nid_postfix;
    const std::size_t maxId = punctId > ctypeId ? punctId : ctypeId;
    std::vector<GuestLocale::Facet*> facets(maxId + 1, nullptr);
    GuestLocale::Implementation customImpl{{nullptr, 1, 0}, facets.data(), facets.size(), 0, false, "C"};
    GuestLocale::Implementation* customLocale = &customImpl;
    GuestLocale::IosBase customIos{};
    customIos.locale = &customLocale;

    GuestLocale::WideCtypeVtable nonExecCtypeVtable{};
    nonExecCtypeVtable.facet = {FacetNop, FacetDelete, FacetRetain, FacetRelease};
    nonExecCtypeVtable.widenMethods[1] = roPage;
    GuestLocale::Facet badCtypeFacet{&nonExecCtypeVtable.facet, 1, 0};
    facets[ctypeId] = &badCtypeFacet;
    Require(ThrowsInvalidArgument([&] {
        WideIntegerPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, &customIos, u'*', &digit, 1);
    }), "rejects non-executable ctype widenRange callback");

    facets[ctypeId] = nullptr;
    GuestLocale::WideNumpunctVtable nonExecGroupingVtable = g_wideGroupVtable;
    nonExecGroupingVtable.grouping = reinterpret_cast<decltype(nonExecGroupingVtable.grouping)>(roPage);
    GuestLocale::WideNumpunctFacet badGroupingPunct{{&nonExecGroupingVtable.facet, 1, 0}, nullptr, u'.', u'\'', nullptr, nullptr};
    facets[punctId] = &badGroupingPunct.base;
    Require(ThrowsInvalidArgument([&] {
        WideIntegerPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, &customIos, u'*', &digit, 1);
    }), "rejects non-executable numpunct grouping callback");

    g_grouping = "\3";
    GuestLocale::WideNumpunctVtable nonExecSepVtable = g_wideGroupVtable;
    nonExecSepVtable.thousandsSep = reinterpret_cast<decltype(nonExecSepVtable.thousandsSep)>(roPage);
    GuestLocale::WideNumpunctFacet badSepPunct{{&nonExecSepVtable.facet, 1, 0}, nullptr, u'.', u'\'', nullptr, nullptr};
    facets[punctId] = &badSepPunct.base;
    char fourDigits[] = "1234";
    Require(ThrowsInvalidArgument([&] {
        WideIntegerPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, &customIos, u'*', fourDigits, 4);
    }), "rejects non-executable numpunct thousandsSep callback");
    g_grouping.clear();

    facets[punctId] = reinterpret_cast<GuestLocale::Facet*>(guard);
    Require(ThrowsInvalidArgument([&] {
        WideIntegerPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, &customIos, u'*', &digit, 1);
    }), "rejects guard-page numpunct facet");

    facets[punctId] = straddlingPunct;
    Require(ThrowsInvalidArgument([&] {
        WideIntegerPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, &customIos, u'*', &digit, 1);
    }), "rejects wide numpunct facet whose derived fields extend into guard page");

    GuestLocale::WideNumpunctVtable malformedGroupingVtable = g_wideGroupVtable;
    malformedGroupingVtable.grouping = MalformedGrouping;
    GuestLocale::WideNumpunctFacet malformedPunct{{&malformedGroupingVtable.facet, 1, 0}, nullptr, u'.', u'\'', nullptr, nullptr};
    facets[punctId] = &malformedPunct.base;

    g_freeCalls = 0;
    g_malformedGrouping = {};
    g_malformedGrouping.pointer = reinterpret_cast<char*>(guard);
    g_malformedGrouping.size = 4;
    g_malformedGrouping.capacity = 32;
    Require(ThrowsInvalidArgument([&] {
        WideIntegerPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, &customIos, u'*', &digit, 1);
    }), "rejects unreadable heap grouping string without releasing");
    Require(g_freeCalls == 0, "unreadable heap grouping string did not invoke free");

    g_malformedGrouping = {};
    g_malformedGrouping.pointer = reinterpret_cast<char*>(guard);
    g_malformedGrouping.size = 4;
    g_malformedGrouping.capacity = GuestStringStorage::LargeAllocation;
    Require(ThrowsInvalidArgument([&] {
        WideIntegerPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, &customIos, u'*', &digit, 1);
    }), "rejects unreadable large-allocation grouping string without releasing");
    Require(g_freeCalls == 0, "unreadable large-allocation grouping string did not invoke free");

    g_malformedGrouping = {};
    g_malformedGrouping.pointer = reinterpret_cast<char*>(guard);
    g_malformedGrouping.size = 64;
    g_malformedGrouping.capacity = 32;
    Require(ThrowsInvalidArgument([&] {
        WideIntegerPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, &customIos, u'*', &digit, 1);
    }), "rejects oversized grouping string without releasing");
    Require(g_freeCalls == 0, "oversized grouping string did not invoke free");

    alignas(GuestStringStorage::AllocationAlignment) std::array<std::byte, 256> fakeLarge{};
    auto* alignedBase = fakeLarge.data() + GuestStringStorage::AllocationAlignment;
    void* bogusRaw = reinterpret_cast<void*>(guard);
    std::memcpy(alignedBase - sizeof(void*), &bogusRaw, sizeof(bogusRaw));
    alignedBase[0] = std::byte{3};
    alignedBase[1] = std::byte{0};
    g_malformedGrouping = {};
    g_malformedGrouping.pointer = reinterpret_cast<char*>(alignedBase);
    g_malformedGrouping.size = 1;
    g_malformedGrouping.capacity = GuestStringStorage::LargeAllocation;
    Require(ThrowsInvalidArgument([&] {
        WideIntegerPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, &customIos, u'*', &digit, 1);
    }), "rejects forged large-allocation header without releasing");
    Require(g_freeCalls == 0, "forged large-allocation header did not invoke free");

    g_malformedGrouping = {};
    g_malformedGrouping.pointer = reinterpret_cast<char*>(roLargePtr);
    g_malformedGrouping.size = 1;
    g_malformedGrouping.capacity = GuestStringStorage::LargeAllocation - 1;
    Require(ThrowsInvalidArgument([&] {
        WideIntegerPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, &customIos, u'*', &digit, 1);
    }), "rejects read-only large-allocation grouping string with matching header without releasing");
    Require(g_freeCalls == 0, "read-only large-allocation grouping string did not invoke free");

    g_malformedGrouping = {};
    g_malformedGrouping.pointer = reinterpret_cast<char*>(roPage + page - 1);
    g_malformedGrouping.size = 1;
    g_malformedGrouping.capacity = 32;
    Require(ThrowsInvalidArgument([&] {
        WideIntegerPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, &customIos, u'*', &digit, 1);
    }), "rejects heap grouping string with unreadable terminator or read-only storage without releasing");
    Require(g_freeCalls == 0, "read-only or terminator-straddling grouping string did not invoke free");

    const std::size_t liveBeforeLarge = g_live.size();
    char* genuineLarge = static_cast<char*>(GuestStringStorage::Allocate(GuestStringStorage::LargeAllocation));
    genuineLarge[0] = 3;
    genuineLarge[1] = '\0';
    g_malformedGrouping = {};
    g_malformedGrouping.pointer = genuineLarge;
    g_malformedGrouping.size = 1;
    g_malformedGrouping.capacity = GuestStringStorage::LargeAllocation - 1;
    ResetWide(stream);
    char groupedDigits[] = "1234";
    const GuestLocale::OutputIterator largeOut = WideIntegerPut(
        nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, &customIos, u'*', groupedDigits, 4);
    Require(!largeOut.failed && stream.accepted == u"1'234", "genuine large-allocation grouping formats and releases cleanly");
    Require(g_freeCalls == 1 && g_live.size() == liveBeforeLarge, "genuine large-allocation grouping freed exact raw base once");

    _ZNSt8numpunctIwE2idE_nid_postfix = savedPunctId;
    _ZNSt5ctypeIwE2idE_nid_postfix = savedCtypeId;

#ifdef _WIN32
    Require(VirtualFree(region, 0, MEM_RELEASE) != 0, "release test pages");
#else
    Require(munmap(region, page * 2) == 0, "release test pages");
#endif
}

void* APS5_VABI TestAllocate(std::size_t size) {
    void* pointer = std::malloc(size ? size : 1);
    if (pointer) g_live.insert(pointer);
    return pointer;
}
void APS5_VABI TestFree(void* pointer) {
    if (!pointer) return;
    ++g_freeCalls;
    if (g_live.erase(pointer) != 1) std::abort();
    std::free(pointer);
}
void* APS5_VABI TestCalloc(std::size_t count, std::size_t size) {
    void* pointer = std::calloc(count, size);
    if (pointer) g_live.insert(pointer);
    return pointer;
}
void* APS5_VABI TestReallocate(void* pointer, std::size_t size) {
    if (pointer) g_live.erase(pointer);
    void* next = std::realloc(pointer, size);
    if (next) g_live.insert(next);
    return next;
}
void* APS5_VABI TestAlign(std::size_t, std::size_t size) { return TestAllocate(size); }
void* APS5_VABI TestRealign(void* pointer, std::size_t size, std::size_t) { return TestReallocate(pointer, size); }
int APS5_VABI TestPosixAlign(void** pointer, std::size_t, std::size_t size) {
    *pointer = TestAllocate(size);
    return *pointer ? 0 : 12;
}

}

int main() {
    const std::array<void*, 10> api{
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());
    CheckAdjustment();
    CheckGroupingAndWiden();
    CheckErrors();
    CheckGuestPointers();
    std::puts("libc internal wide num_put field checks passed");
    return 0;
}
