#include "prx/libSceNpCommon/include/Api.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>
#include <string_view>
#include <vector>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"

namespace {

constexpr int NP_ERROR_INVALID_FORMAT = static_cast<int>(0x80558003);
constexpr int NP_ERROR_INVALID_CHARACTER = static_cast<int>(0x80558004);
constexpr int NP_ERROR_BUFFER_TOO_SMALL = static_cast<int>(0x80558008);
constexpr int NP_ERROR_INVALID_ARGUMENT = static_cast<int>(0x80558009);
constexpr int NP_ERROR_OUT_OF_RANGE = static_cast<int>(0x8055800E);

constexpr std::uint32_t NP_FORMAT_UPPERCASE = 1;
constexpr std::uint32_t NP_FORMAT_PREFIX = 2;
constexpr std::uint32_t NP_FORMAT_SIGN = 4;
constexpr std::uint32_t NP_RADIX_MAX = 36;

constexpr char BASE64_ALPHABET[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
constexpr char BASE64URL_ALPHABET[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
constexpr char BASE64_PAD = '=';

constexpr std::array<std::int8_t, 256> MakeBase64DecodeTable(const char* alphabet) {
    std::array<std::int8_t, 256> table{};
    for (int i = 0; i < 256; ++i) table[i] = -1;
    for (int i = 0; i < 64; ++i) table[static_cast<unsigned char>(alphabet[i])] = static_cast<std::int8_t>(i);
    return table;
}

constexpr std::array<std::int8_t, 256> BASE64_DECODE_TABLE = MakeBase64DecodeTable(BASE64_ALPHABET);
constexpr std::array<std::int8_t, 256> BASE64URL_DECODE_TABLE = MakeBase64DecodeTable(BASE64URL_ALPHABET);

int Base64Value(char c, const std::array<std::int8_t, 256>& table) {
    return table[static_cast<unsigned char>(c)];
}

struct Base64Block {
    std::uint32_t bits;
    int bytes;
};

int DecodeLastBlock(const char* src, std::size_t length, const std::array<std::int8_t, 256>& table, Base64Block* block) {
    char c[4] = {BASE64_PAD, BASE64_PAD, BASE64_PAD, BASE64_PAD};
    if (length != 0) std::memcpy(c, src, length);
    const int v0 = Base64Value(c[0], table);
    const int v1 = Base64Value(c[1], table);
    if (v0 < 0 || v1 < 0) return NP_ERROR_INVALID_CHARACTER;
    block->bits = (static_cast<std::uint32_t>(v0) << 18) | (static_cast<std::uint32_t>(v1) << 12);
    if (c[2] == BASE64_PAD) {
        if (c[3] != BASE64_PAD) return NP_ERROR_INVALID_CHARACTER;
        block->bytes = 1;
        return 0;
    }
    const int v2 = Base64Value(c[2], table);
    if (v2 < 0) return NP_ERROR_INVALID_CHARACTER;
    block->bits |= static_cast<std::uint32_t>(v2) << 6;
    if (c[3] == BASE64_PAD) {
        block->bytes = 2;
        return 0;
    }
    const int v3 = Base64Value(c[3], table);
    if (v3 < 0) return NP_ERROR_INVALID_CHARACTER;
    block->bits |= static_cast<std::uint32_t>(v3);
    block->bytes = 3;
    return 0;
}

int Base64Decode(const char* src, std::size_t length, std::uint8_t* dst, std::size_t capacity,
    const std::array<std::int8_t, 256>& table, bool padded) {
    if (padded && (length & 3) != 0) return NP_ERROR_INVALID_FORMAT;
    std::string input(length, '\0');
    if (length != 0 && !GuestCopyIn_nid_no_patch(input.data(), src, length)) return NP_ERROR_INVALID_ARGUMENT;
    const char* cursor = input.data();
    std::size_t remaining = length;
    std::vector<std::uint8_t> output;
    if (dst != nullptr) output.reserve((length / 4 + 1) * 3);
    int decoded = 0;
    const auto* t = table.data();
    while (remaining > 4) {
        const int v0 = t[static_cast<unsigned char>(cursor[0])];
        const int v1 = t[static_cast<unsigned char>(cursor[1])];
        const int v2 = t[static_cast<unsigned char>(cursor[2])];
        const int v3 = t[static_cast<unsigned char>(cursor[3])];
        if ((v0 | v1 | v2 | v3) < 0) return NP_ERROR_INVALID_CHARACTER;
        if (dst != nullptr) {
            if (capacity < 3) return NP_ERROR_INVALID_FORMAT;
            capacity -= 3;
            const std::uint32_t bits = (static_cast<std::uint32_t>(v0) << 18)
                | (static_cast<std::uint32_t>(v1) << 12) | (static_cast<std::uint32_t>(v2) << 6)
                | static_cast<std::uint32_t>(v3);
            output.push_back(static_cast<std::uint8_t>(bits >> 16));
            output.push_back(static_cast<std::uint8_t>(bits >> 8));
            output.push_back(static_cast<std::uint8_t>(bits));
        }
        decoded += 3;
        cursor += 4;
        remaining -= 4;
    }
    if (padded && remaining != 4) return NP_ERROR_INVALID_FORMAT;
    Base64Block block {};
    const int result = DecodeLastBlock(cursor, remaining, table, &block);
    if (result < 0) return result;
    if (dst != nullptr) {
        if (capacity < static_cast<std::size_t>(block.bytes)) return NP_ERROR_INVALID_FORMAT;
        for (int i = 0; i < block.bytes; ++i) output.push_back(static_cast<std::uint8_t>(block.bits >> (16 - 8 * i)));
        if (!output.empty() && !GuestCopyOut_nid_no_patch(dst, output.data(), output.size())) return NP_ERROR_INVALID_ARGUMENT;
    }
    return decoded + block.bytes;
}

int Base64Encode(const std::uint8_t* src, char* dst, std::size_t length, const char* alphabet, bool padded) {
    std::vector<std::uint8_t> input(length);
    if (length != 0 && !GuestCopyIn_nid_no_patch(input.data(), src, length)) return NP_ERROR_INVALID_ARGUMENT;
    std::string output;
    output.reserve((length / 3 + 1) * 4);
    const std::uint8_t* cursor = input.data();
    std::size_t remaining = length;
    for (; remaining >= 3; remaining -= 3, cursor += 3) {
        const std::uint32_t bits = (static_cast<std::uint32_t>(cursor[0]) << 16)
            | (static_cast<std::uint32_t>(cursor[1]) << 8) | static_cast<std::uint32_t>(cursor[2]);
        output.push_back(alphabet[(bits >> 18) & 0x3F]);
        output.push_back(alphabet[(bits >> 12) & 0x3F]);
        output.push_back(alphabet[(bits >> 6) & 0x3F]);
        output.push_back(alphabet[bits & 0x3F]);
    }
    if (remaining != 0) {
        const std::uint32_t bits = (cursor[0] << 16) | (remaining == 2 ? cursor[1] << 8 : 0);
        output.push_back(alphabet[(bits >> 18) & 0x3F]);
        output.push_back(alphabet[(bits >> 12) & 0x3F]);
        if (remaining == 2) output.push_back(alphabet[(bits >> 6) & 0x3F]);
        if (padded) {
            if (remaining == 1) output.push_back(BASE64_PAD);
            output.push_back(BASE64_PAD);
        }
    }
    if (!output.empty() && !GuestCopyOut_nid_no_patch(dst, output.data(), output.size())) return NP_ERROR_INVALID_ARGUMENT;
    return static_cast<int>(output.size());
}

bool IsAsciiAlnum(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

bool IsJidUserByte(char c) {
    return IsAsciiAlnum(c) || c == '+' || c == '-' || c == '.' || c == '_';
}

bool IsJidDomainByte(char c) {
    return IsAsciiAlnum(c) || c == '-' || c == '.' || c == '_';
}

struct JidParts {
    std::string_view user;
    std::string_view domain;
    std::string_view resource;
};

bool ReadJidText(const char* text, std::string& host) {
    constexpr std::uintptr_t Page = 4096;
    auto address = reinterpret_cast<std::uintptr_t>(text);
    char chunk[Page];
    for (;;) {
        const std::size_t size = Page - address % Page;
        if (!GuestCopyIn_nid_no_patch(chunk, reinterpret_cast<const void*>(address), size)) return false;
        const auto* end = static_cast<const char*>(std::memchr(chunk, '\0', size));
        host.append(chunk, end ? static_cast<std::size_t>(end - chunk) : size);
        if (end) return true;
        address += size;
    }
}

JidParts SplitJid(std::string_view text) {
    JidParts parts;
    std::size_t user = 0;
    while (user < text.size() && IsJidUserByte(text[user])) ++user;
    std::size_t position = 0;
    if (user != 0 && user < text.size() && text[user] == '@') {
        parts.user = text.substr(0, user);
        position = user;
    }
    if (position < text.size() && text[position] == '@') ++position;
    std::size_t domain = 0;
    while (position + domain < text.size() && IsJidDomainByte(text[position + domain])) ++domain;
    while (domain != 0 && text[position + domain - 1] == '.') --domain;
    parts.domain = text.substr(position, domain);
    position += domain;
    if (position < text.size()) ++position;
    parts.resource = text.substr(position);
    return parts;
}

constexpr std::array<std::int8_t, 256> MakeHexTable() {
    std::array<std::int8_t, 256> table{};
    for (int i = 0; i < 256; ++i) table[i] = -1;
    for (int i = 0; i < 10; ++i) table[static_cast<unsigned char>('0' + i)] = static_cast<std::int8_t>(i);
    for (int i = 0; i < 6; ++i) {
        table[static_cast<unsigned char>('a' + i)] = static_cast<std::int8_t>(10 + i);
        table[static_cast<unsigned char>('A' + i)] = static_cast<std::int8_t>(10 + i);
    }
    return table;
}

constexpr std::array<std::int8_t, 256> HEX_DECODE_TABLE = MakeHexTable();

int HexValue(char c) {
    return HEX_DECODE_TABLE[static_cast<unsigned char>(c)];
}

char HexDigit(std::uint32_t value, bool uppercase) {
    if (value < 10) return static_cast<char>('0' + value);
    return static_cast<char>((uppercase ? 'A' : 'a') + value - 10);
}

bool CopyHexText(const char* hex, std::string& text) {
    constexpr std::size_t Chunk = 4096;
    std::array<char, Chunk> bytes {};
    auto address = reinterpret_cast<std::uintptr_t>(hex);
    while (true) {
        const std::size_t count = Chunk - address % Chunk;
        if (!GuestCopyIn_nid_no_patch(bytes.data(), reinterpret_cast<const void*>(address), count)) return false;
        if (const auto* end = static_cast<const char*>(std::memchr(bytes.data(), 0, count))) {
            text.append(bytes.data(), static_cast<std::size_t>(end - bytes.data()));
            return true;
        }
        text.append(bytes.data(), count);
        address += count;
    }
}

bool CopyHexRange(const char* hex, std::size_t length, std::string& text) {
    constexpr std::size_t Chunk = 4096;
    std::array<char, Chunk> bytes {};
    auto address = reinterpret_cast<std::uintptr_t>(hex);
    while (text.size() < length) {
        const std::size_t count = std::min(Chunk - address % Chunk, length - text.size());
        if (!GuestCopyIn_nid_no_patch(bytes.data(), reinterpret_cast<const void*>(address), count)) return false;
        text.append(bytes.data(), count);
        address += count;
    }
    return true;
}

int HexLengthError(std::size_t length, std::size_t capacity) {
    if ((length & 1) != 0) return NP_ERROR_INVALID_ARGUMENT;
    if (capacity < length / 2) return NP_ERROR_BUFFER_TOO_SMALL;
    return 0;
}

int ParseHex(std::string_view hex, void* out, std::size_t capacity) {
    if (const int error = HexLengthError(hex.size(), capacity)) return error;
    const std::size_t byteCount = hex.size() / 2;
    std::array<char, 512> stackBytes{};
    std::string heapBytes;
    char* bytes = stackBytes.data();
    if (byteCount > stackBytes.size()) {
        heapBytes.resize(byteCount);
        bytes = heapBytes.data();
    }
    std::size_t stored = 0;
    int result = 0;
    for (std::size_t i = 0; i < hex.size(); i += 2) {
        const int high = HexValue(hex[i]);
        if (high < 0) {
            result = NP_ERROR_INVALID_ARGUMENT;
            break;
        }
        bytes[stored++] = static_cast<char>(high << 4);
        const int low = HexValue(hex[i + 1]);
        if (low < 0) {
            result = NP_ERROR_INVALID_ARGUMENT;
            break;
        }
        bytes[stored - 1] = static_cast<char>((high << 4) | low);
    }
    if (stored != 0 && !GuestCopyOut_nid_no_patch(out, bytes, stored)) return NP_ERROR_INVALID_ARGUMENT;
    return result;
}

int FormatInteger(char* buf, std::size_t size, std::uint64_t magnitude, char sign, std::uint32_t radix,
    std::uint32_t flags, std::size_t* length) {
    if (radix < 1 || radix > NP_RADIX_MAX) return NP_ERROR_INVALID_ARGUMENT;
    std::array<char, 3 + sizeof(magnitude) * CHAR_BIT + 1> formatted;
    char* const end = formatted.data() + formatted.size() - 1;
    *end = '\0';
    char* cur = end;
    const char* const digitsTable = (flags & NP_FORMAT_UPPERCASE) != 0
        ? "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"
        : "0123456789abcdefghijklmnopqrstuvwxyz";
    if (radix == 1) {
        *--cur = '0';
    } else {
        std::uint64_t rest = magnitude;
        do {
            const auto quotient = rest / radix;
            *--cur = digitsTable[rest - quotient * radix];
            rest = quotient;
        } while (rest != 0);
    }
    if ((flags & NP_FORMAT_PREFIX) != 0 && (radix == 8 || radix == 16)) {
        if (radix == 16) *--cur = (flags & NP_FORMAT_UPPERCASE) != 0 ? 'X' : 'x';
        *--cur = '0';
    }
    if (sign != '\0') *--cur = sign;
    const std::size_t outputLength = static_cast<std::size_t>(end - cur);
    if (buf != nullptr) {
        if (size < outputLength + 1) return NP_ERROR_BUFFER_TOO_SMALL;
        if (!GuestCopyOut_nid_no_patch(buf, cur, outputLength + 1)) return NP_ERROR_INVALID_ARGUMENT;
    }
    if (length != nullptr && !GuestCopyOut_nid_no_patch(length, &outputLength, sizeof(outputLength))) return NP_ERROR_INVALID_ARGUMENT;
    return 0;
}

std::uint64_t Magnitude(std::int64_t value) {
    return value < 0 ? 0 - static_cast<std::uint64_t>(value) : static_cast<std::uint64_t>(value);
}

char PlusSign(bool positive, std::uint32_t flags) {
    return positive && (flags & NP_FORMAT_SIGN) != 0 ? '+' : '\0';
}

template <typename Parse>
int ParseInteger(const char* str, std::size_t* parsedLength, Parse parse, bool* saturated, bool truncated) {
    char* end = nullptr;
    parse(str, &end);
    if (end == str) return NP_ERROR_OUT_OF_RANGE;
    if (*saturated && errno == ERANGE) return NP_ERROR_OUT_OF_RANGE;
    const std::size_t length = static_cast<std::size_t>(end - str);
    if (truncated && length == std::strlen(str)) return NP_ERROR_INVALID_ARGUMENT;
    if (parsedLength != nullptr && !GuestCopyOut_nid_no_patch(parsedLength, &length, sizeof(length))) return NP_ERROR_INVALID_ARGUMENT;
    return 0;
}

int CopyToBuffer(char* dst, std::size_t size, const char* src, std::size_t length) {
    if (size < length + 1) return NP_ERROR_BUFFER_TOO_SMALL;
    constexpr std::size_t Chunk = 64 * 1024;
    const std::size_t head = std::min(size, length + Chunk);
    std::string padded(head, '\0');
    std::memcpy(padded.data(), src, length);
    if (!GuestCopyOut_nid_no_patch(dst, padded.data(), head)) return NP_ERROR_INVALID_ARGUMENT;
    for (std::size_t done = head; done < size;) {
        const std::size_t step = std::min(Chunk, size - done);
        if (!GuestCopyOut_nid_no_patch(dst + done, padded.data() + length, step)) return NP_ERROR_INVALID_ARGUMENT;
        done += step;
    }
    return 0;
}

constexpr int NP_UTIL_ERROR_INVALID_ARGUMENT = static_cast<int>(0x80550601);
constexpr int NP_UTIL_ERROR_BUFFER_TOO_SMALL = static_cast<int>(0x80550602);
constexpr int NP_UTIL_ERROR_INVALID_CHARACTER = static_cast<int>(0x80550608);
constexpr int NP_UTIL_ERROR_INVALID_JID = static_cast<int>(0x80550604);
constexpr std::size_t NP_ONLINE_ID_MAX_LENGTH = 16;
constexpr std::size_t NP_ID_RESOURCE_MAX_LENGTH = 4;
constexpr std::size_t JSON_ESCAPE_MARGIN = 7;
constexpr std::size_t JSON_UNICODE_ESCAPE_LENGTH = 6;
constexpr std::size_t JSON_SURROGATE_PAIR_LENGTH = 12;
constexpr std::uint32_t SURROGATE_MASK = 0xFC00;
constexpr std::uint32_t HIGH_SURROGATE = 0xD800;
constexpr std::uint32_t LOW_SURROGATE = 0xDC00;
constexpr char URL_HEX_DIGITS[] = "0123456789ABCDEF";

constexpr std::array<bool, 256> MakeJsonPlainAsciiTable() {
    std::array<bool, 256> table{};
    for (unsigned i = 0x20; i < 0x100; ++i) {
        if (i != 0x7F && i != '"' && i != '/' && i != '\\') table[i] = true;
    }
    return table;
}

constexpr std::array<bool, 256> JSON_PLAIN_ASCII = MakeJsonPlainAsciiTable();

const char* JsonShortEscape(unsigned char c) {
    switch (c) {
    case '\b': return "\\b";
    case '\t': return "\\t";
    case '\n': return "\\n";
    case '\f': return "\\f";
    case '\r': return "\\r";
    case '"': return "\\\"";
    case '/': return "\\/";
    case '\\': return "\\\\";
    default: return nullptr;
    }
}

char JsonShortUnescape(char c) {
    switch (c) {
    case '"': return '"';
    case '\\': return '\\';
    case '/': return '/';
    case 'b': return '\b';
    case 'f': return '\f';
    case 'n': return '\n';
    case 'r': return '\r';
    case 't': return '\t';
    default: return '\0';
    }
}

int ParseUtf16Unit(const char* text, std::uint32_t* unit) {
    *unit = 0;
    for (int i = 0; i < 4; ++i) {
        const int value = HexValue(text[i]);
        if (value < 0) {
            *unit = 0;
            return NP_UTIL_ERROR_BUFFER_TOO_SMALL;
        }
        *unit = (*unit << 4) | static_cast<std::uint32_t>(value);
    }
    return 0;
}

std::size_t EncodeUtf8(std::uint32_t codePoint, char* out) {
    if (codePoint <= 0x7F) {
        out[0] = static_cast<char>(codePoint);
        return 1;
    }
    if (codePoint <= 0x7FF) {
        out[0] = static_cast<char>(0xC0 | (codePoint >> 6));
        out[1] = static_cast<char>(0x80 | (codePoint & 0x3F));
        return 2;
    }
    if (codePoint <= 0xFFFF) {
        out[0] = static_cast<char>(0xE0 | (codePoint >> 12));
        out[1] = static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F));
        out[2] = static_cast<char>(0x80 | (codePoint & 0x3F));
        return 3;
    }
    out[0] = static_cast<char>(0xF0 | (codePoint >> 18));
    out[1] = static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F));
    out[2] = static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F));
    out[3] = static_cast<char>(0x80 | (codePoint & 0x3F));
    return 4;
}

std::uint32_t CombineSurrogates(std::uint32_t high, std::uint32_t low) {
    return 0x10000 + (((high & 0x3FF) << 10) | (low & 0x3FF));
}

bool IsContinuation(char c) {
    return (static_cast<unsigned char>(c) & 0xC0) == 0x80;
}

std::size_t Utf8SequenceLength(unsigned char lead) {
    if (lead >= 0xC2 && lead <= 0xDF) return 2;
    if ((lead & 0xF0) == 0xE0) return 3;
    if ((lead & 0xF8) == 0xF0) return 4;
    return 0;
}

bool IsValidSequence(const char* text, std::size_t length) {
    for (std::size_t i = 1; i < length; ++i) {
        if (!IsContinuation(text[i])) return false;
    }
    return true;
}

bool IsAllowedTextByte(unsigned char c) {
    return (c >= 0x20 && c != 0x7F) || c == '\t' || c == '\n' || c == '\r';
}

struct XmlEntity {
    char character;
    const char* text;
};

constexpr XmlEntity XML_ENTITIES[] = {{'"', "&quot;"}, {'&', "&amp;"}, {'\'', "&apos;"}, {'<', "&lt;"}, {'>', "&gt;"}};

const char* XmlEntityOf(char c) {
    switch (c) {
    case '"': return "&quot;";
    case '&': return "&amp;";
    case '\'': return "&apos;";
    case '<': return "&lt;";
    case '>': return "&gt;";
    default: return nullptr;
    }
}

const XmlEntity* XmlEntityAt(const char* text) {
    for (const XmlEntity& entity : XML_ENTITIES) {
        if (std::strncmp(text, entity.text, std::strlen(entity.text)) == 0) return &entity;
    }
    return nullptr;
}

bool ReadGuestBytes(const char* src, std::size_t length, std::string& host) {
    constexpr std::size_t Chunk = 64 * 1024;
    host.clear();
    for (std::size_t done = 0; done < length;) {
        const std::size_t step = std::min(Chunk, length - done);
        try {
            host.resize(done + step);
        } catch (const std::exception&) {
            return false;
        }
        if (!GuestCopyIn_nid_no_patch(host.data() + done, src + done, step)) return false;
        done += step;
    }
    return true;
}

bool ReadGuestText(const char* text, std::string& host) {
    host.clear();
    if (text == nullptr) return false;
    char chunk[4096];
    for (std::size_t offset = 0;;) {
        const auto address = reinterpret_cast<std::uintptr_t>(text) + offset;
        const std::size_t count = sizeof(chunk) - address % sizeof(chunk);
        if (!GuestCopyIn_nid_no_patch(chunk, text + offset, count)) return false;
        const void* end = std::memchr(chunk, 0, count);
        const std::size_t used = end != nullptr ? static_cast<std::size_t>(static_cast<const char*>(end) - chunk) : count;
        try {
            host.append(chunk, used);
        } catch (const std::exception&) {
            return false;
        }
        if (end != nullptr) return true;
        offset += count;
    }
}

bool ReadGuestNumericText(const char* text, std::string& host, bool& truncated) {
    host.clear();
    truncated = false;
    if (text == nullptr) return false;
    constexpr std::size_t Chunk = 64;
    char chunk[Chunk];
    const auto base = reinterpret_cast<std::uintptr_t>(text);
    bool leading = true;
    for (std::size_t offset = 0;;) {
        if (offset > UINTPTR_MAX - base) return false;
        const auto address = base + offset;
        const std::size_t count = std::min(Chunk, std::size_t{4096} - address % 4096);
        if (!GuestCopyIn_nid_no_patch(chunk, reinterpret_cast<const void*>(address), count)) {
            if (host.empty()) return false;
            truncated = true;
            return true;
        }
        std::size_t used = 0;
        for (; used < count; ++used) {
            const auto c = static_cast<unsigned char>(chunk[used]);
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f') {
                if (!leading) break;
                continue;
            }
            if (c == '+' || c == '-') {
                if (!leading) break;
                leading = false;
                continue;
            }
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) break;
            leading = false;
        }
        try {
            host.append(chunk, used);
        } catch (const std::exception&) {
            host.clear();
            return false;
        }
        if (used != count) return true;
        if (count > SIZE_MAX - offset) return false;
        offset += count;
    }
}

bool HostUtf8StringValid(const char* text, std::size_t size) {
    const char* const end = text + size;
    for (const char* p = text; p < end;) {
        const auto lead = static_cast<unsigned char>(*p);
        std::size_t length = 1;
        if (lead >= 0x80) {
            length = Utf8SequenceLength(lead);
            if (length == 0 || p + length > end) return false;
            for (std::size_t i = 1; i < length; ++i) {
                if (!IsContinuation(p[i])) return false;
            }
        }
        p += length;
    }
    return true;
}

bool ReadXmlSource(const char* src, std::size_t length, std::string& host) {
    constexpr std::size_t Tail = 8;
    if (!ReadGuestBytes(src, length, host)) return false;
    char tail[Tail]{};
    if (!GuestCopyIn_nid_no_patch(tail, src + length, Tail)) {
        for (std::size_t index = 0; index < Tail && GuestCopyIn_nid_no_patch(tail + index, src + length + index, 1); ++index) {}
    }
    host.append(tail, Tail);
    return true;
}

bool ReadNpIdText(const char* text, std::size_t limit, std::string& host) {
    constexpr std::uintptr_t Page = 4096;
    auto address = reinterpret_cast<std::uintptr_t>(text);
    char chunk[Page];
    while (host.size() < limit) {
        const std::size_t size = std::min<std::size_t>(Page - address % Page, limit - host.size());
        if (!GuestCopyIn_nid_no_patch(chunk, reinterpret_cast<const void*>(address), size)) return false;
        const auto* end = static_cast<const char*>(std::memchr(chunk, '\0', size));
        host.append(chunk, end ? static_cast<std::size_t>(end - chunk) : size);
        if (end) return true;
        address += size;
    }
    return true;
}

bool IsUrlSafe(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.'
        || c == '*';
}

struct GuestTextReader {
    static constexpr std::uintptr_t Page = 4096;
    std::array<char, Page> chunk {};
    std::uintptr_t chunkStart = 0;
    std::size_t chunkSize = 0;

    bool ReadByte(const char* guestAddress, unsigned char& value) {
        const auto address = reinterpret_cast<std::uintptr_t>(guestAddress);
        if (chunkSize == 0 || address < chunkStart || address - chunkStart >= chunkSize) {
            const std::size_t size = Page - address % Page;
            const int saved = errno;
            const bool copied = GuestCopyIn_nid_no_patch(chunk.data(), reinterpret_cast<const void*>(address), size);
            errno = saved;
            if (!copied) {
                chunkSize = 0;
                return false;
            }
            chunkStart = address;
            chunkSize = size;
        }
        value = static_cast<unsigned char>(chunk[address - chunkStart]);
        return true;
    }
};

int MeasureGuestTextChar(GuestTextReader& reader, const char* position, std::size_t& length) {
    unsigned char lead = 0;
    if (!reader.ReadByte(position, lead)) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    if (lead == '\0') {
        length = 0;
        return 0;
    }
    if (lead < 0x80) {
        if (!IsAllowedTextByte(lead)) return NP_UTIL_ERROR_INVALID_CHARACTER;
        length = 1;
        return 0;
    }
    length = Utf8SequenceLength(lead);
    if (length == 0) return NP_UTIL_ERROR_INVALID_CHARACTER;
    for (std::size_t offset = 1; offset < length; ++offset) {
        unsigned char next = 0;
        if (!reader.ReadByte(position + offset, next)) return NP_UTIL_ERROR_INVALID_ARGUMENT;
        if (!IsContinuation(static_cast<char>(next))) return NP_UTIL_ERROR_INVALID_CHARACTER;
    }
    return 0;
}

} // namespace

extern "C" {

int APS5_VABI sceNpBase64GetDecodeSize(const char* src, std::size_t length) {
    return Base64Decode(src, length, nullptr, 0, BASE64_DECODE_TABLE, true);
}

int APS5_VABI sceNpBase64Decoder(const char* src, std::size_t length, void* dst, std::size_t capacity) {
    return Base64Decode(src, length, static_cast<std::uint8_t*>(dst), capacity, BASE64_DECODE_TABLE, true);
}

int APS5_VABI sceNpBase64Encoder(const void* src, char* dst, std::size_t length) {
    return Base64Encode(static_cast<const std::uint8_t*>(src), dst, length, BASE64_ALPHABET, true);
}

int APS5_VABI sceNpBase64UrlGetDecodeSize(const char* src, std::size_t length) {
    return Base64Decode(src, length, nullptr, 0, BASE64URL_DECODE_TABLE, false);
}

int APS5_VABI sceNpBase64UrlDecoder(const char* src, std::size_t length, void* dst, std::size_t capacity) {
    return Base64Decode(src, length, static_cast<std::uint8_t*>(dst), capacity, BASE64URL_DECODE_TABLE, false);
}

int APS5_VABI sceNpBase64UrlEncoder(const void* src, char* dst, std::size_t length) {
    return Base64Encode(static_cast<const std::uint8_t*>(src), dst, length, BASE64URL_ALPHABET, false);
}

int APS5_VABI sceNpHexToInt(int c) {
    return HexValue(static_cast<char>(c));
}

int APS5_VABI sceNpIntToHex(std::uint32_t value, bool uppercase) {
    return HexDigit(value, uppercase);
}

int APS5_VABI sceNpUInt32ToStr(char* buf, std::size_t size, std::uint32_t value, std::uint32_t radix, std::uint32_t flags,
    std::size_t* length) {
    return FormatInteger(buf, size, value, PlusSign(value != 0, flags), radix, flags, length);
}

int APS5_VABI sceNpUInt64ToStr(char* buf, std::size_t size, std::uint64_t value, std::uint32_t radix, std::uint32_t flags,
    std::size_t* length) {
    return FormatInteger(buf, size, value, PlusSign(value != 0, flags), radix, flags, length);
}

int APS5_VABI sceNpInt32ToStr(char* buf, std::size_t size, std::int32_t value, std::uint32_t radix, std::uint32_t flags,
    std::size_t* length) {
    const char sign = value < 0 ? '-' : PlusSign(value > 0, flags);
    return FormatInteger(buf, size, Magnitude(value), sign, radix, flags, length);
}

int APS5_VABI sceNpInt64ToStr(char* buf, std::size_t size, std::int64_t value, std::uint32_t radix, std::uint32_t flags,
    std::size_t* length) {
    const char sign = (flags & NP_FORMAT_SIGN) == 0 ? '\0' : value < 0 ? '-' : PlusSign(value > 0, flags);
    return FormatInteger(buf, size, Magnitude(value), sign, radix, flags, length);
}

int APS5_VABI sceNpStrToInt32(const char* str, std::int32_t* value, int base, std::size_t* parsedLength) {
    std::string text;
    bool truncated = false;
    if (!ReadGuestNumericText(str, text, truncated)) return NP_ERROR_INVALID_ARGUMENT;
    long long parsed = 0;
    bool saturated = false;
    const int result = ParseInteger(text.c_str(), parsedLength, [&](const char* s, char** end) {
        parsed = std::strtoll(s, end, base);
        saturated = parsed == LLONG_MIN || parsed == LLONG_MAX;
    }, &saturated, truncated);
    if (result < 0) return result;
    if (parsed != static_cast<std::int32_t>(parsed)) return NP_ERROR_OUT_OF_RANGE;
    const auto narrowed = static_cast<std::int32_t>(parsed);
    if (!GuestCopyOut_nid_no_patch(value, &narrowed, sizeof(narrowed))) return NP_ERROR_INVALID_ARGUMENT;
    return 0;
}

int APS5_VABI sceNpStrToInt64(const char* str, std::int64_t* value, int base, std::size_t* parsedLength) {
    std::string text;
    bool truncated = false;
    if (!ReadGuestNumericText(str, text, truncated)) return NP_ERROR_INVALID_ARGUMENT;
    long long parsed = 0;
    bool saturated = false;
    const int result = ParseInteger(text.c_str(), parsedLength, [&](const char* s, char** end) {
        parsed = std::strtoll(s, end, base);
        saturated = parsed == LLONG_MIN || parsed == LLONG_MAX;
    }, &saturated, truncated);
    if (result < 0) return result;
    const std::int64_t wide = parsed;
    if (!GuestCopyOut_nid_no_patch(value, &wide, sizeof(wide))) return NP_ERROR_INVALID_ARGUMENT;
    return 0;
}

int APS5_VABI sceNpStrToUInt32(const char* str, std::uint32_t* value, int base, std::size_t* parsedLength) {
    std::string text;
    bool truncated = false;
    if (!ReadGuestNumericText(str, text, truncated)) return NP_ERROR_INVALID_ARGUMENT;
    unsigned long long parsed = 0;
    bool saturated = false;
    const int result = ParseInteger(text.c_str(), parsedLength, [&](const char* s, char** end) {
        parsed = std::strtoull(s, end, base);
        saturated = parsed == ULLONG_MAX;
    }, &saturated, truncated);
    if (result < 0) return result;
    if ((parsed >> 32) != 0) return NP_ERROR_OUT_OF_RANGE;
    const auto narrowed = static_cast<std::uint32_t>(parsed);
    if (!GuestCopyOut_nid_no_patch(value, &narrowed, sizeof(narrowed))) return NP_ERROR_INVALID_ARGUMENT;
    return 0;
}

int APS5_VABI sceNpStrToUInt64(const char* str, std::uint64_t* value, int base, std::size_t* parsedLength) {
    std::string text;
    bool truncated = false;
    if (!ReadGuestNumericText(str, text, truncated)) return NP_ERROR_INVALID_ARGUMENT;
    unsigned long long parsed = 0;
    bool saturated = false;
    const int result = ParseInteger(text.c_str(), parsedLength, [&](const char* s, char** end) {
        parsed = std::strtoull(s, end, base);
        saturated = parsed == ULLONG_MAX;
    }, &saturated, truncated);
    if (result < 0) return result;
    const std::uint64_t wide = parsed;
    if (!GuestCopyOut_nid_no_patch(value, &wide, sizeof(wide))) return NP_ERROR_INVALID_ARGUMENT;
    return 0;
}

int APS5_VABI sceNpStrBuildHex(char* dst, std::size_t size, const void* src, std::size_t length, bool uppercase) {
    if (size == 0 || length > (size - 1) / 2) return NP_ERROR_BUFFER_TOO_SMALL;
    constexpr std::size_t chunk = 256;
    std::array<std::uint8_t, chunk> bytes{};
    std::array<char, chunk * 2> hex{};
    for (std::size_t offset = 0; offset < length; offset += chunk) {
        const std::size_t count = std::min(chunk, length - offset);
        if (!GuestCopyIn_nid_no_patch(bytes.data(), static_cast<const std::uint8_t*>(src) + offset, count)) return NP_ERROR_INVALID_ARGUMENT;
        for (std::size_t i = 0; i < count; ++i) {
            hex[i * 2] = HexDigit(bytes[i] >> 4, uppercase);
            hex[i * 2 + 1] = HexDigit(bytes[i] & 0xF, uppercase);
        }
        if (!GuestCopyOut_nid_no_patch(dst + offset * 2, hex.data(), count * 2)) return NP_ERROR_INVALID_ARGUMENT;
    }
    const char terminator = '\0';
    if (!GuestCopyOut_nid_no_patch(dst + length * 2, &terminator, sizeof(terminator))) return NP_ERROR_INVALID_ARGUMENT;
    return 0;
}

int APS5_VABI sceNpStrParseHex(const char* hex, void* out, std::size_t capacity) {
    std::string text;
    if (!CopyHexText(hex, text)) return NP_ERROR_INVALID_ARGUMENT;
    return ParseHex(text, out, capacity);
}

int APS5_VABI sceNpStrnParseHex(const char* hex, std::size_t length, void* out, std::size_t capacity) {
    if (const int error = HexLengthError(length, capacity)) return error;
    std::string text;
    if (!CopyHexRange(hex, length, text)) return NP_ERROR_INVALID_ARGUMENT;
    return ParseHex(text, out, capacity);
}

int APS5_VABI sceNpStrcpyToBuf(char* dst, std::size_t size, const char* src) {
    if (src == nullptr) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    std::string text;
    const int error = CopyGuestString_nid_no_patch(src, size, text);
    if (error == 63) return NP_ERROR_BUFFER_TOO_SMALL;
    if (error != 0) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    return CopyToBuffer(dst, size, text.data(), text.size());
}

int APS5_VABI sceNpStrncpyToBuf(char* dst, std::size_t size, const char* src, std::size_t maxLength) {
    if (src == nullptr && maxLength == 0) {
        if (size > 1) GuestFault_nid_no_patch(__func__);
        return CopyToBuffer(dst, size, "", 0);
    }
    if (src == nullptr) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    if (size == 0) return NP_ERROR_BUFFER_TOO_SMALL;
    const std::size_t window = std::min(maxLength, size);
    std::string text;
    const int error = CopyGuestString_nid_no_patch(src, window, text);
    if (error == 63 && window == size) return NP_ERROR_BUFFER_TOO_SMALL;
    if (error == 63) {
        text.resize(maxLength);
        if (!GuestCopyIn_nid_no_patch(text.data(), src, maxLength)) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    } else if (error != 0) {
        return NP_UTIL_ERROR_INVALID_ARGUMENT;
    }
    return CopyToBuffer(dst, size, text.data(), text.size());
}

int APS5_VABI sceNpUtilJsonEscape(char* dst, std::size_t dstSize, const char* src, std::size_t srcLength) {
    if (dst == nullptr || dstSize == 0 || src == nullptr || srcLength == 0) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    if (dstSize < JSON_ESCAPE_MARGIN) return NP_UTIL_ERROR_BUFFER_TOO_SMALL;
    std::string existing;
    const int copyError = CopyGuestString_nid_no_patch(dst, dstSize, existing);
    if (copyError == 63) return NP_UTIL_ERROR_BUFFER_TOO_SMALL;
    if (copyError != 0) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    const std::size_t start = existing.size();
    const std::size_t room = start <= dstSize - JSON_ESCAPE_MARGIN ? dstSize - JSON_ESCAPE_MARGIN - start + 1 : 0;
    const std::size_t window = std::min(srcLength, room);
    std::string source;
    if (window != 0) {
        const int sourceError = CopyGuestString_nid_no_patch(src, window, source);
        if (sourceError == 63) {
            if (!ReadGuestBytes(src, window, source)) return NP_UTIL_ERROR_INVALID_ARGUMENT;
        } else if (sourceError != 0) {
            return NP_UTIL_ERROR_INVALID_ARGUMENT;
        }
    }
    std::size_t written = start;
    std::array<char, 512> stackAppended{};
    std::string heapAppended;
    std::size_t appendedLen = 0;
    auto appendSpan = [&](const char* bytes, std::size_t count) {
        if (!heapAppended.empty()) {
            heapAppended.append(bytes, count);
        } else if (appendedLen + count <= stackAppended.size() - 1) {
            std::memcpy(stackAppended.data() + appendedLen, bytes, count);
        } else {
            heapAppended.assign(stackAppended.data(), appendedLen);
            heapAppended.append(bytes, count);
        }
        appendedLen += count;
        written += count;
    };
    const auto finish = [&](int result) {
        if (appendedLen == 0) return result;
        const char* dataPtr = nullptr;
        if (!heapAppended.empty()) {
            heapAppended.push_back('\0');
            dataPtr = heapAppended.c_str();
        } else {
            stackAppended[appendedLen] = '\0';
            dataPtr = stackAppended.data();
        }
        return GuestCopyOut_nid_no_patch(dst + start, dataPtr, appendedLen + 1) ? result : NP_UTIL_ERROR_INVALID_ARGUMENT;
    };
    const char* const srcData = source.data();
    const std::size_t srcAvail = source.size();
    const std::size_t maxWritten = dstSize - JSON_ESCAPE_MARGIN;
    constexpr char JSON_HEX_LOWER[] = "0123456789abcdef";
    for (std::size_t i = 0; i < srcLength;) {
        if (written > maxWritten) return finish(NP_UTIL_ERROR_BUFFER_TOO_SMALL);
        const auto c = i < srcAvail ? static_cast<unsigned char>(srcData[i]) : 0;
        if (c == 0) return finish(0);
        if (JSON_PLAIN_ASCII[c]) {
            const std::size_t safeBudget = maxWritten - written + 1;
            const std::size_t limit = std::min({srcLength, srcAvail, i + safeBudget});
            std::size_t j = i + 1;
            while (j < limit && JSON_PLAIN_ASCII[static_cast<unsigned char>(srcData[j])]) ++j;
            appendSpan(srcData + i, j - i);
            i = j;
            continue;
        }
        if (const char* escape = JsonShortEscape(c)) {
            appendSpan(escape, 2);
        } else {
            const char unicode[6] = {'\\', 'u', '0', '0', JSON_HEX_LOWER[c >> 4], JSON_HEX_LOWER[c & 0xF]};
            appendSpan(unicode, 6);
        }
        ++i;
    }
    return finish(0);
}

int APS5_VABI sceNpUtilJsonUnescape(char* dst, std::size_t dstSize, const char* src, std::size_t srcLength,
    std::size_t* dstLength) {
    if (src == nullptr || srcLength == 0) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    if (dst == nullptr && dstLength == nullptr) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    std::array<char, 1024> stackSource{};
    std::string heapSource;
    const char* cur = nullptr;
    if (srcLength <= stackSource.size()) {
        if (!GuestCopyIn_nid_no_patch(stackSource.data(), src, srcLength)) return NP_UTIL_ERROR_INVALID_ARGUMENT;
        cur = stackSource.data();
    } else {
        if (!ReadGuestBytes(src, srcLength, heapSource)) return NP_UTIL_ERROR_INVALID_ARGUMENT;
        cur = heapSource.data();
    }
    const char* const end = cur + srcLength;
    std::size_t count = 0;
    int status = 0;
    std::array<char, 1024> stackOut{};
    std::string heapOut;
    auto appendOut = [&](const char* bytes, std::size_t length) {
        if (dst == nullptr) return;
        if (!heapOut.empty()) {
            heapOut.append(bytes, length);
        } else if (count + length <= stackOut.size()) {
            std::memcpy(stackOut.data() + count, bytes, length);
        } else {
            heapOut.assign(stackOut.data(), count);
            heapOut.append(bytes, length);
        }
    };
    auto flushOut = [&](std::size_t bytesToCopy) -> bool {
        if (dst == nullptr || bytesToCopy == 0) return true;
        const char* outPtr = !heapOut.empty() ? heapOut.data() : stackOut.data();
        if (GuestCopyOut_nid_no_patch(dst, outPtr, bytesToCopy)) return true;
        for (std::size_t index = 0; index < bytesToCopy; ++index) {
            if (!GuestCopyOut_nid_no_patch(dst + index, outPtr + index, 1)) break;
        }
        return false;
    };
    auto emit = [&](const char* bytes, std::size_t length, std::size_t consumed) {
        appendOut(bytes, length);
        count += length;
        cur += consumed;
    };
    while (cur < end) {
        if (dst != nullptr && count + 1 > dstSize) {
            if (!flushOut(count)) return NP_UTIL_ERROR_INVALID_ARGUMENT;
            return NP_UTIL_ERROR_BUFFER_TOO_SMALL;
        }
        const std::size_t remaining = static_cast<std::size_t>(end - cur);
        if (cur[0] != '\\') {
            const char* slash = static_cast<const char*>(std::memchr(cur, '\\', remaining));
            std::size_t run = slash ? static_cast<std::size_t>(slash - cur) : remaining;
            if (dst != nullptr) {
                const std::size_t room = dstSize - count;
                if (run > room) run = room;
            }
            emit(cur, run, run);
            continue;
        }
        if (remaining < 2) {
            emit(cur, 1, 1);
            continue;
        }
        if (const char simple = JsonShortUnescape(cur[1])) {
            emit(&simple, 1, 2);
            continue;
        }
        if (cur[1] != 'u' || remaining < JSON_UNICODE_ESCAPE_LENGTH) {
            emit(cur, 1, 1);
            continue;
        }
        std::uint32_t unit = 0;
        int result = ParseUtf16Unit(cur + 2, &unit);
        if (result < 0) {
            status = result;
            emit(cur, 1, 1);
            continue;
        }
        status = 0;
        char encoded[4] = {};
        if ((unit & SURROGATE_MASK) != HIGH_SURROGATE) {
            const std::size_t length = EncodeUtf8(unit, encoded);
            if (dst != nullptr && count + length > dstSize) {
                if (!flushOut(count)) return NP_UTIL_ERROR_INVALID_ARGUMENT;
                return NP_UTIL_ERROR_BUFFER_TOO_SMALL;
            }
            emit(encoded, length, JSON_UNICODE_ESCAPE_LENGTH);
            continue;
        }
        std::uint32_t low = 0;
        if (remaining < JSON_SURROGATE_PAIR_LENGTH || cur[6] != '\\' || cur[7] != 'u') {
            emit(cur, 1, 1);
            continue;
        }
        result = ParseUtf16Unit(cur + 8, &low);
        if (result < 0) {
            status = result;
            emit(cur, 1, 1);
            continue;
        }
        if ((low & SURROGATE_MASK) != LOW_SURROGATE) {
            emit(cur, 1, 1);
            continue;
        }
        const std::size_t length = EncodeUtf8(CombineSurrogates(unit, low), encoded);
        if (dst != nullptr && count + length > dstSize) {
            if (!flushOut(count)) return NP_UTIL_ERROR_INVALID_ARGUMENT;
            return NP_UTIL_ERROR_BUFFER_TOO_SMALL;
        }
        emit(encoded, length, JSON_SURROGATE_PAIR_LENGTH);
    }
    if (dst != nullptr && !flushOut(count)) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    const std::size_t totalWithTerminator = count + 1;
    if (dst != nullptr && totalWithTerminator > dstSize) return NP_UTIL_ERROR_BUFFER_TOO_SMALL;
    if (dstLength != nullptr && !GuestCopyOut_nid_no_patch(dstLength, &totalWithTerminator, sizeof(totalWithTerminator)))
        return NP_UTIL_ERROR_INVALID_ARGUMENT;
    if (dst != nullptr) {
        const char terminator = '\0';
        if (!GuestCopyOut_nid_no_patch(dst + count, &terminator, sizeof(terminator)))
            return NP_UTIL_ERROR_INVALID_ARGUMENT;
    }
    return status;
}

int APS5_VABI sceNpUtilJsonGetOneChar(char* dst, std::size_t dstSize, const char* src, std::size_t srcLength,
    std::size_t* dstLength, std::size_t* consumed) {
    if (src == nullptr || srcLength == 0) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    if (dst == nullptr && dstLength == nullptr) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    std::array<char, JSON_SURROGATE_PAIR_LENGTH> sourceBuffer{};
    const std::size_t fetch = std::min<std::size_t>(srcLength, JSON_SURROGATE_PAIR_LENGTH);
    if (!GuestCopyIn_nid_no_patch(sourceBuffer.data(), src, fetch)) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    const char* source = sourceBuffer.data();
    std::size_t decoded = 1;
    std::size_t used = 1;
    int status = 0;
    char encoded[4] = {};
    const auto lead = static_cast<unsigned char>(source[0]);
    if (lead == '\\') {
        used = 2;
        if (srcLength < 2) {
            status = NP_UTIL_ERROR_BUFFER_TOO_SMALL;
        } else if (const char simple = JsonShortUnescape(source[1])) {
            encoded[0] = simple;
        } else if (source[1] != 'u') {
            used = 1;
            encoded[0] = '\\';
        } else {
            used = JSON_UNICODE_ESCAPE_LENGTH;
            std::uint32_t unit = 0;
            if (srcLength < JSON_UNICODE_ESCAPE_LENGTH || ParseUtf16Unit(source + 2, &unit) < 0) {
                status = NP_UTIL_ERROR_BUFFER_TOO_SMALL;
            } else if ((unit & SURROGATE_MASK) != HIGH_SURROGATE) {
                decoded = EncodeUtf8(unit, encoded);
            } else {
                used = JSON_SURROGATE_PAIR_LENGTH;
                std::uint32_t low = 0;
                if (srcLength < JSON_SURROGATE_PAIR_LENGTH || source[6] != '\\' || source[7] != 'u' || ParseUtf16Unit(source + 8, &low) < 0
                    || (low & SURROGATE_MASK) != LOW_SURROGATE) {
                    status = NP_UTIL_ERROR_BUFFER_TOO_SMALL;
                } else {
                    decoded = EncodeUtf8(CombineSurrogates(unit, low), encoded);
                }
            }
        }
    } else if (const std::size_t length = Utf8SequenceLength(lead); length != 0 && srcLength < length) {
        decoded = 0;
        used = length;
        status = NP_UTIL_ERROR_BUFFER_TOO_SMALL;
    } else if (length != 0 && IsValidSequence(source, length)) {
        decoded = length;
        used = length;
        std::memcpy(encoded, source, length);
    } else {
        encoded[0] = source[0];
    }
    if (status == 0 && dst != nullptr && dstSize < decoded) status = NP_UTIL_ERROR_BUFFER_TOO_SMALL;
    if (status == 0 && dst != nullptr && !GuestCopyOut_nid_no_patch(dst, encoded, decoded)) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    if (dstLength != nullptr && !GuestCopyOut_nid_no_patch(dstLength, &decoded, sizeof(decoded))) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    if (consumed != nullptr && !GuestCopyOut_nid_no_patch(consumed, &used, sizeof(used))) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    return status;
}

int APS5_VABI sceNpUtilXmlEscape(char* dst, std::size_t dstSize, const char* src, std::size_t srcLength, std::size_t* required) {
    if (src == nullptr || srcLength == 0 || (dst == nullptr && required == nullptr)) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    std::array<char, 1024 + 8> stackSource{};
    std::string heapSource;
    const char* text = nullptr;
    if (srcLength <= 1024) {
        if (!GuestCopyIn_nid_no_patch(stackSource.data(), src, srcLength)) return NP_UTIL_ERROR_INVALID_ARGUMENT;
        char* const tail = stackSource.data() + srcLength;
        if (!GuestCopyIn_nid_no_patch(tail, src + srcLength, 8)) {
            for (std::size_t index = 0; index < 8 && GuestCopyIn_nid_no_patch(tail + index, src + srcLength + index, 1); ++index) {}
        }
        text = stackSource.data();
    } else {
        if (!ReadXmlSource(src, srcLength, heapSource)) return NP_UTIL_ERROR_INVALID_ARGUMENT;
        text = heapSource.data();
    }
    std::array<char, 1024> stackOut{};
    std::string heapOut;
    std::size_t length = 0;
    auto appendOut = [&](const char* bytes, std::size_t count) {
        if (dst == nullptr) return;
        if (!heapOut.empty()) {
            heapOut.append(bytes, count);
        } else if (length + count <= stackOut.size()) {
            std::memcpy(stackOut.data() + length, bytes, count);
        } else {
            heapOut.assign(stackOut.data(), length);
            heapOut.append(bytes, count);
        }
    };
    const auto flush = [&](int result) {
        if (dst != nullptr && length != 0) {
            const char* outPtr = !heapOut.empty() ? heapOut.data() : stackOut.data();
            if (!GuestCopyOut_nid_no_patch(dst, outPtr, length)) return NP_UTIL_ERROR_INVALID_ARGUMENT;
        }
        return result;
    };
    const char* const end = text + srcLength;
    do {
        const auto lead = static_cast<unsigned char>(*text);
        const char* piece = text;
        std::size_t pieceLength = 1;
        std::size_t consumed = 1;
        if (lead < 0x80) {
            if (!IsAllowedTextByte(lead)) return flush(NP_UTIL_ERROR_INVALID_CHARACTER);
            if (const char* entity = XmlEntityOf(*text)) {
                piece = entity;
                pieceLength = std::strlen(entity);
            } else {
                const char* spanStart = text;
                const std::size_t avail = static_cast<std::size_t>(end - text);
                const std::size_t maxSpan = dst != nullptr
                    ? (dstSize > length ? std::min(avail, dstSize - length) : 0)
                    : avail;
                if (dst != nullptr && maxSpan == 0) return flush(NP_UTIL_ERROR_BUFFER_TOO_SMALL);
                std::size_t span = 1;
                while (span < maxSpan) {
                    const auto next = static_cast<unsigned char>(spanStart[span]);
                    if (next >= 0x80 || !IsAllowedTextByte(next) || XmlEntityOf(static_cast<char>(next)) != nullptr) break;
                    ++span;
                }
                appendOut(spanStart, span);
                length += span;
                text += span;
                continue;
            }
        } else {
            consumed = pieceLength = Utf8SequenceLength(lead);
            if (pieceLength == 0 || !IsValidSequence(text, pieceLength)) return flush(NP_UTIL_ERROR_INVALID_CHARACTER);
        }
        if (dst != nullptr) {
            if (length + pieceLength > dstSize) return flush(NP_UTIL_ERROR_BUFFER_TOO_SMALL);
            appendOut(piece, pieceLength);
        }
        length += pieceLength;
        text += consumed;
    } while (text < end);
    if (dst != nullptr) {
        if (length + 1 > dstSize) return flush(NP_UTIL_ERROR_BUFFER_TOO_SMALL);
        const char terminator = '\0';
        appendOut(&terminator, 1);
        ++length;
        if (flush(0) != 0) return NP_UTIL_ERROR_INVALID_ARGUMENT;
        const std::size_t needed = length;
        if (required != nullptr && !GuestCopyOut_nid_no_patch(required, &needed, sizeof(needed)))
            return NP_UTIL_ERROR_INVALID_ARGUMENT;
        return 0;
    }
    const std::size_t needed = length + 1;
    if (required != nullptr && !GuestCopyOut_nid_no_patch(required, &needed, sizeof(needed))) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    return 0;
}

int APS5_VABI sceNpUtilXmlUnescape(char* dst, std::size_t dstSize, const char* src, std::size_t srcLength, std::size_t* required) {
    if (src == nullptr || srcLength == 0 || (dst == nullptr && required == nullptr)) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    std::array<char, 1024 + 8> stackSource{};
    std::string heapSource;
    const char* text = nullptr;
    if (srcLength <= 1024) {
        if (!GuestCopyIn_nid_no_patch(stackSource.data(), src, srcLength)) return NP_UTIL_ERROR_INVALID_ARGUMENT;
        char* const tail = stackSource.data() + srcLength;
        if (!GuestCopyIn_nid_no_patch(tail, src + srcLength, 8)) {
            for (std::size_t index = 0; index < 8 && GuestCopyIn_nid_no_patch(tail + index, src + srcLength + index, 1); ++index) {}
        }
        text = stackSource.data();
    } else {
        if (!ReadXmlSource(src, srcLength, heapSource)) return NP_UTIL_ERROR_INVALID_ARGUMENT;
        text = heapSource.data();
    }
    std::array<char, 1024> stackOut{};
    std::string heapOut;
    std::size_t length = 0;
    auto appendOut = [&](const char* bytes, std::size_t count) {
        if (dst == nullptr) return;
        if (!heapOut.empty()) {
            heapOut.append(bytes, count);
        } else if (length + count <= stackOut.size()) {
            std::memcpy(stackOut.data() + length, bytes, count);
        } else {
            heapOut.assign(stackOut.data(), length);
            heapOut.append(bytes, count);
        }
    };
    const auto flush = [&](int result) {
        if (dst != nullptr && length != 0) {
            const char* outPtr = !heapOut.empty() ? heapOut.data() : stackOut.data();
            if (!GuestCopyOut_nid_no_patch(dst, outPtr, length)) return NP_UTIL_ERROR_INVALID_ARGUMENT;
        }
        return result;
    };
    const char* const end = text + srcLength;
    do {
        if (dst != nullptr && length + 1 > dstSize) return flush(NP_UTIL_ERROR_BUFFER_TOO_SMALL);
        if (*text != '&') {
            const std::size_t avail = static_cast<std::size_t>(end - text);
            const char* amp = static_cast<const char*>(std::memchr(text, '&', avail));
            std::size_t span = amp ? static_cast<std::size_t>(amp - text) : avail;
            if (dst != nullptr) {
                const std::size_t room = dstSize - length;
                if (span > room) span = room;
            }
            appendOut(text, span);
            length += span;
            text += span;
            continue;
        }
        char character = '&';
        std::size_t consumed = 1;
        if (const XmlEntity* entity = XmlEntityAt(text)) {
            character = entity->character;
            consumed = std::strlen(entity->text);
        }
        appendOut(&character, 1);
        ++length;
        text += consumed;
    } while (text < end);
    if (dst != nullptr) {
        if (length + 1 > dstSize) return flush(NP_UTIL_ERROR_BUFFER_TOO_SMALL);
        const char terminator = '\0';
        appendOut(&terminator, 1);
        ++length;
        if (flush(0) != 0) return NP_UTIL_ERROR_INVALID_ARGUMENT;
        const std::size_t needed = length;
        if (required != nullptr && !GuestCopyOut_nid_no_patch(required, &needed, sizeof(needed)))
            return NP_UTIL_ERROR_INVALID_ARGUMENT;
        return 0;
    }
    const std::size_t needed = length + 1;
    if (required != nullptr && !GuestCopyOut_nid_no_patch(required, &needed, sizeof(needed))) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    return 0;
}

int APS5_VABI sceNpUtilGetNthChar(std::size_t index, const char* text, const char** character) {
    if (text == nullptr || character == nullptr) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    GuestTextReader reader;
    const char* position = text;
    for (std::size_t i = 0; i < index; ++i) {
        std::size_t length = 0;
        const int error = MeasureGuestTextChar(reader, position, length);
        if (error != 0) return error;
        if (length == 0) break;
        position += length;
    }
    const int saved = errno;
    const bool written = GuestWritable_nid_no_patch(character, sizeof(position))
        && GuestCopyOut_nid_no_patch(character, &position, sizeof(position));
    errno = saved;
    if (!written) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    return 0;
}

int APS5_VABI sceNpUtilParseJid(NpJid* jid, const char* text, char* buffer, std::size_t bufferSize, std::size_t* required) {
    if (text == nullptr) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    const bool fill = jid != nullptr && buffer != nullptr;
    if (!fill && required == nullptr) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    const int savedErrno = errno;
    const auto finish = [savedErrno](int result) {
        errno = savedErrno;
        return result;
    };
    const NpJid cleared{};
    if (fill && !GuestCopyOut_nid_no_patch(jid, &cleared, sizeof(cleared))) return finish(NP_UTIL_ERROR_INVALID_ARGUMENT);
    std::string whole;
    if (!ReadJidText(text, whole)) return finish(NP_UTIL_ERROR_INVALID_ARGUMENT);
    const std::size_t start = whole.find_first_not_of(' ');
    if (start == std::string::npos) return finish(NP_UTIL_ERROR_INVALID_JID);
    const JidParts parts = SplitJid(std::string_view(whole).substr(start));
    const std::string_view pieces[] = {parts.user, parts.domain, parts.resource};
    NpJid parsed{};
    const char** fields[] = {&parsed.user, &parsed.domain, &parsed.resource};
    std::string packed;
    std::size_t used = 0;
    for (std::size_t i = 0; i < 3; ++i) {
        const std::size_t size = pieces[i].size() + 1;
        if (fill) {
            if (bufferSize - used < size) return finish(NP_UTIL_ERROR_BUFFER_TOO_SMALL);
            packed.append(pieces[i]);
            packed.push_back('\0');
            *fields[i] = buffer + used;
        }
        used += size;
    }
    if (fill && (!GuestCopyOut_nid_no_patch(buffer, packed.data(), packed.size()) || !GuestCopyOut_nid_no_patch(jid, &parsed, sizeof(parsed))))
        return finish(NP_UTIL_ERROR_INVALID_ARGUMENT);
    if (required != nullptr && !GuestCopyOut_nid_no_patch(required, &used, sizeof(used))) return finish(NP_UTIL_ERROR_INVALID_ARGUMENT);
    return finish(0);
}

int APS5_VABI sceNpUtilJidToNpId(NpIdFull* npId, const NpJid* jid) {
    if (npId == nullptr || jid == nullptr) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    const int savedErrno = errno;
    const auto finish = [savedErrno](int result) {
        errno = savedErrno;
        return result;
    };
    NpJid copy{};
    if (!GuestCopyIn_nid_no_patch(&copy, jid, sizeof(copy))) return finish(NP_UTIL_ERROR_INVALID_ARGUMENT);
    if (copy.user == nullptr || copy.domain == nullptr) return finish(NP_UTIL_ERROR_INVALID_JID);
    std::string user;
    std::string domainText;
    std::string resource;
    if (!ReadNpIdText(copy.user, NP_ONLINE_ID_MAX_LENGTH + 1, user) || !ReadNpIdText(copy.domain, SIZE_MAX, domainText)
        || (copy.resource != nullptr && !ReadNpIdText(copy.resource, NP_ID_RESOURCE_MAX_LENGTH + 1, resource)))
        return finish(NP_UTIL_ERROR_INVALID_JID);
    const std::size_t userLength = user.size();
    if (userLength == 0 || userLength > NP_ONLINE_ID_MAX_LENGTH) return finish(NP_UTIL_ERROR_INVALID_JID);
    const char* domain = domainText.c_str();
    if (!IsAsciiAlnum(domain[0]) || !IsAsciiAlnum(domain[1]) || domain[2] != '.' || !IsAsciiAlnum(domain[3]) || !IsAsciiAlnum(domain[4])
        || domain[5] != '.') {
        return finish(NP_UTIL_ERROR_INVALID_JID);
    }
    const char* label = domain + 6;
    while (*label != '.') {
        if (*label == '\0') return finish(NP_UTIL_ERROR_INVALID_JID);
        ++label;
    }
    if (std::strcmp(label + 1, "playstation.net") != 0) return finish(NP_UTIL_ERROR_INVALID_JID);
    const std::size_t resourceLength = resource.size();
    if (resourceLength > NP_ID_RESOURCE_MAX_LENGTH) return finish(NP_UTIL_ERROR_INVALID_JID);
    NpIdFull local{};
    std::memcpy(local.handle.data, user.data(), userLength);
    local.opt[0] = static_cast<std::uint8_t>(domain[0]);
    local.opt[1] = static_cast<std::uint8_t>(domain[1]);
    local.opt[2] = static_cast<std::uint8_t>(domain[3]);
    local.opt[3] = static_cast<std::uint8_t>(domain[4]);
    if (resourceLength != 0) std::memcpy(local.opt + 4, resource.data(), resourceLength);
    local.reserved[0] = 1;
    if (!GuestCopyOut_nid_no_patch(npId, &local, sizeof(local))) return finish(NP_UTIL_ERROR_INVALID_ARGUMENT);
    return finish(0);
}

int APS5_VABI sceNpUtilHttpUrlEncode(char* dst, std::size_t dstSize, const char* src, std::size_t srcLength,
    std::size_t* dstLength) {
    if (src == nullptr || srcLength == 0) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    if (dst == nullptr && dstLength == nullptr) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    std::string source;
    if (!ReadGuestBytes(src, srcLength, source)) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    std::string out;
    const auto flush = [&](int result) {
        if (dst != nullptr && !out.empty() && !GuestCopyOut_nid_no_patch(dst, out.data(), out.size())) return NP_UTIL_ERROR_INVALID_ARGUMENT;
        return result;
    };
    std::size_t count = 0;
    for (std::size_t i = 0; i < srcLength; ++i) {
        const auto c = static_cast<unsigned char>(source[i]);
        const bool escaped = c != ' ' && !IsUrlSafe(c);
        const std::size_t length = escaped ? 3 : 1;
        if (dst != nullptr && count + length > dstSize) return flush(NP_UTIL_ERROR_BUFFER_TOO_SMALL);
        if (dst != nullptr) {
            if (escaped) {
                out.push_back('%');
                out.push_back(URL_HEX_DIGITS[c >> 4]);
                out.push_back(URL_HEX_DIGITS[c & 0xF]);
            } else {
                out.push_back(c == ' ' ? '+' : static_cast<char>(c));
            }
        }
        count += length;
    }
    if (dst != nullptr && count + 1 > dstSize) return flush(NP_UTIL_ERROR_BUFFER_TOO_SMALL);
    if (dst != nullptr) {
        out.push_back('\0');
        if (flush(0) != 0) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    }
    const std::size_t needed = count + 1;
    if (dstLength != nullptr && !GuestCopyOut_nid_no_patch(dstLength, &needed, sizeof(needed))) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    return 0;
}

bool APS5_VABI _sceNpMsgPackStrUtilIsValidUtf8StringWithSize(const char* text, std::size_t size) {
    std::string host;
    if (!ReadGuestBytes(text, size, host)) return false;
    return HostUtf8StringValid(host.data(), host.size());
}

bool APS5_VABI _sceNpMsgPackStrUtilIsValidUtf8String(const char* text) {
    std::string host;
    if (!ReadGuestText(text, host)) return false;
    return HostUtf8StringValid(host.data(), host.size());
}

int APS5_VABI sceNpUtilNumChars(const char* text) {
    if (text == nullptr) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    std::string input;
    if (!ReadGuestText(text, input)) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    std::size_t count = 0;
    for (const char* p = input.c_str(); *p != '\0';) {
        const auto lead = static_cast<unsigned char>(*p);
        std::size_t length = 1;
        if (lead < 0x80) {
            if (!IsAllowedTextByte(lead)) return NP_UTIL_ERROR_INVALID_CHARACTER;
        } else {
            length = Utf8SequenceLength(lead);
            if (length == 0) return NP_UTIL_ERROR_INVALID_CHARACTER;
            for (std::size_t i = 1; i < length; ++i) {
                if (p[i] == '\0' || !IsContinuation(p[i])) return NP_UTIL_ERROR_INVALID_CHARACTER;
            }
        }
        p += length;
        ++count;
    }
    return static_cast<int>(count);
}

int APS5_VABI sceNpJwsHs256GetEncodeSize(std::uint32_t payloadSize, std::uint32_t* encodeSize) {
    if (encodeSize == nullptr) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    const std::uint32_t size = ((payloadSize + 2) / 3) * 4 + 0x5E;
    if (!GuestCopyOut_nid_no_patch(encodeSize, &size, sizeof(size))) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    return 0;
}

int APS5_VABI sceNpXmlParseInit(void* context, void* arg2, void* arg3, void* arg4) {
    if (context == nullptr) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    std::array<std::uint8_t, 0x260> parser{};
    std::memcpy(parser.data(), &arg2, sizeof(arg2));
    std::memcpy(parser.data() + 0x250, &arg3, sizeof(arg3));
    std::memcpy(parser.data() + 0x258, &arg4, sizeof(arg4));
    if (!GuestCopyOut_nid_no_patch(context, parser.data(), parser.size())) return NP_UTIL_ERROR_INVALID_ARGUMENT;
    return 0;
}

}
