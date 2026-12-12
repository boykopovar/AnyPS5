#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libSceIcu/UtfBuffer.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace {

constexpr std::int32_t NoSubstitution = -1;

template <typename Unit>
bool Finish(Unit* destination, std::int32_t capacity, Unit* outBuf, std::size_t units, std::int32_t required,
            std::int32_t* destinationLength, std::int32_t* substitutions, std::int32_t replaced, std::int32_t* status) {
    if (destinationLength && !GuestCopyOut_nid_no_patch(destinationLength, &required, sizeof(required))) return false;
    if (substitutions && !GuestCopyOut_nid_no_patch(substitutions, &replaced, sizeof(replaced))) return false;
    if (*status <= 0 && required < capacity) outBuf[units] = 0;
    Icu::Terminate(outBuf, capacity, required, status);
    const std::size_t total = (std::min)(static_cast<std::size_t>(capacity), units + (required < capacity ? 1u : 0u));
    return total == 0 || GuestCopyOut_nid_no_patch(destination, outBuf, total * sizeof(Unit));
}

bool ValidArguments(const void* source, std::int32_t sourceLength, const void* destination, std::int32_t capacity, std::int32_t substitution) {
    return !((!source && sourceLength != 0) || sourceLength < -1 || capacity < 0 || (!destination && capacity > 0) ||
             substitution > 0x10ffff || Icu::Surrogate(substitution));
}

std::int32_t ReadStatus(const std::int32_t* status, const char* caller) {
    Icu::RequireStatus(status);
    std::int32_t value = 0;
    if (!GuestCopyIn_nid_no_patch(&value, status, sizeof(value))) throw std::invalid_argument(std::string(caller) + ": unreadable status");
    return value;
}

void WriteStatus(std::int32_t* status, std::int32_t incoming, std::int32_t outgoing, const char* caller) {
    if (outgoing == incoming) return;
    if (!GuestCopyOut_nid_no_patch(status, &outgoing, sizeof(outgoing))) throw std::invalid_argument(std::string(caller) + ": unwritable status");
}

template <typename Unit, typename TConvert>
Unit* WithStatus(std::int32_t* status, const char* caller, TConvert convert) {
    const auto incoming = ReadStatus(status, caller);
    if (incoming > 0) return nullptr;
    auto local = incoming;
    Unit* const result = convert(&local);
    WriteStatus(status, incoming, local, caller);
    return result;
}

char16_t* FromUtf32(char16_t* destination, std::int32_t capacity, std::int32_t* destinationLength, const std::int32_t* source,
                    std::int32_t sourceLength, std::int32_t substitution, std::int32_t* substitutions, std::int32_t* status) {
    if (!ValidArguments(source, sourceLength, destination, capacity, substitution)) {
        *status = Icu::IllegalArgument;
        return nullptr;
    }
    const std::int32_t none = 0;
    Icu::SmallBuffer<std::int32_t> input;
    if ((substitutions && !GuestCopyOut_nid_no_patch(substitutions, &none, sizeof(none))) ||
        !Icu::ReadGuestSource(source, sourceLength, input)) {
        *status = Icu::IllegalArgument;
        return nullptr;
    }
    const std::size_t maxOut = capacity > 0
        ? (std::min)(static_cast<std::size_t>(capacity), input.Size() * 2u + 1u)
        : 0u;
    Icu::SmallBuffer<char16_t> output;
    output.ReserveForWrite(maxOut);
    char16_t* const outBase = output.Data();
    char16_t* out = outBase;
    char16_t* const outEnd = outBase + maxOut;
    const std::int32_t* in = input.Data();
    const std::int32_t* const inEnd = in + input.Size();
    std::int64_t overflow = 0;
    std::size_t replaced = 0;

    while (in < inEnd && out < outEnd) {
        std::uint32_t u = static_cast<std::uint32_t>(*in++);
        if (u < 0xd800u || (u >= 0xe000u && u <= 0xffffu)) {
            *out++ = static_cast<char16_t>(u);
            continue;
        }
        if (u < 0x10000u || u > 0x10ffffu) {
            if (substitution < 0) {
                *status = Icu::InvalidCharacter;
                const std::size_t written = static_cast<std::size_t>(out - outBase);
                if (written != 0) GuestCopyOut_nid_no_patch(destination, outBase, written * sizeof(char16_t));
                return nullptr;
            }
            ++replaced;
            u = static_cast<std::uint32_t>(substitution);
            if (u <= 0xffffu) {
                *out++ = static_cast<char16_t>(u);
                continue;
            }
        }
        if (outEnd - out >= 2) {
            out[0] = static_cast<char16_t>(0xd7c0u + (u >> 10));
            out[1] = static_cast<char16_t>(0xdc00u + (u & 0x3ffu));
            out += 2;
        } else {
            overflow += 2;
        }
    }

    const std::size_t written = static_cast<std::size_t>(out - outBase);
    while (in < inEnd) {
        std::uint32_t u = static_cast<std::uint32_t>(*in++);
        if (u < 0xd800u || (u >= 0xe000u && u <= 0xffffu)) {
            ++overflow;
            continue;
        }
        if (u >= 0x10000u && u <= 0x10ffffu) {
            overflow += 2;
            continue;
        }
        if (substitution < 0) {
            *status = Icu::InvalidCharacter;
            if (written != 0) GuestCopyOut_nid_no_patch(destination, outBase, written * sizeof(char16_t));
            return nullptr;
        }
        ++replaced;
        overflow += substitution <= 0xffff ? 1 : 2;
    }

    const auto required = Icu::Checked(static_cast<std::int64_t>(written) + overflow);
    if (!Finish(destination, capacity, outBase, written, required, destinationLength, substitutions,
                static_cast<std::int32_t>(replaced), status)) {
        *status = Icu::IllegalArgument;
        return nullptr;
    }
    return destination;
}

std::int32_t* ToUtf32(std::int32_t* destination, std::int32_t capacity, std::int32_t* destinationLength, const char16_t* source,
                      std::int32_t sourceLength, std::int32_t substitution, std::int32_t* substitutions, std::int32_t* status) {
    if (!ValidArguments(source, sourceLength, destination, capacity, substitution)) {
        *status = Icu::IllegalArgument;
        return nullptr;
    }
    const std::int32_t none = 0;
    Icu::SmallBuffer<char16_t> input;
    if ((substitutions && !GuestCopyOut_nid_no_patch(substitutions, &none, sizeof(none))) ||
        !Icu::ReadGuestSource(source, sourceLength, input)) {
        *status = Icu::IllegalArgument;
        return nullptr;
    }
    const std::size_t maxOut = capacity > 0
        ? (std::min)(static_cast<std::size_t>(capacity), input.Size() + 1u)
        : 0u;
    Icu::SmallBuffer<std::int32_t> output;
    output.ReserveForWrite(maxOut);
    std::int32_t* const outBase = output.Data();
    std::int32_t* out = outBase;
    std::int32_t* const outEnd = outBase + maxOut;
    const char16_t* in = input.Data();
    const char16_t* const inEnd = in + input.Size();
    std::int64_t overflow = 0;
    std::size_t replaced = 0;

    while (in < inEnd && out < outEnd) {
        std::int32_t value = *in++;
        if (Icu::Surrogate(value)) {
            if (value < 0xdc00 && in < inEnd && *in >= 0xdc00 && *in <= 0xdfff) {
                value = 0x10000 + ((value - 0xd800) << 10) + (*in++ - 0xdc00);
            } else if (substitution >= 0) {
                value = substitution;
                ++replaced;
            } else {
                *status = Icu::InvalidCharacter;
                const std::size_t written = static_cast<std::size_t>(out - outBase);
                if (written != 0) GuestCopyOut_nid_no_patch(destination, outBase, written * sizeof(std::int32_t));
                return nullptr;
            }
        }
        *out++ = value;
    }

    const std::size_t written = static_cast<std::size_t>(out - outBase);
    while (in < inEnd) {
        const std::int32_t value = *in++;
        if (Icu::Surrogate(value)) {
            if (value < 0xdc00 && in < inEnd && *in >= 0xdc00 && *in <= 0xdfff) {
                ++in;
            } else if (substitution < 0) {
                *status = Icu::InvalidCharacter;
                if (written != 0) GuestCopyOut_nid_no_patch(destination, outBase, written * sizeof(std::int32_t));
                return nullptr;
            } else {
                ++replaced;
            }
        }
        ++overflow;
    }

    const auto required = Icu::Checked(static_cast<std::int64_t>(written) + overflow);
    if (!Finish(destination, capacity, outBase, written, required, destinationLength, substitutions,
                static_cast<std::int32_t>(replaced), status)) {
        *status = Icu::IllegalArgument;
        return nullptr;
    }
    return destination;
}

}

extern "C" {

char16_t* APS5_VABI u_strFromUTF32WithSub_nid_postfix(char16_t* destination, std::int32_t capacity, std::int32_t* destinationLength,
                                                      const std::int32_t* source, std::int32_t sourceLength, std::int32_t substitution,
                                                      std::int32_t* substitutions, std::int32_t* status) {
    return WithStatus<char16_t>(status, __func__, [&](std::int32_t* local) {
        return FromUtf32(destination, capacity, destinationLength, source, sourceLength, substitution, substitutions, local);
    });
}

char16_t* APS5_VABI u_strFromUTF32_nid_postfix(char16_t* destination, std::int32_t capacity, std::int32_t* destinationLength,
                                               const std::int32_t* source, std::int32_t sourceLength, std::int32_t* status) {
    return u_strFromUTF32WithSub_nid_postfix(destination, capacity, destinationLength, source, sourceLength, NoSubstitution, nullptr, status);
}

std::int32_t* APS5_VABI u_strToUTF32WithSub_nid_postfix(std::int32_t* destination, std::int32_t capacity, std::int32_t* destinationLength,
                                                        const char16_t* source, std::int32_t sourceLength, std::int32_t substitution,
                                                        std::int32_t* substitutions, std::int32_t* status) {
    return WithStatus<std::int32_t>(status, __func__, [&](std::int32_t* local) {
        return ToUtf32(destination, capacity, destinationLength, source, sourceLength, substitution, substitutions, local);
    });
}

std::int32_t* APS5_VABI u_strToUTF32_nid_postfix(std::int32_t* destination, std::int32_t capacity, std::int32_t* destinationLength,
                                                 const char16_t* source, std::int32_t sourceLength, std::int32_t* status) {
    return u_strToUTF32WithSub_nid_postfix(destination, capacity, destinationLength, source, sourceLength, NoSubstitution, nullptr, status);
}

}
