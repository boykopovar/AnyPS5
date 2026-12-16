#include "prx/libSceHttp/include/Http.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libSceHttp/src/HttpErrors.hpp"
#include "prx/libSceHttp/src/GuestAccess.hpp"

namespace {

constexpr uint32_t URI_BUILD_WITH_SCHEME = 0x01;
constexpr uint32_t URI_BUILD_WITH_HOSTNAME = 0x02;
constexpr uint32_t URI_BUILD_WITH_PORT = 0x04;
constexpr uint32_t URI_BUILD_WITH_PATH = 0x08;
constexpr uint32_t URI_BUILD_WITH_USERNAME = 0x10;
constexpr uint32_t URI_BUILD_WITH_PASSWORD = 0x20;
constexpr uint32_t URI_BUILD_WITH_QUERY = 0x40;
constexpr uint32_t URI_BUILD_WITH_FRAGMENT = 0x80;
constexpr size_t URI_MAX_LENGTH = 0x3FFF;

struct UriParts {
    bool opaque = false;
    std::string_view scheme;
    std::string_view username;
    std::string_view password;
    std::string_view hostname;
    std::string path;
    size_t pathSpace = 0;
    std::string_view query;
    std::string_view fragment;
    uint16_t port = 0;
};

constexpr std::array<bool, 256> MakeHostLut() {
    std::array<bool, 256> lut{};
    for (int c = 'a'; c <= 'z'; ++c) lut[c] = true;
    for (int c = 'A'; c <= 'Z'; ++c) lut[c] = true;
    for (int c = '0'; c <= '9'; ++c) lut[c] = true;
    lut[static_cast<unsigned char>('-')] = true;
    lut[static_cast<unsigned char>('.')] = true;
    lut[static_cast<unsigned char>('_')] = true;
    return lut;
}

constexpr std::array<bool, 256> MakeUserinfoLut() {
    auto lut = MakeHostLut();
    for (const char c : std::string_view("~!$&'()*+,;=%:")) {
        lut[static_cast<unsigned char>(c)] = true;
    }
    return lut;
}

constexpr std::array<bool, 256> MakeUnreservedLut() {
    std::array<bool, 256> lut{};
    for (int c = 'a'; c <= 'z'; ++c) lut[c] = true;
    for (int c = 'A'; c <= 'Z'; ++c) lut[c] = true;
    for (int c = '0'; c <= '9'; ++c) lut[c] = true;
    lut[static_cast<unsigned char>('-')] = true;
    lut[static_cast<unsigned char>('_')] = true;
    lut[static_cast<unsigned char>('.')] = true;
    lut[static_cast<unsigned char>('~')] = true;
    return lut;
}

constexpr std::array<bool, 256> MakeOldSdkUnescapeLut() {
    std::array<bool, 256> lut{};
    for (int c = 'a'; c <= 'z'; ++c) lut[c] = true;
    for (int c = 'A'; c <= 'Z'; ++c) lut[c] = true;
    for (int c = '0'; c <= '9'; ++c) lut[c] = true;
    lut[static_cast<unsigned char>('*')] = true;
    lut[static_cast<unsigned char>('-')] = true;
    lut[static_cast<unsigned char>('.')] = true;
    lut[static_cast<unsigned char>('_')] = true;
    lut[static_cast<unsigned char>('+')] = true;
    return lut;
}

constexpr std::array<std::int8_t, 256> MakeHexValLut() {
    std::array<std::int8_t, 256> lut{};
    lut.fill(-1);
    for (int c = '0'; c <= '9'; ++c) lut[c] = static_cast<std::int8_t>(c - '0');
    for (int c = 'a'; c <= 'f'; ++c) lut[c] = static_cast<std::int8_t>(10 + c - 'a');
    for (int c = 'A'; c <= 'F'; ++c) lut[c] = static_cast<std::int8_t>(10 + c - 'A');
    return lut;
}

constexpr auto kHostLut = MakeHostLut();
constexpr auto kUserinfoLut = MakeUserinfoLut();
constexpr auto kUnreservedLut = MakeUnreservedLut();
constexpr auto kOldSdkUnescapeLut = MakeOldSdkUnescapeLut();
constexpr auto kHexValLut = MakeHexValLut();

bool isAsciiAlpha(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool isAsciiDigit(char c) {
    return c >= '0' && c <= '9';
}

char toAsciiLower(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
}

bool equalsIgnoreCase(std::string_view left, std::string_view right) {
    if (left.size() != right.size()) return false;
    for (size_t i = 0; i < left.size(); ++i) {
        if (toAsciiLower(left[i]) != toAsciiLower(right[i])) return false;
    }
    return true;
}

uint16_t defaultPort(std::string_view scheme) {
    if (scheme.size() >= 5 && equalsIgnoreCase(scheme.substr(0, 5), "https")) return 443;
    if (scheme.size() >= 4 && equalsIgnoreCase(scheme.substr(0, 4), "http")) return 80;
    return 0;
}

bool isHostCharacter(char c) {
    return kHostLut[static_cast<unsigned char>(c)];
}

bool isUserinfoCharacter(char c) {
    return kUserinfoLut[static_cast<unsigned char>(c)];
}

void SweepPathInto(char* dst, const char* src, size_t srcSize) {
    const size_t length = srcSize - 1;
    if (src[0] != '/') {
        std::memcpy(dst, src, length);
        dst[length] = '\0';
        return;
    }

    dst[0] = '/';
    dst[1] = '\0';
    size_t end = 0;
    size_t pos = 1;
    while (pos < length) {
        if (src[pos] == '.' && pos + 1 < length && src[pos + 1] == '/') {
            pos += 2;
            continue;
        }
        if (src[pos] == '.' && pos + 2 <= length && src[pos + 1] == '.' && src[pos + 2] == '/') {
            if (end != 0) {
                dst[end] = '\0';
                end = static_cast<size_t>(std::strrchr(dst, '/') - dst);
                dst[end + 1] = '\0';
            }
            pos += 3;
            continue;
        }
        size_t count = length - pos;
        if (const void* slash = std::memchr(src + pos, '/', length - pos)) {
            count = static_cast<size_t>(static_cast<const char*>(slash) + 1 - (src + pos));
        }
        std::memcpy(dst + end + 1, src + pos, count);
        dst[end + 1 + count] = '\0';
        end += count;
        pos += count;
    }
}

std::string sweptPath(std::string_view path) {
    if (path.empty() || path[0] != '/' || path.find('.') == std::string_view::npos) {
        return std::string(path);
    }
    const std::string source(path);
    std::string swept(source.size() + 1, '\0');
    SweepPathInto(swept.data(), source.c_str(), source.size() + 1);
    swept.resize(std::strlen(swept.c_str()));
    return swept;
}

size_t schemeLength(std::string_view uri) {
    size_t schemeEnd = 0;
    if (!uri.empty() && (isAsciiAlpha(uri[0]) || uri[0] == '+' || uri[0] == '-' || uri[0] == '.')) {
        schemeEnd = 1;
        while (schemeEnd < uri.size() && (isAsciiAlpha(uri[schemeEnd]) || isAsciiDigit(uri[schemeEnd]) || uri[schemeEnd] == '+'
            || uri[schemeEnd] == '-' || uri[schemeEnd] == '.')) ++schemeEnd;
    }
    return schemeEnd > 0 && schemeEnd < uri.size() && uri[schemeEnd] == ':' ? schemeEnd : 0;
}

bool isOpaque(std::string_view uri) {
    const size_t schemeEnd = schemeLength(uri);
    return !uri.substr(schemeEnd == 0 ? 0 : schemeEnd + 1).starts_with("//");
}

bool CopyGuestCString(const char* source, std::string& destination) {
    destination.clear();
    destination.reserve(128);
    auto address = reinterpret_cast<std::uintptr_t>(source);
    for (;;) {
        char chunk[256];
        const std::size_t count = std::min<std::size_t>(sizeof(chunk), 0x1000 - address % 0x1000);
        if (address > UINTPTR_MAX - count) return false;
        const bool copied = GuestCopyIn_nid_no_patch(chunk, reinterpret_cast<const void*>(address), count);
        if (!copied) return false;
        if (const void* end = std::memchr(chunk, 0, count)) {
            destination.append(chunk, static_cast<const char*>(end) - chunk);
            return true;
        }
        destination.append(chunk, count);
        address += count;
    }
}

bool ProbeGuestCString(const char* source, std::string_view& value) {
    auto address = reinterpret_cast<std::uintptr_t>(source);
    char chunk[256];
    size_t length = 0;
    for (;;) {
        const std::size_t count = std::min<std::size_t>(sizeof(chunk), 0x1000 - address % 0x1000);
        if (address > UINTPTR_MAX - count) return false;
        if (!GuestCopyIn_nid_no_patch(chunk, reinterpret_cast<const void*>(address), count)) return false;
        if (const void* end = std::memchr(chunk, 0, count)) {
            length += static_cast<std::size_t>(static_cast<const char*>(end) - chunk);
            value = std::string_view(source, length);
            return true;
        }
        length += count;
        address += count;
    }
}

bool CopyGuestField(const char* source, size_t limit, std::string& destination) {
    destination.clear();
    if (source == nullptr) return true;
    auto address = reinterpret_cast<std::uintptr_t>(source);
    while (destination.size() < limit) {
        char chunk[256];
        const std::size_t count = std::min({sizeof(chunk), limit - destination.size(),
            static_cast<std::size_t>(0x1000 - address % 0x1000)});
        if (address > UINTPTR_MAX - count) return false;
        if (!GuestCopyIn_nid_no_patch(chunk, reinterpret_cast<const void*>(address), count)) return false;
        if (const void* end = std::memchr(chunk, 0, count)) {
            destination.append(chunk, static_cast<const char*>(end) - chunk);
            return true;
        }
        destination.append(chunk, count);
        address += count;
    }
    return true;
}

bool ZeroGuest(void* destination, std::size_t bytes) {
    const char zeros[1024]{};
    auto* cursor = static_cast<char*>(destination);
    while (bytes != 0) {
        const std::size_t count = std::min(bytes, sizeof(zeros));
        const bool written = GuestCopyOut_nid_no_patch(cursor, zeros, count);
        if (!written) return false;
        cursor += count;
        bytes -= count;
    }
    return true;
}

int parseUri(std::string_view uri, UriParts& parts) {
    if (const size_t schemeEnd = schemeLength(uri); schemeEnd != 0) {
        parts.scheme = uri.substr(0, schemeEnd);
        uri.remove_prefix(schemeEnd + 1);
    }

    parts.opaque = !uri.starts_with("//");
    if (!parts.opaque) uri.remove_prefix(2);

    size_t userinfoEnd = 0;
    while (userinfoEnd < uri.size() && isUserinfoCharacter(uri[userinfoEnd])) ++userinfoEnd;
    if (userinfoEnd < uri.size() && uri[userinfoEnd] == '@') {
        const std::string_view userinfo = uri.substr(0, userinfoEnd);
        const size_t colon = userinfo.find(':');
        parts.username = userinfo.substr(0, colon);
        if (colon != std::string_view::npos) parts.password = userinfo.substr(colon + 1);
        uri.remove_prefix(userinfoEnd + 1);
    }

    if (uri.starts_with('[')) {
        const size_t close = uri.find(']');
        if (close == std::string_view::npos) return ERROR_INVALID_URL;
        parts.hostname = uri.substr(1, close - 1);
        for (const char c : parts.hostname) {
            if (!isHostCharacter(c) && c != ':') return ERROR_INVALID_URL;
        }
        uri.remove_prefix(close + 1);
    } else {
        size_t hostEnd = 0;
        if (!uri.starts_with('.')) {
            while (hostEnd < uri.size() && isHostCharacter(uri[hostEnd])) ++hostEnd;
        }
        parts.hostname = uri.substr(0, hostEnd);
        uri.remove_prefix(hostEnd);
    }

    parts.port = defaultPort(parts.scheme);
    if (uri.starts_with(':')) {
        uri.remove_prefix(1);
        const std::string_view port = uri.substr(0, uri.find('/'));
        uri.remove_prefix(port.size());
        if (port.size() > 5) return ERROR_INVALID_URL;
        uint32_t portValue = 0;
        for (const char c : port) {
            if (!isAsciiDigit(c)) return ERROR_INVALID_URL;
            portValue = portValue * 10 + static_cast<uint32_t>(c - '0');
        }
        if (portValue > 0x10000) return ERROR_INVALID_URL;
        if (!port.empty()) parts.port = static_cast<uint16_t>(portValue);
    }

    const std::string_view path = uri.substr(0, uri.find_first_of("?#"));
    parts.path = sweptPath(path);
    parts.pathSpace = path.size();
    uri.remove_prefix(path.size());

    if (uri.starts_with('?')) {
        parts.query = uri.substr(0, uri.find('#'));
        uri.remove_prefix(parts.query.size());
    }
    parts.fragment = uri;
    return 0;
}

size_t poolSize(const UriParts& parts) {
    const std::string_view fields[] = {parts.scheme, parts.username, parts.password, parts.hostname, parts.query, parts.fragment};
    size_t size = parts.pathSpace + 1;
    for (const std::string_view field : fields) size += field.size() + 1;
    return size;
}

bool ProbeText(const std::string& value, char* out) {
    if (out == nullptr) return true;
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(out, value.data(), value.size() + 1);
    errno = savedErrno;
    return copied;
}

bool ProbeTextRaw(const std::string& value, char* out, size_t bytes) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(out, value.data(), bytes);
    errno = savedErrno;
    return copied;
}

bool ProbeSize(size_t bytes, size_t* require) {
    if (require == nullptr) return true;
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(require, &bytes, sizeof(bytes));
    errno = savedErrno;
    return copied;
}

int copyOut(const std::string& value, char* out, size_t* require, size_t prepare) {
    if (out != nullptr && prepare < value.size() + 1) {
        size_t written = 0;
        while (written < value.size()) {
            const size_t unit = value[written] == '%' ? 3 : 1;
            if (written + unit > prepare) break;
            written += unit;
        }
        if (!ProbeTextRaw(value, out, written)) return ERROR_INVALID_VALUE;
        return ERROR_OUT_OF_MEMORY;
    }
    if (!ProbeSize(value.size() + 1, require)) return ERROR_INVALID_VALUE;
    if (out == nullptr) return 0;
    return ProbeText(value, out) ? 0 : ERROR_INVALID_VALUE;
}

bool WriteUriField(char* dst, std::string_view value) {
    char segStack[512];
    std::vector<char> segHeap;
    const size_t len = value.size();
    char* segPtr = segStack;
    if (len + 1 > sizeof(segStack)) {
        segHeap.resize(len + 1);
        segPtr = segHeap.data();
    }
    if (len != 0) std::memcpy(segPtr, value.data(), len);
    segPtr[len] = '\0';
    const int savedErrno = errno;
    const bool written = GuestCopyOut_nid_no_patch(dst, segPtr, len + 1);
    errno = savedErrno;
    return written;
}

}

extern "C" {

int APS5_VABI sceHttpUriBuild(char* out, size_t* requiredSize, size_t capacity, const SceHttpUriElement* element, uint32_t option) {
    if (!element) return ERROR_INVALID_URL;
    if (!out && !requiredSize) return ERROR_INVALID_VALUE;

    SceHttpUriElement source{};
    if (!GuestCopyIn_nid_no_patch(&source, element, sizeof(source))) return ERROR_INVALID_URL;

    std::string scheme, username, password, hostname, path, query, fragment;
    if (option & (URI_BUILD_WITH_SCHEME | URI_BUILD_WITH_PORT)) {
        if (!CopyGuestField(source.scheme, 32, scheme)) return ERROR_INVALID_URL;
    }
    if (option & URI_BUILD_WITH_USERNAME) {
        if (!CopyGuestField(source.username, 256, username)) return ERROR_INVALID_URL;
    }
    if (option & URI_BUILD_WITH_PASSWORD) {
        if (!CopyGuestField(source.password, 256, password)) return ERROR_INVALID_URL;
    }
    if (option & URI_BUILD_WITH_HOSTNAME) {
        if (!CopyGuestField(source.hostname, 255, hostname)) return ERROR_INVALID_URL;
    }
    if (option & URI_BUILD_WITH_PATH) {
        if (!CopyGuestField(source.path, URI_MAX_LENGTH, path)) return ERROR_INVALID_URL;
    }
    if (option & URI_BUILD_WITH_QUERY) {
        if (!CopyGuestField(source.query, URI_MAX_LENGTH, query)) return ERROR_INVALID_URL;
    }
    if (option & URI_BUILD_WITH_FRAGMENT) {
        if (!CopyGuestField(source.fragment, URI_MAX_LENGTH, fragment)) return ERROR_INVALID_URL;
    }

    std::string uri;
    uri.reserve(128);
    if (option & URI_BUILD_WITH_SCHEME && !scheme.empty()) uri.append(scheme).push_back(':');
    if (source.opaque != 1) uri.append("//");
    uri.append(username);
    if (!password.empty()) uri.append(":").append(password);
    if (!username.empty() || !password.empty()) uri.push_back('@');
    uri.append(hostname);
    if (option & URI_BUILD_WITH_PORT && source.port != 0) {
        std::uint16_t port = 0;
        if (scheme.size() >= 5 && equalsIgnoreCase(scheme.substr(0, 5), "https")) port = 443;
        else if ((scheme.size() >= 4 && equalsIgnoreCase(scheme.substr(0, 4), "http")) || (scheme.size() >= 3 && equalsIgnoreCase(scheme.substr(0, 3), "ttp"))) port = 80;
        if (source.port != port) {
            char portBuf[8];
            const auto res = std::to_chars(portBuf, portBuf + sizeof(portBuf), source.port);
            uri.push_back(':');
            uri.append(portBuf, static_cast<size_t>(res.ptr - portBuf));
        }
    }
    if (option & URI_BUILD_WITH_PATH) uri.append(path);
    if (option & URI_BUILD_WITH_QUERY) uri.append(query);
    if (option & URI_BUILD_WITH_FRAGMENT) uri.append(fragment);
    const size_t size = uri.size() + 1 + ((option & URI_BUILD_WITH_SCHEME) && source.scheme && scheme.empty());
    if (!ProbeSize(size, requiredSize)) return ERROR_INVALID_VALUE;
    if (!out) return 0;
    if (capacity < size) return ERROR_OUT_OF_MEMORY;
    if (!ProbeText(uri, out)) return ERROR_INVALID_VALUE;
    return 0;
}

int APS5_VABI sceHttpUriEscape(char* out, size_t* require, size_t prepare, const char* in) {
    if (!in) return ERROR_INVALID_VALUE;
    if (!out && !require) return ERROR_INVALID_VALUE;

    std::string source;
    if (!CopyGuestCString(in, source)) return ERROR_INVALID_VALUE;

    static constexpr char hex[] = "0123456789ABCDEF";
    std::string escaped;
    size_t spanStart = 0;
    const size_t len = source.size();
    for (size_t i = 0; i < len; ++i) {
        const auto value = static_cast<unsigned char>(source[i]);
        if (kUnreservedLut[value]) continue;
        if (escaped.empty()) escaped.reserve(len + 16);
        if (i > spanStart) escaped.append(source.data() + spanStart, i - spanStart);
        escaped.push_back('%');
        escaped.push_back(hex[value >> 4]);
        escaped.push_back(hex[value & 0xF]);
        spanStart = i + 1;
    }
    if (spanStart == 0) {
        return copyOut(source, out, require, prepare);
    }
    if (len > spanStart) escaped.append(source.data() + spanStart, len - spanStart);
    return copyOut(escaped, out, require, prepare);
}

int APS5_VABI sceHttpUriUnescape(char* out, size_t* requiredSize, size_t capacity, const char* input) {
    if (!input || (!out && !requiredSize)) return ERROR_INVALID_VALUE;
    std::string copied;
    if (!CopyGuestCString(input, copied)) return ERROR_INVALID_VALUE;

    const std::string_view source(copied);
    bool hasPercent = false;
    for (size_t index = 0; index < source.size(); ++index) {
        if (source[index] != '%') continue;
        hasPercent = true;
        if (source.size() - index < 3 ||
            kHexValLut[static_cast<unsigned char>(source[index + 1])] < 0 ||
            kHexValLut[static_cast<unsigned char>(source[index + 2])] < 0) {
            return ERROR_INVALID_URL;
        }
        index += 2;
    }

    if (!source.empty()) {
        const std::uint32_t sdkVersion = ApplicationCompiledSdkVersion();
        if (sdkVersion < 0x1000000) {
            for (size_t index = 0; index < source.size(); ++index) {
                const char value = source[index];
                if (value == '%') {
                    index += 2;
                    continue;
                }
                if (!kOldSdkUnescapeLut[static_cast<unsigned char>(value)]) return ERROR_INVALID_URL;
            }
        }
    }

    std::string decodedBuf;
    const std::string* resultPtr = &copied;
    if (hasPercent) {
        decodedBuf.reserve(source.size());
        size_t spanStart = 0;
        for (size_t index = 0; index < source.size(); ++index) {
            if (source[index] != '%') continue;
            if (index > spanStart) decodedBuf.append(source.data() + spanStart, index - spanStart);
            const auto hi = kHexValLut[static_cast<unsigned char>(source[index + 1])];
            const auto lo = kHexValLut[static_cast<unsigned char>(source[index + 2])];
            decodedBuf.push_back(static_cast<char>((hi << 4) | lo));
            index += 2;
            spanStart = index + 1;
        }
        if (source.size() > spanStart) decodedBuf.append(source.data() + spanStart, source.size() - spanStart);
        resultPtr = &decodedBuf;
    }
    const std::string& unescaped = *resultPtr;
    if (out) {
        if (unescaped.size() >= capacity) {
            if (capacity != 0 && !GuestCopyOut_nid_no_patch(out, unescaped.data(), capacity)) return ERROR_INVALID_VALUE;
            return ERROR_OUT_OF_MEMORY;
        }
        if (!GuestCopyOut_nid_no_patch(out, unescaped.c_str(), unescaped.size() + 1)) return ERROR_INVALID_VALUE;
    }
    const size_t size = unescaped.size() + 1;
    if (requiredSize && !GuestCopyOut_nid_no_patch(requiredSize, &size, sizeof(size))) return ERROR_INVALID_VALUE;
    return 0;
}

int APS5_VABI sceHttpUriMerge(char* merged_url, const char* url, const char* relative_uri, size_t* require, size_t prepare, uint32_t option) {
    if (option != 0 || !url || !relative_uri) return ERROR_INVALID_VALUE;

    std::string_view urlView;
    if (!ProbeGuestCString(url, urlView)) return ERROR_INVALID_URL;

    UriParts base;
    if (const int result = parseUri(urlView, base); result != 0) return result;

    std::string_view relativeView;
    if (!ProbeGuestCString(relative_uri, relativeView)) return ERROR_INVALID_URL;
    const bool relativeOpaque = isOpaque(relativeView);
    if (UriParts relative; !relativeOpaque) {
        if (const int result = parseUri(relativeView, relative); result != 0) return result;
    }

    const size_t urlLength = std::min(urlView.size(), URI_MAX_LENGTH);
    const size_t relativeLength = std::min(relativeView.size(), URI_MAX_LENGTH);
    const size_t size = poolSize(base) + 2 + (urlLength + relativeLength) * 2;
    if (!ProbeSize(size, require)) return ERROR_INVALID_VALUE;
    if (!merged_url) return 0;
    if (prepare < size) return ERROR_OUT_OF_MEMORY;

    if (!relativeOpaque) {
        std::string padded(relativeView.substr(0, std::min(relativeLength, size)));
        padded.resize(size, '\0');
        padded[size - 1] = '\0';
        if (!ProbeTextRaw(padded, merged_url, size)) return ERROR_INVALID_VALUE;
        if (!ProbeSize(relativeLength + 1, require)) return ERROR_INVALID_VALUE;
        return 0;
    }

    std::string path = base.path;
    const size_t slash = path.rfind('/');
    if (slash == std::string::npos) path.push_back('/');
    else path.erase(slash + 1);
    if (!relativeView.empty() && relativeView[0] == '/') path.clear();
    path.append(relativeView.data(), std::min(relativeLength, URI_MAX_LENGTH - std::min(path.size(), URI_MAX_LENGTH)));

    std::string scheme(base.scheme), username(base.username), password(base.password), hostname(base.hostname);
    SceHttpUriElement element;
    element.opaque = base.opaque;
    element.scheme = scheme.data();
    element.username = username.data();
    element.password = password.data();
    element.hostname = hostname.data();
    element.path = path.data();
    element.port = base.port;
    return sceHttpUriBuild(merged_url, nullptr, prepare - (urlLength + relativeLength + 1), &element,
        URI_BUILD_WITH_SCHEME | URI_BUILD_WITH_HOSTNAME | URI_BUILD_WITH_PORT | URI_BUILD_WITH_PATH | URI_BUILD_WITH_USERNAME | URI_BUILD_WITH_PASSWORD);
}

int APS5_VABI sceHttpUriParse(SceHttpUriElement* out, const char* src_url, void* pool, size_t* require, size_t prepare) {
    if (!src_url) return ERROR_INVALID_URL;
    std::string url;
    if (!CopyGuestCString(src_url, url)) return ERROR_INVALID_URL;
    const bool write = out && pool;
    if (!write && !require) return ERROR_INVALID_VALUE;

    UriParts parts;
    if (const int result = parseUri(url, parts); result != 0) return result;

    const std::string_view fields[] = {parts.scheme, parts.username, parts.password, parts.hostname, parts.path, parts.query, parts.fragment};
    const size_t spaces[] = {parts.scheme.size(), parts.username.size(), parts.password.size(), parts.hostname.size(), parts.pathSpace, parts.query.size(),
        parts.fragment.size()};
    const size_t size = poolSize(parts);
    if (write && prepare < size) {
        char* cursor = static_cast<char*>(pool);
        size_t left = prepare;
        for (size_t i = 0; i < 7 && spaces[i] + 1 <= left; ++i) {
            if (!WriteUriField(cursor, fields[i])) return ERROR_INVALID_VALUE;
            cursor += spaces[i] + 1;
            left -= spaces[i] + 1;
        }
        return ERROR_OUT_OF_MEMORY;
    }
    if (require) {
        const int savedErrno = errno;
        const bool written = GuestCopyOut_nid_no_patch(require, &size, sizeof(size));
        errno = savedErrno;
        if (!written) return ERROR_INVALID_VALUE;
    }
    if (!write) return 0;

    char* next = static_cast<char*>(pool);
    char* strings[7];
    for (size_t i = 0; i < 7; ++i) {
        strings[i] = next;
        if (!WriteUriField(next, fields[i])) return ERROR_INVALID_VALUE;
        next += spaces[i] + 1;
    }
    SceHttpUriElement element;
    std::memset(static_cast<void*>(&element), 0, sizeof(element));
    element.opaque = parts.opaque;
    element.scheme = strings[0];
    element.username = strings[1];
    element.password = strings[2];
    element.hostname = strings[3];
    element.path = strings[4];
    element.query = strings[5];
    element.fragment = strings[6];
    element.port = parts.port;
    const bool written = GuestCopyOut_nid_no_patch(out, &element, sizeof(element));
    if (!written) return ERROR_INVALID_VALUE;
    return 0;
}

int APS5_VABI sceHttpUriCopy(SceHttpUriElement* out, const SceHttpUriElement* src, void* pool, size_t prepare, size_t* require) {
    if (!src) return ERROR_INVALID_URL;
    const bool write = out && pool;
    if (!write && !require) return ERROR_INVALID_VALUE;

    if (write) {
        if (!ZeroGuest(pool, prepare)) return ERROR_INVALID_VALUE;
        if (!ZeroGuest(out, sizeof(SceHttpUriElement))) return ERROR_INVALID_VALUE;
    }
    SceHttpUriElement source{};
    const bool copiedSource = GuestCopyIn_nid_no_patch(&source, src, sizeof(source));
    if (!copiedSource) return ERROR_INVALID_URL;
    const char* const fields[] = {source.scheme, source.hostname, source.path, source.username, source.password};
    std::string values[5];
    for (size_t i = 0; i < 5; ++i) {
        if (fields[i] && !CopyGuestCString(fields[i], values[i])) return ERROR_INVALID_URL;
    }
    const uint16_t port = source.port;
    size_t lengths[5];
    size_t used = 0;
    for (size_t i = 0; i < 5; ++i) {
        lengths[i] = values[i].size();
        used += lengths[i] + 1;
    }
    if (!write) {
        if (!GuestCopyOut_nid_no_patch(require, &used, sizeof(used))) return ERROR_INVALID_VALUE;
        return 0;
    }
    if (used > prepare) return ERROR_OUT_OF_MEMORY;

    char* next = static_cast<char*>(pool);
    char* strings[5];
    for (size_t i = 0; i < 5; ++i) {
        strings[i] = next;
        if (!GuestCopyOut_nid_no_patch(next, values[i].c_str(), lengths[i] + 1)) return ERROR_INVALID_VALUE;
        next += lengths[i] + 1;
    }
    SceHttpUriElement element;
    std::memset(static_cast<void*>(&element), 0, sizeof(element));
    element.scheme = strings[0];
    element.hostname = strings[1];
    element.path = strings[2];
    element.username = strings[3];
    element.password = strings[4];
    element.port = port;
    if (!GuestCopyOut_nid_no_patch(out, &element, sizeof(element))) return ERROR_INVALID_VALUE;
    if (require && !GuestCopyOut_nid_no_patch(require, &used, sizeof(used))) return ERROR_INVALID_VALUE;
    return 0;
}

int APS5_VABI sceHttpUriSweepPath(char* dst, const char* src, size_t srcSize) {
    if (srcSize == 0) return 0;
    if (!dst || !src) return ERROR_INVALID_VALUE;
    if (srcSize <= 512) {
        char source[512];
        if (!GuestCopyIn_nid_no_patch(source, src, srcSize)) return ERROR_INVALID_VALUE;
        const size_t touched = source[0] == '/' ? std::max<size_t>(srcSize, 2) : srcSize;
        char swept[512];
        if (!GuestCopyIn_nid_no_patch(swept, dst, touched)) return ERROR_INVALID_VALUE;
        SweepPathInto(swept, source, srcSize);
        if (!GuestCopyOut_nid_no_patch(dst, swept, touched)) return ERROR_INVALID_VALUE;
        return 0;
    }
    constexpr size_t Chunk = 64 * 1024;
    std::string source;
    for (size_t done = 0; done < srcSize;) {
        const size_t step = std::min(Chunk, srcSize - done);
        source.resize(done + step);
        if (!GuestCopyIn_nid_no_patch(source.data() + done, src + done, step)) return ERROR_INVALID_VALUE;
        done += step;
    }
    const size_t touched = source[0] == '/' ? std::max<size_t>(srcSize, 2) : srcSize;
    std::string swept;
    for (size_t done = 0; done < touched;) {
        const size_t step = std::min(Chunk, touched - done);
        swept.resize(done + step);
        if (!GuestCopyIn_nid_no_patch(swept.data() + done, dst + done, step)) return ERROR_INVALID_VALUE;
        done += step;
    }
    SweepPathInto(swept.data(), source.data(), srcSize);
    if (!GuestCopyOut_nid_no_patch(dst, swept.data(), touched)) return ERROR_INVALID_VALUE;
    return 0;
}

}
