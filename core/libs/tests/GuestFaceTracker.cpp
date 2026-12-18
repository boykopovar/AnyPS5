#include "prx/libSceFaceTracker/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace {

void Require(bool condition) {
    if (!condition) {
        std::abort();
    }
}

template <typename TCall>
bool ThrowsExact(TCall call, const char* expected) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::strcmp(error.what(), expected) == 0;
    }
    return false;
}

constexpr int kErrInvalid = static_cast<int>(0x812a0001);
constexpr int kErrNullContext = static_cast<int>(0x812a0002);
constexpr int kErrNotInitialized = static_cast<int>(0x812a0003);

constexpr std::size_t kContextSize = 0x2000;
constexpr std::size_t kInitFlag = 0x180c;

}

int main() {
    void* feature = nullptr;
    int featureSize = 0;
    Require(sceFaceTrackerGetUserFeature(1, &feature, &featureSize, nullptr) == kErrNullContext);

    std::vector<std::uint8_t> context(kContextSize, 0);
    Require(sceFaceTrackerGetUserFeature(1, &feature, &featureSize, context.data()) == kErrNotInitialized);

    context[kInitFlag] = 1;
    Require(sceFaceTrackerGetUserFeature(0, &feature, &featureSize, context.data()) == kErrInvalid);
    Require(sceFaceTrackerGetUserFeature(-1, &feature, &featureSize, context.data()) == kErrInvalid);
    Require(sceFaceTrackerGetUserFeature(1, nullptr, &featureSize, context.data()) == kErrInvalid);
    Require(sceFaceTrackerGetUserFeature(1, &feature, nullptr, context.data()) == kErrInvalid);

    errno = 71;
    Require(sceFaceTrackerGetUserFeature(1, reinterpret_cast<void**>(0x10), &featureSize, context.data()) == kErrInvalid);
    Require(errno == 71);

    errno = 71;
    Require(sceFaceTrackerGetUserFeature(1, &feature, reinterpret_cast<int*>(0x10), context.data()) == kErrInvalid);
    Require(errno == 71);

    errno = 71;
    Require(sceFaceTrackerGetDefaultConfig(reinterpret_cast<void*>(0x10)) == kErrInvalid);
    Require(errno == 71);

    std::vector<std::uint8_t> config(0x80, 0);
    Require(sceFaceTrackerGetDefaultConfig(config.data()) == 0);

    errno = 71;
    Require(sceFaceTrackerRegisterUser(1, reinterpret_cast<const void*>(0x10), 16, context.data()) == kErrInvalid);
    Require(errno == 71);

    void* badContext = reinterpret_cast<void*>(0x10);
    errno = 71;
    Require(sceFaceTrackerRegisterUser(1, config.data(), 16, badContext) == kErrInvalid && errno == 71);
    Require(sceFaceTrackerUnregisterUser(1, badContext) == kErrInvalid && errno == 71);
    Require(sceFaceTrackerGetUserFeature(1, &feature, &featureSize, badContext) == kErrInvalid && errno == 71);
    Require(sceFaceTrackerGetUserIdByTrackId(0, badContext) == kErrInvalid && errno == 71);
    Require(sceFaceTrackerGetTrackIdByUserId(1, badContext) == kErrInvalid && errno == 71);
    Require(sceFaceTrackerRegisterStartTrackingCallback(nullptr, nullptr, badContext) == kErrInvalid && errno == 71);

    const std::uint64_t notImplementedBefore = NotImplementedCalls_nid_no_patch();
    Require(ThrowsExact([] { sceFaceTrackerInitialize(); }, "sceFaceTrackerInitialize not implemented"));
    Require(NotImplementedCalls_nid_no_patch() == notImplementedBefore + 1);
    Require(ThrowsExact([] { sceFaceTrackerInitialize(); }, "sceFaceTrackerInitialize not implemented"));
    Require(NotImplementedCalls_nid_no_patch() == notImplementedBefore + 2);

    return 0;
}
