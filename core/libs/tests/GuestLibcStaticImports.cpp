#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <thread>
#include <time.h>

namespace {

void Require(bool value) {
    if (!value)
        std::abort();
}

template<typename TException, typename TCall>
void RequireThrows(TCall call) {
    try {
        call();
    } catch (const TException&) {
        return;
    }
    std::abort();
}

constexpr int threadSuccess = 0;
constexpr int threadBusy = 3;
constexpr int mutexTryable = 0x02;
constexpr int mutexRecursive = 0x100;
constexpr std::int64_t nanosPerSecond = 1000000000LL;

void TestNearbyintf() {
    const float half = nearbyintf_nid_postfix(0.5f);
    Require(half == 0.0f);
    Require(!std::signbit(half));

    const float negHalf = nearbyintf_nid_postfix(-0.5f);
    Require(negHalf == 0.0f);
    Require(std::signbit(negHalf));

    Require(nearbyintf_nid_postfix(1.5f) == 2.0f);
    Require(nearbyintf_nid_postfix(-1.5f) == -2.0f);

    Require(nearbyintf_nid_postfix(2.5f) == 2.0f);
    Require(nearbyintf_nid_postfix(-2.5f) == -2.0f);

    const float negZero = nearbyintf_nid_postfix(-0.0f);
    Require(negZero == 0.0f);
    Require(std::signbit(negZero));

    const float inf = std::numeric_limits<float>::infinity();
    const float posInf = nearbyintf_nid_postfix(inf);
    Require(std::isinf(posInf) && posInf > 0.0f);

    const float negInf = nearbyintf_nid_postfix(-inf);
    Require(std::isinf(negInf) && negInf < 0.0f);

    const float nan = std::numeric_limits<float>::quiet_NaN();
    Require(std::isnan(nearbyintf_nid_postfix(nan)));
}

using DefaultErrorCondition = decltype(&_ZNKSt3__114error_category23default_error_conditionEi_nid_postfix);

struct TestErrorCategory {
    const DefaultErrorCondition* vtable;
    const void* target;
};

LibcxxErrorCondition APS5_VABI ConvertErrorCondition(const void* category, std::int32_t value) {
    return {value + 1, 0, static_cast<const TestErrorCategory*>(category)->target};
}

void TestLibcxxErrorCategory() {
    constexpr auto Default = _ZNKSt3__114error_category23default_error_conditionEi_nid_postfix;
    constexpr auto CompareCode = _ZNKSt3__114error_category10equivalentERKNS_10error_codeEi_nid_postfix;
    constexpr auto CompareCondition = _ZNKSt3__114error_category10equivalentEiRKNS_15error_conditionE_nid_postfix;
    const DefaultErrorCondition baseTable[]{nullptr, nullptr, nullptr, Default, nullptr};
    const DefaultErrorCondition overrideTable[]{nullptr, nullptr, nullptr, ConvertErrorCondition, nullptr};
    const TestErrorCategory base{baseTable, nullptr};
    const TestErrorCategory overridden{overrideTable, &base};

    const auto minimum = std::numeric_limits<std::int32_t>::min();
    const auto result = Default(&base, minimum);
    Require(result.value == minimum && result.reserved == 0 && result.category == &base);

    const LibcxxErrorCondition matchingCode{minimum, 17, &base};
    const LibcxxErrorCondition wrongCategory{minimum, 0, &overridden};
    Require(CompareCode(&base, &matchingCode, minimum));
    Require(!CompareCode(&base, &wrongCategory, minimum));
    Require(!CompareCode(&base, &matchingCode, 0));
    Require(CompareCondition(&base, minimum, &matchingCode));

    const LibcxxErrorCondition mapped{-6, 27, &base};
    const LibcxxErrorCondition mappedWrongCategory{-6, 0, &overridden};
    Require(CompareCondition(&overridden, -7, &mapped));
    Require(!CompareCondition(&overridden, -7, &mappedWrongCategory));
    Require(!CompareCondition(&overridden, -8, &mapped));

    const TestErrorCategory missing{};
    RequireThrows<std::invalid_argument>([&] { CompareCondition(&missing, 0, &mapped); });
    const DefaultErrorCondition missingDefaultTable[]{nullptr, nullptr, nullptr, nullptr, nullptr};
    const TestErrorCategory missingDefault{missingDefaultTable, nullptr};
    RequireThrows<std::invalid_argument>([&] { CompareCondition(&missingDefault, 0, &mapped); });
    RequireThrows<std::invalid_argument>([&] { CompareCode(&base, nullptr, 0); });
}

void TestMtxTrylock() {
    void* mutex = nullptr;
    Require(_Mtx_init_nid_postfix(&mutex, mutexTryable) == threadSuccess && mutex != nullptr);

    Require(_Mtx_trylock_nid_postfix(&mutex) == threadSuccess);
    Require(_Mtx_trylock_nid_postfix(&mutex) == threadBusy);
    Require(_Mtx_unlock_nid_postfix(&mutex) == threadSuccess);

    std::atomic<bool> held{false};
    std::atomic<bool> release{false};
    std::thread other([&] {
        Require(_Mtx_lock_nid_postfix(&mutex) == threadSuccess);
        held.store(true, std::memory_order_release);
        while (!release.load(std::memory_order_acquire))
            std::this_thread::yield();
        Require(_Mtx_unlock_nid_postfix(&mutex) == threadSuccess);
    });

    while (!held.load(std::memory_order_acquire))
        std::this_thread::yield();

    Require(_Mtx_trylock_nid_postfix(&mutex) == threadBusy);

    release.store(true, std::memory_order_release);
    other.join();

    Require(_Mtx_trylock_nid_postfix(&mutex) == threadSuccess);
    Require(_Mtx_unlock_nid_postfix(&mutex) == threadSuccess);
    _Mtx_destroy_nid_postfix(&mutex);

    void* recMutex = nullptr;
    Require(_Mtx_init_nid_postfix(&recMutex, mutexTryable | mutexRecursive) == threadSuccess && recMutex != nullptr);
    Require(_Mtx_trylock_nid_postfix(&recMutex) == threadSuccess);
    Require(_Mtx_trylock_nid_postfix(&recMutex) == threadSuccess);
    Require(_Mtx_trylock_nid_postfix(&recMutex) == threadSuccess);

    std::thread([&] {
        Require(_Mtx_trylock_nid_postfix(&recMutex) == threadBusy);
    }).join();

    Require(_Mtx_unlock_nid_postfix(&recMutex) == threadSuccess);
    std::thread([&] {
        Require(_Mtx_trylock_nid_postfix(&recMutex) == threadBusy);
    }).join();

    Require(_Mtx_unlock_nid_postfix(&recMutex) == threadSuccess);
    std::thread([&] {
        Require(_Mtx_trylock_nid_postfix(&recMutex) == threadBusy);
    }).join();

    Require(_Mtx_unlock_nid_postfix(&recMutex) == threadSuccess);

    std::thread([&] {
        Require(_Mtx_trylock_nid_postfix(&recMutex) == threadSuccess);
        Require(_Mtx_unlock_nid_postfix(&recMutex) == threadSuccess);
    }).join();

    _Mtx_destroy_nid_postfix(&recMutex);

    alignas(8) unsigned char destroyed[128] = {};
    void* staleHandle = destroyed;
    Require(_Mtx_trylock_nid_postfix(&staleHandle) == 4);

    void* lazyHandle = nullptr;
    Require(_Mtx_trylock_nid_postfix(&lazyHandle) == threadSuccess && lazyHandle != nullptr);
    Require(_Mtx_trylock_nid_postfix(&lazyHandle) == threadBusy);
    Require(_Mtx_unlock_nid_postfix(&lazyHandle) == threadSuccess);
    _Mtx_destroy_nid_postfix(&lazyHandle);

    void* destroyedHandle = nullptr;
    Require(_Mtx_init_nid_postfix(&destroyedHandle, mutexTryable) == threadSuccess && destroyedHandle != nullptr);
    _Mtx_destroy_nid_postfix(&destroyedHandle);
    Require(_Mtx_trylock_nid_postfix(&destroyedHandle) == 4);
    _Mtx_destroy_nid_postfix(&destroyedHandle);
    Require(_Mtx_trylock_nid_postfix(&destroyedHandle) == 4);
}

void TestLibcxxStreambufDefaults() {
    constexpr auto Sync = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE4syncEv_nid_postfix;
    constexpr auto SetBuffer = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6setbufEPcl_nid_postfix;
    constexpr auto Overflow = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE8overflowEi_nid_postfix;
    constexpr auto PutbackFailure = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE9pbackfailEi_nid_postfix;
    constexpr auto Available = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE9showmanycEv_nid_postfix;
    constexpr auto Underflow = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE9underflowEv_nid_postfix;

    std::array<std::uintptr_t, 8> stream{0x12, 0x34, 0x56, 0x78};
    std::array<char, 4> buffer{'k', 'e', 'e', 'p'};
    const auto originalStream = stream;
    const auto originalBuffer = buffer;

    Require(Sync(stream.data()) == 0);
    Require(Available(stream.data()) == 0);
    Require(SetBuffer(stream.data(), buffer.data(), buffer.size()) == stream.data());
    Require(SetBuffer(stream.data(), nullptr, std::numeric_limits<std::int64_t>::max()) == stream.data());
    Require(Underflow(stream.data()) == -1);
    for (const int character : {-1, 0, 0x41, 0xff}) {
        Require(Overflow(stream.data(), character) == -1);
        Require(PutbackFailure(stream.data(), character) == -1);
    }

    Require(stream == originalStream);
    Require(buffer == originalBuffer);
}

void TestThrdSleep() {
    timespec before{};
    Require(clock_gettime(CLOCK_REALTIME, &before) == 0);

    const std::int64_t sleepNanos = 20000000LL;
    const std::int64_t targetTotal = static_cast<std::int64_t>(before.tv_sec) * nanosPerSecond + before.tv_nsec + sleepNanos;
    const Xtime target{targetTotal / nanosPerSecond, targetTotal % nanosPerSecond};

    Require(_Thrd_sleep_nid_postfix(&target, nullptr) == 0);

    timespec after{};
    Require(clock_gettime(CLOCK_REALTIME, &after) == 0);
    const std::int64_t afterTotal = static_cast<std::int64_t>(after.tv_sec) * nanosPerSecond + after.tv_nsec;
    Require(afterTotal >= targetTotal);

    const Xtime past{before.tv_sec - 1, before.tv_nsec};
    Require(_Thrd_sleep_nid_postfix(&past, nullptr) == 0);

    RequireThrows<std::invalid_argument>([] {
        _Thrd_sleep_nid_postfix(nullptr, nullptr);

    });
}

}

static void TestLibcxxRegexDot() {
    struct Node {
        const void* vtable;
        const void* successor;
    };
    struct State {
        std::int32_t action;
        std::uint32_t padding;
        const char* first;
        const char* current;
        const char* end;
        std::array<std::byte, 48> submatchesAndLoops;
        const void* node;
        std::uint64_t flags;
    };
    static_assert(offsetof(State, current) == 0x10 && offsetof(State, end) == 0x18);
    static_assert(offsetof(State, node) == 0x50 && offsetof(State, flags) == 0x58);

    const Node successor{};
    const Node matcher{nullptr, &successor};
    std::array<std::byte, 48> preserved;
    preserved.fill(std::byte{0x5a});
    for (int byte = 0; byte <= 256; ++byte) {
        const char input = static_cast<char>(byte);
        const char* const end = &input + (byte < 256);
        const bool consumes = byte < 256 && byte != '\r' && byte != '\n';
        State state{0, 0x4321, &input, &input, end, preserved, &matcher, 0x12345678};
        _ZNKSt3__123__match_any_but_newlineIcE6__execERNS_7__stateIcEE_nid_postfix(&matcher, &state);
        Require(state.action == (consumes ? -995 : -993));
        Require(state.current == &input + consumes && state.node == (consumes ? &successor : nullptr));
        Require(state.padding == 0x4321 && state.first == &input && state.end == end);
        Require(state.submatchesAndLoops == preserved && state.flags == 0x12345678);
    }
}

void TestLibcxxStreambufMetadata() {
    std::array<std::uint64_t, 8> buffer{};
    buffer.fill(0x1020304050607080);
    const auto original = buffer;
    std::uint64_t locale = 0x1122334455667788;
    _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE5imbueERKNS_6localeE_nid_postfix(buffer.data(), &locale);
    Require(buffer == original && locale == 0x1122334455667788);

    const auto& type = _ZTINSt3__115basic_streambufIcNS_11char_traitsIcEEEE_nid_postfix;
    Require(std::strcmp(type.name, "NSt3__115basic_streambufIcNS_11char_traitsIcEEEE") == 0);
    const auto addressPoint = reinterpret_cast<std::uintptr_t>(type.vtable);
    Require(addressPoint >= sizeof(void*));
    const void* metatype = nullptr;
    std::memcpy(&metatype, reinterpret_cast<const void*>(addressPoint - sizeof(metatype)), sizeof(metatype));
    Require(metatype != nullptr);
    LibcException::ClassTypeRecord metatypeRecord{};
    std::memcpy(&metatypeRecord, metatype, sizeof(metatypeRecord));
    Require(std::strcmp(metatypeRecord.name, "N10__cxxabiv117__class_type_infoE") == 0);
}

int main() {
    TestLibcxxStreambufMetadata();
    TestLibcxxRegexDot();
    TestNearbyintf();
    TestLibcxxErrorCategory();
    TestMtxTrylock();
    TestThrdSleep();
    TestLibcxxStreambufDefaults();
    return 0;
}
