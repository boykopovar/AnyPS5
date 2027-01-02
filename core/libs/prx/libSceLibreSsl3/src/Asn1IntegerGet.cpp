#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace {

constexpr int Asn1Library = 13;
constexpr int TooLarge = 223;
constexpr int TooSmall = 224;
constexpr int WrongIntegerType = 225;
constexpr int PositiveInteger = 2;
constexpr int NegativeInteger = 0x102;

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() { errno = saved; }
};

std::int64_t Fail(int reason) {
    LibreSslPutError_nid_no_patch(Asn1Library, 0xfff, reason);
    return -1;
}

}

extern "C" std::int64_t APS5_VABI ASN1_INTEGER_get_nid_disambig1_nid_postfix(const Asn1String* value) {
    if (!value) return 0;
    Asn1String integer{};
    {
        ErrnoGuard guard;
        if (!GuestCopyIn_nid_no_patch(&integer, value, sizeof(integer))) NotImplemented_nid_no_patch(__func__);
    }
    if (integer.length < 0) return -1;
    if (integer.type != PositiveInteger && integer.type != NegativeInteger) return Fail(WrongIntegerType);
    if (!integer.data) return 0;
    std::uint64_t magnitude = 0;
    unsigned char chunk[64];
    for (int offset = 0; offset < integer.length;) {
        const int count = std::min(static_cast<int>(sizeof(chunk)), integer.length - offset);
        {
            ErrnoGuard guard;
            if (!GuestCopyIn_nid_no_patch(chunk, integer.data + offset, static_cast<std::size_t>(count)))
                NotImplemented_nid_no_patch(__func__);
        }
        for (int index = 0; index < count; ++index) {
            if (magnitude > std::numeric_limits<std::uint64_t>::max() >> 8) return Fail(TooLarge);
            magnitude = magnitude << 8 | chunk[index];
        }
        offset += count;
    }
    const auto largest = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
    if (integer.type == NegativeInteger) {
        if (magnitude > largest + 1) return Fail(TooSmall);
        return magnitude == 0 ? 0 : -static_cast<std::int64_t>(magnitude - 1) - 1;
    }
    if (magnitude > largest) return Fail(TooLarge);
    return static_cast<std::int64_t>(magnitude);
}
