#include "prx/libSceNKWebKitRequirements/libSceNKWebKitRequirements.hpp"
#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

using NKWebKitRequirements::GuestZStream;

namespace {

constexpr int Z_OK = 0;
constexpr int Z_STREAM_END = 1;
constexpr int Z_STREAM_ERROR = -2;
constexpr int Z_DATA_ERROR = -3;
constexpr int Z_MEM_ERROR = -4;
constexpr int Z_BUF_ERROR = -5;
constexpr int Z_VERSION_ERROR = -6;
constexpr int Z_NO_FLUSH = 0;
constexpr int Z_FINISH = 4;
constexpr int Z_DEFLATED = 8;
constexpr int STREAM_SIZE = static_cast<int>(sizeof(GuestZStream));

void Require(bool value, const char* message) {
    if (value) return;
    std::fprintf(stderr, "WebKit zlib assertion failed: %s\n", message);
    std::abort();
}

struct Allocations {
    int allocated;
    int freed;
};

void* APS5_VABI CountingAlloc(void* opaque, std::uint32_t items, std::uint32_t size) {
    ++static_cast<Allocations*>(opaque)->allocated;
    return std::calloc(items, size);
}

void APS5_VABI CountingFree(void* opaque, void* address) {
    ++static_cast<Allocations*>(opaque)->freed;
    std::free(address);
}

struct FaultyAllocations {
    int allocated;
    int freed;
    int live;
    int failOnCall;
    int calls;
    bool opaqueMismatch;
    void* expectedOpaque;
};

void* APS5_VABI FaultyAlloc(void* opaque, std::uint32_t items, std::uint32_t size) {
    auto* state = static_cast<FaultyAllocations*>(opaque);
    if (!state || opaque != state->expectedOpaque) {
        if (state) state->opaqueMismatch = true;
        return nullptr;
    }
    ++state->calls;
    if (state->calls == state->failOnCall) return nullptr;
    void* ptr = std::calloc(items, size);
    if (ptr) {
        ++state->allocated;
        ++state->live;
    }
    return ptr;
}

void APS5_VABI FaultyFree(void* opaque, void* address) {
    auto* state = static_cast<FaultyAllocations*>(opaque);
    if (!state || opaque != state->expectedOpaque) {
        if (state) state->opaqueMismatch = true;
        return;
    }
    if (address) {
        ++state->freed;
        --state->live;
    }
    std::free(address);
}

std::vector<std::uint8_t> Sample() {
    std::vector<std::uint8_t> data;
    for (int index = 0; index < 20000; ++index) data.push_back(static_cast<std::uint8_t>((index * 7 + index / 13) % 61 + 32));
    return data;
}

std::uint32_t Adler32(const std::vector<std::uint8_t>& data) {
    std::uint32_t low = 1;
    std::uint32_t high = 0;
    for (const auto value : data) {
        low = (low + value) % 65521;
        high = (high + low) % 65521;
    }
    return (high << 16) | low;
}

std::vector<std::uint8_t> Compress(GuestZStream& stream, const std::vector<std::uint8_t>& input, std::uint32_t chunk) {
    std::vector<std::uint8_t> output;
    std::vector<std::uint8_t> buffer(chunk);
    stream.next_in = input.data();
    stream.avail_in = static_cast<std::uint32_t>(input.size());
    int result = Z_OK;
    while (result == Z_OK) {
        stream.next_out = buffer.data();
        stream.avail_out = chunk;
        result = deflate_nid_postfix(&stream, Z_FINISH);
        Require(result == Z_OK || result == Z_STREAM_END, "deflate progresses");
        output.insert(output.end(), buffer.data(), buffer.data() + (chunk - stream.avail_out));
    }
    return output;
}

std::vector<std::uint8_t> Decompress(GuestZStream& stream, const std::vector<std::uint8_t>& input, std::uint32_t chunk) {
    std::vector<std::uint8_t> output;
    std::vector<std::uint8_t> buffer(chunk);
    std::size_t offset = 0;
    int result = Z_OK;
    while (result == Z_OK) {
        if (stream.avail_in == 0 && offset < input.size()) {
            stream.next_in = input.data() + offset;
            stream.avail_in = static_cast<std::uint32_t>(std::min<std::size_t>(chunk, input.size() - offset));
            offset += stream.avail_in;
        }
        stream.next_out = buffer.data();
        stream.avail_out = chunk;
        result = inflate_nid_postfix(&stream, Z_NO_FLUSH);
        Require(result == Z_OK || result == Z_STREAM_END, "inflate progresses");
        output.insert(output.end(), buffer.data(), buffer.data() + (chunk - stream.avail_out));
    }
    return output;
}

void RoundTrip(int windowBits, std::uint32_t chunk) {
    const auto data = Sample();
    Allocations counts{};
    GuestZStream deflater{};
    deflater.zalloc = CountingAlloc;
    deflater.zfree = CountingFree;
    deflater.opaque = &counts;
    Require(deflateInit2__nid_postfix(&deflater, 6, Z_DEFLATED, windowBits, 8, 0, "1.3.1", STREAM_SIZE) == Z_OK, "deflate init");
    Require(deflater.state != nullptr && counts.allocated > 0, "deflate allocates through the guest allocator");
    Require(deflater.total_in == 0 && deflater.total_out == 0, "deflate init clears totals");
    const auto compressed = Compress(deflater, data, chunk);
    Require(deflater.total_in == data.size() && deflater.total_out == compressed.size(), "deflate totals");
    if (windowBits > 0 && windowBits < 16) Require(deflater.adler == Adler32(data), "deflate adler");
    Require(compressed.size() <= deflateBound_nid_postfix(nullptr, data.size()), "conservative bound holds");

    Require(deflateReset_nid_postfix(&deflater) == Z_OK, "deflate reset");
    Require(deflater.total_in == 0 && deflater.total_out == 0, "deflate reset clears totals");
    Require(Compress(deflater, data, chunk) == compressed, "deflate after reset is identical");
    Require(deflateEnd_nid_postfix(&deflater) == Z_OK, "deflate end");
    Require(deflater.state == nullptr, "deflate end clears state");
    Require(counts.allocated == counts.freed, "deflate frees everything it allocated");
    Require(deflateEnd_nid_postfix(&deflater) == Z_STREAM_ERROR, "second deflate end");

    GuestZStream inflater{};
    Require(inflateInit2__nid_postfix(&inflater, windowBits, "1.2.11", STREAM_SIZE) == Z_OK, "inflate init");
    Require(inflater.zalloc != nullptr && inflater.zfree != nullptr && inflater.opaque == nullptr, "inflate fills default allocators");
    Require(Decompress(inflater, compressed, chunk) == data, "inflate restores data");
    Require(inflater.total_in == compressed.size() && inflater.total_out == data.size(), "inflate totals");
    Require(inflateReset_nid_postfix(&inflater) == Z_OK, "inflate reset");
    Require(inflater.total_in == 0 && inflater.total_out == 0, "inflate reset clears totals");
    Require(Decompress(inflater, compressed, chunk) == data, "inflate after reset");
    Require(inflateEnd_nid_postfix(&inflater) == Z_OK && inflater.state == nullptr, "inflate end");
}

void Errors() {
    GuestZStream stream{};
    Require(deflateInit2__nid_postfix(&stream, 6, Z_DEFLATED, 15, 8, 0, nullptr, STREAM_SIZE) == Z_VERSION_ERROR, "null version");
    Require(deflateInit2__nid_postfix(&stream, 6, Z_DEFLATED, 15, 8, 0, "2.0", STREAM_SIZE) == Z_VERSION_ERROR, "major version");
    Require(inflateInit2__nid_postfix(&stream, 15, "1.3.1", STREAM_SIZE - 8) == Z_VERSION_ERROR, "stream size");
    Require(stream.zalloc == nullptr && stream.state == nullptr, "version errors leave the stream");
    Require(inflateInit2__nid_postfix(nullptr, 15, "1.3.1", STREAM_SIZE) == Z_STREAM_ERROR, "null inflate stream");
    Require(deflate_nid_postfix(nullptr, Z_FINISH) == Z_STREAM_ERROR, "null deflate stream");
    Require(inflate_nid_postfix(&stream, Z_FINISH) == Z_STREAM_ERROR, "uninitialized inflate");

    Require(inflateInit2__nid_postfix(&stream, 20, "1.3.1", STREAM_SIZE) == Z_STREAM_ERROR, "invalid wrapped window");
    Require(deflateInit2__nid_postfix(&stream, 6, Z_DEFLATED, 24, 8, 0, "1.3.1", STREAM_SIZE) == Z_STREAM_ERROR, "gzip window 8");
    stream = GuestZStream{};

    int sentinel = 0;
    stream.state = &sentinel;
    Require(deflateInit2__nid_postfix(&stream, 10, Z_DEFLATED, 15, 8, 0, "1.3.1", STREAM_SIZE) == Z_STREAM_ERROR, "bad level");
    Require(stream.state == &sentinel, "rejected deflate parameters leave state");
    Require(inflateInit2__nid_postfix(&stream, 7, "1.3.1", STREAM_SIZE) == Z_STREAM_ERROR, "bad window");
    Require(stream.state == nullptr, "rejected inflate window clears state");

    GuestZStream deflater{};
    Require(deflateInit2__nid_postfix(&deflater, 6, Z_DEFLATED, 15, 8, 0, "1.3.1", STREAM_SIZE) == Z_OK, "deflate init");
    Require(deflate_nid_postfix(&deflater, 6) == Z_STREAM_ERROR, "bad flush");
    Require(inflate_nid_postfix(&deflater, Z_NO_FLUSH) == Z_STREAM_ERROR, "deflate stream passed to inflate");
    GuestZStream copy = deflater;
    Require(deflate_nid_postfix(&copy, Z_FINISH) == Z_STREAM_ERROR, "copied stream");
    Require(deflateBound_nid_postfix(&deflater, 1000) == 1013, "default parameter bound");
    Require(deflateBound_nid_postfix(nullptr, 1000) == 1151, "conservative bound");
    Require(deflateBound_nid_postfix(nullptr, ~0ULL) == ~0ULL, "saturated bound");
    auto saved = deflater.zfree;
    deflater.zfree = nullptr;
    Require(deflate_nid_postfix(&deflater, Z_FINISH) == Z_STREAM_ERROR, "missing free function");
    deflater.zfree = saved;
    Require(deflateEnd_nid_postfix(&deflater) == Z_OK, "deflate end");

    GuestZStream inflater{};
    Require(inflateInit2__nid_postfix(&inflater, 15, "1.3.1", STREAM_SIZE) == Z_OK, "inflate init");
    const std::uint8_t corrupt[] = {0x78, 0x9c, 0xff, 0xff};
    std::uint8_t out[64];
    inflater.next_in = corrupt;
    inflater.avail_in = sizeof(corrupt);
    inflater.next_out = out;
    inflater.avail_out = sizeof(out);
    Require(inflate_nid_postfix(&inflater, Z_NO_FLUSH) == Z_DATA_ERROR && inflater.msg != nullptr, "corrupt data");
    Require(inflateEnd_nid_postfix(&inflater) == Z_OK, "inflate end after error");
}

void StaleChecksum() {
    GuestZStream deflater{};
    deflater.adler = 0x100000001ULL;
    Require(deflateInit2__nid_postfix(&deflater, 6, Z_DEFLATED, 15, 8, 0, "1.3.1", STREAM_SIZE) == Z_OK, "deflate init over a stale checksum");
    Require(deflater.adler == 1, "deflate init replaces every checksum bit");
    Require(deflateEnd_nid_postfix(&deflater) == Z_OK, "deflate end");

    GuestZStream inflater{};
    inflater.adler = 0xFFFFFFFF00000001ULL;
    Require(inflateInit2__nid_postfix(&inflater, 15, "1.3.1", STREAM_SIZE) == Z_OK, "inflate init over a stale checksum");
    Require(inflater.adler == 1, "inflate init replaces every checksum bit");
    Require(inflateEnd_nid_postfix(&inflater) == Z_OK, "inflate end");
}

void Uncompress() {
    const auto data = Sample();
    GuestZStream deflater{};
    Require(deflateInit2__nid_postfix(&deflater, 9, Z_DEFLATED, 15, 8, 0, "1.3.1", STREAM_SIZE) == Z_OK, "deflate init");
    const auto compressed = Compress(deflater, data, 4096);
    Require(deflateEnd_nid_postfix(&deflater) == Z_OK, "deflate end");

    std::vector<std::uint8_t> output(data.size() + 16, 0xA5);
    std::uint64_t length = output.size();
    Require(uncompress_nid_postfix(output.data(), &length, compressed.data(), compressed.size()) == Z_OK, "uncompress");
    Require(length == data.size() && std::memcmp(output.data(), data.data(), data.size()) == 0, "uncompress data");

    length = 10;
    Require(uncompress_nid_postfix(output.data(), &length, compressed.data(), compressed.size()) == Z_BUF_ERROR, "small output");
    Require(length == 10, "small output length");

    length = 0;
    Require(uncompress_nid_postfix(output.data(), &length, compressed.data(), compressed.size()) == Z_DATA_ERROR, "zero output");
    Require(length == 0, "zero output length");

    const std::uint8_t empty[] = {0x78, 0x9c, 0x03, 0x00, 0x00, 0x00, 0x00, 0x01};
    Require(uncompress_nid_postfix(output.data(), &length, empty, sizeof(empty)) == Z_OK && length == 0, "empty stream");

    length = output.size();
    Require(uncompress_nid_postfix(output.data(), &length, compressed.data(), compressed.size() - 6) == Z_DATA_ERROR, "truncated");
    Require(length > 0 && length < data.size(), "truncated length");

    const auto faults = [&](std::uint64_t* lengthAddress) {
        errno = 71;
        bool faulted = false;
        try {
            uncompress_nid_postfix(output.data(), lengthAddress, compressed.data(), compressed.size());
        } catch (const std::runtime_error& error) {
            faulted = std::string_view(error.what()).find("faults on") != std::string_view::npos;
        }
        return faulted && errno == 71;
    };
    Require(faults(nullptr), "a null length faults and keeps errno");
    Require(faults(reinterpret_cast<std::uint64_t*>(std::uintptr_t{0x10})), "an unreadable length faults and keeps errno");

    for (const std::uint64_t initial : {std::uint64_t{output.size()}, std::uint64_t{0}}) {
#ifdef _WIN32
        void* page = VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Require(page != nullptr, "map a length page");
#else
        void* page = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(page != MAP_FAILED, "map a length page");
#endif
        auto* readOnlyLength = static_cast<std::uint64_t*>(page);
        *readOnlyLength = initial;
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(page, 4096, PAGE_READONLY, &previous) != 0, "make the length page read-only");
#else
        Require(mprotect(page, 4096, PROT_READ) == 0, "make the length page read-only");
#endif
        std::fill(output.begin(), output.end(), std::uint8_t{0xA5});
        if (initial) {
            Require(faults(readOnlyLength), "a read-only nonzero length faults and keeps errno");
            Require(std::all_of(output.begin(), output.end(), [](std::uint8_t byte) { return byte == 0xA5; }), "a faulting uncompress must not inflate");
        } else {
            Require(uncompress_nid_postfix(output.data(), readOnlyLength, compressed.data(), compressed.size()) == Z_DATA_ERROR, "a read-only zero length is never written");
        }
        Require(*readOnlyLength == initial, "a read-only length keeps its value");
#ifdef _WIN32
        VirtualFree(page, 0, MEM_RELEASE);
#else
        munmap(page, 4096);
#endif
    }
}

void InflateAllocatorRetry() {
    const auto data = Sample();
    GuestZStream deflater{};
    Require(deflateInit2__nid_postfix(&deflater, 6, Z_DEFLATED, 15, 8, 0, "1.3.1", STREAM_SIZE) == Z_OK, "deflate init for inflate retry");
    const auto compressed = Compress(deflater, data, 4096);
    Require(deflateEnd_nid_postfix(&deflater) == Z_OK, "deflate end for inflate retry");

    FaultyAllocations alloc{};
    alloc.failOnCall = 1;
    alloc.expectedOpaque = &alloc;

    GuestZStream inflater{};
    inflater.zalloc = FaultyAlloc;
    inflater.zfree = FaultyFree;
    inflater.opaque = &alloc;
    Require(inflateInit2__nid_postfix(&inflater, 15, "1.3.1", STREAM_SIZE) == Z_MEM_ERROR, "inflate init oom");
    Require(inflater.state == nullptr, "inflate init oom leaves null state");
    Require(alloc.calls == 1 && alloc.allocated == 0 && alloc.freed == 0 && alloc.live == 0 && !alloc.opaqueMismatch, "inflate init oom leaves zero live allocations");

    alloc.failOnCall = 0;
    Require(inflateInit2__nid_postfix(&inflater, 15, "1.3.1", STREAM_SIZE) == Z_OK, "inflate init retry");
    Require(inflater.state != nullptr && inflater.opaque == &alloc, "inflate init retry sets state and keeps opaque");
    Require(alloc.allocated > 0 && alloc.live == alloc.allocated && !alloc.opaqueMismatch, "inflate init retry allocates");
    Require(Decompress(inflater, compressed, 4096) == data, "inflate retry restores data");
    Require(inflater.total_in == compressed.size() && inflater.total_out == data.size(), "inflate retry totals");
    Require(inflateEnd_nid_postfix(&inflater) == Z_OK, "inflate end after retry");
    Require(inflater.state == nullptr, "inflate end after retry clears state");
    Require(alloc.allocated > 0 && alloc.freed == alloc.allocated && alloc.live == 0 && !alloc.opaqueMismatch, "inflate end frees all live blocks with matching opaque");
}

}

int main() {
    for (const int windowBits : {15, -15, 9}) {
        for (const std::uint32_t chunk : {1u, 7u, 4096u}) RoundTrip(windowBits, chunk);
    }
    Errors();
    StaleChecksum();
    Uncompress();
    InflateAllocatorRetry();
    return 0;
}
