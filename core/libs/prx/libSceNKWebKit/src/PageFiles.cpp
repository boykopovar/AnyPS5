// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/page/FrameView.cpp
/*
 * Copyright (C) 1998, 1999 Torben Weis <weis@kde.org>
 *                     1999 Lars Knoll <knoll@kde.org>
 *                     1999 Antti Koivisto <koivisto@kde.org>
 *                     2000 Dirk Mueller <mueller@kde.org>
 * Copyright (C) 2004-2019 Apple Inc. All rights reserved.
 *           (C) 2006 Graham Dennis (graham.dennis@gmail.com)
 *           (C) 2006 Alexey Proskuryakov (ap@nypop.com)
 * Copyright (C) 2009 Google Inc. All rights reserved.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 */

#include "prx/libSceNKWebKit/src/PageFiles.hpp"

#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <algorithm>

namespace NKWebKit {

PageFiles::File PageFiles::Find(const std::string& address) const {
    const auto found = filesByAddress.find(address);
    return found == filesByAddress.end() ? nullptr : found->second;
}

PageFiles::File PageFiles::Add(DocumentFile request, std::string address, const PageFile* first) {
    const auto file = std::make_shared<PageFile>();
    file->identifier = ++lastIdentifier;
    file->holdsLoad = !request.isPreload;
    file->isPreloaded = request.isPreload;
    file->requestedKind = request.kind;
    file->request = std::move(request);
    if (first) file->request.kind = first->request.kind;
    file->requestedAddress = std::move(address);
    files.push_back(file);
    if (!first) filesByAddress[file->requestedAddress] = file;
    return file;
}

void PageFiles::End(const File& file) {
    constexpr int firstErrorStatus = 400;
    file->isDone = true;
    file->isTracked = false;
    file->transfer = nullptr;
    const bool hasErrorStatus = FailsWithErrorStatus(file->request.kind) && file->response.statusCode >= firstErrorStatus;
    const bool isKept = !file->hasFailed || (file->isPreloaded && !file->isCancelled) || hasErrorStatus;
    if (!isKept && Find(file->requestedAddress) == file) filesByAddress.erase(file->requestedAddress);
    std::erase(files, file);
    FileQueue::Shared().Remove(std::exchange(file->ticket, 0));
}

void PageFiles::Close() {
    const auto closed = std::exchange(files, {});
    filesByAddress.clear();
    for (const auto& file : closed) file->transfer = nullptr;
    for (const auto& file : closed) file->isDone = true;
    std::vector<FileQueue::Ticket> tickets;
    for (const auto& file : closed) tickets.push_back(std::exchange(file->ticket, 0));
    FileQueue::Shared().Remove(tickets);
}

std::size_t PageFiles::HeldBy() const {
    return static_cast<std::size_t>(std::ranges::count_if(files, &PageFile::holdsLoad));
}

bool PageFiles::HoldsLayout(const Dom::Document& document, bool isReading) {
    constexpr std::size_t lengthOfLittleText = 200;
    std::vector<const Dom::Element*> openSheets;
    for (const auto& file : files) {
        for (const auto& use : file->uses) {
            if (use.isInactive) continue;
            if (!use.owner || IsInHead(*use.owner)) return true;
            openSheets.push_back(use.owner.Get());
        }
    }
    if (!shownText) shownText.emplace(document, lengthOfLittleText);
    if (shownText->IsPageHidden()) return true;
    if (shownText->IsReachedBefore(openSheets)) return false;
    const bool ignoresInactive = ProgramWebKitVersion() == WebKitVersion::V616;
    return isReading || std::ranges::any_of(files, [&](const File& file) { return (file->request.kind == FileKind::Sheet || file->request.kind == FileKind::Font) && !(ignoresInactive && file->request.isInactive); });
}

bool PageFiles::HasLoaded(const std::string& address) const {
    const auto file = Find(address.substr(0, address.find('#')));
    return file && file->isDone && !file->hasFailed;
}

bool PageFiles::HasTrackedFile() const {
    return std::ranges::any_of(files, &PageFile::isTracked);
}

}  // namespace NKWebKit
