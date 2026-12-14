// Derived from icu4c/source/common/ustring.cpp@049e0d6a420629ac7db77256987d083a563287b5 (ICU 78.1):
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/ustring.cpp
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1998-2016, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <unistd.h>
#elif defined(__linux__)
#include "prx/libc/include/specifics/linux/HostMapping.hpp"
#include <unistd.h>
#elif !defined(__EMSCRIPTEN__)
#include <unistd.h>
#endif

namespace {

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

std::size_t HostPageSize() {
    static const std::size_t pageSize = [] {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        return info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : std::size_t{4096};
#elif !defined(__EMSCRIPTEN__)
        const long size = sysconf(_SC_PAGESIZE);
        return size > 0 ? static_cast<std::size_t>(size) : std::size_t{4096};
#else
        return std::size_t{4096};
#endif
    }();
    return pageSize;
}

bool ValidSpan(const void* pointer, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!pointer) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return bytes - 1 <= std::numeric_limits<std::uintptr_t>::max() - address;
}

bool CopyInBytes(void* destination, const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(source, bytes)) return false;
    const ErrnoGuard savedErrno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
    return GuestReadable_nid_no_patch(source, bytes) &&
        GuestCopyIn_nid_no_patch(destination, source, bytes);
}

template <typename T>
bool CopyIn(const void* source, T& out) {
    return CopyInBytes(&out, source, sizeof(T));
}

bool Writable(void* destination, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(destination, bytes)) return false;
    const ErrnoGuard savedErrno;
    const GuestArena::HostWrite write(destination, bytes);
    return write.Open() && GuestWritable_nid_no_patch(destination, bytes);
}

bool CopyOutBytes(void* destination, const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(destination, bytes)) return false;
    const ErrnoGuard savedErrno;
    const GuestArena::HostWrite write(destination, bytes);
    return write.Open() && GuestWritable_nid_no_patch(destination, bytes) &&
        GuestCopyOut_nid_no_patch(destination, source, bytes);
}

template <typename T>
bool CopyOut(void* destination, const T& value) {
    return CopyOutBytes(destination, &value, sizeof(T));
}

bool IsExecutableAddress(const void* address) {
    if (!address) return false;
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
    const mach_vm_address_t target = reinterpret_cast<mach_vm_address_t>(address);
    mach_vm_address_t region = target;
    mach_vm_size_t size = 0;
    vm_region_basic_info_data_64_t info{};
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;
    if (mach_vm_region(mach_task_self(), &region, &size, VM_REGION_BASIC_INFO_64,
            reinterpret_cast<vm_region_info_t>(&info), &count, &object) != KERN_SUCCESS)
        return false;
    if (object != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), object);
    return target >= region && (target - region) < size && (info.protection & VM_PROT_EXECUTE) != 0;
#elif defined(__linux__)
    const auto mapping = HostMapping::Find(
        static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(address)),
        "u_unescapeAt::IsExecutableAddress");
    return mapping && mapping->executable;
#else
    throw std::runtime_error("u_unescapeAt::IsExecutableAddress: no checked executable probe is available on this host");
#endif
}

std::string ReadSource(const char* source) {
    const auto base = reinterpret_cast<std::uintptr_t>(source);
    const std::size_t pageSize = HostPageSize();
    std::array<char, 4096> chunk{};
    std::string text;
    std::size_t offset = 0;
    for (;;) {
        if (offset > std::numeric_limits<std::uintptr_t>::max() - base)
            throw std::invalid_argument("u_unescape: unreadable source");
        const auto current = base + offset;
        const std::size_t pageRemaining = pageSize - (current % pageSize);
        const std::size_t count = std::min(pageRemaining, chunk.size());
        if (!CopyInBytes(chunk.data(), reinterpret_cast<const void*>(current), count))
            throw std::invalid_argument("u_unescape: unreadable source");
        const auto* end = static_cast<const char*>(std::memchr(chunk.data(), 0, count));
        text.append(chunk.data(), end ? static_cast<std::size_t>(end - chunk.data()) : count);
        if (end) return text;
        if (offset > std::numeric_limits<std::size_t>::max() - count)
            throw std::invalid_argument("u_unescape: unreadable source");
        offset += count;
    }
}

bool IsLead(std::int32_t value) {
    return value >= 0xd800 && value <= 0xdbff;
}

bool IsTrail(std::int32_t value) {
    return value >= 0xdc00 && value <= 0xdfff;
}

std::int32_t Supplementary(std::int32_t lead, std::int32_t trail) {
    return 0x10000 + ((lead - 0xd800) << 10) + trail - 0xdc00;
}

int Digit(char16_t value, int base) {
    int digit = value >= u'0' && value <= u'9' ? value - u'0'
        : value >= u'a' && value <= u'f' ? value - u'a' + 10
        : value >= u'A' && value <= u'F' ? value - u'A' + 10 : -1;
    return digit < base ? digit : -1;
}

void SyncOffset(std::int32_t* guestOffset, std::int32_t position) {
    if (guestOffset && !CopyOut(guestOffset, position))
        throw std::invalid_argument("u_unescapeAt: unusable offset");
}

std::int32_t Decode(Icu::UnescapeCharacterAt characterAt, std::int32_t& position, std::int32_t* guestOffset,
                    std::int32_t length, void* context) {
    const auto start = position;
    if (position < 0 || position >= length) return -1;
    if (!characterAt) throw std::invalid_argument("u_unescapeAt: null callback");
    const auto initialPos = position++;
    SyncOffset(guestOffset, position);
    const auto initial = characterAt(initialPos, context);
    bool braces = false;
    int minimum = 0;
    int maximum = 0;
    int digits = 0;
    int base = 16;
    std::uint32_t value = 0;
    switch (initial) {
    case u'u': minimum = maximum = 4; break;
    case u'U': minimum = maximum = 8; break;
    case u'x':
        minimum = 1;
        braces = position < length && characterAt(position, context) == u'{';
        maximum = braces ? 8 : 2;
        if (braces) {
            ++position;
            SyncOffset(guestOffset, position);
        }
        break;
    default:
        if (initial >= u'0' && initial <= u'7') {
            minimum = 1;
            maximum = 3;
            digits = 1;
            base = 8;
            value = initial - u'0';
        }
        break;
    }
    if (minimum) {
        char16_t last = initial;
        while (position < length && digits < maximum) {
            last = characterAt(position, context);
            const int digit = Digit(last, base);
            if (digit < 0) break;
            value = value * base + digit;
            ++position;
            SyncOffset(guestOffset, position);
            ++digits;
        }
        if (digits < minimum || (braces && last != u'}') || value > 0x10ffff) {
            position = start;
            SyncOffset(guestOffset, position);
            return -1;
        }
        if (braces) {
            ++position;
            SyncOffset(guestOffset, position);
        }
        if (IsLead(value) && position < length) {
            auto ahead = position + 1;
            std::int32_t tail = characterAt(position, context);
            if (tail == u'\\' && ahead < length) {
                const auto limit = ahead + std::min<std::int32_t>(11, length - ahead);
                tail = Decode(characterAt, ahead, nullptr, limit, context);
            }
            if (IsTrail(tail)) {
                position = ahead;
                SyncOffset(guestOffset, position);
                return Supplementary(value, tail);
            }
        }
        return static_cast<std::int32_t>(value);
    }
    switch (initial) {
    case u'a': return 7;
    case u'b': return 8;
    case u'e': return 27;
    case u'f': return 12;
    case u'n': return 10;
    case u'r': return 13;
    case u't': return 9;
    case u'v': return 11;
    default: break;
    }
    const bool control = initial == u'c' && position < length;
    std::int32_t result = initial;
    if (control) {
        const auto ctrlPos = position++;
        SyncOffset(guestOffset, position);
        result = characterAt(ctrlPos, context);
    }
    if (IsLead(result) && position < length) {
        const auto tail = characterAt(position, context);
        if (IsTrail(tail)) {
            ++position;
            SyncOffset(guestOffset, position);
            result = Supplementary(result, tail);
        }
    }
    return control ? result & 0x1f : result;
}

char16_t APS5_VABI ByteAt(std::int32_t position, void* context) {
    return static_cast<const unsigned char*>(context)[position];
}

} // namespace

extern "C" {

std::int32_t APS5_VABI u_unescapeAt_nid_postfix(Icu::UnescapeCharacterAt characterAt, std::int32_t* offset, std::int32_t length, void* context) {
    if (!offset) APS5_INVALID_ARG_EX;
    std::int32_t position = 0;
    if (!CopyIn(offset, position) || !Writable(offset, sizeof(*offset)))
        throw std::invalid_argument("u_unescapeAt: unusable offset");
    if (position < 0 || position >= length) return -1;
    if (!characterAt || !IsExecutableAddress(reinterpret_cast<const void*>(characterAt)))
        throw std::invalid_argument("u_unescapeAt: invalid callback");
    return Decode(characterAt, position, offset, length, context);
}

std::int32_t APS5_VABI u_unescape_nid_postfix(const char* guestSource, char16_t* guestDestination, std::int32_t capacity) {
    if (!guestSource) APS5_INVALID_ARG_EX;
    const auto text = ReadSource(guestSource);
    const char* source = text.c_str();
    const auto bytes = text.size();
    if (bytes > static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max()))
        NotImplemented_nid_no_patch(__func__);
    const auto length = static_cast<std::int32_t>(bytes);
    std::u16string output(guestDestination && capacity > 0 ? std::min<std::size_t>(static_cast<std::size_t>(capacity), bytes + 1) : 0, u'\0');
    char16_t* const destination = guestDestination ? output.data() : nullptr;
    std::size_t filled = 0;
    const auto put = [&](std::int32_t index, char16_t unit) {
        destination[index] = unit;
        filled = (std::max)(filled, static_cast<std::size_t>(index) + 1);
    };
    const auto flush = [&] {
        if (filled > 0 && !CopyOutBytes(guestDestination, output.data(), filled * sizeof(char16_t)))
            throw std::invalid_argument("u_unescape: unwritable destination");
    };
    const auto room = [&](std::int32_t used) {
        if (destination && static_cast<std::int64_t>(capacity) - used < std::numeric_limits<std::int32_t>::min())
            NotImplemented_nid_no_patch("u_unescape: capacity minus the output length overflows");
    };
    std::int32_t written = 0;
    std::int32_t segment = 0;
    for (std::int32_t position = 0; position < length;) {
        const auto byte = static_cast<unsigned char>(source[position++]);
        if (byte != '\\') {
            if (destination && written < capacity) put(written, byte);
            ++written;
            continue;
        }
        if (written != segment) room(segment);
        const auto value = Decode(ByteAt, position, nullptr, length, const_cast<char*>(source));
        if (value < 0) {
            if (destination && capacity > 0) put(0, 0);
            flush();
            return 0;
        }
        room(written);
        const int units = value > 0xffff ? 2 : 1;
        if (destination && written <= capacity && units <= capacity - written) {
            if (units == 1) put(written, static_cast<char16_t>(value));
            else {
                put(written, static_cast<char16_t>(0xd800 + ((value - 0x10000) >> 10)));
                put(written + 1, static_cast<char16_t>(0xdc00 + ((value - 0x10000) & 0x3ff)));
            }
        }
        written += units;
        segment = written;
    }
    if (written != segment) room(segment);
    if (destination && written < capacity) put(written, 0);
    flush();
    return written;
}

}
