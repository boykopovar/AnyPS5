/*
 * Copyright (C) 2017-2020 Apple Inc. All rights reserved.
 *
 * Derived from Source/WTF/wtf/WeakHashSet.h@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/src/WeakPointerSet.hpp"

#include "prx/libSceNKWebKit/include/WtfExports.hpp"

#include <atomic>
#include <new>

namespace NKWebKit::WebCoreAbi {

void ReleaseWeakImpl(DefaultWeakPtrImpl* impl) {
    if (impl && std::atomic_ref(impl->refCount).fetch_sub(1, std::memory_order_acq_rel) == 1) _ZN3WTF8fastFreeEPv(impl);
}

DefaultWeakPtrImpl* EnsureWeakImpl(DefaultWeakPtrImpl*& factory, void* object) {
    if (!factory) factory = new (_ZN3WTF10fastMallocEm(sizeof(DefaultWeakPtrImpl))) DefaultWeakPtrImpl{1, object};
    return factory;
}

void WeakPointerSetTraits::Store(Entry& entry, const Key& key) {
    std::atomic_ref(key->refCount).fetch_add(1, std::memory_order_relaxed);
    entry.impl = key;
}

void WeakPointerSet::Add(DefaultWeakPtrImpl& impl) {
    set.Add(&impl);
}

bool WeakPointerSet::Remove(DefaultWeakPtrImpl* impl) {
    if (!impl || !impl->ptr) return false;
    auto* entry = set.Find(impl);
    if (!entry) return false;
    set.Remove(entry);
    return true;
}

}
