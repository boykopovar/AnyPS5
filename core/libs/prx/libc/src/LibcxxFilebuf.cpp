#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <stdexcept>

namespace {

using ConversionState = std::array<std::byte, 0x80>;

struct BufferWindow {
    char* current;
    char* end;
};

struct GetArea {
    char* begin;
    char* current;
    char* end;
};

constexpr std::uint32_t In = 0x08;
constexpr std::uint32_t Out = 0x10;
constexpr int ConversionPartial = 1;
constexpr int ConversionError = 2;
constexpr auto MaxOffset = std::numeric_limits<std::int64_t>::max();

struct Filebuf;

struct FilebufVtable {
    std::uintptr_t beforeOverflow[13];
    int (APS5_VABI* overflow)(Filebuf*, int);
};

struct CodecvtVtable {
    GuestLocale::LibcxxFacetVtable facet;
    std::uintptr_t beforeUnshift[2];
    int (APS5_VABI* unshift)(const void*, ConversionState*, char*, char*, char**);
    int (APS5_VABI* encoding)(const void*);
    std::uintptr_t alwaysNoconv;
    int (APS5_VABI* length)(const void*, ConversionState*, const char*, const char*, std::size_t);
};

struct Codecvt {
    const CodecvtVtable* vtable;
};

struct Filebuf {
    const FilebufVtable* vtable;
    GuestLocale::LibcxxLocale locale;
    GetArea get;
    char* putStart;
    char* putCurrent;
    char* putEnd;
    char* external;
    BufferWindow externalWindow;
    std::byte smallBuffer[8];
    std::size_t externalSize;
    char* internal;
    std::size_t internalSize;
    FileStream* file;
    const Codecvt* codecvt;
    ConversionState conversion;
    ConversionState previousConversion;
    std::uint32_t openMode;
    std::uint32_t currentMode;
    std::uint8_t ownsExternal;
    std::uint8_t ownsInternal;
    std::uint8_t alwaysNoconv;
};

static_assert(offsetof(FilebufVtable, overflow) == 0x68);
static_assert(offsetof(CodecvtVtable, unshift) == 0x28);
static_assert(offsetof(CodecvtVtable, encoding) == 0x30);
static_assert(offsetof(CodecvtVtable, length) == 0x40);
static_assert(offsetof(Filebuf, get) == 0x10);
static_assert(offsetof(Filebuf, putCurrent) == 0x30);
static_assert(offsetof(Filebuf, external) == 0x40);
static_assert(offsetof(Filebuf, externalWindow) == 0x48);
static_assert(offsetof(Filebuf, externalSize) == 0x60);
static_assert(offsetof(Filebuf, file) == 0x78);
static_assert(offsetof(Filebuf, codecvt) == 0x80);
static_assert(offsetof(Filebuf, conversion) == 0x88);
static_assert(offsetof(Filebuf, previousConversion) == 0x108);
static_assert(offsetof(Filebuf, currentMode) == 0x18c);
static_assert(offsetof(Filebuf, alwaysNoconv) == 0x192);
static_assert(sizeof(Filebuf) == 0x198);

template <typename T>
T Read(const T* address) {
    T value{};
    if (!GuestPtr<const T>(address).CopyIn(value))
        throw std::invalid_argument("libc++ filebuf: unreadable buffer or virtual table");
    return value;
}

template <typename T>
void Write(T* address, const T& value) {
    if (!GuestPtr<T>(address).CopyOut(value))
        throw std::invalid_argument("libc++ filebuf: unwritable buffer state");
}

template <typename T>
T Callable(T method) {
    if (!GuestExecutableAddress_nid_no_patch(reinterpret_cast<std::uintptr_t>(method)))
        throw std::invalid_argument("libc++ filebuf: invalid virtual method");
    return method;
}

std::int64_t ByteCount(const char* first, const char* last) {
    const auto begin = reinterpret_cast<std::uintptr_t>(first);
    const auto end = reinterpret_cast<std::uintptr_t>(last);
    if (begin == end) return 0;
    if (begin == 0 || end < begin || end - begin > static_cast<std::uintptr_t>(MaxOffset))
        throw std::invalid_argument("libc++ filebuf: invalid buffer range");
    return static_cast<std::int64_t>(end - begin);
}

void RequireSameFile(const Filebuf* buffer, FileStream* file) {
    if (Read(&buffer->file) != file)
        throw std::invalid_argument("libc++ filebuf: file changed during synchronization");
}

int SyncOutput(Filebuf* buffer, Filebuf state) {
    auto* const file = state.file;
    if (state.putCurrent != state.putStart) {
        const auto overflow = Callable(Read(state.vtable).overflow);
        if (overflow(buffer, EOF) == EOF) return -1;
    }
    int result;
    do {
        state = Read(buffer);
        if (state.file != file)
            throw std::invalid_argument("libc++ filebuf: file changed during synchronization");
        if (state.codecvt == nullptr) __cxa_bad_cast_nid_postfix();
        const auto start = reinterpret_cast<std::uintptr_t>(state.external);
        if (state.externalSize > std::numeric_limits<std::uintptr_t>::max() - start ||
            (state.externalSize != 0 && !GuestWritable_nid_no_patch(state.external, state.externalSize)) ||
            !GuestWritable_nid_no_patch(&buffer->conversion, sizeof(ConversionState)))
            throw std::invalid_argument("libc++ filebuf: unwritable conversion buffer");
        const auto* const vtable = Read(&state.codecvt->vtable);
        const auto unshift = Callable(Read(vtable).unshift);
        const auto before = Read(&buffer->conversion);
        char* end = state.external;
        result = unshift(state.codecvt, &buffer->conversion, state.external,
                         reinterpret_cast<char*>(start + state.externalSize), &end);
        RequireSameFile(buffer, state.file);
        const auto bytes = static_cast<std::size_t>(ByteCount(state.external, end));
        if (bytes > state.externalSize || (bytes != 0 && !GuestReadable_nid_no_patch(state.external, bytes)))
            throw std::invalid_argument("libc++ filebuf: invalid conversion output range");
        if (result == ConversionPartial && bytes == 0 && Read(&buffer->conversion) == before) return -1;
        if (fwrite_nid_postfix(state.external, 1, bytes, state.file) != bytes) return -1;
    } while (result == ConversionPartial);
    return result == ConversionError || fflush_nid_postfix(state.file) != 0 ? -1 : 0;
}

int SyncInput(Filebuf* buffer, const Filebuf& state) {
    const auto unread = ByteCount(state.get.current, state.get.end);
    alignas(std::uint64_t) auto conversion = state.previousConversion;
    bool updateConversion = false;
    std::int64_t rewind = unread;
    if (!state.alwaysNoconv) {
        const auto* const vtable = Read(&state.codecvt->vtable);
        const auto methods = Read(vtable);
        const int width = Callable(methods.encoding)(state.codecvt);
        const auto pending = ByteCount(state.externalWindow.current, state.externalWindow.end);
        rewind = pending;
        if (width > 0) {
            if (unread > (MaxOffset - pending) / width) return -1;
            rewind = pending + width * unread;
        } else if (unread != 0) {
            const auto consumed = static_cast<std::size_t>(ByteCount(state.get.begin, state.get.current));
            const auto supplied = ByteCount(state.external, state.externalWindow.current);
            if (supplied != 0 && !GuestReadable_nid_no_patch(state.external, static_cast<std::size_t>(supplied)))
                throw std::invalid_argument("libc++ filebuf: unreadable conversion input");
            const int length = Callable(methods.length)(state.codecvt, &conversion, state.external,
                                                        state.externalWindow.current, consumed);
            if (length < 0 || length > supplied)
                throw std::invalid_argument("libc++ filebuf: invalid conversion length");
            const auto convertedPending = supplied - length;
            if (pending > MaxOffset - convertedPending) return -1;
            rewind = pending + convertedPending;
            updateConversion = true;
        }
    }
    RequireSameFile(buffer, state.file);
    if (!GuestWritable_nid_no_patch(&buffer->get, sizeof(GetArea)) ||
        !GuestWritable_nid_no_patch(&buffer->externalWindow, sizeof(BufferWindow)) ||
        !GuestWritable_nid_no_patch(&buffer->currentMode, sizeof(buffer->currentMode)) ||
        (updateConversion && !GuestWritable_nid_no_patch(&buffer->conversion, sizeof(ConversionState))))
        throw std::invalid_argument("libc++ filebuf: unwritable input state");
    if (fseeko_nid_postfix(state.file, -rewind, SEEK_CUR) != 0) return -1;
    if (updateConversion) Write(&buffer->conversion, conversion);
    Write(&buffer->externalWindow, BufferWindow{state.external, state.external});
    Write(&buffer->get, GetArea{});
    Write(&buffer->currentMode, std::uint32_t{});
    return 0;
}

}

extern "C" int APS5_VABI _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE4syncEv_nid_postfix(void* self) {
    auto* const buffer = static_cast<Filebuf*>(self);
    const auto state = Read(buffer);
    if (state.file == nullptr) return 0;
    if (state.codecvt == nullptr) __cxa_bad_cast_nid_postfix();
    if (state.currentMode & Out) return SyncOutput(buffer, state);
    if (state.currentMode & In) return SyncInput(buffer, state);
    return 0;
}
