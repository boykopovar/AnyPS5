#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_GUESTFILENAME_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_GUESTFILENAME_HPP

#include <string>
#include <string_view>

namespace GuestFileName {

constexpr char Utf8PrivateLead = '\xEF';
constexpr unsigned char Utf8PrivateMiddle = 0x80;
constexpr unsigned char Utf8Continuation = 0x80;
constexpr unsigned char Utf8ContinuationBits = 6;
constexpr unsigned char Utf8ContinuationMask = 0x3F;

constexpr bool RefusedByWindows(unsigned char character) {
    constexpr std::string_view refused = "\"*:<>?|";
    return (character != 0 && character < 0x20) || (character < 0x80 && refused.find(static_cast<char>(character)) != std::string_view::npos);
}

inline std::string ToWindows(std::string_view guest) {
    std::string host;
    host.reserve(guest.size());
    for (const char character : guest) {
        const auto value = static_cast<unsigned char>(character);
        if (!RefusedByWindows(value)) {
            host += character;
            continue;
        }
        host += Utf8PrivateLead;
        host += static_cast<char>(Utf8PrivateMiddle | (value >> Utf8ContinuationBits));
        host += static_cast<char>(Utf8Continuation | (value & Utf8ContinuationMask));
    }
    return host;
}

inline std::string FromWindows(std::string_view host) {
    std::string guest;
    guest.reserve(host.size());
    for (std::size_t i = 0; i < host.size(); ++i) {
        if (host[i] == Utf8PrivateLead && host.size() - i > 2) {
            const auto middle = static_cast<unsigned char>(host[i + 1]);
            const auto last = static_cast<unsigned char>(host[i + 2]);
            const auto value = static_cast<unsigned char>(((middle & 1u) << Utf8ContinuationBits) | (last & Utf8ContinuationMask));
            if ((middle & ~1u) == Utf8PrivateMiddle && RefusedByWindows(value)) {
                guest += static_cast<char>(value);
                i += 2;
                continue;
            }
        }
        guest += host[i];
    }
    return guest;
}

inline std::string ToHost(std::string guest) {
#ifdef _WIN32
    return ToWindows(guest);
#else
    return guest;
#endif
}

inline std::string FromHost(std::string host) {
#ifdef _WIN32
    return FromWindows(host);
#else
    return host;
#endif
}

}

#endif
