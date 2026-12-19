#include "prx/libc/include/LibcxxStringbufVtable.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include "exception/TypeInfoVtable.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>

extern "C" {
extern LibcException::TypeInfoVtable _ZTVN10__cxxabiv117__class_type_infoE_nid_postfix;
extern LibcException::TypeInfoVtable _ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix;
}

namespace {

constexpr int GuestEof = -1;
constexpr std::int32_t SeekBegin = 0;
constexpr std::int32_t SeekCurrent = 1;
constexpr std::int32_t SeekEnd = 2;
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
    const GuestLocale::StringbufMethods* vtable;
    GuestLocale::LibcxxLocale locale;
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
static_assert(offsetof(Stringbuf, locale) == 0x08);
static_assert(offsetof(Stringbuf, getStart) == 0x10);
static_assert(offsetof(Stringbuf, putStart) == 0x28);
static_assert(offsetof(Stringbuf, storage) == 0x40);
static_assert(offsetof(Stringbuf, highWater) == 0x58);
static_assert(offsetof(Stringbuf, mode) == 0x60);
static_assert(sizeof(Stringbuf) == 0x68);

struct ClassTypeRecord {
    const void* vtable;
    const char* name;
};

struct SiTypeRecord {
    const void* vtable;
    const char* name;
    const void* base;
};

static_assert(sizeof(SiTypeRecord) == sizeof(LibcException::TypeRecord));

constinit const ClassTypeRecord StreambufTypeInfo {
    &_ZTVN10__cxxabiv117__class_type_infoE_nid_postfix.destroy,
    "NSt3__115basic_streambufIcNS_11char_traitsIcEEEE",
};

constinit const SiTypeRecord StringbufTypeInfo {
    &_ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix.destroy,
    "NSt3__115basic_stringbufIcNS_11char_traitsIcEENS_9allocatorIcEEEE",
    &StreambufTypeInfo,
};

[[noreturn]] void Inaccessible() {
    throw std::invalid_argument("libc++ stringbuf: inaccessible guest object");
}

template <typename T>
T Read(const T* address) {
    T value{};
    if (!GuestPtr<const T>(address).CopyIn(value)) Inaccessible();
    return value;
}

template <typename T>
void Write(T* address, const T& value) {
    if (!GuestPtr<T>(address).CopyOut(value)) Inaccessible();
}

void StorePointersAndStorage(Stringbuf* guest, const Stringbuf& stream) {
    constexpr auto First = offsetof(Stringbuf, getStart);
    constexpr auto Last = offsetof(Stringbuf, mode);
    if (!GuestBytes(reinterpret_cast<std::byte*>(guest) + First).CopyOut(
            reinterpret_cast<const std::byte*>(&stream) + First, Last - First)) {
        Inaccessible();
    }
}

void StorePointers(Stringbuf* guest, const Stringbuf& stream) {
    constexpr auto First = offsetof(Stringbuf, getStart);
    constexpr auto Last = offsetof(Stringbuf, storage);
    if (!GuestBytes(reinterpret_cast<std::byte*>(guest) + First).CopyOut(
            reinterpret_cast<const std::byte*>(&stream) + First, Last - First)) {
        Inaccessible();
    }
    Write(&guest->highWater, stream.highWater);
}

struct DecodedString {
    std::uint64_t allocation;
    std::uint64_t size;
    char* data;
    bool isLong;
};

DecodedString Decode(const Representation& representation, char* guestStorage) {
    const auto flags = static_cast<unsigned char>(representation[0]);
    if ((flags & LongFlag) == 0) {
        const DecodedString result{InlineAllocation, static_cast<std::uint64_t>(flags >> 1), guestStorage + 1, false};
        if (result.size >= result.allocation) throw std::invalid_argument("libc++ stringbuf: invalid short string");
        return result;
    }
    const auto fields = std::bit_cast<LongString>(representation);
    const DecodedString result{fields.flaggedAllocation & ~LongFlag, fields.size, fields.data, true};
    if (result.size >= result.allocation || result.data == nullptr) throw std::invalid_argument("libc++ stringbuf: invalid long string");
    return result;
}

void CopyGuest(char* destination, const char* source, std::uint64_t size) {
    std::array<char, 4096> block;
    for (std::uint64_t copied = 0; copied < size;) {
        const auto count = std::min<std::uint64_t>(block.size(), size - copied);
        if (!GuestBytes(source + copied).CopyIn(block.data(), count) ||
            !GuestBytes(destination + copied).CopyOut(block.data(), count)) {
            Inaccessible();
        }
        copied += count;
    }
}

void FillZeros(char* destination, std::uint64_t size) {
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

bool LessAddress(const char* left, const char* right) {
    return reinterpret_cast<std::uintptr_t>(left) < reinterpret_cast<std::uintptr_t>(right);
}

std::uint64_t SpanBytes(const char* first, const char* last) {
    const auto start = reinterpret_cast<std::uintptr_t>(first);
    const auto finish = reinterpret_cast<std::uintptr_t>(last);
    if (finish < start) Inaccessible();
    return static_cast<std::uint64_t>(finish - start);
}

void APS5_VABI StringbufDestroy(void* self) {
    auto* const guest = static_cast<Stringbuf*>(self);
    auto stream = Read(guest);
    const auto flags = static_cast<unsigned char>(stream.storage[0]);
    if ((flags & LongFlag) != 0) {
        const auto fields = std::bit_cast<LongString>(stream.storage);
        if (fields.data != nullptr) _ZdlPv_nid_postfix(fields.data);
    }
    if (stream.locale.imp != nullptr) {
        _ZNSt3__16localeD1Ev_nid_postfix(&stream.locale);
    }
}

void APS5_VABI StringbufDelete(void* self) {
    StringbufDestroy(self);
    _ZdlPv_nid_postfix(self);
}

void APS5_VABI StringbufImbue(void*, const void*) {}

LibcxxStreamPosition APS5_VABI StringbufSeekoff(void* self, std::int64_t offset, std::int32_t direction, std::uint32_t which) {
    auto* const guest = static_cast<Stringbuf*>(self);
    auto stream = Read(guest);
    if (LessAddress(stream.highWater, stream.putCurrent)) {
        stream.highWater = stream.putCurrent;
        Write(&guest->highWater, stream.highWater);
    }
    const bool seekIn = (which & Input) != 0;
    const bool seekOut = (which & Output) != 0;
    if ((!seekIn && !seekOut) || (seekIn && seekOut && direction == SeekCurrent)) return {{}, -1};
    if ((seekIn && (stream.mode & Input) == 0) || (seekOut && (stream.mode & Output) == 0)) return {{}, -1};

    char* const base = seekIn ? stream.getStart : stream.putStart;
    if (base == nullptr && stream.highWater != nullptr) return {{}, -1};
    const auto maxOffset = base == nullptr ? std::uint64_t{0} : SpanBytes(base, stream.highWater);

    std::int64_t origin = 0;
    if (direction == SeekBegin) {
        origin = 0;
    } else if (direction == SeekCurrent) {
        char* const current = seekIn ? stream.getCurrent : stream.putCurrent;
        if (base == nullptr) {
            if (current != nullptr) return {{}, -1};
            origin = 0;
        } else {
            const auto distance = SpanBytes(base, current);
            if (distance > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) return {{}, -1};
            origin = static_cast<std::int64_t>(distance);
        }
    } else if (direction == SeekEnd) {
        if (maxOffset > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) return {{}, -1};
        origin = static_cast<std::int64_t>(maxOffset);
    } else {
        return {{}, -1};
    }

    if ((offset > 0 && origin > std::numeric_limits<std::int64_t>::max() - offset) ||
        (offset < 0 && origin < std::numeric_limits<std::int64_t>::min() - offset)) {
        return {{}, -1};
    }
    const std::int64_t target = origin + offset;
    if (target < 0 || static_cast<std::uint64_t>(target) > maxOffset) return {{}, -1};
    if (target != 0 && ((seekIn && stream.getStart == nullptr) || (seekOut && stream.putStart == nullptr))) return {{}, -1};

    if (seekIn) {
        stream.getCurrent = stream.getStart + target;
        stream.getEnd = stream.highWater;
    }
    if (seekOut) {
        stream.putCurrent = stream.putStart + target;
    }
    StorePointers(guest, stream);
    return {{}, target};
}

LibcxxStreamPosition APS5_VABI StringbufSeekpos(void* self, LibcxxStreamPosition position, std::uint32_t which) {
    return StringbufSeekoff(self, position.offset, SeekBegin, which);
}

int APS5_VABI StringbufUnderflow(void* self) {
    auto* const guest = static_cast<Stringbuf*>(self);
    auto stream = Read(guest);
    bool changed = false;
    if (LessAddress(stream.highWater, stream.putCurrent)) {
        stream.highWater = stream.putCurrent;
        changed = true;
    }
    if ((stream.mode & Input) != 0) {
        if (LessAddress(stream.getEnd, stream.highWater)) {
            stream.getEnd = stream.highWater;
            changed = true;
        }
        if (changed) StorePointers(guest, stream);
        if (LessAddress(stream.getCurrent, stream.getEnd)) {
            return static_cast<int>(Read(reinterpret_cast<const unsigned char*>(stream.getCurrent)));
        }
        return GuestEof;
    }
    if (changed) Write(&guest->highWater, stream.highWater);
    return GuestEof;
}

int APS5_VABI StringbufUflow(void* self) {
    auto* const guest = static_cast<Stringbuf*>(self);
    const auto methods = Read(Read(&guest->vtable));
    if (methods.underflow == nullptr) Inaccessible();
    if (methods.underflow(self) == GuestEof) return GuestEof;
    auto* const current = Read(&guest->getCurrent);
    const auto value = Read(reinterpret_cast<const unsigned char*>(current));
    Write(&guest->getCurrent, current + 1);
    return static_cast<int>(value);
}

std::int64_t APS5_VABI StringbufXsgetn(void* self, char* destination, std::int64_t count) {
    if (count <= 0) return 0;
    auto* const guest = static_cast<Stringbuf*>(self);
    std::int64_t copied = 0;
    while (copied < count) {
        const auto current = Read(&guest->getCurrent);
        const auto end = Read(&guest->getEnd);
        if (LessAddress(current, end)) {
            const auto available = SpanBytes(current, end);
            const auto chunk = std::min<std::uint64_t>(available, static_cast<std::uint64_t>(count - copied));
            CopyGuest(destination + copied, current, chunk);
            Write(&guest->getCurrent, current + chunk);
            copied += static_cast<std::int64_t>(chunk);
            continue;
        }
        const auto methods = Read(Read(&guest->vtable));
        if (methods.underflow == nullptr) Inaccessible();
        const int next = methods.underflow(self);
        if (next == GuestEof) break;
        const auto refilled = Read(&guest->getCurrent);
        const auto refilledEnd = Read(&guest->getEnd);
        if (LessAddress(refilled, refilledEnd)) continue;
        const auto byte = static_cast<char>(next);
        Write(destination + copied, byte);
        ++copied;
    }
    return copied;
}

int APS5_VABI StringbufPbackfail(void* self, int character) {
    auto* const guest = static_cast<Stringbuf*>(self);
    auto stream = Read(guest);
    bool changed = false;
    if (LessAddress(stream.highWater, stream.putCurrent)) {
        stream.highWater = stream.putCurrent;
        changed = true;
    }
    if (LessAddress(stream.getStart, stream.getCurrent)) {
        if (character == GuestEof) {
            --stream.getCurrent;
            StorePointers(guest, stream);
            return 0;
        }
        const auto previous = Read(reinterpret_cast<const unsigned char*>(stream.getCurrent - 1));
        const auto wanted = static_cast<unsigned char>(character);
        if ((stream.mode & Output) != 0 || previous == wanted) {
            --stream.getCurrent;
            if ((stream.mode & Output) != 0) Write(stream.getCurrent, static_cast<char>(wanted));
            StorePointers(guest, stream);
            return static_cast<int>(wanted);
        }
    }
    if (changed) Write(&guest->highWater, stream.highWater);
    return GuestEof;
}

int APS5_VABI StringbufOverflow(void* self, int character) {
    if (character == GuestEof) return 0;
    auto* const guest = static_cast<Stringbuf*>(self);
    auto* const guestStorage = reinterpret_cast<char*>(self) + offsetof(Stringbuf, storage);
    auto stream = Read(guest);
    if ((stream.mode & Output) == 0) return GuestEof;
    if (LessAddress(stream.highWater, stream.putCurrent)) stream.highWater = stream.putCurrent;

    std::unique_ptr<char, decltype(&_ZdlPv_nid_postfix)> grown{nullptr, &_ZdlPv_nid_postfix};
    char* replaced = nullptr;

    if (stream.putCurrent == stream.putEnd) {
        const auto current = Decode(stream.storage, guestStorage);
        const auto ninp = stream.getStart != nullptr ? SpanBytes(stream.getStart, stream.getCurrent) : std::uint64_t{0};
        const auto nout = stream.putStart != nullptr ? SpanBytes(stream.putStart, stream.putCurrent) : std::uint64_t{0};
        const auto nhm = stream.putStart != nullptr ? SpanBytes(stream.putStart, stream.highWater) : std::uint64_t{0};
        const auto used = std::max(nhm, nout);

        char* data = nullptr;
        std::uint64_t capacity = 0;
        if (!current.isLong && stream.putEnd == nullptr && used < InlineAllocation - 1) {
            data = guestStorage + 1;
            capacity = InlineAllocation - 1;
            std::fill(stream.storage.begin() + 1 + used, stream.storage.begin() + 1 + capacity + 1, '\0');
            stream.storage[0] = static_cast<char>(capacity << 1);
        } else {
            const auto allocation = GrownAllocation(current.allocation, used + 1);
            grown.reset(static_cast<char*>(_Znwm_nid_postfix(allocation)));
            data = grown.get();
            capacity = allocation - 1;
            if (used > 0) CopyGuest(data, current.data, used);
            FillZeros(data + used, capacity - used + 1);
            if (current.isLong) replaced = current.data;
            stream.storage = std::bit_cast<Representation>(LongString{allocation | LongFlag, capacity, data});
        }

        stream.putStart = data;
        stream.putCurrent = data + nout;
        stream.putEnd = data + capacity;
        stream.highWater = data + nhm;
        if ((stream.mode & Input) != 0) {
            stream.getStart = data;
            stream.getCurrent = data + ninp;
            stream.getEnd = stream.highWater;
        }
        StorePointersAndStorage(guest, stream);
        grown.release();
        if (replaced != nullptr) _ZdlPv_nid_postfix(replaced);
    }

    const auto byte = static_cast<unsigned char>(character);
    Write(stream.putCurrent, static_cast<char>(byte));
    ++stream.putCurrent;
    if (LessAddress(stream.highWater, stream.putCurrent)) stream.highWater = stream.putCurrent;
    if ((stream.mode & Input) != 0) stream.getEnd = stream.highWater;
    StorePointers(guest, stream);
    return static_cast<int>(byte);
}

std::int64_t APS5_VABI StringbufXsputn(void* self, const char* source, std::int64_t count) {
    if (count <= 0) return 0;
    auto* const guest = static_cast<Stringbuf*>(self);
    std::int64_t written = 0;
    while (written < count) {
        const auto current = Read(&guest->putCurrent);
        const auto end = Read(&guest->putEnd);
        if (LessAddress(current, end)) {
            const auto available = SpanBytes(current, end);
            const auto chunk = std::min<std::uint64_t>(available, static_cast<std::uint64_t>(count - written));
            CopyGuest(current, source + written, chunk);
            Write(&guest->putCurrent, current + chunk);
            written += static_cast<std::int64_t>(chunk);
            continue;
        }
        const auto methods = Read(Read(&guest->vtable));
        if (methods.overflow == nullptr) Inaccessible();
        const auto byte = Read(reinterpret_cast<const unsigned char*>(source + written));
        if (methods.overflow(self, static_cast<int>(byte)) == GuestEof) break;
        ++written;
    }
    return written;
}

}

extern "C" {

extern constinit const GuestLocale::StringbufVtable _ZTVNSt3__115basic_stringbufIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix {
    0,
    &StringbufTypeInfo,
    {
        StringbufDestroy,
        StringbufDelete,
        StringbufImbue,
        _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6setbufEPcl_nid_postfix,
        StringbufSeekoff,
        StringbufSeekpos,
        _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE4syncEv_nid_postfix,
        _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE9showmanycEv_nid_postfix,
        StringbufXsgetn,
        StringbufUnderflow,
        StringbufUflow,
        StringbufPbackfail,
        StringbufXsputn,
        StringbufOverflow,
    },
};

}
