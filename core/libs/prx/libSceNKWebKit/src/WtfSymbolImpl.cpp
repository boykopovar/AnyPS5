// Derived from Source/WTF/wtf/text/SymbolImpl.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
/*
 * Copyright (C) 2016 Yusuke Suzuki <utatane.tea@gmail.com>.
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

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <new>
#include <stdexcept>

namespace {

using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::SymbolImpl;
using NKWebKit::WtfAbi::SymbolImplRef;

constexpr unsigned StringImplFlagCount = 8u;
constexpr unsigned SymbolHashFlag = 1u << 31;
constexpr unsigned RefCountIncrement = 2u;
constexpr unsigned BufferOwnershipMask = 3u;
constexpr unsigned BufferSubstring = 2u;
constexpr unsigned Flag8BitBuffer = 1u << 2;
constexpr unsigned StringSymbol = 1u << 5;
constexpr unsigned SymbolFlagDefault = 0u;
constexpr unsigned SymbolFlagIsNullSymbol = 1u;

std::atomic<unsigned> nextHashForSymbol{0};

}  // namespace

extern "C" unsigned APS5_VABI _ZN3WTF10SymbolImpl17nextHashForSymbolEv() {
    unsigned current = nextHashForSymbol.load(std::memory_order_relaxed);
    unsigned next;
    do {
        next = (current + (1u << StringImplFlagCount)) | SymbolHashFlag;
    } while (!nextHashForSymbol.compare_exchange_weak(current, next, std::memory_order_relaxed));
    return next;
}

extern "C" SymbolImplRef APS5_VABI _ZN3WTF10SymbolImpl16createNullSymbolEv() {
    StringImpl* empty = NKWebKit::WtfAbi::EmptyStringImpl();
    if (!empty || !empty->data) {
        throw std::runtime_error("WTF::SymbolImpl::createNullSymbol: missing empty string");
    }
    void* storage = _ZN3WTF10fastMallocEm(sizeof(SymbolImpl));
    if (!storage) {
        NKWebKit::WtfAbi::Release(empty);
        throw std::bad_alloc();
    }
    const unsigned hash = _ZN3WTF10SymbolImpl17nextHashForSymbolEv();
    auto* symbol = new (storage) SymbolImpl{
        StringImpl{RefCountIncrement, 0u, empty->data, Flag8BitBuffer | StringSymbol | BufferSubstring},
        empty,
        hash,
        SymbolFlagIsNullSymbol,
    };
    return SymbolImplRef(symbol);
}

extern "C" SymbolImplRef APS5_VABI _ZN3WTF10SymbolImpl6createERNS_10StringImplE(StringImpl& rep) {
    StringImpl repHeader{};
    if (!GuestCopyIn_nid_no_patch(&repHeader, &rep, sizeof(repHeader))) {
        throw std::invalid_argument("WTF::SymbolImpl::create: unreadable StringImpl");
    }
    if (!repHeader.data) {
        throw std::invalid_argument("WTF::SymbolImpl::create: null character buffer");
    }
    StringImpl* ownerRep = &rep;
    StringImpl ownerHeader = repHeader;
    if ((repHeader.hashAndFlags & BufferOwnershipMask) == BufferSubstring) {
        const auto* ownerSlot = reinterpret_cast<const unsigned char*>(&rep) + offsetof(SymbolImpl, owner);
        if (!GuestCopyIn_nid_no_patch(&ownerRep, ownerSlot, sizeof(ownerRep)) || !ownerRep) {
            throw std::invalid_argument("WTF::SymbolImpl::create: invalid substring owner");
        }
        if (!GuestCopyIn_nid_no_patch(&ownerHeader, ownerRep, sizeof(ownerHeader))) {
            throw std::invalid_argument("WTF::SymbolImpl::create: unreadable substring owner");
        }
        if ((ownerHeader.hashAndFlags & BufferOwnershipMask) == BufferSubstring) {
            throw std::invalid_argument("WTF::SymbolImpl::create: nested substring owner");
        }
    }
    if (ownerHeader.refCount > std::numeric_limits<unsigned>::max() - RefCountIncrement) {
        throw std::overflow_error("WTF::SymbolImpl::create: owner refCount overflow");
    }
    const GuestArena::HostWrite guard(&ownerRep->refCount, sizeof(ownerRep->refCount));
    if (!guard.Open() || !GuestWritable_nid_no_patch(&ownerRep->refCount, sizeof(ownerRep->refCount))) {
        throw std::invalid_argument("WTF::SymbolImpl::create: unwritable owner refCount");
    }
    void* storage = _ZN3WTF10fastMallocEm(sizeof(SymbolImpl));
    if (!storage) {
        throw std::bad_alloc();
    }
    ownerRep->refCount = ownerHeader.refCount + RefCountIncrement;
    const bool is8Bit = (repHeader.hashAndFlags & Flag8BitBuffer) != 0u;
    const unsigned hashAndFlags = (is8Bit ? Flag8BitBuffer : 0u) | StringSymbol | BufferSubstring;
    const unsigned hash = _ZN3WTF10SymbolImpl17nextHashForSymbolEv();
    auto* symbol = new (storage) SymbolImpl{
        StringImpl{RefCountIncrement, repHeader.length, repHeader.data, hashAndFlags},
        ownerRep,
        hash,
        SymbolFlagDefault,
    };
    return SymbolImplRef(symbol);
}
