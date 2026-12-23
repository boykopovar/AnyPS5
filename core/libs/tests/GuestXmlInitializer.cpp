#include "prx/libSceXml/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <cerrno>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

void Require(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::abort();
}

struct TestAllocator {
    XmlMemAllocator base;
    std::vector<void*> blocks;
    std::string log;
    std::size_t failAt = 0;
    std::size_t allocations = 0;
    void* expectedUserData = nullptr;
};

void* APS5_VABI TestAllocate(XmlMemAllocator* self, std::size_t size, void* userData) {
    auto* allocator = reinterpret_cast<TestAllocator*>(self);
    Require(userData == allocator->expectedUserData, "allocate receives the user data");
    ++allocator->allocations;
    allocator->log += "a" + std::to_string(size) + " ";
    if (allocator->allocations == allocator->failAt) return nullptr;
    void* block = std::malloc(size);
    std::memset(block, 0xcd, size);
    allocator->blocks.push_back(block);
    return block;
}

void APS5_VABI TestDeallocate(XmlMemAllocator* self, void* pointer, void* userData) {
    auto* allocator = reinterpret_cast<TestAllocator*>(self);
    Require(userData == allocator->expectedUserData, "deallocate receives the user data");
    std::size_t index = 0;
    while (index < allocator->blocks.size() && allocator->blocks[index] != pointer) ++index;
    Require(index < allocator->blocks.size(), "deallocate receives a block it allocated");
    allocator->log += "f" + std::to_string(index) + " ";
    std::free(pointer);
    allocator->blocks[index] = nullptr;
}

void APS5_VABI TestDestroy(XmlMemAllocator*) {}

const XmlMemAllocatorVtable g_testVtable{TestDestroy, TestDestroy, TestAllocate, TestDeallocate};

struct Step {
    const char* label;
    int (*call)(XmlHandle*, const XmlInitParameter*);
    std::size_t failAt;
    int result;
    bool selfSet;
    const char* log;
};

int Initialize(XmlHandle* self, const XmlInitParameter* parameter) {
    return _ZN3sce3Xml11Initializer10initializeEPKNS0_13InitParameterE(self, parameter);
}

int Terminate(XmlHandle* self, const XmlInitParameter*) {
    return _ZN3sce3Xml11Initializer9terminateEv(self);
}

int Destroy(XmlHandle* self, const XmlInitParameter*) {
    _ZN3sce3Xml11InitializerD1Ev(self);
    return 0;
}

void TestMemAllocatorBase() {
    XmlMemAllocator allocator{nullptr};
    _ZN3sce3Xml12MemAllocatorC2Ev(&allocator);
    Require(allocator.vtable != nullptr, "the constructor installs the base vtable");
    Require(allocator.vtable->allocate != nullptr && allocator.vtable->deallocate != nullptr, "the base vtable fills the allocation slots");
    allocator.vtable->destroy(&allocator);
    _ZN3sce3Xml12MemAllocatorD1Ev(&allocator);
    const auto missing = NotImplementedCalls_nid_no_patch();
    for (auto destroy : {_ZN3sce3Xml12MemAllocatorD0Ev, allocator.vtable->deleteObject}) {
        bool faulted = false;
        try {
            destroy(&allocator);
        } catch (const GuestFaultError& error) {
            faulted = std::string_view(error.what()).starts_with("_ZN3sce3Xml12MemAllocatorD0Ev ");
        }
        Require(faulted, "the base deleting destructor raises a guest fault through both entry points");
    }
    Require(NotImplementedCalls_nid_no_patch() == missing, "the deleting destructor is not a missing export");
}

void TestInitializer() {
    TestAllocator allocator{};
    allocator.base.vtable = &g_testVtable;
    void* const userData = reinterpret_cast<void*>(0x1234);
    allocator.expectedUserData = userData;
    const XmlInitParameter parameter{&allocator.base, userData, {0x10000, 0x7777}};
    XmlHandle initializer{nullptr};
    XmlHandle other{nullptr};
    Require(Initialize(&initializer, nullptr) == static_cast<int>(0x80850003) && initializer.impl == nullptr, "a null parameter is rejected");
    other.impl = reinterpret_cast<void*>(0x5555);
    Require(Initialize(&other, &parameter) == 0x00850003 && allocator.log.empty(), "an object that is already set is left alone");
    other.impl = nullptr;
    const Step steps[] = {
        {"first allocation fails", Initialize, 1, static_cast<int>(0x80850001), false, "a32 "},
        {"initialize", Initialize, 0, 0, true, "a32 a16 a200 "},
        {"second initializer while active", nullptr, 0, 0x00850003, false, ""},
        {"terminate", Terminate, 0, 0, false, "f2 f1 f0 "},
        {"terminate again", Terminate, 0, static_cast<int>(0x80850002), false, ""},
        {"initialize", Initialize, 0, 0, true, "a32 a16 a200 "},
        {"destructor after initialize", Destroy, 0, 0, false, "f5 f4 f3 "},
        {"destructor never initialized", Destroy, 0, 0, false, ""},
        {"third allocation fails", Initialize, 3, static_cast<int>(0x80851000), true, "a32 a16 a200 "},
        {"terminate after that", Terminate, 0, 0, false, "f7 f6 "},
        {"initialize", Initialize, 0, 0, true, "a32 a16 a200 "},
        {"terminate", Terminate, 0, 0, false, "f10 f9 f8 "},
        {"second allocation fails", Initialize, 2, static_cast<int>(0x80850001), false, "a32 a16 f11 "},
        {"initialize after that", Initialize, 0, 0, true, "a32 a16 "},
        {"terminate", Terminate, 0, 0, false, "f13 f12 "},
        {"initialize again", Initialize, 0, 0, true, "a32 a16 "},
        {"terminate", Terminate, 0, 0, false, "f15 f14 "},
    };
    for (const Step& step : steps) {
        allocator.log.clear();
        allocator.failAt = step.failAt == 0 ? 0 : allocator.allocations + step.failAt;
        int result;
        bool selfSet;
        if (step.call == nullptr) {
            result = Initialize(&other, &parameter);
            selfSet = other.impl != nullptr;
        } else {
            result = step.call(&initializer, &parameter);
            selfSet = initializer.impl != nullptr;
        }
        if (result != step.result || selfSet != step.selfSet || allocator.log != step.log) {
            std::fprintf(stderr, "%s: result %#x set %d log '%s'\n", step.label, static_cast<unsigned>(result), selfSet ? 1 : 0, allocator.log.c_str());
            Require(false, step.label);
        }
        if (step.selfSet && step.call == Initialize && step.result == 0) {
            Require(std::memcmp(initializer.impl, &parameter, sizeof(parameter)) == 0, "the implementation holds a copy of the parameter");
        }
    }
    for (void* block : allocator.blocks) {
        if (block != nullptr) std::free(block);
    }
}

struct NamedAllocator {
    XmlMemAllocator base;
    char name;
    void* userData;
    std::vector<void*> blocks;
    std::string log;
    std::size_t failAt = 0;
    std::size_t allocations = 0;
    void* reuse = nullptr;
};

void* APS5_VABI NamedAllocate(XmlMemAllocator* self, std::size_t size, void* userData) {
    auto* allocator = reinterpret_cast<NamedAllocator*>(self);
    Require(userData == allocator->userData, "allocate receives this allocator's user data");
    ++allocator->allocations;
    allocator->log += std::string(1, allocator->name) + "a" + std::to_string(size) + " ";
    if (allocator->allocations == allocator->failAt) return nullptr;
    void* block = allocator->reuse != nullptr ? std::exchange(allocator->reuse, nullptr) : std::malloc(size);
    std::memset(block, 0xcd, size);
    allocator->blocks.push_back(block);
    return block;
}

void APS5_VABI NamedDeallocate(XmlMemAllocator* self, void* pointer, void* userData) {
    auto* allocator = reinterpret_cast<NamedAllocator*>(self);
    Require(userData == allocator->userData, "deallocate receives this allocator's user data");
    std::size_t index = 0;
    while (index < allocator->blocks.size() && allocator->blocks[index] != pointer) ++index;
    Require(index < allocator->blocks.size(), "deallocate receives a block it allocated");
    allocator->log += std::string(1, allocator->name) + "f" + std::to_string(index) + " ";
    std::free(pointer);
    allocator->blocks[index] = nullptr;
}

const XmlMemAllocatorVtable g_namedVtable{TestDestroy, TestDestroy, NamedAllocate, NamedDeallocate};

void TestTwoAllocators() {
    NamedAllocator first{{&g_namedVtable}, 'A', reinterpret_cast<void*>(0x1234)};
    NamedAllocator second{{&g_namedVtable}, 'B', reinterpret_cast<void*>(0x5678)};
    const XmlInitParameter firstParameter{&first.base, first.userData, {0x10000, 0x7777}};
    const XmlInitParameter secondParameter{&second.base, second.userData, {0x10000, 0x7777}};
    XmlHandle a{nullptr};
    XmlHandle b{nullptr};
    struct Pair {
        const char* label;
        XmlHandle* self;
        const XmlInitParameter* parameter;
        bool initialize;
        std::size_t failAt;
        int result;
        bool selfSet;
        const char* log;
    };
    const Pair steps[] = {
        {"A third allocation fails", &a, &firstParameter, true, 3, static_cast<int>(0x80851000), true, "Aa32 Aa16 Aa200 "},
        {"B initializes without an engine block", &b, &secondParameter, true, 0, 0, true, "Ba32 Ba16 "},
        {"A frees its wrapper and its block", &a, &firstParameter, false, 0, 0, false, "Af1 Af0 "},
        {"B frees its own wrapper and block", &b, &secondParameter, false, 0, 0, false, "Bf1 Bf0 "},
        {"B initializes with an engine block", &b, &secondParameter, true, 0, 0, true, "Ba32 Ba16 Ba200 "},
        {"B terminates", &b, &secondParameter, false, 0, 0, false, "Bf4 Bf3 Bf2 "},
    };
    for (const Pair& step : steps) {
        first.log.clear();
        second.log.clear();
        auto* allocator = step.parameter == &firstParameter ? &first : &second;
        auto* other = step.parameter == &firstParameter ? &second : &first;
        allocator->failAt = step.failAt == 0 ? 0 : allocator->allocations + step.failAt;
        const int result = step.initialize ? Initialize(step.self, step.parameter) : Terminate(step.self, step.parameter);
        const bool selfSet = step.self->impl != nullptr;
        if (result != step.result || selfSet != step.selfSet || allocator->log != step.log || !other->log.empty()) {
            std::fprintf(stderr, "%s: result %#x set %d log '%s' other '%s'\n", step.label, static_cast<unsigned>(result), selfSet ? 1 : 0, allocator->log.c_str(), other->log.c_str());
            Require(false, step.label);
        }
    }
    for (void* block : first.blocks) {
        if (block != nullptr) std::free(block);
    }
    for (void* block : second.blocks) {
        if (block != nullptr) std::free(block);
    }
}

void TestWrapperOwnership() {
    {
        NamedAllocator first{{&g_namedVtable}, 'A', reinterpret_cast<void*>(0x1234)};
        NamedAllocator second{{&g_namedVtable}, 'B', reinterpret_cast<void*>(0x5678)};
        const XmlInitParameter firstParameter{&first.base, first.userData, {0x10000, 0x7777}};
        const XmlInitParameter secondParameter{&second.base, second.userData, {0x10000, 0x7777}};
        XmlHandle a{nullptr};
        XmlHandle b{nullptr};
        first.failAt = 3;
        Require(Initialize(&a, &firstParameter) == static_cast<int>(0x80851000) && a.impl != nullptr, "the failed handle stays set");
        Require(first.log == "Aa32 Aa16 Aa200 ", "the failed handle allocated its wrapper");
        second.log.clear();
        Require(Initialize(&b, &secondParameter) == 0 && b.impl != nullptr, "the second initializer succeeds");
        Require(second.log == "Ba32 Ba16 ", "the second initializer installs its own wrapper");
        first.log.clear();
        second.log.clear();
        Require(Terminate(&a, &firstParameter) == 0 && a.impl == nullptr, "the failed handle terminates");
        Require(first.log == "Af1 Af0 ", "the failed handle frees its wrapper and its block");
        Require(second.log.empty(), "the other initializer's allocator is untouched");
        Require(second.blocks.size() == 2 && second.blocks[1] != nullptr, "the other initializer keeps its wrapper");
        second.log.clear();
        Require(Terminate(&b, &secondParameter) == 0 && b.impl == nullptr, "the second initializer terminates");
        Require(second.log == "Bf1 Bf0 ", "the second initializer frees its own wrapper and block");
        for (void* block : first.blocks) {
            if (block != nullptr) std::free(block);
        }
        for (void* block : second.blocks) {
            if (block != nullptr) std::free(block);
        }
    }
    {
        NamedAllocator first{{&g_namedVtable}, 'A', reinterpret_cast<void*>(0x1234)};
        NamedAllocator second{{&g_namedVtable}, 'B', reinterpret_cast<void*>(0x5678)};
        const XmlInitParameter firstParameter{&first.base, first.userData, {0x10000, 0x7777}};
        const XmlInitParameter secondParameter{&second.base, second.userData, {0x10000, 0x7777}};
        XmlHandle a{nullptr};
        XmlHandle b{nullptr};
        first.failAt = 3;
        Require(Initialize(&a, &firstParameter) == static_cast<int>(0x80851000) && a.impl != nullptr, "the failed handle stays set");
        Require(first.log == "Aa32 Aa16 Aa200 ", "the failed handle allocated its wrapper");
        first.log.clear();
        second.failAt = 2;
        Require(Initialize(&b, &secondParameter) == static_cast<int>(0x80850001) && b.impl == nullptr, "the second initializer fails at its wrapper");
        Require(second.log == "Ba32 Ba16 Bf0 ", "the second initializer frees only its own block");
        Require(first.log.empty(), "the failed handle's allocator is untouched");
        Require(first.blocks.size() == 2 && first.blocks[1] != nullptr, "the failed handle keeps the wrapper it allocated");
        Require(second.blocks.size() == 1 && second.blocks[0] == nullptr, "the second initializer left no live block");
        for (void* block : first.blocks) {
            if (block != nullptr) std::free(block);
        }
    }
}

void TestPreservedWrapperRelease() {
    NamedAllocator shared{{&g_namedVtable}, 'S', reinterpret_cast<void*>(0x1234)};
    const XmlInitParameter parameter{&shared.base, shared.userData, {0x10000, 0x7777}};
    XmlHandle a{nullptr};
    XmlHandle b{nullptr};
    XmlHandle c{nullptr};
    shared.failAt = 3;
    Require(Initialize(&a, &parameter) == static_cast<int>(0x80851000) && a.impl != nullptr, "the failed initializer keeps its handle");
    Require(shared.log == "Sa32 Sa16 Sa200 ", "the failed initializer allocated its block and wrapper");
    shared.log.clear();
    shared.failAt = shared.allocations + 2;
    Require(Initialize(&b, &parameter) == static_cast<int>(0x80850001) && b.impl == nullptr, "the second initializer fails at its wrapper");
    Require(shared.log == "Sa32 Sa16 Sf2 ", "the second initializer frees only its own block");
    shared.log.clear();
    shared.failAt = 0;
    Require(Initialize(&c, &parameter) == 0 && c.impl != nullptr, "the third initializer succeeds");
    Require(shared.log == "Sa32 Sa16 Sa200 ", "the third initializer installs its own wrapper");
    shared.log.clear();
    Require(Terminate(&a, &parameter) == 0 && a.impl == nullptr, "the failed handle terminates");
    Require(shared.log == "Sf5 Sf1 Sf0 ", "the preserved wrapper is freed through its own allocator");
    Require(shared.blocks.size() == 6, "the shared allocator recorded six blocks");
    Require(shared.blocks[0] == nullptr && shared.blocks[1] == nullptr && shared.blocks[2] == nullptr && shared.blocks[5] == nullptr,
            "no block of the failed initializers or the released engine remains live");
    Require(shared.blocks[3] != nullptr && shared.blocks[4] != nullptr, "the successful initializer keeps its own block and wrapper");
    for (void* block : shared.blocks) {
        if (block != nullptr) std::free(block);
    }
}

struct PausedAllocator {
    XmlMemAllocator base;
    void* userData;
    std::vector<void*> blocks;
    std::string log;
    std::size_t allocations = 0;
    std::size_t pauseAt = 0;
    std::size_t failAt = 0;
    std::mutex mutex;
    std::condition_variable changed;
    bool paused = false;
    bool release = false;
};

void* APS5_VABI PausedAllocate(XmlMemAllocator* self, std::size_t size, void* userData) {
    auto* allocator = reinterpret_cast<PausedAllocator*>(self);
    Require(userData == allocator->userData, "paused allocate receives this allocator's user data");
    ++allocator->allocations;
    allocator->log += "a" + std::to_string(size) + " ";
    if (allocator->allocations == allocator->failAt) return nullptr;
    if (allocator->allocations == allocator->pauseAt) {
        std::unique_lock lock(allocator->mutex);
        allocator->paused = true;
        allocator->changed.notify_all();
        allocator->changed.wait(lock, [allocator] { return allocator->release; });
    }
    void* block = std::malloc(size);
    std::memset(block, 0xcd, size);
    allocator->blocks.push_back(block);
    return block;
}

void APS5_VABI PausedDeallocate(XmlMemAllocator* self, void* pointer, void* userData) {
    auto* allocator = reinterpret_cast<PausedAllocator*>(self);
    Require(userData == allocator->userData, "paused deallocate receives this allocator's user data");
    std::size_t index = 0;
    while (index < allocator->blocks.size() && allocator->blocks[index] != pointer) ++index;
    Require(index < allocator->blocks.size(), "paused deallocate receives a live block");
    allocator->log += "f" + std::to_string(index) + " ";
    std::free(pointer);
    allocator->blocks[index] = nullptr;
}

const XmlMemAllocatorVtable g_pausedVtable{TestDestroy, TestDestroy, PausedAllocate, PausedDeallocate};

void TestConcurrentInitialize() {
    PausedAllocator first{};
    PausedAllocator second{};
    first.base.vtable = &g_pausedVtable;
    first.userData = reinterpret_cast<void*>(0x1234);
    second.base.vtable = &g_pausedVtable;
    second.userData = reinterpret_cast<void*>(0x5678);
    first.pauseAt = 2;
    const XmlInitParameter firstParameter{&first.base, first.userData, {0x10000, 0x7777}};
    const XmlInitParameter secondParameter{&second.base, second.userData, {0x10000, 0x7777}};
    XmlHandle one{nullptr};
    XmlHandle two{nullptr};
    int resultOne = -1;
    std::thread worker([&] {
        resultOne = Initialize(&one, &firstParameter);
    });
    {
        std::unique_lock lock(first.mutex);
        first.changed.wait(lock, [&first] { return first.paused; });
    }
    const int resultTwo = Initialize(&two, &secondParameter);
    {
        std::lock_guard lock(first.mutex);
        first.release = true;
    }
    first.changed.notify_all();
    worker.join();

    Require(resultOne == 0 && one.impl != nullptr, "the parked initializer completes once its allocator returns");
    Require(resultTwo == 0x00850003 && two.impl == nullptr, "a concurrent initialize reports the initializer that is already running");
    Require(second.allocations == 0 && second.blocks.empty(), "the losing initializer never calls its allocator");
    Require(first.log == "a32 a16 a200 ", "only the winning initializer allocates the wrapper and the engine block");
    Require(_ZN3sce3Xml11Initializer9terminateEv(&two) == static_cast<int>(0x80850002) && second.log.empty(), "terminating the losing handle frees nothing");
    Require(_ZN3sce3Xml11Initializer9terminateEv(&one) == 0, "the winning initializer terminates");
    Require(first.log == "a32 a16 a200 f2 f1 f0 ", "the winning initializer frees its own blocks through its own allocator");
    for (void* block : first.blocks) {
        if (block != nullptr) std::free(block);
    }
}

void TestReusedImplementationAddress() {
    NamedAllocator first{{&g_namedVtable}, 'A', reinterpret_cast<void*>(0x1234)};
    NamedAllocator second{{&g_namedVtable}, 'B', reinterpret_cast<void*>(0x5678)};
    const XmlInitParameter firstParameter{&first.base, first.userData, {0x10000, 0x7777}};
    const XmlInitParameter secondParameter{&second.base, second.userData, {0x10000, 0x7777}};
    XmlHandle a{nullptr};
    XmlHandle b{nullptr};
    first.failAt = 3;
    Require(Initialize(&a, &firstParameter) == static_cast<int>(0x80851000) && a.impl != nullptr, "the failed handle stays set");
    Require(first.blocks.size() == 2 && first.blocks[0] == a.impl, "the failed handle holds its block and wrapper");
    second.reuse = a.impl;
    first.blocks[0] = nullptr;
    a.impl = nullptr;
    first.log.clear();
    second.failAt = 2;
    Require(Initialize(&b, &secondParameter) == static_cast<int>(0x80850001) && b.impl == nullptr, "the initializer on the reused block fails at its wrapper");
    Require(second.log == "Ba32 Ba16 Bf0 ", "the initializer on the reused block frees only its own block");
    Require(first.log.empty() && first.blocks[1] != nullptr, "the abandoned handle's wrapper is not freed through another allocator");
    Require(second.blocks.size() == 1 && second.blocks[0] == nullptr, "the initializer on the reused block left no live block");
    for (void* block : first.blocks) {
        if (block != nullptr) std::free(block);
    }
}

void TestRetainedFailedHandleDoesNotReleaseOtherClaim() {
    PausedAllocator retained{};
    retained.base.vtable = &g_pausedVtable;
    retained.userData = reinterpret_cast<void*>(0x1234);
    retained.failAt = 3;
    PausedAllocator concurrent{};
    concurrent.base.vtable = &g_pausedVtable;
    concurrent.userData = reinterpret_cast<void*>(0x5678);
    concurrent.pauseAt = 2;
    PausedAllocator third{};
    third.base.vtable = &g_pausedVtable;
    third.userData = reinterpret_cast<void*>(0x9abc);
    const XmlInitParameter retainedParameter{&retained.base, retained.userData, {0x10000, 0x7777}};
    const XmlInitParameter concurrentParameter{&concurrent.base, concurrent.userData, {0x10000, 0x7777}};
    const XmlInitParameter thirdParameter{&third.base, third.userData, {0x10000, 0x7777}};
    XmlHandle a{nullptr};
    XmlHandle b{nullptr};
    XmlHandle c{nullptr};
    Require(Initialize(&a, &retainedParameter) == static_cast<int>(0x80851000) && a.impl != nullptr, "a failed engine allocation keeps the handle set");
    Require(retained.log == "a32 a16 a200 ", "the retained handle allocates the implementation, the wrapper and the engine block");

    int resultB = -1;
    std::thread worker([&] {
        resultB = Initialize(&b, &concurrentParameter);
    });
    {
        std::unique_lock lock(concurrent.mutex);
        concurrent.changed.wait(lock, [&concurrent] { return concurrent.paused; });
    }

    Require(Terminate(&a, &retainedParameter) == 0, "the retained handle terminates while another initializer is parked");
    Require(retained.log == "a32 a16 a200 f1 f0 ", "the retained handle frees only its own wrapper and implementation");

    const int resultC = Initialize(&c, &thirdParameter);
    if (resultC != 0x00850003 || c.impl != nullptr) {
        std::fprintf(stderr, "C: result %#x set %d log '%s'\n", static_cast<unsigned>(resultC), c.impl != nullptr ? 1 : 0, third.log.c_str());
        Require(false, "a third initializer stays excluded while the parked initializer owns the claim");
    }
    Require(third.allocations == 0 && third.blocks.empty(), "the excluded initializer never calls its allocator");

    {
        std::lock_guard lock(concurrent.mutex);
        concurrent.release = true;
    }
    concurrent.changed.notify_all();
    worker.join();

    Require(resultB == 0 && b.impl != nullptr, "the parked initializer completes once its allocator returns");
    Require(concurrent.log == "a32 a16 a200 ", "the parked initializer allocates the wrapper and the engine block");
    Require(Terminate(&b, &concurrentParameter) == 0, "the parked initializer terminates");
    Require(concurrent.log == "a32 a16 a200 f2 f1 f0 ", "the parked initializer frees its own blocks");
    for (void* block : retained.blocks) {
        if (block != nullptr) std::free(block);
    }
    for (void* block : concurrent.blocks) {
        if (block != nullptr) std::free(block);
    }
}

void TestTerminateEmptyHandleKeepsActiveClaim() {
    PausedAllocator retiredOwner{};
    retiredOwner.base.vtable = &g_pausedVtable;
    retiredOwner.userData = reinterpret_cast<void*>(0x1234);
    PausedAllocator parked{};
    parked.base.vtable = &g_pausedVtable;
    parked.userData = reinterpret_cast<void*>(0x5678);
    parked.pauseAt = 2;
    PausedAllocator excluded{};
    excluded.base.vtable = &g_pausedVtable;
    excluded.userData = reinterpret_cast<void*>(0x9abc);
    const XmlInitParameter retiredOwnerParameter{&retiredOwner.base, retiredOwner.userData, {0x10000, 0x7777}};
    const XmlInitParameter parkedParameter{&parked.base, parked.userData, {0x10000, 0x7777}};
    const XmlInitParameter excludedParameter{&excluded.base, excluded.userData, {0x10000, 0x7777}};
    XmlHandle retired{nullptr};
    XmlHandle empty{nullptr};
    XmlHandle parkedHandle{nullptr};
    XmlHandle excludedHandle{nullptr};

    Require(Initialize(&retired, &retiredOwnerParameter) == 0 && retired.impl != nullptr, "the handle retired before the parked initializer initializes");
    Require(Terminate(&retired, &retiredOwnerParameter) == 0 && retired.impl == nullptr, "the handle retired before the parked initializer terminates");
    retiredOwner.log.clear();

    int resultParked = -1;
    std::thread worker([&] {
        resultParked = Initialize(&parkedHandle, &parkedParameter);
    });
    {
        std::unique_lock lock(parked.mutex);
        parked.changed.wait(lock, [&parked] { return parked.paused; });
    }

    Require(Terminate(&empty, nullptr) == static_cast<int>(0x80850002) && empty.impl == nullptr, "terminating a zero-initialized handle reports the uninitialized status");
    Require(Terminate(&retired, nullptr) == static_cast<int>(0x80850002) && retired.impl == nullptr, "terminating a handle retired by an earlier terminate reports the uninitialized status");
    Require(retiredOwner.log.empty(), "terminating an empty handle calls no allocator");

    const int resultExcluded = Initialize(&excludedHandle, &excludedParameter);
    if (resultExcluded != 0x00850003 || excludedHandle.impl != nullptr) {
        std::fprintf(stderr, "excluded: result %#x set %d log '%s'\n", static_cast<unsigned>(resultExcluded), excludedHandle.impl != nullptr ? 1 : 0, excluded.log.c_str());
        Require(false, "an empty handle terminated while another initializer is parked keeps that initializer's claim");
    }
    Require(excluded.allocations == 0 && excluded.blocks.empty(), "the excluded initializer never calls its allocator");

    {
        std::lock_guard lock(parked.mutex);
        parked.release = true;
    }
    parked.changed.notify_all();
    worker.join();

    Require(resultParked == 0 && parkedHandle.impl != nullptr, "the parked initializer completes after the empty handles are terminated");
    Require(parked.log == "a32 a16 a200 ", "the parked initializer allocates the wrapper and the engine block");
    Require(Terminate(&parkedHandle, &parkedParameter) == 0, "the parked initializer terminates");
    Require(parked.log == "a32 a16 a200 f2 f1 f0 ", "the parked initializer frees only its own blocks");
    for (void* block : parked.blocks) {
        if (block != nullptr) std::free(block);
    }
    for (void* block : retiredOwner.blocks) {
        if (block != nullptr) std::free(block);
    }
}

struct FaultingAllocator {
    XmlMemAllocator base;
    void* userData;
    std::vector<void*> blocks;
    std::string log;
    std::size_t allocations = 0;
    std::size_t deallocations = 0;
    std::size_t throwAllocateAt = 0;
    std::size_t throwDeallocateAt = 0;
};

void* APS5_VABI FaultingAllocate(XmlMemAllocator* self, std::size_t size, void* userData) {
    auto* allocator = reinterpret_cast<FaultingAllocator*>(self);
    Require(userData == allocator->userData, "faulting allocate receives the allocator's user data");
    ++allocator->allocations;
    allocator->log += "a" + std::to_string(size) + " ";
    if (allocator->allocations == allocator->throwAllocateAt) throw std::runtime_error("guest allocator fault");
    void* block = std::malloc(size);
    std::memset(block, 0xcd, size);
    allocator->blocks.push_back(block);
    return block;
}

void APS5_VABI FaultingDeallocate(XmlMemAllocator* self, void* pointer, void* userData) {
    auto* allocator = reinterpret_cast<FaultingAllocator*>(self);
    Require(userData == allocator->userData, "faulting deallocate receives the allocator's user data");
    ++allocator->deallocations;
    std::size_t index = 0;
    while (index < allocator->blocks.size() && allocator->blocks[index] != pointer) ++index;
    Require(index < allocator->blocks.size(), "faulting deallocate receives a live block");
    allocator->log += "f" + std::to_string(index) + " ";
    if (allocator->deallocations == allocator->throwDeallocateAt) throw std::runtime_error("guest deallocator fault");
    std::free(pointer);
    allocator->blocks[index] = nullptr;
}

const XmlMemAllocatorVtable g_faultingVtable{TestDestroy, TestDestroy, FaultingAllocate, FaultingDeallocate};

void TestInitializerAllocatorFault() {
    const auto checkThrow = [](std::size_t attempt, const char* expected) {
        FaultingAllocator faulting{};
        faulting.base.vtable = &g_faultingVtable;
        faulting.userData = reinterpret_cast<void*>(0x1234);
        faulting.throwAllocateAt = attempt;
        const XmlInitParameter parameter{&faulting.base, faulting.userData, {0x10000, 0x7777}};
        XmlHandle failed{};
        bool threw = false;
        try {
            Initialize(&failed, &parameter);
        } catch (const std::runtime_error& error) {
            threw = std::string_view(error.what()) == "guest allocator fault";
        }
        Require(threw, "the original allocator exception propagates out of initialize");
        Require(failed.impl == nullptr && faulting.log == expected, "initialize releases acquired blocks and clears the handle");
        for (void* block : faulting.blocks) Require(block == nullptr, "no block remains after the allocation exception");
        Require(Terminate(&failed, &parameter) == static_cast<int>(0x80850002), "the failed initializer cannot release a second time");
    };
    checkThrow(1, "a32 ");
    checkThrow(2, "a32 a16 f0 ");
    checkThrow(3, "a32 a16 a200 f1 f0 ");

    TestAllocator allocator{};
    allocator.base.vtable = &g_testVtable;
    void* const userData = reinterpret_cast<void*>(0x5678);
    allocator.expectedUserData = userData;
    const XmlInitParameter parameter{&allocator.base, userData, {0x10000, 0x7777}};
    XmlHandle recovered{nullptr};
    Require(Initialize(&recovered, &parameter) == 0 && recovered.impl != nullptr, "an initialize after an allocator fault succeeds");
    Require(allocator.log == "a32 a16 a200 ", "the initialize after an allocator fault allocates the wrapper and the engine block");
    Require(Terminate(&recovered, &parameter) == 0, "the initializer after an allocator fault terminates");
    Require(allocator.log == "a32 a16 a200 f2 f1 f0 ", "the initializer after an allocator fault frees its own blocks");
    for (void* block : allocator.blocks) {
        if (block != nullptr) std::free(block);
    }

    FaultingAllocator terminating{};
    terminating.base.vtable = &g_faultingVtable;
    terminating.userData = reinterpret_cast<void*>(0x9abc);
    terminating.throwDeallocateAt = 1;
    const XmlInitParameter terminatingParameter{&terminating.base, terminating.userData, {0x10000, 0x7777}};
    XmlHandle stuck{nullptr};
    Require(Initialize(&stuck, &terminatingParameter) == 0 && stuck.impl != nullptr, "the faulting deallocator initializes");
    bool threwDeallocate = false;
    try {
        Terminate(&stuck, &terminatingParameter);
    } catch (const std::runtime_error&) {
        threwDeallocate = true;
    }
    Require(threwDeallocate, "a deallocator fault propagates out of terminate");
    Require(stuck.impl == nullptr, "a throwing terminate retires the initializer handle");
    Require(terminating.log == "a32 a16 a200 f2 ", "the throwing terminate attempts to release only the engine block it reached");
    checkThrow(3, "a32 a16 a200 f1 f0 ");

    TestAllocator afterAllocator{};
    afterAllocator.base.vtable = &g_testVtable;
    void* const afterUserData = reinterpret_cast<void*>(0xdef0);
    afterAllocator.expectedUserData = afterUserData;
    const XmlInitParameter afterParameter{&afterAllocator.base, afterUserData, {0x10000, 0x7777}};
    XmlHandle afterTerminateFault{nullptr};
    Require(Initialize(&afterTerminateFault, &afterParameter) == 0 && afterTerminateFault.impl != nullptr, "an initialize after a deallocator fault succeeds");
    Require(afterAllocator.log == "a32 a16 a200 ", "the initialize after a deallocator fault allocates the wrapper and the engine block");
    Require(Terminate(&stuck, &terminatingParameter) == static_cast<int>(0x80850002), "a retired handle does not terminate after another initializer starts");
    Require(terminating.log == "a32 a16 a200 f2 ", "a retired handle releases nothing of the initializer that follows");
    _ZN3sce3Xml11InitializerD1Ev(&stuck);
    Require(terminating.log == "a32 a16 a200 f2 ", "the destructor of a retired handle releases nothing of the initializer that follows");
    Require(Terminate(&afterTerminateFault, &afterParameter) == 0, "the initializer after a deallocator fault terminates");
    Require(afterAllocator.log == "a32 a16 a200 f2 f1 f0 ", "the initializer after a deallocator fault frees its own blocks");
    for (void* block : afterAllocator.blocks) {
        if (block != nullptr) std::free(block);
    }
    TestAllocator finalAllocator{};
    finalAllocator.base.vtable = &g_testVtable;
    void* const finalUserData = reinterpret_cast<void*>(0x1357);
    finalAllocator.expectedUserData = finalUserData;
    const XmlInitParameter finalParameter{&finalAllocator.base, finalUserData, {0x10000, 0x7777}};
    XmlHandle afterRetiredHandle{nullptr};
    Require(Initialize(&afterRetiredHandle, &finalParameter) == 0 && afterRetiredHandle.impl != nullptr, "an initialize after a retired handle succeeds");
    Require(finalAllocator.log == "a32 a16 a200 ", "the initialize after a retired handle allocates the wrapper and the engine block");
    Require(Terminate(&afterRetiredHandle, &finalParameter) == 0, "the initializer after a retired handle terminates");
    Require(finalAllocator.log == "a32 a16 a200 f2 f1 f0 ", "the initializer after a retired handle frees its own blocks");
    for (void* block : finalAllocator.blocks) {
        if (block != nullptr) std::free(block);
    }
    for (void* block : terminating.blocks) {
        if (block != nullptr) std::free(block);
    }
}

void TestInitializerNullValidation() {
    bool threwNullSelf = false;
    try {
        _ZN3sce3Xml11Initializer10initializeEPKNS0_13InitParameterE(nullptr, nullptr);
    } catch (const std::invalid_argument&) {
        threwNullSelf = true;
    }
    Require(threwNullSelf, "Initializer::initialize rejects null self");

    XmlHandle handle{reinterpret_cast<void*>(0x1234)};
    _ZN3sce3Xml11InitializerC1Ev(&handle);
    Require(handle.impl == nullptr, "Initializer C1 clears impl");

    handle.impl = reinterpret_cast<void*>(0x1234);
    _ZN3sce3Xml11InitializerC2Ev(&handle);
    Require(handle.impl == nullptr, "Initializer C2 clears impl");

    XmlInitParameter paramWithoutAllocator{nullptr, nullptr, {0, 0}};
    bool threwNullAllocator = false;
    try {
        _ZN3sce3Xml11Initializer10initializeEPKNS0_13InitParameterE(&handle, &paramWithoutAllocator);
    } catch (const std::invalid_argument&) {
        threwNullAllocator = true;
    }
    Require(threwNullAllocator, "Initializer::initialize rejects null allocator");

    errno = 71;
    Require(_ZN3sce3Xml11Initializer10initializeEPKNS0_13InitParameterE(&handle, reinterpret_cast<const XmlInitParameter*>(0x10)) == static_cast<int>(0x80850003), "Initializer::initialize rejects unreadable parameter");
    Require(errno == 71, "Initializer::initialize preserves errno on unreadable parameter");

    bool threwTerminateNull = false;
    try {
        _ZN3sce3Xml11Initializer9terminateEv(nullptr);
    } catch (const std::invalid_argument&) {
        threwTerminateNull = true;
    }
    Require(threwTerminateNull, "Initializer::terminate rejects null self");

    bool threwDtorNull = false;
    try {
        _ZN3sce3Xml11InitializerD1Ev(nullptr);
    } catch (const std::invalid_argument&) {
        threwDtorNull = true;
    }
    Require(threwDtorNull, "Initializer D1 rejects null self");

    bool threwDtor2Null = false;
    try {
        _ZN3sce3Xml11InitializerD2Ev(nullptr);
    } catch (const std::invalid_argument&) {
        threwDtor2Null = true;
    }
    Require(threwDtor2Null, "Initializer D2 rejects null self");
}

void TestSimpleDataConstructors() {
    XmlSimpleData data1;
    _ZN3sce3Xml10SimpleDataC1Ev(&data1);
    Require(data1.data == nullptr && data1.size == 0, "SimpleData C1 default clears members");

    XmlSimpleData data2;
    _ZN3sce3Xml10SimpleDataC2Ev(&data2);
    Require(data2.data == nullptr && data2.size == 0, "SimpleData C2 default clears members");

    const char* sample = "hello";
    XmlSimpleData data3;
    _ZN3sce3Xml10SimpleDataC1EPKcm(&data3, sample, 5);
    Require(data3.data == sample && data3.size == 5, "SimpleData C1 param initializes members");

    XmlSimpleData data4;
    _ZN3sce3Xml10SimpleDataC2EPKcm(&data4, sample, 5);
    Require(data4.data == sample && data4.size == 5, "SimpleData C2 param initializes members");
}

struct SaxHandler;

struct SaxHandlerVtable {
    void* destructor;
    void* deletingDestructor;
    int(APS5_VABI* startDocument)(SaxHandler*, void*);
    int(APS5_VABI* startElement)(SaxHandler*, void*, const XmlString*, const XmlHandle*);
    int(APS5_VABI* characters)(SaxHandler*, void*, const XmlString*);
    int(APS5_VABI* endElement)(SaxHandler*, void*, const XmlString*);
    int(APS5_VABI* endDocument)(SaxHandler*, void*);
    int(APS5_VABI* node)(SaxHandler*, void*, int, const XmlString*);
    int(APS5_VABI* reference)(SaxHandler*, void*, int, const XmlString*);
    void(APS5_VABI* error)(SaxHandler*, void*, int);
};

struct SaxHandler {
    const SaxHandlerVtable* vtable;
    std::string events;
    void* expectedUserData = nullptr;
};

int RecordSaxEvent(SaxHandler* handler, void* userData, const std::string& event) {
    Require(userData == handler->expectedUserData, "SAX callback receives the user data");
    handler->events += event + "|";
    return 0;
}

int APS5_VABI OnSaxStartDocument(SaxHandler* handler, void* userData) {
    return RecordSaxEvent(handler, userData, "SD");
}

int APS5_VABI OnSaxStartElement(SaxHandler* handler, void* userData, const XmlString* name, const XmlHandle*) {
    const std::string tag = name->size == 0 ? std::string() : std::string(name->buffer, name->size);
    return RecordSaxEvent(handler, userData, "SE:" + tag);
}

int APS5_VABI OnSaxCharacters(SaxHandler* handler, void* userData, const XmlString* text) {
    const std::string body = text->size == 0 ? std::string() : std::string(text->buffer, text->size);
    return RecordSaxEvent(handler, userData, "CH:" + body);
}

int APS5_VABI OnSaxEndElement(SaxHandler* handler, void* userData, const XmlString* name) {
    const std::string tag = name->size == 0 ? std::string() : std::string(name->buffer, name->size);
    return RecordSaxEvent(handler, userData, "EE:" + tag);
}

int APS5_VABI OnSaxEndDocument(SaxHandler* handler, void* userData) {
    return RecordSaxEvent(handler, userData, "ED");
}

int APS5_VABI OnSaxNode(SaxHandler* handler, void* userData, int kind, const XmlString*) {
    return RecordSaxEvent(handler, userData, "N" + std::to_string(kind));
}

int APS5_VABI OnSaxReference(SaxHandler* handler, void* userData, int kind, const XmlString*) {
    return RecordSaxEvent(handler, userData, "R" + std::to_string(kind));
}

void APS5_VABI OnSaxError(SaxHandler* handler, void* userData, int status) {
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "ERR:%x", static_cast<unsigned>(status));
    RecordSaxEvent(handler, userData, buffer);
}

const SaxHandlerVtable g_saxHandlerVtable{
    nullptr,
    nullptr,
    OnSaxStartDocument,
    OnSaxStartElement,
    OnSaxCharacters,
    OnSaxEndElement,
    OnSaxEndDocument,
    OnSaxNode,
    OnSaxReference,
    OnSaxError,
};

struct SaxChunk {
    const char* bytes;
    std::size_t size;
    bool last;
    int expectedStatus;
    const char* expectedEvents;
};

void RunSaxBomSequence(XmlHandle* initializer, const SaxChunk* chunks, std::size_t count, const char* label) {
    void* const handlerUserData = reinterpret_cast<void*>(0x4321);
    SaxHandler handler{&g_saxHandlerVtable, {}, handlerUserData};
    XmlHandle parser{nullptr};
    _ZN3sce3Xml3Sax6ParserC1Ev(&parser);
    Require(_ZN3sce3Xml3Sax6Parser10initializeEPKNS0_11InitializerE(&parser, initializer) == 0, label);
    _ZN3sce3Xml3Sax6Parser11setUserDataEPv(&parser, handlerUserData);
    Require(_ZN3sce3Xml3Sax6Parser18setDocumentHandlerEPNS1_15DocumentHandlerE(&parser, &handler) == 0, label);
    for (std::size_t i = 0; i < count; ++i) {
        const XmlString input{chunks[i].bytes, chunks[i].size};
        const int status = _ZN3sce3Xml3Sax6Parser5parseEPKNS0_6StringEb(&parser, &input, chunks[i].last);
        if (status != chunks[i].expectedStatus || handler.events != chunks[i].expectedEvents) {
            std::fprintf(stderr, "%s[%zu]: status %#x expected %#x events '%s' expected '%s'\n", label, i,
                    static_cast<unsigned>(status), static_cast<unsigned>(chunks[i].expectedStatus),
                    handler.events.c_str(), chunks[i].expectedEvents);
            Require(false, label);
        }
    }
    Require(_ZN3sce3Xml3Sax6Parser9terminateEv(&parser) == 0, label);
    _ZN3sce3Xml3Sax6ParserD1Ev(&parser);
}

void TestSaxSplitUtf8Bom() {
    TestAllocator allocator{};
    allocator.base.vtable = &g_testVtable;
    void* const allocUserData = reinterpret_cast<void*>(0x1234);
    allocator.expectedUserData = allocUserData;
    const XmlInitParameter parameter{&allocator.base, allocUserData, {0, 0}};
    XmlHandle initializer{nullptr};
    Require(Initialize(&initializer, &parameter) == 0, "BOM test initializer starts");

    const SaxChunk standaloneThreeByte[] = {
        {"\xef\xbb\xbf", 3, false, 0x00850001, "SD|"},
        {"<a/>", 4, true, 0, "SD|SE:a|EE:a|ED|"},
    };
    RunSaxBomSequence(&initializer, standaloneThreeByte, 2, "3-byte BOM chunk");

    const SaxChunk splitOnePlusTwo[] = {
        {"\xef", 1, false, 0x00850001, ""},
        {"\xbb\xbf<a/>", 6, true, 0, "SD|SE:a|EE:a|ED|"},
    };
    RunSaxBomSequence(&initializer, splitOnePlusTwo, 2, "1+2 split BOM");

    const SaxChunk splitTwoPlusOne[] = {
        {"\xef\xbb", 2, false, 0x00850001, ""},
        {"\xbf<a/>", 5, true, 0, "SD|SE:a|EE:a|ED|"},
    };
    RunSaxBomSequence(&initializer, splitTwoPlusOne, 2, "2+1 split BOM");

    const SaxChunk splitOneByOne[] = {
        {"\xef", 1, false, 0x00850001, ""},
        {"\xbb", 1, false, 0x00850001, ""},
        {"\xbf<a/>", 5, true, 0, "SD|SE:a|EE:a|ED|"},
    };
    RunSaxBomSequence(&initializer, splitOneByOne, 3, "1+1+1 split BOM");

    const SaxChunk bomOnlyFinal[] = {
        {"\xef\xbb\xbf", 3, true, static_cast<int>(0x80850019), "SD|ERR:80850019|"},
    };
    RunSaxBomSequence(&initializer, bomOnlyFinal, 1, "BOM-only final chunk");

    const SaxChunk partialPrefixMismatch[] = {
        {"\xef\xbb", 2, false, 0x00850001, ""},
        {"X<a/>", 5, true, static_cast<int>(0x8085000b), "SD|ERR:8085000b|"},
    };
    RunSaxBomSequence(&initializer, partialPrefixMismatch, 2, "partial BOM prefix followed by non-BOM");

    Require(Terminate(&initializer, nullptr) == 0, "BOM test initializer terminates");
    for (void* block : allocator.blocks) {
        if (block != nullptr) std::free(block);
    }
}

struct CrossFreeAllocator {
    XmlMemAllocator base;
    void* userData;
    std::vector<void*> blocks;
    std::vector<void*> foreign;
    std::string log;
    std::size_t allocations = 0;
    std::size_t deallocations = 0;
    std::size_t failAllocateAt = 0;
    void* throwOnPointer = nullptr;
};

void* APS5_VABI CrossFreeAllocate(XmlMemAllocator* self, std::size_t size, void* userData) {
    auto* allocator = reinterpret_cast<CrossFreeAllocator*>(self);
    Require(userData == allocator->userData, "cross-free allocate receives the allocator's user data");
    ++allocator->allocations;
    allocator->log += "a" + std::to_string(size) + " ";
    if (allocator->allocations == allocator->failAllocateAt) return nullptr;
    void* block = std::malloc(size);
    std::memset(block, 0xcd, size);
    allocator->blocks.push_back(block);
    return block;
}

void APS5_VABI CrossFreeDeallocate(XmlMemAllocator* self, void* pointer, void* userData) {
    auto* allocator = reinterpret_cast<CrossFreeAllocator*>(self);
    Require(userData == allocator->userData, "cross-free deallocate receives the allocator's user data");
    ++allocator->deallocations;
    std::size_t index = 0;
    while (index < allocator->blocks.size() && allocator->blocks[index] != pointer) ++index;
    if (index == allocator->blocks.size()) {
        allocator->log += "x ";
        allocator->foreign.push_back(pointer);
        return;
    }
    allocator->log += "f" + std::to_string(index) + " ";
    if (pointer == allocator->throwOnPointer) throw std::runtime_error("cross-free deallocator fault");
    std::free(pointer);
    allocator->blocks[index] = nullptr;
}

const XmlMemAllocatorVtable g_crossFreeVtable{TestDestroy, TestDestroy, CrossFreeAllocate, CrossFreeDeallocate};

void TestThrowingWrapperDeallocationLeavesNoStaleWrapper() {
    CrossFreeAllocator retiring{};
    retiring.base.vtable = &g_crossFreeVtable;
    retiring.userData = reinterpret_cast<void*>(0x1234);
    const XmlInitParameter retiringParameter{&retiring.base, retiring.userData, {0x10000, 0x7777}};
    XmlHandle retired{nullptr};
    Require(Initialize(&retired, &retiringParameter) == 0 && retired.impl != nullptr, "the wrapper-fault initializer starts");
    Require(retiring.blocks.size() >= 2 && retiring.log.starts_with("a32 a16 "), "the wrapper-fault initializer allocates the implementation and the wrapper");
    void* const retiredWrapper = retiring.blocks[1];
    retiring.throwOnPointer = retiredWrapper;

    bool threwWrapperDeallocation = false;
    try {
        Terminate(&retired, &retiringParameter);
    } catch (const std::runtime_error&) {
        threwWrapperDeallocation = true;
    }
    Require(threwWrapperDeallocation, "a wrapper deallocator fault propagates out of terminate");
    Require(retired.impl == nullptr, "the wrapper deallocator fault retires the initializer handle");
    Require(retiring.blocks[1] == retiredWrapper, "the throwing deallocation leaves the wrapper block unfreed");

    CrossFreeAllocator failing{};
    failing.base.vtable = &g_crossFreeVtable;
    failing.userData = reinterpret_cast<void*>(0x5678);
    failing.failAllocateAt = 2;
    const XmlInitParameter failingParameter{&failing.base, failing.userData, {0x10000, 0x7777}};
    XmlHandle failed{nullptr};
    Require(Initialize(&failed, &failingParameter) == static_cast<int>(0x80850001), "an initialize whose wrapper allocation fails reports no memory");
    Require(failed.impl == nullptr, "the failed wrapper allocation retires the new handle");
    if (!failing.foreign.empty() || failing.log != "a32 a16 f0 ") {
        std::fprintf(stderr, "cross-free: foreign %zu log '%s'\n", failing.foreign.size(), failing.log.c_str());
        Require(false, "the failed wrapper allocation never frees the retired initializer's wrapper through the new allocator");
    }
    Require(retiring.blocks[1] == retiredWrapper, "the unfreed wrapper stays owned by the retired initializer's allocator");
    for (void* block : retiring.blocks) {
        if (block != nullptr) std::free(block);
    }
    for (void* block : failing.blocks) {
        if (block != nullptr) std::free(block);
    }
}

}

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "wrapper") == 0) {
        TestWrapperOwnership();
    } else if (argc > 1 && std::strcmp(argv[1], "preserved") == 0) {
        TestPreservedWrapperRelease();
    } else {
        TestReusedImplementationAddress();
        TestRetainedFailedHandleDoesNotReleaseOtherClaim();
        TestMemAllocatorBase();
        TestInitializerNullValidation();
        TestSimpleDataConstructors();
        TestTwoAllocators();
        TestConcurrentInitialize();
        TestTerminateEmptyHandleKeepsActiveClaim();
        TestInitializerAllocatorFault();
        TestInitializer();
        TestSaxSplitUtf8Bom();
        TestThrowingWrapperDeallocationLeavesNoStaleWrapper();
    }
    std::puts("guest_xml_initializer: all checks passed");
    return 0;
}
