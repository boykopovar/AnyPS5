#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <array>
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

    const GuestArena::HostWrite resultAccess(result, sizeof(ShortString));
    if (!resultAccess.Open() || !GuestWritable_nid_no_patch(result, sizeof(ShortString)))
        throw std::invalid_argument("libc++ stringbuf: unwritable string result");

    const char* first = nullptr;
    const char* last = nullptr;
    if ((stream.mode & Output) != 0) {
        first = stream.putStart;
        last = stream.highWater;
        if (reinterpret_cast<std::uintptr_t>(last) < reinterpret_cast<std::uintptr_t>(stream.putCurrent)) {
            last = stream.putCurrent;
            const GuestArena::HostWrite highWaterAccess(&guest->highWater, sizeof(last));
            if (!highWaterAccess.Open() || !GuestWritable_nid_no_patch(&guest->highWater, sizeof(last)) ||
                !GuestCopyOut_nid_no_patch(&guest->highWater, &last, sizeof(last)))
                throw std::invalid_argument("libc++ stringbuf: unwritable high water mark");
        }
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
    if (size < shortString.data.size()) {
        shortString.sizeShifted = static_cast<unsigned char>(size << 1);
        if (!GuestCopyIn_nid_no_patch(shortString.data.data(), first, size) ||
            !GuestCopyOut_nid_no_patch(result, &shortString, sizeof(shortString)))
            throw std::invalid_argument("libc++ stringbuf: inaccessible short string");
        return result;
    }

    if (!GuestReadable_nid_no_patch(first, size))
        throw std::invalid_argument("libc++ stringbuf: unreadable string data");

    constexpr std::size_t SmallestLongAllocation = 26;
    const auto allocation = size == shortString.data.size() ? SmallestLongAllocation : (size | AllocationMask) + 1;
    std::unique_ptr<char, decltype(&_ZdlPv_nid_postfix)> data{
        static_cast<char*>(_Znwm_nid_postfix(allocation)), &_ZdlPv_nid_postfix,
    };
    if (!GuestCopyIn_nid_no_patch(data.get(), first, size))
        throw std::invalid_argument("libc++ stringbuf: unreadable string data");

    data.get()[size] = '\0';
    const LongString longString{allocation | 1, size, data.get()};
    if (!GuestCopyOut_nid_no_patch(result, &longString, sizeof(longString)))
        throw std::invalid_argument("libc++ stringbuf: unwritable string result");

    data.release();
    return result;
}
