#include "InspectorTestSupport.hpp"

#include "prx/libSceNKWebKit/src/InspectorScriptDebugServerAbi.hpp"

using namespace InspectorTest;
using NKWebKit::InspectorAbi::ScriptDebugServer;

namespace {

struct RawAction {
    int type;
    int identifier;
    StringImpl* data;
};

struct RawActions {
    std::uint64_t breakpoint;
    RawAction* actions;
    unsigned capacity;
    unsigned count;
};

static_assert(sizeof(RawActions) == sizeof(NKWebKit::InspectorAbi::BreakpointActions));

constexpr std::uint64_t Deleted = 0xffffffffffffffff;

struct Bucket {
    unsigned index;
    std::uint64_t breakpoint;
    unsigned actionCount;
};

struct Server {
    ScriptDebugServer object{};
    String data = Make("probe");
    unsigned references = data.impl->refCount;

    Server(unsigned size, std::initializer_list<Bucket> buckets) {
        auto* const metadata = static_cast<unsigned*>(_ZN3WTF16fastZeroedMallocEm(16 + size * sizeof(RawActions)));
        metadata[1] = static_cast<unsigned>(buckets.size());
        metadata[2] = size - 1;
        metadata[3] = size;
        object.breakpointActions = reinterpret_cast<NKWebKit::InspectorAbi::BreakpointActions*>(metadata + 4);
        for (const Bucket& bucket : buckets) {
            RawActions& entry = Table()[bucket.index];
            const unsigned count = bucket.actionCount;
            entry = {bucket.breakpoint, count ? static_cast<RawAction*>(_ZN3WTF10fastMallocEm(count * sizeof(RawAction))) : nullptr, count, count};
            for (unsigned i = 0; i < count; ++i) entry.actions[i] = {3, static_cast<int>(i), data.impl};
            data.impl->refCount += 2 * count;
        }
    }
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;
    ~Server() {
        for (unsigned i = 0; i < Metadata()[3]; ++i) {
            if (Table()[i].breakpoint && Table()[i].breakpoint != Deleted) Remove(Table()[i].breakpoint);
        }
        Require(!Metadata()[1] && data.impl->refCount == references);
        _ZN3WTF8fastFreeEPv(const_cast<unsigned*>(Metadata()));
    }

    RawActions* Table() { return reinterpret_cast<RawActions*>(object.breakpointActions); }
    const unsigned* Metadata() { return reinterpret_cast<const unsigned*>(Table()) - 4; }

    void Remove(std::uint64_t breakpoint) { _ZN9Inspector17ScriptDebugServer23removeBreakpointActionsEm(&object, breakpoint); }

    void RequireTable(unsigned deletedCount, unsigned size, std::initializer_list<Bucket> buckets, std::source_location location = std::source_location::current()) {
        Require(Metadata()[0] == deletedCount && Metadata()[1] == buckets.size() && Metadata()[2] == size - 1 && Metadata()[3] == size, location);
        unsigned actionCount = 0;
        for (const Bucket& bucket : buckets) {
            const RawActions& entry = Table()[bucket.index];
            Require(entry.breakpoint == bucket.breakpoint && entry.count == bucket.actionCount, location);
            actionCount += bucket.actionCount;
        }
        unsigned deleted = 0;
        for (unsigned i = 0; i < size; ++i) deleted += Table()[i].breakpoint == Deleted;
        Require(deleted == deletedCount && data.impl->refCount == references + 2 * actionCount, location);
    }
};

void CheckRemoval() {
    context = "removeBreakpointActions";
    Server server(8, {{0, 3, 0}, {1, 6, 3}, {2, 2, 1}, {4, 5, 2}});
    server.Remove(1);
    server.Remove(0x100000003);
    server.RequireTable(0, 8, {{0, 3, 0}, {1, 6, 3}, {2, 2, 1}, {4, 5, 2}});
    server.Remove(6);
    server.RequireTable(1, 8, {{0, 3, 0}, {2, 2, 1}, {4, 5, 2}});
    server.Remove(6);
    server.RequireTable(1, 8, {{0, 3, 0}, {2, 2, 1}, {4, 5, 2}});
    server.Remove(3);
    server.Remove(5);
    server.Remove(2);
    server.RequireTable(4, 8, {});
}

void CheckCollisions() {
    context = "removeBreakpointActions after a collision";
    Server server(8, {{0, 7, 1}, {3, 35, 2}, {4, 21, 0}, {5, 28, 1}, {7, 14, 3}});
    server.Remove(14);
    server.RequireTable(1, 8, {{0, 7, 1}, {3, 35, 2}, {4, 21, 0}, {5, 28, 1}});
    server.Remove(7);
    server.RequireTable(2, 8, {{3, 35, 2}, {4, 21, 0}, {5, 28, 1}});
    server.Remove(35);
    server.RequireTable(3, 8, {{4, 21, 0}, {5, 28, 1}});
}

void CheckShrinking() {
    context = "removeBreakpointActions on a table that shrinks";
    Server server(16, {{0, 7, 1}, {3, 35, 1}, {4, 21, 1}, {5, 42, 1}, {8, 14, 2}, {13, 28, 1}});
    server.Remove(42);
    server.Remove(35);
    server.Remove(28);
    server.RequireTable(3, 16, {{0, 7, 1}, {4, 21, 1}, {8, 14, 2}});
    server.Remove(21);
    server.RequireTable(0, 8, {{0, 7, 1}, {7, 14, 2}});
    server.Remove(14);
    server.RequireTable(1, 8, {{0, 7, 1}});
}

void CheckNullObjects() {
    context = "removeBreakpointActions without a table";
    ScriptDebugServer empty{};
    _ZN9Inspector17ScriptDebugServer23removeBreakpointActionsEm(&empty, 1);
    Require(!empty.breakpointActions);
    RequireThrows<std::invalid_argument>([] { _ZN9Inspector17ScriptDebugServer23removeBreakpointActionsEm(nullptr, 1); });
}

}  // namespace

int main() {
    RunTests({&CheckRemoval, &CheckCollisions, &CheckShrinking, &CheckNullObjects});
    std::puts("Inspector breakpoint actions passed");
}
