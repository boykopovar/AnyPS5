// Derived from icu4c/source/common/utrace.cpp@049e0d6a420629ac7db77256987d083a563287b5 (ICU 78.1):
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/utrace.cpp
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2003-2014, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/Trace.hpp"
#include "prx/libc/include/General.hpp"
#include "unicode/utrace.h"
#include "utracimp.h"
#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <mutex>

namespace {

struct TraceFunctions {
    const void* context = nullptr;
    Icu::TraceEntry entry = nullptr;
    Icu::TraceExit exit = nullptr;
    Icu::TraceData data = nullptr;
};

std::mutex FunctionsLock;
TraceFunctions Functions;
std::atomic<std::int32_t> Level = UTRACE_ERROR;

TraceFunctions CurrentFunctions() {
    const std::lock_guard lock(FunctionsLock);
    return Functions;
}

void ReplaceFunctions(const TraceFunctions& functions) {
    const std::lock_guard lock(FunctionsLock);
    Functions = functions;
}

template<typename TValue>
TValue Load(const void* source, const char* caller) {
    TValue value;
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(value))) GuestFault_nid_no_patch(caller);
    return value;
}

template<typename TValue>
void Store(void* destination, const TValue& value, const char* caller) {
    if (!GuestCopyOut_nid_no_patch(destination, &value, sizeof(value))) GuestFault_nid_no_patch(caller);
}

template<typename TValue>
TValue Take(const char*& items, const char* caller) {
    const TValue value = Load<TValue>(items, caller);
    items += sizeof(TValue);
    return value;
}

class Arguments {
public:
    Arguments(VaList* guest, const char* function) : list(guest), caller(function) {}

    template<typename TValue>
    TValue Next() {
        constexpr std::uint32_t RegisterBytes = 48;
        constexpr std::uint32_t SlotBytes = 8;
        VaList state = Load<VaList>(list, caller);
        const char* slot = nullptr;
        if (state.gp_offset < RegisterBytes) {
            slot = static_cast<const char*>(state.reg_save_area) + state.gp_offset;
            state.gp_offset += SlotBytes;
        } else {
            slot = static_cast<const char*>(state.overflow_arg_area);
            state.overflow_arg_area = static_cast<char*>(state.overflow_arg_area) + SlotBytes;
        }
        Store(list, state, caller);
        return Load<TValue>(slot, caller);
    }

private:
    VaList* list;
    const char* caller;
};

class Output {
public:
    Output(char* guest, std::int32_t size, std::int32_t spaces, const char* function)
        : buffer(guest), capacity(size), indent(spaces), caller(function) {}

    std::int32_t Length() const { return length; }

    void Put(char value) {
        if (indent > 0 && StartsLine(value))
            for (std::int32_t space = 0; space < indent; ++space) {
                Write(' ');
                Advance();
            }
        Unindented(value);
    }

    void Hex(std::int64_t value, int digits) {
        for (int shift = (digits - 1) * 4; shift >= 0; shift -= 4) Unindented("0123456789abcdef"[(value >> shift) & 0xf]);
    }

    void Pointer(const void* value) {
        Hex(static_cast<std::int64_t>(reinterpret_cast<std::uintptr_t>(value)), sizeof(value) * 2);
    }

    void Literal(const char* text) {
        do Put(*text);
        while (*text++);
    }

    void Text(const char* text) {
        if (!text) return Literal("*NULL*");
        char value;
        do {
            value = Take<char>(text, caller);
            Put(value);
        } while (value);
    }

    void Utf16(const char* text, std::int32_t count) {
        if (!text) return Literal("*NULL*");
        for (std::int64_t index = 0; index < count || count == -1; ++index) {
            const auto unit = Take<char16_t>(text, caller);
            Hex(unit, 4);
            Put(' ');
            if (count == -1 && unit == 0) return;
        }
    }

private:
    char* buffer;
    std::int32_t capacity;
    std::int32_t indent;
    const char* caller;
    std::int32_t length = 0;

    char* At(std::int64_t index) const {
        return reinterpret_cast<char*>(reinterpret_cast<std::uintptr_t>(buffer) + static_cast<std::uintptr_t>(index));
    }

    bool StartsLine(char value) const {
        if (length == 0) return true;
        if (length >= capacity) return value == '\n';
        return value != '\n' && value != 0 && Load<char>(At(std::int64_t{length} - 1), caller) == '\n';
    }

    void Write(char value) {
        if (length < capacity) Store(At(length), value, caller);
    }

    void Advance() { length = static_cast<std::int32_t>(static_cast<std::uint32_t>(length) + 1); }

    void Unindented(char value) {
        Write(value);
        if (value) Advance();
    }
};

void FormatVector(Output& output, char type, const char* items, std::int32_t count, std::int64_t& last, const char* caller) {
    if (!items) output.Literal("*NULL* ");
    for (std::int64_t index = 0; items && (index < count || count == -1); ++index) {
        int digits = 0;
        switch (type) {
        case 'b':
            digits = 2;
            last = Take<std::int8_t>(items, caller);
            break;
        case 'h':
            digits = 4;
            last = Take<std::int16_t>(items, caller);
            break;
        case 'd':
            digits = 8;
            last = Take<std::int32_t>(items, caller);
            break;
        case 'l':
            digits = 16;
            last = Take<std::int64_t>(items, caller);
            break;
        case 'c': {
            const char value = Take<char>(items, caller);
            output.Put(value);
            last = value;
            break;
        }
        case 'p': {
            const auto* const pointer = Take<const void*>(items, caller);
            output.Pointer(pointer);
            last = pointer != nullptr;
            break;
        }
        case 's':
        case 'S': {
            const auto* const text = Take<const char*>(items, caller);
            if (type == 's') output.Text(text);
            else output.Utf16(text, -1);
            output.Put('\n');
            last = text != nullptr;
            break;
        }
        default: break;
        }
        if (digits) {
            output.Hex(last, digits);
            output.Put(' ');
        }
        if (count == -1 && last == 0) break;
    }
    output.Put('[');
    output.Hex(count, 8);
    output.Put(']');
}

std::int32_t Format(char* buffer, std::int32_t capacity, std::int32_t indent, const char* format, VaList* list, const char* caller) {
    Output output(buffer, capacity, indent, caller);
    Arguments arguments(list, caller);
    std::int64_t last = 0;
    while (const char literal = Take<char>(format, caller)) {
        if (literal != '%') {
            output.Put(literal);
            continue;
        }
        const char type = Take<char>(format, caller);
        switch (type) {
        case 'c': output.Put(static_cast<char>(arguments.Next<std::int32_t>())); break;
        case 's': output.Text(arguments.Next<const char*>()); break;
        case 'S': {
            const auto* const text = arguments.Next<const char*>();
            output.Utf16(text, arguments.Next<std::int32_t>());
            break;
        }
        case 'b': output.Hex(arguments.Next<std::int32_t>(), 2); break;
        case 'h': output.Hex(arguments.Next<std::int32_t>(), 4); break;
        case 'd': output.Hex(arguments.Next<std::int32_t>(), 8); break;
        case 'l':
            last = arguments.Next<std::int64_t>();
            output.Hex(last, 16);
            break;
        case 'p': output.Pointer(arguments.Next<const void*>()); break;
        case 'v': {
            const char element = Load<char>(format, caller);
            if (element) ++format;
            const auto* const items = arguments.Next<const char*>();
            FormatVector(output, element, items, arguments.Next<std::int32_t>(), last, caller);
            break;
        }
        case 0:
            output.Put('%');
            --format;
            break;
        default: output.Put(type);
        }
    }
    output.Put(0);
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(output.Length()) + 1);
}

const char* ExitFormat(std::int32_t returnType) {
    switch (returnType) {
    case UTRACE_EXITV_NONE: return "Returns.";
    case UTRACE_EXITV_I32: return "Returns %d.";
    case UTRACE_EXITV_STATUS: return "Returns.  Status = %d.";
    case UTRACE_EXITV_I32 | UTRACE_EXITV_STATUS: return "Returns %d.  Status = %d.";
    case UTRACE_EXITV_PTR | UTRACE_EXITV_STATUS: return "Returns %d.  Status = %p.";
    default: return nullptr;
    }
}

}

extern "C" {

void IcuTraceCleanup_nid_no_patch() {
    ReplaceFunctions({});
    Level = UTRACE_OFF;
}

void APS5_VABI utrace_entry_nid_postfix(std::int32_t function) {
    const TraceFunctions functions = CurrentFunctions();
    if (functions.entry) functions.entry(functions.context, function);
}

void APS5_VABI utrace_exit_nid_postfix(std::int32_t function, std::int32_t returnType, ...) {
    const TraceFunctions functions = CurrentFunctions();
    if (!functions.exit) return;
    const char* const format = ExitFormat(returnType);
    if (!format) GuestFault_nid_no_patch(__func__);
#ifdef _WIN32
    __builtin_sysv_va_list arguments;
    __builtin_sysv_va_start(arguments, returnType);
#else
    std::va_list arguments;
    va_start(arguments, returnType);
#endif
    functions.exit(functions.context, function, format, reinterpret_cast<VaList*>(arguments));
#ifdef _WIN32
    __builtin_sysv_va_end(arguments);
#else
    va_end(arguments);
#endif
}

void APS5_VABI utrace_data_nid_postfix(std::int32_t function, std::int32_t level, const char* format, ...) {
    const TraceFunctions functions = CurrentFunctions();
    if (!functions.data) return;
#ifdef _WIN32
    __builtin_sysv_va_list arguments;
    __builtin_sysv_va_start(arguments, format);
#else
    std::va_list arguments;
    va_start(arguments, format);
#endif
    functions.data(functions.context, function, level, format, reinterpret_cast<VaList*>(arguments));
#ifdef _WIN32
    __builtin_sysv_va_end(arguments);
#else
    va_end(arguments);
#endif
}

std::int32_t APS5_VABI utrace_vformat_nid_postfix(char* buffer, std::int32_t capacity, std::int32_t indent, const char* format, VaList* arguments) {
    return Format(buffer, capacity, indent, format, arguments, __func__);
}

std::int32_t APS5_VABI utrace_format_nid_postfix(char* buffer, std::int32_t capacity, std::int32_t indent, const char* format, ...) {
#ifdef _WIN32
    __builtin_sysv_va_list arguments;
    __builtin_sysv_va_start(arguments, format);
#else
    std::va_list arguments;
    va_start(arguments, format);
#endif
    const std::int32_t length = Format(buffer, capacity, indent, format, reinterpret_cast<VaList*>(arguments), __func__);
#ifdef _WIN32
    __builtin_sysv_va_end(arguments);
#else
    va_end(arguments);
#endif
    return length;
}

void APS5_VABI utrace_setFunctions_nid_postfix(const void* context, Icu::TraceEntry entry, Icu::TraceExit exit, Icu::TraceData data) {
    ReplaceFunctions({context, entry, exit, data});
}

void APS5_VABI utrace_getFunctions_nid_postfix(const void** context, Icu::TraceEntry* entry, Icu::TraceExit* exit, Icu::TraceData* data) {
    const TraceFunctions functions = CurrentFunctions();
    Store(entry, functions.entry, __func__);
    Store(exit, functions.exit, __func__);
    Store(data, functions.data, __func__);
    Store(context, functions.context, __func__);
}

void APS5_VABI utrace_setLevel_nid_postfix(std::int32_t level) {
    Level = std::clamp<std::int32_t>(level, UTRACE_OFF, UTRACE_VERBOSE);
}

std::int32_t APS5_VABI utrace_getLevel_nid_postfix() {
    return Level;
}

const char* APS5_VABI utrace_functionName_nid_postfix(std::int32_t function) {
    return ::utrace_functionName(function);
}

}
