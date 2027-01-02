#include "prx/libSceJsc/libSceJsc.hpp"
#include "prx/libc/include/General.hpp"
#include "tests/GuardedBuffer.hpp"

#include <cerrno>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace {

using Jsc::JscAbi::ProtoCallFrame;
using CodeBlockFunction = void* (APS5_VABI*)(const ProtoCallFrame*);
using NeedArityCheckFunction = bool (APS5_VABI*)(ProtoCallFrame*);
using InitFunction = void (APS5_VABI*)(ProtoCallFrame*, void*, void*, void*, std::uint64_t, int, std::uint64_t*);

static_assert(std::is_same_v<decltype(&_ZNK3JSC14ProtoCallFrame9codeBlockEv), CodeBlockFunction>);
static_assert(std::is_same_v<decltype(&_ZN3JSC14ProtoCallFrame14needArityCheckEv), NeedArityCheckFunction>);
static_assert(std::is_same_v<decltype(&_ZN3JSC14ProtoCallFrame4initEPNS_9CodeBlockEPNS_14JSGlobalObjectEPNS_8JSObjectENS_7JSValueEiPS7_), InitFunction>);

constexpr unsigned char kPoison = 0xA5;

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "ProtoCallFrame check failed at line %d\n", line);
        std::abort();
    }
}

struct alignas(8) FrameBytes {
    unsigned char bytes[sizeof(ProtoCallFrame)];

    FrameBytes() { std::memset(bytes, kPoison, sizeof(bytes)); }
    ProtoCallFrame* Frame() { return reinterpret_cast<ProtoCallFrame*>(bytes); }
    template <typename T>
    T Read(std::size_t offset) const {
        T value{};
        std::memcpy(&value, bytes + offset, sizeof(T));
        return value;
    }
    template <typename T>
    void Write(std::size_t offset, T value) {
        std::memcpy(bytes + offset, &value, sizeof(T));
    }
};

void Init(FrameBytes& frame, void* globalObject, void* callee, std::uint64_t thisValue, int count, std::uint64_t* args) {
    _ZN3JSC14ProtoCallFrame4initEPNS_9CodeBlockEPNS_14JSGlobalObjectEPNS_8JSObjectENS_7JSValueEiPS7_(
        frame.Frame(), nullptr, globalObject, callee, thisValue, count, args);
}

template <typename Function>
bool Throws(Function function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

template <typename Function>
bool GuestFaults(Function function, const char* name) {
    try {
        static_cast<void>(function());
    } catch (const GuestFaultError& error) {
        const std::string message = error.what();
        return message.find(name) != std::string::npos && message.find("faults on") != std::string::npos;
    } catch (const std::runtime_error&) {
        return false;
    }
    return false;
}

void TestInitWritesEveryField() {
    FrameBytes frame;
    int globalObject = 0;
    int callee = 0;
    std::uint64_t args[3] = {0x1111, 0x2222, 0x3333};
    const std::uint64_t thisValue = 0xFFFE000000000007ull;
    Init(frame, &globalObject, &callee, thisValue, 4, args);
    Check(frame.Read<std::uint64_t>(0) == 0, __LINE__);
    Check(frame.Read<std::uintptr_t>(8) == reinterpret_cast<std::uintptr_t>(&callee), __LINE__);
    Check(frame.Read<std::int32_t>(16) == 4, __LINE__);
    Check(frame.Read<std::int32_t>(20) == 0, __LINE__);
    Check(frame.Read<std::uint64_t>(24) == thisValue, __LINE__);
    Check(frame.Read<std::uint32_t>(32) == 5, __LINE__);
    Check(frame.Read<unsigned char>(36) == 0, __LINE__);
    for (std::size_t offset = 37; offset < 40; ++offset) Check(frame.bytes[offset] == kPoison, __LINE__);
    Check(frame.Read<std::uint64_t*>(40) == args, __LINE__);
    Check(frame.Read<std::uintptr_t>(48) == reinterpret_cast<std::uintptr_t>(&globalObject), __LINE__);
    Check(args[0] == 0x1111 && args[1] == 0x2222 && args[2] == 0x3333, __LINE__);
}

void TestInitAcceptsNullPointers() {
    FrameBytes frame;
    Init(frame, nullptr, nullptr, 0, 1, nullptr);
    Check(frame.Read<std::uint64_t>(0) == 0, __LINE__);
    Check(frame.Read<std::uint64_t>(8) == 0, __LINE__);
    Check(frame.Read<std::int32_t>(16) == 1, __LINE__);
    Check(frame.Read<std::uint64_t>(24) == 0, __LINE__);
    Check(frame.Read<std::uint32_t>(32) == 1, __LINE__);
    Check(frame.Read<std::uint64_t*>(40) == nullptr, __LINE__);
    Check(frame.Read<std::uint64_t>(48) == 0, __LINE__);
}

void TestPaddedArgumentCount() {
    struct Case {
        int count;
        std::uint32_t padded;
    };
    const Case cases[] = {
        {0, 1u},
        {1, 1u},
        {2, 3u},
        {3, 3u},
        {6, 7u},
        {7, 7u},
        {INT_MAX, 0x7FFFFFFFu},
        {INT_MAX - 1, 0x7FFFFFFFu},
        {INT_MIN, 0x80000001u},
        {-1, 0xFFFFFFFFu},
        {-4, 0xFFFFFFFDu},
        {-5, 0xFFFFFFFBu},
        {-6, 0xFFFFFFFBu},
    };
    for (const Case& test : cases) {
        FrameBytes frame;
        Init(frame, nullptr, nullptr, 0, test.count, nullptr);
        Check(frame.Read<std::uint32_t>(32) == test.padded, __LINE__);
        Check(frame.Read<std::int32_t>(16) == test.count, __LINE__);
    }
}

void TestInitClearsArityMismatchAndTag() {
    FrameBytes frame;
    frame.Write<bool>(36, true);
    frame.Write<std::int32_t>(20, 0x1234);
    Check(_ZN3JSC14ProtoCallFrame14needArityCheckEv(frame.Frame()), __LINE__);
    Init(frame, nullptr, nullptr, 0, 2, nullptr);
    Check(!_ZN3JSC14ProtoCallFrame14needArityCheckEv(frame.Frame()), __LINE__);
    Check(frame.Read<std::int32_t>(20) == 0, __LINE__);
}

void TestNeedArityCheckReadsTheFlag() {
    FrameBytes frame;
    frame.Write<bool>(36, false);
    Check(!_ZN3JSC14ProtoCallFrame14needArityCheckEv(frame.Frame()), __LINE__);
    frame.Write<bool>(36, true);
    FrameBytes before = frame;
    Check(_ZN3JSC14ProtoCallFrame14needArityCheckEv(frame.Frame()), __LINE__);
    Check(std::memcmp(before.bytes, frame.bytes, sizeof(frame.bytes)) == 0, __LINE__);
}

void TestCodeBlockReadsSlotZero() {
    FrameBytes frame;
    int codeBlock = 0;
    frame.Write<std::uintptr_t>(0, reinterpret_cast<std::uintptr_t>(&codeBlock));
    FrameBytes before = frame;
    Check(_ZNK3JSC14ProtoCallFrame9codeBlockEv(frame.Frame()) == &codeBlock, __LINE__);
    Check(std::memcmp(before.bytes, frame.bytes, sizeof(frame.bytes)) == 0, __LINE__);
    Init(frame, nullptr, nullptr, 0, 1, nullptr);
    Check(_ZNK3JSC14ProtoCallFrame9codeBlockEv(frame.Frame()) == nullptr, __LINE__);
}

void TestReinitReplacesFields() {
    FrameBytes frame;
    int firstGlobal = 0;
    int secondGlobal = 0;
    std::uint64_t args[2] = {};
    Init(frame, &firstGlobal, &firstGlobal, 0xA, 3, args);
    Init(frame, &secondGlobal, nullptr, 0xB, 6, nullptr);
    Check(frame.Read<std::uint64_t>(8) == 0, __LINE__);
    Check(frame.Read<std::int32_t>(16) == 6, __LINE__);
    Check(frame.Read<std::uint64_t>(24) == 0xB, __LINE__);
    Check(frame.Read<std::uint32_t>(32) == 7, __LINE__);
    Check(frame.Read<std::uint64_t*>(40) == nullptr, __LINE__);
    Check(frame.Read<std::uintptr_t>(48) == reinterpret_cast<std::uintptr_t>(&secondGlobal), __LINE__);
}

void TestNullFrameThrows() {
    Check(Throws([] { _ZNK3JSC14ProtoCallFrame9codeBlockEv(nullptr); }), __LINE__);
    Check(Throws([] { _ZN3JSC14ProtoCallFrame14needArityCheckEv(nullptr); }), __LINE__);
    Check(Throws([] {
        _ZN3JSC14ProtoCallFrame4initEPNS_9CodeBlockEPNS_14JSGlobalObjectEPNS_8JSObjectENS_7JSValueEiPS7_(
            nullptr, nullptr, nullptr, nullptr, 0, 1, nullptr);
    }), __LINE__);
}

void TestUnreadableFrameFaults() {
    GuardedBuffer mapped;
    mapped.NoAccess();
    auto* const unreadable = mapped.Front<ProtoCallFrame>();
    errno = 71;
    Check(GuestFaults([&] { return _ZNK3JSC14ProtoCallFrame9codeBlockEv(unreadable); }, "_ZNK3JSC14ProtoCallFrame9codeBlockEv") && errno == 71, __LINE__);
    errno = 71;
    Check(GuestFaults([&] { return _ZN3JSC14ProtoCallFrame14needArityCheckEv(unreadable); }, "_ZN3JSC14ProtoCallFrame14needArityCheckEv") && errno == 71, __LINE__);
}

void TestInitFaults() {
    int globalObject = 0;
    int callee = 0;
    std::uint64_t args[2] = {0x1111, 0x2222};
    constexpr const char* function = "_ZN3JSC14ProtoCallFrame4initEPNS_9CodeBlockEPNS_14JSGlobalObjectEPNS_8JSObjectENS_7JSValueEiPS7_";
    GuardedBuffer readOnly;
    readOnly.ReadOnly();
    auto* const readOnlyFrame = readOnly.Front<ProtoCallFrame>();
    unsigned char readOnlyBefore[sizeof(ProtoCallFrame)];
    std::memcpy(readOnlyBefore, readOnlyFrame, sizeof(readOnlyBefore));
    errno = 71;
    Check(GuestFaults([&] {
        _ZN3JSC14ProtoCallFrame4initEPNS_9CodeBlockEPNS_14JSGlobalObjectEPNS_8JSObjectENS_7JSValueEiPS7_(
            readOnlyFrame, nullptr, &globalObject, &callee, 0xFFFE000000000007ull, 2, args);
    }, function) && errno == 71, __LINE__);
    Check(std::memcmp(readOnlyFrame, readOnlyBefore, sizeof(readOnlyBefore)) == 0, __LINE__);
    GuardedBuffer straddling;
    auto* const straddlingFrame = reinterpret_cast<ProtoCallFrame*>(straddling.At<unsigned char>(offsetof(ProtoCallFrame, args)));
    errno = 71;
    Check(GuestFaults([&] {
        _ZN3JSC14ProtoCallFrame4initEPNS_9CodeBlockEPNS_14JSGlobalObjectEPNS_8JSObjectENS_7JSValueEiPS7_(
            straddlingFrame, nullptr, &globalObject, &callee, 0xFFFE000000000007ull, 2, args);
    }, function) && errno == 71, __LINE__);
    errno = 71;
    Check(GuestFaults([&] {
        _ZN3JSC14ProtoCallFrame4initEPNS_9CodeBlockEPNS_14JSGlobalObjectEPNS_8JSObjectENS_7JSValueEiPS7_(
            reinterpret_cast<ProtoCallFrame*>(std::uintptr_t{0x10}), nullptr, &globalObject, &callee, 0xFFFE000000000007ull, 2, args);
    }, function) && errno == 71, __LINE__);
}

} // namespace

int main() {
    TestInitWritesEveryField();
    TestInitAcceptsNullPointers();
    TestPaddedArgumentCount();
    TestInitClearsArityMismatchAndTag();
    TestNeedArityCheckReadsTheFlag();
    TestCodeBlockReadsSlotZero();
    TestReinitReplacesFields();
    TestNullFrameThrows();
    TestUnreadableFrameFaults();
    TestInitFaults();
    return 0;
}
