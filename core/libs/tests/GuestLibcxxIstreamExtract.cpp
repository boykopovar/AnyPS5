#include "GuardedBuffer.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/LibcxxIstreamExtract.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <string>
#include <typeinfo>

namespace {

constexpr std::uint32_t BadBit = 0x1;
constexpr std::uint32_t EofBit = 0x2;
constexpr std::uint32_t FailBit = 0x4;
constexpr std::uint32_t BoolAlpha = 0x0001;
constexpr std::uint32_t Dec = 0x0002;
constexpr std::uint32_t Hex = 0x0008;
constexpr std::uint32_t Oct = 0x0040;
constexpr std::uint32_t SkipWs = 0x1000;
constexpr std::uint32_t UnitBuffered = 0x2000;

template <typename TAction>
bool ThrowsFailure(TAction&& action) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return __cxa_current_exception_type_nid_postfix() == reinterpret_cast<const std::type_info*>(&_ZTINSt3__18ios_base7failureE_nid_postfix);
    }
    return false;
}

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "check failed at line %u\n", location.line());
    std::abort();
}

template <typename TAction>
void RequireInaccessible(TAction&& action, std::source_location location = std::source_location::current()) {
    bool thrown = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    Require(thrown, location);
}

struct Buffer {
    const void* const* vtable;
    void* locale{};
    char* getStart{};
    char* getCurrent{};
    char* getEnd{};
    char* putStart{};
    char* putCurrent{};
    char* putEnd{};
    std::string data;
    std::size_t chunkOffset = 0;
    std::size_t chunkSize = 0;
    int syncCalls = 0;
    int syncResult = 0;
    Buffer** detachOnSync{};
    int throwOnSyncCall = 0;
};

bool Refill(Buffer* buffer) {
    if (buffer->chunkOffset >= buffer->data.size()) return false;
    const std::size_t step = buffer->chunkSize == 0 ? buffer->data.size() - buffer->chunkOffset : buffer->chunkSize;
    const std::size_t available = std::min(step, buffer->data.size() - buffer->chunkOffset);
    buffer->getStart = buffer->data.data() + buffer->chunkOffset;
    buffer->getCurrent = buffer->getStart;
    buffer->getEnd = buffer->getStart + available;
    buffer->chunkOffset += available;
    return available != 0;
}

int APS5_VABI Sync(Buffer* buffer) {
    ++buffer->syncCalls;
    if (buffer->detachOnSync != nullptr) *buffer->detachOnSync = nullptr;
    if (buffer->throwOnSyncCall != 0 && buffer->syncCalls == buffer->throwOnSyncCall) throw std::runtime_error("sync failed");
    return buffer->syncResult;
}

std::int64_t APS5_VABI Xsgetn(Buffer*, char*, std::int64_t) {
    return 0;
}

int APS5_VABI Underflow(Buffer* buffer) {
    return Refill(buffer) ? static_cast<unsigned char>(*buffer->getCurrent) : -1;
}

int APS5_VABI Uflow(Buffer* buffer) {
    return Refill(buffer) ? static_cast<unsigned char>(*buffer->getCurrent++) : -1;
}

int APS5_VABI Pbackfail(Buffer*, int) {
    return -1;
}

const std::array<const void*, 14> BufferMethods{
    nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
    reinterpret_cast<const void*>(Sync), nullptr, reinterpret_cast<const void*>(Xsgetn),
    reinterpret_cast<const void*>(Underflow), reinterpret_cast<const void*>(Uflow),
    reinterpret_cast<const void*>(Pbackfail), nullptr, nullptr,
};

struct Ios {
    const void* vtable{};
    std::uint32_t flags{};
    std::int64_t precision{};
    std::int64_t width{};
    std::uint32_t state{};
    std::uint32_t exceptions{};
    Buffer* buffer{};
    std::array<void*, 11> storage{};
    void* tie{};
    int fill{};
};

static_assert(sizeof(Ios) == 0x98);

struct Ostream {
    const std::int64_t* vtable;
    Ios ios;
};

struct Istream {
    const std::int64_t* vtable;
    std::int64_t lastCount;
    Ios ios;
};

const std::array<std::int64_t, 4> OstreamVtable{static_cast<std::int64_t>(offsetof(Ostream, ios)), 0, 0, 0};
const std::array<std::int64_t, 4> IstreamVtable{static_cast<std::int64_t>(offsetof(Istream, ios)), 0, 0, 0};

struct TestStream {
    Buffer buffer{BufferMethods.data()};
    Istream stream{IstreamVtable.data() + 3, 0, {}};

    explicit TestStream(std::string input, std::uint32_t flags = SkipWs | Dec, std::size_t chunk = 0) {
        buffer.data = std::move(input);
        buffer.chunkSize = chunk;
        stream.ios.flags = flags;
        stream.ios.buffer = &buffer;
    }

    char NextChar() {
        if (buffer.getCurrent == buffer.getEnd && !Refill(&buffer)) return '\0';
        return *buffer.getCurrent;
    }
};

struct Sentry {
    bool ok;
};

void TestSentry() {
    {
        TestStream s("  \t\n42");
        Sentry sentry{true};
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE6sentryC1ERS3_b_nid_postfix(&sentry, &s.stream, false);
        Require(sentry.ok);
        Require(s.stream.ios.state == 0);
        Require(s.NextChar() == '4');
    }
    {
        TestStream s("  42");
        Sentry sentry{false};
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE6sentryC2ERS3_b_nid_postfix(&sentry, &s.stream, true);
        Require(sentry.ok);
        Require(s.stream.ios.state == 0);
        Require(s.NextChar() == ' ');
    }
    {
        TestStream s("   \t\r\n");
        Sentry sentry{true};
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE6sentryC1ERS3_b_nid_postfix(&sentry, &s.stream, false);
        Require(!sentry.ok);
        Require(s.stream.ios.state == (FailBit | EofBit));
    }
    {
        TestStream s("10");
        Buffer tieBuf{BufferMethods.data()};
        Ostream tied{OstreamVtable.data() + 3, {}};
        tied.ios.buffer = &tieBuf;
        s.stream.ios.tie = &tied;
        tied.ios.tie = &s.stream;
        Sentry sentry{false};
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE6sentryC1ERS3_b_nid_postfix(&sentry, &s.stream, false);
        Require(sentry.ok);
        Require(tieBuf.syncCalls == 1);
    }
    {
        TestStream s("10");
        Buffer tieBufA{BufferMethods.data()};
        Buffer tieBufB{BufferMethods.data()};
        Ostream tiedA{OstreamVtable.data() + 3, {}};
        Ostream tiedB{OstreamVtable.data() + 3, {}};
        tiedA.ios.buffer = &tieBufA;
        tiedB.ios.buffer = &tieBufB;
        tieBufB.detachOnSync = &tiedA.ios.buffer;
        tiedA.ios.tie = &tiedB;
        s.stream.ios.tie = &tiedA;
        Sentry sentry{false};
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE6sentryC1ERS3_b_nid_postfix(&sentry, &s.stream, false);
        Require(sentry.ok);
        Require(tieBufB.syncCalls == 1);
        Require(tieBufA.syncCalls == 0);
    }
    {
        TestStream s("   ");
        s.stream.ios.exceptions = EofBit;
        Sentry sentry{true};
        Require(ThrowsFailure([&] { _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE6sentryC1ERS3_b_nid_postfix(&sentry, &s.stream, false); }));
        Require(!sentry.ok);
        Require(s.stream.ios.state == (FailBit | EofBit));
    }
    {
        TestStream s("10");
        Buffer tieBuf{BufferMethods.data()};
        tieBuf.throwOnSyncCall = 2;
        Ostream tied{OstreamVtable.data() + 3, {}};
        tied.ios.buffer = &tieBuf;
        tied.ios.flags = UnitBuffered;
        s.stream.ios.tie = &tied;
        Sentry sentry{false};
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE6sentryC1ERS3_b_nid_postfix(&sentry, &s.stream, false);
        Require(sentry.ok);
        Require(tieBuf.syncCalls == 2);
        Require(tied.ios.state == BadBit);
    }
}

void TestIntegers() {
    {
        TestStream s("  -12345 65000 -2000000000 4000000000 -9000000000000 18000000000000000000", SkipWs | Dec, 3);
        std::int16_t s16 = 0;
        std::uint16_t u16 = 0;
        std::int32_t s32 = 0;
        std::uint32_t u32 = 0;
        std::int64_t s64 = 0;
        std::uint64_t u64 = 0;
        Require(_ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERs_nid_postfix(&s.stream, &s16) == &s.stream);
        Require(_ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERt_nid_postfix(&s.stream, &u16) == &s.stream);
        Require(_ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERi_nid_postfix(&s.stream, &s32) == &s.stream);
        Require(_ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERj_nid_postfix(&s.stream, &u32) == &s.stream);
        Require(_ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERl_nid_postfix(&s.stream, &s64) == &s.stream);
        Require(_ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERm_nid_postfix(&s.stream, &u64) == &s.stream);
        Require(s16 == -12345);
        Require(u16 == 65000);
        Require(s32 == -2000000000);
        Require(u32 == 4000000000u);
        Require(s64 == -9000000000000ll);
        Require(u64 == 18000000000000000000ull);
        Require(s.stream.ios.state == EofBit);
    }
    {
        TestStream s("0x1a 077 42z", SkipWs);
        std::uint32_t a = 0;
        std::int64_t b = 0;
        std::uint64_t c = 0;
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERj_nid_postfix(&s.stream, &a);
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERx_nid_postfix(&s.stream, &b);
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERy_nid_postfix(&s.stream, &c);
        Require(a == 0x1au);
        Require(b == 077);
        Require(c == 42u);
        Require(s.stream.ios.state == 0);
        Require(s.NextChar() == 'z');
    }
    {
        TestStream s("deadbeef", SkipWs | Hex);
        std::uint32_t value = 0;
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERj_nid_postfix(&s.stream, &value);
        Require(value == 0xdeadbeefu);
        Require(s.stream.ios.state == EofBit);
    }
    {
        TestStream s("755", SkipWs | Oct);
        std::uint16_t value = 0;
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERt_nid_postfix(&s.stream, &value);
        Require(value == 0755u);
    }
    {
        TestStream s("99999");
        std::int16_t value = 123;
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERs_nid_postfix(&s.stream, &value);
        Require(value == std::numeric_limits<std::int16_t>::max());
        Require(s.stream.ios.state == (FailBit | EofBit));
    }
    {
        TestStream s("0x");
        std::uint32_t value = 99;
        s.stream.ios.flags = SkipWs | Hex;
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERj_nid_postfix(&s.stream, &value);
        Require(value == 0);
        Require(s.stream.ios.state == (FailBit | EofBit));
    }
    {
        TestStream s("077z", SkipWs | Dec | Hex);
        std::int32_t value = 0;
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERi_nid_postfix(&s.stream, &value);
        Require(value == 77);
        Require(s.stream.ios.state == 0);
        Require(s.NextChar() == 'z');
    }
    {
        TestStream s("-65535 -1");
        std::uint16_t a = 0;
        std::uint16_t b = 0;
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERt_nid_postfix(&s.stream, &a);
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERt_nid_postfix(&s.stream, &b);
        Require(a == 1u);
        Require(b == 65535u);
        Require(s.stream.ios.state == EofBit);
    }
    {
        TestStream s("65536");
        std::uint16_t value = 0;
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERt_nid_postfix(&s.stream, &value);
        Require(value == 65535u);
        Require(s.stream.ios.state == (FailBit | EofBit));
    }
    {
        TestStream s("-65536");
        std::uint16_t value = 0;
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERt_nid_postfix(&s.stream, &value);
        Require(value == 65535u);
        Require(s.stream.ios.state == (FailBit | EofBit));
    }
}

void TestBoolAndPointer() {
    {
        TestStream s("0 1 2");
        bool a = true;
        bool b = false;
        bool c = false;
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERb_nid_postfix(&s.stream, &a);
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERb_nid_postfix(&s.stream, &b);
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERb_nid_postfix(&s.stream, &c);
        Require(!a);
        Require(b);
        Require(c);
        Require(s.stream.ios.state == FailBit);
    }
    {
        TestStream s("1");
        bool value = false;
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERb_nid_postfix(&s.stream, &value);
        Require(value);
        Require(s.stream.ios.state == EofBit);
    }
    {
        TestStream s("9223372036854775808");
        bool value = false;
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERb_nid_postfix(&s.stream, &value);
        Require(value);
        Require(s.stream.ios.state == FailBit);
    }
    {
        TestStream s("abc");
        bool value = true;
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERb_nid_postfix(&s.stream, &value);
        Require(!value);
        Require(s.stream.ios.state == FailBit);
    }
    {
        TestStream s("true false trux", SkipWs | BoolAlpha);
        bool a = false;
        bool b = true;
        bool c = true;
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERb_nid_postfix(&s.stream, &a);
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERb_nid_postfix(&s.stream, &b);
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERb_nid_postfix(&s.stream, &c);
        Require(a);
        Require(!b);
        Require(!c);
        Require(s.stream.ios.state == FailBit);
        Require(s.NextChar() == 'x');
    }
    {
        TestStream s("0x1234abcd");
        void* ptr = nullptr;
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERPv_nid_postfix(&s.stream, &ptr);
        Require(reinterpret_cast<std::uintptr_t>(ptr) == 0x1234abcdu);
        Require(s.stream.ios.state == EofBit);
    }
}

void TestFloats() {
    {
        TestStream s(" -12.5e2 +0.25 0x1.8p+1q", SkipWs | Dec, 2);
        float f = 0.0f;
        double d = 0.0;
        double h = 0.0;
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERf_nid_postfix(&s.stream, &f);
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERd_nid_postfix(&s.stream, &d);
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERd_nid_postfix(&s.stream, &h);
        Require(std::fabs(f - (-1250.0f)) <= 1e-4f);
        Require(std::fabs(d - 0.25) <= 1e-12);
        Require(std::fabs(h - 3.0) <= 1e-12);
        Require(s.stream.ios.state == 0);
        Require(s.NextChar() == 'q');
    }
    {
        TestStream s("1e500");
        double d = 1.0;
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERd_nid_postfix(&s.stream, &d);
        Require(std::isinf(d) && d > 0.0);
        Require(s.stream.ios.state == (FailBit | EofBit));
    }
    {
        TestStream s("-1e500");
        double d = 1.0;
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERd_nid_postfix(&s.stream, &d);
        Require(std::isinf(d) && d < 0.0);
        Require(s.stream.ios.state == (FailBit | EofBit));
    }
    {
        TestStream s("1.0000000000000000001 -0x1p-3q");
        long double a = 0.0L;
        long double b = 0.0L;
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERe_nid_postfix(&s.stream, &a);
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERe_nid_postfix(&s.stream, &b);
        Require(a == 1.0000000000000000001L && b == -0.125L);
        Require(static_cast<double>(a) == 1.0 && a != 1.0L);
        Require(s.stream.ios.state == 0);
        Require(s.NextChar() == 'q');
    }
    {
        TestStream s("1e5000");
        long double value = 1.0L;
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERe_nid_postfix(&s.stream, &value);
        Require(std::isinf(value) && value > 0.0L);
        Require(s.stream.ios.state == (FailBit | EofBit));
    }
    {
        TestStream s("q");
        long double value = 9.0L;
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERe_nid_postfix(&s.stream, &value);
        Require(value == 0.0L);
        Require(s.stream.ios.state == FailBit);
    }
    {
        TestStream s("-1e50");
        float f = 1.0f;
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERf_nid_postfix(&s.stream, &f);
        Require(std::isinf(f) && f < 0.0f);
        Require(s.stream.ios.state == (FailBit | EofBit));
    }
    {
        TestStream s("abc");
        float f = 9.0f;
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERf_nid_postfix(&s.stream, &f);
        Require(f == 0.0f);
        Require(s.stream.ios.state == (FailBit | EofBit));
    }
}

void TestNumberCollection() {
    struct FloatCase {
        const char* input;
        float value;
        std::uint32_t state;
        char next;
    };
    for (const FloatCase& test : {FloatCase{"3.5f ", 0.0f, FailBit, ' '}, FloatCase{"infinity", 0.0f, FailBit, 't'}, FloatCase{"1.5e+2.5", 150.0f, 0, '.'},
             FloatCase{"1-2", 1.0f, 0, '-'}, FloatCase{"0x10p-4 ", 1.0f, 0, ' '}, FloatCase{"12,", 12.0f, 0, ','}}) {
        TestStream s(test.input);
        float value = 9.0f;
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERf_nid_postfix(&s.stream, &value);
        Require(value == test.value && s.stream.ios.state == test.state && s.NextChar() == test.next);
    }
    {
        TestStream s("-inf nan", SkipWs | Dec, 1);
        double first = 0.0;
        double second = 0.0;
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERd_nid_postfix(&s.stream, &first);
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERd_nid_postfix(&s.stream, &second);
        Require(std::isinf(first) && first < 0.0 && std::isnan(second));
        Require(s.stream.ios.state == EofBit);
    }
    struct IntegerCase {
        const char* input;
        std::uint32_t flags;
        std::int32_t value;
        std::uint32_t state;
        char next;
    };
    for (const IntegerCase& test : {IntegerCase{"12ab ", SkipWs, 0, FailBit, ' '}, IntegerCase{"1x ", SkipWs, 0, FailBit, ' '},
             IntegerCase{"00x1 ", SkipWs | Hex, 0, FailBit, ' '}, IntegerCase{"000x1", SkipWs | Hex, 0, 0, 'x'}, IntegerCase{"12ab", SkipWs | Dec, 12, 0, 'a'},
             IntegerCase{"0x1", SkipWs | Dec, 0, 0, 'x'}, IntegerCase{"19", SkipWs | Oct, 1, 0, '9'}}) {
        TestStream s(test.input, test.flags);
        std::int32_t value = 9;
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERi_nid_postfix(&s.stream, &value);
        Require(value == test.value && s.stream.ios.state == test.state && s.NextChar() == test.next);
    }
    {
        TestStream s("true", SkipWs | BoolAlpha);
        bool value = false;
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERb_nid_postfix(&s.stream, &value);
        Require(value && s.stream.ios.state == EofBit);
    }
    {
        TestStream s("+10 zz", SkipWs | Dec);
        void* first = nullptr;
        void* second = &s;
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERPv_nid_postfix(&s.stream, &first);
        Require(reinterpret_cast<std::uintptr_t>(first) == 0x10u && s.stream.ios.state == 0);
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERPv_nid_postfix(&s.stream, &second);
        Require(second == &s && s.stream.ios.state == FailBit);
    }
}

void TestGuestSafety() {
    GuardedBuffer guarded;
    void* unmapped = guarded.At<char>(1) + 1;
    TestStream s("42");
    RequireInaccessible([&]() {
        std::int32_t value = 0;
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERi_nid_postfix(unmapped, &value);
    });
    RequireInaccessible([&]() {
        _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERi_nid_postfix(&s.stream, static_cast<std::int32_t*>(unmapped));
    });
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    TestSentry();
    TestIntegers();
    TestBoolAndPointer();
    TestFloats();
    TestNumberCollection();
    TestGuestSafety();
    return 0;
}
