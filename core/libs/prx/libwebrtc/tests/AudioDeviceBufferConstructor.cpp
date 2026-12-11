#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <set>
#include <source_location>
#include <stdexcept>
#include <string>
#include <utility>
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

namespace {

std::set<void*> live;

void* APS5_VABI TestAllocate(std::size_t size) {
    void* pointer = std::malloc(size ? size : 1);
    if (pointer)
        live.insert(pointer);
    return pointer;
}

void APS5_VABI TestFree(void* pointer) {
    if (!pointer)
        return;
    if (live.erase(pointer) != 1)
        std::abort();
    std::free(pointer);
}

void* APS5_VABI TestCalloc(std::size_t count, std::size_t size) {
    void* pointer = TestAllocate(count * size);
    std::memset(pointer, 0, count * size);
    return pointer;
}

void* APS5_VABI TestReallocate(void*, std::size_t) { std::abort(); }
void* APS5_VABI TestAlign(std::size_t, std::size_t size) { return TestAllocate(size); }
void* APS5_VABI TestRealign(void*, std::size_t, std::size_t) { std::abort(); }
int APS5_VABI TestPosixAlign(void** pointer, std::size_t, std::size_t size) {
    *pointer = TestAllocate(size);
    return 0;
}

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc AudioDeviceBuffer constructor check failed at line %u\n", location.line());
    std::abort();
}

template<typename TException, typename TAction> void RequireThrows(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const TException&) {
        return;
    }
    Require(false, location);
}

template<typename TAction> void RequireGuestFault(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        if (std::strstr(error.what(), "called with an input the console module faults on") != nullptr)
            return;
    }
    Require(false, location);
}

struct FakeFactory {
    const void* const* vtable;
};

struct FakeQueue {
    const void* const* vtable;
    int deletes;
};

int creates = 0;
const void* createdBy = nullptr;
std::string createdName;
std::int32_t createdPriority = -1;
WebRtcTaskQueueBase* nextQueue = nullptr;
std::function<void()> createAction;
std::function<void()> deleteAction;

void APS5_VABI Unexpected(void*) {
    Require(false);
}

void* APS5_VABI CreateTaskQueue(WebRtcTaskQueueBase** result, const void* factory, const char* name, std::size_t size, std::int32_t priority) {
    ++creates;
    createdBy = factory;
    createdName.assign(name, size);
    createdPriority = priority;
    *result = nextQueue;
    if (createAction)
        std::exchange(createAction, nullptr)();
    return result;
}

void APS5_VABI DeleteQueue(WebRtcTaskQueueBase* queue) {
    ++reinterpret_cast<FakeQueue*>(queue)->deletes;
    if (deleteAction)
        std::exchange(deleteAction, nullptr)();
}

const std::array<const void*, 3> FactoryVtable{
    reinterpret_cast<const void*>(&Unexpected), reinterpret_cast<const void*>(&Unexpected), reinterpret_cast<const void*>(&CreateTaskQueue)};
const std::array<const void*, 3> FactoryVtableWithoutCreate{
    reinterpret_cast<const void*>(&Unexpected), reinterpret_cast<const void*>(&Unexpected), nullptr};
const std::array<const void*, 5> QueueVtable{
    reinterpret_cast<const void*>(&DeleteQueue), reinterpret_cast<const void*>(&Unexpected), reinterpret_cast<const void*>(&Unexpected),
    reinterpret_cast<const void*>(&Unexpected), reinterpret_cast<const void*>(&Unexpected)};

FakeFactory factory{FactoryVtable.data()};
FakeQueue queue{QueueVtable.data(), 0};

constexpr std::size_t GuardSize = 32;
constexpr unsigned char Sentinel = 0xA5;

struct alignas(8) Storage {
    unsigned char bytes[sizeof(WebRtcAudioDeviceBuffer) + GuardSize];
};

WebRtcAudioDeviceBuffer* Buffer(Storage& storage) {
    return reinterpret_cast<WebRtcAudioDeviceBuffer*>(storage.bytes);
}

template<typename TValue> TValue At(const Storage& storage, std::size_t offset) {
    TValue value;
    std::memcpy(&value, storage.bytes + offset, sizeof(value));
    return value;
}

void Construct(WebRtcAudioDeviceBuffer* buffer, const void* taskQueueFactory, bool createDetached) {
    _ZN6webrtc17AudioDeviceBufferC1EPNS_16TaskQueueFactoryEb_nid_postfix(buffer, static_cast<const WebRtcTaskQueueFactory*>(taskQueueFactory), createDetached);
}

void Fill(Storage& storage) {
    std::memset(storage.bytes, Sentinel, sizeof(storage.bytes));
}

const void* const* VtableOf(const Storage& storage) {
    return At<const void* const*>(storage, 0);
}

template<typename TFunction> TFunction SlotOf(const Storage& storage, std::size_t slot) {
    return reinterpret_cast<TFunction>(const_cast<void*>(VtableOf(storage)[slot]));
}

void DestroyThroughVtable(Storage& storage) {
    SlotOf<void(APS5_VABI*)(WebRtcAudioDeviceBuffer*)>(storage, 0)(Buffer(storage));
}

bool AllZero(const Storage& storage, std::size_t begin, std::size_t end) {
    for (std::size_t offset = begin; offset < end; ++offset)
        if (storage.bytes[offset] != 0)
            return false;
    return true;
}

void RequireDefaults(const Storage& storage) {
    Require(VtableOf(storage) != nullptr);
    Require(VtableOf(storage)[-2] == nullptr && VtableOf(storage)[-1] == nullptr);
    for (std::size_t slot = 0; slot < 8; ++slot)
        Require(VtableOf(storage)[slot] != nullptr);
    Require(At<PthreadMutex>(storage, 16) != nullptr);
    Require(At<WebRtcTaskQueueBase*>(storage, 24) == reinterpret_cast<WebRtcTaskQueueBase*>(&queue));
    Require(At<void*>(storage, 32) == nullptr);
    Require(At<std::uint32_t>(storage, 40) == 0 && At<std::uint32_t>(storage, 44) == 0);
    Require(At<std::uint64_t>(storage, 48) == 0 && At<std::uint64_t>(storage, 56) == 0);
    Require(storage.bytes[64] == 0 && storage.bytes[65] == 0);
    Require(AllZero(storage, 72, 120));
    Require(storage.bytes[120] == 0);
    Require(At<std::int32_t>(storage, 124) == 0 && At<std::int32_t>(storage, 128) == 0);
    Require(storage.bytes[144] == 0 && storage.bytes[160] == 0);
    Require(At<std::uint64_t>(storage, 168) == 0 && At<std::int64_t>(storage, 176) == 0);
    Require(At<std::int16_t>(storage, 184) == 0 && At<std::int16_t>(storage, 186) == 0);
    Require(At<std::int64_t>(storage, 192) == 0);
    for (std::size_t offset = 200; offset < 208; ++offset)
        Require(storage.bytes[offset] == Sentinel);
    Require(AllZero(storage, 208, 244));
    Require(AllZero(storage, 248, 284));
    Require(storage.bytes[288] == 1 && storage.bytes[289] == 0);
    Require(At<std::int32_t>(storage, 296) == 0);
    Require(At<std::int64_t>(storage, 304) == 0 && At<std::int64_t>(storage, 312) == 0);
    Require(At<std::int64_t>(storage, 320) == std::numeric_limits<std::int64_t>::min());
    Require(At<std::int64_t>(storage, 328) == 0);
    for (std::size_t offset = sizeof(WebRtcAudioDeviceBuffer); offset < sizeof(storage.bytes); ++offset)
        Require(storage.bytes[offset] == Sentinel);
}

void TestConstructs(bool createDetached) {
    Storage storage;
    Fill(storage);
    queue.deletes = 0;
    nextQueue = reinterpret_cast<WebRtcTaskQueueBase*>(&queue);
    const int before = creates;
    Construct(Buffer(storage), &factory, createDetached);
    Require(creates == before + 1);
    Require(createdBy == &factory);
    Require(createdName == "AudioDeviceBufferTimer");
    Require(createdPriority == 0);
    Require(queue.deletes == 0);
    RequireDefaults(storage);

    WebRtcAudioDeviceBuffer* buffer = Buffer(storage);
    Require(pthread_mutex_lock_nid_postfix(&buffer->lock) == 0);
    Require(pthread_mutex_unlock_nid_postfix(&buffer->lock) == 0);
    Require(_ZN6webrtc17AudioDeviceBuffer22SetRecordingSampleRateEj_nid_postfix(buffer, 48000) == 0);
    Require(_ZN6webrtc17AudioDeviceBuffer18SetPlayoutChannelsEm_nid_postfix(buffer, 2) == 0);
    Require(_ZN6webrtc17AudioDeviceBuffer12StartPlayoutEv_nid_postfix(buffer) == 0);
    Require(At<std::uint32_t>(storage, 40) == 48000 && At<std::uint64_t>(storage, 56) == 2 && storage.bytes[64] == 1);
    Require(_ZN6webrtc17AudioDeviceBuffer11StopPlayoutEv_nid_postfix(buffer) == 0);

    const PthreadMutex constructed = buffer->lock;
    DestroyThroughVtable(storage);
    Require(queue.deletes == 1);
    Require(At<WebRtcTaskQueueBase*>(storage, 24) == nullptr);
    Require(buffer->lock != constructed);
    Require(pthread_mutex_destroy_nid_postfix(&buffer->lock) != 0);
    Require(live.empty());
}

void TestNullQueue() {
    Storage storage;
    Fill(storage);
    const Storage untouched = storage;
    nextQueue = nullptr;
    const int before = creates;
    RequireThrows<std::invalid_argument>([&] { Construct(Buffer(storage), &factory, false); });
    Require(creates == before + 1);
    Require(std::memcmp(storage.bytes, untouched.bytes, sizeof(storage.bytes)) == 0);
    Require(live.empty());
}

void TestDeletingDestructorReleasesBuffers() {
    auto* buffer = static_cast<WebRtcAudioDeviceBuffer*>(_Znwm_nid_postfix(sizeof(WebRtcAudioDeviceBuffer)));
    queue.deletes = 0;
    nextQueue = reinterpret_cast<WebRtcTaskQueueBase*>(&queue);
    Construct(buffer, &factory, false);
    buffer->playBuffer.data = static_cast<std::int16_t*>(_Znam_nid_postfix(960 * sizeof(std::int16_t)));
    buffer->playBuffer.size = 960;
    buffer->playBuffer.capacity = 960;
    buffer->recBuffer.data = static_cast<std::int16_t*>(_Znam_nid_postfix(480 * sizeof(std::int16_t)));
    buffer->recBuffer.size = 480;
    buffer->recBuffer.capacity = 480;
    Require(live.size() == 3);
    const auto* vtable = static_cast<const void* const*>(buffer->vtable);
    reinterpret_cast<void(APS5_VABI*)(WebRtcAudioDeviceBuffer*)>(const_cast<void*>(vtable[1]))(buffer);
    Require(queue.deletes == 1);
    Require(live.empty());
}

void TestDestructorRereadsBuffersAfterDelete() {
    auto* buffer = static_cast<WebRtcAudioDeviceBuffer*>(_Znwm_nid_postfix(sizeof(WebRtcAudioDeviceBuffer)));
    queue.deletes = 0;
    nextQueue = reinterpret_cast<WebRtcTaskQueueBase*>(&queue);
    Construct(buffer, &factory, false);
    buffer->playBuffer.data = static_cast<std::int16_t*>(_Znam_nid_postfix(960 * sizeof(std::int16_t)));
    buffer->playBuffer.size = 960;
    buffer->playBuffer.capacity = 960;
    deleteAction = [buffer] {
        _ZdaPv_nid_postfix(buffer->playBuffer.data);
        buffer->playBuffer.data = static_cast<std::int16_t*>(_Znam_nid_postfix(480 * sizeof(std::int16_t)));
        buffer->playBuffer.size = 480;
        buffer->playBuffer.capacity = 480;
    };
    const auto* vtable = static_cast<const void* const*>(buffer->vtable);
    reinterpret_cast<void(APS5_VABI*)(WebRtcAudioDeviceBuffer*)>(const_cast<void*>(vtable[1]))(buffer);
    Require(queue.deletes == 1 && !deleteAction);
    Require(live.empty());
}

class ReadOnlyPage {
public:
    explicit ReadOnlyPage(const void* initial, std::size_t size) {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        _size = info.dwPageSize != 0 ? info.dwPageSize : 4096u;
        _page = VirtualAlloc(nullptr, _size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Require(_page != nullptr);
        std::memcpy(_page, initial, size);
        DWORD oldProtect = 0;
        Require(VirtualProtect(_page, _size, PAGE_READONLY, &oldProtect) != 0);
#else
        const long pageSize = sysconf(_SC_PAGESIZE);
        _size = pageSize > 0 ? static_cast<std::size_t>(pageSize) : 4096u;
        _page = mmap(nullptr, _size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(_page != MAP_FAILED);
        std::memcpy(_page, initial, size);
        Require(mprotect(_page, _size, PROT_READ) == 0);
#endif
    }

    ~ReadOnlyPage() {
#ifdef _WIN32
        VirtualFree(_page, 0, MEM_RELEASE);
#else
        munmap(_page, _size);
#endif
    }

    ReadOnlyPage(const ReadOnlyPage&) = delete;
    ReadOnlyPage& operator=(const ReadOnlyPage&) = delete;

    void* Get() const { return _page; }

private:
    void* _page = nullptr;
    std::size_t _size = 0;
};

struct FakeTransport {
    const void* const* vtable;
};

struct TransportCalls {
    int recorded = 0;
    int needMorePlay = 0;
    const void* samples = nullptr;
    std::size_t frames = 0;
    std::size_t bytesPerFrame = 0;
    std::size_t channels = 0;
    std::uint32_t sampleRate = 0;
    std::uint32_t totalDelay = 0;
    std::int32_t clockDrift = 0;
    std::uint32_t currentMicLevel = 0;
    bool keyPressed = false;
    bool wroteMicLevel = false;
    WebRtcOptionalInt64 timestamp{0, false};
    std::size_t samplesOut = 0;
    std::int16_t fill = 0;
};

TransportCalls transportCalls;

WebRtcAudioDeviceBuffer* observed = nullptr;
std::uint64_t observedSize = 0;
const void* observedData = nullptr;
const void* observedArgument = nullptr;

std::uintptr_t watchedWriteAddress = 0;
std::size_t watchedWriteBytes = 0;
int watchedWriteHits = 0;

void ClobberErrnoHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == watchedWriteAddress && bytes == watchedWriteBytes)
        ++watchedWriteHits;
    errno = EIO;
}

struct ScopedHostWriteHook {
    ScopedHostWriteHook() { GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ClobberErrnoHostWriteHook); }
    ~ScopedHostWriteHook() { GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr); }
    ScopedHostWriteHook(const ScopedHostWriteHook&) = delete;
    ScopedHostWriteHook& operator=(const ScopedHostWriteHook&) = delete;
};

struct ThrowingWrite {
    std::uintptr_t address = 0;
    std::size_t bytes = 0;
    bool anyAddress = false;
    bool armed = false;
    bool fired = false;
};

ThrowingWrite throwingWrite;

void ThrowingHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (!throwingWrite.armed || throwingWrite.fired)
        return;
    const bool match = throwingWrite.anyAddress ? bytes == throwingWrite.bytes : address == throwingWrite.address && bytes == throwingWrite.bytes;
    if (!match)
        return;
    throwingWrite.fired = true;
    throw std::runtime_error("host write hook");
}

struct ScopedThrowingHook {
    explicit ScopedThrowingHook(const ThrowingWrite& write) {
        throwingWrite = write;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ThrowingHostWriteHook);
    }
    ~ScopedThrowingHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        throwingWrite.armed = false;
    }
    ScopedThrowingHook(const ScopedThrowingHook&) = delete;
    ScopedThrowingHook& operator=(const ScopedThrowingHook&) = delete;
};

std::int32_t APS5_VABI DeprecatedRecorded(WebRtcAudioTransport*, const void*, std::size_t, std::size_t, std::size_t, std::uint32_t,
                                          std::uint32_t, std::int32_t, std::uint32_t, bool, std::uint32_t*) {
    Require(false);
    return 0;
}

std::int32_t APS5_VABI Recorded(WebRtcAudioTransport*, const void* samples, std::size_t frames, std::size_t bytesPerFrame, std::size_t channels,
                                std::uint32_t sampleRate, std::uint32_t totalDelay, std::int32_t clockDrift, std::uint32_t currentMicLevel,
                                bool keyPressed, std::uint32_t* newMicLevel, WebRtcOptionalInt64 timestamp) {
    ++transportCalls.recorded;
    transportCalls.samples = samples;
    transportCalls.frames = frames;
    transportCalls.bytesPerFrame = bytesPerFrame;
    transportCalls.channels = channels;
    transportCalls.sampleRate = sampleRate;
    transportCalls.totalDelay = totalDelay;
    transportCalls.clockDrift = clockDrift;
    transportCalls.currentMicLevel = currentMicLevel;
    transportCalls.keyPressed = keyPressed;
    transportCalls.timestamp = timestamp;
    if (newMicLevel) {
        transportCalls.wroteMicLevel = true;
        *newMicLevel = 42;
    }
    return 0;
}

std::int32_t APS5_VABI NeedMorePlayData(WebRtcAudioTransport*, std::size_t samples, std::size_t bytesPerFrame, std::size_t channels,
                                        std::uint32_t sampleRate, void* audioSamples, std::size_t* samplesOut, std::int64_t* elapsedTimeMs,
                                        std::int64_t* ntpTimeMs) {
    ++transportCalls.needMorePlay;
    transportCalls.frames = samples;
    transportCalls.bytesPerFrame = bytesPerFrame;
    transportCalls.channels = channels;
    transportCalls.sampleRate = sampleRate;
    if (observed) {
        observedSize = observed->playBuffer.size;
        observedData = observed->playBuffer.data;
        observedArgument = audioSamples;
    }
    const std::size_t count = transportCalls.samplesOut ? transportCalls.samplesOut : samples * channels;
    auto* output = static_cast<std::int16_t*>(audioSamples);
    for (std::size_t index = 0; index < count; ++index) output[index] = transportCalls.fill;
    if (samplesOut) *samplesOut = count;
    if (elapsedTimeMs) *elapsedTimeMs = 5;
    if (ntpTimeMs) *ntpTimeMs = 6;
    return 0;
}

void APS5_VABI PullRender(WebRtcAudioTransport*, int, int, std::size_t, std::size_t, void*, std::int64_t*, std::int64_t*) {
    Require(false);
}

void APS5_VABI TransportDestroy(WebRtcAudioTransport*) {
    Require(false);
}

const std::array<const void*, 8> TransportVtable{
    nullptr, nullptr,
    reinterpret_cast<const void*>(&DeprecatedRecorded), reinterpret_cast<const void*>(&Recorded),
    reinterpret_cast<const void*>(&NeedMorePlayData), reinterpret_cast<const void*>(&PullRender),
    reinterpret_cast<const void*>(&TransportDestroy), reinterpret_cast<const void*>(&TransportDestroy)};

FakeTransport transport{TransportVtable.data() + 2};

void RegisterTransport(WebRtcAudioDeviceBuffer* buffer) {
    Require(_ZN6webrtc17AudioDeviceBuffer21RegisterAudioCallbackEPNS_14AudioTransportE_nid_postfix(
                buffer, reinterpret_cast<WebRtcAudioTransport*>(&transport)) == 0);
}

void Configure(Storage& storage) {
    WebRtcAudioDeviceBuffer* buffer = Buffer(storage);
    Require(_ZN6webrtc17AudioDeviceBuffer22SetRecordingSampleRateEj_nid_postfix(buffer, 48000) == 0);
    Require(_ZN6webrtc17AudioDeviceBuffer20SetPlayoutSampleRateEj_nid_postfix(buffer, 48000) == 0);
    Require(_ZN6webrtc17AudioDeviceBuffer20SetRecordingChannelsEm_nid_postfix(buffer, 2) == 0);
    Require(_ZN6webrtc17AudioDeviceBuffer18SetPlayoutChannelsEm_nid_postfix(buffer, 2) == 0);
}

void Constructed(Storage& storage) {
    Fill(storage);
    queue.deletes = 0;
    nextQueue = reinterpret_cast<WebRtcTaskQueueBase*>(&queue);
    Construct(Buffer(storage), &factory, false);
}

using SetRecordedFunction = std::int32_t(APS5_VABI*)(WebRtcAudioDeviceBuffer*, const void*, std::size_t);
using SetRecordedTimestampFunction = std::int32_t(APS5_VABI*)(WebRtcAudioDeviceBuffer*, const void*, std::size_t, WebRtcOptionalInt64);
using SetVqeDataFunction = void(APS5_VABI*)(WebRtcAudioDeviceBuffer*, std::int32_t, std::int32_t);
using DeliverFunction = std::int32_t(APS5_VABI*)(WebRtcAudioDeviceBuffer*);
using RequestFunction = std::int32_t(APS5_VABI*)(WebRtcAudioDeviceBuffer*, std::size_t);
using GetFunction = std::int32_t(APS5_VABI*)(WebRtcAudioDeviceBuffer*, void*);

void TestRecordingHostWriteGuard() {
    Storage storage;
    Constructed(storage);
    Configure(storage);
    WebRtcAudioDeviceBuffer* buffer = Buffer(storage);
    const auto setRecorded = SlotOf<SetRecordedFunction>(storage, 2);
    std::array<std::int16_t, 2048> samples{};
    const ScopedHostWriteHook hook;

    Require(setRecorded(buffer, samples.data(), 480) == 0);
    const auto* const first = buffer->recBuffer.data;
    Require(first != nullptr);
    watchedWriteAddress = reinterpret_cast<std::uintptr_t>(first);
    watchedWriteBytes = 960 * sizeof(std::int16_t);
    watchedWriteHits = 0;
    errno = EDOM;
    Require(setRecorded(buffer, samples.data(), 480) == 0);
    Require(watchedWriteHits == 1);
    Require(errno == EDOM);

    const std::size_t liveBefore = live.size();
    errno = EDOM;
    Require(setRecorded(buffer, samples.data(), 500) == 0);
    Require(errno == EDOM);
    Require(live.size() == liveBefore);
    Require(buffer->recBuffer.capacity == 1440 && buffer->recBuffer.data != first);

    watchedWriteAddress = reinterpret_cast<std::uintptr_t>(buffer->recBuffer.data);
    watchedWriteBytes = 960 * sizeof(std::int16_t);
    watchedWriteHits = 0;
    errno = EDOM;
    Require(setRecorded(buffer, samples.data(), 480) == 0);
    Require(watchedWriteHits == 1);
    Require(errno == EDOM);

    DestroyThroughVtable(storage);
    Require(live.empty());
}

void TestRecordingAndPlayout() {
    Storage storage;
    Constructed(storage);
    Configure(storage);
    WebRtcAudioDeviceBuffer* buffer = Buffer(storage);
    RegisterTransport(buffer);

    SlotOf<SetVqeDataFunction>(storage, 4)(buffer, 7, 11);
    Require(At<std::int32_t>(storage, 124) == 7 && At<std::int32_t>(storage, 128) == 11);

    std::array<std::int16_t, 480 * 2> recorded{};
    for (std::size_t index = 0; index < recorded.size(); ++index) recorded[index] = static_cast<std::int16_t>(index);
    Require(SlotOf<SetRecordedFunction>(storage, 2)(buffer, recorded.data(), 480) == 0);
    Require(buffer->recBuffer.size == 960 && buffer->recBuffer.capacity >= 960 && buffer->recBuffer.data != nullptr);
    Require(std::memcmp(buffer->recBuffer.data, recorded.data(), sizeof(recorded)) == 0);
    Require(At<std::uint64_t>(storage, 208) == 1 && At<std::uint64_t>(storage, 224) == 480);
    Require(At<std::int16_t>(storage, 184) == 1 && At<std::int16_t>(storage, 240) == 0);

    transportCalls = {};
    Require(SlotOf<DeliverFunction>(storage, 5)(buffer) == 0);
    Require(transportCalls.recorded == 1 && transportCalls.wroteMicLevel);
    Require(transportCalls.samples == buffer->recBuffer.data && transportCalls.frames == 480);
    Require(transportCalls.bytesPerFrame == 4 && transportCalls.channels == 2 && transportCalls.sampleRate == 48000);
    Require(transportCalls.totalDelay == 18 && transportCalls.clockDrift == 0 && transportCalls.currentMicLevel == 0);
    Require(!transportCalls.keyPressed && !transportCalls.timestamp.engaged);

    const std::int64_t beforeNs = _ZN3rtc10TimeMicrosEv_nid_postfix() * 1000;
    Require(SlotOf<SetRecordedTimestampFunction>(storage, 3)(buffer, recorded.data(), 480, WebRtcOptionalInt64{beforeNs, true}) == 0);
    Require(buffer->captureTimestampNs.engaged && buffer->captureTimestampNs.value >= beforeNs);
    Require(buffer->alignOffsyncEstimationTime.engaged && buffer->alignOffsyncEstimationTime.value > 0);
    Require(buffer->captureTimestampNs.value <= _ZN3rtc10TimeMicrosEv_nid_postfix() * 1000);

    transportCalls = {};
    Require(SlotOf<DeliverFunction>(storage, 5)(buffer) == 0);
    Require(transportCalls.recorded == 1 && transportCalls.timestamp.engaged);
    Require(transportCalls.timestamp.value == buffer->captureTimestampNs.value);

    transportCalls = {};
    transportCalls.fill = 1234;
    transportCalls.samplesOut = 960;
    observed = buffer;
    Require(SlotOf<RequestFunction>(storage, 6)(buffer, 480) == 480);
    observed = nullptr;
    Require(transportCalls.needMorePlay == 1 && transportCalls.frames == 480);
    Require(transportCalls.bytesPerFrame == 4 && transportCalls.channels == 2 && transportCalls.sampleRate == 48000);
    Require(observedSize == 960 && observedData != nullptr && observedArgument == observedData);
    Require(buffer->playBuffer.size == 960 && buffer->playBuffer.data != nullptr);
    Require(At<std::uint64_t>(storage, 216) == 1 && At<std::uint64_t>(storage, 232) == 480);
    Require(At<std::int16_t>(storage, 186) == 1);

    std::array<std::int16_t, 960> playout{};
    Require(SlotOf<GetFunction>(storage, 7)(buffer, playout.data()) == 480);
    for (const std::int16_t sample : playout) Require(sample == 1234);

    const auto* const first = buffer->recBuffer.data;
    Require(SlotOf<SetRecordedFunction>(storage, 2)(buffer, recorded.data(), 240) == 0);
    Require(buffer->recBuffer.size == 480 && buffer->recBuffer.data == first);
    const std::size_t liveBefore = live.size();
    std::array<std::int16_t, 1920> grown{};
    Require(SlotOf<SetRecordedFunction>(storage, 2)(buffer, grown.data(), 500) == 0);
    Require(buffer->recBuffer.size == 1000 && buffer->recBuffer.data != first && live.size() == liveBefore);
    Require(buffer->recBuffer.capacity == 1440);

    transportCalls.samplesOut = 0;
    Require(SlotOf<RequestFunction>(storage, 6)(buffer, 500) == 500);
    Require(buffer->playBuffer.size == 1000 && buffer->playBuffer.capacity == 1440);

    DestroyThroughVtable(storage);
    Require(queue.deletes == 1 && live.empty());
}

void TestRecordingAndPlayoutWithoutTransport() {
    Storage storage;
    Constructed(storage);
    Configure(storage);
    WebRtcAudioDeviceBuffer* buffer = Buffer(storage);
    std::int16_t samples[4] = {};
    Require(SlotOf<SetRecordedFunction>(storage, 2)(buffer, samples, 2) == 0);
    Require(SlotOf<DeliverFunction>(storage, 5)(buffer) == 0);
    Require(SlotOf<RequestFunction>(storage, 6)(buffer, 480) == 0);
    Require(buffer->playBuffer.size == 960);
    Require(At<std::uint64_t>(storage, 216) == 0);
    DestroyThroughVtable(storage);
    Require(live.empty());
}

void TestRecordingStatistics() {
    Storage storage;
    Constructed(storage);
    Configure(storage);
    WebRtcAudioDeviceBuffer* buffer = Buffer(storage);
    RegisterTransport(buffer);
    const auto setRecorded = SlotOf<SetRecordedFunction>(storage, 2);
    const auto request = SlotOf<RequestFunction>(storage, 6);

    std::array<std::int16_t, 2> silent{0, 0};
    for (int count = 0; count < 49; ++count)
        Require(setRecorded(buffer, silent.data(), 1) == 0);
    Require(At<std::int16_t>(storage, 184) == 49 && buffer->onlySilenceRecorded);
    Require(buffer->stats.recCallbacks == 49 && buffer->stats.recSamples == 49 && buffer->stats.maxRecLevel == 0);
    Require(setRecorded(buffer, silent.data(), 1) == 0);
    Require(At<std::int16_t>(storage, 184) == 0 && buffer->onlySilenceRecorded && buffer->stats.maxRecLevel == 0);

    std::array<std::int16_t, 2> loud{-30000, 5};
    for (int count = 0; count < 50; ++count)
        Require(setRecorded(buffer, loud.data(), 1) == 0);
    Require(buffer->stats.recCallbacks == 100 && buffer->stats.recSamples == 100);
    Require(buffer->stats.maxRecLevel == 30000 && !buffer->onlySilenceRecorded);
    Require(At<std::int16_t>(storage, 184) == 0);

    transportCalls = {};
    transportCalls.samplesOut = 960;
    transportCalls.fill = -2000;
    for (int count = 0; count < 50; ++count)
        Require(request(buffer, 480) == 480);
    Require(buffer->stats.playCallbacks == 50 && buffer->stats.playSamples == 24000);
    Require(buffer->stats.maxPlayLevel == 2000 && At<std::int16_t>(storage, 186) == 0);

    DestroyThroughVtable(storage);
    Require(live.empty());
}

void TestTimestampReuse() {
    Storage storage;
    Constructed(storage);
    Configure(storage);
    WebRtcAudioDeviceBuffer* buffer = Buffer(storage);
    RegisterTransport(buffer);
    const auto setRecorded = SlotOf<SetRecordedTimestampFunction>(storage, 3);
    std::array<std::int16_t, 960> recorded{};

    Require(!buffer->captureTimestampNs.engaged && !buffer->alignOffsyncEstimationTime.engaged);
    const std::int64_t nowUs = _ZN3rtc10TimeMicrosEv_nid_postfix();
    Require(setRecorded(buffer, recorded.data(), 480, WebRtcOptionalInt64{nowUs * 1000, true}) == 0);
    Require(buffer->alignOffsyncEstimationTime.engaged);
    Require(buffer->captureTimestampNs.engaged && buffer->captureTimestampNs.value <= _ZN3rtc10TimeMicrosEv_nid_postfix() * 1000);
    Require(buffer->captureTimestampNs.value >= nowUs * 1000 - 1000);

    constexpr std::int64_t FreshEstimationUs = std::numeric_limits<std::int64_t>::max();
    buffer->alignOffsyncEstimationTime = WebRtcOptionalInt64{FreshEstimationUs, true};
    constexpr std::int64_t ReusedOffsetUs = 5000;
    buffer->timestampAligner.prevTimeOffsetUs = ReusedOffsetUs;
    const std::int64_t capturerNs = _ZN3rtc10TimeMicrosEv_nid_postfix() * 1000;
    const std::int64_t expectedNs = capturerNs + ReusedOffsetUs * 1000;
    Require(setRecorded(buffer, recorded.data(), 480, WebRtcOptionalInt64{capturerNs, true}) == 0);
    Require(buffer->alignOffsyncEstimationTime.value == FreshEstimationUs);
    Require(buffer->captureTimestampNs.value == expectedNs);

    transportCalls = {};
    Require(SlotOf<DeliverFunction>(storage, 5)(buffer) == 0);
    Require(transportCalls.timestamp.engaged && transportCalls.timestamp.value == expectedNs);

    DestroyThroughVtable(storage);
    Require(live.empty());
}

void TestRecordingAndPlayoutRejections() {
    Storage storage;
    Constructed(storage);
    Configure(storage);
    WebRtcAudioDeviceBuffer* buffer = Buffer(storage);
    RegisterTransport(buffer);
    const auto setRecorded = SlotOf<SetRecordedFunction>(storage, 2);
    const auto deliver = SlotOf<DeliverFunction>(storage, 5);
    const auto request = SlotOf<RequestFunction>(storage, 6);
    const auto get = SlotOf<GetFunction>(storage, 7);

    RequireThrows<std::invalid_argument>([&] { setRecorded(buffer, nullptr, 480); });
    Require(buffer->recBuffer.size == 0);
    RequireThrows<std::invalid_argument>([&] { setRecorded(buffer, reinterpret_cast<const void*>(1), 480); });
    Require(buffer->recBuffer.size == 0);
    RequireThrows<std::invalid_argument>([&] { setRecorded(nullptr, nullptr, 1); });
    RequireThrows<std::invalid_argument>([&] { deliver(nullptr); });
    RequireThrows<std::invalid_argument>([&] { request(nullptr, 1); });
    RequireThrows<std::invalid_argument>([&] { get(nullptr, nullptr); });

    const ReadOnlyPage object(storage.bytes, sizeof(WebRtcAudioDeviceBuffer));
    std::int16_t samples[4] = {};
    RequireThrows<std::invalid_argument>([&] { setRecorded(static_cast<WebRtcAudioDeviceBuffer*>(object.Get()), samples, 2); });

    Require(SlotOf<RequestFunction>(storage, 6)(buffer, 480) == 480);
    std::array<std::int16_t, 960> unwritable{};
    const ReadOnlyPage destination(unwritable.data(), sizeof(unwritable));
    RequireThrows<std::invalid_argument>([&] { get(buffer, destination.Get()); });

    Storage silent;
    Constructed(silent);
    Require(SlotOf<DeliverFunction>(silent, 5)(Buffer(silent)) == 0);
    Require(SlotOf<RequestFunction>(silent, 6)(Buffer(silent), 480) == 0);
    Require(Buffer(silent)->playBuffer.size == 0);
    RequireThrows<std::invalid_argument>([&] { SlotOf<GetFunction>(silent, 7)(Buffer(silent), samples); });

    Storage channelLess;
    Constructed(channelLess);
    RegisterTransport(Buffer(channelLess));
    RequireGuestFault([&] { SlotOf<DeliverFunction>(channelLess, 5)(Buffer(channelLess)); });
    transportCalls = {};
    RequireGuestFault([&] { SlotOf<RequestFunction>(channelLess, 6)(Buffer(channelLess), 480); });
    Require(transportCalls.needMorePlay == 0);

    Storage inconsistent;
    Constructed(inconsistent);
    Configure(inconsistent);
    WebRtcAudioDeviceBuffer* corrupt = Buffer(inconsistent);
    RegisterTransport(corrupt);
    corrupt->recBuffer.size = 4;
    RequireThrows<std::invalid_argument>([&] { SlotOf<DeliverFunction>(inconsistent, 5)(corrupt); });
    corrupt->recBuffer.size = 0;
    corrupt->playBuffer = WebRtcAudioDeviceBufferSamples{0, 8, nullptr};
    RequireThrows<std::invalid_argument>([&] { SlotOf<GetFunction>(inconsistent, 7)(corrupt, samples); });
    auto* const shortBlock = static_cast<std::int16_t*>(_Znam_nid_postfix(8 * sizeof(std::int16_t)));
    corrupt->playBuffer = WebRtcAudioDeviceBufferSamples{960, 8, shortBlock};
    transportCalls = {};
    RequireThrows<std::invalid_argument>([&] { SlotOf<RequestFunction>(inconsistent, 6)(corrupt, 480); });
    Require(transportCalls.needMorePlay == 0);

    Storage overflow;
    Constructed(overflow);
    Configure(overflow);
    WebRtcAudioDeviceBuffer* wide = Buffer(overflow);
    Require(_ZN6webrtc17AudioDeviceBuffer20SetRecordingChannelsEm_nid_postfix(wide, 0x100000001ull) == 0);
    RequireThrows<std::invalid_argument>([&] { SlotOf<SetRecordedFunction>(overflow, 2)(wide, samples, 0x100000000ull); });
    RequireThrows<std::invalid_argument>([&] { SlotOf<SetRecordedFunction>(overflow, 2)(wide, samples, std::numeric_limits<std::size_t>::max()); });

    Storage huge;
    Constructed(huge);
    Require(_ZN6webrtc17AudioDeviceBuffer20SetRecordingChannelsEm_nid_postfix(Buffer(huge), 2) == 0);
    auto* const shortRecorded = static_cast<std::int16_t*>(_Znam_nid_postfix(64));
    Buffer(huge)->recBuffer = WebRtcAudioDeviceBufferSamples{0, 0x5555555555555562ull, shortRecorded};
    RequireThrows<std::invalid_argument>([&] { SlotOf<SetRecordedFunction>(huge, 2)(Buffer(huge), shortRecorded, 0x2AAAAAAAAAAAAAB2ull); });

    Storage saturated;
    Constructed(saturated);
    Configure(saturated);
    WebRtcAudioDeviceBuffer* extreme = Buffer(saturated);
    extreme->recStatCount = 32767;
    std::array<std::int16_t, 960> recorded{};
    Require(SlotOf<SetRecordedFunction>(saturated, 2)(extreme, recorded.data(), 480) == 0);
    Require(At<std::int16_t>(saturated, 184) == 0);
    extreme->alignOffsyncEstimationTime = WebRtcOptionalInt64{std::numeric_limits<std::int64_t>::max(), true};
    extreme->timestampAligner.prevTimeOffsetUs = std::numeric_limits<std::int64_t>::max();
    RequireThrows<std::invalid_argument>([&] { SlotOf<SetRecordedTimestampFunction>(saturated, 3)(extreme, recorded.data(), 480, WebRtcOptionalInt64{1000, true}); });
    extreme->timestampAligner.prevTimeOffsetUs = std::numeric_limits<std::int64_t>::min();
    RequireThrows<std::invalid_argument>([&] { SlotOf<SetRecordedTimestampFunction>(saturated, 3)(extreme, recorded.data(), 480, WebRtcOptionalInt64{-1000, true}); });
    extreme->timestampAligner.framesSeen = -1;
    extreme->timestampAligner.offsetUs = 0;
    extreme->alignOffsyncEstimationTime = WebRtcOptionalInt64{0, false};
    bool faulted = false;
    for (int attempt = 0; attempt < 3 && !faulted; ++attempt) {
        extreme->timestampAligner.framesSeen = -1;
        extreme->alignOffsyncEstimationTime = WebRtcOptionalInt64{0, false};
        try {
            SlotOf<SetRecordedTimestampFunction>(saturated, 3)(extreme, recorded.data(), 480, WebRtcOptionalInt64{0, true});
        } catch (const std::runtime_error& error) {
            faulted = std::strstr(error.what(), "called with an input the console module faults on") != nullptr;
        }
    }
    Require(faulted);

    DestroyThroughVtable(storage);
    DestroyThroughVtable(silent);
    DestroyThroughVtable(channelLess);
    DestroyThroughVtable(inconsistent);
    DestroyThroughVtable(overflow);
    DestroyThroughVtable(huge);
    DestroyThroughVtable(saturated);
    Require(live.empty());
}

class TwoPages {
public:
    TwoPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        _size = info.dwPageSize != 0 ? info.dwPageSize : 4096u;
        _base = static_cast<unsigned char*>(VirtualAlloc(nullptr, 2 * _size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        Require(_base != nullptr);
#else
        const long pageSize = sysconf(_SC_PAGESIZE);
        _size = pageSize > 0 ? static_cast<std::size_t>(pageSize) : 4096u;
        void* mapped = mmap(nullptr, 2 * _size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        _base = static_cast<unsigned char*>(mapped);
#endif
    }

    ~TwoPages() {
#ifdef _WIN32
        VirtualFree(_base, 0, MEM_RELEASE);
#else
        munmap(_base, 2 * _size);
#endif
    }

    TwoPages(const TwoPages&) = delete;
    TwoPages& operator=(const TwoPages&) = delete;

    unsigned char* Boundary() const { return _base + _size; }

    void ProtectSecond(bool readOnly) const {
#ifdef _WIN32
        DWORD oldProtect = 0;
        Require(VirtualProtect(Boundary(), _size, readOnly ? PAGE_READONLY : PAGE_READWRITE, &oldProtect) != 0);
#else
        Require(mprotect(Boundary(), _size, readOnly ? PROT_READ : PROT_READ | PROT_WRITE) == 0);
#endif
    }

private:
    unsigned char* _base = nullptr;
    std::size_t _size = 0;
};

struct WatchedHostWrite {
    std::uintptr_t address = 0;
    std::size_t bytes = 0;
};

TwoPages* failingStorePages = nullptr;
WatchedHostWrite failingStoreWrites[2];
int failingStoreWriteCount = 0;
bool failingStoreProtected = false;

void ArmFailingStore(TwoPages* pages, const WatchedHostWrite* writes, int count) {
    failingStorePages = pages;
    failingStoreWriteCount = count;
    failingStoreProtected = false;
    for (int index = 0; index < count; ++index)
        failingStoreWrites[index] = writes[index];
}

void ProtectFailingStoreHook(std::uintptr_t address, std::size_t bytes) {
    if (!failingStorePages || failingStoreProtected)
        return;
    for (int index = 0; index < failingStoreWriteCount; ++index) {
        if (address == failingStoreWrites[index].address && bytes == failingStoreWrites[index].bytes) {
            failingStoreProtected = true;
            failingStorePages->ProtectSecond(true);
            return;
        }
    }
}

void TestPreviousRecordingBlockFreedOnFailedStore() {
    TwoPages pages;
    auto* const buffer = reinterpret_cast<WebRtcAudioDeviceBuffer*>(pages.Boundary() - offsetof(WebRtcAudioDeviceBuffer, recStatCount));
    queue.deletes = 0;
    nextQueue = reinterpret_cast<WebRtcTaskQueueBase*>(&queue);
    Construct(buffer, &factory, false);
    Require(_ZN6webrtc17AudioDeviceBuffer20SetRecordingChannelsEm_nid_postfix(buffer, 2) == 0);
    const auto* const vtable = reinterpret_cast<const void* const*>(buffer->vtable);
    const auto setRecorded = reinterpret_cast<SetRecordedFunction>(const_cast<void*>(vtable[2]));
    std::array<std::int16_t, 2048> samples{};

    Require(setRecorded(buffer, samples.data(), 480) == 0);
    const std::int16_t* const first = buffer->recBuffer.data;
    Require(first != nullptr);
    const std::size_t liveBefore = live.size();
    const WatchedHostWrite watched[] = {{reinterpret_cast<std::uintptr_t>(&buffer->recStatCount), sizeof(buffer->recStatCount)}};
    ArmFailingStore(&pages, watched, 1);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ProtectFailingStoreHook);
    RequireThrows<std::invalid_argument>([&] { setRecorded(buffer, samples.data(), 500); });
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    failingStorePages = nullptr;

    Require(failingStoreProtected);
    Require(buffer->recBuffer.data != first && buffer->recBuffer.data != nullptr);
    Require(live.size() == liveBefore);
    Require(live.count(const_cast<void*>(static_cast<const void*>(first))) == 0);
    pages.ProtectSecond(false);
    reinterpret_cast<void(APS5_VABI*)(WebRtcAudioDeviceBuffer*)>(const_cast<void*>(vtable[0]))(buffer);
    Require(live.empty());
}

void TestSamplesDescriptorNeverTorn() {
    {
        TwoPages pages;
        auto* const buffer = reinterpret_cast<WebRtcAudioDeviceBuffer*>(
            pages.Boundary() - (offsetof(WebRtcAudioDeviceBuffer, recBuffer) + offsetof(WebRtcAudioDeviceBufferSamples, data)));
        queue.deletes = 0;
        nextQueue = reinterpret_cast<WebRtcTaskQueueBase*>(&queue);
        Construct(buffer, &factory, false);
        Require(_ZN6webrtc17AudioDeviceBuffer20SetRecordingChannelsEm_nid_postfix(buffer, 2) == 0);
        const auto* const vtable = reinterpret_cast<const void* const*>(buffer->vtable);
        const auto setRecorded = reinterpret_cast<SetRecordedFunction>(const_cast<void*>(vtable[2]));
        std::array<std::int16_t, 2048> samples{};

        Require(setRecorded(buffer, samples.data(), 480) == 0);
        const std::int16_t* const first = buffer->recBuffer.data;
        const std::uint64_t realCapacity = buffer->recBuffer.capacity;
        Require(first != nullptr && realCapacity == 960);
        const std::size_t liveBefore = live.size();
        const auto recOffset = offsetof(WebRtcAudioDeviceBuffer, recBuffer);
        const WatchedHostWrite watched[] = {
            {reinterpret_cast<std::uintptr_t>(reinterpret_cast<unsigned char*>(buffer) + recOffset), sizeof(WebRtcAudioDeviceBufferSamples)},
            {reinterpret_cast<std::uintptr_t>(&buffer->recBuffer.data), sizeof(buffer->recBuffer.data)}};
        ArmFailingStore(&pages, watched, 2);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ProtectFailingStoreHook);
        RequireThrows<std::invalid_argument>([&] { setRecorded(buffer, samples.data(), 500); });
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        failingStorePages = nullptr;

        Require(failingStoreProtected);
        Require(buffer->recBuffer.data == first);
        Require(buffer->recBuffer.capacity <= realCapacity);
        Require(buffer->recBuffer.size <= realCapacity);
        Require(live.size() == liveBefore);
        pages.ProtectSecond(false);
        reinterpret_cast<void(APS5_VABI*)(WebRtcAudioDeviceBuffer*)>(const_cast<void*>(vtable[0]))(buffer);
        Require(live.empty());
    }

    {
        TwoPages pages;
        auto* const buffer = reinterpret_cast<WebRtcAudioDeviceBuffer*>(
            pages.Boundary() - (offsetof(WebRtcAudioDeviceBuffer, playBuffer) + offsetof(WebRtcAudioDeviceBufferSamples, data)));
        queue.deletes = 0;
        nextQueue = reinterpret_cast<WebRtcTaskQueueBase*>(&queue);
        Construct(buffer, &factory, false);
        Require(_ZN6webrtc17AudioDeviceBuffer18SetPlayoutChannelsEm_nid_postfix(buffer, 2) == 0);
        const auto* const vtable = reinterpret_cast<const void* const*>(buffer->vtable);
        const auto request = reinterpret_cast<RequestFunction>(const_cast<void*>(vtable[6]));

        Require(request(buffer, 480) == 0);
        const std::int16_t* const first = buffer->playBuffer.data;
        const std::uint64_t realCapacity = buffer->playBuffer.capacity;
        Require(first != nullptr && realCapacity == 960);
        const std::size_t liveBefore = live.size();
        const auto playOffset = offsetof(WebRtcAudioDeviceBuffer, playBuffer);
        const WatchedHostWrite watched[] = {
            {reinterpret_cast<std::uintptr_t>(reinterpret_cast<unsigned char*>(buffer) + playOffset), sizeof(WebRtcAudioDeviceBufferSamples)},
            {reinterpret_cast<std::uintptr_t>(&buffer->playBuffer.data), sizeof(buffer->playBuffer.data)}};
        ArmFailingStore(&pages, watched, 2);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ProtectFailingStoreHook);
        RequireThrows<std::invalid_argument>([&] { request(buffer, 500); });
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        failingStorePages = nullptr;

        Require(failingStoreProtected);
        Require(buffer->playBuffer.data == first);
        Require(buffer->playBuffer.capacity <= realCapacity);
        Require(buffer->playBuffer.size <= realCapacity);
        Require(live.size() == liveBefore);
        pages.ProtectSecond(false);
        reinterpret_cast<void(APS5_VABI*)(WebRtcAudioDeviceBuffer*)>(const_cast<void*>(vtable[0]))(buffer);
        Require(live.empty());
    }
}

void TestSamplesCapacityStoreFailure() {
    {
        TwoPages pages;
        auto* const buffer = reinterpret_cast<WebRtcAudioDeviceBuffer*>(
            pages.Boundary() - (offsetof(WebRtcAudioDeviceBuffer, recBuffer) + offsetof(WebRtcAudioDeviceBufferSamples, capacity)));
        queue.deletes = 0;
        nextQueue = reinterpret_cast<WebRtcTaskQueueBase*>(&queue);
        Construct(buffer, &factory, false);
        Require(_ZN6webrtc17AudioDeviceBuffer20SetRecordingChannelsEm_nid_postfix(buffer, 2) == 0);
        const auto* const vtable = reinterpret_cast<const void* const*>(buffer->vtable);
        const auto setRecorded = reinterpret_cast<SetRecordedFunction>(const_cast<void*>(vtable[2]));
        std::array<std::int16_t, 2048> samples{};

        Require(setRecorded(buffer, samples.data(), 480) == 0);
        const std::int16_t* const first = buffer->recBuffer.data;
        Require(first != nullptr && buffer->recBuffer.capacity == 960);
        const std::size_t liveBefore = live.size();

        const WatchedHostWrite watched[] = {{reinterpret_cast<std::uintptr_t>(&buffer->recBuffer.capacity), sizeof(buffer->recBuffer.capacity)}};
        ArmFailingStore(&pages, watched, 1);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ProtectFailingStoreHook);
        RequireThrows<std::invalid_argument>([&] { setRecorded(buffer, samples.data(), 500); });
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        failingStorePages = nullptr;

        Require(failingStoreProtected);
        Require(buffer->recBuffer.data != first && buffer->recBuffer.data != nullptr);
        Require(buffer->recBuffer.size <= buffer->recBuffer.capacity);
        Require(buffer->recBuffer.size == 960 && buffer->recBuffer.capacity == 960);
        Require(live.size() == liveBefore);
        pages.ProtectSecond(false);
        Require(setRecorded(buffer, samples.data(), 500) == 0);
        Require(buffer->recBuffer.size == 1000 && buffer->recBuffer.capacity == 1440);
        Require(live.size() == liveBefore);
        reinterpret_cast<void(APS5_VABI*)(WebRtcAudioDeviceBuffer*)>(const_cast<void*>(vtable[0]))(buffer);
        Require(live.empty());
    }

    {
        TwoPages pages;
        auto* const buffer = reinterpret_cast<WebRtcAudioDeviceBuffer*>(
            pages.Boundary() - (offsetof(WebRtcAudioDeviceBuffer, playBuffer) + offsetof(WebRtcAudioDeviceBufferSamples, capacity)));
        queue.deletes = 0;
        nextQueue = reinterpret_cast<WebRtcTaskQueueBase*>(&queue);
        Construct(buffer, &factory, false);
        Require(_ZN6webrtc17AudioDeviceBuffer18SetPlayoutChannelsEm_nid_postfix(buffer, 2) == 0);
        const auto* const vtable = reinterpret_cast<const void* const*>(buffer->vtable);
        const auto request = reinterpret_cast<RequestFunction>(const_cast<void*>(vtable[6]));

        Require(request(buffer, 480) == 0);
        const std::int16_t* const first = buffer->playBuffer.data;
        Require(first != nullptr && buffer->playBuffer.capacity == 960);
        const std::size_t liveBefore = live.size();

        const WatchedHostWrite watched[] = {{reinterpret_cast<std::uintptr_t>(&buffer->playBuffer.capacity), sizeof(buffer->playBuffer.capacity)}};
        ArmFailingStore(&pages, watched, 1);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ProtectFailingStoreHook);
        RequireThrows<std::invalid_argument>([&] { request(buffer, 500); });
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        failingStorePages = nullptr;

        Require(failingStoreProtected);
        Require(buffer->playBuffer.data != first && buffer->playBuffer.data != nullptr);
        Require(buffer->playBuffer.size <= buffer->playBuffer.capacity);
        Require(buffer->playBuffer.size == 960 && buffer->playBuffer.capacity == 960);
        Require(live.size() == liveBefore);
        pages.ProtectSecond(false);
        Require(request(buffer, 500) == 0);
        Require(buffer->playBuffer.size == 1000 && buffer->playBuffer.capacity == 1440);
        Require(live.size() == liveBefore);
        reinterpret_cast<void(APS5_VABI*)(WebRtcAudioDeviceBuffer*)>(const_cast<void*>(vtable[0]))(buffer);
        Require(live.empty());
    }
}

void TestEstimationFollowsAligner() {
    TwoPages pages;
    auto* const buffer = reinterpret_cast<WebRtcAudioDeviceBuffer*>(
        pages.Boundary() - offsetof(WebRtcAudioDeviceBuffer, timestampAligner));
    queue.deletes = 0;
    nextQueue = reinterpret_cast<WebRtcTaskQueueBase*>(&queue);
    Construct(buffer, &factory, false);
    Require(_ZN6webrtc17AudioDeviceBuffer20SetRecordingChannelsEm_nid_postfix(buffer, 2) == 0);
    const auto* const vtable = reinterpret_cast<const void* const*>(buffer->vtable);
    const auto setRecorded = reinterpret_cast<SetRecordedTimestampFunction>(const_cast<void*>(vtable[3]));
    std::array<std::int16_t, 960> recorded{};

    buffer->timestampAligner.prevTimeOffsetUs = 0;
    buffer->alignOffsyncEstimationTime = WebRtcOptionalInt64{0, false};
    const std::int64_t nowNs = _ZN3rtc10TimeMicrosEv_nid_postfix() * 1000;

    const WatchedHostWrite watched[] = {{reinterpret_cast<std::uintptr_t>(&buffer->timestampAligner), sizeof(buffer->timestampAligner)}};
    ArmFailingStore(&pages, watched, 1);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ProtectFailingStoreHook);
    RequireThrows<std::invalid_argument>([&] { setRecorded(buffer, recorded.data(), 480, WebRtcOptionalInt64{nowNs, true}); });
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    failingStorePages = nullptr;

    Require(failingStoreProtected);
    Require(!buffer->alignOffsyncEstimationTime.engaged);
    Require(buffer->timestampAligner.prevTimeOffsetUs == 0);
    pages.ProtectSecond(false);
    reinterpret_cast<void(APS5_VABI*)(WebRtcAudioDeviceBuffer*)>(const_cast<void*>(vtable[0]))(buffer);
    Require(live.empty());
}

void TestGrownBlockFreedWhenWriteThrows() {
    Storage storage;
    Constructed(storage);
    Configure(storage);
    WebRtcAudioDeviceBuffer* buffer = Buffer(storage);
    const auto setRecorded = SlotOf<SetRecordedFunction>(storage, 2);
    const auto request = SlotOf<RequestFunction>(storage, 6);
    std::array<std::int16_t, 2048> samples{};

    Require(setRecorded(buffer, samples.data(), 480) == 0);
    const std::int16_t* const recFirst = buffer->recBuffer.data;
    Require(recFirst != nullptr && buffer->recBuffer.capacity == 960);
    const std::size_t recLive = live.size();

    {
        const ScopedThrowingHook hook(ThrowingWrite{0, 2000, true, true, false});
        RequireThrows<std::runtime_error>([&] { setRecorded(buffer, samples.data(), 500); });
        Require(throwingWrite.fired);
    }
    Require(buffer->recBuffer.data == recFirst && buffer->recBuffer.size == 960 && buffer->recBuffer.capacity == 960);
    Require(live.size() == recLive);

    {
        const ScopedThrowingHook hook(ThrowingWrite{reinterpret_cast<std::uintptr_t>(&buffer->recBuffer.data), sizeof(buffer->recBuffer.data), false, true, false});
        RequireThrows<std::runtime_error>([&] { setRecorded(buffer, samples.data(), 500); });
        Require(throwingWrite.fired);
    }
    Require(buffer->recBuffer.data == recFirst && buffer->recBuffer.size == 960 && buffer->recBuffer.capacity == 960);
    Require(live.size() == recLive);

    Require(request(buffer, 480) == 0);
    const std::int16_t* const playFirst = buffer->playBuffer.data;
    Require(playFirst != nullptr && buffer->playBuffer.capacity == 960);
    const std::size_t playLive = live.size();
    {
        const ScopedThrowingHook hook(ThrowingWrite{reinterpret_cast<std::uintptr_t>(&buffer->playBuffer.data), sizeof(buffer->playBuffer.data), false, true, false});
        RequireThrows<std::runtime_error>([&] { request(buffer, 500); });
        Require(throwingWrite.fired);
    }
    Require(buffer->playBuffer.data == playFirst && buffer->playBuffer.size == 960 && buffer->playBuffer.capacity == 960);
    Require(live.size() == playLive);

    DestroyThroughVtable(storage);
    Require(live.empty());
}

void TestFactoryProtectingObjectLeavesItUntouched() {
    TwoPages pages;
    unsigned char* const object = pages.Boundary() - 256;
    std::memset(object, Sentinel, sizeof(WebRtcAudioDeviceBuffer));
    queue.deletes = 0;
    nextQueue = reinterpret_cast<WebRtcTaskQueueBase*>(&queue);
    createAction = [&pages] { pages.ProtectSecond(true); };
    RequireThrows<std::invalid_argument>([&] { Construct(reinterpret_cast<WebRtcAudioDeviceBuffer*>(object), &factory, false); });
    Require(!createAction && queue.deletes == 1);
    for (std::size_t offset = 0; offset < sizeof(WebRtcAudioDeviceBuffer); ++offset)
        Require(object[offset] == Sentinel);
    pages.ProtectSecond(false);
    Require(live.empty());
}

void TestInvalid() {
    nextQueue = reinterpret_cast<WebRtcTaskQueueBase*>(&queue);
    const int before = creates;
    Storage storage;
    Fill(storage);
    const Storage untouched = storage;
    RequireThrows<std::invalid_argument>([] { Construct(nullptr, &factory, false); });
    RequireThrows<std::invalid_argument>([&] { Construct(Buffer(storage), nullptr, false); });
    FakeFactory withoutVtable{nullptr};
    RequireThrows<std::invalid_argument>([&] { Construct(Buffer(storage), &withoutVtable, false); });
    FakeFactory withoutCreate{FactoryVtableWithoutCreate.data()};
    RequireThrows<std::invalid_argument>([&] { Construct(Buffer(storage), &withoutCreate, false); });
    Require(std::memcmp(storage.bytes, untouched.bytes, sizeof(storage.bytes)) == 0);

    const ReadOnlyPage page(untouched.bytes, sizeof(WebRtcAudioDeviceBuffer));
    errno = EDOM;
    RequireThrows<std::invalid_argument>([&] { Construct(static_cast<WebRtcAudioDeviceBuffer*>(page.Get()), &factory, false); });
    Require(errno == EDOM);
    Require(std::memcmp(page.Get(), untouched.bytes, sizeof(WebRtcAudioDeviceBuffer)) == 0);
    Require(creates == before);
    RequireThrows<std::invalid_argument>([] { _ZN6webrtc17AudioDeviceBufferC1EPNS_16TaskQueueFactoryEb_nid_postfix(nullptr, nullptr, false); });
}

#ifdef _WIN32
constexpr std::size_t OwnedBlockBytes = 0x10000;
unsigned char* ownedBlock = nullptr;
int armProbes = 0;
int armedProbes = 0;

bool ArmOwnedBlock() {
    std::uint64_t word = 0;
    return GuestArena::GuestArenaArmOwned_nid_no_patch(reinterpret_cast<std::uintptr_t>(ownedBlock), OwnedBlockBytes, &word, 1, 1);
}

void ProbeArm() {
    ++armProbes;
    if (ArmOwnedBlock())
        ++armedProbes;
}

void ArmBlock() {
    Require(ArmOwnedBlock());
    armProbes = 0;
    armedProbes = 0;
}

void TestHeldWrites() {
    if (!GuestArena::GuestArenaWriteWatched_nid_postfix())
        return;
    ownedBlock = static_cast<unsigned char*>(GuestArena::GuestArenaAllocate_nid_postfix(OwnedBlockBytes, OwnedBlockBytes));
    Require(ownedBlock != nullptr);
    GuestArena::GuestArenaCommit_nid_postfix(ownedBlock, OwnedBlockBytes, PAGE_READWRITE, OwnedBlockBytes);
    auto* const buffer = reinterpret_cast<WebRtcAudioDeviceBuffer*>(ownedBlock + 64);
    std::memset(buffer, Sentinel, sizeof(*buffer));
    queue.deletes = 0;
    nextQueue = reinterpret_cast<WebRtcTaskQueueBase*>(&queue);
    ArmBlock();
    createAction = ProbeArm;
    Construct(buffer, &factory, false);
    Require(!createAction && armProbes == 1 && armedProbes == 0);
    Require(buffer->taskQueue == reinterpret_cast<WebRtcTaskQueueBase*>(&queue));
    const void* const* vtable = nullptr;
    std::memcpy(&vtable, buffer, sizeof(vtable));
    ArmBlock();
    deleteAction = ProbeArm;
    reinterpret_cast<void(APS5_VABI*)(WebRtcAudioDeviceBuffer*)>(const_cast<void*>(vtable[0]))(buffer);
    Require(!deleteAction && armProbes == 1 && armedProbes == 0);
    Require(queue.deletes == 1 && buffer->taskQueue == nullptr);
    Require(live.empty());
    GuestArena::GuestArenaReset_nid_postfix(ownedBlock, OwnedBlockBytes);
    GuestArena::GuestArenaRelease_nid_postfix(ownedBlock, OwnedBlockBytes);
    ownedBlock = nullptr;
}
#endif

}

int main() {
    const std::array<void*, 10> api{
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());
    TestConstructs(false);
    TestConstructs(true);
    TestNullQueue();
    TestDeletingDestructorReleasesBuffers();
    TestDestructorRereadsBuffersAfterDelete();

    TestRecordingAndPlayout();
    TestRecordingHostWriteGuard();
    TestRecordingAndPlayoutWithoutTransport();
    TestRecordingStatistics();
    TestTimestampReuse();
    TestRecordingAndPlayoutRejections();
    TestPreviousRecordingBlockFreedOnFailedStore();
    TestSamplesDescriptorNeverTorn();
    TestSamplesCapacityStoreFailure();
    TestEstimationFollowsAligner();
    TestGrownBlockFreedWhenWriteThrows();
    TestFactoryProtectingObjectLeavesItUntouched();
    TestInvalid();
#ifdef _WIN32
    TestHeldWrites();
#endif
    std::puts("webrtc::AudioDeviceBuffer constructor tests passed");
    return 0;
}
