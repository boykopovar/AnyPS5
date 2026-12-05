#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MapImportGate.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <memory>
#include <thread>

namespace {

using AgcDriver::Graphics::Require;
namespace Gate = AgcDriver::Graphics::MapImportGate;

constexpr std::uint64_t StripeBytes = std::uint64_t{1} << Gate::StripeShift;

Gate::Stripes Stripe(std::uint64_t index) {
    return Gate::StripesOf(index * StripeBytes, (index + 1u) * StripeBytes);
}

struct ReleaseOnExit {
    std::atomic<bool>& release;
    ~ReleaseOnExit() { release.store(true, std::memory_order_release); }
};

std::shared_ptr<std::atomic<bool>> StartImport(std::uint64_t stripe) {
    const auto done = std::make_shared<std::atomic<bool>>(false);
    std::thread([done, stripe] {
        { Gate::ImportHold hold(Stripe(stripe)); }
        done->store(true, std::memory_order_release);
    }).detach();
    return done;
}

bool Completes(const std::shared_ptr<std::atomic<bool>>& done) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!done->load(std::memory_order_acquire)) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

bool ImportCompletes(std::uint64_t stripe) {
    return Completes(StartImport(stripe));
}

bool ImportWaits() {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (Gate::WaitingImportsForTest() != 1u) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

bool StaysWaiting(const std::shared_ptr<std::atomic<bool>>& done) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
    while (std::chrono::steady_clock::now() < until) {
        if (done->load(std::memory_order_acquire)) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

void NestedInFastPublication() {
    const auto before = Gate::CountersForTest();
    {
        Gate::PublishHold outer(10u * StripeBytes, StripeBytes);
        Gate::PublishHold inner(12u * StripeBytes, StripeBytes);
    }
    const auto after = Gate::CountersForTest();
    Require(after.fastPublications == before.fastPublications + 1u && after.stripedPublications == before.stripedPublications, "a publication nested in a fast one did not stay on the outer fast path");
    Require(ImportCompletes(10u) && ImportCompletes(12u), "an import did not go ahead after a fast publication and the one nested in it ended");
}

void NestedInStripedPublication() {
    std::atomic<bool> holding{false};
    std::atomic<bool> release{false};
    const std::jthread importer([&] {
        Gate::ImportHold hold(Stripe(200u));
        holding.store(true, std::memory_order_release);
        while (!release.load(std::memory_order_acquire)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    });
    const ReleaseOnExit releaseOnExit{release};
    while (!holding.load(std::memory_order_acquire)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const auto before = Gate::CountersForTest();
    std::shared_ptr<std::atomic<bool>> outerImport;
    {
        Gate::PublishHold outer(10u * StripeBytes, StripeBytes);
        {
            Gate::PublishHold inner(12u * StripeBytes, StripeBytes);
            Gate::PublishHold again(10u * StripeBytes + 64u, 64u);
            outerImport = StartImport(10u);
            Require(ImportWaits(), "an import of the outer publication's stripe did not wait for it while the nested publications were held");
        }
        Require(ImportCompletes(12u), "an import of the stripe a nested publication added did not go ahead once that publication ended");
        Require(StaysWaiting(outerImport) && Gate::WaitingImportsForTest() == 1u, "an import of the outer publication's stripe went ahead while the outer publication still held it");
    }
    Require(Completes(outerImport), "an import of the outer publication's stripe did not go ahead once it ended");
    const auto after = Gate::CountersForTest();
    Require(after.stripedPublications == before.stripedPublications + 1u && after.fastPublications == before.fastPublications, "publications nested in a striped one were not counted with the outer one");
}

}

int main() {
    try {
        NestedInFastPublication();
        NestedInStripedPublication();
        std::cout << "map-time import gate: nested storage image publications passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
