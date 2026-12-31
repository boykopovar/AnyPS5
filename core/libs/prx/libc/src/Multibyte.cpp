#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/SonyCrt.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestWindow.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>

namespace {

constexpr std::size_t PendingOffset = 0xa;
constexpr std::int8_t LowSurrogatePending = 0x10;

void StorePending(unsigned char* state, std::int8_t pending) {
    const auto stored = static_cast<std::int16_t>(pending);
    std::memcpy(state + PendingOffset, &stored, sizeof(stored));
}

std::size_t EncodeUtf8(char* destination, std::uint64_t value) {
    if (value < 0x80) {
        destination[0] = static_cast<char>(value);
        return 1;
    }
    int extra = 5;
    unsigned lead = 0xfc;
    int shift = 30;
    if (value < 0x800) { extra = 1; lead = 0xc0; shift = 6; }
    else if (value < 0x10000) { extra = 2; lead = 0xe0; shift = 12; }
    else if (value < 0x200000) { extra = 3; lead = 0xf0; shift = 18; }
    else if (value < 0x4000000) { extra = 4; lead = 0xf8; shift = 24; }
    destination[0] = static_cast<char>((value >> shift) | lead);
    for (int index = 1; index <= extra; ++index)
        destination[index] = static_cast<char>(((value >> (shift - 6 * index)) & 0x3f) | 0x80);
    return static_cast<std::size_t>(extra + 1);
}

bool DecodeUtf8Byte(unsigned char byte, std::uint64_t& value, std::int8_t& pending) {
    if (pending > 0) {
        if ((byte & 0xc0) != 0x80) return false;
        value = (value << 6) | (byte & 0x3f);
        --pending;
        return true;
    }
    if (byte < 0x80) value = byte;
    else if ((byte & 0xe0) == 0xc0) { value = byte & 0x1f; pending = 1; }
    else if ((byte & 0xf0) == 0xe0) { value = byte & 0x0f; pending = 2; }
    else if ((byte & 0xf8) == 0xf0) { value = byte & 0x07; pending = 3; }
    else if (byte >= 0xfc) { value = byte & 0x03; pending = 5; }
    else if ((byte & 0xfc) == 0xf8) { value = byte & 0x03; pending = 4; }
    else return false;
    return true;
}

constexpr auto Invalid = static_cast<std::size_t>(-1);
constexpr auto Incomplete = static_cast<std::size_t>(-2);
constexpr std::size_t StateSize = 16;
constexpr std::size_t LocaleMaxLength = 3;

std::size_t LocaleToWide(std::uint16_t* destination, const char* source, std::size_t count, unsigned char* state) {
    if (!source) {
        std::memset(state, 0, StateSize);
        return 0;
    }
    if (!count) return Incomplete;
    std::uint64_t value = 0;
    std::memcpy(&value, state, sizeof(value));
    auto pending = static_cast<std::int8_t>(state[PendingOffset]);
    for (std::size_t consumed = 0; consumed < count;) {
        const auto byte = static_cast<unsigned char>(source[consumed++]);
        if ((pending == 0 && byte >= 0xf0) || !DecodeUtf8Byte(byte, value, pending)) {
            errno = 86;
            return Invalid;
        }
        if (pending == 0) {
            if (destination) *destination = static_cast<std::uint16_t>(value);
            StorePending(state, 0);
            return value == 0 ? 0 : consumed;
        }
    }
    std::memcpy(state, &value, sizeof(value));
    StorePending(state, pending);
    return Incomplete;
}

std::size_t LocaleStringToWide(
    std::uint16_t* destination, const char* cursor, std::size_t capacity, unsigned char* state,
    const char*& position, int& error
) {
    constexpr std::size_t SourceBlockBytes = 4096;
    constexpr std::size_t OutputBlockUnits = 512;
    char sourceBlock[SourceBlockBytes];
    const char* blockStart = nullptr;
    std::size_t blockBytes = 0;
    std::uint16_t outputBlock[OutputBlockUnits];
    const char* outputStarts[OutputBlockUnits];
    std::size_t outputBase = 0;
    std::size_t outputCount = 0;
    std::size_t converted = 0;
    bool directFirstUnit = static_cast<std::int8_t>(state[PendingOffset]) != 0;

    const auto readByte = [&](const char* address, char& byte) {
        const auto at = reinterpret_cast<std::uintptr_t>(address);
        if (blockBytes != 0) {
            const auto start = reinterpret_cast<std::uintptr_t>(blockStart);
            if (at >= start && at < start + blockBytes) {
                byte = sourceBlock[at - start];
                return true;
            }
        }
        for (const std::size_t attempt : {SourceBlockBytes, SourceBlockBytes / 4, SourceBlockBytes / 16, std::size_t{1}}) {
            bool copied = false;
            try {
                copied = GuestCopyIn_nid_no_patch(sourceBlock, address, attempt);
            } catch (...) {
                copied = false;
            }
            if (copied) {
                blockStart = address;
                blockBytes = attempt;
                byte = sourceBlock[0];
                return true;
            }
        }
        blockBytes = 0;
        return false;
    };
    const auto flush = [&]() {
        if (outputCount == 0) return true;
        bool copied = false;
        try {
            copied = GuestCopyOut_nid_no_patch(destination + outputBase, outputBlock, outputCount * sizeof(std::uint16_t));
        } catch (...) {
            copied = false;
        }
        if (!copied) {
            for (std::size_t index = 0; index < outputCount; ++index) {
                bool written = false;
                try {
                    written = GuestCopyOut_nid_no_patch(destination + outputBase + index, outputBlock + index, sizeof(std::uint16_t));
                } catch (...) {
                    written = false;
                }
                if (!written) {
                    position = outputStarts[index];
                    error = 14;
                    return false;
                }
            }
        }
        outputCount = 0;
        return true;
    };

    while (!destination || converted < capacity) {
        std::uint64_t accumulator = 0;
        std::memcpy(&accumulator, state, sizeof(accumulator));
        auto pending = static_cast<std::int8_t>(state[PendingOffset]);
        std::size_t consumed = 0;
        while (pending != 0 || consumed == 0) {
            if (consumed == LocaleMaxLength) {
                std::memcpy(state, &accumulator, sizeof(accumulator));
                StorePending(state, pending);
                if (destination && !flush()) return Invalid;
                position = cursor;
                error = 86;
                return Invalid;
            }
            char raw = 0;
            if (!readByte(cursor + consumed, raw)) {
                if (destination && !flush()) return Invalid;
                position = cursor;
                error = 14;
                return Invalid;
            }
            const auto byte = static_cast<unsigned char>(raw);
            if ((pending == 0 && byte >= 0xf0) || !DecodeUtf8Byte(byte, accumulator, pending)) {
                if (destination && !flush()) return Invalid;
                position = cursor;
                error = 86;
                return Invalid;
            }
            ++consumed;
        }
        const auto value = static_cast<std::uint16_t>(accumulator);
        if (destination) {
            if (directFirstUnit) {
                directFirstUnit = false;
                bool written = false;
                try {
                    written = GuestCopyOut_nid_no_patch(destination + converted, &value, sizeof(value));
                } catch (...) {
                    written = false;
                }
                if (!written) {
                    position = cursor;
                    error = 14;
                    return Invalid;
                }
            } else {
                if (outputCount == OutputBlockUnits && !flush()) return Invalid;
                if (outputCount == 0) outputBase = converted;
                outputBlock[outputCount] = value;
                outputStarts[outputCount] = cursor;
                ++outputCount;
            }
        }
        StorePending(state, 0);
        if (accumulator == 0) {
            if (destination && !flush()) return Invalid;
            position = nullptr;
            return converted;
        }
        cursor += consumed;
        ++converted;
    }
    if (destination && !flush()) return Invalid;
    position = cursor;
    return converted;
}

int ToInt(std::size_t result) {
    return result == Invalid || result == Incomplete ? -1 : static_cast<int>(result);
}

struct GuestShiftState {
    std::uint64_t value;
    std::int8_t pending;
};

GuestShiftState ReadShiftState(const void* state, const char* message) {
    std::array<unsigned char, PendingOffset + 1> bytes;
    GuestCopyInOrThrow(bytes.data(), state, bytes.size(), message);
    GuestShiftState result{};
    std::memcpy(&result.value, bytes.data(), sizeof(result.value));
    result.pending = static_cast<std::int8_t>(bytes[PendingOffset]);
    return result;
}

void WriteShiftValue(void* state, std::uint64_t value, const char* message) {
    GuestCopyOutOrThrow(state, &value, sizeof(value), message);
}

void WriteShiftPending(void* state, std::int8_t pending, const char* message) {
    const auto stored = static_cast<std::int16_t>(pending);
    GuestCopyOutOrThrow(static_cast<unsigned char*>(state) + PendingOffset, &stored, sizeof(stored), message);
}

template<typename TValue>
void Publish(void* state, std::int8_t pending, TValue* destination, TValue value, const char* stateMessage, const char* destinationMessage) {
    if (destination && !GuestWritable_nid_no_patch(destination, sizeof(value))) throw std::invalid_argument(destinationMessage);
    WriteShiftPending(state, pending, stateMessage);
    if (destination) GuestCopyOutOrThrow(destination, &value, sizeof(value), destinationMessage);
}

}

extern "C" {

int __mb_cur_max_nid_postfix = 1;

int APS5_VABI ___mb_cur_max_nid_postfix() { return static_cast<int>(LocaleMaxLength); }

int APS5_VABI _Getmbcurmax_nid_postfix() { return static_cast<int>(LocaleMaxLength); }

int APS5_VABI mbsinit_nid_postfix(const void* state) {
    if (!state) return 1;
    std::int16_t pending = 0;
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&pending, static_cast<const unsigned char*>(state) + PendingOffset, sizeof(pending));
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(__func__);
    return pending == 0;
}

std::size_t APS5_VABI mbrtowc_nid_postfix(std::uint16_t* destination, const char* source, std::size_t count, void* state) {
    thread_local unsigned char internal[StateSize]{};
    if (!source) {
        destination = nullptr;
        source = "";
    }
    return LocaleToWide(destination, source, count, state ? static_cast<unsigned char*>(state) : internal);
}

std::size_t APS5_VABI mbrlen_nid_postfix(const char* source, std::size_t count, void* state) {
    thread_local unsigned char internal[StateSize]{};
    return LocaleToWide(nullptr, source, count, state ? static_cast<unsigned char*>(state) : internal);
}

int APS5_VABI mbtowc_nid_postfix(std::uint16_t* destination, const char* source, std::size_t count) {
    thread_local unsigned char internal[StateSize]{};
    return ToInt(LocaleToWide(destination, source, count < LocaleMaxLength ? count : LocaleMaxLength, internal));
}

std::size_t APS5_VABI wcrtomb_nid_postfix(char* destination, std::uint16_t value, void*) {
    if (!destination) return 1;
    return EncodeUtf8(destination, value);
}

std::size_t APS5_VABI _Mbrtowc_nid_postfix(std::uint16_t* destination, const char* source, std::size_t count, void* state) {
    return mbrtowc_nid_postfix(destination, source, count, state);
}

std::size_t APS5_VABI _Wcrtomb_nid_postfix(char* destination, std::uint16_t value, void* state) {
    return wcrtomb_nid_postfix(destination, value, state);
}

int APS5_VABI mblen_nid_postfix(const char* source, std::size_t count) {
    unsigned char state[StateSize]{};
    return ToInt(LocaleToWide(nullptr, source, count, state));
}

int APS5_VABI wctomb_nid_postfix(char* destination, std::uint16_t value) {
    if (!destination) return 0;
    return static_cast<int>(EncodeUtf8(destination, value));
}

std::size_t APS5_VABI c32rtomb_nid_postfix(char* destination, std::uint32_t value, void*) {
    char scratch[8];
    if (!destination) {
        destination = scratch;
        value = 0;
    }
    return EncodeUtf8(destination, value);
}

std::size_t APS5_VABI c16rtomb_nid_postfix(char* destination, std::uint16_t unit, void* state) {
    if (!state) GuestFault_nid_no_patch(__func__);
    char scratch[8];
    if (!destination) {
        destination = scratch;
        unit = 0;
    }
    auto* const bytes = static_cast<unsigned char*>(state);
    std::uint64_t value = unit;
    if (bytes[PendingOffset] != 0) {
        if (static_cast<std::uint16_t>(unit + 0x2000) < 0xfc00) return static_cast<std::size_t>(-1);
        std::uint64_t high = 0;
        std::memcpy(&high, bytes, sizeof(high));
        value = high | (unit & 0x3ffu);
        StorePending(bytes, 0);
    } else if (static_cast<std::uint16_t>(unit + 0x2400) >= 0xfc00) {
        const std::uint64_t high = ((static_cast<std::uint64_t>(unit) << 10) + 0x10000) & 0x1ffc00;
        std::memcpy(bytes, &high, sizeof(high));
        StorePending(bytes, 1);
        return 0;
    }
    return EncodeUtf8(destination, value);
}

std::size_t APS5_VABI mbrtoc32_nid_postfix(std::uint32_t* destination, const char* source, std::size_t count, void* state) {
    if (!state) GuestFault_nid_no_patch(__func__);
    if (!source) {
        destination = nullptr;
        source = "";
        count = 1;
    }
    auto [value, pending] = ReadShiftState(state, "mbrtoc32: unreadable conversion state");
    GuestSourceWindow<char, 8> input(source, count, "mbrtoc32: unreadable source");
    for (std::size_t consumed = 0; consumed < count;) {
        const auto byte = static_cast<unsigned char>(input[consumed++]);
        if (!DecodeUtf8Byte(byte, value, pending)) {
            errno = 86;
            return static_cast<std::size_t>(-1);
        }
        if (pending == 0) {
            Publish(state, 0, destination, static_cast<std::uint32_t>(value), "mbrtoc32: unwritable conversion state", "mbrtoc32: unwritable destination");
            return value == 0 ? 0 : consumed;
        }
    }
    WriteShiftValue(state, value, "mbrtoc32: unwritable conversion state");
    WriteShiftPending(state, pending, "mbrtoc32: unwritable conversion state");
    return static_cast<std::size_t>(-2);
}

std::size_t APS5_VABI mbrtoc16_nid_postfix(std::uint16_t* destination, const char* source, std::size_t count, void* state) {
    if (!state) GuestFault_nid_no_patch(__func__);
    if (!source) {
        destination = nullptr;
        source = "";
        count = 1;
    }
    auto [value, pending] = ReadShiftState(state, "mbrtoc16: unreadable conversion state");
    if (pending == LowSurrogatePending) {
        Publish(state, 0, destination, static_cast<std::uint16_t>((value & 0x3ff) | 0xdc00), "mbrtoc16: unwritable conversion state", "mbrtoc16: unwritable destination");
        return static_cast<std::size_t>(-3);
    }
    GuestSourceWindow<char, 8> input(source, count, "mbrtoc16: unreadable source");
    for (std::size_t consumed = 0; consumed < count;) {
        const auto byte = static_cast<unsigned char>(input[consumed++]);
        if (!DecodeUtf8Byte(byte, value, pending)) {
            errno = 86;
            return static_cast<std::size_t>(-1);
        }
        if (pending != 0) continue;
        if (value >= 0x110000) {
            errno = 86;
            return static_cast<std::size_t>(-1);
        }
        if (value >= 0x10000) {
            Publish(state, LowSurrogatePending, destination, static_cast<std::uint16_t>(((value >> 10) + 0x3fc0) | 0xd800), "mbrtoc16: unwritable conversion state", "mbrtoc16: unwritable destination");
            return consumed;
        }
        Publish(state, 0, destination, static_cast<std::uint16_t>(value), "mbrtoc16: unwritable conversion state", "mbrtoc16: unwritable destination");
        return value == 0 ? 0 : consumed;
    }
    WriteShiftValue(state, value, "mbrtoc16: unwritable conversion state");
    WriteShiftPending(state, pending, "mbrtoc16: unwritable conversion state");
    return static_cast<std::size_t>(-2);
}

std::size_t APS5_VABI wcsrtombs_nid_postfix(char* destination, const std::uint16_t** source, std::size_t capacity, void*) {
    const std::uint16_t* wide = nullptr;
    GuestCopyInOrThrow(&wide, source, sizeof(wide), "wcsrtombs: unreadable source pointer");
    GuestSourceWindow<std::uint16_t> input(wide, SIZE_MAX, "wcsrtombs: unreadable source");
    GuestDestinationWindow<char> output(destination, "wcsrtombs: unwritable destination");
    const auto store = [&](const std::uint16_t* next) {
        output.Flush();
        GuestCopyOutOrThrow(source, &next, sizeof(next), "wcsrtombs: unwritable source pointer");
    };
    std::size_t written = 0;
    for (std::size_t index = 0;; ++index) {
        const std::uint16_t unit = input[index];
        char bytes[LocaleMaxLength];
        const std::size_t length = EncodeUtf8(bytes, unit);
        if (destination) {
            if (length > capacity - written) {
                store(wide + index);
                return written;
            }
            for (std::size_t byte = 0; byte < length; ++byte) output.Put(bytes[byte]);
        }
        if (unit == 0) {
            if (destination) store(nullptr);
            return written;
        }
        written += length;
    }
}

struct WideToLocaleMessages {
    const char* badArgument;
    const char* bufferTooSmall;
    const char* unreadableSource;
    const char* unwritableSource;
    const char* unwritableDestination;
    const char* unwritableResult;
};

static int WideToLocaleChecked(
    std::size_t* result, char* destination, std::size_t capacity, const std::uint16_t** source, std::size_t limit,
    bool hasState, bool stopAtLimit, const WideToLocaleMessages& messages
) {
    constexpr int GuestEinval = 22;
    constexpr int GuestErange = 34;
    constexpr auto Failed = static_cast<std::size_t>(-1);
    constexpr std::size_t RsizeMax = SIZE_MAX >> 3;
    const auto violation = [](const char* message, int error) {
        SonyInvokeConstraintHandler(message, nullptr, error);
        return error;
    };
    const auto storeResult = [&](std::size_t value) {
        GuestCopyOutOrThrow(result, &value, sizeof(value), messages.unwritableResult);
    };
    const auto storeSource = [&](const std::uint16_t* next) {
        GuestCopyOutOrThrow(source, &next, sizeof(next), messages.unwritableSource);
    };
    const auto clearDestination = [&] {
        const char terminator = '\0';
        GuestCopyOutOrThrow(destination, &terminator, sizeof(terminator), messages.unwritableDestination);
    };
    const std::uint16_t* wide = nullptr;
    const bool badSizes = destination && (capacity == 0 || capacity > RsizeMax || limit > RsizeMax);
    if (result && source && hasState) GuestCopyInOrThrow(&wide, source, sizeof(wide), messages.unreadableSource);
    if (!wide || badSizes) {
        if (destination && capacity != 0 && capacity <= RsizeMax) clearDestination();
        if (result) storeResult(Failed);
        return violation(messages.badArgument, GuestEinval);
    }
    if (!destination && capacity) {
        storeResult(Failed);
        return violation(messages.badArgument, GuestEinval);
    }
    GuestSourceWindow<std::uint16_t> input(wide, SIZE_MAX, messages.unreadableSource);
    char bytes[LocaleMaxLength];
    if (!destination) {
        std::size_t total = 0;
        for (std::size_t index = 0;; ++index) {
            const std::uint16_t unit = input[index];
            if (unit == 0) break;
            total += EncodeUtf8(bytes, unit);
        }
        storeResult(total);
        return 0;
    }
    GuestDestinationWindow<char> output(destination, messages.unwritableDestination);
    const auto tooSmall = [&](const std::uint16_t* next) {
        output.Flush();
        storeSource(next);
        clearDestination();
        storeResult(Failed);
        return violation(messages.bufferTooSmall, GuestErange);
    };
    std::size_t written = 0;
    std::size_t index = 0;
    while (limit) {
        const std::uint16_t unit = input[index];
        const std::size_t length = EncodeUtf8(bytes, unit);
        if (length > limit && stopAtLimit) break;
        if (length > limit || length > capacity) return tooSmall(wide + index);
        for (std::size_t byte = 0; byte < length; ++byte) output.Put(bytes[byte]);
        if (unit == 0) {
            output.Flush();
            storeSource(nullptr);
            storeResult(written);
            return 0;
        }
        written += length;
        ++index;
        capacity -= length;
        if (!capacity) return tooSmall(wide + index);
        limit -= length;
    }
    output.Put('\0');
    output.Flush();
    storeSource(wide + index);
    storeResult(written);
    return 0;
}

int APS5_VABI wcsrtombs_s_nid_postfix(
    std::size_t* result, char* destination, std::size_t capacity, const std::uint16_t** source, std::size_t limit,
    void* state
) {
    static constexpr WideToLocaleMessages Messages{
        "wcsrtombs_s: bad argument", "wcstombs_s: buffer too small", "wcsrtombs_s: unreadable source",
        "wcsrtombs_s: unwritable source pointer", "wcsrtombs_s: unwritable destination", "wcsrtombs_s: unwritable result",
    };
    return WideToLocaleChecked(result, destination, capacity, source, limit, state != nullptr, false, Messages);
}

int WideToMultibyteChecked_nid_no_patch(
    std::size_t* result, char* destination, std::size_t capacity, const std::uint16_t* source, std::size_t limit
) {
    static constexpr WideToLocaleMessages Messages{
        "wcstombs_s: bad argument", "wcstombs_s: buffer overflow", "wcstombs_s: unreadable source",
        "wcstombs_s: unwritable source pointer", "wcstombs_s: unwritable destination", "wcstombs_s: unwritable result",
    };
    return WideToLocaleChecked(result, destination, capacity, &source, limit, true, limit < capacity, Messages);
}

int APS5_VABI wcstombs_s_nid_postfix(
    std::size_t* result, char* destination, std::size_t capacity, const std::uint16_t* source, std::size_t limit
) {
    return WideToMultibyteChecked_nid_no_patch(result, destination, capacity, source, limit);
}

std::size_t APS5_VABI mbsrtowcs_nid_no_patch(std::uint16_t* destination, const char** source, std::size_t capacity, void* state) {
    thread_local unsigned char internal[StateSize]{};
    auto* const conversionState = state ? static_cast<unsigned char*>(state) : internal;
    unsigned char entryState[StateSize];
    std::memcpy(entryState, conversionState, StateSize);
    const char* cursor = nullptr;
    if (!GuestCopyIn_nid_no_patch(&cursor, source, sizeof(cursor))) GuestFault_nid_no_patch("mbsrtowcs_nid_postfix");
    if (destination) {
        const std::uint16_t zero = 0;
        if (!GuestCopyOut_nid_no_patch(destination, &zero, sizeof(zero))) GuestFault_nid_no_patch("mbsrtowcs_nid_postfix");
    }
    if (!cursor) {
        std::memset(conversionState, 0, StateSize);
        return 0;
    }
    const char* position = cursor;
    int error = 0;
    std::size_t converted = 0;
    try {
        converted = LocaleStringToWide(destination, cursor, capacity, conversionState, position, error);
        if (destination) {
            if (!GuestCopyOut_nid_no_patch(source, &cursor, sizeof(cursor))) GuestFault_nid_no_patch("mbsrtowcs_nid_postfix");
            if (!GuestCopyOut_nid_no_patch(source, &position, sizeof(position))) GuestFault_nid_no_patch("mbsrtowcs_nid_postfix");
        }
    } catch (...) {
        std::memcpy(conversionState, entryState, StateSize);
        throw;
    }
    if (converted == Invalid) {
        if (error == 14) GuestFault_nid_no_patch("mbsrtowcs_nid_postfix");
        errno = error;
    }
    return converted;
}

std::size_t APS5_VABI mbsrtowcs_nid_postfix(std::uint16_t* destination, const char** source, std::size_t capacity, void* state) {
    return mbsrtowcs_nid_no_patch(destination, source, capacity, state);
}

std::size_t APS5_VABI mbstowcs_nid_no_patch(std::uint16_t* dest, const char* src, std::size_t size) {
    if (!src) return 0;
    unsigned char state[StateSize]{};
    const char* position = src;
    int error = 0;
    const auto converted = LocaleStringToWide(dest, src, size, state, position, error);
    if (converted == Invalid) {
        if (error == 14) GuestFault_nid_no_patch("mbstowcs_nid_postfix");
        errno = error;
    }
    return converted;
}

std::size_t APS5_VABI mbstowcs_nid_postfix(std::uint16_t* dest, const char* src, std::size_t size) {
    return mbstowcs_nid_no_patch(dest, src, size);
}

}
