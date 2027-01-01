// Derived from icu4c/source/common/ucnv_err.cpp@049e0d6a420629ac7db77256987d083a563287b5 (ICU 78.1):
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/ucnv_err.cpp
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1998-2016, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "unicode/ucnv.h"
#include "unicode/ucnv_cb.h"
#include "unicode/ucnv_err.h"
#include "ucnv_bld.h"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

#undef ucnv_setFromUCallBack
#undef ucnv_setToUCallBack
#undef ucnv_cbFromUWriteBytes

namespace {

constexpr std::int32_t IllegalArgument = 1;

struct RestoreCallbackErrno {
    int saved = errno;
    ~RestoreCallbackErrno() { errno = saved; }
};

void ValidateReason(std::int32_t reason) {
    if (reason < 0 || reason > 7) APS5_INVALID_ARG_EX;
}

void RequireCallbackPointers(const void* arguments, std::int32_t reason, const void* error) {
    ValidateReason(reason);
    if (!arguments || !error) APS5_INVALID_ARG_EX;
}

void ClearError(std::int32_t* error, const char* caller) {
    if (!error) APS5_INVALID_ARG_EX;
    constexpr std::int32_t cleared = 0;
    if (!GuestCopyOut_nid_no_patch(error, &cleared, sizeof(cleared))) GuestFault_nid_no_patch(caller);
}

bool IsDefaultIgnorable(std::int32_t codePoint) {
    constexpr std::array<std::array<std::int32_t, 2>, 17> ranges{{
        {0x00ad, 0x00ad}, {0x034f, 0x034f}, {0x061c, 0x061c},
        {0x115f, 0x1160}, {0x17b4, 0x17b5}, {0x180b, 0x180f},
        {0x200b, 0x200f}, {0x202a, 0x202e}, {0x2060, 0x206f},
        {0x3164, 0x3164}, {0xfe00, 0xfe0f}, {0xfeff, 0xfeff},
        {0xffa0, 0xffa0}, {0xfff0, 0xfff8}, {0x1bca0, 0x1bca3},
        {0x1d173, 0x1d17a}, {0xe0000, 0xe0fff}
    }};
    for (const auto& range : ranges)
        if (codePoint >= range[0] && codePoint <= range[1]) return true;
    return false;
}

bool ContextSkips(const void* context, std::int32_t reason, const char* caller) {
    if (!context) return true;
    char option = 0;
    if (!GuestCopyIn_nid_no_patch(&option, context, sizeof(option))) GuestFault_nid_no_patch(caller);
    return option == 'i' && reason == 0;
}

struct ConverterCallBack {
    UConverter* converter = nullptr;
    bool toUnicode = false;
    Icu::ConverterFromUCallback fromU = nullptr;
    const void* fromUContext = nullptr;
    Icu::ConverterToUCallback toU = nullptr;
    const void* toUContext = nullptr;
};

std::mutex converterCallBacksMutex;
std::vector<std::unique_ptr<ConverterCallBack>> converterCallBacks;

ConverterCallBack& CallBackFor(UConverter* converter, bool toUnicode) {
    std::lock_guard lock(converterCallBacksMutex);
    for (const auto& candidate : converterCallBacks)
        if (candidate->converter == converter && candidate->toUnicode == toUnicode) return *candidate;
    converterCallBacks.push_back(std::make_unique<ConverterCallBack>());
    auto& added = *converterCallBacks.back();
    added.converter = converter;
    added.toUnicode = toUnicode;
    return added;
}

struct GuestFromU {
    Icu::ConverterFromUCallback action = nullptr;
    const void* context = nullptr;
};

struct GuestToU {
    Icu::ConverterToUCallback action = nullptr;
    const void* context = nullptr;
};

GuestFromU ReadFromU(const ConverterCallBack* callBack) {
    std::lock_guard lock(converterCallBacksMutex);
    return {callBack->fromU, callBack->fromUContext};
}

GuestToU ReadToU(const ConverterCallBack* callBack) {
    std::lock_guard lock(converterCallBacksMutex);
    return {callBack->toU, callBack->toUContext};
}

void WriteFromU(ConverterCallBack* callBack, Icu::ConverterFromUCallback action, const void* context) {
    std::lock_guard lock(converterCallBacksMutex);
    callBack->fromU = action;
    callBack->fromUContext = context;
}

void WriteToU(ConverterCallBack* callBack, Icu::ConverterToUCallback action, const void* context) {
    std::lock_guard lock(converterCallBacksMutex);
    callBack->toU = action;
    callBack->toUContext = context;
}

void RetireCallback(UConverter* converter, bool toUnicode) {
    std::lock_guard lock(converterCallBacksMutex);
    std::erase_if(converterCallBacks, [&](const auto& entry) {
        return entry->converter == converter && entry->toUnicode == toUnicode;
    });
}

struct CloneCall {
    static thread_local CloneCall* active;
    CloneCall* previous;
    UConverter* converter = nullptr;
    std::exception_ptr failure;

    CloneCall() : previous(std::exchange(active, this)) {}
    ~CloneCall() { active = previous; }
};

thread_local CloneCall* CloneCall::active = nullptr;

template<class Invoke>
void Dispatch(const ConverterCallBack* binding, UConverter* converter, bool toUnicode,
              UConverterCallbackReason reason, Invoke invoke) {
    if (reason == UCNV_CLOSE && binding->converter != converter) return;
    struct Retire {
        UConverter* converter;
        bool toUnicode;
        ~Retire() {
            if (converter) RetireCallback(converter, toUnicode);
        }
    } retire{reason == UCNV_CLOSE ? converter : nullptr, toUnicode};
    auto* call = CloneCall::active;
    if (call && reason == UCNV_CLONE && !call->converter) call->converter = converter;
    if (!call || call->converter != converter || (reason != UCNV_CLONE && reason != UCNV_CLOSE)) {
        invoke();
        return;
    }
    if (reason == UCNV_CLONE && call->failure) return;
    try {
        invoke();
    } catch (...) {
        if (!call->failure) call->failure = std::current_exception();
    }
}

void U_CALLCONV ForwardFromU(const void* context, UConverterFromUnicodeArgs* arguments, const UChar* codeUnits,
                             std::int32_t length, UChar32 codePoint, UConverterCallbackReason reason,
                             UErrorCode* error) {
    const auto* callBack = static_cast<const ConverterCallBack*>(context);
    if (!callBack) return;
    Dispatch(callBack, arguments->converter, false, reason, [&] {
        const GuestFromU guest = ReadFromU(callBack);
        if (reason == UCNV_CLONE) {
            auto* clone = arguments->converter;
            if (clone->fromUCharErrorBehaviour == ForwardFromU && clone->fromUContext == context) {
                auto& target = CallBackFor(clone, false);
                WriteFromU(&target, guest.action, guest.context);
                clone->fromUContext = &target;
            }
        }
        if (!guest.action) return;
        guest.action(guest.context, reinterpret_cast<Icu::ConverterFromUnicodeArgs*>(arguments),
                     reinterpret_cast<const char16_t*>(codeUnits), length, static_cast<std::int32_t>(codePoint),
                     static_cast<std::int32_t>(reason), reinterpret_cast<std::int32_t*>(error));
    });
}

void U_CALLCONV ForwardToU(const void* context, UConverterToUnicodeArgs* arguments, const char* codeUnits,
                           std::int32_t length, UConverterCallbackReason reason, UErrorCode* error) {
    const auto* callBack = static_cast<const ConverterCallBack*>(context);
    if (!callBack) return;
    Dispatch(callBack, arguments->converter, true, reason, [&] {
        const GuestToU guest = ReadToU(callBack);
        if (reason == UCNV_CLONE) {
            auto* clone = arguments->converter;
            if (clone->fromCharErrorBehaviour == ForwardToU && clone->toUContext == context) {
                auto& target = CallBackFor(clone, true);
                WriteToU(&target, guest.action, guest.context);
                clone->toUContext = &target;
            }
        }
        if (!guest.action) return;
        guest.action(guest.context, reinterpret_cast<Icu::ConverterToUnicodeArgs*>(arguments), codeUnits, length,
                     static_cast<std::int32_t>(reason), reinterpret_cast<std::int32_t*>(error));
    });
}

std::int32_t ReadStatus(std::int32_t* error, const char* caller) {
    std::int32_t status = 0;
    const int savedErrno = errno;
    const bool read = GuestCopyIn_nid_no_patch(&status, error, sizeof(status));
    errno = savedErrno;
    if (!read) GuestFault_nid_no_patch(caller);
    return status;
}

void WriteStatus(std::int32_t* error, std::int32_t status, std::int32_t previous, const char* caller) {
    if (status == previous) return;
    const int savedErrno = errno;
    const bool written = GuestCopyOut_nid_no_patch(error, &status, sizeof(status));
    errno = savedErrno;
    if (!written) GuestFault_nid_no_patch(caller);
}

void WriteOutput(void* destination, const void* source, std::size_t bytes, const char* caller) {
    const int savedErrno = errno;
    const bool written = GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!written) GuestFault_nid_no_patch(caller);
}

void RequireWritable(void* destination, std::size_t bytes, const char* caller) {
    const int savedErrno = errno;
    bool writable = false;
    {
        const GuestArena::HostWrite guard(destination, bytes);
        writable = guard.Open() && GuestWritable_nid_no_patch(destination, bytes);
    }
    errno = savedErrno;
    if (!writable) GuestFault_nid_no_patch(caller);
}

GuestFromU TranslateFromU(UConverterFromUCallback action, const void* context) {
    constexpr std::array<UConverterFromUCallback, 4> hostDefaults{
        UCNV_FROM_U_CALLBACK_STOP, UCNV_FROM_U_CALLBACK_SKIP, UCNV_FROM_U_CALLBACK_SUBSTITUTE,
        UCNV_FROM_U_CALLBACK_ESCAPE};
    constexpr std::array<Icu::ConverterFromUCallback, 4> guestDefaults{
        UCNV_FROM_U_CALLBACK_STOP_nid_postfix, UCNV_FROM_U_CALLBACK_SKIP_nid_postfix,
        UCNV_FROM_U_CALLBACK_SUBSTITUTE_nid_postfix, UCNV_FROM_U_CALLBACK_ESCAPE_nid_postfix};
    if (action == ForwardFromU) {
        std::lock_guard lock(converterCallBacksMutex);
        for (const auto& candidate : converterCallBacks)
            if (candidate.get() == context) return {candidate->fromU, candidate->fromUContext};
        return {nullptr, context};
    }
    for (std::size_t index = 0; index < hostDefaults.size(); ++index)
        if (action == hostDefaults[index]) return {guestDefaults[index], context};
    return {nullptr, context};
}

GuestToU TranslateToU(UConverterToUCallback action, const void* context) {
    constexpr std::array<UConverterToUCallback, 4> hostDefaults{
        UCNV_TO_U_CALLBACK_STOP, UCNV_TO_U_CALLBACK_SKIP, UCNV_TO_U_CALLBACK_SUBSTITUTE, UCNV_TO_U_CALLBACK_ESCAPE};
    constexpr std::array<Icu::ConverterToUCallback, 4> guestDefaults{
        UCNV_TO_U_CALLBACK_STOP_nid_postfix, UCNV_TO_U_CALLBACK_SKIP_nid_postfix,
        UCNV_TO_U_CALLBACK_SUBSTITUTE_nid_postfix, UCNV_TO_U_CALLBACK_ESCAPE_nid_postfix};
    if (action == ForwardToU) {
        std::lock_guard lock(converterCallBacksMutex);
        for (const auto& candidate : converterCallBacks)
            if (candidate.get() == context) return {candidate->toU, candidate->toUContext};
        return {nullptr, context};
    }
    for (std::size_t index = 0; index < hostDefaults.size(); ++index)
        if (action == hostDefaults[index]) return {guestDefaults[index], context};
    return {nullptr, context};
}

void StoreCallback(void* action, const void* actionValue, std::size_t actionBytes, const void** context,
                   const void* contextValue) {
    const int savedErrno = errno;
    bool stored = false;
    {
        const GuestArena::HostWrite actionAccess(action, actionBytes);
        const GuestArena::HostWrite contextAccess(context, sizeof(*context));
        stored = actionAccess.Open() && contextAccess.Open() && GuestWritable_nid_no_patch(action, actionBytes) &&
                 GuestWritable_nid_no_patch(context, sizeof(*context)) &&
                 GuestCopyOut_nid_no_patch(action, actionValue, actionBytes) &&
                 GuestCopyOut_nid_no_patch(context, &contextValue, sizeof(contextValue));
    }
    errno = savedErrno;
    if (!stored) APS5_INVALID_ARG_EX;
}

}

extern "C" {

Icu::Converter* APS5_VABI ucnv_safeClone_nid_postfix(const Icu::Converter* converter, void* buffer,
                                                     std::int32_t* capacity, std::int32_t* error) {
    RestoreCallbackErrno restore;
    if (!error) return nullptr;
    const auto incoming = ReadStatus(error, __func__);
    if (incoming > 0) return nullptr;
    if (!converter) {
        WriteStatus(error, IllegalArgument, incoming, __func__);
        return nullptr;
    }
    const auto* source = reinterpret_cast<const UConverter*>(converter);
    auto status = static_cast<UErrorCode>(incoming);
    const auto supplied = capacity ? ReadStatus(capacity, __func__) : 1;
    auto size = supplied;
    std::optional<GuestArena::HostWrite> guard;
    if (supplied > 0) {
        std::int32_t needed = 0;
        ucnv_safeClone(source, nullptr, &needed, &status);
        if (U_FAILURE(status)) {
            WriteStatus(error, status, incoming, __func__);
            return nullptr;
        }
        const auto address = reinterpret_cast<std::uintptr_t>(buffer);
        const auto padding = -address % alignof(UConverter);
        if (buffer && needed <= supplied && padding <= static_cast<std::uintptr_t>(supplied - needed)) {
            if (address > UINTPTR_MAX - padding) GuestFault_nid_no_patch(__func__);
            auto* start = reinterpret_cast<void*>(address + padding);
            guard.emplace(start, needed);
            if (!guard->Open() || !GuestWritable_nid_no_patch(start, needed)) GuestFault_nid_no_patch(__func__);
        } else {
            buffer = nullptr;
            if (capacity) RequireWritable(capacity, sizeof(*capacity), __func__);
            RequireWritable(error, sizeof(*error), __func__);
        }
    }
    CloneCall call;
    std::unique_ptr<UConverter, decltype(&ucnv_close)> copy(ucnv_safeClone(source, buffer, &size, &status), ucnv_close);
    if (call.failure) std::rethrow_exception(call.failure);
    if (capacity && (supplied <= 0 || size != supplied)) WriteOutput(capacity, &size, sizeof(size), __func__);
    WriteStatus(error, status, incoming, __func__);
    return reinterpret_cast<Icu::Converter*>(copy.release());
}

void APS5_VABI ucnv_cbFromUWriteBytes(Icu::ConverterFromUnicodeArgs* arguments, const char* source,
                                     std::int32_t length, std::int32_t offsetIndex, std::int32_t* error) {
    const RestoreCallbackErrno restore;
    std::int32_t status = 0;
    if (!GuestCopyIn_nid_no_patch(&status, error, sizeof(status))) APS5_INVALID_ARG_EX;
    if (status > 0) return;
    if (!arguments) APS5_INVALID_ARG_EX;
    if (length <= 0) return;

    UConverterFromUnicodeArgs native{};
    if (!GuestCopyIn_nid_no_patch(&native, arguments, sizeof(native))) APS5_INVALID_ARG_EX;
    const auto start = reinterpret_cast<std::uintptr_t>(native.target);
    const auto limit = reinterpret_cast<std::uintptr_t>(native.targetLimit);
    if (limit < start) APS5_INVALID_ARG_EX;
    const auto requested = static_cast<std::size_t>(length);
    const auto transferred = (std::min)(requested, static_cast<std::size_t>(limit - start));
    const auto remaining = requested - transferred;
    const bool bufferRemainder = remaining > 0 && native.converter;
    if (bufferRemainder && remaining > sizeof(UConverter::charErrorBuffer)) APS5_INVALID_ARG_EX;
    const GuestArena::HostWrite argumentAccess(arguments, sizeof(native));
    const GuestArena::HostWrite targetAccess(native.target, transferred);
    const GuestArena::HostWrite offsetAccess(native.offsets, native.offsets ? transferred * sizeof(std::int32_t) : 0);
    const GuestArena::HostWrite converterAccess(native.converter, bufferRemainder ? sizeof(UConverter) : 0);
    const GuestArena::HostWrite errorAccess(error, remaining ? sizeof(*error) : 0);
    if (!argumentAccess.Open() || !targetAccess.Open() || !offsetAccess.Open() ||
        !converterAccess.Open() || !errorAccess.Open() ||
        !GuestWritable_nid_no_patch(arguments, sizeof(native)) ||
        (bufferRemainder && !GuestWritable_nid_no_patch(native.converter, sizeof(UConverter)))) APS5_INVALID_ARG_EX;
    if (!GuestReadable_nid_no_patch(source, bufferRemainder ? requested : transferred) ||
        !GuestWritable_nid_no_patch(native.target, transferred) ||
        (native.offsets && !GuestWritable_nid_no_patch(native.offsets, transferred * sizeof(std::int32_t))) ||
        (remaining && !GuestWritable_nid_no_patch(error, sizeof(*error)))) APS5_INVALID_ARG_EX;

    U_ICU_ENTRY_POINT_RENAME(ucnv_cbFromUWriteBytes)(reinterpret_cast<UConverterFromUnicodeArgs*>(arguments),
                                                   source, length, offsetIndex, reinterpret_cast<UErrorCode*>(error));
}

void APS5_VABI UCNV_FROM_U_CALLBACK_STOP_nid_postfix(const void*, Icu::ConverterFromUnicodeArgs*, const char16_t*, std::int32_t, std::int32_t codePoint, std::int32_t reason, std::int32_t* error) {
    ValidateReason(reason);
    if (reason == 0 && IsDefaultIgnorable(codePoint)) ClearError(error, __func__);
}

void APS5_VABI UCNV_FROM_U_CALLBACK_SKIP_nid_postfix(const void* context, Icu::ConverterFromUnicodeArgs*, const char16_t*, std::int32_t, std::int32_t codePoint, std::int32_t reason, std::int32_t* error) {
    ValidateReason(reason);
    if (reason <= 2 && ((reason == 0 && IsDefaultIgnorable(codePoint)) || ContextSkips(context, reason, __func__))) ClearError(error, __func__);
}

void APS5_VABI UCNV_TO_U_CALLBACK_STOP_nid_postfix(const void*, Icu::ConverterToUnicodeArgs*, const char*, std::int32_t, std::int32_t reason, std::int32_t*) {
    ValidateReason(reason);
}

void APS5_VABI UCNV_TO_U_CALLBACK_SKIP_nid_postfix(const void* context, Icu::ConverterToUnicodeArgs*, const char*, std::int32_t, std::int32_t reason, std::int32_t* error) {
    ValidateReason(reason);
    if (reason <= 2 && ContextSkips(context, reason, __func__)) ClearError(error, __func__);
}

void APS5_VABI UCNV_FROM_U_CALLBACK_SUBSTITUTE_nid_postfix(const void* context, Icu::ConverterFromUnicodeArgs* arguments, const char16_t* codeUnits, std::int32_t length, std::int32_t codePoint, std::int32_t reason, std::int32_t* error) {
    RequireCallbackPointers(arguments, reason, error);
    UCNV_FROM_U_CALLBACK_SUBSTITUTE(context, reinterpret_cast<UConverterFromUnicodeArgs*>(arguments), reinterpret_cast<const UChar*>(codeUnits), length, codePoint, static_cast<UConverterCallbackReason>(reason), reinterpret_cast<UErrorCode*>(error));
}

void APS5_VABI UCNV_FROM_U_CALLBACK_ESCAPE_nid_postfix(const void* context, Icu::ConverterFromUnicodeArgs* arguments, const char16_t* codeUnits, std::int32_t length, std::int32_t codePoint, std::int32_t reason, std::int32_t* error) {
    RequireCallbackPointers(arguments, reason, error);
    if (!codeUnits && length > 0) APS5_INVALID_ARG_EX;
    UCNV_FROM_U_CALLBACK_ESCAPE(context, reinterpret_cast<UConverterFromUnicodeArgs*>(arguments), reinterpret_cast<const UChar*>(codeUnits), length, codePoint, static_cast<UConverterCallbackReason>(reason), reinterpret_cast<UErrorCode*>(error));
}

void APS5_VABI UCNV_TO_U_CALLBACK_SUBSTITUTE_nid_postfix(const void* context, Icu::ConverterToUnicodeArgs* arguments, const char* codeUnits, std::int32_t length, std::int32_t reason, std::int32_t* error) {
    RequireCallbackPointers(arguments, reason, error);
    UCNV_TO_U_CALLBACK_SUBSTITUTE(context, reinterpret_cast<UConverterToUnicodeArgs*>(arguments), codeUnits, length, static_cast<UConverterCallbackReason>(reason), reinterpret_cast<UErrorCode*>(error));
}

void APS5_VABI UCNV_TO_U_CALLBACK_ESCAPE_nid_postfix(const void* context, Icu::ConverterToUnicodeArgs* arguments, const char* codeUnits, std::int32_t length, std::int32_t reason, std::int32_t* error) {
    RequireCallbackPointers(arguments, reason, error);
    if (!codeUnits && length > 0) APS5_INVALID_ARG_EX;
    UCNV_TO_U_CALLBACK_ESCAPE(context, reinterpret_cast<UConverterToUnicodeArgs*>(arguments), codeUnits, length, static_cast<UConverterCallbackReason>(reason), reinterpret_cast<UErrorCode*>(error));
}

void APS5_VABI ucnv_cbFromUWriteSub_nid_postfix(Icu::ConverterFromUnicodeArgs* arguments, std::int32_t offsetIndex, std::int32_t* error) {
    ucnv_cbFromUWriteSub(reinterpret_cast<UConverterFromUnicodeArgs*>(arguments), offsetIndex, reinterpret_cast<UErrorCode*>(error));
}

void APS5_VABI ucnv_cbFromUWriteUChars_nid_postfix(Icu::ConverterFromUnicodeArgs* arguments, const char16_t** source, const char16_t* sourceLimit, std::int32_t offsetIndex, std::int32_t* error) {
    const RestoreCallbackErrno restore;
    std::int32_t status = 0;
    if (!GuestCopyIn_nid_no_patch(&status, error, sizeof(status))) APS5_INVALID_ARG_EX;
    if (status > 0) return;
    UConverterFromUnicodeArgs native{};
    const char16_t* input = nullptr;
    if (!GuestCopyIn_nid_no_patch(&native, arguments, sizeof(native)) ||
        !GuestCopyIn_nid_no_patch(&input, source, sizeof(input))) APS5_INVALID_ARG_EX;
    const auto target = reinterpret_cast<std::uintptr_t>(native.target);
    const auto targetLimit = reinterpret_cast<std::uintptr_t>(native.targetLimit);
    const auto inputStart = reinterpret_cast<std::uintptr_t>(input);
    const auto inputLimit = reinterpret_cast<std::uintptr_t>(sourceLimit);
    if (targetLimit < target || inputLimit < inputStart ||
        targetLimit - target > SIZE_MAX / sizeof(std::int32_t)) APS5_INVALID_ARG_EX;
    const auto capacity = static_cast<std::size_t>(targetLimit - target);
    if (inputStart == inputLimit && inputLimit != UINTPTR_MAX && capacity <= INT32_MAX && native.converter) {
        UConverter state{};
        if (!GuestCopyIn_nid_no_patch(&state, native.converter, sizeof(state))) APS5_INVALID_ARG_EX;
        if (state.charErrorBufferLength <= 0 && state.preFromULength >= 0) return;
    }
    const GuestArena::HostWrite argumentAccess(arguments, sizeof(native));
    const GuestArena::HostWrite sourceAccess(source, sizeof(*source));
    const GuestArena::HostWrite targetAccess(native.target, capacity);
    const GuestArena::HostWrite offsetAccess(native.offsets, native.offsets ? capacity * sizeof(std::int32_t) : 0);
    const GuestArena::HostWrite converterAccess(native.converter, sizeof(UConverter));
    const GuestArena::HostWrite errorAccess(error, sizeof(*error));
    if (!argumentAccess.Open() || !sourceAccess.Open() || !targetAccess.Open() ||
        !offsetAccess.Open() || !converterAccess.Open() || !errorAccess.Open() ||
        !GuestWritable_nid_no_patch(arguments, sizeof(native)) ||
        !GuestWritable_nid_no_patch(source, sizeof(*source)) ||
        !GuestWritable_nid_no_patch(native.target, capacity) ||
        (native.offsets && !GuestWritable_nid_no_patch(native.offsets, capacity * sizeof(std::int32_t))) ||
        !GuestWritable_nid_no_patch(native.converter, sizeof(UConverter)) ||
        !GuestWritable_nid_no_patch(error, sizeof(*error)) ||
        !GuestReadable_nid_no_patch(input, inputLimit - inputStart)) APS5_INVALID_ARG_EX;
    ucnv_cbFromUWriteUChars(reinterpret_cast<UConverterFromUnicodeArgs*>(arguments), reinterpret_cast<const UChar**>(source), reinterpret_cast<const UChar*>(sourceLimit), offsetIndex, reinterpret_cast<UErrorCode*>(error));
}

void APS5_VABI ucnv_getFromUCallBack_nid_postfix(const UConverter* converter, Icu::ConverterFromUCallback* action,
                                                 const void** context) {
    if (!converter || !action || !context) GuestFault_nid_no_patch(__func__);
    UConverterFromUCallback hostAction = nullptr;
    const void* hostContext = nullptr;
    ucnv_getFromUCallBack(converter, &hostAction, &hostContext);
    const GuestFromU current = TranslateFromU(hostAction, hostContext);
    StoreCallback(action, &current.action, sizeof(current.action), context, current.context);
}

void APS5_VABI ucnv_getToUCallBack_nid_postfix(const UConverter* converter, Icu::ConverterToUCallback* action,
                                               const void** context) {
    if (!converter || !action || !context) GuestFault_nid_no_patch(__func__);
    UConverterToUCallback hostAction = nullptr;
    const void* hostContext = nullptr;
    ucnv_getToUCallBack(converter, &hostAction, &hostContext);
    const GuestToU current = TranslateToU(hostAction, hostContext);
    StoreCallback(action, &current.action, sizeof(current.action), context, current.context);
}

void APS5_VABI ucnv_setFromUCallBack(UConverter* converter, Icu::ConverterFromUCallback newAction, const void* newContext,
                                     Icu::ConverterFromUCallback* oldAction, const void** oldContext,
                                     std::int32_t* error) {
    if (!error) return;
    const std::int32_t incoming = ReadStatus(error, __func__);
    if (incoming > 0) return;
    if (!converter) {
        WriteStatus(error, IllegalArgument, incoming, __func__);
        return;
    }
    if (oldAction) RequireWritable(oldAction, sizeof(*oldAction), __func__);
    if (oldContext) RequireWritable(oldContext, sizeof(*oldContext), __func__);

    ConverterCallBack* callBack = nullptr;
    const void* installed = newContext;
    if (newAction) {
        callBack = &CallBackFor(converter, false);
        installed = callBack;
    }
    UConverterFromUCallback hostOldAction = nullptr;
    const void* hostOldContext = nullptr;
    auto status = static_cast<UErrorCode>(incoming);
    U_ICU_ENTRY_POINT_RENAME(ucnv_setFromUCallBack)(converter, newAction ? ForwardFromU : nullptr, installed,
                                                    &hostOldAction, &hostOldContext, &status);
    const GuestFromU previous = TranslateFromU(hostOldAction, hostOldContext);
    if (U_SUCCESS(status)) {
        if (callBack) WriteFromU(callBack, newAction, newContext);
        else RetireCallback(converter, false);
    }
    if (oldAction) WriteOutput(oldAction, &previous.action, sizeof(previous.action), __func__);
    if (oldContext) WriteOutput(oldContext, &previous.context, sizeof(previous.context), __func__);
    WriteStatus(error, static_cast<std::int32_t>(status), incoming, __func__);
}

void APS5_VABI ucnv_setToUCallBack(UConverter* converter, Icu::ConverterToUCallback newAction, const void* newContext,
                                   Icu::ConverterToUCallback* oldAction, const void** oldContext, std::int32_t* error) {
    if (!error) return;
    const std::int32_t incoming = ReadStatus(error, __func__);
    if (incoming > 0) return;
    if (!converter) {
        WriteStatus(error, IllegalArgument, incoming, __func__);
        return;
    }
    if (oldAction) RequireWritable(oldAction, sizeof(*oldAction), __func__);
    if (oldContext) RequireWritable(oldContext, sizeof(*oldContext), __func__);

    ConverterCallBack* callBack = nullptr;
    const void* installed = newContext;
    if (newAction) {
        callBack = &CallBackFor(converter, true);
        installed = callBack;
    }
    UConverterToUCallback hostOldAction = nullptr;
    const void* hostOldContext = nullptr;
    auto status = static_cast<UErrorCode>(incoming);
    U_ICU_ENTRY_POINT_RENAME(ucnv_setToUCallBack)(converter, newAction ? ForwardToU : nullptr, installed,
                                                  &hostOldAction, &hostOldContext, &status);
    const GuestToU previous = TranslateToU(hostOldAction, hostOldContext);
    if (U_SUCCESS(status)) {
        if (callBack) WriteToU(callBack, newAction, newContext);
        else RetireCallback(converter, true);
    }
    if (oldAction) WriteOutput(oldAction, &previous.action, sizeof(previous.action), __func__);
    if (oldContext) WriteOutput(oldContext, &previous.context, sizeof(previous.context), __func__);
    WriteStatus(error, static_cast<std::int32_t>(status), incoming, __func__);
}

}
