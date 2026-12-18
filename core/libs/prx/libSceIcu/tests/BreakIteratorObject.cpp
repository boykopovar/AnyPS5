#include "prx/libSceIcu/BreakIteratorObject.hpp"
#include "prx/libSceIcu/ClassIds.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/include/LegacyExports.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr std::int32_t Success = 0;
constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t InvalidFormat = 3;
constexpr std::int32_t BufferOverflow = 15;
constexpr std::int32_t SafeCloneAllocated = -126;
constexpr std::int32_t MalformedRuleTag = 0x1020d;
constexpr std::int32_t Done = -1;
constexpr std::size_t BaseSize = 328;
constexpr std::size_t ObjectSize = 648;
constexpr std::size_t ActualLocale = 8;
constexpr std::size_t ValidLocale = 165;
constexpr std::size_t LocaleCapacity = 157;
constexpr std::size_t ParseErrorSize = 72;
constexpr std::size_t HeaderSize = 80;
constexpr std::size_t ForwardLengthField = 20;
constexpr std::size_t ReverseLengthField = 28;
constexpr std::size_t TrieField = 32;

using Slot = const void*;

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "BreakIterator object test failed: %s\n", what);
    std::abort();
}

void ExpectInt(std::int64_t actual, std::int64_t expected, const char* what) {
    if (actual == expected) return;
    std::fprintf(stderr, "BreakIterator object test failed: %s returned %lld, expected %lld\n", what, static_cast<long long>(actual),
                 static_cast<long long>(expected));
    std::abort();
}

template <typename TCall>
std::string Failure(TCall call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return error.what();
    }
    return {};
}

template <typename TCall>
bool Faults(TCall call) {
    return Failure(call).find("faults on") != std::string::npos;
}

template <typename TCall>
bool Missing(TCall call) {
    return Failure(call).find("not implemented") != std::string::npos;
}

int liveAllocations = 0;
bool failAllocations = false;

void* APS5_VABI HostAllocate(const void*, std::size_t size) {
    if (failAllocations) return nullptr;
    ++liveAllocations;
    return std::malloc(size);
}

void* APS5_VABI HostReallocate(const void*, void* memory, std::size_t size) {
    return std::realloc(memory, size);
}

void APS5_VABI HostRelease(const void*, void* memory) {
    if (memory) --liveAllocations;
    std::free(memory);
}

struct alignas(8) Memory {
    unsigned char bytes[ObjectSize + 16];

    Memory() {
        std::memset(bytes, 0xa5, sizeof(bytes));
    }

    void* get() {
        return bytes;
    }

    bool CanaryIntact() const {
        for (std::size_t i = ObjectSize; i < sizeof(bytes); ++i)
            if (bytes[i] != 0xa5) return false;
        return true;
    }
};

struct alignas(8) StringMemory {
    unsigned char bytes[64]{};
    std::u16string heap;

    explicit StringMemory(const std::u16string& text) {
        const auto length = static_cast<std::int32_t>(text.size());
        if (length <= 27) {
            const auto flags = static_cast<std::int16_t>((length << 5) | 2);
            std::memcpy(bytes + 8, &flags, sizeof(flags));
            std::memcpy(bytes + 10, text.data(), text.size() * sizeof(char16_t));
            return;
        }
        heap = text;
        const auto flags = static_cast<std::int16_t>(0xffe0 | 8);
        const char16_t* array = heap.data();
        std::memcpy(bytes + 8, &flags, sizeof(flags));
        std::memcpy(bytes + 12, &length, sizeof(length));
        std::memcpy(bytes + 16, &length, sizeof(length));
        std::memcpy(bytes + 24, &array, sizeof(array));
    }

    const void* get() const {
        return bytes;
    }
};

struct alignas(8) LocaleMemory {
    unsigned char bytes[224]{};
    std::string name;

    explicit LocaleMemory(std::string id) : name(std::move(id)) {
        const char* fullName = name.c_str();
        std::memcpy(bytes + 40, &fullName, sizeof(fullName));
    }

    const void* get() const {
        return bytes;
    }
};

template <typename TFunction>
TFunction SlotAt(const void* object, std::size_t index) {
    const Slot* table = nullptr;
    std::memcpy(&table, object, sizeof(table));
    return reinterpret_cast<TFunction>(const_cast<void*>(table[index]));
}

using Destroy = void (APS5_VABI*)(void*);
using Equals = std::int8_t (APS5_VABI*)(const void*, const void*);
using Clone = void* (APS5_VABI*)(const void*);
using ClassId = const void* (APS5_VABI*)(const void*);
using SetText = void (APS5_VABI*)(void*, const void*);
using Move = std::int32_t (APS5_VABI*)(void*);
using Current = std::int32_t (APS5_VABI*)(const void*);
using MoveTo = std::int32_t (APS5_VABI*)(void*, std::int32_t);
using Boundary = std::int8_t (APS5_VABI*)(void*, std::int32_t);
using Status = std::int32_t (APS5_VABI*)(const void*);
using StatusVec = std::int32_t (APS5_VABI*)(void*, std::int32_t*, std::int32_t, std::int32_t*);
using BufferClone = void* (APS5_VABI*)(void*, void*, std::int32_t*, std::int32_t*);
using Hash = std::int32_t (APS5_VABI*)(const void*);
using Binary = const std::uint8_t* (APS5_VABI*)(void*, std::uint32_t*);

void Build(void* object, const std::u16string& rules, std::int32_t& error, unsigned char* parseError) {
    const StringMemory source(rules);
    _ZN6icu_6822RuleBasedBreakIteratorC1ERKNS_13UnicodeStringER11UParseErrorR10UErrorCode_nid_postfix(object, source.get(), parseError,
                                                                                                    &error);
}

void Text(void* object, const StringMemory& text) {
    SlotAt<SetText>(object, 7)(object, text.get());
}

std::int32_t Field(const unsigned char* bytes, std::size_t offset) {
    std::int32_t value = 0;
    std::memcpy(&value, bytes + offset, sizeof(value));
    return value;
}

const std::u16string WordRules = u"$Letter = [a-z];\n$Digit = [0-9];\n$Letter+ {200};\n[abc]+ {300};\n$Digit+ {100};\n";

void Iteration() {
    Memory memory;
    void* object = memory.get();
    std::int32_t error = Success;
    unsigned char parseError[ParseErrorSize];
    std::memset(parseError, 0x5a, sizeof(parseError));
    Build(object, WordRules, error, parseError);
    ExpectInt(error, Success, "rules constructor status");
    for (std::size_t i = 0; i < sizeof(parseError); ++i)
        if (parseError[i] != 0) Expect(false, "the rules constructor clears the parse error");
    Expect(memory.CanaryIntact(), "the constructor stays inside the 68.2 object size");
    for (std::size_t i = ActualLocale; i < ValidLocale + LocaleCapacity; ++i)
        if (memory.bytes[i] != 0) Expect(false, "a rules iterator has empty locale names");

    const StringMemory text(u"abc 123 de");
    Text(object, text);
    ExpectInt(SlotAt<Current>(object, 14)(object), 0, "setText leaves the iterator at the start");
    ExpectInt(SlotAt<Move>(object, 10)(object), 0, "first");
    const std::int32_t forward[] = {3, 4, 7, 8, 10, Done};
    const std::int32_t statuses[] = {300, 0, 100, 0, 200};
    for (std::size_t i = 0; i < std::size(forward); ++i) {
        ExpectInt(SlotAt<Move>(object, 13)(object), forward[i], "next");
        if (forward[i] != Done) ExpectInt(SlotAt<Status>(object, 19)(object), statuses[i], "getRuleStatus");
    }
    ExpectInt(SlotAt<Move>(object, 11)(object), 10, "last");
    const std::int32_t backward[] = {8, 7, 4, 3, 0, Done};
    for (const std::int32_t expected : backward) ExpectInt(SlotAt<Move>(object, 12)(object), expected, "previous");
    ExpectInt(SlotAt<MoveTo>(object, 15)(object, 5), 7, "following");
    ExpectInt(SlotAt<MoveTo>(object, 15)(object, -3), 0, "following before the text");
    ExpectInt(SlotAt<MoveTo>(object, 15)(object, 10), Done, "following the end");
    ExpectInt(SlotAt<MoveTo>(object, 16)(object, 5), 4, "preceding");
    ExpectInt(SlotAt<MoveTo>(object, 16)(object, 0), Done, "preceding the start");
    ExpectInt(SlotAt<MoveTo>(object, 16)(object, 11), 10, "preceding past the end");
    ExpectInt(SlotAt<Boundary>(object, 17)(object, 4), 1, "isBoundary on a boundary");
    ExpectInt(SlotAt<Boundary>(object, 17)(object, 5), 0, "isBoundary inside a word");
    ExpectInt(SlotAt<Current>(object, 14)(object), 7, "isBoundary moves to the following boundary");
    ExpectInt(SlotAt<Boundary>(object, 17)(object, -1), 0, "isBoundary before the text");
    ExpectInt(SlotAt<Current>(object, 14)(object), 0, "isBoundary before the text moves to the start");
    ExpectInt(SlotAt<MoveTo>(object, 18)(object, 2), 4, "next(2)");
    ExpectInt(SlotAt<MoveTo>(object, 18)(object, -1), 3, "next(-1)");
    ExpectInt(SlotAt<MoveTo>(object, 18)(object, 0), 3, "next(0)");

    std::int32_t values[4] = {-7, -7, -7, -7};
    error = Success;
    ExpectInt(SlotAt<StatusVec>(object, 20)(object, values, 4, &error), 2, "getRuleStatusVec count");
    ExpectInt(error, Success, "getRuleStatusVec status");
    ExpectInt(values[0], 200, "first rule status");
    ExpectInt(values[1], 300, "second rule status");
    ExpectInt(values[2], -7, "getRuleStatusVec writes only the values");
    values[0] = -7;
    values[1] = -7;
    ExpectInt(SlotAt<StatusVec>(object, 20)(object, values, 1, &error), 2, "getRuleStatusVec with a small buffer");
    ExpectInt(error, BufferOverflow, "getRuleStatusVec overflow");
    ExpectInt(values[0], 200, "getRuleStatusVec fills what fits");
    ExpectInt(values[1], -7, "getRuleStatusVec stops at the capacity");
    ExpectInt(SlotAt<StatusVec>(object, 20)(object, values, 4, &error), 0, "getRuleStatusVec with a failed status");
    error = Success;
    ExpectInt(SlotAt<StatusVec>(object, 20)(object, nullptr, -1, &error), 2, "getRuleStatusVec with a negative capacity");
    ExpectInt(error, BufferOverflow, "getRuleStatusVec negative capacity status");

    const StringMemory pair(u"a\U0001F600b");
    Text(object, pair);
    ExpectInt(SlotAt<MoveTo>(object, 15)(object, 2), 3, "following from a trail surrogate");
    ExpectInt(SlotAt<MoveTo>(object, 16)(object, 2), 0, "preceding from a trail surrogate");
    ExpectInt(SlotAt<Boundary>(object, 17)(object, 2), 0, "isBoundary on a trail surrogate");

    const StringMemory empty(u"");
    Text(object, empty);
    ExpectInt(SlotAt<Move>(object, 11)(object), 0, "last of an empty text");
    ExpectInt(SlotAt<Move>(object, 13)(object), Done, "next of an empty text");

    Expect(SlotAt<ClassId>(object, 2)(object) == _ZN6icu_6822RuleBasedBreakIterator16getStaticClassIDEv_nid_postfix(),
           "getDynamicClassID");
    SlotAt<Destroy>(object, 0)(object);
    Expect(Faults([object] { _ZN6icu_6822RuleBasedBreakIterator5firstEv_nid_postfix(object); }), "a destroyed iterator is rejected");
}

void Copies() {
    Memory first;
    Memory second;
    void* object = first.get();
    void* copy = second.get();
    std::int32_t error = Success;
    unsigned char parseError[ParseErrorSize]{};
    Build(object, WordRules, error, parseError);
    const StringMemory text(u"abc 123 de");
    Text(object, text);
    SlotAt<Move>(object, 13)(object);

    std::uint32_t length = 0;
    const std::uint8_t* rules = SlotAt<Binary>(object, 25)(object, &length);
    Expect(rules != nullptr, "getBinaryRules");
    ExpectInt(Field(rules, 0), 0xb1a0, "binary rules magic");
    ExpectInt(rules[4], 6, "binary rules format version");
    ExpectInt(Field(rules, 8), length, "binary rules length");
    ExpectInt(SlotAt<Hash>(object, 23)(object), Field(rules, 20), "hashCode is the forward table length");

    _ZN6icu_6822RuleBasedBreakIteratorC1ERKS0__nid_postfix(copy, object);
    Expect(second.CanaryIntact(), "the copy constructor stays inside the object");
    ExpectInt(SlotAt<Equals>(copy, 3)(copy, object), 1, "a copy is equal");
    ExpectInt(SlotAt<Current>(copy, 14)(copy), 3, "a copy keeps the position");
    ExpectInt(SlotAt<Hash>(copy, 23)(copy), SlotAt<Hash>(object, 23)(object), "a copy has the same hash");
    std::uint32_t copyLength = 0;
    Expect(SlotAt<Binary>(copy, 25)(copy, &copyLength) == rules, "a copy shares the rules");
    ExpectInt(copyLength, length, "a copy has the same rules length");
    SlotAt<Move>(copy, 13)(copy);
    ExpectInt(SlotAt<Equals>(copy, 3)(copy, object), 0, "a moved copy is not equal");
    Expect(_ZN6icu_6822RuleBasedBreakIteratoraSERKS0__nid_postfix(copy, object) == copy, "operator= returns the target");
    ExpectInt(SlotAt<Equals>(copy, 3)(copy, object), 1, "an assigned iterator is equal");
    Expect(_ZN6icu_6822RuleBasedBreakIteratoraSERKS0__nid_postfix(copy, copy) == copy, "self assignment");

    const StringMemory same(u"abc 123 de");
    Text(copy, same);
    SlotAt<Move>(copy, 13)(copy);
    ExpectInt(SlotAt<Equals>(copy, 3)(copy, object), 0, "equal content in another string is a different text");
    Text(copy, text);
    SlotAt<Move>(copy, 13)(copy);
    ExpectInt(SlotAt<Equals>(copy, 3)(copy, object), 1, "the same string is the same text");

    const int before = liveAllocations;
    void* clone = SlotAt<Clone>(object, 4)(object);
    Expect(clone != nullptr, "clone");
    ExpectInt(liveAllocations, before + 1, "clone allocates one object with uprv_malloc");
    ExpectInt(SlotAt<Equals>(clone, 3)(clone, object), 1, "a clone is equal");
    ExpectInt(SlotAt<Move>(clone, 13)(clone), 4, "a clone iterates on");
    SlotAt<Destroy>(clone, 1)(clone);
    ExpectInt(liveAllocations, before, "the deleting destructor frees the clone");
    failAllocations = true;
    Expect(SlotAt<Clone>(object, 4)(object) == nullptr, "clone without memory");
    failAllocations = false;

    std::int32_t size = 0;
    error = Success;
    Expect(SlotAt<BufferClone>(object, 21)(object, nullptr, &size, &error) == nullptr, "createBufferClone preflight");
    ExpectInt(size, 1, "createBufferClone preflight size");
    ExpectInt(error, Success, "createBufferClone preflight status");
    void* buffered = SlotAt<BufferClone>(object, 21)(object, nullptr, &size, &error);
    Expect(buffered != nullptr, "createBufferClone");
    ExpectInt(error, SafeCloneAllocated, "createBufferClone status");
    ExpectInt(SlotAt<Equals>(buffered, 3)(buffered, object), 1, "a buffer clone is equal");
    _ZN6icu_6822RuleBasedBreakIteratorD0Ev_nid_postfix(buffered);
    error = IllegalArgument;
    Expect(SlotAt<BufferClone>(object, 21)(object, nullptr, &size, &error) == nullptr, "createBufferClone with a failed status");
    failAllocations = true;
    error = Success;
    Expect(SlotAt<BufferClone>(object, 21)(object, nullptr, &size, &error) == nullptr, "createBufferClone without memory");
    ExpectInt(error, 7, "createBufferClone memory error");
    failAllocations = false;

    _ZN6icu_6822RuleBasedBreakIteratorD2Ev_nid_postfix(copy);
    _ZN6icu_6822RuleBasedBreakIteratorD1Ev_nid_postfix(object);
}

void WithoutRules() {
    Memory memory;
    void* object = memory.get();
    _ZN6icu_6822RuleBasedBreakIteratorC1Ev_nid_postfix(object);
    Expect(memory.CanaryIntact(), "the default constructor stays inside the object");
    ExpectInt(SlotAt<Move>(object, 10)(object), 0, "first without rules");
    ExpectInt(SlotAt<Current>(object, 14)(object), 0, "current without rules");
    ExpectInt(SlotAt<Move>(object, 12)(object), Done, "previous without rules");
    ExpectInt(SlotAt<MoveTo>(object, 18)(object, 0), 0, "next(0) without rules");
    ExpectInt(SlotAt<MoveTo>(object, 18)(object, -2), Done, "next(-2) without rules");
    ExpectInt(SlotAt<MoveTo>(object, 15)(object, -1), 0, "following before the text without rules");
    ExpectInt(SlotAt<MoveTo>(object, 16)(object, 0), Done, "preceding the start without rules");
    ExpectInt(SlotAt<Boundary>(object, 17)(object, 0), 1, "isBoundary(0) without rules");
    ExpectInt(SlotAt<Boundary>(object, 17)(object, -2), 0, "isBoundary(-2) without rules");
    ExpectInt(SlotAt<Move>(object, 11)(object), 0, "last of no text without rules");
    ExpectInt(SlotAt<Hash>(object, 23)(object), 0, "hashCode without rules");
    std::uint32_t length = 7;
    Expect(SlotAt<Binary>(object, 25)(object, &length) == nullptr, "getBinaryRules without rules");
    ExpectInt(length, 0, "getBinaryRules length without rules");
    std::int32_t error = IllegalArgument;
    ExpectInt(SlotAt<StatusVec>(object, 20)(object, nullptr, 0, &error), 0, "getRuleStatusVec with a failed status");
    Expect(Faults([object] { SlotAt<Move>(object, 13)(object); }), "next without rules faults");
    Expect(Faults([object] { SlotAt<MoveTo>(object, 18)(object, 1); }), "next(1) without rules faults");
    Expect(Faults([object] { SlotAt<MoveTo>(object, 15)(object, 0); }), "following without rules faults");
    Expect(Faults([object] { SlotAt<Boundary>(object, 17)(object, 1); }), "isBoundary(1) of an empty text without rules faults");
    ExpectInt(SlotAt<MoveTo>(object, 16)(object, 3), 0, "preceding past an empty text without rules");
    Expect(Faults([object] { SlotAt<Status>(object, 19)(object); }), "getRuleStatus without rules faults");
    Expect(Faults([object] {
               std::int32_t status = Success;
               SlotAt<StatusVec>(object, 20)(object, nullptr, 0, &status);
           }),
           "getRuleStatusVec without rules faults");

    Memory other;
    _ZN6icu_6822RuleBasedBreakIteratorC2Ev_nid_postfix(other.get());
    ExpectInt(SlotAt<Equals>(object, 3)(object, other.get()), 1, "two iterators without rules are equal");
    Memory ruled;
    unsigned char parseError[ParseErrorSize]{};
    error = Success;
    Build(ruled.get(), WordRules, error, parseError);
    ExpectInt(SlotAt<Equals>(object, 3)(object, ruled.get()), 0, "an iterator without rules differs from one with rules");
    _ZN6icu_6822RuleBasedBreakIteratorD1Ev_nid_postfix(ruled.get());
    _ZN6icu_6822RuleBasedBreakIteratorD1Ev_nid_postfix(other.get());

    const StringMemory text(u"ab");
    Text(object, text);
    ExpectInt(SlotAt<MoveTo>(object, 16)(object, -4), Done, "preceding before the text without rules");
    Expect(Faults([object] { SlotAt<Move>(object, 11)(object); }), "last of a text without rules faults");
    Expect(Faults([object] { SlotAt<MoveTo>(object, 16)(object, 1); }), "preceding inside a text without rules faults");
    Expect(Faults([object] { SlotAt<MoveTo>(object, 16)(object, 5); }), "preceding past a text without rules faults");
    _ZN6icu_6822RuleBasedBreakIteratorD1Ev_nid_postfix(object);
}

void FailedConstruction() {
    Memory memory;
    void* object = memory.get();
    std::int32_t error = Success;
    unsigned char parseError[ParseErrorSize];
    std::memset(parseError, 0x5a, sizeof(parseError));
    Build(object, u"$Letter = [a-z];\n$Letter+ {x};\n", error, parseError);
    ExpectInt(error, MalformedRuleTag, "a bad rule tag");
    ExpectInt(Field(parseError, 0), 2, "parse error line");
    ExpectInt(Field(parseError, 4), 11, "parse error offset");
    ExpectInt(SlotAt<Move>(object, 10)(object), 0, "an iterator from bad rules has no rules");
    ExpectInt(SlotAt<Hash>(object, 23)(object), 0, "an iterator from bad rules hashes to 0");
    Expect(Faults([object] { SlotAt<Move>(object, 13)(object); }), "next on an iterator from bad rules faults");
    _ZN6icu_6822RuleBasedBreakIteratorD1Ev_nid_postfix(object);

    Memory failed;
    object = failed.get();
    error = IllegalArgument;
    std::memset(parseError, 0x5a, sizeof(parseError));
    Build(object, WordRules, error, parseError);
    ExpectInt(error, IllegalArgument, "a failed status stays");
    ExpectInt(parseError[0], 0x5a, "a failed status leaves the parse error");
    ExpectInt(SlotAt<Current>(object, 14)(object), 0, "current of an unbuilt iterator");
    ExpectInt(SlotAt<MoveTo>(object, 18)(object, 0), 0, "next(0) of an unbuilt iterator");
    Expect(Faults([object] { SlotAt<MoveTo>(object, 18)(object, -1); }), "next(-1) of an unbuilt iterator faults");
    Expect(Faults([object] { SlotAt<Move>(object, 12)(object); }), "previous of an unbuilt iterator faults");
    Expect(Faults([object] { SlotAt<MoveTo>(object, 16)(object, 0); }), "preceding on an unbuilt iterator faults");
    ExpectInt(SlotAt<Hash>(object, 23)(object), 0, "hashCode of an unbuilt iterator");
    Expect(Faults([object] { SlotAt<Move>(object, 10)(object); }), "first of an unbuilt iterator faults");
    Expect(Faults([object] { SlotAt<Clone>(object, 4)(object); }), "clone of an unbuilt iterator faults");
    Memory dead;
    error = IllegalArgument;
    Build(dead.get(), WordRules, error, parseError);
    ExpectInt(SlotAt<Equals>(object, 3)(object, dead.get()), 1, "two unbuilt iterators are equal");
    _ZN6icu_6822RuleBasedBreakIteratorD1Ev_nid_postfix(dead.get());
    _ZN6icu_6822RuleBasedBreakIteratorD1Ev_nid_postfix(object);
}

struct GuardedPages {
    unsigned char* begin = nullptr;
    std::size_t size = 0;
    std::size_t readable = 0;

    explicit GuardedPages(std::size_t bytes) {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
#else
        size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#endif
        readable = (bytes + size - 1) / size * size;
#ifdef _WIN32
        begin = static_cast<unsigned char*>(VirtualAlloc(nullptr, readable + size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        Expect(begin != nullptr, "VirtualAlloc");
        DWORD previous = 0;
        Expect(VirtualProtect(begin + readable, size, PAGE_NOACCESS, &previous) != 0, "VirtualProtect");
#else
        void* mapped = mmap(nullptr, readable + size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Expect(mapped != MAP_FAILED, "mmap");
        begin = static_cast<unsigned char*>(mapped);
        Expect(mprotect(begin + readable, size, PROT_NONE) == 0, "mprotect");
#endif
    }

    ~GuardedPages() {
#ifdef _WIN32
        VirtualFree(begin, 0, MEM_RELEASE);
#else
        munmap(begin, readable + size);
#endif
    }

    GuardedPages(const GuardedPages&) = delete;
    GuardedPages& operator=(const GuardedPages&) = delete;

    unsigned char* Guard() const {
        return begin + readable;
    }
};

struct Rules {
    std::vector<std::uint32_t> words;

    Rules(const std::uint8_t* bytes, std::uint32_t length) : words((length + 3) / 4) {
        std::memcpy(words.data(), bytes, length);
    }

    std::uint8_t* get() {
        return reinterpret_cast<std::uint8_t*>(words.data());
    }

    void Set(std::size_t offset, std::uint32_t value) {
        std::memcpy(get() + offset, &value, sizeof(value));
    }
};

void FromBinary(void* object, const std::uint8_t* rules, std::uint32_t length, std::int32_t& error) {
    _ZN6icu_6822RuleBasedBreakIteratorC1EPKhjR10UErrorCode_nid_postfix(object, rules, length, &error);
}

void BinaryRules() {
    Memory source;
    std::int32_t error = Success;
    unsigned char parseError[ParseErrorSize]{};
    Build(source.get(), WordRules, error, parseError);
    std::uint32_t length = 0;
    const std::uint8_t* compiled = SlotAt<Binary>(source.get(), 25)(source.get(), &length);
    Rules rules(compiled, length);
    const StringMemory text(u"abc 123 de");
    Text(source.get(), text);

    Memory memory;
    void* object = memory.get();
    error = Success;
    FromBinary(object, rules.get(), length, error);
    ExpectInt(error, Success, "binary rules constructor status");
    Expect(memory.CanaryIntact(), "the binary rules constructor stays inside the object");
    for (std::size_t i = ActualLocale; i < ValidLocale + LocaleCapacity; ++i)
        if (memory.bytes[i] != 0) Expect(false, "an iterator from binary rules has empty locale names");
    std::uint32_t binaryLength = 0;
    Expect(SlotAt<Binary>(object, 25)(object, &binaryLength) == rules.get(), "getBinaryRules returns the caller's rules");
    ExpectInt(binaryLength, length, "getBinaryRules length of binary rules");
    ExpectInt(SlotAt<Hash>(object, 23)(object), Field(rules.get(), ForwardLengthField), "hashCode of binary rules");
    Text(object, text);
    ExpectInt(SlotAt<Equals>(object, 3)(object, source.get()), 1, "binary rules equal the rules they came from");
    const std::int32_t forward[] = {3, 4, 7, 8, 10, Done};
    const std::int32_t statuses[] = {300, 0, 100, 0, 200};
    for (std::size_t i = 0; i < std::size(forward); ++i) {
        ExpectInt(SlotAt<Move>(object, 13)(object), forward[i], "next with binary rules");
        if (forward[i] != Done) ExpectInt(SlotAt<Status>(object, 19)(object), statuses[i], "getRuleStatus with binary rules");
    }
    ExpectInt(SlotAt<Equals>(object, 3)(object, source.get()), 0, "another position is not equal");
    ExpectInt(SlotAt<Move>(object, 10)(object), 0, "first with binary rules");
    ExpectInt(SlotAt<MoveTo>(object, 16)(object, 9), 8, "preceding with binary rules");
    Memory second;
    error = Success;
    _ZN6icu_6822RuleBasedBreakIteratorC2EPKhjR10UErrorCode_nid_postfix(second.get(), rules.get(), length + 9, &error);
    ExpectInt(error, Success, "binary rules in a longer buffer");
    Memory copy;
    _ZN6icu_6822RuleBasedBreakIteratorC1ERKS0__nid_postfix(copy.get(), object);
    Expect(SlotAt<Binary>(copy.get(), 25)(copy.get(), &binaryLength) == rules.get(), "a copy shares the caller's rules");
    _ZN6icu_6822RuleBasedBreakIteratorD1Ev_nid_postfix(copy.get());
    _ZN6icu_6822RuleBasedBreakIteratorD1Ev_nid_postfix(second.get());
    _ZN6icu_6822RuleBasedBreakIteratorD1Ev_nid_postfix(object);

    Memory failed;
    error = IllegalArgument;
    FromBinary(failed.get(), rules.get(), length, error);
    ExpectInt(error, IllegalArgument, "a failed status stays");
    Expect(Faults([&failed] { SlotAt<Move>(failed.get(), 10)(failed.get()); }), "first of an unbuilt binary iterator faults");
    _ZN6icu_6822RuleBasedBreakIteratorD1Ev_nid_postfix(failed.get());

    const std::pair<const std::uint8_t*, std::uint32_t> illegal[] = {
        {nullptr, length}, {rules.get(), static_cast<std::uint32_t>(HeaderSize - 1)}, {rules.get(), length - 1}};
    for (const auto& [bytes, size] : illegal) {
        Memory empty;
        error = Success;
        FromBinary(empty.get(), bytes, size, error);
        ExpectInt(error, IllegalArgument, "binary rules that are missing or too short");
        ExpectInt(SlotAt<Move>(empty.get(), 10)(empty.get()), 0, "first without binary rules");
        ExpectInt(SlotAt<Hash>(empty.get(), 23)(empty.get()), 0, "hashCode without binary rules");
        Expect(SlotAt<Binary>(empty.get(), 25)(empty.get(), &binaryLength) == nullptr, "getBinaryRules without binary rules");
        Expect(Faults([&empty] { SlotAt<Move>(empty.get(), 13)(empty.get()); }), "next without binary rules faults");
        _ZN6icu_6822RuleBasedBreakIteratorD1Ev_nid_postfix(empty.get());
    }

    Rules badMagic(compiled, length);
    badMagic.Set(0, 0xb1a1);
    Memory rejected;
    error = Success;
    FromBinary(rejected.get(), badMagic.get(), length, error);
    ExpectInt(error, InvalidFormat, "binary rules with another magic");
    Expect(SlotAt<Binary>(rejected.get(), 25)(rejected.get(), &binaryLength) == badMagic.get(), "rejected rules stay attached");
    ExpectInt(binaryLength, length, "rejected rules length");
    ExpectInt(SlotAt<Hash>(rejected.get(), 23)(rejected.get()), Field(compiled, ForwardLengthField), "hashCode of rejected rules");
    ExpectInt(SlotAt<Move>(rejected.get(), 10)(rejected.get()), 0, "first with rejected rules");
    Expect(Faults([&rejected] { SlotAt<Move>(rejected.get(), 13)(rejected.get()); }), "next with rejected rules faults");
    Expect(Faults([&rejected] { SlotAt<Status>(rejected.get(), 19)(rejected.get()); }), "getRuleStatus with rejected rules faults");
    Memory sameBuffer;
    error = Success;
    FromBinary(sameBuffer.get(), badMagic.get(), length, error);
    ExpectInt(SlotAt<Equals>(rejected.get(), 3)(rejected.get(), sameBuffer.get()), 1, "rejected rules from the same buffer are equal");
    Rules badMagicCopy(badMagic.get(), length);
    Memory sameBytes;
    error = Success;
    FromBinary(sameBytes.get(), badMagicCopy.get(), length, error);
    ExpectInt(SlotAt<Equals>(rejected.get(), 3)(rejected.get(), sameBytes.get()), 1, "rejected rules with the same bytes are equal");
    badMagicCopy.Set(HeaderSize, Field(badMagicCopy.get(), HeaderSize) ^ 1);
    ExpectInt(SlotAt<Equals>(rejected.get(), 3)(rejected.get(), sameBytes.get()), 0, "rejected rules with other bytes differ");
    Memory plain;
    _ZN6icu_6822RuleBasedBreakIteratorC1Ev_nid_postfix(plain.get());
    ExpectInt(SlotAt<Equals>(rejected.get(), 3)(rejected.get(), plain.get()), 0, "rejected rules differ from no rules");
    ExpectInt(SlotAt<Equals>(plain.get(), 3)(plain.get(), rejected.get()), 0, "no rules differ from rejected rules");
    Expect(Faults([&rejected] { SlotAt<Clone>(rejected.get(), 4)(rejected.get()); }), "clone of rules without a forward table faults");
    Expect(Faults([&] { _ZN6icu_6822RuleBasedBreakIteratoraSERKS0__nid_postfix(plain.get(), rejected.get()); }),
           "assigning rules without a forward table faults");
    Memory copied;
    Expect(Faults([&] { _ZN6icu_6822RuleBasedBreakIteratorC1ERKS0__nid_postfix(copied.get(), rejected.get()); }),
           "copying rules without a forward table faults");
    std::int32_t size = 0;
    error = Success;
    Expect(SlotAt<BufferClone>(rejected.get(), 21)(rejected.get(), nullptr, &size, &error) == nullptr, "createBufferClone preflight of rejected rules");
    ExpectInt(size, 1, "createBufferClone preflight size of rejected rules");
    Expect(Faults([&] { SlotAt<BufferClone>(rejected.get(), 21)(rejected.get(), nullptr, &size, &error); }),
           "createBufferClone of rules without a forward table faults");
    _ZN6icu_6822RuleBasedBreakIteratoraSERKS0__nid_postfix(rejected.get(), plain.get());
    ExpectInt(SlotAt<Hash>(rejected.get(), 23)(rejected.get()), 0, "operator= drops the rejected rules");
    for (Memory* each : {&plain, &sameBytes, &sameBuffer, &rejected}) _ZN6icu_6822RuleBasedBreakIteratorD1Ev_nid_postfix(each->get());

    Rules badVersion(compiled, length);
    badVersion.get()[4] = 5;
    Memory older;
    error = Success;
    FromBinary(older.get(), badVersion.get(), length, error);
    ExpectInt(error, InvalidFormat, "binary rules of another format version");
    _ZN6icu_6822RuleBasedBreakIteratorD1Ev_nid_postfix(older.get());

    Rules badTrie(compiled, length);
    badTrie.Set(Field(compiled, TrieField), 0);
    Memory noTrie;
    error = Success;
    FromBinary(noTrie.get(), badTrie.get(), length, error);
    ExpectInt(error, InvalidFormat, "binary rules with a broken trie");
    Expect(SlotAt<Binary>(noTrie.get(), 25)(noTrie.get(), &binaryLength) == badTrie.get(), "rules with a broken trie stay attached");
    Expect(Faults([&noTrie] { SlotAt<MoveTo>(noTrie.get(), 15)(noTrie.get(), 0); }), "following with a broken trie faults");
    void* clone = SlotAt<Clone>(noTrie.get(), 4)(noTrie.get());
    Expect(SlotAt<Binary>(clone, 25)(clone, &binaryLength) == badTrie.get(), "a clone keeps rules with a broken trie");
    ExpectInt(SlotAt<Equals>(clone, 3)(clone, noTrie.get()), 1, "a clone of rules with a broken trie is equal");
    Memory assigned;
    _ZN6icu_6822RuleBasedBreakIteratorC1Ev_nid_postfix(assigned.get());
    _ZN6icu_6822RuleBasedBreakIteratoraSERKS0__nid_postfix(assigned.get(), noTrie.get());
    _ZN6icu_6822RuleBasedBreakIteratorD1Ev_nid_postfix(noTrie.get());
    Expect(SlotAt<Binary>(assigned.get(), 25)(assigned.get(), &binaryLength) == badTrie.get(), "operator= takes rules with a broken trie");
    ExpectInt(SlotAt<Equals>(assigned.get(), 3)(assigned.get(), clone), 1, "copies of rules with a broken trie stay equal");
    SlotAt<Destroy>(clone, 1)(clone);
    _ZN6icu_6822RuleBasedBreakIteratorD1Ev_nid_postfix(assigned.get());

    Rules noForward(compiled, length);
    noForward.Set(ForwardLengthField, 0);
    Memory missing;
    error = Success;
    Expect(Faults([&] { FromBinary(missing.get(), noForward.get(), length, error); }), "rules without a forward table fault");
    Rules noReverse(compiled, length);
    noReverse.Set(ReverseLengthField, 0);
    Expect(Faults([&] { FromBinary(missing.get(), noReverse.get(), length, error); }), "rules without a reverse table fault");
    noForward.Set(Field(compiled, TrieField), 0);
    error = Success;
    FromBinary(missing.get(), noForward.get(), length, error);
    ExpectInt(error, InvalidFormat, "rules without a forward table and with a broken trie");
    ExpectInt(SlotAt<Hash>(missing.get(), 23)(missing.get()), 0, "hashCode without a forward table");
    Expect(Faults([&missing] { SlotAt<Clone>(missing.get(), 4)(missing.get()); }), "clone without a forward table faults");
    _ZN6icu_6822RuleBasedBreakIteratorD1Ev_nid_postfix(missing.get());

    Memory unreadable;
    error = Success;
    Expect(Faults([&] { FromBinary(unreadable.get(), reinterpret_cast<const std::uint8_t*>(16), length, error); }),
           "unreadable binary rules fault");
    GuardedPages pages(length);
    std::uint8_t* tail = pages.Guard() - (length - 8);
    std::memcpy(tail, compiled, length - 8);
    Expect(Faults([&] { FromBinary(unreadable.get(), tail, length, error); }), "binary rules that end on an unreadable page fault");
    std::uint8_t* head = pages.Guard() - length;
    std::memcpy(head, compiled, length);
    std::uint32_t pastEnd = static_cast<std::uint32_t>(length + 64);
    std::memcpy(head + TrieField, &pastEnd, sizeof(pastEnd));
    Expect(Faults([&] { FromBinary(unreadable.get(), head, length, error); }), "a section past an unreadable page faults");

    _ZN6icu_6822RuleBasedBreakIteratorD1Ev_nid_postfix(source.get());
}

void Dictionary() {
    Memory memory;
    void* object = memory.get();
    std::int32_t error = Success;
    unsigned char parseError[ParseErrorSize]{};
    Build(object, u"$dictionary = [x];\n$Letter = [a-w];\n$Letter+ {200};\n$dictionary+ {400};\n", error, parseError);
    ExpectInt(error, Success, "dictionary rules");
    const StringMemory plain(u"abc ab");
    Text(object, plain);
    ExpectInt(SlotAt<Move>(object, 13)(object), 3, "text without dictionary characters");
    const StringMemory dictionary(u"axb");
    Expect(Missing([object, &dictionary] { Text(object, dictionary); }), "dictionary characters need the console dictionaries");
    _ZN6icu_6822RuleBasedBreakIteratorD1Ev_nid_postfix(object);

    Memory named;
    error = Success;
    Expect(Missing([&] { Build(named.get(), u"[\\N{LATIN SMALL LETTER A}]+ {200};\n", error, parseError); }),
           "character names need the console name data");
}

void Base() {
    alignas(8) unsigned char object[BaseSize];
    std::memset(object, 0x33, sizeof(object));
    _ZN6icu_6813BreakIteratorC2Ev_nid_postfix(object);
    ExpectInt(object[ActualLocale], 0, "default actual locale");
    ExpectInt(object[ValidLocale], 0, "default valid locale");
    ExpectInt(object[ActualLocale + 1], 0x33, "the default constructor writes only the terminators");
    ExpectInt(SlotAt<Status>(object, 19)(object), 0, "base getRuleStatus through the vtable");

    const LocaleMemory valid("de_DE");
    const LocaleMemory actual("de");
    _ZN6icu_6813BreakIteratorC2ERKNS_6LocaleES3__nid_postfix(object, valid.get(), actual.get());
    std::int32_t error = Success;
    const char* id = _ZNK6icu_6813BreakIterator11getLocaleIDE18ULocDataLocaleTypeR10UErrorCode_nid_postfix(object, 1, &error);
    Expect(id == reinterpret_cast<const char*>(object) + ValidLocale && std::strcmp(id, "de_DE") == 0, "valid locale");
    id = _ZNK6icu_6813BreakIterator11getLocaleIDE18ULocDataLocaleTypeR10UErrorCode_nid_postfix(object, 0, &error);
    Expect(id == reinterpret_cast<const char*>(object) + ActualLocale && std::strcmp(id, "de") == 0, "actual locale");
    ExpectInt(error, Success, "getLocaleID status");
    Expect(_ZNK6icu_6813BreakIterator11getLocaleIDE18ULocDataLocaleTypeR10UErrorCode_nid_postfix(object, 2, &error) == nullptr,
           "requested locale");
    ExpectInt(error, IllegalArgument, "getLocaleID of another type");
    Expect(_ZNK6icu_6813BreakIterator11getLocaleIDE18ULocDataLocaleTypeR10UErrorCode_nid_postfix(object, 0, &error) == nullptr,
           "getLocaleID with a failed status");

    alignas(8) unsigned char copy[BaseSize];
    std::memset(copy, 0x44, sizeof(copy));
    _ZN6icu_6813BreakIteratorC2ERKS0__nid_postfix(copy, object);
    ExpectInt(std::strcmp(reinterpret_cast<const char*>(copy) + ValidLocale, "de_DE"), 0, "copied valid locale");
    ExpectInt(copy[ActualLocale + 2], 0, "the copy pads the locale with zeros");
    ExpectInt(copy[ActualLocale + LocaleCapacity - 1], 0, "the copy pads the whole field");
    ExpectInt(copy[ValidLocale + LocaleCapacity], 0x44, "the copy stops after the locale fields");

    std::memset(object + ActualLocale, 'x', LocaleCapacity);
    Expect(_ZN6icu_6813BreakIteratoraSERKS0__nid_postfix(copy, object) == copy, "base operator= returns the target");
    ExpectInt(copy[ActualLocale + LocaleCapacity - 1], 'x', "an unterminated locale copies all 157 bytes");
    ExpectInt(copy[ValidLocale], 'd', "the valid locale follows");

    std::int32_t values[2] = {-7, -7};
    error = Success;
    ExpectInt(_ZN6icu_6813BreakIterator16getRuleStatusVecEPiiR10UErrorCode_nid_postfix(object, values, 2, &error), 1, "base getRuleStatusVec");
    ExpectInt(values[0], 0, "base rule status");
    ExpectInt(values[1], -7, "base getRuleStatusVec writes one value");
    ExpectInt(_ZN6icu_6813BreakIterator16getRuleStatusVecEPiiR10UErrorCode_nid_postfix(object, values, 0, &error), 1, "base preflight");
    ExpectInt(error, BufferOverflow, "base preflight status");
    ExpectInt(_ZN6icu_6813BreakIterator16getRuleStatusVecEPiiR10UErrorCode_nid_postfix(object, values, 2, &error), 0, "base failed status");
    ExpectInt(_ZNK6icu_6813BreakIterator13getRuleStatusEv_nid_postfix(object), 0, "base getRuleStatus");

    _ZN6icu_6813BreakIteratorD1Ev_nid_postfix(object);
    _ZN6icu_6813BreakIteratorD2Ev_nid_postfix(copy);
    const int before = liveAllocations;
    void* heap = uprv_malloc_nid_postfix(BaseSize);
    _ZN6icu_6813BreakIteratorC2Ev_nid_postfix(heap);
    SlotAt<Destroy>(heap, 1)(heap);
    ExpectInt(liveAllocations, before, "the base deleting destructor frees the object");
    _ZN6icu_6813BreakIteratorD0Ev_nid_postfix(uprv_malloc_nid_postfix(BaseSize));
    ExpectInt(liveAllocations, before, "BreakIterator::D0 frees the object");

    Memory ruled;
    error = Success;
    unsigned char parseError[ParseErrorSize]{};
    Build(ruled.get(), WordRules, error, parseError);
    std::memcpy(ruled.bytes + ActualLocale, "en", 3);
    Memory copied;
    _ZN6icu_6822RuleBasedBreakIteratorC1ERKS0__nid_postfix(copied.get(), ruled.get());
    error = Success;
    id = _ZNK6icu_6813BreakIterator11getLocaleIDE18ULocDataLocaleTypeR10UErrorCode_nid_postfix(copied.get(), 0, &error);
    ExpectInt(std::strcmp(id, "en"), 0, "the iterator copy constructor copies the locale names");
    _ZN6icu_6822RuleBasedBreakIteratorD1Ev_nid_postfix(copied.get());
    _ZN6icu_6822RuleBasedBreakIteratorD1Ev_nid_postfix(ruled.get());
    _ZN6icu_6822RuleBasedBreakIterator9dumpCacheEv_nid_postfix(nullptr);
    _ZN6icu_6822RuleBasedBreakIterator10dumpTablesEv_nid_postfix(nullptr);
}

struct RefreshCapture {
    int calls = 0;
    void* self = nullptr;
    UText* text = nullptr;
    std::int32_t* status = nullptr;
    std::int32_t seenStatus = 0;
    std::int32_t nextStatus = 0;
    bool overwriteStatus = false;
};

RefreshCapture refreshCapture;

void* APS5_VABI CaptureRefreshInputText(void* self, UText* text, std::int32_t* status) {
    ++refreshCapture.calls;
    refreshCapture.self = self;
    refreshCapture.text = text;
    refreshCapture.status = status;
    if (status) {
        refreshCapture.seenStatus = *status;
        if (refreshCapture.overwriteStatus) *status = refreshCapture.nextStatus;
    }
    return self;
}

void RefreshUText() {
    static_assert(std::is_same_v<decltype(&ubrk_refreshUText_nid_postfix), void(APS5_VABI*)(UBreakIterator*, UText*, std::int32_t*)>);

    struct FakeBreakIterator {
        const Slot* vtable;
    };

    Slot table[23]{};
    table[22] = reinterpret_cast<Slot>(&CaptureRefreshInputText);
    FakeBreakIterator fake{table};
    auto* bi = reinterpret_cast<UBreakIterator*>(&fake);
    auto* text = reinterpret_cast<UText*>(std::uintptr_t{0x1234});
    std::int32_t status = Success;

    refreshCapture = {};
    refreshCapture.overwriteStatus = true;
    refreshCapture.nextStatus = IllegalArgument;
    ubrk_refreshUText_nid_postfix(bi, text, &status);
    ExpectInt(refreshCapture.calls, 1, "ubrk_refreshUText invokes slot 22 once");
    Expect(refreshCapture.self == &fake, "ubrk_refreshUText forwards iterator pointer");
    Expect(refreshCapture.text == text, "ubrk_refreshUText forwards text pointer");
    Expect(refreshCapture.status == &status, "ubrk_refreshUText forwards status pointer");
    ExpectInt(refreshCapture.seenStatus, Success, "ubrk_refreshUText preserves incoming status");
    ExpectInt(status, IllegalArgument, "ubrk_refreshUText propagates status written by refreshInputText");

    refreshCapture = {};
    status = InvalidFormat;
    ubrk_refreshUText_nid_postfix(bi, nullptr, &status);
    ExpectInt(refreshCapture.calls, 1, "ubrk_refreshUText forwards null text and failing status");
    Expect(refreshCapture.text == nullptr, "ubrk_refreshUText preserves null text");
    ExpectInt(refreshCapture.seenStatus, InvalidFormat, "ubrk_refreshUText preserves failing status");
    ExpectInt(status, InvalidFormat, "ubrk_refreshUText leaves failing status intact");

    Expect(Faults([&] { ubrk_refreshUText_nid_postfix(nullptr, text, &status); }), "ubrk_refreshUText faults on null iterator");
    auto* unreadable = reinterpret_cast<UBreakIterator*>(std::uintptr_t{8});
    Expect(Faults([&] { ubrk_refreshUText_nid_postfix(unreadable, text, &status); }), "ubrk_refreshUText faults on unreadable iterator");
    FakeBreakIterator nullTable{nullptr};
    Expect(Faults([&] { ubrk_refreshUText_nid_postfix(reinterpret_cast<UBreakIterator*>(&nullTable), text, &status); }),
           "ubrk_refreshUText faults on null vtable");
    FakeBreakIterator unreadableTable{reinterpret_cast<const Slot*>(std::uintptr_t{8})};
    Expect(Faults([&] { ubrk_refreshUText_nid_postfix(reinterpret_cast<UBreakIterator*>(&unreadableTable), text, &status); }),
           "ubrk_refreshUText faults on unreadable vtable");
    FakeBreakIterator wrappedTable{reinterpret_cast<const Slot*>(~std::uintptr_t{15})};
    Expect(Faults([&] { ubrk_refreshUText_nid_postfix(reinterpret_cast<UBreakIterator*>(&wrappedTable), text, &status); }),
           "ubrk_refreshUText faults on overflowing vtable slot");
    Slot emptyTable[23]{};
    FakeBreakIterator nullSlot{emptyTable};
    Expect(Faults([&] { ubrk_refreshUText_nid_postfix(reinterpret_cast<UBreakIterator*>(&nullSlot), text, &status); }),
           "ubrk_refreshUText faults on null slot 22");

    Memory ruled;
    std::int32_t buildStatus = Success;
    unsigned char parseError[ParseErrorSize]{};
    Build(ruled.get(), WordRules, buildStatus, parseError);
    ExpectInt(buildStatus, Success, "ubrk_refreshUText builds RuleBasedBreakIterator");
    const std::string missing = Failure([&] { ubrk_refreshUText_nid_postfix(reinterpret_cast<UBreakIterator*>(ruled.get()), nullptr, &status); });
    Expect(missing.find("not implemented") != std::string::npos && missing.find("refreshInputText") != std::string::npos,
           "ubrk_refreshUText dispatches RuleBasedBreakIterator to slot 22 refreshInputText");
    _ZN6icu_6822RuleBasedBreakIteratorD1Ev_nid_postfix(ruled.get());
}

}

int main() {
    std::int32_t status = Success;
    u_setMemoryFunctions_nid_postfix(nullptr, HostAllocate, HostReallocate, HostRelease, &status);
    Expect(status == Success, "u_setMemoryFunctions");
    Iteration();
    Copies();
    WithoutRules();
    FailedConstruction();
    BinaryRules();
    Dictionary();
    Base();
    RefreshUText();
    ExpectInt(liveAllocations, 0, "every object from uprv_malloc is released");
    std::puts("guest ICU BreakIterator object tests passed");
}
