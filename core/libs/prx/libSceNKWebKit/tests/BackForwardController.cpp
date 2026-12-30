#include "prx/libSceNKWebKit/include/InventoryExports.hpp"

#include <climits>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>

namespace {

using Count = unsigned (APS5_VABI*)(const void*);
using CanGo = bool (APS5_VABI*)(const void*, int);
constexpr CanGo CanNavigate = _ZNK7WebCore21BackForwardController18canGoBackOrForwardEi;

struct Client {
    const Count* vtable;
    unsigned back;
    unsigned forward;
    mutable unsigned backCalls{};
    mutable unsigned forwardCalls{};
};

struct Controller {
    const void* page;
    const Client* client;
};

static_assert(offsetof(Controller, client) == 8);

unsigned APS5_VABI BackCount(const void* self) {
    const auto& client = *static_cast<const Client*>(self);
    ++client.backCalls;
    return client.back;
}

unsigned APS5_VABI ForwardCount(const void* self) {
    const auto& client = *static_cast<const Client*>(self);
    ++client.forwardCalls;
    return client.forward;
}

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "BackForwardController check failed at line %u\n", static_cast<unsigned>(location.line()));
    std::abort();
}

void Check(int distance, unsigned back, unsigned forward, bool expected, std::source_location location = std::source_location::current()) {
    const Count slots[]{nullptr, nullptr, nullptr, nullptr, nullptr, BackCount, ForwardCount};
    const Client client{slots, back, forward};
    const Controller controller{nullptr, &client};
    Require(CanNavigate(&controller, distance) == expected, location);
    Require(client.backCalls == (distance < 0) && client.forwardCalls == (distance > 0), location);
}

void CheckMissingClient(const Controller* controller, int distance) {
    try {
        CanNavigate(controller, distance);
    } catch (const std::invalid_argument&) {
        return;
    }
    Require(false);
}

}

int main() {
    Check(0, 0, 0, true);
    Check(1, 0, 1, true);
    Check(-1, 1, 0, true);
    Check(1, 3, 0, false);
    Check(-1, 0, 3, false);
    Check(3, 2, 3, true);
    Check(4, 2, 3, false);
    Check(-2, 2, 3, true);
    Check(-3, 2, 3, false);
    Check(INT_MAX, 0, UINT_MAX, true);
    Check(INT_MIN, INT_MAX, 0, false);
    Check(INT_MIN, static_cast<unsigned>(INT_MAX) + 1u, 0, true);
    const Controller empty{};
    Require(CanNavigate(&empty, 0));
    CheckMissingClient(&empty, -1);
    CheckMissingClient(nullptr, 1);
    return 0;
}
