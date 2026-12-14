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
extern std::uint64_t _ZNSt5ctypeIwE2idE_nid_postfix;
}

namespace {

constexpr std::int32_t IosEofBit = 0x1;
constexpr std::int32_t IosFailBit = 0x2;
constexpr std::int32_t IosShowBase = 0x80;
constexpr short MoneySpaceMask = 0x44;
constexpr char MoneyAtoms[] = "0123456789-";
constexpr std::size_t MoneyAtomCount = sizeof(MoneyAtoms) - 1;
constexpr std::size_t MoneyMinusAtom = 10;
constexpr std::size_t WideElementSize = sizeof(std::uint16_t);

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

struct WideInputIteratorState {
    GuestLocale::Streambuf* buffer;
    bool got;
    std::uint16_t value;
};

static_assert(sizeof(WideInputIteratorState) == sizeof(GuestLocale::InputIterator));
static_assert(offsetof(WideInputIteratorState, value) == 0xa);

WideInputIteratorState FromGuestIterator(GuestLocale::InputIterator iterator) {
    WideInputIteratorState state{};
    std::memcpy(&state, &iterator, sizeof(state));
    return state;
}

GuestLocale::InputIterator ToGuestIterator(WideInputIteratorState state) {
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

bool TryGetBufferedWideSlots(GuestLocale::Streambuf* buffer, char**& nextSlot, char*& nextPtr, const char* caller) {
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
    if (available < static_cast<std::intptr_t>(WideElementSize)) return false;
    nextPtr = next;
    return true;
}

std::uint16_t PeekWide(WideInputIteratorState& in, const char* caller) {
    if (in.got) return in.value;
    if (in.buffer != nullptr) {
        char** nextSlot = nullptr;
        char* nextPtr = nullptr;
        if (TryGetBufferedWideSlots(in.buffer, nextSlot, nextPtr, caller)) {
            std::uint16_t element = 0;
            if (!CopyIn(nextPtr, element)) GuestFault_nid_no_patch(caller);
            in.value = element;
        } else {
            const InputStreambufVtable vtable = ReadStreambufVtable(in.buffer, caller);
            if (vtable.underflow == nullptr || !IsExecutableAddress(reinterpret_cast<const void*>(vtable.underflow))) {
                GuestFault_nid_no_patch(caller);
            }
            const int ch = vtable.underflow(in.buffer);
            if (ch == -1) in.buffer = nullptr;
            else in.value = static_cast<std::uint16_t>(ch);
        }
    }
    in.got = true;
    return in.value;
}

void AdvanceWide(WideInputIteratorState& in, const char* caller) {
    if (in.buffer != nullptr) {
        char** nextSlot = nullptr;
        char* nextPtr = nullptr;
        if (TryGetBufferedWideSlots(in.buffer, nextSlot, nextPtr, caller)) {
            char* advanced = nextPtr + WideElementSize;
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

bool AtEnd(WideInputIteratorState& first, WideInputIteratorState& last, const char* caller) {
    if (!first.got) PeekWide(first, caller);
    if (!last.got) PeekWide(last, caller);
    return (first.buffer == nullptr) == (last.buffer == nullptr);
}

const GuestLocale::Facet* FindWideCtypeFacet(const GuestLocale::IosBase& streamCopy, GuestLocale::GlobalLocaleHold& hold, const char* caller) {
    const std::uint64_t id = _ZNSt5ctypeIwE2idE_nid_postfix;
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

GuestLocale::WideCtypeVtable ReadWideCtypeVtable(const GuestLocale::Facet* ctype, const char* caller) {
    GuestLocale::Facet facetCopy{};
    if (!CopyIn(ctype, facetCopy) || facetCopy.vtable == nullptr) GuestFault_nid_no_patch(caller);
    GuestLocale::WideCtypeVtable vtable{};
    if (!CopyIn(facetCopy.vtable, vtable)) GuestFault_nid_no_patch(caller);
    return vtable;
}

bool IsWideMoneySpace(const GuestLocale::Facet* ctype, const GuestLocale::WideCtypeVtable* ctypeVtable, std::uint16_t character, const char* caller) {
    if (ctype != nullptr && ctypeVtable != nullptr && ctypeVtable->classificationMethods[0] != nullptr) {
        using DoIs = bool (APS5_VABI*)(const GuestLocale::Facet*, short, std::uint16_t);
        DoIs doIs{};
        std::memcpy(&doIs, &ctypeVtable->classificationMethods[0], sizeof(doIs));
        if (!IsExecutableAddress(reinterpret_cast<const void*>(doIs))) GuestFault_nid_no_patch(caller);
        return doIs(ctype, MoneySpaceMask, character);
    }
    const int narrowed = _Wctob_nid_postfix(character);
    return narrowed != -1 && (_Getpctype_nid_postfix()[static_cast<unsigned char>(narrowed)] & MoneySpaceMask) != 0;
}

void WidenWideMoneyAtoms(const GuestLocale::Facet* ctype, const GuestLocale::WideCtypeVtable* ctypeVtable, std::uint16_t* units, const char* caller) {
    if (ctype != nullptr && ctypeVtable != nullptr) {
        if (ctypeVtable->widenMethods[1] != nullptr) {
            using DoWidenRange = const char* (APS5_VABI*)(const GuestLocale::Facet*, const char*, const char*, std::uint16_t*);
            DoWidenRange widenRange{};
            std::memcpy(&widenRange, &ctypeVtable->widenMethods[1], sizeof(widenRange));
            if (!IsExecutableAddress(reinterpret_cast<const void*>(widenRange))) GuestFault_nid_no_patch(caller);
            widenRange(ctype, MoneyAtoms, MoneyAtoms + MoneyAtomCount, units);
            return;
        }
        if (ctypeVtable->widenMethods[0] != nullptr) {
            using DoWiden = std::uint16_t (APS5_VABI*)(const GuestLocale::Facet*, char);
            DoWiden widen{};
            std::memcpy(&widen, &ctypeVtable->widenMethods[0], sizeof(widen));
            if (!IsExecutableAddress(reinterpret_cast<const void*>(widen))) GuestFault_nid_no_patch(caller);
            for (std::size_t index = 0; index < MoneyAtomCount; ++index) units[index] = widen(ctype, MoneyAtoms[index]);
            return;
        }
    }
    for (std::size_t index = 0; index < MoneyAtomCount; ++index) {
        units[index] = static_cast<std::uint16_t>(static_cast<unsigned char>(MoneyAtoms[index]));
    }
}

std::size_t FindWideMoneyDigit(const std::uint16_t* units, std::uint16_t character) {
    for (std::size_t index = 0; index < 10; ++index) {
        if (units[index] == character) return index;
    }
    return 10;
}

std::basic_string<std::uint16_t> WidenAscii(const char* text) {
    std::basic_string<std::uint16_t> result;
    if (text == nullptr) return result;
    for (const char* p = text; *p != '\0'; ++p) {
        result.push_back(static_cast<std::uint16_t>(static_cast<unsigned char>(*p)));
    }
    return result;
}

GuestLocale::MoneyPattern MakeNegativeMoneyPattern(bool international, unsigned sepBySpace, unsigned symbolPrecedes, unsigned signPosition) {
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

std::string ParseWideMoneyField(WideInputIteratorState& first, WideInputIteratorState& last, bool international, const GuestLocale::IosBase& streamCopy, std::uint16_t (&units)[MoneyAtomCount], const char* caller) {
    GuestLocale::GlobalLocaleHold hold;
    const GuestLocale::Facet* ctype = FindWideCtypeFacet(streamCopy, hold, caller);
    GuestLocale::WideCtypeVtable ctypeVtable{};
    const GuestLocale::WideCtypeVtable* ctypeVtablePtr = nullptr;
    if (ctype != nullptr) {
        ctypeVtable = ReadWideCtypeVtable(ctype, caller);
        ctypeVtablePtr = &ctypeVtable;
    }
    WidenWideMoneyAtoms(ctype, ctypeVtablePtr, units, caller);

    const SonyLconv* conventions = localeconv_nid_postfix();
    const auto* chars = reinterpret_cast<const unsigned char*>(conventions->chars);
    const std::string grouping = conventions->monetary[3] != nullptr ? conventions->monetary[3] : "";
    const std::basic_string<std::uint16_t> currency = WidenAscii(conventions->monetary[international ? 1 : 0]);
    const std::basic_string<std::uint16_t> posSign = 4 < chars[6] ? std::basic_string<std::uint16_t>{} : WidenAscii(conventions->monetary[6]);
    const std::basic_string<std::uint16_t> negSign = 4 < chars[3] ? WidenAscii("-") : WidenAscii(conventions->monetary[5]);
    const std::uint16_t decimalPoint = conventions->monetary[2] != nullptr ? static_cast<std::uint16_t>(static_cast<unsigned char>(conventions->monetary[2][0])) : 0;
    const std::uint16_t thousandsSep = conventions->monetary[4] != nullptr ? static_cast<std::uint16_t>(static_cast<unsigned char>(conventions->monetary[4][0])) : 0;
    const unsigned char rawFrac = chars[international ? 7 : 0];
    const int fractionDigits = rawFrac < CHAR_MAX ? static_cast<int>(rawFrac) : 0;
    const GuestLocale::MoneyPattern pattern = MakeNegativeMoneyPattern(international, chars[2], chars[1], chars[3]);

    std::basic_string<std::uint16_t> sign;
    bool negative = false;
    std::string value;
    bool bad = false;

    for (std::size_t index = 0; !bad && index < 4; ++index) {
        switch (pattern.field[index]) {
            case '$': {
                std::basic_string<std::uint16_t> symbol = currency;
                if (!symbol.empty()) {
                    if (((streamCopy.flags & IosShowBase) == 0 && !AtEnd(first, last, caller) && PeekWide(first, caller) != symbol[0])
                        || (index == 3 && sign.size() <= 1 && (AtEnd(first, last, caller) || PeekWide(first, caller) != symbol[0]))) {
                        symbol.clear();
                    }
                }
                std::size_t matched = 0;
                while (!AtEnd(first, last, caller) && matched != symbol.size() && PeekWide(first, caller) == symbol[matched]) {
                    ++matched;
                    AdvanceWide(first, caller);
                }
                bad = matched != symbol.size();
                break;
            }
            case '+': {
                if (AtEnd(first, last, caller)) break;
                const std::uint16_t ch = PeekWide(first, caller);
                if (!posSign.empty() && posSign[0] == ch) {
                    AdvanceWide(first, caller);
                    sign = posSign;
                } else if (!negSign.empty() && negSign[0] == ch) {
                    AdvanceWide(first, caller);
                    sign = negSign;
                    negative = true;
                } else if (!posSign.empty() && negSign.empty()) {
                    negative = true;
                }
                break;
            }
            case 'v': {
                const std::uint16_t separator = grouping.empty() ? 0 : thousandsSep;
                if (separator == 0 || static_cast<unsigned char>(grouping[0]) >= CHAR_MAX) {
                    while (!AtEnd(first, last, caller)) {
                        const std::size_t digit = FindWideMoneyDigit(units, PeekWide(first, caller));
                        if (digit >= 10) break;
                        value += MoneyAtoms[digit];
                        AdvanceWide(first, caller);
                    }
                } else {
                    std::string groups(1, '\0');
                    std::size_t group = 0;
                    while (!AtEnd(first, last, caller)) {
                        const std::uint16_t ch = PeekWide(first, caller);
                        const std::size_t digit = FindWideMoneyDigit(units, ch);
                        if (digit < 10) {
                            value += MoneyAtoms[digit];
                            if (groups[group] != CHAR_MAX) ++groups[group];
                        } else if (groups[group] == '\0' || ch != separator) {
                            break;
                        } else {
                            groups.push_back('\0');
                            ++group;
                        }
                        AdvanceWide(first, caller);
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
                if (decimalPoint != 0 && !AtEnd(first, last, caller) && PeekWide(first, caller) == decimalPoint) {
                    for (;;) {
                        AdvanceWide(first, caller);
                        if (AtEnd(first, last, caller) || seen >= fractionDigits) break;
                        const std::size_t digit = FindWideMoneyDigit(units, PeekWide(first, caller));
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
                while (!AtEnd(first, last, caller) && IsWideMoneySpace(ctype, ctypeVtablePtr, PeekWide(first, caller), caller)) {
                    AdvanceWide(first, caller);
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
        while (!AtEnd(first, last, caller) && PeekWide(first, caller) == sign[matched]) {
            AdvanceWide(first, caller);
            if (++matched == sign.size()) break;
        }
        bad = matched != sign.size();
    }

    if (bad) value.clear();
    else if (negative) value.insert(0, 1, '-');
    return value;
}

} // namespace

extern "C" {

GuestLocale::String* APS5_VABI _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE8_GetmfldERS3_S5_bRSt8ios_basePw_nid_postfix(GuestLocale::String* result, const GuestLocale::Facet*, GuestLocale::InputIterator* first, GuestLocale::InputIterator* last, bool international, GuestLocale::IosBase* stream, std::uint16_t* units) {
    const ErrnoGuard savedErrno;
    GuestLocale::InputIterator firstIn{};
    GuestLocale::InputIterator lastIn{};
    GuestLocale::IosBase streamCopy{};
    if (!CopyIn(first, firstIn) || !CopyIn(last, lastIn) || !CopyIn(stream, streamCopy)) {
        GuestFault_nid_no_patch(__func__);
    }
    {
        const GuestWriteScope resultWrite(result, sizeof(GuestLocale::String));
        const GuestWriteScope firstWrite(first, sizeof(GuestLocale::InputIterator));
        const GuestWriteScope lastWrite(last, sizeof(GuestLocale::InputIterator));
        const GuestWriteScope unitsWrite(units, MoneyAtomCount * WideElementSize);
        if (!resultWrite.ok || !firstWrite.ok || !lastWrite.ok || !unitsWrite.ok) {
            GuestFault_nid_no_patch(__func__);
        }
    }
    WideInputIteratorState firstState = FromGuestIterator(firstIn);
    WideInputIteratorState lastState = FromGuestIterator(lastIn);
    std::uint16_t atoms[MoneyAtomCount]{};
    const std::string digits = ParseWideMoneyField(firstState, lastState, international, streamCopy, atoms, __func__);
    if (!CopyBytesOut(units, atoms, sizeof(atoms)) ||
        !CopyOut(first, ToGuestIterator(firstState)) ||
        !CopyOut(last, ToGuestIterator(lastState))) {
        GuestFault_nid_no_patch(__func__);
    }
    const GuestWriteScope resultWrite(result, sizeof(GuestLocale::String));
    if (!resultWrite.ok) GuestFault_nid_no_patch(__func__);
    return LibcAssignCString_nid_no_patch(result, digits.c_str());
}

GuestLocale::InputIterator APS5_VABI _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix(const GuestLocale::Facet*, GuestLocale::InputIterator first, GuestLocale::InputIterator last, bool international, GuestLocale::IosBase* stream, std::int32_t* state, long double* value) {
    const ErrnoGuard savedErrno;
    GuestLocale::IosBase streamCopy{};
    std::int32_t stateValue = 0;
    if (!CopyIn(stream, streamCopy) || !CopyIn(state, stateValue)) {
        GuestFault_nid_no_patch(__func__);
    }
    {
        const GuestWriteScope stateWrite(state, sizeof(std::int32_t));
        const GuestWriteScope valueWrite(value, sizeof(long double));
        if (!stateWrite.ok || !valueWrite.ok) GuestFault_nid_no_patch(__func__);
    }
    WideInputIteratorState firstState = FromGuestIterator(first);
    WideInputIteratorState lastState = FromGuestIterator(last);
    std::uint16_t atoms[MoneyAtomCount]{};
    const std::string digits = ParseWideMoneyField(firstState, lastState, international, streamCopy, atoms, __func__);
    std::int32_t addedState = 0;
    if (AtEnd(firstState, lastState, __func__)) addedState |= IosEofBit;
    if (digits.empty()) {
        addedState |= IosFailBit;
        std::int32_t currentState = 0;
        if (!CopyIn(state, currentState) || !CopyOut(state, currentState | addedState)) {
            GuestFault_nid_no_patch(__func__);
        }
        return ToGuestIterator(firstState);
    }
    char* end = nullptr;
    int error = 0;
    const long double parsed = _Stoldx_nid_postfix(digits.c_str(), &end, 0, &error);
    if (end == digits.c_str() || error != 0) {
        addedState |= IosFailBit;
    } else if (!CopyOut(value, parsed)) {
        GuestFault_nid_no_patch(__func__);
    }
    std::int32_t currentState = 0;
    if (!CopyIn(state, currentState) || !CopyOut(state, currentState | addedState)) {
        GuestFault_nid_no_patch(__func__);
    }
    return ToGuestIterator(firstState);
}

GuestLocale::InputIterator APS5_VABI _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERSbIwS2_SaIwEE_nid_postfix(const GuestLocale::Facet*, GuestLocale::InputIterator first, GuestLocale::InputIterator last, bool international, GuestLocale::IosBase* stream, std::int32_t* state, GuestLocale::String* value) {
    const ErrnoGuard savedErrno;
    GuestLocale::IosBase streamCopy{};
    std::int32_t stateValue = 0;
    GuestLocale::String valueCopy{};
    if (!CopyIn(stream, streamCopy) || !CopyIn(state, stateValue) || !CopyIn(value, valueCopy)) {
        GuestFault_nid_no_patch(__func__);
    }
    {
        const GuestWriteScope stateWrite(state, sizeof(std::int32_t));
        const GuestWriteScope valueWrite(value, sizeof(GuestLocale::String));
        if (!stateWrite.ok || !valueWrite.ok) GuestFault_nid_no_patch(__func__);
    }
    WideInputIteratorState firstState = FromGuestIterator(first);
    WideInputIteratorState lastState = FromGuestIterator(last);
    std::uint16_t atoms[MoneyAtomCount]{};
    const std::string digits = ParseWideMoneyField(firstState, lastState, international, streamCopy, atoms, __func__);
    std::int32_t addedState = 0;
    if (AtEnd(firstState, lastState, __func__)) addedState |= IosEofBit;
    if (digits.empty()) {
        addedState |= IosFailBit;
        std::int32_t currentState = 0;
        if (!CopyIn(state, currentState) || !CopyOut(state, currentState | addedState)) {
            GuestFault_nid_no_patch(__func__);
        }
        return ToGuestIterator(firstState);
    }
    std::vector<std::uint16_t> mapped(digits.size(), 0);
    std::size_t index = 0;
    if (digits[0] == '-') mapped[index++] = atoms[MoneyMinusAtom];
    for (; index < digits.size(); ++index) mapped[index] = atoms[static_cast<std::size_t>(digits[index] - '0')];
    {
        GuestLocale::String currentValue{};
        const GuestWriteScope valueWrite(value, sizeof(GuestLocale::String));
        if (!CopyIn(value, currentValue) || !valueWrite.ok) GuestFault_nid_no_patch(__func__);
        constexpr std::size_t wideInlineCapacity = 7;
        if (currentValue.capacity > wideInlineCapacity && mapped.size() <= currentValue.capacity) {
            const GuestWriteScope dataWrite(currentValue.pointer, (mapped.size() + 1) * WideElementSize);
            if (!dataWrite.ok) GuestFault_nid_no_patch(__func__);
            _ZNSbIwSt11char_traitsIwESaIwEE6assignEPKwm_nid_postfix(value, mapped.data(), mapped.size());
        } else {
            _ZNSbIwSt11char_traitsIwESaIwEE6assignEPKwm_nid_postfix(value, mapped.data(), mapped.size());
        }
    }
    std::int32_t currentState = 0;
    if (!CopyIn(state, currentState) || !CopyOut(state, currentState | addedState)) {
        GuestFault_nid_no_patch(__func__);
    }
    return ToGuestIterator(firstState);
}

}
