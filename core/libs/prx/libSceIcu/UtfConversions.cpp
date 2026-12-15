#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libSceIcu/Utf8.hpp"
#include "prx/libSceIcu/UtfBuffer.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>

namespace {

constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t BufferOverflow = 15;
constexpr std::int32_t NotTerminated = -124;

constexpr std::int32_t NoSubstitution = -1;

template<class T>
class OutputAccess {
public:
    OutputAccess(T* destination, std::int32_t capacity, std::int32_t* length,
                 std::int32_t* substitutions, std::int32_t* error)
        : errorAccess(error, sizeof(*error)),
          lengthAccess(length, length ? sizeof(*length) : 0),
          substitutionsAccess(substitutions, substitutions ? sizeof(*substitutions) : 0),
          destinationAccess(capacity > 0 ? destination : nullptr, static_cast<std::size_t>(capacity) * sizeof(T)) {
        if (!errorAccess.Open() || !lengthAccess.Open() || !substitutionsAccess.Open() || !destinationAccess.Open())
            NotImplemented_nid_no_patch(__func__);
    }

private:
    GuestArena::HostWrite errorAccess;
    GuestArena::HostWrite lengthAccess;
    GuestArena::HostWrite substitutionsAccess;
    GuestArena::HostWrite destinationAccess;
};

class OutputGuard {
public:
    OutputGuard(void* destination, std::int32_t capacity, std::size_t width, std::int32_t* destinationLength,
                std::int32_t* substitutions, std::int32_t* status, const char* caller)
        : destinationAccess(capacity > 0 ? destination : nullptr, static_cast<std::size_t>(capacity) * width),
          lengthAccess(destinationLength, destinationLength ? sizeof(*destinationLength) : 0),
          substitutionsAccess(substitutions, substitutions ? sizeof(*substitutions) : 0),
          statusAccess(status, sizeof(*status)) {
        if (!destinationAccess.Open() || !lengthAccess.Open() || !substitutionsAccess.Open() || !statusAccess.Open())
            throw std::invalid_argument(std::string(caller) + ": unwritable output");
    }

private:
    GuestArena::HostWrite destinationAccess;
    GuestArena::HostWrite lengthAccess;
    GuestArena::HostWrite substitutionsAccess;
    GuestArena::HostWrite statusAccess;
};

bool Surrogate(std::int32_t value) { return value >= 0xd800 && value <= 0xdfff; }

template<class TSource, class TDestination>
bool Validate(TDestination* destination, std::int32_t capacity, const TSource* source,
              std::int32_t length, std::int32_t substitution, std::int32_t* error) {
    if (!error) NotImplemented_nid_no_patch(__func__);
    if (*error > 0) return false;
    if ((!source && length != 0) || length < -1 || capacity < 0 || (!destination && capacity > 0) ||
        substitution > 0x10ffff || Surrogate(substitution)) {
        const GuestArena::HostWrite access(error, sizeof(*error));
        if (!access.Open()) NotImplemented_nid_no_patch(__func__);
        *error = IllegalArgument;
        return false;
    }
    return true;
}

template<class T>
std::int32_t Length(const T* source, std::int32_t length) {
    if (length >= 0) return length;
    const auto measured = std::char_traits<T>::length(source);
    if (measured > std::numeric_limits<std::int32_t>::max()) NotImplemented_nid_no_patch(__func__);
    return static_cast<std::int32_t>(measured);
}

template<class T>
void Finish(T* destination, std::int32_t capacity, std::int64_t count, std::int32_t* length, std::int32_t* error) {
    if (count > std::numeric_limits<std::int32_t>::max()) NotImplemented_nid_no_patch(__func__);
    if (length) *length = static_cast<std::int32_t>(count);
    if (*error > 0) return;
    if (count < capacity) {
        destination[count] = 0;
        if (*error == NotTerminated) *error = 0;
    } else {
        *error = count == capacity ? NotTerminated : BufferOverflow;
    }
}

bool CopyIn(void* destination, const void* source, std::size_t bytes) {
    const int saved = errno;
    const bool copied = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = saved;
    return copied;
}

void CopyOut(void* destination, const void* source, std::size_t bytes, const char* caller, const char* what) {
    const int saved = errno;
    const bool copied = GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = saved;
    if (!copied) throw std::invalid_argument(std::string(caller) + ": unwritable " + what);
}

std::int32_t ReadStatus(const std::int32_t* status, const char* caller) {
    Icu::RequireStatus(status);
    std::int32_t value = 0;
    if (!CopyIn(&value, status, sizeof(value))) throw std::invalid_argument(std::string(caller) + ": unreadable status");
    return value;
}

void WriteStatus(std::int32_t* status, std::int32_t incoming, std::int32_t outgoing, const char* caller) {
    if (outgoing != incoming) CopyOut(status, &outgoing, sizeof(outgoing), caller, "status");
}

template<class T>
void CopyOutput(T* destination, const T* output, std::size_t count, const char* caller) {
    if (count != 0) CopyOut(destination, output, count * sizeof(T), caller, "destination");
}

template<class T>
void Complete(T* outBuf, std::size_t written, T* destination, std::int32_t capacity, std::int32_t required,
              std::int32_t replaced, std::int32_t* destinationLength, std::int32_t* substitutions,
              std::int32_t* status, std::int32_t incoming, const char* caller) {
    if (substitutions) CopyOut(substitutions, &replaced, sizeof(replaced), caller, "substitution count");
    if (destinationLength) CopyOut(destinationLength, &required, sizeof(required), caller, "destination length");
    auto current = incoming;
    if (substitutions == status) current = replaced;
    if (destinationLength == status) current = required;
    auto outgoing = current;
    std::size_t writeUnits = written;
    if (current <= 0 && required < capacity) outBuf[writeUnits++] = 0;
    Icu::Terminate(outBuf, capacity, required, &outgoing);
    CopyOutput(destination, outBuf, writeUnits, caller);
    if (outgoing != current) CopyOut(status, &outgoing, sizeof(outgoing), caller, "status");
}

bool ValidTrail(std::uint8_t byte) {
    return (byte & 0xc0u) == 0x80u;
}

bool ValidFirstTrail3(std::uint8_t lead, std::uint8_t byte) {
    if (lead == 0xe0u) return byte >= 0xa0u && byte <= 0xbfu;
    if (lead == 0xedu) return byte >= 0x80u && byte <= 0x9fu;
    return ValidTrail(byte);
}

bool ValidFirstTrail4(std::uint8_t lead, std::uint8_t byte) {
    if (lead == 0xf0u) return byte >= 0x90u && byte <= 0xbfu;
    if (lead == 0xf4u) return byte >= 0x80u && byte <= 0x8fu;
    return ValidTrail(byte);
}

struct DecodedUtf8 {
    std::int32_t value;
    const std::uint8_t* next;
};

[[gnu::always_inline]] inline DecodedUtf8 DecodeUtf8NonAscii(std::uint8_t lead, const std::uint8_t* in, const std::uint8_t* inEnd) {
    if (lead >= 0xc2u && lead <= 0xdfu) {
        if (in < inEnd && ValidTrail(in[0])) {
            return {static_cast<std::int32_t>(((lead & 0x1fu) << 6) | (in[0] & 0x3fu)), in + 1};
        }
        return {-1, in};
    }
    if (lead >= 0xe0u && lead <= 0xefu) {
        if (in >= inEnd || !ValidFirstTrail3(lead, in[0])) return {-1, in};
        const std::uint8_t b1 = *in++;
        if (in >= inEnd || !ValidTrail(in[0])) return {-1, in};
        const std::uint8_t b2 = *in++;
        return {static_cast<std::int32_t>(((lead & 0x0fu) << 12) | ((b1 & 0x3fu) << 6) | (b2 & 0x3fu)), in};
    }
    if (lead >= 0xf0u && lead <= 0xf4u) {
        if (in >= inEnd || !ValidFirstTrail4(lead, in[0])) return {-1, in};
        const std::uint8_t b1 = *in++;
        if (in >= inEnd || !ValidTrail(in[0])) return {-1, in};
        const std::uint8_t b2 = *in++;
        if (in >= inEnd || !ValidTrail(in[0])) return {-1, in};
        const std::uint8_t b3 = *in++;
        return {static_cast<std::int32_t>(((lead & 0x07u) << 18) | ((b1 & 0x3fu) << 12) | ((b2 & 0x3fu) << 6) | (b3 & 0x3fu)), in};
    }
    return {-1, in};
}

char16_t* FromUtf8(char16_t* destination, std::int32_t capacity, std::int32_t* destinationLength,
                   const char* source, std::int32_t sourceLength, std::int32_t substitution,
                   std::int32_t* substitutions, std::int32_t* status, const char* caller) {
    const auto incoming = ReadStatus(status, caller);
    if (incoming > 0) return nullptr;
    if ((!source && sourceLength != 0) || sourceLength < -1 || (!destination && capacity > 0) || capacity < 0 ||
        substitution > 0x10ffff || Icu::Surrogate(substitution)) {
        WriteStatus(status, incoming, Icu::IllegalArgument, caller);
        return nullptr;
    }
    const OutputGuard guard(destination, capacity, sizeof(char16_t), destinationLength, substitutions, status, caller);
    constexpr std::int32_t none = 0;
    if (substitutions) CopyOut(substitutions, &none, sizeof(none), caller, "substitution count");
    Icu::SmallBuffer<std::uint8_t> inBuf;
    if (!Icu::ReadGuestSource(reinterpret_cast<const std::uint8_t*>(source), sourceLength, inBuf)) {
        throw std::invalid_argument(std::string(caller) + ": unreadable source");
    }
    const auto* in = inBuf.Data();
    const auto* const inEnd = in + inBuf.Size();
    const std::size_t maxOut = capacity > 0
        ? (std::min)(static_cast<std::size_t>(capacity),
                     inBuf.Size() * (substitution > 0xffff ? std::size_t{2} : std::size_t{1}) + 1u)
        : 0u;
    Icu::SmallBuffer<char16_t> outBuf;
    outBuf.ReserveForWrite(maxOut);
    char16_t* const outBase = outBuf.Data();
    char16_t* out = outBase;
    char16_t* const outEnd = outBase + maxOut;
    std::int64_t extra = 0;
    std::size_t replaced = 0;

    while (in < inEnd && out < outEnd) {
        const std::uint8_t lead = *in++;
        if (lead < 0x80u) {
            *out++ = lead;
            continue;
        }
        const auto decoded = DecodeUtf8NonAscii(lead, in, inEnd);
        in = decoded.next;
        auto value = decoded.value;
        if (value < 0) {
            if (substitution < 0) {
                CopyOutput(destination, outBase, static_cast<std::size_t>(out - outBase), caller);
                WriteStatus(status, incoming, Icu::InvalidCharacter, caller);
                return nullptr;
            }
            value = substitution;
            ++replaced;
        }
        if (value <= 0xffff) {
            *out++ = static_cast<char16_t>(value);
        } else {
            *out++ = static_cast<char16_t>(0xd7c0 + (value >> 10));
            if (out < outEnd) *out++ = static_cast<char16_t>(0xdc00 + (value & 0x3ff));
            else ++extra;
        }
    }

    const std::size_t written = static_cast<std::size_t>(out - outBase);
    while (in < inEnd) {
        const std::uint8_t lead = *in++;
        if (lead < 0x80u) {
            ++extra;
            continue;
        }
        const auto decoded = DecodeUtf8NonAscii(lead, in, inEnd);
        in = decoded.next;
        auto value = decoded.value;
        if (value < 0) {
            if (substitution < 0) {
                CopyOutput(destination, outBase, written, caller);
                WriteStatus(status, incoming, Icu::InvalidCharacter, caller);
                return nullptr;
            }
            value = substitution;
            ++replaced;
        }
        extra += value <= 0xffff ? 1 : 2;
    }

    const auto required = Icu::Checked(static_cast<std::int64_t>(written) + extra);
    Complete(outBase, written, destination, capacity, required, static_cast<std::int32_t>(replaced), destinationLength,
             substitutions, status, incoming, caller);
    return destination;
}

char* ToUtf8(char* destination, std::int32_t capacity, std::int32_t* destinationLength,
             const char16_t* source, std::int32_t sourceLength, std::int32_t substitution,
             std::int32_t* substitutions, std::int32_t* status, const char* caller) {
    const auto incoming = ReadStatus(status, caller);
    if (incoming > 0) return nullptr;
    if ((!source && sourceLength != 0) || sourceLength < -1 || (!destination && capacity > 0) || capacity < 0 ||
        substitution > 0x10ffff || Icu::Surrogate(substitution)) {
        WriteStatus(status, incoming, Icu::IllegalArgument, caller);
        return nullptr;
    }
    const OutputGuard guard(destination, capacity, sizeof(char), destinationLength, substitutions, status, caller);
    constexpr std::int32_t none = 0;
    if (substitutions) CopyOut(substitutions, &none, sizeof(none), caller, "substitution count");
    Icu::SmallBuffer<char16_t> inBuf;
    if (!Icu::ReadGuestSource(source, sourceLength, inBuf)) {
        throw std::invalid_argument(std::string(caller) + ": unreadable source");
    }
    const auto* in = inBuf.Data();
    const auto* const inEnd = in + inBuf.Size();
    const std::size_t maxOut = capacity > 0
        ? (std::min)(static_cast<std::size_t>(capacity),
                     inBuf.Size() * (substitution > 0xffff ? std::size_t{4} : std::size_t{3}) + 1u)
        : 0u;
    Icu::SmallBuffer<char> outBuf;
    outBuf.ReserveForWrite(maxOut);
    char* const outBase = outBuf.Data();
    char* out = outBase;
    char* const outEnd = outBase + maxOut;
    std::int64_t extra = 0;
    std::size_t replaced = 0;

    while (in < inEnd && out < outEnd) {
        std::int32_t value = *in++;
        if (value < 0x80) {
            *out++ = static_cast<char>(value);
            continue;
        }
        if (value < 0x800) {
            if (outEnd - out >= 2) {
                out[0] = static_cast<char>(0xc0 | (value >> 6));
                out[1] = static_cast<char>(0x80 | (value & 0x3f));
                out += 2;
                continue;
            }
            extra += 2;
            break;
        }
        if (!Icu::Surrogate(value)) {
            if (outEnd - out >= 3) {
                out[0] = static_cast<char>(0xe0 | (value >> 12));
                out[1] = static_cast<char>(0x80 | ((value >> 6) & 0x3f));
                out[2] = static_cast<char>(0x80 | (value & 0x3f));
                out += 3;
                continue;
            }
            extra += 3;
            break;
        }
        if (value < 0xdc00 && in < inEnd && *in >= 0xdc00 && *in <= 0xdfff) {
            value = 0x10000 + ((value - 0xd800) << 10) + (*in++ - 0xdc00);
        } else if (substitution >= 0) {
            value = substitution;
            ++replaced;
        } else {
            CopyOutput(destination, outBase, static_cast<std::size_t>(out - outBase), caller);
            WriteStatus(status, incoming, Icu::InvalidCharacter, caller);
            return nullptr;
        }
        if (value < 0x80) {
            *out++ = static_cast<char>(value);
        } else if (value < 0x800) {
            if (outEnd - out >= 2) {
                out[0] = static_cast<char>(0xc0 | (value >> 6));
                out[1] = static_cast<char>(0x80 | (value & 0x3f));
                out += 2;
            } else {
                extra += 2;
                break;
            }
        } else if (value < 0x10000) {
            if (outEnd - out >= 3) {
                out[0] = static_cast<char>(0xe0 | (value >> 12));
                out[1] = static_cast<char>(0x80 | ((value >> 6) & 0x3f));
                out[2] = static_cast<char>(0x80 | (value & 0x3f));
                out += 3;
            } else {
                extra += 3;
                break;
            }
        } else {
            if (outEnd - out >= 4) {
                out[0] = static_cast<char>(0xf0 | (value >> 18));
                out[1] = static_cast<char>(0x80 | ((value >> 12) & 0x3f));
                out[2] = static_cast<char>(0x80 | ((value >> 6) & 0x3f));
                out[3] = static_cast<char>(0x80 | (value & 0x3f));
                out += 4;
            } else {
                extra += 4;
                break;
            }
        }
    }

    const std::size_t written = static_cast<std::size_t>(out - outBase);
    while (in < inEnd) {
        std::int32_t value = *in++;
        if (!Icu::Surrogate(value)) {
            extra += 1 + (value >= 0x80) + (value >= 0x800);
            continue;
        }
        if (value < 0xdc00 && in < inEnd && *in >= 0xdc00 && *in <= 0xdfff) {
            ++in;
            extra += 4;
            continue;
        }
        if (substitution < 0) {
            CopyOutput(destination, outBase, written, caller);
            WriteStatus(status, incoming, Icu::InvalidCharacter, caller);
            return nullptr;
        }
        ++replaced;
        extra += substitution < 0x80 ? 1 : substitution < 0x800 ? 2 : substitution < 0x10000 ? 3 : 4;
    }

    const auto required = Icu::Checked(static_cast<std::int64_t>(written) + extra);
    Complete(outBase, written, destination, capacity, required, static_cast<std::int32_t>(replaced), destinationLength,
             substitutions, status, incoming, caller);
    return destination;
}

} // namespace

extern "C" {

char16_t* APS5_VABI u_strFromUTF8_nid_postfix(char16_t* destination, std::int32_t capacity, std::int32_t* destinationLength,
    const char* source, std::int32_t sourceLength, std::int32_t* error) {
    return FromUtf8(destination, capacity, destinationLength, source, sourceLength, NoSubstitution, nullptr, error, __func__);
}

char* APS5_VABI u_strToUTF8_nid_postfix(char* destination, std::int32_t capacity, std::int32_t* destinationLength,
    const char16_t* source, std::int32_t sourceLength, std::int32_t* error) {
    return ToUtf8(destination, capacity, destinationLength, source, sourceLength, NoSubstitution, nullptr, error, __func__);
}

char16_t* APS5_VABI u_strFromUTF8WithSub_nid_postfix(char16_t* destination, std::int32_t capacity, std::int32_t* destinationLength,
    const char* source, std::int32_t sourceLength, std::int32_t substitution, std::int32_t* substitutions, std::int32_t* error) {
    return FromUtf8(destination, capacity, destinationLength, source, sourceLength, substitution, substitutions, error, __func__);
}

char* APS5_VABI u_strToUTF8WithSub_nid_postfix(char* destination, std::int32_t capacity, std::int32_t* destinationLength,
    const char16_t* source, std::int32_t sourceLength, std::int32_t substitution, std::int32_t* substitutions, std::int32_t* error) {
    return ToUtf8(destination, capacity, destinationLength, source, sourceLength, substitution, substitutions, error, __func__);
}

char16_t* APS5_VABI u_strFromUTF8Lenient_nid_postfix(char16_t* destination, std::int32_t capacity, std::int32_t* destinationLength,
    const char* source, std::int32_t sourceLength, std::int32_t* error) {
    std::int32_t status = 0;
    if (!GuestCopyIn_nid_no_patch(&status, error, sizeof(status))) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    if (status > 0) return nullptr;
    const auto writeStatus = [&](std::int32_t value) {
        if (!GuestCopyOut_nid_no_patch(error, &value, sizeof(value))) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    };
    const auto writeLength = [&](std::int32_t value) {
        if (destinationLength && !GuestCopyOut_nid_no_patch(destinationLength, &value, sizeof(value)))
            NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    };
    if ((!source && sourceLength != 0) || sourceLength < -1 || capacity < 0 || (!destination && capacity > 0)) {
        writeStatus(IllegalArgument);
        return nullptr;
    }
    const int savedErrno = errno;
    {
        const GuestArena::HostWrite errorWrite(error, sizeof(*error));
        const bool errorWritable = errorWrite.Open() && GuestWritable_nid_no_patch(error, sizeof(*error));
        bool lengthWritable = true;
        if (destinationLength) {
            const GuestArena::HostWrite lengthWrite(destinationLength, sizeof(*destinationLength));
            lengthWritable = lengthWrite.Open() && GuestWritable_nid_no_patch(destinationLength, sizeof(*destinationLength));
        }
        if (!errorWritable || !lengthWritable)
            NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    }
    errno = savedErrno;
    if (sourceLength >= 0 && capacity < sourceLength) {
        writeLength(sourceLength);
        writeStatus(BufferOverflow);
        return nullptr;
    }
    std::array<std::uint8_t, 0x1000> input;
    std::int64_t inputBase = 0;
    std::int64_t inputCount = 0;
    const auto byte = [&](std::int64_t position) {
        if (position < inputBase || position >= inputBase + inputCount) {
            const auto offset = reinterpret_cast<std::uintptr_t>(source + position) % input.size();
            const auto count = input.size() - offset;
            if (!GuestCopyIn_nid_no_patch(input.data(), source + position, count)) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
            inputBase = position;
            inputCount = static_cast<std::int64_t>(count);
        }
        return input[static_cast<std::size_t>(position - inputBase)];
    };
    std::int64_t length = sourceLength;
    if (length < 0) {
        length = 0;
        while (byte(length) != 0) {
            if (++length > std::numeric_limits<std::int32_t>::max()) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
        }
    }
    std::array<char16_t, 0x800> output;
    std::size_t pending = 0;
    std::int64_t written = 0;
    const auto flush = [&] {
        if (!GuestCopyOut_nid_no_patch(destination + written, output.data(), pending * sizeof(char16_t)))
            NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
        written += static_cast<std::int64_t>(pending);
        pending = 0;
    };
    std::int64_t count = 0;
    const auto emit = [&](char16_t unit) {
        if (count < capacity) {
            output[pending++] = unit;
            if (pending == output.size()) flush();
        }
        ++count;
    };
    for (std::int64_t position = 0; position < length;) {
        const std::uint32_t lead = byte(position);
        const unsigned units = lead < 0xc0 ? 1 : lead < 0xe0 ? 2 : lead < 0xf0 ? 3 : 4;
        if (length - position < static_cast<std::int64_t>(units)) { emit(0xfffd); break; }
        std::uint32_t value = lead;
        for (unsigned index = 1; index < units; ++index) value = (value << 6) + byte(position + index);
        value -= units == 2 ? 0x3080 : units == 3 ? 0x2080 : units == 4 ? 0x3c82080 : 0;
        if (units < 4) emit(static_cast<char16_t>(value));
        else {
            emit(static_cast<char16_t>(0xd7c0 + (value >> 10)));
            emit(static_cast<char16_t>(0xdc00 + (value & 0x3ff)));
        }
        position += units;
    }
    flush();
    writeLength(static_cast<std::int32_t>(count));
    if (!GuestCopyIn_nid_no_patch(&status, error, sizeof(status))) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    if (status > 0) return destination;
    if (count < capacity) {
        const char16_t terminator = 0;
        if (!GuestCopyOut_nid_no_patch(destination + count, &terminator, sizeof(terminator)))
            NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
        if (status == NotTerminated) writeStatus(0);
    } else {
        writeStatus(count == capacity ? NotTerminated : BufferOverflow);
    }
    return destination;
}

}
