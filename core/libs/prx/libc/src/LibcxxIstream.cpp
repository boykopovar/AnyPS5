#include "prx/libc/include/LibcxxIstream.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <mach/mach_vm.h>
#elif defined(__linux__)
#include "prx/libc/include/specifics/linux/HostMapping.hpp"
#endif

namespace {

constexpr int EndOfFile = -1;
constexpr std::uint32_t BadBit = 0x1;
constexpr std::uint32_t EofBit = 0x2;
constexpr std::uint32_t FailBit = 0x4;
constexpr std::uint32_t UnitBuffered = 0x2000;

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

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

bool IsExecutableAddress(const void* address) {
    if (address == nullptr) return false;
    const ErrnoGuard savedErrno;
#ifdef _WIN32
    MEMORY_BASIC_INFORMATION info{};
    if (VirtualQuery(address, &info, sizeof(info)) != sizeof(info)) return false;
    if (info.State != MEM_COMMIT) return false;
    if ((info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) return false;
    const DWORD protect = info.Protect & 0xffU;
    return protect == PAGE_EXECUTE || protect == PAGE_EXECUTE_READ ||
        protect == PAGE_EXECUTE_READWRITE || protect == PAGE_EXECUTE_WRITECOPY;
#elif defined(__APPLE__)
    const mach_vm_address_t target = reinterpret_cast<mach_vm_address_t>(address);
    mach_vm_address_t region = target;
    mach_vm_size_t size = 0;
    vm_region_basic_info_data_64_t info{};
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;
    if (mach_vm_region(mach_task_self(), &region, &size, VM_REGION_BASIC_INFO_64,
            reinterpret_cast<vm_region_info_t>(&info), &count, &object) != KERN_SUCCESS)
        return false;
    if (object != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), object);
    return target >= region && (target - region) < size && (info.protection & VM_PROT_EXECUTE) != 0;
#elif defined(__linux__)
    const auto mapping = HostMapping::Find(
        static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(address)),
        "libc++ istream::IsExecutableAddress");
    return mapping && mapping->executable;
#else
    throw std::runtime_error("libc++ istream: no checked executable probe is available on this host");
#endif
}

template <typename TMethod>
TMethod Method(const Streambuf& buffer, TMethod StreambufMethods::*slot) {
    const auto method = Read(buffer.methods).*slot;
    if (method == nullptr || !IsExecutableAddress(reinterpret_cast<const void*>(method))) throw InaccessibleStream();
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

void Flush(void* stream, std::vector<const void*>& visited) {
    if (std::find(visited.begin(), visited.end(), stream) != visited.end()) throw InaccessibleStream();
    struct VisitGuard {
        std::vector<const void*>& entries;
        ~VisitGuard() { entries.pop_back(); }
    };
    visited.push_back(stream);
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
        std::vector<const void*> visited{self};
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
    auto* const ios = IosOf(self);
    WriteField<std::int64_t>(self, offsetof(Istream, lastCount), std::int64_t{0});
    std::uint32_t state = 0;
    if (Enter(self, ios)) {
        Transfer(ios, state, [&](Streambuf* buffer) {
            const auto transferred = Method(Read(buffer), &StreambufMethods::xsgetn)(buffer, destination, count);
            WriteField<std::int64_t>(self, offsetof(Istream, lastCount), transferred);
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

}
