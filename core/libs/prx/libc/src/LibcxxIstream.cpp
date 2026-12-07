#include "prx/libc/include/LibcxxIstream.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace {

constexpr int EndOfFile = -1;
constexpr std::uint32_t BadBit = 0x1;
constexpr std::uint32_t EofBit = 0x2;
constexpr std::uint32_t FailBit = 0x4;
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
static_assert(offsetof(StreambufMethods, xsgetn) == 0x40);
static_assert(offsetof(StreambufMethods, underflow) == 0x48);
static_assert(offsetof(StreambufMethods, uflow) == 0x50);
static_assert(offsetof(StreambufMethods, pbackfail) == 0x58);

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

static_assert(offsetof(Ios, state) == 0x20);
static_assert(offsetof(Ios, buffer) == 0x28);
static_assert(offsetof(Ios, tie) == 0x88);

struct Istream {
    const std::byte* vtable;
    std::int64_t lastCount;
};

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
    if ((next & current.exceptions) != 0) throw std::runtime_error("std::__1::ios_base::clear: throwing std::__1::ios_base::failure is not implemented");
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

int Unget(Streambuf* buffer) {
    const auto current = Read(buffer);
    if (current.getStart == current.getCurrent) return Method(current, &StreambufMethods::pbackfail)(buffer, EndOfFile);
    const int value = Read(current.getCurrent - 1);
    Write(&buffer->getCurrent, current.getCurrent - 1);
    return value;
}

int PutBack(Streambuf* buffer, char character) {
    const int value = static_cast<unsigned char>(character);
    const auto current = Read(buffer);
    if (current.getStart == current.getCurrent || Read(current.getCurrent - 1) != value) return Method(current, &StreambufMethods::pbackfail)(buffer, value);
    Write(&buffer->getCurrent, current.getCurrent - 1);
    return value;
}

void Flush(void* stream) {
    auto* const ios = IosOf(stream);
    try {
        if (Read(&ios->buffer) == nullptr) return;
        if (Read(&ios->state) == 0) {
            if (auto* const tie = Read(&ios->tie); tie != nullptr) Flush(tie);
            if (Sync(Read(&ios->buffer)) == EndOfFile) SetState(ios, BadBit);
        }
        const auto current = Read(ios);
        if (current.buffer == nullptr || current.state != 0 || (current.flags & UnitBuffered) == 0 || __cxa_uncaught_exceptions_nid_postfix() != 0) return;
        try {
            if (Sync(current.buffer) == EndOfFile) SetStateNothrow(ios, BadBit);
        } catch (const InaccessibleStream&) {
            throw;
        } catch (...) {
        }
    } catch (const InaccessibleStream&) {
        throw;
    } catch (...) {
        const auto current = Read(ios);
        Write(&ios->state, current.state | BadBit);
        if ((current.exceptions & BadBit) != 0) throw;
    }
}

bool Enter(Ios* ios) {
    const auto current = Read(ios);
    if (current.state != 0) {
        SetState(ios, FailBit);
        return false;
    }
    if (current.tie != nullptr) Flush(current.tie);
    return Read(&ios->state) == 0;
}

template <typename TTransfer>
void Transfer(Ios* ios, std::uint32_t& state, TTransfer&& transfer) {
    try {
        transfer(Read(&ios->buffer));
    } catch (const InaccessibleStream&) {
        throw;
    } catch (...) {
        state |= BadBit;
        SetStateNothrow(ios, state);
        if ((Read(&ios->exceptions) & BadBit) != 0) throw;
    }
}

template <typename TReturn>
void* ReturnCharacter(void* self, TReturn&& giveBack) {
    auto* const stream = static_cast<Istream*>(self);
    auto* const ios = IosOf(self);
    std::uint32_t state = Read(&ios->state) & ~EofBit;
    Write(&stream->lastCount, std::int64_t{0});
    Clear(ios, state);
    if (Enter(ios)) {
        Transfer(ios, state, [&](Streambuf* buffer) {
            if (buffer == nullptr || giveBack(buffer) == EndOfFile) state |= BadBit;
        });
    } else {
        state |= FailBit;
    }
    SetState(ios, state);
    return self;
}

}

extern "C" {

int APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE3getEv_nid_postfix(void* self) {
    auto* const stream = static_cast<Istream*>(self);
    auto* const ios = IosOf(self);
    Write(&stream->lastCount, std::int64_t{0});
    int result = EndOfFile;
    if (!Enter(ios)) return result;
    std::uint32_t state = 0;
    Transfer(ios, state, [&](Streambuf* buffer) {
        result = Bump(buffer);
        if (result == EndOfFile) state |= FailBit | EofBit;
        else Write(&stream->lastCount, std::int64_t{1});
    });
    SetState(ios, state);
    return result;
}

int APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE4peekEv_nid_postfix(void* self) {
    auto* const ios = IosOf(self);
    Write(&static_cast<Istream*>(self)->lastCount, std::int64_t{0});
    int result = EndOfFile;
    if (!Enter(ios)) return result;
    std::uint32_t state = 0;
    Transfer(ios, state, [&](Streambuf* buffer) {
        result = Peek(buffer);
        if (result == EndOfFile) state |= EofBit;
    });
    SetState(ios, state);
    return result;
}

void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE4readEPcl_nid_postfix(void* self, char* destination, std::int64_t count) {
    auto* const stream = static_cast<Istream*>(self);
    auto* const ios = IosOf(self);
    Write(&stream->lastCount, std::int64_t{0});
    std::uint32_t state = 0;
    if (Enter(ios)) {
        Transfer(ios, state, [&](Streambuf* buffer) {
            const auto transferred = Method(Read(buffer), &StreambufMethods::xsgetn)(buffer, destination, count);
            Write(&stream->lastCount, transferred);
            if (transferred != count) state |= FailBit | EofBit;
        });
    } else {
        state |= FailBit;
    }
    SetState(ios, state);
    return self;
}

void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE5ungetEv_nid_postfix(void* self) {
    return ReturnCharacter(self, [](Streambuf* buffer) { return Unget(buffer); });
}

void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE6ignoreEli_nid_postfix(void* self, std::int64_t count, int delimiter) {
    auto* const stream = static_cast<Istream*>(self);
    auto* const ios = IosOf(self);
    Write(&stream->lastCount, std::int64_t{0});
    if (!Enter(ios)) return self;
    std::uint32_t state = 0;
    Transfer(ios, state, [&](Streambuf*) {
        while (count == std::numeric_limits<std::int64_t>::max() || Read(&stream->lastCount) < count) {
            const int value = Bump(Read(&ios->buffer));
            if (value == EndOfFile) {
                state |= EofBit;
                break;
            }
            Write(&stream->lastCount, Read(&stream->lastCount) + 1);
            if (value == delimiter) break;
        }
    });
    SetState(ios, state);
    return self;
}

void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE7putbackEc_nid_postfix(void* self, char value) {
    return ReturnCharacter(self, [value](Streambuf* buffer) { return PutBack(buffer, value); });
}

}
