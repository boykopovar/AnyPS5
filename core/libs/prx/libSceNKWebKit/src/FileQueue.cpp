// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebKit/NetworkProcess/NetworkLoadScheduler.cpp
/*
 * Copyright (C) 2021 Apple Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/src/FileQueue.hpp"

#include <algorithm>
#include <utility>

namespace NKWebKit {

namespace {

constexpr std::size_t kActiveFilesBesideWhichOthersWait = 2;
constexpr std::size_t kMaximumConnections = 17;
constexpr std::size_t kMaximumConnectionsPerHost = 6;

}  // namespace

FileQueue& FileQueue::Shared() {
    static auto& queue = *new FileQueue;
    return queue;
}

FileQueue::Ticket FileQueue::Add(File file) {
    const bool waits = file.canWait && activeFilesOf(file) >= kActiveFilesBesideWhichOthersWait;
    const auto ticket = ++lastTicket;
    entries.push_back({ticket, std::move(file), waits ? State::WaitsForOthers : State::WaitsForConnection});
    openConnections();
    return ticket;
}

void FileQueue::Remove(Ticket ticket) {
    const auto entry = std::ranges::find(entries, ticket, &Entry::ticket);
    if (entry == entries.end()) return;
    const File removed = std::move(entry->file);
    entries.erase(entry);
    admitNext(removed);
    openConnections();
}

void FileQueue::Release(Owner owner) {
    for (auto& entry : entries) {
        if (entry.file.owner == owner && entry.state == State::WaitsForOthers) entry.state = State::WaitsForConnection;
    }
    openConnections();
}

std::size_t FileQueue::OpenConnections() const {
    return static_cast<std::size_t>(std::ranges::count(entries, State::Open, &Entry::state));
}

std::size_t FileQueue::activeFilesOf(const File& file) const {
    return static_cast<std::size_t>(std::ranges::count_if(entries,
        [&](const Entry& entry) { return entry.state != State::WaitsForOthers && entry.file.owner == file.owner && entry.file.host == file.host; }));
}

std::size_t FileQueue::connectionsTo(const std::string& connection) const {
    return static_cast<std::size_t>(std::ranges::count_if(entries, [&](const Entry& entry) { return entry.state == State::Open && entry.file.connection == connection; }));
}

void FileQueue::admitNext(const File& removed) {
    if (activeFilesOf(removed) >= kActiveFilesBesideWhichOthersWait) return;
    const auto next = std::ranges::find_if(entries,
        [&](const Entry& entry) { return entry.state == State::WaitsForOthers && entry.file.owner == removed.owner && entry.file.host == removed.host; });
    if (next != entries.end()) next->state = State::WaitsForConnection;
}

void FileQueue::openConnections() {
    while (OpenConnections() < kMaximumConnections) {
        const auto next = std::ranges::find_if(entries,
            [&](const Entry& entry) { return entry.state == State::WaitsForConnection && connectionsTo(entry.file.connection) < kMaximumConnectionsPerHost; });
        if (next == entries.end()) return;
        next->state = State::Open;
        const auto start = std::exchange(next->file.start, nullptr);
        start();
    }
}

}  // namespace NKWebKit
