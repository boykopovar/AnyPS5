#include "prx/libSceIcu/CharStringByteSinkObject.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/include/LegacyExports.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr std::int32_t Success = 0;
constexpr std::size_t StringSize = 64;
constexpr std::size_t SinkSize = 16;
constexpr std::size_t Capacity = 8;
constexpr std::size_t NeedToRelease = 12;
constexpr std::size_t StackArray = 13;
constexpr std::size_t Length = 56;
constexpr std::int32_t StackCapacity = 40;

using Slot = const void*;
using Destructor = void (APS5_VABI*)(void*);
using Constructor = void (APS5_VABI*)(void*, void*);
using AppendFunction = void (APS5_VABI*)(void*, const char*, std::int32_t);
using BufferFunction = char* (APS5_VABI*)(void*, std::int32_t, std::int32_t, char*, std::int32_t, std::int32_t*);

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "char string byte sink test failed: %s\n", what);
    std::abort();
}

void ExpectInt(std::int64_t actual, std::int64_t expected, const char* what) {
    if (actual == expected) return;
    std::fprintf(stderr, "char string byte sink test failed: %s is %lld, expected %lld\n", what, static_cast<long long>(actual),
                 static_cast<long long>(expected));
    std::abort();
}

template <typename TCall>
bool Faults(TCall call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::strstr(error.what(), " called with an input the console module faults on") != nullptr;
    }
    return false;
}

int liveAllocations = 0;
bool failAllocations = false;
std::size_t failAbove = std::numeric_limits<std::size_t>::max();
std::vector<std::size_t> requests;

void* APS5_VABI HostAllocate(const void*, std::size_t size) {
    requests.push_back(size);
    if (failAllocations || size > failAbove) return nullptr;
    ++liveAllocations;
    return std::malloc(size);
}

void* APS5_VABI HostReallocate(const void*, void* memory, std::size_t size) {
    return std::realloc(memory, size);
}

void APS5_VABI HostRelease(const void*, void* memory) {
    if (memory) --liveAllocations;
    std::free(memory);
}

void ExpectRequests(std::vector<std::size_t> expected, const char* what) {
    ExpectInt(static_cast<std::int64_t>(requests.size()), static_cast<std::int64_t>(expected.size()), what);
    for (std::size_t i = 0; i < expected.size(); ++i) ExpectInt(static_cast<std::int64_t>(requests[i]), static_cast<std::int64_t>(expected[i]), what);
    requests.clear();
}

template <typename T>
T Get(const void* object, std::size_t offset) {
    T value{};
    std::memcpy(&value, static_cast<const unsigned char*>(object) + offset, sizeof(value));
    return value;
}

template <typename T>
void Put(void* object, std::size_t offset, T value) {
    std::memcpy(static_cast<unsigned char*>(object) + offset, &value, sizeof(value));
}

template <std::size_t Size>
struct alignas(8) Memory {
    unsigned char bytes[Size + 16];

    Memory() {
        std::memset(bytes, 0xa5, sizeof(bytes));
    }

    void* get() {
        return bytes;
    }

    bool CanaryIntact() const {
        for (std::size_t i = Size; i < sizeof(bytes); ++i)
            if (bytes[i] != 0xa5) return false;
        return true;
    }
};

struct String : Memory<StringSize> {
    String() {
        Put<char*>(get(), 0, reinterpret_cast<char*>(bytes + StackArray));
        Put<std::int32_t>(get(), Capacity, StackCapacity);
        Put<std::int8_t>(get(), NeedToRelease, 0);
        bytes[StackArray] = 0;
        Put<std::int32_t>(get(), Length, 0);
    }

    ~String() {
        if (NeedsRelease()) uprv_free_nid_postfix(Data());
    }

    char* Data() const {
        return Get<char*>(bytes, 0);
    }

    std::int32_t Size() const {
        return Get<std::int32_t>(bytes, Length);
    }

    std::int32_t Room() const {
        return Get<std::int32_t>(bytes, Capacity);
    }

    bool NeedsRelease() const {
        return Get<std::int8_t>(bytes, NeedToRelease) != 0;
    }

    bool OnStack() const {
        return Data() == reinterpret_cast<const char*>(bytes + StackArray) && Room() == StackCapacity && !NeedsRelease();
    }

    std::string Text() const {
        return std::string(Data(), static_cast<std::size_t>(Size()));
    }
};

void ExpectText(const String& string, const std::string& text, const char* what) {
    ExpectInt(string.Size(), static_cast<std::int64_t>(text.size()), what);
    Expect(string.Text() == text && string.Data()[text.size()] == 0, what);
    Expect(string.CanaryIntact(), what);
}

const Constructor constructors[] = {&_ZN6icu_6818CharStringByteSinkC1EPNS_10CharStringE_nid_postfix,
                                    &_ZN6icu_6818CharStringByteSinkC2EPNS_10CharStringE_nid_postfix};

const AppendFunction Append = &_ZN6icu_6818CharStringByteSink6AppendEPKci_nid_postfix;
const BufferFunction AppendBuffer = &_ZN6icu_6818CharStringByteSink15GetAppendBufferEiiPciPi_nid_postfix;

const Slot* VtableOf(const void* object) {
    return Get<const Slot*>(object, 0);
}

struct Sink : Memory<SinkSize> {
    explicit Sink(String& string) {
        constructors[0](get(), string.get());
    }
};

std::string Digits(std::size_t count) {
    std::string text;
    for (std::size_t i = 0; i < count; ++i) text.push_back(static_cast<char>('0' + i % 10));
    return text;
}

const Slot* Constructors() {
    const Slot* table = nullptr;
    for (const auto constructor : constructors) {
        String string;
        Memory<SinkSize> sink;
        constructor(sink.get(), string.get());
        if (!table) table = VtableOf(sink.get());
        Expect(table && VtableOf(sink.get()) == table, "both constructors install the same vtable");
        Expect(Get<void*>(sink.get(), 8) == string.get(), "the constructor stores the destination");
        Expect(sink.CanaryIntact(), "the constructor writes only the 16-byte object");
        Expect(string.OnStack() && string.Size() == 0 && string.CanaryIntact(), "the constructor leaves the destination alone");

        Memory<SinkSize> empty;
        constructor(empty.get(), nullptr);
        Expect(Get<void*>(empty.get(), 8) == nullptr, "a null destination is stored without being read");
    }
    ExpectRequests({}, "the constructors allocate nothing");
    return table;
}

void Appending() {
    String string;
    Sink sink(string);
    Append(sink.get(), "abc", 3);
    ExpectText(string, "abc", "three bytes are appended");
    Append(sink.get(), "defg", -1);
    ExpectText(string, "abcdefg", "a length of -1 appends up to the terminator");
    Append(sink.get(), nullptr, 0);
    Append(sink.get(), "x", 0);
    Append(sink.get(), nullptr, 2);
    Append(sink.get(), "x", -2);
    Append(sink.get(), "", -1);
    ExpectText(string, "abcdefg", "empty, null and negative inputs append nothing");
    Expect(string.OnStack(), "short text stays in the stack array");
    ExpectRequests({}, "short text allocates nothing");

    const auto tail = Digits(33);
    Append(sink.get(), tail.data(), 33);
    ExpectText(string, "abcdefg" + tail, "41 bytes move to the heap");
    ExpectInt(string.Room(), 81, "the new capacity is the needed capacity plus the old one");
    Expect(string.NeedsRelease(), "a heap buffer is released by its owner");
    ExpectRequests({81}, "growing asks for the needed capacity plus the old one");
    Append(sink.get(), "xyz", 3);
    ExpectRequests({}, "appending within the capacity allocates nothing");
    ExpectText(string, "abcdefg" + tail + "xyz", "appending to the heap buffer");
    ExpectInt(liveAllocations, 1, "the old stack array is not freed");

    String fallback;
    Sink fallbackSink(fallback);
    const auto text = Digits(45);
    failAbove = 50;
    Append(fallbackSink.get(), text.data(), 45);
    failAbove = std::numeric_limits<std::size_t>::max();
    ExpectRequests({86, 46}, "a failed preferred allocation falls back to the needed capacity");
    ExpectInt(fallback.Room(), 46, "the fallback capacity");
    ExpectText(fallback, text, "the fallback buffer holds the text");

    String failed;
    Sink failedSink(failed);
    Append(failedSink.get(), "ab", 2);
    failAllocations = true;
    Append(failedSink.get(), text.data(), 45);
    failAllocations = false;
    ExpectRequests({88, 48}, "a failing allocator is asked twice");
    ExpectText(failed, "ab", "a failed allocation appends nothing and is ignored");
    Expect(failed.OnStack(), "a failed allocation keeps the stack array");
}

void AppendingInPlace() {
    String string;
    Sink sink(string);
    Append(sink.get(), "abc", 3);
    std::int32_t capacity = 99;
    char scratch[64];
    char* buffer = AppendBuffer(sink.get(), 10, 0, scratch, sizeof(scratch), &capacity);
    Expect(buffer == string.Data() + 3, "the append buffer starts at the end of the text");
    ExpectInt(capacity, 36, "the append buffer keeps one byte for the terminator");
    std::memcpy(buffer, "XYZ", 3);
    Append(sink.get(), buffer, 3);
    ExpectText(string, "abcXYZ", "bytes written into the append buffer are kept");
    Append(sink.get(), string.Data() + 6, 34);
    ExpectInt(string.Size(), 6, "an in-place append that reaches the last byte is ignored");
    const auto fill = Digits(33);
    std::memcpy(string.Data() + 6, fill.data(), fill.size());
    Append(sink.get(), string.Data() + 6, 33);
    ExpectText(string, "abcXYZ" + fill, "an in-place append that leaves room for the terminator");
    Expect(string.OnStack(), "in-place appends never reallocate");
    ExpectRequests({}, "in-place appends allocate nothing");
}

void AppendingToItself() {
    const auto digits = Digits(30);
    String local;
    Sink localSink(local);
    Append(localSink.get(), digits.data(), 10);
    Append(localSink.get(), local.Data() + 2, 5);
    ExpectText(local, digits.substr(0, 10) + digits.substr(2, 5), "a part of the text that fits is appended in place");
    ExpectRequests({}, "a part that fits allocates nothing");

    String stack;
    Sink stackSink(stack);
    Append(stackSink.get(), digits.data(), 30);
    Append(stackSink.get(), stack.Data() + 5, 20);
    ExpectText(stack, digits + digits.substr(5, 20), "a short part of the stack text is copied before the buffer grows");
    ExpectRequests({91}, "a copy shorter than 40 bytes stays on the stack");

    const auto fifty = Digits(50);
    String heap;
    Sink heapSink(heap);
    Append(heapSink.get(), fifty.data(), 50);
    ExpectRequests({91}, "fifty bytes");
    Append(heapSink.get(), heap.Data() + 1, 45);
    ExpectText(heap, fifty + fifty.substr(1, 45), "a long part of the heap text is copied before the buffer grows");
    ExpectRequests({86, 187}, "the copy takes its own block, then the buffer grows");
    ExpectInt(liveAllocations, 2, "the copy is freed");

    failAllocations = true;
    Append(heapSink.get(), heap.Data(), 92);
    failAllocations = false;
    ExpectRequests({133, 93}, "a failed copy is asked twice");
    ExpectText(heap, fifty + fifty.substr(1, 45), "a failed copy appends nothing");
}

void AppendBuffers() {
    char scratch[64];
    std::int32_t capacity = 99;
    Expect(AppendBuffer(nullptr, 0, 0, scratch, 64, &capacity) == nullptr, "a minimum capacity below 1 returns null");
    ExpectInt(capacity, 0, "a minimum capacity below 1");
    capacity = 99;
    Expect(AppendBuffer(nullptr, 5, 0, scratch, 4, &capacity) == nullptr, "a scratch buffer below the minimum returns null");
    ExpectInt(capacity, 0, "a scratch buffer below the minimum");

    String grown;
    Sink grownSink(grown);
    Append(grownSink.get(), "abc", 3);
    char* buffer = AppendBuffer(grownSink.get(), 50, 0, scratch, 64, &capacity);
    ExpectRequests({54}, "a hint below the minimum asks for the minimum");
    Expect(buffer == grown.Data() + 3 && !grown.OnStack(), "the buffer grows for the minimum");
    ExpectInt(capacity, 50, "the grown append capacity");
    ExpectText(grown, "abc", "growing keeps the text and its terminator");

    String hinted;
    Sink hintedSink(hinted);
    Append(hintedSink.get(), "abc", 3);
    buffer = AppendBuffer(hintedSink.get(), 50, 100, scratch, 64, &capacity);
    ExpectRequests({104}, "the hint sets the preferred capacity");
    Expect(buffer == hinted.Data() + 3, "the hinted buffer");
    ExpectInt(capacity, 100, "the hinted append capacity");

    String failed;
    Sink failedSink(failed);
    failAllocations = true;
    buffer = AppendBuffer(failedSink.get(), 50, 0, scratch, 64, &capacity);
    failAllocations = false;
    ExpectRequests({51}, "a failed buffer");
    Expect(buffer == scratch, "a failed allocation returns the scratch buffer");
    ExpectInt(capacity, 64, "a failed allocation reports the scratch capacity");
    Expect(failed.OnStack(), "a failed allocation keeps the stack array");
}

const char* recordedSink = nullptr;
std::string recorded;

void APS5_VABI RecordAppend(void* sink, const char* bytes, std::int32_t length) {
    recordedSink = static_cast<const char*>(sink);
    recorded.assign(bytes, static_cast<std::size_t>(length));
}

void TwoBytes() {
    String string;
    Sink sink(string);
    _ZN6icu_6812ByteSinkUtil14appendTwoBytesEiRNS_8ByteSinkE_nid_postfix(0xe9, sink.get());
    _ZN6icu_6812ByteSinkUtil14appendTwoBytesEiRNS_8ByteSinkE_nid_postfix(0x7ff, sink.get());
    _ZN6icu_6812ByteSinkUtil14appendTwoBytesEiRNS_8ByteSinkE_nid_postfix(0x80, sink.get());
    ExpectText(string, "\xc3\xa9\xdf\xbf\xc2\x80", "appendTwoBytes writes the UTF-8 lead and trail bytes through Append");

    const Slot slots[] = {nullptr, nullptr, reinterpret_cast<Slot>(&RecordAppend), nullptr, nullptr};
    alignas(8) unsigned char guestSink[8];
    Put<const Slot*>(guestSink, 0, slots);
    _ZN6icu_6812ByteSinkUtil14appendTwoBytesEiRNS_8ByteSinkE_nid_postfix(0x3b1, guestSink);
    Expect(recordedSink == reinterpret_cast<const char*>(guestSink), "the guest sink's own Append is called");
    Expect(recorded == "\xce\xb1", "the guest sink gets two bytes");
    Expect(Faults([] { _ZN6icu_6812ByteSinkUtil14appendTwoBytesEiRNS_8ByteSinkE_nid_postfix(0xe9, nullptr); }), "a null sink faults");
}

void Vtable(const Slot* table) {
    Expect(table[-1] == nullptr && reinterpret_cast<std::ptrdiff_t>(table[-2]) == 0, "the vtable has no RTTI record and no offset to top");
    for (int i = 0; i < 5; ++i)
        for (int j = i + 1; j < 5; ++j) Expect(table[i] != table[j], "the five virtual slots are distinct members");
#ifndef _WIN32
    Expect(table[0] == reinterpret_cast<Slot>(&_ZN6icu_6818CharStringByteSinkD1Ev_nid_postfix), "slot 0 is the complete destructor");
    Expect(table[1] == reinterpret_cast<Slot>(&_ZN6icu_6818CharStringByteSinkD0Ev_nid_postfix), "slot 1 is the deleting destructor");
    Expect(table[2] == reinterpret_cast<Slot>(Append), "slot 2 is Append");
    Expect(table[3] == reinterpret_cast<Slot>(AppendBuffer), "slot 3 is GetAppendBuffer");
    Expect(table[4] == reinterpret_cast<Slot>(&_ZN6icu_688ByteSink5FlushEv_nid_postfix), "slot 4 is ByteSink::Flush");
#endif

    String string;
    Sink sink(string);
    reinterpret_cast<AppendFunction>(const_cast<void*>(table[2]))(sink.get(), "slot", 4);
    ExpectText(string, "slot", "Append through the vtable");
    std::int32_t capacity = 0;
    char scratch[8];
    char* buffer = reinterpret_cast<BufferFunction>(const_cast<void*>(table[3]))(sink.get(), 2, 0, scratch, 8, &capacity);
    Expect(buffer == string.Data() + 4 && capacity == 35, "GetAppendBuffer through the vtable");

    Memory<SinkSize> before;
    std::memcpy(before.bytes, sink.bytes, sizeof(sink.bytes));
    reinterpret_cast<Destructor>(const_cast<void*>(table[0]))(sink.get());
    _ZN6icu_6818CharStringByteSinkD2Ev_nid_postfix(sink.get());
    Expect(std::memcmp(before.bytes, sink.bytes, sizeof(sink.bytes)) == 0, "the complete and base destructors change nothing");
    ExpectText(string, "slot", "the destructors leave the destination alone");

    void* heap = uprv_malloc_nid_postfix(SinkSize);
    _ZN6icu_6818CharStringByteSinkC2EPNS_10CharStringE_nid_postfix(heap, string.get());
    ExpectInt(liveAllocations, 1, "a sink from uprv_malloc");
    reinterpret_cast<Destructor>(const_cast<void*>(VtableOf(heap)[1]))(heap);
    ExpectInt(liveAllocations, 0, "the deleting destructor frees the sink");
    ExpectText(string, "slot", "deleting the sink leaves the destination alone");
    requests.clear();
}

void Faulting() {
    String string;
    Memory<SinkSize> empty;
    _ZN6icu_6818CharStringByteSinkC1EPNS_10CharStringE_nid_postfix(empty.get(), nullptr);
    Expect(Faults([] { _ZN6icu_6818CharStringByteSinkC1EPNS_10CharStringE_nid_postfix(nullptr, nullptr); }), "a null sink faults");
    Expect(Faults([] { Append(nullptr, "a", 0); }), "Append reads the destination of a null sink");
    Append(empty.get(), "a", 0);
    Expect(Faults([&] { Append(empty.get(), "a", 1); }), "appending to a null destination faults");
    Sink sink(string);
    const auto* unreadable = reinterpret_cast<const char*>(std::uintptr_t{0x10});
    Expect(Faults([&] { Append(sink.get(), unreadable, 3); }), "unreadable bytes fault");
    Expect(Faults([&] { Append(sink.get(), unreadable, -1); }), "an unreadable terminated string faults");
    ExpectText(string, "", "a faulting append leaves the text alone");
    char scratch[8];
    std::int32_t capacity = 0;
    Expect(Faults([&] { AppendBuffer(nullptr, 2, 0, scratch, 8, &capacity); }), "GetAppendBuffer reads the destination of a null sink");
    Expect(Faults([&] { AppendBuffer(sink.get(), 2, 0, scratch, 8, nullptr); }), "a null result capacity faults");
    Expect(Faults([&] { AppendBuffer(sink.get(), 0, 0, scratch, 8, nullptr); }), "a null result capacity faults for a bad minimum");
    const auto digits = Digits(30);
    Append(sink.get(), digits.data(), 30);
    Expect(Faults([&] { Append(sink.get(), string.Data() + 5, std::numeric_limits<std::int32_t>::max()); }),
           "a self copy of INT32_MAX bytes overflows the 40-byte temporary");
    ExpectText(string, digits, "the overflowing self copy appends nothing");
    _ZN6icu_6818CharStringByteSinkD1Ev_nid_postfix(nullptr);
    _ZN6icu_6818CharStringByteSinkD0Ev_nid_postfix(nullptr);
    requests.clear();
}

}

int main() {
    std::int32_t status = Success;
    u_setMemoryFunctions_nid_postfix(nullptr, HostAllocate, HostReallocate, HostRelease, &status);
    Expect(status == Success, "u_setMemoryFunctions");
    const Slot* table = Constructors();
    Appending();
    AppendingInPlace();
    AppendingToItself();
    AppendBuffers();
    TwoBytes();
    Vtable(table);
    Faulting();
    ExpectInt(liveAllocations, 0, "every block from uprv_malloc is released");
    std::puts("guest ICU CharStringByteSink tests passed");
}
