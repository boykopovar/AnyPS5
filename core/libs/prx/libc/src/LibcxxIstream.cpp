#include "prx/libc/include/LibcxxIstream.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {

constexpr int EndOfFile = -1;
constexpr std::uint32_t BadBit = 0x1;
constexpr std::uint32_t EofBit = 0x2;
constexpr std::uint32_t FailBit = 0x4;
constexpr std::uint32_t UnitBuffered = 0x2000;
constexpr std::uint32_t InputMode = 0x8;
constexpr std::int32_t FromCurrent = 1;

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

struct Streambuf;

struct StreambufMethods {
    std::uintptr_t beforeSeek[4];
    LibcxxStreamPosition (APS5_VABI* seekoff)(Streambuf*, std::int64_t, std::int32_t, std::uint32_t);
    LibcxxStreamPosition (APS5_VABI* seekpos)(Streambuf*, LibcxxStreamPosition, std::uint32_t);
    int (APS5_VABI* sync)(Streambuf*);
    std::uintptr_t showmanyc;
    std::int64_t (APS5_VABI* xsgetn)(Streambuf*, char*, std::int64_t);
    int (APS5_VABI* underflow)(Streambuf*);
    int (APS5_VABI* uflow)(Streambuf*);
    int (APS5_VABI* pbackfail)(Streambuf*, int);
};

static_assert(offsetof(StreambufMethods, seekoff) == 0x20);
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

std::uintptr_t FieldAddress(const void* base, std::size_t offset, std::size_t bytes) {
    if (base == nullptr) throw InaccessibleStream();
    const auto baseAddress = reinterpret_cast<std::uintptr_t>(base);
    if (offset > std::numeric_limits<std::uintptr_t>::max() - baseAddress) throw InaccessibleStream();
    const auto address = baseAddress + offset;
    if (address == 0) throw InaccessibleStream();
    if (bytes != 0 && bytes - 1 > std::numeric_limits<std::uintptr_t>::max() - address) throw InaccessibleStream();
    return address;
}

template <typename T>
T Read(const T* address) {
    if (address == nullptr) throw InaccessibleStream();
    const ErrnoGuard savedErrno;
    T value{};
    if (!GuestPtr<const T>(address).CopyIn(value)) throw InaccessibleStream();
    return value;
}

template <typename T>
void Write(T* address, const T& value) {
    if (address == nullptr) throw InaccessibleStream();
    const ErrnoGuard savedErrno;
    if (!GuestPtr<T>(address).CopyOut(value)) throw InaccessibleStream();
}

template <typename TField>
TField ReadField(const void* base, std::size_t offset) {
    return Read(reinterpret_cast<const TField*>(FieldAddress(base, offset, sizeof(TField))));
}

template <typename TField>
void WriteField(void* base, std::size_t offset, const TField& value) {
    Write(reinterpret_cast<TField*>(FieldAddress(base, offset, sizeof(TField))), value);
}

template <typename TMethod>
TMethod Method(const Streambuf& buffer, TMethod StreambufMethods::*slot) {
    const auto method = Read(buffer.methods).*slot;
    if (method == nullptr) throw InaccessibleStream();
    return method;
}

Ios* IosOf(void* stream) {
    if (stream == nullptr) throw InaccessibleStream();
    const auto table = reinterpret_cast<std::uintptr_t>(Read(static_cast<const std::byte* const*>(stream)));
    if (table < 3 * sizeof(void*)) throw InaccessibleStream();
    const auto offset = Read(reinterpret_cast<const std::int64_t*>(table - 3 * sizeof(void*)));
    const auto base = reinterpret_cast<std::uintptr_t>(stream);
    std::uintptr_t target = 0;
    if (offset >= 0) {
        const auto positive = static_cast<std::uintptr_t>(offset);
        if (positive > std::numeric_limits<std::uintptr_t>::max() - base) throw InaccessibleStream();
        target = base + positive;
    } else {
        const auto magnitude = std::uint64_t{0} - static_cast<std::uint64_t>(offset);
        if (magnitude > base) throw InaccessibleStream();
        target = base - static_cast<std::uintptr_t>(magnitude);
    }
    if (target == 0 || sizeof(Ios) - 1 > std::numeric_limits<std::uintptr_t>::max() - target) throw InaccessibleStream();
    return reinterpret_cast<Ios*>(target);
}

void SetStateNothrow(Ios* ios, std::uint32_t bits) {
    const auto current = Read(ios);
    WriteField<std::uint32_t>(ios, offsetof(Ios, state), current.state | bits | (current.buffer == nullptr ? BadBit : 0u));
}

void Clear(Ios* ios, std::uint32_t state) {
    const auto current = Read(ios);
    const auto next = state | (current.buffer == nullptr ? BadBit : 0u);
    WriteField<std::uint32_t>(ios, offsetof(Ios, state), next);
    if ((next & current.exceptions) != 0) throw std::runtime_error("std::__1::ios_base::clear: throwing std::__1::ios_base::failure is not implemented");
}

void SetState(Ios* ios, std::uint32_t bits) {
    Clear(ios, ReadField<std::uint32_t>(ios, offsetof(Ios, state)) | bits);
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
    const auto cursor = reinterpret_cast<std::uintptr_t>(current.getCurrent);
    if (cursor == 0 || cursor == std::numeric_limits<std::uintptr_t>::max()) throw InaccessibleStream();
    const int value = Read(current.getCurrent);
    WriteField<const unsigned char*>(buffer, offsetof(Streambuf, getCurrent), current.getCurrent + 1);
    return value;
}

int Unget(Streambuf* buffer) {
    const auto current = Read(buffer);
    if (current.getStart == current.getCurrent) return Method(current, &StreambufMethods::pbackfail)(buffer, EndOfFile);
    const auto cursor = reinterpret_cast<std::uintptr_t>(current.getCurrent);
    if (cursor < 1) throw InaccessibleStream();
    const auto* previous = reinterpret_cast<const unsigned char*>(cursor - 1);
    const int value = Read(previous);
    WriteField<const unsigned char*>(buffer, offsetof(Streambuf, getCurrent), previous);
    return value;
}

int PutBack(Streambuf* buffer, char character) {
    const int value = static_cast<unsigned char>(character);
    const auto current = Read(buffer);
    if (current.getStart == current.getCurrent) return Method(current, &StreambufMethods::pbackfail)(buffer, value);
    const auto cursor = reinterpret_cast<std::uintptr_t>(current.getCurrent);
    if (cursor < 1) throw InaccessibleStream();
    const auto* previous = reinterpret_cast<const unsigned char*>(cursor - 1);
    if (Read(previous) != value) return Method(current, &StreambufMethods::pbackfail)(buffer, value);
    WriteField<const unsigned char*>(buffer, offsetof(Streambuf, getCurrent), previous);
    return value;
}

struct VisitedStreams {
    std::array<const void*, 8> inlineEntries{};
    std::size_t inlineCount = 0;
    std::vector<const void*> overflow;

    bool Contains(const void* stream) const {
        const auto end = inlineEntries.begin() + static_cast<std::ptrdiff_t>(inlineCount);
        if (std::find(inlineEntries.begin(), end, stream) != end) return true;
        return std::find(overflow.begin(), overflow.end(), stream) != overflow.end();
    }

    void Push(const void* stream) {
        if (inlineCount < inlineEntries.size()) inlineEntries[inlineCount++] = stream;
        else overflow.push_back(stream);
    }

    void Pop() {
        if (!overflow.empty()) overflow.pop_back();
        else if (inlineCount > 0) --inlineCount;
    }
};

void Flush(void* stream, VisitedStreams& visited) {
    if (visited.Contains(stream)) throw InaccessibleStream();
    struct VisitGuard {
        VisitedStreams& entries;
        ~VisitGuard() { entries.Pop(); }
    };
    visited.Push(stream);
    const VisitGuard guard{visited};
    auto* const ios = IosOf(stream);
    try {
        if (ReadField<Streambuf*>(ios, offsetof(Ios, buffer)) == nullptr) return;
        if (ReadField<std::uint32_t>(ios, offsetof(Ios, state)) == 0) {
            if (auto* const tie = ReadField<void*>(ios, offsetof(Ios, tie)); tie != nullptr) Flush(tie, visited);
            if (Sync(ReadField<Streambuf*>(ios, offsetof(Ios, buffer))) == EndOfFile) SetState(ios, BadBit);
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
        WriteField<std::uint32_t>(ios, offsetof(Ios, state), current.state | BadBit);
        if ((current.exceptions & BadBit) != 0) throw;
    }
}

bool Enter(void* self, Ios* ios) {
    const auto current = Read(ios);
    if (current.state != 0) {
        SetState(ios, FailBit);
        return false;
    }
    if (current.tie != nullptr) {
        VisitedStreams visited;
        visited.Push(self);
        Flush(current.tie, visited);
    }
    return ReadField<std::uint32_t>(ios, offsetof(Ios, state)) == 0;
}

template <typename TTransfer>
void Transfer(Ios* ios, std::uint32_t& state, TTransfer&& transfer) {
    try {
        transfer(ReadField<Streambuf*>(ios, offsetof(Ios, buffer)));
    } catch (const InaccessibleStream&) {
        throw;
    } catch (...) {
        state |= BadBit;
        SetStateNothrow(ios, state);
        if ((ReadField<std::uint32_t>(ios, offsetof(Ios, exceptions)) & BadBit) != 0) throw;
    }
}

template <typename TReturn>
void* ReturnCharacter(void* self, TReturn&& giveBack) {
    auto* const ios = IosOf(self);
    std::uint32_t state = ReadField<std::uint32_t>(ios, offsetof(Ios, state)) & ~EofBit;
    WriteField<std::int64_t>(self, offsetof(Istream, lastCount), std::int64_t{0});
    Clear(ios, state);
    if (Enter(self, ios)) {
        Transfer(ios, state, [&](Streambuf* buffer) {
            if (buffer == nullptr || giveBack(buffer) == EndOfFile) state |= BadBit;
        });
    } else {
        state |= FailBit;
    }
    SetState(ios, state);
    return self;
}

void* ReadCharacters(void* self, void* destination, std::int64_t count) {
    auto* const ios = IosOf(self);
    WriteField<std::int64_t>(self, offsetof(Istream, lastCount), std::int64_t{0});
    std::uint32_t state = 0;
    if (Enter(self, ios)) {
        Transfer(ios, state, [&](Streambuf* buffer) {
            const auto transferred = Method(Read(buffer), &StreambufMethods::xsgetn)(buffer, static_cast<char*>(destination), count);
            WriteField<std::int64_t>(self, offsetof(Istream, lastCount), transferred);
            if (transferred != count) state |= FailBit | EofBit;
        });
    } else {
        state |= FailBit;
    }
    SetState(ios, state);
    return self;
}

LibcxxStreamPosition Tell(void* self) {
    auto* const ios = IosOf(self);
    LibcxxStreamPosition result{{}, -1};
    if (!Enter(self, ios)) return result;
    std::uint32_t state = 0;
    Transfer(ios, state, [&](Streambuf* buffer) {
        result = Method(Read(buffer), &StreambufMethods::seekoff)(buffer, 0, FromCurrent, InputMode);
    });
    SetState(ios, state);
    return result;
}

template <typename TMove>
void* Seek(void* self, TMove&& move) {
    auto* const ios = IosOf(self);
    std::uint32_t state = ReadField<std::uint32_t>(ios, offsetof(Ios, state)) & ~EofBit;
    Clear(ios, state);
    if (!Enter(self, ios)) return self;
    Transfer(ios, state, [&](Streambuf* buffer) {
        if (move(buffer).offset == -1) state |= FailBit;
    });
    SetState(ios, state);
    return self;
}

void* ReadLine(void* self, char* destination, std::int64_t count, char delimiter) {
    auto* const ios = IosOf(self);
    std::int64_t extracted = 0;
    const auto currentBuffer = [ios] { return ReadField<Streambuf*>(ios, offsetof(Ios, buffer)); };
    const auto advance = [&] {
        Bump(currentBuffer());
        WriteField<std::int64_t>(self, offsetof(Istream, lastCount), ++extracted);
    };
    WriteField<std::int64_t>(self, offsetof(Istream, lastCount), extracted);
    std::uint32_t state = 0;
    if (Enter(self, ios)) {
        try {
            Transfer(ios, state, [&](Streambuf*) {
                while (true) {
                    const int value = Peek(currentBuffer());
                    if (value == EndOfFile) {
                        state |= EofBit;
                        break;
                    }
                    const char character = static_cast<char>(value);
                    if (character == delimiter) {
                        advance();
                        break;
                    }
                    if (extracted + 1 >= count) {
                        state |= FailBit;
                        break;
                    }
                    Write(destination++, character);
                    advance();
                }
            });
        } catch (const InaccessibleStream&) {
            throw;
        } catch (...) {
            if (count > 0) Write(destination, '\0');
            throw;
        }
    }
    if (count > 0) Write(destination, '\0');
    if (extracted == 0) state |= FailBit;
    SetState(ios, state);
    return self;
}

}

extern "C" {

int APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE3getEv_nid_postfix(void* self) {
    auto* const ios = IosOf(self);
    WriteField<std::int64_t>(self, offsetof(Istream, lastCount), std::int64_t{0});
    int result = EndOfFile;
    if (!Enter(self, ios)) return result;
    std::uint32_t state = 0;
    Transfer(ios, state, [&](Streambuf* buffer) {
        result = Bump(buffer);
        if (result == EndOfFile) state |= FailBit | EofBit;
        else WriteField<std::int64_t>(self, offsetof(Istream, lastCount), std::int64_t{1});
    });
    SetState(ios, state);
    return result;
}

int APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE4peekEv_nid_postfix(void* self) {
    auto* const ios = IosOf(self);
    WriteField<std::int64_t>(self, offsetof(Istream, lastCount), std::int64_t{0});
    int result = EndOfFile;
    if (!Enter(self, ios)) return result;
    std::uint32_t state = 0;
    Transfer(ios, state, [&](Streambuf* buffer) {
        result = Peek(buffer);
        if (result == EndOfFile) state |= EofBit;
    });
    SetState(ios, state);
    return result;
}

void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE4readEPcl_nid_postfix(void* self, char* destination, std::int64_t count) {
    return ReadCharacters(self, destination, count);
}

void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE5ungetEv_nid_postfix(void* self) {
    return ReturnCharacter(self, [](Streambuf* buffer) { return Unget(buffer); });
}

void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE6ignoreEli_nid_postfix(void* self, std::int64_t count, int delimiter) {
    auto* const ios = IosOf(self);
    WriteField<std::int64_t>(self, offsetof(Istream, lastCount), std::int64_t{0});
    if (!Enter(self, ios)) return self;
    std::uint32_t state = 0;
    Transfer(ios, state, [&](Streambuf*) {
        while (count == std::numeric_limits<std::int64_t>::max() || ReadField<std::int64_t>(self, offsetof(Istream, lastCount)) < count) {
            const int value = Bump(ReadField<Streambuf*>(ios, offsetof(Ios, buffer)));
            if (value == EndOfFile) {
                state |= EofBit;
                break;
            }
            WriteField<std::int64_t>(self, offsetof(Istream, lastCount), ReadField<std::int64_t>(self, offsetof(Istream, lastCount)) + 1);
            if (value == delimiter) break;
        }
    });
    SetState(ios, state);
    return self;
}

void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE7putbackEc_nid_postfix(void* self, char value) {
    return ReturnCharacter(self, [value](Streambuf* buffer) { return PutBack(buffer, value); });
}

void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE7getlineEPclc_nid_postfix(void* self, char* destination, std::int64_t count, char delimiter) {
    return ReadLine(self, destination, count, delimiter);
}

LibcxxStreamPosition APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE5tellgEv_nid_postfix(void* self) {
    return Tell(self);
}

void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE5seekgENS_4fposI11__mbstate_tEE_nid_postfix(void* self, LibcxxStreamPosition position) {
    return Seek(self, [&](Streambuf* buffer) {
        return Method(Read(buffer), &StreambufMethods::seekpos)(buffer, position, InputMode);
    });
}

void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE5seekgExNS_8ios_base7seekdirE_nid_postfix(void* self, std::int64_t offset, std::int32_t direction) {
    return Seek(self, [&](Streambuf* buffer) {
        return Method(Read(buffer), &StreambufMethods::seekoff)(buffer, offset, direction, InputMode);
    });
}

LibcxxStreamPosition APS5_VABI _ZNSt3__113basic_istreamIwNS_11char_traitsIwEEE5tellgEv_nid_postfix(void* self) {
    return Tell(self);
}

void* APS5_VABI _ZNSt3__113basic_istreamIwNS_11char_traitsIwEEE5seekgENS_4fposI11__mbstate_tEE_nid_postfix(void* self, LibcxxStreamPosition position) {
    return Seek(self, [&](Streambuf* buffer) {
        return Method(Read(buffer), &StreambufMethods::seekpos)(buffer, position, InputMode);
    });
}

void* APS5_VABI _ZNSt3__113basic_istreamIwNS_11char_traitsIwEEE5seekgExNS_8ios_base7seekdirE_nid_postfix(void* self, std::int64_t offset, std::int32_t direction) {
    return Seek(self, [&](Streambuf* buffer) {
        return Method(Read(buffer), &StreambufMethods::seekoff)(buffer, offset, direction, InputMode);
    });
}

void* APS5_VABI _ZNSt3__113basic_istreamIwNS_11char_traitsIwEEE4readEPwl_nid_postfix(void* self, char16_t* destination, std::int64_t count) {
    return ReadCharacters(self, destination, count);
}

}
