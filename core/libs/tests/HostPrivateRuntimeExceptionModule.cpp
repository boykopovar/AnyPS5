#include <fstream>
#include <stdexcept>
#include <string>

extern "C" bool PrivateRuntimeCatchesThrow() {
    try {
        throw 42;
    } catch (int value) {
        return value == 42;
    }
    return false;
}

extern "C" bool PrivateRuntimeCatchesStreamFailure() {
    std::ifstream file("/proc/self");
    std::string line;
    std::getline(file, line);
    return file.bad();
}

extern "C" bool PrivateRuntimeRethrows() {
    try {
        try {
            throw std::runtime_error("rethrown");
        } catch (...) {
            throw;
        }
    } catch (const std::runtime_error& error) {
        return std::string(error.what()) == "rethrown";
    }
    return false;
}

extern "C" bool PrivateRuntimeRunsCleanups() {
    struct Mark {
        bool& done;
        ~Mark() { done = true; }
    };
    bool done = false;
    try {
        Mark mark {done};
        throw std::logic_error("cleanup");
    } catch (const std::logic_error&) {
        return done;
    }
    return false;
}

namespace {
struct ResumeMark {
    bool& done;
    ~ResumeMark() { done = true; }
};
[[gnu::noinline]] void ThrowThroughMark(bool& done) {
    ResumeMark mark {done};
    throw std::logic_error("resumed");
}
}

namespace HostPrivateRuntime {
struct First {
    long words[3] {1, 2, 3};
    virtual ~First() = default;
};
struct Second {
    int value = 42;
    virtual ~Second() = default;
};
struct Both : First, Second {};
} // namespace HostPrivateRuntime

extern "C" bool PrivateRuntimeResumesThroughCleanup() {
    bool done = false;
    try {
        ThrowThroughMark(done);
    } catch (const std::logic_error&) {
        return done;
    }
    return false;
}

extern "C" void PrivateRuntimeThrowsOut() {
    throw std::runtime_error("escaped");
}

extern "C" void PrivateRuntimeThrowsSecondBase() {
    throw HostPrivateRuntime::Both();
}

extern "C" void PrivateRuntimeThrowsSecondBasePointer() {
    static HostPrivateRuntime::Both both;
    throw static_cast<HostPrivateRuntime::Both*>(&both);
}
