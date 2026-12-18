#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <initializer_list>
#include <stdexcept>

namespace HostPrivateRuntime {
struct First {
    long words[3] {1, 2, 3};
    virtual ~First() = default;
};
struct Second {
    int value = 42;
    virtual ~Second() = default;
};
} // namespace HostPrivateRuntime

namespace {
template <typename T>
T Symbol(void* module, const char* name) {
    const auto symbol = reinterpret_cast<T>(dlsym(module, name));
    if (!symbol) std::fprintf(stderr, "%s is missing\n", name);
    return symbol;
}

bool CatchesOut(void (*throwsOut)()) {
    try {
        throwsOut();
    } catch (const std::runtime_error& error) {
        return std::strcmp(error.what(), "escaped") == 0;
    }
    return false;
}

bool CatchesSecondBase(void (*throwsOut)()) {
    try {
        throwsOut();
    } catch (const HostPrivateRuntime::Second& second) {
        return second.value == 42;
    }
    return false;
}

bool CatchesSecondBaseRethrown(void (*throwsOut)()) {
    try {
        try {
            throwsOut();
        } catch (const HostPrivateRuntime::Second&) {
            throw;
        }
    } catch (const HostPrivateRuntime::Second& second) {
        return second.value == 42;
    } catch (...) {
        return false;
    }
    return false;
}

bool CatchesSecondBasePointer(void (*throwsOut)()) {
    try {
        throwsOut();
    } catch (HostPrivateRuntime::Second* second) {
        return second->value == 42;
    }
    return false;
}
}

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: %s <module>\n", argv[0]);
        return 2;
    }
    void* module = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!module) {
        std::fprintf(stderr, "%s\n", dlerror());
        return 1;
    }
    for (const char* name : {"PrivateRuntimeCatchesThrow", "PrivateRuntimeCatchesStreamFailure", "PrivateRuntimeRethrows", "PrivateRuntimeRunsCleanups", "PrivateRuntimeResumesThroughCleanup"}) {
        const auto check = Symbol<bool (*)()>(module, name);
        if (!check) return 1;
        if (!check()) {
            std::fprintf(stderr, "%s failed\n", name);
            return 1;
        }
    }
    const struct {
        const char* name;
        bool (*catches)(void (*)());
        const char* how;
    } escapes[] {
        {"PrivateRuntimeThrowsOut", CatchesOut, "as std::runtime_error"},
        {"PrivateRuntimeThrowsSecondBase", CatchesSecondBase, "as its second base"},
        {"PrivateRuntimeThrowsSecondBase", CatchesSecondBaseRethrown, "as its second base after a rethrow"},
        {"PrivateRuntimeThrowsSecondBasePointer", CatchesSecondBasePointer, "as a pointer to its second base"},
    };
    for (const auto& escape : escapes) {
        const auto throwsOut = Symbol<void (*)()>(module, escape.name);
        if (!throwsOut) return 1;
        if (!escape.catches(throwsOut)) {
            std::fprintf(stderr, "the exception from %s was not caught %s\n", escape.name, escape.how);
            return 1;
        }
    }
    std::puts("private runtime exceptions caught");
    return 0;
}
