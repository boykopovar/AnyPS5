#include "prx/libc/include/LibcxxIstreamExtract.hpp"
#include "prx/libc/include/LibcxxIosInit.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

namespace {

constexpr int EndOfFile = -1;
constexpr std::uint32_t BadBit = 0x1;
constexpr std::uint32_t EofBit = 0x2;
constexpr std::uint32_t FailBit = 0x4;
constexpr std::uint32_t BoolAlpha = 0x0001;
constexpr std::uint32_t Dec = 0x0002;
constexpr std::uint32_t Hex = 0x0008;
constexpr std::uint32_t Oct = 0x0040;
constexpr std::uint32_t BaseField = Dec | Oct | Hex;
constexpr std::uint32_t SkipWs = 0x1000;
constexpr std::uint32_t UnitBuffered = 0x2000;

struct Streambuf;

struct StreambufMethods {
    std::uintptr_t beforeSync[6];
    int (APS5_VABI* sync)(Streambuf*);
    std::uintptr_t showmanyc;
    std::int64_t (APS5_VABI* xsgetn)(Streambuf*, char*, std::int64_t);
    int (APS5_VABI* underflow)(Streambuf*);
    int (APS5_VABI* uflow)(Streambuf*);
    int (APS5_VABI* pbackfail)(Streambuf*, int);
};

static_assert(offsetof(StreambufMethods, sync) == 0x30);
static_assert(offsetof(StreambufMethods, underflow) == 0x48);
static_assert(offsetof(StreambufMethods, uflow) == 0x50);

struct Streambuf {
    const StreambufMethods* methods;
    void* locale;
    const unsigned char* getStart;
    const unsigned char* getCurrent;
    const unsigned char* getEnd;
};

struct Ios {
    const void* vtable;
    std::uint32_t flags;
    std::int64_t precision;
    std::int64_t width;
    std::uint32_t state;
    std::uint32_t exceptions;
    Streambuf* buffer;
    void* locale;
    void* callbacks;
    void* callbackIndexes;
    std::uint64_t callbackCount;
    std::uint64_t callbackCapacity;
    void* integers;
    std::uint64_t integerCount;
    std::uint64_t integerCapacity;
    void* pointers;
    std::uint64_t pointerCount;
    std::uint64_t pointerCapacity;
    void* tie;
};

static_assert(offsetof(Ios, flags) == 0x08);
static_assert(offsetof(Ios, state) == 0x20);
static_assert(offsetof(Ios, buffer) == 0x28);
static_assert(offsetof(Ios, tie) == 0x88);

struct Sentry {
    bool ok;
};

static_assert(sizeof(Sentry) == 1);

struct InaccessibleStream : std::invalid_argument {
    InaccessibleStream() : std::invalid_argument("libc++ istream: inaccessible guest object") {}
};

template <typename T>
T Read(const T* address) {
    T value{};
    if (!GuestPtr<const T>(address).CopyIn(value)) throw InaccessibleStream();
    return value;
}

template <typename T>
void Write(T* address, const T& value) {
    if (!GuestPtr<T>(address).CopyOut(value)) throw InaccessibleStream();
}

template <typename TMethod>
TMethod Method(const Streambuf& buffer, TMethod StreambufMethods::*slot) {
    const auto method = Read(buffer.methods).*slot;
    if (method == nullptr) throw InaccessibleStream();
    return method;
}

Ios* IosOf(void* stream) {
    const auto table = reinterpret_cast<std::uintptr_t>(Read(static_cast<const std::byte* const*>(stream)));
    const auto offset = Read(reinterpret_cast<const std::int64_t*>(table - 3 * sizeof(void*)));
    return reinterpret_cast<Ios*>(reinterpret_cast<std::uintptr_t>(stream) + static_cast<std::uintptr_t>(offset));
}

void SetStateNothrow(Ios* ios, std::uint32_t bits) {
    const auto current = Read(ios);
    Write(&ios->state, current.state | bits | (current.buffer == nullptr ? BadBit : 0u));
}

void Clear(Ios* ios, std::uint32_t state) {
    const auto current = Read(ios);
    const auto next = state | (current.buffer == nullptr ? BadBit : 0u);
    Write(&ios->state, next);
    if ((next & current.exceptions) != 0) _ZNSt3__18ios_base5clearEj_nid_postfix(ios, next);
}

void SetState(Ios* ios, std::uint32_t bits) {
    Clear(ios, Read(&ios->state) | bits);
}

int Sync(Streambuf* buffer) {
    return Method(Read(buffer), &StreambufMethods::sync)(buffer);
}

int Peek(Streambuf* buffer) {
    const auto current = Read(buffer);
    if (current.getCurrent == current.getEnd) return Method(current, &StreambufMethods::underflow)(buffer);
    return Read(current.getCurrent);
}

int Bump(Streambuf* buffer) {
    const auto current = Read(buffer);
    if (current.getCurrent == current.getEnd) return Method(current, &StreambufMethods::uflow)(buffer);
    const int value = Read(current.getCurrent);
    Write(&buffer->getCurrent, current.getCurrent + 1);
    return value;
}

bool IsClassicSpace(int ch) {
    return ch == 0x20 || (ch >= 0x09 && ch <= 0x0d);
}

bool IsDecDigit(int ch) {
    return ch >= '0' && ch <= '9';
}

bool IsOctDigit(int ch) {
    return ch >= '0' && ch <= '7';
}

bool IsHexDigit(int ch) {
    return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
}

void Flush(void* stream, std::vector<void*>& visited) {
    for (void* seen : visited) {
        if (seen == stream) return;
    }
    visited.push_back(stream);
    auto* const ios = IosOf(stream);
    try {
        if (Read(&ios->buffer) == nullptr) return;
        if (Read(&ios->state) == 0) {
            if (auto* const tie = Read(&ios->tie); tie != nullptr) Flush(tie, visited);
            auto* const buffer = Read(&ios->buffer);
            if (buffer == nullptr) return;
            if (Sync(buffer) == EndOfFile) SetState(ios, BadBit);
        }
        const auto current = Read(ios);
        if (current.buffer == nullptr || current.state != 0 || (current.flags & UnitBuffered) == 0 || __cxa_uncaught_exceptions_nid_postfix() != 0) return;
        try {
            if (Sync(current.buffer) == EndOfFile) SetStateNothrow(ios, BadBit);
        } catch (const InaccessibleStream&) {
            throw;
        } catch (...) {
            SetStateNothrow(ios, BadBit);
        }
    } catch (const InaccessibleStream&) {
        throw;
    } catch (...) {
        const auto current = Read(ios);
        Write(&ios->state, current.state | BadBit);
        if ((current.exceptions & BadBit) != 0) throw;
    }
}

bool ConstructSentry(Sentry* sentry, void* stream, bool noskipws) {
    if (sentry != nullptr) Write(&sentry->ok, false);
    auto* const ios = IosOf(stream);
    const auto initial = Read(ios);
    if (initial.state != 0) {
        SetState(ios, FailBit);
        return false;
    }
    std::uint32_t pendingState = 0;
    try {
        if (initial.tie != nullptr) {
            std::vector<void*> visited{stream};
            Flush(initial.tie, visited);
        }
        if (Read(&ios->state) != 0) {
            pendingState = FailBit;
        } else if (!noskipws && (Read(&ios->flags) & SkipWs) != 0) {
            auto* const buffer = Read(&ios->buffer);
            if (buffer == nullptr) {
                pendingState = BadBit | FailBit;
            } else {
                for (;;) {
                    const int ch = Peek(buffer);
                    if (ch == EndOfFile) {
                        pendingState = FailBit | EofBit;
                        break;
                    }
                    if (!IsClassicSpace(ch)) break;
                    Bump(buffer);
                }
            }
        }
    } catch (const InaccessibleStream&) {
        throw;
    } catch (...) {
        const auto current = Read(ios);
        Write(&ios->state, current.state | BadBit);
        if ((current.exceptions & BadBit) != 0) throw;
        return false;
    }
    if (pendingState != 0) {
        SetState(ios, pendingState);
        return false;
    }
    if (Read(&ios->state) == 0) {
        if (sentry != nullptr) Write(&sentry->ok, true);
        return true;
    }
    SetState(ios, FailBit);
    return false;
}

int IntegerBase(std::uint32_t flags) {
    const auto field = flags & BaseField;
    if (field == Oct) return 8;
    if (field == Hex) return 16;
    if (field == 0) return 0;
    return 10;
}

std::string CollectInteger(Streambuf* buffer, int base, std::uint32_t& state, bool allowSign) {
    std::string text;
    int ch = Peek(buffer);
    if (ch == EndOfFile) {
        state |= EofBit;
        return text;
    }
    if (allowSign && (ch == '+' || ch == '-')) {
        text.push_back(static_cast<char>(ch));
        Bump(buffer);
        ch = Peek(buffer);
        if (ch == EndOfFile) {
            state |= EofBit;
            return text;
        }
    }
    int activeBase = base;
    if (ch == '0' && (base == 0 || base == 16)) {
        text.push_back('0');
        Bump(buffer);
        ch = Peek(buffer);
        if (ch == EndOfFile) {
            state |= EofBit;
            return text;
        }
        if (ch == 'x' || ch == 'X') {
            text.push_back(static_cast<char>(ch));
            Bump(buffer);
            activeBase = 16;
            ch = Peek(buffer);
        } else if (base == 0) {
            activeBase = 8;
        }
    } else if (base == 0) {
        activeBase = 10;
    }
    const auto accept = [activeBase](int c) {
        if (activeBase == 8) return IsOctDigit(c);
        if (activeBase == 16) return IsHexDigit(c);
        return IsDecDigit(c);
    };
    while (ch != EndOfFile && accept(ch)) {
        text.push_back(static_cast<char>(ch));
        Bump(buffer);
        ch = Peek(buffer);
    }
    if (ch == EndOfFile) state |= EofBit;
    return text;
}

bool HasCompleteIntegerDigits(const std::string& text) {
    std::size_t pos = 0;
    if (pos < text.size() && (text[pos] == '+' || text[pos] == '-')) ++pos;
    if (pos >= text.size()) return false;
    if (text[pos] == '0' && pos + 1 < text.size() && (text[pos + 1] == 'x' || text[pos + 1] == 'X')) {
        return pos + 2 < text.size();
    }
    return true;
}

template <typename T>
void ParseSigned(const std::string& text, int base, std::uint32_t& state, T& out) {
    if (!HasCompleteIntegerDigits(text)) {
        out = 0;
        state |= FailBit;
        return;
    }
    const int savedErrno = errno;
    errno = 0;
    char* end = nullptr;
    const long long parsed = std::strtoll(text.c_str(), &end, base);
    const int parseErrno = errno;
    errno = savedErrno;
    if (end != text.c_str() + text.size()) {
        out = 0;
        state |= FailBit;
        return;
    }
    if (parseErrno == ERANGE) {
        out = parsed < 0 ? std::numeric_limits<T>::min() : std::numeric_limits<T>::max();
        state |= FailBit;
        return;
    }
    if (parsed < static_cast<long long>(std::numeric_limits<T>::min())) {
        out = std::numeric_limits<T>::min();
        state |= FailBit;
        return;
    }
    if (parsed > static_cast<long long>(std::numeric_limits<T>::max())) {
        out = std::numeric_limits<T>::max();
        state |= FailBit;
        return;
    }
    out = static_cast<T>(parsed);
}

template <typename T>
void ParseUnsigned(const std::string& text, int base, std::uint32_t& state, T& out) {
    if (!HasCompleteIntegerDigits(text)) {
        out = 0;
        state |= FailBit;
        return;
    }
    const bool negate = text[0] == '-';
    const char* const start = text.c_str() + (negate ? 1 : 0);
    const int savedErrno = errno;
    errno = 0;
    char* end = nullptr;
    const unsigned long long parsed = std::strtoull(start, &end, base);
    const int parseErrno = errno;
    errno = savedErrno;
    if (end != text.c_str() + text.size()) {
        out = 0;
        state |= FailBit;
        return;
    }
    if (parseErrno == ERANGE || parsed > static_cast<unsigned long long>(std::numeric_limits<T>::max())) {
        out = std::numeric_limits<T>::max();
        state |= FailBit;
        return;
    }
    auto value = static_cast<T>(parsed);
    if (negate) value = static_cast<T>(T{0} - value);
    out = value;
}

std::string CollectFloat(Streambuf* buffer, std::uint32_t& state) {
    std::string text;
    int ch = Peek(buffer);
    if (ch == EndOfFile) {
        state |= EofBit;
        return text;
    }
    if (ch == '+' || ch == '-') {
        text.push_back(static_cast<char>(ch));
        Bump(buffer);
        ch = Peek(buffer);
        if (ch == EndOfFile) {
            state |= EofBit;
            return text;
        }
    }
    bool hexFloat = false;
    if (ch == '0') {
        text.push_back('0');
        Bump(buffer);
        ch = Peek(buffer);
        if (ch == 'x' || ch == 'X') {
            hexFloat = true;
            text.push_back(static_cast<char>(ch));
            Bump(buffer);
            ch = Peek(buffer);
        }
    }
    bool seenDot = false;
    const auto isMantissaDigit = [hexFloat](int c) { return hexFloat ? IsHexDigit(c) : IsDecDigit(c); };
    while (ch != EndOfFile) {
        if (isMantissaDigit(ch)) {
            text.push_back(static_cast<char>(ch));
        } else if (ch == '.' && !seenDot) {
            seenDot = true;
            text.push_back('.');
        } else {
            break;
        }
        Bump(buffer);
        ch = Peek(buffer);
    }
    const bool isExpChar = hexFloat ? (ch == 'p' || ch == 'P') : (ch == 'e' || ch == 'E');
    if (ch != EndOfFile && isExpChar) {
        text.push_back(static_cast<char>(ch));
        Bump(buffer);
        ch = Peek(buffer);
        if (ch == '+' || ch == '-') {
            text.push_back(static_cast<char>(ch));
            Bump(buffer);
            ch = Peek(buffer);
        }
        while (ch != EndOfFile && IsDecDigit(ch)) {
            text.push_back(static_cast<char>(ch));
            Bump(buffer);
            ch = Peek(buffer);
        }
    }
    if (ch == EndOfFile) state |= EofBit;
    return text;
}

template <typename T>
void ParseFloat(const std::string& text, std::uint32_t& state, T& out) {
    if (text.empty()) {
        out = static_cast<T>(0);
        state |= FailBit;
        return;
    }
    const int savedErrno = errno;
    errno = 0;
    char* end = nullptr;
    T parsed{};
    if constexpr (std::is_same_v<T, float>) {
        parsed = std::strtof(text.c_str(), &end);
    } else if constexpr (std::is_same_v<T, long double>) {
        parsed = std::strtold(text.c_str(), &end);
    } else {
        parsed = std::strtod(text.c_str(), &end);
    }
    const int parseErrno = errno;
    errno = savedErrno;
    if (end != text.c_str() + text.size()) {
        out = static_cast<T>(0);
        state |= FailBit;
        return;
    }
    out = parsed;
    if (parseErrno == ERANGE) state |= FailBit;
}

void ExtractBoolAlpha(Streambuf* buffer, std::uint32_t& state, bool& out) {
    static constexpr const char* TrueName = "true";
    static constexpr const char* FalseName = "false";
    bool matchTrue = true;
    bool matchFalse = true;
    std::size_t index = 0;
    for (;;) {
        const int ch = Peek(buffer);
        if (ch == EndOfFile) {
            state |= EofBit;
            break;
        }
        const bool nextTrue = matchTrue && TrueName[index] != '\0' && ch == TrueName[index];
        const bool nextFalse = matchFalse && FalseName[index] != '\0' && ch == FalseName[index];
        if (!nextTrue && !nextFalse) break;
        Bump(buffer);
        matchTrue = nextTrue;
        matchFalse = nextFalse;
        ++index;
        if ((matchTrue && TrueName[index] == '\0') || (matchFalse && FalseName[index] == '\0')) {
            if (matchTrue && TrueName[index] == '\0') {
                out = true;
                return;
            }
            if (matchFalse && FalseName[index] == '\0') {
                out = false;
                return;
            }
        }
    }
    out = false;
    state |= FailBit;
}

template <typename T, typename TExtract>
void* RunExtractor(void* self, T* destination, TExtract&& extract) {
    if (!ConstructSentry(nullptr, self, false)) return self;
    auto* const ios = IosOf(self);
    std::uint32_t state = 0;
    T result{};
    bool extracted = false;
    try {
        auto* const buffer = Read(&ios->buffer);
        if (buffer == nullptr) {
            state |= BadBit;
        } else {
            extract(buffer, Read(&ios->flags), state, result);
            extracted = true;
        }
    } catch (const InaccessibleStream&) {
        throw;
    } catch (...) {
        state |= BadBit;
        SetStateNothrow(ios, state);
        if ((Read(&ios->exceptions) & BadBit) != 0) throw;
        return self;
    }
    if (extracted) Write(destination, result);
    SetState(ios, state);
    return self;
}

template <typename T>
void* ExtractSigned(void* self, T* value) {
    return RunExtractor(self, value, [](Streambuf* buffer, std::uint32_t flags, std::uint32_t& state, T& out) {
        const int base = IntegerBase(flags);
        const auto text = CollectInteger(buffer, base, state, true);
        ParseSigned(text, base, state, out);
    });
}

template <typename T>
void* ExtractUnsigned(void* self, T* value) {
    return RunExtractor(self, value, [](Streambuf* buffer, std::uint32_t flags, std::uint32_t& state, T& out) {
        const int base = IntegerBase(flags);
        const auto text = CollectInteger(buffer, base, state, true);
        ParseUnsigned(text, base, state, out);
    });
}

template <typename T>
void* ExtractFloating(void* self, T* value) {
    return RunExtractor(self, value, [](Streambuf* buffer, std::uint32_t, std::uint32_t& state, T& out) {
        const auto text = CollectFloat(buffer, state);
        ParseFloat(text, state, out);
    });
}

}

extern "C" {

void APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE6sentryC1ERS3_b_nid_postfix(void* self, void* stream, bool noskipws) {
    ConstructSentry(static_cast<Sentry*>(self), stream, noskipws);
}

void APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE6sentryC2ERS3_b_nid_postfix(void* self, void* stream, bool noskipws) {
    ConstructSentry(static_cast<Sentry*>(self), stream, noskipws);
}

void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERb_nid_postfix(void* self, bool* value) {
    return RunExtractor(self, value, [](Streambuf* buffer, std::uint32_t flags, std::uint32_t& state, bool& out) {
        if ((flags & BoolAlpha) != 0) {
            ExtractBoolAlpha(buffer, state, out);
            return;
        }
        std::int64_t parsed = 0;
        const int base = IntegerBase(flags);
        const auto text = CollectInteger(buffer, base, state, true);
        ParseSigned(text, base, state, parsed);
        if (parsed == 0) {
            out = false;
        } else if (parsed == 1) {
            out = true;
        } else {
            out = true;
            state = FailBit;
        }
    });
}

void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERs_nid_postfix(void* self, std::int16_t* value) {
    return ExtractSigned(self, value);
}

void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERt_nid_postfix(void* self, std::uint16_t* value) {
    return ExtractUnsigned(self, value);
}

void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERi_nid_postfix(void* self, std::int32_t* value) {
    return ExtractSigned(self, value);
}

void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERj_nid_postfix(void* self, std::uint32_t* value) {
    return ExtractUnsigned(self, value);
}

void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERl_nid_postfix(void* self, std::int64_t* value) {
    return ExtractSigned(self, value);
}

void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERm_nid_postfix(void* self, std::uint64_t* value) {
    return ExtractUnsigned(self, value);
}

void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERx_nid_postfix(void* self, std::int64_t* value) {
    return ExtractSigned(self, value);
}

void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERy_nid_postfix(void* self, std::uint64_t* value) {
    return ExtractUnsigned(self, value);
}

void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERf_nid_postfix(void* self, float* value) {
    return ExtractFloating(self, value);
}

void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERd_nid_postfix(void* self, double* value) {
    return ExtractFloating(self, value);
}

void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERe_nid_postfix(void* self, long double* value) {
    return ExtractFloating(self, value);
}

void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEErsERPv_nid_postfix(void* self, void** value) {
    return RunExtractor(self, value, [](Streambuf* buffer, std::uint32_t, std::uint32_t& state, void*& out) {
        const auto text = CollectInteger(buffer, 16, state, false);
        std::uint64_t parsed = 0;
        ParseUnsigned(text, 16, state, parsed);
        if ((state & FailBit) != 0) {
            out = nullptr;
            return;
        }
        out = reinterpret_cast<void*>(static_cast<std::uintptr_t>(parsed));
    });
}

}
