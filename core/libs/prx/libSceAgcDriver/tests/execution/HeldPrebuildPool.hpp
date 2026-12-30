#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_TESTS_HELDPREBUILDPOOL_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_TESTS_HELDPREBUILDPOOL_HPP

#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

inline unsigned PrebuildThreads() {
    const char* text = std::getenv("APS5_PREBUILD_THREADS");
    return text != nullptr ? std::max(1u, static_cast<unsigned>(std::strtoul(text, nullptr, 10))) : std::max(2u, std::thread::hardware_concurrency() / 2u);
}

struct PrebuildGate {
    std::mutex mutex;
    std::condition_variable changed;
    unsigned blocked = 0;
    bool open = false;
};

class HeldPrebuildPool {
public:
    HeldPrebuildPool() : gate(std::make_shared<PrebuildGate>()), expected(PrebuildThreads()) {
        for (unsigned index = 0; index < expected; ++index) {
            AgcDriver::DriverDetail::SubmitLibraryPrebuild([gate = gate] {
                std::unique_lock lock(gate->mutex);
                ++gate->blocked;
                gate->changed.notify_all();
                gate->changed.wait(lock, [&] { return gate->open; });
            });
        }
    }

    ~HeldPrebuildPool() {
        {
            std::lock_guard lock(gate->mutex);
            gate->open = true;
        }
        gate->changed.notify_all();
        if (releaser.joinable()) releaser.join();
        AgcDriver::DriverDetail::AwaitLibraryPrebuilds();
    }

    HeldPrebuildPool(const HeldPrebuildPool&) = delete;
    HeldPrebuildPool& operator=(const HeldPrebuildPool&) = delete;

    void ReleaseAfter(std::chrono::milliseconds delay) {
        releaser = std::thread([gate = gate, delay] {
            std::unique_lock lock(gate->mutex);
            gate->changed.wait_for(lock, delay, [&] { return gate->open; });
            gate->open = true;
            gate->changed.notify_all();
        });
    }

    void WaitBlocked() {
        std::unique_lock lock(gate->mutex);
        AgcDriver::Graphics::Require(gate->changed.wait_for(lock, std::chrono::seconds(10), [&] { return gate->blocked == expected; }), "only " + std::to_string(gate->blocked) + " of " + std::to_string(expected) + " prebuild threads held the dispatch's background shader preparation");
    }

private:
    std::shared_ptr<PrebuildGate> gate;
    std::thread releaser;
    unsigned expected;
};

#endif
