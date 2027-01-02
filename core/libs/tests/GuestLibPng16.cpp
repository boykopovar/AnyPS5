#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libpng16/libpng16.hpp"
#include "tests/GuardedBuffer.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#ifndef PNGCBAPI
#define PNGCBAPI APS5_VABI
#endif
#if defined(_WIN32) && !defined(PNGCBAPI)
#define PNGCBAPI APS5_VABI
#endif
#include <png.h>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr png_uint_32 Width = 5;
constexpr png_uint_32 Height = 4;
constexpr std::size_t GuestJumpWords = 12;
using Image = std::array<std::array<png_byte, Width * 3>, Height>;

struct Stream {
    std::vector<png_byte> bytes;
    std::size_t offset = 0;
    int flushes = 0;
};

struct WarningLog {
    png_structp lastPng = nullptr;
    void* lastErrorPtr = nullptr;
    std::vector<std::string> messages;
};

struct BenignTrace {
    int warnings = 0;
    int errors = 0;
    std::string lastWarning;
    std::string lastError;
    std::vector<std::string> events;
};

int errors = 0;
int allocations = 0;
bool failRelease = false;
bool abandonAllocation = false;
std::string lastError;
void* lastErrorPtr = nullptr;
std::array<std::uint64_t, GuestJumpWords> abandoned{};

void Require(bool condition, const char* what) {
    if (!condition) {
        std::fprintf(stderr, "failed: %s\n", what);
        std::exit(1);
    }
}

template<typename TCall>
void RequireGuestFault(TCall call, const char* name, const char* message) {
    *__error_nid_postfix() = 71;
    try {
        call();
    } catch (const GuestFaultError& error) {
        const std::string text = error.what();
        Require(text.starts_with(name) && text.find("faults on") != std::string::npos && *__error_nid_postfix() == 71, message);
        return;
    }
    Require(false, message);
}

void APS5_VABI RecordWarning(png_structp png, png_const_charp message) {
    auto* log = static_cast<WarningLog*>(png_get_error_ptr_nid_postfix(png));
    log->lastPng = png;
    log->lastErrorPtr = log;
    log->messages.emplace_back(message != nullptr ? message : "");
}

int APS5_VABI ReadUserChunk(png_structp png, png_unknown_chunkp chunk) {
    if (std::memcmp(chunk->name, "teSt", 4) == 0) {
        png_chunk_warning_nid_postfix(png, "chunk payload");
        return 1;
    }
    return 0;
}

void APS5_VABI WriteBytes(png_structp png, png_bytep data, std::size_t size) {
    auto* stream = static_cast<Stream*>(png_get_io_ptr_nid_postfix(png));
    stream->bytes.insert(stream->bytes.end(), data, data + size);
}

void APS5_VABI FlushBytes(png_structp png) {
    ++static_cast<Stream*>(png_get_io_ptr_nid_postfix(png))->flushes;
}

void APS5_VABI ReadBytes(png_structp png, png_bytep data, std::size_t size) {
    auto* stream = static_cast<Stream*>(png_get_io_ptr_nid_postfix(png));
    if (size > stream->bytes.size() - stream->offset) png_error_nid_postfix(png, "short input");
    std::memcpy(data, stream->bytes.data() + stream->offset, size);
    stream->offset += size;
}

void APS5_VABI OnError(png_structp png, png_const_charp message) {
    ++errors;
    lastError = message ? message : "";
    lastErrorPtr = png_get_error_ptr_nid_postfix(png);
    png_longjmp_nid_postfix(png, 7);
}

void APS5_VABI OnWarning(png_structp, png_const_charp) {}

void APS5_VABI OnBenignWarning(png_structp png, png_const_charp message) {
    auto* trace = static_cast<BenignTrace*>(png_get_error_ptr_nid_postfix(png));
    ++trace->warnings;
    trace->lastWarning = message != nullptr ? message : "";
    trace->events.push_back("warn:" + trace->lastWarning);
}

void APS5_VABI OnBenignError(png_structp png, png_const_charp message) {
    auto* trace = static_cast<BenignTrace*>(png_get_error_ptr_nid_postfix(png));
    ++trace->errors;
    trace->lastError = message != nullptr ? message : "";
    trace->events.push_back("err:" + trace->lastError);
    png_longjmp_nid_postfix(png, 11);
}

void APS5_VABI Jump(jmp_buf environment, int value) {
    longjmp_nid_postfix(reinterpret_cast<std::uint64_t*>(environment), value);
}

png_voidp APS5_VABI Allocate(png_structp, png_alloc_size_t size) {
    ++allocations;
    if (abandonAllocation) {
        abandonAllocation = false;
        longjmp_nid_postfix(abandoned.data(), 3);
    }
    return std::malloc(size);
}

void APS5_VABI Release(png_structp png, png_voidp pointer) {
    if (failRelease) {
        failRelease = false;
        png_error_nid_postfix(png, "release failed");
    }
    std::free(pointer);
}

GuestPngImage* Public(png_image& image) {
    return reinterpret_cast<GuestPngImage*>(&image);
}

Image Source() {
    Image image{};
    for (png_uint_32 y = 0; y < Height; ++y)
        for (png_uint_32 x = 0; x < Width * 3; ++x) image[y][x] = static_cast<png_byte>(y * 40 + x * 7);
    return image;
}

void Describe(png_structp png, png_infop info) {
    png_set_IHDR_nid_postfix(png, info, Width, Height, 8, PNG_COLOR_TYPE_RGB, PNG_INTERLACE_NONE,
                             PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_set_gAMA_fixed_nid_postfix(png, info, 45455);
    png_set_pHYs_nid_postfix(png, info, 2835, 2834, PNG_RESOLUTION_METER);
}

void CheckHeader(png_structp png, png_infop info) {
    Require(png_get_image_width_nid_postfix(png, info) == Width, "width");
    Require(png_get_image_height_nid_postfix(png, info) == Height, "height");
    Require(png_get_rowbytes_nid_postfix(png, info) == Width * 3, "row bytes");
    png_fixed_point gamma = 0;
    Require(png_get_gAMA_fixed_nid_postfix(png, info, &gamma) != 0 && gamma == 45455, "gamma");
    Require(png_get_x_pixels_per_meter_nid_postfix(png, info) == 2835, "horizontal resolution");
    Require(png_get_y_pixels_per_meter_nid_postfix(png, info) == 2834, "vertical resolution");
}

Stream Encode() {
    Stream stream;
    png_structp png = png_create_write_struct_2_nid_postfix(PNG_LIBPNG_VER_STRING, &stream, OnError, OnWarning, nullptr, Allocate, Release);
    Require(png != nullptr, "write struct");
    Require(png_get_error_ptr_nid_postfix(png) == &stream, "error pointer");
    png_infop info = png_create_info_struct_nid_postfix(png);
    Require(info != nullptr, "write info");
    png_set_write_fn_nid_postfix(png, &stream, WriteBytes, FlushBytes);
    Describe(png, info);
    png_write_info_nid_postfix(png, info);
    Image image = Source();
    png_write_row_nid_postfix(png, image[0].data());
    png_write_flush_nid_postfix(png);
    for (png_uint_32 y = 1; y < Height; ++y) png_write_row_nid_postfix(png, image[y].data());
    png_write_end_nid_postfix(png, info);
    png_destroy_write_struct_nid_postfix(&png, &info);
    Require(png == nullptr && info == nullptr, "write destroy");
    Require(allocations > 0, "guest allocator");
    Require(png_sig_cmp_nid_postfix(stream.bytes.data(), 0, 8) == 0, "signature");
    return stream;
}

void Decode(Stream stream, bool setLimits = false) {
    png_structp png = png_create_read_struct_nid_postfix(PNG_LIBPNG_VER_STRING, nullptr, OnError, OnWarning);
    png_infop info = png_create_info_struct_nid_postfix(png);
    if (setLimits) {
        png_set_user_limits_nid_postfix(png, Width, Height);
        Require(png_get_user_width_max_nid_postfix(png) == Width, "user width limit");
        Require(png_get_user_height_max_nid_postfix(png) == Height, "user height limit");
    }
    png_set_read_fn_nid_postfix(png, &stream, ReadBytes);
    png_read_info_nid_postfix(png, info);
    CheckHeader(png, info);
    Image image{};
    for (auto& row : image) png_read_row_nid_postfix(png, row.data(), nullptr);
    png_read_end_nid_postfix(png, nullptr);
    Require(image == Source(), "decoded pixels");
    png_destroy_read_struct_nid_postfix(&png, &info, nullptr);
}

void DecodeTruncated(Stream stream) {
    stream.bytes.resize(40);
    png_structp png = png_create_read_struct_nid_postfix(PNG_LIBPNG_VER_STRING, nullptr, OnError, OnWarning);
    png_infop info = png_create_info_struct_nid_postfix(png);
    png_set_read_fn_nid_postfix(png, &stream, ReadBytes);
    jmp_buf* environment = png_set_longjmp_fn_nid_postfix(png, Jump, GuestJumpWords * sizeof(std::uint64_t));
    Require(environment != nullptr, "jump buffer");
    Require(png_set_longjmp_fn_nid_postfix(png, Jump, GuestJumpWords * sizeof(std::uint64_t)) == environment, "repeated jump registration");
    Require(png_set_longjmp_fn_nid_postfix(png, Jump, 2 * GuestJumpWords * sizeof(std::uint64_t)) == nullptr, "changed jump size");
    Require(GuestPngJumpCount_nid_no_patch() == 1, "one jump record");
    const int before = errors;
    const int jumped = setjmp_nid_postfix(reinterpret_cast<std::uint64_t*>(*environment));
    if (jumped == 0) {
        png_read_info_nid_postfix(png, info);
        Require(false, "truncated input was accepted");
    }
    Require(jumped == 7 && errors == before + 1, "error reached the guest jump");
    png_destroy_read_struct_nid_postfix(&png, &info, nullptr);
    Require(GuestPngJumpCount_nid_no_patch() == 0, "read destroy releases the jump record");
}

void JumpRecordsAreReleased() {
    for (int cycle = 0; cycle < 64; ++cycle) {
        png_structp png = png_create_write_struct_nid_postfix(PNG_LIBPNG_VER_STRING, nullptr, OnError, OnWarning);
        Require(png_set_longjmp_fn_nid_postfix(png, Jump, GuestJumpWords * sizeof(std::uint64_t)) != nullptr, "write jump buffer");
        png_destroy_write_struct_nid_postfix(&png, nullptr);
    }
    Require(GuestPngJumpCount_nid_no_patch() == 0, "write destroy releases the jump record");
}

void TeardownError() {
    png_structp png = png_create_read_struct_2_nid_postfix(PNG_LIBPNG_VER_STRING, nullptr, OnError, OnWarning, nullptr, Allocate, Release);
    png_infop info = png_create_info_struct_nid_postfix(png);
    jmp_buf* environment = png_set_longjmp_fn_nid_postfix(png, Jump, GuestJumpWords * sizeof(std::uint64_t));
    Require(environment != nullptr, "teardown jump buffer");
    const int jumped = setjmp_nid_postfix(reinterpret_cast<std::uint64_t*>(*environment));
    if (jumped == 0) {
        failRelease = true;
        png_destroy_read_struct_nid_postfix(&png, &info, nullptr);
        Require(false, "teardown error was ignored");
    }
    Require(jumped == 7, "teardown error reached the guest jump");
    Require(GuestPngJumpCount_nid_no_patch() == 1, "interrupted destroy keeps the jump record");
    png_destroy_read_struct_nid_postfix(&png, &info, nullptr);
    Require(png == nullptr && GuestPngJumpCount_nid_no_patch() == 0, "second destroy releases the jump record");
}

void AbandonedRegistration() {
    png_structp png = png_create_write_struct_2_nid_postfix(PNG_LIBPNG_VER_STRING, nullptr, OnError, OnWarning, nullptr, Allocate, Release);
    if (setjmp_nid_postfix(abandoned.data()) == 0) {
        abandonAllocation = true;
        png_set_longjmp_fn_nid_postfix(png, Jump, 512);
        Require(false, "allocation was not abandoned");
    }
    Require(png_set_longjmp_fn_nid_postfix(png, Jump, GuestJumpWords * sizeof(std::uint64_t)) != nullptr, "registration after an abandoned one");
    png_destroy_write_struct_nid_postfix(&png, nullptr);
    Require(GuestPngJumpCount_nid_no_patch() == 0, "abandoned registration leaves no record");
}

void GuestFiles() {
    const char* path = "libpng16-guest-stream.png";
    FileStream* file = fopen_nid_postfix(path, "wb");
    Require(file != nullptr, "guest file for writing");
    png_structp png = png_create_write_struct_nid_postfix(PNG_LIBPNG_VER_STRING, nullptr, OnError, OnWarning);
    png_infop info = png_create_info_struct_nid_postfix(png);
    png_init_io_nid_postfix(png, reinterpret_cast<std::FILE*>(file));
    Describe(png, info);
    Image image = Source();
    std::array<png_bytep, Height> rows{};
    for (png_uint_32 y = 0; y < Height; ++y) rows[y] = image[y].data();
    png_set_rows_nid_postfix(png, info, rows.data());
    png_write_png_nid_postfix(png, info, PNG_TRANSFORM_IDENTITY, nullptr);
    png_destroy_write_struct_nid_postfix(&png, &info);
    Require(fclose_nid_postfix(file) == 0, "guest file close");

    file = fopen_nid_postfix(path, "rb");
    Require(file != nullptr, "guest file for reading");
    png = png_create_read_struct_nid_postfix(PNG_LIBPNG_VER_STRING, nullptr, OnError, OnWarning);
    info = png_create_info_struct_nid_postfix(png);
    png_init_io_nid_postfix(png, reinterpret_cast<std::FILE*>(file));
    png_read_png_nid_postfix(png, info, PNG_TRANSFORM_IDENTITY, nullptr);
    CheckHeader(png, info);
    png_bytepp decoded = png_get_rows_nid_postfix(png, info);
    for (png_uint_32 y = 0; y < Height; ++y) Require(std::memcmp(decoded[y], image[y].data(), Width * 3) == 0, "guest stream pixels");
    png_destroy_read_struct_nid_postfix(&png, &info, nullptr);
    Require(fclose_nid_postfix(file) == 0, "guest file close after reading");
}

void SimplifiedFiles() {
    const char* path = "libpng16-simplified.png";
    const Image image = Source();
    png_image description{};
    description.version = PNG_IMAGE_VERSION;
    description.width = Width;
    description.height = Height;
    description.format = PNG_FORMAT_RGB;
    Require(png_image_write_to_file_nid_postfix(Public(description), path, 0, image.data(), 0, nullptr) != 0, "simplified write");
    png_image loaded{};
    loaded.version = PNG_IMAGE_VERSION;
    Require(png_image_begin_read_from_file_nid_postfix(Public(loaded), path) != 0, "simplified open");
    Require(loaded.width == Width && loaded.height == Height, "simplified size");
    loaded.format = PNG_FORMAT_RGB;
    Image output{};
    Require(png_image_finish_read_nid_postfix(Public(loaded), nullptr, output.data(), 0, nullptr) != 0, "simplified read");
    Require(output == image, "simplified pixels");
    Require(remove_nid_postfix(path) == 0, "simplified cleanup");
}

void RejectedOpen() {
    const Image image = Source();
    png_image description{};
    description.version = PNG_IMAGE_VERSION;
    description.width = Width;
    description.height = Height;
    description.format = PNG_FORMAT_RGB;
    Require(png_image_write_to_file_nid_postfix(Public(description), "/dev/random", 0, image.data(), 0, nullptr) == 0, "rejected open reports failure");
}

void ChunkError(Stream stream) {
    int context = 42;
    png_structp readPng = png_create_read_struct_nid_postfix(PNG_LIBPNG_VER_STRING, nullptr, OnError, OnWarning);
    png_infop readInfo = png_create_info_struct_nid_postfix(readPng);
    png_set_read_fn_nid_postfix(readPng, &stream, ReadBytes);
    png_set_error_fn_nid_postfix(readPng, &context, OnError, OnWarning);
    png_set_benign_errors_nid_postfix(readPng, 1);
    png_read_info_nid_postfix(readPng, readInfo);
    jmp_buf* readEnv = png_set_longjmp_fn_nid_postfix(readPng, Jump, GuestJumpWords * sizeof(std::uint64_t));
    Require(readEnv != nullptr, "chunk error read jump buffer");
    int before = errors;
    lastError.clear();
    lastErrorPtr = nullptr;
    int jumped = setjmp_nid_postfix(reinterpret_cast<std::uint64_t*>(*readEnv));
    if (jumped == 0) {
        png_chunk_error_nid_postfix(readPng, "bad idat");
        Require(false, "chunk error during read was ignored");
    }
    Require(jumped == 7 && errors == before + 1, "chunk error during read reached guest jump");
    Require(lastErrorPtr == &context, "chunk error preserved custom error pointer");
    Require(lastError == "IDAT: bad idat", "chunk error formatted read chunk name");
    png_destroy_read_struct_nid_postfix(&readPng, &readInfo, nullptr);
    Require(GuestPngJumpCount_nid_no_patch() == 0, "chunk error read destroy releases jump record");

    Stream outStream;
    png_structp writePng = png_create_write_struct_nid_postfix(PNG_LIBPNG_VER_STRING, &outStream, OnError, OnWarning);
    png_infop writeInfo = png_create_info_struct_nid_postfix(writePng);
    png_set_write_fn_nid_postfix(writePng, &outStream, WriteBytes, FlushBytes);
    Describe(writePng, writeInfo);
    png_write_info_nid_postfix(writePng, writeInfo);
    jmp_buf* writeEnv = png_set_longjmp_fn_nid_postfix(writePng, Jump, GuestJumpWords * sizeof(std::uint64_t));
    Require(writeEnv != nullptr, "chunk error write jump buffer");
    before = errors;
    lastError.clear();
    lastErrorPtr = nullptr;
    jumped = setjmp_nid_postfix(reinterpret_cast<std::uint64_t*>(*writeEnv));
    if (jumped == 0) {
        png_chunk_error_nid_postfix(writePng, nullptr);
        Require(false, "null chunk error message was ignored");
    }
    Require(jumped == 7 && errors == before + 1, "null chunk error reached guest jump");
    Require(lastErrorPtr == &outStream, "null chunk error preserved write error pointer");
    Require(lastError == "pHYs", "null chunk error formatted active write chunk name");
    png_destroy_write_struct_nid_postfix(&writePng, &writeInfo);
    Require(GuestPngJumpCount_nid_no_patch() == 0, "chunk error write destroy releases jump record");

    png_structp emptyPng = png_create_write_struct_nid_postfix(PNG_LIBPNG_VER_STRING, &outStream, OnError, OnWarning);
    jmp_buf* emptyEnv = png_set_longjmp_fn_nid_postfix(emptyPng, Jump, GuestJumpWords * sizeof(std::uint64_t));
    Require(emptyEnv != nullptr, "empty chunk error jump buffer");
    before = errors;
    lastError.clear();
    jumped = setjmp_nid_postfix(reinterpret_cast<std::uint64_t*>(*emptyEnv));
    if (jumped == 0) {
        png_chunk_error_nid_postfix(emptyPng, "no chunk");
        Require(false, "chunk error without active chunk was ignored");
    }
    Require(jumped == 7 && errors == before + 1, "chunk error without active chunk reached guest jump");
    Require(lastError == "[00][00][00][00]: no chunk", "chunk error without active chunk formatted zero chunk name");
    png_destroy_write_struct_nid_postfix(&emptyPng, nullptr);
    Require(GuestPngJumpCount_nid_no_patch() == 0, "empty chunk error destroy releases jump record");
}

void ChunkWarning() {
    png_chunk_warning_nid_postfix(nullptr, "ignored");

    WarningLog plainLog;
    png_structp png = png_create_write_struct_nid_postfix(PNG_LIBPNG_VER_STRING, &plainLog, OnError, RecordWarning);
    Require(png != nullptr, "chunk warning struct");
    png_set_error_fn_nid_postfix(png, &plainLog, OnError, RecordWarning);
    png_chunk_warning_nid_postfix(png, "plain warning");
    Require(plainLog.lastPng == png && plainLog.lastErrorPtr == &plainLog, "chunk warning error ptr");
    Require(plainLog.messages.size() == 1 && plainLog.messages[0] == "[00][00][00][00]: plain warning", "plain chunk warning message");
    png_chunk_warning_nid_postfix(png, "");
    Require(plainLog.messages.size() == 2 && plainLog.messages[1] == "[00][00][00][00]: ", "empty chunk warning message");
    png_destroy_write_struct_nid_postfix(&png, nullptr);

    Stream stream;
    png_structp writePng = png_create_write_struct_nid_postfix(PNG_LIBPNG_VER_STRING, nullptr, OnError, OnWarning);
    png_infop writeInfo = png_create_info_struct_nid_postfix(writePng);
    png_set_write_fn_nid_postfix(writePng, &stream, WriteBytes, FlushBytes);
    Describe(writePng, writeInfo);
    png_write_info_nid_postfix(writePng, writeInfo);
    const std::array<png_byte, 4> chunkName{'t', 'e', 'S', 't'};
    const std::array<png_byte, 2> chunkData{1, 2};
    png_write_chunk_nid_postfix(writePng, chunkName.data(), chunkData.data(), chunkData.size());
    Image image = Source();
    for (png_uint_32 y = 0; y < Height; ++y) png_write_row_nid_postfix(writePng, image[y].data());
    png_write_end_nid_postfix(writePng, writeInfo);
    png_destroy_write_struct_nid_postfix(&writePng, &writeInfo);

    WarningLog chunkLog;
    png_structp readPng = png_create_read_struct_nid_postfix(PNG_LIBPNG_VER_STRING, &chunkLog, OnError, RecordWarning);
    png_infop readInfo = png_create_info_struct_nid_postfix(readPng);
    png_set_read_fn_nid_postfix(readPng, &stream, ReadBytes);
    png_set_read_user_chunk_fn_nid_postfix(readPng, nullptr, ReadUserChunk);
    png_read_info_nid_postfix(readPng, readInfo);
    Require(chunkLog.lastPng == readPng && chunkLog.lastErrorPtr == &chunkLog, "active chunk warning error ptr");
    Require(chunkLog.messages.size() == 1 && chunkLog.messages[0] == "teSt: chunk payload", "active chunk warning message");
    Image decoded{};
    for (auto& row : decoded) png_read_row_nid_postfix(readPng, row.data(), nullptr);
    png_read_end_nid_postfix(readPng, nullptr);
    Require(decoded == image, "decoded pixels with custom chunk");
    png_destroy_read_struct_nid_postfix(&readPng, &readInfo, nullptr);
}

struct BenignState {
    int warnings = 0;
    int errors = 0;
    std::string lastWarning;
    std::string lastError;
};

void APS5_VABI TrackBenignError(png_structp png, png_const_charp message) {
    auto* state = static_cast<BenignState*>(png_get_error_ptr_nid_postfix(png));
    ++state->errors;
    state->lastError = message != nullptr ? message : "";
    png_longjmp_nid_postfix(png, 9);
}

void APS5_VABI TrackBenignWarning(png_structp png, png_const_charp message) {
    auto* state = static_cast<BenignState*>(png_get_error_ptr_nid_postfix(png));
    ++state->warnings;
    state->lastWarning = message != nullptr ? message : "";
}

void ChunkBenignError() {
    BenignState state{};
    png_structp png = png_create_read_struct_nid_postfix(PNG_LIBPNG_VER_STRING, &state, TrackBenignError, TrackBenignWarning);
    Require(png != nullptr, "benign error struct");

    png_set_benign_errors_nid_postfix(png, 1);
    png_chunk_benign_error_nid_postfix(png, "soft chunk issue");
    Require(state.warnings == 1 && state.errors == 0, "benign error warns when allowed");
    Require(state.lastWarning.find("soft chunk issue") != std::string::npos, "benign warning message");

    png_chunk_benign_error_nid_postfix(png, nullptr);
    Require(state.warnings == 2 && state.errors == 0, "benign error handles null message in warning mode");

    jmp_buf* environment = png_set_longjmp_fn_nid_postfix(png, Jump, GuestJumpWords * sizeof(std::uint64_t));
    Require(environment != nullptr, "benign error jump buffer");
    png_set_benign_errors_nid_postfix(png, 0);
    const int jumped = setjmp_nid_postfix(reinterpret_cast<std::uint64_t*>(*environment));
    if (jumped == 0) {
        png_chunk_benign_error_nid_postfix(png, "fatal chunk issue");
        Require(false, "benign error was ignored");
    }
    Require(jumped == 9 && state.errors == 1 && state.warnings == 2, "benign error jumps when disallowed");
    Require(state.lastError.find("fatal chunk issue") != std::string::npos, "benign error message");

    png_set_benign_errors_nid_postfix(png, 1);
    png_chunk_benign_error_nid_postfix(png, "recovered chunk issue");
    Require(state.warnings == 3 && state.errors == 1, "benign error warns again after re-allowing");
    Require(state.lastWarning.find("recovered chunk issue") != std::string::npos, "benign recovered warning message");

    png_destroy_read_struct_nid_postfix(&png, nullptr, nullptr);
    Require(png == nullptr && GuestPngJumpCount_nid_no_patch() == 0, "benign error destroy releases jump record");
}

void BenignError() {
    BenignTrace trace;
    png_structp png = png_create_read_struct_nid_postfix(PNG_LIBPNG_VER_STRING, &trace, OnBenignError, OnBenignWarning);
    Require(png != nullptr, "benign read struct");
    jmp_buf* environment = png_set_longjmp_fn_nid_postfix(png, Jump, GuestJumpWords * sizeof(std::uint64_t));
    Require(environment != nullptr, "benign jump buffer");

    png_benign_error_nid_postfix(png, "benign-default");
    Require(trace.warnings == 1 && trace.errors == 0 && trace.lastWarning == "benign-default", "read benign error warns by default");

    png_set_benign_errors_nid_postfix(png, 0);
    const int jumped = setjmp_nid_postfix(reinterpret_cast<std::uint64_t*>(*environment));
    if (jumped == 0) {
        png_benign_error_nid_postfix(png, "benign-fatal");
        Require(false, "disallowed benign error did not jump");
    }
    Require(jumped == 11 && trace.errors == 1 && trace.warnings == 1 && trace.lastError == "benign-fatal", "disallowed benign error raises error");

    png_set_benign_errors_nid_postfix(png, 1);
    png_benign_error_nid_postfix(png, "benign-allowed");
    Require(trace.warnings == 2 && trace.errors == 1 && trace.lastWarning == "benign-allowed", "re-enabled benign error warns");
    Require(trace.events == (std::vector<std::string>{"warn:benign-default", "err:benign-fatal", "warn:benign-allowed"}), "benign event order");

    png_destroy_read_struct_nid_postfix(&png, nullptr, nullptr);
    Require(png == nullptr && GuestPngJumpCount_nid_no_patch() == 0, "benign read destroy releases jump record");

    BenignTrace writeTrace;
    png_structp writePng = png_create_write_struct_nid_postfix(PNG_LIBPNG_VER_STRING, &writeTrace, OnBenignError, OnBenignWarning);
    Require(writePng != nullptr, "benign write struct");
    jmp_buf* writeEnv = png_set_longjmp_fn_nid_postfix(writePng, Jump, GuestJumpWords * sizeof(std::uint64_t));
    Require(writeEnv != nullptr, "benign write jump buffer");

    const int writeJumped = setjmp_nid_postfix(reinterpret_cast<std::uint64_t*>(*writeEnv));
    if (writeJumped == 0) {
        png_benign_error_nid_postfix(writePng, "write-default");
        Require(false, "write default benign error did not jump");
    }
    Require(writeJumped == 11 && writeTrace.errors == 1 && writeTrace.warnings == 0 && writeTrace.lastError == "write-default", "write benign error fails by default");

    png_set_benign_errors_nid_postfix(writePng, 1);
    png_benign_error_nid_postfix(writePng, "write-allowed");
    Require(writeTrace.warnings == 1 && writeTrace.errors == 1 && writeTrace.lastWarning == "write-allowed", "write benign error warns when allowed");

    png_destroy_write_struct_nid_postfix(&writePng, nullptr);
    Require(writePng == nullptr && GuestPngJumpCount_nid_no_patch() == 0, "benign write destroy releases jump record");
}

void ConvertToRfc1123Buffer() {
    struct Case {
        png_time time;
        const char* expected;
    };
    const std::array<Case, 4> cases{{
        {{1970, 1, 1, 0, 0, 0}, "1 Jan 1970 00:00:00 +0000"},
        {{2024, 2, 29, 12, 34, 56}, "29 Feb 2024 12:34:56 +0000"},
        {{2040, 6, 15, 23, 59, 59}, "15 Jun 2040 23:59:59 +0000"},
        {{9999, 12, 31, 23, 59, 60}, "31 Dec 9999 23:59:60 +0000"},
    }};
    for (const auto& item : cases) {
        std::array<char, 29> out{};
        out.fill(0x7f);
        Require(png_convert_to_rfc1123_buffer_nid_postfix(out.data(), &item.time) == 1, "rfc1123 buffer accepted");
        Require(std::memcmp(out.data(), item.expected, std::strlen(item.expected) + 1) == 0, "rfc1123 buffer text and terminator");
    }
    const png_time valid{1970, 1, 1, 0, 0, 0};
    Require(png_convert_to_rfc1123_buffer_nid_postfix(nullptr, &valid) == 0, "rfc1123 null output rejected");
    const std::array<png_time, 8> invalid{{
        {10000, 1, 1, 0, 0, 0},
        {1970, 0, 1, 0, 0, 0},
        {1970, 13, 1, 0, 0, 0},
        {1970, 1, 0, 0, 0, 0},
        {1970, 1, 32, 0, 0, 0},
        {1970, 1, 1, 24, 0, 0},
        {1970, 1, 1, 0, 60, 0},
        {1970, 1, 1, 0, 0, 61},
    }};
    for (const auto& time : invalid) {
        std::array<char, 29> out{};
        out.fill(0x7f);
        Require(png_convert_to_rfc1123_buffer_nid_postfix(out.data(), &time) == 0, "rfc1123 invalid time rejected");
        bool unchanged = true;
        for (const char value : out) unchanged = unchanged && value == 0x7f;
        Require(unchanged, "rfc1123 invalid time leaves output");
    }
}

void BuildGrayscalePalette() {
    const png_color sentinel{0xaa, 0xbb, 0xcc};
    struct Case {
        int bitDepth;
        std::size_t count;
        int step;
    };
    const std::array<Case, 4> cases{{
        {1, 2, 0xff},
        {2, 4, 0x55},
        {4, 16, 0x11},
        {8, 256, 1},
    }};
    for (const auto& item : cases) {
        std::array<png_color, 257> palette{};
        palette.fill(sentinel);
        png_build_grayscale_palette_nid_postfix(item.bitDepth, palette.data());
        for (std::size_t i = 0; i < item.count; ++i) {
            const png_byte expected = static_cast<png_byte>(i * item.step);
            Require(palette[i].red == expected && palette[i].green == expected && palette[i].blue == expected, "grayscale palette entry");
        }
        for (std::size_t i = item.count; i < palette.size(); ++i)
            Require(palette[i].red == sentinel.red && palette[i].green == sentinel.green && palette[i].blue == sentinel.blue, "grayscale palette canary");
    }
    png_build_grayscale_palette_nid_postfix(8, nullptr);
}

void ConvertFromTimes() {
    std::tm civil{};
    civil.tm_year = 124;
    civil.tm_mon = 1;
    civil.tm_mday = 29;
    civil.tm_hour = 12;
    civil.tm_min = 34;
    civil.tm_sec = 56;
    png_time converted{};
    png_convert_from_struct_tm_nid_postfix(&converted, &civil);
    Require(converted.year == 2024 && converted.month == 2 && converted.day == 29 && converted.hour == 12 && converted.minute == 34 && converted.second == 56, "convert from struct tm");

    png_time epoch{};
    png_convert_from_time_t_nid_postfix(&epoch, 0);
    Require(epoch.year == 1970 && epoch.month == 1 && epoch.day == 1 && epoch.hour == 0 && epoch.minute == 0 && epoch.second == 0, "convert from time_t");

    auto* unmappedTime = reinterpret_cast<png_timep>(std::uintptr_t{0x10});
    const auto* unmappedTm = reinterpret_cast<const std::tm*>(std::uintptr_t{0x10});
    RequireGuestFault([&] { png_convert_from_struct_tm_nid_postfix(nullptr, &civil); }, "png_convert_from_struct_tm_nid_postfix", "png_convert_from_struct_tm did not fault on a null output");
    RequireGuestFault([&] { png_convert_from_struct_tm_nid_postfix(&converted, nullptr); }, "png_convert_from_struct_tm_nid_postfix", "png_convert_from_struct_tm did not fault on a null input");
    RequireGuestFault([&] { png_convert_from_struct_tm_nid_postfix(unmappedTime, &civil); }, "png_convert_from_struct_tm_nid_postfix", "png_convert_from_struct_tm did not fault on an unmapped output");
    RequireGuestFault([&] { png_convert_from_struct_tm_nid_postfix(&converted, unmappedTm); }, "png_convert_from_struct_tm_nid_postfix", "png_convert_from_struct_tm did not fault on an unmapped input");
    RequireGuestFault([&] { png_convert_from_time_t_nid_postfix(nullptr, 0); }, "png_convert_from_time_t_nid_postfix", "png_convert_from_time_t did not fault on a null output");
    RequireGuestFault([&] { png_convert_from_time_t_nid_postfix(unmappedTime, 0); }, "png_convert_from_time_t_nid_postfix", "png_convert_from_time_t did not fault on an unmapped output");

    struct ConvertCase {
        const char* exportName;
        bool fromStructTm;
        const char* readOnlyMessage;
        const char* straddlingMessage;
        const char* intactMessage;
    };
    const std::array<ConvertCase, 2> convertCases{{
        {"png_convert_from_struct_tm_nid_postfix", true,
            "png_convert_from_struct_tm did not fault on a read-only output",
            "png_convert_from_struct_tm did not fault on a straddling output",
            "png_convert_from_struct_tm wrote a rejected output"},
        {"png_convert_from_time_t_nid_postfix", false,
            "png_convert_from_time_t did not fault on a read-only output",
            "png_convert_from_time_t did not fault on a straddling output",
            "png_convert_from_time_t wrote a rejected output"},
    }};
    for (const ConvertCase& item : convertCases) {
        const auto convert = [&](png_timep out) {
            if (item.fromStructTm) png_convert_from_struct_tm_nid_postfix(out, &civil);
            else png_convert_from_time_t_nid_postfix(out, 0);
        };
        GuardedBuffer readOnly;
        std::memset(readOnly.Front(), 0xa5, sizeof(png_time));
        readOnly.ReadOnly();
        RequireGuestFault([&] { convert(reinterpret_cast<png_timep>(readOnly.Front())); }, item.exportName, item.readOnlyMessage);
        bool intact = true;
        for (std::size_t i = 0; i < sizeof(png_time); ++i) intact = intact && readOnly.Front()[i] == 0xa5;
        Require(intact, item.intactMessage);

        GuardedBuffer straddling;
        auto* straddlingOut = reinterpret_cast<png_timep>(straddling.At(sizeof(png_time)) + 1);
        std::memset(straddlingOut, 0xa5, sizeof(png_time) - 1);
        RequireGuestFault([&] { convert(straddlingOut); }, item.exportName, item.straddlingMessage);
        intact = true;
        const auto* straddlingBytes = reinterpret_cast<const unsigned char*>(straddlingOut);
        for (std::size_t i = 0; i < sizeof(png_time) - 1; ++i) intact = intact && straddlingBytes[i] == 0xa5;
        Require(intact, item.intactMessage);
    }

    GuardedBuffer straddlingTm;
    auto* straddlingCivil = reinterpret_cast<std::tm*>(straddlingTm.At(sizeof(std::tm)) + 1);
    std::memset(straddlingCivil, 0, sizeof(std::tm) - 1);
    RequireGuestFault([&] { png_convert_from_struct_tm_nid_postfix(&converted, straddlingCivil); }, "png_convert_from_struct_tm_nid_postfix", "png_convert_from_struct_tm did not fault on a straddling input");
}

void SignatureCompare() {
    const std::array<png_byte, 8> signature{137, 80, 78, 71, 13, 10, 26, 10};
    Require(png_sig_cmp_nid_postfix(signature.data(), 0, 8) == 0, "matching signature");
    Require(png_sig_cmp_nid_postfix(signature.data(), 4, 4) == 0, "matching signature tail");
    Require(png_sig_cmp_nid_postfix(signature.data(), 8, 1) == -1, "signature start past the end");
    Require(png_sig_cmp_nid_postfix(signature.data(), 0, 0) == -1, "empty signature check");

    const auto* unmapped = reinterpret_cast<png_const_bytep>(std::uintptr_t{0x10});
    RequireGuestFault([&] { png_sig_cmp_nid_postfix(nullptr, 0, 8); }, "png_sig_cmp_nid_postfix", "png_sig_cmp did not fault on a null buffer");
    RequireGuestFault([&] { png_sig_cmp_nid_postfix(unmapped, 0, 8); }, "png_sig_cmp_nid_postfix", "png_sig_cmp did not fault on an unmapped buffer");

    GuardedBuffer straddling;
    auto* straddlingSig = straddling.At(8) + 1;
    std::memcpy(straddlingSig, signature.data(), 7);
    RequireGuestFault([&] { png_sig_cmp_nid_postfix(straddlingSig, 0, 8); }, "png_sig_cmp_nid_postfix", "png_sig_cmp did not fault on a straddling buffer");

    GuardedBuffer crossing;
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    DWORD previous = 0;
    Require(VirtualProtect(crossing.Front() + info.dwPageSize, info.dwPageSize, PAGE_READWRITE, &previous) != 0, "png_sig_cmp crossing page");
#else
    const long pageSize = sysconf(_SC_PAGESIZE);
    Require(pageSize > 0 && mprotect(crossing.Front() + pageSize, static_cast<std::size_t>(pageSize), PROT_READ | PROT_WRITE) == 0, "png_sig_cmp crossing page");
#endif
    auto* crossingSig = crossing.At(8) + 1;
    std::memcpy(crossingSig, signature.data(), signature.size());
    Require(png_sig_cmp_nid_postfix(crossingSig, 0, 8) == 0, "png_sig_cmp failed on a mapped page boundary");
}

void DestroyGuestPointers() {
    png_destroy_read_struct_nid_postfix(nullptr, nullptr, nullptr);
    png_destroy_write_struct_nid_postfix(nullptr, nullptr);

    png_structp liveRead = png_create_read_struct_nid_postfix(PNG_LIBPNG_VER_STRING, nullptr, OnError, OnWarning);
    png_infop liveInfo = png_create_info_struct_nid_postfix(liveRead);
    Require(liveRead != nullptr && liveInfo != nullptr, "destroy pointer fixtures");

    const auto* unmappedPng = reinterpret_cast<png_structpp>(std::uintptr_t{0x10});
    const auto* unmappedInfo = reinterpret_cast<png_infopp>(std::uintptr_t{0x10});
    RequireGuestFault([&] { png_destroy_read_struct_nid_postfix(const_cast<png_structpp>(unmappedPng), nullptr, nullptr); }, "png_destroy_read_struct_nid_postfix", "png_destroy_read_struct did not fault on an unmapped png pointer");
    RequireGuestFault([&] { png_destroy_write_struct_nid_postfix(const_cast<png_structpp>(unmappedPng), nullptr); }, "png_destroy_write_struct_nid_postfix", "png_destroy_write_struct did not fault on an unmapped png pointer");
    RequireGuestFault([&] { png_destroy_read_struct_nid_postfix(&liveRead, const_cast<png_infopp>(unmappedInfo), nullptr); }, "png_destroy_read_struct_nid_postfix", "png_destroy_read_struct did not fault on an unmapped info pointer");
    Require(liveRead != nullptr && liveInfo != nullptr, "unmapped info destroy kept the live objects");
    png_structp liveWriteEarly = png_create_write_struct_nid_postfix(PNG_LIBPNG_VER_STRING, nullptr, OnError, OnWarning);
    png_infop liveWriteInfoEarly = png_create_info_struct_nid_postfix(liveWriteEarly);
    Require(liveWriteEarly != nullptr && liveWriteInfoEarly != nullptr, "write destroy pointer fixtures");
    RequireGuestFault([&] { png_destroy_write_struct_nid_postfix(&liveWriteEarly, const_cast<png_infopp>(unmappedInfo)); }, "png_destroy_write_struct_nid_postfix", "png_destroy_write_struct did not fault on an unmapped info pointer");
    Require(liveWriteEarly != nullptr && liveWriteInfoEarly != nullptr, "unmapped write info destroy kept the live objects");
    png_destroy_write_struct_nid_postfix(&liveWriteEarly, &liveWriteInfoEarly);

    GuardedBuffer readOnlyPng;
    auto* readOnlyRead = readOnlyPng.Front<png_structp>();
    *readOnlyRead = liveRead;
    readOnlyPng.ReadOnly();
    RequireGuestFault([&] { png_destroy_read_struct_nid_postfix(readOnlyRead, &liveInfo, nullptr); }, "png_destroy_read_struct_nid_postfix", "png_destroy_read_struct did not fault on a read-only png pointer");
    Require(*readOnlyRead == liveRead && liveInfo != nullptr, "read-only png destroy left the pointers intact");

    GuardedBuffer straddlingPng;
    auto* straddlingRead = reinterpret_cast<png_structpp>(straddlingPng.At(sizeof(png_structp)) + 1);
    png_structp straddlingValue = liveRead;
    std::memcpy(straddlingRead, &straddlingValue, sizeof(straddlingValue) - 1);
    RequireGuestFault([&] { png_destroy_read_struct_nid_postfix(straddlingRead, &liveInfo, nullptr); }, "png_destroy_read_struct_nid_postfix", "png_destroy_read_struct did not fault on a straddling png pointer");
    Require(liveRead != nullptr && liveInfo != nullptr, "straddling png destroy kept the live objects");

    png_destroy_read_struct_nid_postfix(&liveRead, &liveInfo, nullptr);
    Require(liveRead == nullptr && liveInfo == nullptr, "destroy after rejected pointers");

    png_structp liveWrite = png_create_write_struct_nid_postfix(PNG_LIBPNG_VER_STRING, nullptr, OnError, OnWarning);
    png_infop liveWriteInfo = png_create_info_struct_nid_postfix(liveWrite);
    GuardedBuffer readOnlyWrite;
    auto* readOnlyWritePtr = readOnlyWrite.Front<png_structp>();
    *readOnlyWritePtr = liveWrite;
    readOnlyWrite.ReadOnly();
    RequireGuestFault([&] { png_destroy_write_struct_nid_postfix(readOnlyWritePtr, &liveWriteInfo); }, "png_destroy_write_struct_nid_postfix", "png_destroy_write_struct did not fault on a read-only png pointer");
    Require(*readOnlyWritePtr == liveWrite && liveWriteInfo != nullptr, "read-only write destroy left the pointers intact");
    png_destroy_write_struct_nid_postfix(&liveWrite, &liveWriteInfo);
    Require(liveWrite == nullptr && liveWriteInfo == nullptr, "write destroy after rejected pointers");
}

}

int main() {
    Require(png_access_version_number_nid_postfix() == PNG_LIBPNG_VER, "version");
    const Stream stream = Encode();
    Require(stream.flushes > 0, "guest flush");
    Decode(stream);
    Decode(stream, true);
    DecodeTruncated(stream);
    JumpRecordsAreReleased();
    TeardownError();
    AbandonedRegistration();
    GuestFiles();
    Require(remove_nid_postfix("libpng16-guest-stream.png") == 0, "guest file cleanup");
    SimplifiedFiles();
    RejectedOpen();
    ChunkError(stream);
    ChunkWarning();
    ChunkBenignError();
    BenignError();
    ConvertToRfc1123Buffer();
    BuildGrayscalePalette();
    ConvertFromTimes();
    SignatureCompare();
    DestroyGuestPointers();
    return 0;
}
