#include "GuardedBuffer.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/LibcxxIstream.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <string>
#include <typeinfo>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr std::uint32_t BadBit = 1;
constexpr std::uint32_t EofBit = 2;
constexpr std::uint32_t FailBit = 4;
constexpr std::uint32_t UnitBuffered = 0x2000;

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
    std::string log;
    int syncResult = 0;
    bool throws = false;
    std::array<char, 3> refill{'x', static_cast<char>(0xfe), 'z'};
    int refills = 1;
    void* reentered{};
    Buffer** installed{};
    Buffer* successor{};
};

struct Failure {
    int value;
};

void Note(Buffer* buffer, const std::string& entry) {
    buffer->log += entry;
    if (buffer->throws) throw Failure{41};
}

bool Refill(Buffer* buffer) {
    if (buffer->refills == 0) return false;
    --buffer->refills;
    buffer->getStart = buffer->getCurrent = buffer->refill.data();
    buffer->getEnd = buffer->getStart + buffer->refill.size();
    return true;
}

int APS5_VABI Sync(Buffer* buffer) {
    Note(buffer, "s");
    return buffer->syncResult;
}

std::int64_t APS5_VABI Xsgetn(Buffer* buffer, char* destination, std::int64_t count) {
    Note(buffer, "n" + std::to_string(count));
    std::int64_t copied = 0;
    while (copied < count && buffer->getCurrent != buffer->getEnd) destination[copied++] = *buffer->getCurrent++;
    return copied;
}

int APS5_VABI Underflow(Buffer* buffer) {
    Note(buffer, "u");
    if (buffer->installed != nullptr) *buffer->installed = buffer->successor;
    return Refill(buffer) ? static_cast<unsigned char>(*buffer->getCurrent) : -1;
}

int APS5_VABI Uflow(Buffer* buffer) {
    Note(buffer, "U");
    if (buffer->reentered != nullptr) _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE6ignoreEli_nid_postfix(buffer->reentered, 0, -1);
    if (buffer->installed != nullptr) *buffer->installed = buffer->successor;
    return Refill(buffer) ? static_cast<unsigned char>(*buffer->getCurrent++) : -1;
}

int APS5_VABI Pbackfail(Buffer* buffer, int value) {
    Note(buffer, "p" + std::to_string(value));
    return -1;
}

LibcxxStreamPosition Moved(Buffer* buffer, std::int64_t target) {
    if (target < 0 || target > buffer->getEnd - buffer->getStart) return {{}, -1};
    buffer->getCurrent = buffer->getStart + target;
    return {{0x5a}, target};
}

LibcxxStreamPosition APS5_VABI SeekOffset(Buffer* buffer, std::int64_t offset, std::int32_t direction, std::uint32_t mode) {
    Note(buffer, "o" + std::to_string(offset) + "," + std::to_string(direction) + "," + std::to_string(mode));
    const std::array<const char*, 3> origins{buffer->getStart, buffer->getCurrent, buffer->getEnd};
    return Moved(buffer, origins.at(static_cast<std::size_t>(direction)) - buffer->getStart + offset);
}

LibcxxStreamPosition APS5_VABI SeekPosition(Buffer* buffer, LibcxxStreamPosition position, std::uint32_t mode) {
    Note(buffer, "P" + std::to_string(position.state[0]) + "," + std::to_string(position.offset) + "," + std::to_string(mode));
    return Moved(buffer, position.offset);
}

const std::array<const void*, 14> BufferMethods{
    nullptr, nullptr, nullptr, nullptr, reinterpret_cast<const void*>(SeekOffset), reinterpret_cast<const void*>(SeekPosition),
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
    std::int64_t lastCount = 77;
    std::array<std::int64_t, 3> derived{1, 2, 3};
    Ios ios;
};

const std::array<std::int64_t, 5> OstreamTable{offsetof(Ostream, ios), 0, 0, 0, 0};
const std::array<std::int64_t, 5> IstreamTable{offsetof(Istream, ios), 0, 0, 0, 0};

struct Fixture {
    std::array<char, 5> bytes{'a', 'b', static_cast<char>(0xff), 'c', 'd'};
    Buffer buffer{.vtable = BufferMethods.data()};
    Istream stream{.vtable = IstreamTable.data() + 3, .ios = {}};

    Fixture() {
        buffer.getStart = buffer.getCurrent = bytes.data();
        buffer.getEnd = bytes.data() + bytes.size();
        stream.ios.buffer = &buffer;
    }

    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;

    std::ptrdiff_t Position() const { return buffer.getCurrent - bytes.data(); }
    int Get() { return _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE3getEv_nid_postfix(&stream); }
    int Peek() { return _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE4peekEv_nid_postfix(&stream); }

    void Read(char* destination, std::int64_t count) {
        Require(_ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE4readEPcl_nid_postfix(&stream, destination, count) == &stream);
    }

    void Unget() { Require(_ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE5ungetEv_nid_postfix(&stream) == &stream); }
    void PutBack(char value) { Require(_ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE7putbackEc_nid_postfix(&stream, value) == &stream); }

    void Ignore(std::int64_t count, int delimiter = -1) {
        Require(_ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE6ignoreEli_nid_postfix(&stream, count, delimiter) == &stream);
    }

    void Expect(std::uint32_t state, std::int64_t lastCount, std::source_location location = std::source_location::current()) {
        Require(stream.ios.state == state && stream.lastCount == lastCount, location);
    }
};

void TestGet() {
    Fixture f;
    Require(f.Get() == 'a' && f.Get() == 'b' && f.Get() == 0xff);
    f.Expect(0, 1);
    Require(f.Position() == 3 && f.buffer.log.empty());
    f.buffer.getCurrent = f.buffer.getEnd;
    Require(f.Get() == 'x' && f.Get() == 0xfe && f.Get() == 'z');
    f.Expect(0, 1);
    Require(f.Get() == -1);
    f.Expect(FailBit | EofBit, 0);
    Require(f.buffer.log == "UU");
    Require(f.Get() == -1);
    f.Expect(FailBit | EofBit, 0);
    Require(f.buffer.log == "UU");
}

void TestPeek() {
    Fixture f;
    f.buffer.getCurrent += 2;
    Require(f.Peek() == 0xff && f.Peek() == 0xff);
    f.Expect(0, 0);
    Require(f.Position() == 2 && f.buffer.log.empty());
    f.buffer.getCurrent = f.buffer.getEnd;
    Require(f.Peek() == 'x' && f.Peek() == 'x');
    f.Expect(0, 0);
    f.buffer.getCurrent = f.buffer.getEnd;
    Require(f.Peek() == -1);
    f.Expect(EofBit, 0);
    Require(f.buffer.log == "uu");
    Require(f.Peek() == -1);
    f.Expect(EofBit | FailBit, 0);
    Require(f.buffer.log == "uu");
}

void TestRead() {
    Fixture f;
    std::array<char, 8> out{};
    f.Read(out.data(), 3);
    f.Expect(0, 3);
    Require(out[0] == 'a' && out[2] == static_cast<char>(0xff) && out[3] == '\0');
    f.Read(out.data() + 3, 0);
    f.Expect(0, 0);
    f.Read(out.data() + 3, 4);
    f.Expect(FailBit | EofBit, 2);
    Require(out[3] == 'c' && out[4] == 'd' && out[5] == '\0');
    Require(f.buffer.log == "n3n0n4");
    f.Read(out.data(), 1);
    f.Expect(FailBit | EofBit, 0);
    Require(f.buffer.log == "n3n0n4" && out[0] == 'a');
}

void TestUnget() {
    Fixture f;
    f.Unget();
    f.Expect(BadBit, 0);
    Require(f.buffer.log == "p-1");
    f.stream.ios.state = EofBit;
    f.buffer.getCurrent += 2;
    f.Unget();
    f.Expect(0, 0);
    Require(f.Position() == 1 && f.buffer.log == "p-1");
    f.stream.ios.state = EofBit | FailBit;
    f.Unget();
    f.Expect(FailBit, 0);
    Require(f.Position() == 1 && f.buffer.log == "p-1");
    f.stream.ios.state = 0;
    f.stream.ios.buffer = nullptr;
    f.Unget();
    f.Expect(BadBit | FailBit, 0);
}

void TestPutBack() {
    Fixture f;
    f.buffer.getCurrent += 3;
    f.stream.ios.state = EofBit;
    f.PutBack(static_cast<char>(0xff));
    f.Expect(0, 0);
    Require(f.Position() == 2 && f.buffer.log.empty());
    f.PutBack(static_cast<char>(0xfd));
    f.Expect(BadBit, 0);
    Require(f.Position() == 2 && f.buffer.log == "p253");
    f.stream.ios.state = 0;
    f.buffer.getCurrent = f.buffer.getStart;
    f.PutBack('a');
    f.Expect(BadBit, 0);
    Require(f.Position() == 0 && f.buffer.log == "p253p97");
    f.PutBack('a');
    f.Expect(BadBit | FailBit, 0);
    Require(f.buffer.log == "p253p97");
}

void TestIgnore() {
    Fixture f;
    f.Ignore(0);
    f.Expect(0, 0);
    f.Ignore(-4);
    f.Expect(0, 0);
    Require(f.Position() == 0);
    f.Ignore(2);
    f.Expect(0, 2);
    Require(f.Position() == 2);
    f.Ignore(3, 0xff);
    f.Expect(0, 1);
    Require(f.Position() == 3);
    f.Ignore(std::numeric_limits<std::int64_t>::max(), 'd');
    f.Expect(0, 2);
    Require(f.Position() == 5 && f.buffer.log.empty());
    f.Ignore(std::numeric_limits<std::int64_t>::max());
    f.Expect(EofBit, 3);
    Require(f.buffer.log == "UU");
    f.Ignore(1);
    f.Expect(EofBit | FailBit, 0);

    Fixture last;
    last.Ignore(5);
    last.Expect(0, 5);
    Require(last.buffer.log.empty());
    last.Ignore(5);
    last.Expect(EofBit, 3);
    Require(last.buffer.log == "UU");
}

void TestIgnoreCallbacks() {
    Fixture reentered;
    reentered.buffer.getCurrent = reentered.buffer.getEnd - 1;
    reentered.buffer.reentered = &reentered.stream;
    reentered.Ignore(3);
    reentered.Expect(0, 3);
    Require(reentered.buffer.getCurrent == reentered.buffer.getEnd && reentered.buffer.log == "U");

    Fixture f;
    Buffer second{.vtable = BufferMethods.data()};
    second.getStart = second.getCurrent = f.bytes.data();
    second.getEnd = f.bytes.data() + f.bytes.size();
    f.buffer.getCurrent = f.buffer.getEnd;
    f.buffer.installed = &f.stream.ios.buffer;
    f.buffer.successor = &second;
    f.Ignore(5, 'b');
    f.Expect(0, 3);
    Require(f.buffer.getCurrent == f.buffer.getStart + 1 && second.getCurrent == second.getStart + 2);
}

void TestGetLine() {
    constexpr auto line = _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE7getlineEPclc_nid_postfix;
    const auto run = [](Fixture& f, std::int64_t count, char delimiter, const char* expected, std::source_location location = std::source_location::current()) {
        std::array<char, 12> out;
        out.fill('#');
        Require(line(&f.stream, out.data(), count, delimiter) == &f.stream, location);
        Require(count <= 0 ? out[0] == '#' : std::string(out.data()) == expected && out[std::string(expected).size() + 1] == '#', location);
    };
    Fixture f;
    run(f, 10, static_cast<char>(0xff), "ab");
    f.Expect(0, 3);
    Require(f.Position() == 3);
    f.buffer.getCurrent = f.buffer.getStart;
    run(f, 3, 'q', "ab");
    f.Expect(FailBit, 2);
    Require(f.Position() == 2 && f.buffer.log.empty());
    run(f, 3, 'q', "");
    f.Expect(FailBit, 0);
    Require(f.Position() == 2);

    Fixture exact;
    run(exact, 3, static_cast<char>(0xff), "ab");
    exact.Expect(0, 3);
    run(exact, 1, 'c', "");
    exact.Expect(0, 1);
    run(exact, 10, 'z', "dx\xfe");
    exact.Expect(0, 4);
    Require(exact.buffer.log == "u");
    run(exact, 10, 'z', "");
    exact.Expect(EofBit | FailBit, 0);

    Fixture small;
    run(small, 1, 'q', "");
    small.Expect(FailBit, 0);
    small.stream.ios.state = 0;
    run(small, 0, 'q', "");
    small.Expect(FailBit, 0);
    small.stream.ios.state = 0;
    run(small, std::numeric_limits<std::int64_t>::min(), 'q', "");
    small.Expect(FailBit, 0);
    Require(small.Position() == 0);

    Fixture replaced;
    Buffer second{.vtable = BufferMethods.data()};
    second.getStart = second.getCurrent = replaced.bytes.data();
    second.getEnd = replaced.bytes.data() + replaced.bytes.size();
    replaced.buffer.getCurrent = replaced.buffer.getEnd;
    replaced.buffer.installed = &replaced.stream.ios.buffer;
    replaced.buffer.successor = &second;
    run(replaced, 10, 'b', "x");
    replaced.Expect(0, 2);
    Require(replaced.buffer.getCurrent == replaced.buffer.getStart && second.getCurrent == second.getStart + 2);

    Fixture last;
    last.buffer.refills = 0;
    run(last, 10, 'q', "ab\xff" "cd");
    last.Expect(EofBit, 5);

    Fixture failing;
    failing.buffer.getEnd = failing.buffer.getCurrent + 2;
    failing.buffer.throws = true;
    run(failing, 10, 'q', "ab");
    failing.Expect(BadBit, 2);
    failing.stream.ios.state = 0;
    failing.stream.ios.exceptions = BadBit;
    failing.buffer.getCurrent = failing.buffer.getStart;
    std::array<char, 4> out{'#', '#', '#', '#'};
    int caught = 0;
    try {
        line(&failing.stream, out.data(), 4, 'q');
    } catch (const Failure& failure) {
        caught = failure.value;
    }
    Require(caught == 41 && out == std::array<char, 4>{'a', 'b', '\0', '#'});
    failing.Expect(BadBit, 2);
}

template <bool Wide>
void TestSeek() {
    constexpr auto tell = Wide ? _ZNSt3__113basic_istreamIwNS_11char_traitsIwEEE5tellgEv_nid_postfix : _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE5tellgEv_nid_postfix;
    constexpr auto seekPosition = Wide ? _ZNSt3__113basic_istreamIwNS_11char_traitsIwEEE5seekgENS_4fposI11__mbstate_tEE_nid_postfix : _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE5seekgENS_4fposI11__mbstate_tEE_nid_postfix;
    constexpr auto seekOffset = Wide ? _ZNSt3__113basic_istreamIwNS_11char_traitsIwEEE5seekgExNS_8ios_base7seekdirE_nid_postfix : _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE5seekgExNS_8ios_base7seekdirE_nid_postfix;
    Fixture f;
    f.buffer.getCurrent += 2;
    const auto position = tell(&f.stream);
    Require(position.offset == 2 && position.state[0] == 0x5a && f.buffer.log == "o0,1,8");
    f.Expect(0, 77);
    f.buffer.log.clear();
    f.stream.ios.state = EofBit;
    Require(seekOffset(&f.stream, -1, 2) == &f.stream);
    f.Expect(0, 77);
    Require(f.Position() == 4 && f.buffer.log == "o-1,2,8");
    f.buffer.log.clear();
    Require(seekPosition(&f.stream, position) == &f.stream);
    f.Expect(0, 77);
    Require(f.Position() == 2 && f.buffer.log == "P90,2,8");
    f.buffer.log.clear();
    seekOffset(&f.stream, 9, 0);
    f.Expect(FailBit, 77);
    Require(f.Position() == 2);
    f.stream.ios.state = FailBit | EofBit;
    seekPosition(&f.stream, position);
    f.Expect(FailBit, 77);
    Require(tell(&f.stream).offset == -1);
    f.Expect(FailBit, 77);
    Require(f.buffer.log == "o9,0,8");
    f.stream.ios.state = EofBit;
    Require(tell(&f.stream).offset == -1);
    f.Expect(FailBit | EofBit, 77);
    f.stream.ios.state = 0;
    seekPosition(&f.stream, {{}, -1});
    f.Expect(FailBit, 77);

    const auto failing = [&](auto&& call) {
        Fixture g;
        g.buffer.throws = true;
        call(g);
        g.Expect(BadBit, 77);
        g.stream.ios.state = 0;
        g.stream.ios.exceptions = BadBit;
        int caught = 0;
        try {
            call(g);
        } catch (const Failure& failure) {
            caught = failure.value;
        }
        Require(caught == 41);
        g.Expect(BadBit, 77);
    };
    failing([&](Fixture& g) { tell(&g.stream); });
    failing([&](Fixture& g) { seekOffset(&g.stream, 0, 0); });
    failing([&](Fixture& g) { seekPosition(&g.stream, position); });
}

void TestWideRead() {
    Fixture f;
    std::array<char16_t, 5> out{};
    Require(_ZNSt3__113basic_istreamIwNS_11char_traitsIwEEE4readEPwl_nid_postfix(&f.stream, out.data(), 9) == &f.stream);
    f.Expect(FailBit | EofBit, 5);
    Require(f.buffer.log == "n9");
}

void TestTie() {
    Fixture f;
    Buffer output{.vtable = BufferMethods.data()};
    Buffer outer{.vtable = BufferMethods.data()};
    Ostream second{.vtable = OstreamTable.data() + 3, .ios = {.buffer = &outer}};
    Ostream first{.vtable = OstreamTable.data() + 3, .ios = {.buffer = &output, .tie = &second}};
    f.stream.ios.tie = &first;
    Require(f.Get() == 'a');
    Require(output.log == "s" && outer.log == "s");
    first.ios.flags = UnitBuffered;
    Require(f.Peek() == 'b');
    Require(output.log == "sss" && outer.log == "ss");
    first.ios.state = EofBit;
    f.Ignore(1);
    Require(output.log == "sss" && outer.log == "ss");
    first.ios.state = 0;
    first.ios.flags = 0;
    output.syncResult = -1;
    std::array<char, 1> out{};
    f.Read(out.data(), 1);
    Require(first.ios.state == BadBit && output.log == "ssss");
    f.Expect(0, 1);
    first.ios.state = 0;
    first.ios.buffer = nullptr;
    f.Unget();
    Require(first.ios.state == 0 && output.log == "ssss" && outer.log == "sss");
    f.stream.ios.state = FailBit;
    first.ios.buffer = &output;
    Require(f.Get() == -1);
    Require(output.log == "ssss");
}

void TestTieFailure() {
    Fixture f;
    Buffer output{.vtable = BufferMethods.data(), .throws = true};
    Ostream tied{.vtable = OstreamTable.data() + 3, .ios = {.buffer = &output}};
    f.stream.ios.tie = &tied;
    Require(f.Get() == 'a');
    Require(tied.ios.state == BadBit);
    f.Expect(0, 1);

    tied.ios.state = 0;
    tied.ios.exceptions = BadBit;
    int caught = 0;
    try {
        f.Get();
    } catch (const Failure& failure) {
        caught = failure.value;
    }
    Require(caught == 41 && tied.ios.state == BadBit && f.Position() == 1);
    f.Expect(0, 0);

    output.throws = false;
    output.syncResult = -1;
    tied.ios = {.flags = UnitBuffered, .buffer = &output};
    Require(f.Get() == 'b');
    Require(tied.ios.state == BadBit && output.log == "sss");
}

template <typename TCall>
void TestThrowingBuffer(TCall&& call) {
    Fixture f;
    f.buffer.getCurrent = f.buffer.getEnd;
    f.buffer.throws = true;
    call(f);
    f.Expect(BadBit, 0);

    f.stream.ios.state = 0;
    f.stream.ios.exceptions = BadBit;
    int caught = 0;
    try {
        call(f);
    } catch (const Failure& failure) {
        caught = failure.value;
    }
    Require(caught == 41);
    f.Expect(BadBit, 0);
}

void TestThrowingBuffers() {
    TestThrowingBuffer([](Fixture& f) { f.Get(); });
    TestThrowingBuffer([](Fixture& f) { f.Peek(); });
    TestThrowingBuffer([](Fixture& f) { f.Ignore(1); });
    TestThrowingBuffer([](Fixture& f) {
        char out{};
        f.Read(&out, 1);
    });
    TestThrowingBuffer([](Fixture& f) {
        f.buffer.getCurrent = f.buffer.getStart;
        f.Unget();
    });
    TestThrowingBuffer([](Fixture& f) {
        f.buffer.getCurrent = f.buffer.getStart;
        f.PutBack('q');
    });
}

template <typename TAction>
bool ThrowsFailure(TAction&& action) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return __cxa_current_exception_type_nid_postfix() == reinterpret_cast<const std::type_info*>(&_ZTINSt3__18ios_base7failureE_nid_postfix);
    }
    return false;
}

void TestEnabledExceptions() {
    Fixture f;
    f.buffer.getCurrent = f.buffer.getEnd;
    f.buffer.refills = 0;
    f.stream.ios.exceptions = FailBit;
    Require(ThrowsFailure([&] { f.Get(); }));
    f.Expect(FailBit | EofBit, 0);
    Require(ThrowsFailure([&] { f.Get(); }));

    Fixture end;
    end.buffer.getCurrent = end.buffer.getEnd;
    end.buffer.refills = 0;
    end.stream.ios.exceptions = FailBit;
    Require(end.Peek() == -1);
    end.Expect(EofBit, 0);

    Fixture start;
    start.stream.ios.exceptions = BadBit;
    Require(ThrowsFailure([&] { start.Unget(); }));
    start.Expect(BadBit, 0);
}

void TestInaccessible() {
    RequireInaccessible([] { _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE3getEv_nid_postfix(nullptr); });
    Fixture f;
    GuardedBuffer guarded;
    f.buffer.getStart = f.buffer.getCurrent = guarded.At<char>(1) + 1;
    f.buffer.getEnd = f.buffer.getCurrent + 1;
    RequireInaccessible([&] { f.Get(); });
    f.Expect(0, 0);
    RequireInaccessible([&] { f.Peek(); });
    RequireInaccessible([&] { f.Ignore(1); });
    f.Expect(0, 0);
    Fixture missing;
    missing.stream.ios.buffer = nullptr;
    RequireInaccessible([&] { missing.Get(); });
    missing.Expect(0, 0);

    Fixture lowVtable;
    lowVtable.stream.vtable = reinterpret_cast<const std::int64_t*>(std::uintptr_t{8});
    errno = 71;
    RequireInaccessible([&] { lowVtable.Peek(); });
    Require(errno == 71);

    Fixture wrapOffset;
    const std::array<std::int64_t, 5> negativeTable{-std::numeric_limits<std::int64_t>::max(), 0, 0, 0, 0};
    wrapOffset.stream.vtable = negativeTable.data() + 3;
    errno = 72;
    RequireInaccessible([&] { wrapOffset.Peek(); });
    Require(errno == 72);

    const auto nearMax = std::numeric_limits<std::uintptr_t>::max() - 4;
    errno = 73;
    RequireInaccessible([&] { _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE4peekEv_nid_postfix(reinterpret_cast<void*>(nearMax)); });
    Require(errno == 73);

    Fixture selfTied;
    selfTied.stream.ios.tie = &selfTied.stream;
    errno = 74;
    RequireInaccessible([&] { selfTied.Peek(); });
    Require(errno == 74);

    Fixture cycleA;
    Fixture cycleB;
    cycleA.stream.ios.tie = &cycleB.stream;
    cycleB.stream.ios.tie = &cycleA.stream;
    errno = 75;
    RequireInaccessible([&] { cycleA.Get(); });
    Require(errno == 75);

    std::array<Ostream, 10> deepChain{};
    std::array<Buffer, 10> deepBuffers{};
    for (std::size_t i = 0; i < deepChain.size(); ++i) {
        deepBuffers[i] = Buffer{.vtable = BufferMethods.data()};
        deepChain[i] = Ostream{.vtable = OstreamTable.data() + 3, .ios = {.buffer = &deepBuffers[i]}};
    }
    for (std::size_t i = 0; i + 1 < deepChain.size(); ++i) deepChain[i].ios.tie = &deepChain[i + 1];
    Fixture deepTied;
    deepTied.stream.ios.tie = &deepChain[0];
    Require(deepTied.Peek() == 'a');
    for (const auto& buf : deepBuffers) Require(buf.log == "s");

    deepChain.back().ios.tie = &deepChain[2];
    errno = 78;
    RequireInaccessible([&] { deepTied.Peek(); });
    Require(errno == 78);

    std::array<const void*, 14> nullMethods = BufferMethods;
    nullMethods[6] = nullptr;
    nullMethods[8] = nullptr;
    nullMethods[9] = nullptr;
    nullMethods[10] = nullptr;
    nullMethods[11] = nullptr;

    Fixture badMethod;
    badMethod.buffer.vtable = nullMethods.data();
    badMethod.buffer.getCurrent = badMethod.buffer.getEnd;
    errno = 76;
    RequireInaccessible([&] { badMethod.Peek(); });
    RequireInaccessible([&] { badMethod.Get(); });
    char outByte = 0;
    RequireInaccessible([&] { badMethod.Read(&outByte, 1); });
    badMethod.buffer.getStart = badMethod.buffer.getCurrent;
    RequireInaccessible([&] { badMethod.Unget(); });
    Require(errno == 76);

    Fixture badUngetPtr;
    badUngetPtr.buffer.getStart = reinterpret_cast<char*>(std::uintptr_t{1});
    badUngetPtr.buffer.getCurrent = nullptr;
    errno = 77;
    RequireInaccessible([&] { badUngetPtr.Unget(); });
    RequireInaccessible([&] { badUngetPtr.PutBack('a'); });
    Require(errno == 77);
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    TestGet();
    TestPeek();
    TestRead();
    TestUnget();
    TestPutBack();
    TestIgnore();
    TestIgnoreCallbacks();
    TestGetLine();
    TestSeek<false>();
    TestSeek<true>();
    TestWideRead();
    TestTie();
    TestTieFailure();
    TestThrowingBuffers();
    TestEnabledExceptions();
    TestInaccessible();
    std::puts("libc++ istream input checks passed");
    return 0;
}
