#include "prx/libSceJpegEnc/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "Decoder/Jpeg.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <span>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool value) { if (!value) std::abort(); }

alignas(4) static unsigned char image[16 * 16 * 4];
static unsigned char jpeg[4096];

static bool IsJpeg(const unsigned char* data, std::uint32_t size) {
    return size > 4 && data[0] == 0xFF && data[1] == 0xD8 && data[size - 2] == 0xFF && data[size - 1] == 0xD9;
}

static std::pair<int, std::uint8_t> ReadFrame(const unsigned char* jpeg, std::uint32_t size) {
    std::size_t offset = 2;
    while (offset + 3 < size) {
        Require(jpeg[offset++] == 0xFF);
        while (offset < size && jpeg[offset] == 0xFF) ++offset;
        Require(offset < size);
        const std::uint8_t marker = jpeg[offset++];
        if (marker == 0xDA || marker == 0xD9) break;
        Require(offset + 1 < size);
        const std::size_t length = (static_cast<std::size_t>(jpeg[offset]) << 8) | jpeg[offset + 1];
        Require(length >= 2 && offset + length <= size);
        if (marker >= 0xC0 && marker <= 0xC3) return {jpeg[offset + 7], jpeg[offset + 9]};
        offset += length;
    }
    std::abort();
}

static std::pair<int, int> ReadRestart(const unsigned char* jpeg, std::uint32_t size) {
    int interval = 0;
    std::size_t offset = 2;
    while (true) {
        Require(offset + 3 < size && jpeg[offset] == 0xFF);
        const std::uint8_t marker = jpeg[offset + 1];
        const std::size_t length = (static_cast<std::size_t>(jpeg[offset + 2]) << 8) | jpeg[offset + 3];
        Require(length >= 2 && offset + 2 + length <= size);
        if (marker == 0xDD) {
            Require(length == 4);
            interval = (jpeg[offset + 4] << 8) | jpeg[offset + 5];
        }
        offset += 2 + length;
        if (marker == 0xDA) break;
    }
    int markers = 0;
    for (; offset + 1 < size; ++offset) {
        if (jpeg[offset] != 0xFF || jpeg[offset + 1] < 0xD0 || jpeg[offset + 1] > 0xD7) continue;
        Require(jpeg[offset + 1] == 0xD0 + markers % 8);
        ++markers;
    }
    return {interval, markers};
}

static int AverageError(const std::vector<std::uint8_t>& expected, const std::vector<std::uint8_t>& actual) {
    long total = 0;
    for (std::size_t i = 0; i < expected.size(); ++i) total += expected[i] > actual[i] ? expected[i] - actual[i] : actual[i] - expected[i];
    return static_cast<int>(total / static_cast<long>(expected.size()));
}

static std::vector<std::uint8_t> DecodeOutput(const JpegEncOutputInfo& info, std::uint32_t channels = 3) {
    Require(IsJpeg(jpeg, info.size));
    const auto decoded = Decoder::Jpeg::Decode({jpeg, info.size});
    Require(decoded.has_value());
    Require(decoded->width == 16 && decoded->height == 16 && decoded->channels == channels);
    return decoded->pixels;
}

static std::size_t HuffmanTableBytes(const std::uint8_t* data, std::size_t size) {
    std::size_t total = 0;
    for (std::size_t offset = 2; offset + 4 <= size;) {
        Require(data[offset] == 0xFF);
        const auto marker = data[offset + 1];
        if (marker == 0xDA) return total;
        const std::size_t length = (static_cast<std::size_t>(data[offset + 2]) << 8) | data[offset + 3];
        Require(length >= 2 && length <= size - offset - 2);
        if (marker == 0xC4) total += 2 + length;
        offset += 2 + length;
    }
    std::abort();
}

static JpegEncEncodeParam ValidEncodeParam() {
    JpegEncEncodeParam param{};
    param.image = image;
    param.jpeg = jpeg;
    param.image_size = sizeof(image);
    param.jpeg_size = sizeof(jpeg);
    param.image_width = 16;
    param.image_height = 16;
    param.image_pitch = 16 * 4;
    param.pixel_format = 0;
    param.encode_mode = 0;
    param.color_space = 1;
    param.sampling_type = 2;
    param.compression_ratio = 80;
    param.restart_interval = 0;
    return param;
}

static void ClobberErrno(std::uintptr_t, std::size_t) {
    errno = 99;
}

class GuardedMemory {
public:
    explicit GuardedMemory(std::size_t minimum) {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = static_cast<std::size_t>(info.dwPageSize);
        alignedSize = ((std::max<std::size_t>(minimum, 1) + pageSize - 1) / pageSize) * pageSize;
        base = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, alignedSize + pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
        DWORD previous = 0;
        Require(VirtualProtect(base + alignedSize, pageSize, PAGE_NOACCESS, &previous) != 0);
#else
        const long configured = sysconf(_SC_PAGESIZE);
        Require(configured > 0);
        pageSize = static_cast<std::size_t>(configured);
        alignedSize = ((std::max<std::size_t>(minimum, 1) + pageSize - 1) / pageSize) * pageSize;
        void* mapping = mmap(nullptr, alignedSize + pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapping != MAP_FAILED);
        base = static_cast<std::uint8_t*>(mapping);
        Require(mprotect(base + alignedSize, pageSize, PROT_NONE) == 0);
#endif
    }

    ~GuardedMemory() {
#ifdef _WIN32
        Require(VirtualFree(base, 0, MEM_RELEASE) != 0);
#else
        Require(munmap(base, alignedSize + pageSize) == 0);
#endif
    }

    GuardedMemory(const GuardedMemory&) = delete;
    GuardedMemory& operator=(const GuardedMemory&) = delete;

    void Protect(bool readOnly) {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(base, alignedSize, readOnly ? PAGE_READONLY : PAGE_READWRITE, &previous) != 0);
#else
        Require(mprotect(base, alignedSize, readOnly ? PROT_READ : (PROT_READ | PROT_WRITE)) == 0);
#endif
    }

    std::uint8_t* Data() const { return base; }
    std::uint8_t* GuardStart() const { return base + alignedSize; }
    std::size_t Size() const { return alignedSize; }

private:
    std::uint8_t* base = nullptr;
    std::size_t pageSize = 0;
    std::size_t alignedSize = 0;
};

int main() {
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(ClobberErrno);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ClobberErrno);
    constexpr std::int32_t invalidAddr = static_cast<std::int32_t>(0x80650101);
    constexpr std::int32_t invalidSize = static_cast<std::int32_t>(0x80650102);
    constexpr std::int32_t invalidParam = static_cast<std::int32_t>(0x80650103);
    constexpr std::int32_t invalidHandle = static_cast<std::int32_t>(0x80650104);

    JpegEncCreateParam param{sizeof(JpegEncCreateParam), 0};
    errno = 71;
    Require(sceJpegEncQueryMemorySize(&param) == 0x800);
    Require(errno == 71);
    Require(sceJpegEncQueryMemorySize(nullptr) == invalidAddr);
    errno = 71;
    Require(sceJpegEncQueryMemorySize(reinterpret_cast<const JpegEncCreateParam*>(0x10)) == invalidAddr);
    Require(errno == 71);

    JpegEncCreateParam badSize{sizeof(JpegEncCreateParam) - 1, 0};
    Require(sceJpegEncQueryMemorySize(&badSize) == invalidSize);

    JpegEncCreateParam badAttr{sizeof(JpegEncCreateParam), 1};
    Require(sceJpegEncQueryMemorySize(&badAttr) == invalidParam);

    alignas(32) static unsigned char memory[0x800 + 32];
    unsigned char* unaligned = memory + 1;
    void* handle = nullptr;

    Require(sceJpegEncCreate(nullptr, unaligned, 0x800, &handle) == invalidAddr);
    Require(sceJpegEncCreate(&badSize, unaligned, 0x800, &handle) == invalidSize);
    Require(sceJpegEncCreate(&badAttr, unaligned, 0x800, &handle) == invalidParam);
    Require(sceJpegEncCreate(&param, nullptr, 0x800, &handle) == invalidAddr);
    Require(sceJpegEncCreate(&param, unaligned, 0x7FF, &handle) == invalidSize);
    Require(sceJpegEncCreate(&param, unaligned, 0x800, nullptr) == invalidAddr);
    errno = 71;
    Require(sceJpegEncCreate(reinterpret_cast<const JpegEncCreateParam*>(0x10), unaligned, 0x800, &handle) == invalidAddr);
    Require(errno == 71);
    errno = 71;
    Require(sceJpegEncCreate(&param, unaligned, 0x800, reinterpret_cast<void**>(0x10)) == invalidAddr);
    Require(errno == 71);
    errno = 71;
    Require(sceJpegEncCreate(&param, reinterpret_cast<void*>(0x10), 0x800, &handle) == invalidAddr);
    Require(errno == 71);
    Require(handle == nullptr);

    errno = 71;
    Require(sceJpegEncCreate(&param, unaligned, 0x800, &handle) == 0);
    Require(errno == 71);
    const auto address = reinterpret_cast<std::uintptr_t>(handle);
    Require(address % 32 == 0);
    Require(address >= reinterpret_cast<std::uintptr_t>(unaligned));
    Require(address < reinterpret_cast<std::uintptr_t>(unaligned) + 32);

    Require(sceJpegEncDelete(nullptr) == invalidHandle);
    Require(sceJpegEncDelete(static_cast<unsigned char*>(handle) + 1) == invalidHandle);
    errno = 71;
    Require(sceJpegEncDelete(reinterpret_cast<void*>(0x20)) == invalidHandle);
    Require(errno == 71);
    alignas(32) static unsigned char garbage[64] = {};
    Require(sceJpegEncDelete(garbage) == invalidHandle);

    errno = 71;
    Require(sceJpegEncDelete(handle) == 0);
    Require(errno == 71);
    Require(sceJpegEncDelete(handle) == invalidHandle);

    JpegEncOutputInfo info{};
    const JpegEncEncodeParam valid = ValidEncodeParam();
    Require(sceJpegEncEncode(handle, &valid, &info) == invalidHandle);
    Require(sceJpegEncEncode(nullptr, &valid, &info) == invalidHandle);

    Require(sceJpegEncCreate(&param, unaligned, 0x800, &handle) == 0);
    Require(sceJpegEncEncode(handle, nullptr, &info) == invalidAddr);
    Require(sceJpegEncEncode(reinterpret_cast<void*>(0x20), &valid, &info) == invalidHandle);
    errno = 71;
    Require(sceJpegEncEncode(handle, reinterpret_cast<const JpegEncEncodeParam*>(0x10), &info) == invalidAddr);
    Require(errno == 71);
    errno = 71;
    Require(sceJpegEncEncode(handle, &valid, reinterpret_cast<JpegEncOutputInfo*>(0x10)) == invalidAddr);
    Require(errno == 71);

    auto encodeWith = [&](auto change) {
        JpegEncEncodeParam changed = ValidEncodeParam();
        change(changed);
        return sceJpegEncEncode(handle, &changed, &info);
    };

    Require(encodeWith([](JpegEncEncodeParam& p) { p.image = nullptr; }) == invalidAddr);
    Require(encodeWith([](JpegEncEncodeParam& p) { p.image = image + 1; }) == invalidAddr);
    errno = 71;
    Require(encodeWith([](JpegEncEncodeParam& p) { p.image = reinterpret_cast<void*>(0x10); }) == invalidAddr);
    Require(errno == 71);
    Require(encodeWith([](JpegEncEncodeParam& p) { p.jpeg = nullptr; }) == invalidAddr);
    errno = 71;
    Require(encodeWith([](JpegEncEncodeParam& p) { p.jpeg = reinterpret_cast<void*>(0x10); }) == invalidAddr);
    Require(errno == 71);
    Require(encodeWith([](JpegEncEncodeParam& p) { p.image_size = 0; }) == invalidSize);
    Require(encodeWith([](JpegEncEncodeParam& p) { p.jpeg_size = 0; }) == invalidSize);
    Require(encodeWith([](JpegEncEncodeParam& p) { p.image_width = 0x10000; }) == invalidParam);
    Require(encodeWith([](JpegEncEncodeParam& p) { p.image_height = 0x10000; }) == invalidParam);
    Require(encodeWith([](JpegEncEncodeParam& p) { p.image_pitch = 0; }) == invalidParam);
    Require(encodeWith([](JpegEncEncodeParam& p) { p.image_pitch = 66; }) == invalidParam);
    Require(encodeWith([](JpegEncEncodeParam& p) { p.image_size = sizeof(image) - 1; }) == invalidParam);
    Require(encodeWith([](JpegEncEncodeParam& p) { p.image_height = 0xFFFF; p.image_pitch = 0xFFFFFFC; }) == invalidParam);
    Require(encodeWith([](JpegEncEncodeParam& p) { p.encode_mode = 2; }) == invalidParam);
    Require(encodeWith([](JpegEncEncodeParam& p) { p.color_space = 0; }) == invalidParam);
    Require(encodeWith([](JpegEncEncodeParam& p) { p.sampling_type = 3; }) == invalidParam);
    Require(encodeWith([](JpegEncEncodeParam& p) { p.restart_interval = 0x10000; }) == invalidParam);
    Require(encodeWith([](JpegEncEncodeParam& p) { p.pixel_format = 2; }) == invalidParam);
    Require(encodeWith([](JpegEncEncodeParam& p) { p.image_width = 17; }) == invalidParam);
    Require(encodeWith([](JpegEncEncodeParam& p) { p.color_space = 2; }) == invalidParam);
    Require(encodeWith([](JpegEncEncodeParam& p) { p.sampling_type = 0; }) == invalidParam);
    Require(encodeWith([](JpegEncEncodeParam& p) { p.pixel_format = 10; p.image_width = 33; }) == invalidParam);
    Require(encodeWith([](JpegEncEncodeParam& p) { p.pixel_format = 11; p.color_space = 2; p.sampling_type = 0; p.image_width = 65; }) == invalidParam);
    Require(encodeWith([](JpegEncEncodeParam& p) { p.pixel_format = 11; p.color_space = 2; p.sampling_type = 2; }) == invalidParam);
    Require(encodeWith([](JpegEncEncodeParam& p) { p.pixel_format = 11; p.sampling_type = 0; }) == invalidParam);

    constexpr std::uint32_t pitch = 16 * 4 + 16;
    alignas(4) static unsigned char padded[16 * pitch];
    std::vector<std::uint8_t> expected(16 * 16 * 3);
    for (std::uint32_t y = 0; y < 16; ++y) {
        for (std::uint32_t x = 0; x < 16; ++x) {
            const std::uint8_t color[3] = {static_cast<std::uint8_t>(x * 16), static_cast<std::uint8_t>(y * 16), 96};
            unsigned char* pixel = padded + y * pitch + x * 4;
            pixel[0] = color[0];
            pixel[1] = color[1];
            pixel[2] = color[2];
            pixel[3] = 255;
            for (int c = 0; c < 3; ++c) expected[(y * 16 + x) * 3 + c] = color[c];
        }
        for (std::uint32_t x = 16 * 4; x < pitch; ++x) padded[y * pitch + x] = 0xEE;
    }

    JpegEncEncodeParam rgba = ValidEncodeParam();
    rgba.image = padded;
    rgba.image_size = sizeof(padded);
    rgba.image_pitch = pitch;
    rgba.compression_ratio = 0;
    info = {};
    Require(sceJpegEncEncode(handle, &rgba, &info) == static_cast<std::int32_t>(info.size) && info.size > 0);
    Require(info.height == 16);
    Require(ReadFrame(jpeg, info.size) == std::pair{3, std::uint8_t{0x22}});
    Require(AverageError(expected, DecodeOutput(info)) < 6);

    for (std::uint32_t y = 0; y < 16; ++y) {
        for (std::uint32_t x = 0; x < 16; ++x) {
            unsigned char* pixel = padded + y * pitch + x * 4;
            const unsigned char red = pixel[0];
            pixel[0] = pixel[2];
            pixel[2] = red;
        }
    }
    JpegEncEncodeParam bgra = rgba;
    bgra.pixel_format = 1;
    info = {};
    Require(sceJpegEncEncode(handle, &bgra, &info) == static_cast<std::int32_t>(info.size) && info.size > 0);
    Require(ReadFrame(jpeg, info.size) == std::pair{3, std::uint8_t{0x22}});
    Require(AverageError(expected, DecodeOutput(info)) < 6);

    alignas(4) static unsigned char yuyv[16 * 16 * 2];
    for (std::size_t i = 0; i < sizeof(yuyv); i += 4) {
        yuyv[i + 0] = 100;
        yuyv[i + 1] = 128;
        yuyv[i + 2] = 100;
        yuyv[i + 3] = 128;
    }
    JpegEncEncodeParam yuv = ValidEncodeParam();
    yuv.image = yuyv;
    yuv.image_size = sizeof(yuyv);
    yuv.image_pitch = 16 * 2;
    yuv.pixel_format = 10;
    info = {};
    Require(sceJpegEncEncode(handle, &yuv, &info) == static_cast<std::int32_t>(info.size) && info.size > 0);
    Require(AverageError(std::vector<std::uint8_t>(16 * 16 * 3, 100), DecodeOutput(info)) < 3);

    static unsigned char gray[16 * 16];
    for (std::size_t i = 0; i < sizeof(gray); ++i) {
        gray[i] = static_cast<unsigned char>(((i % 16) + (i / 16)) * 8);
    }
    JpegEncEncodeParam y8 = ValidEncodeParam();
    y8.image = gray;
    y8.image_size = sizeof(gray);
    y8.image_pitch = 16;
    y8.pixel_format = 11;
    y8.color_space = 2;
    y8.sampling_type = 0;
    info = {};
    Require(sceJpegEncEncode(handle, &y8, &info) == static_cast<std::int32_t>(info.size) && info.size > 0);
    Require(ReadFrame(jpeg, info.size) == std::pair{1, std::uint8_t{0x11}});
    const auto decodedGray = DecodeOutput(info, 1);
    Require(AverageError(std::vector<std::uint8_t>(gray, gray + sizeof(gray)), decodedGray) < 6);

    rgba.sampling_type = 1;
    rgba.compression_ratio = 0;
    info = {};
    Require(sceJpegEncEncode(handle, &rgba, &info) == static_cast<std::int32_t>(info.size) && info.size > 0);
    Require(ReadFrame(jpeg, info.size) == std::pair{3, std::uint8_t{0x21}});

    std::memset(jpeg, 0, sizeof(jpeg));
    Require(sceJpegEncEncode(handle, &rgba, nullptr) == static_cast<std::int32_t>(info.size));
    Require(jpeg[0] == 0xFF && jpeg[1] == 0xD8);

    JpegEncEncodeParam tooSmall = rgba;
    tooSmall.jpeg_size = 16;
    Require(sceJpegEncEncode(handle, &tooSmall, &info) == invalidSize);

    Require(encodeWith([](JpegEncEncodeParam& p) { p.image_width = 0; }) == invalidParam);
    Require(encodeWith([](JpegEncEncodeParam& p) { p.restart_interval = -2; }) == invalidParam);
    Require(encodeWith([](JpegEncEncodeParam& p) { p.restart_interval = INT32_MIN; }) == invalidParam);
    Require(encodeWith([](JpegEncEncodeParam& p) { p.encode_mode = 1; p.restart_interval = -2; }) == invalidParam);

    constexpr std::uint32_t wideWidth = 48;
    constexpr std::uint32_t wideHeight = 32;
    alignas(4) static unsigned char wide[wideWidth * wideHeight * 4];
    for (std::size_t i = 0; i < sizeof(wide); ++i) wide[i] = static_cast<unsigned char>((i * 37) ^ (i / 192));
    static unsigned char wideGray[wideWidth * wideHeight];
    for (std::size_t i = 0; i < sizeof(wideGray); ++i) wideGray[i] = static_cast<unsigned char>((i * 53) ^ (i / 48));
    static unsigned char restarted[8192];
    auto encodeWide = [&](std::uint8_t sampling, std::int32_t restart, bool grayscale, std::uint16_t mode = 0) {
        JpegEncEncodeParam p = ValidEncodeParam();
        p.image = grayscale ? wideGray : wide;
        p.image_size = grayscale ? sizeof(wideGray) : sizeof(wide);
        p.image_width = wideWidth;
        p.image_height = wideHeight;
        p.image_pitch = grayscale ? wideWidth : wideWidth * 4;
        p.pixel_format = grayscale ? 11 : 0;
        p.color_space = grayscale ? 2 : 1;
        p.sampling_type = sampling;
        p.jpeg = restarted;
        p.jpeg_size = sizeof(restarted);
        p.restart_interval = restart;
        p.encode_mode = mode;
        JpegEncOutputInfo out{};
        Require(sceJpegEncEncode(handle, &p, &out) == static_cast<std::int32_t>(out.size));
        Require(IsJpeg(restarted, out.size) && out.height == wideHeight);
        const auto decoded = Decoder::Jpeg::DecodeScaled({restarted, out.size}, 1);
        Require(decoded.has_value() && decoded->width == wideWidth && decoded->height == wideHeight);
        return std::pair{ReadRestart(restarted, out.size), decoded->pixels};
    };

    const auto plain420 = encodeWide(2, 0, false);
    Require(plain420.first == std::pair{0, 0});
    const auto blocks420 = encodeWide(2, 2, false);
    Require(blocks420.first == std::pair{2, 2});
    Require(blocks420.second == plain420.second);
    const auto rows420 = encodeWide(2, -1, false);
    Require(rows420.first == std::pair{3, 1});
    Require(rows420.second == plain420.second);
    const auto plain422 = encodeWide(1, 0, false);
    const auto rows422 = encodeWide(1, -1, false);
    Require(rows422.first == std::pair{3, 3});
    Require(rows422.second == plain422.second);
    const auto blocks422 = encodeWide(1, 5, false);
    Require(blocks422.first == std::pair{5, 2});
    Require(blocks422.second == plain422.second);
    const auto plainGray = encodeWide(0, 0, true);
    const auto rowsGray = encodeWide(0, -1, true);
    Require(rowsGray.first == std::pair{6, 3});
    Require(rowsGray.second == plainGray.second);
    const auto blocksGray = encodeWide(0, 0xFFFF, true);
    Require(blocksGray.first == std::pair{0xFFFF, 0});
    Require(blocksGray.second == plainGray.second);
    Require(encodeWide(2, 2, false, 1) == blocks420);
    Require(encodeWide(1, -1, false, 1) == rows422);
    Require(encodeWide(0, -1, true, 1) == rowsGray);

    constexpr std::array<std::uint8_t, 20> aviHeader{
        0xFF, 0xD8, 0xFF, 0xE0, 0, 16, 'A', 'V', 'I', '1', 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    };
    for (auto p : {rgba, bgra, yuv, y8}) {
        JpegEncOutputInfo still{};
        Require(sceJpegEncEncode(handle, &p, &still) == static_cast<std::int32_t>(still.size));
        Require(IsJpeg(jpeg, still.size));
        const auto tableBytes = HuffmanTableBytes(jpeg, still.size);
        Require(tableBytes > 0 && still.size > aviHeader.size() + tableBytes);
        const auto stillImage = Decoder::Jpeg::DecodeScaled({jpeg, still.size}, 1);
        Require(stillImage.has_value());

        std::vector<std::uint8_t> motion(still.size, 0xA5);
        p.jpeg = motion.data();
        p.jpeg_size = static_cast<std::uint32_t>(still.size - tableBytes);
        p.encode_mode = 1;
        JpegEncOutputInfo frame{};
        errno = 71;
        Require(sceJpegEncEncode(handle, &p, &frame) == static_cast<std::int32_t>(p.jpeg_size) && errno == 71);
        Require(frame.size == p.jpeg_size && frame.height == still.height);
        Require(IsJpeg(motion.data(), frame.size));
        Require(std::equal(aviHeader.begin(), aviHeader.end(), motion.begin()));
        Require(HuffmanTableBytes(motion.data(), frame.size) == 0);
        Require(std::all_of(motion.begin() + frame.size, motion.end(), [](auto value) { return value == 0xA5; }));
        const std::span<const std::uint8_t> encoded(motion.data(), frame.size);
        const auto frameImage = Decoder::Jpeg::DecodeScaled(encoded, 1);
        Require(frameImage.has_value());
        Require(frameImage->height == stillImage->height && frameImage->width == stillImage->width);
        Require(frameImage->channels == stillImage->channels && frameImage->pixels == stillImage->pixels);

        const auto full = Decoder::Jpeg::Decode(encoded);
        Require(full && full->width == stillImage->width && full->height == stillImage->height);
        Require(full->channels == stillImage->channels && full->pixels == stillImage->pixels);
        const auto format = stillImage->channels == 1 ? Decoder::Jpeg::PixelFormat::Gray : Decoder::Jpeg::PixelFormat::Rgb;
        std::vector<std::uint8_t> packed(stillImage->pixels.size());
        std::uint32_t width = 0, height = 0, channels = 0;
        Require(Decoder::Jpeg::DecodeInto(encoded, 1, format, packed, 0, width, height, channels));
        Require(width == stillImage->width && height == stillImage->height && channels == stillImage->channels);
        Require(packed == stillImage->pixels);

        const auto original = Decoder::Jpeg::Decode({jpeg, still.size});
        Require(original.has_value());
        std::vector<std::uint8_t> complete(jpeg, jpeg + still.size);
        std::copy(aviHeader.begin(), aviHeader.end(), complete.begin());
        const auto withTables = Decoder::Jpeg::Decode(complete);
        Require(withTables && withTables->pixels == original->pixels);
        Require(Decoder::Jpeg::DecodeInto(complete, 1, format, packed, 0, width, height, channels));
        Require(packed == original->pixels);

        --p.jpeg_size;
        frame = {123, 456};
        std::fill(motion.begin(), motion.end(), 0xA5);
        Require(sceJpegEncEncode(handle, &p, &frame) == invalidSize);
        Require(frame.size == 123 && frame.height == 456);
        Require(std::all_of(motion.begin(), motion.end(), [](auto value) { return value == 0xA5; }));
    }

    Require(sceJpegEncDelete(handle) == 0);

    GuardedMemory workMem(0x800 + 32);
    GuardedMemory smallMem(1);

    errno = 71;
    Require(sceJpegEncQueryMemorySize(&badSize) == invalidSize && errno == 71);
    errno = 71;
    Require(sceJpegEncQueryMemorySize(&badAttr) == invalidParam && errno == 71);
    errno = 71;
    Require(sceJpegEncQueryMemorySize(reinterpret_cast<const JpegEncCreateParam*>(smallMem.GuardStart() - 4)) == invalidAddr && errno == 71);

    void* guardHandle = nullptr;
    errno = 71;
    Require(sceJpegEncCreate(&badSize, workMem.Data(), 0x800, &guardHandle) == invalidSize && errno == 71);
    errno = 71;
    Require(sceJpegEncCreate(&badAttr, workMem.Data(), 0x800, &guardHandle) == invalidParam && errno == 71);
    errno = 71;
    Require(sceJpegEncCreate(&param, workMem.Data(), 0x7FF, &guardHandle) == invalidSize && errno == 71);
    errno = 71;
    Require(sceJpegEncCreate(&param, workMem.GuardStart() - 16, 0x800, &guardHandle) == invalidAddr && errno == 71);
    workMem.Protect(true);
    errno = 71;
    Require(sceJpegEncCreate(&param, workMem.Data(), 0x800, &guardHandle) == invalidAddr && errno == 71);
    workMem.Protect(false);
    smallMem.Protect(true);
    errno = 71;
    Require(sceJpegEncCreate(&param, workMem.Data(), 0x800, reinterpret_cast<void**>(smallMem.Data())) == invalidAddr && errno == 71);
    smallMem.Protect(false);
    errno = 71;
    Require(sceJpegEncCreate(&param, workMem.Data(), 0x800, reinterpret_cast<void**>(smallMem.GuardStart() - 4)) == invalidAddr && errno == 71);
    Require(guardHandle == nullptr);

    errno = 71;
    Require(sceJpegEncCreate(&param, workMem.Data(), 0x800, &guardHandle) == 0 && errno == 71);
    workMem.Protect(true);
    errno = 71;
    Require(sceJpegEncDelete(guardHandle) == invalidAddr && errno == 71);
    workMem.Protect(false);

    std::vector<unsigned char> sentinelJpeg(sizeof(jpeg), 0xA5);
    JpegEncEncodeParam atomicParam = ValidEncodeParam();
    atomicParam.jpeg = sentinelJpeg.data();
    atomicParam.jpeg_size = static_cast<std::uint32_t>(sentinelJpeg.size());

    errno = 71;
    Require(sceJpegEncEncode(guardHandle, &atomicParam, reinterpret_cast<JpegEncOutputInfo*>(0x10)) == invalidAddr && errno == 71);
    Require(std::all_of(sentinelJpeg.begin(), sentinelJpeg.end(), [](unsigned char b) { return b == 0xA5; }));

    smallMem.Protect(true);
    errno = 71;
    Require(sceJpegEncEncode(guardHandle, &atomicParam, reinterpret_cast<JpegEncOutputInfo*>(smallMem.Data())) == invalidAddr && errno == 71);
    Require(std::all_of(sentinelJpeg.begin(), sentinelJpeg.end(), [](unsigned char b) { return b == 0xA5; }));
    smallMem.Protect(false);

    std::memset(smallMem.GuardStart() - 4, 0xA5, 4);
    errno = 71;
    Require(sceJpegEncEncode(guardHandle, &atomicParam, reinterpret_cast<JpegEncOutputInfo*>(smallMem.GuardStart() - 4)) == invalidAddr && errno == 71);
    Require(std::all_of(sentinelJpeg.begin(), sentinelJpeg.end(), [](unsigned char b) { return b == 0xA5; }));
    Require(std::all_of(smallMem.GuardStart() - 4, smallMem.GuardStart(), [](std::uint8_t b) { return b == 0xA5; }));

    JpegEncOutputInfo untouchedInfo{123, 456};
    std::memset(smallMem.GuardStart() - 16, 0xA5, 16);
    JpegEncEncodeParam guardDestParam = atomicParam;
    guardDestParam.jpeg = smallMem.GuardStart() - 16;
    errno = 71;
    Require(sceJpegEncEncode(guardHandle, &guardDestParam, &untouchedInfo) == invalidAddr && errno == 71);
    Require(untouchedInfo.size == 123 && untouchedInfo.height == 456);
    Require(std::all_of(smallMem.GuardStart() - 16, smallMem.GuardStart(), [](std::uint8_t b) { return b == 0xA5; }));

    JpegEncOutputInfo validInfo{};
    errno = 71;
    const std::int32_t encodedSize = sceJpegEncEncode(guardHandle, &atomicParam, &validInfo);
    Require(errno == 71 && encodedSize > 0 && validInfo.size == static_cast<std::uint32_t>(encodedSize) && IsJpeg(sentinelJpeg.data(), validInfo.size));

    atomicParam.encode_mode = 1;
    std::fill(sentinelJpeg.begin(), sentinelJpeg.end(), 0xA5);
    errno = 71;
    Require(sceJpegEncEncode(guardHandle, &atomicParam, reinterpret_cast<JpegEncOutputInfo*>(0x10)) == invalidAddr && errno == 71);
    Require(std::all_of(sentinelJpeg.begin(), sentinelJpeg.end(), [](unsigned char b) { return b == 0xA5; }));
    Require(sceJpegEncEncode(guardHandle, &atomicParam, nullptr) > 0 && errno == 71);

    errno = 71;
    Require(sceJpegEncDelete(guardHandle) == 0 && errno == 71);
    errno = 71;
    Require(sceJpegEncDelete(guardHandle) == invalidHandle && errno == 71);

    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    return 0;
}
