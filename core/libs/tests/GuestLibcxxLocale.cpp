#include "prx/libc/include/CodecvtUtf.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/LibcxxIosInit.hpp"
#include <array>
#include <bit>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <stdexcept>
#include <string>
#include <string_view>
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

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

extern "C" {
extern const void* const _ZTVSt8bad_cast_nid_postfix[5];
}

namespace {

using GuestLibcxxLocale = GuestLocale::LibcxxLocale;
using GuestLibcxxFacet = GuestLocale::LibcxxFacet;

struct GuestLibcxxString { std::array<unsigned char, 24> bytes; };

struct GuestNarrowCtype {
    GuestLibcxxFacet facet;
    const std::uint64_t* classes;
    bool ownsTable;
};

struct GuestNarrowCtypeVtable {
    GuestLocale::LibcxxFacetVtable facet;
    char (APS5_VABI *upper)(const GuestLibcxxFacet*, char);
    const char* (APS5_VABI *upperRange)(const GuestLibcxxFacet*, char*, const char*);
    char (APS5_VABI *lower)(const GuestLibcxxFacet*, char);
    const char* (APS5_VABI *lowerRange)(const GuestLibcxxFacet*, char*, const char*);
    char (APS5_VABI *widen)(const GuestLibcxxFacet*, char);
    const char* (APS5_VABI *widenRange)(const GuestLibcxxFacet*, const char*, const char*, char*);
    char (APS5_VABI *narrow)(const GuestLibcxxFacet*, char, char);
    const char* (APS5_VABI *narrowRange)(const GuestLibcxxFacet*, const char*, const char*, char, char*);
};

static_assert(sizeof(GuestNarrowCtype) == 0x20);
static_assert(offsetof(GuestNarrowCtype, classes) == 0x10);
static_assert(offsetof(GuestNarrowCtype, ownsTable) == 0x18);
static_assert(offsetof(GuestNarrowCtypeVtable, upper) == 0x18);
static_assert(offsetof(GuestNarrowCtypeVtable, narrowRange) == 0x50);

void Require(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "guest libc++ locale check failed at line %d\n", line);
    std::exit(1);
}
#define REQUIRE(value) Require((value), __LINE__)

int zeroSharedCalls = 0;
long heapAllocations = 0;

void* APS5_VABI CountingAllocate(std::size_t size) { void* p = std::malloc(size ? size : 1); if (p) ++heapAllocations; return p; }
void APS5_VABI CountingRelease(void* pointer) { if (pointer) --heapAllocations; std::free(pointer); }
void* APS5_VABI CountingCallocate(std::size_t count, std::size_t size) { void* p = std::calloc(count ? count : 1, size ? size : 1); if (p) ++heapAllocations; return p; }
void* APS5_VABI CountingReallocate(void* pointer, std::size_t size) { return pointer ? std::realloc(pointer, size) : CountingAllocate(size); }
void* APS5_VABI UnexpectedAlign(std::size_t, std::size_t) { std::abort(); }
void* APS5_VABI UnexpectedRealign(void*, std::size_t) { std::abort(); }
int APS5_VABI UnexpectedPosixAlign(void**, std::size_t, std::size_t) { std::abort(); }

void RegisterCountingHeap() {
    std::array<void*, 10> api{reinterpret_cast<void*>(CountingAllocate), reinterpret_cast<void*>(CountingRelease),
        reinterpret_cast<void*>(CountingCallocate), reinterpret_cast<void*>(CountingReallocate), reinterpret_cast<void*>(UnexpectedAlign),
        reinterpret_cast<void*>(UnexpectedRealign), reinterpret_cast<void*>(UnexpectedPosixAlign)};
    ApplicationHeapRegister_nid_no_patch(api.data());
}
GuestLocale::LibcxxFacet* zeroSharedFacet = nullptr;
const GuestLocale::LibcxxLocale* observedLocale = nullptr;
GuestLocale::LibcxxLocaleImp* observedImp = nullptr;

void APS5_VABI FailFacetCall(GuestLocale::LibcxxFacet*) { std::abort(); }

void APS5_VABI CountZeroShared(GuestLocale::LibcxxFacet* self) {
    ++zeroSharedCalls;
    zeroSharedFacet = self;
    if (observedLocale != nullptr) observedImp = observedLocale->imp;
}

const GuestLocale::LibcxxFacetVtable guestFacetVtable {FailFacetCall, FailFacetCall, CountZeroShared};
const GuestLocale::LibcxxFacetVtable noZeroSharedVtable {FailFacetCall, FailFacetCall, nullptr};

GuestLibcxxLocale Default() {
    GuestLibcxxLocale locale {};
    _ZNSt3__16localeC1Ev_nid_postfix(&locale);
    return locale;
}

GuestLibcxxLocale Copy(const GuestLibcxxLocale& source) {
    GuestLibcxxLocale locale {};
    _ZNSt3__16localeC1ERKS0__nid_postfix(&locale, &source);
    return locale;
}

GuestLibcxxLocale Install(const GuestLibcxxLocale& source, GuestLocale::LibcxxFacet* facet, std::int64_t id) {
    GuestLibcxxLocale locale {};
    _ZNSt3__16locale14__install_ctorERKS0_PNS0_5facetEl_nid_postfix(&locale, &source, facet, id);
    return locale;
}

void Destroy(GuestLibcxxLocale& locale) {
    _ZNSt3__16localeD1Ev_nid_postfix(&locale);
}

const GuestLibcxxLocale& Classic() {
    return *_ZNSt3__16locale7classicEv_nid_postfix();
}

bool Equal(const GuestLibcxxLocale& left, const GuestLibcxxLocale& right) {
    return _ZNKSt3__16localeeqERKS0__nid_postfix(&left, &right);
}

bool HasFacet(const GuestLibcxxLocale& locale, GuestLocale::LibcxxLocaleId& id) {
    return _ZNKSt3__16locale9has_facetERNS0_2idE_nid_postfix(&locale, &id);
}

GuestLocale::LibcxxFacet* UseFacet(const GuestLibcxxLocale& locale, GuestLocale::LibcxxLocaleId& id) {
    return _ZNKSt3__16locale9use_facetERNS0_2idE_nid_postfix(&locale, &id);
}

void RequireName(const GuestLibcxxLocale& locale, std::string_view expected) {
    GuestLibcxxString name {};
    name.bytes.fill(0xa5);
    REQUIRE(_ZNKSt3__16locale4nameEv_nid_postfix(&name, &locale) == &name);
    REQUIRE((name.bytes[0] & 1u) == 0);
    REQUIRE(name.bytes[0] >> 1u == expected.size());
    REQUIRE(std::memcmp(name.bytes.data() + 1, expected.data(), expected.size()) == 0);
    REQUIRE(name.bytes[1 + expected.size()] == 0);
}

const char* TypeName(const void* object) {
    const void* vtable = *static_cast<const void* const*>(object);
    return static_cast<const LibcException::TypeRecord*>(static_cast<const void* const*>(vtable)[-1])->name;
}

void RequireBadCast(const GuestLibcxxLocale& locale, GuestLocale::LibcxxLocaleId& id) {
    bool caught = false;
    try { UseFacet(locale, id); }
    catch (const std::runtime_error&) { std::abort(); }
    catch (const std::invalid_argument&) { std::abort(); }
    catch (const std::exception& error) {
        caught = true;
        REQUIRE(*reinterpret_cast<const void* const*>(&error) == &_ZTVSt8bad_cast_nid_postfix[2]);
        REQUIRE(std::strcmp(TypeName(&error), "St8bad_cast") == 0);
    }
    REQUIRE(caught);
}

template<typename TCall>
void RequireInvalid(TCall call) {
    bool caught = false;
    try { call(); }
    catch (const std::invalid_argument&) { caught = true; }
    REQUIRE(caught);
}

GuestLocale::LibcxxLocaleId* const classicIds[] {
    &_ZNSt3__17codecvtIcc11__mbstate_tE2idE_nid_postfix,
    &_ZNSt3__17collateIcE2idE_nid_postfix,
    &_ZNSt3__18messagesIcE2idE_nid_postfix,
    &_ZNSt3__18numpunctIcE2idE_nid_postfix,
    &_ZNSt3__18numpunctIwE2idE_nid_postfix,
};

GuestLocale::LibcxxLocaleId guestFacetId {};
GuestLocale::LibcxxLocaleId unusedFacetId {};

GuestLocale::LibcxxFacet MakeGuestFacet() {
    return GuestLocale::LibcxxFacet {&guestFacetVtable, -1};
}

void CheckClassic() {
    const GuestLibcxxLocale& classic = Classic();
    REQUIRE(&Classic() == &classic);
    REQUIRE(classic.imp != nullptr);
    RequireName(classic, "C");
    REQUIRE(Equal(classic, classic));
    for (GuestLocale::LibcxxLocaleId* id : classicIds) {
        REQUIRE(HasFacet(classic, *id));
        if (id == &_ZNSt3__17codecvtIcc11__mbstate_tE2idE_nid_postfix) {
            const auto* const facet = UseFacet(classic, *id);
            REQUIRE(facet != nullptr);
            const auto* const type = reinterpret_cast<const void* const*>(facet->vtable)[-1];
            REQUIRE(type == &_ZTINSt3__17codecvtIcc11__mbstate_tEE_nid_postfix);
        } else {
            REQUIRE(UseFacet(classic, *id) != nullptr);
        }
    }
    REQUIRE(!HasFacet(classic, guestFacetId));
    RequireBadCast(classic, guestFacetId);
}

struct TimeOutput {
    const void* methods;
    std::byte prefix[0x28];
    char* current;
    char* end;
};

int APS5_VABI RejectOverflow(void*, int) { return -1; }

char APS5_VABI NarrowMarker(const GuestLocale::LibcxxFacet*, char value, char) {
    return value == '@' ? '%' : value;
}

struct RecordingTimePut {
    GuestLocale::LibcxxFacet base;
    char calls[4]{};
    std::size_t count{};
};

void* APS5_VABI RecordTimePut(const GuestLocale::LibcxxFacet* self, void* output, void*, char,
                             const GuestTm*, char conversion, char modifier) {
    auto& recording = *const_cast<RecordingTimePut*>(reinterpret_cast<const RecordingTimePut*>(self));
    REQUIRE(recording.count + 2 <= sizeof(recording.calls));
    recording.calls[recording.count++] = modifier;
    recording.calls[recording.count++] = conversion;
    return output;
}

void CheckTimePut() {
    const auto put = _ZNKSt3__18time_putIcNS_19ostreambuf_iteratorIcNS_11char_traitsIcEEEEE3putES4_RNS_8ios_baseEcPK2tmPKcSC__nid_postfix;
    const auto* const facet = UseFacet(Classic(), _ZNSt3__18time_putIcNS_19ostreambuf_iteratorIcNS_11char_traitsIcEEEEE2idE_nid_postfix);
    const auto* const addressPoint = reinterpret_cast<const std::byte*>(facet->vtable);
    const LibcException::TypeRecord* type;
    std::memcpy(&type, addressPoint - sizeof(void*), sizeof(type));
    REQUIRE(type != nullptr && type->base == &_ZTINSt3__16locale5facetE_nid_postfix);
    REQUIRE(std::strcmp(type->name, "NSt3__18time_putIcNS_19ostreambuf_iteratorIcNS_11char_traitsIcEEEEEE") == 0);
    const struct {
        std::uintptr_t beforeOverflow[13];
        int (APS5_VABI* overflow)(void*, int);
    } methods{{}, RejectOverflow};
    char text[256]{};
    TimeOutput output{&methods, {}, text, text + sizeof(text)};
    alignas(void*) std::byte stream[0x98]{};
    _ZNSt3__18ios_base4initEPv_nid_postfix(stream, &output);
    const GuestTm time{.tm_mday = 7, .tm_mon = 3, .tm_year = 126};
    const auto format = [&](std::string_view pattern, void* target) {
        return put(facet, target, stream, ' ', &time, pattern.data(), pattern.data() + pattern.size());
    };
    REQUIRE(format("date %Y-%m-%Od %% %", &output) == &output);
    REQUIRE((std::string_view{text, output.current} == "date 2026-04-07 % %"));
    REQUIRE(format("%E", &output) == &output);
    REQUIRE((std::string_view{text, output.current} == "date 2026-04-07 % %%E"));

    const struct {
        GuestLocale::LibcxxFacetVtable facet;
        decltype(&RecordTimePut) put;
    } recordingMethods{guestFacetVtable, RecordTimePut};
    RecordingTimePut recording{{&recordingMethods.facet, 0}};
    constexpr std::string_view modifiers = "%Od%EY";
    REQUIRE(put(&recording.base, &output, stream, ' ', &time, modifiers.data(), modifiers.data() + modifiers.size()) == &output);
    REQUIRE((std::string_view{recording.calls, recording.count} == "OdEY"));

    output.end = output.current + 1;
    REQUIRE(format("XY%Y", &output) == nullptr);
    REQUIRE(output.current == output.end && output.end[-1] == 'X');
    REQUIRE(format("%m", nullptr) == nullptr);

    REQUIRE(setenv_nid_postfix("TZ", "UTC0", 1) == 0);
    output.current = text;
    output.end = text + sizeof(text);
    REQUIRE(format("[%Z]", &output) == &output);
    REQUIRE((std::string_view{text, output.current} == "[UTC]"));
    REQUIRE(setenv_nid_postfix("TZ", "EST5", 1) == 0);
    output.current = text;
    REQUIRE(format("%Y", &output) == &output);
    REQUIRE((std::string_view{text, output.current} == "2026"));
    REQUIRE(std::strcmp(std::getenv("TZ"), "UTC0") == 0);
    REQUIRE(format("%Z", nullptr) == nullptr);
    REQUIRE(std::strcmp(std::getenv("TZ"), "UTC0") == 0);

#ifdef __GLIBC__
    const std::string longName(128, 'A');
    REQUIRE(setenv_nid_postfix("TZ", (longName + "0").c_str(), 1) == 0);
    output.current = text;
    REQUIRE(format("[%Z]", &output) == &output);
    REQUIRE((std::string_view{text, output.current} == "[" + longName + "]"));
#endif

    const struct {
        GuestLocale::LibcxxFacetVtable facet;
        std::uintptr_t beforeNarrow[6];
        char (APS5_VABI* narrow)(const GuestLocale::LibcxxFacet*, char, char);
    } ctypeMethods{guestFacetVtable, {}, NarrowMarker};
    GuestLocale::LibcxxFacet ctype{&ctypeMethods.facet, 0};
    auto custom = Install(Classic(), &ctype, _ZNSt3__16locale2id5__getEv_nid_postfix(&_ZNSt3__15ctypeIcE2idE_nid_postfix));
    GuestLibcxxLocale previous{};
    _ZNSt3__18ios_base5imbueERKNS_6localeE_nid_postfix(&previous, stream, &custom);
    Destroy(previous);
    Destroy(custom);
    output.current = text;
    output.end = text + sizeof(text);
    REQUIRE(format("@m", &output) == &output);
    REQUIRE((std::string_view{text, output.current} == "04"));

    for (const char modifier : {'E', 'O'}) {
        char overlapping[]{'[', '%', modifier, '-', ']'};
        output.current = overlapping + 2;
        output.end = overlapping + 4;
        REQUIRE(format(std::string_view{overlapping + 1, 2}, &output) == &output);
        REQUIRE((std::string_view{overlapping, sizeof(overlapping)} == "[%%%]"));
    }
    _ZNSt3__19basic_iosIcNS_11char_traitsIcEEED2Ev_nid_postfix(stream);
}

void CheckClassicCtype() {
    constexpr std::uint64_t Alpha = 0x0100, Control = 0x0200, Digit = 0x0400, Lower = 0x1000,
        Space = 0x4000, Upper = 0x8000, Hex = 0x10000, Blank = 0x20000, Print = 0x40000;
    auto& id = _ZNSt3__15ctypeIcE2idE_nid_postfix;
    REQUIRE(HasFacet(Classic(), id));
    const auto* facet = UseFacet(Classic(), id);
    REQUIRE(facet != nullptr && facet->vtable != nullptr);
    REQUIRE(std::strcmp(TypeName(facet), "NSt3__15ctypeIcEE") == 0);
    const auto* type = static_cast<const LibcException::MultipleTypeRecord<2>*>(
        reinterpret_cast<const void* const*>(facet->vtable)[-1]);
    REQUIRE(type->flags == 0 && type->baseCount == 2);
    REQUIRE(type->bases[0].type == &_ZTINSt3__16locale5facetE_nid_postfix);
    REQUIRE(std::strcmp(type->bases[1].type->name, "NSt3__110ctype_baseE") == 0);
    REQUIRE(type->bases[0].offsetFlags == 2 && type->bases[1].offsetFlags == 2);

    GuestNarrowCtype layout{};
    std::memcpy(&layout, facet, sizeof(layout));
    REQUIRE(layout.classes != nullptr && !layout.ownsTable);
    const auto* classes = layout.classes;
    REQUIRE((classes['A'] & (Alpha | Upper | Lower | Hex | Print)) == (Alpha | Upper | Hex | Print));
    REQUIRE((classes['z'] & (Alpha | Upper | Lower | Hex | Print)) == (Alpha | Lower | Print));
    REQUIRE((classes['5'] & (Digit | Alpha | Hex | Print)) == (Digit | Hex | Print));
    REQUIRE((classes[' '] & (Space | Blank | Print | Control)) == (Space | Blank | Print));
    REQUIRE((classes['\t'] & (Space | Blank | Print | Control)) == (Space | Blank | Control));
    REQUIRE((classes['\n'] & (Space | Blank | Print | Control)) == (Space | Control));
    REQUIRE((classes[0x7f] & (Print | Control)) == Control);
    REQUIRE(classes[0x80] == 0 && classes[0xff] == 0);

    GuestNarrowCtypeVtable methods{};
    std::memcpy(&methods, facet->vtable, sizeof(methods));
    const char highByte = static_cast<char>(0xff);
    REQUIRE(methods.upper(facet, 'a') == 'A' && methods.upper(facet, highByte) == highByte);
    REQUIRE(methods.lower(facet, 'Z') == 'z' && methods.lower(facet, highByte) == highByte);
    REQUIRE(methods.widen(facet, 'a') == 'a' && methods.widen(facet, highByte) == highByte);
    REQUIRE(methods.narrow(facet, '\0', '?') == '\0' && methods.narrow(facet, highByte, '?') == '?');

    std::array<char, 5> text{'!', 'a', 'Z', highByte, '!'};
    auto* const first = text.data() + 1;
    const auto* const last = text.data() + 4;
    REQUIRE(methods.upperRange(facet, first, last) == last);
    REQUIRE((text == std::array<char, 5>{'!', 'A', 'Z', highByte, '!'}));
    REQUIRE(methods.lowerRange(facet, first, last) == last);
    REQUIRE((text == std::array<char, 5>{'!', 'a', 'z', highByte, '!'}));
    std::array<char, 5> converted{'#', '#', '#', '#', '#'};
    REQUIRE(methods.widenRange(facet, first, last, converted.data() + 1) == last);
    REQUIRE((converted == std::array<char, 5>{'#', 'a', 'z', highByte, '#'}));
    REQUIRE(methods.narrowRange(facet, first, last, '*', converted.data() + 1) == last);
    REQUIRE((converted == std::array<char, 5>{'#', 'a', 'z', '*', '#'}));
    REQUIRE(methods.narrowRange(facet, first, first, '?', converted.data()) == first && converted[0] == '#');
}

void CheckDefaultCopyAssign() {
    GuestLibcxxLocale first = Default();
    REQUIRE(first.imp == Classic().imp);
    REQUIRE(Equal(first, Classic()));
    RequireName(first, "C");
    GuestLibcxxLocale second = Copy(first);
    REQUIRE(second.imp == first.imp);
    REQUIRE(Equal(second, first));
    REQUIRE(_ZNSt3__16localeaSERKS0__nid_postfix(&second, &second) == &second);
    REQUIRE(second.imp == first.imp);
    Destroy(first);
    Destroy(second);
    GuestLibcxxLocale third = Default();
    REQUIRE(third.imp == Classic().imp);
    auto& ctypeId = _ZNSt3__15ctypeIcE2idE_nid_postfix;
    REQUIRE(HasFacet(third, ctypeId));
    REQUIRE(UseFacet(third, ctypeId) == UseFacet(Classic(), ctypeId));
    Destroy(third);
}

void CheckInstalledFacet() {
    GuestLocale::LibcxxFacet facet = MakeGuestFacet();
    const std::int64_t id = _ZNSt3__16locale2id5__getEv_nid_postfix(&guestFacetId);
    GuestLibcxxLocale installed = Install(Classic(), &facet, id);
    REQUIRE(installed.imp != nullptr && installed.imp != Classic().imp);
    REQUIRE(facet.sharedOwners == 0);
    RequireName(installed, "*");
    REQUIRE(Equal(installed, installed));
    REQUIRE(!Equal(installed, Classic()));
    REQUIRE(!Equal(Classic(), installed));
    REQUIRE(HasFacet(installed, guestFacetId));
    REQUIRE(UseFacet(installed, guestFacetId) == &facet);
    REQUIRE(HasFacet(installed, _ZNSt3__15ctypeIcE2idE_nid_postfix));
    auto& ctypeId = _ZNSt3__15ctypeIcE2idE_nid_postfix;
    REQUIRE(UseFacet(installed, ctypeId) == UseFacet(Classic(), ctypeId));
    REQUIRE(!HasFacet(installed, unusedFacetId));
    RequireBadCast(installed, unusedFacetId);
    REQUIRE(!HasFacet(Classic(), guestFacetId));

    GuestLibcxxLocale copy = Copy(installed);
    REQUIRE(copy.imp == installed.imp && Equal(copy, installed));
    REQUIRE(facet.sharedOwners == 0);

    GuestLibcxxLocale sibling = Install(Classic(), &facet, id);
    REQUIRE(sibling.imp != installed.imp);
    REQUIRE(facet.sharedOwners == 1);
    REQUIRE(!Equal(sibling, installed));

    GuestLibcxxLocale assigned = Default();
    REQUIRE(_ZNSt3__16localeaSERKS0__nid_postfix(&assigned, &installed) == &assigned);
    REQUIRE(assigned.imp == installed.imp && Equal(assigned, installed));
    REQUIRE(UseFacet(assigned, guestFacetId) == &facet);

    GuestLocale::LibcxxFacet replacement = MakeGuestFacet();
    GuestLibcxxLocale replaced = Install(installed, &replacement, id);
    REQUIRE(UseFacet(replaced, guestFacetId) == &replacement);
    REQUIRE(UseFacet(installed, guestFacetId) == &facet);
    REQUIRE(replacement.sharedOwners == 0);
    REQUIRE(facet.sharedOwners == 1);

    GuestLibcxxLocale same = Install(installed, &facet, id);
    REQUIRE(facet.sharedOwners == 2);
    REQUIRE(UseFacet(same, guestFacetId) == &facet);
    Destroy(same);
    REQUIRE(facet.sharedOwners == 1);

    Destroy(installed);
    Destroy(copy);
    REQUIRE(facet.sharedOwners == 1);
    REQUIRE(UseFacet(assigned, guestFacetId) == &facet);
    Destroy(assigned);
    REQUIRE(facet.sharedOwners == 0);
    REQUIRE(zeroSharedCalls == 0);
    Destroy(replaced);
    REQUIRE(replacement.sharedOwners == -1);
    REQUIRE(zeroSharedCalls == 1 && zeroSharedFacet == &replacement);
    Destroy(sibling);
    REQUIRE(facet.sharedOwners == -1);
    REQUIRE(zeroSharedCalls == 2 && zeroSharedFacet == &facet);
}

void CheckStandardSlotReplacement() {
    GuestLocale::LibcxxFacet facet = MakeGuestFacet();
    auto& ctypeId = _ZNSt3__15ctypeIcE2idE_nid_postfix;
    auto& numPutId = _ZNSt3__17num_putIcNS_19ostreambuf_iteratorIcNS_11char_traitsIcEEEEE2idE_nid_postfix;
    const auto* classicFacet = UseFacet(Classic(), ctypeId);
    const auto* classicNumPut = UseFacet(Classic(), numPutId);
    const std::int64_t numPutOwners = classicNumPut->sharedOwners;
    GuestLibcxxLocale installed = Install(Classic(), &facet, _ZNSt3__16locale2id5__getEv_nid_postfix(&ctypeId));
    REQUIRE(UseFacet(installed, ctypeId) == &facet);
    REQUIRE(UseFacet(Classic(), ctypeId) == classicFacet);
    REQUIRE(UseFacet(installed, numPutId) == classicNumPut);
    REQUIRE(classicNumPut->sharedOwners == numPutOwners);
    REQUIRE(UseFacet(installed, _ZNSt3__18messagesIcE2idE_nid_postfix) == UseFacet(Classic(), _ZNSt3__18messagesIcE2idE_nid_postfix));
    const int before = zeroSharedCalls;
    Destroy(installed);
    REQUIRE(zeroSharedCalls == before + 1 && zeroSharedFacet == &facet);
    REQUIRE(UseFacet(Classic(), ctypeId) == classicFacet);
    REQUIRE(classicNumPut->sharedOwners == numPutOwners);
}

void CheckNullFacetShares() {
    GuestLocale::LibcxxFacet facet = MakeGuestFacet();
    GuestLibcxxLocale installed = Install(Classic(), &facet, _ZNSt3__16locale2id5__getEv_nid_postfix(&guestFacetId));
    GuestLibcxxLocale shared = Install(installed, nullptr, 0);
    REQUIRE(shared.imp == installed.imp && Equal(shared, installed));
    RequireName(shared, "*");
    Destroy(installed);
    REQUIRE(UseFacet(shared, guestFacetId) == &facet);
    const int before = zeroSharedCalls;
    Destroy(shared);
    REQUIRE(zeroSharedCalls == before + 1);

    GuestLibcxxLocale classicShare = Install(Classic(), nullptr, 0);
    REQUIRE(classicShare.imp == Classic().imp);
    RequireName(classicShare, "C");
    Destroy(classicShare);
}

void CheckLargeId() {
    GuestLocale::LibcxxFacet facet = MakeGuestFacet();
    const std::int64_t id = _ZNSt3__16locale2id5__getEv_nid_postfix(&unusedFacetId) + 64;
    GuestLibcxxLocale installed = Install(Classic(), &facet, id);
    REQUIRE(!HasFacet(installed, unusedFacetId));
    REQUIRE(facet.sharedOwners == 0);
    Destroy(installed);
    REQUIRE(facet.sharedOwners == -1);
}

void Assign(GuestLibcxxLocale& target, const GuestLibcxxLocale& source) {
    REQUIRE(_ZNSt3__16localeaSERKS0__nid_postfix(&target, &source) == &target);
}

void CheckAssignReleasesLastOwner() {
    GuestLocale::LibcxxFacet facet = MakeGuestFacet();
    GuestLibcxxLocale installed = Install(Classic(), &facet, _ZNSt3__16locale2id5__getEv_nid_postfix(&guestFacetId));
    const int before = zeroSharedCalls;
    observedLocale = &installed;
    Assign(installed, Classic());
    observedLocale = nullptr;
    REQUIRE(observedImp == Classic().imp);
    REQUIRE(installed.imp == Classic().imp);
    REQUIRE(facet.sharedOwners == -1);
    REQUIRE(zeroSharedCalls == before + 1 && zeroSharedFacet == &facet);
    REQUIRE(!HasFacet(installed, guestFacetId));
    Destroy(installed);
}

void CheckInstallFailureReleasesFacet() {
    GuestLocale::LibcxxFacet fresh = MakeGuestFacet();
    const int before = zeroSharedCalls;
    bool caught = false;
    try { Install(Classic(), &fresh, INT64_MAX); }
    catch (const std::length_error&) { caught = true; }
    REQUIRE(caught);
    REQUIRE(fresh.sharedOwners == -1);
    REQUIRE(zeroSharedCalls == before + 1 && zeroSharedFacet == &fresh);

    GuestLocale::LibcxxFacet held = MakeGuestFacet();
    GuestLibcxxLocale installed = Install(Classic(), &held, _ZNSt3__16locale2id5__getEv_nid_postfix(&guestFacetId));
    caught = false;
    try { Install(installed, &held, INT64_MAX); }
    catch (const std::length_error&) { caught = true; }
    REQUIRE(caught);
    REQUIRE(held.sharedOwners == 0);
    REQUIRE(zeroSharedCalls == before + 1);
    Destroy(installed);
    REQUIRE(zeroSharedCalls == before + 2 && zeroSharedFacet == &held);
}

struct GuardedTestPages {
    unsigned char* base = nullptr;
    std::size_t pageSize = 4096;

    GuardedTestPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        REQUIRE(base != nullptr);
        DWORD previous = 0;
        REQUIRE(VirtualProtect(base + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0);
#else
        const long size = sysconf(_SC_PAGESIZE);
        pageSize = size > 0 ? static_cast<std::size_t>(size) : 4096;
        void* mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        REQUIRE(mapped != MAP_FAILED);
        base = static_cast<unsigned char*>(mapped);
        REQUIRE(mprotect(base + pageSize, pageSize, PROT_NONE) == 0);
#endif
    }

    ~GuardedTestPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 2);
#endif
    }

    GuardedTestPages(const GuardedTestPages&) = delete;
    GuardedTestPages& operator=(const GuardedTestPages&) = delete;

    unsigned char* End() const { return base + pageSize; }

    void MakeReadOnly() {
#ifdef _WIN32
        DWORD previous = 0;
        REQUIRE(VirtualProtect(base, pageSize, PAGE_READONLY, &previous) != 0);
#else
        REQUIRE(mprotect(base, pageSize, PROT_READ) == 0);
#endif
    }
};

void CheckClassicUtf32Codecvt() {
    auto& id = _ZNSt3__17codecvtIDic11__mbstate_tE2idE_nid_postfix;
    REQUIRE(HasFacet(Classic(), id));
    const GuestLibcxxFacet* const facet = UseFacet(Classic(), id);
    REQUIRE(facet != nullptr && facet->vtable != nullptr);

    GuestLibcxxLocale def = Default();
    REQUIRE(UseFacet(def, id) == facet);
    Destroy(def);

    const auto* const vtable = reinterpret_cast<const GuestLocale::LibcxxUtf32CodecvtVtable*>(
        reinterpret_cast<const std::uintptr_t*>(facet->vtable) - 2);
    REQUIRE(vtable->offsetToTop == 0);
    REQUIRE(vtable->type != nullptr);
    REQUIRE(std::strcmp(vtable->type->name, "NSt3__17codecvtIDic11__mbstate_tEE") == 0);
    REQUIRE(vtable->type->flags == 0 && vtable->type->baseCount == 2);
    REQUIRE(vtable->type->bases[0].type == &_ZTINSt3__16locale5facetE_nid_postfix && vtable->type->bases[0].offsetFlags == 2);
    REQUIRE(std::strcmp(vtable->type->bases[1].type->name, "NSt3__112codecvt_baseE") == 0 && vtable->type->bases[1].offsetFlags == 2);

    REQUIRE(vtable->encoding(facet) == 0);
    REQUIRE(!vtable->alwaysNoconv(facet));
    REQUIRE(vtable->maxLength(facet) == 4);

    std::array<std::uint64_t, 16> state{};
    state.fill(0x5a3c96e17284bd0fULL);
    const auto untouchedState = state;

    std::array<char, 4> unshiftBuf{'#', '#', '#', '#'};
    char* unshiftNext = nullptr;
    REQUIRE(vtable->unshift(facet, state.data(), unshiftBuf.data(), unshiftBuf.data() + unshiftBuf.size(), &unshiftNext) == 3);
    REQUIRE(unshiftNext == unshiftBuf.data() && (unshiftBuf == std::array<char, 4>{'#', '#', '#', '#'}));
    REQUIRE(vtable->unshift(facet, state.data(), nullptr, nullptr, &unshiftNext) == 3 && unshiftNext == nullptr);
    REQUIRE(state == untouchedState);

    const std::array<char32_t, 15> scalars{
        0x0000u, 0x0041u, 0x007Fu, 0x0080u, 0x00E9u, 0x07FFu, 0x0800u, 0x20ACu,
        0xD7FFu, 0xE000u, 0xFEFFu, 0xFFFFu, 0x10000u, 0x1F600u, 0x10FFFFu,
    };
    const std::array<unsigned char, 39> expectedUtf8{
        0x00, 0x41, 0x7F,
        0xC2, 0x80, 0xC3, 0xA9, 0xDF, 0xBF,
        0xE0, 0xA0, 0x80, 0xE2, 0x82, 0xAC, 0xED, 0x9F, 0xBF, 0xEE, 0x80, 0x80, 0xEF, 0xBB, 0xBF, 0xEF, 0xBF, 0xBF,
        0xF0, 0x90, 0x80, 0x80, 0xF0, 0x9F, 0x98, 0x80, 0xF4, 0x8F, 0xBF, 0xBF,
    };
    std::array<char, 40> utf8Out{};
    utf8Out.fill('\x77');
    const char32_t* outFromNext = nullptr;
    char* outToNext = nullptr;
    REQUIRE(vtable->out(
        facet, state.data(), scalars.data(), scalars.data() + scalars.size(), &outFromNext,
        utf8Out.data(), utf8Out.data() + expectedUtf8.size(), &outToNext) == 0);
    REQUIRE(outFromNext == scalars.data() + scalars.size() && outToNext == utf8Out.data() + expectedUtf8.size());
    REQUIRE(std::memcmp(utf8Out.data(), expectedUtf8.data(), expectedUtf8.size()) == 0);
    REQUIRE(utf8Out[expectedUtf8.size()] == '\x77' && state == untouchedState);

    std::array<char32_t, 16> wideOut{};
    wideOut.fill(0x7777u);
    const char* inFromNext = nullptr;
    char32_t* inToNext = nullptr;
    REQUIRE(vtable->in(
        facet, state.data(), utf8Out.data(), utf8Out.data() + expectedUtf8.size(), &inFromNext,
        wideOut.data(), wideOut.data() + scalars.size(), &inToNext) == 0);
    REQUIRE(inFromNext == utf8Out.data() + expectedUtf8.size() && inToNext == wideOut.data() + scalars.size());
    REQUIRE(std::memcmp(wideOut.data(), scalars.data(), sizeof(scalars)) == 0);
    REQUIRE(wideOut[scalars.size()] == 0x7777u && state == untouchedState);

    REQUIRE(vtable->out(facet, state.data(), scalars.data(), scalars.data(), &outFromNext, utf8Out.data(), utf8Out.data(), &outToNext) == 0);
    REQUIRE(outFromNext == scalars.data() && outToNext == utf8Out.data());
    REQUIRE(vtable->in(facet, state.data(), utf8Out.data(), utf8Out.data(), &inFromNext, wideOut.data(), wideOut.data(), &inToNext) == 0);
    REQUIRE(inFromNext == utf8Out.data() && inToNext == wideOut.data());
    REQUIRE(vtable->out(facet, state.data(), nullptr, nullptr, &outFromNext, nullptr, nullptr, &outToNext) == 0);
    REQUIRE(outFromNext == nullptr && outToNext == nullptr);
    REQUIRE(vtable->in(facet, state.data(), nullptr, nullptr, &inFromNext, nullptr, nullptr, &inToNext) == 0);
    REQUIRE(inFromNext == nullptr && inToNext == nullptr);

    const char singleAscii[] = "A";
    REQUIRE(vtable->in(facet, state.data(), singleAscii, singleAscii + 1, &inFromNext, wideOut.data(), wideOut.data(), &inToNext) == 1);
    REQUIRE(inFromNext == singleAscii && inToNext == wideOut.data());

    const unsigned char trunc2[] = {0x41, 0xC3};
    wideOut.fill(0x7777u);
    REQUIRE(vtable->in(
        facet, state.data(), reinterpret_cast<const char*>(trunc2), reinterpret_cast<const char*>(trunc2 + 2), &inFromNext,
        wideOut.data(), wideOut.data() + 4, &inToNext) == 1);
    REQUIRE(inFromNext == reinterpret_cast<const char*>(trunc2 + 1) && inToNext == wideOut.data() + 1 && wideOut[0] == 0x41u);

    const unsigned char trunc3[] = {0xE2, 0x82};
    REQUIRE(vtable->in(
        facet, state.data(), reinterpret_cast<const char*>(trunc3), reinterpret_cast<const char*>(trunc3 + 2), &inFromNext,
        wideOut.data(), wideOut.data() + 4, &inToNext) == 1);
    REQUIRE(inFromNext == reinterpret_cast<const char*>(trunc3) && inToNext == wideOut.data());

    const unsigned char trunc4[] = {0xF0, 0x9F, 0x98};
    REQUIRE(vtable->in(
        facet, state.data(), reinterpret_cast<const char*>(trunc4), reinterpret_cast<const char*>(trunc4 + 3), &inFromNext,
        wideOut.data(), wideOut.data() + 4, &inToNext) == 1);
    REQUIRE(inFromNext == reinterpret_cast<const char*>(trunc4) && inToNext == wideOut.data());
    REQUIRE(vtable->in(
        facet, state.data(), reinterpret_cast<const char*>(trunc4), reinterpret_cast<const char*>(trunc4 + 1), &inFromNext,
        wideOut.data(), wideOut.data() + 4, &inToNext) == 1);
    REQUIRE(inFromNext == reinterpret_cast<const char*>(trunc4) && inToNext == wideOut.data());

    const unsigned char exhaustIn[] = {0x41, 0xC3, 0xA9, 0xF0, 0x9F, 0x98, 0x80};
    wideOut.fill(0x7777u);
    REQUIRE(vtable->in(
        facet, state.data(), reinterpret_cast<const char*>(exhaustIn), reinterpret_cast<const char*>(exhaustIn + sizeof(exhaustIn)), &inFromNext,
        wideOut.data(), wideOut.data() + 2, &inToNext) == 1);
    REQUIRE(inFromNext == reinterpret_cast<const char*>(exhaustIn + 3) && inToNext == wideOut.data() + 2);
    REQUIRE(wideOut[0] == 0x41u && wideOut[1] == 0xE9u && wideOut[2] == 0x7777u);

    const unsigned char midInvalid[] = {0x41, 0x80, 0x42};
    wideOut.fill(0x7777u);
    REQUIRE(vtable->in(
        facet, state.data(), reinterpret_cast<const char*>(midInvalid), reinterpret_cast<const char*>(midInvalid + 3), &inFromNext,
        wideOut.data(), wideOut.data() + 4, &inToNext) == 2);
    REQUIRE(inFromNext == reinterpret_cast<const char*>(midInvalid + 1) && inToNext == wideOut.data() + 1 && wideOut[0] == 0x41u);

    const std::array<std::string_view, 14> invalidUtf8{
        std::string_view("\xC0\xAF", 2),
        std::string_view("\xE0\x9F\xBF", 3),
        std::string_view("\xE0\x80", 2),
        std::string_view("\xED\xA0\x80", 3),
        std::string_view("\xED\xBF\xBF", 3),
        std::string_view("\xF0\x8F\xBF\xBF", 4),
        std::string_view("\xF4\x90\x80\x80", 4),
        std::string_view("\xF5\x80\x80\x80", 4),
        std::string_view("\xC3\x41", 2),
        std::string_view("\xC1\x81", 2),
        std::string_view("\xE2\x28\xAC", 3),
        std::string_view("\xE2\x82\x28", 3),
        std::string_view("\xF0\x9F\x28", 3),
        std::string_view("\xF0\x9F\x98\x28", 4),
    };
    for (std::string_view bad : invalidUtf8) {
        REQUIRE(vtable->in(facet, state.data(), bad.data(), bad.data() + bad.size(), &inFromNext, wideOut.data(), wideOut.data() + 4, &inToNext) == 2);
        REQUIRE(inFromNext == bad.data() && inToNext == wideOut.data());
    }

    const std::array<char32_t, 2> outPair{0x41u, 0x20ACu};
    utf8Out.fill('\x77');
    REQUIRE(vtable->out(facet, state.data(), outPair.data() + 1, outPair.data() + 2, &outFromNext, utf8Out.data(), utf8Out.data() + 2, &outToNext) == 1);
    REQUIRE(outFromNext == outPair.data() + 1 && outToNext == utf8Out.data() && utf8Out[0] == '\x77');
    REQUIRE(vtable->out(facet, state.data(), outPair.data(), outPair.data() + 2, &outFromNext, utf8Out.data(), utf8Out.data() + 3, &outToNext) == 1);
    REQUIRE(outFromNext == outPair.data() + 1 && outToNext == utf8Out.data() + 1 && utf8Out[0] == 'A' && utf8Out[1] == '\x77');
    const std::array<char32_t, 2> suppPair{0x41u, 0x1F600u};
    REQUIRE(vtable->out(facet, state.data(), suppPair.data(), suppPair.data() + 2, &outFromNext, utf8Out.data(), utf8Out.data() + 4, &outToNext) == 1);
    REQUIRE(outFromNext == suppPair.data() + 1 && outToNext == utf8Out.data() + 1);
    REQUIRE(vtable->out(facet, state.data(), suppPair.data(), suppPair.data() + 1, &outFromNext, utf8Out.data(), utf8Out.data(), &outToNext) == 1);
    REQUIRE(outFromNext == suppPair.data() && outToNext == utf8Out.data());

    const std::array<char32_t, 3> outSurrogate{0x41u, 0xD800u, 0x42u};
    utf8Out.fill('\x77');
    REQUIRE(vtable->out(facet, state.data(), outSurrogate.data(), outSurrogate.data() + 3, &outFromNext, utf8Out.data(), utf8Out.data() + 8, &outToNext) == 2);
    REQUIRE(outFromNext == outSurrogate.data() + 1 && outToNext == utf8Out.data() + 1 && utf8Out[0] == 'A');
    const char32_t highSurrogateEnd = 0xDFFFu;
    const char32_t pastMax = 0x110000u;
    REQUIRE(vtable->out(facet, state.data(), &highSurrogateEnd, &highSurrogateEnd + 1, &outFromNext, utf8Out.data(), utf8Out.data(), &outToNext) == 2);
    REQUIRE(outFromNext == &highSurrogateEnd && outToNext == utf8Out.data());
    REQUIRE(vtable->out(facet, state.data(), &pastMax, &pastMax + 1, &outFromNext, utf8Out.data(), utf8Out.data(), &outToNext) == 2);
    REQUIRE(outFromNext == &pastMax && outToNext == utf8Out.data());

    const unsigned char lenBytes[] = {0x41, 0xC3, 0xA9, 0xE2, 0x82, 0xAC, 0xF0, 0x9F, 0x98, 0x80, 0x5A};
    const char* lenBegin = reinterpret_cast<const char*>(lenBytes);
    const char* lenEnd = lenBegin + sizeof(lenBytes);
    REQUIRE(vtable->length(facet, state.data(), lenBegin, lenEnd, 0) == 0);
    REQUIRE(vtable->length(facet, state.data(), lenBegin, lenEnd, 1) == 1);
    REQUIRE(vtable->length(facet, state.data(), lenBegin, lenEnd, 2) == 3);
    REQUIRE(vtable->length(facet, state.data(), lenBegin, lenEnd, 3) == 6);
    REQUIRE(vtable->length(facet, state.data(), lenBegin, lenEnd, 4) == 10);
    REQUIRE(vtable->length(facet, state.data(), lenBegin, lenEnd, 5) == 11);
    REQUIRE(vtable->length(facet, state.data(), lenBegin, lenEnd, 99) == 11);
    REQUIRE(vtable->length(facet, state.data(), lenBegin, lenBegin, 10) == 0);
    REQUIRE(vtable->length(facet, state.data(), nullptr, nullptr, 10) == 0);
    const unsigned char lenTrunc[] = {0x41, 0xF0, 0x9F, 0x98};
    REQUIRE(vtable->length(facet, state.data(), reinterpret_cast<const char*>(lenTrunc), reinterpret_cast<const char*>(lenTrunc + 4), 4) == 1);
    const unsigned char lenBadSurrogate[] = {0x41, 0xED, 0xA0, 0x80};
    REQUIRE(vtable->length(facet, state.data(), reinterpret_cast<const char*>(lenBadSurrogate), reinterpret_cast<const char*>(lenBadSurrogate + 4), 4) == 1);
    const unsigned char lenBadRange[] = {0x41, 0xF4, 0x90, 0x80, 0x80};
    REQUIRE(vtable->length(facet, state.data(), reinterpret_cast<const char*>(lenBadRange), reinterpret_cast<const char*>(lenBadRange + 5), 4) == 1);
    const char bomBytes[] = "\xEF\xBB\xBF" "A";
    REQUIRE(vtable->length(facet, state.data(), bomBytes, bomBytes + 4, 1) == 3);
    REQUIRE(state == untouchedState);

    const std::int64_t initialOwners = facet->sharedOwners;
    GuestLibcxxLocale copied = Copy(Classic());
    Destroy(copied);
    GuestLocale::LibcxxFacet replacement = MakeGuestFacet();
    GuestLibcxxLocale replaced = Install(Classic(), &replacement, _ZNSt3__16locale2id5__getEv_nid_postfix(&id));
    REQUIRE(UseFacet(replaced, id) == &replacement);
    Destroy(replaced);
    GuestLibcxxLocale shared = Install(Classic(), &replacement, _ZNSt3__16locale2id5__getEv_nid_postfix(&guestFacetId));
    REQUIRE(UseFacet(shared, id) == facet);
    Destroy(shared);
    REQUIRE(UseFacet(Classic(), id) == facet && facet->sharedOwners == initialOwners);
    vtable->facet.destroy(const_cast<GuestLibcxxFacet*>(facet));
    RequireInvalid([&] { vtable->facet.deleteObject(const_cast<GuestLibcxxFacet*>(facet)); });
    RequireInvalid([&] { vtable->facet.onZeroShared(const_cast<GuestLibcxxFacet*>(facet)); });
    REQUIRE(UseFacet(Classic(), id) == facet && facet->sharedOwners == initialOwners);

    GuardedTestPages sourcePages;
    char* const guardedBytes = reinterpret_cast<char*>(sourcePages.End() - 5);
    std::memcpy(guardedBytes, "\xF0\x9F\x98\x80" "A", 5);
    errno = EAGAIN;
    REQUIRE(vtable->in(facet, state.data(), guardedBytes, guardedBytes + 5, &inFromNext, wideOut.data(), wideOut.data() + 2, &inToNext) == 0);
    REQUIRE(inFromNext == guardedBytes + 5 && inToNext == wideOut.data() + 2 && wideOut[0] == 0x1F600u && wideOut[1] == 0x41u && errno == EAGAIN);
    REQUIRE(vtable->length(facet, state.data(), guardedBytes, guardedBytes + 5, 2) == 5 && errno == EAGAIN);
    REQUIRE(vtable->length(facet, state.data(), guardedBytes + 4, guardedBytes + 6, 1) == 1 && errno == EAGAIN);
    guardedBytes[4] = static_cast<char>(0xE2);
    REQUIRE(vtable->length(facet, state.data(), guardedBytes + 4, guardedBytes + 6, 1) == 0 && errno == EAGAIN);
    guardedBytes[4] = 'A';
    RequireInvalid([&] {
        vtable->in(facet, state.data(), guardedBytes, guardedBytes + 6, &inFromNext, wideOut.data(), wideOut.data() + 4, &inToNext);
    });
    REQUIRE(errno == EAGAIN);
    RequireInvalid([&] {
        vtable->length(facet, state.data(), guardedBytes, guardedBytes + 6, 4);
    });
    REQUIRE(errno == EAGAIN);

    GuardedTestPages scalarSourcePages;
    auto* const guardedScalars = reinterpret_cast<char32_t*>(scalarSourcePages.End() - sizeof(char32_t));
    *guardedScalars = 0x1F600u;
    REQUIRE(vtable->out(facet, state.data(), guardedScalars, guardedScalars + 1, &outFromNext, utf8Out.data(), utf8Out.data() + 4, &outToNext) == 0);
    REQUIRE(outFromNext == guardedScalars + 1 && outToNext == utf8Out.data() + 4 && errno == EAGAIN);
    RequireInvalid([&] {
        vtable->out(facet, state.data(), guardedScalars, guardedScalars + 2, &outFromNext, utf8Out.data(), utf8Out.data() + 8, &outToNext);
    });
    REQUIRE(errno == EAGAIN);

    GuardedTestPages destPages;
    auto* const guardedWideDest = reinterpret_cast<char32_t*>(destPages.End() - sizeof(char32_t));
    REQUIRE(vtable->in(facet, state.data(), singleAscii, singleAscii + 1, &inFromNext, guardedWideDest, guardedWideDest + 100, &inToNext) == 0);
    REQUIRE(inToNext == guardedWideDest + 1 && guardedWideDest[0] == 0x41u && errno == EAGAIN);
    RequireInvalid([&] {
        vtable->in(facet, state.data(), reinterpret_cast<const char*>(exhaustIn), reinterpret_cast<const char*>(exhaustIn + 3),
            &inFromNext, guardedWideDest, guardedWideDest + 2, &inToNext);
    });
    REQUIRE(errno == EAGAIN);
    char* const guardedNarrowDest = reinterpret_cast<char*>(destPages.End() - 4);
    const char32_t emoji = 0x1F600u;
    REQUIRE(vtable->out(facet, state.data(), &emoji, &emoji + 1, &outFromNext, guardedNarrowDest, guardedNarrowDest + 100, &outToNext) == 0);
    REQUIRE(outToNext == guardedNarrowDest + 4 && errno == EAGAIN);
    RequireInvalid([&] {
        vtable->out(facet, state.data(), &emoji, &emoji + 1, &outFromNext, guardedNarrowDest + 1, guardedNarrowDest + 5, &outToNext);
    });
    REQUIRE(errno == EAGAIN);

    GuardedTestPages readOnlyPages;
    auto* const readOnlyNextWide = reinterpret_cast<char32_t**>(readOnlyPages.End() - sizeof(char32_t*));
    auto* const readOnlyNextChar = reinterpret_cast<char**>(readOnlyPages.End() - sizeof(char*));
    auto* const readOnlyWideBuf = reinterpret_cast<char32_t*>(readOnlyPages.base);
    auto* const readOnlyNarrowBuf = reinterpret_cast<char*>(readOnlyPages.base);
    readOnlyPages.MakeReadOnly();
    RequireInvalid([&] { vtable->in(facet, state.data(), singleAscii, singleAscii + 1, &inFromNext, readOnlyWideBuf, readOnlyWideBuf + 1, &inToNext); });
    RequireInvalid([&] { vtable->out(facet, state.data(), &emoji, &emoji + 1, &outFromNext, readOnlyNarrowBuf, readOnlyNarrowBuf + 4, &outToNext); });
    RequireInvalid([&] { vtable->in(facet, state.data(), singleAscii, singleAscii + 1, &inFromNext, wideOut.data(), wideOut.data() + 1, readOnlyNextWide); });
    RequireInvalid([&] { vtable->in(facet, state.data(), singleAscii, singleAscii + 1, nullptr, wideOut.data(), wideOut.data() + 1, &inToNext); });
    RequireInvalid([&] { vtable->out(facet, state.data(), &emoji, &emoji + 1, &outFromNext, utf8Out.data(), utf8Out.data() + 4, readOnlyNextChar); });
    RequireInvalid([&] { vtable->out(facet, state.data(), &emoji, &emoji + 1, nullptr, utf8Out.data(), utf8Out.data() + 4, &outToNext); });
    RequireInvalid([&] { vtable->unshift(facet, state.data(), utf8Out.data(), utf8Out.data() + 1, readOnlyNextChar); });
    RequireInvalid([&] { vtable->unshift(facet, state.data(), utf8Out.data(), utf8Out.data() + 1, nullptr); });
    REQUIRE(errno == EAGAIN);

    RequireInvalid([&] { vtable->in(facet, state.data(), singleAscii + 1, singleAscii, &inFromNext, wideOut.data(), wideOut.data() + 1, &inToNext); });
    RequireInvalid([&] { vtable->in(facet, state.data(), nullptr, singleAscii + 1, &inFromNext, wideOut.data(), wideOut.data() + 1, &inToNext); });
    RequireInvalid([&] {
        vtable->in(facet, state.data(), singleAscii, singleAscii + 1, &inFromNext,
            wideOut.data(), reinterpret_cast<char32_t*>(reinterpret_cast<std::uintptr_t>(wideOut.data()) + 2), &inToNext);
    });
    RequireInvalid([&] { vtable->out(facet, state.data(), scalars.data() + 1, scalars.data(), &outFromNext, utf8Out.data(), utf8Out.data() + 4, &outToNext); });
    RequireInvalid([&] {
        vtable->out(facet, state.data(), scalars.data(),
            reinterpret_cast<const char32_t*>(reinterpret_cast<std::uintptr_t>(scalars.data()) + 2),
            &outFromNext, utf8Out.data(), utf8Out.data() + 4, &outToNext);
    });
    RequireInvalid([&] { vtable->length(facet, state.data(), singleAscii + 1, singleAscii, 1); });
    RequireInvalid([&] { vtable->length(facet, state.data(), nullptr, singleAscii + 1, 1); });
    RequireInvalid([&] { vtable->facet.destroy(nullptr); });
    RequireInvalid([&] { vtable->facet.destroy(reinterpret_cast<GuestLibcxxFacet*>(sourcePages.End())); });
    REQUIRE(errno == EAGAIN);

    alignas(256) std::array<char32_t, 2> overlappingOutput{};
    char32_t* overlappingNext = overlappingOutput.data();
    constexpr std::size_t lowByte = std::endian::native == std::endian::little ? 0 : sizeof(overlappingNext) - 1;
    const auto* const overlappingInput = reinterpret_cast<const char*>(&overlappingNext) + lowByte;
    const auto expected = static_cast<unsigned char>(*overlappingInput);
    REQUIRE(vtable->in(
        facet, state.data(), overlappingInput, overlappingInput + 1, &inFromNext,
        overlappingOutput.data() + 1, overlappingOutput.data() + 2, &overlappingNext) == 0);
    REQUIRE(overlappingOutput.back() == expected);
    REQUIRE(inFromNext == overlappingInput + 1 && overlappingNext == overlappingOutput.data() + 2);
}

void CheckInvalid() {
    GuestLocale::LibcxxFacet facet = MakeGuestFacet();
    GuestLibcxxLocale empty {};
    GuestLibcxxLocale target {};
    RequireInvalid([&] { _ZNSt3__16localeC1Ev_nid_postfix(nullptr); });
    RequireInvalid([&] { _ZNSt3__16localeC1ERKS0__nid_postfix(&target, nullptr); });
    RequireInvalid([&] { _ZNSt3__16localeC1ERKS0__nid_postfix(&target, &empty); });
    RequireInvalid([&] { Destroy(empty); });
    RequireInvalid([&] { Install(Classic(), &facet, -1); });
    RequireInvalid([&] { Install(empty, &facet, 0); });
    RequireInvalid([&] {
        Install(Classic(), reinterpret_cast<GuestLocale::LibcxxFacet*>(reinterpret_cast<std::uintptr_t>(&facet) + 1), 0);
    });
    RequireInvalid([&] { Equal(empty, Classic()); });
    RequireInvalid([&] { Equal(Classic(), empty); });
    RequireInvalid([&] { _ZNSt3__16localeC1ERKS0__nid_postfix(nullptr, &Classic()); });
    RequireInvalid([&] { _ZNSt3__16localeaSERKS0__nid_postfix(nullptr, &Classic()); });
    RequireInvalid([&] { _ZNSt3__16localeaSERKS0__nid_postfix(&target, nullptr); });
    RequireInvalid([&] {
        _ZNSt3__16locale14__install_ctorERKS0_PNS0_5facetEl_nid_postfix(nullptr, &Classic(), &facet, 0);
    });
    RequireInvalid([&] { Install(empty, nullptr, 0); });
    RequireInvalid([&] { UseFacet(empty, guestFacetId); });
    RequireInvalid([&] { RequireName(empty, ""); });
    RequireInvalid([&] { _ZNKSt3__16locale4nameEv_nid_postfix(nullptr, &Classic()); });
    GuestLocale::LibcxxFacet noVtable {nullptr, -1};
    GuestLocale::LibcxxFacet noZeroShared {&noZeroSharedVtable, -1};
    RequireInvalid([&] { Install(Classic(), &noVtable, 0); });
    RequireInvalid([&] { Install(Classic(), &noZeroShared, 0); });
    REQUIRE(noVtable.sharedOwners == -1 && noZeroShared.sharedOwners == -1);
    RequireInvalid([&] { HasFacet(empty, guestFacetId); });
    RequireInvalid([&] { _ZNKSt3__16locale9has_facetERNS0_2idE_nid_postfix(&Classic(), nullptr); });
    REQUIRE(facet.sharedOwners == -1);
}

template<typename T>
T Slot(const GuestLocale::LibcxxFacet* facet, std::size_t offset) {
    T method {};
    std::memcpy(&method, reinterpret_cast<const std::byte*>(facet->vtable) + offset, sizeof(method));
    return method;
}

using StringMethod = void* (APS5_VABI*)(void*, const GuestLocale::LibcxxFacet*);

GuestLibcxxString CallString(const GuestLocale::LibcxxFacet* facet, std::size_t offset) {
    GuestLibcxxString result {};
    result.bytes.fill(0xa5);
    REQUIRE(Slot<StringMethod>(facet, offset)(&result, facet) == &result);
    return result;
}

void RequireNarrowString(const GuestLibcxxString& value, std::string_view expected) {
    REQUIRE(value.bytes[0] == expected.size() << 1);
    REQUIRE(std::memcmp(value.bytes.data() + 1, expected.data(), expected.size()) == 0);
    REQUIRE(value.bytes[1 + expected.size()] == 0);
}

void RequireWideString(const GuestLibcxxString& value, std::u16string_view expected) {
    REQUIRE(value.bytes[0] == expected.size() << 1);
    REQUIRE(std::memcmp(value.bytes.data() + 2, expected.data(), expected.size() * 2) == 0);
    REQUIRE(value.bytes[2 + expected.size() * 2] == 0 && value.bytes[3 + expected.size() * 2] == 0);
}

void RequireStaticFacet(const GuestLocale::LibcxxFacet* facet, const char* typeName) {
    REQUIRE(std::strcmp(TypeName(facet), typeName) == 0);
    const auto* type = static_cast<const LibcException::TypeRecord*>(reinterpret_cast<const void* const*>(facet->vtable)[-1]);
    REQUIRE(type->base == &_ZTINSt3__16locale5facetE_nid_postfix);
    REQUIRE(reinterpret_cast<const std::intptr_t*>(facet->vtable)[-2] == 0);
    REQUIRE(facet->sharedOwners == 1);
    RequireInvalid([&] { facet->vtable->deleteObject(const_cast<GuestLocale::LibcxxFacet*>(facet)); });
    REQUIRE(facet->sharedOwners == 1);
}

void CheckClassicNumpunct() {
    const auto* narrow = UseFacet(Classic(), _ZNSt3__18numpunctIcE2idE_nid_postfix);
    RequireStaticFacet(narrow, "NSt3__18numpunctIcEE");
    REQUIRE(Slot<char (APS5_VABI*)(const GuestLocale::LibcxxFacet*)>(narrow, 0x18)(narrow) == '.');
    REQUIRE(Slot<char (APS5_VABI*)(const GuestLocale::LibcxxFacet*)>(narrow, 0x20)(narrow) == ',');
    const GuestLibcxxString grouping = CallString(narrow, 0x28);
    for (unsigned char byte : grouping.bytes) REQUIRE(byte == 0);
    RequireNarrowString(CallString(narrow, 0x30), "true");
    RequireNarrowString(CallString(narrow, 0x38), "false");

    const auto* wide = UseFacet(Classic(), _ZNSt3__18numpunctIwE2idE_nid_postfix);
    RequireStaticFacet(wide, "NSt3__18numpunctIwEE");
    REQUIRE(Slot<char16_t (APS5_VABI*)(const GuestLocale::LibcxxFacet*)>(wide, 0x18)(wide) == u'.');
    REQUIRE(Slot<char16_t (APS5_VABI*)(const GuestLocale::LibcxxFacet*)>(wide, 0x20)(wide) == u',');
    const GuestLibcxxString wideGrouping = CallString(wide, 0x28);
    for (unsigned char byte : wideGrouping.bytes) REQUIRE(byte == 0);
    RequireWideString(CallString(wide, 0x30), u"true");
    RequireWideString(CallString(wide, 0x38), u"false");

    GuestLibcxxLocale copy {};
    _ZNSt3__16localeC1ERKS0__nid_postfix(&copy, &Classic());
    REQUIRE(UseFacet(copy, _ZNSt3__18numpunctIcE2idE_nid_postfix) == narrow);
    Destroy(copy);
    REQUIRE(narrow->sharedOwners == 1 && wide->sharedOwners == 1);
}

using Compare = int (APS5_VABI*)(const GuestLocale::LibcxxFacet*, const char*, const char*, const char*, const char*);
using Transform = void* (APS5_VABI*)(void*, const GuestLocale::LibcxxFacet*, const char*, const char*);
using Hash = std::int64_t (APS5_VABI*)(const GuestLocale::LibcxxFacet*, const char*, const char*);

int CompareText(const GuestLocale::LibcxxFacet* collate, std::string_view left, std::string_view right) {
    return Slot<Compare>(collate, 0x18)(collate, left.data(), left.data() + left.size(), right.data(), right.data() + right.size());
}

std::int64_t HashText(const GuestLocale::LibcxxFacet* collate, std::string_view text) {
    return Slot<Hash>(collate, 0x28)(collate, text.data(), text.data() + text.size());
}

class NoAccessTail {
public:
    NoAccessTail() {
#ifdef _WIN32
        base = static_cast<char*>(VirtualAlloc(nullptr, 0x2000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        REQUIRE(base != nullptr);
        DWORD old = 0;
        REQUIRE(VirtualProtect(base + 0x1000, 0x1000, PAGE_NOACCESS, &old) != 0);
#else
        void* mapped = mmap(nullptr, 0x2000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        REQUIRE(mapped != MAP_FAILED);
        base = static_cast<char*>(mapped);
        REQUIRE(mprotect(base + 0x1000, 0x1000, PROT_NONE) == 0);
#endif
    }
    ~NoAccessTail() {
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, 0x2000);
#endif
    }
    char* Readable(std::size_t size) const { return base + 0x1000 - size; }
    char* Unreadable() const { return base + 0x1000; }

private:
    char* base = nullptr;
};

template<typename TCall>
void RequireFault(TCall call) {
    bool caught = false;
    try { call(); }
    catch (const std::runtime_error& error) { caught = std::string_view(error.what()).find("faults on") != std::string_view::npos; }
    REQUIRE(caught);
}

GuestLibcxxString MakeString(std::string_view text) {
    GuestLibcxxString string {};
    REQUIRE(_ZNSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE6assignEPKcm_nid_postfix(
        &string, text.data(), text.size()) == &string);
    return string;
}

void CheckClassicMessages() {
    using OpenCatalog = std::int64_t (APS5_VABI*)(const GuestLocale::LibcxxFacet*, const void*, const void*);
    using GetMessage = void* (APS5_VABI*)(void*, const GuestLocale::LibcxxFacet*, std::int64_t, int, int, const void*);
    using CloseCatalog = void (APS5_VABI*)(const GuestLocale::LibcxxFacet*, std::int64_t);
    const auto* messages = UseFacet(Classic(), _ZNSt3__18messagesIcE2idE_nid_postfix);
    REQUIRE(std::strcmp(TypeName(messages), "NSt3__18messagesIcEE") == 0);
    const auto* type = static_cast<const LibcException::MultipleTypeRecord<2>*>(
        reinterpret_cast<const void* const*>(messages->vtable)[-1]);
    REQUIRE(type->flags == 0 && type->baseCount == 2);
    REQUIRE(type->bases[0].type == &_ZTINSt3__16locale5facetE_nid_postfix && type->bases[0].offsetFlags == 2);
    REQUIRE(std::strcmp(type->bases[1].type->name, "NSt3__113messages_baseE") == 0 && type->bases[1].offsetFlags == 2);

    GuestLibcxxString name = MakeString("missing");
    REQUIRE(Slot<OpenCatalog>(messages, 0x18)(messages, &name, &Classic()) == -1);
    const long allocations = heapAllocations;
    const std::string_view text("a default message that does not fit in the string object");
    for (const std::size_t size : {std::size_t{0}, std::size_t{5}, std::size_t{22}, text.size()}) {
        GuestLibcxxString fallback = MakeString(text.substr(0, size));
        GuestLibcxxString message {};
        message.bytes.fill(0xa5);
        REQUIRE(Slot<GetMessage>(messages, 0x20)(&message, messages, -1, 0, 200, &fallback) == &message);
        REQUIRE(_ZNKSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE7compareEPKc_nid_postfix(
            &message, std::string(text.substr(0, size)).c_str()) == 0);
        _ZNSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEED2Ev_nid_postfix(&message);
        _ZNSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEED2Ev_nid_postfix(&fallback);
    }
    REQUIRE(heapAllocations == allocations);
    Slot<CloseCatalog>(messages, 0x28)(messages, -1);
    RequireInvalid([&] { messages->vtable->deleteObject(const_cast<GuestLocale::LibcxxFacet*>(messages)); });
}

void CheckClassicCollate() {
    const auto* collate = UseFacet(Classic(), _ZNSt3__17collateIcE2idE_nid_postfix);
    RequireStaticFacet(collate, "NSt3__17collateIcEE");
    REQUIRE(CompareText(collate, "abc", "abc") == 0);
    REQUIRE(CompareText(collate, "abc", "abd") == -1);
    REQUIRE(CompareText(collate, "abd", "abc") == 1);
    REQUIRE(CompareText(collate, "ab", "abc") == -1);
    REQUIRE(CompareText(collate, "abc", "ab") == 1);
    REQUIRE(CompareText(collate, "", "") == 0);
    REQUIRE(CompareText(collate, "\x80", "a") == -1);
    REQUIRE(CompareText(collate, "a", "\xff") == 1);
    REQUIRE(Slot<Compare>(collate, 0x18)(collate, nullptr, nullptr, nullptr, nullptr) == 0);
    const char text[] = "abc";
    RequireInvalid([&] { Slot<Compare>(collate, 0x18)(collate, text + 2, text, text, text + 1); });
    RequireInvalid([&] { Slot<Compare>(collate, 0x18)(collate, text, text + 1, nullptr, text); });

    REQUIRE(HashText(collate, "") == 0);
    REQUIRE(HashText(collate, "a") == 0x61);
    REQUIRE(HashText(collate, "ab") == 0x672);
    REQUIRE(static_cast<unsigned long long>(HashText(collate, "\xff")) == 0x0fffffffffffff0fULL);
    REQUIRE(HashText(collate, "abcdefghijklmnopqrstuvwxyz") == 0x3431f131712ef2aLL);
    REQUIRE(HashText(collate, "\x80\x81zz\xfe\x80\x81zz\xfe\x80\x81zz\xfe\x80\x81zz\xfe") == 0x78e6878ef00771eLL);
    RequireInvalid([&] { Slot<Hash>(collate, 0x28)(collate, text + 1, text); });

    GuestLibcxxString shortResult {};
    shortResult.bytes.fill(0xa5);
    const std::string_view hello = "hello";
    REQUIRE(Slot<Transform>(collate, 0x20)(&shortResult, collate, hello.data(), hello.data() + hello.size()) == &shortResult);
    RequireNarrowString(shortResult, hello);
    REQUIRE(shortResult.bytes[7] == 0xa5);
    const std::string_view full = "0123456789012345678901";
    REQUIRE(Slot<Transform>(collate, 0x20)(&shortResult, collate, full.data(), full.data() + full.size()) == &shortResult);
    RequireNarrowString(shortResult, full);

    const std::string_view longer = "abcdefghijklmnopqrstuvwxyz0123";
    std::array<std::uint64_t, 3> longResult {};
    const long allocationsBefore = heapAllocations;
    REQUIRE(Slot<Transform>(collate, 0x20)(longResult.data(), collate, longer.data(), longer.data() + longer.size()) == longResult.data());
    REQUIRE(longResult[0] == (32 | 1) && longResult[1] == longer.size());
    const auto* data = reinterpret_cast<const char*>(longResult[2]);
    REQUIRE(std::memcmp(data, longer.data(), longer.size()) == 0 && data[longer.size()] == 0);
    REQUIRE(heapAllocations == allocationsBefore + 1);
    _ZdlPv_nid_postfix(reinterpret_cast<void*>(longResult[2]));
    REQUIRE(heapAllocations == allocationsBefore);
    const std::string_view boundary = "01234567890123456789012";
    REQUIRE(Slot<Transform>(collate, 0x20)(longResult.data(), collate, boundary.data(), boundary.data() + boundary.size()) == longResult.data());
    REQUIRE(longResult[0] == (32 | 1) && longResult[1] == boundary.size());
    _ZdlPv_nid_postfix(reinterpret_cast<void*>(longResult[2]));

    NoAccessTail pages;
    char* tail = pages.Readable(4);
    std::memcpy(tail, "abzz", 4);
    const char other[] = "abc";
    REQUIRE(Slot<Compare>(collate, 0x18)(collate, tail, tail + 64, other, other + 3) == 1);
    const char prefix[] = "abzz!";
    RequireFault([&] { Slot<Compare>(collate, 0x18)(collate, tail, tail + 64, prefix, prefix + 5); });
    RequireFault([&] { Slot<Hash>(collate, 0x28)(collate, tail, tail + 5); });
    GuestLibcxxString faulted {};
    faulted.bytes.fill(0xa5);
    RequireFault([&] { Slot<Transform>(collate, 0x20)(&faulted, collate, tail, tail + 5); });
    REQUIRE(faulted.bytes[0] == 10 && std::memcmp(faulted.bytes.data() + 1, "abzz", 4) == 0 && faulted.bytes[5] == 0xa5);
    RequireFault([&] { Slot<Transform>(collate, 0x20)(pages.Unreadable(), collate, other, other + 3); });
    RequireFault([&] { Slot<Transform>(collate, 0x20)(pages.Unreadable(), collate, longer.data(), longer.data() + longer.size()); });
    REQUIRE(heapAllocations == allocationsBefore);
    char* longTail = pages.Readable(24);
    std::memset(longTail, 'x', 24);
    std::array<std::uint64_t, 3> faultedLong {};
    RequireFault([&] { Slot<Transform>(collate, 0x20)(faultedLong.data(), collate, longTail, longTail + 30); });
    REQUIRE(faultedLong[0] == (32 | 1) && faultedLong[1] == 30 && faultedLong[2] != 0);
    REQUIRE(heapAllocations == allocationsBefore);
}

}

int main() {
    RegisterCountingHeap();
    CheckClassic();
    CheckTimePut();
    CheckClassicCtype();
    CheckClassicNumpunct();
    CheckClassicCollate();
    CheckClassicMessages();
    CheckDefaultCopyAssign();
    CheckInstalledFacet();
    CheckStandardSlotReplacement();
    CheckNullFacetShares();
    CheckLargeId();
    CheckAssignReleasesLastOwner();
    CheckInstallFailureReleasesFacet();
    CheckInvalid();
    CheckClassicUtf32Codecvt();
    std::puts("guest libc++ locale tests passed");
    return 0;
}
