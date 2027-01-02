#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libSceLibcInternal/include/InventoryExports6.hpp"
#include "prx/libSceLibcInternal/include/PendingExports.hpp"
#include "prx/libc/GuestStringStorage.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/SonyCrt.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "tests/GuardedBuffer.hpp"
#include <array>
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

extern "C" {
extern std::uint64_t _ZNSt5ctypeIwE2idE_nid_postfix;
}

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "libc internal money_get<wchar_t>: %s\n", message);
    std::abort();
}

template<typename Function>
bool Throws(Function function) {
    try {
        function();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

template<typename Function>
bool ThrowsGuestFault(Function function) {
    try {
        function();
    } catch (const std::runtime_error& error) {
        return std::strstr(error.what(), "called with an input the console module faults on") != nullptr;
    }
    return false;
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

void APS5_VABI TestFacetNop(GuestLocale::Facet*) {}
GuestLocale::Facet* APS5_VABI TestFacetRelease(GuestLocale::Facet*) { return nullptr; }
const GuestLocale::FacetVtable g_testFacet{TestFacetNop, TestFacetNop, TestFacetNop, TestFacetRelease};

struct WideInputStreambufVtable {
    const void* reserved[7];
    int (APS5_VABI *underflow)(GuestLocale::Streambuf* self);
    int (APS5_VABI *uflow)(GuestLocale::Streambuf* self);
};

struct WideTestStreambuf {
    GuestLocale::Streambuf buffer;
    std::vector<std::uint16_t> units;
    std::size_t position;
    char* nextPtr;
    char* endPtr;
    int underflowCalls;
};

int APS5_VABI WideTestUnderflow(GuestLocale::Streambuf* self) {
    auto* stream = reinterpret_cast<WideTestStreambuf*>(self);
    ++stream->underflowCalls;
    if (stream->position >= stream->units.size()) return -1;
    return static_cast<int>(stream->units[stream->position]);
}

int APS5_VABI WideTestUflow(GuestLocale::Streambuf* self) {
    auto* stream = reinterpret_cast<WideTestStreambuf*>(self);
    if (stream->position >= stream->units.size()) return -1;
    return static_cast<int>(stream->units[stream->position++]);
}

const WideInputStreambufVtable g_wideInputVtable{{}, WideTestUnderflow, WideTestUflow};

struct WideInputIterLayout {
    GuestLocale::Streambuf* buffer;
    bool got;
    std::uint16_t value;
};

GuestLocale::InputIterator MakeWideIter(GuestLocale::Streambuf* buffer) {
    WideInputIterLayout state{buffer, buffer == nullptr, 0};
    GuestLocale::InputIterator out{};
    std::memcpy(&out, &state, sizeof(out));
    return out;
}

std::vector<std::uint16_t> AsciiToWide(const char* text) {
    std::vector<std::uint16_t> out;
    for (const char* p = text; *p != '\0'; ++p) {
        out.push_back(static_cast<std::uint16_t>(static_cast<unsigned char>(*p)));
    }
    return out;
}

WideTestStreambuf MakeBufferedWide(std::vector<std::uint16_t> units) {
    WideTestStreambuf sb{};
    sb.units = std::move(units);
    sb.position = sb.units.size();
    sb.buffer.vtable = reinterpret_cast<const GuestLocale::StreambufVtable*>(&g_wideInputVtable);
    return sb;
}

void BindBufferedWide(WideTestStreambuf& sb) {
    sb.nextPtr = sb.units.empty() ? nullptr : reinterpret_cast<char*>(sb.units.data());
    sb.endPtr = sb.units.empty() ? nullptr : reinterpret_cast<char*>(sb.units.data() + sb.units.size());
    sb.buffer.reserved[6] = &sb.nextPtr;
    sb.buffer.reservedCounts[2] = &sb.endPtr;
}

WideTestStreambuf MakeVirtualWide(std::vector<std::uint16_t> units) {
    WideTestStreambuf sb{};
    sb.units = std::move(units);
    sb.position = 0;
    sb.buffer.vtable = reinterpret_cast<const GuestLocale::StreambufVtable*>(&g_wideInputVtable);
    return sb;
}

std::string ReadNarrowGuestString(const GuestLocale::String& value) {
    const char* data = value.capacity > GuestLocale::StringInlineCapacity ? value.pointer : value.buffer;
    return std::string(data, value.size);
}

std::vector<std::uint16_t> ReadWideGuestString(const GuestLocale::String& value) {
    constexpr std::size_t wideInline = 7;
    const auto* data = value.capacity > wideInline
        ? reinterpret_cast<const std::uint16_t*>(value.pointer)
        : reinterpret_cast<const std::uint16_t*>(value.buffer);
    return std::vector<std::uint16_t>(data, data + value.size);
}

void ReleaseWideGuestString(GuestLocale::String& value) {
    constexpr std::size_t wideInline = 7;
    if (value.capacity > wideInline && value.pointer != nullptr) {
        GuestStringStorage::Deallocate(value.pointer, (value.capacity + 1) * sizeof(std::uint16_t));
    }
    value = {};
    value.capacity = wideInline;
}

GuestLocale::String MakeEmptyWideGuestString() {
    GuestLocale::String s{};
    s.capacity = 7;
    return s;
}

bool APS5_VABI FullwidthIs(const GuestLocale::Facet*, short mask, std::uint16_t ch) {
    if ((mask & 0x44) != 0) return ch == 0x3000 || ch == 0x0020;
    return false;
}

const char* APS5_VABI FullwidthWidenRange(const GuestLocale::Facet*, const char* first, const char* last, std::uint16_t* dst) {
    for (const char* p = first; p != last; ++p, ++dst) {
        if (*p >= '0' && *p <= '9') *dst = static_cast<std::uint16_t>(0xff10 + (*p - '0'));
        else if (*p == '-') *dst = 0x2212;
        else *dst = static_cast<std::uint16_t>(static_cast<unsigned char>(*p));
    }
    return last;
}

std::uint16_t APS5_VABI SingleWiden(const GuestLocale::Facet*, char ch) {
    if (ch >= '0' && ch <= '9') return static_cast<std::uint16_t>(0x0660 + (ch - '0'));
    if (ch == '-') return 0x2013;
    return static_cast<std::uint16_t>(static_cast<unsigned char>(ch));
}

void CheckEndToEndDispatchAndParsing() {
    GuestLocale::Facet moneyFacet{};
    _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC2Em_nid_postfix(&moneyFacet, 1);
    GuestLocale::IosBase stream{};

    {
        auto sb = MakeBufferedWide(AsciiToWide("- \t 42xyz"));
        BindBufferedWide(sb);
        GuestLocale::InputIterator first = MakeWideIter(&sb.buffer);
        GuestLocale::InputIterator last = MakeWideIter(nullptr);
        std::uint16_t units[11]{};
        GuestLocale::String result{};
        _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE8_GetmfldERS3_S5_bRSt8ios_basePw_nid_postfix(&result, &moneyFacet, &first, &last, false, &stream, units);
        Require(ReadNarrowGuestString(result) == "-42", "_Getmfld parses negative digits with optional space and stops at trailing char");
        const auto expectedUnits = AsciiToWide("0123456789-");
        Require(std::memcmp(units, expectedUnits.data(), sizeof(units)) == 0, "_Getmfld writes classic wide digit and minus atoms");
        WideInputIterLayout after{};
        std::memcpy(&after, &first, sizeof(after));
        Require(after.buffer == &sb.buffer && after.got && after.value == static_cast<std::uint16_t>('x'), "_Getmfld leaves iterator on first trailing character");
        GuestLocale::ReleaseStringStorage(result);
    }

    {
        auto sb = MakeVirtualWide(AsciiToWide("-4096"));
        GuestLocale::InputIterator first = MakeWideIter(&sb.buffer);
        GuestLocale::InputIterator last = MakeWideIter(nullptr);
        std::uint16_t units[11]{};
        GuestLocale::String result{};
        _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE8_GetmfldERS3_S5_bRSt8ios_basePw_nid_postfix(&result, &moneyFacet, &first, &last, true, &stream, units);
        Require(ReadNarrowGuestString(result) == "-4096", "_Getmfld parses through virtual underflow/uflow");
        GuestLocale::ReleaseStringStorage(result);
    }

    {
        auto sb = MakeVirtualWide(AsciiToWide("75"));
        char oneByte[2]{};
        sb.nextPtr = oneByte;
        sb.endPtr = oneByte + 1;
        sb.buffer.reserved[6] = &sb.nextPtr;
        sb.buffer.reservedCounts[2] = &sb.endPtr;
        std::int32_t state = 0;
        long double value = 0.0L;
        _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE3getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix(&moneyFacet, MakeWideIter(&sb.buffer), MakeWideIter(nullptr), false, &stream, &state, &value);
        Require(state == 1 && value == 75.0L && sb.underflowCalls > 0, "1-byte buffered tail falls back to virtual underflow");
    }

    {
        errno = 41;
        auto sb = MakeBufferedWide(AsciiToWide("-6789"));
        BindBufferedWide(sb);
        std::int32_t state = 4;
        long double value = 99.0L;
        _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE3getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix(&moneyFacet, MakeWideIter(&sb.buffer), MakeWideIter(nullptr), false, &stream, &state, &value);
        Require(state == 5 && value == -6789.0L && errno == 41, "get(long double) dispatches through vtable, preserves existing state bits and errno");
    }

    {
        auto sb = MakeBufferedWide(AsciiToWide("-0"));
        BindBufferedWide(sb);
        std::int32_t state = 0;
        long double value = 5.0L;
        _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix(&moneyFacet, MakeWideIter(&sb.buffer), MakeWideIter(nullptr), false, &stream, &state, &value);
        Require(state == 1 && value == 0.0L && std::signbit(value), "do_get(long double) preserves negative zero");
    }

    {
        GuestLocale::IosBase showbaseStream{};
        showbaseStream.flags = 0x80;
        auto sb = MakeBufferedWide(AsciiToWide("0042rest"));
        BindBufferedWide(sb);
        std::int32_t state = 0;
        long double value = 0.0L;
        GuestLocale::InputIterator out = _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix(&moneyFacet, MakeWideIter(&sb.buffer), MakeWideIter(nullptr), true, &showbaseStream, &state, &value);
        WideInputIterLayout after{};
        std::memcpy(&after, &out, sizeof(after));
        Require(state == 0 && value == 42.0L && after.buffer == &sb.buffer && after.value == static_cast<std::uint16_t>('r'), "do_get(long double) stops before trailing characters with showbase and intl");
    }

    {
        for (const char* badText : {"", "-", "xyz"}) {
            auto sb = MakeBufferedWide(AsciiToWide(badText));
            BindBufferedWide(sb);
            std::int32_t state = 0;
            long double value = 123.0L;
            _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix(&moneyFacet, MakeWideIter(&sb.buffer), MakeWideIter(nullptr), false, &stream, &state, &value);
            const std::int32_t expectedState = std::strcmp(badText, "xyz") == 0 ? 2 : 3;
            Require(state == expectedState && value == 123.0L, "do_get(long double) sets failbit/eofbit and preserves value on invalid/empty input");
        }
    }

    {
        errno = 43;
        auto sb = MakeBufferedWide(std::vector<std::uint16_t>(5000, static_cast<std::uint16_t>('9')));
        BindBufferedWide(sb);
        std::int32_t state = 0;
        long double value = 77.0L;
        _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix(&moneyFacet, MakeWideIter(&sb.buffer), MakeWideIter(nullptr), false, &stream, &state, &value);
        Require(state == 3 && value == 77.0L && errno == 43, "do_get(long double) sets failbit and eofbit on overflow while preserving value and errno");
    }

    {
        auto sb = MakeBufferedWide(AsciiToWide("12345678901234567890"));
        BindBufferedWide(sb);
        std::int32_t state = 4;
        GuestLocale::String digits = MakeEmptyWideGuestString();
        _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE3getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERSbIwS2_SaIwEE_nid_postfix(&moneyFacet, MakeWideIter(&sb.buffer), MakeWideIter(nullptr), false, &stream, &state, &digits);
        Require(state == 5 && ReadWideGuestString(digits) == AsciiToWide("12345678901234567890"), "get(wstring) assigns heap-allocated long wide digit strings");

        auto emptySb = MakeBufferedWide({});
        BindBufferedWide(emptySb);
        state = 0;
        _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERSbIwS2_SaIwEE_nid_postfix(&moneyFacet, MakeWideIter(&emptySb.buffer), MakeWideIter(nullptr), false, &stream, &state, &digits);
        Require(state == 3 && ReadWideGuestString(digits) == AsciiToWide("12345678901234567890"), "do_get(wstring) preserves existing string on empty input");
        ReleaseWideGuestString(digits);
    }
}

void CheckCustomWideCtype() {
    GuestLocale::Facet moneyFacet{};
    _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC2Em_nid_postfix(&moneyFacet, 1);

    const std::uint64_t savedCtypeId = _ZNSt5ctypeIwE2idE_nid_postfix;
    if (_ZNSt5ctypeIwE2idE_nid_postfix == 0) _ZNSt5ctypeIwE2idE_nid_postfix = 1;
    const std::uint64_t ctypeId = _ZNSt5ctypeIwE2idE_nid_postfix;

    {
        GuestLocale::WideCtypeVtable ctypeVtable{};
        ctypeVtable.facet = g_testFacet;
        ctypeVtable.classificationMethods[0] = reinterpret_cast<const void*>(&FullwidthIs);
        ctypeVtable.widenMethods[1] = reinterpret_cast<const void*>(&FullwidthWidenRange);
        GuestLocale::Facet ctype{&ctypeVtable.facet, 1, 0};
        std::vector<GuestLocale::Facet*> facets(ctypeId + 1, nullptr);
        facets[ctypeId] = &ctype;
        GuestLocale::Implementation impl{{&g_testFacet, 1, 0}, facets.data(), facets.size(), 0x3f, false, "C"};
        GuestLocale::Implementation* implPtr = &impl;
        GuestLocale::IosBase customStream{};
        customStream.locale = &implPtr;

        auto sb = MakeBufferedWide({static_cast<std::uint16_t>('-'), 0x3000, 0x3000, 0xff11, 0xff12, 0xff13, 0xff14});
        BindBufferedWide(sb);
        GuestLocale::InputIterator first = MakeWideIter(&sb.buffer);
        GuestLocale::InputIterator last = MakeWideIter(nullptr);
        std::uint16_t units[11]{};
        GuestLocale::String result{};
        _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE8_GetmfldERS3_S5_bRSt8ios_basePw_nid_postfix(&result, &moneyFacet, &first, &last, false, &customStream, units);
        Require(ReadNarrowGuestString(result) == "-1234", "_Getmfld uses custom wide ctype widenRange and do_is space");
        Require(units[0] == 0xff10 && units[9] == 0xff19 && units[10] == 0x2212, "_Getmfld stores custom widened wide atoms");
        GuestLocale::ReleaseStringStorage(result);

        auto sb2 = MakeBufferedWide({static_cast<std::uint16_t>('-'), 0x3000, 0xff15, 0xff16});
        BindBufferedWide(sb2);
        std::int32_t state = 0;
        GuestLocale::String digits = MakeEmptyWideGuestString();
        _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERSbIwS2_SaIwEE_nid_postfix(&moneyFacet, MakeWideIter(&sb2.buffer), MakeWideIter(nullptr), false, &customStream, &state, &digits);
        const std::vector<std::uint16_t> expected{0x2212, 0xff15, 0xff16};
        Require(state == 1 && ReadWideGuestString(digits) == expected, "do_get(wstring) maps digits and minus through custom wide ctype atoms");
        ReleaseWideGuestString(digits);
    }

    {
        GuestLocale::WideCtypeVtable singleVtable{};
        singleVtable.facet = g_testFacet;
        singleVtable.widenMethods[0] = reinterpret_cast<const void*>(&SingleWiden);
        GuestLocale::Facet ctype{&singleVtable.facet, 1, 0};
        std::vector<GuestLocale::Facet*> facets(ctypeId + 1, nullptr);
        facets[ctypeId] = &ctype;
        GuestLocale::Implementation impl{{&g_testFacet, 1, 0}, facets.data(), facets.size(), 0x3f, false, "C"};
        GuestLocale::Implementation* implPtr = &impl;
        GuestLocale::IosBase customStream{};
        customStream.locale = &implPtr;

        auto sb = MakeBufferedWide({static_cast<std::uint16_t>('-'), 0x0667, 0x0668});
        BindBufferedWide(sb);
        std::int32_t state = 0;
        GuestLocale::String digits = MakeEmptyWideGuestString();
        _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERSbIwS2_SaIwEE_nid_postfix(&moneyFacet, MakeWideIter(&sb.buffer), MakeWideIter(nullptr), false, &customStream, &state, &digits);
        const std::vector<std::uint16_t> expected{0x2013, 0x0667, 0x0668};
        Require(state == 1 && ReadWideGuestString(digits) == expected, "do_get(wstring) falls back to single-char wide ctype widen");
        ReleaseWideGuestString(digits);
    }

    _ZNSt5ctypeIwE2idE_nid_postfix = savedCtypeId;
}

void CheckGuardedGuestPointers() {
    struct GuardedPages {
        unsigned char* base = nullptr;
        std::size_t pageSize = 4096;

        GuardedPages() {
#ifdef _WIN32
            SYSTEM_INFO info{};
            GetSystemInfo(&info);
            pageSize = info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
            base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 3, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
            Require(base != nullptr, "allocate guarded pages");
#else
            const long size = sysconf(_SC_PAGESIZE);
            pageSize = size > 0 ? static_cast<std::size_t>(size) : 4096;
            void* mapped = mmap(nullptr, pageSize * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            Require(mapped != MAP_FAILED, "allocate guarded pages");
            base = static_cast<unsigned char*>(mapped);
#endif
        }

        void Protect() {
#ifdef _WIN32
            DWORD oldProtect = 0;
            Require(VirtualProtect(base + pageSize, pageSize, PAGE_READONLY, &oldProtect) != 0, "protect read-only page");
            Require(VirtualProtect(base + pageSize * 2, pageSize, PAGE_NOACCESS, &oldProtect) != 0, "protect guard page");
#else
            Require(mprotect(base + pageSize, pageSize, PROT_READ) == 0, "protect read-only page");
            Require(mprotect(base + pageSize * 2, pageSize, PROT_NONE) == 0, "protect guard page");
#endif
        }

        ~GuardedPages() {
            if (!base) return;
#ifdef _WIN32
            VirtualFree(base, 0, MEM_RELEASE);
#else
            munmap(base, pageSize * 3);
#endif
        }

        unsigned char* ReadOnly() const { return base + pageSize; }
        unsigned char* Guard() const { return base + pageSize * 2; }
    };

    GuardedPages pages;
    pages.Protect();

    GuestLocale::Facet facet{&g_testFacet, 1, 0};
    GuestLocale::IosBase stream{};
    GuestLocale::InputIterator first = MakeWideIter(nullptr);
    GuestLocale::InputIterator last = MakeWideIter(nullptr);
    std::uint16_t units[11]{};
    GuestLocale::String outStr = MakeEmptyWideGuestString();
    std::int32_t state = 0;
    long double ldVal = 0.0L;

    errno = 71;

    Require(ThrowsGuestFault([&] { _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE8_GetmfldERS3_S5_bRSt8ios_basePw_nid_postfix(nullptr, &facet, &first, &last, false, &stream, units); }), "_Getmfld faults on null result");
    Require(ThrowsGuestFault([&] { _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE8_GetmfldERS3_S5_bRSt8ios_basePw_nid_postfix(reinterpret_cast<GuestLocale::String*>(pages.ReadOnly()), &facet, &first, &last, false, &stream, units); }), "_Getmfld faults on read-only result");
    Require(ThrowsGuestFault([&] { _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE8_GetmfldERS3_S5_bRSt8ios_basePw_nid_postfix(&outStr, &facet, reinterpret_cast<GuestLocale::InputIterator*>(pages.Guard()), &last, false, &stream, units); }), "_Getmfld faults on guard first");
    Require(ThrowsGuestFault([&] { _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE8_GetmfldERS3_S5_bRSt8ios_basePw_nid_postfix(&outStr, &facet, &first, reinterpret_cast<GuestLocale::InputIterator*>(pages.ReadOnly()), false, &stream, units); }), "_Getmfld faults on read-only last");
    Require(ThrowsGuestFault([&] { _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE8_GetmfldERS3_S5_bRSt8ios_basePw_nid_postfix(&outStr, &facet, &first, &last, false, reinterpret_cast<GuestLocale::IosBase*>(pages.Guard()), units); }), "_Getmfld faults on guard stream");
    Require(ThrowsGuestFault([&] { _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE8_GetmfldERS3_S5_bRSt8ios_basePw_nid_postfix(&outStr, &facet, &first, &last, false, &stream, reinterpret_cast<std::uint16_t*>(pages.ReadOnly())); }), "_Getmfld faults on read-only units");

    Require(ThrowsGuestFault([&] { _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix(&facet, first, last, false, nullptr, &state, &ldVal); }), "do_get(long double) faults on null stream");
    Require(ThrowsGuestFault([&] { _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix(&facet, first, last, false, &stream, reinterpret_cast<std::int32_t*>(pages.ReadOnly()), &ldVal); }), "do_get(long double) faults on read-only state");
    Require(ThrowsGuestFault([&] { _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix(&facet, first, last, false, &stream, &state, reinterpret_cast<long double*>(pages.ReadOnly())); }), "do_get(long double) faults on read-only value");

    Require(ThrowsGuestFault([&] { _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERSbIwS2_SaIwEE_nid_postfix(&facet, first, last, false, &stream, nullptr, &outStr); }), "do_get(wstring) faults on null state");
    Require(ThrowsGuestFault([&] { _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERSbIwS2_SaIwEE_nid_postfix(&facet, first, last, false, &stream, &state, reinterpret_cast<GuestLocale::String*>(pages.ReadOnly())); }), "do_get(wstring) faults on read-only value");

    WideInputStreambufVtable nonExecSbVtable{{}, reinterpret_cast<int (APS5_VABI*)(GuestLocale::Streambuf*)>(pages.ReadOnly()), WideTestUflow};
    WideTestStreambuf nonExecSb{};
    nonExecSb.buffer.vtable = reinterpret_cast<const GuestLocale::StreambufVtable*>(&nonExecSbVtable);
    Require(ThrowsGuestFault([&] { _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix(&facet, MakeWideIter(&nonExecSb.buffer), last, false, &stream, &state, &ldVal); }), "do_get faults on non-executable underflow callback");

    const std::uint64_t savedCtypeId = _ZNSt5ctypeIwE2idE_nid_postfix;
    if (_ZNSt5ctypeIwE2idE_nid_postfix == 0) _ZNSt5ctypeIwE2idE_nid_postfix = 1;
    const std::uint64_t ctypeId = _ZNSt5ctypeIwE2idE_nid_postfix;
    GuestLocale::WideCtypeVtable nonExecCtypeVtable{};
    nonExecCtypeVtable.facet = g_testFacet;
    nonExecCtypeVtable.widenMethods[1] = pages.ReadOnly();
    GuestLocale::Facet badCtype{&nonExecCtypeVtable.facet, 1, 0};
    std::vector<GuestLocale::Facet*> facets(ctypeId + 1, nullptr);
    facets[ctypeId] = &badCtype;
    GuestLocale::Implementation badImpl{{&g_testFacet, 1, 0}, facets.data(), facets.size(), 0x3f, false, "C"};
    GuestLocale::Implementation* badImplPtr = &badImpl;
    GuestLocale::IosBase badStream{};
    badStream.locale = &badImplPtr;
    Require(ThrowsGuestFault([&] { _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix(&facet, first, last, false, &badStream, &state, &ldVal); }), "do_get faults on non-executable ctype widen callback");
    _ZNSt5ctypeIwE2idE_nid_postfix = savedCtypeId;

    Require(errno == 71, "guarded pointer checks preserve errno");
}

void CheckUnreadableInputs() {
    const auto doGet = &_ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix;
    const auto doGetString = &_ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERSbIwS2_SaIwEE_nid_postfix;
    const auto getField = &_ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE8_GetmfldERS3_S5_bRSt8ios_basePw_nid_postfix;
    const GuestLocale::Facet facet{&g_testFacet, 1, 0};
    const auto requireFault = [&](WideTestStreambuf& sb, GuestLocale::IosBase& stream, const char* message) {
        std::int32_t state = 4;
        long double value = 99.0L;
        errno = 71;
        Require(ThrowsGuestFault([&] { doGet(&facet, MakeWideIter(&sb.buffer), MakeWideIter(nullptr), false, &stream, &state, &value); }), message);
        Require(state == 4 && value == 99.0L && errno == 71, "a faulting do_get keeps the state, the value and errno");
    };
    GuardedBuffer unreadable;
    unreadable.NoAccess();
    GuestLocale::IosBase plain{};

    {
        auto sb = MakeVirtualWide(AsciiToWide("-7"));
        sb.buffer.reserved[6] = unreadable.Front<char*>();
        sb.buffer.reservedCounts[2] = &sb.endPtr;
        requireFault(sb, plain, "do_get faults on an unreadable get pointer slot");
    }
    {
        auto sb = MakeBufferedWide(AsciiToWide("-7"));
        BindBufferedWide(sb);
        sb.nextPtr = unreadable.Front<char>();
        sb.endPtr = sb.nextPtr + 2 * sizeof(std::uint16_t);
        requireFault(sb, plain, "do_get faults on an unreadable get area");
    }
    {
        auto sb = MakeBufferedWide(AsciiToWide("-7"));
        BindBufferedWide(sb);
        GuardedBuffer slotPage;
        auto** const slot = slotPage.Front<char*>();
        *slot = sb.nextPtr;
        slotPage.ReadOnly();
        sb.buffer.reserved[6] = slot;
        requireFault(sb, plain, "do_get faults on a get pointer it cannot advance");
    }
    {
        auto sb = MakeVirtualWide(AsciiToWide("-7"));
        const WideInputStreambufVtable vtable{{}, WideTestUnderflow, reinterpret_cast<int (APS5_VABI*)(GuestLocale::Streambuf*)>(unreadable.Front())};
        sb.buffer.vtable = reinterpret_cast<const GuestLocale::StreambufVtable*>(&vtable);
        requireFault(sb, plain, "do_get faults on a non-executable uflow callback");
    }

    const std::uint64_t savedCtypeId = _ZNSt5ctypeIwE2idE_nid_postfix;
    if (savedCtypeId == 0) _ZNSt5ctypeIwE2idE_nid_postfix = 1;
    const std::uint64_t ctypeId = _ZNSt5ctypeIwE2idE_nid_postfix;
    GuestLocale::Facet ctype{unreadable.Front<GuestLocale::FacetVtable>(), 1, 0};
    std::vector<GuestLocale::Facet*> facets(ctypeId + 1, nullptr);
    facets[ctypeId] = &ctype;
    GuestLocale::Implementation brokenCtype{{&g_testFacet, 1, 0}, facets.data(), facets.size(), 0x3f, false, "C"};
    GuestLocale::Implementation brokenTable{{&g_testFacet, 1, 0}, unreadable.Front<GuestLocale::Facet*>(), facets.size(), 0x3f, false, "C"};
    GuestLocale::Implementation* ctypePointer = &brokenCtype;
    GuestLocale::Implementation* tablePointer = &brokenTable;
    GuestLocale::Implementation* implementationPointer = unreadable.Front<GuestLocale::Implementation>();
    const struct {
        GuestLocale::Implementation** locale;
        const char* message;
    } locales[] = {
        {unreadable.Front<GuestLocale::Implementation*>(), "do_get faults on an unreadable locale"},
        {&implementationPointer, "do_get faults on an unreadable locale implementation"},
        {&tablePointer, "do_get faults on an unreadable facet table"},
        {&ctypePointer, "do_get faults on an unreadable ctype vtable"},
    };
    for (const auto& entry : locales) {
        auto sb = MakeBufferedWide(AsciiToWide("-7"));
        BindBufferedWide(sb);
        GuestLocale::IosBase stream{};
        stream.locale = entry.locale;
        requireFault(sb, stream, entry.message);
    }
    _ZNSt5ctypeIwE2idE_nid_postfix = savedCtypeId;

    auto sb = MakeBufferedWide(AsciiToWide("-7"));
    BindBufferedWide(sb);
    char* const start = sb.nextPtr;
    std::int32_t state = 4;
    GuestLocale::String text = MakeEmptyWideGuestString();
    errno = 71;
    Require(ThrowsGuestFault([&] { doGetString(&facet, MakeWideIter(&sb.buffer), MakeWideIter(nullptr), false, unreadable.Front<GuestLocale::IosBase>(), &state, &text); }), "do_get(wstring) faults on an unreadable stream");
    Require(state == 4 && text.size == 0 && sb.nextPtr == start && errno == 71, "do_get(wstring) reads nothing from the buffer before that fault");

    GuardedBuffer readOnly;
    readOnly.ReadOnly();
    GuestLocale::InputIterator first = MakeWideIter(&sb.buffer);
    GuestLocale::InputIterator last = MakeWideIter(nullptr);
    std::uint16_t units[11]{};
    Require(ThrowsGuestFault([&] { getField(readOnly.Front<GuestLocale::String>(), &facet, &first, &last, false, &plain, units); }), "_Getmfld faults on a read-only result");
    Require(sb.nextPtr == start && units[0] == 0 && errno == 71, "_Getmfld checks its outputs before it reads the buffer");

    text.pointer = readOnly.Front<char>();
    text.capacity = 15;
    Require(ThrowsGuestFault([&] { doGetString(&facet, MakeWideIter(&sb.buffer), MakeWideIter(nullptr), false, &plain, &state, &text); }), "do_get(wstring) faults on read-only string storage");
    Require(state == 4 && text.size == 0 && errno == 71, "do_get(wstring) keeps the state and the string when its storage is read-only");
}

void CheckShowbaseTrailingSymbol() {
    GuestLocale::Facet moneyFacet{};
    _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC2Em_nid_postfix(&moneyFacet, 1);

    SonyLconv* conventions = localeconv_nid_postfix();
    struct LconvGuard {
        SonyLconv* target;
        SonyLconv saved;
        ~LconvGuard() { *target = saved; }
    } guard{conventions, *conventions};

    static char dollar[] = "$";
    static char minus[] = "-";
    conventions->monetary[0] = dollar;
    conventions->monetary[5] = minus;
    conventions->chars[1] = 0;
    conventions->chars[2] = 2;
    conventions->chars[3] = 0;

    GuestLocale::IosBase showbaseStream{};
    showbaseStream.flags = 0x80;

    {
        auto sb = MakeBufferedWide(AsciiToWide("- 42"));
        BindBufferedWide(sb);
        std::int32_t state = 0;
        long double value = 0.0L;
        _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix(&moneyFacet, MakeWideIter(&sb.buffer), MakeWideIter(nullptr), false, &showbaseStream, &state, &value);
        Require(state == 1 && value == -42.0L, "showbase accepts omitted trailing currency symbol at index 3 with single-char sign");
    }

    {
        auto sb = MakeBufferedWide(AsciiToWide("- 42$"));
        BindBufferedWide(sb);
        std::int32_t state = 0;
        long double value = 0.0L;
        _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix(&moneyFacet, MakeWideIter(&sb.buffer), MakeWideIter(nullptr), false, &showbaseStream, &state, &value);
        Require(state == 1 && value == -42.0L, "showbase accepts present trailing currency symbol at index 3");
    }

    conventions->chars[1] = 1;
    conventions->chars[2] = 0;
    conventions->chars[3] = 0;

    {
        auto sb = MakeBufferedWide(AsciiToWide("-42"));
        BindBufferedWide(sb);
        std::int32_t state = 0;
        long double value = 99.0L;
        _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix(&moneyFacet, MakeWideIter(&sb.buffer), MakeWideIter(nullptr), false, &showbaseStream, &state, &value);
        Require(state == 2 && value == 99.0L, "showbase requires non-trailing currency symbol");
    }

    {
        auto sb = MakeBufferedWide(AsciiToWide("-$42"));
        BindBufferedWide(sb);
        std::int32_t state = 0;
        long double value = 0.0L;
        _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix(&moneyFacet, MakeWideIter(&sb.buffer), MakeWideIter(nullptr), false, &showbaseStream, &state, &value);
        Require(state == 1 && value == -42.0L, "showbase accepts present non-trailing currency symbol");
    }
}

} // namespace

int main() {
    const std::array<void*, 10> api{
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());

    CheckEndToEndDispatchAndParsing();
    CheckCustomWideCtype();
    CheckGuardedGuestPointers();
    CheckUnreadableInputs();
    CheckShowbaseTrailingSymbol();

    std::puts("libc internal money_get<wchar_t> checks passed");
    return 0;
}
