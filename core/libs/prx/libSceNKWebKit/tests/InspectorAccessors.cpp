#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "inspector accessor check failed at line %u\n", location.line());
        std::abort();
    }
}

template<typename Fn>
void ThrowsInvalidArgument(Fn&& fn, std::source_location location = std::source_location::current()) {
    errno = 0;
    bool caught = false;
    try {
        fn();
    } catch (const std::invalid_argument&) {
        caught = true;
    }
    Require(caught, location);
}

struct alignas(16) Guest {
    unsigned char bytes[512] {};
    template<typename T> void Set(std::size_t offset, T value) { std::memcpy(bytes + offset, &value, sizeof(T)); }
    template<typename T> T Get(std::size_t offset) const { T value; std::memcpy(&value, bytes + offset, sizeof(T)); return value; }
};

struct alignas(16) HashTableStorage {
    unsigned metadata[4] {};
    unsigned char buckets[64] {};
    void* Table() { return buckets; }
};

void TestArgumentCount() {
    Guest message, arguments;
    Require(_ZNK9Inspector14ConsoleMessage13argumentCountEv(&message) == 0);
    message.Set<void*>(16, &arguments);
    Require(_ZNK9Inspector14ConsoleMessage13argumentCountEv(&message) == 0);
    arguments.Set<std::uint32_t>(16 + 12, 3);
    Require(_ZNK9Inspector14ConsoleMessage13argumentCountEv(&message) == 3);
    ThrowsInvalidArgument([] { _ZNK9Inspector14ConsoleMessage13argumentCountEv(nullptr); });
}

void TestStrongHandles() {
    Guest base, agent, arguments;
    std::uint64_t slot = 0;
    Require(_ZNK9Inspector18InjectedScriptBase10hasNoValueEv(&base));
    Require(!_ZNK9Inspector19InspectorAuditAgent14hasActiveAuditEv(&agent));
    Require(_ZNK9Inspector15ScriptArguments12globalObjectEv(&arguments) == nullptr);

    base.Set<void*>(16, &slot);
    agent.Set<void*>(48, &slot);
    arguments.Set<void*>(8, &slot);
    Require(_ZNK9Inspector18InjectedScriptBase10hasNoValueEv(&base));
    Require(!_ZNK9Inspector19InspectorAuditAgent14hasActiveAuditEv(&agent));
    Require(_ZNK9Inspector15ScriptArguments12globalObjectEv(&arguments) == nullptr);

    alignas(16) unsigned char globalObject[16] {};
    slot = reinterpret_cast<std::uint64_t>(globalObject);
    Require(!_ZNK9Inspector18InjectedScriptBase10hasNoValueEv(&base));
    Require(_ZNK9Inspector19InspectorAuditAgent14hasActiveAuditEv(&agent));
    Require(_ZNK9Inspector15ScriptArguments12globalObjectEv(&arguments) == globalObject);
}

void TestConsoleAgentDisable() {
    Guest agent;
    agent.Set<std::uint8_t>(96, 1);
    agent.Set<std::uint8_t>(97, 0x5a);
    _ZN9Inspector21InspectorConsoleAgent29willDestroyFrontendAndBackendENS_16DisconnectReasonE(&agent, 0);
    Require(agent.Get<std::uint8_t>(96) == 0);
    Require(agent.Get<std::uint8_t>(97) == 0x5a);
    _ZN9Inspector21InspectorConsoleAgent29willDestroyFrontendAndBackendENS_16DisconnectReasonE(&agent, 1);
    Require(agent.Get<std::uint8_t>(96) == 0);
}

void TestActiveDebugSession() {
    Guest inspector;
    _ZN9Inspector15RemoteInspector27updateHasActiveDebugSessionEv(&inspector);
    Require(inspector.Get<std::uint8_t>(121) == 0);

    HashTableStorage connections;
    connections.metadata[1] = 2;
    inspector.Set<void*>(32, connections.Table());
    _ZN9Inspector15RemoteInspector27updateHasActiveDebugSessionEv(&inspector);
    Require(inspector.Get<std::uint8_t>(121) == 1);

    connections.metadata[1] = 0;
    _ZN9Inspector15RemoteInspector27updateHasActiveDebugSessionEv(&inspector);
    Require(inspector.Get<std::uint8_t>(121) == 0);
    Require(inspector.Get<std::uint8_t>(120) == 0 && inspector.Get<std::uint8_t>(122) == 0);
}

}

int main() {
    TestArgumentCount();
    TestStrongHandles();
    TestConsoleAgentDisable();
    TestActiveDebugSession();
    std::puts("inspector accessors: ok");
    return 0;
}
