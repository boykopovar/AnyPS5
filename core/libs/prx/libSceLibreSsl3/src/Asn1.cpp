#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/Api.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>
#include "prx/libc/include/General.hpp"

namespace {

constexpr std::int64_t Asn1StringFlagNdef = 0x010;

void Checked(bool copied, int savedErrno, const char* function, const char* what) {
    errno = savedErrno;
    if (!copied) throw std::invalid_argument(std::string(function) + ": " + what);
}

Asn1String ReadString(const Asn1String* string, const char* function) {
    Asn1String copy{};
    const int savedErrno = errno;
    Checked(GuestCopyIn_nid_no_patch(&copy, string, sizeof(copy)), savedErrno, function, "unreadable string");
    return copy;
}

Asn1String ReadStringOrFault(const Asn1String* string, const char* function) {
    Asn1String copy{};
    const int savedErrno = errno;
    const bool copied = string && GuestCopyIn_nid_no_patch(&copy, string, sizeof(copy));
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(function);
    return copy;
}

constexpr int Asn1Library = 13;
constexpr int AnyFunction = 0xfff;
constexpr int MallocFailure = 65;
constexpr int IllegalCharacters = 124;
constexpr int InvalidBmpStringLength = 129;
constexpr int InvalidUniversalStringLength = 133;
constexpr int InvalidUtf8String = 134;
constexpr std::size_t GuestChunkBytes = 4096;

int Utf8Error(int reason) {
    LibreSslPutError_nid_no_patch(Asn1Library, AnyFunction, reason);
    return -1;
}

std::vector<unsigned char> ReadBytes(const unsigned char* data, int length, const char* function) {
    std::vector<unsigned char> bytes(static_cast<std::size_t>(length));
    const int savedErrno = errno;
    Checked(GuestCopyIn_nid_no_patch(bytes.data(), data, bytes.size()), savedErrno, function, "unreadable string data");
    return bytes;
}

std::vector<unsigned char> ReadTerminated(const unsigned char* data, std::size_t limit, const char* function) {
    std::vector<unsigned char> bytes;
    std::array<unsigned char, GuestChunkBytes> chunk{};
    auto address = reinterpret_cast<std::uintptr_t>(data);
    for (;;) {
        const std::size_t count = GuestChunkBytes - address % GuestChunkBytes;
        const int savedErrno = errno;
        Checked(GuestCopyIn_nid_no_patch(chunk.data(), reinterpret_cast<const void*>(address), count), savedErrno, function, "unreadable string data");
        auto* const end = static_cast<unsigned char*>(std::memchr(chunk.data(), 0, count));
        bytes.insert(bytes.end(), chunk.data(), end ? end : chunk.data() + count);
        if (end || bytes.size() > limit) return bytes;
        address += count;
    }
}

int CharacterWidth(int type) {
    switch (type) {
    case 12: return 0;
    case 19:
    case 20:
    case 22:
    case 23:
    case 24:
    case 26: return 1;
    case 28: return 4;
    case 30: return 2;
    default: return -1;
    }
}

bool ReadCharacter(std::span<const unsigned char>& input, int width, std::uint32_t& value) {
    value = 0;
    if (width != 0) {
        if (input.size() < static_cast<std::size_t>(width)) return false;
        for (int index = 0; index < width; ++index) value = (value << 8) | input[index];
        input = input.subspan(width);
    } else {
        const unsigned char lead = input.front();
        const int bytes = lead < 0x80 ? 1 : lead >= 0xc2 && lead <= 0xdf ? 2
            : lead >= 0xe0 && lead <= 0xef ? 3 : lead >= 0xf0 && lead <= 0xf4 ? 4 : 0;
        if (bytes == 0 || input.size() < static_cast<std::size_t>(bytes)) return false;
        value = lead & (0x7f >> (bytes == 1 ? 0 : bytes));
        for (int index = 1; index < bytes; ++index) {
            if ((input[index] & 0xc0) != 0x80) return false;
            value = (value << 6) | (input[index] & 0x3f);
        }
        constexpr std::uint32_t minimum[] = {0, 0, 0x80, 0x800, 0x10000};
        if (value < minimum[bytes]) return false;
        input = input.subspan(bytes);
    }
    return value <= 0x10ffff && (value < 0xd800 || value > 0xdfff);
}

int CharacterBytes(std::uint32_t value) {
    return value < 0x80 ? 1 : value < 0x800 ? 2 : value < 0x10000 ? 3 : 4;
}

void WriteCharacter(unsigned char*& output, std::uint32_t value) {
    const int bytes = CharacterBytes(value);
    if (bytes == 1) {
        *output++ = static_cast<unsigned char>(value);
        return;
    }
    constexpr unsigned char prefix[] = {0, 0, 0xc0, 0xe0, 0xf0};
    *output++ = static_cast<unsigned char>(prefix[bytes] | (value >> (6 * (bytes - 1))));
    for (int index = bytes - 2; index >= 0; --index)
        *output++ = static_cast<unsigned char>(0x80 | ((value >> (6 * index)) & 0x3f));
}

}

extern "C" {
unsigned char* APS5_VABI ASN1_STRING_data_nid_disambig1_nid_postfix(const Asn1String* string) {
    return ReadStringOrFault(string, "ASN1_STRING_data").data;
}

const unsigned char* APS5_VABI ASN1_STRING_get0_data_nid_postfix(const Asn1String* string) {
    return ReadStringOrFault(string, "ASN1_STRING_get0_data").data;
}

int APS5_VABI ASN1_STRING_length_nid_disambig1_nid_postfix(const Asn1String* string) {
    return ReadStringOrFault(string, "ASN1_STRING_length").length;
}

int APS5_VABI ASN1_STRING_to_UTF8_nid_disambig1_nid_postfix(unsigned char** output, Asn1String* value) {
    if (!output || !value) return -1;
    const Asn1String string = ReadString(value, __func__);
    const int width = CharacterWidth(string.type);
    if (width < 0) return -1;
    if (!string.data && string.length < 0) throw std::invalid_argument(std::string(__func__) + ": null terminated-string data");
    std::vector<unsigned char> bytes;
    if (string.length < 0)
        bytes = ReadTerminated(string.data, static_cast<std::size_t>(std::numeric_limits<int>::max()), __func__);
    const std::size_t length = string.length < 0 ? bytes.size() : static_cast<std::size_t>(string.length);
    if (length > static_cast<std::size_t>(std::numeric_limits<int>::max())) throw std::length_error(std::string(__func__) + ": input length overflow");
    if (width == 2 && length % 2 != 0) return Utf8Error(InvalidBmpStringLength);
    if (width == 4 && length % 4 != 0) return Utf8Error(InvalidUniversalStringLength);
    if (!string.data && length != 0) throw std::invalid_argument(std::string(__func__) + ": null nonempty string data");
    if (string.length > 0) bytes = ReadBytes(string.data, string.length, __func__);
    const std::span<const unsigned char> characters(bytes.data(), length);
    std::size_t size = 0;
    for (auto input = characters; !input.empty();) {
        std::uint32_t character;
        if (!ReadCharacter(input, width, character)) return Utf8Error(width == 0 ? InvalidUtf8String : IllegalCharacters);
        size += static_cast<std::size_t>(CharacterBytes(character));
        if (size > static_cast<std::size_t>(std::numeric_limits<int>::max() - 1)) throw std::length_error(std::string(__func__) + ": output length overflow");
    }
    auto* result = static_cast<unsigned char*>(malloc_nid_postfix(size + 1));
    if (!result) {
        if (width == 0) Utf8Error(MallocFailure);
        return Utf8Error(MallocFailure);
    }
    unsigned char* cursor = result;
    for (auto input = characters; !input.empty();) {
        std::uint32_t character;
        ReadCharacter(input, width, character);
        WriteCharacter(cursor, character);
    }
    *cursor = 0;
    const int savedErrno = errno;
    const bool written = GuestCopyOut_nid_no_patch(output, &result, sizeof(result));
    if (!written) free_nid_postfix(result);
    errno = savedErrno;
    if (!written) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    return static_cast<int>(size);
}

int APS5_VABI ASN1_STRING_type_nid_disambig1_nid_postfix(const Asn1String* string) {
    if (!string) throw std::invalid_argument(std::string(__func__) + ": null string");
    return ReadString(string, __func__).type;
}

void APS5_VABI ASN1_INTEGER_free_nid_postfix(Asn1String* integer) {
    if (!integer) return;
    const Asn1String fields = ReadString(integer, __func__);
    if (!(fields.flags & Asn1StringFlagNdef) && fields.data) {
        if (fields.length < 0) throw std::invalid_argument(std::string(__func__) + ": negative length");
        static constexpr std::array<unsigned char, 4096> zeros{};
        const int savedErrno = errno;
        for (std::size_t offset = 0, length = static_cast<std::size_t>(fields.length); offset < length; offset += zeros.size()) {
            const std::size_t chunk = std::min(zeros.size(), length - offset);
            Checked(GuestCopyOut_nid_no_patch(fields.data + offset, zeros.data(), chunk), savedErrno, __func__, "unwritable data");
        }
        free_nid_postfix(fields.data);
    }
    free_nid_postfix(integer);
}

}
