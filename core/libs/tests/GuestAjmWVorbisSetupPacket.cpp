#include "prx/libSceAjm.native/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <vector>

extern "C" {
#include "vorbis_codebooks_wwise.h"
}

namespace {

constexpr int InvalidParameter = static_cast<int>(0x8A6E0001u);
constexpr int OutputTooSmall = static_cast<int>(0x8A6E0003u);
constexpr int InvalidSetup = static_cast<int>(0x8A6E0004u);
constexpr int UnknownCodebook = static_cast<int>(0x8A6E0005u);
constexpr std::size_t CodebookCount = 598;
constexpr std::size_t Part1Size = 34;
constexpr std::size_t RecordFixedSize = 43;

void Require(bool value, const char* message) {
    if (value) return;
    std::fprintf(stderr, "%s\n", message);
    std::abort();
}

struct Bits {
    std::vector<std::uint8_t> bytes;
    std::size_t count = 0;

    Bits& Put(std::uint32_t value, unsigned width) {
        for (unsigned i = 0; i < width; ++i, ++count) {
            if ((count & 7) == 0) bytes.push_back(0);
            bytes.back() = static_cast<std::uint8_t>(bytes.back() | (value >> i & 1u) << (count & 7));
        }
        return *this;
    }

    std::uint32_t Get(std::size_t position, unsigned width) const {
        std::uint32_t value = 0;
        for (unsigned i = 0; i < width; ++i) value |= static_cast<std::uint32_t>(bytes[(position + i) >> 3] >> ((position + i) & 7) & 1u) << i;
        return value;
    }
};

struct Shape {
    std::vector<std::uint32_t> ids {0};
    int masterBook = -1;
    std::uint32_t mappingFloor = 0;
    std::uint32_t reserved = 0;
    std::uint32_t modeMapping = 0;
};

Bits Input(const Shape& shape) {
    Bits in;
    in.Put(static_cast<std::uint32_t>(shape.ids.size() - 1), 8);
    for (const std::uint32_t id : shape.ids) in.Put(id, 10);
    in.Put(0, 6).Put(1, 5).Put(0, 4).Put(0, 3);
    if (shape.masterBook < 0) in.Put(0, 2).Put(0, 8);
    else in.Put(1, 2).Put(static_cast<std::uint32_t>(shape.masterBook), 8).Put(0, 8).Put(0, 8);
    in.Put(1, 2).Put(7, 4).Put(0x55, 7);
    in.Put(0, 6).Put(2, 2).Put(0, 24).Put(0x1234, 24).Put(31, 24).Put(0, 6).Put(0, 8).Put(0, 3).Put(0, 1);
    in.Put(0, 6).Put(0, 1).Put(0, 1).Put(shape.reserved, 2).Put(0, 8).Put(shape.mappingFloor, 8).Put(0, 8);
    in.Put(0, 6).Put(1, 1).Put(shape.modeMapping, 8);
    return in;
}

struct Call {
    int result;
    std::size_t outputSize;
    std::vector<std::uint8_t> output;
};

constexpr std::size_t Untouched = 0x5A5A5A5A;
constexpr std::uint8_t Fill = 0xEE;

Call Build(const Bits& in, std::size_t inputSize, std::size_t capacity, std::int32_t channels = 2) {
    Call call {0, 0, std::vector<std::uint8_t>(std::max<std::size_t>(capacity, 1) + 8, Fill)};
    WVorbisSetupPacketParameter param {sizeof(WVorbisSetupPacketParameter), channels, 0, in.bytes.data(), inputSize, call.output.data(), capacity, Untouched};
    call.result = sceAjmDecWVorbisCreateSetupPacket(&param);
    call.outputSize = param.outputSize;
    return call;
}

Call Build(const Shape& shape, std::size_t capacity = 8192, std::int32_t channels = 2) {
    const Bits in = Input(shape);
    return Build(in, in.bytes.size(), capacity, channels);
}

bool Unwritten(const Call& call, std::size_t from) {
    return std::all_of(call.output.begin() + static_cast<std::ptrdiff_t>(from), call.output.end(), [](std::uint8_t byte) { return byte == Fill; });
}

std::uint32_t Little(const std::uint8_t* data, unsigned bytes) {
    std::uint32_t value = 0;
    for (unsigned i = 0; i < bytes; ++i) value |= static_cast<std::uint32_t>(data[i]) << (8 * i);
    return value;
}

constexpr std::uint8_t BaselinePacket[] {
    0x05, 0x76, 0x6F, 0x72, 0x62, 0x69, 0x73, 0x22, 0x00, 0x00, 0x40, 0x00, 0x00, 0xD0, 0x55, 0x01, 0x01, 0x00, 0x00, 0x68, 0x24, 0x00,
    0x3E, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0x10, 0x01, 0x09, 0x00, 0x08, 0x00, 0x00, 0x03, 0x00, 0x10, 0x00,
    0x01, 0x90, 0x08, 0x08, 0x04, 0x08, 0x0C, 0x08, 0x02, 0x88, 0x03, 0x88, 0x02, 0x88, 0x03, 0x88, 0x04, 0x88, 0x05, 0x88, 0x04, 0x88,
    0x05, 0x88, 0x06, 0x90, 0x07, 0x88, 0x08, 0x90, 0x07, 0x88, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
};
static_assert(sizeof(BaselinePacket) == 110);

void TestBaseline() {
    const Bits in = Input({});
    Require(in.count == 206 && in.bytes.size() == 26, "the baseline input is 206 bits");
    const Call call = Build(in, in.bytes.size(), 8192);
    Require(call.result == 0 && call.outputSize == sizeof(BaselinePacket), "one codebook and a 206-bit input give a 110-byte packet");
    Require(std::memcmp(call.output.data(), BaselinePacket, sizeof(BaselinePacket)) == 0, "the baseline packet matches byte for byte");
    Require(Unwritten(call, sizeof(BaselinePacket)), "nothing is written past the packet");
    Require(Little(call.output.data() + 7, 2) == Part1Size, "the first part is 34 bytes, its 9 leading bytes included");
    Bits out;
    out.bytes.assign(call.output.begin() + 10, call.output.begin() + Part1Size);
    for (std::size_t bit = 0; bit < 188; ++bit) Require(out.Get(bit, 1) == in.Get(18 + bit, 1), "input bits 18 to 205 are copied unchanged");
    Require(out.Get(188, 1) == 1 && out.Get(189, 3) == 0, "a set bit and zero padding end the first part");
}

void TestInputLimits() {
    const Bits in = Input({});
    for (const std::size_t size : {4u, 5u, 20u, 24u, 25u}) {
        const Call call = Build(in, size, 8192);
        Require(call.result == InvalidSetup && call.outputSize == Untouched, "an input that ends before the last mode is refused");
        Require(Unwritten(call, 0), "a refused input writes nothing");
    }
    Require(Build(in, 26, 8192).result == 0, "the whole 26-byte input is accepted");
    Bits padded = in;
    padded.bytes.resize(64, 0xFF);
    const Call call = Build(padded, padded.bytes.size(), 8192);
    Require(call.result == 0 && call.outputSize == sizeof(BaselinePacket), "bytes after the last mode are ignored");
    Require(std::memcmp(call.output.data(), BaselinePacket, sizeof(BaselinePacket)) == 0, "trailing input does not change the packet");
}

void TestOutputLimits() {
    const Bits in = Input({});
    Call call = Build(in, in.bytes.size(), 110);
    Require(call.result == 0 && call.outputSize == 110 && Unwritten(call, 110), "a capacity equal to the packet is enough");
    for (std::size_t capacity = 100; capacity < 110; ++capacity) {
        call = Build(in, in.bytes.size(), capacity);
        Require(call.result == OutputTooSmall && call.outputSize == Untouched, "a capacity below the packet is refused");
    }
    for (const std::size_t capacity : {0u, 6u, 7u, 16u, 28u, 33u, 39u}) Require(Build(in, in.bytes.size(), capacity).result == OutputTooSmall, "a small capacity is refused");
    Require(Build(in, 4, 6).result == OutputTooSmall, "a capacity below the 7 leading bytes is refused before the input is read");
    Require(Build(in, 4, 7).result == InvalidSetup, "a short input is refused before a capacity of 7 or more is");
    Shape unknown;
    unknown.ids = std::vector<std::uint32_t> {0x256};
    Require(Build(unknown, 7).result == UnknownCodebook, "an unknown codebook is refused before a capacity of 7 or more is");
}

void TestCodebookIds() {
    for (const std::uint32_t id : {0x256u, 0x3FFu}) {
        Shape shape;
        shape.ids = std::vector<std::uint32_t> {id};
        const Call call = Build(shape);
        Require(call.result == UnknownCodebook && call.outputSize == Untouched, "a codebook id above 0x255 is refused");
    }
    Shape last;
    last.ids = std::vector<std::uint32_t> {0x255};
    Require(Build(last).result == 0, "codebook id 0x255 is the last one");
    Shape pair;
    pair.ids = std::vector<std::uint32_t> {0, 3};
    const Call both = Build(pair);
    Shape second;
    second.ids = std::vector<std::uint32_t> {3};
    const Call single = Build(second);
    Require(both.result == 0 && single.result == 0, "two codebooks are accepted");
    Require(both.output[9] == 1 && Little(both.output.data() + 7, 2) == Part1Size, "the codebook count is copied and the ids are not");
    const std::size_t first = sizeof(BaselinePacket) - Part1Size - 1;
    Require(both.outputSize == Part1Size + first + (single.outputSize - Part1Size - 1) + 1, "one record per codebook follows the first part");
    Require(std::memcmp(both.output.data() + Part1Size, BaselinePacket + Part1Size, first) == 0, "records follow in input order");
    Require(std::memcmp(both.output.data() + Part1Size + first, single.output.data() + Part1Size, single.outputSize - Part1Size) == 0,
            "the second record and the closing byte follow the first record");
}

void TestParserFailures() {
    Shape shape;
    shape.masterBook = 5;
    Require(Build(shape).result == InvalidSetup, "a floor whose master book is not a codebook leaves the rest unreadable");
    shape = {};
    shape.masterBook = 0;
    Call call = Build(shape);
    Require(call.result == 0 && call.outputSize == sizeof(BaselinePacket) + 2, "a floor with a master book carries its two extra bytes");
    shape = {};
    shape.mappingFloor = 3;
    call = Build(shape);
    Require(call.result == 0 && call.outputSize == sizeof(BaselinePacket) - 1, "a mapping naming a missing floor stops before its residue");
    Require(Little(call.output.data() + 7, 2) == Part1Size - 1, "the first part is one byte shorter");
    shape = {};
    shape.reserved = 3;
    call = Build(shape);
    Require(call.result == 0 && call.outputSize == sizeof(BaselinePacket) - 3, "a mapping with reserved bits set stops before its submap");
    call = Build(Shape {}, 8192, 0);
    Require(call.result == 0 && call.outputSize == sizeof(BaselinePacket) - 3, "no channels leaves the mapping unread");
    call = Build(Shape {}, 8192, 1);
    Require(call.result == 0 && call.outputSize == sizeof(BaselinePacket), "one channel reads the mapping");
    shape = {};
    shape.modeMapping = 200;
    call = Build(shape);
    Require(call.result == 0 && call.outputSize == sizeof(BaselinePacket), "a mode naming a missing mapping is accepted");
}

void RequireWholeCopy(const Bits& in, std::int32_t channels, const char* message) {
    const Call call = Build(in, in.bytes.size(), 8192, channels);
    Require(call.result == 0, message);
    const std::size_t copied = in.count - 18;
    Require(Little(call.output.data() + 7, 2) == 10 + (copied + 1 + 7) / 8, message);
    Bits out;
    out.bytes.assign(call.output.begin() + 10, call.output.end());
    for (std::size_t bit = 0; bit < copied; ++bit) Require(out.Get(bit, 1) == in.Get(18 + bit, 1), message);
    Require(out.Get(copied, 1) == 1, message);
    Bits shorter = in;
    shorter.bytes.pop_back();
    Require(Build(shorter, shorter.bytes.size(), 8192, channels).result == InvalidSetup, "the last input byte is needed");
}

void PutTail(Bits& in) {
    in.Put(0, 6).Put(2, 2).Put(0, 24).Put(0x1234, 24).Put(31, 24).Put(0, 6).Put(0, 8).Put(0, 3).Put(0, 1);
    in.Put(0, 6).Put(0, 1).Put(0, 1).Put(0, 2).Put(0, 8).Put(0, 8).Put(0, 8);
    in.Put(0, 6).Put(1, 1).Put(0xFF, 8);
}

void TestEveryField() {
    Bits in;
    in.Put(0, 8).Put(0, 10);
    in.Put(0, 6).Put(2, 5).Put(0, 4).Put(1, 4);
    in.Put(1, 3).Put(0, 2).Put(1, 8);
    in.Put(2, 3).Put(2, 2).Put(0, 8).Put(1, 8).Put(0, 8).Put(1, 8).Put(0, 8);
    in.Put(3, 2).Put(5, 4);
    for (std::uint32_t x = 0; x < 5; ++x) in.Put(3 + 5 * x, 5);
    in.Put(0, 6).Put(1, 2).Put(1, 24).Put(2, 24).Put(3, 24).Put(1, 6).Put(0, 8);
    in.Put(5, 3).Put(1, 1).Put(1, 5).Put(0, 3).Put(0, 1);
    in.Put(0, 8).Put(0, 8).Put(0, 8);
    in.Put(0, 6).Put(1, 1).Put(1, 4).Put(1, 1).Put(0, 8).Put(0, 1).Put(1, 1).Put(0, 2).Put(0, 4).Put(1, 4);
    in.Put(7, 8).Put(0, 8).Put(0, 8).Put(9, 8).Put(0, 8).Put(0, 8);
    in.Put(1, 6).Put(0, 1).Put(0, 8).Put(1, 1).Put(0xFF, 8);
    RequireWholeCopy(in, 2, "subclass books, cascade books, coupling, submaps and two modes are all read");

    Bits wide;
    wide.Put(0, 8).Put(0, 10);
    wide.Put(0, 6).Put(9, 5);
    for (int i = 0; i < 9; ++i) wide.Put(0, 4);
    wide.Put(7, 3).Put(0, 2).Put(0, 8).Put(0, 2).Put(3, 4);
    for (int x = 0; x < 56; ++x) wide.Put(static_cast<std::uint32_t>(x & 7), 3);
    PutTail(wide);
    RequireWholeCopy(wide, 2, "a floor stops before its 64th position");

    Bits coupled;
    coupled.Put(0, 8).Put(0, 10);
    coupled.Put(0, 6).Put(0, 5).Put(0, 2).Put(0, 4);
    coupled.Put(0, 6).Put(0, 2).Put(0, 24).Put(0, 24).Put(0, 24).Put(0, 6).Put(0, 8).Put(0, 3).Put(0, 1);
    coupled.Put(0, 6).Put(0, 1).Put(1, 1).Put(0, 8).Put(2, 3).Put(2, 3);
    coupled.Put(0, 6).Put(1, 1).Put(0xFF, 8);
    RequireWholeCopy(coupled, 5, "a coupling step with equal channels ends its mapping");

    Bits residue;
    residue.Put(0, 8).Put(0, 10);
    residue.Put(0, 6).Put(0, 5).Put(0, 2).Put(0, 4);
    residue.Put(0, 6).Put(0, 2).Put(0, 24).Put(0, 24).Put(0, 24).Put(0, 6).Put(0, 8).Put(0, 3).Put(0, 1);
    residue.Put(0, 6).Put(1, 1).Put(1, 4).Put(0, 1).Put(0, 2).Put(0, 4).Put(0, 4).Put(0, 8).Put(0, 8).Put(5, 8);
    residue.Put(0, 6).Put(1, 1).Put(0xFF, 8);
    RequireWholeCopy(residue, 2, "a submap naming a missing residue ends its mapping");

    Bits subclass;
    subclass.Put(0, 8).Put(0, 10);
    subclass.Put(0, 6).Put(1, 5).Put(0, 4).Put(0, 3).Put(1, 2).Put(0, 8).Put(2, 8);
    PutTail(subclass);
    RequireWholeCopy(subclass, 2, "a subclass book that is not a codebook ends its floor");
}

Bits WideMapping(std::uint32_t channels) {
    Bits in;
    in.Put(0, 8).Put(0, 10);
    in.Put(0, 6).Put(1, 5).Put(0, 4).Put(0, 3).Put(0, 2).Put(0, 8);
    in.Put(1, 2).Put(7, 4).Put(0x55, 7);
    in.Put(0, 6).Put(2, 2).Put(0, 24).Put(0x1234, 24).Put(31, 24).Put(0, 6).Put(0, 8).Put(0, 3).Put(0, 1);
    in.Put(0, 6).Put(1, 1).Put(1, 4).Put(0, 1).Put(0, 2);
    for (std::uint32_t channel = 0; channel < channels; ++channel) in.Put(0, 4);
    in.Put(0, 8).Put(0, 8).Put(0, 8).Put(0, 8).Put(0, 8).Put(0, 8);
    in.Put(0, 6).Put(1, 1).Put(0, 8);
    return in;
}

void TestFirstPartLength() {
    constexpr std::uint32_t Channels = 130995;
    const Bits fits = WideMapping(Channels);
    const Call largest = Build(fits, fits.bytes.size(), 70000, static_cast<std::int32_t>(Channels));
    Require(largest.result == 0 && Little(largest.output.data() + 7, 2) == 0xFFFF, "a first part of 0xFFFF bytes is accepted");
    Require(largest.outputSize == 0xFFFF + sizeof(BaselinePacket) - Part1Size, "the codebook record follows the largest first part");
    const Bits over = WideMapping(Channels + 1);
    Require(over.bytes.size() <= 0x10000, "the longer input stays inside the read limit");
    const Call refused = Build(over, over.bytes.size(), 70000, static_cast<std::int32_t>(Channels + 1));
    Require(refused.result == InvalidSetup && refused.outputSize == Untouched && Unwritten(refused, 0), "a first part past 0xFFFF bytes is refused");
}

void TestSecondPartLength() {
    for (const std::size_t copies : {std::size_t {68}, std::size_t {69}}) {
        Shape shape;
        shape.ids = std::vector<std::uint32_t>(copies, 7);
        const Call setup = Build(shape, 70000);
        Require(setup.result == 0, "a second part of any length is built");
        const std::size_t second = setup.outputSize - Little(setup.output.data() + 7, 2);
        Require((second > 0xFFFF) == (copies == 69), "69 copies of codebook 7 take the second part past 0xFFFF bytes");
        std::vector<std::uint8_t> header(140000, Fill);
        WVorbisHeaderPacketParameter param {sizeof(WVorbisHeaderPacketParameter), 2, 48000, 16000, 8, 11, 0, setup.output.data(), setup.outputSize, header.data(), header.size(), Untouched};
        const int result = sceAjmDecWVorbisCreateHeaderPacket(&param);
        Require(result == (copies == 69 ? InvalidSetup : 0), "the header packet refuses a second part past 0xFFFF bytes and takes one below");
    }
}

void TestGuestPointers() {
    const Bits in = Input({});
    std::vector<std::uint8_t> output(256, Fill);
    WVorbisSetupPacketParameter param {sizeof(WVorbisSetupPacketParameter), 2, 0, reinterpret_cast<const void*>(std::uintptr_t {0x10}), in.bytes.size(), output.data(), output.size(), Untouched};
    Require(sceAjmDecWVorbisCreateSetupPacket(&param) == InvalidParameter, "an unreadable input is refused");
    Require(param.outputSize == Untouched && output[0] == Fill, "an unreadable input writes nothing");
    param.input = in.bytes.data();
    param.output = reinterpret_cast<void*>(std::uintptr_t {0x10});
    Require(sceAjmDecWVorbisCreateSetupPacket(&param) == InvalidParameter, "an unwritable output is refused");
    Require(param.outputSize == Untouched, "the written size is restored when the output cannot be written");

#ifdef _WIN32
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    const std::size_t page = info.dwPageSize;
    auto* memory = static_cast<unsigned char*>(VirtualAlloc(nullptr, page, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    Require(memory != nullptr, "a page is allocated");
#else
    const auto page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    auto* memory = static_cast<unsigned char*>(mmap(nullptr, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(memory != MAP_FAILED, "a page is allocated");
#endif
    auto* fixed = reinterpret_cast<WVorbisSetupPacketParameter*>(memory);
    *fixed = {sizeof(WVorbisSetupPacketParameter), 2, 0, in.bytes.data(), in.bytes.size(), output.data(), output.size(), Untouched};
#ifdef _WIN32
    DWORD previous;
    Require(VirtualProtect(memory, page, PAGE_READONLY, &previous) != 0, "the page is made read-only");
#else
    Require(mprotect(memory, page, PROT_READ) == 0, "the page is made read-only");
#endif
    Require(sceAjmDecWVorbisCreateSetupPacket(fixed) == InvalidParameter, "a parameter whose written size cannot be stored is refused");
    Require(fixed->outputSize == Untouched && std::all_of(output.begin(), output.end(), [](std::uint8_t byte) { return byte == Fill; }),
            "the packet is not written when its size cannot be stored");
#ifdef _WIN32
    Require(VirtualFree(memory, 0, MEM_RELEASE) != 0, "the page is released");
#else
    Require(munmap(memory, page) == 0, "the page is released");
#endif
}

struct Word {
    std::uint32_t aligned;
    std::uint32_t entry;
    unsigned length;
};

struct Reference {
    std::uint32_t dimensions = 0;
    std::uint32_t entries = 0;
    std::uint32_t lookup = 0;
    std::uint32_t minimum = 0;
    std::uint32_t delta = 0;
    std::uint32_t valueBits = 0;
    std::uint32_t sequence = 0;
    std::vector<std::uint32_t> multiplicands;
    std::vector<Word> words;
};

unsigned BitWidth(std::uint32_t value) {
    unsigned width = 0;
    for (; value != 0; value >>= 1) ++width;
    return width;
}

Reference Unpack(std::uint32_t id) {
    Bits in;
    in.bytes.assign(vcb_list_aotuv603[id].codebooks, vcb_list_aotuv603[id].codebooks + vcb_list_aotuv603[id].size);
    in.bytes.resize(in.bytes.size() + 8);
    std::size_t at = 0;
    const auto read = [&](unsigned width) {
        const std::uint32_t value = width == 0 ? 0 : in.Get(at, width);
        at += width;
        return value;
    };
    Reference book;
    book.dimensions = read(4);
    book.entries = read(14);
    std::vector<unsigned> lengths(book.entries);
    if (read(1) != 0) {
        unsigned length = read(5) + 1;
        for (std::uint32_t done = 0; done < book.entries; ++length) {
            const std::uint32_t count = read(BitWidth(book.entries - done));
            for (std::uint32_t i = 0; i < count; ++i) lengths[done + i] = length;
            done += count;
        }
    } else {
        const unsigned width = read(3);
        const bool sparse = read(1) != 0;
        for (auto& length : lengths) {
            if (!sparse || read(1) != 0) length = read(width) + 1;
        }
    }
    book.lookup = read(1);
    if (book.lookup != 0) {
        book.minimum = read(32);
        book.delta = read(32);
        book.valueBits = read(4) + 1;
        book.sequence = read(1);
        std::uint32_t values = 1;
        const auto power = [&](std::uint64_t base) {
            std::uint64_t result = 1;
            for (std::uint32_t i = 0; i < book.dimensions; ++i) result *= base;
            return result;
        };
        while (power(values + 1) <= book.entries) ++values;
        for (std::uint32_t i = 0; i < values; ++i) book.multiplicands.push_back(read(book.valueBits));
    }
    Require((at + 7) / 8 <= vcb_list_aotuv603[id].size, "the packed codebook holds every field");
    std::map<std::uint64_t, std::uint64_t> taken;
    for (std::uint32_t entry = 0; entry < book.entries; ++entry) {
        const unsigned length = lengths[entry];
        if (length == 0) continue;
        const std::uint64_t span = std::uint64_t {1} << (32 - length);
        std::uint64_t start = 0;
        for (const auto& [first, last] : taken) {
            if (first >= start + span) break;
            if (last > start) start = (last + span - 1) / span * span;
        }
        Require(start + span <= (std::uint64_t {1} << 32), "the codebook's lengths form a prefix code");
        taken[start] = start + span;
        book.words.push_back({static_cast<std::uint32_t>(start), entry, length});
    }
    std::sort(book.words.begin(), book.words.end(), [](const Word& a, const Word& b) { return a.aligned < b.aligned; });
    return book;
}

std::int32_t Mantissa(std::uint32_t packed, std::int32_t& exponent) {
    std::uint32_t mantissa = packed & 0x1FFFFFu;
    if (mantissa == 0) {
        exponent = -9999;
        return 0;
    }
    unsigned leading = 0;
    for (std::uint32_t probe = mantissa; (probe & 0x80000000u) == 0; probe <<= 1) ++leading;
    exponent = static_cast<std::int32_t>(packed >> 21 & 0x3FFu) - static_cast<std::int32_t>(leading) - 787;
    mantissa <<= leading - 1;
    return (packed & 0x80000000u) != 0 ? -static_cast<std::int32_t>(mantissa) : static_cast<std::int32_t>(mantissa);
}

struct Totals {
    std::size_t smallest = SIZE_MAX;
    std::size_t largest = 0;
    std::size_t lookup[2] {};
    std::uint32_t tableShortest = UINT32_MAX;
    std::uint32_t tableLongest = 0;
    std::uint32_t longestWord = 0;
};

void CheckRecord(std::uint32_t id, const Call& call, Totals& totals) {
    const Reference book = Unpack(id);
    const std::uint8_t* at = call.output.data() + Part1Size;
    const std::uint8_t* const end = call.output.data() + call.outputSize;
    Require(at[0] == book.dimensions && Little(at + 1, 2) == book.entries, "the record starts with dimensions and entries");
    Require(Little(at + 3, 2) == book.words.size(), "used entries are the entries with a length");
    Require(at[5] == book.lookup && at[6] == 3, "lookup type and the value word width follow");
    at += 7;
    if (book.lookup != 0) {
        const auto values = static_cast<std::uint32_t>(book.multiplicands.size());
        for (std::size_t rank = 0; rank < book.words.size(); ++rank, at += 4) {
            std::uint32_t expected = 0;
            std::uint32_t lattice = book.words[rank].entry;
            for (std::uint32_t k = 0; k < book.dimensions; ++k, lattice /= values) expected |= book.multiplicands[lattice % values] << (book.valueBits * k);
            Require(Little(at, 4) == expected, "each value word packs its entry's multiplicands a value width apart");
        }
    }
    Require(at[0] == 0, "table entries are 16 bits wide");
    const std::uint32_t tableLength = Little(at + 1, 2);
    const std::uint8_t* const table = at + 3;
    at = table + 2 * tableLength;
    Require(static_cast<std::size_t>(end - at) == 33 + 1, "the scalar fields and the closing byte end the packet");
    Require(call.outputSize == Part1Size + RecordFixedSize + 2 * tableLength + (book.lookup != 0 ? 4 * book.words.size() : 0) + 1, "the packet size follows from the record");
    unsigned longest = 0;
    for (const Word& word : book.words) longest = std::max(longest, word.length);
    Require(at[0] == longest, "the longest codeword length is recorded");
    const std::uint32_t firstWidth = Little(at + 21, 4) + 1;
    Require(firstWidth == std::min(2u, longest), "the first table level is two bits wide");
    std::vector<bool> reached(tableLength, false);
    for (std::size_t rank = 0; rank < book.words.size(); ++rank) {
        const Word& word = book.words[rank];
        std::uint32_t base = 0;
        std::uint32_t width = firstWidth;
        unsigned used = 0;
        for (;;) {
            std::uint32_t index = 0;
            for (unsigned bit = 0; bit < width; ++bit) {
                const std::uint32_t next = used + bit < word.length ? word.aligned >> (31 - used - bit) & 1u : rank >> bit & 1u;
                index |= next << bit;
            }
            Require(base + index < tableLength, "table links stay inside the table");
            reached[base + index] = true;
            const std::uint32_t entry = Little(table + 2 * (base + index), 2);
            if ((entry & 0x8000u) != 0) {
                used += entry >> 11 & 15u;
                Require(used == word.length, "a leaf consumes exactly the codeword");
                Require((entry & 0x7FFu) == (book.lookup != 0 ? rank : word.entry), "a leaf names the codeword's symbol");
                break;
            }
            Require(entry != 0 && used + width < word.length, "a link is followed only by longer codewords");
            used += width;
            base += entry & 0x7FFu;
            width = (entry >> 11 & 15u) + 1;
            Require(used + width <= longest, "no level reaches past the longest codeword");
        }
    }
    std::int32_t minimumExponent = 0;
    std::int32_t deltaExponent = 0;
    const std::int32_t minimum = Mantissa(book.minimum, minimumExponent);
    const std::int32_t delta = Mantissa(book.delta, deltaExponent);
    if (book.lookup != 0) {
        Require(Little(at + 1, 4) == static_cast<std::uint32_t>(minimum), "the minimum mantissa is normalised to bit 30");
        Require(Little(at + 5, 4) == static_cast<std::uint32_t>(delta >> book.valueBits), "the delta mantissa is also stored shifted by the value width");
        Require(Little(at + 9, 2) == (static_cast<std::uint32_t>(minimumExponent) & 0xFFFFu), "the minimum exponent is stored in 16 bits");
        Require(Little(at + 11, 2) == ((static_cast<std::uint32_t>(deltaExponent) + book.valueBits) & 0xFFFFu), "the shifted delta exponent is stored in 16 bits");
        Require(Little(at + 13, 4) == book.valueBits && Little(at + 17, 4) == book.sequence, "value width and sequence flag follow");
        Require(Little(at + 25, 4) == static_cast<std::uint32_t>(delta) && Little(at + 29, 4) == static_cast<std::uint32_t>(deltaExponent), "the delta pair ends the record");
        Require(minimum == 0 || (static_cast<std::uint32_t>(minimum < 0 ? -minimum : minimum) >> 30) == 1, "a non-zero mantissa has bit 30 as its top bit");
    } else {
        Require(std::all_of(at + 1, at + 21, [](std::uint8_t byte) { return byte == 0; }) && std::all_of(at + 25, at + 33, [](std::uint8_t byte) { return byte == 0; }),
                "a codebook without values leaves the value fields zero");
    }
    Require(at[33] == 1, "one byte 01 closes the packet");
    totals.smallest = std::min(totals.smallest, call.outputSize);
    totals.largest = std::max(totals.largest, call.outputSize);
    ++totals.lookup[book.lookup];
    totals.tableShortest = std::min(totals.tableShortest, tableLength);
    totals.tableLongest = std::max(totals.tableLongest, tableLength);
    totals.longestWord = std::max(totals.longestWord, longest);
}

void TestEveryCodebook() {
    Require(vcb_list_count_aotuv603 == static_cast<int>(CodebookCount), "the codebook list has 598 entries");
    Totals totals;
    for (std::uint32_t id = 0; id < CodebookCount; ++id) {
        Shape shape;
        shape.ids = std::vector<std::uint32_t> {id};
        const Call call = Build(shape);
        Require(call.result == 0, "every codebook id up to 0x255 builds");
        CheckRecord(id, call, totals);
    }
    Require(totals.smallest == 86 && totals.largest == 5650, "packets run from 86 to 5650 bytes");
    Require(totals.lookup[0] == 161 && totals.lookup[1] == 437, "161 codebooks have no values and 437 have lattice values");
    Require(totals.tableShortest == 4 && totals.tableLongest == 1536, "tables run from 4 to 1536 entries");
    Require(totals.longestWord == 22, "the longest codeword is 22 bits");
}

}

int main() {
    TestBaseline();
    TestInputLimits();
    TestOutputLimits();
    TestCodebookIds();
    TestParserFailures();
    TestEveryField();
    TestGuestPointers();
    TestFirstPartLength();
    TestSecondPartLength();
    TestEveryCodebook();
    std::puts("guest ajm wvorbis setup packet: PASS");
}
