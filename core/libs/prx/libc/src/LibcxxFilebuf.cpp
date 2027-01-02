#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include "prx/libc/include/LibcxxStreambufTransfer.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <memory>
#include <new>
#include <stdexcept>

namespace {

using ConversionState = std::array<std::byte, 0x80>;

struct BufferWindow {
    char* current;
    char* end;
};

struct BufferArea {
    char* begin;
    char* current;
    char* end;
};

constexpr std::uint32_t In = 0x08;
constexpr std::uint32_t Out = 0x10;
constexpr int ConversionOk = 0;
constexpr int ConversionPartial = 1;
constexpr int ConversionError = 2;
constexpr int ConversionNoconv = 3;
constexpr auto MaxOffset = std::numeric_limits<std::int64_t>::max();
constexpr GuestLibcxxFilePosition InvalidFilePosition{{}, -1};

struct FilebufVtable {
    std::uintptr_t beforeSync[6];
    int (APS5_VABI* sync)(void*);
    std::uintptr_t beforeOverflow[6];
    int (APS5_VABI* overflow)(void*, int);
};

struct CodecvtVtable {
    GuestLocale::LibcxxFacetVtable facet;
    int (APS5_VABI* out)(const void*, ConversionState*, const char*, const char*, const char**,
                        char*, char*, char**);
    int (APS5_VABI* in)(const void*, ConversionState*, const char*, const char*, const char**,
                       char*, char*, char**);
    int (APS5_VABI* unshift)(const void*, ConversionState*, char*, char*, char**);
    int (APS5_VABI* encoding)(const void*);
    bool (APS5_VABI* alwaysNoconv)(const void*);
    int (APS5_VABI* length)(const void*, ConversionState*, const char*, const char*, std::size_t);
};

struct Codecvt {
    const CodecvtVtable* vtable;
};

struct Filebuf {
    const FilebufVtable* vtable;
    GuestLocale::LibcxxLocale locale;
    BufferArea get;
    BufferArea put;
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

static_assert(offsetof(FilebufVtable, sync) == 0x30);
static_assert(offsetof(FilebufVtable, overflow) == 0x68);
static_assert(offsetof(CodecvtVtable, out) == 0x18);
static_assert(offsetof(CodecvtVtable, in) == 0x20);
static_assert(offsetof(CodecvtVtable, unshift) == 0x28);
static_assert(offsetof(CodecvtVtable, encoding) == 0x30);
static_assert(offsetof(CodecvtVtable, alwaysNoconv) == 0x38);
static_assert(offsetof(CodecvtVtable, length) == 0x40);
static_assert(offsetof(Filebuf, get) == 0x10);
static_assert(offsetof(Filebuf, put) == 0x28);
static_assert(offsetof(BufferArea, current) == 0x08);
static_assert(offsetof(Filebuf, external) == 0x40);
static_assert(offsetof(Filebuf, externalWindow) == 0x48);
static_assert(offsetof(Filebuf, smallBuffer) == 0x58);
static_assert(offsetof(Filebuf, externalSize) == 0x60);
static_assert(offsetof(Filebuf, internal) == 0x68);
static_assert(offsetof(Filebuf, internalSize) == 0x70);
static_assert(offsetof(Filebuf, file) == 0x78);
static_assert(offsetof(Filebuf, codecvt) == 0x80);
static_assert(offsetof(Filebuf, conversion) == 0x88);
static_assert(offsetof(Filebuf, previousConversion) == 0x108);
static_assert(offsetof(Filebuf, currentMode) == 0x18c);
static_assert(offsetof(Filebuf, ownsExternal) == 0x190);
static_assert(offsetof(Filebuf, ownsInternal) == 0x191);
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
        throw std::invalid_argument("libc++ filebuf: file changed during I/O");
}

bool SynchronizeForSeek(Filebuf* buffer, const Filebuf& state) {
    const auto sync = Callable(Read(state.vtable).sync);
    if (sync(buffer) != 0) return false;
    RequireSameFile(buffer, state.file);
    return true;
}

char* Advance(char* first, std::size_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(first);
    if (bytes != 0 && (address == 0 || bytes > std::numeric_limits<std::uintptr_t>::max() - address))
        throw std::invalid_argument("libc++ filebuf: invalid buffer capacity");
    return reinterpret_cast<char*>(address + bytes);
}

char* RetainBuffer(const Filebuf& previous, char* storage, std::size_t size) {
    if (storage == nullptr) return nullptr;
    const auto begin = reinterpret_cast<std::uintptr_t>(storage);
    const auto end = reinterpret_cast<std::uintptr_t>(Advance(storage, size));
    const auto check = [&](char* owned, std::size_t capacity) -> char* {
        if (owned == nullptr) return nullptr;
        const auto ownedBegin = reinterpret_cast<std::uintptr_t>(owned);
        const auto ownedEnd = reinterpret_cast<std::uintptr_t>(Advance(owned, capacity));
        if (begin >= ownedEnd || end <= ownedBegin) return nullptr;
        if (begin != ownedBegin || end != ownedEnd)
            throw std::invalid_argument("libc++ filebuf: replacement aliases an owned buffer");
        return owned;
    };
    char* retained = nullptr;
    if (previous.ownsExternal) retained = check(previous.external, previous.externalSize);
    if (previous.ownsInternal) {
        if (auto* internal = check(previous.internal, previous.internalSize)) retained = internal;
    }
    return retained;
}

int SyncOutput(Filebuf* buffer, Filebuf state);
int SyncInput(Filebuf* buffer, const Filebuf& state);

bool ReadArea(Filebuf* buffer, Filebuf& state, BufferArea& area) {
    if ((state.currentMode & In) && state.get.begin != nullptr) {
        area = state.get;
        return true;
    }
    if (state.currentMode & Out) {
        if (SyncOutput(buffer, state) != 0) return false;
        RequireSameFile(buffer, state.file);
        state = Read(buffer);
    }
    auto* const begin = state.alwaysNoconv ? state.external : state.internal;
    auto* const end = Advance(begin, state.alwaysNoconv ? state.externalSize : state.internalSize);
    area = {begin, end, end};
    Write(&buffer->put, BufferArea{});
    Write(&buffer->get, area);
    Write(&buffer->currentMode, In);
    return true;
}

int RefillConvertedInput(Filebuf* buffer, const Filebuf& state, BufferArea area,
                         std::size_t putback, std::size_t capacity, bool unbuffered) {
    const auto bytes = static_cast<std::size_t>(ByteCount(state.externalWindow.current, state.externalWindow.end));
    if (putback > capacity) throw std::invalid_argument("libc++ filebuf: invalid input buffer capacity");
    const auto externalCapacity = state.external == reinterpret_cast<const char*>(buffer->smallBuffer)
        ? sizeof(state.smallBuffer) : state.externalSize;
    auto* const externalEnd = Advance(state.external, externalCapacity);
    if (bytes != 0) {
        if (reinterpret_cast<std::uintptr_t>(state.externalWindow.current) <
                reinterpret_cast<std::uintptr_t>(state.external) ||
            reinterpret_cast<std::uintptr_t>(state.externalWindow.end) >
                reinterpret_cast<std::uintptr_t>(externalEnd))
            throw std::invalid_argument("libc++ filebuf: invalid pending input range");
        memmove_nid_postfix(state.external, state.externalWindow.current, bytes);
    }
    auto* const append = Advance(state.external, bytes);
    Write(&buffer->previousConversion, state.conversion);
    const auto count = fread_nid_postfix(append, 1, std::min(externalCapacity - bytes, capacity - putback), state.file);
    auto* const inputEnd = Advance(append, count);
    Write(&buffer->externalWindow, BufferWindow{state.external, inputEnd});
    if (bytes == 0 && count == 0) return EOF;
    if (!state.codecvt) __cxa_bad_cast_nid_postfix();

    auto* const outputBegin = Advance(area.begin, putback);
    auto* const outputLimit = Advance(area.begin, capacity);
    if (!GuestWritable_nid_no_patch(outputBegin, capacity - putback) ||
        !GuestWritable_nid_no_patch(&buffer->conversion, sizeof(ConversionState)))
        throw std::invalid_argument("libc++ filebuf: unwritable conversion buffer");
    const auto in = Callable(Read(Read(&state.codecvt->vtable)).in);
    const char* next = state.external;
    char* outputEnd = outputBegin;
    const int converted = in(state.codecvt, &buffer->conversion, state.external, inputEnd, &next,
                             outputBegin, outputLimit, &outputEnd);
    RequireSameFile(buffer, state.file);
    if (ByteCount(state.external, next) > ByteCount(state.external, inputEnd))
        throw std::invalid_argument("libc++ filebuf: invalid conversion input range");
    Write(&buffer->externalWindow, BufferWindow{
        Advance(state.external, static_cast<std::size_t>(ByteCount(state.external, next))), inputEnd});
    if (converted == ConversionNoconv) {
        Write(&buffer->externalWindow, BufferWindow{inputEnd, inputEnd});
        Write(&buffer->get, BufferArea{state.external, state.external, inputEnd});
        return Read(reinterpret_cast<const unsigned char*>(state.external));
    }
    if (ByteCount(outputBegin, outputEnd) > ByteCount(outputBegin, outputLimit))
        throw std::invalid_argument("libc++ filebuf: invalid conversion output range");
    if (outputBegin == outputEnd) return EOF;
    if (!unbuffered)
        Write(&buffer->get, BufferArea{area.begin, outputBegin, outputEnd});
    return Read(reinterpret_cast<const unsigned char*>(outputBegin));
}

char* ConversionEnd(Filebuf* buffer, const Filebuf& state) {
    auto* const end = Advance(state.external, state.externalSize);
    if ((state.externalSize != 0 && !GuestWritable_nid_no_patch(state.external, state.externalSize)) ||
        !GuestWritable_nid_no_patch(&buffer->conversion, sizeof(ConversionState)))
        throw std::invalid_argument("libc++ filebuf: unwritable conversion buffer");
    return end;
}

char* WriteBytes(FileStream* file, char* first, const char* last) {
    const auto bytes = static_cast<std::size_t>(ByteCount(first, last));
    if (bytes != 0 && !GuestReadable_nid_no_patch(first, bytes))
        throw std::invalid_argument("libc++ filebuf: unreadable output buffer");
    return Advance(first, fwrite_nid_postfix(first, 1, bytes, file));
}

BufferArea EmptyPutArea(const Filebuf& state) {
    if (state.externalSize <= sizeof(state.smallBuffer)) return {};
    auto* const storage = state.alwaysNoconv ? state.external : state.internal;
    const auto capacity = state.alwaysNoconv ? state.externalSize : state.internalSize;
    if (storage == nullptr || capacity == 0)
        throw std::invalid_argument("libc++ filebuf: missing output buffer");
    return {storage, storage, Advance(storage, capacity - 1)};
}

bool EnterWriteMode(Filebuf* buffer, Filebuf& state) {
    if (state.currentMode & Out) return true;
    if (state.currentMode & In) {
        if (SyncInput(buffer, state) != 0) return false;
        RequireSameFile(buffer, state.file);
        state = Read(buffer);
    }
    const auto put = EmptyPutArea(state);
    Write(&buffer->get, BufferArea{});
    Write(&buffer->put, put);
    Write(&buffer->externalWindow, BufferWindow{});
    Write(&buffer->currentMode, Out);
    state.put = put;
    state.externalWindow = {};
    return true;
}

bool DrainConvertedOutput(Filebuf* buffer, const Filebuf& state, BufferWindow pending) {
    if (pending.current == pending.end) return true;
    if (static_cast<std::size_t>(ByteCount(state.external, pending.end)) > state.externalSize)
        throw std::invalid_argument("libc++ filebuf: invalid pending output");
    static_cast<void>(ByteCount(state.external, pending.current));
    pending.current = WriteBytes(state.file, pending.current, pending.end);
    const bool empty = pending.current == pending.end;
    Write(&buffer->externalWindow, empty ? BufferWindow{} : pending);
    return empty;
}

bool FlushRawOutput(Filebuf* buffer, FileStream* file, BufferArea& put, bool buffered) {
    put.begin = WriteBytes(file, put.begin, put.current);
    if (put.begin == put.current) return true;
    if (buffered) Write(&buffer->put, BufferArea{put.begin, put.current, put.current});
    return false;
}

bool FlushPutArea(Filebuf* buffer, const Filebuf& state, BufferArea& put, bool buffered) {
    if (put.begin == put.current) return true;
    if (state.alwaysNoconv) return FlushRawOutput(buffer, state.file, put, buffered);

    int result;
    do {
        const auto current = Read(buffer);
        if (current.file != state.file)
            throw std::invalid_argument("libc++ filebuf: file changed during I/O");
        if (current.codecvt == nullptr) __cxa_bad_cast_nid_postfix();
        const auto* const vtable = Read(&current.codecvt->vtable);
        const auto out = Callable(Read(vtable).out);
        auto* const outputEnd = ConversionEnd(buffer, current);
        const auto remaining = static_cast<std::size_t>(ByteCount(put.begin, put.current));
        if (remaining != 0 && !GuestReadable_nid_no_patch(put.begin, remaining))
            throw std::invalid_argument("libc++ filebuf: unreadable conversion input");
        const char* next = put.begin;
        char* written = current.external;
        result = out(current.codecvt, &buffer->conversion, put.begin, put.current, &next,
                     current.external, outputEnd, &written);
        RequireSameFile(buffer, state.file);
        if (result == ConversionNoconv) return FlushRawOutput(buffer, state.file, put, buffered);
        if (result != ConversionOk && result != ConversionPartial) return false;
        const auto consumed = static_cast<std::size_t>(ByteCount(put.begin, next));
        if (consumed > remaining)
            throw std::invalid_argument("libc++ filebuf: invalid conversion input cursor");
        const auto produced = static_cast<std::size_t>(ByteCount(current.external, written));
        if (produced > current.externalSize)
            throw std::invalid_argument("libc++ filebuf: invalid conversion output cursor");
        if (consumed == 0 && produced == 0) return false;
        put.begin = const_cast<char*>(next);
        put.end = put.current;
        if (buffered) Write(&buffer->put, put);
        if (produced != 0) {
            const BufferWindow pending{current.external, written};
            Write(&buffer->externalWindow, pending);
            if (!DrainConvertedOutput(buffer, current, pending)) return false;
        }
    } while (result == ConversionPartial);
    return true;
}

int SyncOutput(Filebuf* buffer, Filebuf state) {
    auto* const file = state.file;
    if (state.put.current != state.put.begin ||
        (!state.alwaysNoconv && state.externalWindow.current != state.externalWindow.end)) {
        const auto overflow = Callable(Read(state.vtable).overflow);
        if (overflow(buffer, EOF) == EOF) return -1;
        state = Read(buffer);
        if (state.file != file)
            throw std::invalid_argument("libc++ filebuf: file changed during synchronization");
    }
    if (!state.alwaysNoconv) {
        int result;
        do {
            state = Read(buffer);
            if (state.file != file)
                throw std::invalid_argument("libc++ filebuf: file changed during synchronization");
            if (state.codecvt == nullptr) __cxa_bad_cast_nid_postfix();
            auto* const limit = ConversionEnd(buffer, state);
            const auto* const vtable = Read(&state.codecvt->vtable);
            const auto unshift = Callable(Read(vtable).unshift);
            const auto before = Read(&buffer->conversion);
            char* end = state.external;
            result = unshift(state.codecvt, &buffer->conversion, state.external, limit, &end);
            RequireSameFile(buffer, state.file);
            const auto bytes = static_cast<std::size_t>(ByteCount(state.external, end));
            if (bytes > state.externalSize)
                throw std::invalid_argument("libc++ filebuf: invalid conversion output range");
            if (result == ConversionPartial && bytes == 0 && Read(&buffer->conversion) == before) return -1;
            auto* const written = WriteBytes(state.file, state.external, end);
            if (written != end) {
                Write(&buffer->externalWindow, BufferWindow{written, end});
                return -1;
            }
        } while (result == ConversionPartial);
        if (result == ConversionError) return -1;
    }
    return fflush_nid_postfix(state.file) != 0 ? -1 : 0;
}

int SyncInput(Filebuf* buffer, const Filebuf& state) {
    const auto unread = ByteCount(state.get.current, state.get.end);
    alignas(std::uint64_t) auto conversion = state.previousConversion;
    bool updateConversion = false;
    std::int64_t rewind = unread;
    if (!state.alwaysNoconv) {
        if (state.codecvt == nullptr) __cxa_bad_cast_nid_postfix();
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
    if (!GuestWritable_nid_no_patch(&buffer->get, sizeof(BufferArea)) ||
        !GuestWritable_nid_no_patch(&buffer->externalWindow, sizeof(BufferWindow)) ||
        !GuestWritable_nid_no_patch(&buffer->currentMode, sizeof(buffer->currentMode)) ||
        (updateConversion && !GuestWritable_nid_no_patch(&buffer->conversion, sizeof(ConversionState))))
        throw std::invalid_argument("libc++ filebuf: unwritable input state");
    const int savedErrno = errno;
    if (fseeko_nid_postfix(state.file, -rewind, SEEK_CUR) != 0) {
        if (rewind != 0 || errno != 29) return -1;
        errno = savedErrno;
    }
    if (updateConversion) Write(&buffer->conversion, conversion);
    Write(&buffer->externalWindow, BufferWindow{state.external, state.external});
    Write(&buffer->get, BufferArea{});
    Write(&buffer->currentMode, std::uint32_t{});
    return 0;
}

}

extern "C" GuestLibcxxFilePosition APS5_VABI _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE7seekoffExNS_8ios_base7seekdirEj_nid_postfix(
    void* self, std::int64_t offset, std::uint32_t direction, std::uint32_t) {
    auto* const buffer = static_cast<Filebuf*>(self);
    const auto state = Read(buffer);
    if (state.codecvt == nullptr) __cxa_bad_cast_nid_postfix();
    const int width = Callable(Read(Read(&state.codecvt->vtable)).encoding)(state.codecvt);
    if (state.file == nullptr || (offset != 0 && width <= 0)) return InvalidFilePosition;
    if (width > 0 && (offset > MaxOffset / width || offset < std::numeric_limits<std::int64_t>::min() / width))
        return InvalidFilePosition;

    constexpr std::array origins{SEEK_SET, SEEK_CUR, SEEK_END};
    if (!SynchronizeForSeek(buffer, state) || direction >= origins.size()) return InvalidFilePosition;
    const auto bytes = width > 0 ? offset * width : 0;
    if (fseeko_nid_postfix(state.file, bytes, origins[direction]) != 0) return InvalidFilePosition;
    const auto position = ftello_nid_postfix(state.file);
    return {Read(&buffer->conversion), position};
}

extern "C" GuestLibcxxFilePosition APS5_VABI _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE7seekposENS_4fposI11__mbstate_tEEj_nid_postfix(
    void* self, GuestLibcxxFilePosition position, std::uint32_t) {
    auto* const buffer = static_cast<Filebuf*>(self);
    const auto state = Read(buffer);
    if (state.file == nullptr || !SynchronizeForSeek(buffer, state)) return InvalidFilePosition;
    if (fseeko_nid_postfix(state.file, position.offset, SEEK_SET) != 0) return InvalidFilePosition;
    Write(&buffer->conversion, position.conversion);
    return position;
}

extern "C" int APS5_VABI _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE9underflowEv_nid_postfix(void* self) {
    auto* const buffer = static_cast<Filebuf*>(self);
    auto state = Read(buffer);
    if (!state.file) return EOF;

    BufferArea area{};
    if (!ReadArea(buffer, state, area)) return EOF;
    if (ByteCount(area.current, area.end) != 0)
        return Read(reinterpret_cast<const unsigned char*>(area.current));
    char temporary{};
    const bool unbuffered = area.current == nullptr;
    if (unbuffered) area = {&temporary, &temporary + 1, &temporary + 1};
    const auto size = static_cast<std::size_t>(ByteCount(area.begin, area.end));
    const auto putback = (state.currentMode & In) && !unbuffered ? std::min<std::size_t>(4, size / 2) : 0;
    if (putback != 0)
        memmove_nid_postfix(area.begin, Advance(area.begin, size - putback), putback);
    if (!state.alwaysNoconv)
        return RefillConvertedInput(buffer, state, area, putback, unbuffered ? 1 : state.internalSize, unbuffered);

    auto* const next = Advance(area.begin, putback);
    const auto count = fread_nid_postfix(next, 1, size - putback, state.file);
    if (count == 0) return EOF;
    if (!unbuffered) Write(&buffer->get, BufferArea{area.begin, next, Advance(next, count)});
    return Read(reinterpret_cast<const unsigned char*>(next));
}

extern "C" int APS5_VABI _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE9pbackfailEi_nid_postfix(void* self, int character) {
    auto* const buffer = static_cast<Filebuf*>(self);
    const auto state = Read(buffer);
    const auto current = reinterpret_cast<std::uintptr_t>(state.get.current);
    if (state.file == nullptr || state.get.begin == nullptr ||
        current <= reinterpret_cast<std::uintptr_t>(state.get.begin))
        return EOF;

    auto* const previous = reinterpret_cast<unsigned char*>(current - 1);
    if (character != EOF) {
        const auto byte = static_cast<unsigned char>(character);
        const bool same = Read(previous) == byte;
        if (!(state.openMode & Out) && !same) return EOF;
        if (!same) {
            const GuestArena::HostWrite cursorWrite(&buffer->get.current, sizeof(buffer->get.current));
            if (!cursorWrite.Open() || !GuestWritable_nid_no_patch(&buffer->get.current, sizeof(buffer->get.current)))
                throw std::invalid_argument("libc++ filebuf: unwritable buffer state");
            Write(previous, byte);
        }
    }
    Write(&buffer->get.current, reinterpret_cast<char*>(previous));
    return character == EOF ? 0 : character;
}

extern "C" int APS5_VABI _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE8overflowEi_nid_postfix(void* self, int character) {
    auto* const buffer = static_cast<Filebuf*>(self);
    auto state = Read(buffer);
    if (state.file == nullptr) return EOF;
    if (!EnterWriteMode(buffer, state)) return EOF;

    const auto result = character == EOF ? 0 : character;
    auto put = state.put;
    if (!state.alwaysNoconv && !DrainConvertedOutput(buffer, state, state.externalWindow)) return EOF;
    const bool full = put.current != nullptr && put.current == put.end;
    if (full) {
        if (!FlushPutArea(buffer, state, put, true)) return EOF;
        put = EmptyPutArea(state);
        Write(&buffer->put, put);
    }
    if (character != EOF) {
        char value = static_cast<char>(character);
        if (put.current == nullptr) {
            BufferArea single{&value, &value + 1, &value + 1};
            return FlushPutArea(buffer, state, single, false) || single.begin == single.current ? result : EOF;
        }
        if (reinterpret_cast<std::uintptr_t>(put.current) >= reinterpret_cast<std::uintptr_t>(put.end))
            return EOF;
        Write(put.current, value);
        put.current = Advance(put.current, 1);
        Write(&buffer->put, put);
    }
    if (put.begin == put.current) return result;
    if (FlushPutArea(buffer, state, put, true)) {
        Write(&buffer->put, EmptyPutArea(state));
        return result;
    }
    if (character == EOF) return EOF;
    if (put.begin == put.current) return result;
    auto stored = Read(&buffer->put);
    stored.current = put.current - 1;
    Write(&buffer->put, stored);
    return EOF;
}

extern "C" void APS5_VABI _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE5imbueERKNS_6localeE_nid_postfix(
    void* self, const GuestLocale::LibcxxLocale* locale) {
    auto* const buffer = static_cast<Filebuf*>(self);
    const auto sync = Callable(Read(Read(buffer).vtable).sync);
    static_cast<void>(sync(buffer));
    const auto* const facet = reinterpret_cast<const Codecvt*>(_ZNKSt3__16locale9use_facetERNS0_2idE_nid_postfix(
        locale, &_ZNSt3__17codecvtIcc11__mbstate_tE2idE_nid_postfix));
    const bool noConversion = Callable(Read(Read(&facet->vtable)).alwaysNoconv)(facet);
    auto next = Read(buffer);
    const bool changed = noConversion != (next.alwaysNoconv != 0);
    next.codecvt = facet;
    next.alwaysNoconv = noConversion;
    if (!changed) {
        Write(buffer, next);
        return;
    }

    using OwnedBuffer = std::unique_ptr<char[], decltype(&_ZdaPv_nid_postfix)>;
    OwnedBuffer added(nullptr, &_ZdaPv_nid_postfix);
    char* discarded = nullptr;
    auto* const oldExternal = next.external;
    if (noConversion) {
        if (next.ownsExternal && next.external != next.internal) discarded = next.external;
        next.external = next.internal;
        next.externalSize = next.internalSize;
        next.ownsExternal = next.ownsInternal;
        next.internal = nullptr;
        next.internalSize = 0;
        next.ownsInternal = false;
    } else {
        added.reset(static_cast<char*>(_Znam_nid_postfix(next.externalSize)));
        next.internalSize = next.externalSize;
        const bool keepExternal = next.ownsExternal || next.external == reinterpret_cast<char*>(buffer->smallBuffer);
        next.internal = keepExternal ? added.get() : next.external;
        next.ownsInternal = keepExternal;
        if (!keepExternal) {
            next.external = added.get();
            next.ownsExternal = true;
        }
    }
    next.get = {};
    next.put = {};
    if (next.external != oldExternal) next.externalWindow = {};
    Write(buffer, next);
    static_cast<void>(added.release());
    if (discarded != nullptr) _ZdaPv_nid_postfix(discarded);
}

extern "C" void* APS5_VABI _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE6setbufEPcl_nid_postfix(
    void* self, char* storage, std::int64_t size) {
    auto* const buffer = static_cast<Filebuf*>(self);
    const auto previous = Read(buffer);
    if (size < 0) throw std::bad_alloc();

    const auto sizeInBytes = static_cast<std::size_t>(size);
    const bool large = sizeInBytes > sizeof(previous.smallBuffer);
    const bool converting = previous.alwaysNoconv == 0;
    const auto capacity = large ? sizeInBytes : sizeof(previous.smallBuffer);
    auto* const borrowed = large ? storage : nullptr;
    if (borrowed != nullptr) {
        const auto first = reinterpret_cast<std::uintptr_t>(borrowed);
        const auto last = reinterpret_cast<std::uintptr_t>(Advance(borrowed, capacity));
        const auto object = reinterpret_cast<std::uintptr_t>(buffer);
        if (first < object + sizeof(Filebuf) && last > object)
            throw std::invalid_argument("libc++ filebuf: replacement aliases the filebuf object");
    }
    auto* const retained = RetainBuffer(previous, borrowed, capacity);

    using OwnedBuffer = std::unique_ptr<char[], decltype(&_ZdaPv_nid_postfix)>;
    OwnedBuffer externalOwned(nullptr, &_ZdaPv_nid_postfix);
    OwnedBuffer internalOwned(nullptr, &_ZdaPv_nid_postfix);
    auto* external = reinterpret_cast<char*>(buffer->smallBuffer);
    char* internal = nullptr;
    if (large) {
        if (!converting && borrowed != nullptr) external = borrowed;
        else {
            externalOwned.reset(static_cast<char*>(_Znam_nid_postfix(capacity)));
            external = externalOwned.get();
        }
    }
    if (converting) {
        if (borrowed != nullptr) internal = borrowed;
        else {
            internalOwned.reset(static_cast<char*>(_Znam_nid_postfix(capacity)));
            internal = internalOwned.get();
        }
    }

    {
        const GuestArena::HostWrite access(buffer, sizeof(Filebuf));
        if (!access.Open() || !GuestWritable_nid_no_patch(buffer, sizeof(Filebuf)))
            throw std::invalid_argument("libc++ filebuf: unwritable buffer state");
        buffer->get = {};
        buffer->put = {};
        if ((previous.currentMode & Out) || external != previous.external || capacity != previous.externalSize)
            buffer->externalWindow = {};
        buffer->external = external;
        buffer->externalSize = capacity;
        buffer->internal = internal;
        buffer->internalSize = converting ? capacity : 0;
        buffer->ownsExternal = externalOwned != nullptr || (retained != nullptr && retained == external);
        buffer->ownsInternal = internalOwned != nullptr || (retained != nullptr && retained == internal);
    }
    static_cast<void>(externalOwned.release());
    static_cast<void>(internalOwned.release());
    if (previous.ownsExternal && previous.external != retained) _ZdaPv_nid_postfix(previous.external);
    if (previous.ownsInternal && previous.internal != retained &&
        (!previous.ownsExternal || previous.internal != previous.external))
        _ZdaPv_nid_postfix(previous.internal);
    return self;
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

extern "C" {
extern const void* const _ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix[];
}

namespace {

constexpr std::int64_t DefaultFilebufBufferSize = 4096;

void APS5_VABI DeleteFilebuf(void* self) {
    _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEED1Ev_nid_postfix(self);
    _ZdlPv_nid_postfix(self);
}

const LibcException::TypeRecord FilebufType{
    _ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix + 2,
    "NSt3__113basic_filebufIcNS_11char_traitsIcEEEE",
    reinterpret_cast<const LibcException::TypeRecord*>(&_ZTINSt3__115basic_streambufIcNS_11char_traitsIcEEEE_nid_postfix),
};

struct FilebufCompleteVtable {
    std::ptrdiff_t offsetToTop;
    const LibcException::TypeRecord* type;
    struct {
        void (APS5_VABI* destroy)(void*);
        void (APS5_VABI* deleteObject)(void*);
        void (APS5_VABI* imbue)(void*, const GuestLocale::LibcxxLocale*);
        void* (APS5_VABI* setbuf)(void*, char*, std::int64_t);
        GuestLibcxxFilePosition (APS5_VABI* seekoff)(void*, std::int64_t, std::uint32_t, std::uint32_t);
        GuestLibcxxFilePosition (APS5_VABI* seekpos)(void*, GuestLibcxxFilePosition, std::uint32_t);
        int (APS5_VABI* sync)(void*);
        std::int64_t (APS5_VABI* showmanyc)(void*);
        std::int64_t (APS5_VABI* xsgetn)(LibcxxStreambuf*, char*, std::int64_t);
        int (APS5_VABI* underflow)(void*);
        int (APS5_VABI* uflow)(LibcxxStreambuf*);
        int (APS5_VABI* pbackfail)(void*, int);
        std::int64_t (APS5_VABI* xsputn)(LibcxxStreambuf*, const char*, std::int64_t);
        int (APS5_VABI* overflow)(void*, int);
    } methods;
};

static_assert(offsetof(FilebufCompleteVtable, methods) == 0x10);
static_assert(offsetof(FilebufCompleteVtable, methods.setbuf) == 0x28);
static_assert(offsetof(FilebufCompleteVtable, methods.sync) == 0x40);
static_assert(offsetof(FilebufCompleteVtable, methods.underflow) == 0x58);
static_assert(offsetof(FilebufCompleteVtable, methods.overflow) == 0x78);
static_assert(sizeof(FilebufCompleteVtable) == 0x80);

constinit const FilebufCompleteVtable FilebufVtableObject{
    0,
    &FilebufType,
    {
        _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEED1Ev_nid_postfix,
        DeleteFilebuf,
        _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE5imbueERKNS_6localeE_nid_postfix,
        _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE6setbufEPcl_nid_postfix,
        _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE7seekoffExNS_8ios_base7seekdirEj_nid_postfix,
        _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE7seekposENS_4fposI11__mbstate_tEEj_nid_postfix,
        _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE4syncEv_nid_postfix,
        _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE9showmanycEv_nid_postfix,
        _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsgetnEPcl_nid_postfix,
        _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE9underflowEv_nid_postfix,
        _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE5uflowEv_nid_postfix,
        _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE9pbackfailEi_nid_postfix,
        _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsputnEPKcl_nid_postfix,
        _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE8overflowEi_nid_postfix,
    },
};

struct StreambufRollback {
    LibcxxStreambuf* base;
    ~StreambufRollback() {
        if (base != nullptr) _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEED2Ev_nid_postfix(base);
    }
};

}

extern "C" void APS5_VABI _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEEC1Ev_nid_postfix(void* self) {
    auto* const buffer = static_cast<Filebuf*>(self);
    if (buffer == nullptr)
        throw std::invalid_argument("libc++ filebuf: unwritable buffer state");
    auto* const base = reinterpret_cast<LibcxxStreambuf*>(buffer);
    {
        const GuestArena::HostWrite access(buffer, sizeof(Filebuf));
        if (!access.Open() || !GuestWritable_nid_no_patch(buffer, sizeof(Filebuf)))
            throw std::invalid_argument("libc++ filebuf: unwritable buffer state");
        _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEEC2Ev_nid_postfix(base);
    }
    StreambufRollback rollback{base};
    {
        const GuestArena::HostWrite access(buffer, sizeof(Filebuf));
        if (!access.Open() || !GuestWritable_nid_no_patch(buffer, sizeof(Filebuf)))
            throw std::invalid_argument("libc++ filebuf: unwritable buffer state");
        buffer->vtable = reinterpret_cast<const FilebufVtable*>(&FilebufVtableObject.methods);
        buffer->external = nullptr;
        buffer->externalWindow = {};
        std::fill(std::begin(buffer->smallBuffer), std::end(buffer->smallBuffer), std::byte{0});
        buffer->externalSize = 0;
        buffer->internal = nullptr;
        buffer->internalSize = 0;
        buffer->file = nullptr;
        buffer->codecvt = nullptr;
        buffer->conversion.fill(std::byte{0});
        buffer->previousConversion.fill(std::byte{0});
        buffer->openMode = 0;
        buffer->currentMode = 0;
        buffer->ownsExternal = 0;
        buffer->ownsInternal = 0;
        buffer->alwaysNoconv = 0;
    }
    const auto locale = Read(&buffer->locale);
    if (_ZNKSt3__16locale9has_facetERNS0_2idE_nid_postfix(&locale, &_ZNSt3__17codecvtIcc11__mbstate_tE2idE_nid_postfix)) {
        const auto* const facet = reinterpret_cast<const Codecvt*>(
            _ZNKSt3__16locale9use_facetERNS0_2idE_nid_postfix(&locale, &_ZNSt3__17codecvtIcc11__mbstate_tE2idE_nid_postfix));
        const bool noConversion = Callable(Read(Read(&facet->vtable)).alwaysNoconv)(facet);
        Write(&buffer->codecvt, facet);
        Write(&buffer->alwaysNoconv, static_cast<std::uint8_t>(noConversion ? 1 : 0));
    }
    _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE6setbufEPcl_nid_postfix(buffer, nullptr, DefaultFilebufBufferSize);
    rollback.base = nullptr;
}

extern "C" void APS5_VABI _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEED1Ev_nid_postfix(void* self) {
    auto* const buffer = static_cast<Filebuf*>(self);
    const auto state = Read(buffer);
    Write(&buffer->vtable, reinterpret_cast<const FilebufVtable*>(&FilebufVtableObject.methods));
    if (state.file != nullptr) {
        try {
            static_cast<void>(_ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE4syncEv_nid_postfix(buffer));
        } catch (...) {
        }
        try {
            FileStream* const currentFile = Read(&buffer->file);
            if (currentFile != nullptr) {
                Write(&buffer->file, static_cast<FileStream*>(nullptr));
                static_cast<void>(fclose_nid_postfix(currentFile));
            }
        } catch (...) {
        }
    }
    const auto afterClose = Read(buffer);
    {
        const GuestArena::HostWrite access(buffer, sizeof(Filebuf));
        if (!access.Open() || !GuestWritable_nid_no_patch(buffer, sizeof(Filebuf)))
            throw std::invalid_argument("libc++ filebuf: unwritable buffer state");
        buffer->external = nullptr;
        buffer->externalWindow = {};
        buffer->externalSize = 0;
        buffer->internal = nullptr;
        buffer->internalSize = 0;
        buffer->ownsExternal = 0;
        buffer->ownsInternal = 0;
    }
    if (afterClose.ownsExternal && afterClose.external != nullptr)
        _ZdaPv_nid_postfix(afterClose.external);
    if (afterClose.ownsInternal && afterClose.internal != nullptr &&
        (!afterClose.ownsExternal || afterClose.internal != afterClose.external))
        _ZdaPv_nid_postfix(afterClose.internal);
    {
        const GuestArena::HostWrite access(buffer, sizeof(LibcxxStreambuf));
        if (!access.Open() || !GuestWritable_nid_no_patch(buffer, sizeof(LibcxxStreambuf)))
            throw std::invalid_argument("libc++ filebuf: unwritable buffer state");
        _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEED2Ev_nid_postfix(reinterpret_cast<LibcxxStreambuf*>(buffer));
    }
}
