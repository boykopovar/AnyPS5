// Derived from WebKit/WebKit/Source/WebKit/UIProcess/API/C/WKPage.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
// Derived from WebKit/WebKit/Source/WebKit/UIProcess/WebBackForwardList.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
/*
 * Copyright (C) 2010-2020 Apple Inc. All rights reserved.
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
#include "prx/libSceNKWebKit/include/PageLoadExports.hpp"
#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/BackForwardList.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/PageLoader.hpp"
#include "prx/libSceNKWebKit/src/SessionState.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace {

class SessionFilter {
public:
    SessionFilter(const void* pageRef, void* context, WKPageSessionStateFilterCallback callback)
        : pageRef(pageRef), context(context), callback(callback) {}

    bool Keeps(const NKWebKit::BackForwardListItem& item) const {
        if (!callback) return true;
        if (!callback(pageRef, WKPageGetSessionBackForwardListItemValueType(), &item, context)) return false;
        const auto address = item.OriginalAddress();
        const auto url = address ? NKWebKit::Make<NKWebKit::URL>(*address) : nullptr;
        return callback(pageRef, WKPageGetSessionHistoryURLValueType(), url.Get(), context);
    }

private:
    const void* pageRef;
    void* context;
    WKPageSessionStateFilterCallback callback;
};

NKWebKit::SessionItem CopyState(const NKWebKit::SessionItem& item) {
    auto copy = item;
    auto& form = copy.mainFrame.form;
    if (form && form->isOfLoad && NKWebKit::ProgramWebKitVersion() != NKWebKit::WebKitVersion::V616) {
        for (auto& element : form->elements) element.kind = NKWebKit::SessionFormElement::Kind::Data;
    }
    return copy;
}

void CopyList(const NKWebKit::BackForwardList& list, const SessionFilter& filter, NKWebKit::SessionHistory& history) {
    if (!list.attached || !list.currentIndex) return;
    std::size_t currentIndex = *list.currentIndex;
    for (std::size_t index = 0; index < list.entries.size(); ++index) {
        const auto item = list.entries[index];
        if (filter.Keeps(*item)) history.items.push_back(CopyState(item->state));
        else if (currentIndex != 0 && index <= currentIndex) --currentIndex;
    }
    if (!history.items.empty()) history.currentIndex = static_cast<std::uint32_t>(std::min(currentIndex, history.items.size() - 1));
}

NKWebKit::SessionText ProvisionalAddress(const NKWebKit::Page& page) {
    const auto hasText = [](const NKWebKit::Retained<NKWebKit::URL>& url) { return url && !url->text.empty(); };
    const std::lock_guard lock(page.loadStateMutex);
    const auto& url = hasText(page.pendingAPIRequestURL) ? page.pendingAPIRequestURL : page.provisionalURL;
    return hasText(url) ? NKWebKit::ParseSessionAddress(NKWebKit::SessionTextOfAddress(url->text)) : NKWebKit::SessionText();
}

std::optional<NKWebKit::SessionHistory> HistoryOf(const void* sessionStateRef, const char* function) {
    const auto* object = NKWebKit::ToObject(sessionStateRef, function);
    if (object->Type() == NKWebKit::ObjectType::Data) return NKWebKit::ReadSessionState(static_cast<const NKWebKit::Data&>(*object));
    return NKWebKit::Cast<NKWebKit::SessionState>(sessionStateRef, function)->history;
}

}  // namespace

extern "C" {

const void* APS5_VABI WKPageCopySessionState(const void* pageRef, void* context, WKPageSessionStateFilterCallback filter) {
    constexpr std::uintptr_t kReturnsSessionState = 1;
    const auto page = NKWebKit::Retained<NKWebKit::Page>::Share(NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__));
    if (NKWebKit::ProgramWebKitVersion() != NKWebKit::WebKitVersion::V610 && !_ZN3WTF13isMainRunLoopEv()) WTFCrash();
    const auto flags = reinterpret_cast<std::uintptr_t>(context);
    const SessionFilter sessionFilter(pageRef, reinterpret_cast<void*>(flags & ~kReturnsSessionState), filter);
    const auto list = NKWebKit::Retained<NKWebKit::BackForwardList>::Share(static_cast<NKWebKit::BackForwardList*>(page->backForwardList.Get()));

    NKWebKit::SessionHistory history;
    if (list) CopyList(*list, sessionFilter, history);
    history.provisionalURL = ProvisionalAddress(*page);
    if (flags & kReturnsSessionState) return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::SessionState>(std::move(history)));
    return NKWebKit::ToRef(NKWebKit::EncodeSessionState(history));
}

void APS5_VABI WKPageRestoreFromSessionState(const void* pageRef, const void* sessionStateRef) {
    auto& loader = NKWebKit::PageLoader::OfMutable(pageRef, __func__);
    if (auto history = HistoryOf(sessionStateRef, __func__)) loader.RestoreSession(std::move(*history), __func__);
}

void APS5_VABI WKPageRestoreFromSessionStateWithoutNavigation(const void* pageRef, const void* sessionStateRef) {
    auto& loader = NKWebKit::PageLoader::OfMutable(pageRef, __func__);
    if (auto history = HistoryOf(sessionStateRef, __func__)) loader.RestoreBackForwardList(std::move(*history));
}

}
