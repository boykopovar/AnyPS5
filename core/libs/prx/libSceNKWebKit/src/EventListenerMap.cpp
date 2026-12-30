// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/EventListenerMap.cpp
/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004, 2005, 2006, 2007 Apple Inc. All rights reserved.
 * Copyright (C) 2006 Alexey Proskuryakov (ap@webkit.org)
 *           (C) 2007, 2008 Nikolas Zimmermann <zimmermann@kde.org>
 * Copyright (C) 2011 Andreas Kling (kling@webkit.org)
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
 */
#include "prx/libSceNKWebKit/include/DomExports.hpp"
#include "prx/libSceNKWebKit/src/GuestValue.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>

namespace {

using AtomKey = const NKWebKit::WtfAbi::StringImpl*;

struct Entry {
    AtomKey type;
    void* listeners;
};

struct MapPrefix {
    std::uintptr_t buffer;
    unsigned capacity;
    unsigned size;
};

static_assert(sizeof(MapPrefix) == 16 && offsetof(MapPrefix, size) == 12);
static_assert(sizeof(Entry) == 16 && offsetof(Entry, listeners) == 8);

}

extern "C" void* APS5_VABI _ZNK7WebCore16EventListenerMap4findERKN3WTF10AtomStringE(const void* self, const NKWebKit::WtfAbi::AtomString* eventType) {
    if (NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V616) NotImplemented_nid_no_patch(__func__);
    const auto entries = NKWebKit::LoadGuest(static_cast<const MapPrefix*>(self), __func__);
    if (!entries.size) return nullptr;
    if (!entries.buffer || entries.size > entries.capacity || entries.buffer > std::numeric_limits<std::uintptr_t>::max() - entries.size * sizeof(Entry))
        NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);

    const auto atom = NKWebKit::LoadGuest(reinterpret_cast<const AtomKey*>(eventType), __func__);
    for (unsigned i = 0; i < entries.size; ++i) {
        const auto address = entries.buffer + i * sizeof(Entry);
        const auto key = NKWebKit::LoadGuest(reinterpret_cast<const AtomKey*>(address), __func__);
        if (key == atom)
            return NKWebKit::LoadGuest(reinterpret_cast<void* const*>(address + offsetof(Entry, listeners)), __func__);
    }
    return nullptr;
}
