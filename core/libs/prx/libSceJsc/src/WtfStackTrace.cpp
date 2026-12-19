/*
 * Copyright (C) 2017 Apple Inc. All rights reserved.
 * Copyright (C) 2017 Yusuke Suzuki <utatane.tea@gmail.com>
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 * Derived from Source/WTF/wtf/StackTrace.cpp@c55364d53f971f63a709976f168d932d558b8909
 */

/*
 * Copyright (C) 2012 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE. 
 *
 * Derived from Source/WTF/wtf/PrintStream.cpp@c55364d53f971f63a709976f168d932d558b8909
 */

#include "prx/libSceJsc/include/WtfStackTraceExports.hpp"
#include "prx/libSceJsc/src/WtfFastMalloc.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <stdexcept>

namespace {

using Jsc::WtfAbi::OptionalDemangleEntry;
using Jsc::WtfAbi::PrintStream;
using Jsc::WtfAbi::StackTrace;
using Jsc::WtfAbi::StackTracePtr;

using Vprintf = void (APS5_VABI*)(PrintStream*, const char*, VaList*);

struct StackTraceCounts {
    std::int32_t size;
    std::int32_t capacity;
};

constexpr std::size_t InlineStackOffset = offsetof(StackTrace, stack);

void Require(bool copied, int savedErrno, const char* message) {
    errno = savedErrno;
    if (!copied) throw std::invalid_argument(message);
}

Vprintf VprintfSlot(PrintStream* out) {
    const int savedErrno = errno;
    const void* const* vtable = nullptr;
    Require(GuestPtr<const void* const*>(out).CopyIn(vtable) && vtable, savedErrno, "WTF::StackTrace::dump: unreadable PrintStream vtable");
    const void* entry = nullptr;
    Require(GuestPtr<const void*>(vtable + Jsc::WtfAbi::PrintStreamVprintf).CopyIn(entry) && entry, savedErrno, "WTF::StackTrace::dump: null PrintStream::vprintf");
    return reinterpret_cast<Vprintf>(const_cast<void*>(entry));
}

void APS5_VABI PrintStreamPrintf_nid_no_patch(PrintStream* out, const char* format, ...) {
    const Vprintf vprintf = VprintfSlot(out);
#ifdef _WIN32
    __builtin_sysv_va_list arguments;
    __builtin_sysv_va_start(arguments, format);
    vprintf(out, format, reinterpret_cast<VaList*>(arguments));
    __builtin_sysv_va_end(arguments);
#else
    std::va_list arguments;
    va_start(arguments, format);
    vprintf(out, format, reinterpret_cast<VaList*>(arguments));
    va_end(arguments);
#endif
}

} // namespace

extern "C" {

Jsc::WtfAbi::StackTracePtr* APS5_VABI _ZN3WTF10StackTrace17captureStackTraceEii(Jsc::WtfAbi::StackTracePtr* result, int maxFrames, int) {
    if (!result) throw std::invalid_argument("WTF::StackTrace::captureStackTrace: null return storage");
    const int capacity = std::max(1, maxFrames);
    const std::size_t sizeToAllocate = sizeof(StackTrace) + static_cast<std::size_t>(capacity - 1) * sizeof(void*);
    const auto* allocator = Jsc::WtfAbi::RegisteredFastMalloc();
    if (!allocator || !allocator->allocate || !allocator->deallocate)
        throw std::runtime_error("WTF::StackTrace::captureStackTrace: the trace requires libSceNKWebKit fastMalloc");
    std::unique_ptr<void, void (*)(void*)> storage(allocator->allocate(sizeToAllocate), allocator->deallocate);
    if (!storage) throw std::bad_alloc();
    const StackTraceCounts counts{0, capacity};
    std::memcpy(storage.get(), &counts, sizeof(counts));
    const StackTracePtr trace{static_cast<StackTrace*>(storage.get())};
    const int savedErrno = errno;
    Require(GuestPtr<StackTracePtr>(result).CopyOut(trace), savedErrno, "WTF::StackTrace::captureStackTrace: unwritable return storage");
    storage.release();
    return result;
}

Jsc::WtfAbi::OptionalDemangleEntry* APS5_VABI _ZN3WTF10StackTrace8demangleEPv(Jsc::WtfAbi::OptionalDemangleEntry* result, void*) {
    if (!result) throw std::invalid_argument("WTF::StackTrace::demangle: null return storage");
    const bool hasValue = false;
    const int savedErrno = errno;
    Require(GuestPtr<bool>(&result->hasValue).CopyOut(hasValue), savedErrno, "WTF::StackTrace::demangle: unwritable return storage");
    return result;
}

void APS5_VABI _ZNK3WTF10StackTrace4dumpERNS_11PrintStreamEPKc(const Jsc::WtfAbi::StackTrace* self, Jsc::WtfAbi::PrintStream* out, const char* indentString) {
    if (!self) throw std::invalid_argument("WTF::StackTrace::dump: null StackTrace");
    if (!out) throw std::invalid_argument("WTF::StackTrace::dump: null PrintStream");
    const int savedErrno = errno;
    StackTraceCounts counts{};
    Require(GuestPtr<StackTraceCounts>(self).CopyIn(counts), savedErrno, "WTF::StackTrace::dump: unreadable StackTrace");
    void* const* stack = nullptr;
    if (counts.capacity) {
        stack = reinterpret_cast<void* const*>(reinterpret_cast<const unsigned char*>(self) + InlineStackOffset);
    } else {
        void** borrowed = nullptr;
        Require(GuestPtr<void**>(&self->borrowedStack).CopyIn(borrowed), savedErrno, "WTF::StackTrace::dump: unreadable borrowed stack pointer");
        stack = borrowed;
    }
    if (!indentString) indentString = "";
    for (std::int32_t i = 0; i < counts.size; ++i) {
        void* frame = nullptr;
        const int frameErrno = errno;
        Require(GuestPtr<void*>(stack + i).CopyIn(frame), frameErrno, "WTF::StackTrace::dump: unreadable stack frame");
        PrintStreamPrintf_nid_no_patch(out, "%s%-3d %p\n", indentString, i + 1, frame);
    }
}

}
