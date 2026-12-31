#include "tests/AppArchiveFixture.hpp"
#include "prx/libSceFreeTypeOt/include/Memory.hpp"
#include "prx/libSceFreeTypeOt/include/System.hpp"
#include "tests/LongHostDirectory.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <ios>
#include <limits>
#ifdef _WIN32
#include <process.h>
#endif
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

using FreeType::GuestMemoryRec;
using FreeType::GuestStreamOpenArgs;
using FreeType::GuestRaccessLibrary;
using FreeType::GuestStreamRec;

constexpr int CannotOpenResource = 0x01;
constexpr int UnknownFileFormat = 0x02;
constexpr int InvalidArgument = 0x06;
constexpr int InvalidLibraryHandle = 0x21;
constexpr int InvalidStreamHandle = 0x28;
constexpr int OutOfMemory = 0x40;
constexpr int CannotOpenStream = 0x51;
constexpr int InvalidStreamOperation = 0x55;

struct Recorder {
    GuestMemoryRec memory{};
    int allocs = 0;
    int frees = 0;
    int failAfter = -1;
};

void* APS5_VABI RecordAlloc(GuestMemoryRec* memory, std::int64_t size) {
    auto* recorder = static_cast<Recorder*>(memory->user);
    if (recorder->failAfter == 0) return nullptr;
    if (recorder->failAfter > 0) --recorder->failAfter;
    ++recorder->allocs;
    return std::malloc(static_cast<std::size_t>(size));
}

void APS5_VABI RecordFree(GuestMemoryRec* memory, void* block) {
    ++static_cast<Recorder*>(memory->user)->frees;
    std::free(block);
}

void* APS5_VABI RecordRealloc(GuestMemoryRec*, std::int64_t, std::int64_t size, void* block) {
    return std::realloc(block, static_cast<std::size_t>(size));
}

struct Library {
    Recorder recorder;
    GuestRaccessLibrary library{};

    Library() {
        recorder.memory = {&recorder, RecordAlloc, RecordFree, RecordRealloc};
        library.memory = &recorder.memory;
    }
};

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "FreeType Ot system: %s\n", message);
    std::exit(1);
}

template <class Call>
bool Throws(Call call) {
    try {
        call();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

void Write(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

void Put16(std::vector<std::uint8_t>& bytes, std::size_t at, std::uint32_t value) {
    bytes[at] = static_cast<std::uint8_t>(value >> 8);
    bytes[at + 1] = static_cast<std::uint8_t>(value);
}

void Put32(std::vector<std::uint8_t>& bytes, std::size_t at, std::uint32_t value) {
    Put16(bytes, at, value >> 16);
    Put16(bytes, at + 2, value);
}

std::vector<std::uint8_t> AppleHeader(std::uint32_t magic, std::uint32_t forkOffset, bool withFork = true) {
    std::vector<std::uint8_t> bytes(26 + 3 * 12 + 16, 0xA5);
    Put32(bytes, 0, magic);
    Put32(bytes, 4, 0x00020000);
    Put16(bytes, 24, 3);
    const std::uint32_t ids[3] = {9, withFork ? 2u : 3u, 1};
    for (std::size_t index = 0; index < 3; ++index) {
        Put32(bytes, 26 + index * 12, ids[index]);
        Put32(bytes, 30 + index * 12, ids[index] == 2 ? forkOffset : 0x1000 + static_cast<std::uint32_t>(index));
        Put32(bytes, 34 + index * 12, 0x20);
    }
    return bytes;
}

std::vector<std::uint8_t> Pattern(std::size_t size) {
    std::vector<std::uint8_t> bytes(size);
    for (std::size_t index = 0; index < size; ++index) bytes[index] = static_cast<std::uint8_t>(index * 7 + 3);
    return bytes;
}

void OpenFile() {
    const auto bytes = Pattern(300);
    Write("app0/data.bin", bytes);
    Write("app0/empty.bin", {});

    Require(FT_Stream_Open_nid_postfix(nullptr, "/app0/data.bin") == InvalidStreamHandle, "a null stream is Invalid_Stream_Handle");

    GuestStreamRec stream{};
    std::memset(&stream, 0x5A, sizeof(stream));
    const char* missing = "/app0/missing.bin";
    Require(FT_Stream_Open_nid_postfix(&stream, missing) == CannotOpenResource, "a missing file is Cannot_Open_Resource");
    Require(stream.pathname == missing && !stream.descriptor && !stream.base && stream.pos == 0 && !stream.read && !stream.close,
            "a failed open still resets the stream and records the path");

    std::memset(&stream, 0x5A, sizeof(stream));
    Require(FT_Stream_Open_nid_postfix(&stream, "/app0/empty.bin") == CannotOpenStream, "an empty file is Cannot_Open_Stream");
    Require(stream.size == 0 && !stream.descriptor && !stream.read && !stream.close, "an empty file is closed again");

    Require(Throws([] {
        GuestStreamRec unnamed{};
        FT_Stream_Open_nid_postfix(&unnamed, nullptr);
    }), "a null path throws");

    const char* path = "/app0/data.bin";
    Library owner;
    std::memset(&stream, 0x5A, sizeof(stream));
    auto* memory = &owner.recorder.memory;
    stream.memory = memory;
    Require(FT_Stream_Open_nid_postfix(&stream, path) == 0, "a regular file opens");
    Require(stream.size == 300 && stream.pos == 0 && !stream.base && stream.descriptor && stream.read && stream.close && stream.pathname == path,
            "an opened file is a callback stream at position 0");
    Require(stream.memory == memory, "the memory field is left to the caller");

    std::uint8_t buffer[16]{};
    Require(stream.read(&stream, 301, nullptr, 0) == 1 && stream.read(&stream, 300, nullptr, 0) == 0, "a seek past the end fails and a seek to the end succeeds");
    Require(FT_Stream_Seek_nid_postfix(&stream, 301) == InvalidStreamOperation && FT_Stream_Seek_nid_postfix(&stream, 300) == 0, "FT_Stream_Seek uses the file callback");
    Require(FT_Stream_ReadAt_nid_postfix(&stream, 290, buffer, 10) == 0 && std::memcmp(buffer, bytes.data() + 290, 10) == 0 && stream.pos == 300,
            "FT_Stream_ReadAt reads the file tail");
    Require(FT_Stream_ReadAt_nid_postfix(&stream, 295, buffer, 10) == InvalidStreamOperation && stream.pos == 300, "a short read is Invalid_Stream_Operation");
    Require(FT_Stream_Seek_nid_postfix(&stream, 4) == 0, "a seek back succeeds");
    int error = -1;
    const std::uint64_t value = FT_Stream_ReadULong_nid_postfix(&stream, &error);
    Require(error == 0 && value == (std::uint64_t{bytes[4]} << 24 | bytes[5] << 16 | bytes[6] << 8 | bytes[7]) && stream.pos == 8,
            "FT_Stream_ReadULong reads big-endian file bytes");
    Require(FT_Stream_EnterFrame_nid_postfix(&stream, 8) == 0, "a file frame is entered");
    Require(FT_Stream_GetUShort_nid_postfix(&stream) == (bytes[8] << 8 | bytes[9]), "a frame is read from the file");
    FT_Stream_ExitFrame_nid_postfix(&stream);
    Require(FT_Stream_TryRead_nid_postfix(&stream, buffer, 16) == 16 && std::memcmp(buffer, bytes.data() + 16, 16) == 0, "FT_Stream_TryRead continues after the frame");

    Require(owner.recorder.allocs == 1 && owner.recorder.frees == 1, "a file frame is allocated from the stream memory");
    FT_Stream_Close_nid_postfix(&stream);
    Require(!stream.descriptor && stream.size == 0 && !stream.base && stream.memory == memory, "closing releases the file and clears the size");
}

void OpenLongHostPath() {
    const auto bytes = Pattern(300);
    LongHostDirectory directory(std::filesystem::current_path() / "app0");
    Write(directory.File("data.bin"), bytes);
    const std::string path = directory.GuestFile("/app0", "data.bin");
    Library owner;
    GuestStreamRec stream{};
    stream.memory = &owner.recorder.memory;
    Require(FT_Stream_Open_nid_postfix(&stream, path.c_str()) == 0 && stream.size == 300, "a file under a long host path opens");
    std::uint8_t buffer[16]{};
    Require(FT_Stream_ReadAt_nid_postfix(&stream, 284, buffer, 16) == 0 && std::memcmp(buffer, bytes.data() + 284, 16) == 0,
            "a file under a long host path is read");
    FT_Stream_Close_nid_postfix(&stream);
}

std::uint64_t APS5_VABI CountEmptyRead(GuestStreamRec*, std::uint64_t, std::uint8_t*, std::uint64_t count) {
    return count ? count : 1;
}

void HugeOffsets() {
    const auto bytes = Pattern(300);
    Library owner;
    GuestStreamRec stream{};
    stream.memory = &owner.recorder.memory;
    Require(FT_Stream_Open_nid_postfix(&stream, "/app0/data.bin") == 0, "the huge offset file opens");
    constexpr auto limit = static_cast<std::uint64_t>(std::numeric_limits<std::streamoff>::max());
    constexpr auto top = std::numeric_limits<std::uint64_t>::max();

    for (const std::uint64_t size : {std::uint64_t{300}, top}) {
        for (const std::uint64_t offset : {limit + 1, top}) {
            for (const std::uint64_t pos : {std::uint64_t{0}, offset}) {
                stream.size = size;
                stream.pos = pos;
                std::uint8_t buffer[4]{0x5A, 0x5A, 0x5A, 0x5A};
                Require(stream.read(&stream, offset, buffer, 4) == 0, "a read beyond the offset limit returns no bytes");
                Require(buffer[0] == 0x5A && buffer[3] == 0x5A, "a read beyond the offset limit leaves the buffer");
                const std::uint64_t seek = offset > size || offset != pos;
                Require(stream.read(&stream, offset, nullptr, 0) == seek, "a seek beyond the offset limit fails unless the stream is already there");
                Require(stream.pos == pos && stream.size == size, "a failed callback leaves the stream record");
            }
        }
    }

    stream.size = top;
    stream.pos = 8;
    std::uint8_t buffer[4]{};
    Require(stream.read(&stream, limit, nullptr, 0) == 0, "a seek to the offset limit succeeds within the size");
    Require(stream.read(&stream, limit, buffer, 4) == 0, "a read at the offset limit is past the file end");
    Require(FT_Stream_Seek_nid_postfix(&stream, limit + 1) == InvalidStreamOperation && stream.pos == 8,
            "FT_Stream_Seek reports the failed seek and keeps the position");
    Require(FT_Stream_ReadAt_nid_postfix(&stream, limit + 1, buffer, 4) == InvalidStreamOperation && stream.pos == limit + 1,
            "FT_Stream_ReadAt reports the failed read and moves to the offset plus the bytes read");
    Require(FT_Stream_Read_nid_postfix(&stream, buffer, 4) == InvalidStreamOperation && stream.pos == limit + 1, "a sequential read stays at the failed offset");
    Require(FT_Stream_Seek_nid_postfix(&stream, 8) == 0 && FT_Stream_Read_nid_postfix(&stream, buffer, 4) == 0 &&
                std::memcmp(buffer, bytes.data() + 8, 4) == 0 && stream.pos == 12,
            "a seek back resumes sequential reads");
    stream.pos = 8;
    for (std::uint8_t* target : {static_cast<std::uint8_t*>(nullptr), buffer}) {
        Require(FT_Stream_ReadAt_nid_postfix(&stream, limit + 1, target, 0) == InvalidStreamOperation && stream.pos == 8,
                "an empty FT_Stream_ReadAt reports the failed seek and keeps the position");
    }
    Require(FT_Stream_ReadAt_nid_postfix(&stream, 16, buffer, 0) == 0 && stream.pos == 16, "an empty FT_Stream_ReadAt moves to an ordinary offset");
    stream.pos = limit + 1;
    Require(FT_Stream_ReadAt_nid_postfix(&stream, limit + 1, buffer, 0) == 0 && stream.pos == limit + 1, "an empty FT_Stream_ReadAt at the position stays there");
    Require(FT_Stream_TryRead_nid_postfix(&stream, buffer, 0) == 0 && stream.pos == limit + 1, "an empty FT_Stream_TryRead keeps the position");
    Require(FT_Stream_EnterFrame_nid_postfix(&stream, 0) == 0 && stream.pos == limit + 1, "an empty frame keeps the position");
    FT_Stream_ExitFrame_nid_postfix(&stream);
    Require(FT_Stream_TryRead_nid_postfix(&stream, buffer, 4) == 0 && stream.pos == limit + 1, "FT_Stream_TryRead reads nothing");
    int error = 0;
    Require(FT_Stream_ReadChar_nid_postfix(&stream, &error) == 0 && error == InvalidStreamOperation, "FT_Stream_ReadChar reports the failed read");
    error = 0;
    Require(FT_Stream_ReadULong_nid_postfix(&stream, &error) == 0 && error == InvalidStreamOperation, "FT_Stream_ReadULong reports the failed read");
    Require(FT_Stream_EnterFrame_nid_postfix(&stream, 4) == InvalidStreamOperation && !stream.base && !stream.cursor && !stream.limit,
            "FT_Stream_EnterFrame reports the failed read");
    Require(owner.recorder.allocs == 1 && owner.recorder.frees == 1, "a failed frame is released");

    GuestStreamRec custom{};
    custom.size = top;
    custom.read = CountEmptyRead;
    Require(FT_Stream_ReadAt_nid_postfix(&custom, limit + 1, buffer, 0) == 0 && custom.pos == limit + 2, "a guest callback result is added to the position");

    stream.size = 300;
    Require(FT_Stream_ReadAt_nid_postfix(&stream, 16, buffer, 4) == 0 && std::memcmp(buffer, bytes.data() + 16, 4) == 0 && stream.pos == 20,
            "a normal read still works after a failed one");
    Require(FT_Stream_Read_nid_postfix(&stream, buffer, 4) == 0 && std::memcmp(buffer, bytes.data() + 20, 4) == 0, "a sequential read continues");
    FT_Stream_Close_nid_postfix(&stream);
}

void NewStream() {
    Library owner;
    GuestStreamOpenArgs args{};
    GuestStreamRec* stream = reinterpret_cast<GuestStreamRec*>(&args);

    Require(Throws([&] { FT_Stream_New_nid_postfix(&owner.library, &args, nullptr); }), "a null result pointer throws");
    Require(FT_Stream_New_nid_postfix(nullptr, &args, &stream) == InvalidLibraryHandle && !stream, "a null library is Invalid_Library_Handle");
    stream = reinterpret_cast<GuestStreamRec*>(&args);
    Require(FT_Stream_New_nid_postfix(&owner.library, nullptr, &stream) == InvalidArgument && !stream, "null arguments are Invalid_Argument");
    Require(FT_Stream_New_nid_postfix(&owner.library, &args, &stream) == InvalidArgument && !stream, "no source flag is Invalid_Argument");
    Require(owner.recorder.allocs == 1 && owner.recorder.frees == 1, "a rejected source frees its record");

    args.flags = 0x2;
    Require(FT_Stream_New_nid_postfix(&owner.library, &args, &stream) == InvalidArgument && !stream, "a stream flag without a stream is Invalid_Argument");

    const auto bytes = Pattern(32);
    args.flags = 0x1 | 0x4;
    args.memoryBase = bytes.data();
    args.memorySize = 32;
    args.pathname = const_cast<char*>("/app0/data.bin");
    Require(FT_Stream_New_nid_postfix(&owner.library, &args, &stream) == 0 && stream, "a memory source opens");
    Require(stream->base == bytes.data() && stream->size == 32 && !stream->read && !stream->pathname && stream->memory == &owner.recorder.memory,
            "the memory flag wins over the path flag");
    FT_Stream_Free_nid_postfix(stream, 0);
    Require(owner.recorder.allocs == owner.recorder.frees, "a memory stream is freed");

    args.flags = 0x4;
    Require(FT_Stream_New_nid_postfix(&owner.library, &args, &stream) == 0 && stream, "a path source opens");
    Require(stream->size == 300 && stream->read && stream->pathname == args.pathname && stream->memory == &owner.recorder.memory, "a path source is a file stream");
    std::uint8_t first[4]{};
    Require(FT_Stream_Read_nid_postfix(stream, first, 4) == 0 && first[0] == 3 && first[3] == 24, "the file stream reads the file");
    FT_Stream_Free_nid_postfix(stream, 0);
    Require(owner.recorder.allocs == owner.recorder.frees, "a file stream is closed and freed");

    args.pathname = const_cast<char*>("/app0/missing.bin");
    stream = reinterpret_cast<GuestStreamRec*>(&args);
    Require(FT_Stream_New_nid_postfix(&owner.library, &args, &stream) == CannotOpenResource && !stream, "a missing path fails");
    Require(owner.recorder.allocs == owner.recorder.frees, "a failed path frees its record");

    Recorder other;
    other.memory = {&other, RecordAlloc, RecordFree, RecordRealloc};
    GuestStreamRec external{};
    external.memory = &other.memory;
    args.flags = 0x2;
    args.stream = &external;
    Require(FT_Stream_New_nid_postfix(&owner.library, &args, &stream) == 0 && stream == &external, "a stream source returns the caller's stream");
    Require(external.memory == &owner.recorder.memory, "the caller's stream takes the library memory");
    Require(owner.recorder.allocs == owner.recorder.frees, "the unused record is freed");

    owner.recorder.failAfter = 0;
    args.flags = 0x1;
    stream = reinterpret_cast<GuestStreamRec*>(&args);
    Require(FT_Stream_New_nid_postfix(&owner.library, &args, &stream) == OutOfMemory && !stream, "a failed record allocation is Out_Of_Memory");
}

struct Guess {
    char* names[9];
    std::int64_t offsets[9];
    std::int32_t errors[9];

    Guess() {
        for (int index = 0; index < 9; ++index) {
            names[index] = reinterpret_cast<char*>(1);
            offsets[index] = -7;
            errors[index] = -1;
        }
    }
};

bool Named(const char* name, const char* expected) {
    return name && std::strcmp(name, expected) == 0;
}

void GuessForks() {
    Write("app0/fonts/font.dfont", AppleHeader(0x00051600, 0x52));
    Write("app0/fonts/._font.dfont", AppleHeader(0x00051607, 0x1234));
    Write("app0/fonts/%font.dfont", AppleHeader(0x00051607, 0x80000000u));
    Write("app0/fonts/.AppleDouble/font.dfont", AppleHeader(0x00051607, 0x99, false));

    Library owner;
    GuestStreamRec stream{};
    Require(FT_Stream_Open_nid_postfix(&stream, "/app0/fonts/font.dfont") == 0, "the base file opens");
    FT_Stream_Seek_nid_postfix(&stream, 20);
    char base[] = "/app0/fonts/font.dfont";
    Guess guess;
    FT_Raccess_Guess_nid_postfix(&owner.library, &stream, base, guess.names, guess.offsets, guess.errors);
    Require(guess.errors[0] == UnknownFileFormat && !guess.names[0] && guess.offsets[0] == -7, "AppleDouble rejects an AppleSingle magic");
    Require(guess.errors[1] == 0 && !guess.names[1] && guess.offsets[1] == 0x52, "AppleSingle finds the fork entry after a rewind");
    Require(guess.errors[2] == 0 && Named(guess.names[2], "/app0/fonts/._font.dfont") && guess.offsets[2] == 0x1234, "the darwin export file is read");
    Require(guess.errors[3] == 0 && Named(guess.names[3], "/app0/fonts/font.dfont/..namedfork/rsrc") && guess.offsets[3] == 0, "the darwin named fork is appended");
    Require(guess.errors[4] == 0 && Named(guess.names[4], "/app0/fonts/font.dfont/rsrc") && guess.offsets[4] == 0, "the HFS+ fork is appended");
    Require(guess.errors[5] == 0 && Named(guess.names[5], "/app0/fonts/resource.frk/font.dfont") && guess.offsets[5] == 0, "the vfat name is inserted");
    Require(guess.errors[6] == 0 && Named(guess.names[6], "/app0/fonts/.resource/font.dfont") && guess.offsets[6] == 0, "the CAP name is inserted");
    Require(guess.errors[7] == 0 && Named(guess.names[7], "/app0/fonts/%font.dfont") && guess.offsets[7] == 0x80000000ll, "the double file offset is unsigned");
    Require(guess.errors[8] == UnknownFileFormat && !guess.names[8] && guess.offsets[8] == -7, "a double file without a fork entry fails");
    for (int index = 0; index < 9; ++index) ft_mem_free_nid_postfix(&owner.recorder.memory, guess.names[index]);
    Require(owner.recorder.allocs == owner.recorder.frees, "rejected names and probe streams are freed");

    Guess noStream;
    char plain[] = "font.dfont";
    FT_Raccess_Guess_nid_postfix(&owner.library, nullptr, plain, noStream.names, noStream.offsets, noStream.errors);
    Require(noStream.errors[0] == CannotOpenStream && noStream.errors[1] == CannotOpenStream && !noStream.names[0] && !noStream.names[1],
            "the Apple rules need a stream");
    Require(noStream.errors[2] == CannotOpenResource && noStream.errors[7] == CannotOpenResource && noStream.errors[8] == CannotOpenResource,
            "missing double files are Cannot_Open_Resource");
    Require(Named(noStream.names[3], "font.dfont/..namedfork/rsrc") && Named(noStream.names[5], "resource.frk/font.dfont") &&
                Named(noStream.names[6], ".resource/font.dfont"),
            "a name without a directory gets the insertion first");
    for (int index = 0; index < 9; ++index) ft_mem_free_nid_postfix(&owner.recorder.memory, noStream.names[index]);

    std::vector<std::uint8_t> truncated = AppleHeader(0x00051600, 0x52);
    truncated.resize(30);
    std::vector<std::uint8_t> empty = AppleHeader(0x00051600, 0x52);
    Put16(empty, 24, 0);
    for (const auto& [bytes, expected] : {std::pair{truncated, InvalidStreamOperation}, std::pair{empty, UnknownFileFormat}}) {
        GuestStreamRec memoryStream{};
        FT_Stream_OpenMemory_nid_postfix(&memoryStream, bytes.data(), bytes.size());
        Guess result;
        FT_Raccess_Guess_nid_postfix(&owner.library, &memoryStream, plain, result.names, result.offsets, result.errors);
        Require(result.errors[1] == expected && result.offsets[1] == -7, "a cut or empty entry list fails");
        for (int index = 0; index < 9; ++index) ft_mem_free_nid_postfix(&owner.recorder.memory, result.names[index]);
    }

    owner.recorder.failAfter = 0;
    Guess starved;
    FT_Raccess_Guess_nid_postfix(&owner.library, &stream, base, starved.names, starved.offsets, starved.errors);
    for (int index = 2; index < 9; ++index) Require(starved.errors[index] == OutOfMemory && !starved.names[index], "a failed name allocation is Out_Of_Memory");
    owner.recorder.failAfter = -1;

    Require(Throws([&] {
        Guess unnamed;
        FT_Raccess_Guess_nid_postfix(&owner.library, &stream, nullptr, unnamed.names, unnamed.offsets, unnamed.errors);
    }), "a null base name throws");
    Require(Throws([&] {
        Guess orphan;
        FT_Raccess_Guess_nid_postfix(nullptr, &stream, base, orphan.names, orphan.offsets, orphan.errors);
    }), "a null library throws");
    FT_Stream_Close_nid_postfix(&stream);
}

template <class Call>
bool RejectsKeepingErrno(Call call) {
    errno = 71;
    try {
        call();
    } catch (const std::exception&) {
        return errno == 71;
    }
    return false;
}

std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    const long size = sysconf(_SC_PAGESIZE);
    return size > 0 ? static_cast<std::size_t>(size) : 4096;
#endif
}

char* MapPages(std::size_t bytes) {
#ifdef _WIN32
    void* pages = VirtualAlloc(nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Require(pages != nullptr, "pages are mapped");
#else
    void* pages = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(pages != MAP_FAILED, "pages are mapped");
#endif
    return static_cast<char*>(pages);
}

void Protect(char* page, std::size_t bytes, bool readable) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(page, bytes, readable ? PAGE_READONLY : PAGE_NOACCESS, &previous) != 0, "a page is protected");
#else
    Require(mprotect(page, bytes, readable ? PROT_READ : PROT_NONE) == 0, "a page is protected");
#endif
}

void UnmapPages(char* pages, std::size_t bytes) {
#ifdef _WIN32
    (void)bytes;
    VirtualFree(pages, 0, MEM_RELEASE);
#else
    munmap(pages, bytes);
#endif
}

void GuestPointers() {
    const auto bytes = Pattern(10000);
    Write("app0/large.bin", bytes);
    const std::size_t pageSize = PageSize();
    char* pages = MapPages(3 * pageSize);
    char* readOnly = pages + pageSize;
    char* guard = pages + 2 * pageSize;
    constexpr char name[] = "/app0/large.bin";
    char* path = guard - sizeof(name);
    std::memcpy(path, name, sizeof(name));
    std::memset(readOnly, 0x5A, 2 * sizeof(GuestStreamRec));
    auto* readOnlyStream = reinterpret_cast<GuestStreamRec*>(readOnly);
    auto* readOnlyResult = reinterpret_cast<GuestStreamRec**>(readOnly + sizeof(GuestStreamRec));
    Protect(readOnly, pageSize, true);
    Protect(guard, pageSize, false);
    auto* unmappedStream = reinterpret_cast<GuestStreamRec*>(std::uintptr_t{0x10});
    const auto* unmappedText = reinterpret_cast<const char*>(std::uintptr_t{0x10});
    auto* unmappedBuffer = reinterpret_cast<std::uint8_t*>(std::uintptr_t{0x10});

    Require(RejectsKeepingErrno([&] { FT_Stream_Open_nid_postfix(unmappedStream, "/app0/large.bin"); }), "an unmapped stream is refused");
    Require(RejectsKeepingErrno([&] { FT_Stream_Open_nid_postfix(readOnlyStream, "/app0/large.bin"); }), "a read-only stream is refused");
    Require(static_cast<unsigned char>(readOnly[0]) == 0x5A, "a read-only stream is untouched");
    GuestStreamRec stream{};
    Require(RejectsKeepingErrno([&] { FT_Stream_Open_nid_postfix(&stream, unmappedText); }), "an unmapped path is refused");
    Require(!stream.descriptor && !stream.read && stream.pathname == unmappedText, "an unmapped path opens nothing");

    Require(FT_Stream_Open_nid_postfix(&stream, path) == 0 && stream.size == bytes.size() && stream.pathname == path,
            "a path that ends at a page end opens");
    std::vector<std::uint8_t> buffer(bytes.size());
    Require(stream.read(&stream, 0, buffer.data(), buffer.size()) == bytes.size() && buffer == bytes, "a read of several pages copies every byte");
    std::uint8_t* last = reinterpret_cast<std::uint8_t*>(readOnly) - 10;
    Require(stream.read(&stream, bytes.size() - 10, last, 100) == 10 && std::memcmp(last, bytes.data() + bytes.size() - 10, 10) == 0,
            "a read is written only as far as the file goes");
    Require(RejectsKeepingErrno([&] { stream.read(&stream, 16, unmappedBuffer, 4); }), "a read into an unmapped buffer is refused");
    Require(RejectsKeepingErrno([&] { stream.read(&stream, 16, reinterpret_cast<std::uint8_t*>(readOnly), 4); }), "a read into a read-only buffer is refused");
    Require(static_cast<unsigned char>(readOnly[0]) == 0x5A, "a read-only buffer is untouched");
    Require(RejectsKeepingErrno([&] { stream.read(unmappedStream, 0, buffer.data(), 4); }), "a read of an unmapped stream is refused");
    Require(RejectsKeepingErrno([&] { stream.close(unmappedStream); }), "a close of an unmapped stream is refused");
    stream.close(&stream);
    Require(!stream.descriptor && stream.size == 0 && !stream.base, "the stream closes");

    Library owner;
    GuestStreamOpenArgs args{};
    args.flags = 0x4;
    args.pathname = path;
    GuestStreamRec* opened = nullptr;
    Require(RejectsKeepingErrno([&] { FT_Stream_New_nid_postfix(&owner.library, &args, reinterpret_cast<GuestStreamRec**>(std::uintptr_t{0x10})); }),
            "an unmapped result pointer is refused");
    Require(RejectsKeepingErrno([&] { FT_Stream_New_nid_postfix(&owner.library, &args, readOnlyResult); }), "a read-only result pointer is refused");
    Require(RejectsKeepingErrno([&] { FT_Stream_New_nid_postfix(reinterpret_cast<GuestRaccessLibrary*>(std::uintptr_t{0x10}), &args, &opened); }),
            "an unmapped library is refused");
    Require(RejectsKeepingErrno([&] { FT_Stream_New_nid_postfix(&owner.library, reinterpret_cast<const GuestStreamOpenArgs*>(std::uintptr_t{0x10}), &opened); }),
            "unmapped arguments are refused");
    Require(owner.recorder.allocs == 0 && !opened, "refused pointers allocate nothing");
    Require(FT_Stream_New_nid_postfix(&owner.library, &args, &opened) == 0 && opened && opened->pathname == path && opened->size == bytes.size(),
            "a new stream opens a path that ends at a page end");
    FT_Stream_Close_nid_postfix(opened);
    ft_mem_free_nid_postfix(&owner.recorder.memory, opened);
    Require(owner.recorder.allocs == owner.recorder.frees, "the new stream is released");
    UnmapPages(pages, 3 * pageSize);
}

}

int main([[maybe_unused]] int argc, [[maybe_unused]] char** argv) {
    const auto previous = std::filesystem::current_path();
#ifdef _WIN32
    if (argc == 1) {
        const auto executable = std::filesystem::absolute(argv[0]);
        const auto directory = AppArchiveFixture::EnterFreshRoot("GuestFreeTypeOtSystem");
        const wchar_t* arguments[] = {L"GuestFreeTypeOtSystem", L"--archive", nullptr};
        const auto status = _wspawnv(_P_WAIT, executable.c_str(), arguments);
        std::filesystem::current_path(previous);
        std::filesystem::remove_all(directory);
        return status == 0 ? 0 : 1;
    }
    if (argc != 2 || std::strcmp(argv[1], "--archive") != 0) return 2;
    const auto root = previous / "fixture";
    if (!std::filesystem::create_directory(root)) return 2;
    std::filesystem::create_directory(root / "app0");
    std::filesystem::current_path(root);
#else
    const auto root = AppArchiveFixture::EnterFreshRoot("GuestFreeTypeOtSystem");
#endif
    const auto bytes = Pattern(9000);
    AppArchiveFixture::WriteArchive(root / "app0.zar", {
        {"fonts/packed.bin", {bytes.begin(), bytes.end()}},
        {"fonts/empty.bin", {}},
        {"data.bin", {'x'}},
    });
    GuestStreamRec packed{};
    Require(FT_Stream_Open_nid_postfix(&packed, "/app0/fonts/packed.bin") == 0 && packed.size == bytes.size(), "an archived file opens");
    std::vector<std::uint8_t> buffer(5000);
    Require(FT_Stream_ReadAt_nid_postfix(&packed, 3000, buffer.data(), buffer.size()) == 0 &&
            std::memcmp(buffer.data(), bytes.data() + 3000, buffer.size()) == 0, "an archived read spans multiple chunks");
    Require(FT_Stream_TryRead_nid_postfix(&packed, buffer.data(), buffer.size()) == 1000 &&
            std::memcmp(buffer.data(), bytes.data() + 8000, 1000) == 0, "the archived read stops at EOF");
    Require(FT_Stream_Seek_nid_postfix(&packed, 9001) == InvalidStreamOperation, "archived seeks reject offsets past EOF");
    Require(FT_Stream_ReadAt_nid_postfix(&packed, 1, buffer.data(), 16) == 0 &&
            std::memcmp(buffer.data(), bytes.data() + 1, 16) == 0, "a backward archived read succeeds");
    FT_Stream_Close_nid_postfix(&packed);
    Require(!packed.descriptor && !packed.size, "archive close releases the stream");
    Require(FT_Stream_Open_nid_postfix(&packed, "/app0/fonts/empty.bin") == CannotOpenStream, "an empty archived file is rejected");
    Library owner;
    GuestStreamOpenArgs args{};
    args.flags = 0x4;
    args.pathname = const_cast<char*>("/app0/fonts/packed.bin");
    GuestStreamRec* opened = nullptr;
    Require(FT_Stream_New_nid_postfix(&owner.library, &args, &opened) == 0 && opened && opened->size == bytes.size(), "a pathname stream opens an archive entry");
    FT_Stream_Close_nid_postfix(opened);
    ft_mem_free_nid_postfix(&owner.recorder.memory, opened);
    Require(owner.recorder.allocs == owner.recorder.frees, "the archived pathname stream is released");

    OpenFile();
    OpenLongHostPath();
    HugeOffsets();
    NewStream();
    GuessForks();
    GuestPointers();
#ifndef _WIN32
    std::filesystem::current_path(previous);
    std::filesystem::remove_all(root);
#endif
    std::puts("Guest FreeType Ot system tests passed");
    return 0;
}
