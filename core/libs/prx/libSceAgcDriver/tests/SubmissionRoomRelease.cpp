#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include "prx/libSceAgcDriver/Submit/include/CommandBuffer.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr std::size_t Submissions = 48;

struct alignas(64) ParkedState {
    volatile std::uint32_t label = 0;
    volatile std::uint32_t entered = 0;
    volatile std::uint32_t after = 0;
};

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

std::array<std::uint32_t, 5> WriteData(volatile std::uint32_t* destination) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(destination));
    return {0xc0033700, 0x00100200, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), 1};
}

std::vector<std::uint32_t> WaitingCommands(ParkedState& state) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(&state.label));
    const auto entered = WriteData(&state.entered);
    const std::array<std::uint32_t, 7> wait{0xc0053c00, 0x13, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), 1, 0xffffffffu, 0x19};
    const auto after = WriteData(&state.after);
    std::vector<std::uint32_t> words(entered.begin(), entered.end());
    words.insert(words.end(), wait.begin(), wait.end());
    words.insert(words.end(), after.begin(), after.end());
    return words;
}

void Submit(std::uint32_t queue, const std::vector<std::uint32_t>& words) {
    Packet packet{const_cast<std::uint32_t*>(words.data()), static_cast<std::uint32_t>(words.size()), 0, {}};
    const auto result = queue == 0 ? sceAgcDriverSubmitDcb(&packet) : sceAgcDriverSubmitAcb(queue, &packet);
    Require(result == 0, "submission failed");
}

template <typename Done>
void WaitFor(Done done, const char* message) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!done()) {
        Require(std::chrono::steady_clock::now() < deadline, message);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void CheckParkedComputeReleasesTitle() {
    static ParkedState parked{};
    static std::array<volatile std::uint32_t, Submissions> written{};
    Submit(0x20, WaitingCommands(parked));
    WaitFor([] { return parked.entered == 1; }, "queue 0x20 did not reach its wait on the title's label");
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const auto started = std::chrono::steady_clock::now();
    for (auto& word : written) {
        const auto write = WriteData(&word);
        Submit(0, {write.begin(), write.end()});
    }
    const auto held = std::chrono::steady_clock::now() - started;
    WaitFor([] {
        for (const auto& word : written) {
            if (word != 1) return false;
        }
        return true;
    }, "queue 0 did not run the submissions behind the parked compute queue");
    const auto heldMs = std::chrono::duration_cast<std::chrono::milliseconds>(held).count();
    Require(held < std::chrono::milliseconds(500), "the title was held " + std::to_string(heldMs) + " ms behind a compute queue parked on a label only the title writes");
    Require(parked.after == 0, "queue 0x20 passed its wait before the title wrote the label");
    parked.label = 1;
    WaitFor([] { return parked.after == 1; }, "queue 0x20 did not pass its wait after the title wrote the label");
    AgcDriverWaitIdle_nid_postfix();
}

}

int main() {
    try {
        CheckParkedComputeReleasesTitle();
        LibcRunShutdown_nid_postfix();
        std::printf("the title submitted %zu submissions past a compute queue parked on its own label without being held\n", Submissions);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        try {
            LibcRunShutdown_nid_postfix();
        } catch (const std::exception& shutdown) {
            std::fprintf(stderr, "shutdown: %s\n", shutdown.what());
        }
        return 1;
    }
}
