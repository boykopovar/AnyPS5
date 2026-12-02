#include "prx/libc/include/LibcxxStreambufTransfer.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include <algorithm>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace {

constexpr int GuestEof = -1;

template <typename T>
T ReadGuest(const T* address) {
    T value{};
    if (!GuestPtr<const T>(address).CopyIn(value))
        throw std::invalid_argument("libc++ streambuf: unreadable guest data");
    return value;
}

template <typename Method>
Method ReadVirtual(const LibcxxStreambuf& stream, Method LibcxxStreambufVtable::*slot) {
    const auto method = ReadGuest(stream.vtable).*slot;
    if (method == nullptr)
        throw std::invalid_argument("libc++ streambuf: missing virtual function");
    return method;
}

std::size_t BufferedBytes(const char* current, const char* end, std::int64_t count) {
    const auto first = reinterpret_cast<std::uintptr_t>(current);
    const auto last = reinterpret_cast<std::uintptr_t>(end);
    return first < last ? std::min<std::size_t>(last - first, static_cast<std::size_t>(count)) : 0;
}

void CopyBuffered(char* destination, const char* source, std::size_t bytes) {
    if (!GuestReadable_nid_no_patch(source, bytes))
        throw std::invalid_argument("libc++ streambuf: unreadable source range");
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
    const GuestArena::HostWrite write(destination, bytes);
    if (!write.Open() || !GuestWritable_nid_no_patch(destination, bytes))
        throw std::invalid_argument("libc++ streambuf: unwritable destination range");
    std::memmove(destination, source, bytes);
}

void StoreCursor(char** slot, char* value) {
    if (!GuestPtr<char*>(slot).CopyOut(value))
        throw std::invalid_argument("libc++ streambuf: unwritable cursor");
}

}

extern "C" {

int APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE5uflowEv_nid_postfix(LibcxxStreambuf* self) {
    const auto underflow = ReadVirtual(ReadGuest(self), &LibcxxStreambufVtable::underflow);
    if (underflow(self) == GuestEof)
        return GuestEof;
    auto* const current = ReadGuest(&self->getCurrent);
    const auto value = ReadGuest(current);
    StoreCursor(&self->getCurrent, current + 1);
    return static_cast<unsigned char>(value);
}

std::int64_t APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsgetnEPcl_nid_postfix(
    LibcxxStreambuf* self, char* destination, std::int64_t count) {
    std::int64_t transferred = 0;
    while (transferred < count) {
        const auto stream = ReadGuest(self);
        const auto buffered = BufferedBytes(stream.getCurrent, stream.getEnd, count - transferred);
        if (buffered != 0) {
            const auto bytes = std::min<std::size_t>(buffered, std::numeric_limits<int>::max());
            CopyBuffered(destination + transferred, stream.getCurrent, bytes);
            StoreCursor(&self->getCurrent, stream.getCurrent + bytes);
            transferred += static_cast<std::int64_t>(bytes);
        } else {
            const auto uflow = ReadVirtual(stream, &LibcxxStreambufVtable::uflow);
            const auto value = uflow(self);
            if (value == GuestEof)
                break;
            if (!GuestPtr<unsigned char>(destination + transferred).CopyOut(static_cast<unsigned char>(value)))
                throw std::invalid_argument("libc++ streambuf: unwritable destination byte");
            ++transferred;
        }
    }
    return transferred;
}

std::int64_t APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsputnEPKcl_nid_postfix(
    LibcxxStreambuf* self, const char* source, std::int64_t count) {
    std::int64_t transferred = 0;
    while (transferred < count) {
        const auto stream = ReadGuest(self);
        const auto bytes = BufferedBytes(stream.putCurrent, stream.putEnd, count - transferred);
        if (bytes != 0) {
            CopyBuffered(stream.putCurrent, source + transferred, bytes);
            StoreCursor(&self->putCurrent, stream.putCurrent + bytes);
            transferred += static_cast<std::int64_t>(bytes);
        } else {
            const auto value = static_cast<unsigned char>(ReadGuest(source + transferred));
            const auto overflow = ReadVirtual(stream, &LibcxxStreambufVtable::overflow);
            if (overflow(self, value) == GuestEof)
                break;
            ++transferred;
        }
    }
    return transferred;
}

}
