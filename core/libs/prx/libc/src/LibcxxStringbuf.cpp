#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <array>
#include <cstring>
#include <limits>
#include <memory>
#include <stdexcept>

namespace {

struct Stringbuf {
    const void* vtable;
    const void* locale;
    const char* getStart;
    const char* getCurrent;
    const char* getEnd;
    const char* putStart;
    const char* putCurrent;
    const char* putEnd;
    std::array<char, 24> storage;
    const char* highWater;
    std::uint32_t mode;
};

struct ShortString {
    unsigned char sizeShifted;
    std::array<char, 23> data;
};

struct LongString {
    std::size_t allocationWithFlag;
    std::size_t size;
    char* data;
};

static_assert(offsetof(Stringbuf, getStart) == 0x10 && offsetof(Stringbuf, getEnd) == 0x20);
static_assert(offsetof(Stringbuf, putStart) == 0x28 && offsetof(Stringbuf, putCurrent) == 0x30);
static_assert(offsetof(Stringbuf, highWater) == 0x58 && offsetof(Stringbuf, mode) == 0x60);
static_assert(sizeof(ShortString) == 24 && sizeof(LongString) == 24);

constexpr std::uint32_t Input = 0x08;
constexpr std::uint32_t Output = 0x10;

}

extern "C" void* APS5_VABI _ZNKSt3__115basic_stringbufIcNS_11char_traitsIcEENS_9allocatorIcEEE3strEv_nid_postfix(void* result, void* self) {
    auto* const guest = static_cast<Stringbuf*>(self);
    Stringbuf stream{};
    if (!GuestCopyIn_nid_no_patch(&stream, guest, sizeof(stream)))
        throw std::invalid_argument("libc++ stringbuf: unreadable buffer");

    const char* first = nullptr;
    const char* last = nullptr;
    bool advanceHighWater = false;
    if ((stream.mode & Output) != 0) {
        first = stream.putStart;
        last = stream.highWater;
        advanceHighWater = reinterpret_cast<std::uintptr_t>(last) < reinterpret_cast<std::uintptr_t>(stream.putCurrent);
        if (advanceHighWater)
            last = stream.putCurrent;
    } else if ((stream.mode & Input) != 0) {
        first = stream.getStart;
        last = stream.getEnd;
    }

    const auto firstAddress = reinterpret_cast<std::uintptr_t>(first);
    const auto lastAddress = reinterpret_cast<std::uintptr_t>(last);
    const auto size = lastAddress - firstAddress;
    constexpr std::size_t AllocationMask = 7;
    if (lastAddress < firstAddress || size >= std::numeric_limits<std::size_t>::max() - AllocationMask)
        _ZSt14_Xlength_errorPKc_nid_postfix("basic_string");

    ShortString shortString{};
    auto* const highWater = advanceHighWater ? &guest->highWater : nullptr;
    const auto highWaterBytes = advanceHighWater ? sizeof(last) : 0;
    const GuestArena::HostWrite resultAccess(result, sizeof(shortString));
    const GuestArena::HostWrite highWaterAccess(highWater, highWaterBytes);
    const auto checkOutputs = [&] {
        if (!resultAccess.Open() || !GuestWritable_nid_no_patch(result, sizeof(shortString)))
            throw std::invalid_argument("libc++ stringbuf: unwritable string result");
        if (advanceHighWater && (!highWaterAccess.Open() || !GuestWritable_nid_no_patch(highWater, highWaterBytes)))
            throw std::invalid_argument("libc++ stringbuf: unwritable high water mark");
    };
    checkOutputs();

    LongString longString{};
    const void* completed = &shortString;
    std::unique_ptr<char, decltype(&_ZdlPv_nid_postfix)> data{nullptr, &_ZdlPv_nid_postfix};
    if (size < shortString.data.size()) {
        shortString.sizeShifted = static_cast<unsigned char>(size << 1);
        if (!GuestCopyIn_nid_no_patch(shortString.data.data(), first, size))
            throw std::invalid_argument("libc++ stringbuf: unreadable short string");
    } else {
        if (!GuestReadable_nid_no_patch(first, size))
            throw std::invalid_argument("libc++ stringbuf: unreadable string data");

        constexpr std::size_t SmallestLongAllocation = 26;
        const auto allocation = size == shortString.data.size() ? SmallestLongAllocation : (size | AllocationMask) + 1;
        data.reset(static_cast<char*>(_Znwm_nid_postfix(allocation)));
        const GuestArena::HostWrite dataAccess(data.get(), size + 1);
        if (!dataAccess.Open() || !GuestWritable_nid_no_patch(data.get(), size + 1))
            throw std::invalid_argument("libc++ stringbuf: unwritable string data");
        Stringbuf current{};
        if (!GuestCopyIn_nid_no_patch(&current, guest, sizeof(current)) ||
            std::memcmp(&current, &stream, sizeof(current)) != 0)
            throw std::invalid_argument("libc++ stringbuf: buffer changed during allocation");
        if (!GuestCopyIn_nid_no_patch(data.get(), first, size))
            throw std::invalid_argument("libc++ stringbuf: unreadable string data");

        data.get()[size] = '\0';
        longString = {allocation | 1, size, data.get()};
        completed = &longString;
    }

    checkOutputs();
    const auto restore = [](void* destination, const void* source, std::size_t bytes) {
        try {
            return GuestCopyOut_nid_no_patch(destination, source, bytes);
        } catch (...) {
            return false;
        }
    };
    ShortString previousResult{};
    bool canRestoreResult = false;
    try {
        canRestoreResult = GuestCopyIn_nid_no_patch(&previousResult, result, sizeof(previousResult));
    } catch (...) {
    }
    const char* const previousHighWater = stream.highWater;
    if (advanceHighWater && !GuestCopyOut_nid_no_patch(highWater, &last, highWaterBytes)) {
        static_cast<void>(restore(highWater, &previousHighWater, highWaterBytes));
        throw std::invalid_argument("libc++ stringbuf: unwritable high water mark");
    }
    if (!GuestCopyOut_nid_no_patch(result, completed, sizeof(shortString))) {
        const bool restored = canRestoreResult && restore(result, &previousResult, sizeof(previousResult));
        if (!restored) data.release();
        if (advanceHighWater) static_cast<void>(restore(highWater, &previousHighWater, highWaterBytes));
        throw std::invalid_argument("libc++ stringbuf: unwritable string result");
    }
    data.release();
    return result;
}
