// Derived from Microsoft C++ Standard Library (stl/inc/xlocmon)
// https://github.com/microsoft/STL/blob/219514876ea86491de191ceaa88632616bbc0f19/stl/inc/xlocmon
//
// Copyright (c) Microsoft Corporation.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libSceLibcInternal/include/PendingExports.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/SonyCrt.hpp"
#include "SceTypes.hpp"
#include <cerrno>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <type_traits>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <mach/mach_vm.h>
#else
#include <fstream>
#endif

extern "C" {
extern std::uint64_t _ZNSt5ctypeIcE2idE_nid_postfix;
extern std::uint64_t _ZNSt5ctypeIwE2idE_nid_postfix;
}

namespace {

constexpr std::int32_t IosEofBit = 0x1;
constexpr std::int32_t IosFailBit = 0x2;
constexpr std::int32_t IosLeft = 0x2;
constexpr std::int32_t IosInternal = 0x8;
constexpr std::int32_t IosAdjustField = 0xe;
constexpr std::int32_t IosShowBase = 0x80;
constexpr short MoneySpaceMask = 0x44;
constexpr char MoneyAtoms[] = "0123456789-";
constexpr std::size_t MoneyAtomCount = sizeof(MoneyAtoms) - 1;
constexpr std::size_t MoneyMinusAtom = 10;

template<typename TChar>
using Text = std::basic_string<TChar>;

template<typename TChar>
constexpr std::size_t InlineCapacity = sizeof(GuestLocale::String::buffer) / sizeof(TChar) - 1;

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() { errno = saved; }
};

struct GuestWriteScope {
    ErrnoGuard savedErrno;
    GuestArena::HostWrite write;
    bool ok = false;

    GuestWriteScope(void* address, std::size_t size) : write(address, size) {
        ok = address != nullptr && write.Open() && GuestWritable_nid_no_patch(address, size);
    }
};

template<typename T>
bool CopyIn(const void* source, T& out) {
    if (source == nullptr) return false;
    const ErrnoGuard savedErrno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, sizeof(T));
    return GuestReadable_nid_no_patch(source, sizeof(T)) &&
        GuestCopyIn_nid_no_patch(&out, source, sizeof(T));
}

template<typename T>
bool CopyOut(void* destination, const T& value) {
    const GuestWriteScope scope(destination, sizeof(T));
    return scope.ok && GuestCopyOut_nid_no_patch(destination, &value, sizeof(T));
}

bool CopyBytesOut(void* destination, const void* source, std::size_t bytes) {
    const GuestWriteScope scope(destination, bytes);
    return scope.ok && GuestCopyOut_nid_no_patch(destination, source, bytes);
}

template<typename TChar>
bool ReadText(const GuestLocale::String* source, Text<TChar>& text) {
    GuestLocale::String copy{};
    if (!CopyIn(source, copy) || copy.size > SIZE_MAX / sizeof(TChar)) return false;
    const void* data = copy.capacity > InlineCapacity<TChar> ? static_cast<const void*>(copy.pointer) : static_cast<const void*>(source->buffer);
    const std::size_t bytes = copy.size * sizeof(TChar);
    if (bytes == 0) {
        text.clear();
        return true;
    }
    {
        const ErrnoGuard savedErrno;
        GuestArena::GuestArenaPrepareHostRead_nid_no_patch(data, bytes);
        if (!GuestReadable_nid_no_patch(data, bytes)) return false;
    }
    text.resize(copy.size);
    return GuestCopyIn_nid_no_patch(text.data(), data, bytes);
}

bool IsExecutableAddress(const void* address) {
    if (address == nullptr) return false;
    const ErrnoGuard savedErrno;
#ifdef _WIN32
    MEMORY_BASIC_INFORMATION info{};
    if (VirtualQuery(address, &info, sizeof(info)) != sizeof(info)) return false;
    if (info.State != MEM_COMMIT) return false;
    if ((info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) return false;
    const DWORD protect = info.Protect & 0xffU;
    return protect == PAGE_EXECUTE || protect == PAGE_EXECUTE_READ ||
        protect == PAGE_EXECUTE_READWRITE || protect == PAGE_EXECUTE_WRITECOPY;
#elif defined(__APPLE__)
    const mach_vm_address_t query = reinterpret_cast<mach_vm_address_t>(address);
    mach_vm_address_t region = query;
    mach_vm_size_t size = 0;
    vm_region_basic_info_data_64_t info{};
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;
    if (mach_vm_region(mach_task_self(), &region, &size, VM_REGION_BASIC_INFO_64,
            reinterpret_cast<vm_region_info_t>(&info), &count, &object) != KERN_SUCCESS) {
        return false;
    }
    if (object != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), object);
    return query >= region && (query - region) < size && (info.protection & VM_PROT_EXECUTE) != 0;
#else
    const std::uintptr_t target = reinterpret_cast<std::uintptr_t>(address);
    std::ifstream maps("/proc/self/maps");
    std::string line;
    while (std::getline(maps, line)) {
        const std::size_t dash = line.find('-');
        const std::size_t space = line.find(' ');
        if (dash == std::string::npos || space == std::string::npos || space <= dash + 1) continue;
        char* endFirst = nullptr;
        char* endSecond = nullptr;
        const unsigned long long start = std::strtoull(line.c_str(), &endFirst, 16);
        const unsigned long long end = std::strtoull(line.c_str() + dash + 1, &endSecond, 16);
        if (endFirst != line.c_str() + dash || endSecond != line.c_str() + space) continue;
        if (target < start || target >= end) continue;
        return space + 3 < line.size() && line[space + 3] == 'x';
    }
    return false;
#endif
}

struct InputStreambufVtable {
    const void* reserved[7];
    int (APS5_VABI *underflow)(GuestLocale::Streambuf* self);
    int (APS5_VABI *uflow)(GuestLocale::Streambuf* self);
};

static_assert(offsetof(InputStreambufVtable, underflow) == 0x38);
static_assert(offsetof(InputStreambufVtable, uflow) == 0x40);

template<typename TChar>
struct InputIteratorState {
    GuestLocale::Streambuf* buffer;
    bool got;
    TChar value;
};

static_assert(sizeof(InputIteratorState<char>) == sizeof(GuestLocale::InputIterator));
static_assert(sizeof(InputIteratorState<std::uint16_t>) == sizeof(GuestLocale::InputIterator));
static_assert(offsetof(InputIteratorState<char>, value) == 0x9);
static_assert(offsetof(InputIteratorState<std::uint16_t>, value) == 0xa);

template<typename TChar>
InputIteratorState<TChar> FromGuestIterator(GuestLocale::InputIterator iterator) {
    InputIteratorState<TChar> state{};
    std::memcpy(&state, &iterator, sizeof(state));
    return state;
}

template<typename TChar>
GuestLocale::InputIterator ToGuestIterator(InputIteratorState<TChar> state) {
    GuestLocale::InputIterator iterator{};
    std::memcpy(&iterator, &state, sizeof(iterator));
    return iterator;
}

InputStreambufVtable ReadStreambufVtable(const GuestLocale::Streambuf* buffer, const char* caller) {
    GuestLocale::Streambuf sbCopy{};
    if (!CopyIn(buffer, sbCopy) || sbCopy.vtable == nullptr) GuestFault_nid_no_patch(caller);
    InputStreambufVtable vtable{};
    if (!CopyIn(sbCopy.vtable, vtable)) GuestFault_nid_no_patch(caller);
    return vtable;
}

bool TryGetBufferedSlots(GuestLocale::Streambuf* buffer, std::size_t elementSize, char**& nextSlot, char*& nextPtr, const char* caller) {
    GuestLocale::Streambuf sbCopy{};
    if (!CopyIn(buffer, sbCopy)) GuestFault_nid_no_patch(caller);
    nextSlot = static_cast<char**>(const_cast<void*>(sbCopy.reserved[6]));
    auto* endSlot = static_cast<char**>(const_cast<void*>(sbCopy.reservedCounts[2]));
    if (nextSlot == nullptr || endSlot == nullptr) return false;
    char* next = nullptr;
    char* end = nullptr;
    if (!CopyIn(nextSlot, next) || !CopyIn(endSlot, end)) GuestFault_nid_no_patch(caller);
    if (next == nullptr || end == nullptr) return false;
    const auto available = static_cast<std::intptr_t>(reinterpret_cast<std::uintptr_t>(end) - reinterpret_cast<std::uintptr_t>(next));
    if (available < static_cast<std::intptr_t>(elementSize)) return false;
    nextPtr = next;
    return true;
}

template<typename TChar>
TChar Peek(InputIteratorState<TChar>& in, const char* caller) {
    if (in.got) return in.value;
    if (in.buffer != nullptr) {
        char** nextSlot = nullptr;
        char* nextPtr = nullptr;
        if (TryGetBufferedSlots(in.buffer, sizeof(TChar), nextSlot, nextPtr, caller)) {
            TChar element = 0;
            if (!CopyIn(nextPtr, element)) GuestFault_nid_no_patch(caller);
            in.value = element;
        } else {
            const InputStreambufVtable vtable = ReadStreambufVtable(in.buffer, caller);
            if (vtable.underflow == nullptr || !IsExecutableAddress(reinterpret_cast<const void*>(vtable.underflow))) {
                GuestFault_nid_no_patch(caller);
            }
            const int ch = vtable.underflow(in.buffer);
            if (ch == -1) in.buffer = nullptr;
            else in.value = static_cast<TChar>(ch);
        }
    }
    in.got = true;
    return in.value;
}

template<typename TChar>
void Advance(InputIteratorState<TChar>& in, const char* caller) {
    if (in.buffer != nullptr) {
        char** nextSlot = nullptr;
        char* nextPtr = nullptr;
        if (TryGetBufferedSlots(in.buffer, sizeof(TChar), nextSlot, nextPtr, caller)) {
            char* advanced = nextPtr + sizeof(TChar);
            if (!CopyOut(nextSlot, advanced)) GuestFault_nid_no_patch(caller);
            in.got = false;
            return;
        }
        const InputStreambufVtable vtable = ReadStreambufVtable(in.buffer, caller);
        if (vtable.uflow == nullptr || !IsExecutableAddress(reinterpret_cast<const void*>(vtable.uflow))) {
            GuestFault_nid_no_patch(caller);
        }
        if (vtable.uflow(in.buffer) != -1) {
            in.got = false;
            return;
        }
        in.buffer = nullptr;
    }
    in.got = true;
}

template<typename TChar>
bool AtEnd(InputIteratorState<TChar>& first, InputIteratorState<TChar>& last, const char* caller) {
    if (!first.got) Peek(first, caller);
    if (!last.got) Peek(last, caller);
    return (first.buffer == nullptr) == (last.buffer == nullptr);
}

const GuestLocale::Facet* FindCtypeFacet(std::uint64_t id, const GuestLocale::IosBase& streamCopy, GuestLocale::GlobalLocaleHold& hold, const char* caller) {
    if (id == 0 || streamCopy.locale == nullptr) return nullptr;
    GuestLocale::Implementation* localePtr = nullptr;
    if (!CopyIn(streamCopy.locale, localePtr)) GuestFault_nid_no_patch(caller);
    if (localePtr == nullptr) return nullptr;
    GuestLocale::Implementation localeCopy{};
    if (!CopyIn(localePtr, localeCopy)) GuestFault_nid_no_patch(caller);
    if (id < localeCopy.facetCount && localeCopy.facets != nullptr) {
        GuestLocale::Facet* facetPtr = nullptr;
        if (!CopyIn(localeCopy.facets + id, facetPtr)) GuestFault_nid_no_patch(caller);
        if (facetPtr != nullptr) return facetPtr;
    }
    if (localeCopy.transparent) return hold.Find(id);
    return nullptr;
}

template<typename TVtable>
TVtable ReadCtypeVtable(const GuestLocale::Facet* ctype, const char* caller) {
    GuestLocale::Facet facetCopy{};
    if (!CopyIn(ctype, facetCopy) || facetCopy.vtable == nullptr) GuestFault_nid_no_patch(caller);
    TVtable vtable{};
    if (!CopyIn(facetCopy.vtable, vtable)) GuestFault_nid_no_patch(caller);
    return vtable;
}

template<typename TFunction>
TFunction CtypeSlot(const void* slot, const char* caller) {
    TFunction function{};
    std::memcpy(&function, &slot, sizeof(function));
    if (!IsExecutableAddress(reinterpret_cast<const void*>(function))) GuestFault_nid_no_patch(caller);
    return function;
}

template<typename TChar>
struct Ctype;

template<>
struct Ctype<char> {
    const GuestLocale::Facet* facet = nullptr;
    GuestLocale::CtypeVtable vtable{};

    Ctype(const GuestLocale::IosBase& streamCopy, GuestLocale::GlobalLocaleHold& hold, const char* caller)
        : facet(FindCtypeFacet(_ZNSt5ctypeIcE2idE_nid_postfix, streamCopy, hold, caller)) {
        if (facet != nullptr) vtable = ReadCtypeVtable<GuestLocale::CtypeVtable>(facet, caller);
    }

    bool IsSpace(char character, const char* caller) const {
        const std::int16_t* table = nullptr;
        if (facet != nullptr) {
            GuestLocale::CtypeFacet facetCopy{};
            if (!CopyIn(facet, facetCopy)) GuestFault_nid_no_patch(caller);
            table = facetCopy.classification;
        }
        if (table == nullptr) table = _Getpctype_nid_no_patch();
        std::int16_t mask = 0;
        if (!CopyIn(table + static_cast<unsigned char>(character), mask)) GuestFault_nid_no_patch(caller);
        return (mask & MoneySpaceMask) != 0;
    }

    void Widen(const char* text, std::size_t count, char* units, bool single, const char* caller) const {
        if (!single && vtable.widenRange != nullptr) {
            CtypeSlot<decltype(vtable.widenRange)>(reinterpret_cast<const void*>(vtable.widenRange), caller)(facet, text, text + count, units);
            return;
        }
        if (vtable.widen != nullptr) {
            const auto widen = CtypeSlot<decltype(vtable.widen)>(reinterpret_cast<const void*>(vtable.widen), caller);
            for (std::size_t index = 0; index < count; ++index) units[index] = widen(facet, text[index]);
            return;
        }
        if (vtable.widenRange != nullptr) {
            CtypeSlot<decltype(vtable.widenRange)>(reinterpret_cast<const void*>(vtable.widenRange), caller)(facet, text, text + count, units);
            return;
        }
        std::memcpy(units, text, count);
    }
};

template<>
struct Ctype<std::uint16_t> {
    const GuestLocale::Facet* facet = nullptr;
    GuestLocale::WideCtypeVtable vtable{};

    Ctype(const GuestLocale::IosBase& streamCopy, GuestLocale::GlobalLocaleHold& hold, const char* caller)
        : facet(FindCtypeFacet(_ZNSt5ctypeIwE2idE_nid_postfix, streamCopy, hold, caller)) {
        if (facet != nullptr) vtable = ReadCtypeVtable<GuestLocale::WideCtypeVtable>(facet, caller);
    }

    bool IsSpace(std::uint16_t character, const char* caller) const {
        if (facet != nullptr && vtable.classificationMethods[0] != nullptr) {
            using DoIs = bool (APS5_VABI*)(const GuestLocale::Facet*, short, std::uint16_t);
            return CtypeSlot<DoIs>(vtable.classificationMethods[0], caller)(facet, MoneySpaceMask, character);
        }
        const int narrowed = _Wctob_nid_postfix(character);
        return narrowed != -1 && (_Getpctype_nid_no_patch()[static_cast<unsigned char>(narrowed)] & MoneySpaceMask) != 0;
    }

    void Widen(const char* text, std::size_t count, std::uint16_t* units, bool single, const char* caller) const {
        const bool hasSingle = vtable.widenMethods[0] != nullptr;
        if (vtable.widenMethods[1] != nullptr && !(single && hasSingle)) {
            using DoWidenRange = const char* (APS5_VABI*)(const GuestLocale::Facet*, const char*, const char*, std::uint16_t*);
            CtypeSlot<DoWidenRange>(vtable.widenMethods[1], caller)(facet, text, text + count, units);
            return;
        }
        if (hasSingle) {
            using DoWiden = std::uint16_t (APS5_VABI*)(const GuestLocale::Facet*, char);
            const auto widen = CtypeSlot<DoWiden>(vtable.widenMethods[0], caller);
            for (std::size_t index = 0; index < count; ++index) units[index] = widen(facet, text[index]);
            return;
        }
        for (std::size_t index = 0; index < count; ++index) {
            units[index] = static_cast<std::uint16_t>(static_cast<unsigned char>(text[index]));
        }
    }
};

template<typename TChar>
std::size_t FindDigit(const TChar* units, TChar character) {
    for (std::size_t index = 0; index < 10; ++index) {
        if (units[index] == character) return index;
    }
    return 10;
}

template<typename TChar>
Text<TChar> WidenAscii(const char* text) {
    Text<TChar> result;
    if (text == nullptr) return result;
    for (const char* p = text; *p != '\0'; ++p) {
        result.push_back(static_cast<TChar>(static_cast<unsigned char>(*p)));
    }
    return result;
}

GuestLocale::MoneyPattern MakeMoneyPattern(bool international, unsigned sepBySpace, unsigned symbolPrecedes, unsigned signPosition) {
    static constexpr char patterns[] =
        "+v$x" "+v$x" "v$+x" "v+$x" "v$+x"
        "+$vx" "+$vx" "$v+x" "+$vx" "$+vx"
        "+v $" "+v $" "v $+" "v +$" "v $+"
        "+$ v" "+$ v" "$ v+" "+$ v" "$+ v"
        "+xv$" "+ v$" "v$ +" "v+ $" "v$ +"
        "+x$v" "+ $v" "$v +" "+ $v" "$ +v";
    const char* source = international || 2 < sepBySpace || 1 < symbolPrecedes || 4 < signPosition
        ? "$+xv"
        : patterns + signPosition * 4 + symbolPrecedes * 20 + sepBySpace * 40;
    GuestLocale::MoneyPattern pattern{};
    std::memcpy(pattern.field, source, sizeof(pattern.field));
    return pattern;
}

template<typename TChar>
std::string ParseMoneyField(InputIteratorState<TChar>& first, InputIteratorState<TChar>& last, bool international, const GuestLocale::IosBase& streamCopy, TChar (&units)[MoneyAtomCount], const char* caller) {
    GuestLocale::GlobalLocaleHold hold;
    const Ctype<TChar> ctype(streamCopy, hold, caller);
    ctype.Widen(MoneyAtoms, MoneyAtomCount, units, false, caller);

    const SonyLconv* conventions = localeconv_nid_no_patch();
    const auto* chars = reinterpret_cast<const unsigned char*>(conventions->chars);
    const std::string grouping = conventions->monetary[3] != nullptr ? conventions->monetary[3] : "";
    const Text<TChar> currency = WidenAscii<TChar>(conventions->monetary[international ? 1 : 0]);
    const Text<TChar> posSign = 4 < chars[6] ? Text<TChar>{} : WidenAscii<TChar>(conventions->monetary[6]);
    const Text<TChar> negSign = 4 < chars[3] ? WidenAscii<TChar>("-") : WidenAscii<TChar>(conventions->monetary[5]);
    const TChar decimalPoint = conventions->monetary[2] != nullptr ? static_cast<TChar>(static_cast<unsigned char>(conventions->monetary[2][0])) : 0;
    const TChar thousandsSep = conventions->monetary[4] != nullptr ? static_cast<TChar>(static_cast<unsigned char>(conventions->monetary[4][0])) : 0;
    const unsigned char rawFrac = chars[international ? 7 : 0];
    const int fractionDigits = rawFrac < CHAR_MAX ? static_cast<int>(rawFrac) : 0;
    const GuestLocale::MoneyPattern pattern = MakeMoneyPattern(international, chars[2], chars[1], chars[3]);

    Text<TChar> sign;
    bool negative = false;
    std::string value;
    bool bad = false;

    for (std::size_t index = 0; !bad && index < 4; ++index) {
        switch (pattern.field[index]) {
            case '$': {
                Text<TChar> symbol = currency;
                if (!symbol.empty()) {
                    if (((streamCopy.flags & IosShowBase) == 0 && !AtEnd(first, last, caller) && Peek(first, caller) != symbol[0])
                        || (index == 3 && sign.size() <= 1 && (AtEnd(first, last, caller) || Peek(first, caller) != symbol[0]))) {
                        symbol.clear();
                    }
                }
                std::size_t matched = 0;
                while (!AtEnd(first, last, caller) && matched != symbol.size() && Peek(first, caller) == symbol[matched]) {
                    ++matched;
                    Advance(first, caller);
                }
                bad = matched != symbol.size();
                break;
            }
            case '+': {
                if (AtEnd(first, last, caller)) break;
                const TChar ch = Peek(first, caller);
                if (!posSign.empty() && posSign[0] == ch) {
                    Advance(first, caller);
                    sign = posSign;
                } else if (!negSign.empty() && negSign[0] == ch) {
                    Advance(first, caller);
                    sign = negSign;
                    negative = true;
                } else if (!posSign.empty() && negSign.empty()) {
                    negative = true;
                }
                break;
            }
            case 'v': {
                const TChar separator = grouping.empty() ? 0 : thousandsSep;
                if (separator == 0 || static_cast<unsigned char>(grouping[0]) >= CHAR_MAX) {
                    while (!AtEnd(first, last, caller)) {
                        const std::size_t digit = FindDigit(units, Peek(first, caller));
                        if (digit >= 10) break;
                        value += MoneyAtoms[digit];
                        Advance(first, caller);
                    }
                } else {
                    std::string groups(1, '\0');
                    std::size_t group = 0;
                    while (!AtEnd(first, last, caller)) {
                        const TChar ch = Peek(first, caller);
                        const std::size_t digit = FindDigit(units, ch);
                        if (digit < 10) {
                            value += MoneyAtoms[digit];
                            if (groups[group] != CHAR_MAX) ++groups[group];
                        } else if (groups[group] == '\0' || ch != separator) {
                            break;
                        } else {
                            groups.push_back('\0');
                            ++group;
                        }
                        Advance(first, caller);
                    }
                    if (group != 0) {
                        if (static_cast<signed char>(groups[group]) > 0) ++group;
                        else bad = true;
                    }
                    for (const char* size = grouping.c_str(); !bad && group > 0;) {
                        if (*size == CHAR_MAX) break;
                        if ((--group > 0 && *size != groups[group])
                            || (group == 0 && static_cast<signed char>(*size) < static_cast<signed char>(groups[group]))) {
                            bad = true;
                        } else if (static_cast<signed char>(size[1]) > 0) {
                            ++size;
                        }
                    }
                    if (bad) break;
                }
                int seen = 0;
                if (decimalPoint != 0 && !AtEnd(first, last, caller) && Peek(first, caller) == decimalPoint) {
                    for (;;) {
                        Advance(first, caller);
                        if (AtEnd(first, last, caller) || seen >= fractionDigits) break;
                        const std::size_t digit = FindDigit(units, Peek(first, caller));
                        if (digit >= 10) break;
                        value += MoneyAtoms[digit];
                        ++seen;
                    }
                    if (seen < fractionDigits) bad = true;
                }
                if (value.empty()) bad = true;
                else {
                    for (; seen < fractionDigits; ++seen) value += '0';
                }
                break;
            }
            case ' ':
            case 'x': {
                if (index == 3) break;
                bool seen = false;
                while (!AtEnd(first, last, caller) && ctype.IsSpace(Peek(first, caller), caller)) {
                    Advance(first, caller);
                    seen = true;
                }
                if (pattern.field[index] == ' ' && !seen) bad = true;
                break;
            }
            default:
                break;
        }
    }

    if (!bad && sign.size() > 1) {
        std::size_t matched = 1;
        while (!AtEnd(first, last, caller) && Peek(first, caller) == sign[matched]) {
            Advance(first, caller);
            if (++matched == sign.size()) break;
        }
        bad = matched != sign.size();
    }

    if (bad) value.clear();
    else if (negative) value.insert(0, 1, '-');
    return value;
}

template<typename TChar>
Text<TChar> WidenStreamText(const GuestLocale::IosBase& streamCopy, const char* text, std::size_t count, bool single, const char* caller) {
    GuestLocale::GlobalLocaleHold hold;
    const Ctype<TChar> ctype(streamCopy, hold, caller);
    Text<TChar> units(count, 0);
    ctype.Widen(text, count, units.data(), single, caller);
    return units;
}

GuestLocale::IosBase ReadOutputStream(GuestLocale::IosBase* stream, const char* caller) {
    GuestLocale::IosBase streamCopy{};
    if (!CopyIn(stream, streamCopy)) GuestFault_nid_no_patch(caller);
    const GuestWriteScope widthWrite(&stream->width, sizeof(stream->width));
    if (!widthWrite.ok) GuestFault_nid_no_patch(caller);
    return streamCopy;
}

template<typename TChar>
void Put(GuestLocale::OutputIterator& out, TChar element, const char* caller) {
    if (out.buffer == nullptr) {
        out.failed = true;
        return;
    }
    GuestLocale::Streambuf sbCopy{};
    if (!CopyIn(out.buffer, sbCopy)) GuestFault_nid_no_patch(caller);
    if (sbCopy.putNext != nullptr && sbCopy.putEnd != nullptr) {
        char* next = nullptr;
        char* end = nullptr;
        if (!CopyIn(sbCopy.putNext, next) || !CopyIn(sbCopy.putEnd, end)) GuestFault_nid_no_patch(caller);
        const auto available = static_cast<std::intptr_t>(reinterpret_cast<std::uintptr_t>(end) - reinterpret_cast<std::uintptr_t>(next));
        if (next != nullptr && end != nullptr && available >= static_cast<std::intptr_t>(sizeof(TChar))) {
            if (!CopyOut(next, element) || !CopyOut(sbCopy.putNext, next + sizeof(TChar))) GuestFault_nid_no_patch(caller);
            return;
        }
    }
    GuestLocale::StreambufVtable vtable{};
    if (!CopyIn(sbCopy.vtable, vtable)) GuestFault_nid_no_patch(caller);
    if (vtable.overflow == nullptr || !IsExecutableAddress(reinterpret_cast<const void*>(vtable.overflow))) {
        GuestFault_nid_no_patch(caller);
    }
    if (vtable.overflow(out.buffer, static_cast<std::make_unsigned_t<TChar>>(element)) == -1) out.failed = true;
}

template<typename TChar>
void PutText(GuestLocale::OutputIterator& out, const TChar* text, std::size_t count, const char* caller) {
    for (std::size_t index = 0; index < count; ++index) Put(out, text[index], caller);
}

template<typename TChar>
void Repeat(GuestLocale::OutputIterator& out, TChar element, std::size_t count, const char* caller) {
    for (; count != 0; --count) Put(out, element, caller);
}

template<typename TChar>
GuestLocale::OutputIterator PutMoneyField(GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, const GuestLocale::IosBase& streamCopy, TChar fill, bool negative, Text<TChar> value, TChar zero, const char* caller) {
    const SonyLconv* conventions = localeconv_nid_no_patch();
    const auto* chars = reinterpret_cast<const unsigned char*>(conventions->chars);
    const std::string grouping = conventions->monetary[3] != nullptr ? conventions->monetary[3] : "";
    const TChar decimalPoint = conventions->monetary[2] != nullptr ? static_cast<TChar>(static_cast<unsigned char>(conventions->monetary[2][0])) : 0;
    const TChar thousandsSep = conventions->monetary[4] != nullptr ? static_cast<TChar>(static_cast<unsigned char>(conventions->monetary[4][0])) : 0;
    const unsigned char rawFrac = chars[international ? 7 : 0];
    const std::size_t fractionDigits = rawFrac < CHAR_MAX ? rawFrac : 0;
    const GuestLocale::MoneyPattern pattern = negative
        ? MakeMoneyPattern(international, chars[2], chars[1], chars[3])
        : MakeMoneyPattern(international, chars[5], chars[4], chars[6]);
    const Text<TChar> sign = negative
        ? WidenAscii<TChar>(4 < chars[3] ? "-" : conventions->monetary[5])
        : WidenAscii<TChar>(4 < chars[6] ? "" : conventions->monetary[6]);
    const Text<TChar> symbol = (streamCopy.flags & IosShowBase) != 0
        ? WidenAscii<TChar>(conventions->monetary[international ? 1 : 0])
        : Text<TChar>{};

    if (value.size() <= fractionDigits) {
        value.insert(0, fractionDigits - value.size() + 1, zero);
    } else {
        std::size_t offset = value.size() - fractionDigits;
        for (const char* size = grouping.c_str(); static_cast<signed char>(*size) > 0 && *size != CHAR_MAX && static_cast<std::size_t>(*size) < offset;) {
            offset -= static_cast<std::size_t>(*size);
            value.insert(offset, 1, thousandsSep);
            if (static_cast<signed char>(size[1]) > 0) ++size;
        }
    }

    bool internalFill = false;
    std::size_t length = 0;
    for (std::size_t index = 0; index < 4; ++index) {
        switch (pattern.field[index]) {
            case '$': length += symbol.size(); break;
            case '+': length += sign.size(); break;
            case 'v': length += value.size() + (fractionDigits > 0 ? 1 : 0); break;
            case ' ': ++length; [[fallthrough]];
            case 'x': if (index != 3) internalFill = true; break;
            default: break;
        }
    }
    const std::int32_t width = streamCopy.width;
    std::size_t fillCount = width <= 0 || static_cast<std::size_t>(width) <= length ? 0 : static_cast<std::size_t>(width) - length;
    const std::int32_t adjust = streamCopy.flags & IosAdjustField;
    if (adjust != IosLeft && (adjust != IosInternal || !internalFill)) {
        Repeat(out, fill, fillCount, caller);
        fillCount = 0;
    }
    for (std::size_t index = 0; index < 4; ++index) {
        switch (pattern.field[index]) {
            case '$': PutText(out, symbol.data(), symbol.size(), caller); break;
            case '+': if (!sign.empty()) Put(out, sign[0], caller); break;
            case 'v':
                PutText(out, value.data(), value.size() - fractionDigits, caller);
                if (fractionDigits > 0) {
                    Put(out, decimalPoint, caller);
                    PutText(out, value.data() + value.size() - fractionDigits, fractionDigits, caller);
                }
                break;
            case ' ': Put(out, fill, caller); [[fallthrough]];
            case 'x':
                if (adjust == IosInternal) {
                    Repeat(out, fill, fillCount, caller);
                    fillCount = 0;
                }
                break;
            default: break;
        }
    }
    if (sign.size() > 1) PutText(out, sign.data() + 1, sign.size() - 1, caller);
    if (!CopyOut(&stream->width, std::int32_t{0})) GuestFault_nid_no_patch(caller);
    Repeat(out, fill, fillCount, caller);
    return out;
}

void Assign(GuestLocale::String* value, const char* text, std::size_t count) {
    LibcInternalStringAssign_nid_no_patch(value, text, count);
}

void Assign(GuestLocale::String* value, const std::uint16_t* text, std::size_t count) {
    LibcInternalWideStringAssign_nid_no_patch(value, text, count);
}

template<typename TChar>
GuestLocale::String* DoGetmfld(GuestLocale::String* result, GuestLocale::InputIterator* first, GuestLocale::InputIterator* last, bool international, GuestLocale::IosBase* stream, TChar* units, const char* caller) {
    const ErrnoGuard savedErrno;
    GuestLocale::InputIterator firstIn{};
    GuestLocale::InputIterator lastIn{};
    GuestLocale::IosBase streamCopy{};
    if (!CopyIn(first, firstIn) || !CopyIn(last, lastIn) || !CopyIn(stream, streamCopy)) {
        GuestFault_nid_no_patch(caller);
    }
    {
        const GuestWriteScope resultWrite(result, sizeof(GuestLocale::String));
        const GuestWriteScope firstWrite(first, sizeof(GuestLocale::InputIterator));
        const GuestWriteScope lastWrite(last, sizeof(GuestLocale::InputIterator));
        const GuestWriteScope unitsWrite(units, MoneyAtomCount * sizeof(TChar));
        if (!resultWrite.ok || !firstWrite.ok || !lastWrite.ok || !unitsWrite.ok) {
            GuestFault_nid_no_patch(caller);
        }
    }
    InputIteratorState<TChar> firstState = FromGuestIterator<TChar>(firstIn);
    InputIteratorState<TChar> lastState = FromGuestIterator<TChar>(lastIn);
    TChar atoms[MoneyAtomCount]{};
    const std::string digits = ParseMoneyField(firstState, lastState, international, streamCopy, atoms, caller);
    if (!CopyBytesOut(units, atoms, sizeof(atoms)) ||
        !CopyOut(first, ToGuestIterator(firstState)) ||
        !CopyOut(last, ToGuestIterator(lastState))) {
        GuestFault_nid_no_patch(caller);
    }
    const GuestWriteScope resultWrite(result, sizeof(GuestLocale::String));
    if (!resultWrite.ok) GuestFault_nid_no_patch(caller);
    return LibcAssignCString_nid_no_patch(result, digits.c_str());
}

template<typename TChar>
GuestLocale::InputIterator DoGetLongDouble(GuestLocale::InputIterator first, GuestLocale::InputIterator last, bool international, GuestLocale::IosBase* stream, std::int32_t* state, long double* value, const char* caller) {
    const ErrnoGuard savedErrno;
    GuestLocale::IosBase streamCopy{};
    std::int32_t stateValue = 0;
    if (!CopyIn(stream, streamCopy) || !CopyIn(state, stateValue)) {
        GuestFault_nid_no_patch(caller);
    }
    {
        const GuestWriteScope stateWrite(state, sizeof(std::int32_t));
        const GuestWriteScope valueWrite(value, sizeof(long double));
        if (!stateWrite.ok || !valueWrite.ok) GuestFault_nid_no_patch(caller);
    }
    InputIteratorState<TChar> firstState = FromGuestIterator<TChar>(first);
    InputIteratorState<TChar> lastState = FromGuestIterator<TChar>(last);
    TChar atoms[MoneyAtomCount]{};
    const std::string digits = ParseMoneyField(firstState, lastState, international, streamCopy, atoms, caller);
    std::int32_t addedState = 0;
    if (AtEnd(firstState, lastState, caller)) addedState |= IosEofBit;
    if (digits.empty()) {
        addedState |= IosFailBit;
        std::int32_t currentState = 0;
        if (!CopyIn(state, currentState) || !CopyOut(state, currentState | addedState)) {
            GuestFault_nid_no_patch(caller);
        }
        return ToGuestIterator(firstState);
    }
    char* end = nullptr;
    int error = 0;
    const long double parsed = _Stoldx_nid_postfix(digits.c_str(), &end, 0, &error);
    if (end == digits.c_str() || error != 0) {
        addedState |= IosFailBit;
    } else if (!CopyOut(value, parsed)) {
        GuestFault_nid_no_patch(caller);
    }
    std::int32_t currentState = 0;
    if (!CopyIn(state, currentState) || !CopyOut(state, currentState | addedState)) {
        GuestFault_nid_no_patch(caller);
    }
    return ToGuestIterator(firstState);
}

template<typename TChar>
GuestLocale::InputIterator DoGetString(GuestLocale::InputIterator first, GuestLocale::InputIterator last, bool international, GuestLocale::IosBase* stream, std::int32_t* state, GuestLocale::String* value, const char* caller) {
    const ErrnoGuard savedErrno;
    GuestLocale::IosBase streamCopy{};
    std::int32_t stateValue = 0;
    GuestLocale::String valueCopy{};
    if (!CopyIn(stream, streamCopy) || !CopyIn(state, stateValue) || !CopyIn(value, valueCopy)) {
        GuestFault_nid_no_patch(caller);
    }
    {
        const GuestWriteScope stateWrite(state, sizeof(std::int32_t));
        const GuestWriteScope valueWrite(value, sizeof(GuestLocale::String));
        if (!stateWrite.ok || !valueWrite.ok) GuestFault_nid_no_patch(caller);
    }
    InputIteratorState<TChar> firstState = FromGuestIterator<TChar>(first);
    InputIteratorState<TChar> lastState = FromGuestIterator<TChar>(last);
    TChar atoms[MoneyAtomCount]{};
    const std::string digits = ParseMoneyField(firstState, lastState, international, streamCopy, atoms, caller);
    std::int32_t addedState = 0;
    if (AtEnd(firstState, lastState, caller)) addedState |= IosEofBit;
    if (digits.empty()) {
        addedState |= IosFailBit;
        std::int32_t currentState = 0;
        if (!CopyIn(state, currentState) || !CopyOut(state, currentState | addedState)) {
            GuestFault_nid_no_patch(caller);
        }
        return ToGuestIterator(firstState);
    }
    std::vector<TChar> mapped(digits.size(), 0);
    std::size_t index = 0;
    if (digits[0] == '-') mapped[index++] = atoms[MoneyMinusAtom];
    for (; index < digits.size(); ++index) mapped[index] = atoms[static_cast<std::size_t>(digits[index] - '0')];
    {
        GuestLocale::String currentValue{};
        const GuestWriteScope valueWrite(value, sizeof(GuestLocale::String));
        if (!CopyIn(value, currentValue) || !valueWrite.ok) GuestFault_nid_no_patch(caller);
        if (currentValue.capacity > InlineCapacity<TChar> && mapped.size() <= currentValue.capacity) {
            const GuestWriteScope dataWrite(currentValue.pointer, (mapped.size() + 1) * sizeof(TChar));
            if (!dataWrite.ok) GuestFault_nid_no_patch(caller);
            Assign(value, mapped.data(), mapped.size());
        } else {
            Assign(value, mapped.data(), mapped.size());
        }
    }
    std::int32_t currentState = 0;
    if (!CopyIn(state, currentState) || !CopyOut(state, currentState | addedState)) {
        GuestFault_nid_no_patch(caller);
    }
    return ToGuestIterator(firstState);
}

template<typename TChar>
GuestLocale::OutputIterator DoPutMoneyFieldEntry(GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, TChar fill, bool negative, const GuestLocale::String* value, TChar zero, const char* caller) {
    const ErrnoGuard savedErrno;
    const GuestLocale::IosBase streamCopy = ReadOutputStream(stream, caller);
    Text<TChar> digits;
    if (!ReadText(value, digits)) GuestFault_nid_no_patch(caller);
    return PutMoneyField(out, international, stream, streamCopy, fill, negative, std::move(digits), zero, caller);
}

template<typename TChar>
GuestLocale::OutputIterator DoPutLongDouble(GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, TChar fill, long double value, const char* caller) {
    const ErrnoGuard savedErrno;
    const GuestLocale::IosBase streamCopy = ReadOutputStream(stream, caller);
    bool negative = false;
    if (value < 0) {
        negative = true;
        value = -value;
    }
    std::size_t exponent = 0;
    for (; 1e35 <= value && exponent < 5000; exponent += 10) value /= 1e10;
    char buffer[40];
    const int count = sprintf_s_nid_no_patch(buffer, sizeof(buffer), "%.0Lf", value);
    if (count < 0) return out;
    const TChar zero = WidenStreamText<TChar>(streamCopy, MoneyAtoms, 1, true, caller)[0];
    Text<TChar> digits = WidenStreamText<TChar>(streamCopy, buffer, static_cast<std::size_t>(count), false, caller);
    digits.append(exponent, zero);
    return PutMoneyField(out, international, stream, streamCopy, fill, negative, std::move(digits), zero, caller);
}

template<typename TChar>
GuestLocale::OutputIterator DoPutString(GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, TChar fill, const GuestLocale::String* value, const char* caller) {
    const ErrnoGuard savedErrno;
    const GuestLocale::IosBase streamCopy = ReadOutputStream(stream, caller);
    Text<TChar> text;
    if (!ReadText(value, text)) GuestFault_nid_no_patch(caller);
    const Text<TChar> atoms = WidenStreamText<TChar>(streamCopy, MoneyAtoms, MoneyAtomCount, false, caller);
    const bool negative = !text.empty() && text[0] == atoms[MoneyMinusAtom];
    const std::size_t first = negative ? 1 : 0;
    std::size_t last = first;
    while (last < text.size() && FindDigit(atoms.data(), text[last]) < 10) ++last;
    Text<TChar> digits = text.substr(first, last - first);
    if (digits.empty()) digits.push_back(atoms[0]);
    return PutMoneyField(out, international, stream, streamCopy, fill, negative, std::move(digits), atoms[0], caller);
}

} // namespace

extern "C" {

GuestLocale::String* APS5_VABI _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE8_GetmfldERS3_S5_bRSt8ios_basePw_nid_postfix(GuestLocale::String* result, const GuestLocale::Facet*, GuestLocale::InputIterator* first, GuestLocale::InputIterator* last, bool international, GuestLocale::IosBase* stream, std::uint16_t* units) {
    return DoGetmfld<std::uint16_t>(result, first, last, international, stream, units, __func__);
}

GuestLocale::String* APS5_VABI _ZNKSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE8_GetmfldERS3_S5_bRSt8ios_basePc_nid_postfix(GuestLocale::String* result, const GuestLocale::Facet*, GuestLocale::InputIterator* first, GuestLocale::InputIterator* last, bool international, GuestLocale::IosBase* stream, char* units) {
    return DoGetmfld<char>(result, first, last, international, stream, units, __func__);
}

GuestLocale::InputIterator APS5_VABI _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix(const GuestLocale::Facet*, GuestLocale::InputIterator first, GuestLocale::InputIterator last, bool international, GuestLocale::IosBase* stream, std::int32_t* state, long double* value) {
    return DoGetLongDouble<std::uint16_t>(first, last, international, stream, state, value, __func__);
}

GuestLocale::InputIterator APS5_VABI _ZNKSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix(const GuestLocale::Facet*, GuestLocale::InputIterator first, GuestLocale::InputIterator last, bool international, GuestLocale::IosBase* stream, std::int32_t* state, long double* value) {
    return DoGetLongDouble<char>(first, last, international, stream, state, value, __func__);
}

GuestLocale::InputIterator APS5_VABI _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERSbIwS2_SaIwEE_nid_postfix(const GuestLocale::Facet*, GuestLocale::InputIterator first, GuestLocale::InputIterator last, bool international, GuestLocale::IosBase* stream, std::int32_t* state, GuestLocale::String* value) {
    return DoGetString<std::uint16_t>(first, last, international, stream, state, value, __func__);
}

GuestLocale::InputIterator APS5_VABI _ZNKSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERSs_nid_postfix(const GuestLocale::Facet*, GuestLocale::InputIterator first, GuestLocale::InputIterator last, bool international, GuestLocale::IosBase* stream, std::int32_t* state, GuestLocale::String* value) {
    return DoGetString<char>(first, last, international, stream, state, value, __func__);
}

GuestLocale::OutputIterator APS5_VABI _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE8_PutmfldES3_bRSt8ios_basewbSbIwS2_SaIwEEw_nid_postfix(const GuestLocale::Facet*, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, std::uint16_t fill, bool negative, const GuestLocale::String* value, std::uint16_t zero) {
    return DoPutMoneyFieldEntry<std::uint16_t>(out, international, stream, fill, negative, value, zero, __func__);
}

GuestLocale::OutputIterator APS5_VABI _ZNKSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE8_PutmfldES3_bRSt8ios_basecbSsc_nid_postfix(const GuestLocale::Facet*, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, char fill, bool negative, const GuestLocale::String* value, char zero) {
    return DoPutMoneyFieldEntry<char>(out, international, stream, fill, negative, value, zero, __func__);
}

GuestLocale::OutputIterator APS5_VABI _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE6do_putES3_bRSt8ios_basewe_nid_postfix(const GuestLocale::Facet*, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, std::uint16_t fill, long double value) {
    return DoPutLongDouble<std::uint16_t>(out, international, stream, fill, value, __func__);
}

GuestLocale::OutputIterator APS5_VABI _ZNKSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE6do_putES3_bRSt8ios_basece_nid_postfix(const GuestLocale::Facet*, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, char fill, long double value) {
    return DoPutLongDouble<char>(out, international, stream, fill, value, __func__);
}

GuestLocale::OutputIterator APS5_VABI _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE6do_putES3_bRSt8ios_basewRKSbIwS2_SaIwEE_nid_postfix(const GuestLocale::Facet*, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, std::uint16_t fill, const GuestLocale::String* value) {
    return DoPutString<std::uint16_t>(out, international, stream, fill, value, __func__);
}

GuestLocale::OutputIterator APS5_VABI _ZNKSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE6do_putES3_bRSt8ios_basecRKSs_nid_postfix(const GuestLocale::Facet*, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, char fill, const GuestLocale::String* value) {
    return DoPutString<char>(out, international, stream, fill, value, __func__);
}

GuestLocale::OutputIterator APS5_VABI _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE4_PutES3_St22_String_const_iteratorISt11_String_valISt13_Simple_typesIcEEEm_nid_postfix(GuestLocale::OutputIterator out, const char* source, std::size_t count) {
    for (std::size_t index = 0; index < count && !out.failed; ++index) {
        char element = 0;
        if (!CopyIn(source + index, element)) GuestFault_nid_no_patch(__func__);
        Put(out, element, __func__);
    }
    return out;
}

GuestLocale::OutputIterator APS5_VABI _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE4_RepES3_cm_nid_postfix(GuestLocale::OutputIterator out, char element, std::size_t count) {
    for (std::size_t index = 0; index < count && !out.failed; ++index) Put(out, element, __func__);
    return out;
}


GuestLocale::InputIterator APS5_VABI LibcInternalCharMoneyGetLongDouble_nid_no_patch(const GuestLocale::Facet*, GuestLocale::InputIterator first, GuestLocale::InputIterator last, bool international, GuestLocale::IosBase* stream, std::int32_t* state, long double* value) {
    return DoGetLongDouble<char>(first, last, international, stream, state, value, __func__);
}

GuestLocale::InputIterator APS5_VABI LibcInternalCharMoneyGetString_nid_no_patch(const GuestLocale::Facet*, GuestLocale::InputIterator first, GuestLocale::InputIterator last, bool international, GuestLocale::IosBase* stream, std::int32_t* state, GuestLocale::String* value) {
    return DoGetString<char>(first, last, international, stream, state, value, __func__);
}

GuestLocale::OutputIterator APS5_VABI LibcInternalCharMoneyPutLongDouble_nid_no_patch(const GuestLocale::Facet*, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, char fill, long double value) {
    return DoPutLongDouble<char>(out, international, stream, fill, value, __func__);
}

GuestLocale::OutputIterator APS5_VABI LibcInternalCharMoneyPutString_nid_no_patch(const GuestLocale::Facet*, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, char fill, const GuestLocale::String* value) {
    return DoPutString<char>(out, international, stream, fill, value, __func__);
}
}
