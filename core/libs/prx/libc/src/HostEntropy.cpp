#ifdef _WIN32
#define _CRT_RAND_S
#endif
#include "prx/libc/include/HostEntropy.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <system_error>
#ifdef __APPLE__
#include <sys/random.h>
#elif !defined(_WIN32)
#include <unistd.h>
#endif

namespace {

struct RestoreErrno {
    int value = errno;
    ~RestoreErrno() { errno = value; }
};

}

void HostEntropy_nid_no_patch(void* buffer, std::size_t size) {
    const RestoreErrno restore;
    if (size == 0)
        return;
    if (buffer == nullptr)
        throw std::invalid_argument("HostEntropy: null buffer");
    const auto start = reinterpret_cast<std::uintptr_t>(buffer);
    if (size > std::numeric_limits<std::uintptr_t>::max() - start)
        throw std::overflow_error("HostEntropy: buffer address overflow");

    auto* bytes = static_cast<unsigned char*>(buffer);
    constexpr std::size_t ProbeStep = 4096;
    for (std::size_t offset = 0; offset < size;) {
        auto* probeAddress = bytes + offset;
        unsigned char probe = 0;
        if (!GuestCopyIn_nid_no_patch(&probe, probeAddress, sizeof(probe)) ||
            !GuestCopyOut_nid_no_patch(probeAddress, &probe, sizeof(probe))) {
            throw std::invalid_argument("HostEntropy: buffer is not writable");
        }
        if (offset == size - 1)
            break;
        const std::size_t remainingToEnd = size - 1 - offset;
        offset += std::min(ProbeStep, remainingToEnd);
    }

    constexpr std::size_t MaxChunk = 256;
    std::array<unsigned char, MaxChunk> staged{};
    std::size_t remaining = size;
    while (remaining > 0) {
        const std::size_t chunk = std::min(MaxChunk, remaining);
#ifdef _WIN32
        std::size_t filled = 0;
        while (filled < chunk) {
            unsigned int value = 0;
            if (const errno_t error = rand_s(&value); error != 0)
                throw std::system_error(error, std::generic_category(), "HostEntropy: rand_s failed");
            const std::size_t step = std::min(sizeof(value), chunk - filled);
            std::memcpy(staged.data() + filled, &value, step);
            filled += step;
        }
#else
        if (getentropy(staged.data(), chunk) != 0)
            throw std::system_error(errno, std::generic_category(), "HostEntropy: getentropy failed");
#endif
        if (!GuestCopyOut_nid_no_patch(bytes, staged.data(), chunk))
            throw std::invalid_argument("HostEntropy: buffer is not writable");
        bytes += chunk;
        remaining -= chunk;
    }
}
