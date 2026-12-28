#include "prx/libSceJpegDec/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "Decoder/Jpeg.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <source_location>
#include <stdexcept>
#include <algorithm>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static_assert(sizeof(JpegDecCreateParam) == 0xC);
static_assert(sizeof(JpegDecParseParam) == 0x10);
static_assert(offsetof(JpegDecParseParam, jpeg_mem_size) == 0x8 && offsetof(JpegDecParseParam, decode_mode) == 0xC && offsetof(JpegDecParseParam, down_scale) == 0xE);
static_assert(sizeof(JpegDecDecodeParam) == 0x30);
static_assert(offsetof(JpegDecDecodeParam, coefficient_mem_addr) == 0x10 && offsetof(JpegDecDecodeParam, jpeg_mem_size) == 0x18);
static_assert(offsetof(JpegDecDecodeParam, image_mem_size) == 0x1C && offsetof(JpegDecDecodeParam, coefficient_mem_size) == 0x20);
static_assert(offsetof(JpegDecDecodeParam, decode_mode) == 0x24 && offsetof(JpegDecDecodeParam, down_scale) == 0x26);
static_assert(offsetof(JpegDecDecodeParam, pixel_format) == 0x28 && offsetof(JpegDecDecodeParam, alpha_value) == 0x2A && offsetof(JpegDecDecodeParam, image_pitch) == 0x2C);
static_assert(sizeof(JpegDecImageInfo) == 0x24);
static_assert(offsetof(JpegDecImageInfo, color_space) == 0x8 && offsetof(JpegDecImageInfo, component_number) == 0xA);
static_assert(offsetof(JpegDecImageInfo, component_id) == 0xC && offsetof(JpegDecImageInfo, sampling_factor) == 0x10);
static_assert(offsetof(JpegDecImageInfo, coefficient_mem_size) == 0x14 && offsetof(JpegDecImageInfo, suitable_csc_attribute) == 0x18);
static_assert(offsetof(JpegDecImageInfo, output_image_width) == 0x1C && offsetof(JpegDecImageInfo, output_image_height) == 0x20);

static void ClobberErrno(std::uintptr_t, std::size_t) { errno = 99; }

static void* gTamperContext = nullptr;
static std::uintptr_t gWatchReadStart = 0;
static std::uintptr_t gWatchReadEnd = 0;

static void TamperContextOnRead(std::uintptr_t address, std::size_t) {
    errno = 99;
    if (gTamperContext && address >= gWatchReadStart && address < gWatchReadEnd) {
        std::memset(static_cast<std::uint8_t*>(gTamperContext) + sizeof(void*), 0, 24);
    }
}

static void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "%s:%u: JPEG decoder assertion failed\n", location.file_name(), location.line());
    std::abort();
}

template<typename TFunction>
static bool ThrowsRuntimeError(TFunction function) {
    try {
        function();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

static std::vector<std::uint8_t> TestJpeg(std::uint32_t width, std::uint32_t height, std::uint32_t channels) {
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width) * height * channels);
    for (std::size_t i = 0; i < pixels.size(); ++i) pixels[i] = static_cast<std::uint8_t>(10 + i * 13);
    return Decoder::Jpeg::Encode(pixels, width, height, channels, 90);
}

static JpegDecDecodeParam DecodeParam(const std::vector<std::uint8_t>& jpeg, std::vector<std::uint8_t>& image, std::uint32_t pitch) {
    JpegDecDecodeParam param{};
    param.jpeg_mem_addr = jpeg.data();
    param.image_mem_addr = image.data();
    param.coefficient_mem_addr = nullptr;
    param.jpeg_mem_size = static_cast<std::uint32_t>(jpeg.size());
    param.image_mem_size = static_cast<std::uint32_t>(image.size());
    param.coefficient_mem_size = 0;
    param.decode_mode = 0;
    param.down_scale = 1;
    param.pixel_format = 0;
    param.alpha_value = 0xFF;
    param.image_pitch = pitch;
    return param;
}

struct StreamFeed {
    const std::uint8_t* data;
    std::size_t remaining;
};

static std::int32_t APS5_VABI FeedStream(JpegDecInputChunk* chunk, void* arg) {
    auto* feed = static_cast<StreamFeed*>(arg);
    if (!chunk || !feed) return -1;
    chunk->data = feed->data;
    chunk->size = static_cast<std::uint32_t>(feed->remaining);
    feed->remaining = 0;
    return 0;
}

class GuardedPage {
public:
    explicit GuardedPage(std::size_t minBytes) {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        pageCount = (minBytes + pageSize - 1) / pageSize;
        data = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, pageCount * pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(data != nullptr);
#else
        const long size = sysconf(_SC_PAGESIZE);
        Require(size > 0);
        pageSize = static_cast<std::size_t>(size);
        pageCount = (minBytes + pageSize - 1) / pageSize;
        data = static_cast<std::uint8_t*>(mmap(nullptr, pageCount * pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        Require(data != MAP_FAILED);
#endif
        std::memset(data, 0xA5, pageCount * pageSize);
    }

    ~GuardedPage() {
#ifdef _WIN32
        Require(VirtualFree(data, 0, MEM_RELEASE) != 0);
#else
        Require(munmap(data, pageCount * pageSize) == 0);
#endif
    }

    GuardedPage(const GuardedPage&) = delete;
    GuardedPage& operator=(const GuardedPage&) = delete;

    void ProtectPage(std::size_t index, bool readOnly) {
        Require(index < pageCount);
        std::uint8_t* const page = data + index * pageSize;
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(page, pageSize, readOnly ? PAGE_READONLY : PAGE_READWRITE, &previous) != 0);
#else
        Require(mprotect(page, pageSize, readOnly ? PROT_READ : PROT_READ | PROT_WRITE) == 0);
#endif
    }

    std::uint8_t* Data() const { return data; }
    std::size_t PageSize() const { return pageSize; }

private:
    std::uint8_t* data = nullptr;
    std::size_t pageSize = 0;
    std::size_t pageCount = 0;
};

struct RollbackHookState {
    GuardedPage* handlePage = nullptr;
    GuardedPage* workPage = nullptr;
    std::uintptr_t targetAddress = 0;
    std::uintptr_t contextAddress = 0;
    bool protectWorkOnHandleWrite = false;
    bool toggleWorkPage = false;
    bool keepWorkReadOnly = false;
    bool sawContextWrite = false;
    std::size_t workWriteCount = 0;
};

static RollbackHookState gRollbackHook{};

static void RollbackWriteHook(std::uintptr_t address, std::size_t) {
    errno = 99;
    if ((gRollbackHook.toggleWorkPage || gRollbackHook.keepWorkReadOnly) && gRollbackHook.workPage && address == gRollbackHook.targetAddress) {
        const std::size_t count = gRollbackHook.workWriteCount++;
        if (count == 0) gRollbackHook.workPage->ProtectPage(0, true);
        else if (gRollbackHook.toggleWorkPage && count == 1) gRollbackHook.workPage->ProtectPage(0, false);
        return;
    }
    if (gRollbackHook.contextAddress != 0 && address == gRollbackHook.contextAddress) {
        gRollbackHook.sawContextWrite = true;
        return;
    }
    if (gRollbackHook.handlePage && address == gRollbackHook.targetAddress && gRollbackHook.sawContextWrite) {
        gRollbackHook.handlePage->ProtectPage(0, true);
        if (gRollbackHook.protectWorkOnHandleWrite && gRollbackHook.workPage) {
            gRollbackHook.workPage->ProtectPage(0, true);
        }
    }
}

static void CheckCreatePreservesLiveContext(const std::vector<std::uint8_t>& jpeg, const Decoder::Jpeg::Image& reference,
                                            const JpegDecCreateParam& param, std::int32_t memorySize) {
    constexpr std::int32_t invalidAddr = static_cast<std::int32_t>(0x80650001);
    const JpegDecCreateParam replacementParam{sizeof(JpegDecCreateParam), 2, param.max_image_width * 2};
    const std::int32_t replacementSize = sceJpegDecQueryMemorySize(&replacementParam);
    Require(replacementSize > memorySize);
    const std::size_t allocSize = static_cast<std::size_t>(replacementSize) + 16384;

    GuardedPage handlePage(8192);
    handlePage.ProtectPage(1, true);
    auto* const handleSlot = handlePage.Data();
    auto* const straddlingHandle = handlePage.Data() + handlePage.PageSize() - 4;

    {
        GuardedPage work(allocSize);
        auto* const ctxAddr = work.Data();
        Require(reinterpret_cast<std::uintptr_t>(ctxAddr) % 32 == 0);
        Require(sceJpegDecCreate(&param, ctxAddr, static_cast<std::uint32_t>(memorySize), reinterpret_cast<void**>(handleSlot)) == 0);
        void* liveHandle = nullptr;
        std::memcpy(&liveHandle, handleSlot, sizeof(liveHandle));
        std::array<std::uint8_t, 24> expectedContext{};
        std::memcpy(expectedContext.data(), ctxAddr, expectedContext.size());

        StreamFeed feed{jpeg.data(), jpeg.size()};
        JpegDecInputControlParam streamParam{};
        streamParam.input = FeedStream;
        streamParam.input_argument = &feed;
        streamParam.operation = 0x10;
        streamParam.down_scale = 1;
        JpegDecImageInfo info{};
        Require(sceJpegDecDecodeWithInputControl(liveHandle, &streamParam, &info) == 0);

        errno = 71;
        Require(sceJpegDecCreate(&replacementParam, ctxAddr, static_cast<std::uint32_t>(replacementSize), reinterpret_cast<void**>(straddlingHandle)) == invalidAddr);
        Require(errno == 71);
        Require(std::memcmp(ctxAddr, expectedContext.data(), expectedContext.size()) == 0);

        work.ProtectPage(0, true);
        errno = 71;
        Require(sceJpegDecCreate(&replacementParam, ctxAddr, static_cast<std::uint32_t>(replacementSize), reinterpret_cast<void**>(handleSlot)) == invalidAddr);
        Require(errno == 71);
        work.ProtectPage(0, false);
        Require(std::memcmp(ctxAddr, expectedContext.data(), expectedContext.size()) == 0);

        std::vector<std::uint8_t> streamImage(7 * 5 * 4, 0xCC);
        streamParam.operation = 0x20;
        streamParam.image_mem_addr = streamImage.data();
        streamParam.image_mem_size = static_cast<std::uint32_t>(streamImage.size());
        streamParam.pixel_format = 0;
        streamParam.alpha_value = 0xFF;
        streamParam.image_pitch = 7 * 4;
        Require(sceJpegDecDecodeWithInputControl(liveHandle, &streamParam, nullptr) == static_cast<std::int32_t>(7 << 16 | 5));
        for (std::size_t c = 0; c < 3; ++c) Require(streamImage[c] == reference.pixels[c]);
        Require(streamImage[3] == 0xFF);
        Require(sceJpegDecDelete(liveHandle) == 0);
    }

    {
        GuardedPage work(allocSize);
        auto* const ctxAddr = work.Data();
        Require(sceJpegDecCreate(&param, ctxAddr, static_cast<std::uint32_t>(memorySize), reinterpret_cast<void**>(handleSlot)) == 0);
        void* liveHandle = nullptr;
        std::memcpy(&liveHandle, handleSlot, sizeof(liveHandle));
        std::array<std::uint8_t, 24> expectedContext{};
        std::memcpy(expectedContext.data(), ctxAddr, expectedContext.size());

        StreamFeed feed{jpeg.data(), jpeg.size()};
        JpegDecInputControlParam streamParam{};
        streamParam.input = FeedStream;
        streamParam.input_argument = &feed;
        streamParam.operation = 0x10;
        streamParam.down_scale = 1;
        JpegDecImageInfo info{};
        Require(sceJpegDecDecodeWithInputControl(liveHandle, &streamParam, &info) == 0);

        gRollbackHook = RollbackHookState{&handlePage, nullptr, reinterpret_cast<std::uintptr_t>(handleSlot), reinterpret_cast<std::uintptr_t>(ctxAddr), false, false, false, false, 0};
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(RollbackWriteHook);
        errno = 71;
        Require(sceJpegDecCreate(&replacementParam, ctxAddr, static_cast<std::uint32_t>(replacementSize), reinterpret_cast<void**>(handleSlot)) == invalidAddr);
        Require(errno == 71);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ClobberErrno);
        gRollbackHook = {};
        handlePage.ProtectPage(0, false);
        Require(std::memcmp(ctxAddr, expectedContext.data(), expectedContext.size()) == 0);

        std::vector<std::uint8_t> streamImage(7 * 5 * 4, 0xCC);
        streamParam.operation = 0x20;
        streamParam.image_mem_addr = streamImage.data();
        streamParam.image_mem_size = static_cast<std::uint32_t>(streamImage.size());
        streamParam.pixel_format = 0;
        streamParam.alpha_value = 0xFF;
        streamParam.image_pitch = 7 * 4;
        Require(sceJpegDecDecodeWithInputControl(liveHandle, &streamParam, nullptr) == static_cast<std::int32_t>(7 << 16 | 5));
        Require(sceJpegDecDelete(liveHandle) == 0);
    }

    {
        GuardedPage work(allocSize);
        auto* const ctxAddr = work.Data();
        Require(sceJpegDecCreate(&param, ctxAddr, static_cast<std::uint32_t>(memorySize), reinterpret_cast<void**>(handleSlot)) == 0);
        void* liveHandle = nullptr;
        std::memcpy(&liveHandle, handleSlot, sizeof(liveHandle));

        StreamFeed feed{jpeg.data(), jpeg.size()};
        JpegDecInputControlParam streamParam{};
        streamParam.input = FeedStream;
        streamParam.input_argument = &feed;
        streamParam.operation = 0x10;
        streamParam.down_scale = 1;
        JpegDecImageInfo info{};
        Require(sceJpegDecDecodeWithInputControl(liveHandle, &streamParam, &info) == 0);

        gRollbackHook = RollbackHookState{&handlePage, &work, reinterpret_cast<std::uintptr_t>(handleSlot), reinterpret_cast<std::uintptr_t>(ctxAddr), true, false, false, false, 0};
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(RollbackWriteHook);
        errno = 71;
        Require(sceJpegDecCreate(&replacementParam, ctxAddr, static_cast<std::uint32_t>(replacementSize), reinterpret_cast<void**>(handleSlot)) == invalidAddr);
        Require(errno == 71);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ClobberErrno);
        gRollbackHook = {};
        work.ProtectPage(0, false);
        handlePage.ProtectPage(0, false);

        std::vector<std::uint8_t> streamImage(7 * 5 * 4, 0xCC);
        streamParam.operation = 0x20;
        streamParam.image_mem_addr = streamImage.data();
        streamParam.image_mem_size = static_cast<std::uint32_t>(streamImage.size());
        streamParam.pixel_format = 0;
        streamParam.alpha_value = 0xFF;
        streamParam.image_pitch = 7 * 4;
        Require(ThrowsRuntimeError([&] { static_cast<void>(sceJpegDecDecodeWithInputControl(liveHandle, &streamParam, nullptr)); }));
        Require(sceJpegDecDelete(liveHandle) == 0);
    }

    {
        GuardedPage work(allocSize);
        auto* const ctxAddr = work.Data();
        Require(sceJpegDecCreate(&param, ctxAddr, static_cast<std::uint32_t>(memorySize), reinterpret_cast<void**>(handleSlot)) == 0);
        void* liveHandle = nullptr;
        std::memcpy(&liveHandle, handleSlot, sizeof(liveHandle));
        std::array<std::uint8_t, 24> expectedContext{};
        std::memcpy(expectedContext.data(), ctxAddr, expectedContext.size());

        StreamFeed feed{jpeg.data(), jpeg.size()};
        JpegDecInputControlParam streamParam{};
        streamParam.input = FeedStream;
        streamParam.input_argument = &feed;
        streamParam.operation = 0x10;
        streamParam.down_scale = 1;
        JpegDecImageInfo info{};
        Require(sceJpegDecDecodeWithInputControl(liveHandle, &streamParam, &info) == 0);

        gRollbackHook = RollbackHookState{nullptr, &work, reinterpret_cast<std::uintptr_t>(ctxAddr), 0, false, true, false, false, 0};
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(RollbackWriteHook);
        errno = 71;
        Require(sceJpegDecCreate(&replacementParam, ctxAddr, static_cast<std::uint32_t>(replacementSize), reinterpret_cast<void**>(handleSlot)) == invalidAddr);
        Require(errno == 71);
        const std::size_t writeAttempts = gRollbackHook.workWriteCount;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ClobberErrno);
        gRollbackHook = {};
        work.ProtectPage(0, false);
        Require(writeAttempts == 2);
        Require(std::memcmp(ctxAddr, expectedContext.data(), expectedContext.size()) == 0);

        std::vector<std::uint8_t> streamImage(7 * 5 * 4, 0xCC);
        streamParam.operation = 0x20;
        streamParam.image_mem_addr = streamImage.data();
        streamParam.image_mem_size = static_cast<std::uint32_t>(streamImage.size());
        streamParam.pixel_format = 0;
        streamParam.alpha_value = 0xFF;
        streamParam.image_pitch = 7 * 4;
        Require(sceJpegDecDecodeWithInputControl(liveHandle, &streamParam, nullptr) == static_cast<std::int32_t>(7 << 16 | 5));
        Require(sceJpegDecDelete(liveHandle) == 0);
    }

    {
        GuardedPage work(allocSize);
        auto* const ctxAddr = work.Data();
        Require(sceJpegDecCreate(&param, ctxAddr, static_cast<std::uint32_t>(memorySize), reinterpret_cast<void**>(handleSlot)) == 0);
        void* liveHandle = nullptr;
        std::memcpy(&liveHandle, handleSlot, sizeof(liveHandle));
        std::array<std::uint8_t, 24> expectedContext{};
        std::memcpy(expectedContext.data(), ctxAddr, expectedContext.size());

        StreamFeed feed{jpeg.data(), jpeg.size()};
        JpegDecInputControlParam streamParam{};
        streamParam.input = FeedStream;
        streamParam.input_argument = &feed;
        streamParam.operation = 0x10;
        streamParam.down_scale = 1;
        JpegDecImageInfo info{};
        Require(sceJpegDecDecodeWithInputControl(liveHandle, &streamParam, &info) == 0);

        gRollbackHook = RollbackHookState{nullptr, &work, reinterpret_cast<std::uintptr_t>(ctxAddr), 0, false, false, true, false, 0};
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(RollbackWriteHook);
        errno = 71;
        Require(sceJpegDecCreate(&replacementParam, ctxAddr, static_cast<std::uint32_t>(replacementSize), reinterpret_cast<void**>(handleSlot)) == invalidAddr);
        Require(errno == 71);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ClobberErrno);
        gRollbackHook = {};
        work.ProtectPage(0, false);
        Require(std::memcmp(ctxAddr, expectedContext.data(), expectedContext.size()) == 0);

        std::vector<std::uint8_t> streamImage(7 * 5 * 4, 0xCC);
        streamParam.operation = 0x20;
        streamParam.image_mem_addr = streamImage.data();
        streamParam.image_mem_size = static_cast<std::uint32_t>(streamImage.size());
        streamParam.pixel_format = 0;
        streamParam.alpha_value = 0xFF;
        streamParam.image_pitch = 7 * 4;
        Require(sceJpegDecDecodeWithInputControl(liveHandle, &streamParam, nullptr) == static_cast<std::int32_t>(7 << 16 | 5));
        Require(sceJpegDecDelete(liveHandle) == 0);
    }
}

int main() {
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(ClobberErrno);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ClobberErrno);
    constexpr std::int32_t invalidAddr = static_cast<std::int32_t>(0x80650001);
    constexpr std::int32_t invalidSize = static_cast<std::int32_t>(0x80650002);
    constexpr std::int32_t invalidParam = static_cast<std::int32_t>(0x80650003);
    constexpr std::int32_t invalidHandle = static_cast<std::int32_t>(0x80650004);
    constexpr std::int32_t invalidData = static_cast<std::int32_t>(0x80650010);

    const std::vector<std::uint8_t> jpeg = TestJpeg(7, 5, 3);
    JpegDecImageInfo info{};
    const JpegDecParseParam parseParam{jpeg.data(), static_cast<std::uint32_t>(jpeg.size()), 0, 1};
    Require(sceJpegDecParseHeader(nullptr, &info) == invalidAddr);
    errno = 71;
    Require(sceJpegDecParseHeader(reinterpret_cast<const JpegDecParseParam*>(0x10), &info) == invalidAddr);
    Require(errno == 71);
    errno = 71;
    Require(sceJpegDecParseHeader(&parseParam, reinterpret_cast<JpegDecImageInfo*>(0x10)) == invalidAddr);
    Require(errno == 71);
    Require(sceJpegDecParseHeader(&parseParam, nullptr) == invalidAddr);
    const JpegDecParseParam emptyParam{nullptr, 0, 0, 1};
    Require(sceJpegDecParseHeader(&emptyParam, &info) == invalidAddr);
    const JpegDecParseParam badParseJpeg{reinterpret_cast<const void*>(0x10), static_cast<std::uint32_t>(jpeg.size()), 0, 1};
    Require(sceJpegDecParseHeader(&badParseJpeg, &info) == invalidAddr);
    for (const std::uint16_t downScale : {std::uint16_t{0}, std::uint16_t{3}, std::uint16_t{16}}) {
        const JpegDecParseParam unknownScaleParse{jpeg.data(), static_cast<std::uint32_t>(jpeg.size()), 0, downScale};
        Require(sceJpegDecParseHeader(&unknownScaleParse, &info) == invalidParam);
    }
    const JpegDecParseParam otherModeParse{jpeg.data(), static_cast<std::uint32_t>(jpeg.size()), 1, 1};
    Require(ThrowsRuntimeError([&] { sceJpegDecParseHeader(&otherModeParse, &info); }));
    for (const auto [downScale, outputWidth, outputHeight] : {std::array<std::uint32_t, 3>{2, 4, 3}, std::array<std::uint32_t, 3>{4, 2, 2}, std::array<std::uint32_t, 3>{8, 1, 1}}) {
        const JpegDecParseParam downScaledParse{jpeg.data(), static_cast<std::uint32_t>(jpeg.size()), 0, static_cast<std::uint16_t>(downScale)};
        info = {};
        Require(sceJpegDecParseHeader(&downScaledParse, &info) == 0);
        Require(info.image_width == 7 && info.image_height == 5 && info.component_number == 3);
        Require(info.output_image_width == outputWidth && info.output_image_height == outputHeight);
    }
    const std::vector<std::uint8_t> grayJpeg = TestJpeg(3, 2, 1);
    const JpegDecParseParam grayParse{grayJpeg.data(), static_cast<std::uint32_t>(grayJpeg.size()), 0, 1};
    Require(sceJpegDecParseHeader(&grayParse, &info) == 0);
    Require(info.image_width == 3 && info.image_height == 2 && info.component_number == 1);
    Require(info.color_space == 2 && info.component_id[0] == 1 && info.sampling_factor[0] == 0x11);
    Require(info.component_id[1] == 0 && info.sampling_factor[1] == 0);
    Require(sceJpegDecParseHeader(&parseParam, &info) == 0);
    Require(info.image_width == 7 && info.image_height == 5 && info.component_number == 3);
    Require(info.output_image_width == 7 && info.output_image_height == 5);
    Require(info.coefficient_mem_size == 0 && info.suitable_csc_attribute == 1);
    Require(info.color_space == 1);
    for (std::uint32_t i = 0; i < 3; ++i) Require(info.component_id[i] == i + 1 && info.sampling_factor[i] == 0x11);
    std::vector<std::uint8_t> progressiveHeader = jpeg;
    bool changedFrame = false;
    for (std::size_t offset = 2; offset + 3 < progressiveHeader.size();) {
        const std::uint8_t marker = progressiveHeader[offset + 1];
        const std::size_t length = (static_cast<std::size_t>(progressiveHeader[offset + 2]) << 8) | progressiveHeader[offset + 3];
        if (marker == 0xC0) {
            progressiveHeader[offset + 1] = 0xC2;
            changedFrame = true;
            break;
        }
        offset += 2 + length;
    }
    Require(changedFrame);
    const JpegDecParseParam progressiveParse{progressiveHeader.data(), static_cast<std::uint32_t>(progressiveHeader.size()), 0, 1};
    Require(sceJpegDecParseHeader(&progressiveParse, &info) == 0);
    Require(info.coefficient_mem_size == 448);
    std::vector<std::uint8_t> hugeProgressive = progressiveHeader;
    for (std::size_t offset = 2; offset + 8 < hugeProgressive.size();) {
        if (hugeProgressive[offset + 1] == 0xC2) {
            hugeProgressive[offset + 5] = hugeProgressive[offset + 6] = hugeProgressive[offset + 7] = hugeProgressive[offset + 8] = 0xFF;
            break;
        }
        offset += 2 + ((static_cast<std::size_t>(hugeProgressive[offset + 2]) << 8) | hugeProgressive[offset + 3]);
    }
    const JpegDecParseParam hugeParse{hugeProgressive.data(), static_cast<std::uint32_t>(hugeProgressive.size()), 0, 1};
    info = {};
    Require(sceJpegDecParseHeader(&hugeParse, &info) == static_cast<std::int32_t>(0x80650005));
    Require(sceJpegDecParseHeader(&parseParam, &info) == 0);

    const JpegDecCreateParam param{sizeof(JpegDecCreateParam), info.suitable_csc_attribute, info.image_width};
    errno = 71;
    const std::int32_t memorySize = sceJpegDecQueryMemorySize(&param);
    Require(memorySize == 32128);
    Require(errno == 71);
    const JpegDecCreateParam fullParam{sizeof(JpegDecCreateParam), 2, info.image_width};
    const std::int32_t fullMemorySize = sceJpegDecQueryMemorySize(&fullParam);
    Require(fullMemorySize == 37504);
    for (const std::uint32_t width : {0u, 65536u, UINT32_MAX}) {
        const JpegDecCreateParam badWidth{sizeof(JpegDecCreateParam), 1, width};
        Require(sceJpegDecQueryMemorySize(&badWidth) == invalidParam);
    }
    const JpegDecCreateParam largestWidth{sizeof(JpegDecCreateParam), 1, 65535};
    Require(sceJpegDecQueryMemorySize(&largestWidth) == 3569344);
    Require(sceJpegDecQueryMemorySize(nullptr) == invalidAddr);
    Require(sceJpegDecQueryMemorySize(reinterpret_cast<const JpegDecCreateParam*>(0x10)) == invalidAddr);
    const JpegDecCreateParam badSize{sizeof(JpegDecCreateParam) - 4, 1, 7};
    Require(sceJpegDecQueryMemorySize(&badSize) == invalidSize);
    for (const std::uint32_t attribute : {0u, 3u}) {
        const JpegDecCreateParam badAttribute{sizeof(JpegDecCreateParam), attribute, 7};
        Require(sceJpegDecQueryMemorySize(&badAttribute) == invalidParam);
    }

    std::vector<std::uint8_t> memory(static_cast<std::size_t>(fullMemorySize) + 32);
    void* handle = nullptr;
    Require(sceJpegDecCreate(&param, memory.data(), 0, &handle) == invalidSize);
    Require(sceJpegDecCreate(&param, memory.data(), static_cast<std::uint32_t>(memorySize), nullptr) == invalidAddr);
    Require(sceJpegDecCreate(reinterpret_cast<const JpegDecCreateParam*>(0x10), memory.data(), static_cast<std::uint32_t>(memorySize), &handle) == invalidAddr);
    errno = 71;
    Require(sceJpegDecCreate(&param, memory.data(), static_cast<std::uint32_t>(memorySize), reinterpret_cast<void**>(0x10)) == invalidAddr);
    Require(errno == 71);
    Require(sceJpegDecCreate(&param, reinterpret_cast<void*>(0x10), static_cast<std::uint32_t>(memorySize), &handle) == invalidAddr);
    std::vector<std::uint8_t> unalignedMemory(static_cast<std::size_t>(memorySize) + 64);
    void* unalignedHandle = nullptr;
    std::uint8_t* misalignedAddress = unalignedMemory.data();
    if (reinterpret_cast<std::uintptr_t>(misalignedAddress) % 32 == 0) misalignedAddress += 1;
    Require(sceJpegDecCreate(&param, misalignedAddress, static_cast<std::uint32_t>(memorySize), &unalignedHandle) == 0);
    Require(unalignedHandle != nullptr && reinterpret_cast<std::uintptr_t>(unalignedHandle) % 32 == 0);
    Require(sceJpegDecDelete(unalignedHandle) == 0);
    unalignedHandle = reinterpret_cast<void*>(0x12345678);
    Require(sceJpegDecCreate(&param, reinterpret_cast<void*>(UINTPTR_MAX - 16), static_cast<std::uint32_t>(memorySize), &unalignedHandle) == invalidAddr);
    Require(unalignedHandle == reinterpret_cast<void*>(0x12345678));
    Require(sceJpegDecCreate(&fullParam, memory.data(), static_cast<std::uint32_t>(fullMemorySize), &handle) == 0);
    Require(handle != nullptr && reinterpret_cast<std::uintptr_t>(handle) % 32 == 0);
    Require(sceJpegDecCreate(&param, memory.data(), 0, nullptr) == invalidSize);
    Require(sceJpegDecDelete(nullptr) == invalidHandle);
    Require(sceJpegDecDelete(reinterpret_cast<void*>(0x20)) == invalidHandle);
    Require(sceJpegDecDelete(handle) == 0);

    errno = 71;
    Require(sceJpegDecCreate(&param, memory.data(), static_cast<std::uint32_t>(memorySize), &handle) == 0);
    Require(errno == 71);

    const std::optional<Decoder::Jpeg::Image> reference = Decoder::Jpeg::Decode(jpeg);
    Require(reference && reference->width == 7 && reference->height == 5 && reference->channels == 3);

    std::vector<std::uint8_t> image(7 * 5 * 4, 0xCC);
    JpegDecDecodeParam decodeParam = DecodeParam(jpeg, image, 7 * 4);
    std::vector<std::uint8_t> tallSampling = TestJpeg(31, 5, 3);
    for (std::size_t offset = 2; offset + 3 < tallSampling.size();) {
        const std::uint8_t marker = tallSampling[offset + 1];
        const std::size_t length = (static_cast<std::size_t>(tallSampling[offset + 2]) << 8) | tallSampling[offset + 3];
        if (marker == 0xC0) {
            tallSampling[offset + 11] = 0x14;
            break;
        }
        offset += 2 + length;
    }
    std::vector<std::uint8_t> tallSamplingOutput(31 * 5 * 4);
    JpegDecDecodeParam tallSamplingDecode = DecodeParam(tallSampling, tallSamplingOutput, 0);
    Require(sceJpegDecDecode(handle, &tallSamplingDecode, &info) == static_cast<std::int32_t>(0x80650006));
    JpegDecDecodeParam progressiveDecode = DecodeParam(progressiveHeader, image, 7 * 4);
    Require(sceJpegDecDecode(handle, &progressiveDecode, &info) == static_cast<std::int32_t>(0x80650005));
    std::array<std::uint8_t, 447> insufficientCoefficients{};
    progressiveDecode.coefficient_mem_addr = insufficientCoefficients.data();
    progressiveDecode.coefficient_mem_size = static_cast<std::uint32_t>(insufficientCoefficients.size());
    Require(sceJpegDecDecode(handle, &progressiveDecode, &info) == static_cast<std::int32_t>(0x80650005));
    Require(sceJpegDecDecode(nullptr, &decodeParam, &info) == invalidHandle);
    Require(sceJpegDecDecode(handle, nullptr, &info) == invalidAddr);
    Require(sceJpegDecDecode(reinterpret_cast<void*>(0x20), &decodeParam, &info) == invalidHandle);
    Require(sceJpegDecDecode(handle, reinterpret_cast<const JpegDecDecodeParam*>(0x10), &info) == invalidAddr);
    Require(sceJpegDecDecode(handle, &decodeParam, reinterpret_cast<JpegDecImageInfo*>(0x10)) == invalidAddr);
    JpegDecDecodeParam decodeBadJpeg = decodeParam;
    decodeBadJpeg.jpeg_mem_addr = reinterpret_cast<const void*>(0x10);
    Require(sceJpegDecDecode(handle, &decodeBadJpeg, &info) == invalidAddr);
    JpegDecDecodeParam decodeBadImage = decodeParam;
    decodeBadImage.image_mem_addr = reinterpret_cast<void*>(0x10);
    Require(sceJpegDecDecode(handle, &decodeBadImage, &info) == invalidAddr);
    JpegDecDecodeParam badFormat = decodeParam;
    badFormat.pixel_format = 2;
    Require(sceJpegDecDecode(handle, &badFormat, &info) == invalidParam);
    JpegDecDecodeParam unknownScale = decodeParam;
    unknownScale.down_scale = 3;
    Require(sceJpegDecDecode(handle, &unknownScale, &info) == invalidParam);
    JpegDecDecodeParam invalidOptions = decodeParam;
    invalidOptions.alpha_value = 256;
    Require(sceJpegDecDecode(handle, &invalidOptions, &info) == invalidParam);
    invalidOptions = decodeParam;
    invalidOptions.decode_mode = 2;
    Require(sceJpegDecDecode(handle, &invalidOptions, &info) == invalidParam);
    invalidOptions = decodeParam;
    invalidOptions.image_mem_addr = image.data() + 1;
    Require(sceJpegDecDecode(handle, &invalidOptions, &info) == invalidAddr);
    std::vector<std::uint8_t> invalidAlphaImage(7 * 5 * 4, 0xCC);
    JpegDecDecodeParam invalidAlpha = DecodeParam(jpeg, invalidAlphaImage, 7 * 4);
    invalidAlpha.alpha_value = 0x100;
    Require(sceJpegDecDecode(handle, &invalidAlpha, &info) == invalidParam);
    Require(std::all_of(invalidAlphaImage.begin(), invalidAlphaImage.end(), [](std::uint8_t byte) { return byte == 0xCC; }));
    invalidAlpha.alpha_value = 0xFFFF;
    Require(sceJpegDecDecode(handle, &invalidAlpha, &info) == invalidParam);
    Require(std::all_of(invalidAlphaImage.begin(), invalidAlphaImage.end(), [](std::uint8_t byte) { return byte == 0xCC; }));
    std::vector<std::uint8_t> misalignedImage(7 * 5 * 4 + 1, 0xCC);
    JpegDecDecodeParam misaligned = DecodeParam(jpeg, misalignedImage, 7 * 4);
    misaligned.image_mem_addr = misalignedImage.data() + 1;
    misaligned.image_mem_size = static_cast<std::uint32_t>(misalignedImage.size() - 1);
    Require(sceJpegDecDecode(handle, &misaligned, &info) == invalidAddr);
    Require(std::all_of(misalignedImage.begin(), misalignedImage.end(), [](std::uint8_t byte) { return byte == 0xCC; }));
    JpegDecDecodeParam otherMode = decodeParam;
    otherMode.decode_mode = 1;
    Require(ThrowsRuntimeError([&] { sceJpegDecDecode(handle, &otherMode, &info); }));
    info = {};
    errno = 71;
    Require(sceJpegDecDecode(handle, &decodeParam, &info) == static_cast<std::int32_t>(7 << 16 | 5));
    Require(errno == 71);
    void* savedHandle = handle;
    Require(sceJpegDecCreate(&param, reinterpret_cast<void*>(0x20), static_cast<std::uint32_t>(memorySize), &savedHandle) == invalidAddr);
    Require(savedHandle == handle);
    StreamFeed feed{jpeg.data(), jpeg.size()};
    JpegDecInputControlParam streamParam{};
    streamParam.input = FeedStream;
    streamParam.input_argument = &feed;
    streamParam.operation = 0x10;
    streamParam.down_scale = 1;
    info = {};
    Require(sceJpegDecDecodeWithInputControl(handle, &streamParam, &info) == 0);
    Require(info.image_width == 7 && info.image_height == 5);
    errno = 71;
    Require(sceJpegDecCreate(&param, memory.data(), static_cast<std::uint32_t>(memorySize), reinterpret_cast<void**>(0x10)) == invalidAddr);
    Require(errno == 71);
    std::vector<std::uint8_t> streamImage(7 * 5 * 4, 0xCC);
    streamParam.operation = 0x20;
    streamParam.image_mem_addr = streamImage.data();
    streamParam.image_mem_size = static_cast<std::uint32_t>(streamImage.size());
    streamParam.pixel_format = 0;
    streamParam.alpha_value = 0xFF;
    streamParam.image_pitch = 7 * 4;
    Require(sceJpegDecDecodeWithInputControl(handle, &streamParam, nullptr) == static_cast<std::int32_t>(7 << 16 | 5));
    Require(streamImage[0] == reference->pixels[0] && streamImage[1] == reference->pixels[1] && streamImage[2] == reference->pixels[2] && streamImage[3] == 0xFF);
    Require(sceJpegDecDecode(handle, &decodeParam, &info) == static_cast<std::int32_t>(7 << 16 | 5));
    Require(info.image_width == 7 && info.image_height == 5);
    Require(info.output_image_width == 7 && info.output_image_height == 5);
    for (std::size_t pixel = 0; pixel < 7 * 5; ++pixel) {
        for (std::size_t c = 0; c < 3; ++c) Require(image[pixel * 4 + c] == reference->pixels[pixel * 3 + c]);
        Require(image[pixel * 4 + 3] == 0xFF);
    }

    constexpr std::uint32_t pitch = 7 * 4 + 8;
    std::vector<std::uint8_t> bgra(5 * pitch, 0xEE);
    JpegDecDecodeParam bgraParam = DecodeParam(jpeg, bgra, pitch);
    bgraParam.pixel_format = 1;
    bgraParam.alpha_value = 0x77;
    Require(sceJpegDecDecode(handle, &bgraParam, nullptr) == static_cast<std::int32_t>(7 << 16 | 5));
    for (std::size_t y = 0; y < 5; ++y) {
        for (std::size_t x = 0; x < 7; ++x) {
            const std::uint8_t* pixel = &bgra[y * pitch + x * 4];
            const std::uint8_t* rgba = &image[(y * 7 + x) * 4];
            Require(pixel[0] == rgba[2] && pixel[1] == rgba[1] && pixel[2] == rgba[0] && pixel[3] == 0x77);
        }
    }
    for (std::size_t y = 0; y < 4; ++y) {
        for (std::size_t x = 7 * 4; x < pitch; ++x) Require(bgra[y * pitch + x] == 0xEE);
    }

    const std::vector<std::uint8_t> large = TestJpeg(37, 21, 3);
    std::vector<std::uint8_t> wideOutput(37 * 21 * 4);
    JpegDecDecodeParam wideParam = DecodeParam(large, wideOutput, 0);
    Require(sceJpegDecDecode(handle, &wideParam, nullptr) == static_cast<std::int32_t>(0x80650006));
    const std::vector<std::uint8_t> largeGray = TestJpeg(19, 11, 1);
    for (const auto* source : {&large, &largeGray}) {
        const std::optional<Decoder::Jpeg::Header> sourceHeader = Decoder::Jpeg::ParseHeader(*source);
        Require(sourceHeader.has_value());
        for (const std::uint16_t downScale : {std::uint16_t{2}, std::uint16_t{4}, std::uint16_t{8}}) {
            const std::uint32_t width = (sourceHeader->width + downScale - 1) / downScale;
            const std::uint32_t height = (sourceHeader->height + downScale - 1) / downScale;
            const std::optional<Decoder::Jpeg::Image> scaled = Decoder::Jpeg::DecodeScaled(*source, downScale);
            Require(scaled && scaled->width == width && scaled->height == height);

            std::vector<std::uint8_t> exact(static_cast<std::size_t>(width) * height * 4, 0xCC);
            JpegDecDecodeParam scaledParam = DecodeParam(*source, exact, 0);
            scaledParam.down_scale = downScale;
            info = {};
            Require(sceJpegDecDecode(handle, &scaledParam, &info) == static_cast<std::int32_t>(width << 16 | height));
            Require(info.image_width == sourceHeader->width && info.image_height == sourceHeader->height);
            Require(info.output_image_width == width && info.output_image_height == height);
            for (std::size_t pixel = 0; pixel < static_cast<std::size_t>(width) * height; ++pixel) {
                for (std::size_t c = 0; c < 3; ++c) Require(exact[pixel * 4 + c] == scaled->pixels[pixel * scaled->channels + (scaled->channels == 1 ? 0 : c)]);
                Require(exact[pixel * 4 + 3] == 0xFF);
            }

            const std::uint32_t paddedPitch = width * 4 + 4;
            std::vector<std::uint8_t> padded(height * paddedPitch, 0xEE);
            JpegDecDecodeParam paddedParam = DecodeParam(*source, padded, paddedPitch);
            paddedParam.down_scale = downScale;
            paddedParam.pixel_format = 1;
            Require(sceJpegDecDecode(handle, &paddedParam, nullptr) == static_cast<std::int32_t>(width << 16 | height));
            for (std::size_t y = 0; y < height; ++y) {
                for (std::size_t x = 0; x < width; ++x) {
                    const std::uint8_t* pixel = &padded[y * paddedPitch + x * 4];
                    const std::uint8_t* rgba = &exact[(y * width + x) * 4];
                    Require(pixel[0] == rgba[2] && pixel[1] == rgba[1] && pixel[2] == rgba[0] && pixel[3] == 0xFF);
                }
                if (y + 1 < height) for (std::size_t x = width * 4; x < paddedPitch; ++x) Require(padded[y * paddedPitch + x] == 0xEE);
            }

            std::vector<std::uint8_t> small(exact.size() - 1, 0);
            JpegDecDecodeParam smallParam = DecodeParam(*source, small, 0);
            smallParam.down_scale = downScale;
            Require(sceJpegDecDecode(handle, &smallParam, &info) == invalidSize);
            JpegDecDecodeParam narrowParam = DecodeParam(*source, exact, width * 4 - 1);
            narrowParam.down_scale = downScale;
            Require(sceJpegDecDecode(handle, &narrowParam, &info) == invalidParam);
        }
    }

    const std::vector<std::uint8_t> garbage{0x00, 0x01, 0x02, 0x03};
    const JpegDecParseParam garbageParam{garbage.data(), static_cast<std::uint32_t>(garbage.size()), 0, 1};
    Require(sceJpegDecParseHeader(&garbageParam, &info) == invalidData);
    std::vector<std::uint8_t> garbageOut(64, 0);
    const JpegDecDecodeParam garbageDecode = DecodeParam(garbage, garbageOut, 4 * 4);
    Require(sceJpegDecDecode(handle, &garbageDecode, &info) == invalidData);
    JpegDecDecodeParam garbageScaled = garbageDecode;
    garbageScaled.down_scale = 2;
    Require(sceJpegDecDecode(handle, &garbageScaled, &info) == invalidData);

    errno = 71;
    Require(sceJpegDecDecodeWithInputControl(handle, reinterpret_cast<const JpegDecInputControlParam*>(0x10), &info) == invalidAddr);
    Require(errno == 71);
    {
        std::vector<std::uint8_t> tamperedMemory(static_cast<std::size_t>(memorySize) + 32);
        void* tamperedHandle = nullptr;
        Require(sceJpegDecCreate(&param, tamperedMemory.data(), static_cast<std::uint32_t>(memorySize), &tamperedHandle) == 0);
        std::vector<std::uint8_t> tamperedImage(7 * 5 * 4, 0xCC);
        const JpegDecDecodeParam tamperedDecode = DecodeParam(jpeg, tamperedImage, 7 * 4);
        gTamperContext = tamperedHandle;
        gWatchReadStart = reinterpret_cast<std::uintptr_t>(jpeg.data());
        gWatchReadEnd = gWatchReadStart + jpeg.size();
        GuestArena::GuestArenaSetHostReadHook_nid_no_patch(TamperContextOnRead);
        info = {};
        errno = 71;
        Require(sceJpegDecDecode(tamperedHandle, &tamperedDecode, &info) == static_cast<std::int32_t>(7 << 16 | 5));
        Require(errno == 71);
        gTamperContext = nullptr;
        gWatchReadStart = 0;
        gWatchReadEnd = 0;
        GuestArena::GuestArenaSetHostReadHook_nid_no_patch(ClobberErrno);
        Require(sceJpegDecDelete(tamperedHandle) == 0);
    }
    errno = 71;
    Require(sceJpegDecDelete(handle) == 0);
    Require(errno == 71);
    CheckCreatePreservesLiveContext(jpeg, *reference, param, memorySize);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    return 0;
}
