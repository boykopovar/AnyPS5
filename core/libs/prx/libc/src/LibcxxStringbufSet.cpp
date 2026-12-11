#include "prx/libc/include/LibcxxStringbufSet.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <stdexcept>

namespace {

constexpr std::uint32_t Append = 0x01;
constexpr std::uint32_t AtEnd = 0x02;
constexpr std::uint32_t Input = 0x08;
constexpr std::uint32_t Output = 0x10;

constexpr std::uint64_t LongFlag = 1;
constexpr std::uint64_t InlineAllocation = 23;
constexpr std::uint64_t AllocationAlignment = 16;
constexpr std::uint64_t MaximumAllocation = INT64_MAX - AllocationAlignment;

using Representation = std::array<char, 24>;

struct LongString {
    std::uint64_t flaggedAllocation;
    std::uint64_t size;
    char* data;
};

struct Stringbuf {
    const void* vtable;
    const void* locale;
    char* getStart;
    char* getCurrent;
    char* getEnd;
    char* putStart;
    char* putCurrent;
    char* putEnd;
    Representation storage;
    char* highWater;
    std::uint32_t mode;
    std::uint32_t padding;
};

static_assert(sizeof(LongString) == sizeof(Representation));
static_assert(offsetof(Stringbuf, getStart) == 0x10);
static_assert(offsetof(Stringbuf, putStart) == 0x28);
static_assert(offsetof(Stringbuf, storage) == 0x40);
static_assert(offsetof(Stringbuf, highWater) == 0x58);
static_assert(offsetof(Stringbuf, mode) == 0x60);

[[noreturn]] void Inaccessible() {
    throw std::invalid_argument("libc++ stringbuf: inaccessible guest object");
}

template <typename T>
T Read(const T* address) {
    T value{};
    if (!GuestPtr<const T>(address).CopyIn(value)) Inaccessible();
    return value;
}

void Store(Stringbuf* guest, const Stringbuf& stream) {
    constexpr auto First = offsetof(Stringbuf, getStart);
    constexpr auto Last = offsetof(Stringbuf, mode);
    if (!GuestBytes(reinterpret_cast<std::byte*>(guest) + First).CopyOut(reinterpret_cast<const std::byte*>(&stream) + First, Last - First)) Inaccessible();
}

struct String {
    std::uint64_t allocation;
    std::uint64_t size;
    char* data;
    bool isLong;
};

String Decode(const Representation& representation, char* guest) {
    const auto flags = static_cast<unsigned char>(representation[0]);
    if ((flags & LongFlag) == 0) {
        const String result{InlineAllocation, static_cast<std::uint64_t>(flags >> 1), guest + 1, false};
        if (result.size >= result.allocation) throw std::invalid_argument("libc++ stringbuf: invalid short string");
        return result;
    }
    const auto fields = std::bit_cast<LongString>(representation);
    const String result{fields.flaggedAllocation & ~LongFlag, fields.size, fields.data, true};
    if (result.size >= result.allocation || result.data == nullptr) throw std::invalid_argument("libc++ stringbuf: invalid long string");
    return result;
}

void RequireReadable(const char* source, std::uint64_t size) {
    std::array<char, 4096> block;
    for (std::uint64_t read = 0; read < size;) {
        const auto count = std::min<std::uint64_t>(block.size(), size - read);
        if (!GuestBytes(source + read).CopyIn(block.data(), count)) Inaccessible();
        read += count;
    }
}

void Copy(char* destination, const char* source, std::uint64_t size) {
    std::array<char, 4096> block;
    for (std::uint64_t copied = 0; copied < size;) {
        const auto count = std::min<std::uint64_t>(block.size(), size - copied);
        if (!GuestBytes(source + copied).CopyIn(block.data(), count) || !GuestBytes(destination + copied).CopyOut(block.data(), count)) Inaccessible();
        copied += count;
    }
}

void Fill(char* destination, std::uint64_t size) {
    constexpr std::array<char, 4096> zeros{};
    for (std::uint64_t filled = 0; filled < size;) {
        const auto count = std::min<std::uint64_t>(zeros.size(), size - filled);
        if (!GuestBytes(destination + filled).CopyOut(zeros.data(), count)) Inaccessible();
        filled += count;
    }
}

std::uint64_t GrownAllocation(std::uint64_t current, std::uint64_t size) {
    if (size >= MaximumAllocation) _ZSt14_Xlength_errorPKc_nid_postfix("basic_string");
    const auto capacity = current - 1;
    if (capacity >= MaximumAllocation / 2 - AllocationAlignment) return MaximumAllocation;
    const auto wanted = std::max(size, 2 * capacity);
    return (wanted + AllocationAlignment) & ~(AllocationAlignment - 1);
}

}

extern "C" void APS5_VABI _ZNSt3__115basic_stringbufIcNS_11char_traitsIcEENS_9allocatorIcEEE3strERKNS_12basic_stringIcS2_S4_EE_nid_postfix(void* self, const void* string) {
    auto* const guest = static_cast<Stringbuf*>(self);
    auto* const guestStorage = reinterpret_cast<char*>(self) + offsetof(Stringbuf, storage);
    auto stream = Read(guest);
    const auto assigned = Read(static_cast<const Representation*>(string));
    const auto source = Decode(assigned, const_cast<char*>(static_cast<const char*>(string)));
    auto target = Decode(stream.storage, guestStorage);
    const auto size = source.size;
    std::unique_ptr<char, decltype(&_ZdlPv_nid_postfix)> grown{nullptr, &_ZdlPv_nid_postfix};
    char* replaced = nullptr;

    RequireReadable(source.data, size);
    Store(guest, stream);

    if (string != guestStorage) {
        if (size >= target.allocation) {
            const auto allocation = GrownAllocation(target.allocation, size);
            grown.reset(static_cast<char*>(_Znwm_nid_postfix(allocation)));
            if (target.isLong) replaced = target.data;
            target = {allocation, size, grown.get(), true};
        }
        if (target.isLong) {
            Copy(target.data, source.data, size);
        } else if (!GuestBytes(source.data).CopyIn(stream.storage.data() + 1, size)) {
            Inaccessible();
        }
    }

    const auto capacity = target.allocation - 1;
    const auto stored = (stream.mode & Output) != 0 ? capacity : size;
    if (target.isLong) {
        Fill(target.data + size, stored - size + 1);
        stream.storage = std::bit_cast<Representation>(LongString{target.allocation | LongFlag, stored, target.data});
    } else {
        std::fill(stream.storage.begin() + 1 + size, stream.storage.begin() + 1 + stored + 1, '\0');
        stream.storage[0] = static_cast<char>(stored << 1);
    }

    stream.highWater = nullptr;
    if ((stream.mode & Input) != 0) {
        stream.highWater = target.data + size;
        stream.getStart = stream.getCurrent = target.data;
        stream.getEnd = stream.highWater;
    }
    if ((stream.mode & Output) != 0) {
        stream.highWater = target.data + size;
        stream.putStart = stream.putCurrent = target.data;
        stream.putEnd = target.data + stored;
        if ((stream.mode & (Append | AtEnd)) != 0) stream.putCurrent += size;
    }

    Store(guest, stream);
    grown.release();
    if (replaced != nullptr) _ZdlPv_nid_postfix(replaced);
}
