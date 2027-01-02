#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

using AgcDriver::DriverDetail::DrawFinisher;
using AgcDriver::Graphics::RuntimeSwitch;
namespace RuntimeSwitches = AgcDriver::Graphics::RuntimeSwitches;
using namespace std::chrono_literals;

constexpr auto TimeLimit = 25s;
constexpr int Repetitions = 40;
constexpr int StressRounds = 60;
constexpr std::string_view FailureText = "finisher test failure";

std::atomic<const char*> phase{"start"};

[[noreturn]] void Stop(const std::string& message) {
    std::cerr << message << " (" << phase.load() << ")\n";
    std::_Exit(1);
}

void Require(bool condition, const char* message) {
    if (!condition) Stop(message);
}

void Await(const std::function<bool()>& done, const char* message) {
    const auto end = std::chrono::steady_clock::now() + 10s;
    while (!done()) {
        if (std::chrono::steady_clock::now() >= end) Stop(message);
        std::this_thread::yield();
    }
}

class GatedJobs {
public:
    GatedJobs() {
        for (std::size_t index = 0; index < DrawFinisher::Depth; ++index) DrawFinisher::Get().Enqueue([state = state, index] { state->Pass(index); });
    }

    void Release(std::size_t count) {
        {
            std::lock_guard lock(state->mutex);
            state->open = count;
        }
        state->changed.notify_all();
    }

    void Retire(std::size_t count) {
        Release(count);
        Await([&] { return state->entered.load(std::memory_order_acquire) > count; }, "a released finisher job did not retire");
    }

private:
    struct State {
        std::mutex mutex;
        std::condition_variable changed;
        std::size_t open = 0;
        std::atomic<std::size_t> entered{0};

        void Pass(std::size_t index) {
            entered.store(index + 1u, std::memory_order_release);
            std::unique_lock lock(mutex);
            changed.wait(lock, [&] { return open > index; });
        }
    };
    std::shared_ptr<State> state = std::make_shared<State>();
};

std::size_t RetiresBeforeResume() {
    return RuntimeSwitches::Set(RuntimeSwitch::NoFinisherBatchWake) ? 1u : DrawFinisher::Depth - DrawFinisher::ResumeDepth;
}

void ProducerResumesAtHalfDepth(bool settle) {
    phase = "one producer";
    auto& finisher = DrawFinisher::Get();
    const auto waits = finisher.ProducerWaits();
    GatedJobs jobs;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        bool refused = false;
        try {
            finisher.Enqueue([] {});
        } catch (const std::runtime_error&) {
            refused = true;
        }
        Require(refused, "a full finisher took a job under the GPU lock");
    }
    std::atomic<bool> returned{false};
    std::atomic<bool> ran{false};
    std::thread producer([&] {
        finisher.Enqueue([&] { ran = true; });
        returned = true;
    });
    Await([&] { return finisher.ProducerWaits() > waits; }, "the producer did not wait on a full finisher");
    const auto resume = RetiresBeforeResume();
    for (std::size_t retired = 1; retired < resume; ++retired) {
        jobs.Retire(retired);
        if (settle && retired + 1u == resume) std::this_thread::sleep_for(100ms);
        Require(!returned, "the producer resumed while more than half of the finisher's places were taken");
    }
    jobs.Retire(resume);
    Await([&] { return returned.load(); }, "the producer did not resume");
    producer.join();
    jobs.Release(DrawFinisher::Depth);
    finisher.Drain();
    Require(ran && !DrawFinisher::Busy(), "the finisher drained before it ran the waiting producer's job");
}

void MoreProducersThanPlacesResume() {
    phase = "more producers than places";
    auto& finisher = DrawFinisher::Get();
    const auto waits = finisher.ProducerWaits();
    constexpr std::size_t count = DrawFinisher::Depth + 4u;
    GatedJobs jobs;
    std::atomic<std::size_t> ran{0};
    std::vector<std::thread> producers;
    for (std::size_t index = 0; index < count; ++index) producers.emplace_back([&] { finisher.Enqueue([&] { ++ran; }); });
    Await([&] { return finisher.ProducerWaits() >= waits + count; }, "every producer did not wait on a full finisher");
    jobs.Release(DrawFinisher::Depth);
    for (auto& producer : producers) producer.join();
    finisher.Drain();
    Require(ran == count, "the finisher lost a waiting producer's job");
}

void DrainAndSettleReturnAtEmpty() {
    phase = "drain and settle";
    auto& finisher = DrawFinisher::Get();
    const auto producerWaits = finisher.ProducerWaits();
    const auto drainWaits = finisher.DrainWaits();
    GatedJobs jobs;
    std::atomic<bool> produced{false};
    std::atomic<int> returned{0};
    std::thread producer([&] {
        finisher.Enqueue([] {});
        produced = true;
    });
    Await([&] { return finisher.ProducerWaits() > producerWaits; }, "the producer did not wait on a full finisher");
    std::thread drainer([&] {
        finisher.Drain();
        ++returned;
    });
    std::thread settler([&] {
        finisher.Settle();
        ++returned;
    });
    Await([&] { return finisher.DrainWaits() >= drainWaits + 2u; }, "the drain and the settle did not wait on a busy finisher");
    jobs.Retire(RetiresBeforeResume());
    Await([&] { return produced.load(); }, "the producer did not resume beside a drain and a settle");
    producer.join();
    jobs.Retire(DrawFinisher::Depth - 1u);
    Require(returned == 0, "a drain or a settle returned while the finisher had jobs");
    jobs.Release(DrawFinisher::Depth);
    Await([&] { return returned == 2; }, "a drain or a settle did not return when the finisher ran out of jobs");
    drainer.join();
    settler.join();
    Require(!DrawFinisher::Busy(), "the finisher is busy after a drain and a settle");
}

void FailingJobRetires() {
    phase = "failing job";
    auto& finisher = DrawFinisher::Get();
    const auto producerWaits = finisher.ProducerWaits();
    const auto drainWaits = finisher.DrainWaits();
    std::atomic<bool> open{false};
    std::atomic<int> ran{0};
    finisher.Enqueue([&] {
        while (!open) std::this_thread::yield();
        throw std::runtime_error(std::string(FailureText));
    });
    for (std::size_t index = 1; index < DrawFinisher::Depth; ++index) finisher.Enqueue([&] { ++ran; });
    std::thread producer([&] { finisher.Enqueue([&] { ++ran; }); });
    std::thread settler([&] { finisher.Settle(); });
    Await([&] { return finisher.ProducerWaits() > producerWaits && finisher.DrainWaits() > drainWaits; }, "the producer and the settle did not wait behind the failing job");
    open = true;
    producer.join();
    settler.join();
    std::string failure;
    try {
        finisher.Drain();
    } catch (const std::runtime_error& error) {
        failure = error.what();
    }
    Require(failure == FailureText, "the drain did not report the failed job");
    Require(ran == 0, "a job behind a failed one ran before the failure was reported");
    finisher.Enqueue([&] { ++ran; });
    finisher.Drain();
    Require(ran == 1, "the finisher did not run a job after its failure was reported");
}

void Stress(int round) {
    phase = "stress";
    auto& finisher = DrawFinisher::Get();
    const bool before = RuntimeSwitches::Set(RuntimeSwitch::NoFinisherBatchWake);
    if (round % 3 != 2) RuntimeSwitches::Assign(RuntimeSwitch::NoFinisherBatchWake, round % 3 == 1);
    constexpr int perProducer = 400;
    std::atomic<int> producing{3};
    const auto alive = std::make_shared<int>(0);
    const auto takeFailure = [&](const std::function<void()>& call) {
        try {
            call();
        } catch (const std::runtime_error& error) {
            if (error.what() != FailureText) Stop(error.what());
        }
    };
    std::vector<std::thread> threads;
    for (int producer = 0; producer < 3; ++producer) threads.emplace_back([&, producer] {
        std::uint32_t random = static_cast<std::uint32_t>(round * 3 + producer) * 2654435761u + 1u;
        for (int index = 0; index < perProducer; ++index) {
            random = random * 1664525u + 1013904223u;
            const auto kind = random >> 24u;
            takeFailure([&] {
                finisher.Enqueue([alive, kind] {
                    for (volatile std::uint32_t spin = 0; spin < kind; spin = spin + 1u) {}
                    if (kind == 7u) throw std::runtime_error(std::string(FailureText));
                });
            });
            if (kind > 250u) std::this_thread::sleep_for(50us);
        }
        --producing;
    });
    threads.emplace_back([&] {
        while (producing != 0) finisher.Settle();
    });
    threads.emplace_back([&] {
        while (producing != 0) {
            takeFailure([&] { finisher.Drain(); });
            std::this_thread::yield();
        }
    });
    if (round % 3 == 2) threads.emplace_back([&] {
        for (bool on = false; producing != 0; on = !on) {
            RuntimeSwitches::Assign(RuntimeSwitch::NoFinisherBatchWake, on);
            std::this_thread::yield();
        }
    });
    for (auto& thread : threads) thread.join();
    takeFailure([&] { finisher.Drain(); });
    finisher.ReleaseRan();
    Require(!DrawFinisher::Busy() && alive.use_count() == 1, "the finisher kept a job after its last drain");
    RuntimeSwitches::Assign(RuntimeSwitch::NoFinisherBatchWake, before);
}

}

int main() {
    std::mutex mutex;
    std::condition_variable finished;
    bool done = false;
    std::thread watchdog([&] {
        std::unique_lock lock(mutex);
        if (!finished.wait_for(lock, TimeLimit, [&] { return done; })) Stop("the draw finisher producer wake tests hung");
    });
    for (int repetition = 0; repetition < Repetitions; ++repetition) {
        ProducerResumesAtHalfDepth(repetition == 0);
        MoreProducersThanPlacesResume();
        DrainAndSettleReturnAtEmpty();
        FailingJobRetires();
    }
    for (int round = 0; round < StressRounds; ++round) Stress(round);
    {
        std::lock_guard lock(mutex);
        done = true;
    }
    finished.notify_all();
    watchdog.join();
    std::cout << "draw finisher producer wake tests passed\n";
    return 0;
}
