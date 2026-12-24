#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <pthread.h>
#include <thread>
#include <unistd.h>

namespace {

constexpr int Term = 15;

std::atomic<int> calls{0};
std::atomic<int> nested{0};
std::array<pthread_t, 2> threads{};

void Require(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "signal relay thread: %s\n", what);
    std::_Exit(1);
}

bool SecondCallWithin(std::chrono::milliseconds limit) {
    const auto deadline = std::chrono::steady_clock::now() + limit;
    while (calls.load() < 2 && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return calls.load() >= 2;
}

void APS5_VABI OnTerm(int) {
    const int call = calls.load();
    if (call < 2) threads[static_cast<std::size_t>(call)] = pthread_self();
    calls.store(call + 1);
    if (call != 0) return;
    ::kill(::getpid(), SIGTERM);
    if (SecondCallWithin(std::chrono::milliseconds(200))) nested = 1;
}

}

int main() {
    GuestSigaction action{};
    action.handler = reinterpret_cast<std::uintptr_t>(&OnTerm);
    Require(sigaction_nid_postfix(Term, &action, nullptr) == 0, "install the handler");
    ::kill(::getpid(), SIGTERM);
    Require(SecondCallWithin(std::chrono::seconds(5)), "a signal sent while its handler ran was lost");
    Require(nested.load() == 0, "a signal sent while its handler ran started the handler again at once");
    Require(pthread_equal(threads[0], pthread_self()) != 0 && pthread_equal(threads[1], pthread_self()) != 0, "the handler ran on a thread the guest did not start");
    return 0;
}
