/* Derived from Microsoft STL stl/inc/ios, stl/inc/ostream and stl/inc/xiosbase (219514876ea86491de191ceaa88632616bbc0f19) */
/* Copyright (c) Microsoft Corporation.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception */
#include "prx/libSceLibcInternal/include/StreamInit.hpp"
#include "prx/libSceLibcInternal/include/IosBase.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <exception>

extern "C" {
extern GuestLocale::Implementation* _ZSt21_sceLibcClassicLocale_nid_postfix;
}

namespace {

constexpr std::int32_t IosBadBit = 0x4;
constexpr std::int32_t IosSkipWhitespace = 0x1;
constexpr std::int32_t IosDecimal = 0x10;
constexpr std::int32_t IosUnitBuffer = 0x2000;
constexpr std::int32_t DefaultPrecision = 6;
constexpr int StreamEof = -1;
constexpr std::ptrdiff_t VirtualBaseOffsetSlot = -24;
constexpr std::size_t StreambufLockSlot = 2;
constexpr std::size_t StreambufUnlockSlot = 3;
constexpr std::size_t StreambufSyncSlot = 14;
constexpr int MaxTieDepth = 1024;

template <typename TChar>
struct BasicIos {
    GuestLocale::IosBase base;
    void* buffer;
    void* tie;
    TChar fill;
};

using WideIos = BasicIos<std::uint16_t>;

static_assert(offsetof(GuestLocale::IosBase, standardStream) == 0x08);
static_assert(offsetof(GuestLocale::IosBase, state) == 0x10);
static_assert(offsetof(GuestLocale::IosBase, flags) == 0x18);
static_assert(offsetof(GuestLocale::IosBase, locale) == 0x38);
static_assert(offsetof(WideIos, buffer) == 0x40);
static_assert(offsetof(WideIos, tie) == 0x48);
static_assert(offsetof(WideIos, fill) == 0x50);
static_assert(offsetof(BasicIos<char>, fill) == 0x50);

struct Sentry {
    void* stream;
    bool ok;
};

static_assert(offsetof(Sentry, ok) == 0x8);

template <typename T>
T Load(const T* address, const char* function) {
    T value{};
    const int savedErrno = errno;
    const bool copied = address != nullptr && GuestCopyIn_nid_no_patch(&value, address, sizeof(value));
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(function);
    return value;
}

template <typename T>
void Store(T* address, const T& value, const char* function) {
    const int savedErrno = errno;
    const bool copied = address != nullptr && GuestCopyOut_nid_no_patch(address, &value, sizeof(value));
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(function);
}

template <typename TChar>
void InitializeStream(void* self, void* buffer, bool standardStream, const char* function) {
    if (self == nullptr) GuestFault_nid_no_patch(function);
    {
        GuestLocale::GlobalLocaleHold global;
        global.locale = LibcAcquireGlobalLocale_nid_no_patch();
        if (global.locale != _ZSt21_sceLibcClassicLocale_nid_postfix) NotImplemented_nid_no_patch(function);
    }
    auto* const ios = static_cast<BasicIos<TChar>*>(self);
    Store(&ios->base.standardStream, std::int64_t{0}, function);
    Store(&ios->base.exceptions, std::int32_t{0}, function);
    Store(&ios->base.flags, IosSkipWhitespace | IosDecimal, function);
    Store(&ios->base.precision, DefaultPrecision, function);
    Store(&ios->base.width, std::int32_t{0}, function);
    Store<void*>(&ios->base.storage, nullptr, function);
    Store<void*>(&ios->base.callbacks, nullptr, function);
    Store(&ios->base.locale, &_ZSt21_sceLibcClassicLocale_nid_postfix, function);
    Store(&ios->buffer, buffer, function);
    Store<void*>(&ios->tie, nullptr, function);
    Store(&ios->fill, static_cast<TChar>(' '), function);
    Store(&ios->base.state, buffer != nullptr ? 0 : IosBadBit, function);
    if (standardStream) _ZNSt8ios_base7_AddstdEPS__nid_no_patch(&ios->base);
}

WideIos* IosOf(void* stream, const char* function) {
    const auto* const vtable = Load(static_cast<const std::byte* const*>(stream), function);
    if (vtable == nullptr) GuestFault_nid_no_patch(function);
    const auto offset = Load(reinterpret_cast<const std::ptrdiff_t*>(vtable + VirtualBaseOffsetSlot), function);
    return reinterpret_cast<WideIos*>(static_cast<std::byte*>(stream) + offset);
}

template <typename TResult>
TResult CallBuffer(void* buffer, std::size_t slot, const char* function) {
    using Method = TResult (APS5_VABI*)(void*);
    const auto* const vtable = Load(static_cast<const Method* const*>(buffer), function);
    if (vtable == nullptr) GuestFault_nid_no_patch(function);
    const auto method = Load(vtable + slot, function);
    if (method == nullptr) GuestFault_nid_no_patch(function);
    return method(buffer);
}

void CallBufferLock(WideIos* ios, std::size_t slot, const char* function) {
    if (void* const buffer = Load(&ios->buffer, function)) CallBuffer<void>(buffer, slot, function);
}

class UnlockOnUnwind {
public:
    UnlockOnUnwind(WideIos* stream, const char* caller) : ios(stream), function(caller) {}
    UnlockOnUnwind(const UnlockOnUnwind&) = delete;
    UnlockOnUnwind& operator=(const UnlockOnUnwind&) = delete;

    ~UnlockOnUnwind() {
        if (ios != nullptr) CallBufferLock(ios, StreambufUnlockSlot, function);
    }

    void Dismiss() { ios = nullptr; }

private:
    WideIos* ios;
    const char* function;
};

void Synchronize(WideIos* ios, void* buffer, const char* function) {
    if (CallBuffer<int>(buffer, StreambufSyncSlot, function) != StreamEof) return;
    _ZNSt8ios_base5clearENSt5_IosbIiE8_IostateEb_nid_no_patch(&ios->base, Load(&ios->base.state, function) | IosBadBit, false);
}

void Flush(void* stream, const char* function, int depth);

bool OpenSentry(void* stream, const char* function, int depth) {
    auto* const ios = IosOf(stream, function);
    CallBufferLock(ios, StreambufLockSlot, function);
    if (Load(&ios->base.state, function) != 0) return false;
    void* const tie = Load(&ios->tie, function);
    if (tie == nullptr || tie == stream) return true;
    UnlockOnUnwind unlock(ios, function);
    if (depth == MaxTieDepth) GuestFault_nid_no_patch(function);
    Flush(tie, function, depth + 1);
    const bool ok = Load(&ios->base.state, function) == 0;
    unlock.Dismiss();
    return ok;
}

void FlushUnitBuffered(WideIos* ios, const char* function) {
    const auto missing = NotImplementedCalls_nid_no_patch();
    try {
        if (Load(&ios->base.state, function) != 0 || (Load(&ios->base.flags, function) & IosUnitBuffer) == 0) return;
        Synchronize(ios, Load(&ios->buffer, function), function);
    } catch (const GuestFaultError&) {
        throw;
    } catch (...) {
        if (NotImplementedCalls_nid_no_patch() != missing) throw;
    }
}

void CloseSentry(void* stream, const char* function) {
    auto* const ios = IosOf(stream, function);
    if (std::uncaught_exceptions() == 0 && !_ZSt18uncaught_exceptionv_nid_no_patch()) FlushUnitBuffered(ios, function);
    CallBufferLock(ios, StreambufUnlockSlot, function);
}

void Flush(void* stream, const char* function, int depth) {
    auto* const ios = IosOf(stream, function);
    void* const buffer = Load(&ios->buffer, function);
    if (buffer == nullptr) return;
    const bool ok = OpenSentry(stream, function, depth);
    {
        UnlockOnUnwind unlock(ios, function);
        if (ok) Synchronize(ios, buffer, function);
        unlock.Dismiss();
    }
    CloseSentry(stream, function);
}

}

extern "C" {

void APS5_VABI _ZNSt9basic_iosIcSt11char_traitsIcEE4initEPSt15basic_streambufIcS1_Eb_nid_postfix(void* self, void* buffer, bool standardStream) {
    InitializeStream<char>(self, buffer, standardStream, __func__);
}

void APS5_VABI _ZNSt9basic_iosIwSt11char_traitsIwEE4initEPSt15basic_streambufIwS1_Eb_nid_postfix(void* self, void* buffer, bool standardStream) {
    InitializeStream<std::uint16_t>(self, buffer, standardStream, __func__);
}

void APS5_VABI _ZNSt13basic_ostreamIwSt11char_traitsIwEE6sentryC2ERS2__nid_postfix(void* self, void* stream) {
    auto* const sentry = static_cast<Sentry*>(self);
    if (sentry == nullptr) GuestFault_nid_no_patch(__func__);
    Store(&sentry->stream, stream, __func__);
    Store(&sentry->ok, OpenSentry(stream, __func__, 0), __func__);
}

void APS5_VABI _ZNSt13basic_ostreamIwSt11char_traitsIwEE6sentryD2Ev_nid_postfix(void* self) {
    CloseSentry(Load(static_cast<void* const*>(self), __func__), __func__);
}

}
