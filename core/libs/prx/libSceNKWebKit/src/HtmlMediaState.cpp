/*
 * Copyright (C) 2007-2021 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/html/HTMLMediaElement.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 */

#include "prx/libSceNKWebKit/src/HtmlMediaState.hpp"

#include "prx/libSceNKWebKit/src/ElementAttributes.hpp"

#include <unordered_map>

namespace NKWebKit::Dom {

using namespace WebCoreAbi;

namespace {

using MutedStates = std::unordered_map<const Element*, bool>;

MutedStates& KeptMutedStates() {
    static auto& states = *new MutedStates;
    return states;
}

}

bool IsMuted(const Element& media) {
    const auto state = KeptMutedStates().find(&media);
    return state == KeptMutedStates().end() ? HasAttribute(media, NodeName::mutedAttr) : state->second;
}

void KeepMediaState(const Element& element) {
    if (HasElementName(element, ElementName::HTML_audio) || HasElementName(element, ElementName::HTML_video)) KeptMutedStates().try_emplace(&element, HasAttribute(element, NodeName::mutedAttr));
}

void ForgetMediaState(const Element& element) {
    KeptMutedStates().erase(&element);
}

}
