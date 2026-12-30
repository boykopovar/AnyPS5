#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libSceLibcInternal/include/ErrExports.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>
#include <vector>

extern "C" {
extern GuestLocale::Implementation* _ZSt21_sceLibcClassicLocale_nid_postfix;
extern std::uint64_t _ZNSt5ctypeIcE2idE_nid_postfix;
extern std::uint64_t _ZNSt8numpunctIcE2idE_nid_postfix;
}

namespace {

constexpr std::int32_t Left = 0x2;
constexpr std::int32_t Internal = 0x8;
constexpr std::int32_t HexFloat = 0x1800;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "char num_put float field: %s\n", message);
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

struct NarrowStream {
    GuestLocale::Streambuf buffer{};
    char* putNext = nullptr;
    char* putEnd = nullptr;
    std::string accepted;
    bool fail = false;
    std::size_t overflowCalls = 0;
};

int APS5_VABI NarrowOverflow(GuestLocale::Streambuf* self, int character) {
    auto* stream = reinterpret_cast<NarrowStream*>(self);
    ++stream->overflowCalls;
    if (stream->fail) return -1;
    stream->accepted.push_back(static_cast<char>(character));
    return character & 0xff;
}

const GuestLocale::StreambufVtable g_narrowVtable{{}, NarrowOverflow};

NarrowStream MakeNarrow(bool fail = false) {
    NarrowStream stream{};
    stream.buffer.vtable = &g_narrowVtable;
    stream.buffer.putNext = &stream.putNext;
    stream.buffer.putEnd = &stream.putEnd;
    stream.fail = fail;
    return stream;
}

void APS5_VABI FacetNop(GuestLocale::Facet*) {}
void APS5_VABI FacetDelete(GuestLocale::Facet*) {}
void APS5_VABI FacetRetain(GuestLocale::Facet*) {}
GuestLocale::Facet* APS5_VABI FacetRelease(GuestLocale::Facet*) { return nullptr; }

std::string g_grouping;

char APS5_VABI GroupDecimalPoint(const GuestLocale::NumpunctFacet*) { return ','; }
char APS5_VABI GroupThousandsSep(const GuestLocale::NumpunctFacet*) { return '\''; }
GuestLocale::String* APS5_VABI GroupGrouping(GuestLocale::String* result, const GuestLocale::NumpunctFacet*) { return LibcAssignCString_nid_no_patch(result, g_grouping.c_str()); }
GuestLocale::String* APS5_VABI GroupFalse(GuestLocale::String* result, const GuestLocale::NumpunctFacet*) { return LibcAssignCString_nid_no_patch(result, "false"); }
GuestLocale::String* APS5_VABI GroupTrue(GuestLocale::String* result, const GuestLocale::NumpunctFacet*) { return LibcAssignCString_nid_no_patch(result, "true"); }

const GuestLocale::NumpunctVtable g_groupVtable{{FacetNop, FacetDelete, FacetRetain, FacetRelease}, GroupDecimalPoint, GroupThousandsSep, GroupGrouping, GroupFalse, GroupTrue};

using Fput = GuestLocale::OutputIterator (APS5_VABI*)(const GuestLocale::Facet*, GuestLocale::OutputIterator, GuestLocale::IosBase*, char, const char*, std::size_t);
const Fput FloatPut = _ZNKSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE5_FputES3_RSt8ios_basecPKcm_nid_postfix;

std::string PutFloat(GuestLocale::Implementation** locale, std::int32_t flags, std::int32_t width, const char* digits) {
    GuestLocale::IosBase ios{};
    ios.flags = flags;
    ios.width = width;
    ios.locale = locale;
    auto stream = MakeNarrow();
    const GuestLocale::OutputIterator out = FloatPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, &ios, '*', digits, std::strlen(digits));
    Require(!out.failed && out.buffer == &stream.buffer, "char _Fput returns the iterator it wrote through");
    Require(ios.width == 0, "char _Fput resets stream width");
    return stream.accepted;
}

void CheckFormatting() {
    GuestLocale::Implementation** classic = &_ZSt21_sceLibcClassicLocale_nid_postfix;
    Require(PutFloat(classic, 0, 8, "-1.5") == "****-1.5", "char _Fput pads on the left by default");
    Require(PutFloat(classic, Internal, 8, "-1.5") == "-****1.5", "char _Fput pads after sign for internal");
    Require(PutFloat(classic, Left, 8, "-1.5") == "-1.5****", "char _Fput pads on the right for left");
    Require(PutFloat(classic, HexFloat | Internal, 10, "-0x1.8p+0") == "-*0x1.8p+0", "char _Fput pads after sign for signed hex float");
    Require(PutFloat(classic, HexFloat | Internal, 10, "0x1.8p+0") == "0x**1.8p+0", "char _Fput pads after hex prefix when unsigned");
    Require(PutFloat(classic, 0, 6, "inf") == "***inf", "char _Fput formats inf without grouping");
    Require(PutFloat(classic, 0, 6, "-nan") == "**-nan", "char _Fput formats -nan without grouping");
}

void CheckPunctuation() {
    const std::uint64_t savedId = _ZNSt8numpunctIcE2idE_nid_postfix;
    const std::uint64_t savedCtypeId = _ZNSt5ctypeIcE2idE_nid_postfix;
    if (_ZNSt8numpunctIcE2idE_nid_postfix == 0) _ZNSt8numpunctIcE2idE_nid_postfix = 1;
    if (_ZNSt5ctypeIcE2idE_nid_postfix == 0 || _ZNSt5ctypeIcE2idE_nid_postfix == _ZNSt8numpunctIcE2idE_nid_postfix) {
        _ZNSt5ctypeIcE2idE_nid_postfix = _ZNSt8numpunctIcE2idE_nid_postfix + 1;
    }
    const std::uint64_t id = _ZNSt8numpunctIcE2idE_nid_postfix;
    const std::uint64_t ctypeId = _ZNSt5ctypeIcE2idE_nid_postfix;
    const auto widenChar = [](const GuestLocale::Facet*, char ch) APS5_VABI -> char {
        return ch == '.' ? ':' : ch;
    };
    const auto widenRange = [](const GuestLocale::Facet*, const char* first, const char* last, char* dst) APS5_VABI -> const char* {
        for (; first != last; ++first, ++dst) *dst = (*first == '.' ? ':' : *first);
        return last;
    };
    const GuestLocale::CtypeVtable ctypeVtable{
        {nullptr, nullptr, nullptr, nullptr},
        {nullptr, nullptr, nullptr, nullptr},
        +widenChar,
        +widenRange,
        nullptr,
        nullptr
    };
    GuestLocale::Facet ctypeFacet{&ctypeVtable.facet, 1, 0};
    GuestLocale::NumpunctFacet punct{{&g_groupVtable.facet, 1, 0}, nullptr, ',', '\'', nullptr, nullptr};
    std::vector<GuestLocale::Facet*> facets(std::max(id, ctypeId) + 1, nullptr);
    facets[id] = &punct.base;
    facets[ctypeId] = &ctypeFacet;
    GuestLocale::Implementation implementation{{nullptr, 1, 0}, facets.data(), facets.size(), 0, false, "C"};
    GuestLocale::Implementation* locale = &implementation;
    g_grouping = "\3";
    Require(PutFloat(&locale, 0, 0, "12345.67") == "12'345,67", "char _Fput replaces widened decimal point and groups integer part");
    Require(PutFloat(&locale, 0, 0, "-1234e+05") == "-1'234e+05", "char _Fput stops grouping at exponent");
    Require(PutFloat(&locale, 0, 0, "inf") == "inf", "char _Fput does not group inf");
    const std::array<char, 8> nonTerminated{'1', '2', '3', '4', '5', '6', 'e', '1'};
    GuestLocale::IosBase sliceIos{};
    sliceIos.locale = &locale;
    auto sliceStream = MakeNarrow();
    const GuestLocale::OutputIterator sliceOut = FloatPut(nullptr, GuestLocale::OutputIterator{false, &sliceStream.buffer}, &sliceIos, '*', nonTerminated.data(), 4);
    Require(!sliceOut.failed && sliceStream.accepted == "1'234", "char _Fput bounds exponent scan to digit count");
    g_grouping = "";
    _ZNSt8numpunctIcE2idE_nid_postfix = savedId;
    _ZNSt5ctypeIcE2idE_nid_postfix = savedCtypeId;
}

void CheckErrors() {
    GuestLocale::Implementation** classic = &_ZSt21_sceLibcClassicLocale_nid_postfix;
    GuestLocale::IosBase ios{};
    ios.locale = classic;
    auto stream = MakeNarrow(true);
    const char digits[] = "1.5";
    ios.width = 6;
    const GuestLocale::OutputIterator out = FloatPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, &ios, '*', digits, 3);
    Require(out.failed, "char _Fput marks iterator failed when overflow fails");
    Require(ios.width == 0, "char _Fput clears width after overflow failure");
    Require(Throws([&] { FloatPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, nullptr, '*', digits, 3); }), "char _Fput rejects null stream");
    GuestLocale::IosBase noLocale{};
    Require(Throws([&] { FloatPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, &noLocale, '*', digits, 3); }), "char _Fput rejects stream without locale");
    auto* const unmappedStream = reinterpret_cast<GuestLocale::IosBase*>(std::uintptr_t{0x10});
    Require(Throws([&] { FloatPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, unmappedStream, '*', digits, 3); }), "char _Fput rejects an unreadable stream");
    GuestLocale::IosBase unmappedLocale{};
    unmappedLocale.locale = reinterpret_cast<GuestLocale::Implementation**>(std::uintptr_t{0x10});
    Require(Throws([&] { FloatPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, &unmappedLocale, '*', digits, 3); }), "char _Fput rejects an unreadable locale pointer");
    Require(Throws([&] { FloatPut(nullptr, GuestLocale::OutputIterator{false, &stream.buffer}, &ios, '*', nullptr, 1); }), "char _Fput rejects null digits with positive count");
}

struct CxaFinalizeTrace {
    std::vector<int> calls;
    void* handleA = nullptr;
};

void APS5_VABI RecordCxaValue1(void* context) {
    static_cast<CxaFinalizeTrace*>(context)->calls.push_back(1);
}

void APS5_VABI RecordCxaValue2(void* context) {
    static_cast<CxaFinalizeTrace*>(context)->calls.push_back(2);
}

void APS5_VABI RecordCxaValue3(void* context) {
    static_cast<CxaFinalizeTrace*>(context)->calls.push_back(3);
}

void APS5_VABI RecordCxaValue4(void* context) {
    static_cast<CxaFinalizeTrace*>(context)->calls.push_back(4);
}

void APS5_VABI RegisterNestedCxaDestructor(void* context) {
    auto* trace = static_cast<CxaFinalizeTrace*>(context);
    trace->calls.push_back(10);
    Require(__cxa_atexit_nid_no_patch(RecordCxaValue4, trace, trace->handleA) == 0, "__cxa_atexit registers nested destructor");
}

void CheckCxaFinalize() {
    int markerA = 0;
    int markerB = 0;
    int markerC = 0;
    void* const handleA = &markerA;
    void* const handleB = &markerB;
    void* const handleUnknown = &markerC;

    CxaFinalizeTrace trace{};
    trace.handleA = handleA;

    __cxa_finalize_nid_postfix(nullptr);
    __cxa_finalize_nid_postfix(handleUnknown);

    Require(__cxa_atexit_nid_no_patch(RecordCxaValue1, &trace, handleA) == 0, "__cxa_atexit registers first handleA destructor");
    Require(__cxa_atexit_nid_no_patch(RecordCxaValue2, &trace, handleB) == 0, "__cxa_atexit registers handleB destructor");
    Require(__cxa_atexit_nid_no_patch(RecordCxaValue3, &trace, handleA) == 0, "__cxa_atexit registers second handleA destructor");

    __cxa_finalize_nid_postfix(handleUnknown);
    Require(trace.calls.empty(), "__cxa_finalize ignores unregistered handle");

    __cxa_finalize_nid_postfix(handleA);
    Require(trace.calls == std::vector<int>({3, 1}), "__cxa_finalize runs matching DSO destructors in LIFO order");

    trace.calls.clear();
    __cxa_finalize_nid_postfix(handleA);
    Require(trace.calls.empty(), "__cxa_finalize does not re-run finalized DSO destructors");

    __cxa_finalize_nid_postfix(handleB);
    Require(trace.calls == std::vector<int>({2}), "__cxa_finalize runs remaining handleB destructor");

    trace.calls.clear();
    Require(__cxa_atexit_nid_no_patch(RecordCxaValue1, &trace, handleA) == 0, "__cxa_atexit registers handleA destructor before nested test");
    Require(__cxa_atexit_nid_no_patch(RegisterNestedCxaDestructor, &trace, handleA) == 0, "__cxa_atexit registers nested-spawning handleA destructor");
    __cxa_finalize_nid_postfix(handleA);
    Require(trace.calls == std::vector<int>({10, 4, 1}), "__cxa_finalize drains destructors registered during finalization");

    trace.calls.clear();
    Require(__cxa_atexit_nid_no_patch(RecordCxaValue1, &trace, handleA) == 0, "__cxa_atexit registers handleA destructor for null finalize");
    Require(__cxa_atexit_nid_no_patch(RecordCxaValue2, &trace, handleB) == 0, "__cxa_atexit registers handleB destructor for null finalize");
    __cxa_finalize_nid_postfix(nullptr);
    Require(trace.calls == std::vector<int>({2, 1}), "__cxa_finalize(nullptr) runs all remaining destructors in LIFO order");

    trace.calls.clear();
    __cxa_finalize_nid_postfix(nullptr);
    Require(trace.calls.empty(), "__cxa_finalize(nullptr) is a no-op when no destructors remain");
}

void CheckHeapTraceInfo() {
    Info info{};
    info.size = sizeof(Info);
    info.unknown1 = 0x12345678u;
    info.unknown2 = 0x89abcdefu;
    sceLibcHeapGetTraceInfo_nid_postfix(&info);
    Require(info.size == sizeof(Info), "sceLibcHeapGetTraceInfo preserves structure size");
    Require(info.unknown1 == 0x12345678u, "sceLibcHeapGetTraceInfo preserves unknown1");
    Require(info.unknown2 == 0, "sceLibcHeapGetTraceInfo clears unknown2");
    Require(info.mspace_atomic_id_mask != nullptr, "sceLibcHeapGetTraceInfo returns atomic id mask pointer");
    Require(info.mstate_table != nullptr, "sceLibcHeapGetTraceInfo returns mstate table pointer");
    Require(*info.mspace_atomic_id_mask == 0, "sceLibcHeapGetTraceInfo exposes readable atomic id mask");
    Require(info.mstate_table[0] == 0 && info.mstate_table[64] == 0, "sceLibcHeapGetTraceInfo exposes 65-entry mstate table");

    Info second{};
    second.size = sizeof(Info);
    sceLibcHeapGetTraceInfo_nid_postfix(&second);
    Require(second.mspace_atomic_id_mask == info.mspace_atomic_id_mask, "sceLibcHeapGetTraceInfo returns consistent atomic id mask pointer");
    Require(second.mstate_table == info.mstate_table, "sceLibcHeapGetTraceInfo returns consistent mstate table pointer");

    Require(Throws([] { sceLibcHeapGetTraceInfo_nid_postfix(nullptr); }), "sceLibcHeapGetTraceInfo rejects null info");

    Info zeroSize{};
    Require(Throws([&] { sceLibcHeapGetTraceInfo_nid_postfix(&zeroSize); }), "sceLibcHeapGetTraceInfo rejects zero structure size");
    Require(zeroSize.mspace_atomic_id_mask == nullptr && zeroSize.mstate_table == nullptr, "sceLibcHeapGetTraceInfo leaves invalid zero-size output untouched");

    Info small{};
    small.size = sizeof(Info) - 1;
    Require(Throws([&] { sceLibcHeapGetTraceInfo_nid_postfix(&small); }), "sceLibcHeapGetTraceInfo rejects undersized structure");

    Info large{};
    large.size = sizeof(Info) + 1;
    Require(Throws([&] { sceLibcHeapGetTraceInfo_nid_postfix(&large); }), "sceLibcHeapGetTraceInfo rejects oversized structure");
}

}

int main() {
    const std::array<void*, 10> api{
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());
    CheckFormatting();
    CheckPunctuation();
    CheckErrors();
    CheckCxaFinalize();
    CheckHeapTraceInfo();
    std::puts("libc internal char num_put float field checks passed");
    return 0;
}
