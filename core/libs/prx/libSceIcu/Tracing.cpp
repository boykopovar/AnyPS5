// Derived from icu4c/source/common/utrace.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/utrace.cpp
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2003-2014, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/Tracing.hpp"
#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cerrno>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <stdexcept>
#include <string>

namespace {

constexpr std::int32_t LevelOff = -1;
constexpr std::int32_t LevelError = 0;
constexpr std::int32_t LevelVerbose = 9;

constexpr std::int32_t ExitInt32 = 1;
constexpr std::int32_t ExitPointer = 2;
constexpr std::int32_t ExitStatus = 0x10;

constexpr std::int32_t ConversionStart = 0x1000;
constexpr std::int32_t CollationStart = 0x2000;
constexpr std::int32_t DataStart = 0x3000;

struct State {
    const void* context = nullptr;
    Icu::TraceEntry entry = nullptr;
    Icu::TraceExit exit = nullptr;
    Icu::TraceData data = nullptr;
    std::int32_t level = LevelError;
};

std::mutex TraceLock;
State Trace;

State CurrentTrace() {
    const std::lock_guard lock(TraceLock);
    return Trace;
}

constexpr const char* FunctionNames[] = {"u_init", "u_cleanup"};
constexpr const char* ConversionNames[] = {"ucnv_open", "ucnv_openPackage", "ucnv_openAlgorithmic", "ucnv_clone",
                                           "ucnv_close", "ucnv_flushCache", "ucnv_load", "ucnv_unload"};
constexpr const char* CollationNames[] = {"ucol_open", "ucol_close", "ucol_strcoll", "ucol_getSortKey", "ucol_getLocale",
                                          "ucol_nextSortKeyPart", "ucol_strcollIter", "ucol_openFromShortString", "ucol_strcollUTF8"};
constexpr const char* DataNames[] = {"resc", "bundle-open", "file-open", "res-open"};

template <std::size_t Count>
const char* NameIn(const char* const (&names)[Count], std::int32_t number, std::int32_t start) {
    if (number < start || number - start >= static_cast<std::int32_t>(Count)) return nullptr;
    return names[number - start];
}

template <typename T>
T Read(const void* address, const char* caller) {
    T value;
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&value, address, sizeof(value));
    errno = savedErrno;
    if (!copied) NotImplemented_nid_no_patch(caller);
    return value;
}

void Write(void* destination, const void* source, std::size_t bytes, const char* caller) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!copied) NotImplemented_nid_no_patch(caller);
}

class Arguments {
public:
    Arguments(const VaList* arguments, const char* function) : list(Read<VaList>(arguments, function)), caller(function) {}

    template <typename T>
    T Next() {
        const void* address;
        if (list.gp_offset < 48) {
            address = static_cast<const char*>(list.reg_save_area) + list.gp_offset;
            list.gp_offset += 8;
        } else {
            address = list.overflow_arg_area;
            list.overflow_arg_area = static_cast<char*>(list.overflow_arg_area) + 8;
        }
        return Read<T>(address, caller);
    }

private:
    VaList list;
    const char* caller;
};

class Output {
public:
    Output(std::int32_t limit, std::int32_t spaces, const char* function) : capacity(limit), indent(spaces), caller(function) {}

    void Char(char value) { Char(value, indent); }

    void Hex(std::int64_t value, std::int32_t digits) {
        for (std::int32_t shift = (digits - 1) * 4; shift >= 0; shift -= 4) Char("0123456789abcdef"[(value >> shift) & 0xf], 0);
    }

    void String(const char* text) {
        if (!text) {
            Literal("*NULL*");
            return;
        }
        char value;
        do {
            value = Read<char>(text++, caller);
            Char(value);
        } while (value != 0);
    }

    void Literal(const char* text) {
        do Char(*text);
        while (*text++ != 0);
    }

    void Units(const char16_t* text, std::int32_t count) {
        if (!text) {
            Literal("*NULL*");
            return;
        }
        for (std::int32_t index = 0; index < count || count == -1; ++index) {
            const auto unit = Read<char16_t>(text++, caller);
            Hex(unit, 4);
            Char(' ');
            if (count == -1 && unit == 0) break;
        }
    }

    std::int32_t Length() const { return length; }
    const std::string& Text() const { return written; }

private:
    void Char(char value, std::int32_t spaces) {
        const bool lineStart = length == 0 || (value != '\n' && value != 0 && length < capacity && written[length - 1] == '\n') ||
                               (value == '\n' && length >= capacity);
        if (lineStart)
            for (std::int32_t index = 0; index < spaces; ++index) {
                Store(' ');
                ++length;
            }
        Store(value);
        if (value != 0) ++length;
    }

    void Store(char value) {
        if (length >= capacity) return;
        if (static_cast<std::size_t>(length) == written.size()) written.push_back(value);
        else written[length] = value;
    }

    std::int32_t capacity;
    std::int32_t indent;
    const char* caller;
    std::int32_t length = 0;
    std::string written;
};

template <typename T>
T Advance(const char*& cursor, const char* caller) {
    const auto value = Read<T>(cursor, caller);
    cursor += sizeof(T);
    return value;
}

void FormatVector(Output& output, char type, const char* values, std::int32_t count, std::int64_t& last, const char* caller) {
    if (!values) {
        output.Literal("*NULL* ");
    } else {
        const bool known = type != 0 && std::string("bhdlpcsS").find(type) != std::string::npos;
        if (!known && count == -1 && last != 0) NotImplemented_nid_no_patch(caller);
        for (std::int32_t index = 0; known && (index < count || count == -1); ++index) {
            std::int32_t digits = 0;
            switch (type) {
            case 'b':
                digits = 2;
                last = Advance<std::int8_t>(values, caller);
                break;
            case 'h':
                digits = 4;
                last = Advance<std::int16_t>(values, caller);
                break;
            case 'd':
                digits = 8;
                last = Advance<std::int32_t>(values, caller);
                break;
            case 'l':
                digits = 16;
                last = Advance<std::int64_t>(values, caller);
                break;
            case 'c': {
                const auto value = Advance<char>(values, caller);
                output.Char(value);
                last = value;
                break;
            }
            default: {
                const auto* pointer = Advance<const void*>(values, caller);
                if (type == 'p') {
                    output.Hex(static_cast<std::int64_t>(reinterpret_cast<std::uintptr_t>(pointer)), 16);
                } else {
                    if (type == 's') output.String(static_cast<const char*>(pointer));
                    else output.Units(static_cast<const char16_t*>(pointer), -1);
                    output.Char('\n');
                }
                last = pointer ? 1 : 0;
            }
            }
            if (digits > 0) {
                output.Hex(last, digits);
                output.Char(' ');
            }
            if (count == -1 && last == 0) break;
        }
    }
    output.Char('[');
    output.Hex(count, 8);
    output.Char(']');
}

std::int32_t Format(char* buffer, std::int32_t capacity, std::int32_t indent, const char* format, const VaList* list, const char* caller) {
    if (!format || !list) throw std::invalid_argument(std::string(caller) + ": invalid argument");
    Arguments arguments(list, caller);
    Output output(capacity, indent, caller);
    std::int64_t last = 0;
    for (;;) {
        const char literal = Read<char>(format++, caller);
        if (literal != '%') {
            output.Char(literal);
            if (literal == 0) break;
            continue;
        }
        const char type = Read<char>(format++, caller);
        switch (type) {
        case 'c':
            output.Char(static_cast<char>(arguments.Next<std::int32_t>()));
            break;
        case 's':
            output.String(arguments.Next<const char*>());
            break;
        case 'S': {
            const auto* text = arguments.Next<const char16_t*>();
            output.Units(text, arguments.Next<std::int32_t>());
            break;
        }
        case 'b':
            output.Hex(arguments.Next<std::int32_t>(), 2);
            break;
        case 'h':
            output.Hex(arguments.Next<std::int32_t>(), 4);
            break;
        case 'd':
            output.Hex(arguments.Next<std::int32_t>(), 8);
            break;
        case 'l':
            last = arguments.Next<std::int64_t>();
            output.Hex(last, 16);
            break;
        case 'p':
            output.Hex(arguments.Next<std::int64_t>(), 16);
            break;
        case 'v': {
            const char element = Read<char>(format, caller);
            if (element != 0) ++format;
            const auto* values = arguments.Next<const char*>();
            FormatVector(output, element, values, arguments.Next<std::int32_t>(), last, caller);
            break;
        }
        case 0:
            output.Char('%');
            --format;
            break;
        default:
            output.Char(type);
        }
    }
    output.Char(0);
    if (!output.Text().empty()) Write(buffer, output.Text().data(), output.Text().size(), caller);
    return output.Length() + 1;
}

}

extern "C" {

void IcuResetTracing_nid_no_patch() {
    const std::lock_guard lock(TraceLock);
    Trace = {};
    Trace.level = LevelOff;
}

void APS5_VABI utrace_entry_nid_postfix(std::int32_t number) {
    const State current = CurrentTrace();
    if (current.entry) current.entry(current.context, number);
}

void APS5_VABI utrace_exit_nid_postfix(std::int32_t number, std::int32_t returnType, ...) {
    const State current = CurrentTrace();
    if (!current.exit) return;
    const char* format = nullptr;
    switch (returnType) {
    case 0:
        format = "Returns.";
        break;
    case ExitInt32:
        format = "Returns %d.";
        break;
    case ExitStatus:
        format = "Returns.  Status = %d.";
        break;
    case ExitInt32 | ExitStatus:
        format = "Returns %d.  Status = %d.";
        break;
    case ExitPointer | ExitStatus:
        format = "Returns %d.  Status = %p.";
        break;
    default:
        NotImplemented_nid_no_patch(__func__);
    }
#ifdef _WIN32
    __builtin_sysv_va_list arguments;
    __builtin_sysv_va_start(arguments, returnType);
#else
    std::va_list arguments;
    va_start(arguments, returnType);
#endif
    current.exit(current.context, number, format, reinterpret_cast<VaList*>(arguments));
#ifdef _WIN32
    __builtin_sysv_va_end(arguments);
#else
    va_end(arguments);
#endif
}

void APS5_VABI utrace_data_nid_postfix(std::int32_t number, std::int32_t level, const char* format, ...) {
    const State current = CurrentTrace();
    if (!current.data) return;
#ifdef _WIN32
    __builtin_sysv_va_list arguments;
    __builtin_sysv_va_start(arguments, format);
#else
    std::va_list arguments;
    va_start(arguments, format);
#endif
    current.data(current.context, number, level, format, reinterpret_cast<VaList*>(arguments));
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
    const auto length = Format(buffer, capacity, indent, format, reinterpret_cast<const VaList*>(arguments), __func__);
#ifdef _WIN32
    __builtin_sysv_va_end(arguments);
#else
    va_end(arguments);
#endif
    return length;
}

void APS5_VABI utrace_setFunctions_nid_postfix(const void* context, Icu::TraceEntry entry, Icu::TraceExit exit, Icu::TraceData data) {
    const std::lock_guard lock(TraceLock);
    Trace.entry = entry;
    Trace.exit = exit;
    Trace.data = data;
    Trace.context = context;
}

void APS5_VABI utrace_getFunctions_nid_postfix(const void** context, Icu::TraceEntry* entry, Icu::TraceExit* exit, Icu::TraceData* data) {
    if (!context || !entry || !exit || !data) APS5_INVALID_ARG_EX;
    const State current = CurrentTrace();
    Write(entry, &current.entry, sizeof(current.entry), __func__);
    Write(exit, &current.exit, sizeof(current.exit), __func__);
    Write(data, &current.data, sizeof(current.data), __func__);
    Write(context, &current.context, sizeof(current.context), __func__);
}

void APS5_VABI utrace_setLevel_nid_postfix(std::int32_t level) {
    const std::lock_guard lock(TraceLock);
    Trace.level = std::clamp(level, LevelOff, LevelVerbose);
}

std::int32_t APS5_VABI utrace_getLevel_nid_postfix() {
    return CurrentTrace().level;
}

const char* APS5_VABI utrace_functionName_nid_postfix(std::int32_t number) {
    if (const auto* name = NameIn(FunctionNames, number, 0)) return name;
    if (const auto* name = NameIn(ConversionNames, number, ConversionStart)) return name;
    if (const auto* name = NameIn(CollationNames, number, CollationStart)) return name;
    if (const auto* name = NameIn(DataNames, number, DataStart)) return name;
    return "[BOGUS Trace Function Number]";
}

}
