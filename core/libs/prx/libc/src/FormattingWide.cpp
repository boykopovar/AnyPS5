#include <algorithm>
#include "prx/libc/include/Api.hpp"
#include <cerrno>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <stdexcept>
#include <string>
#include <utility>

#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "prx/libc/include/HostErrno.hpp"
#include "prx/libc/include/WindowsFormatting.hpp"
#include "prx/libc/include/SonyCrt.hpp"

#ifdef _WIN32
#include <windows.h>
#define APS5_VA_BEGIN(last) __builtin_sysv_va_list args; __builtin_sysv_va_start(args, last)
#define APS5_VA_END() __builtin_sysv_va_end(args)
#else
#include <unistd.h>
#define APS5_VA_BEGIN(last) std::va_list args; va_start(args, last)
#define APS5_VA_END() va_end(args)
#endif

namespace {

bool In(char16_t character, const char* set) {
    return character != 0 && character < 128 && std::strchr(set, static_cast<char>(character)) != nullptr;
}

class WideEncodingError : public std::invalid_argument {
public:
    explicit WideEncodingError(std::u16string written, bool sequence = true)
        : std::invalid_argument("Invalid multibyte string argument"), partial(std::move(written)), invalidSequence(sequence) {}
    std::u16string partial;
    bool invalidSequence;
};

template <typename Text>
bool AppendUtf16(std::u16string& out, const Text& text, std::size_t limit) {
    std::size_t index = 0;
    for (std::size_t count = 0; count == 0 || count < limit; ++count) {
        const unsigned char lead = static_cast<unsigned char>(text[index]);
        if (lead == 0) break;
        if ((lead >= 0x80 && lead < 0xc0) || lead >= 0xf0) return false;
        const std::size_t extra = lead >= 0xe0 ? 2 : lead >= 0xc0 ? 1 : 0;
        std::uint32_t code = extra == 2 ? lead & 0x0f : extra == 1 ? lead & 0x1f : lead;
        for (std::size_t used = 1; used <= extra; ++used) {
            const unsigned char next = static_cast<unsigned char>(text[index + used]);
            if ((next & 0xc0) != 0x80) return false;
            code = (code << 6) | (next & 0x3f);
        }
        index += extra + 1;
        if (code == 0) break;
        if (count < limit) out.push_back(static_cast<char16_t>(code));
    }
    return true;
}

std::string ToUtf8(const std::u16string& text) {
    std::string out;
    for (std::size_t index = 0; index < text.size(); ++index) {
        std::uint32_t code = text[index];
        if (code >= 0xd800 && code < 0xdc00 && index + 1 < text.size() && text[index + 1] >= 0xdc00 && text[index + 1] < 0xe000)
            code = 0x10000 + ((code - 0xd800) << 10) + (text[++index] - 0xdc00);
        if (code < 0x80) out.push_back(static_cast<char>(code));
        else if (code < 0x800) {
            out.push_back(static_cast<char>(0xc0 | (code >> 6)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3f)));
        } else if (code < 0x10000) {
            out.push_back(static_cast<char>(0xe0 | (code >> 12)));
            out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3f)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3f)));
        } else {
            out.push_back(static_cast<char>(0xf0 | (code >> 18)));
            out.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3f)));
            out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3f)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3f)));
        }
    }
    return out;
}

template<class TValue> void AppendNumber(std::u16string& out, const std::string& spec, TValue value) {
    const int size = std::snprintf(nullptr, 0, spec.c_str(), value);
    if (size < 0) throw std::runtime_error("Formatting conversion failed");
    std::string text(static_cast<std::size_t>(size) + 1, '\0');
    std::snprintf(&text[0], text.size(), spec.c_str(), value);
    out.append(text.begin(), text.begin() + size);
}

int AppendDecimalDigit(int value, char16_t digit) {
    const int next = digit - u'0';
    if (value > (INT_MAX - next) / 10) throw std::invalid_argument("Format width or precision out of range");
    return value * 10 + next;
}

std::u16string WideNanText(const std::string& spec, bool negative, bool upper) {
    char16_t sign = negative ? u'-' : u'\0';
    for (std::size_t index = 1; !negative && index < spec.size() && std::strchr("-+ #0", spec[index]); ++index) {
        if (spec[index] == '+') sign = u'+';
        else if (spec[index] == ' ' && sign == u'\0') sign = u' ';
    }
    std::u16string text;
    if (sign != u'\0') text.push_back(sign);
    text += upper ? u"NAN" : u"nan";
    return text;
}

void AppendPadded(std::u16string& out, const std::u16string& text, bool left, int width) {
    const std::size_t pad = width > 0 && static_cast<std::size_t>(width) > text.size() ? static_cast<std::size_t>(width) - text.size() : 0;
    if (!left) out.append(pad, u' ');
    out += text;
    if (left) out.append(pad, u' ');
}

class WideFormatViolation : public std::invalid_argument {
public:
    using std::invalid_argument::invalid_argument;
};

bool CopyInPreservingErrno(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return ok;
}

std::size_t GuestPageSize() {
    static const std::size_t size = [] {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        return info.dwPageSize > 0 ? static_cast<std::size_t>(info.dwPageSize) : std::size_t{4096};
#else
        const long value = sysconf(_SC_PAGESIZE);
        return value > 0 ? static_cast<std::size_t>(value) : std::size_t{4096};
#endif
    }();
    return size;
}

bool CopyGuestWideString(const char16_t* source, std::u16string& out, std::size_t limit = SIZE_MAX) {
    if (source == nullptr) return false;
    out.clear();
    if (limit == 0) return true;
    const std::size_t pageSize = GuestPageSize();
    const auto base = reinterpret_cast<std::uintptr_t>(source);
    std::size_t offset = 0;
    while (out.size() < limit) {
        if (offset > UINTPTR_MAX - base) return false;
        const auto current = base + offset;
        const std::size_t toPageEnd = pageSize - (current % pageSize);
        const std::size_t maxUnits = std::min<std::size_t>(limit - out.size(), 128);
        const std::size_t units = toPageEnd >= sizeof(char16_t) ? std::min<std::size_t>(toPageEnd / sizeof(char16_t), maxUnits) : 1;
        char16_t buffer[128];
        if (!CopyInPreservingErrno(buffer, reinterpret_cast<const void*>(current), units * sizeof(char16_t))) {
            return false;
        }
        for (std::size_t i = 0; i < units; ++i) {
            if (buffer[i] == 0) {
                out.append(buffer, i);
                return true;
            }
        }
        out.append(buffer, units);
        offset += units * sizeof(char16_t);
    }
    return true;
}

struct GuestNarrowReader {
    const char* source;
    mutable std::string loaded;

    char operator[](std::size_t index) const {
        const std::size_t pageSize = GuestPageSize();
        const auto base = reinterpret_cast<std::uintptr_t>(source);
        while (loaded.size() <= index) {
            if (loaded.size() > UINTPTR_MAX - base) throw std::invalid_argument("Unreadable string argument");
            const auto current = base + loaded.size();
            const std::size_t toPageEnd = pageSize - (current % pageSize);
            const std::size_t chunk = toPageEnd < 256 ? toPageEnd : 256;
            char buffer[256];
            if (!CopyInPreservingErrno(buffer, reinterpret_cast<const void*>(current), chunk)) {
                throw std::invalid_argument("Unreadable string argument");
            }
            loaded.append(buffer, chunk);
        }
        return loaded[index];
    }
};

void FormatWideHostInto(std::u16string& out, const char16_t* format, VaList* source, bool secure) {
    if (format == nullptr || source == nullptr) throw std::invalid_argument("Null formatting argument");
    LibcDetail::FormatArguments args(source);
    const char16_t* const start = format;
    std::string ascii;
    for (const char16_t* unit = format; *unit != 0; ++unit) ascii.push_back(*unit < 0x80 ? static_cast<char>(*unit) : '?');
    args.Number(LibcDetail::NumberedArgumentClasses(ascii.c_str(), true));
    const auto position = [&] {
        const char* cursor = ascii.c_str() + (format - start);
        const std::size_t found = LibcDetail::ArgumentPosition(cursor);
        format = start + (cursor - ascii.c_str());
        return found;
    };
    const auto star = [&] {
        const std::size_t found = position();
        return found ? args.At<int>(found) : args.Next<int>();
    };
    while (*format) {
        if (*format != u'%') { out.push_back(*format++); continue; }
        ++format;
        if (*format == u'%') { out.push_back(*format++); continue; }
        if (const std::size_t found = position()) args.Seek(found);
        std::string spec = "%";
        bool left = false;
        int width = 0;
        int precision = -1;
        while (In(*format, "-+ #0")) {
            if (*format == u'-') left = true;
            spec += static_cast<char>(*format);
            ++format;
        }
        if (*format == u'*') {
            ++format;
            width = star();
            if (width == INT_MIN) throw std::invalid_argument("Format width out of range");
            if (width < 0) { left = true; spec += '-'; width = -width; }
            spec += std::to_string(width);
        } else {
            while (*format >= u'0' && *format <= u'9') { width = AppendDecimalDigit(width, *format); spec += static_cast<char>(*format++); }
        }
        if (*format == u'.') {
            ++format;
            precision = 0;
            if (*format == u'*') {
                ++format;
                precision = star();
                if (precision >= 0) spec += "." + std::to_string(precision);
            } else {
                spec += '.';
                while (*format >= u'0' && *format <= u'9') { precision = AppendDecimalDigit(precision, *format); spec += static_cast<char>(*format++); }
            }
        }
        std::string length;
        if (In(*format, "hljztL")) {
            length += static_cast<char>(*format++);
            if ((length == "h" && *format == u'h') || (length == "l" && *format == u'l')) length += static_cast<char>(*format++);
        }
        char16_t conversion = *format;
        if (!conversion) throw std::invalid_argument("Incomplete format conversion");
        ++format;
        if (conversion < 0x80) length = LibcDetail::ApplicableLength(length, static_cast<char>(conversion));
        const bool integerLength = length.empty() || length == "h" || length == "hh" || length == "l" || length == "ll" ||
            length == "j" || length == "z" || length == "t";
        if (conversion == u'd' || conversion == u'i') {
            if (!integerLength) throw std::invalid_argument("Invalid integer length");
            long long value;
            if (length.empty() || length == "h" || length == "hh") {
                value = args.Next<int>();
                if (length == "h") value = static_cast<short>(value);
                if (length == "hh") value = static_cast<signed char>(value);
            } else value = args.Next<long long>();
            AppendNumber(out, spec + "ll" + static_cast<char>(conversion), value);
        } else if (In(conversion, "ouxX")) {
            if (!integerLength) throw std::invalid_argument("Invalid integer length");
            unsigned long long value;
            if (length.empty() || length == "h" || length == "hh") {
                value = args.Next<unsigned int>();
                if (length == "h") value = static_cast<unsigned short>(value);
                if (length == "hh") value = static_cast<unsigned char>(value);
            } else value = args.Next<unsigned long long>();
            if (conversion == u'o' && value == 0 && precision == 0 && spec.find('#') != std::string::npos)
                spec = spec.substr(0, spec.find('.')) + ".1";
            const auto flags = spec.begin() + static_cast<std::ptrdiff_t>(std::min(spec.find_first_not_of("-+ #0", 1), spec.size()));
            spec.erase(std::remove_if(spec.begin() + 1, flags, [](char flag) { return flag == ' ' || flag == '+'; }), flags);
            AppendNumber(out, spec + "ll" + static_cast<char>(conversion), value);
        } else if (In(conversion, "aAeEfFgG")) {
            const char narrow = static_cast<char>(conversion);
            const bool hexadecimal = narrow == 'a' || narrow == 'A';
            if (length == "L") {
                const long double value = args.Next<long double>();
                if (std::isnan(value)) {
                    AppendPadded(out, WideNanText(spec, std::signbit(value), conversion < u'a'), left, width);
                } else if (std::isfinite(value)) {
                    const std::string text = hexadecimal ? LibcDetail::HexFloat(spec, narrow, value) : LibcDetail::DecimalFloat(spec, narrow, value);
                    out.append(text.begin(), text.end());
                } else {
                    AppendNumber(out, spec + "L" + narrow, value);
                }
            } else {
                if (!length.empty() && length != "l") throw std::invalid_argument("Invalid floating length");
                const double value = args.Next<double>();
                if (std::isnan(value)) {
                    AppendPadded(out, WideNanText(spec, std::signbit(value), conversion < u'a'), left, width);
                } else if (std::isfinite(value)) {
                    const std::string text = hexadecimal ? LibcDetail::HexFloat(spec, narrow, value) : LibcDetail::DecimalFloat(spec, narrow, value);
                    out.append(text.begin(), text.end());
                } else {
                    AppendNumber(out, spec + narrow, value);
                }
            }
        } else if (conversion == u'p' && (length.empty() || length == "l")) {
            const std::string text = LibcDetail::FormatPointer(spec, args.Next<void*>());
            out.append(text.begin(), text.end());
        } else if (conversion == u'c') {
            const int value = args.Next<int>();
            std::u16string text;
            if (length == "l") {
                text.push_back(static_cast<char16_t>(value));
            } else {
                const auto byte = static_cast<unsigned char>(value);
                if (byte >= 0x80) throw WideEncodingError(out, value != -1 && (byte < 0xc0 || byte >= 0xf0));
                text.push_back(static_cast<char16_t>(byte));
            }
            AppendPadded(out, text, left, width);
        } else if (conversion == u's') {
            std::u16string text;
            const std::size_t limit = precision < 0 ? SIZE_MAX : static_cast<std::size_t>(precision);
            if (length == "l") {
                const char16_t* value = args.Next<const char16_t*>();
                if (value == nullptr && secure) throw WideFormatViolation("wprintf_s: bad %ls argument");
                if (value == nullptr) {
                    text.assign(u"(null)", std::min<std::size_t>(limit, 6));
                } else if (!CopyGuestWideString(value, text, limit)) {
                    throw std::invalid_argument("Unreadable wide string argument");
                }
            } else {
                const char* value = args.Next<const char*>();
                if (value == nullptr && secure) throw WideFormatViolation("wprintf_s: bad %s argument");
                if (value == nullptr) {
                    if (!AppendUtf16(text, "(null)", limit)) throw WideEncodingError(out);
                } else {
                    const GuestNarrowReader reader{value, {}};
                    if (!AppendUtf16(text, reader, limit)) throw WideEncodingError(out);
                }
                if (text.empty()) width = 0;
            }
            AppendPadded(out, text, left, width);
        } else if (conversion == u'n' && secure) {
            throw WideFormatViolation("wprintf_s: %n disallowed");
        } else if (conversion == u'n' && integerLength && spec == "%") {
            void* pointer = args.Next<void*>();
            if (!pointer) throw std::invalid_argument("Null format count pointer");
            const int count = static_cast<int>(out.size());
            if (length == "hh") *static_cast<signed char*>(pointer) = static_cast<signed char>(count);
            else if (length == "h") *static_cast<short*>(pointer) = static_cast<short>(count);
            else if (length.empty()) *static_cast<int*>(pointer) = count;
            else *static_cast<long long*>(pointer) = count;
        } else if (conversion == u'S' || conversion >= 0x80 || !std::strchr(LibcDetail::KnownConversions, static_cast<char>(conversion))) {
            std::u16string text = u"%";
            if (conversion != u'%') text.push_back(conversion);
            if (conversion >= 0xd800 && conversion < 0xdc00 && *format >= 0xdc00 && *format < 0xe000) text.push_back(*format++);
            AppendPadded(out, text, left, width);
        } else {
            throw std::invalid_argument("Unsupported format conversion");
        }
    }
}

void FormatWideInto(std::u16string& out, const char16_t* format, VaList* source, bool secure) {
    if (format == nullptr || source == nullptr) throw std::invalid_argument("Null formatting argument");
    std::u16string hostFormat;
    if (!CopyGuestWideString(format, hostFormat)) throw std::invalid_argument("Unreadable format argument");
    FormatWideHostInto(out, hostFormat.c_str(), source, secure);
}

std::u16string FormatWide(const char16_t* format, VaList* source, bool secure = false) {
    std::u16string out;
    FormatWideInto(out, format, source, secure);
    return out;
}

std::u16string FormatWideHost(const char16_t* format, VaList* source, bool secure = false) {
    std::u16string out;
    FormatWideHostInto(out, format, source, secure);
    return out;
}

int FormatWideSecure(const char* name, bool terminated, char16_t* buffer, std::size_t size, const char16_t* format, VaList* args) {
    constexpr std::size_t RsizeMax = SIZE_MAX >> 3;
    constexpr int GuestEinval = 22;
    constexpr int GuestErange = 34;
    const auto report = [name](const char* what, int error) {
        const std::string message = std::string(name) + ": " + what;
        SonyInvokeConstraintHandler(message.c_str(), nullptr, error);
    };
    if (buffer == nullptr || size == 0 || size > RsizeMax) {
        report("bad argument", GuestEinval);
        return terminated ? 0 : -1;
    }
    if (format == nullptr) {
        buffer[0] = 0;
        report("bad format argument", GuestEinval);
        return terminated ? 0 : -1;
    }
    std::u16string text;
    try {
        FormatWideInto(text, format, args, true);
    } catch (const WideFormatViolation& violation) {
        std::memcpy(buffer, text.data(), std::min(text.size(), size - 1) * sizeof(char16_t));
        buffer[0] = 0;
        SonyInvokeConstraintHandler(violation.what(), nullptr, GuestEinval);
        if (terminated && text.size() >= size) report("buffer overflow", GuestErange);
        return terminated ? 0 : -23;
    } catch (const std::invalid_argument&) {
        buffer[0] = 0;
        return -1;
    }
    if (text.size() > static_cast<std::size_t>(INT_MAX)) {
        buffer[0] = 0;
        return -1;
    }
    if (terminated && text.size() >= size) {
        std::memcpy(buffer, text.data(), (size - 1) * sizeof(char16_t));
        buffer[0] = 0;
        report("buffer overflow", GuestErange);
        return 0;
    }
    const std::size_t copied = text.size() < size - 1 ? text.size() : size - 1;
    std::memcpy(buffer, text.data(), copied * sizeof(char16_t));
    buffer[copied] = 0;
    return static_cast<int>(text.size());
}

}  // namespace

extern "C" {
extern FileStream* __stdoutp_nid_postfix;

int APS5_VABI vswprintf_nid_no_patch(char16_t* buffer, std::size_t size, const char16_t* format, VaList* args) {
    if (buffer == nullptr && size != 0) { errno = 22; return -1; }
    const auto store = [buffer, size](const std::u16string& text) {
        if (size == 0) return true;
        const std::size_t copied = text.size() < size - 1 ? text.size() : size - 1;
        const std::u16string stored = text.substr(0, copied);
        return GuestCopyOut_nid_no_patch(buffer, stored.c_str(), (copied + 1) * sizeof(char16_t));
    };
    try {
        const std::u16string text = FormatWide(format, args);
        if (!store(text)) { errno = 22; return -1; }
        return text.size() < size || text.empty() ? static_cast<int>(text.size()) : -1;
    } catch (const WideEncodingError& error) {
        if (!store(error.partial)) { errno = 22; return -1; }
        if (error.invalidSequence) errno = 86;
        return -1;
    } catch (const GuestFaultError&) {
        throw;
    } catch (const std::exception&) {
        if (size != 0) GuestCopyOut_nid_no_patch(buffer, u"", sizeof(char16_t));
        errno = 22;
        return -1;
    }
}

int APS5_VABI vswprintf_nid_postfix(char16_t* buffer, std::size_t size, const char16_t* format, VaList* args) {
    return vswprintf_nid_no_patch(buffer, size, format, args);
}

int APS5_VABI swprintf_nid_postfix(char16_t* buffer, std::size_t size, const char16_t* format, ...) {
    APS5_VA_BEGIN(format);
    const int result = vswprintf_nid_postfix(buffer, size, format, reinterpret_cast<VaList*>(args));
    APS5_VA_END();
    return result;
}

int APS5_VABI snwprintf_s_nid_postfix(char16_t* buffer, std::size_t size, const char16_t* format, ...) {
    APS5_VA_BEGIN(format);
    const int result = FormatWideSecure("snwprintf_s", false, buffer, size, format, reinterpret_cast<VaList*>(args));
    APS5_VA_END();
    return result;
}

int APS5_VABI vswprintf_s_nid_postfix(char16_t* buffer, std::size_t size, const char16_t* format, VaList* args) {
    return FormatWideSecure("vswprintf_s", true, buffer, size, format, args);
}

int APS5_VABI swprintf_s_nid_postfix(char16_t* buffer, std::size_t size, const char16_t* format, ...) {
    APS5_VA_BEGIN(format);
    const int result = FormatWideSecure("swprintf_s", true, buffer, size, format, reinterpret_cast<VaList*>(args));
    APS5_VA_END();
    return result;
}

int APS5_VABI vsnwprintf_s_nid_no_patch(char16_t* buffer, std::size_t size, const char16_t* format, VaList* args) {
    return FormatWideSecure("vsnwprintf_s", false, buffer, size, format, args);
}

int APS5_VABI vsnwprintf_s_nid_postfix(char16_t* buffer, std::size_t size, const char16_t* format, VaList* args) {
    return vsnwprintf_s_nid_no_patch(buffer, size, format, args);
}

static bool WriteWideBytes(const std::string& bytes, std::FILE* native) {
    const int previousError = errno;
    errno = 0;
    const bool written = std::fwrite(bytes.data(), 1, bytes.size(), native) == bytes.size();
    const int nativeError = errno;
    errno = nativeError != 0 ? GuestErrnoFromHost_nid_no_patch(nativeError) : previousError;
    return written;
}

int APS5_VABI wprintf_nid_postfix(const char16_t* format, ...) {
    const FileStreamOperation_nid_no_patch operation(__stdoutp_nid_postfix);
    if (!operation.Open()) { errno = 9; return -1; }
    _Stdout_nid_postfix.Orientation(1);
    if (!__stdoutp_nid_postfix->SwitchToWriting()) return -1;
    APS5_VA_BEGIN(format);
    int result = -1;
    try {
        const std::u16string text = FormatWide(format, reinterpret_cast<VaList*>(args));
        const std::string bytes = ToUtf8(text);
        if (WriteWideBytes(bytes, GetNativeStream(__stdoutp_nid_postfix))) result = static_cast<int>(text.size());
    } catch (const WideEncodingError& error) {
        if (error.invalidSequence) errno = 86;
    } catch (const GuestFaultError&) {
        throw;
    } catch (const std::exception&) {
        errno = 22;
    }
    APS5_VA_END();
    return result;
}

int APS5_VABI vfwprintf_nid_postfix(FileStream* stream, const char16_t* format, VaList* args) {
    std::u16string hostFormat;
    if (stream == nullptr || !CopyGuestWideString(format, hostFormat)) { errno = 22; return -1; }
    const FileStreamOperation_nid_no_patch operation(stream);
    if (!operation.Open()) { errno = 9; return -1; }
    stream->Orientation(1);
    if (!stream->SwitchToWriting()) return -1;
    int result = -1;
    try {
        const std::u16string text = FormatWideHost(hostFormat.c_str(), args);
        const std::string bytes = ToUtf8(text);
        if (WriteWideBytes(bytes, GetNativeStream(stream))) result = static_cast<int>(text.size());
    } catch (const WideEncodingError& error) {
        if (error.invalidSequence) errno = 86;
    } catch (const GuestFaultError&) {
        throw;
    } catch (const std::exception&) {
        errno = 22;
    }
    stream->SyncStatus();
    return result;
}

int APS5_VABI fwprintf_nid_postfix(FileStream* stream, const char16_t* format, ...) {
    APS5_VA_BEGIN(format);
    const int result = vfwprintf_nid_postfix(stream, format, reinterpret_cast<VaList*>(args));
    APS5_VA_END();
    return result;
}

int APS5_VABI vwprintf_nid_postfix(const char16_t* format, VaList* args) {
    return vfwprintf_nid_postfix(__stdoutp_nid_postfix, format, args);
}

int APS5_VABI vfwprintf_s_nid_postfix(FileStream* stream, const char16_t* format, VaList* args) {
    std::u16string hostFormat;
    if (stream == nullptr || args == nullptr || !CopyGuestWideString(format, hostFormat)) return -1;
    const FileStreamOperation_nid_no_patch operation(stream);
    if (!operation.Open()) { errno = 9; return -1; }
    stream->Orientation(1);
    if (!stream->SwitchToWriting()) return -1;
    int result = -1;
    try {
        const std::u16string text = FormatWideHost(hostFormat.c_str(), args, true);
        const std::string bytes = ToUtf8(text);
        if (text.size() <= static_cast<std::size_t>(INT_MAX) &&
            WriteWideBytes(bytes, GetNativeStream(stream))) result = static_cast<int>(text.size());
    } catch (const std::invalid_argument&) {
    }
    stream->SyncStatus();
    return result;
}

int APS5_VABI vwprintf_s_nid_postfix(const char16_t* format, VaList* args) {
    return vfwprintf_s_nid_postfix(__stdoutp_nid_postfix, format, args);
}

int APS5_VABI fwprintf_s_nid_postfix(FileStream* stream, const char16_t* format, ...) {
    APS5_VA_BEGIN(format);
    const int result = vfwprintf_s_nid_postfix(stream, format, reinterpret_cast<VaList*>(args));
    APS5_VA_END();
    return result;
}

int APS5_VABI wprintf_s_nid_postfix(const char16_t* format, ...) {
    APS5_VA_BEGIN(format);
    const int result = vfwprintf_s_nid_postfix(__stdoutp_nid_postfix, format, reinterpret_cast<VaList*>(args));
    APS5_VA_END();
    return result;
}

int APS5_VABI fputwc_nid_postfix(char16_t value, FileStream* stream) {
    if (stream == nullptr) GuestFault_nid_no_patch(__func__);
    const FileStreamOperation_nid_no_patch operation(stream);
    if (!operation.Open()) { errno = 9; return -1; }
    stream->Orientation(1);
    try {
        const std::string bytes = ToUtf8(std::u16string(1, value));
        auto* native = GetStreamHandle(stream);
        if (!stream->SwitchToWriting()) return -1;
        if (std::fwrite(bytes.data(), 1, bytes.size(), native) != bytes.size()) {
            const int error = GuestErrnoFromHost_nid_no_patch(errno);
            stream->SyncStatus();
            errno = error;
            return -1;
        }
        stream->SyncStatus();
        return value;
    } catch (const std::exception&) {
        errno = 22;
        return -1;
    }
}

int APS5_VABI fputws_nid_postfix(const char16_t* str, FileStream* stream) {
    std::u16string text;
    if (stream == nullptr) GuestFault_nid_no_patch(__func__);
    if (!CopyGuestWideString(str, text)) { errno = 22; return -1; }
    const FileStreamOperation_nid_no_patch operation(stream);
    if (!operation.Open()) { errno = 9; return -1; }
    stream->Orientation(1);
    try {
        const std::string bytes = ToUtf8(text);
        auto* native = GetStreamHandle(stream);
        if (!stream->SwitchToWriting()) return -1;
        if (std::fwrite(bytes.data(), 1, bytes.size(), native) != bytes.size()) {
            const int error = GuestErrnoFromHost_nid_no_patch(errno);
            stream->SyncStatus();
            errno = error;
            return -1;
        }
        stream->SyncStatus();
        return static_cast<int>(text.size());
    } catch (const std::exception&) {
        errno = 22;
        return -1;
    }
}

int APS5_VABI putwc_nid_postfix(char16_t value, FileStream* stream) {
    return fputwc_nid_postfix(value, stream);
}

int APS5_VABI putwchar_nid_postfix(char16_t value) {
    return fputwc_nid_postfix(value, __stdoutp_nid_postfix);
}

char16_t* APS5_VABI fgetws_nid_postfix(char16_t* buffer, int size, FileStream* stream) {
    if (size < 2) return nullptr;
    if (stream == nullptr) GuestFault_nid_no_patch(__func__);
    const FileStreamOperation_nid_no_patch operation(stream);
    if (!operation.Valid()) { errno = 9; return nullptr; }
    stream->Orientation(1);
    if (buffer == nullptr) {
        stream->SetError();
        errno = 22;
        return nullptr;
    }
    const auto unwritable = [stream] {
        stream->SetError();
        errno = 22;
        return nullptr;
    };
    const int savedErrno = errno;
    bool writable = false;
    {
        const GuestArena::HostWrite writeGuard(buffer, sizeof(char16_t));
        writable = writeGuard.Open() && GuestWritable_nid_no_patch(buffer, sizeof(char16_t));
    }
    errno = savedErrno;
    if (!writable) return unwritable();
    std::u16string line;
    while (line.size() < static_cast<std::size_t>(size - 1)) {
        const std::int32_t character = fgetwc_nid_postfix(stream);
        if (character == -1) break;
        line.push_back(static_cast<char16_t>(character));
        if (character == static_cast<std::int32_t>(u'\n')) break;
    }
    if (line.empty()) return nullptr;
    if (!GuestCopyOut_nid_no_patch(buffer, line.c_str(), (line.size() + 1) * sizeof(char16_t))) return unwritable();
    return buffer;
}

}
