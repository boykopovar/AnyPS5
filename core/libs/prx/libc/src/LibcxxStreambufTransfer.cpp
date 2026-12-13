#include "prx/libc/include/LibcxxStreambufTransfer.hpp"
#include "prx/libc/include/General.hpp"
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

bool CopyBuffered(char* destination, const char* source, std::size_t bytes, char** cursor, char* next) {
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
    if (!GuestReadable_nid_no_patch(source, bytes))
        return false;
    const GuestArena::HostWrite write(destination, bytes);
    if (!write.Open() || !GuestWritable_nid_no_patch(destination, bytes))
        return false;
    const GuestArena::HostWrite advance(cursor, sizeof(next));
    if (!advance.Open() || !GuestWritable_nid_no_patch(cursor, sizeof(next)))
        return false;
    std::memmove(destination, source, bytes);
    std::memcpy(cursor, &next, sizeof(next));
    return true;
}

}

extern "C" {

int APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE5uflowEv_nid_postfix(LibcxxStreambuf* self) {
    const auto underflow = ReadVirtual(ReadGuest(self), &LibcxxStreambufVtable::underflow);
    const auto result = underflow(self);
    if (result == GuestEof)
        return result;
    const auto cursor = GuestPtr<char*>(&self->getCurrent);
    char* current = nullptr;
    if (!cursor.CopyIn(current))
        GuestFault_nid_no_patch(__func__);
    const auto next = reinterpret_cast<char*>(reinterpret_cast<std::uintptr_t>(current) + 1);
    unsigned char value{};
    if (!cursor.CopyOut(next) || !GuestPtr<const unsigned char>(current).CopyIn(value))
        GuestFault_nid_no_patch(__func__);
    return value;
}

std::int64_t APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsgetnEPcl_nid_postfix(
    LibcxxStreambuf* self, char* destination, std::int64_t count) {
    std::int64_t transferred = 0;
    while (transferred < count) {
        const auto stream = ReadGuest(self);
        const auto buffered = BufferedBytes(stream.getCurrent, stream.getEnd, count - transferred);
        if (buffered != 0) {
            const auto bytes = std::min<std::size_t>(buffered, std::numeric_limits<int>::max());
            if (!CopyBuffered(destination + transferred, stream.getCurrent, bytes,
                              &self->getCurrent, stream.getCurrent + bytes))
                break;
            transferred += static_cast<std::int64_t>(bytes);
        } else {
            auto* const output = reinterpret_cast<unsigned char*>(destination + transferred);
            const GuestArena::HostWrite write(output, 1);
            if (!write.Open() || !GuestWritable_nid_no_patch(output, 1))
                break;
            const auto uflow = ReadVirtual(stream, &LibcxxStreambufVtable::uflow);
            const auto value = uflow(self);
            if (value == GuestEof)
                break;
            *output = static_cast<unsigned char>(value);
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
            if (!CopyBuffered(stream.putCurrent, source + transferred, bytes,
                              &self->putCurrent, stream.putCurrent + bytes))
                break;
            transferred += static_cast<std::int64_t>(bytes);
        } else {
            unsigned char value{};
            if (!GuestPtr<const unsigned char>(source + transferred).CopyIn(value))
                break;
            const auto overflow = ReadVirtual(stream, &LibcxxStreambufVtable::overflow);
            if (overflow(self, value) == GuestEof)
                break;
            ++transferred;
        }
    }
    return transferred;
}

}
