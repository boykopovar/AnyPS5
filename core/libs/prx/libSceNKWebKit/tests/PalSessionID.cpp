#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <algorithm>
#include <array>
#include <barrier>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <vector>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "PAL::SessionID check failed at line %u\n", location.line());
        std::abort();
    }
}

template<class Function>
void RequireThrows(Function function) {
    bool threw = false;
    try {
        function();
    } catch (const std::exception&) {
        threw = true;
    }
    Require(threw);
}

using EnableGenerationProtection = void (APS5_VABI *)();
using GenerateSessionID = PAL::SessionID (APS5_VABI *)();
static_assert(std::is_same_v<decltype(&_ZN3PAL9SessionID26enableGenerationProtectionEv), EnableGenerationProtection>);
static_assert(std::is_same_v<decltype(&_ZN3PAL9SessionID26generateEphemeralSessionIDEv), GenerateSessionID>);
static_assert(std::is_same_v<decltype(&_ZN3PAL9SessionID27generatePersistentSessionIDEv), GenerateSessionID>);

void TestCounters() {
    Require(_ZN3PAL9SessionID27generatePersistentSessionIDEv().m_identifier == 2);
    Require(_ZN3PAL9SessionID27generatePersistentSessionIDEv().m_identifier == 3);
    Require(_ZN3PAL9SessionID26generateEphemeralSessionIDEv().m_identifier == 0x8000000000000002);
    Require(_ZN3PAL9SessionID26generateEphemeralSessionIDEv().m_identifier == 0x8000000000000003);
    Require(_ZN3PAL9SessionID27generatePersistentSessionIDEv().m_identifier == 4);
    Require(_ZN3PAL9SessionID26generateEphemeralSessionIDEv().m_identifier == 0x8000000000000004);
    std::printf("PAL::SessionID generators: first IDs and independent counters passed\n");
}

void TestConcurrentGeneration() {
    constexpr std::size_t WorkerCount = 8;
    constexpr std::size_t IdsPerWorker = 2048;
    constexpr std::uint64_t EphemeralMask = 0x8000000000000000;
    const auto lastPersistent = _ZN3PAL9SessionID27generatePersistentSessionIDEv().m_identifier;
    const auto lastEphemeral = _ZN3PAL9SessionID26generateEphemeralSessionIDEv().m_identifier;
    std::vector<std::uint64_t> persistent(WorkerCount * IdsPerWorker);
    std::vector<std::uint64_t> ephemeral(WorkerCount * IdsPerWorker);
    std::barrier start(static_cast<std::ptrdiff_t>(WorkerCount));
    std::array<std::thread, WorkerCount> workers;
    for (std::size_t worker = 0; worker < WorkerCount; ++worker) {
        workers[worker] = std::thread([&, worker] {
            start.arrive_and_wait();
            const auto begin = worker * IdsPerWorker;
            for (std::size_t index = begin; index < begin + IdsPerWorker; ++index) {
                persistent[index] = _ZN3PAL9SessionID27generatePersistentSessionIDEv().m_identifier;
                ephemeral[index] = _ZN3PAL9SessionID26generateEphemeralSessionIDEv().m_identifier;
            }
        });
    }
    for (auto& worker : workers)
        worker.join();

    std::ranges::sort(persistent);
    std::ranges::sort(ephemeral);
    for (std::size_t i = 0; i < persistent.size(); ++i) {
        Require(persistent[i] == lastPersistent + i + 1);
        Require(ephemeral[i] == lastEphemeral + i + 1);
        Require((persistent[i] & EphemeralMask) == 0);
        Require((ephemeral[i] & EphemeralMask) != 0);
    }
}

void TestGenerationProtection() {
    _ZN3PAL9SessionID26enableGenerationProtectionEv();
    RequireThrows([] { _ZN3PAL9SessionID27generatePersistentSessionIDEv(); });
    RequireThrows([] { _ZN3PAL9SessionID26generateEphemeralSessionIDEv(); });
    _ZN3PAL9SessionID26enableGenerationProtectionEv();
    RequireThrows([] { _ZN3PAL9SessionID27generatePersistentSessionIDEv(); });
    RequireThrows([] { _ZN3PAL9SessionID26generateEphemeralSessionIDEv(); });
    std::printf("PAL::SessionID generation protection: both generators throw after enabling\n");
}

}

int main() {
    TestCounters();
    TestConcurrentGeneration();
    TestGenerationProtection();
}
