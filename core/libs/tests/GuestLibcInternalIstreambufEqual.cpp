#include "prx/libSceLibcInternal/include/TimeGetFields.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "libc internal istreambuf_iterator equal: %s\n", message);
    std::exit(1);
}

template<typename TCall>
bool ThrowsInvalidArgument(TCall&& call) {
    try {
        call();
        return false;
    } catch (const std::invalid_argument&) {
        return true;
    }
}

unsigned char* ReadOnlyPage() {
#ifdef _WIN32
    auto* page = static_cast<unsigned char*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(page != nullptr, "read-only page allocation");
    std::memset(page, 0, 4096);
    DWORD previous = 0;
    Require(VirtualProtect(page, 4096, PAGE_READONLY, &previous) != 0, "read-only page protection");
#else
    void* mapped = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    Require(mapped != MAP_FAILED, "read-only page mapping");
    auto* page = static_cast<unsigned char*>(mapped);
    std::memset(page, 0, 4096);
    Require(mprotect(page, 4096, PROT_READ) == 0, "read-only page protection");
#endif
    return page;
}

unsigned char* ReadOnlyPageWith(const void* data, std::size_t bytes) {
#ifdef _WIN32
    auto* page = static_cast<unsigned char*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(page != nullptr, "read-only page allocation");
    std::memcpy(page, data, bytes);
    DWORD previous = 0;
    Require(VirtualProtect(page, 4096, PAGE_READONLY, &previous) != 0, "read-only page protection");
#else
    void* mapped = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    Require(mapped != MAP_FAILED, "read-only page mapping");
    auto* page = static_cast<unsigned char*>(mapped);
    std::memcpy(page, data, bytes);
    Require(mprotect(page, 4096, PROT_READ) == 0, "read-only page protection");
#endif
    return page;
}

void UnmapPage(unsigned char* page) {
#ifdef _WIN32
    Require(VirtualFree(page, 0, MEM_RELEASE) != 0, "read-only page release");
#else
    Require(munmap(page, 4096) == 0, "read-only page release");
#endif
}

class TailUnmappedPages {
public:
    TailUnmappedPages(const void* data, std::size_t bytes, std::size_t readable) : readableSize(readable) {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        memory = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(memory != nullptr, "partial page allocation");
        std::memcpy(memory + pageSize - readable, data, bytes);
        DWORD previous = 0;
        Require(VirtualProtect(memory + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0, "tail page protection");
#else
        const long size = sysconf(_SC_PAGESIZE);
        Require(size > 0, "host page size is available");
        pageSize = static_cast<std::size_t>(size);
        void* mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED, "partial page allocation");
        memory = static_cast<unsigned char*>(mapped);
        std::memcpy(memory + pageSize - readable, data, bytes);
        Require(mprotect(memory + pageSize, pageSize, PROT_NONE) == 0, "tail page protection");
#endif
    }

    ~TailUnmappedPages() {
#ifdef _WIN32
        VirtualFree(memory, 0, MEM_RELEASE);
#else
        munmap(memory, pageSize * 2);
#endif
    }

    TailUnmappedPages(const TailUnmappedPages&) = delete;
    TailUnmappedPages& operator=(const TailUnmappedPages&) = delete;

    unsigned char* At() { return memory + pageSize - readableSize; }

private:
    unsigned char* memory = nullptr;
    std::size_t pageSize = 0;
    std::size_t readableSize = 0;
};

template<typename TChar>
struct FakeStreambuf {
    GuestLocale::Streambuf buffer{};
    char* next = nullptr;
    char* end = nullptr;
    std::basic_string<TChar> storage;
    std::size_t index = 0;
    int underflows = 0;
    int uflows = 0;
    GuestLocale::InputIterator* leftToObserve = nullptr;
    GuestLocale::InputIterator* rightIterator = nullptr;

    void Setup(std::basic_string<TChar> text, bool buffered);
    GuestLocale::InputIterator Begin() {
        return GuestLocale::InputIterator{{reinterpret_cast<std::uint64_t>(&buffer), 0}};
    }
};

template<typename TChar>
int ElementValue(TChar element) {
    if constexpr (sizeof(TChar) == 1) {
        return static_cast<unsigned char>(element);
    } else {
        return static_cast<std::uint16_t>(element);
    }
}

template<typename TChar>
int APS5_VABI FakeUnderflow(GuestLocale::Streambuf* self) {
    auto* stream = reinterpret_cast<FakeStreambuf<TChar>*>(self);
    ++stream->underflows;
    if (stream->rightIterator != nullptr) {
        stream->rightIterator->words[0] = 0;
        stream->rightIterator->words[1] = 0;
    }
    if (stream->leftToObserve != nullptr && stream->leftToObserve->words[0] == 0) return -1;
    return stream->index < stream->storage.size() ? ElementValue(stream->storage[stream->index]) : -1;
}

template<typename TChar>
int APS5_VABI FakeUflow(GuestLocale::Streambuf* self) {
    auto* stream = reinterpret_cast<FakeStreambuf<TChar>*>(self);
    ++stream->uflows;
    return stream->index < stream->storage.size() ? ElementValue(stream->storage[stream->index++]) : -1;
}

template<typename TChar>
const std::array<std::uintptr_t, 9>& FakeVtable() {
    static const std::array<std::uintptr_t, 9> slots = [] {
        std::array<std::uintptr_t, 9> table{};
        table[7] = reinterpret_cast<std::uintptr_t>(&FakeUnderflow<TChar>);
        table[8] = reinterpret_cast<std::uintptr_t>(&FakeUflow<TChar>);
        return table;
    }();
    return slots;
}

template<typename TChar>
void FakeStreambuf<TChar>::Setup(std::basic_string<TChar> text, bool buffered) {
    storage = std::move(text);
    buffer = {};
    buffer.vtable = reinterpret_cast<const GuestLocale::StreambufVtable*>(FakeVtable<TChar>().data());
    if (buffered && !storage.empty()) {
        next = reinterpret_cast<char*>(storage.data());
        end = next + storage.size() * sizeof(TChar);
        index = storage.size();
        buffer.reserved[6] = &next;
        buffer.reservedCounts[2] = &end;
    }
}

bool Got(const GuestLocale::InputIterator& it) {
    return (it.words[1] & 0xffu) != 0;
}

using EqualFunction = bool (APS5_VABI*)(GuestLocale::InputIterator*, GuestLocale::InputIterator*);

template<typename TChar>
void CheckEqual(EqualFunction equal, const std::basic_string<TChar>& text) {
    {
        GuestLocale::InputIterator endA{};
        GuestLocale::InputIterator endB{};
        Require(equal(&endA, &endB), "two end-of-stream iterators are equal");
    }
    for (const bool buffered : {false, true}) {
        FakeStreambuf<TChar> stream;
        stream.Setup(text, buffered);
        GuestLocale::InputIterator first = stream.Begin();
        GuestLocale::InputIterator last{};
        Require(!equal(&first, &last), "an iterator with input left differs from end-of-stream");
        Require(!equal(&last, &first), "end-of-stream differs from an iterator with input left");
        Require(first.words[0] == reinterpret_cast<std::uint64_t>(&stream.buffer) && Got(first), "the peeked element is kept");
        Require(stream.underflows == (buffered ? 0 : 1) && stream.uflows == 0, "equal peeks without consuming");
        Require(!equal(&first, &last) && stream.underflows == (buffered ? 0 : 1), "a peeked iterator is not read again");
    }
    {
        FakeStreambuf<TChar> stream;
        stream.Setup(text, false);
        GuestLocale::InputIterator iterator = stream.Begin();
        Require(equal(&iterator, &iterator), "an iterator equals itself");
        Require(stream.underflows == 1 && stream.uflows == 0, "equal(&it, &it) peeks an unbuffered iterator once");
        Require(Got(iterator) && iterator.words[0] == reinterpret_cast<std::uint64_t>(&stream.buffer),
            "the iterator compared with itself keeps its peeked element");
    }
    {
        FakeStreambuf<TChar> leftStream;
        leftStream.Setup({}, false);
        FakeStreambuf<TChar> rightStream;
        rightStream.Setup(text, false);
        GuestLocale::InputIterator left = leftStream.Begin();
        rightStream.leftToObserve = &left;
        GuestLocale::InputIterator right = rightStream.Begin();
        Require(equal(&left, &right), "a right underflow callback sees the left iterator's cleared buffer");
        Require(rightStream.underflows == 1 && left.words[0] == 0,
            "the left peek clears the live iterator before the right callback");
    }
    {
        FakeStreambuf<TChar> leftStream;
        leftStream.Setup(text, true);
        FakeStreambuf<TChar> rightStream;
        rightStream.Setup(text, true);
        GuestLocale::InputIterator left = leftStream.Begin();
        GuestLocale::InputIterator right = rightStream.Begin();
        Require(equal(&left, &left) && equal(&right, &right), "peek both iterators for the read-only case");
        unsigned char* page = ReadOnlyPageWith(&right, sizeof(right));
        auto* frozenRight = reinterpret_cast<GuestLocale::InputIterator*>(page);
        Require(equal(&left, frozenRight), "a readable, cached iterator in a read-only page compares without writing it");
        Require(std::memcmp(page, &right, sizeof(right)) == 0, "the cached read-only iterator is not written");
        UnmapPage(page);
    }
    {
        GuestLocale::InputIterator bad{};
        bad.words[0] = std::uintptr_t{0x10};
        GuestLocale::InputIterator endIterator{};
        Require(ThrowsInvalidArgument([&] { equal(&bad, &endIterator); }),
            "an uncached iterator with an unreadable streambuf throws std::invalid_argument");
        GuestLocale::InputIterator cached{};
        cached.words[0] = std::uintptr_t{0x10};
        cached.words[1] = 1;
        GuestLocale::InputIterator endCached{};
        Require(!equal(&cached, &endCached), "a cached iterator with an unreadable buffer compares without dereferencing it");
    }
    {
        FakeStreambuf<TChar> stream;
        stream.Setup(text, true);
        GuestLocale::InputIterator iterator = stream.Begin();
        stream.buffer.reserved[6] = reinterpret_cast<void*>(std::uintptr_t{0x10});
        GuestLocale::InputIterator endIterator{};
        Require(ThrowsInvalidArgument([&] { equal(&iterator, &endIterator); }),
            "an unreadable get-area pointer throws std::invalid_argument");
    }
    {
        FakeStreambuf<TChar> leftStream;
        leftStream.Setup({}, false);
        FakeStreambuf<TChar> rightStream;
        rightStream.Setup(text, false);
        GuestLocale::InputIterator left = leftStream.Begin();
        GuestLocale::InputIterator right = rightStream.Begin();
        leftStream.rightIterator = &right;
        Require(equal(&left, &right), "a left callback that clears the right iterator is observed");
        Require(right.words[0] == 0 && right.words[1] == 0, "the right iterator keeps the state the left callback wrote");
    }
    {
        GuestLocale::Streambuf buffer{};
        TailUnmappedPages pages(&buffer, sizeof(buffer), offsetof(GuestLocale::Streambuf, putEnd));
        auto* straddling = reinterpret_cast<GuestLocale::Streambuf*>(pages.At());
        GuestLocale::InputIterator iterator{};
        iterator.words[0] = reinterpret_cast<std::uint64_t>(straddling);
        GuestLocale::InputIterator endIterator{};
        Require(equal(&iterator, &endIterator), "a streambuf whose put area is unreadable is still peeked through its get area");
    }
    {
        FakeStreambuf<TChar> stream;
        stream.Setup(text, false);
        stream.buffer.reserved[6] = nullptr;
        stream.buffer.reservedCounts[2] = reinterpret_cast<void*>(std::uintptr_t{0x10});
        GuestLocale::InputIterator iterator = stream.Begin();
        GuestLocale::InputIterator endIterator{};
        Require(!equal(&iterator, &endIterator), "an unreadable get-end pointer is not read when there is no get-next position");
        Require(stream.underflows == 1, "the peek goes to underflow when there is no get-next position");
    }
    {
        FakeStreambuf<TChar> stream;
        stream.Setup({}, false);
        GuestLocale::InputIterator first = stream.Begin();
        GuestLocale::InputIterator last{};
        Require(equal(&first, &last), "an iterator whose buffer is at end-of-file equals end-of-stream");
        Require(first.words[0] == 0 && stream.underflows == 1 && stream.uflows == 0, "end-of-file clears the buffer pointer");
    }
    {
        FakeStreambuf<TChar> left;
        FakeStreambuf<TChar> right;
        left.Setup(text, false);
        right.Setup(text, true);
        GuestLocale::InputIterator a = left.Begin();
        GuestLocale::InputIterator b = right.Begin();
        Require(equal(&a, &b), "two iterators with input left are equal whatever their buffers");
    }
    {
        GuestLocale::InputIterator valid{};
        Require(ThrowsInvalidArgument([&] { equal(nullptr, &valid); }) && ThrowsInvalidArgument([&] { equal(&valid, nullptr); }), "a null iterator throws std::invalid_argument");
        Require(ThrowsInvalidArgument([&] { equal(reinterpret_cast<GuestLocale::InputIterator*>(std::uintptr_t{0x10}), &valid); }) &&
            ThrowsInvalidArgument([&] { equal(&valid, reinterpret_cast<GuestLocale::InputIterator*>(std::uintptr_t{0x10})); }),
            "an unreadable iterator throws std::invalid_argument");
        unsigned char* page = ReadOnlyPage();
        auto* readOnly = reinterpret_cast<GuestLocale::InputIterator*>(page);
        Require(ThrowsInvalidArgument([&] { equal(readOnly, &valid); }) && page[0] == 0 && page[8] == 0,
            "a read-only iterator throws std::invalid_argument without writing the iterator back");
        UnmapPage(page);
    }
}

} // namespace

int main() {
    CheckEqual<char>(&_ZNKSt19istreambuf_iteratorIcSt11char_traitsIcEE5equalERKS2__nid_postfix, "x");
    CheckEqual<char16_t>(&_ZNKSt19istreambuf_iteratorIwSt11char_traitsIwEE5equalERKS2__nid_postfix, u"\x263a");
    return 0;
}
