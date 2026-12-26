// Derived from icu4c/source/common/utrace.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/utrace.cpp
//
// The upstream file's notice, verbatim:
// © 2016 and later: Unicode, Inc. and others.
// License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2003-2014, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/Trace.hpp"
#include "prx/libc/include/General.hpp"
#include "unicode/utrace.h"
#include <algorithm>
#include <cerrno>
#include <cstdarg>
#include <cstdint>
#include <limits>
#include <mutex>
#include <string>

namespace {

struct TraceState {
    const void* context = nullptr;
    Icu::TraceEntry entry = nullptr;
    Icu::TraceExit exit = nullptr;
    Icu::TraceData data = nullptr;
    std::int32_t level = UTRACE_ERROR;
};

std::mutex TraceMutex;
TraceState Trace;

TraceState Snapshot() {
    const std::lock_guard lock(TraceMutex);
    return Trace;
}

struct EndArguments {
#ifdef _WIN32
    __builtin_sysv_va_list& args;
    ~EndArguments() { __builtin_sysv_va_end(args); }
#else
    std::va_list& args;
    ~EndArguments() { va_end(args); }
#endif
};

struct PreserveErrno {
    int value = errno;
    ~PreserveErrno() { errno = value; }
};

std::uintptr_t Offset(const void* pointer, std::uintptr_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    if (address > UINTPTR_MAX - bytes) GuestFault_nid_no_patch(__func__);
    return address + bytes;
}

template<class T>
T Read(const void* pointer, std::uintptr_t offset = 0) {
    T value;
    if (!GuestCopyIn_nid_no_patch(&value, reinterpret_cast<const void*>(Offset(pointer, offset)), sizeof(value)))
        GuestFault_nid_no_patch(__func__);
    return value;
}

template<class T>
void Write(T* target, T value) {
    if (!GuestCopyOut_nid_no_patch(target, &value, sizeof(value))) GuestFault_nid_no_patch(__func__);
}

template<class T>
T Argument(VaList* arguments) {
    auto list = Read<VaList>(arguments);
    if (list.gp_offset <= 40) {
        const auto value = Read<T>(list.reg_save_area, list.gp_offset);
        Write(&arguments->gp_offset, list.gp_offset + 8);
        return value;
    }
    const auto value = Read<T>(list.overflow_arg_area);
    Write(&arguments->overflow_arg_area, reinterpret_cast<void*>(Offset(list.overflow_arg_area, 8)));
    return value;
}

struct Output {
    char* buffer;
    std::int32_t capacity;
    std::int32_t indent;
    std::int32_t position = 0;
    char previous = 0;
    std::string prefix{};

    void Advance(std::int32_t count) {
        if (count > INT32_MAX - 1 - position) APS5_INVALID_ARG_EX;
        position += count;
    }

    void Put(char value, bool pad = true) {
        if (pad && indent > 0 && (position == 0 ||
            (value && value != '\n' && position < capacity && previous == '\n') ||
            (value == '\n' && position >= capacity))) {
            const auto first = position;
            Advance(indent);
            if (first < capacity) prefix.append(std::min(capacity, position) - first, ' ');
            previous = ' ';
        }
        if (value) {
            if (position < capacity) prefix.push_back(value);
            previous = value;
            Advance(1);
        }
    }

    void Hex(std::uint64_t number, int width) {
        while (width) Put("0123456789abcdef"[(number >> (4 * --width)) & 15], false);
    }

    void String(const char* value) {
        if (!value) value = "*NULL*";
        for (std::uintptr_t i = 0;; ++i) {
            const auto ch = Read<char>(value, i);
            Put(ch);
            if (!ch) return;
        }
    }

    void Wide(const char16_t* value, std::int32_t count) {
        if (!value) return String(nullptr);
        for (std::int64_t i = 0; count == -1 || i < count; ++i) {
            const auto ch = Read<char16_t>(value, i * sizeof(char16_t));
            Hex(ch, 4);
            Put(' ');
            if (!ch && count == -1) return;
        }
    }

    template<class T>
    bool Number(const void* base, std::uintptr_t index) {
        const auto value = Read<T>(base, index * sizeof(T));
        Hex(value, sizeof(T) * 2);
        Put(' ');
        return value != 0;
    }

    bool Element(char type, const void* base, std::uintptr_t index) {
        switch (type) {
            case 'b': return Number<std::int8_t>(base, index);
            case 'h': return Number<std::int16_t>(base, index);
            case 'd': return Number<std::int32_t>(base, index);
            case 'l': return Number<std::int64_t>(base, index);
            case 'c': {
                const auto ch = Read<char>(base, index);
                Put(ch);
                return ch != 0;
            }
            case 'p':
            case 's':
            case 'S': {
                const auto value = Read<const void*>(base, index * sizeof(void*));
                if (type == 'p') {
                    Hex(reinterpret_cast<std::uintptr_t>(value), 16);
                } else {
                    if (type == 's') String(static_cast<const char*>(value));
                    else Wide(static_cast<const char16_t*>(value), -1);
                    Put('\n');
                }
                return value != nullptr;
            }
            default: APS5_INVALID_ARG_EX;
        }
    }

    void Vector(char type, const void* base, std::int32_t count) {
        if (!base) String("*NULL* ");
        else {
            for (std::int64_t i = 0; count == -1 || i < count; ++i)
                if (!Element(type, base, i) && count == -1) break;
        }
        Put('[');
        Hex(count, 8);
        Put(']');
    }
};

std::int32_t Format(Output out, const char* format, VaList* args) {
    const PreserveErrno restore;
    std::uintptr_t pos = 0;
    for (;;) {
        const auto ch = Read<char>(format, pos++);
        if (!ch) {
            out.Put(0);
            const auto bytes = out.prefix.size() + (out.position < out.capacity ? 1 : 0);
            if (bytes && !GuestCopyOut_nid_no_patch(out.buffer, out.prefix.c_str(), bytes))
                GuestFault_nid_no_patch(__func__);
            return out.position + 1;
        }
        if (ch != '%') {
            out.Put(ch);
            continue;
        }
        const auto specifier = Read<char>(format, pos++);
        switch (specifier) {
            case 'c': out.Put(static_cast<char>(Argument<std::int32_t>(args))); break;
            case 'b': out.Hex(Argument<std::int32_t>(args), 2); break;
            case 'h': out.Hex(Argument<std::int32_t>(args), 4); break;
            case 'd': out.Hex(Argument<std::int32_t>(args), 8); break;
            case 'l': out.Hex(Argument<std::int64_t>(args), 16); break;
            case 'p': out.Hex(Argument<std::uintptr_t>(args), 16); break;
            case 's': out.String(Argument<const char*>(args)); break;
            case 'S': {
                const auto* value = Argument<const char16_t*>(args);
                out.Wide(value, Argument<std::int32_t>(args));
                break;
            }
            case 'v': {
                const auto type = Read<char>(format, pos);
                if (type) ++pos;
                const auto* value = Argument<const void*>(args);
                out.Vector(type, value, Argument<std::int32_t>(args));
                break;
            }
            case 0:
                out.Put('%');
                --pos;
                break;
            default: out.Put(specifier);
        }
    }
}

const char* ExitFormat(std::int32_t type) {
    switch (type) {
        case 0: return "Returns.";
        case 1: return "Returns %d.";
        case 16: return "Returns.  Status = %d.";
        case 17: return "Returns %d.  Status = %d.";
        case 18: return "Returns %d.  Status = %p.";
        default: APS5_INVALID_ARG_EX;
    }
}

} // namespace

void Icu::ClearTrace_nid_no_patch() {
    const std::lock_guard lock(TraceMutex);
    Trace = {};
    Trace.level = UTRACE_OFF;
}

extern "C" {

void APS5_VABI utrace_setFunctions_nid_postfix(const void* context, Icu::TraceEntry entry, Icu::TraceExit exit,
                                               Icu::TraceData data) {
    const std::lock_guard lock(TraceMutex);
    Trace = {context, entry, exit, data, Trace.level};
}

void APS5_VABI utrace_getFunctions_nid_postfix(const void** context, Icu::TraceEntry* entry, Icu::TraceExit* exit,
                                               Icu::TraceData* data) {
    const PreserveErrno restore;
    const auto state = Snapshot();
    Write(entry, state.entry);
    Write(exit, state.exit);
    Write(data, state.data);
    Write(context, state.context);
}

void APS5_VABI utrace_setLevel_nid_postfix(std::int32_t level) {
    const std::lock_guard lock(TraceMutex);
    Trace.level = std::clamp<std::int32_t>(level, UTRACE_OFF, UTRACE_VERBOSE);
}

std::int32_t APS5_VABI utrace_getLevel_nid_postfix() {
    return Snapshot().level;
}

const char* APS5_VABI utrace_functionName_nid_postfix(std::int32_t number) {
    return utrace_functionName(number);
}

void APS5_VABI utrace_entry_nid_postfix(std::int32_t number) {
    const auto state = Snapshot();
    if (state.entry) state.entry(state.context, number);
}

void APS5_VABI utrace_exit_nid_postfix(std::int32_t number, std::int32_t type, ...) {
    const auto state = Snapshot();
    if (!state.exit) return;
    const auto* format = ExitFormat(type);
#ifdef _WIN32
    __builtin_sysv_va_list args;
    __builtin_sysv_va_start(args, type);
#else
    std::va_list args;
    va_start(args, type);
#endif
    const EndArguments end{args};
    static_assert(sizeof(args) == sizeof(VaList));
    state.exit(state.context, number, format, reinterpret_cast<VaList*>(args));
}

void APS5_VABI utrace_data_nid_postfix(std::int32_t number, std::int32_t level, const char* format, ...) {
    const auto state = Snapshot();
    if (!state.data) return;
#ifdef _WIN32
    __builtin_sysv_va_list args;
    __builtin_sysv_va_start(args, format);
#else
    std::va_list args;
    va_start(args, format);
#endif
    const EndArguments end{args};
    static_assert(sizeof(args) == sizeof(VaList));
    state.data(state.context, number, level, format, reinterpret_cast<VaList*>(args));
}

std::int32_t APS5_VABI utrace_format_nid_postfix(char* output, std::int32_t capacity, std::int32_t indent,
                                                 const char* format, ...) {
#ifdef _WIN32
    __builtin_sysv_va_list args;
    __builtin_sysv_va_start(args, format);
#else
    std::va_list args;
    va_start(args, format);
#endif
    const EndArguments end{args};
    static_assert(sizeof(args) == sizeof(VaList));
    return Format({output, capacity, indent}, format, reinterpret_cast<VaList*>(args));
}

std::int32_t APS5_VABI utrace_vformat_nid_postfix(char* output, std::int32_t capacity, std::int32_t indent,
                                                  const char* format, VaList* arguments) {
    return Format({output, capacity, indent}, format, arguments);
}

}
