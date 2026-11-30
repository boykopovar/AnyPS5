#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "JSC/WTF accessor check failed at line %u\n", location.line());
        std::abort();
    }
}

struct alignas(16) Guest {
    unsigned char bytes[256] {};
    template<typename T> void Set(std::size_t offset, T value) { std::memcpy(bytes + offset, &value, sizeof(T)); }
    template<typename T> T Get(std::size_t offset) const { T value; std::memcpy(&value, bytes + offset, sizeof(T)); return value; }
};

void TestRootObjectGlobalObject() {
    Guest root;
    Require(_ZNK3JSC8Bindings10RootObject12globalObjectEv(&root) == nullptr);
    std::uint64_t slot = 0;
    root.Set<void*>(24, &slot);
    Require(_ZNK3JSC8Bindings10RootObject12globalObjectEv(&root) == nullptr);
    Guest globalObject;
    slot = reinterpret_cast<std::uint64_t>(&globalObject);
    Require(_ZNK3JSC8Bindings10RootObject12globalObjectEv(&root) == &globalObject);
}

void TestCallerFrame() {
    Guest frame, caller;
    caller.Set<std::uint32_t>(0, 1);
    frame.Set<void*>(16, &caller);
    void* result = reinterpret_cast<void*>(0x1);
    Require(_ZN3JSC17DebuggerCallFrame11callerFrameEv(&result, &frame) == &result);
    Require(result == nullptr);
    Require(caller.Get<std::uint32_t>(0) == 1);

    frame.Set<void*>(8, &frame);
    _ZN3JSC17DebuggerCallFrame11callerFrameEv(&result, &frame);
    Require(result == &caller);
    Require(caller.Get<std::uint32_t>(0) == 2);

    frame.Set<void*>(8, nullptr);
    frame.Set<std::uint8_t>(84, 1);
    _ZN3JSC17DebuggerCallFrame11callerFrameEv(&result, &frame);
    Require(result == &caller);
    Require(caller.Get<std::uint32_t>(0) == 3);

    frame.Set<void*>(16, nullptr);
    _ZN3JSC17DebuggerCallFrame11callerFrameEv(&result, &frame);
    Require(result == nullptr);
}

void TestRegularExpressionCopy() {
    Guest original, copy, privateData;
    privateData.Set<std::uint32_t>(0, 4);
    original.Set<void*>(0, &privateData);
    _ZN3JSC4Yarr17RegularExpressionC1ERKS1_(&copy, &original);
    Require(copy.Get<void*>(0) == &privateData);
    Require(privateData.Get<std::uint32_t>(0) == 5);
    Guest second;
    _ZN3JSC4Yarr17RegularExpressionC2ERKS1_(&second, &copy);
    Require(second.Get<void*>(0) == &privateData);
    Require(privateData.Get<std::uint32_t>(0) == 6);

    Guest empty, emptyCopy;
    emptyCopy.Set<void*>(0, &privateData);
    _ZN3JSC4Yarr17RegularExpressionC1ERKS1_(&emptyCopy, &empty);
    Require(emptyCopy.Get<void*>(0) == nullptr);
    Require(privateData.Get<std::uint32_t>(0) == 6);
}

void TestAutomaticThreadTryStop() {
    Guest thread;
    Require(_ZN3WTF15AutomaticThread7tryStopERKNS_14AbstractLockerE(&thread, &thread));
    Require(thread.Get<std::uint8_t>(41) == 0);

    thread.Set<std::uint8_t>(41, 1);
    thread.Set<std::uint8_t>(43, 1);
    Require(!_ZN3WTF15AutomaticThread7tryStopERKNS_14AbstractLockerE(&thread, &thread));
    Require(thread.Get<std::uint8_t>(41) == 1);

    thread.Set<std::uint8_t>(43, 0);
    Require(_ZN3WTF15AutomaticThread7tryStopERKNS_14AbstractLockerE(&thread, &thread));
    Require(thread.Get<std::uint8_t>(41) == 0);
}

void TestMemoryPressureProcessState() {
    Guest handler;
    handler.Set<std::uint8_t>(9, 1);
    _ZN3WTF21MemoryPressureHandler15setProcessStateENS_18WebsamProcessStateE(&handler, 0);
    Require(handler.Get<std::uint8_t>(9) == 0);
    _ZN3WTF21MemoryPressureHandler15setProcessStateENS_18WebsamProcessStateE(&handler, 1);
    Require(handler.Get<std::uint8_t>(9) == 1);
    Require(handler.Get<std::uint8_t>(8) == 0 && handler.Get<std::uint8_t>(10) == 0);
}

}

int main() {
    TestRootObjectGlobalObject();
    TestCallerFrame();
    TestRegularExpressionCopy();
    TestAutomaticThreadTryStop();
    TestMemoryPressureProcessState();
    std::puts("JSC/WTF accessors: ok");
    return 0;
}
