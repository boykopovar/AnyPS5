#include "prx/libSceIcu/UnicodeStringCase.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "unicode/stringoptions.h"
#include "unicode/unistr.h"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr std::int32_t Success = 0;
constexpr std::int16_t IsBogus = 1;
constexpr std::int16_t StackBuffer = 2;
constexpr std::int16_t RefCounted = 4;
constexpr std::int16_t ReadonlyAlias = 8;
constexpr std::int16_t OpenGetBuffer = 16;
constexpr std::int16_t WritableAlias = 0;

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "unicode string case test failed: %s\n", what);
    std::abort();
}

void ExpectInt(std::int64_t actual, std::int64_t expected, const char* what) {
    if (actual == expected) return;
    std::fprintf(stderr, "unicode string case test failed: %s is %lld, expected %lld\n", what, static_cast<long long>(actual),
                 static_cast<long long>(expected));
    std::abort();
}

template <typename TCall>
bool Rejects(TCall call) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

int liveAllocations = 0;
int allocations = 0;
bool failAllocations = false;

void* APS5_VABI HostAllocate(const void*, std::size_t size) {
    if (failAllocations) return nullptr;
    ++liveAllocations;
    ++allocations;
    return std::malloc(size);
}

void* APS5_VABI HostReallocate(const void*, void* memory, std::size_t size) {
    return std::realloc(memory, size);
}

void APS5_VABI HostRelease(const void*, void* memory) {
    if (memory) --liveAllocations;
    std::free(memory);
}

const char guestVtable[16] = {};

struct alignas(8) Text {
    unsigned char bytes[64];

    Text() {
        std::memset(bytes, 0x5a, sizeof(bytes));
        Set(0, static_cast<const void*>(guestVtable));
    }

    template <typename TValue>
    TValue Get(std::size_t offset) const {
        TValue value{};
        std::memcpy(&value, bytes + offset, sizeof(value));
        return value;
    }

    template <typename TValue>
    void Set(std::size_t offset, TValue value) {
        std::memcpy(bytes + offset, &value, sizeof(value));
    }

    std::int16_t Flags() const {
        return Get<std::int16_t>(8);
    }

    std::int32_t Length() const {
        return Flags() >= 0 ? Flags() >> 5 : Get<std::int32_t>(12);
    }

    char16_t* Array() const {
        return Get<char16_t*>(24);
    }

    std::int32_t Capacity() const {
        return Get<std::int32_t>(16);
    }

    const char16_t* Units() const {
        return (Flags() & StackBuffer) ? reinterpret_cast<const char16_t*>(bytes + 10) : Array();
    }

    std::u16string Value() const {
        return std::u16string(Units(), static_cast<std::size_t>(Length()));
    }

    void SetLength(std::int16_t storage, std::int32_t length) {
        if (length <= 0x3ff) {
            Set<std::int16_t>(8, static_cast<std::int16_t>((length << 5) | storage));
        } else {
            Set<std::int16_t>(8, static_cast<std::int16_t>(0xffe0 | storage));
            Set<std::int32_t>(12, length);
        }
    }
};

Text Stack(const std::u16string& value) {
    Text text;
    text.SetLength(StackBuffer, static_cast<std::int32_t>(value.size()));
    std::memcpy(text.bytes + 10, value.data(), value.size() * sizeof(char16_t));
    return text;
}

Text Stored(std::int16_t storage, char16_t* array, std::int32_t length, std::int32_t capacity) {
    Text text;
    text.SetLength(storage, length);
    text.Set(24, array);
    text.Set(16, capacity);
    return text;
}

char16_t* SharedArray(const std::u16string& value, std::int32_t capacity, std::int32_t references) {
    auto* block = static_cast<std::int32_t*>(uprv_malloc_nid_postfix(sizeof(std::int32_t) + (static_cast<std::size_t>(capacity) + 1) * sizeof(char16_t)));
    Expect(block != nullptr, "uprv_malloc for a shared array");
    *block = references;
    auto* array = reinterpret_cast<char16_t*>(block + 1);
    std::memcpy(array, value.data(), value.size() * sizeof(char16_t));
    array[value.size()] = 0;
    return array;
}

std::int32_t References(const char16_t* array) {
    std::int32_t count = 0;
    std::memcpy(&count, reinterpret_cast<const unsigned char*>(array) - sizeof(count), sizeof(count));
    return count;
}

void Drop(char16_t* array) {
    std::int32_t* count = reinterpret_cast<std::int32_t*>(array) - 1;
    if (--*count == 0) uprv_free_nid_postfix(count);
}

void Release(const Text& text) {
    if (text.Flags() & RefCounted) Drop(text.Array());
}

std::u16string Folded(const std::u16string& value, std::uint32_t options) {
    icu::UnicodeString host(value.data(), static_cast<std::int32_t>(value.size()));
    host.foldCase(options);
    return std::u16string(host.getBuffer(), static_cast<std::size_t>(host.length()));
}

std::u16string Repeat(const std::u16string& value, std::size_t count) {
    std::u16string result;
    for (std::size_t i = 0; i < count; ++i) result += value;
    return result;
}

void* Fold(Text& text, std::uint32_t options = U_FOLD_CASE_DEFAULT) {
    return _ZN6icu_6813UnicodeString8foldCaseEj_nid_postfix(text.bytes, options);
}

void ExpectFolded(const Text& text, const std::u16string& source, std::int16_t storage, const char* what) {
    Expect(text.Value() == Folded(source, U_FOLD_CASE_DEFAULT), what);
    ExpectInt(text.Flags() & 0x1f, storage, what);
    Expect(text.Get<const void*>(0) == guestVtable, "foldCase keeps the vtable");
}

void FoldStack() {
    const int before = allocations;
    Text text = Stack(u"HeLLo ẞ\U00010400");
    Expect(Fold(text) == text.bytes, "foldCase returns the string");
    ExpectFolded(text, u"HeLLo ẞ\U00010400", StackBuffer, "a short string folds in its stack buffer");
    ExpectInt(text.Length(), 10, "the folded length");

    const std::u16string exact = Repeat(u"ß", 13) + u"A";
    text = Stack(exact);
    Fold(text);
    ExpectFolded(text, exact, StackBuffer, "a result of 27 units stays in the stack buffer");
    ExpectInt(text.Length(), 27, "the 27-unit result");
    ExpectInt(allocations, before, "the stack buffer needs no allocation");

    const std::u16string over = Repeat(u"ß", 14);
    text = Stack(over);
    Fold(text);
    ExpectFolded(text, over, RefCounted, "a result of 28 units moves to a new buffer");
    ExpectInt(text.Capacity(), 30, "the new buffer has allocate's capacity for 28 units");
    ExpectInt(References(text.Array()), 1, "the new buffer has one reference");
    ExpectInt(allocations, before + 1, "one allocation");
    Release(text);

    Text special = Stack(u"İIı");
    Fold(special);
    Expect(special.Value() == Folded(u"İIı", U_FOLD_CASE_DEFAULT), "default folding of the Turkic letters");
    special = Stack(u"İIı");
    Fold(special, U_FOLD_CASE_EXCLUDE_SPECIAL_I);
    Expect(special.Value() == Folded(u"İIı", U_FOLD_CASE_EXCLUDE_SPECIAL_I), "folding without the special I mappings");
    Expect(special.Value() != Folded(u"İIı", U_FOLD_CASE_DEFAULT), "the option changes the result");

    failAllocations = true;
    text = Stack(over);
    Fold(text);
    failAllocations = false;
    Expect(text.Flags() == IsBogus && text.Array() == nullptr && text.Capacity() == 0, "a failed allocation leaves the string bogus");
}

void FoldOwned() {
    const std::u16string letters = u"ABCDEFGHIJKLMNOPQRSTUVWXYZABCD";
    char16_t* array = SharedArray(letters, 31, 1);
    Text text = Stored(RefCounted, array, 30, 31);
    int before = allocations;
    Fold(text);
    ExpectFolded(text, letters, RefCounted, "an owned buffer folds in place");
    Expect(text.Array() == array && text.Capacity() == 31, "the buffer stays");
    ExpectInt(allocations, before, "folding in place allocates nothing");
    Release(text);

    const std::u16string sharps = Repeat(u"ß", 30);
    array = SharedArray(sharps, 31, 1);
    text = Stored(RefCounted, array, 30, 31);
    before = allocations;
    int live = liveAllocations;
    Fold(text);
    ExpectFolded(text, sharps, RefCounted, "an owned buffer that is too small is replaced");
    Expect(text.Array() != array && text.Capacity() == 62, "the new buffer has allocate's capacity for 60 units");
    ExpectInt(allocations, before + 1, "one allocation");
    ExpectInt(liveAllocations, live, "the old buffer is freed");
    Release(text);

    const std::u16string mixed = u"abcdefghij" + std::u16string(u"KLMNOPQRST") + u"abcdefghij" + u"KLMNOPQRST" + u"abcdefghij" + u"KLMNOPQRST";
    array = SharedArray(mixed, 61, 1);
    text = Stored(RefCounted, array, 60, 61);
    before = allocations;
    Fold(text);
    ExpectFolded(text, mixed, RefCounted, "a long owned string folds in place");
    Expect(text.Array() == array && text.Capacity() == 61, "the long string keeps its buffer");
    ExpectInt(allocations, before, "the long string allocates nothing");
    Release(text);

    std::u16string growing = mixed;
    growing[3] = u'ß';
    growing[30] = u'ß';
    growing[59] = u'ß';
    array = SharedArray(growing, 61, 1);
    text = Stored(RefCounted, array, 60, 61);
    before = allocations;
    live = liveAllocations;
    Fold(text);
    ExpectFolded(text, growing, RefCounted, "a long string that grows past its capacity");
    Expect(text.Array() != array && text.Capacity() == 70, "the buffer grows once to allocate's capacity for 63 units");
    ExpectInt(allocations, before + 1, "one allocation for the growth");
    ExpectInt(liveAllocations, live, "the old buffer is freed");
    Release(text);

    const std::u16string many = Repeat(u"ß", 120);
    array = SharedArray(many, 121, 1);
    text = Stored(RefCounted, array, 120, 121);
    before = allocations;
    live = liveAllocations;
    Fold(text);
    ExpectFolded(text, many, RefCounted, "more than 200 replacement units");
    Expect(text.Array() != array && text.Capacity() == 246, "the result gets allocate's capacity for 240 units");
    ExpectInt(allocations, before + 1, "one allocation for 240 units");
    ExpectInt(liveAllocations, live, "the old buffer is freed");
    Release(text);

    std::u16string large = Repeat(u"ab", 550);
    large[0] = u'A';
    large[777] = u'X';
    array = SharedArray(large, 1101, 1);
    text = Stored(RefCounted, array, 1100, 1101);
    before = allocations;
    Fold(text);
    ExpectFolded(text, large, RefCounted, "a string longer than 1023 units");
    Expect(text.Flags() < 0 && text.Length() == 1100 && text.Array() == array, "the long length stays in the length field");
    ExpectInt(allocations, before, "two changes fold in place");
    Release(text);

    const std::u16string alternating = Repeat(u"Aa", 550);
    array = SharedArray(alternating, 1101, 1);
    text = Stored(RefCounted, array, 1100, 1101);
    Fold(text);
    ExpectFolded(text, alternating, RefCounted, "550 changes of one unit each");
    Expect(text.Array() != array && text.Capacity() == 1102, "550 replacement units overflow into a new buffer");
    Release(text);
}

void FoldShared() {
    const std::u16string word = u"ABCDEFGHIJ";
    char16_t* shared = SharedArray(word, 11, 2);
    Text text = Stored(RefCounted, shared, 10, 11);
    const int before = allocations;
    Fold(text);
    ExpectFolded(text, word, StackBuffer, "a short shared string moves to the stack buffer");
    ExpectInt(References(shared), 1, "the shared buffer loses one reference");
    Expect(std::u16string(shared, 10) == word, "the shared buffer is unchanged");
    ExpectInt(allocations, before, "no allocation");

    const std::u16string mixed = u"abcdefghij" + std::u16string(u"KLMNOPQRST") + u"abcdefghij" + u"KLMNOPQRST";
    char16_t* sharedLong = SharedArray(mixed, 41, 2);
    text = Stored(RefCounted, sharedLong, 40, 41);
    Fold(text);
    ExpectFolded(text, mixed, RefCounted, "a long shared string is copied");
    Expect(text.Array() != sharedLong && text.Capacity() == 182, "the copy gets doReplace's grown capacity");
    ExpectInt(References(sharedLong), 1, "the shared buffer loses one reference");
    Expect(std::u16string(sharedLong, 40) == mixed, "the shared long buffer is unchanged");
    Release(text);

    *(reinterpret_cast<std::int32_t*>(sharedLong) - 1) = 2;
    text = Stored(RefCounted, sharedLong, 40, 41);
    failAllocations = true;
    Fold(text);
    failAllocations = false;
    Expect(text.Flags() == IsBogus && text.Array() == nullptr, "a copy that cannot be allocated leaves the string bogus");
    ExpectInt(References(sharedLong), 1, "the bogus string releases its reference");
    Drop(shared);
    Drop(sharedLong);

    const std::u16string sharps = Repeat(u"ß", 30);
    char16_t* owned = SharedArray(sharps, 31, 1);
    text = Stored(RefCounted, owned, 30, 31);
    const int live = liveAllocations;
    failAllocations = true;
    Fold(text);
    failAllocations = false;
    Expect(text.Flags() == IsBogus && text.Array() == nullptr, "a failed growth leaves the string bogus");
    ExpectInt(liveAllocations, live - 1, "the bogus string frees its last reference");
}

void FoldAliases() {
    std::u16string word = u"ABCDEFGHIJ";
    Text text = Stored(ReadonlyAlias, word.data(), 10, 10);
    int before = allocations;
    Fold(text);
    ExpectFolded(text, u"ABCDEFGHIJ", StackBuffer, "a short read-only alias moves to the stack buffer");
    Expect(word == u"ABCDEFGHIJ", "the aliased text is unchanged");

    std::u16string lower = Repeat(u"abcdefghij", 4);
    text = Stored(ReadonlyAlias, lower.data(), 40, 40);
    Fold(text);
    Expect(text.Flags() == ((40 << 5) | ReadonlyAlias) && text.Array() == lower.data(), "a long alias without changes stays an alias");
    ExpectInt(allocations, before, "no allocation");

    std::u16string mixed = u"abcdefghij" + std::u16string(u"KLMNOPQRST") + u"abcdefghij" + u"KLMNOPQRST";
    const std::u16string mixedCopy = mixed;
    text = Stored(ReadonlyAlias, mixed.data(), 40, 40);
    Fold(text);
    ExpectFolded(text, mixedCopy, RefCounted, "a long read-only alias is copied at the first change");
    Expect(text.Capacity() == 182 && mixed == mixedCopy, "the copy gets doReplace's grown capacity, the alias is unchanged");
    ExpectInt(allocations, before + 1, "one allocation");
    Release(text);

    std::u16string growing = mixedCopy;
    growing[5] = u'ß';
    growing[25] = u'ß';
    const std::u16string growingCopy = growing;
    text = Stored(ReadonlyAlias, growing.data(), 40, 40);
    before = allocations;
    Fold(text);
    ExpectFolded(text, growingCopy, RefCounted, "a long read-only alias that grows");
    Expect(text.Capacity() == 46 && growing == growingCopy, "the copy has allocate's capacity for 42 units");
    ExpectInt(allocations, before + 1, "one allocation");
    Release(text);

    failAllocations = true;
    text = Stored(ReadonlyAlias, mixed.data(), 40, 40);
    Fold(text);
    failAllocations = false;
    Expect(text.Flags() == IsBogus && mixed == mixedCopy, "a copy that cannot be allocated leaves the string bogus");

    std::u16string writable = u"ABCDEFGHIJKLMNOPQRSTUVWXYZABCD";
    text = Stored(WritableAlias, writable.data(), 30, 30);
    before = allocations;
    Fold(text);
    ExpectFolded(text, u"ABCDEFGHIJKLMNOPQRSTUVWXYZABCD", WritableAlias, "a writable alias folds in place");
    Expect(text.Array() == writable.data() && writable == u"abcdefghijklmnopqrstuvwxyzabcd", "the caller's buffer holds the result");
    ExpectInt(allocations, before, "no allocation");

    std::u16string small = Repeat(u"ß", 20);
    text = Stored(WritableAlias, small.data(), 20, 20);
    Fold(text);
    ExpectFolded(text, Repeat(u"ß", 20), RefCounted, "a writable alias that is too small is replaced");
    Expect(text.Array() != small.data() && text.Capacity() == 46, "the new buffer has allocate's capacity for 40 units");
    Expect(small == Repeat(u"s", 20), "the caller's buffer keeps the part that fit");
    ExpectInt(allocations, before + 1, "one allocation");
    Release(text);
}

void FoldUnchanged() {
    Text bogus;
    bogus.Set<std::int16_t>(8, IsBogus);
    const Text bogusCopy = bogus;
    Fold(bogus);
    Expect(std::memcmp(bogus.bytes, bogusCopy.bytes, sizeof(bogus.bytes)) == 0, "a bogus string is unchanged");

    std::u16string open = u"ABC";
    Text opened = Stored(static_cast<std::int16_t>(OpenGetBuffer | WritableAlias), open.data(), 3, 3);
    const Text openedCopy = opened;
    Fold(opened);
    Expect(std::memcmp(opened.bytes, openedCopy.bytes, sizeof(opened.bytes)) == 0 && open == u"ABC", "an open buffer is unchanged");

    Text empty = Stack(u"");
    const Text emptyCopy = empty;
    Fold(empty);
    Expect(std::memcmp(empty.bytes, emptyCopy.bytes, sizeof(empty.bytes)) == 0, "an empty string is unchanged");

    Expect(Rejects([] { _ZN6icu_6813UnicodeString8foldCaseEj_nid_postfix(nullptr, 0); }), "a null string is rejected");
}

bool OnStack(const icu::UnicodeString& host) {
    const auto* buffer = reinterpret_cast<const unsigned char*>(host.getBuffer());
    const auto* object = reinterpret_cast<const unsigned char*>(&host);
    return buffer >= object && buffer < object + sizeof(host);
}

void Matches(const icu::UnicodeString& host, const Text& guest, const char16_t* hostAlias, const char16_t* guestAlias, const char* what) {
    Expect(host.isBogus() == (guest.Flags() == IsBogus), what);
    if (host.isBogus()) return;
    Expect(guest.Value() == std::u16string(host.getBuffer(), static_cast<std::size_t>(host.length())), what);
    const bool stack = OnStack(host);
    Expect(stack == static_cast<bool>(guest.Flags() & StackBuffer), what);
    ExpectInt(stack ? 27 : guest.Capacity(), host.getCapacity(), what);
    Expect((host.getBuffer() == hostAlias) == (guest.Units() == guestAlias), what);
}

void FoldAgainstHost() {
    const std::u16string mixed40 = u"abcdefghij" + std::u16string(u"KLMNOPQRST") + u"abcdefghij" + u"KLMNOPQRST";
    std::u16string growing40 = mixed40;
    growing40[5] = u'\u00DF';
    growing40[25] = u'\u00DF';
    const std::u16string mixed60 = mixed40 + u"abcdefghijKLMNOPQRST";
    std::u16string growing60 = mixed60;
    growing60[3] = u'\u00DF';
    growing60[30] = u'\u00DF';
    growing60[59] = u'\u00DF';
    std::u16string sparse = Repeat(u"ab", 550);
    sparse[0] = u'A';
    sparse[777] = u'X';
    const std::vector<std::u16string> sources = {
        u"HeLLo \u1E9E\U00010400", Repeat(u"\u00DF", 13) + u"A", Repeat(u"\u00DF", 14), u"ABCDEFGHIJKLMNOPQRSTUVWXYZABCD",
        Repeat(u"\u00DF", 30), Repeat(u"abcdefghij", 4), mixed40, growing40, mixed60, growing60, Repeat(u"\u00DF", 120),
        Repeat(u"Aa", 550), sparse, u"\u0130I\u0131", Repeat(u"\u0390", 20), Repeat(u"\uFB03", 10), Repeat(u"\U00010400", 30)};
    const std::uint32_t optionSets[] = {U_FOLD_CASE_DEFAULT, U_FOLD_CASE_EXCLUDE_SPECIAL_I};
    for (const std::uint32_t options : optionSets) {
        for (const std::u16string& source : sources) {
            const auto length = static_cast<std::int32_t>(source.size());
            for (const std::int32_t extra : {0, 1, 40}) {
                icu::UnicodeString host(length + extra, 0, 0);
                host.append(source.data(), length);
                Text guest;
                if (OnStack(host)) {
                    guest = Stack(source);
                } else {
                    guest = Stored(RefCounted, SharedArray(source, host.getCapacity(), 1), length, host.getCapacity());
                }
                host.foldCase(options);
                _ZN6icu_6813UnicodeString8foldCaseEj_nid_postfix(guest.bytes, options);
                Matches(host, guest, nullptr, nullptr, "an owned string folds like the host ICU");
                Release(guest);

                if (extra != 0 || length <= 27) continue;
                icu::UnicodeString original(length, 0, 0);
                original.append(source.data(), length);
                icu::UnicodeString copy(original);
                char16_t* shared = SharedArray(source, original.getCapacity(), 2);
                Text sharing = Stored(RefCounted, shared, length, original.getCapacity());
                copy.foldCase(options);
                _ZN6icu_6813UnicodeString8foldCaseEj_nid_postfix(sharing.bytes, options);
                Matches(copy, sharing, original.getBuffer(), shared, "a shared string folds like the host ICU");
                Expect(std::u16string(original.getBuffer(), static_cast<std::size_t>(length)) == source &&
                           std::u16string(shared, static_cast<std::size_t>(length)) == source,
                       "the other owner keeps its text");
                Release(sharing);
                Drop(shared);
            }

            std::u16string hostAliased = source;
            std::u16string guestAliased = source;
            icu::UnicodeString readonly(false, hostAliased.data(), length);
            Text guestReadonly = Stored(ReadonlyAlias, guestAliased.data(), length, length);
            readonly.foldCase(options);
            _ZN6icu_6813UnicodeString8foldCaseEj_nid_postfix(guestReadonly.bytes, options);
            Matches(readonly, guestReadonly, hostAliased.data(), guestAliased.data(), "a read-only alias folds like the host ICU");
            Expect(hostAliased == source && guestAliased == source, "a read-only alias keeps its text");
            Release(guestReadonly);

            for (const std::int32_t extra : {0, 5}) {
                std::u16string hostBuffer = source + std::u16string(static_cast<std::size_t>(extra), u'#');
                std::u16string guestBuffer = hostBuffer;
                icu::UnicodeString writable(hostBuffer.data(), length, length + extra);
                Text guestWritable = Stored(WritableAlias, guestBuffer.data(), length, length + extra);
                writable.foldCase(options);
                _ZN6icu_6813UnicodeString8foldCaseEj_nid_postfix(guestWritable.bytes, options);
                Matches(writable, guestWritable, hostBuffer.data(), guestBuffer.data(), "a writable alias folds like the host ICU");
                Expect(hostBuffer == guestBuffer, "the caller's buffer holds the same units as with the host ICU");
                Release(guestWritable);
            }
        }
    }
}

std::int8_t Compare(const Text& text, std::int32_t start, std::int32_t length, const char16_t* source, std::int32_t sourceStart,
                    std::int32_t sourceLength, std::uint32_t options) {
    return _ZNK6icu_6813UnicodeString13doCaseCompareEiiPKDsiij_nid_postfix(text.bytes, start, length, source, sourceStart, sourceLength,
                                                                           options);
}

std::int8_t Oracle(const std::u16string& value, std::int32_t start, std::int32_t length, const char16_t* source, std::int32_t sourceStart,
                   std::int32_t sourceLength, std::uint32_t options) {
    const icu::UnicodeString host(value.data(), static_cast<std::int32_t>(value.size()));
    return host.caseCompare(start, length, source, sourceStart, sourceLength, options);
}

void CaseCompare() {
    struct Case {
        std::u16string text;
        std::int32_t start;
        std::int32_t length;
        std::u16string source;
        std::int32_t sourceStart;
        std::int32_t sourceLength;
        std::uint32_t options;
    };
    const std::u16string sharp = u"Straße";
    const std::u16string nul(u"a\0b", 3);
    const std::u16string nulUpper(u"A\0B", 3);
    const std::vector<Case> cases = {
        {u"Hello", 0, 5, u"hELLO", 0, 5, 0},
        {sharp, 0, 6, u"STRASSE", 0, 7, 0},
        {sharp, 0, 6, u"STRASSE", 0, -1, 0},
        {u"abc", 0, 3, u"ABD", 0, 3, 0},
        {u"abd", 0, 3, u"ABC", 0, 3, 0},
        {u"abc", 0, 3, u"ABCD", 0, -1, 0},
        {u"\U00010400x", 0, 3, u"\U00010428X", 0, 3, 0},
        {u"Ａ", 0, 1, u"\U00010400", 0, 2, 0},
        {u"Ａ", 0, 1, u"\U00010400", 0, 2, U_COMPARE_CODE_POINT_ORDER},
        {u"İ", 0, 1, u"i̇", 0, 2, 0},
        {u"İ", 0, 1, u"i̇", 0, 2, U_FOLD_CASE_EXCLUDE_SPECIAL_I},
        {u"I", 0, 1, u"ı", 0, 1, U_FOLD_CASE_EXCLUDE_SPECIAL_I},
        {u"I", 0, 1, u"ı", 0, 1, 0},
        {u"xxHELLOyy", 2, 5, u"__hello__", 2, 5, 0},
        {u"xxHELLOyy", -3, 100, u"XXhelloYY", 0, 9, 0},
        {u"xxHELLOyy", 12, 4, u"", 0, 0, 0},
        {u"xxHELLOyy", 2, -4, u"", 0, -1, 0},
        {u"xxHELLOyy", 4, 3, u"__llo", 2, -1, 0},
        {nul, 0, 3, nulUpper, 0, 3, 0},
        {nul, 0, 3, nulUpper, 0, -1, 0},
        {u"", 0, 0, u"", 0, -1, 0},
        {u"", 0, 0, u"a", 0, 1, 0},
    };
    for (const Case& test : cases) {
        const std::int8_t expected = Oracle(test.text, test.start, test.length, test.source.c_str(), test.sourceStart, test.sourceLength,
                                            test.options);
        const auto length = static_cast<std::int32_t>(test.text.size());
        Text stack = Stack(test.text);
        ExpectInt(Compare(stack, test.start, test.length, test.source.c_str(), test.sourceStart, test.sourceLength, test.options), expected,
                  "doCaseCompare on a stack string");
        char16_t* owned = SharedArray(test.text, length, 1);
        Text heap = Stored(RefCounted, owned, length, length);
        ExpectInt(Compare(heap, test.start, test.length, test.source.c_str(), test.sourceStart, test.sourceLength, test.options), expected,
                  "doCaseCompare on a reference-counted string");
        Drop(owned);
        std::u16string aliased = test.text;
        Text alias = Stored(ReadonlyAlias, aliased.data(), length, length);
        ExpectInt(Compare(alias, test.start, test.length, test.source.c_str(), test.sourceStart, test.sourceLength, test.options), expected,
                  "doCaseCompare on an alias");
    }
    ExpectInt(Oracle(u"abc", 0, 3, u"ABD", 0, 3, 0), -1, "a smaller string compares as -1");
    ExpectInt(Oracle(u"abd", 0, 3, u"ABC", 0, 3, 0), 1, "a greater string compares as 1");

    const std::u16string large = Repeat(u"Ab", 600);
    const std::u16string largeUpper = Repeat(u"AB", 600);
    char16_t* owned = SharedArray(large, 1200, 1);
    Text heap = Stored(RefCounted, owned, 1200, 1200);
    ExpectInt(Compare(heap, 0, 1200, largeUpper.c_str(), 0, -1, 0), 0, "a string longer than 1023 units");
    ExpectInt(Compare(heap, 0, 1200, nullptr, 3, 7, 0), 1, "a null source is an empty string");
    ExpectInt(Oracle(large, 0, 1200, nullptr, 3, 7, 0), 1, "the host treats a null source as empty");

    Text empty = Stack(u"");
    ExpectInt(Compare(empty, 0, 0, nullptr, 0, -1, 0), 0, "an empty string equals a null source");

    icu::UnicodeString host(u"ABCD", 4);
    const char16_t* hostBuffer = host.getTerminatedBuffer();
    char16_t* same = SharedArray(u"ABCD", 4, 1);
    Text self = Stored(RefCounted, same, 4, 4);
    ExpectInt(Compare(self, 1, 3, same, 1, -1, 0), host.caseCompare(1, 3, hostBuffer, 1, -1, 0),
              "the same buffer measures the source from srcChars plus srcStart twice");
    ExpectInt(Compare(self, 1, 3, same, 1, -1, 0), 1, "three units against the two after the doubled offset");
    ExpectInt(Compare(self, 0, 4, same, 0, 4, 0), 0, "the same buffer with the same length");
    ExpectInt(Compare(self, 0, 4, same, 0, 2, 0), 1, "the same buffer with a shorter source");
    ExpectInt(Compare(self, 0, 4, same, 0, 6, 0), -1, "the same buffer with a longer source");
    ExpectInt(host.caseCompare(0, 4, hostBuffer, 0, 6, 0), -1, "the host compares only lengths for the same buffer");
    Text stackSelf = Stack(u"abcd");
    const auto* stackUnits = reinterpret_cast<const char16_t*>(stackSelf.bytes + 10);
    ExpectInt(Compare(stackSelf, 0, 4, stackUnits, 0, 3, 0), 1, "a stack string against its own buffer");

    Text bogus;
    bogus.Set<std::int16_t>(8, IsBogus);
    ExpectInt(Compare(bogus, 0, 0, u"", 0, 0, 0), -1, "a bogus string compares as -1");
    icu::UnicodeString hostBogus;
    hostBogus.setToBogus();
    ExpectInt(hostBogus.caseCompare(0, 0, u"", 0, 0, 0), -1, "the host compares a bogus string as -1");

    Expect(Rejects([&] { Compare(self, 0, 4, u"abcd", 0, -2, 0); }), "a source length below -1 is rejected");
    Expect(Rejects([] { _ZNK6icu_6813UnicodeString13doCaseCompareEiiPKDsiij_nid_postfix(nullptr, 0, 0, u"", 0, 0, 0); }),
           "a null string is rejected");
    Text broken = Stored(RefCounted, nullptr, 4, 4);
    Expect(Rejects([&] { Compare(broken, 0, 4, u"abcd", 0, 4, 0); }), "an unreadable array is rejected");
    Drop(same);
    Drop(owned);
}

}

int main() {
    std::int32_t status = Success;
    u_setMemoryFunctions_nid_postfix(nullptr, HostAllocate, HostReallocate, HostRelease, &status);
    Expect(status == Success, "u_setMemoryFunctions");
    FoldStack();
    FoldOwned();
    FoldShared();
    FoldAliases();
    FoldUnchanged();
    FoldAgainstHost();
    CaseCompare();
    ExpectInt(liveAllocations, 0, "every block from uprv_malloc is released");
    std::puts("guest ICU UnicodeString case tests passed");
}
