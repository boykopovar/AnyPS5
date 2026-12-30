#include "prx/libSceIcu/CanonicalIteratorObject.hpp"
#include "prx/libSceIcu/UnicodeStringObject.hpp"
#include "prx/libSceIcu/ClassIds.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/HashtableObject.hpp"
#include "prx/libSceIcu/include/RttiClassIds.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "unicode/unistr.h"
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif

namespace {

constexpr std::int32_t Success = 0;
constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int32_t BufferOverflow = 15;
constexpr std::int32_t UnsupportedError = 16;

constexpr std::int16_t IsBogus = 1;
constexpr std::int16_t UsingStackBuffer = 2;
constexpr std::int16_t RefCounted = 4;
constexpr int LengthShift = 5;
constexpr std::size_t FlagsOffset = 8;
constexpr std::size_t StackOffset = 10;
constexpr std::size_t LongLengthOffset = 12;
constexpr std::size_t ArrayOffset = 24;

struct alignas(8) GuestCanonicalIteratorStorage {
    unsigned char raw[200]{};
};

struct alignas(8) GuestUnicodeStringStorage {
    unsigned char raw[64]{};
};

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "CanonicalIteratorObject test failed: %s\n", what);
    std::abort();
}

template <typename Exception, typename Function>
void ExpectThrowType(Function function, const char* what) {
    try {
        function();
    } catch (const Exception&) {
        return;
    }
    Expect(false, what);
}

template <typename Function>
Function Exported(const char* name, Function linked) {
#ifdef _WIN32
    (void)linked;
    const auto resolved = reinterpret_cast<Function>(GetProcAddress(GetModuleHandleA("libSceIcu.prx"), name));
    Expect(resolved != nullptr, "resolved libSceIcu export");
    return resolved;
#else
    (void)name;
    return linked;
#endif
}

#define Linked(symbol) Exported(#symbol, &symbol)

template <typename Function>
void ExpectThrow(Function function, const char* what) {
    ExpectThrowType<std::invalid_argument>(function, what);
}

std::u16string DecodeGuestString(const GuestUnicodeStringStorage& storage, bool& isBogus) {
    std::int16_t flags = 0;
    std::memcpy(&flags, storage.raw + FlagsOffset, sizeof(flags));
    isBogus = (flags & IsBogus) != 0;
    if (isBogus) return {};
    std::int32_t length = 0;
    if (flags >= 0) {
        length = flags >> LengthShift;
    } else {
        std::memcpy(&length, storage.raw + LongLengthOffset, sizeof(length));
    }
    if (length == 0) return {};
    if (flags & UsingStackBuffer) {
        std::u16string result(static_cast<std::size_t>(length), u'\0');
        std::memcpy(result.data(), storage.raw + StackOffset, static_cast<std::size_t>(length) * sizeof(char16_t));
        return result;
    }
    const char16_t* array = nullptr;
    std::memcpy(&array, storage.raw + ArrayOffset, sizeof(array));
    Expect(array != nullptr, "heap string has non-null buffer");
    return {array, static_cast<std::size_t>(length)};
}

void DestroyGuestString(GuestUnicodeStringStorage& storage) {
    using Dtor = void (APS5_VABI*)(void*);
    const void* const* vtable = nullptr;
    std::memcpy(&vtable, storage.raw, sizeof(vtable));
    Expect(vtable != nullptr && vtable[0] != nullptr, "guest string has complete destructor slot");
    reinterpret_cast<Dtor>(const_cast<void*>(vtable[0]))(&storage);
}

std::set<std::u16string> CollectHashtableStrings(const UHashtableObject* table) {
    std::set<std::u16string> items;
    std::int32_t pos = -1;
    while (const UHashElement* element = _ZNK6icu_689Hashtable11nextElementERi_nid_postfix(table, &pos)) {
        const auto* val = static_cast<const GuestUnicodeStringStorage*>(element->value.pointer);
        bool bogus = false;
        items.insert(DecodeGuestString(*val, bogus));
        Expect(!bogus, "hashtable value is not bogus");
    }
    return items;
}

std::set<std::u16string> DrainIterator(GuestCanonicalIteratorStorage& iter) {
    std::set<std::u16string> results;
    bool sawBogus = false;
    for (int guard = 0; guard < 128; ++guard) {
        GuestUnicodeStringStorage nextOut{};
        void* sret = _ZN6icu_6817CanonicalIterator4nextEv_nid_postfix(&nextOut, &iter);
        Expect(sret == &nextOut, "next returns sret pointer");
        bool bogus = false;
        const std::u16string value = DecodeGuestString(nextOut, bogus);
        DestroyGuestString(nextOut);
        if (bogus) {
            sawBogus = true;
            break;
        }
        results.insert(value);
    }
    Expect(sawBogus, "CanonicalIterator exhausted within 128 steps");
    return results;
}

std::int32_t RemainingAllocations = -1;

void* APS5_VABI CountingAllocate(const void*, std::size_t bytes) {
    if (RemainingAllocations == 0) return nullptr;
    if (RemainingAllocations > 0) --RemainingAllocations;
    return std::malloc(bytes);
}

void* APS5_VABI CountingReallocate(const void*, void* ptr, std::size_t bytes) {
    return std::realloc(ptr, bytes);
}

void APS5_VABI CountingFree(const void*, void* ptr) {
    std::free(ptr);
}

void* APS5_VABI ErrnoAllocate(const void*, std::size_t bytes) {
    errno = EACCES;
    return std::malloc(bytes);
}

void* APS5_VABI ErrnoReallocate(const void*, void* ptr, std::size_t bytes) {
    errno = EACCES;
    return std::realloc(ptr, bytes);
}

void APS5_VABI ErrnoFree(const void*, void* ptr) {
    errno = EACCES;
    std::free(ptr);
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());

    std::int32_t status = Success;
    const icu::UnicodeString emptySrc;
    GuestCanonicalIteratorStorage iter{};
    _ZN6icu_6817CanonicalIteratorC1ERKNS_13UnicodeStringER10UErrorCode_nid_postfix(&iter, &emptySrc, &status);
    Expect(status == Success, "construct empty CanonicalIterator");
    using VtableDtor = void (APS5_VABI*)(void*);
    using VtableClassId = void* (APS5_VABI*)(const void*);
    const void* const* iterVtable = nullptr;
    std::memcpy(&iterVtable, iter.raw, sizeof(iterVtable));
    Expect(iterVtable != nullptr, "CanonicalIterator vtable populated");
    Expect(reinterpret_cast<VtableClassId>(const_cast<void*>(iterVtable[2]))(&iter) ==
               _ZN6icu_6817CanonicalIterator16getStaticClassIDEv_nid_postfix(),
           "getDynamicClassID via vtable slot 2 matches getStaticClassID");
    Expect(_ZNK6icu_6817CanonicalIterator17getDynamicClassIDEv_nid_postfix(&iter) ==
               _ZN6icu_6817CanonicalIterator16getStaticClassIDEv_nid_postfix(),
           "getDynamicClassID matches getStaticClassID");

    GuestUnicodeStringStorage srcOut{};
    Expect(_ZN6icu_6817CanonicalIterator9getSourceEv_nid_postfix(&srcOut, &iter) == &srcOut, "getSource returns sret pointer");
    bool bogus = false;
    Expect(DecodeGuestString(srcOut, bogus).empty() && !bogus, "empty source decoded");
    DestroyGuestString(srcOut);

    const std::set<std::u16string> emptyResults = DrainIterator(iter);
    Expect(emptyResults == std::set<std::u16string>{u""}, "empty source yields one empty string");

    _ZN6icu_6817CanonicalIterator5resetEv_nid_postfix(&iter);
    Expect(DrainIterator(iter) == std::set<std::u16string>{u""}, "reset replays empty source");

    const icu::UnicodeString canonicalSample(u"\u00C5d\u0307\u0327");
    _ZN6icu_6817CanonicalIterator9setSourceERKNS_13UnicodeStringER10UErrorCode_nid_postfix(&iter, &canonicalSample, &status);
    Expect(status == Success, "setSource succeeds on canonical sample");

    GuestUnicodeStringStorage nfdOut{};
    _ZN6icu_6817CanonicalIterator9getSourceEv_nid_postfix(&nfdOut, &iter);
    Expect(DecodeGuestString(nfdOut, bogus) == u"A\u030Ad\u0327\u0307" && !bogus, "getSource returns NFD form");
    DestroyGuestString(nfdOut);

    const std::set<std::u16string> expected12 = {
        u"A\u030Ad\u0307\u0327", u"A\u030Ad\u0327\u0307", u"A\u030A\u1E0B\u0327", u"A\u030A\u1E11\u0307",
        u"\u00C5d\u0307\u0327", u"\u00C5d\u0327\u0307", u"\u00C5\u1E0B\u0327", u"\u00C5\u1E11\u0307",
        u"\u212Bd\u0307\u0327", u"\u212Bd\u0327\u0307", u"\u212B\u1E0B\u0327", u"\u212B\u1E11\u0307",
    };
    const std::set<std::u16string> firstPass = DrainIterator(iter);
    Expect(firstPass == expected12, "first pass yields all 12 canonical equivalents");
    _ZN6icu_6817CanonicalIterator5resetEv_nid_postfix(&iter);
    Expect(DrainIterator(iter) == expected12, "second pass after reset yields same 12 equivalents");

    std::u16string longAscii(40, u'x');
    longAscii += u"\u00E9";
    const icu::UnicodeString longSource(longAscii.data(), static_cast<std::int32_t>(longAscii.size()));
    _ZN6icu_6817CanonicalIterator9setSourceERKNS_13UnicodeStringER10UErrorCode_nid_postfix(&iter, &longSource, &status);
    Expect(status == Success, "setSource succeeds on long heap UnicodeString");
    GuestUnicodeStringStorage longSrcOut{};
    _ZN6icu_6817CanonicalIterator9getSourceEv_nid_postfix(&longSrcOut, &iter);
    const void* const* strVtable = nullptr;
    std::memcpy(&strVtable, longSrcOut.raw, sizeof(strVtable));
    Expect(strVtable != nullptr, "returned UnicodeString has non-null vtable");
    Expect(strVtable[0] == reinterpret_cast<const void*>(Linked(_ZN6icu_6813UnicodeStringD1Ev_nid_postfix)),
           "vtable[0] is UnicodeString D1");
    Expect(strVtable[1] == reinterpret_cast<const void*>(Linked(_ZN6icu_6813UnicodeStringD0Ev_nid_postfix)),
           "vtable[1] is UnicodeString D0");
    Expect(strVtable[2] == reinterpret_cast<const void*>(Linked(_ZNK6icu_6813UnicodeString17getDynamicClassIDEv_nid_postfix)),
           "vtable[2] is UnicodeString getDynamicClassID");
    Expect(strVtable[3] == reinterpret_cast<const void*>(Linked(_ZNK6icu_6813UnicodeString14extractBetweenEiiRS0__nid_postfix)),
           "vtable[3] is UnicodeString extractBetween");
    Expect(strVtable[4] == reinterpret_cast<const void*>(Linked(_ZN6icu_6813UnicodeString20handleReplaceBetweenEiiRKS0__nid_postfix)),
           "vtable[4] is UnicodeString handleReplaceBetween");
    Expect(strVtable[5] == reinterpret_cast<const void*>(Linked(_ZN6icu_6813UnicodeString4copyEiii_nid_postfix)),
           "vtable[5] is UnicodeString copy");
    Expect(strVtable[6] == reinterpret_cast<const void*>(Linked(_ZNK6icu_6813UnicodeString11hasMetaDataEv_nid_postfix)),
           "vtable[6] is UnicodeString hasMetaData");
    Expect(strVtable[7] == reinterpret_cast<const void*>(Linked(_ZNK6icu_6813UnicodeString5cloneEv_nid_postfix)),
           "vtable[7] is UnicodeString clone");
    Expect(strVtable[8] == reinterpret_cast<const void*>(Linked(_ZNK6icu_6813UnicodeString9getLengthEv_nid_postfix)),
           "vtable[8] is UnicodeString getLength");
    Expect(strVtable[9] == reinterpret_cast<const void*>(Linked(_ZNK6icu_6813UnicodeString9getCharAtEi_nid_postfix)),
           "vtable[9] is UnicodeString getCharAt");
    Expect(strVtable[10] == reinterpret_cast<const void*>(Linked(_ZNK6icu_6813UnicodeString11getChar32AtEi_nid_postfix)),
           "vtable[10] is UnicodeString getChar32At");
    std::int16_t longFlags = 0;
    std::memcpy(&longFlags, longSrcOut.raw + FlagsOffset, sizeof(longFlags));
    Expect((longFlags & RefCounted) != 0, "long source string uses RefCounted buffer");
    Expect(DecodeGuestString(longSrcOut, bogus) == std::u16string(40, u'x') + u"e\u0301", "long NFD source preserved");
    _ZN6icu_6813UnicodeStringD1Ev_nid_postfix(&longSrcOut);
    std::memcpy(&longFlags, longSrcOut.raw + FlagsOffset, sizeof(longFlags));
    Expect(longFlags == UsingStackBuffer, "D1 resets long string to empty stack buffer");

    GuestUnicodeStringStorage longNextD2{};
    _ZN6icu_6817CanonicalIterator4nextEv_nid_postfix(&longNextD2, &iter);
    std::memcpy(&longFlags, longNextD2.raw + FlagsOffset, sizeof(longFlags));
    Expect((longFlags & RefCounted) != 0, "long next() string uses RefCounted buffer");
    Expect(DecodeGuestString(longNextD2, bogus).size() > 27, "long next() result exceeds 27 units");
    _ZN6icu_6813UnicodeStringD2Ev_nid_postfix(&longNextD2);

    auto* heapLongNext = static_cast<GuestUnicodeStringStorage*>(uprv_malloc_nid_postfix(sizeof(GuestUnicodeStringStorage)));
    Expect(heapLongNext != nullptr, "heap allocate long next() UnicodeString");
    _ZN6icu_6817CanonicalIterator4nextEv_nid_postfix(heapLongNext, &iter);
    Expect(DecodeGuestString(*heapLongNext, bogus).size() > 27, "heap next() result exceeds 27 units");
    const void* const* heapStrVtable = nullptr;
    std::memcpy(&heapStrVtable, heapLongNext->raw, sizeof(heapStrVtable));
    reinterpret_cast<VtableDtor>(const_cast<void*>(heapStrVtable[1]))(heapLongNext);

    _ZN6icu_6813UnicodeStringD2Ev_nid_postfix(nullptr);
    _ZN6icu_6813UnicodeStringD1Ev_nid_postfix(nullptr);
    _ZN6icu_6813UnicodeStringD0Ev_nid_postfix(nullptr);

    _ZN6icu_6817CanonicalIterator5resetEv_nid_postfix(&iter);
    const std::set<std::u16string> longResults = DrainIterator(iter);
    Expect(longResults == std::set<std::u16string>{
               std::u16string(40, u'x') + u"\u00E9",
               std::u16string(40, u'x') + u"e\u0301",
               std::u16string(40, u'x') + u"e\u0341",
           },
           "long string iterator yields all 3 canonical equivalents");

    const icu::UnicodeString musicNote(u"\U0001D15E");
    _ZN6icu_6817CanonicalIterator9setSourceERKNS_13UnicodeStringER10UErrorCode_nid_postfix(&iter, &musicNote, &status);
    Expect(status == Success, "setSource succeeds on supplementary note");
    const std::set<std::u16string> musicResults = DrainIterator(iter);
    Expect(musicResults == std::set<std::u16string>{u"\U0001D15E", u"\U0001D157\U0001D165"},
           "supplementary canonical decomposition and composition match");

    _ZN6icu_6817CanonicalIterator11cleanPiecesEv_nid_postfix(&iter);
    reinterpret_cast<VtableDtor>(const_cast<void*>(iterVtable[0]))(&iter);

    UHashtableObject permTable{};
    _ZN6icu_689HashtableC1ER10UErrorCode_nid_postfix(&permTable, &status);
    Expect(status == Success, "Hashtable constructed");
    _ZN6icu_689Hashtable15setValueDeleterEPFvPvE_nid_postfix(&permTable, &uprv_deleteUObject_nid_postfix);

    icu::UnicodeString zeroOnly(u"ab");
    _ZN6icu_6817CanonicalIterator7permuteERNS_13UnicodeStringEaPNS_9HashtableER10UErrorCode_nid_postfix(&zeroOnly, 1, &permTable, &status);
    Expect(status == Success && CollectHashtableStrings(&permTable) == std::set<std::u16string>{u"ab"},
           "skipZeros=1 yields 1 permutation for ccc=0 input");

    _ZN6icu_689Hashtable9removeAllEv_nid_postfix(&permTable);
    icu::UnicodeString permInput(u"ab\u0301");
    _ZN6icu_6817CanonicalIterator7permuteERNS_13UnicodeStringEaPNS_9HashtableER10UErrorCode_nid_postfix(&permInput, 1, &permTable, &status);
    Expect(status == Success &&
               CollectHashtableStrings(&permTable) == std::set<std::u16string>{u"ab\u0301", u"a\u0301b", u"\u0301ab"},
           "skipZeros=1 skips ccc=0 internal splits");
    Expect(permInput == icu::UnicodeString(u"ab\u0301"), "permute preserves caller input");

    _ZN6icu_689Hashtable9removeAllEv_nid_postfix(&permTable);
    _ZN6icu_6817CanonicalIterator7permuteERNS_13UnicodeStringEaPNS_9HashtableER10UErrorCode_nid_postfix(&permInput, 0, &permTable, &status);
    Expect(status == Success && _ZNK6icu_689Hashtable5countEv_nid_postfix(&permTable) == 6, "skipZeros=0 generates all 6 permutations");

    icu::UnicodeString tooDeep(u"abcdefghijk");
    _ZN6icu_6817CanonicalIterator7permuteERNS_13UnicodeStringEaPNS_9HashtableER10UErrorCode_nid_postfix(&tooDeep, 0, &permTable, &status);
    Expect(status == UnsupportedError, "permute stops with U_UNSUPPORTED_ERROR past depth limit");
    status = Success;
    _ZN6icu_689Hashtable9removeAllEv_nid_postfix(&permTable);

    auto* heapIter = static_cast<GuestCanonicalIteratorStorage*>(uprv_malloc_nid_postfix(sizeof(GuestCanonicalIteratorStorage)));
    Expect(heapIter != nullptr, "heap allocate CanonicalIterator");
    const icu::UnicodeString c2Src(u"\u00E9");
    _ZN6icu_6817CanonicalIteratorC2ERKNS_13UnicodeStringER10UErrorCode_nid_postfix(heapIter, &c2Src, &status);
    Expect(status == Success, "C2 constructor succeeds");

    const char16_t* eqSeg = u"e\u0301";
    Expect(_ZN6icu_6817CanonicalIterator15getEquivalents2EPNS_9HashtableEPKDsiR10UErrorCode_nid_postfix(
               heapIter, &permTable, eqSeg, 2, &status) == &permTable,
           "getEquivalents2 returns fillinResult");
    Expect(status == Success && CollectHashtableStrings(&permTable) == std::set<std::u16string>{u"e\u0301", u"e\u0341", u"\u00E9"},
           "getEquivalents2 collects decomposed, tone-mark, and composed strings");

    _ZN6icu_689Hashtable9removeAllEv_nid_postfix(&permTable);
    Expect(_ZN6icu_6817CanonicalIterator7extractEPNS_9HashtableEiPKDsiiR10UErrorCode_nid_postfix(
               heapIter, &permTable, U'\u00E9', eqSeg, 2, 0, &status) == &permTable,
           "extract returns fillinResult on matching composition");
    Expect(status == Success && CollectHashtableStrings(&permTable) == std::set<std::u16string>{u""}, "extract yields empty remainder");

    _ZN6icu_689Hashtable9removeAllEv_nid_postfix(&permTable);
    Expect(_ZN6icu_6817CanonicalIterator7extractEPNS_9HashtableEiPKDsiiR10UErrorCode_nid_postfix(
               heapIter, &permTable, U'z', eqSeg, 2, 0, &status) == nullptr &&
               status == Success,
           "extract returns nullptr when character does not decompose into segment");

    std::int32_t eqLen = -1;
    const icu::UnicodeString segObj(u"e\u0301");
    auto* eqArr = static_cast<GuestUnicodeStringStorage*>(
        _ZN6icu_6817CanonicalIterator14getEquivalentsERKNS_13UnicodeStringERiR10UErrorCode_nid_postfix(
            heapIter, &segObj, &eqLen, &status));
    Expect(status == Success && eqArr != nullptr && eqLen == 3, "getEquivalents returns 3 entries");
    std::set<std::u16string> directEqs;
    for (std::int32_t i = 0; i < eqLen; ++i) {
        directEqs.insert(DecodeGuestString(eqArr[i], bogus));
        DestroyGuestString(eqArr[i]);
    }
    uprv_free_nid_postfix(eqArr);
    Expect(directEqs == std::set<std::u16string>{u"e\u0301", u"e\u0341", u"\u00E9"}, "getEquivalents elements match");

    const std::u16string seg260Str(260, u'\u0301');
    const icu::UnicodeString nonCombining260(seg260Str.data(), 260);
    Expect(_ZN6icu_6817CanonicalIterator14getEquivalentsERKNS_13UnicodeStringERiR10UErrorCode_nid_postfix(
               heapIter, &nonCombining260, &eqLen, &status) == nullptr &&
               status == BufferOverflow,
           "getEquivalents rejects segments over 256 units");
    status = Success;

    std::int32_t failStatus = IllegalArgument;
    _ZN6icu_6817CanonicalIterator9setSourceERKNS_13UnicodeStringER10UErrorCode_nid_postfix(heapIter, &emptySrc, &failStatus);
    Expect(failStatus == IllegalArgument, "setSource leaves pre-existing error unchanged");
    Expect(_ZN6icu_6817CanonicalIterator15getEquivalents2EPNS_9HashtableEPKDsiR10UErrorCode_nid_postfix(
               heapIter, nullptr, nullptr, 0, &failStatus) == nullptr &&
               failStatus == IllegalArgument,
           "getEquivalents2 skips work when status already failed");

    _ZN6icu_6817CanonicalIteratorD0Ev_nid_postfix(heapIter);
    _ZN6icu_689HashtableD1Ev_nid_postfix(&permTable);

    std::int32_t oomStatus = Success;
    u_setMemoryFunctions_nid_postfix(nullptr, CountingAllocate, CountingReallocate, CountingFree, &oomStatus);
    Expect(oomStatus == Success, "install counting allocator");
    RemainingAllocations = 0;
    GuestCanonicalIteratorStorage oomIter{};
    _ZN6icu_6817CanonicalIteratorC1ERKNS_13UnicodeStringER10UErrorCode_nid_postfix(&oomIter, &emptySrc, &oomStatus);
    Expect(oomStatus == MemoryAllocationError, "C1 reports U_MEMORY_ALLOCATION_ERROR on OOM");
    _ZN6icu_6817CanonicalIteratorD2Ev_nid_postfix(&oomIter);
    for (std::int32_t limit = 0; limit <= 3; ++limit) {
        std::int32_t partialStatus = Success;
        RemainingAllocations = limit;
        _ZN6icu_6817CanonicalIteratorC1ERKNS_13UnicodeStringER10UErrorCode_nid_postfix(&oomIter, &canonicalSample, &partialStatus);
        Expect(partialStatus == MemoryAllocationError, "partial allocation during C1 reports OOM without leaking");
        _ZN6icu_6817CanonicalIteratorD2Ev_nid_postfix(&oomIter);
    }
    RemainingAllocations = -1;
    u_cleanup_nid_postfix();

    ExpectThrow([&] { _ZNK6icu_6817CanonicalIterator17getDynamicClassIDEv_nid_postfix(nullptr); }, "null getDynamicClassID");
    errno = ERANGE;
    GuestCanonicalIteratorStorage errnoIter{};
    _ZN6icu_6817CanonicalIteratorC1ERKNS_13UnicodeStringER10UErrorCode_nid_postfix(&errnoIter, &c2Src, &status);
    GuestUnicodeStringStorage errnoOut{};
    _ZN6icu_6817CanonicalIterator9getSourceEv_nid_postfix(&errnoOut, &errnoIter);
    DestroyGuestString(errnoOut);
    Expect(errno == ERANGE, "errno preserved on normal CanonicalIterator calls");
    _ZN6icu_6817CanonicalIteratorD1Ev_nid_postfix(&errnoIter);
    ExpectThrow([&] { _ZNK6icu_6817CanonicalIterator17getDynamicClassIDEv_nid_postfix(nullptr); }, "null getDynamicClassID");
    Expect(errno == ERANGE, "errno preserved on invalid pointer check");
    ExpectThrow([&] { _ZN6icu_6817CanonicalIteratorC1ERKNS_13UnicodeStringER10UErrorCode_nid_postfix(nullptr, &emptySrc, &status); },
                "null self in C1");
    GuestCanonicalIteratorStorage liveIter{};
    _ZN6icu_6817CanonicalIteratorC1ERKNS_13UnicodeStringER10UErrorCode_nid_postfix(&liveIter, &emptySrc, &status);
    Expect(status == Success, "construct liveIter for validation tests");
    ExpectThrow([&] { _ZN6icu_6817CanonicalIteratorC1ERKNS_13UnicodeStringER10UErrorCode_nid_postfix(&liveIter, &emptySrc, nullptr); },
                "null status in C1");
    ExpectThrow([&] { _ZN6icu_6817CanonicalIterator9getSourceEv_nid_postfix(nullptr, &liveIter); }, "null output in getSource");
    ExpectThrow([&] { _ZN6icu_6817CanonicalIterator4nextEv_nid_postfix(nullptr, &liveIter); }, "null output in next");
    ExpectThrow([&] { _ZN6icu_6817CanonicalIterator5resetEv_nid_postfix(nullptr); }, "null self in reset");
    ExpectThrow([&] { _ZN6icu_6817CanonicalIterator11cleanPiecesEv_nid_postfix(nullptr); }, "null self in cleanPieces");
    ExpectThrow([&] {
        _ZN6icu_6817CanonicalIterator14getEquivalentsERKNS_13UnicodeStringERiR10UErrorCode_nid_postfix(
            &liveIter, &emptySrc, nullptr, &status);
    }, "null resultLength in getEquivalents");
    ExpectThrow([&] {
        _ZN6icu_6817CanonicalIterator15getEquivalents2EPNS_9HashtableEPKDsiR10UErrorCode_nid_postfix(
            &liveIter, nullptr, eqSeg, 2, &status);
    }, "null fillinResult in getEquivalents2 when status is Success");

    std::int32_t badCurrentLength = 0;
    std::int32_t savedCurrentLength = 0;
    std::memcpy(&savedCurrentLength, liveIter.raw + 112, sizeof(savedCurrentLength));
    std::memcpy(liveIter.raw + 112, &badCurrentLength, sizeof(badCurrentLength));
    GuestUnicodeStringStorage corruptedNextOut{};
    ExpectThrow([&] { _ZN6icu_6817CanonicalIterator4nextEv_nid_postfix(&corruptedNextOut, &liveIter); },
                "next rejects unequal pieces_length and current_length");
    std::memcpy(liveIter.raw + 112, &savedCurrentLength, sizeof(savedCurrentLength));
    _ZN6icu_6817CanonicalIteratorD1Ev_nid_postfix(&liveIter);

    std::u16string deepAcutePairs;
    for (int pair = 0; pair < 20; ++pair) deepAcutePairs += u"a\u0301";
    UHashtableObject budgetTable{};
    _ZN6icu_689HashtableC1ER10UErrorCode_nid_postfix(&budgetTable, &status);
    Expect(status == Success, "budget Hashtable constructed");
    _ZN6icu_689Hashtable15setValueDeleterEPFvPvE_nid_postfix(&budgetTable, &uprv_deleteUObject_nid_postfix);
    GuestCanonicalIteratorStorage budgetIter{};
    _ZN6icu_6817CanonicalIteratorC1ERKNS_13UnicodeStringER10UErrorCode_nid_postfix(&budgetIter, &emptySrc, &status);
    Expect(status == Success, "budget CanonicalIterator constructed");
    Expect(_ZN6icu_6817CanonicalIterator15getEquivalents2EPNS_9HashtableEPKDsiR10UErrorCode_nid_postfix(
               &budgetIter, &budgetTable, deepAcutePairs.data(), static_cast<std::int32_t>(deepAcutePairs.size()), &status) == nullptr &&
               status == UnsupportedError,
           "getEquivalents2 stops deep recursive expansions with U_UNSUPPORTED_ERROR");
    status = Success;
    _ZN6icu_689Hashtable9removeAllEv_nid_postfix(&budgetTable);
    std::u16string longAcuteRun = u"a" + std::u16string(20000, u'\u0301');
    Expect(_ZN6icu_6817CanonicalIterator15getEquivalents2EPNS_9HashtableEPKDsiR10UErrorCode_nid_postfix(
               &budgetIter, &budgetTable, longAcuteRun.data(), static_cast<std::int32_t>(longAcuteRun.size()), &status) == nullptr &&
               status == UnsupportedError,
           "getEquivalents2 bounds long combining-acute run with U_UNSUPPORTED_ERROR");
    status = Success;
    _ZN6icu_689Hashtable9removeAllEv_nid_postfix(&budgetTable);
    Expect(_ZN6icu_6817CanonicalIterator7extractEPNS_9HashtableEiPKDsiiR10UErrorCode_nid_postfix(
               &budgetIter, &budgetTable, U'\u00E1', deepAcutePairs.data(),
               static_cast<std::int32_t>(deepAcutePairs.size()), 0, &status) == nullptr &&
               status == UnsupportedError,
           "extract stops deep recursive expansions with U_UNSUPPORTED_ERROR");
    status = Success;
    _ZN6icu_689Hashtable9removeAllEv_nid_postfix(&budgetTable);

    const char16_t* seed6[] = {u"abcdef", u"ghijkl", u"mnopqr", u"stuvwx", u"012345"};
    for (const char16_t* s : seed6) {
        icu::UnicodeString seedStr(s);
        _ZN6icu_6817CanonicalIterator7permuteERNS_13UnicodeStringEaPNS_9HashtableER10UErrorCode_nid_postfix(
            &seedStr, 0, &budgetTable, &status);
        Expect(status == Success, "seed 6-char permutations into Hashtable");
    }
    const char16_t* seed5[] = {u"6789A", u"BCDEF", u"GHIJK", u"LMNOP"};
    for (const char16_t* s : seed5) {
        icu::UnicodeString seedStr(s);
        _ZN6icu_6817CanonicalIterator7permuteERNS_13UnicodeStringEaPNS_9HashtableER10UErrorCode_nid_postfix(
            &seedStr, 0, &budgetTable, &status);
        Expect(status == Success, "seed 5-char permutations into Hashtable");
    }
    for (char16_t ch = u'!'; ch <= u'/'; ++ch) {
        icu::UnicodeString single(ch);
        _ZN6icu_6817CanonicalIterator7permuteERNS_13UnicodeStringEaPNS_9HashtableER10UErrorCode_nid_postfix(
            &single, 0, &budgetTable, &status);
        Expect(status == Success, "seed single char into Hashtable");
    }
    Expect(_ZNK6icu_689Hashtable5countEv_nid_postfix(&budgetTable) == 4095, "limit Hashtable seeded with 4095 entries");
    Expect(_ZN6icu_6817CanonicalIterator15getEquivalents2EPNS_9HashtableEPKDsiR10UErrorCode_nid_postfix(
               &budgetIter, &budgetTable, eqSeg, 2, &status) == nullptr &&
               status == UnsupportedError &&
               _ZNK6icu_689Hashtable5countEv_nid_postfix(&budgetTable) == 4095,
           "getEquivalents2 rejects new keys that would push Hashtable over 4096");
    status = Success;
    const icu::UnicodeString rm1(u"!");
    const icu::UnicodeString rm2(u"\"");
    _ZN6icu_689Hashtable6removeERKNS_13UnicodeStringE_nid_postfix(&budgetTable, &rm1);
    _ZN6icu_689Hashtable6removeERKNS_13UnicodeStringE_nid_postfix(&budgetTable, &rm2);
    Expect(_ZNK6icu_689Hashtable5countEv_nid_postfix(&budgetTable) == 4093, "removed two entries from Hashtable");
    Expect(_ZN6icu_6817CanonicalIterator15getEquivalents2EPNS_9HashtableEPKDsiR10UErrorCode_nid_postfix(
               &budgetIter, &budgetTable, eqSeg, 2, &status) == &budgetTable &&
               status == Success &&
               _ZNK6icu_689Hashtable5countEv_nid_postfix(&budgetTable) == 4096,
           "getEquivalents2 succeeds at exact 4096 combined count");
    Expect(_ZN6icu_6817CanonicalIterator15getEquivalents2EPNS_9HashtableEPKDsiR10UErrorCode_nid_postfix(
               &budgetIter, &budgetTable, eqSeg, 2, &status) == &budgetTable &&
               status == Success &&
               _ZNK6icu_689Hashtable5countEv_nid_postfix(&budgetTable) == 4096,
           "getEquivalents2 allows replacing existing keys at 4096 count");
    const char16_t* newSeg = u"a\u0301";
    Expect(_ZN6icu_6817CanonicalIterator15getEquivalents2EPNS_9HashtableEPKDsiR10UErrorCode_nid_postfix(
               &budgetIter, &budgetTable, newSeg, 2, &status) == nullptr &&
               status == UnsupportedError &&
               _ZNK6icu_689Hashtable5countEv_nid_postfix(&budgetTable) == 4096,
           "getEquivalents2 rejects new keys past 4096 while allowing existing replacements");
    status = Success;
    _ZN6icu_6817CanonicalIteratorD1Ev_nid_postfix(&budgetIter);
    _ZN6icu_689HashtableD1Ev_nid_postfix(&budgetTable);

    GuestCanonicalIteratorStorage nextOomIter{};
    _ZN6icu_6817CanonicalIteratorC1ERKNS_13UnicodeStringER10UErrorCode_nid_postfix(&nextOomIter, &longSource, &status);
    Expect(status == Success, "construct longSource CanonicalIterator for next() OOM test");
    u_setMemoryFunctions_nid_postfix(nullptr, CountingAllocate, CountingReallocate, CountingFree, &status);
    Expect(status == Success, "install allocator for next() OOM test");
    RemainingAllocations = 0;
    GuestUnicodeStringStorage nextOomOut{};
    ExpectThrowType<std::runtime_error>([&] {
        _ZN6icu_6817CanonicalIterator4nextEv_nid_postfix(&nextOomOut, &nextOomIter);
    }, "next() throws runtime_error on OOM without advancing cursor");
    RemainingAllocations = -1;
    u_cleanup_nid_postfix();
    Expect(DrainIterator(nextOomIter) == std::set<std::u16string>{
               std::u16string(40, u'x') + u"\u00E9",
               std::u16string(40, u'x') + u"e\u0301",
               std::u16string(40, u'x') + u"e\u0341",
           },
           "next() retry after OOM yields all 3 equivalents without skipping");
    _ZN6icu_6817CanonicalIteratorD1Ev_nid_postfix(&nextOomIter);

    u_setMemoryFunctions_nid_postfix(nullptr, ErrnoAllocate, ErrnoReallocate, ErrnoFree, &status);
    Expect(status == Success, "install errno-modifying allocator");
    errno = EDOM;
    GuestCanonicalIteratorStorage errnoEmptyIter{};
    _ZN6icu_6817CanonicalIteratorC1ERKNS_13UnicodeStringER10UErrorCode_nid_postfix(&errnoEmptyIter, &emptySrc, &status);
    Expect(status == Success && errno == EDOM, "C1 on empty source preserves errno when allocator sets errno");
    _ZN6icu_6817CanonicalIteratorD1Ev_nid_postfix(&errnoEmptyIter);
    Expect(errno == EDOM, "D1 preserves errno when allocator sets errno");
    u_cleanup_nid_postfix();

    std::puts("canonical iterator object tests passed");
    return 0;
}
