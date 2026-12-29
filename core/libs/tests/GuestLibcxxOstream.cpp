#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/LibcxxIosInit.hpp"
#include "prx/libc/include/LibcxxStreamVtables.hpp"
#include "prx/libc/include/LibcxxStreambufTransfer.hpp"
#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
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
    LibcxxStreambuf base{};
    int syncResult{};
    int syncCalls{};
    bool syncThrows{};
    bool xsputnThrows{};
    std::int64_t accepted{std::numeric_limits<std::int64_t>::max()};
    std::size_t characterSize{sizeof(char)};
    std::int64_t xsputnCalls{};
    std::int64_t xsputnCount{};
    char sent[32]{};
    std::size_t sentCount{};
    int overflowResult{};
    int overflowCalls{};
    int overflowValue{};
    char area[8]{};
};

static_assert(std::is_standard_layout_v<Buffer> && offsetof(Buffer, base) == 0);

int APS5_VABI Sync(void* self) {
    auto* const buffer = reinterpret_cast<Buffer*>(self);
    ++buffer->syncCalls;
    if (buffer->syncThrows) ThrowGuest();
    return buffer->syncResult;
}

std::int64_t APS5_VABI Xsputn(LibcxxStreambuf* self, const char* data, std::int64_t count) {
    auto* const buffer = reinterpret_cast<Buffer*>(self);
    ++buffer->xsputnCalls;
    buffer->xsputnCount = count;
    if (buffer->xsputnThrows) ThrowGuest();
    const auto accepted = std::min(count, buffer->accepted);
    const auto bytes = static_cast<std::size_t>(accepted) * buffer->characterSize;
    std::memcpy(buffer->sent + buffer->sentCount, data, bytes);
    buffer->sentCount += bytes;
    return accepted;
}

int APS5_VABI Overflow(void* self, int value) {
    auto* const buffer = reinterpret_cast<Buffer*>(self);
    ++buffer->overflowCalls;
    buffer->overflowValue = value;
    return buffer->overflowResult;
}

const LibcxxStreambufVtable bufferVtable{.sync = Sync, .xsputn = Xsputn, .overflow = Overflow};

const LibcxxStreambufVtable emptyVtable{};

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

    Buffer wideBuffer;
    InitBuffer(wideBuffer);
    wideBuffer.accepted = 1;
    wideBuffer.characterSize = sizeof(char16_t);
    WideStream wide;
    InitStream(wide, &wideBuffer);
    const char16_t text[] = u"hi";
    Require(_ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEE5writeEPKwl_nid_postfix(&wide, text, 2) == &wide);
    Require(wideBuffer.xsputnCalls == 1 && wideBuffer.xsputnCount == 2 && wide.ios.base.state == BadBit);
    Require(wideBuffer.sentCount == sizeof(char16_t) && std::memcmp(wideBuffer.sent, text, sizeof(char16_t)) == 0);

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

struct Source : Buffer {
    std::string text;
    std::size_t next{};
    std::size_t chunk{};
    int underflowCalls{};
    int uflowCalls{};
    bool underflowThrows{};
};

int APS5_VABI Underflow(void* self) {
    auto* const source = static_cast<Source*>(static_cast<Buffer*>(self));
    ++source->underflowCalls;
    if (source->underflowThrows) ThrowGuest();
    if (source->next == source->text.size()) return Eof;
    if (source->chunk == 0) return static_cast<unsigned char>(source->text[source->next]);
    const auto size = std::min(source->chunk, source->text.size() - source->next);
    source->base.getStart = source->base.getCurrent = source->text.data() + source->next;
    source->base.getEnd = source->base.getStart + size;
    source->next += size;
    return static_cast<unsigned char>(*source->base.getCurrent);
}

int APS5_VABI Uflow(LibcxxStreambuf* self) {
    auto* const source = static_cast<Source*>(reinterpret_cast<Buffer*>(self));
    ++source->uflowCalls;
    return static_cast<unsigned char>(source->text[source->next++]);
}

const LibcxxStreambufVtable sourceVtable{.underflow = Underflow, .uflow = Uflow};

void InitSource(Source& source, const std::string& text, std::size_t chunk) {
    source.base.vtable = &sourceVtable;
    source.text = text;
    source.chunk = chunk;
}

void* InsertSource(void* stream, void* source) {
    return _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEPNS_15basic_streambufIcS2_EE_nid_postfix(stream, source);
}

void TestInsertBuffer() {
    for (const std::size_t chunk : {0u, 1u, 3u, 100u}) {
        Buffer buffer;
        InitBuffer(buffer);
        WideStream stream;
        InitStream(stream, &buffer);
        stream.ios.base.flags = UnitBuffered;
        Source source;
        InitSource(source, {'a', '\0', static_cast<char>(0xff), 'd', 'e'}, chunk);
        Require(InsertSource(&stream, &source) == &stream);
        Require(stream.ios.base.state == 0 && buffer.base.putCurrent == buffer.area + 5 && buffer.syncCalls == 1);
        Require(std::memcmp(buffer.area, source.text.data(), 5) == 0);
        Require(source.next == 5 && source.base.getCurrent == source.base.getEnd && source.uflowCalls == (chunk == 0 ? 5 : 0));
        InsertSource(&stream, &source);
        Require(stream.ios.base.state == FailBit && buffer.base.putCurrent == buffer.area + 5);
        const auto calls = source.underflowCalls;
        InsertSource(&stream, &source);
        Require(source.underflowCalls == calls);
    }

    Buffer buffer;
    InitBuffer(buffer);
    buffer.base.putEnd = buffer.area + 2;
    buffer.overflowResult = Eof;
    WideStream stream;
    InitStream(stream, &buffer);
    Source source;
    InitSource(source, "abcd", 4);
    InsertSource(&stream, &source);
    Require(stream.ios.base.state == 0 && buffer.overflowCalls == 1 && buffer.overflowValue == 'c');
    Require(source.base.getCurrent == source.text.data() + 2);
    InsertSource(&stream, &source);
    Require(stream.ios.base.state == FailBit && buffer.overflowCalls == 2 && source.base.getCurrent == source.text.data() + 2);

    stream.ios.base.state = 0;
    InsertSource(&stream, nullptr);
    Require(stream.ios.base.state == BadBit);
    stream.ios.base.state = 0;
    stream.ios.base.exceptions = BadBit;
    RequireFailure([&] { InsertSource(&stream, nullptr); });
    Require(stream.ios.base.state == BadBit);

    source.base.getCurrent = source.base.getEnd;
    source.underflowThrows = true;
    stream.ios.base.state = 0;
    InsertSource(&stream, &source);
    Require(stream.ios.base.state == FailBit);
    stream.ios.base.state = 0;
    stream.ios.base.exceptions = FailBit;
    InsertSource(&stream, &source);
    Require(stream.ios.base.state == (FailBit | BadBit));
    stream.ios.base.state = 0;
    stream.ios.base.exceptions = FailBit | BadBit;
    RequireGuestError([&] { InsertSource(&stream, &source); });
    Require(stream.ios.base.state == (FailBit | BadBit));

    source.base.vtable = nullptr;
    stream.ios.base.state = 0;
    RequireInvalid([&] { InsertSource(&stream, &source); });
    RequireInvalid([&] { InsertSource(nullptr, &source); });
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
const void* erasedVtable = nullptr;

void APS5_VABI CountErase(int event, void* stream, int index) {
    Require(event == 0 && index == 7);
    ++erased;
    erasedStream = stream;
    erasedVtable = static_cast<BasicIos*>(stream)->base.vtable;
}

void InstallErase(BasicIos& ios, void* buffer) {
    _ZNSt3__18ios_base4initEPv_nid_postfix(&ios, buffer);
    auto* const callbacks = static_cast<GuestLocale::LibcxxIosCallback*>(malloc_nid_postfix(sizeof(GuestLocale::LibcxxIosCallback)));
    auto* const indexes = static_cast<int*>(malloc_nid_postfix(sizeof(int)));
    callbacks[0] = CountErase;
    indexes[0] = 7;
    ios.base.callbacks = callbacks;
    ios.base.callbackIndexes = indexes;
    ios.base.callbackCount = 1;
    ios.base.callbackCapacity = 1;
}

void TestDestructors() {
    Buffer buffer;
    InitBuffer(buffer);
    WideStream stream;
    InitStream(stream, &buffer);
    InstallErase(stream.ios, &buffer);

    WideStream before;
    std::memcpy(&before, &stream, sizeof(stream));
    _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEED2Ev_nid_postfix(&stream, nullptr);
    Require(erased == 0 && std::memcmp(&before, &stream, sizeof(stream)) == 0);

    _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEED1Ev_nid_postfix(&stream);
    Require(erased == 1 && erasedStream == &stream.ios);
}

void TestGuestVtables() {
    const auto& baseTable = _ZTVNSt3__18ios_baseE_nid_postfix;
    const auto& iosTable = _ZTVNSt3__19basic_iosIcNS_11char_traitsIcEEEE_nid_postfix;
    const auto& ostreamTable = _ZTVNSt3__113basic_ostreamIcNS_11char_traitsIcEEEE_nid_postfix;
    const auto& ostreamVtt = _ZTTNSt3__113basic_ostreamIcNS_11char_traitsIcEEEE_nid_postfix;
    const auto& iosType = _ZTINSt3__19basic_iosIcNS_11char_traitsIcEEEE_nid_postfix;
    const auto& ostreamType = _ZTINSt3__113basic_ostreamIcNS_11char_traitsIcEEEE_nid_postfix;

    Require(baseTable.offsetToTop == 0 && baseTable.type == iosType.base);
    Require(iosTable.offsetToTop == 0 && iosTable.type == &iosType);
    Require(ostreamTable.iosOffset == 0x08 && ostreamTable.primary.offsetToTop == 0);
    Require(ostreamTable.iosVcallOffset == -0x08 && ostreamTable.secondary.offsetToTop == -0x08);
    Require(ostreamTable.primary.type == &ostreamType && ostreamTable.secondary.type == &ostreamType);
    Require(ostreamVtt[0] == &ostreamTable.primary.destructors &&
            ostreamVtt[1] == &ostreamTable.secondary.destructors);
    Require(std::strcmp(ostreamType.name, "NSt3__113basic_ostreamIcNS_11char_traitsIcEEEE") == 0 &&
            ostreamType.flags == 0 && ostreamType.baseCount == 1 &&
            ostreamType.bases[0].type == &iosType && ostreamType.bases[0].offsetFlags == -0x17fd);

    auto initialize = [&](NarrowStream& stream) {
        stream.vptr = static_cast<const std::intptr_t*>(ostreamVtt[0]);
        stream.ios.base.vtable = ostreamVtt[1];
        InstallErase(stream.ios, nullptr);
    };

    NarrowStream stream;
    initialize(stream);
    using ClassType = __cxxabiv1::__class_type_info;
    const auto* const target = reinterpret_cast<const ClassType*>(&ostreamType);
    Require(__dynamic_cast_nid_postfix(&stream.ios, reinterpret_cast<const ClassType*>(&iosType), target, -1) == &stream);
    Require(__dynamic_cast_nid_postfix(&stream.ios, reinterpret_cast<const ClassType*>(iosType.base), target, -1) == &stream);
    int expected = erased;
    ostreamTable.secondary.destructors.complete(&stream.ios);
    Require(erased == ++expected && erasedStream == &stream.ios && erasedVtable == &baseTable.destructors);

    for (bool secondary : {false, true}) {
        auto* const heapStream = std::construct_at(static_cast<NarrowStream*>(_Znwm_nid_postfix(sizeof(NarrowStream))));
        initialize(*heapStream);
        if (secondary) ostreamTable.secondary.destructors.deleting(&heapStream->ios);
        else ostreamTable.primary.destructors.deleting(heapStream);
        Require(erased == ++expected && erasedVtable == &baseTable.destructors);
    }
    for (const auto* table : {&baseTable, &iosTable}) {
        auto* const heapIos = std::construct_at(static_cast<BasicIos*>(_Znwm_nid_postfix(sizeof(BasicIos))));
        heapIos->base.vtable = &table->destructors;
        InstallErase(*heapIos, nullptr);
        table->destructors.deleting(heapIos);
        Require(erased == ++expected && erasedVtable == &baseTable.destructors);
    }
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
    TestInsertBuffer();
    TestFlush();
    TestDestructors();
    TestGuestVtables();
    TestInvalid();
    std::puts("libc++ ostream tests passed");
    return 0;
}
