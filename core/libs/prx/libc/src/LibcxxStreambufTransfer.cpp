#include "prx/libc/include/LibcxxStreambufTransfer.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include <algorithm>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace {

constexpr int GuestEof = -1;

template <typename T>
T ReadGuest(const T* address) {
    T value{};
    if (!GuestPtr<const T>(address).CopyIn(value))
        throw std::invalid_argument("libc++ streambuf: unreadable guest data");
    return value;
}

template <typename TChar, typename Method>
Method ReadVirtual(const LibcxxBasicStreambuf<TChar>& stream, Method LibcxxBasicStreambufVtable<TChar>::*slot) {
    const auto method = ReadGuest(stream.vtable).*slot;
    if (method == nullptr)
        throw std::invalid_argument("libc++ streambuf: missing virtual function");
    return method;
}

template <typename TChar>
std::size_t BufferedCount(const TChar* current, const TChar* end, std::int64_t count) {
    const auto first = reinterpret_cast<std::uintptr_t>(current);
    const auto last = reinterpret_cast<std::uintptr_t>(end);
    return first < last ? std::min<std::size_t>((last - first) / sizeof(TChar), static_cast<std::size_t>(count)) : 0;
}

template <typename TChar>
bool CopyBuffered(TChar* destination, const TChar* source, std::size_t count, TChar** cursor, TChar* next) {
    const auto bytes = count * sizeof(TChar);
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

template <typename TChar>
int Uflow(LibcxxBasicStreambuf<TChar>* self, const char* function) {
    const auto underflow = ReadVirtual(ReadGuest(self), &LibcxxBasicStreambufVtable<TChar>::underflow);
    const auto result = underflow(self);
    if (result == GuestEof)
        return result;
    const auto cursor = GuestPtr<TChar*>(&self->getCurrent);
    TChar* current = nullptr;
    if (!cursor.CopyIn(current))
        GuestFault_nid_no_patch(function);
    const auto next = reinterpret_cast<TChar*>(reinterpret_cast<std::uintptr_t>(current) + sizeof(TChar));
    TChar value{};
    if (!cursor.CopyOut(next) || !GuestPtr<const TChar>(current).CopyIn(value))
        GuestFault_nid_no_patch(function);
    return static_cast<std::make_unsigned_t<TChar>>(value);
}

template <typename TChar>
std::int64_t Get(LibcxxBasicStreambuf<TChar>* self, TChar* destination, std::int64_t count) {
    std::int64_t transferred = 0;
    while (transferred < count) {
        const auto stream = ReadGuest(self);
        const auto buffered = BufferedCount<TChar>(stream.getCurrent, stream.getEnd, count - transferred);
        if (buffered != 0) {
            const auto step = std::min<std::size_t>(buffered, std::numeric_limits<int>::max());
            if (!CopyBuffered<TChar>(destination + transferred, stream.getCurrent, step,
                                     &self->getCurrent, stream.getCurrent + step))
                break;
            transferred += static_cast<std::int64_t>(step);
        } else {
            auto* const output = destination + transferred;
            const GuestArena::HostWrite write(output, sizeof(TChar));
            if (!write.Open() || !GuestWritable_nid_no_patch(output, sizeof(TChar)))
                break;
            const auto uflow = ReadVirtual(stream, &LibcxxBasicStreambufVtable<TChar>::uflow);
            const auto value = uflow(self);
            if (value == GuestEof)
                break;
            *output = static_cast<TChar>(value);
            ++transferred;
        }
    }
    return transferred;
}

template <typename TChar>
std::int64_t Put(LibcxxBasicStreambuf<TChar>* self, const TChar* source, std::int64_t count) {
    std::int64_t transferred = 0;
    while (transferred < count) {
        const auto stream = ReadGuest(self);
        const auto step = BufferedCount<TChar>(stream.putCurrent, stream.putEnd, count - transferred);
        if (step != 0) {
            if (!CopyBuffered<TChar>(stream.putCurrent, source + transferred, step,
                                     &self->putCurrent, stream.putCurrent + step))
                break;
            transferred += static_cast<std::int64_t>(step);
        } else {
            TChar value{};
            if (!GuestPtr<const TChar>(source + transferred).CopyIn(value))
                break;
            const auto overflow = ReadVirtual(stream, &LibcxxBasicStreambufVtable<TChar>::overflow);
            if (overflow(self, static_cast<std::make_unsigned_t<TChar>>(value)) == GuestEof)
                break;
            ++transferred;
        }
    }
    return transferred;
}

}

extern "C" {

int APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE5uflowEv_nid_postfix(LibcxxStreambuf* self) {
    return Uflow(self, __func__);
}

std::int64_t APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsgetnEPcl_nid_postfix(
    LibcxxStreambuf* self, char* destination, std::int64_t count) {
    return Get(self, destination, count);
}

std::int64_t APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsputnEPKcl_nid_postfix(
    LibcxxStreambuf* self, const char* source, std::int64_t count) {
    return Put(self, source, count);
}

int APS5_VABI _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEE5uflowEv_nid_postfix(LibcxxWideStreambuf* self) {
    return Uflow(self, __func__);
}

std::int64_t APS5_VABI _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEE6xsgetnEPwl_nid_postfix(
    LibcxxWideStreambuf* self, char16_t* destination, std::int64_t count) {
    return Get(self, destination, count);
}

std::int64_t APS5_VABI _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEE6xsputnEPKwl_nid_postfix(
    LibcxxWideStreambuf* self, const char16_t* source, std::int64_t count) {
    return Put(self, source, count);
}

}
