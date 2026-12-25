#include "prx/libSceIcu/Normalizer2ImplSpans.hpp"
#include "prx/libc/include/General.hpp"
#include "normalizer2impl.h"
#include "unicode/ucptrie.h"
#include "unicode/utf16.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

template <typename Tag, typename Tag::Type Member>
struct Expose {
    friend typename Tag::Type Get(Tag) {
        return Member;
    }
};

struct CompBoundaryBefore16 {
    using Type = UBool (icu::Normalizer2Impl::*)(const char16_t*, const char16_t*) const;
    friend Type Get(CompBoundaryBefore16);
};

struct CompBoundaryBefore8 {
    using Type = UBool (icu::Normalizer2Impl::*)(const std::uint8_t*, const std::uint8_t*) const;
    friend Type Get(CompBoundaryBefore8);
};

struct CompBoundaryAfter16 {
    using Type = UBool (icu::Normalizer2Impl::*)(const char16_t*, const char16_t*, UBool) const;
    friend Type Get(CompBoundaryAfter16);
};

struct CompBoundaryAfter8 {
    using Type = UBool (icu::Normalizer2Impl::*)(const std::uint8_t*, const std::uint8_t*, UBool) const;
    friend Type Get(CompBoundaryAfter8);
};

struct PreviousTrailCC16 {
    using Type = std::uint8_t (icu::Normalizer2Impl::*)(const char16_t*, const char16_t*) const;
    friend Type Get(PreviousTrailCC16);
};

struct PreviousTrailCC8 {
    using Type = std::uint8_t (icu::Normalizer2Impl::*)(const std::uint8_t*, const std::uint8_t*) const;
    friend Type Get(PreviousTrailCC8);
};

struct PreviousCompBoundary {
    using Type = const char16_t* (icu::Normalizer2Impl::*)(const char16_t*, const char16_t*, UBool) const;
    friend Type Get(PreviousCompBoundary);
};

struct NextCompBoundary {
    using Type = const char16_t* (icu::Normalizer2Impl::*)(const char16_t*, const char16_t*, UBool) const;
    friend Type Get(NextCompBoundary);
};

struct PreviousFCDBoundary {
    using Type = const char16_t* (icu::Normalizer2Impl::*)(const char16_t*, const char16_t*) const;
    friend Type Get(PreviousFCDBoundary);
};

struct NextFCDBoundary {
    using Type = const char16_t* (icu::Normalizer2Impl::*)(const char16_t*, const char16_t*) const;
    friend Type Get(NextFCDBoundary);
};

struct NormTrie {
    using Type = const UCPTrie* icu::Normalizer2Impl::*;
    friend Type Get(NormTrie);
};

template struct Expose<CompBoundaryBefore16, &icu::Normalizer2Impl::hasCompBoundaryBefore>;
template struct Expose<CompBoundaryBefore8, &icu::Normalizer2Impl::hasCompBoundaryBefore>;
template struct Expose<CompBoundaryAfter16, &icu::Normalizer2Impl::hasCompBoundaryAfter>;
template struct Expose<CompBoundaryAfter8, &icu::Normalizer2Impl::hasCompBoundaryAfter>;
template struct Expose<PreviousTrailCC16, &icu::Normalizer2Impl::getPreviousTrailCC>;
template struct Expose<PreviousTrailCC8, &icu::Normalizer2Impl::getPreviousTrailCC>;
template struct Expose<PreviousCompBoundary, &icu::Normalizer2Impl::findPreviousCompBoundary>;
template struct Expose<NextCompBoundary, &icu::Normalizer2Impl::findNextCompBoundary>;
template struct Expose<PreviousFCDBoundary, &icu::Normalizer2Impl::findPreviousFCDBoundary>;
template struct Expose<NextFCDBoundary, &icu::Normalizer2Impl::findNextFCDBoundary>;
template struct Expose<NormTrie, &icu::Normalizer2Impl::normTrie>;

constexpr std::size_t PreviousCodePointWindow = 8;
constexpr std::size_t NextCodePointWindow = 4;
constexpr std::size_t PageSize = 0x1000;

[[noreturn]] void Invalid(const char* caller, const char* what) {
    throw std::invalid_argument(std::string(caller) + ": " + what);
}

const icu::Normalizer2Impl& Native(const Icu::Normalizer2Impl* impl, const char* caller) {
    if (!impl) Invalid(caller, "null normalizer data");
    return *reinterpret_cast<const icu::Normalizer2Impl*>(impl);
}

template <typename T>
std::uintptr_t Address(const T* pointer) {
    return reinterpret_cast<std::uintptr_t>(pointer);
}

template <typename T>
bool Before(const T* left, const T* right) {
    return Address(left) < Address(right);
}

template <typename T>
std::size_t Length(const T* first, const T* last, const char* caller) {
    if (Before(last, first)) Invalid(caller, "text range ends before it starts");
    const std::uintptr_t bytes = Address(last) - Address(first);
    if (bytes % sizeof(T) != 0) Invalid(caller, "misaligned text range");
    return bytes / sizeof(T);
}

template <typename T>
class Text {
public:
    Text(const T* first, std::size_t count, const char* caller) : origin(first), units(std::max<std::size_t>(count, 1)), size(count) {
        if (count != 0 && !GuestCopyIn_nid_no_patch(units.data(), first, count * sizeof(T))) Invalid(caller, "unreadable text");
    }

    Text(const T* first, std::vector<T> copied) : origin(first), units(std::move(copied)), size(units.size()) {}

    const T* Begin() const {
        return units.data();
    }

    const T* End() const {
        return units.data() + size;
    }

    const T* Guest(const T* host) const {
        return origin + (host - units.data());
    }

private:
    const T* origin;
    std::vector<T> units;
    std::size_t size;
};

template <typename T>
Text<T> Range(const T* first, const T* last, const char* caller) {
    return Text<T>(first, Length(first, last, caller), caller);
}

template <typename T>
Text<T> Head(const T* first, const T* last, const char* caller) {
    return Text<T>(first, std::min(Length(first, last, caller), NextCodePointWindow), caller);
}

template <typename T>
Text<T> Tail(const T* first, const T* last, const char* caller) {
    const std::size_t count = std::min(Length(first, last, caller), PreviousCodePointWindow);
    return Text<T>(last - count, count, caller);
}

Text<char16_t> Terminated(const char16_t* first, const char* caller) {
    std::vector<char16_t> units;
    for (;;) {
        const std::uintptr_t address = Address(first + units.size());
        const std::size_t count = std::max<std::size_t>((PageSize - address % PageSize) / sizeof(char16_t), 1);
        const std::size_t offset = units.size();
        units.resize(offset + count);
        if (!GuestCopyIn_nid_no_patch(units.data() + offset, first + offset, count * sizeof(char16_t))) Invalid(caller, "unreadable text");
        const auto end = std::find(units.begin() + static_cast<std::ptrdiff_t>(offset), units.end(), u'\0');
        if (end != units.end()) {
            units.erase(end + 1, units.end());
            return Text<char16_t>(first, std::move(units));
        }
    }
}

std::size_t UnitsToPageEnd(const char16_t* first) {
    return std::max<std::size_t>((PageSize - Address(first) % PageSize) / sizeof(char16_t), 1);
}

std::size_t UnitsFromPageStart(const char16_t* last) {
    return std::max<std::size_t>(((Address(last) - 1) % PageSize + 1) / sizeof(char16_t), 1);
}

void CopyUnits(std::vector<char16_t>& units, const char16_t* first, std::size_t count, const char* caller) {
    units.resize(count);
    if (count != 0 && !GuestCopyIn_nid_no_patch(units.data(), first, count * sizeof(char16_t))) Invalid(caller, "unreadable text");
}

std::uint16_t FirstNorm16(const icu::Normalizer2Impl& native, const char16_t* first, const char16_t* last) {
    const UCPTrie* trie = native.*Get(NormTrie{});
    UChar32 c = 0;
    std::uint16_t norm16 = 0;
    UCPTRIE_FAST_U16_NEXT(trie, UCPTRIE_16, first, last, c, norm16);
    return norm16;
}

std::uint16_t LastNorm16(const icu::Normalizer2Impl& native, const char16_t* first, const char16_t* last) {
    const UCPTrie* trie = native.*Get(NormTrie{});
    UChar32 c = 0;
    std::uint16_t norm16 = 0;
    UCPTRIE_FAST_U16_PREV(trie, UCPTRIE_16, first, last, c, norm16);
    return norm16;
}

template <typename TSearch, typename TBoundary>
const char16_t* SearchForward(const char16_t* position, const char16_t* limit, const char* caller, TSearch search,
                              TBoundary boundaryAtEnd) {
    const std::size_t total = limit ? Length(position, limit, caller) : std::numeric_limits<std::size_t>::max();
    if (total == 0) return position;
    std::vector<char16_t> units;
    std::size_t from = 0;
    std::size_t read = 0;
    for (;;) {
        const std::size_t end = read + std::min(total - read, UnitsToPageEnd(position + read));
        CopyUnits(units, position + from, end - from, caller);
        std::size_t last = end;
        bool complete = end == total;
        if (!limit) {
            const auto terminator = std::find(units.begin() + static_cast<std::ptrdiff_t>(read - from), units.end(), u'\0');
            if (terminator != units.end()) {
                last = from + static_cast<std::size_t>(terminator - units.begin()) + 1;
                complete = true;
            }
        }
        if (!complete && U16_IS_LEAD(units[last - from - 1])) --last;
        read = end;
        if (last == from) continue;
        const char16_t* begin = units.data();
        const char16_t* stop = begin + (last - from);
        const char16_t* found = search(begin, stop);
        if (complete || found != stop || boundaryAtEnd(begin, stop)) return position + from + (found - begin);
        const bool pair = last - from >= 2 && U16_IS_TRAIL(units[last - from - 1]) && U16_IS_LEAD(units[last - from - 2]);
        from = last - (pair ? 2 : 1);
    }
}

template <typename TSearch, typename TBoundary>
const char16_t* SearchBackward(const char16_t* start, const char16_t* position, const char* caller, TSearch search,
                               TBoundary boundaryAtStart) {
    const std::size_t total = Length(start, position, caller);
    if (total == 0) return position;
    std::vector<char16_t> units;
    std::size_t to = 0;
    std::size_t read = 0;
    for (;;) {
        const std::size_t reach = read + std::min(total - read, UnitsFromPageStart(position - read));
        CopyUnits(units, position - reach, reach - to, caller);
        const bool complete = reach == total;
        const std::size_t first = !complete && U16_IS_TRAIL(units[0]) ? 1 : 0;
        read = reach;
        if (first == units.size()) continue;
        const char16_t* begin = units.data();
        const char16_t* found = search(begin + first, begin + units.size());
        if (complete || found != begin + first || boundaryAtStart(begin + first, begin + units.size())) {
            return position - reach + (found - begin);
        }
        const bool pair = units.size() - first >= 2 && U16_IS_LEAD(units[first]) && U16_IS_TRAIL(units[first + 1]);
        to = reach - first - (pair ? 2 : 1);
    }
}

template <typename T>
const T* ReadPointer(const T* const* guest, const char* caller) {
    if (!guest) Invalid(caller, "null text pointer");
    const T* value = nullptr;
    if (!GuestCopyIn_nid_no_patch(&value, guest, sizeof(value))) Invalid(caller, "unreadable text pointer");
    if (!value) Invalid(caller, "null text");
    return value;
}

template <typename T>
void WritePointer(const T** guest, const T* value, const char* caller) {
    if (!GuestCopyOut_nid_no_patch(guest, &value, sizeof(value))) Invalid(caller, "unwritable text pointer");
}

char16_t ReadUnit(const char16_t* guest, const char* caller) {
    char16_t unit = 0;
    if (!GuestCopyIn_nid_no_patch(&unit, guest, sizeof(unit))) Invalid(caller, "unreadable text");
    return unit;
}

}

extern "C" {

const char16_t* APS5_VABI _ZNK6icu_6815Normalizer2Impl17composeQuickCheckEPKDsS2_aP25UNormalizationCheckResult_nid_postfix(
    const Icu::Normalizer2Impl* impl, const char16_t* source, const char16_t* limit, std::int8_t onlyContiguous,
    std::int32_t* result) {
    const auto& native = Native(impl, __func__);
    const Text<char16_t> text = limit ? Range(source, limit, __func__) : Terminated(source, __func__);
    UNormalizationCheckResult check = UNORM_YES;
    const char16_t* end = native.composeQuickCheck(text.Begin(), limit ? text.End() : nullptr, onlyContiguous != 0,
                                                   result ? &check : nullptr);
    if (result && check != UNORM_YES) {
        const auto value = static_cast<std::int32_t>(check);
        if (!GuestCopyOut_nid_no_patch(result, &value, sizeof(value))) Invalid(__func__, "unwritable check result");
    }
    return text.Guest(end);
}

const char16_t* APS5_VABI _ZNK6icu_6815Normalizer2Impl20findNextCompBoundaryEPKDsS2_a_nid_postfix(const Icu::Normalizer2Impl* impl,
                                                                                                const char16_t* position,
                                                                                                const char16_t* limit,
                                                                                                std::int8_t onlyContiguous) {
    const auto& native = Native(impl, __func__);
    if (position == limit) return position;
    return SearchForward(
        position, limit, __func__,
        [&](const char16_t* first, const char16_t* last) { return (native.*Get(NextCompBoundary{}))(first, last, onlyContiguous != 0); },
        [&](const char16_t* first, const char16_t* last) { return (native.*Get(CompBoundaryAfter16{}))(first, last, onlyContiguous != 0) != 0; });
}

const char16_t* APS5_VABI _ZNK6icu_6815Normalizer2Impl19findNextFCDBoundaryEPKDsS2__nid_postfix(const Icu::Normalizer2Impl* impl,
                                                                                               const char16_t* position,
                                                                                               const char16_t* limit) {
    const auto& native = Native(impl, __func__);
    if (!Before(position, limit)) return position;
    return SearchForward(
        position, limit, __func__, [&](const char16_t* first, const char16_t* last) { return (native.*Get(NextFCDBoundary{}))(first, last); },
        [&](const char16_t* first, const char16_t* last) { return native.norm16HasDecompBoundaryAfter(LastNorm16(native, first, last)) != 0; });
}

const char16_t* APS5_VABI _ZNK6icu_6815Normalizer2Impl24findPreviousCompBoundaryEPKDsS2_a_nid_postfix(const Icu::Normalizer2Impl* impl,
                                                                                                    const char16_t* start,
                                                                                                    const char16_t* position,
                                                                                                    std::int8_t onlyContiguous) {
    const auto& native = Native(impl, __func__);
    return SearchBackward(
        start, position, __func__,
        [&](const char16_t* first, const char16_t* last) { return (native.*Get(PreviousCompBoundary{}))(first, last, onlyContiguous != 0); },
        [&](const char16_t* first, const char16_t* last) { return (native.*Get(CompBoundaryBefore16{}))(first, last) != 0; });
}

const char16_t* APS5_VABI _ZNK6icu_6815Normalizer2Impl23findPreviousFCDBoundaryEPKDsS2__nid_postfix(const Icu::Normalizer2Impl* impl,
                                                                                                   const char16_t* start,
                                                                                                   const char16_t* position) {
    const auto& native = Native(impl, __func__);
    if (!Before(start, position)) return position;
    return SearchBackward(
        start, position, __func__, [&](const char16_t* first, const char16_t* last) { return (native.*Get(PreviousFCDBoundary{}))(first, last); },
        [&](const char16_t* first, const char16_t* last) { return native.norm16HasDecompBoundaryBefore(FirstNorm16(native, first, last)) != 0; });
}

std::uint8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl18getPreviousTrailCCEPKDsS2__nid_postfix(const Icu::Normalizer2Impl* impl,
                                                                                          const char16_t* start,
                                                                                          const char16_t* position) {
    const auto& native = Native(impl, __func__);
    const auto text = Tail(start, position, __func__);
    return (native.*Get(PreviousTrailCC16{}))(text.Begin(), text.End());
}

std::uint8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl18getPreviousTrailCCEPKhS2__nid_postfix(const Icu::Normalizer2Impl* impl,
                                                                                         const std::uint8_t* start,
                                                                                         const std::uint8_t* position) {
    const auto& native = Native(impl, __func__);
    const auto text = Tail(start, position, __func__);
    return (native.*Get(PreviousTrailCC8{}))(text.Begin(), text.End());
}

std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl20hasCompBoundaryAfterEPKDsS2_a_nid_postfix(const Icu::Normalizer2Impl* impl,
                                                                                            const char16_t* start,
                                                                                            const char16_t* position,
                                                                                            std::int8_t onlyContiguous) {
    const auto& native = Native(impl, __func__);
    const auto text = Tail(start, position, __func__);
    return static_cast<std::int8_t>((native.*Get(CompBoundaryAfter16{}))(text.Begin(), text.End(), onlyContiguous != 0));
}

std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl20hasCompBoundaryAfterEPKhS2_a_nid_postfix(const Icu::Normalizer2Impl* impl,
                                                                                           const std::uint8_t* start,
                                                                                           const std::uint8_t* position,
                                                                                           std::int8_t onlyContiguous) {
    const auto& native = Native(impl, __func__);
    const auto text = Tail(start, position, __func__);
    return static_cast<std::int8_t>((native.*Get(CompBoundaryAfter8{}))(text.Begin(), text.End(), onlyContiguous != 0));
}

std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl21hasCompBoundaryBeforeEPKDsS2__nid_postfix(const Icu::Normalizer2Impl* impl,
                                                                                             const char16_t* source,
                                                                                             const char16_t* limit) {
    const auto& native = Native(impl, __func__);
    if (source && !limit) {
        char16_t units[2] = {ReadUnit(source, __func__), 0};
        const std::size_t count = U16_IS_LEAD(units[0]) ? 2 : 1;
        if (count == 2) units[1] = ReadUnit(source + 1, __func__);
        return static_cast<std::int8_t>((native.*Get(CompBoundaryBefore16{}))(units, units + count));
    }
    const auto text = Head(source, limit, __func__);
    return static_cast<std::int8_t>((native.*Get(CompBoundaryBefore16{}))(text.Begin(), text.End()));
}

std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl21hasCompBoundaryBeforeEPKhS2__nid_postfix(const Icu::Normalizer2Impl* impl,
                                                                                            const std::uint8_t* source,
                                                                                            const std::uint8_t* limit) {
    const auto& native = Native(impl, __func__);
    const auto text = Head(source, limit, __func__);
    return static_cast<std::int8_t>((native.*Get(CompBoundaryBefore8{}))(text.Begin(), text.End()));
}

std::uint16_t APS5_VABI _ZNK6icu_6815Normalizer2Impl9nextFCD16ERPKDsS2__nid_postfix(const Icu::Normalizer2Impl* impl,
                                                                                  const char16_t** cursor, const char16_t* limit) {
    const auto& native = Native(impl, __func__);
    const char16_t* position = ReadPointer(cursor, __func__);
    char16_t units[2] = {ReadUnit(position, __func__), 0};
    std::size_t count = 1;
    if (U16_IS_LEAD(units[0]) && native.singleLeadMightHaveNonZeroFCD16(units[0]) && Address(position + 1) != Address(limit)) {
        units[1] = ReadUnit(position + 1, __func__);
        count = 2;
    }
    const char16_t* host = units;
    const std::uint16_t value = native.nextFCD16(host, units + count);
    WritePointer(cursor, position + (host - units), __func__);
    return value;
}

std::uint16_t APS5_VABI _ZNK6icu_6815Normalizer2Impl13previousFCD16EPKDsRS2__nid_postfix(const Icu::Normalizer2Impl* impl,
                                                                                       const char16_t* start,
                                                                                       const char16_t** cursor) {
    const auto& native = Native(impl, __func__);
    const char16_t* position = ReadPointer(cursor, __func__);
    if (!Before(start, position)) Invalid(__func__, "cursor is not after the start");
    char16_t units[2] = {0, ReadUnit(position - 1, __func__)};
    std::size_t count = 1;
    if (U16_IS_TRAIL(units[1]) && Before(start, position - 1)) {
        units[0] = ReadUnit(position - 2, __func__);
        count = 2;
    }
    const char16_t* host = units + 2;
    const std::uint16_t value = native.previousFCD16(units + 2 - count, host);
    WritePointer(cursor, position - (units + 2 - host), __func__);
    return value;
}

}
