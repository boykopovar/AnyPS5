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
    const auto ticket = ++lastTicket;
    const auto group = groups.try_emplace({file.owner, std::move(file.host)}).first;
    const auto server = servers.try_emplace(std::move(file.connection)).first;
    entries.emplace(ticket, Entry{std::move(file.start), State::WaitsForOthers, group, server});
    group->second.waiting.insert(ticket);
    ++server->second.files;
    if (!file.canWait || group->second.activeFiles < kActiveFilesBesideWhichOthersWait) waitForConnection(ticket);
    openConnections();
    return ticket;
}

FileQueue::Ticket FileQueue::Move(Ticket ticket, std::string connection, std::function<void()> start) {
    const auto movedTicket = ++lastTicket;
    const auto [previousStart, state, group, previousServer] = std::move(entryOf(ticket));
    entries.erase(ticket);
    leaveServer(ticket, state, previousServer);
    const auto server = servers.try_emplace(std::move(connection)).first;
    entries.emplace(movedTicket, Entry{std::move(start), State::WaitsForConnection, group, server});
    server->second.waiting.insert(movedTicket);
    ++server->second.files;
    updateNext(server->second);
    openConnections();
    return movedTicket;
}

void FileQueue::Remove(std::span<const Ticket> tickets) {
    for (const auto ticket : tickets) remove(ticket);
    openConnections();
}

void FileQueue::Release(Owner owner) {
    for (auto group = groups.lower_bound({owner, {}}); group != groups.end() && group->first.first == owner; ++group) {
        while (!group->second.waiting.empty()) waitForConnection(*group->second.waiting.begin());
    }
    openConnections();
}

FileQueue::Entry& FileQueue::entryOf(Ticket ticket) {
    ++steps;
    return entries.at(ticket);
}

void FileQueue::waitForConnection(Ticket ticket) {
    auto& entry = entryOf(ticket);
    auto& group = entry.group->second;
    auto& server = entry.server->second;
    group.waiting.erase(ticket);
    ++group.activeFiles;
    server.waiting.insert(ticket);
    entry.state = State::WaitsForConnection;
    updateNext(server);
}

void FileQueue::admitNext(Group& group) {
    if (group.activeFiles < kActiveFilesBesideWhichOthersWait && !group.waiting.empty()) waitForConnection(*group.waiting.begin());
}

void FileQueue::remove(Ticket ticket) {
    if (!entries.contains(ticket)) return;
    const auto [start, state, group, server] = std::move(entryOf(ticket));
    entries.erase(ticket);
    if (state == State::WaitsForOthers) group->second.waiting.erase(ticket);
    else --group->second.activeFiles;
    leaveServer(ticket, state, server);
    admitNext(group->second);
    if (!group->second.activeFiles && group->second.waiting.empty()) groups.erase(group);
}

void FileQueue::leaveServer(Ticket ticket, State state, Servers::iterator server) {
    if (state == State::Open) {
        --server->second.openConnections;
        --openCount;
    }
    server->second.waiting.erase(ticket);
    updateNext(server->second);
    if (!--server->second.files) servers.erase(server);
}

void FileQueue::updateNext(Server& server) {
    nextFiles.erase(server.next);
    const bool hasRoom = server.openConnections < kMaximumConnectionsPerHost && !server.waiting.empty();
    server.next = hasRoom ? *server.waiting.begin() : 0;
    if (hasRoom) nextFiles.insert(server.next);
}

void FileQueue::openConnections() {
    while (openCount < kMaximumConnections && !nextFiles.empty()) {
        const auto ticket = *nextFiles.begin();
        auto& entry = entryOf(ticket);
        auto& server = entry.server->second;
        server.waiting.erase(ticket);
        ++server.openConnections;
        ++openCount;
        entry.state = State::Open;
        updateNext(server);
        const auto start = std::exchange(entry.start, nullptr);
        start();
    }
}

}  // namespace NKWebKit
