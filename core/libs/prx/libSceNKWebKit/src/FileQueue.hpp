#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <list>
#include <string>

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
    void Remove(Ticket ticket);
    void Release(Owner owner);
    std::size_t OpenConnections() const;

private:
    enum class State : std::uint8_t { WaitsForOthers, WaitsForConnection, Open };

    struct Entry {
        Ticket ticket;
        File file;
        State state;
    };

    std::size_t activeFilesOf(const File& file) const;
    std::size_t connectionsTo(const std::string& connection) const;
    void admitNext(const File& removed);
    void openConnections();

    std::list<Entry> entries;
    Ticket lastTicket = 0;
};

}  // namespace NKWebKit
