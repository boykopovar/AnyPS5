#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/LibcxxIosInit.hpp"
#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <string>
#include <typeinfo>
#include <type_traits>

namespace {

constexpr std::uint32_t BadBit = 0x1;
constexpr std::uint32_t EofBit = 0x2;
constexpr std::uint32_t FailBit = 0x4;
constexpr std::uint32_t UnitBuffered = 0x2000;
constexpr int Eof = -1;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "check failed at line %u\n", location.line());
    std::abort();
}

template <typename TAction>
void RequireInvalid(TAction&& action, std::source_location location = std::source_location::current()) {
    bool thrown = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    Require(thrown, location);
}

using What = const char* (APS5_VABI*)(const LibcException::ExceptionObject*);

const std::type_info* TypeOf(const LibcException::TypeRecord& record) {
    return reinterpret_cast<const std::type_info*>(&record);
}

template <typename TAction>
void RequireFailure(TAction&& action, std::source_location location = std::source_location::current()) {
    bool thrown = false;
    try {
        action();
    } catch (const std::runtime_error& error) {
        Require(__cxa_current_exception_type_nid_postfix() == TypeOf(_ZTINSt3__18ios_base7failureE_nid_postfix), location);
        const auto* object = reinterpret_cast<const LibcException::LibcxxSystemErrorObject*>(&error);
        Require(object->code.value == 1 && object->code.category == _ZNSt3__117iostream_categoryEv_nid_postfix(), location);
        const auto what = std::bit_cast<What>(static_cast<const void* const*>(object->base.vtable)[2]);
        Require(std::string(what(&object->base)) == "ios_base::clear: unspecified iostream_category error", location);
        thrown = true;
    }
    Require(thrown, location);
}

template <typename TAction>
void RequireGuestError(TAction&& action, std::source_location location = std::source_location::current()) {
    bool thrown = false;
    try {
        action();
    } catch (const std::runtime_error&) {
        Require(__cxa_current_exception_type_nid_postfix() == TypeOf(_ZTINSt3__112system_errorE_nid_postfix), location);
        thrown = true;
    }
    Require(thrown, location);
}

[[noreturn]] void ThrowGuest() {
    _ZNSt3__120__throw_system_errorEiPKc_nid_postfix(5, "virtual");
}

struct Buffer {
    GuestLocale::LibcxxStreambuf base{};
    int syncResult{};
    int syncCalls{};
    bool syncThrows{};
    bool xsputnThrows{};
    std::int64_t accepted{std::numeric_limits<std::int64_t>::max()};
    std::int64_t xsputnCalls{};
    char sent[32]{};
    std::size_t sentCount{};
    int overflowResult{};
    int overflowCalls{};
    int overflowValue{};
    char area[8]{};
};

static_assert(std::is_standard_layout_v<Buffer> && offsetof(Buffer, base) == 0);

int APS5_VABI Sync(GuestLocale::LibcxxStreambuf* self) {
    auto* const buffer = reinterpret_cast<Buffer*>(self);
    ++buffer->syncCalls;
    if (buffer->syncThrows) ThrowGuest();
    return buffer->syncResult;
}

std::int64_t APS5_VABI Xsputn(GuestLocale::LibcxxStreambuf* self, const char* data, std::int64_t count) {
    auto* const buffer = reinterpret_cast<Buffer*>(self);
    ++buffer->xsputnCalls;
    if (buffer->xsputnThrows) ThrowGuest();
    const auto accepted = std::min(count, buffer->accepted);
    std::memcpy(buffer->sent + buffer->sentCount, data, static_cast<std::size_t>(accepted));
    buffer->sentCount += static_cast<std::size_t>(accepted);
    return accepted;
}

int APS5_VABI Overflow(GuestLocale::LibcxxStreambuf* self, int value) {
    auto* const buffer = reinterpret_cast<Buffer*>(self);
    ++buffer->overflowCalls;
    buffer->overflowValue = value;
    return buffer->overflowResult;
}

const GuestLocale::LibcxxStreambufVtable bufferVtable{{}, Sync, {}, Xsputn, Overflow};

const GuestLocale::LibcxxStreambufVtable emptyVtable{};

void InitBuffer(Buffer& buffer) {
    buffer.base.vtable = &bufferVtable;
    buffer.base.putStart = buffer.area;
    buffer.base.putCurrent = buffer.area;
    buffer.base.putEnd = buffer.area + sizeof(buffer.area);
}

struct BasicIos {
    GuestLocale::LibcxxIosBase base;
    void* tie;
    int fill;
};

static_assert(offsetof(BasicIos, tie) == 0x88 && sizeof(BasicIos) == 0x98);

struct WideStream {
    const std::intptr_t* vptr{};
    unsigned char gap[0x20]{};
    BasicIos ios{};
    std::intptr_t vtable[3]{};
};

struct NarrowStream {
    const std::intptr_t* vptr{};
    BasicIos ios{};
    std::intptr_t vtable[3]{};
};

static_assert(offsetof(WideStream, ios) == 0x28 && offsetof(NarrowStream, ios) == 0x8);

template <typename TStream>
void Prepare(TStream& stream, Buffer* buffer) {
    std::memset(&stream.ios, 0, sizeof(stream.ios));
    stream.vtable[0] = offsetof(TStream, ios);
    stream.vptr = stream.vtable + 3;
    stream.ios.base.buffer = buffer == nullptr ? nullptr : &buffer->base;
    stream.ios.base.state = buffer == nullptr ? BadBit : 0;
}

void InitStream(WideStream& stream, Buffer* buffer) {
    std::memset(stream.gap, 0xa5, sizeof(stream.gap));
    Prepare(stream, buffer);
}

struct Sentry {
    bool ok;
    void* stream;
};

Sentry Open(void* stream) {
    Sentry sentry;
    std::memset(&sentry, 0xcd, sizeof(sentry));
    _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEE6sentryC1ERS3__nid_postfix(&sentry, stream);
    return sentry;
}

void Close(Sentry& sentry) {
    _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEE6sentryD1Ev_nid_postfix(&sentry);
}

void* Put(void* stream, char value) {
    return _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEE3putEc_nid_postfix(stream, value);
}

void* Write(void* stream, const char* data, std::int64_t count) {
    return _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEE5writeEPKcl_nid_postfix(stream, data, count);
}

void* Flush(void* stream) {
    return _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEE5flushEv_nid_postfix(stream);
}

void Clear(BasicIos& ios, std::uint32_t state) {
    _ZNSt3__18ios_base5clearEj_nid_postfix(&ios, state);
}

void TestClear() {
    Buffer buffer;
    InitBuffer(buffer);
    WideStream stream;
    InitStream(stream, &buffer);
    Clear(stream.ios, EofBit | FailBit);
    Require(stream.ios.base.state == (EofBit | FailBit));
    Clear(stream.ios, 0);
    Require(stream.ios.base.state == 0);

    stream.ios.base.buffer = nullptr;
    Clear(stream.ios, 0);
    Require(stream.ios.base.state == BadBit);
    Clear(stream.ios, EofBit);
    Require(stream.ios.base.state == (EofBit | BadBit));

    stream.ios.base.exceptions = BadBit;
    RequireFailure([&] { Clear(stream.ios, 0); });
    Require(stream.ios.base.state == BadBit);

    stream.ios.base.buffer = &buffer;
    Clear(stream.ios, EofBit);
    Require(stream.ios.base.state == EofBit);
    stream.ios.base.exceptions = FailBit;
    RequireFailure([&] { Clear(stream.ios, FailBit | EofBit); });
    Require(stream.ios.base.state == (FailBit | EofBit));
    Clear(stream.ios, BadBit);
    Require(stream.ios.base.state == BadBit);

    RequireInvalid([] { _ZNSt3__18ios_base5clearEj_nid_postfix(nullptr, 0); });
}

void TestSentry() {
    Buffer buffer;
    InitBuffer(buffer);
    WideStream stream;
    InitStream(stream, &buffer);
    auto sentry = Open(&stream);
    Require(sentry.ok && sentry.stream == &stream);
    Close(sentry);
    Require(buffer.syncCalls == 0 && stream.ios.base.state == 0);

    stream.ios.base.state = FailBit;
    sentry = Open(&stream);
    Require(!sentry.ok && sentry.stream == &stream);
    Close(sentry);
    stream.ios.base.state = 0;

    Buffer tieBuffer;
    InitBuffer(tieBuffer);
    NarrowStream tie;
    Prepare(tie, &tieBuffer);
    stream.ios.tie = &tie;
    sentry = Open(&stream);
    Require(sentry.ok && tieBuffer.syncCalls == 1 && buffer.syncCalls == 0);
    Close(sentry);
    tieBuffer.syncResult = Eof;
    sentry = Open(&stream);
    Require(sentry.ok && tieBuffer.syncCalls == 2 && tie.ios.base.state == BadBit && stream.ios.base.state == 0);
    Close(sentry);
    sentry = Open(&stream);
    Require(sentry.ok && tieBuffer.syncCalls == 2);
    Close(sentry);
    stream.ios.base.state = EofBit;
    sentry = Open(&stream);
    Require(!sentry.ok && tieBuffer.syncCalls == 2);
    Close(sentry);
    stream.ios.base.state = 0;
    stream.ios.tie = nullptr;

    stream.ios.base.flags = UnitBuffered;
    sentry = Open(&stream);
    Close(sentry);
    Require(buffer.syncCalls == 1 && stream.ios.base.state == 0);
    buffer.syncResult = Eof;
    sentry = Open(&stream);
    Close(sentry);
    Require(buffer.syncCalls == 2 && stream.ios.base.state == BadBit);
    sentry = Open(&stream);
    Close(sentry);
    Require(buffer.syncCalls == 2);

    stream.ios.base.state = 0;
    stream.ios.base.exceptions = BadBit;
    sentry = Open(&stream);
    Close(sentry);
    Require(buffer.syncCalls == 3 && stream.ios.base.state == BadBit);

    stream.ios.base.state = 0;
    stream.ios.base.exceptions = 0;
    buffer.syncThrows = true;
    sentry = Open(&stream);
    Close(sentry);
    Require(buffer.syncCalls == 4 && stream.ios.base.state == 0);
    buffer.syncThrows = false;
    buffer.syncResult = 0;

    struct Closer {
        Sentry* sentry;
        ~Closer() { Close(*sentry); }
    };
    RequireGuestError([&] {
        auto unwindSentry = Open(&stream);
        Closer closer{&unwindSentry};
        ThrowGuest();
    });
    Require(buffer.syncCalls == 4);

    stream.ios.base.flags = 0;
    sentry = Open(&stream);
    Close(sentry);
    Require(buffer.syncCalls == 4);
}

void TestPut() {
    Buffer buffer;
    InitBuffer(buffer);
    WideStream stream;
    InitStream(stream, &buffer);
    Require(Put(&stream, 'a') == &stream);
    Require(buffer.area[0] == 'a' && buffer.base.putCurrent == buffer.area + 1 && stream.ios.base.state == 0 && buffer.overflowCalls == 0);

    buffer.base.putCurrent = buffer.base.putEnd;
    buffer.overflowResult = 0xff;
    Put(&stream, static_cast<char>(0xff));
    Require(buffer.overflowCalls == 1 && buffer.overflowValue == 0xff && stream.ios.base.state == 0);
    buffer.overflowResult = Eof;
    Put(&stream, 'b');
    Require(buffer.overflowCalls == 2 && buffer.overflowValue == 'b' && stream.ios.base.state == BadBit);
    Put(&stream, 'c');
    Require(buffer.overflowCalls == 2);

    stream.ios.base.state = 0;
    stream.ios.base.exceptions = BadBit;
    RequireFailure([&] { Put(&stream, 'd'); });
    Require(buffer.overflowCalls == 3 && stream.ios.base.state == BadBit);

    stream.ios.base.state = 0;
    stream.ios.base.exceptions = 0;
    stream.ios.base.buffer = nullptr;
    Put(&stream, 'e');
    Require(stream.ios.base.state == BadBit);

    stream.ios.base.buffer = &buffer;
    stream.ios.base.state = 0;
    stream.ios.base.flags = UnitBuffered;
    buffer.base.putCurrent = buffer.area;
    Put(&stream, 'f');
    Require(buffer.area[0] == 'f' && buffer.syncCalls == 1 && stream.ios.base.state == 0);
}

void TestWrite() {
    Buffer buffer;
    InitBuffer(buffer);
    WideStream stream;
    InitStream(stream, &buffer);
    Require(Write(&stream, "hello", 5) == &stream);
    Require(buffer.sentCount == 5 && std::memcmp(buffer.sent, "hello", 5) == 0 && stream.ios.base.state == 0);

    Write(&stream, "x", 0);
    Require(buffer.xsputnCalls == 1);

    buffer.accepted = 2;
    Write(&stream, "world", 5);
    Require(buffer.xsputnCalls == 2 && buffer.sentCount == 7 && stream.ios.base.state == BadBit);
    Write(&stream, "more", 4);
    Require(buffer.xsputnCalls == 2);

    stream.ios.base.state = 0;
    buffer.xsputnThrows = true;
    Write(&stream, "z", 1);
    Require(buffer.xsputnCalls == 3 && stream.ios.base.state == BadBit);

    stream.ios.base.state = EofBit;
    stream.ios.base.exceptions = BadBit;
    Write(&stream, "z", 1);
    Require(buffer.xsputnCalls == 3 && stream.ios.base.state == EofBit);
    stream.ios.base.state = 0;
    RequireGuestError([&] { Write(&stream, "z", 1); });
    Require(buffer.xsputnCalls == 4 && stream.ios.base.state == BadBit);

    stream.ios.base.state = 0;
    stream.ios.base.exceptions = FailBit;
    Write(&stream, "z", 1);
    Require(buffer.xsputnCalls == 5 && stream.ios.base.state == BadBit);
    stream.ios.base.state = FailBit;
    Write(&stream, "z", 1);
    Require(buffer.xsputnCalls == 5 && stream.ios.base.state == FailBit);
}

void TestFlush() {
    Buffer buffer;
    InitBuffer(buffer);
    WideStream stream;
    InitStream(stream, &buffer);
    Require(Flush(&stream) == &stream);
    Require(buffer.syncCalls == 1 && stream.ios.base.state == 0);
    buffer.syncResult = Eof;
    Flush(&stream);
    Require(buffer.syncCalls == 2 && stream.ios.base.state == BadBit);
    Flush(&stream);
    Require(buffer.syncCalls == 2);

    stream.ios.base.state = 0;
    stream.ios.base.buffer = nullptr;
    Flush(&stream);
    Require(stream.ios.base.state == 0);

    stream.ios.base.buffer = &buffer;
    buffer.syncResult = 0;
    buffer.syncThrows = true;
    Flush(&stream);
    Require(buffer.syncCalls == 3 && stream.ios.base.state == BadBit);
    stream.ios.base.state = 0;
    stream.ios.base.exceptions = BadBit;
    RequireGuestError([&] { Flush(&stream); });
    Require(buffer.syncCalls == 4 && stream.ios.base.state == BadBit);
}

int erased = 0;
void* erasedStream = nullptr;

void APS5_VABI CountErase(int event, void* stream, int index) {
    Require(event == 0 && index == 7);
    ++erased;
    erasedStream = stream;
}

void TestDestructors() {
    Buffer buffer;
    InitBuffer(buffer);
    WideStream stream;
    InitStream(stream, &buffer);
    _ZNSt3__18ios_base4initEPv_nid_postfix(&stream.ios, &buffer);
    auto* const callbacks = static_cast<GuestLocale::LibcxxIosCallback*>(malloc_nid_postfix(sizeof(GuestLocale::LibcxxIosCallback)));
    auto* const indexes = static_cast<int*>(malloc_nid_postfix(sizeof(int)));
    callbacks[0] = CountErase;
    indexes[0] = 7;
    stream.ios.base.callbacks = callbacks;
    stream.ios.base.callbackIndexes = indexes;
    stream.ios.base.callbackCount = 1;
    stream.ios.base.callbackCapacity = 1;

    WideStream before;
    std::memcpy(&before, &stream, sizeof(stream));
    _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEED2Ev_nid_postfix(&stream, nullptr);
    Require(erased == 0 && std::memcmp(&before, &stream, sizeof(stream)) == 0);

    _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEED1Ev_nid_postfix(&stream);
    Require(erased == 1 && erasedStream == &stream.ios);
}

void TestInvalid() {
    RequireInvalid([] { Put(nullptr, 'a'); });
    RequireInvalid([] { Write(nullptr, "a", 1); });
    RequireInvalid([] { Flush(nullptr); });
    RequireInvalid([] { _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEED1Ev_nid_postfix(nullptr); });
    Sentry sentry{};
    RequireInvalid([&] { _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEE6sentryC1ERS3__nid_postfix(&sentry, nullptr); });
    RequireInvalid([&] { Close(sentry); });

    WideStream unrooted{};
    RequireInvalid([&] { Put(&unrooted, 'a'); });

    Buffer buffer;

    InitBuffer(buffer);
    buffer.base.vtable = &emptyVtable;
    WideStream stream;
    InitStream(stream, &buffer);
    RequireInvalid([&] { Write(&stream, "a", 1); });
    RequireInvalid([&] { Flush(&stream); });
    Require(stream.ios.base.state == 0);
    buffer.base.vtable = nullptr;
    RequireInvalid([&] { Write(&stream, "a", 1); });
    Require(stream.ios.base.state == 0);

    stream.ios.base.buffer = nullptr;
    stream.ios.base.state = 0;
    RequireInvalid([&] { Write(&stream, "a", 1); });
    Require(stream.ios.base.state == 0);
}

void TestOfstreamOpen() {
    struct Filebuf {
        std::byte prefix[0x78];
        FileStream* file;
        std::byte state[0x108];
        std::uint32_t mode;
        std::byte tail[8];
    };
    struct Ofstream {
        const std::ptrdiff_t* vtable;
        Filebuf buffer;
        GuestLocale::LibcxxIosBase ios;
    };
    static_assert(offsetof(Ofstream, buffer) == 0x08);
    static_assert(offsetof(Filebuf, mode) == 0x188);
    static_assert(offsetof(Ofstream, ios) == 0x1a0);
    const std::ptrdiff_t vtable[]{offsetof(Ofstream, ios), 0, 0, 0};
    Ofstream stream{};
    stream.vtable = vtable + 3;
    stream.ios.buffer = &stream.buffer;
    stream.ios.state = EofBit | FailBit;
    constexpr char Path[] = "libcxx-ofstream-open.tmp";
    constexpr std::uint32_t Binary = 0x04, Out = 0x10, NoReplace = 0x40;
    const auto open = _ZNSt3__114basic_ofstreamIcNS_11char_traitsIcEEE4openEPKcj_nid_postfix;
    std::remove(Path);

    open(&stream, Path, Binary | NoReplace);
    FileStream* const file = stream.buffer.file;
    Require(file != nullptr && stream.ios.state == 0 && stream.buffer.mode == (Binary | Out | NoReplace));
    Require(fputc_nid_postfix('x', file) == 'x');

    stream.ios.state = EofBit;
    open(&stream, Path, 0);
    Require(stream.buffer.file == file && stream.ios.state == (EofBit | FailBit));
    Require(fclose_nid_postfix(file) == 0);
    stream.buffer.file = nullptr;

    stream.ios.exceptions = FailBit;
    RequireFailure([&] { open(&stream, Path, Binary | NoReplace); });
    Require(stream.buffer.file == nullptr && stream.ios.state == (EofBit | FailBit));
    Require(std::remove(Path) == 0);

    Ofstream invalid{};
    RequireInvalid([&] { open(&invalid, Path, Binary | NoReplace); });
    Require(invalid.buffer.file == nullptr && std::remove(Path) != 0);
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    TestClear();
    TestOfstreamOpen();
    TestSentry();
    TestPut();
    TestWrite();
    TestFlush();
    TestDestructors();
    TestInvalid();
    std::puts("libc++ ostream tests passed");
    return 0;
}
