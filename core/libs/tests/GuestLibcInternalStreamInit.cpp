#include "prx/libSceLibcInternal/include/StreamInit.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <stdexcept>
#include <string>

extern "C" {
extern GuestLocale::Implementation* _ZSt21_sceLibcClassicLocale_nid_postfix;
}

namespace {

constexpr unsigned char Garbage = 0xa5;
constexpr std::int32_t EofBit = 0x1;
constexpr std::int32_t BadBit = 0x4;
constexpr std::int32_t UnitBuffer = 0x2000;
constexpr std::size_t IosBytes = 0x58;

const char* currentCase = "";
std::string calls;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "libc internal stream init: %s: %s (calls: %s)\n", currentCase, message, calls.c_str());
    std::abort();
}

void RequireCalls(const char* expected) {
    if (calls != expected) std::fprintf(stderr, "expected calls: %s\n", expected);
    Require(calls == expected, "the stream buffers are called in the order of the source");
}

template <typename TError, typename Function>
bool Throws(Function function, const char* text) {
    try {
        function();
    } catch (const TError& error) {
        return std::strstr(error.what(), text) != nullptr;
    }
    return false;
}

template <typename Function>
bool ThrowsFailure(Function function) {
    try {
        function();
    } catch (...) {
        const auto* type = reinterpret_cast<const LibcException::TypeRecord*>(__cxa_current_exception_type_nid_postfix());
        return type != nullptr && type->name != nullptr && std::strcmp(type->name, "NSt8ios_base7failureE") == 0;
    }
    return false;
}

void* APS5_VABI TestAllocate(std::size_t size) { return std::malloc(size); }
void APS5_VABI TestFree(void* pointer) { std::free(pointer); }
void* APS5_VABI TestCalloc(std::size_t count, std::size_t size) { return std::calloc(count, size); }
void* APS5_VABI TestReallocate(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
void* APS5_VABI TestAlign(std::size_t, std::size_t size) { return std::malloc(size); }
void* APS5_VABI TestRealign(void* pointer, std::size_t size, std::size_t) { return std::realloc(pointer, size); }
int APS5_VABI TestPosixAlign(void** pointer, std::size_t, std::size_t size) {
    *pointer = std::malloc(size);
    return *pointer ? 0 : 12;
}

struct Buffer {
    const void* const* vtable;
    char name;
    int syncResult = 0;
    std::function<void()> onSync;
};

void Record(char call, const Buffer* self) {
    calls += call;
    calls += self->name;
    calls += ' ';
}

void APS5_VABI LockBuffer(Buffer* self) { Record('L', self); }
void APS5_VABI UnlockBuffer(Buffer* self) { Record('U', self); }
int APS5_VABI SyncBuffer(Buffer* self) {
    Record('S', self);
    if (self->onSync) self->onSync();
    return self->syncResult;
}
void APS5_VABI UnexpectedCall() { Require(false, "only lock, unlock and sync are called"); }

std::array<const void*, 16> BufferMethods() {
    std::array<const void*, 16> methods;
    methods.fill(reinterpret_cast<const void*>(&UnexpectedCall));
    methods[2] = reinterpret_cast<const void*>(&LockBuffer);
    methods[3] = reinterpret_cast<const void*>(&UnlockBuffer);
    methods[14] = reinterpret_cast<const void*>(&SyncBuffer);
    return methods;
}

const std::array<const void*, 16> bufferMethods = BufferMethods();

struct VirtualTable {
    std::ptrdiff_t virtualOffset;
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    std::array<const void*, 2> functions;
};

struct Stream {
    const void* vtable;
    std::uint64_t members[2];
    GuestLocale::IosBase base;
    void* buffer;
    void* tie;
    std::uint16_t fill;
};

const VirtualTable streamTable{offsetof(Stream, base), 0, nullptr, {}};

struct TestStream {
    Buffer buffer;
    Stream stream{};

    explicit TestStream(char name) : buffer{bufferMethods.data(), name, 0, {}} {
        stream.vtable = streamTable.functions.data();
        stream.buffer = &buffer;
    }
};

struct alignas(8) SentryObject {
    std::array<unsigned char, 24> bytes;

    SentryObject() { bytes.fill(Garbage); }

    void* Stream() const {
        void* stream = nullptr;
        std::memcpy(&stream, bytes.data(), sizeof(stream));
        return stream;
    }

    bool OnlyKnownBytesWritten(unsigned char ok) const {
        for (std::size_t index = 9; index < bytes.size(); ++index) {
            if (bytes[index] != Garbage) return false;
        }
        return bytes[8] == ok;
    }
};

void Open(SentryObject& sentry, Stream& stream) {
    _ZNSt13basic_ostreamIwSt11char_traitsIwEE6sentryC2ERS2__nid_postfix(&sentry, &stream);
}

void Close(SentryObject& sentry) {
    _ZNSt13basic_ostreamIwSt11char_traitsIwEE6sentryD2Ev_nid_postfix(&sentry);
}

void Begin(const char* name) {
    currentCase = name;
    calls.clear();
}

SentryObject OpenChecked(Stream& stream, bool ok, const char* expectedCalls) {
    SentryObject sentry;
    Open(sentry, stream);
    RequireCalls(expectedCalls);
    Require(sentry.Stream() == &stream, "the sentry keeps its stream");
    Require(sentry.OnlyKnownBytesWritten(ok ? 1 : 0), "the sentry stores whether the stream is usable and nothing else");
    return sentry;
}

void CloseChecked(SentryObject& sentry, const char* expectedCalls) {
    calls.clear();
    Close(sentry);
    RequireCalls(expectedCalls);
}

using Initialize = void (APS5_VABI*)(void*, void*, bool);

struct alignas(16) IosObject {
    std::array<unsigned char, IosBytes + 16> bytes;

    IosObject() { bytes.fill(Garbage); }

    template <typename T>
    void Put(std::size_t offset, T value) { std::memcpy(bytes.data() + offset, &value, sizeof(value)); }

    GuestLocale::IosBase* Base() { return reinterpret_cast<GuestLocale::IosBase*>(bytes.data()); }
};

template <typename TChar>
IosObject ExpectedIos(void* buffer, std::int64_t standardStream) {
    IosObject expected;
    expected.Put(0x08, standardStream);
    expected.Put(0x10, buffer != nullptr ? 0 : BadBit);
    expected.Put(0x14, 0);
    expected.Put(0x18, 0x11);
    expected.Put(0x1c, 6);
    expected.Put(0x20, 0);
    expected.Put(0x28, std::uint64_t{0});
    expected.Put(0x30, std::uint64_t{0});
    expected.Put(0x38, &_ZSt21_sceLibcClassicLocale_nid_postfix);
    expected.Put(0x40, buffer);
    expected.Put(0x48, std::uint64_t{0});
    expected.Put(0x50, static_cast<TChar>(0x20));
    return expected;
}

template <typename TChar>
void CheckInit(Initialize initialize, const char* name, const char* exportName) {
    Begin(name);
    int buffer = 0;
    for (void* const streambuf : {static_cast<void*>(&buffer), static_cast<void*>(nullptr)}) {
        IosObject plain;
        initialize(plain.bytes.data(), streambuf, false);
        Require(plain.bytes == ExpectedIos<TChar>(streambuf, 0).bytes, "init writes the default stream state over garbage");
        _ZNSt8ios_baseD2Ev_nid_postfix(plain.Base());

        IosObject standard;
        initialize(standard.bytes.data(), streambuf, true);
        const std::int64_t slot = standard.Base()->standardStream;
        Require(slot >= 1 && slot <= 8, "a standard stream gets a slot");
        Require(standard.bytes == ExpectedIos<TChar>(streambuf, slot).bytes, "a standard stream differs only by its slot");
        _ZNSt8ios_baseD2Ev_nid_postfix(standard.Base());
    }

    Require(Throws<GuestFaultError>([&] { initialize(nullptr, &buffer, false); }, exportName), "a null stream faults");

    GuestLocale::Implementation other = *_ZSt21_sceLibcClassicLocale_nid_postfix;
    GuestLocale::Implementation* const previous = LibcSwapGlobalLocale_nid_no_patch(&other);
    IosObject untouched;
    const bool refused = Throws<std::runtime_error>([&] { initialize(untouched.bytes.data(), &buffer, false); }, "not implemented");
    LibcSwapGlobalLocale_nid_no_patch(previous);
    Require(refused, "another global locale is not implemented");
    Require(untouched.bytes == IosObject{}.bytes, "a refused init writes nothing");
}

void CheckUntied() {
    TestStream own('0');

    Begin("good stream");
    SentryObject sentry = OpenChecked(own.stream, true, "L0 ");
    CloseChecked(sentry, "U0 ");

    Begin("stream tied to itself");
    own.stream.tie = &own.stream;
    sentry = OpenChecked(own.stream, true, "L0 ");
    CloseChecked(sentry, "U0 ");

    Begin("stream without a buffer");
    own.stream.tie = nullptr;
    own.stream.buffer = nullptr;
    sentry = OpenChecked(own.stream, true, "");
    CloseChecked(sentry, "");

    Begin("failed stream");
    TestStream tied('1');
    own.stream.buffer = &own.buffer;
    own.stream.tie = &tied.stream;
    own.stream.base.state = EofBit;
    own.stream.base.flags = UnitBuffer;
    sentry = OpenChecked(own.stream, false, "L0 ");
    CloseChecked(sentry, "U0 ");
    Require(own.stream.base.state == EofBit, "a failed stream keeps its state");
}

void CheckTied() {
    TestStream own('0');
    TestStream tied('1');
    TestStream last('2');
    own.stream.tie = &tied.stream;

    Begin("tied stream");
    SentryObject sentry = OpenChecked(own.stream, true, "L0 L1 S1 U1 ");
    CloseChecked(sentry, "U0 ");

    Begin("unit buffered tie");
    tied.stream.base.flags = UnitBuffer;
    OpenChecked(own.stream, true, "L0 L1 S1 S1 U1 ");
    tied.stream.base.flags = ~UnitBuffer;
    Begin("tie with every other flag");
    OpenChecked(own.stream, true, "L0 L1 S1 U1 ");
    tied.stream.base.flags = 0;

    Begin("chained ties");
    tied.stream.tie = &last.stream;
    OpenChecked(own.stream, true, "L0 L1 L2 S2 U2 S1 U1 ");
    tied.stream.tie = nullptr;

    Begin("failed tie");
    tied.stream.base.state = EofBit;
    OpenChecked(own.stream, true, "L0 L1 U1 ");
    tied.stream.base.state = 0;

    Begin("tie without a buffer");
    tied.stream.buffer = nullptr;
    OpenChecked(own.stream, true, "L0 ");
    tied.stream.buffer = &tied.buffer;

    Begin("tie that fails to sync");
    tied.buffer.syncResult = -1;
    OpenChecked(own.stream, true, "L0 L1 S1 U1 ");
    Require(tied.stream.base.state == BadBit && own.stream.base.state == 0, "only the tied stream turns bad");

    Begin("tie whose failure throws");
    tied.stream.base.state = 0;
    tied.stream.base.exceptions = BadBit;
    SentryObject failed;
    Require(ThrowsFailure([&] { Open(failed, own.stream); }), "the failure leaves the constructor");
    RequireCalls("L0 L1 S1 U1 U0 ");
    Require(failed.Stream() == &own.stream && failed.OnlyKnownBytesWritten(Garbage), "a throwing constructor leaves the flag unset");
    tied.stream.base.state = 0;
    tied.stream.base.exceptions = 0;
    tied.buffer.syncResult = 0;

    Begin("tie whose sync throws");
    tied.buffer.onSync = [] { throw std::domain_error("sync"); };
    Require(Throws<std::domain_error>([&] { Open(failed, own.stream); }, "sync"), "the exception leaves the constructor");
    RequireCalls("L0 L1 S1 U1 U0 ");

    Begin("tie that fails the stream");
    tied.buffer.onSync = [&] { own.stream.base.state = EofBit; };
    OpenChecked(own.stream, false, "L0 L1 S1 U1 ");
}

struct CloseOnExit {
    SentryObject& sentry;
    ~CloseOnExit() { Close(sentry); }
};

void CheckUnitBuffered() {
    TestStream own('0');
    own.stream.base.flags = UnitBuffer;

    Begin("unit buffered stream");
    SentryObject sentry = OpenChecked(own.stream, true, "L0 ");
    CloseChecked(sentry, "S0 U0 ");
    Require(own.stream.base.state == 0, "a synced stream stays good");

    Begin("unit buffered stream during an exception");
    Require(Throws<std::domain_error>([&] {
        const CloseOnExit close{sentry};
        throw std::domain_error("body");
    }, "body"), "the exception passes the sentry");
    RequireCalls("U0 ");

    Begin("unit buffered stream that fails to sync");
    own.buffer.syncResult = -1;
    CloseChecked(sentry, "S0 U0 ");
    Require(own.stream.base.state == BadBit, "the stream turns bad");
    own.stream.base.state = 0;
    own.stream.base.exceptions = BadBit;
    CloseChecked(sentry, "S0 U0 ");
    Require(own.stream.base.state == BadBit, "the stream turns bad and the failure is swallowed");
    own.stream.base.state = 0;
    own.stream.base.exceptions = 0;
    own.buffer.syncResult = 0;

    Begin("unit buffered stream whose sync throws");
    own.buffer.onSync = [] { throw std::domain_error("sync"); };
    CloseChecked(sentry, "S0 U0 ");
    Require(own.stream.base.state == 0, "a swallowed exception leaves the state");

    Begin("unit buffered stream whose sync is missing");
    own.buffer.onSync = [] { NotImplemented_nid_no_patch("sync"); };
    Require(Throws<std::runtime_error>([&] { Close(sentry); }, "not implemented"), "a missing function is reported");
}

void CheckFaults() {
    constexpr const char* Constructor = "sentryC2ERS2_";
    constexpr const char* Destructor = "sentryD2Ev";
    Begin("faults");
    TestStream own('0');
    SentryObject sentry;
    Require(Throws<GuestFaultError>([&] { _ZNSt13basic_ostreamIwSt11char_traitsIwEE6sentryC2ERS2__nid_postfix(nullptr, &own.stream); }, Constructor), "a null sentry faults");
    Require(Throws<GuestFaultError>([&] { _ZNSt13basic_ostreamIwSt11char_traitsIwEE6sentryC2ERS2__nid_postfix(&sentry, nullptr); }, Constructor), "a null stream faults");
    Require(Throws<GuestFaultError>([] { _ZNSt13basic_ostreamIwSt11char_traitsIwEE6sentryD2Ev_nid_postfix(nullptr); }, Destructor), "destroying a null sentry faults");

    own.stream.vtable = nullptr;
    Require(Throws<GuestFaultError>([&] { Open(sentry, own.stream); }, Constructor), "a null stream vtable faults");
    own.stream.vtable = streamTable.functions.data();
    RequireCalls("");

    TestStream tied('1');
    own.stream.tie = &tied.stream;
    tied.stream.tie = &own.stream;
    Require(Throws<GuestFaultError>([&] { Open(sentry, own.stream); }, Constructor), "streams tied in a circle fault");
    own.stream.tie = nullptr;

    own.buffer.vtable = nullptr;
    Require(Throws<GuestFaultError>([&] { Open(sentry, own.stream); }, Constructor), "a null buffer vtable faults");
    auto methods = bufferMethods;
    methods[14] = nullptr;
    own.buffer.vtable = methods.data();
    own.stream.base.flags = UnitBuffer;
    Open(sentry, own.stream);
    Require(Throws<GuestFaultError>([&] { Close(sentry); }, Destructor), "a null sync method faults");
}

}

int main() {
    std::array<void*, 10> api{
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());

    CheckInit<char>(&_ZNSt9basic_iosIcSt11char_traitsIcEE4initEPSt15basic_streambufIcS1_Eb_nid_postfix, "basic_ios<char>::init", "basic_iosIcSt11char_traitsIcEE4init");
    CheckInit<std::uint16_t>(&_ZNSt9basic_iosIwSt11char_traitsIwEE4initEPSt15basic_streambufIwS1_Eb_nid_postfix, "basic_ios<wchar_t>::init", "basic_iosIwSt11char_traitsIwEE4init");
    CheckUntied();
    CheckTied();
    CheckUnitBuffered();
    CheckFaults();
    return 0;
}
