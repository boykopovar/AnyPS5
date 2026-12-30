#include "prx/libSceJsc/include/ApiBridgeExports.hpp"

#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>

namespace {

constexpr auto Singleton = &_ZN9Inspector15RemoteInspector9singletonEv;
constexpr auto SetClient = &_ZN9Inspector15RemoteInspector9setClientEPNS0_6ClientE;
int inspector;
int client;
void* borrowed = nullptr;
unsigned calls = 0;

void Require(bool condition, std::source_location where = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "Remote inspector bridge failure at line %u\n", static_cast<unsigned>(where.line()));
    std::abort();
}

void Missing(auto call, std::source_location where = std::source_location::current()) {
    try {
        call();
    } catch (const std::runtime_error&) {
        return;
    }
    Require(false, where);
}

void* GetInspector() {
    return &inspector;
}

void Record(void* self, void* value) {
    Require(self == &inspector);
    borrowed = value;
    ++calls;
}

}

int main() {
    Missing([] { Singleton(); });
    Missing([] { SetClient(&inspector, &client); });
    const Jsc::RemoteInspectorBridge getter{&GetInspector, nullptr};
    RegisterRemoteInspectorBridge_nid_no_patch(&getter);
    Require(Singleton() == &inspector);
    Missing([] { SetClient(&inspector, nullptr); });

    const Jsc::RemoteInspectorBridge setter{nullptr, &Record};
    RegisterRemoteInspectorBridge_nid_no_patch(&setter);
    Missing([] { Singleton(); });
    SetClient(&inspector, &client);
    Require(borrowed == &client && calls == 1);
    SetClient(&inspector, nullptr);
    Require(!borrowed && calls == 2);

    RegisterRemoteInspectorBridge_nid_no_patch(nullptr);
    Missing([] { Singleton(); });
    Missing([] { SetClient(&inspector, &client); });
    Require(!borrowed && calls == 2);
    return 0;
}
