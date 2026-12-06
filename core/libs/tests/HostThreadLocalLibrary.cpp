#include "prx/libc/include/HostThreadLocal.hpp"
#include <atomic>
#include <cstdlib>
#include <vector>

namespace {
std::atomic<unsigned> constructed{0};
std::atomic<unsigned> destroyed{0};
struct Value {
    Value() { ++constructed; }
    std::vector<unsigned> data = std::vector<unsigned>(256, 42);
    ~Value() {
        for (auto item : data) if (item != 42) std::abort();
        ++destroyed;
    }
};
struct First {};
struct Second {};
struct Peeked {};
}

#ifdef _WIN32
#define TEST_EXPORT __declspec(dllexport)
#else
#define TEST_EXPORT
#endif

extern "C" TEST_EXPORT void TouchHostThreadLocal() {
    auto& first = HostThreadLocal<Value, First>();
    auto& second = HostThreadLocal<Value, Second>();
    if (&first == &second || &first != &HostThreadLocal<Value, First>()) std::abort();
}

extern "C" TEST_EXPORT unsigned DestroyedHostThreadLocals() { return destroyed.load(); }

extern "C" TEST_EXPORT bool PeekHostThreadLocal() {
    const auto before = constructed.load();
    if (HostThreadLocalIfPresent<Value, Peeked>() != nullptr || constructed.load() != before) return false;
    auto& value = HostThreadLocal<Value, Peeked>();
    return HostThreadLocalIfPresent<Value, Peeked>() == &value;
}
