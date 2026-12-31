#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <span>
#include <string>
#include <utility>

namespace NKWebKit {

class FileQueue {
public:
    using Ticket = std::uint64_t;
    using Owner = const void*;

    struct File {
        Owner owner{};
        std::string host;
        std::string connection;
        bool canWait{};
        std::function<void()> start;
    };

    static FileQueue& Shared();

    FileQueue() = default;
    FileQueue(const FileQueue&) = delete;
    FileQueue& operator=(const FileQueue&) = delete;

    Ticket Add(File file);
    Ticket Move(Ticket ticket, std::string connection, std::function<void()> start);
    void Remove(Ticket ticket) { Remove(std::span(&ticket, 1)); }
    void Remove(std::span<const Ticket> tickets);
    void Release(Owner owner);
    std::size_t OpenConnections() const { return openCount; }
    std::size_t Steps() const { return steps; }

private:
    enum class State : std::uint8_t { WaitsForOthers, WaitsForConnection, Open };

    struct Group {
        std::size_t activeFiles{};
        std::set<Ticket> waiting;
    };

    struct Server {
        std::size_t files{};
        std::size_t openConnections{};
        std::set<Ticket> waiting;
        Ticket next{};
    };

    using Groups = std::map<std::pair<Owner, std::string>, Group>;
    using Servers = std::map<std::string, Server>;

    struct Entry {
        std::function<void()> start;
        State state;
        Groups::iterator group;
        Servers::iterator server;
    };

    Entry& entryOf(Ticket ticket);
    void waitForConnection(Ticket ticket);
    void admitNext(Group& group);
    void remove(Ticket ticket);
    void leaveServer(Ticket ticket, State state, Servers::iterator server);
    void updateNext(Server& server);
    void openConnections();

    std::map<Ticket, Entry> entries;
    Groups groups;
    Servers servers;
    std::set<Ticket> nextFiles;
    std::size_t openCount = 0;
    std::size_t steps = 0;
    Ticket lastTicket = 0;
};

}  // namespace NKWebKit
