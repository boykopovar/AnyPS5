// Derived from Source/WebCore/dom/UserGestureIndicator.cpp@08b3d0cd20ab0329b6354a6e625c44660b6fb6d6
/*
 * Copyright (C) 2010 Apple Inc. All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/include/UserGestureExports.hpp"
#include "prx/libSceNKWebKit/include/UserGestureIndicatorExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>

#include <cerrno>
#include <stdexcept>

static_assert(sizeof(WTF::Seconds) == 8);
static_assert(alignof(WTF::Seconds) == 8);
static_assert(sizeof(WebCore::UserGestureToken*) == 8);

namespace {

using NKWebKit::WebCoreAbi::DefaultWeakPtrImpl;
using NKWebKit::WebCoreAbi::TokenCallableWrapper;
using NKWebKit::WebCoreAbi::TokenFunction;
using NKWebKit::WebCoreAbi::WeakHashSet;
using NKWebKit::WebCoreAbi::WeakPtrImplWithEventTargetData;
using WebCore::DOMPasteAccessPolicy;
using WebCore::GestureScope;
using WebCore::IsPropagatedFromFetch;
using WebCore::UserGestureIndicator;
using WebCore::UserGestureToken;

constexpr std::uint64_t WeakPtrFactoryPointerMask = (std::uint64_t{1} << 48) - 1;
constexpr std::uintptr_t HashTableDeletedBucket = static_cast<std::uintptr_t>(-1);
constexpr std::size_t HashTableMetadataSize = 16;

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

template<typename T>
T ReadGuest(const T* source, const char* caller) {
    T value{};
    const ErrnoGuard saved;
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(value)))
        GuestFault_nid_no_patch(caller);
    return value;
}

template<typename T>
void WriteGuest(T* destination, const T& value, const char* caller) {
    const ErrnoGuard saved;
    if (!GuestCopyOut_nid_no_patch(destination, &value, sizeof(value)))
        GuestFault_nid_no_patch(caller);
}

void RequireWritable(void* destination, std::size_t size, const char* caller) {
    const ErrnoGuard saved;
    const GuestArena::HostWrite guard(destination, size);
    if (!guard.Open() || !GuestWritable_nid_no_patch(destination, size))
        GuestFault_nid_no_patch(caller);
}

DefaultWeakPtrImpl* WeakPtrFactoryPointer(std::uint64_t data) {
    return static_cast<DefaultWeakPtrImpl*>(reinterpret_cast<void*>(static_cast<std::uintptr_t>(data & WeakPtrFactoryPointerMask)));
}

void RefToken(UserGestureToken* token, const char* caller) {
    if (!token) return;
    const unsigned count = ReadGuest(&token->refCount, caller);
    WriteGuest(&token->refCount, count + 1, caller);
}

void DerefToken(UserGestureToken* token, const char* caller) {
    if (!token) return;
    const unsigned remaining = ReadGuest(&token->refCount, caller) - 1;
    if (remaining) {
        WriteGuest(&token->refCount, remaining, caller);
        return;
    }
    _ZN7WebCore16UserGestureTokenD1Ev(token);
    _ZN3WTF8fastFreeEPv(token);
}

void DerefDefaultWeakPtrImpl(DefaultWeakPtrImpl* impl, const char* caller) {
    if (!impl) return;
    {
        const ErrnoGuard saved;
        const GuestArena::HostWrite guard(&impl->refCount, sizeof(impl->refCount));
        if (!guard.Open() || !GuestWritable_nid_no_patch(&impl->refCount, sizeof(impl->refCount)))
            GuestFault_nid_no_patch(caller);
        std::atomic_ref<unsigned> refCount(impl->refCount);
        if (refCount.fetch_sub(1, std::memory_order_acq_rel) != 1) return;
        refCount.store(1, std::memory_order_relaxed);
    }
    _ZN3WTF8fastFreeEPv(impl);
}

bool ReleaseWeakHashSet(const WeakHashSet& set, const char* caller) {
    if (!set.table) return true;
    const unsigned size = ReadGuest(reinterpret_cast<const unsigned*>(set.table) - 1, caller);
    auto* buckets = static_cast<WeakPtrImplWithEventTargetData**>(set.table);
    for (unsigned i = 0; i < size; ++i) {
        WeakPtrImplWithEventTargetData* impl = ReadGuest(&buckets[i], caller);
        if (!impl || reinterpret_cast<std::uintptr_t>(impl) == HashTableDeletedBucket) continue;
        const unsigned count = ReadGuest(&impl->refCount, caller);
        if (count == 1) return false;
    }
    for (unsigned i = 0; i < size; ++i) {
        WeakPtrImplWithEventTargetData* impl = ReadGuest(&buckets[i], caller);
        if (!impl || reinterpret_cast<std::uintptr_t>(impl) == HashTableDeletedBucket) continue;
        const ErrnoGuard saved;
        const GuestArena::HostWrite guard(&impl->refCount, sizeof(impl->refCount));
        if (!guard.Open() || !GuestWritable_nid_no_patch(&impl->refCount, sizeof(impl->refCount)))
            GuestFault_nid_no_patch(caller);
        std::atomic_ref<unsigned> refCount(impl->refCount);
        refCount.fetch_sub(1, std::memory_order_acq_rel);
    }
    _ZN3WTF8fastFreeEPv(reinterpret_cast<unsigned char*>(set.table) - HashTableMetadataSize);
    return true;
}

void DestroyObserverVector(TokenFunction* buffer, unsigned size, const char* caller) {
    if (!buffer) return;
    for (unsigned i = 0; i < size; ++i) {
        TokenCallableWrapper* wrapper = ReadGuest(&buffer[i].callableWrapper, caller);
        if (wrapper) {
            const auto* const vtable = ReadGuest(&wrapper->vtable, caller);
            if (!vtable) GuestFault_nid_no_patch(caller);
            const auto deletingDestructor = ReadGuest(&vtable->deletingDestructor, caller);
            if (!deletingDestructor) GuestFault_nid_no_patch(caller);
            deletingDestructor(wrapper);
        }
    }
    _ZN3WTF8fastFreeEPv(buffer);
}

void DestroyToken(UserGestureToken* token, const char* thrower) {
    if (!token) throw std::invalid_argument("null WebCore::UserGestureToken");
    for (unsigned i = 0; i < ReadGuest(&token->destructionObserversSize, thrower); ++i) {
        TokenFunction* const observersBuffer = ReadGuest(&token->destructionObserversBuffer, thrower);
        TokenCallableWrapper* wrapper = ReadGuest(&observersBuffer[i].callableWrapper, thrower);
        if (!wrapper) APS5_INVALID_ARG_EX;
        const auto* const vtable = ReadGuest(&wrapper->vtable, thrower);
        if (!vtable) GuestFault_nid_no_patch(thrower);
        const auto call = ReadGuest(&vtable->call, thrower);
        if (!call) GuestFault_nid_no_patch(thrower);
        call(wrapper, *token);
    }
    const WeakHashSet impacted = ReadGuest(&token->documentsImpactedByUserGesture, thrower);
    if (!ReleaseWeakHashSet(impacted, thrower)) {
        NotImplemented_nid_no_patch(thrower);
    }
    DestroyObserverVector(ReadGuest(&token->destructionObserversBuffer, thrower), ReadGuest(&token->destructionObserversSize, thrower), thrower);
    DefaultWeakPtrImpl* factoryImpl = WeakPtrFactoryPointer(ReadGuest(&token->weakPtrFactoryData, thrower));
    if (factoryImpl) {
        void* const nullPtr = nullptr;
        WriteGuest(&factoryImpl->ptr, nullPtr, thrower);
    }
    DerefDefaultWeakPtrImpl(factoryImpl, thrower);
}

void DestroyIndicator(UserGestureIndicator* self, const char* caller) {
    if (!self) throw std::invalid_argument("null WebCore::UserGestureIndicator");
    UserGestureToken* previous = ReadGuest(&self->previousToken, caller);
    if (_ZN3WTF12isMainThreadEv()) {
        UserGestureToken* current = NKWebKit::UserGesture::CurrentToken();
        if (current) {
            WriteGuest(&current->domPasteAccessPolicy, DOMPasteAccessPolicy::NotRequestedYet, caller);
            WriteGuest(&current->scope, GestureScope::All, caller);
            WriteGuest(&current->isPropagatedFromFetch, IsPropagatedFromFetch::No, caller);
        }
        RefToken(previous, caller);
        DerefToken(current, caller);
        NKWebKit::UserGesture::CurrentToken() = previous;
    }
    DerefToken(previous, caller);
}

void ConstructIndicator(UserGestureIndicator* self, const NKWebKit::WebCoreAbi::UserGestureTokenRef* tokenRef, GestureScope scope, IsPropagatedFromFetch isPropagatedFromFetch, const char* caller) {
    if (!self) throw std::invalid_argument("null WebCore::UserGestureIndicator");
    if (!tokenRef) throw std::invalid_argument("null WTF::RefPtr<UserGestureToken>");
    UserGestureToken* const nullToken = nullptr;
    WriteGuest(&self->previousToken, nullToken, caller);
    if (!_ZN3WTF12isMainThreadEv()) return;
    UserGestureToken* previous = NKWebKit::UserGesture::CurrentToken();
    RefToken(previous, caller);
    WriteGuest(&self->previousToken, previous, caller);
    UserGestureToken* token = ReadGuest(&tokenRef->ptr, caller);
    if (token) {
        WriteGuest(&token->scope, scope, caller);
        WriteGuest(&token->isPropagatedFromFetch, isPropagatedFromFetch, caller);
        UserGestureToken* replaced = NKWebKit::UserGesture::CurrentToken();
        NKWebKit::UserGesture::CurrentToken() = token;
        RefToken(token, caller);
        DerefToken(replaced, caller);
    }
}

}  // namespace

namespace NKWebKit::UserGesture {

WebCore::UserGestureToken*& CurrentToken() {
    static WebCore::UserGestureToken* token = nullptr;
    return token;
}

WTF::Seconds& MaximumIntervalForUserGestureForwardingForFetch() {
    static WTF::Seconds interval{10.0};
    return interval;
}

}  // namespace NKWebKit::UserGesture

extern "C" {

void APS5_VABI _ZN7WebCore16UserGestureToken60setMaximumIntervalForUserGestureForwardingForFetchForTestingEN3WTF7SecondsE(WTF::Seconds value) {
    NKWebKit::UserGesture::MaximumIntervalForUserGestureForwardingForFetch() = value;
}

WebCore::UserGestureToken** APS5_VABI _ZN7WebCore20UserGestureIndicator18currentUserGestureEv(WebCore::UserGestureToken** result) {
    if (!result) throw std::invalid_argument("currentUserGesture: null result");
    WebCore::UserGestureToken* none = nullptr;
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(result, &none, sizeof(none));
    errno = savedErrno;
    if (!copied) throw std::invalid_argument("currentUserGesture: unwritable result");
    if (!_ZN3WTF12isMainThreadEv()) {
        return result;
    }
    if (NKWebKit::UserGesture::CurrentToken()) {
        NotImplemented_nid_no_patch(__func__);
    }
    return result;
}

bool APS5_VABI _ZN7WebCore20UserGestureIndicator21processingUserGestureEv() {
    if (!_ZN3WTF12isMainThreadEv()) {
        return false;
    }
    if (NKWebKit::UserGesture::CurrentToken()) {
        NotImplemented_nid_no_patch(__func__);
    }
    return false;
}

bool APS5_VABI _ZN7WebCore20UserGestureIndicator29processingUserGestureForMediaEv() {
    if (!_ZN3WTF12isMainThreadEv()) {
        return false;
    }
    if (NKWebKit::UserGesture::CurrentToken()) {
        NotImplemented_nid_no_patch(__func__);
    }
    return false;
}

void APS5_VABI _ZN7WebCore20UserGestureIndicatorC1EN3WTF6RefPtrINS_16UserGestureTokenENS1_13DumbPtrTraitsIS3_EEEENS3_12GestureScopeENS3_21IsPropagatedFromFetchE(UserGestureIndicator* self, const NKWebKit::WebCoreAbi::UserGestureTokenRef& token, GestureScope scope, IsPropagatedFromFetch isPropagatedFromFetch) {
    ConstructIndicator(self, &token, scope, isPropagatedFromFetch, __func__);
}

void APS5_VABI _ZN7WebCore20UserGestureIndicatorC2EN3WTF6RefPtrINS_16UserGestureTokenENS1_13DumbPtrTraitsIS3_EEEENS3_12GestureScopeENS3_21IsPropagatedFromFetchE(UserGestureIndicator* self, const NKWebKit::WebCoreAbi::UserGestureTokenRef& token, GestureScope scope, IsPropagatedFromFetch isPropagatedFromFetch) {
    ConstructIndicator(self, &token, scope, isPropagatedFromFetch, __func__);
}

void APS5_VABI _ZN7WebCore20UserGestureIndicatorD1Ev(UserGestureIndicator* self) {
    DestroyIndicator(self, __func__);
}

void APS5_VABI _ZN7WebCore20UserGestureIndicatorD2Ev(UserGestureIndicator* self) {
    DestroyIndicator(self, __func__);
}

void APS5_VABI _ZN7WebCore16UserGestureTokenD1Ev(UserGestureToken* self) {
    DestroyToken(self, __func__);
}

void APS5_VABI _ZN7WebCore16UserGestureTokenD2Ev(UserGestureToken* self) {
    DestroyToken(self, __func__);
}

}
