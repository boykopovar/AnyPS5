#include "prx/libSceAgc/include/Agc.hpp"
#include "prx/libSceAgc/Misc/include/Semaphore.hpp"
#include "prx/libSceAgc/DcbFlow/include/Sync.hpp"
#include "prx/libSceAgc/Cb/include/Sync.hpp"
#include "prx/libSceAgc/Acb/include/Sync.hpp"
#include "prx/libSceAgc/Command/include/Packet.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/Shutdown.hpp"

#include <algorithm>
#include <array>
#include <barrier>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <cstdio>
#include <limits>
#include <memory>
#include <new>
#include <stdexcept>
#include <span>
#include <thread>
#include <vector>

namespace {

constexpr std::uint64_t blockBytes = 0x4000u;
constexpr std::uint64_t labelBytes = 32u;
constexpr std::uint64_t memoryBytes = 2u * blockBytes;
constexpr std::uint64_t storageBytes = 4u * blockBytes;
constexpr std::uint32_t labelCount = static_cast<std::uint32_t>(memoryBytes / labelBytes);
constexpr std::uint8_t guardByte = 0xa5u;
constexpr std::uint8_t labelByte = 0x5au;
constexpr int InvalidAlignment = static_cast<int>(0x8a6c0002u);
constexpr int OutOfRange = static_cast<int>(0x8a6c000bu);
constexpr int AlreadyRegistered = static_cast<int>(0x8a6c0048u);
constexpr int NotRegistered = static_cast<int>(0x8a6c0049u);

struct AlignedRelease {
    void operator()(std::uint8_t* memory) const { ::operator delete(memory, std::align_val_t{blockBytes}); }
};

std::unique_ptr<std::uint8_t, AlignedRelease> storage;
int hostWriteCalls = 0;

void CountHostWrite(std::uintptr_t, std::size_t) {
    ++hostWriteCalls;
}

void ClobberErrnoHostWrite(std::uintptr_t, std::size_t) {
    ++hostWriteCalls;
    errno = 99;
}

void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

template <typename TAction>
void expectFailure(TAction action) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        check(error.what()[0] != '\0', "empty exception message");
        return;
    }
    throw std::runtime_error("expected an exception");
}

template <typename TAction>
void expectFault(const char* function, TAction action) {
    constexpr const char* suffix = " called with an input the console module faults on";
    try {
        action();
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        const std::size_t functionLength = std::strlen(function);
        check(std::strncmp(message, function, functionLength) == 0
            && std::strncmp(message + functionLength, suffix, std::strlen(suffix)) == 0, "exception was not a console fault");
        return;
    }
    throw std::runtime_error("expected a console-fault exception");
}

std::uint8_t* memory() {
    return storage.get() + blockBytes;
}

std::vector<std::uint8_t> snapshot() {
    return {storage.get(), storage.get() + storageBytes};
}

void checkUnchanged(const std::vector<std::uint8_t>& before, const char* message) {
    check(std::equal(before.begin(), before.end(), storage.get()), message);
}

void fillStorage() {
    std::fill(storage.get(), storage.get() + storageBytes, guardByte);
    std::fill(memory(), memory() + memoryBytes, labelByte);
}

void testUnregistered() {
    std::array<void*, 3> labels{storage.get(), storage.get(), storage.get()};
    check(sceAgcGetSemaphoreLabel(0, &labels[1]) == NotRegistered, "a lookup before registration was not rejected as unregistered");
    check(sceAgcGetSemaphoreLabel(0, nullptr) == NotRegistered, "a null lookup before registration was not rejected as unregistered");
    check(labels[0] == storage.get() && labels[1] == storage.get() && labels[2] == storage.get(), "a rejected semaphore label changed the output");
}

void testRegistrationRejections() {
    const auto before = snapshot();
    expectFault("sceAgcSetAmmSemaphoreMemory", [] { sceAgcSetAmmSemaphoreMemory(nullptr, memoryBytes); });
    expectFault("sceAgcSetSemaphoreMemory", [] { sceAgcSetSemaphoreMemory(nullptr, memoryBytes); });
    check(sceAgcSetAmmSemaphoreMemory(memory() + 1, memoryBytes) == InvalidAlignment, "unaligned memory was not rejected");
    check(sceAgcSetAmmSemaphoreMemory(memory() + labelBytes, blockBytes) == InvalidAlignment, "memory aligned only to a label was not rejected");
    check(sceAgcSetAmmSemaphoreMemory(memory(), blockBytes - 1u) == InvalidAlignment, "an unaligned size was not rejected");
    check(sceAgcSetAmmSemaphoreMemory(memory(), blockBytes + labelBytes) == InvalidAlignment, "a size aligned only to a label was not rejected");
    check(sceAgcSetSemaphoreMemory(memory() + 1, blockBytes) == InvalidAlignment, "unaligned memory was not rejected by the non-AMM call");
    check(sceAgcSetSemaphoreMemory(memory(), 0x40000000u + blockBytes) == OutOfRange, "a size above 1 GiB was not rejected by the non-AMM call");
    check(sceAgcSetSemaphoreMemory(memory() + 1, 0x40000000u + blockBytes) == OutOfRange, "the size limit was not checked before the memory alignment");
    check(sceAgcSetSemaphoreMemory(memory(), blockBytes - 1u) == InvalidAlignment, "the size alignment was not checked first");
    check(sceAgcSetAmmSemaphoreMemory(nullptr, 0) == 0, "an empty registration was rejected");
    expectFault("sceAgcSetAmmSemaphoreMemory", [] {
        const auto top = std::numeric_limits<std::uintptr_t>::max() & ~static_cast<std::uintptr_t>(blockBytes - 1u);
        sceAgcSetAmmSemaphoreMemory(reinterpret_cast<void*>(top), memoryBytes);
    });
    if (GuestArena::GuestArenaAvailable_nid_postfix()) {
        constexpr std::size_t kArenaBytes = 0x10000;
        void* const readOnly = GuestArena::GuestArenaAllocate_nid_postfix(kArenaBytes, kArenaBytes);
        check(readOnly != nullptr, "allocating read-only registration memory failed");
        GuestArena::GuestArenaCommit_nid_postfix(readOnly, kArenaBytes, 0x04, kArenaBytes);
        std::memset(readOnly, 0x5a, kArenaBytes);
        GuestArena::GuestArenaSetProtection_nid_postfix(reinterpret_cast<std::uintptr_t>(readOnly), kArenaBytes, 0x02);
        hostWriteCalls = 0;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&CountHostWrite);
        errno = 71;
        expectFailure([&] { sceAgcSetAmmSemaphoreMemory(readOnly, blockBytes); });
        expectFailure([&] { sceAgcSetSemaphoreMemory(readOnly, blockBytes); });
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        check(hostWriteCalls == 0, "a refused registration invoked host-write preparation");
        check(static_cast<const std::uint8_t*>(readOnly)[0] == 0x5a, "an unwritable registration changed memory");
        check(errno == 71, "an unwritable registration mutated errno");
        GuestArena::GuestArenaSetProtection_nid_postfix(reinterpret_cast<std::uintptr_t>(readOnly), kArenaBytes, 0x04);
        GuestArena::GuestArenaReset_nid_postfix(readOnly, kArenaBytes);
        GuestArena::GuestArenaRelease_nid_postfix(readOnly, kArenaBytes);
    }
    checkUnchanged(before, "a rejected registration changed memory");
    testUnregistered();
}

void testRegistration() {
    std::fill(memory(), memory() + memoryBytes, std::uint8_t{0x77});
    const auto before = snapshot();
    hostWriteCalls = 0;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ClobberErrnoHostWrite);
    errno = 71;
    check(sceAgcSetAmmSemaphoreMemory(memory(), memoryBytes) == 0, "registering the AMM semaphore memory failed");
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    check(hostWriteCalls == 1, "registration did not prepare its host write");
    check(errno == 71, "registration mutated errno");
    check(std::all_of(memory(), memory() + memoryBytes, [](std::uint8_t byte) { return byte == 0; }), "registration did not clear the whole semaphore memory");
    check(std::equal(before.begin(), before.begin() + blockBytes, storage.get()), "registration wrote before the semaphore memory");
    check(std::equal(before.begin() + blockBytes + memoryBytes, before.end(), memory() + memoryBytes), "registration wrote past the semaphore memory");
}

void testLabels() {
    for (const std::uint32_t index : {0u, 1u, 7u, labelCount / 2u, labelCount - 1u}) {
        std::array<void*, 3> labels{storage.get(), nullptr, storage.get()};
        check(sceAgcGetSemaphoreLabel(index, &labels[1]) == 0, "a semaphore label lookup failed");
        check(labels[1] == memory() + index * labelBytes, "incorrect semaphore label address");
        check(labels[0] == storage.get() && labels[2] == storage.get(), "a semaphore label lookup wrote past its output");
    }
}

void testLabelRejections() {
    for (const std::uint32_t index : {labelCount, labelCount + 1u, std::numeric_limits<std::uint32_t>::max()}) {
        void* label = storage.get();
        check(sceAgcGetSemaphoreLabel(index, &label) == OutOfRange, "a label past the semaphore memory was not rejected");
        check(label == storage.get(), "a rejected semaphore label changed the output");
    }
    expectFailure([] { sceAgcGetSemaphoreLabel(0, nullptr); });
    errno = 71;
    expectFailure([] { sceAgcGetSemaphoreLabel(0, reinterpret_cast<void**>(std::uintptr_t{1})); });
    check(errno == 71, "unmapped label pointer mutated errno");
    if (GuestArena::GuestArenaAvailable_nid_postfix()) {
        constexpr std::size_t kArenaBytes = 0x10000;
        void* const watchedPage = GuestArena::GuestArenaAllocate_nid_postfix(kArenaBytes, kArenaBytes);
        check(watchedPage != nullptr, "allocating write-watched page failed");
#ifdef _WIN32
        const HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, kArenaBytes, nullptr);
        check(section != nullptr, "creating write-watched section failed");
        GuestArena::GuestArenaMap_nid_postfix(watchedPage, kArenaBytes, section, 0, PAGE_READWRITE);
        CloseHandle(section);
        const bool watchedWrites = GuestArena::GuestArenaWriteWatched_nid_postfix();
#else
        GuestArena::GuestArenaCommit_nid_postfix(watchedPage, kArenaBytes, 0x04, kArenaBytes);
        const bool watchedWrites = GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix();
        if (watchedWrites) {
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(watchedPage, kArenaBytes);
        }
#endif
        const auto collectDirty = [&]() -> bool {
            if (!watchedWrites) {
                return true;
            }
#ifdef _WIN32
            std::array<void*, 16> pages{};
            std::size_t count = pages.size();
            check(GuestArena::GuestArenaCollectWrites_nid_postfix(reinterpret_cast<std::uintptr_t>(watchedPage), kArenaBytes, pages.data(), &count, true),
                  "collecting write-watched writes failed");
            return count != 0;
#else
            bool dirty = false;
            check(GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(watchedPage), kArenaBytes,
                [](void* context, std::uintptr_t, std::uintptr_t) { *static_cast<bool*>(context) = true; }, &dirty),
                "collecting write-watched writes failed");
            return dirty;
#endif
        };
        const auto armWatch = [&](void* target) {
            if (!watchedWrites) {
                return;
            }
            static_cast<void>(collectDirty());
            check(!collectDirty(), "write-watched page was still dirty");
#ifdef _WIN32
            MEMORY_BASIC_INFORMATION mbi{};
            check(VirtualQuery(target, &mbi, sizeof(mbi)) == sizeof(mbi) && mbi.Protect == PAGE_READONLY, "arming write-watched page failed");
#else
            static_cast<void>(target);
#endif
        };
        auto* const watchedLabel = static_cast<void**>(watchedPage);
        *watchedLabel = nullptr;
        armWatch(watchedLabel);
        errno = 71;
        check(sceAgcGetSemaphoreLabel(1, watchedLabel) == 0, "write-watched label pointer lookup failed");
        check(*watchedLabel == memory() + labelBytes, "write-watched label pointer received wrong address");
        check(errno == 71, "write-watched label lookup mutated errno");
        check(collectDirty(), "write-watched label lookup did not mark page dirty");

        GuestArena::GuestArenaSetProtection_nid_postfix(reinterpret_cast<std::uintptr_t>(watchedPage), kArenaBytes, 0x02);
        errno = 71;
        expectFailure([&] { sceAgcGetSemaphoreLabel(1, watchedLabel); });
        check(*watchedLabel == memory() + labelBytes, "read-only label lookup modified the output");
        check(errno == 71, "read-only label lookup mutated errno");
        GuestArena::GuestArenaSetProtection_nid_postfix(reinterpret_cast<std::uintptr_t>(watchedPage), kArenaBytes, 0x04);
#ifndef _WIN32
        if (watchedWrites) {
            GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(watchedPage, kArenaBytes);
        }
#endif
        GuestArena::GuestArenaReset_nid_postfix(watchedPage, kArenaBytes);
        GuestArena::GuestArenaRelease_nid_postfix(watchedPage, kArenaBytes);
    }
}

void testRepeatedRegistration() {
    std::fill(memory(), memory() + memoryBytes, std::uint8_t{0x3c});
    const auto before = snapshot();
    check(sceAgcSetAmmSemaphoreMemory(memory(), memoryBytes) == AlreadyRegistered, "a repeated registration was not rejected");
    check(sceAgcSetAmmSemaphoreMemory(storage.get() + 1, blockBytes) == AlreadyRegistered, "registration was not checked before alignment");
    check(sceAgcSetSemaphoreMemory(storage.get(), blockBytes) == AlreadyRegistered, "the non-AMM call did not share the registration");
    check(sceAgcSetAmmSemaphoreMemory(nullptr, 0) == AlreadyRegistered, "an empty registration was not rejected once memory is registered");
    checkUnchanged(before, "a repeated registration changed memory");
    void* label = nullptr;
    check(sceAgcGetSemaphoreLabel(labelCount - 1u, &label) == 0 && label == memory() + memoryBytes - labelBytes, "a repeated registration replaced the semaphore memory");
}

void testMemSemaphore() {
    void* label = nullptr;
    check(sceAgcGetSemaphoreLabel(0, &label) == 0 && label != nullptr, "failed to get label for memory semaphore test");
    const auto guestAddress = reinterpret_cast<std::uintptr_t>(label);

    {
        std::array<std::uint32_t, 16> words{};
        words.fill(0xdeadbeefu);
        CommandBuffer buffer{words.data(), words.data() + words.size(), words.data(), words.data() + words.size(), nullptr, nullptr, 0};
        const auto* packet = sceAgcCbMemSemaphore(&buffer, reinterpret_cast<const volatile void*>(0x1111111122222222ull), 0x33333333u, 0x44444444u, 0);
        check(packet == words.data(), "packet address mismatch");
        check(packet[0] == 0xc0023900u, "MEM_SEMAPHORE header opcode mismatch");
        check(packet[1] == 0x22222220u, "MEM_SEMAPHORE address low mismatch");
        check(packet[2] == 0x11111111u, "MEM_SEMAPHORE address high mismatch");
        check(packet[3] == 0x00010000u, "MEM_SEMAPHORE control word mismatch");
        check(buffer.cursor_up == words.data() + 4, "cursor did not advance by 4 words");
        check(words[4] == 0xdeadbeefu, "words past packet modified");
    }

    {
        std::array<std::uint32_t, 16> words{};
        words.fill(0xdeadbeefu);
        CommandBuffer buffer{words.data(), words.data() + words.size(), words.data(), words.data() + words.size(), nullptr, nullptr, 0};
        const auto* packet = sceAgcCbMemSemaphore(&buffer, reinterpret_cast<const volatile void*>(1ull), 2, 3, 4);
        check(packet == words.data(), "packet address mismatch");
        check(packet[0] == 0xc0023900u, "MEM_SEMAPHORE header opcode mismatch");
        check(packet[1] == 0u, "MEM_SEMAPHORE address low mismatch");
        check(packet[2] == 0u, "MEM_SEMAPHORE address high mismatch");
        check(packet[3] == 0x80100000u, "MEM_SEMAPHORE control word mismatch");
        check(buffer.cursor_up == words.data() + 4, "cursor did not advance by 4 words");
        check(words[4] == 0xdeadbeefu, "words past packet modified");
    }

    {
        std::array<std::uint32_t, 16> words{};
        words.fill(0xdeadbeefu);
        CommandBuffer buffer{words.data(), words.data() + words.size(), words.data(), words.data() + words.size(), nullptr, nullptr, 0};
        const auto* packet = sceAgcCbMemSemaphore(&buffer, label, 0x12345678u, 0x9abcdef0u, 0x55aa55aau);
        check(packet == words.data(), "packet address mismatch");
        check(packet[0] == 0xc0023900u, "MEM_SEMAPHORE header opcode mismatch");
        check(packet[1] == static_cast<std::uint32_t>(guestAddress & ~static_cast<std::uintptr_t>(7u)), "MEM_SEMAPHORE address low mismatch");
        check(packet[2] == static_cast<std::uint32_t>(guestAddress >> 32u), "MEM_SEMAPHORE address high mismatch");
        check(packet[3] == 0x40000000u, "MEM_SEMAPHORE control word mismatch");
        check(buffer.cursor_up == words.data() + 4, "cursor did not advance by 4 words");
        check(words[4] == 0xdeadbeefu, "words past packet modified");
    }

    expectFailure([&] { sceAgcCbMemSemaphore(nullptr, label, 0, 0, 0); });
}

void testMemSemaphoreExecution() {
    void* label = nullptr;
    check(sceAgcGetSemaphoreLabel(0, &label) == 0 && label != nullptr, "no label for semaphore execution");
    auto* lanes = static_cast<std::uint64_t*>(label);
    const std::array original{lanes[0], lanes[1]};
    lanes[0] = 0x123456789abcdef0ull;
    lanes[1] = 5u;
    auto state = std::make_unique<AgcDriver::QueueState>();
    const auto execute = [&](std::uint32_t signalType, std::uint32_t operation) {
        std::array<std::uint32_t, 8> words{};
        words.fill(0xdeadbeefu);
        CommandBuffer buffer{words.data(), words.data() + words.size(), words.data(), words.data() + words.size(), nullptr, nullptr, 0};
        const auto* packet = sceAgcCbMemSemaphore(&buffer, lanes + 1, 0, signalType, operation);
        check(packet == words.data() && buffer.cursor_up == words.data() + 4 && words[4] == 0xdeadbeefu, "semaphore execution packet bounds differ");
        const std::span command(packet, 4);
        AgcDriver::Pm4::Validate(command, 0);
        AgcDriver::Pm4::Validate(command, 0x20u);
        AgcDriver::Pm4::Execute(command, *state);
        check(lanes[0] == 0x123456789abcdef0ull, "semaphore command touched the preceding eight-byte word");
    };
    execute(0, 6);
    check(lanes[1] == 6u, "semaphore increment did not reach the selected word");
    execute(1, 6);
    check(lanes[1] == 1u, "semaphore set did not reach the selected word");
    execute(0, 7);
    check(lanes[1] == 0u, "semaphore wait did not consume the signal");
    std::copy(original.begin(), original.end(), lanes);
}

using QueueMemSemaphore = std::uint32_t* APS5_VABI (*)(CommandBuffer*, const volatile void*, std::uint8_t, std::uint8_t, std::uint8_t);

struct QueueAllocation {
    std::array<std::uint32_t, 24> words;
    std::uint32_t requested = 0;
    unsigned calls = 0;
    bool expand = false;
    bool reported = false;
};

bool APS5_VABI growQueue_nid_no_patch(CommandBuffer* buffer, std::uint32_t count, void* userData) {
    auto& state = *static_cast<QueueAllocation*>(userData);
    ++state.calls;
    state.requested = count;
    if (state.expand) {
        buffer->bottom = state.words.data();
        buffer->top = state.words.data() + state.words.size();
        buffer->cursor_up = buffer->bottom;
        buffer->cursor_down = buffer->top;
    }
    return state.reported;
}

void testConcurrentQueueMemSemaphore(QueueMemSemaphore write) {
    constexpr std::size_t workers = 4;
    constexpr unsigned rounds = 1024;
    constexpr std::uint32_t sentinel = 0xdeadbeefu;
    constexpr std::size_t packetWords = 11;
    struct Trial {
        std::array<std::uint32_t, packetWords + 1> words;
        QueueAllocation growth;
        CommandBuffer buffer;
        std::array<std::uint32_t*, workers> packets{};
        std::array<bool, workers> threw{};
    };
    std::vector<Trial> trials(rounds);
    for (auto& trial : trials) {
        trial.words.fill(sentinel);
        auto* begin = trial.words.data();
        auto* end = begin + packetWords;
        trial.buffer = {begin, end, begin, end, growQueue_nid_no_patch, &trial.growth, 0};
    }

    std::barrier start(static_cast<std::ptrdiff_t>(workers));
    std::array<std::thread, workers> threads;
    for (std::size_t worker = 0; worker < workers; ++worker) {
        threads[worker] = std::thread([&, worker] {
            for (auto& trial : trials) {
                start.arrive_and_wait();
                try {
                    trial.packets[worker] = write(&trial.buffer, reinterpret_cast<const volatile void*>(8), 0, 1, 6);
                } catch (const std::exception&) {
                    trial.threw[worker] = true;
                }
            }
        });
    }
    for (auto& thread : threads) thread.join();

    for (const auto& trial : trials) {
        check(std::none_of(trial.threw.begin(), trial.threw.end(), [](bool threw) { return threw; }),
              "a concurrent semaphore reservation threw instead of returning null");
        check(std::count(trial.packets.begin(), trial.packets.end(), trial.words.data()) == 1 &&
              std::count(trial.packets.begin(), trial.packets.end(), nullptr) == static_cast<std::ptrdiff_t>(workers - 1),
              "a buffer with room for one semaphore did not have exactly one producer");
        check(trial.buffer.cursor_up == trial.words.data() + packetWords && trial.words.back() == sentinel,
              "concurrent semaphore emission advanced past its packet");
        check(trial.growth.calls == workers - 1 && trial.growth.requested == packetWords,
              "short concurrent semaphore allocations called growth with the wrong count");
    }
}

void testQueueMemSemaphore(QueueMemSemaphore write) {
    const bool asyncCompute = write == sceAgcAcbMemSemaphore;
    constexpr std::uint32_t sentinel = 0xdeadbeefu;
    struct Case {
        std::uintptr_t address;
        std::uint8_t mailbox;
        std::uint8_t signal;
        std::uint8_t operation;
        std::vector<std::uint32_t> expected;
    };
    const std::array<Case, 7> cases{{
        {0x11111111u, 0x22, 0x33, 0x44, {0xc0027900u, 0x342u, 0xc9020000u, 0x11111111u,
            0xc0023900u, 0x11111110u, 0, 0x80100000u}},
        {1, 2, 3, 4, {0xc0027900u, 0x342u, 0xc9020000u, 1,
            0xc0023900u, 0, 0, 0x80100000u}},
        {0x1111111122222222ull, 0x44, 0, 0, {0xc0027900u, 0x342u, 0xc9021111u, 0x22222222u,
            0xc0023900u, 0x22222220u, 0x11111111u, 0}},
        {0x102f221d98ull, 0, 1, 6, {0xc0027900u, 0x342u, 0xc9010010u, 0x2f221d98u,
            0xc0011000u, sentinel, sentinel, 0xc0023900u, 0x2f221d98u, 0x10u, 0xc0100000u}},
        {0x102f221d98ull, 1, 0, 7, {0xc0027900u, 0x342u, 0xc9020010u, 0x2f221d98u,
            0xc0023900u, 0x2f221d98u, 0x10u, 0xe0010000u,
            asyncCompute ? 0xc0017900u : 0xc0017904u, 0x342u, 0xc9000000u}},
        {0, 0xff, 0xfe, 0xfe, {0xc0027900u, 0x342u, 0xc9020000u, 0,
            0xc0023900u, 0, 0, 0xc0010000u}},
        {7, 0, 1, 0xff, {0xc0027900u, 0x342u, 0xc9020000u, 7,
            0xc0023900u, 0, 0, 0xe0100000u}},
    }};
    for (const auto& value : cases) {
        std::array<std::uint32_t, 24> words;
        words.fill(sentinel);
        CommandBuffer buffer{words.data(), words.data() + words.size(), words.data(), words.data() + words.size(), nullptr, nullptr, 0};
        const auto* packet = write(&buffer, reinterpret_cast<const volatile void*>(value.address), value.mailbox, value.signal, value.operation);
        check(packet == words.data() && std::equal(value.expected.begin(), value.expected.end(), words.begin()), "queue semaphore packet envelope differs");
        check(buffer.cursor_up == words.data() + value.expected.size(), "queue semaphore cursor differs");
        check(std::all_of(words.begin() + value.expected.size(), words.end(), [=](auto word) { return word == sentinel; }), "queue semaphore changed words after its envelope");
    }
    for (const bool expand : {false, true}) {
        std::array<std::uint32_t, 10> original;
        original.fill(sentinel);
        QueueAllocation state;
        state.words.fill(sentinel);
        state.expand = expand;
        state.reported = !expand;
        CommandBuffer buffer{original.data(), original.data() + original.size(), original.data(), original.data() + original.size(), growQueue_nid_no_patch, &state, 3};
        const auto* packet = write(&buffer, reinterpret_cast<const volatile void*>(1), 2, 3, 4);
        check(state.calls == 1 && state.requested == 14, "queue semaphore did not reserve its complete envelope and reserved words");
        check(std::all_of(original.begin(), original.end(), [=](auto word) { return word == sentinel; }), "queue semaphore wrote before the allocation callback completed");
        if (expand) {
            check(packet == state.words.data() && buffer.cursor_up == state.words.data() + 8, "queue semaphore used the callback result instead of its returned capacity");
            check(std::equal(cases[1].expected.begin(), cases[1].expected.end(), state.words.begin()), "queue semaphore changed its packet after allocation");
        } else {
            check(packet == nullptr && buffer.cursor_up == original.data(), "an insufficient allocation callback did not return null without advancing");
        }
    }
    std::array<std::uint32_t, 10> words;
    words.fill(sentinel);
    QueueAllocation state;
    CommandBuffer overflow{words.data(), words.data() + words.size(), words.data(), words.data() + words.size(), growQueue_nid_no_patch, &state, std::numeric_limits<std::uint32_t>::max() - 2};
    check(write(&overflow, nullptr, 0, 0, 0) == nullptr && state.calls == 0 && overflow.cursor_up == words.data(), "an overflowing queue semaphore allocation reached its callback");
    check(std::all_of(words.begin(), words.end(), [=](auto word) { return word == sentinel; }), "an overflowing queue semaphore allocation wrote a packet");
    expectFailure([&] { write(nullptr, nullptr, 0, 0, 0); });
}

}

int main() {
    try {
        storage.reset(static_cast<std::uint8_t*>(::operator new(storageBytes, std::align_val_t{blockBytes})));
        fillStorage();
        testUnregistered();
        testRegistrationRejections();
        testRegistration();
        testLabels();
        testMemSemaphore();
        testMemSemaphoreExecution();
        testQueueMemSemaphore(sceAgcAcbMemSemaphore);
        testQueueMemSemaphore(sceAgcDcbMemSemaphore);
        testConcurrentQueueMemSemaphore(sceAgcAcbMemSemaphore);
        testConcurrentQueueMemSemaphore(sceAgcDcbMemSemaphore);
        testLabelRejections();
        testRepeatedRegistration();
        storage.reset();
        LibcRunShutdown_nid_postfix();
        std::puts("AGC semaphore tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        try { LibcRunShutdown_nid_postfix(); }
        catch (const std::exception& shutdown) { std::fprintf(stderr, "shutdown: %s\n", shutdown.what()); }
        return 1;
    }
}
