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

void TestUnimplementedVirtuals() {
    Storage storage;
    Fill(storage);
    queue.deletes = 0;
    nextQueue = reinterpret_cast<WebRtcTaskQueueBase*>(&queue);
    Construct(Buffer(storage), &factory, false);
    WebRtcAudioDeviceBuffer* buffer = Buffer(storage);
    std::int16_t samples[2] = {};
    RequireThrows<std::runtime_error>([&] {
        SlotOf<std::int32_t(APS5_VABI*)(WebRtcAudioDeviceBuffer*, const void*, std::size_t)>(storage, 2)(buffer, samples, 1);
    });
    RequireThrows<std::runtime_error>([&] {
        SlotOf<std::int32_t(APS5_VABI*)(WebRtcAudioDeviceBuffer*, const void*, std::size_t, WebRtcOptionalInt64)>(storage, 3)(buffer, samples, 1, WebRtcOptionalInt64{});
    });
    RequireThrows<std::runtime_error>([&] { SlotOf<void(APS5_VABI*)(WebRtcAudioDeviceBuffer*, std::int32_t, std::int32_t)>(storage, 4)(buffer, 10, 20); });
    RequireThrows<std::runtime_error>([&] { SlotOf<std::int32_t(APS5_VABI*)(WebRtcAudioDeviceBuffer*)>(storage, 5)(buffer); });
    RequireThrows<std::runtime_error>([&] { SlotOf<std::int32_t(APS5_VABI*)(WebRtcAudioDeviceBuffer*, std::size_t)>(storage, 6)(buffer, 480); });
    RequireThrows<std::runtime_error>([&] { SlotOf<std::int32_t(APS5_VABI*)(WebRtcAudioDeviceBuffer*, void*)>(storage, 7)(buffer, samples); });
    DestroyThroughVtable(storage);
    Require(queue.deletes == 1);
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
    TestUnimplementedVirtuals();
    TestFactoryProtectingObjectLeavesItUntouched();
    TestInvalid();
#ifdef _WIN32
    TestHeldWrites();
#endif
    std::puts("webrtc::AudioDeviceBuffer constructor tests passed");
    return 0;
}
