#include "prx/libSceVideodec2/include/Api.hpp"
#include "prx/libSceVideodec/include/Api.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#include "prx/libc/include/General.hpp"
#include "H264Fixture.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

using namespace SceVideodec;

static_assert(sizeof(PictureInfo) == 112 && sizeof(AvcInfo) == 36);
static_assert(sizeof(ConfigInfo) == 40 && sizeof(ResourceInfo) == 56 && sizeof(Ctrl) == 24);
static_assert(sizeof(SceVideodec2::DecoderConfigInfo) == 40 && sizeof(SceVideodec2::DecoderMemoryInfo) == 72);

namespace {

using namespace SceVideodec;

using namespace H264Fixture;

constexpr int ErrorApiFail = static_cast<int>(0x80C10000);
constexpr int ErrorStructSize = static_cast<int>(0x80C10002);
constexpr int ErrorHandle = static_cast<int>(0x80C10003);
constexpr int ErrorAuSize = static_cast<int>(0x80C10009);
constexpr int ErrorAuPointer = static_cast<int>(0x80C1000A);
constexpr int ErrorFrameBufferSize = static_cast<int>(0x80C1000B);
constexpr int ErrorFrameBufferPointer = static_cast<int>(0x80C1000C);
constexpr int ErrorConfigInfo = static_cast<int>(0x80C1000E);
constexpr int ErrorArgumentPointer = static_cast<int>(0x80C1000F);

constexpr std::uint32_t Pitch = 64;
constexpr std::uint32_t PictureHeight = 48;
constexpr std::size_t FrameBytes = static_cast<std::size_t>(Pitch) * PictureHeight * 3 / 2;

void check(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

class PageTail {
    void* memory = nullptr;
    std::size_t page = 0;
    void* data = nullptr;

public:
    PageTail(const void* source, std::size_t bytes) {
#ifdef _WIN32
        SYSTEM_INFO info;
        GetSystemInfo(&info);
        page = info.dwPageSize;
        memory = VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        check(memory != nullptr, "the guard pages could not be allocated");
        DWORD previous;
        check(VirtualProtect(static_cast<unsigned char*>(memory) + page, page, PAGE_NOACCESS, &previous) != 0, "the guard page could not be protected");
#else
        page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        memory = mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        check(memory != MAP_FAILED, "the guard pages could not be allocated");
        check(mprotect(static_cast<unsigned char*>(memory) + page, page, PROT_NONE) == 0, "the guard page could not be protected");
#endif
        check(bytes <= page, "the guarded value does not fit in a page");
        data = static_cast<unsigned char*>(memory) + page - bytes;
        std::memcpy(data, source, bytes);
    }
    PageTail(const PageTail&) = delete;
    PageTail& operator=(const PageTail&) = delete;
    ~PageTail() {
#ifdef _WIN32
        VirtualFree(memory, 0, MEM_RELEASE);
#else
        munmap(memory, page * 2);
#endif
    }
    void ReadOnly() {
#ifdef _WIN32
        DWORD previous;
        check(VirtualProtect(memory, page, PAGE_READONLY, &previous) != 0, "the page could not be made read-only");
#else
        check(mprotect(memory, page, PROT_READ) == 0, "the page could not be made read-only");
#endif
    }
    template <typename T>
    T* As() const { return static_cast<T*>(data); }
};

class SplitFrameBuffer {
    void* memory = nullptr;
    std::size_t page = 0;
    std::uint8_t* luma = nullptr;
    std::size_t lumaBytes = 0;

public:
    SplitFrameBuffer(std::size_t lumaSize, std::size_t chromaSize) : lumaBytes(lumaSize) {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        page = info.dwPageSize;
        check(page >= lumaSize && page >= chromaSize, "the host page size is smaller than a plane");
        memory = VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        check(memory != nullptr, "the split frame buffer pages could not be allocated");
        DWORD previous = 0;
        check(VirtualProtect(static_cast<unsigned char*>(memory) + page, page, PAGE_READONLY, &previous) != 0,
              "the chroma page could not be made read-only");
#else
        page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        check(page >= lumaSize && page >= chromaSize, "the host page size is smaller than a plane");
        memory = mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        check(memory != MAP_FAILED, "the split frame buffer pages could not be allocated");
        check(mprotect(static_cast<unsigned char*>(memory) + page, page, PROT_READ) == 0,
              "the chroma page could not be made read-only");
#endif
        luma = static_cast<std::uint8_t*>(memory) + page - lumaSize;
        std::fill_n(luma, lumaSize, std::uint8_t{0xA5});
    }
    SplitFrameBuffer(const SplitFrameBuffer&) = delete;
    SplitFrameBuffer& operator=(const SplitFrameBuffer&) = delete;
    ~SplitFrameBuffer() {
#ifdef _WIN32
        VirtualFree(memory, 0, MEM_RELEASE);
#else
        munmap(memory, page * 2);
#endif
    }
    void* Data() const { return luma; }
    bool LumaUntouched() const {
        return std::all_of(luma, luma + lumaBytes, [](std::uint8_t byte) { return byte == 0xA5; });
    }
};

struct Session {
    Ctrl ctrl{sizeof(Ctrl)};
    std::vector<std::uint8_t> buffer;

    Session() : buffer(FrameBytes) {
        const ConfigInfo config{sizeof(ConfigInfo), 1, 100, 42, static_cast<std::int32_t>(Width),
                                static_cast<std::int32_t>(CodedHeight), 4, 0};
        const ResourceInfo resource{sizeof(ResourceInfo), 16u << 20u, nullptr, 16u << 20u, nullptr,
                                    FrameBytes, 256};
        check(sceVideodecCreateDecoder(&config, &resource, &ctrl) == 0, "decoder creation failed");
        check(ctrl.handle != nullptr && ctrl.version == 1, "the control block was not filled");
    }

    ~Session() { sceVideodecDeleteDecoder(&ctrl); }

    FrameBuffer MakeTarget() { return FrameBuffer{sizeof(FrameBuffer), buffer.data(), buffer.size()}; }
};

PictureInfo makeSentinelPicture() {
    PictureInfo picture{sizeof(PictureInfo)};
    picture.isValid = 0;
    picture.codecType = 0x5au;
    picture.frameWidth = 0x1234u;
    picture.framePitch = 0x2345u;
    picture.frameHeight = 0x3456u;
    picture.isErrorPic = 1;
    picture.ptsData = 0x1122334455667788ull;
    picture.attachedData = 0x8877665544332211ull;
    return picture;
}

bool isPictureUntouched(const PictureInfo& picture, const PictureInfo& sentinel) {
    return picture.thisSize == sentinel.thisSize &&
           picture.isValid == sentinel.isValid &&
           picture.codecType == sentinel.codecType &&
           picture.frameWidth == sentinel.frameWidth &&
           picture.framePitch == sentinel.framePitch &&
           picture.frameHeight == sentinel.frameHeight &&
           picture.isErrorPic == sentinel.isErrorPic &&
           picture.ptsData == sentinel.ptsData &&
           picture.attachedData == sentinel.attachedData;
}

void testDecodeCopyFailure(const std::vector<std::vector<std::uint8_t>>& units, FrameBuffer& badFrame, int expectedError, const std::string& label) {
    Session session;
    const auto sentinel = makeSentinelPicture();
    int refusals = 0;
    for (std::size_t unit = 0; unit < units.size(); ++unit) {
        const SceVideodec2::InputData input{sizeof(SceVideodec2::InputData), units[unit].data(), units[unit].size(), 1000 + unit, unit, 0xa0 + unit};
        auto picture = sentinel;
        const auto status = sceVideodecDecode(&session.ctrl, &input, &badFrame, &picture);
        check(status == 0 || status == expectedError, "unexpected decode status for " + label);
        if (status == 0) {
            check(!picture.isValid, "decode succeeded with a valid picture for " + label);
        } else {
            ++refusals;
            check(!picture.isValid && isPictureUntouched(picture, sentinel), "failed decode modified picture info for " + label);
        }
    }
    check(refusals > 0, "no decode picture failed for " + label);
}

void testFlushCopyFailure(const std::vector<std::vector<std::uint8_t>>& units, FrameBuffer& badFrame, int expectedError, const std::string& label) {
    Session session;
    for (std::size_t unit = 0; unit < units.size(); ++unit) {
        const SceVideodec2::InputData input{sizeof(SceVideodec2::InputData), units[unit].data(), units[unit].size(), 1000 + unit, unit, 0xa0 + unit};
        auto target = session.MakeTarget();
        PictureInfo picture{sizeof(PictureInfo)};
        check(sceVideodecDecode(&session.ctrl, &input, &target, &picture) == 0, "decode failed before flush test for " + label);
    }
    const auto sentinel = makeSentinelPicture();
    int refusals = 0;
    for (;;) {
        auto picture = sentinel;
        const auto status = sceVideodecFlush(&session.ctrl, &badFrame, &picture);
        check(status == 0 || status == expectedError, "unexpected flush status for " + label);
        if (status == 0) {
            check(!picture.isValid, "flush succeeded with a valid picture for " + label);
            break;
        }
        ++refusals;
        check(!picture.isValid && isPictureUntouched(picture, sentinel), "failed flush modified picture info for " + label);
    }
    check(refusals > 0, "no flush picture failed for " + label);
}

void testCopyFailureLeavesPictureUntouched() {
    const auto units = accessUnits(false);
    std::vector<std::uint8_t> storage(FrameBytes);
    FrameBuffer shortBuffer{sizeof(FrameBuffer), storage.data(), FrameBytes - 1};
    const std::vector<std::uint8_t> zeros(Pitch, 0);
    PageTail readOnlyPixels(zeros.data(), zeros.size());
    readOnlyPixels.ReadOnly();
    FrameBuffer readOnlyFrame{sizeof(FrameBuffer), readOnlyPixels.As<void>(), FrameBytes};
    testDecodeCopyFailure(units, shortBuffer, ErrorFrameBufferSize, "short frame buffer");
    testDecodeCopyFailure(units, readOnlyFrame, ErrorFrameBufferPointer, "read-only frame pixel buffer");
    testFlushCopyFailure(units, shortBuffer, ErrorFrameBufferSize, "short frame buffer");
    testFlushCopyFailure(units, readOnlyFrame, ErrorFrameBufferPointer, "read-only frame pixel buffer");
}

void testReadOnlyPictureInfoPreservesState() {
    const auto units = accessUnits(false);
    const PictureInfo initialPicture{sizeof(PictureInfo)};
    PageTail readOnlyPicture(&initialPicture, sizeof(initialPicture));
    readOnlyPicture.ReadOnly();

    {
        Session session;
        std::fill(session.buffer.begin(), session.buffer.end(), std::uint8_t{0xA5});
        auto target = session.MakeTarget();
        const SceVideodec2::InputData input0{sizeof(SceVideodec2::InputData), units[0].data(), units[0].size(), 1000, 0, 0xa0};
        check(sceVideodecDecode(&session.ctrl, &input0, &target, readOnlyPicture.As<PictureInfo>()) == ErrorArgumentPointer,
              "decode accepted a read-only picture info block");
        check(std::all_of(session.buffer.begin(), session.buffer.end(), [](std::uint8_t byte) { return byte == 0xA5; }),
              "failed decode modified frame buffer on read-only picture info");

        std::vector<std::uint64_t> hashes;
        std::vector<std::uint64_t> timestamps;
        std::vector<std::uint64_t> attachments;
        const auto collect = [&](const PictureInfo& picture) {
            if (!picture.isValid) return;
            hashes.push_back(hashNv12(session.buffer.data(), Pitch, PictureHeight));
            timestamps.push_back(picture.ptsData);
            attachments.push_back(picture.attachedData);
        };
        for (std::size_t unit = 0; unit < units.size(); ++unit) {
            const SceVideodec2::InputData input{sizeof(SceVideodec2::InputData), units[unit].data(), units[unit].size(), 1000 + unit, unit, 0xa0 + unit};
            PictureInfo picture{sizeof(PictureInfo)};
            check(sceVideodecDecode(&session.ctrl, &input, &target, &picture) == 0, "decode retry failed after read-only picture info");
            collect(picture);
        }
        for (;;) {
            PictureInfo picture{sizeof(PictureInfo)};
            check(sceVideodecFlush(&session.ctrl, &target, &picture) == 0, "flush failed after read-only decode picture info");
            if (!picture.isValid) break;
            collect(picture);
        }
        check(hashes.size() == PictureHashes.size(), "decoded frame was lost or duplicated after read-only picture info");
        for (std::size_t index = 0; index < hashes.size(); ++index) {
            check(hashes[index] == PictureHashes[index], "decoded picture hash mismatched after read-only picture info retry");
            const auto unit = DisplayOrderUnits[index];
            check(timestamps[index] == 1000 + unit && attachments[index] == 0xa0 + unit,
                  "decoded picture metadata mismatched after read-only picture info retry");
        }
    }

    {
        Session session;
        std::vector<std::uint64_t> hashes;
        std::vector<std::uint64_t> timestamps;
        std::vector<std::uint64_t> attachments;
        auto target = session.MakeTarget();
        const auto collect = [&](const PictureInfo& picture) {
            if (!picture.isValid) return;
            hashes.push_back(hashNv12(session.buffer.data(), Pitch, PictureHeight));
            timestamps.push_back(picture.ptsData);
            attachments.push_back(picture.attachedData);
        };
        for (std::size_t unit = 0; unit < units.size(); ++unit) {
            const SceVideodec2::InputData input{sizeof(SceVideodec2::InputData), units[unit].data(), units[unit].size(), 1000 + unit, unit, 0xa0 + unit};
            PictureInfo picture{sizeof(PictureInfo)};
            check(sceVideodecDecode(&session.ctrl, &input, &target, &picture) == 0, "decode failed before flush read-only picture test");
            collect(picture);
        }
        std::fill(session.buffer.begin(), session.buffer.end(), std::uint8_t{0xA5});
        check(sceVideodecFlush(&session.ctrl, &target, readOnlyPicture.As<PictureInfo>()) == ErrorArgumentPointer,
              "flush accepted a read-only picture info block");
        check(std::all_of(session.buffer.begin(), session.buffer.end(), [](std::uint8_t byte) { return byte == 0xA5; }),
              "failed flush modified frame buffer on read-only picture info");
        for (;;) {
            PictureInfo picture{sizeof(PictureInfo)};
            check(sceVideodecFlush(&session.ctrl, &target, &picture) == 0, "flush retry failed after read-only picture info");
            if (!picture.isValid) break;
            collect(picture);
        }
        check(hashes.size() == PictureHashes.size(), "flushed frame was lost after read-only picture info");
        for (std::size_t index = 0; index < hashes.size(); ++index) {
            check(hashes[index] == PictureHashes[index], "flushed picture hash mismatched after read-only picture info retry");
            const auto unit = DisplayOrderUnits[index];
            check(timestamps[index] == 1000 + unit && attachments[index] == 0xa0 + unit,
                  "flushed picture metadata mismatched after read-only picture info retry");
        }
    }
}

void testPartiallyProtectedFrameBufferUntouched() {
    const auto units = accessUnits(false);
    constexpr std::size_t lumaBytes = static_cast<std::size_t>(Pitch) * PictureHeight;
    constexpr std::size_t chromaBytes = static_cast<std::size_t>(Pitch) * (PictureHeight / 2);
    const auto sentinel = makeSentinelPicture();

    {
        SplitFrameBuffer split(lumaBytes, chromaBytes);
        FrameBuffer badFrame{sizeof(FrameBuffer), split.Data(), FrameBytes};
        Session session;
        int refusals = 0;
        for (std::size_t unit = 0; unit < units.size(); ++unit) {
            const SceVideodec2::InputData input{sizeof(SceVideodec2::InputData), units[unit].data(), units[unit].size(), 1000 + unit, unit, 0xa0 + unit};
            auto picture = sentinel;
            const auto status = sceVideodecDecode(&session.ctrl, &input, &badFrame, &picture);
            check(status == 0 || status == ErrorFrameBufferPointer, "unexpected decode status for split frame buffer");
            if (status == ErrorFrameBufferPointer) {
                ++refusals;
                check(isPictureUntouched(picture, sentinel), "failed decode modified picture info on split frame buffer");
            }
            check(split.LumaUntouched(), "decode modified writable luma plane despite read-only chroma plane");
        }
        check(refusals > 0, "decode never failed on split frame buffer");
    }

    {
        SplitFrameBuffer split(lumaBytes, chromaBytes);
        FrameBuffer badFrame{sizeof(FrameBuffer), split.Data(), FrameBytes};
        Session session;
        for (std::size_t unit = 0; unit < units.size(); ++unit) {
            const SceVideodec2::InputData input{sizeof(SceVideodec2::InputData), units[unit].data(), units[unit].size(), 1000 + unit, unit, 0xa0 + unit};
            auto target = session.MakeTarget();
            PictureInfo picture{sizeof(PictureInfo)};
            check(sceVideodecDecode(&session.ctrl, &input, &target, &picture) == 0, "decode failed before split flush test");
        }
        int refusals = 0;
        for (;;) {
            auto picture = sentinel;
            const auto status = sceVideodecFlush(&session.ctrl, &badFrame, &picture);
            check(status == 0 || status == ErrorFrameBufferPointer, "unexpected flush status for split frame buffer");
            check(split.LumaUntouched(), "flush modified writable luma plane despite read-only chroma plane");
            if (status == 0) {
                check(!picture.isValid, "flush produced valid picture on split frame buffer");
                break;
            }
            ++refusals;
            check(isPictureUntouched(picture, sentinel), "failed flush modified picture info on split frame buffer");
        }
        check(refusals > 0, "flush never failed on split frame buffer");
    }
}

void testUnreadableAuDataReturnsAuPointer() {
    Session session;
    const auto units = accessUnits(false);
    auto target = session.MakeTarget();
    const auto sentinel = makeSentinelPicture();

    const SceVideodec2::InputData badPtrInput{
        sizeof(SceVideodec2::InputData), reinterpret_cast<const std::uint8_t*>(std::uintptr_t{0x10}), 16, 1000, 0, 0xa0};
    auto picture = sentinel;
    check(sceVideodecDecode(&session.ctrl, &badPtrInput, &target, &picture) == ErrorAuPointer,
          "decode did not return ErrorAuPointer for unreadable auData pointer");
    check(isPictureUntouched(picture, sentinel), "failed decode modified picture info for unreadable auData");

    PageTail partialAu(units[0].data(), 16);
    const SceVideodec2::InputData partialInput{
        sizeof(SceVideodec2::InputData), partialAu.As<const std::uint8_t>(), 32, 1000, 0, 0xa0};
    picture = sentinel;
    check(sceVideodecDecode(&session.ctrl, &partialInput, &target, &picture) == ErrorAuPointer,
          "decode did not return ErrorAuPointer for partially unreadable auData spanning guard page");
    check(isPictureUntouched(picture, sentinel), "failed decode modified picture info for partially unreadable auData");
}

void testReadOnlyCtrlCreateDecoder() {
    const ConfigInfo config{sizeof(ConfigInfo), 1, 100, 42, static_cast<std::int32_t>(Width),
                            static_cast<std::int32_t>(CodedHeight), 4, 0};
    const ResourceInfo resource{sizeof(ResourceInfo), 16u << 20u, nullptr, 16u << 20u, nullptr, FrameBytes, 256};
    const Ctrl sentinel{sizeof(Ctrl), reinterpret_cast<void*>(std::uintptr_t{0x5a}), 0x5au};
    PageTail readOnlyCtrl(&sentinel, sizeof(sentinel));
    readOnlyCtrl.ReadOnly();
    check(sceVideodecCreateDecoder(&config, &resource, readOnlyCtrl.As<Ctrl>()) == ErrorArgumentPointer,
          "create accepted a read-only control block");
    check(readOnlyCtrl.As<const Ctrl>()->handle == sentinel.handle && readOnlyCtrl.As<const Ctrl>()->version == sentinel.version,
          "read-only control block was unexpectedly altered");
    Ctrl ctrl{sizeof(Ctrl)};
    check(sceVideodecCreateDecoder(&config, &resource, &ctrl) == 0, "create failed after read-only control block test");
    check(sceVideodecDeleteDecoder(&ctrl) == 0, "delete failed after read-only control block test");
}

void testConcurrentDecodeAndDelete() {
    const auto units = accessUnits(false);
    const auto& idrUnit = units[0];
    const ConfigInfo config{sizeof(ConfigInfo), 1, 100, 42, static_cast<std::int32_t>(Width),
                            static_cast<std::int32_t>(CodedHeight), 4, 0};
    const ResourceInfo resource{sizeof(ResourceInfo), 16u << 20u, nullptr, 16u << 20u, nullptr, FrameBytes, 256};

    {
        Session session;
        std::atomic<bool> failed{false};
        std::vector<std::thread> workers;
        for (int worker = 0; worker < 3; ++worker) {
            workers.emplace_back([&]() {
                std::vector<std::uint8_t> localBuffer(FrameBytes);
                FrameBuffer localFrame{sizeof(FrameBuffer), localBuffer.data(), localBuffer.size()};
                for (int round = 0; round < 20; ++round) {
                    const SceVideodec2::InputData input{
                        sizeof(SceVideodec2::InputData), idrUnit.data(), idrUnit.size(), 1000ull + static_cast<std::uint64_t>(round), static_cast<std::uint64_t>(round), 0xa0};
                    PictureInfo picture{sizeof(PictureInfo)};
                    if (sceVideodecDecode(&session.ctrl, &input, &localFrame, &picture) != 0) failed.store(true);
                    PictureInfo flushPicture{sizeof(PictureInfo)};
                    if (sceVideodecFlush(&session.ctrl, &localFrame, &flushPicture) != 0) failed.store(true);
                }
            });
        }
        for (auto& worker : workers) worker.join();
        check(!failed.load(), "concurrent decode/flush failed on shared decoder");
    }

    for (int iteration = 0; iteration < 20; ++iteration) {
        Ctrl ctrl{sizeof(Ctrl)};
        check(sceVideodecCreateDecoder(&config, &resource, &ctrl) == 0, "stress decoder creation failed");
        std::atomic<bool> stop{false};
        std::atomic<bool> unexpectedStatus{false};
        std::array<std::atomic<bool>, 3> workerActive{};
        std::vector<std::thread> workers;
        for (int worker = 0; worker < 3; ++worker) {
            workers.emplace_back([&, worker]() {
                std::vector<std::uint8_t> localBuffer(FrameBytes);
                FrameBuffer localFrame{sizeof(FrameBuffer), localBuffer.data(), localBuffer.size()};
                std::size_t index = 0;
                while (!stop.load()) {
                    const SceVideodec2::InputData input{
                        sizeof(SceVideodec2::InputData), idrUnit.data(), idrUnit.size(), 1000 + index, index, 0xa0 + index};
                    PictureInfo picture{sizeof(PictureInfo)};
                    const int decodeStatus = sceVideodecDecode(&ctrl, &input, &localFrame, &picture);
                    if (decodeStatus != 0 && decodeStatus != ErrorHandle) unexpectedStatus.store(true);
                    if ((worker & 1) == 0) {
                        PictureInfo flushPicture{sizeof(PictureInfo)};
                        const int flushStatus = sceVideodecFlush(&ctrl, &localFrame, &flushPicture);
                        if (flushStatus != 0 && flushStatus != ErrorHandle) unexpectedStatus.store(true);
                    } else if ((index % 4) == 0) {
                        const int resetStatus = sceVideodecReset(&ctrl);
                        if (resetStatus != 0 && resetStatus != ErrorHandle) unexpectedStatus.store(true);
                    }
                    workerActive[worker].store(true, std::memory_order_release);
                    ++index;
                }
            });
        }
        while (!workerActive[0].load(std::memory_order_acquire) || !workerActive[1].load(std::memory_order_acquire) || !workerActive[2].load(std::memory_order_acquire)) std::this_thread::yield();
        check(sceVideodecDeleteDecoder(&ctrl) == 0, "stress decoder deletion failed");
        stop.store(true);
        for (auto& worker : workers) worker.join();
        check(workerActive[0].load(std::memory_order_acquire) && workerActive[1].load(std::memory_order_acquire) && workerActive[2].load(std::memory_order_acquire),
              "worker did not enter concurrent decode/delete loop");
        check(!unexpectedStatus.load(), "concurrent decode/delete produced unexpected status or race");
        check(sceVideodecDeleteDecoder(&ctrl) == ErrorHandle, "deleted stress decoder was deleted twice");
    }
}

void testDecode(const std::vector<std::vector<std::uint8_t>>& units, std::uint32_t cropTop, std::uint32_t cropBottom) {
    Session session;
    check(units.size() == PictureHashes.size(), "unexpected access unit count");
    std::vector<std::uint64_t> hashes;
    std::vector<std::uint64_t> timestamps;
    std::vector<std::uint64_t> attachments;
    const auto collect = [&](PictureInfo& picture) {
        if (!picture.isValid) return;
        check(picture.framePitch == Pitch && picture.frameHeight == PictureHeight, "unexpected picture geometry");
        check(picture.frameWidth == Width, "unexpected picture width");
        check(picture.codecType == 0 && !picture.isErrorPic, "unexpected picture flags");
        check(picture.codec.avc.frameCropTopOffset == cropTop && picture.codec.avc.frameCropBottomOffset == cropBottom, "unexpected crop");
        check(picture.codec.avc.aspectRatioIdc == 1 && picture.codec.avc.sarWidth == 1 && picture.codec.avc.sarHeight == 1,
              "unexpected default fixture aspect ratio");
        check(picture.codec.avc.numUnitsInTick == 1 && picture.codec.avc.timeScale == 60 && picture.codec.avc.fixedFrameRateFlag == 0,
              "unexpected default fixture timing info");
        check(picture.codec.avc.colourPrimaries == 0 && picture.codec.avc.transferCharacteristics == 0 &&
                  picture.codec.avc.matrixCoefficients == 0 && picture.codec.avc.videoFullRangeFlag == 0,
              "unexpected colour or full-range metadata when absent from VUI");
        hashes.push_back(hashNv12(session.buffer.data(), Pitch, PictureHeight));
        timestamps.push_back(picture.ptsData);
        attachments.push_back(picture.attachedData);
    };
    for (std::size_t unit = 0; unit < units.size(); ++unit) {
        const SceVideodec2::InputData input{sizeof(SceVideodec2::InputData), units[unit].data(), units[unit].size(), 1000 + unit, unit, 0xa0 + unit};
        auto target = session.MakeTarget();
        PictureInfo picture{sizeof(PictureInfo)};
        const auto status = sceVideodecDecode(&session.ctrl, &input, &target, &picture);
        check(status == 0, "decode of unit " + std::to_string(unit) + " failed with " + std::to_string(status));
        collect(picture);
    }
    for (;;) {
        auto target = session.MakeTarget();
        PictureInfo picture{sizeof(PictureInfo)};
        check(sceVideodecFlush(&session.ctrl, &target, &picture) == 0, "flush failed");
        if (!picture.isValid) break;
        collect(picture);
    }
    check(hashes.size() == PictureHashes.size(), "missing pictures");
    for (std::size_t index = 0; index < hashes.size(); ++index) {
        check(hashes[index] == PictureHashes[index], "picture " + std::to_string(index) + " differs from the reference");
        const auto unit = DisplayOrderUnits[index];
        check(timestamps[index] == 1000 + unit, "pictures out of display order");
        check(attachments[index] == 0xa0 + unit, "picture attachment out of display order");
    }
}

void testDecode() {
    testDecode(accessUnits(false), 0, (CodedHeight - Height) / 2);
}

void testDecodeCropped() {
    const auto stream = croppedStream();
    testDecode(accessUnits(stream.data(), stream.size(), false), 4, 4);
}

void testAvcCropUnits() {
    std::vector<std::uint8_t> picture444{
        0x00, 0x00, 0x00, 0x01, 0x67, 0xf4, 0x00, 0x15, 0x91, 0x97, 0x7d, 0x32, 0x15,
        0x00, 0x00, 0x00, 0x01, 0x68, 0xce, 0x38, 0x80,
        0x00, 0x00, 0x00, 0x01, 0x65, 0x88, 0x84, 0x86, 0x80
    };
    picture444.insert(picture444.end(), 3 * 16 * 16, 128);
    picture444.push_back(0x80);
    Session session;
    const SceVideodec2::InputData input{sizeof(SceVideodec2::InputData), picture444.data(), picture444.size(), 1000, 0, 0xa0};
    auto target = session.MakeTarget();
    PictureInfo picture{sizeof(PictureInfo)};
    check(sceVideodecDecode(&session.ctrl, &input, &target, &picture) == 0, "decode cropped 4:4:4 picture");
    if (!picture.isValid) check(sceVideodecFlush(&session.ctrl, &target, &picture) == 0, "flush cropped 4:4:4 picture");
    check(picture.isValid && picture.frameWidth == 16 && picture.frameHeight == 16, "expected a coded 16x16 picture");
    const auto& avc = picture.codec.avc;
    check(avc.frameCropLeftOffset == 1 && avc.frameCropRightOffset == 2 && avc.frameCropTopOffset == 3 && avc.frameCropBottomOffset == 4,
          "4:4:4 crop offsets must match the sequence parameter set");
}

void testErrors() {
    const ConfigInfo config{sizeof(ConfigInfo), 1, 100, 42, static_cast<std::int32_t>(Width),
                            static_cast<std::int32_t>(CodedHeight), 4, 0};
    const ResourceInfo resource{sizeof(ResourceInfo), 16u << 20u, nullptr, 16u << 20u, nullptr, FrameBytes, 256};
    Ctrl ctrl{sizeof(Ctrl)};
    check(sceVideodecCreateDecoder(nullptr, &resource, &ctrl) == ErrorArgumentPointer, "a null configuration was accepted");
    check(sceVideodecCreateDecoder(&config, &resource, nullptr) == ErrorArgumentPointer, "a null control block was accepted");
    const ConfigInfo shortConfig{sizeof(ConfigInfo) - 8};
    check(sceVideodecCreateDecoder(&shortConfig, &resource, &ctrl) == ErrorStructSize, "a short configuration was accepted");
    check(sceVideodecCreateDecoder(&config, &resource, &ctrl) == 0, "decoder creation failed");
    PictureInfo freshPicture{sizeof(PictureInfo)};
    FrameBuffer unset{sizeof(FrameBuffer), nullptr, FrameBytes};
    check(sceVideodecFlush(&ctrl, &unset, &freshPicture) == ErrorFrameBufferPointer, "flush accepted a null frame buffer");
    check(sceVideodecDeleteDecoder(nullptr) == ErrorArgumentPointer, "a null control block was accepted by delete");
    Ctrl shortCtrl{sizeof(Ctrl) - 8};
    check(sceVideodecDeleteDecoder(&shortCtrl) == ErrorStructSize, "a short control block was accepted by delete");
    check(sceVideodecReset(nullptr) == ErrorArgumentPointer, "a null control block was accepted by reset");
    check(sceVideodecReset(&shortCtrl) == ErrorStructSize, "a short control block was accepted by reset");
    Ctrl foreign{sizeof(Ctrl)};
    foreign.handle = reinterpret_cast<void*>(static_cast<std::uintptr_t>(0x1234));
    check(sceVideodecDeleteDecoder(&foreign) == ErrorHandle, "an unknown decoder was deleted");
    check(sceVideodecReset(&foreign) == ErrorHandle, "an unknown decoder was reset");
    const SceVideodec2::InputData empty{sizeof(SceVideodec2::InputData), nullptr, 0, 0, 0, 0};
    FrameBuffer frame{sizeof(FrameBuffer), nullptr, 0};
    PictureInfo picture{sizeof(PictureInfo)};
    auto* const badCtrl = reinterpret_cast<Ctrl*>(std::uintptr_t{0x10});
    auto* const badInput = reinterpret_cast<const SceVideodec2::InputData*>(std::uintptr_t{0x10});
    auto* const badFrame = reinterpret_cast<FrameBuffer*>(std::uintptr_t{0x10});
    auto* const badPicture = reinterpret_cast<PictureInfo*>(std::uintptr_t{0x10});
    check(sceVideodecDecode(badCtrl, &empty, &frame, &picture) == ErrorArgumentPointer, "an unreadable control block was accepted by decode");
    check(sceVideodecDecode(&ctrl, badInput, &frame, &picture) == ErrorArgumentPointer, "an unreadable input block was accepted by decode");
    check(sceVideodecDecode(&ctrl, &empty, badFrame, &picture) == ErrorFrameBufferPointer, "an unreadable frame buffer was accepted by decode");
    check(sceVideodecDecode(&ctrl, &empty, &frame, badPicture) == ErrorArgumentPointer, "an unreadable picture info was accepted by decode");
    check(sceVideodecFlush(badCtrl, &frame, &picture) == ErrorArgumentPointer, "an unreadable control block was accepted by flush");
    check(sceVideodecFlush(&ctrl, badFrame, &picture) == ErrorFrameBufferPointer, "an unreadable frame buffer was accepted by flush");
    check(sceVideodecFlush(&ctrl, &frame, badPicture) == ErrorArgumentPointer, "an unreadable picture info was accepted by flush");
    check(sceVideodecDecode(nullptr, &empty, &frame, &picture) == ErrorArgumentPointer, "a null control block was accepted");
    check(sceVideodecDecode(&ctrl, &empty, &frame, &picture) == ErrorAuPointer, "a null access unit was accepted");
    const SceVideodec2::InputData sized{sizeof(SceVideodec2::InputData), reinterpret_cast<const std::uint8_t*>(&config), 0, 0, 0, 0};
    check(sceVideodecDecode(&ctrl, &sized, &frame, &picture) == ErrorAuSize, "an empty access unit was accepted");
    FrameBuffer missing{sizeof(FrameBuffer), nullptr, FrameBytes};
    const auto units = accessUnits(false);
    const SceVideodec2::InputData input{sizeof(SceVideodec2::InputData), units[0].data(), units[0].size(), 0, 0, 0};
    check(sceVideodecDecode(&ctrl, &input, &missing, &picture) == ErrorFrameBufferPointer, "a null frame buffer was accepted");
    std::vector<std::uint8_t> storage(static_cast<std::size_t>(FrameBytes));
    FrameBuffer shortBuffer{sizeof(FrameBuffer), storage.data(), FrameBytes - 1};
    int refusals = 0;
    for (std::size_t unit = 0; unit < units.size(); ++unit) {
        const SceVideodec2::InputData unit0{sizeof(SceVideodec2::InputData), units[unit].data(), units[unit].size(), 1000 + unit, unit, 0xa0 + unit};
        const auto status = sceVideodecDecode(&ctrl, &unit0, &shortBuffer, &picture);
        check(status == 0 || status == ErrorFrameBufferSize, "a decode failed");
        if (status == ErrorFrameBufferSize) ++refusals;
    }
    check(refusals > 0, "no picture was refused for the short frame buffer");
    FrameBuffer shortFrame{sizeof(FrameBuffer) - 8, storage.data(), FrameBytes};
    check(sceVideodecDecode(&ctrl, &input, &shortFrame, &picture) == ErrorStructSize, "a short frame buffer structure was accepted");
    PictureInfo shortPicture{sizeof(PictureInfo) - 8};
    check(sceVideodecDecode(&ctrl, &input, &frame, &shortPicture) == ErrorStructSize, "a short picture information structure was accepted");
    check(sceVideodecDecode(&ctrl, &input, nullptr, nullptr) == ErrorArgumentPointer, "decode reported the frame buffer before a null picture info");
    check(sceVideodecDecode(&ctrl, nullptr, nullptr, &picture) == ErrorArgumentPointer, "decode reported the frame buffer before a null input block");
    const SceVideodec2::InputData shortInput{sizeof(SceVideodec2::InputData) - 8, units[0].data(), units[0].size(), 0, 0, 0};
    check(sceVideodecDecode(&ctrl, &shortInput, &frame, &picture) == ErrorStructSize, "a short input structure was accepted");
    check(sceVideodecFlush(&ctrl, nullptr, nullptr) == ErrorArgumentPointer, "flush reported the frame buffer before a null picture info");
    check(sceVideodecFlush(&foreign, &frame, &picture) == ErrorHandle, "flush accepted an unknown decoder");
    check(sceVideodecDeleteDecoder(&ctrl) == 0, "the decoder was not deleted");
    check(sceVideodecDeleteDecoder(&ctrl) == ErrorHandle, "the decoder was deleted twice");
    check(sceVideodecReset(&ctrl) == ErrorHandle, "a deleted decoder was reset");
    check(sceVideodecDecode(&ctrl, &input, &frame, &picture) == ErrorHandle, "a decode succeeded on a deleted decoder");
}

void testReset() {
    Session session;
    const auto units = accessUnits(false);
    const SceVideodec2::InputData input{sizeof(SceVideodec2::InputData), units[0].data(), units[0].size(), 1000, 0, 0xa0};
    auto target = session.MakeTarget();
    PictureInfo picture{sizeof(PictureInfo)};
    check(sceVideodecDecode(&session.ctrl, &input, &target, &picture) == 0, "decode failed");
    check(sceVideodecReset(&session.ctrl) == 0, "reset failed");
    check(sceVideodecFlush(&session.ctrl, &target, &picture) == 0, "flush failed");
    check(!picture.isValid, "a reset decoder produced a picture");
}

constexpr std::uint8_t High10Picture[] = {
    0x00, 0x00, 0x00, 0x01, 0x67, 0x6e, 0x10, 0x0a, 0xa6, 0xcb, 0x88, 0xf6, 0x02, 0x20, 0x00, 0x00,
    0x03, 0x00, 0x20, 0x00, 0x00, 0x03, 0x00, 0x40, 0x80, 0x00, 0x00, 0x00, 0x01, 0x68, 0xce, 0x0f,
    0xc8, 0x00, 0x00, 0x01, 0x65, 0x88, 0x84, 0x3a, 0x26, 0x28, 0x0c, 0x9c, 0x9c, 0x9d, 0x75, 0xd7,
    0x5d, 0x75, 0xd7, 0x5e
};

void testDeepPicture() {
    Session session;
    const SceVideodec2::InputData input{sizeof(SceVideodec2::InputData), High10Picture, sizeof(High10Picture), 1000, 0, 0xa0};
    bool refused = false;
    std::size_t pictures = 0;
    try {
        auto target = session.MakeTarget();
        PictureInfo picture{sizeof(PictureInfo)};
        check(sceVideodecDecode(&session.ctrl, &input, &target, &picture) == 0, "decode of the 10-bit picture failed");
        if (picture.isValid) ++pictures;
        for (;;) {
            check(sceVideodecFlush(&session.ctrl, &target, &picture) == 0, "flush of the 10-bit picture failed");
            if (!picture.isValid) break;
            ++pictures;
        }
    } catch (const std::runtime_error& error) {
        if (std::string(error.what()).find("deeper than 8 bits") == std::string::npos) throw;
        refused = true;
    }
    check(refused, "10-bit pictures copied as 8-bit pictures: " + std::to_string(pictures));
}

constexpr std::uint8_t High10ReorderedPicture[] = {
    0x00, 0x00, 0x00, 0x01, 0x67, 0x6e, 0x00, 0x0a, 0xa6, 0xce, 0x41, 0x1e, 0xc0, 0x44, 0x00, 0x00,
    0x03, 0x00, 0x04, 0x00, 0x00, 0x03, 0x00, 0xc8, 0x3c, 0x48, 0x94, 0x48, 0x00, 0x00, 0x00, 0x01,
    0x68, 0xeb, 0xe3, 0xcb, 0x22, 0xc0, 0x00, 0x00, 0x00, 0x01, 0x65, 0x88, 0x84, 0x00, 0x43, 0xff,
    0xfe, 0xf7, 0x81, 0xbf, 0x32, 0x7d, 0xaa, 0xb2, 0x5c, 0x7e, 0x79, 0xdf, 0x14, 0x3f, 0x28, 0x74,
    0xab, 0x06, 0xa2, 0xac, 0xeb, 0x0d
};

void testDeepReorderedPicture() {
    Session session;
    const SceVideodec2::InputData input{sizeof(SceVideodec2::InputData), High10ReorderedPicture, sizeof(High10ReorderedPicture), 1000, 0, 0xa0};
    auto target = session.MakeTarget();
    PictureInfo picture{sizeof(PictureInfo)};
    check(sceVideodecDecode(&session.ctrl, &input, &target, &picture) == 0, "decode of the reordered 10-bit picture failed");
    check(!picture.isValid, "the reordered 10-bit picture was not held for the flush");
    bool refused = false;
    try {
        sceVideodecFlush(&session.ctrl, &target, &picture);
    } catch (const std::runtime_error& error) {
        if (std::string(error.what()).find("deeper than 8 bits") == std::string::npos) throw;
        refused = true;
    }
    check(refused, "a flushed 10-bit picture was copied as an 8-bit picture");
}

void testQueryResourceInfo(std::int32_t width, std::int32_t height, std::uint32_t profile, std::uint32_t level) {
    const ConfigInfo config{sizeof(ConfigInfo), 1, profile, level, width, height, 4, 0};
    ResourceInfo resource{sizeof(ResourceInfo)};
    check(sceVideodecQueryResourceInfo(&config, &resource) == 0, "the resource query failed");
    const SceVideodec2::DecoderConfigInfo mapped{sizeof(SceVideodec2::DecoderConfigInfo), 1, 1, profile, level, width, height, 4, 1};
    SceVideodec2::DecoderMemoryInfo memory{sizeof(SceVideodec2::DecoderMemoryInfo)};
    check(sceVideodec2QueryDecoderMemoryInfo_nid_postfix(&mapped, &memory) == 0, "the Videodec2 memory query failed");
    check(resource.thisSize == sizeof(ResourceInfo), "the resource information size was changed");
    check(resource.cpuMemorySize == memory.cpuMemorySize, "the CPU memory size differs from libSceVideodec2");
    check(resource.cpuGpuMemorySize == memory.cpuGpuMemorySize, "the CPU-GPU memory size differs from libSceVideodec2");
    check(resource.maxFrameBufferSize == memory.maxFrameBufferSize, "the frame buffer size differs from libSceVideodec2");
    check(resource.frameBufferAlignment == memory.frameBufferAlignment, "the frame buffer alignment differs from libSceVideodec2");
}

void testQueryResourceInfo() {
    testQueryResourceInfo(static_cast<std::int32_t>(Width), static_cast<std::int32_t>(CodedHeight), 100, 42);
    testQueryResourceInfo(1920, 1080, 100, 42);
    testQueryResourceInfo(3840, 2160, 100, 51);
    const ConfigInfo config{sizeof(ConfigInfo), 1, 100, 42, static_cast<std::int32_t>(Width),
                            static_cast<std::int32_t>(CodedHeight), 4, 0};
    ResourceInfo resource{sizeof(ResourceInfo)};
    check(sceVideodecQueryResourceInfo(&config, &resource) == 0, "the resource query failed");
    check(resource.maxFrameBufferSize >= FrameBytes, "the frame buffer size does not hold a decoded picture");
    Ctrl ctrl{sizeof(Ctrl)};
    check(sceVideodecCreateDecoder(&config, &resource, &ctrl) == 0, "the queried resources were refused");
    check(sceVideodecDeleteDecoder(&ctrl) == 0, "the decoder was not deleted");
    auto* const badConfig = reinterpret_cast<const ConfigInfo*>(std::uintptr_t{0x10});
    auto* const badResource = reinterpret_cast<ResourceInfo*>(std::uintptr_t{0x10});
    auto* const badCtrl = reinterpret_cast<Ctrl*>(std::uintptr_t{0x10});
    check(sceVideodecQueryResourceInfo(nullptr, &resource) == ErrorArgumentPointer, "a null configuration was accepted");
    check(sceVideodecQueryResourceInfo(&config, nullptr) == ErrorArgumentPointer, "null resource information was accepted");
    check(sceVideodecQueryResourceInfo(badConfig, &resource) == ErrorArgumentPointer, "an unreadable configuration was accepted");
    check(sceVideodecQueryResourceInfo(&config, badResource) == ErrorArgumentPointer, "an unwritable resource information pointer was accepted");
    check(sceVideodecCreateDecoder(badConfig, &resource, &ctrl) == ErrorArgumentPointer, "an unreadable configuration was accepted by create");
    check(sceVideodecCreateDecoder(&config, badResource, &ctrl) == ErrorArgumentPointer, "an unreadable resource was accepted by create");
    check(sceVideodecCreateDecoder(&config, &resource, badCtrl) == ErrorArgumentPointer, "an unwritable control block was accepted by create");
    check(sceVideodecDeleteDecoder(badCtrl) == ErrorArgumentPointer, "an unreadable control block was accepted by delete");
    check(sceVideodecReset(badCtrl) == ErrorArgumentPointer, "an unreadable control block was accepted by reset");
    const ResourceInfo sentinel{sizeof(ResourceInfo), 7, nullptr, 7, nullptr, 7, 7};
    auto refused = sentinel;
    auto shortConfig = config;
    shortConfig.thisSize = sizeof(ConfigInfo) - 8;
    check(sceVideodecQueryResourceInfo(&shortConfig, &refused) == ErrorStructSize, "a short configuration was accepted");
    auto shortResource = sentinel;
    shortResource.thisSize = sizeof(ResourceInfo) - 8;
    check(sceVideodecQueryResourceInfo(&config, &shortResource) == ErrorStructSize, "short resource information was accepted");
    auto unsized = config;
    unsized.maxFrameWidth = 0;
    check(sceVideodecQueryResourceInfo(&unsized, &refused) == ErrorConfigInfo, "a configuration without a frame size was accepted");
    check(refused.cpuMemorySize == 7 && refused.cpuGpuMemorySize == 7 && refused.maxFrameBufferSize == 7 && refused.frameBufferAlignment == 7,
          "a refused query wrote the resource information");
    check(shortResource.cpuMemorySize == 7 && shortResource.maxFrameBufferSize == 7, "a refused query wrote the resource information");

    auto wideConfig = config;
    wideConfig.thisSize = std::uint64_t{1} << 32;
    auto wideResource = resource;
    wideResource.thisSize = std::uint64_t{1} << 32;
    check(sceVideodecQueryResourceInfo(&wideConfig, &wideResource) == 0, "a size field with only its upper bits set was refused by query");
    Ctrl wideCtrl{std::uint64_t{1} << 32};
    check(sceVideodecCreateDecoder(&wideConfig, &resource, &wideCtrl) == 0, "a size field with only its upper bits set was refused by create");
    wideCtrl.thisSize = std::uint64_t{1} << 32;
    check(sceVideodecDeleteDecoder(&wideCtrl) == 0, "a control block size with only its upper bits set was refused by delete");

    Ctrl kept{0x5a5a5a5a5a5a5a5au, reinterpret_cast<void*>(std::uintptr_t{0x5a}), 0x5au};
    auto unsizedConfig = config;
    unsizedConfig.maxFrameWidth = 0;
    check(sceVideodecCreateDecoder(&unsizedConfig, &resource, &kept) == ErrorConfigInfo, "create accepted a configuration without a frame size");
    check(kept.thisSize == 0x5a5a5a5a5a5a5a5au && kept.handle == reinterpret_cast<void*>(std::uintptr_t{0x5a}) && kept.version == 0x5au, "a failed create wrote the control block");

    const std::uint64_t shortSize = 8;
    PageTail shortCtrl(&shortSize, sizeof(shortSize));
    PageTail shortFrame(&shortSize, sizeof(shortSize));
    PageTail shortPicture(&shortSize, sizeof(shortSize));
    const SceVideodec2::InputData empty{sizeof(SceVideodec2::InputData), nullptr, 0, 0, 0, 0};
    FrameBuffer frame{sizeof(FrameBuffer), nullptr, 0};
    PictureInfo picture{sizeof(PictureInfo)};
    Ctrl sized{sizeof(Ctrl)};
    check(sceVideodecDeleteDecoder(shortCtrl.As<Ctrl>()) == ErrorStructSize, "delete gave a pointer error for a short control block at the end of a page");
    check(sceVideodecReset(shortCtrl.As<Ctrl>()) == ErrorStructSize, "reset gave a pointer error for a short control block at the end of a page");
    check(sceVideodecFlush(shortCtrl.As<Ctrl>(), &frame, &picture) == ErrorStructSize, "flush gave a pointer error for a short control block at the end of a page");
    check(sceVideodecFlush(&sized, shortFrame.As<FrameBuffer>(), &picture) == ErrorStructSize, "flush gave a pointer error for a short frame buffer at the end of a page");
    check(sceVideodecFlush(&sized, &frame, shortPicture.As<PictureInfo>()) == ErrorStructSize, "flush gave a pointer error for a short picture at the end of a page");
    check(sceVideodecDecode(shortCtrl.As<Ctrl>(), &empty, &frame, &picture) == ErrorStructSize, "decode gave a pointer error for a short control block at the end of a page");
    check(sceVideodecDecode(&sized, &empty, shortFrame.As<FrameBuffer>(), &picture) == ErrorStructSize, "decode gave a pointer error for a short frame buffer at the end of a page");

    PageTail readOnlyResource(&resource, sizeof(resource));
    readOnlyResource.ReadOnly();
    check(sceVideodecQueryResourceInfo(&config, readOnlyResource.As<ResourceInfo>()) == ErrorArgumentPointer, "query accepted a read-only resource information block");
    const Ctrl unwritten{sizeof(Ctrl)};
    PageTail readOnlyCtrl(&unwritten, sizeof(unwritten));
    readOnlyCtrl.ReadOnly();
    check(sceVideodecCreateDecoder(&config, &resource, readOnlyCtrl.As<Ctrl>()) == ErrorArgumentPointer, "create accepted a read-only control block");
    check(sceVideodecCreateDecoder(&config, &resource, &ctrl) == 0, "create failed after a refused read-only control block");
    check(sceVideodecDeleteDecoder(&ctrl) == 0, "the decoder created after a refused read-only control block was not deleted");
}
void testMapMemory() {
    unsigned char memory[0x48]{};
    const auto setSize = [&](std::uint64_t size) { std::memcpy(memory, &size, sizeof(size)); };
    const auto setFlags = [&](std::uint32_t flags) { std::memcpy(memory + 0x20, &flags, sizeof(flags)); };
    Ctrl ctrl{sizeof(Ctrl), memory, 0};
    Ctrl noHandle{sizeof(Ctrl), nullptr, 0};
    Ctrl wrongSize{sizeof(Ctrl) + 8, nullptr, 0};
    setSize(0x20);
    check(sceVideodecMapMemory(nullptr, memory) == ErrorArgumentPointer, "map memory accepted a null control block");
    check(sceVideodecMapMemory(&ctrl, nullptr) == ErrorArgumentPointer, "map memory accepted a null memory block");
    const auto faults = [](auto call) {
        try {
            call();
        } catch (const std::runtime_error& error) {
            const char* message = error.what();
            constexpr const char* name = "sceVideodecMapMemory";
            return std::strncmp(message, name, std::strlen(name)) == 0 && std::strstr(message, "faults on") != nullptr;
        }
        return false;
    };
    auto* const badCtrl = reinterpret_cast<Ctrl*>(std::uintptr_t{0x10});
    auto* const badMemory = reinterpret_cast<const void*>(std::uintptr_t{0x10});
    check(faults([&] { sceVideodecMapMemory(badCtrl, memory); }), "map memory did not fault on an unreadable control block");
    check(faults([&] { sceVideodecMapMemory(&ctrl, badMemory); }), "map memory did not fault on an unreadable memory block");
    const std::uint64_t ctrlTailSize = sizeof(Ctrl);
    PageTail shortCtrlHandle(&ctrlTailSize, sizeof(ctrlTailSize));
    check(faults([&] { sceVideodecMapMemory(shortCtrlHandle.As<Ctrl>(), memory); }), "map memory did not fault on a control block whose handle cannot be read");
    const std::uint64_t memoryTailSize = 0x28;
    PageTail shortMemoryFields(&memoryTailSize, sizeof(memoryTailSize));
    check(faults([&] { sceVideodecMapMemory(&ctrl, shortMemoryFields.As<const void>()); }), "map memory did not fault on a memory block whose fields cannot be read");
    check(sceVideodecMapMemory(&wrongSize, memory) == ErrorStructSize, "map memory accepted a control block size other than 24");
    for (const std::uint64_t size : {0ull, 0x18ull, 0x1full, 0x21ull, 0x30ull, 0x40ull, 0x47ull, 0x49ull, 0x50ull}) {
        setSize(size);
        check(sceVideodecMapMemory(&noHandle, memory) == ErrorStructSize, "map memory did not check the memory block size before the handle");
    }
    for (const std::uint64_t size : {0x20ull, 0x28ull, 0x48ull}) {
        setSize(size);
        setFlags(1);
        check(sceVideodecMapMemory(&noHandle, memory) == ErrorHandle, "map memory accepted a control block without a handle");
    }
    for (const std::uint64_t size : {0x28ull, 0x48ull}) {
        setSize(size);
        for (const std::uint32_t flags : {1u, 0x80000000u, 0xffffffffu}) {
            setFlags(flags);
            check(sceVideodecMapMemory(&ctrl, memory) == ErrorApiFail, "map memory accepted a non-zero field at 0x20");
        }
    }
}

std::vector<std::uint8_t> buildVuiTestSps(bool hasVui) {
    std::vector<std::uint8_t> rbsp;
    std::uint8_t currentByte = 0;
    unsigned bitCount = 0;
    const auto pushBit = [&](unsigned bit) {
        currentByte = static_cast<std::uint8_t>((currentByte << 1u) | (bit & 1u));
        if (++bitCount == 8) {
            rbsp.push_back(currentByte);
            currentByte = 0;
            bitCount = 0;
        }
    };
    const auto pushBits = [&](std::uint32_t value, unsigned count) {
        for (unsigned shift = count; shift-- > 0;) pushBit((value >> shift) & 1u);
    };
    const auto pushUe = [&](std::uint32_t value) {
        const std::uint32_t code = value + 1;
        unsigned bits = 0;
        for (std::uint32_t temp = code; temp > 1; temp >>= 1u) ++bits;
        for (unsigned zero = 0; zero < bits; ++zero) pushBit(0);
        pushBits(code, bits + 1);
    };
    for (std::size_t index = SpsOffset + 1; index < SpsOffset + 8; ++index) pushBits(Stream[index], 8);
    pushBits(static_cast<std::uint32_t>(Stream[SpsOffset + 8]) >> 2u, 6);
    pushBit(hasVui ? 1u : 0u);
    if (hasVui) {
        pushBit(1u);
        pushBits(255u, 8);
        pushBits(4u, 16);
        pushBits(3u, 16);
        pushBit(0u);
        pushBit(1u);
        pushBits(5u, 3);
        pushBit(1u);
        pushBit(1u);
        pushBits(1u, 8);
        pushBits(1u, 8);
        pushBits(1u, 8);
        pushBit(0u);
        pushBit(1u);
        pushBits(1001u, 32);
        pushBits(60000u, 32);
        pushBit(1u);
        pushBit(0u);
        pushBit(0u);
        pushBit(0u);
        pushBit(1u);
        pushBit(1u);
        pushUe(0u);
        pushUe(0u);
        pushUe(8u);
        pushUe(8u);
        pushUe(2u);
        pushUe(4u);
    }
    pushBit(1u);
    if (bitCount != 0) rbsp.push_back(static_cast<std::uint8_t>(currentByte << (8u - bitCount)));
    std::vector<std::uint8_t> nal{Stream[SpsOffset]};
    unsigned zeros = 0;
    for (const auto byte : rbsp) {
        if (zeros == 2 && byte <= 3u) {
            nal.push_back(3u);
            zeros = 0;
        }
        nal.push_back(byte);
        zeros = byte == 0u ? std::min(zeros + 1u, 2u) : 0u;
    }
    return nal;
}

void testAvcVuiMetadata() {
    const auto makeUnits = [](bool hasVui) {
        auto units = accessUnits(false);
        const auto sps = buildVuiTestSps(hasVui);
        check(units[0][SpsOffset] == 0x67 && units[0][SpsOffset + CroppedSps.size()] == 0 && units[0][SpsOffset + CroppedSps.size() + 1] == 0,
              "unexpected SPS layout in fixture stream");
        units[0].erase(units[0].begin() + static_cast<std::ptrdiff_t>(SpsOffset),
                       units[0].begin() + static_cast<std::ptrdiff_t>(SpsOffset + CroppedSps.size()));
        units[0].insert(units[0].begin() + static_cast<std::ptrdiff_t>(SpsOffset), sps.begin(), sps.end());
        return units;
    };
    const auto checkClearedCodec = [](const PictureInfo& picture, const std::string& label) {
        for (const auto byte : picture.codec.reserved) {
            check(byte == 0, "sentinel bytes remained in codec.reserved for " + label);
        }
    };
    const auto verifyFullVui = [](const PictureInfo& picture, const std::string& phase) {
        const auto& avc = picture.codec.avc;
        check(avc.numUnitsInTick == 1001u && avc.timeScale == 60000u && avc.fixedFrameRateFlag == 1u,
              "full VUI timing info mismatch on " + phase);
        check(avc.aspectRatioIdc == 255u && avc.sarWidth == 4u && avc.sarHeight == 3u,
              "full VUI aspect ratio mismatch on " + phase);
        check(avc.colourPrimaries == 1u && avc.transferCharacteristics == 1u && avc.matrixCoefficients == 1u && avc.videoFullRangeFlag == 1u,
              "full VUI colour description mismatch on " + phase);
        check(avc.frameCropLeftOffset == 0u && avc.frameCropRightOffset == 0u &&
                  avc.frameCropTopOffset == 0u && avc.frameCropBottomOffset == (CodedHeight - Height) / 2u,
              "full VUI crop offset mismatch on " + phase);
    };
    const auto verifyClearedVui = [](const PictureInfo& picture, const std::string& phase) {
        const auto& avc = picture.codec.avc;
        check(avc.numUnitsInTick == 0u && avc.timeScale == 0u && avc.fixedFrameRateFlag == 0u,
              "non-VUI timing info was not cleared on " + phase);
        check(avc.aspectRatioIdc == 0u && avc.sarWidth == 0u && avc.sarHeight == 0u,
              "non-VUI aspect ratio was not cleared on " + phase);
        check(avc.colourPrimaries == 0u && avc.transferCharacteristics == 0u && avc.matrixCoefficients == 0u && avc.videoFullRangeFlag == 0u,
              "non-VUI colour description was not cleared on " + phase);
        check(avc.frameCropLeftOffset == 0u && avc.frameCropRightOffset == 0u &&
                  avc.frameCropTopOffset == 0u && avc.frameCropBottomOffset == (CodedHeight - Height) / 2u,
              "non-VUI crop offset mismatch on " + phase);
    };
    const auto runCase = [&](bool hasVui, const auto& verifyValid) {
        Session session;
        const auto units = makeUnits(hasVui);
        std::size_t decodeValid = 0;
        std::size_t flushValid = 0;
        std::size_t decodeInvalid = 0;
        std::size_t flushInvalid = 0;
        for (std::size_t unit = 0; unit < units.size(); ++unit) {
            const SceVideodec2::InputData input{sizeof(SceVideodec2::InputData), units[unit].data(), units[unit].size(), 1000 + unit, unit, 0xa0 + unit};
            auto target = session.MakeTarget();
            PictureInfo picture{sizeof(PictureInfo)};
            std::memset(picture.codec.reserved, 0x5a, sizeof(picture.codec.reserved));
            check(sceVideodecDecode(&session.ctrl, &input, &target, &picture) == 0, "VUI test decode failed");
            if (picture.isValid) {
                ++decodeValid;
                verifyValid(picture, "decode");
            } else {
                ++decodeInvalid;
                checkClearedCodec(picture, "invalid decode");
            }
        }
        for (;;) {
            auto target = session.MakeTarget();
            PictureInfo picture{sizeof(PictureInfo)};
            std::memset(picture.codec.reserved, 0x5a, sizeof(picture.codec.reserved));
            check(sceVideodecFlush(&session.ctrl, &target, &picture) == 0, "VUI test flush failed");
            if (!picture.isValid) {
                ++flushInvalid;
                checkClearedCodec(picture, "invalid flush");
                break;
            }
            ++flushValid;
            verifyValid(picture, "flush");
        }
        check(decodeValid > 0 && flushValid > 0 && decodeValid + flushValid == PictureHashes.size(),
              "VUI test stream did not emit expected decode and flush pictures");
        check(decodeInvalid > 0 && flushInvalid > 0, "VUI test stream did not exercise invalid decode and flush pictures");
    };
    runCase(true, verifyFullVui);
    runCase(false, verifyClearedVui);
}

}

int main() {
    try {
        testDecode();
        testDecodeCropped();
        testAvcCropUnits();
        testErrors();
        testCopyFailureLeavesPictureUntouched();
        testReadOnlyPictureInfoPreservesState();
        testPartiallyProtectedFrameBufferUntouched();
        testUnreadableAuDataReturnsAuPointer();
        testReadOnlyCtrlCreateDecoder();
        testConcurrentDecodeAndDelete();
        testReset();
        testDeepPicture();
        testDeepReorderedPicture();
        testQueryResourceInfo();
        testMapMemory();
        testAvcVuiMetadata();
        std::puts("Videodec tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
