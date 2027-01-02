#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <algorithm>
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace {

class InetText {
public:
    InetText(const char* text, const char* caller) : text(text), caller(caller) {}

    char operator[](std::size_t index) {
        if (index < start || index >= start + count) Load(index);
        return chunk[index - start];
    }

private:
    void Load(std::size_t index) {
        const auto address = reinterpret_cast<std::uintptr_t>(text) + index;
        const std::size_t bytes = sizeof(chunk) - address % sizeof(chunk);
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(chunk, text + index, bytes);
        errno = savedErrno;
        if (!copied) GuestFault_nid_no_patch(caller);
        start = index;
        count = bytes;
    }

    const char* text;
    const char* caller;
    char chunk[0x1000];
    std::size_t start = 0;
    std::size_t count = 0;
};

}

extern "C" {

long long APS5_VABI strtonum_nid_postfix(const char* text, long long minimum, long long maximum, const char** error) {
    const int savedError = errno;
    const auto fail = [error](const char* message, int number) -> long long {
        if (error != nullptr && !GuestCopyOut_nid_no_patch(error, &message, sizeof(message))) {
            errno = 14;
            return 0;
        }
        errno = number;
        return 0;
    };
    if (minimum > maximum) return fail("invalid", 22);
    constexpr int NameTooLong = 63;
    std::string input;
    for (std::size_t capacity = 64;; capacity *= 2) {
        const int copyError = CopyGuestString_nid_no_patch(text, capacity, input);
        if (copyError == 0) break;
        if (copyError != NameTooLong) return fail("invalid", copyError);
        if (capacity > input.max_size() / 2) return fail("invalid", ENOMEM);
    }
    errno = 0;
    char* end = nullptr;
    const char* start = input.c_str();
    const long long value = std::strtoll(start, &end, 10);
    if (errno == EINVAL || end == start || *end != '\0') return fail("invalid", 22);
    if ((value == LLONG_MIN && errno == ERANGE) || value < minimum) return fail("too small", 34);
    if ((value == LLONG_MAX && errno == ERANGE) || value > maximum) return fail("too large", 34);
    if (error != nullptr) {
        const char* nullPtr = nullptr;
        if (!GuestCopyOut_nid_no_patch(error, &nullPtr, sizeof(nullPtr))) {
            errno = 14;
            return 0;
        }
    }
    errno = savedError;
    return value;
}

char* APS5_VABI basename_r_nid_postfix(const char* path, char* buffer) {
    if (buffer == nullptr) throw std::invalid_argument("basename_r: null buffer");
    const int savedError = errno;
    std::string component;
    std::string previous;
    bool componentTooLong = false;
    bool previousTooLong = false;
    bool sawByte = false;
    bool sawNonSlash = false;
    const auto finishComponent = [&] {
        if (component.empty() && !componentTooLong) return;
        previous = std::move(component);
        previousTooLong = componentTooLong;
        component.clear();
        componentTooLong = false;
    };
    const auto consume = [&](char value) {
        if (value == '\0') return true;
        sawByte = true;
        if (value == '/') {
            finishComponent();
            return false;
        }
        sawNonSlash = true;
        if (!componentTooLong) {
            if (component.size() == 1023) componentTooLong = true;
            else component.push_back(value);
        }
        return false;
    };
    const auto copyIn = [](void* destination, const void* source, std::size_t bytes) {
        try {
            return GuestCopyIn_nid_no_patch(destination, source, bytes);
        } catch (const std::exception&) {
            return false;
        }
    };
    std::string_view name = ".";
    if (path != nullptr) {
        const auto start = reinterpret_cast<std::uintptr_t>(path);
        std::size_t offset = 0;
        bool complete = false;
        while (!complete) {
            if (start > UINTPTR_MAX - offset) { errno = 14; return nullptr; }
            const auto address = start + offset;
            char value = 0;
            if (!copyIn(&value, reinterpret_cast<const void*>(address), sizeof(value))) {
                errno = 14;
                return nullptr;
            }
            complete = consume(value);
            ++offset;
        }
        if (!sawByte) name = ".";
        else if (!sawNonSlash) name = "/";
        else if (!component.empty() || componentTooLong) {
            if (componentTooLong) { errno = 63; return nullptr; }
            name = component;
        } else {
            if (previousTooLong) { errno = 63; return nullptr; }
            name = previous;
        }
    }
    if (name.size() >= 1024) { errno = 63; return nullptr; }
    const std::string text(name);
    const auto bytes = text.size() + 1;
    bool copied = false;
    try {
        copied = GuestWritable_nid_no_patch(buffer, bytes) && GuestCopyOut_nid_no_patch(buffer, text.c_str(), bytes);
    } catch (const std::exception&) {
        copied = false;
    }
    errno = copied ? savedError : 14;
    return copied ? buffer : nullptr;
}

char* APS5_VABI basename_nid_postfix(const char* path) {
    thread_local char buffer[1024];
    return basename_r_nid_postfix(path, buffer);
}

char* APS5_VABI __inet_ntoa_nid_postfix(unsigned int address) {
    thread_local char buffer[sizeof("255.255.255.255")];
    unsigned char bytes[sizeof(address)];
    std::memcpy(bytes, &address, sizeof(bytes));
    char* end = buffer;
    for (std::size_t index = 0; index < sizeof(bytes); ++index) {
        if (index != 0) *end++ = '.';
        const unsigned value = bytes[index];
        if (value >= 100) *end++ = static_cast<char>('0' + value / 100);
        if (value >= 10) *end++ = static_cast<char>('0' + value / 10 % 10);
        *end++ = static_cast<char>('0' + value % 10);
    }
    *end = 0;
    return buffer;
}

char* APS5_VABI dirname_nid_postfix(const char* path) {
    thread_local char buffer[1024];
    if (path == nullptr) {
        buffer[0] = '.';
        buffer[1] = '\0';
        return buffer;
    }

    std::array<char, 1024> copied{};
    const auto start = reinterpret_cast<std::uintptr_t>(path);
    std::size_t offset = 0;
    std::size_t slashRunStart = 0;
    std::size_t parentStart = 0;
    bool slashRun = false;
    bool hasParent = false;
    bool sawNonSlash = false;
    bool sawByte = false;
    bool complete = false;
    bool overflow = false;
    const auto consume = [&](char value) {
        if (value == '\0') return true;
        if (offset == std::numeric_limits<std::size_t>::max()) {
            overflow = true;
            return true;
        }
        sawByte = true;
        if (offset < copied.size()) copied[offset] = value;
        if (value == '/') {
            if (!slashRun) slashRunStart = offset;
            slashRun = true;
        } else {
            sawNonSlash = true;
            if (slashRun) {
                parentStart = slashRunStart;
                hasParent = true;
                slashRun = false;
            }
        }
        ++offset;
        return false;
    };
    const auto copyIn = [](void* destination, const void* source, std::size_t bytes) {
        try {
            return GuestCopyIn_nid_no_patch(destination, source, bytes);
        } catch (const std::exception&) {
            return false;
        }
    };
    while (!complete) {
        if (start > UINTPTR_MAX - offset) { errno = 14; return nullptr; }
        const auto address = start + offset;
        char value = 0;
        if (!copyIn(&value, reinterpret_cast<const void*>(address), sizeof(value))) {
            errno = 14;
            return nullptr;
        }
        complete = consume(value);
        if (overflow) { errno = 14; return nullptr; }
    }
    if (!sawByte) {
        buffer[0] = '.';
        buffer[1] = '\0';
        return buffer;
    }
    if (!sawNonSlash) {
        buffer[0] = '/';
        buffer[1] = '\0';
        return buffer;
    }
    if (!hasParent) {
        buffer[0] = '.';
        buffer[1] = '\0';
        return buffer;
    }
    const auto length = (std::max)(parentStart, std::size_t{1});
    if (length >= sizeof(buffer)) {
        errno = 63;
        return nullptr;
    }
    std::memmove(buffer, copied.data(), length);
    buffer[length] = '\0';
    return buffer;
}

std::size_t APS5_VABI strnlen_nid_no_patch(const char* text, std::size_t limit) {
    if (limit == 0) return 0;
    limit = (std::min)(limit, static_cast<std::size_t>(UINTPTR_MAX - reinterpret_cast<std::uintptr_t>(text)));
    const void* end = std::memchr(text, '\0', limit);
    return end == nullptr ? limit : static_cast<std::size_t>(static_cast<const char*>(end) - text);
}

std::size_t APS5_VABI strnlen_nid_postfix(const char* text, std::size_t limit) {
    return strnlen_nid_no_patch(text, limit);
}

std::size_t APS5_VABI strnlen_s_nid_no_patch(const char* text, std::size_t limit) {
    return text ? strnlen_nid_postfix(text, limit) : 0;
}

std::size_t APS5_VABI strnlen_s_nid_postfix(const char* text, std::size_t limit) {
    return strnlen_s_nid_no_patch(text, limit);
}

char* APS5_VABI strsep_nid_no_patch(char** text, const char* delimiters) {
    char* token = nullptr;
    if (!GuestCopyIn_nid_no_patch(&token, text, sizeof(token))) throw std::runtime_error("strsep: unreadable cursor");
    if (token == nullptr) return nullptr;
    const auto scan = [](const char* source, auto found) {
        auto address = reinterpret_cast<std::uintptr_t>(source);
        for (;;) {
            unsigned char bytes[256];
            const auto count = (std::min)(sizeof(bytes), static_cast<std::size_t>(4096 - address % 4096));
            if (!GuestCopyIn_nid_no_patch(bytes, reinterpret_cast<const void*>(address), count))
                throw std::runtime_error("strsep: unreadable guest string");
            for (std::size_t i = 0; i < count; ++i) {
                if (found(bytes[i])) return std::pair{address + i, bytes[i]};
            }
            address += count;
        }
    };
    std::array<bool, 256> separators{};
    scan(delimiters, [&separators](unsigned char value) {
        separators[value] = true;
        return value == 0;
    });
    const auto [end, value] = scan(token, [&separators](unsigned char character) { return separators[character]; });
    GuestArena::HostWrite stateAccess(text, sizeof(*text));
    if (!stateAccess.Open() || !GuestWritable_nid_no_patch(text, sizeof(*text)))
        throw std::runtime_error("strsep: unwritable cursor");
    char* next = nullptr;
    if (value != 0) {
        const char nul = 0;
        if (!GuestCopyOut_nid_no_patch(reinterpret_cast<void*>(end), &nul, sizeof(nul)))
            throw std::runtime_error("strsep: unwritable delimiter");
        next = reinterpret_cast<char*>(end + 1);
    }
    if (!GuestCopyOut_nid_no_patch(text, &next, sizeof(next))) throw std::runtime_error("strsep: unwritable cursor");
    return token;
}

char* APS5_VABI strsep_nid_postfix(char** text, const char* delimiters) {
    return strsep_nid_no_patch(text, delimiters);
}

char* APS5_VABI strncat_nid_no_patch(char* destination, const char* source, std::size_t limit) {
    return std::strncat(destination, source, limit);
}

char* APS5_VABI strncat_nid_postfix(char* destination, const char* source, std::size_t limit) {
    return strncat_nid_no_patch(destination, source, limit);
}

char* APS5_VABI strpbrk_nid_no_patch(const char* text, const char* accept) {
    return const_cast<char*>(std::strpbrk(text, accept));
}

char* APS5_VABI strpbrk_nid_postfix(const char* text, const char* accept) {
    return strpbrk_nid_no_patch(text, accept);
}

std::size_t APS5_VABI strcspn_nid_no_patch(const char* text, const char* reject) {
    return std::strcspn(text, reject);
}

std::size_t APS5_VABI strcspn_nid_postfix(const char* text, const char* reject) {
    return strcspn_nid_no_patch(text, reject);
}

void APS5_VABI strmode_nid_postfix(int mode, char* guestBuffer) {
    char buffer[12];
    switch (mode & 0170000) {
        case 0040000: buffer[0] = 'd'; break;
        case 0020000: buffer[0] = 'c'; break;
        case 0060000: buffer[0] = 'b'; break;
        case 0100000: buffer[0] = '-'; break;
        case 0120000: buffer[0] = 'l'; break;
        case 0140000: buffer[0] = 's'; break;
        case 0010000: buffer[0] = 'p'; break;
        case 0160000: buffer[0] = 'w'; break;
        default:      buffer[0] = '?'; break;
    }
    buffer[1] = (mode & 0000400) ? 'r' : '-';
    buffer[2] = (mode & 0000200) ? 'w' : '-';
    switch (mode & (0000100 | 0004000)) {
        case 0:                      buffer[3] = '-'; break;
        case 0000100:                buffer[3] = 'x'; break;
        case 0004000:                buffer[3] = 'S'; break;
        case 0000100 | 0004000:      buffer[3] = 's'; break;
    }
    buffer[4] = (mode & 0000040) ? 'r' : '-';
    buffer[5] = (mode & 0000020) ? 'w' : '-';
    switch (mode & (0000010 | 0002000)) {
        case 0:                      buffer[6] = '-'; break;
        case 0000010:                buffer[6] = 'x'; break;
        case 0002000:                buffer[6] = 'S'; break;
        case 0000010 | 0002000:      buffer[6] = 's'; break;
    }
    buffer[7] = (mode & 0000004) ? 'r' : '-';
    buffer[8] = (mode & 0000002) ? 'w' : '-';
    switch (mode & (0000001 | 0001000)) {
        case 0:                      buffer[9] = '-'; break;
        case 0000001:                buffer[9] = 'x'; break;
        case 0001000:                buffer[9] = 'T'; break;
        case 0000001 | 0001000:      buffer[9] = 't'; break;
    }
    buffer[10] = ' ';
    buffer[11] = '\0';
    if (!GuestWritable_nid_no_patch(guestBuffer, sizeof(buffer))) return;
    GuestCopyOut_nid_no_patch(guestBuffer, buffer, sizeof(buffer));
}

std::size_t APS5_VABI strlcat_nid_no_patch(char* destination, const char* source, std::size_t capacity) {
    const auto destinationLength = strnlen_nid_postfix(destination, capacity);
    const auto sourceLength = std::strlen(source);
    if (destinationLength < capacity) {
        const auto remaining = capacity - destinationLength - 1;
        const auto count = sourceLength < remaining ? sourceLength : remaining;
        std::memcpy(destination + destinationLength, source, count);
        destination[destinationLength + count] = '\0';
    }
    return destinationLength + sourceLength;
}

std::size_t APS5_VABI strlcat_nid_postfix(char* destination, const char* source, std::size_t capacity) {
    return strlcat_nid_no_patch(destination, source, capacity);
}

char* APS5_VABI stpcpy_nid_postfix(char* destination, const char* source) {
    const auto length = std::strlen(source);
    if (!GuestCopyOut_nid_no_patch(destination, source, length + 1)) { errno = 14; return nullptr; }
    return destination + length;
}

char* APS5_VABI stpncpy_nid_postfix(char* destination, const char* source, std::size_t count) {
    if (count == 0) return destination;
    const std::size_t length = strnlen_nid_postfix(source, count);
    if (!GuestCopyOut_nid_no_patch(destination, source, length)) { errno = 14; return nullptr; }
    static constexpr char zeros[64] = {};
    for (std::size_t offset = length; offset < count;) {
        const std::size_t chunk = std::min<std::size_t>(sizeof(zeros), count - offset);
        if (!GuestCopyOut_nid_no_patch(destination + offset, zeros, chunk)) { errno = 14; return nullptr; }
        offset += chunk;
    }
    return destination + length;
}

char* APS5_VABI strtok_r_nid_no_patch(char* text, const char* delimiters, char** state) {
    static const char exhausted[] = "";
    if (text == nullptr) text = *state;
    if (text == nullptr) return nullptr;
    text += std::strspn(text, delimiters);
    if (*text == '\0') {
        *state = const_cast<char*>(exhausted);
        return nullptr;
    }
    char* end = text + std::strcspn(text, delimiters);
    if (*end != '\0') *end++ = '\0';
    *state = end;
    return text;
}

char* APS5_VABI strtok_r_nid_postfix(char* text, const char* delimiters, char** state) {
    return strtok_r_nid_no_patch(text, delimiters, state);
}

char* APS5_VABI strtok_nid_no_patch(char* text, const char* delimiters) {
    thread_local char* state = nullptr;
    return strtok_r_nid_postfix(text, delimiters, &state);
}

char* APS5_VABI strtok_nid_postfix(char* text, const char* delimiters) {
    return strtok_nid_no_patch(text, delimiters);
}

int APS5_VABI __inet_aton_nid_postfix(const char* text, void* address) {
    if (text == nullptr) GuestFault_nid_no_patch(__func__);
    InetText guest(text, __func__);
    std::size_t cursor = 0;
    std::uint8_t parts[3];
    std::size_t count = 0;
    std::uint64_t value = 0;
    bool digit = false;
    char c = guest[cursor];
    for (;;) {
        if (c < '0' || c > '9') return 0;
        value = 0;
        unsigned base = 10;
        digit = false;
        if (c == '0') {
            c = guest[++cursor];
            if (c == 'x' || c == 'X') {
                base = 16;
                c = guest[++cursor];
            } else {
                base = 8;
                digit = true;
            }
        }
        for (;; c = guest[++cursor], digit = true) {
            const char lower = static_cast<char>(c | 0x20);
            if (c >= '0' && c <= '9') {
                if (base == 8 && c >= '8') return 0;
                value = value * base + static_cast<unsigned>(c - '0');
            } else if (base == 16 && lower >= 'a' && lower <= 'f') {
                value = (value << 4) | static_cast<unsigned>(lower - 'a' + 10);
            } else {
                break;
            }
        }
        if (c != '.') break;
        if (count == 3 || value > 0xff) return 0;
        parts[count++] = static_cast<std::uint8_t>(value);
        c = guest[++cursor];
    }
    if (c != '\0' && c != ' ' && (c < '\t' || c > '\r')) return 0;
    if (!digit) return 0;
    constexpr std::uint64_t limits[] = {UINT64_MAX, 0xffffff, 0xffff, 0xff};
    if (value > limits[count]) return 0;
    for (std::size_t index = 0; index < count; ++index) value |= std::uint64_t{parts[index]} << (24 - 8 * index);
    if (address) {
        const std::uint8_t bytes[4] = {static_cast<std::uint8_t>(value >> 24), static_cast<std::uint8_t>(value >> 16),
            static_cast<std::uint8_t>(value >> 8), static_cast<std::uint8_t>(value)};
        if (!GuestCopyOut_nid_no_patch(address, bytes, sizeof(bytes))) return 0;
    }
    return 1;
}

std::uint32_t APS5_VABI __inet_addr_nid_postfix(const char* text) {
    std::uint32_t address;
    return __inet_aton_nid_postfix(text, &address) ? address : 0xffffffff;
}

}
