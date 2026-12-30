/*
 * Copyright (c) 1987, 1993
 *	The Regents of the University of California.  All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. Neither the name of the University nor the names of its contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE REGENTS AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE REGENTS OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 */

#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libScePosixForWebKit/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include <cerrno>
#include <cstring>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
constexpr char Characters[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
constexpr int SharedLock = 0x10;
constexpr int ExclusiveLock = 0x20;

int Failure(int error) {
    *__error_nid_postfix() = error;
    return -1;
}

bool NextName(std::string& pattern, std::size_t start, std::size_t length, const std::string& initial) {
    auto position = start;
    for (; position < length; ++position) {
        const auto index = std::strchr(Characters, pattern[position]) - Characters;
        pattern[position] = Characters[(index + 1) % (sizeof(Characters) - 1)];
        if (pattern[position] != initial[position - start]) break;
    }
    return position != length;
}

bool StoreTemplateSuffix(char* pattern, const std::string& copy, std::size_t start, std::size_t end) {
    if (start == end) return true;
    const int savedErrno = errno;
    const bool copied = GuestWritable_nid_no_patch(pattern + start, end - start) &&
                        GuestCopyOut_nid_no_patch(pattern + start, copy.data() + start, end - start);
    errno = savedErrno;
    return copied;
}

template <typename Attempt>
int CreateFromTemplate(char* pattern, int suffixLength, Attempt attempt) {
    if (!pattern) return Failure(14);
    std::string copy;
    if (const int error = CopyGuestPath_nid_no_patch(pattern, copy)) return Failure(error);
    const auto length = copy.size();
    if (length == 0) return Failure(22);
    if (suffixLength < 0 || static_cast<std::size_t>(suffixLength) >= length) return Failure(22);
    const auto end = length - static_cast<std::size_t>(suffixLength);
    if (copy.find('/', end) != std::string::npos) return Failure(22);
    auto start = end;
    while (start > 0 && copy[start - 1] == 'X') --start;
    if (start != end) {
        std::random_device random;
        std::uniform_int_distribution<unsigned int> character(0, sizeof(Characters) - 2);
        for (auto position = start; position < end; ++position)
            copy[position] = Characters[character(random)];
        if (!StoreTemplateSuffix(pattern, copy, start, end)) return Failure(14);
    }
    const std::string initial(copy.data() + start, end - start);
    if (const auto slash = std::string_view(copy.data(), start).find_last_of('/'); slash != std::string_view::npos && slash > 0) {
        const std::string directory(copy.data(), slash);
        FileStat status{};
        if (stat_nid_postfix(directory.c_str(), &status) != 0) return -1;
        if ((status.st_mode & 0170000) != 0040000) return Failure(20);
    }
    for (;;) {
        const int result = attempt(copy.data());
        if (result >= 0) return result;
        if (*__error_nid_postfix() != 17) return -1;
        if (!NextName(copy, start, end, initial)) return -1;
        if (!StoreTemplateSuffix(pattern, copy, start, end)) return Failure(14);
    }
}

int OpenExclusive(char* pattern, int flags) {
    const int descriptor = open_nid_postfix(pattern, SCE_KERNEL_O_RDWR | SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL |
        (flags & ~(SharedLock | ExclusiveLock)), 0600);
    if (descriptor < 0) return -1;
    try {
        if ((flags & (SharedLock | ExclusiveLock)) &&
            flock_nid_postfix(descriptor, (flags & ExclusiveLock) ? 2 : 1) != 0) {
            const int error = *__error_nid_postfix();
            close_nid_postfix(descriptor);
            return Failure(error);
        }
    } catch (...) {
        const int error = *__error_nid_postfix();
        close_nid_postfix(descriptor);
        *__error_nid_postfix() = error;
        throw;
    }
    return descriptor;
}

int TemporaryFile(char* pattern, int flags, int suffixLength = 0) {
    return CreateFromTemplate(pattern, suffixLength, [flags](char* name) { return OpenExclusive(name, flags); });
}

}

extern "C" int APS5_VABI mkstemp_nid_postfix(char* pattern) {
    return TemporaryFile(pattern, 0);
}

extern "C" int APS5_VABI mkstemps_nid_postfix(char* pattern, int suffixLength) {
    return TemporaryFile(pattern, 0, suffixLength);
}

extern "C" char* APS5_VABI mkdtemp_nid_postfix(char* pattern) {
    if (!pattern) throw std::invalid_argument("mkdtemp: null template");
    return CreateFromTemplate(pattern, 0, [](char* name) { return mkdir_nid_postfix(name, 0700); }) < 0 ? nullptr : pattern;
}

extern "C" int APS5_VABI mkostemp_nid_postfix(char* pattern, int flags) {
    constexpr int accepted = SCE_KERNEL_O_APPEND | SCE_KERNEL_O_DIRECT | SharedLock | ExclusiveLock |
        SCE_KERNEL_O_SYNC | SCE_KERNEL_O_CLOEXEC;
    if (flags & ~accepted) return Failure(22);
    if (!pattern) throw std::invalid_argument("mkostemp: null template");
    return TemporaryFile(pattern, flags);
}
