#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Pthread/include/Mutex.hpp"
#include "prx/libSceFont/libSceFont.hpp"
#include "prx/libSceFontGs/libSceFontGs.hpp"
#include "tests/CommandLineArgument.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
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
#endif

namespace {

constexpr int Fatal = static_cast<int>(0x80460001);
constexpr int InvalidParameter = static_cast<int>(0x80460002);
constexpr int InvalidSequence = static_cast<int>(0x8046009a);
constexpr int SequenceLocked = static_cast<int>(0x804600b8);
constexpr int InvalidObject = static_cast<int>(0x80460084);

int g_errorCount = 0;
int g_lastError = 0;

void APS5_VABI RecordError(int error) {
    g_lastError = error;
    ++g_errorCount;
}

void Require(bool value) { if (!value) std::abort(); }

struct TestDrawupRecord {
    std::uint8_t type;
    std::uint8_t sizeTag;
    std::uint16_t flags;
    std::uint32_t sequence;
    TestDrawupRecord* next;
    std::uint32_t state;
    std::uint32_t mode;
    void* payload;
    std::uint32_t params[8];
    std::uint8_t reserved[0x40];
};

struct TestDrawupEntry {
    std::uint8_t* memory;
    std::uint32_t reserved8;
    std::uint32_t slotSize;
    std::uint32_t total;
    std::uint32_t used;
    std::uint16_t* nodes;
    std::uint16_t* scan;
    std::uint64_t reserved28;
};

struct TestDrawupPool {
    PthreadMutex* mutex;
    std::uint32_t reserved8;
    std::uint32_t entryCount;
    std::uint32_t used;
    std::uint32_t maximum;
    std::uint8_t* limit;
    TestDrawupEntry entries[1];
};

struct TestDrawupOwner {
    std::uint8_t reserved[0x160];
    TestDrawupPool* pool;
};

struct TestDrawupObject {
    std::uint64_t reserved0;
    TestDrawupOwner* owner;
    void* resource;
    std::uint64_t reserved18[2];
    TestDrawupRecord* head;
    TestDrawupRecord* tail;
};

struct TestDrawupFrame {
    std::uint16_t tag;
    std::uint16_t reserved2;
    int error;
    TestDrawupObject* object;
    std::uint32_t unitSize;
    std::uint32_t unitUsed;
    void* unitHead;
    std::uint8_t* unit;
    std::uint32_t sequence;
};

static_assert(sizeof(TestDrawupRecord) == 0x80);
static_assert(offsetof(TestDrawupRecord, state) == 0x10);
static_assert(offsetof(TestDrawupOwner, pool) == 0x160);
static_assert(offsetof(TestDrawupFrame, object) == 0x8 && offsetof(TestDrawupFrame, sequence) == 0x28);

struct TestGnmSurface {
    void* head;
    std::uint8_t reserved8[5];
    std::uint8_t tag;
    std::uint8_t reserved0e;
    std::uint8_t mode;
    std::uint8_t reserved10[0xc];
    std::uint32_t busy;
    std::uint8_t reserved20[8];
    const void* fillObject;
    std::uint8_t reserved30[8];
    std::uint32_t initialized;
};

static_assert(offsetof(TestGnmSurface, tag) == 0x0d);
static_assert(offsetof(TestGnmSurface, mode) == 0x0f);
static_assert(offsetof(TestGnmSurface, busy) == 0x1c);
static_assert(offsetof(TestGnmSurface, fillObject) == 0x28);
static_assert(offsetof(TestGnmSurface, initialized) == 0x38);

struct TestGnmCommands {
    std::uint8_t reserved[0x28];
    const void* first;
    std::uint32_t firstSize;
    std::uint32_t secondCount;
    const void* second;
};

static_assert(offsetof(TestGnmCommands, first) == 0x28);
static_assert(offsetof(TestGnmCommands, firstSize) == 0x30);
static_assert(offsetof(TestGnmCommands, secondCount) == 0x34);
static_assert(offsetof(TestGnmCommands, second) == 0x38);

struct TestGnmSequence {
    std::uint16_t tag;
    std::uint8_t reserved2[0x19];
    std::uint8_t lock;
    std::uint8_t reserved1c[0xc];
    TestGnmCommands* commands;
};

static_assert(offsetof(TestGnmSequence, lock) == 0x1b);
static_assert(offsetof(TestGnmSequence, commands) == 0x28);

constexpr std::uint32_t TotalSlots = 8;

struct DrawupFixture {
    PthreadMutex mutex{};
    std::uint8_t memory[TotalSlots * 0x80]{};
    std::uint16_t nodes[TotalSlots]{};
    TestDrawupPool pool{};
    TestDrawupOwner owner{};
    TestDrawupObject object{};
    TestDrawupFrame frame{};
    std::uint8_t descriptor[0x200]{};
    TestGnmSurface surface{};

    DrawupFixture() {
        scePthreadMutexInit(&mutex, nullptr, "gnm-drawup");
        nodes[0] = TotalSlots << 1;
        pool.mutex = &mutex;
        pool.entryCount = 1;
        pool.entries[0] = {memory, 0, 0x80, TotalSlots, 0, nodes, nodes, 0};
        owner.pool = &pool;
        object.owner = &owner;
        frame.tag = 0xf53;
        frame.object = &object;
        surface.head = &object;
        surface.tag = 0x48;
        surface.mode = 0x22;
        surface.fillObject = descriptor;
        surface.initialized = 1;
        for (std::size_t i = 0; i < sizeof(descriptor); ++i) descriptor[i] = static_cast<std::uint8_t>(i);
    }

    ~DrawupFixture() { scePthreadMutexDestroy(&mutex); }
};

constexpr std::uint32_t GnmBackendOpcodes[21] = {
    0x47000001, 0x47000002, 0x4700002d, 0x4700002e, 0x470000c0, 0x470000cb, 0x470000ce, 0x470000d1, 0x470000d2, 0x470000d4, 0x470000e0,
    0x470000e1, 0x470000ec, 0x470000d0, 0x470000e2, 0x470000e3, 0x470000f0, 0x47000003, 0x47000004, 0x4700000b, 0x47000005};

const FontGraphicsBackendList* g_enumeratedList = nullptr;
void* g_enumeratedDispatch = nullptr;

int APS5_VABI RecordBackendList(void* dispatch, const FontGraphicsBackendList* list) {
    g_enumeratedDispatch = dispatch;
    g_enumeratedList = list;
    return 0x1234;
}

const FontGraphicsServiceParam* GnmBackend() {
    return static_cast<const FontGraphicsServiceParam*>(sceFontSelectGraphicsGnm(0));
}

void GnmSelect() {
    Require(sceFontSelectGraphicsGnm(1) == nullptr);
    Require(sceFontSelectGraphicsGnm(0xffffffff) == nullptr);
    const FontGraphicsServiceParam* const backend = GnmBackend();
    Require(backend != nullptr && sceFontSelectGraphicsGnm(0) == backend);
    Require(backend->tag == 0x0e08 && backend->revision == 4 && backend->level == 0x200);
    Require(backend->instanceSlot != nullptr && *backend->instanceSlot == nullptr);
    Require(backend->instanceSize == 0x20000 && backend->reserved14 == 0 && backend->enumerate != nullptr);
    Require(backend->enumerate(nullptr, RecordBackendList) == 0 && g_enumeratedList == nullptr);
    std::uint64_t dispatch[0x1c] = {};
    Require(backend->enumerate(dispatch, RecordBackendList) == 0x400 && g_enumeratedDispatch == dispatch);
    const auto* const base = reinterpret_cast<const std::uint8_t*>(backend);
    const FontGraphicsBackendList* const list = g_enumeratedList;
    Require(reinterpret_cast<const std::uint8_t*>(list) == base + 0x170);
    Require(list->reserved == 0 && list->count == 21 && reinterpret_cast<const std::uint8_t*>(list->entries) == base + 0x20);
    for (std::size_t i = 0; i < 21; ++i) {
        const FontGraphicsBackendEntry& entry = list->entries[i];
        Require(entry.opcode == GnmBackendOpcodes[i] && entry.reserved == 0 && entry.value != 0);
        if (entry.opcode == 0x47000003) Require(entry.value == 0x1000000040);
        else if (entry.opcode == 0x47000004) Require(entry.value == 0x4000000020);
        else if (entry.opcode == 0x47000002) reinterpret_cast<void(APS5_VABI*)(void*)>(entry.value)(dispatch);
        else if (entry.opcode == 0x47000005) Require(reinterpret_cast<int(APS5_VABI*)(void*, void*, std::uint64_t)>(entry.value)(nullptr, nullptr, 0) == 0);
        else if (entry.opcode == 0x470000ec) {
            std::uint8_t ctx[0x60] = {};
            Require(reinterpret_cast<int(APS5_VABI*)(void*, void*)>(entry.value)(ctx, nullptr) == Fatal);
        }
    }
}

struct GnmAllocations {
    bool fail = true;
    int live = 0;
};

void* APS5_VABI GnmAllocate(void* object, std::uint32_t size) {
    auto& state = *static_cast<GnmAllocations*>(object);
    if (state.fail) return nullptr;
    ++state.live;
    return std::malloc(size);
}

void APS5_VABI GnmDeallocate(void* object, void* p) {
    --static_cast<GnmAllocations*>(object)->live;
    std::free(p);
}

std::uint32_t Word(const std::uint8_t* bytes, std::size_t offset) {
    std::uint32_t value;
    std::memcpy(&value, bytes + offset, sizeof(value));
    return value;
}

std::uint64_t Fnv(const std::uint8_t* bytes, std::size_t begin, std::size_t end) {
    std::uint64_t hash = 0xcbf29ce484222325;
    for (std::size_t i = begin; i < end; ++i) hash = (hash ^ bytes[i]) * 0x100000001b3;
    return hash;
}

void GnmInstanceImage(const std::uint8_t* instance, bool neo) {
    std::uint64_t header = 0;
    std::memcpy(&header, instance + 8, sizeof(header));
    Require(Word(instance, 0x10) == 0x1400 && header == reinterpret_cast<std::uintptr_t>(instance) + 0x120);
    Require(Word(instance, 0x120) == 0x3c8 && Word(instance, 0x124) == 1);
    Require(Word(instance, 0x170) == (neo ? 0x96u : 0x83u) && Word(instance, 0x188) == (neo ? 0x33u : 0x2du) && Word(instance, 0x1a0) == 0xef);
    std::uint64_t draws = 0;
    std::memcpy(&draws, instance + 0x1a8, sizeof(draws));
    Require(draws == reinterpret_cast<std::uintptr_t>(instance) + (neo ? 0x1d358 : 0x1d290));
    Require(Word(instance, 0x1cc98) == 0xc0016900 && Word(instance, 0x1cc9c) == 0x2aa && Word(instance, 0x1cca0) == 0x17);
    const std::size_t draw = neo ? 0x1d370 : 0x1d2a8;
    const std::uint32_t expected[6] = {0xc0032400, 0, 0x5a, 0x5b, 2, 0xc0021000};
    for (std::size_t i = 0; i < 6; ++i) Require(Word(instance, draw + 4 * i) == expected[i]);
    Require(Fnv(instance, 0x4e8, 0x610) == 0x01db8b6815e167dbull && Fnv(instance, 0x26f8, 0xaacc) == 0x00508a6ebe972dceull);
    Require(Fnv(instance, 0x10000, 0x10064) == 0x9182e12201b215d1ull && Fnv(instance, 0x11100, 0x18358) == 0x837f4c8fe1728b74ull);
}

void GnmSequenceCases(std::uint8_t* instance);

void GnmServiceCreate(bool neo) {
    const FontGraphicsServiceParam* const backend = GnmBackend();
    GnmAllocations allocations;
    allocations.fail = false;
    const FontMemoryInterface iface{GnmAllocate, GnmDeallocate, nullptr, nullptr, nullptr, nullptr};
    FontMemory memory{};
    Require(sceFontMemoryInit(&memory, nullptr, 0, &iface, &allocations, nullptr, nullptr) == 0);
    Require(*backend->instanceSlot == nullptr);
    FontGraphicsService* service = nullptr;
    Require(sceFontCreateGraphicsService(&memory, backend, &service) == 0 && service != nullptr && allocations.live == 1);
    const auto* const instance = static_cast<const std::uint8_t*>(*backend->instanceSlot);
    Require(instance != nullptr && instance != reinterpret_cast<const std::uint8_t*>(~std::uintptr_t{0}) && Word(instance, 4) == 1);
    GnmInstanceImage(instance, neo);
    GnmSequenceCases(const_cast<std::uint8_t*>(instance));
    Require(sceFontDestroyGraphicsService(&service) == 0 && service == nullptr && allocations.live == 0 && *backend->instanceSlot == nullptr);
}

void GnmService() {
    const FontGraphicsServiceParam* const backend = GnmBackend();
    GnmAllocations allocations;
    const FontMemoryInterface iface{GnmAllocate, GnmDeallocate, nullptr, nullptr, nullptr, nullptr};
    FontMemory memory{};
    Require(sceFontMemoryInit(&memory, nullptr, 0, &iface, &allocations, nullptr, nullptr) == 0);
    FontGraphicsService* service = nullptr;
    const int before = g_errorCount;
    Require(sceFontCreateGraphicsService(&memory, backend, &service) == static_cast<int>(0x80460010));
    Require(g_errorCount == before + 1 && g_lastError == static_cast<int>(0x80460010) && *backend->instanceSlot == nullptr);
}

void GnmDrawupImage() {
    {
        void* out = reinterpret_cast<void*>(0xdead);
        const int before = g_errorCount;
        Require(sceFontGraphicsGnmDrawupFillTextureImage(nullptr, nullptr, &out, 0.0f, 0.0f, 8.0f, 8.0f) == InvalidParameter);
        Require(out == nullptr);
        Require(g_errorCount == before);
        errno = 71;
        Require(sceFontGraphicsGnmDrawupFillTextureImage(nullptr, nullptr, reinterpret_cast<void**>(0x10), 0.0f, 0.0f, 8.0f, 8.0f) == InvalidParameter);
        Require(errno == 71);
    }
    {
        DrawupFixture f;
        auto* frame = reinterpret_cast<FontGraphicsFrame*>(&f.frame);
        errno = 71;
        Require(sceFontGraphicsGnmDrawupFillTextureImage(frame, &f.surface, reinterpret_cast<void**>(0x10), 0.0f, 0.0f, 8.0f, 8.0f) == InvalidParameter);
        Require(errno == 71);
#if defined(__unix__) || defined(__linux__) || defined(__APPLE__)
        void* none = mmap(nullptr, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (none != MAP_FAILED) {
            errno = 71;
            Require(sceFontGraphicsGnmDrawupFillTextureImage(frame, &f.surface, static_cast<void**>(none), 0.0f, 0.0f, 8.0f, 8.0f) == InvalidParameter);
            Require(errno == 71);
            munmap(none, 4096);
        }
#endif
    }
    {
        DrawupFixture f;
        auto* frame = reinterpret_cast<FontGraphicsFrame*>(&f.frame);
        alignas(void*) std::uint8_t buffer[16];
        std::memset(buffer, 0xaa, sizeof(buffer));
        auto** outPtr = reinterpret_cast<void**>(buffer);
        Require(sceFontGraphicsGnmDrawupFillTextureImage(frame, &f.surface, outPtr, 0.0f, 0.0f, 8.0f, 8.0f) == 0);
        Require(*outPtr != nullptr);
        for (std::size_t i = sizeof(void*); i < sizeof(buffer); ++i) {
            Require(buffer[i] == 0xaa);
        }
        std::memset(buffer, 0x55, sizeof(buffer));
        Require(sceFontGraphicsGnmDrawupFillTextureImage(nullptr, nullptr, outPtr, 0.0f, 0.0f, 8.0f, 8.0f) == InvalidParameter);
        Require(*outPtr == nullptr);
        for (std::size_t i = sizeof(void*); i < sizeof(buffer); ++i) {
            Require(buffer[i] == 0x55);
        }
    }
    {
        DrawupFixture f;
        auto* frame = reinterpret_cast<FontGraphicsFrame*>(&f.frame);
        const int before = g_errorCount;
        Require(sceFontGraphicsGnmDrawupFillTextureImage(frame, &f.surface, nullptr, 0.0f, 0.0f, 8.0f, 8.0f) == InvalidParameter);
        Require(g_errorCount == before);
    }
    {
        DrawupFixture f;
        auto* frame = reinterpret_cast<FontGraphicsFrame*>(&f.frame);
        void* out = reinterpret_cast<void*>(0xdead);
        const int before = g_errorCount;
        f.surface.tag = 0x57;
        Require(sceFontGraphicsGnmDrawupFillTextureImage(frame, &f.surface, &out, 0.0f, 0.0f, 8.0f, 8.0f) == InvalidParameter);
        Require(out == nullptr);
        f.surface.tag = 0x48;
        f.surface.head = nullptr;
        Require(sceFontGraphicsGnmDrawupFillTextureImage(frame, &f.surface, &out, 0.0f, 0.0f, 8.0f, 8.0f) == InvalidParameter);
        f.surface.head = &f.object;
        f.surface.initialized = 0;
        Require(sceFontGraphicsGnmDrawupFillTextureImage(frame, &f.surface, &out, 0.0f, 0.0f, 8.0f, 8.0f) == InvalidParameter);
        f.surface.initialized = 1;
        f.surface.busy = 1;
        Require(sceFontGraphicsGnmDrawupFillTextureImage(frame, &f.surface, &out, 0.0f, 0.0f, 8.0f, 8.0f) == InvalidParameter);
        f.surface.busy = 0;
        Require(sceFontGraphicsGnmDrawupFillTextureImage(frame, &f.surface, &out, -1.0f, 0.0f, 8.0f, 8.0f) == InvalidParameter);
        Require(sceFontGraphicsGnmDrawupFillTextureImage(frame, &f.surface, &out, 0.0f, -1.0f, 8.0f, 8.0f) == InvalidParameter);
        const float nan = std::strtof("nan", nullptr);
        Require(!(nan >= 0.0f));
        Require(sceFontGraphicsGnmDrawupFillTextureImage(frame, &f.surface, &out, nan, 0.0f, 8.0f, 8.0f) == InvalidParameter);
        Require(sceFontGraphicsGnmDrawupFillTextureImage(frame, &f.surface, &out, 0.0f, nan, 8.0f, 8.0f) == InvalidParameter);
        Require(sceFontGraphicsGnmDrawupFillTextureImage(frame, &f.surface, &out, 0.0f, 0.0f, nan, 8.0f) == InvalidParameter);
        Require(sceFontGraphicsGnmDrawupFillTextureImage(frame, &f.surface, &out, 0.0f, 0.0f, 8.0f, nan) == InvalidParameter);
        Require(sceFontGraphicsGnmDrawupFillTextureImage(frame, &f.surface, &out, 16830.0f, 0.0f, 8.0f, 8.0f) == InvalidParameter);
        Require(sceFontGraphicsGnmDrawupFillTextureImage(frame, &f.surface, &out, 0.0f, 0.0f, -4.0f, 8.0f) == InvalidParameter);
        Require(sceFontGraphicsGnmDrawupFillTextureImage(frame, &f.surface, &out, 0.0f, 0.0f, 8.0f, -4.0f) == InvalidParameter);
        Require(sceFontGraphicsGnmDrawupFillTextureImage(frame, &f.surface, &out, 0.0f, 0.0f, 16834.0f, 16834.0f) == 0);
        Require(out != nullptr);
        const auto* firstRecord = static_cast<const TestDrawupRecord*>(out);
        Require(f.object.head == firstRecord && f.object.tail == firstRecord);
        out = reinterpret_cast<void*>(0xdead);
        Require(sceFontGraphicsGnmDrawupFillTextureImage(frame, &f.surface, &out, 0.0f, 0.0f, 8.0f, 8.0f) == 0);
        Require(out != nullptr);
        const auto* record = static_cast<const TestDrawupRecord*>(out);
        Require(record->state == 1);
        Require(record->mode == 0x22);
        Require(f.object.head == firstRecord && f.object.tail == record);
        Require(g_errorCount == before);
    }
    {
        DrawupFixture f;
        auto* frame = reinterpret_cast<FontGraphicsFrame*>(&f.frame);
        void* out = reinterpret_cast<void*>(0xdead);
        f.frame.tag = 0;
        Require(sceFontGraphicsGnmDrawupFillTextureImage(frame, &f.surface, &out, 0.0f, 0.0f, 8.0f, 8.0f) == InvalidObject);
        Require(out == nullptr);
        Require(f.frame.error == InvalidObject);
        Require(g_lastError == InvalidObject);
        g_lastError = 0;
    }
}

void GnmDrawupPattern() {
    {
        DrawupFixture f;
        auto* frame = reinterpret_cast<FontGraphicsFrame*>(&f.frame);
        const int before = g_errorCount;
        Require(sceFontGraphicsGnmDrawupFillTexturePattern(frame, &f.surface, 1, 2, 3, 4, 5, 6, nullptr) == InvalidParameter);
        f.surface.initialized = 0;
        void* out = reinterpret_cast<void*>(0xdead);
        Require(sceFontGraphicsGnmDrawupFillTexturePattern(frame, &f.surface, 1, 2, 3, 4, 5, 6, &out) == InvalidParameter);
        Require(out == nullptr);
        Require(g_errorCount == before);
        errno = 71;
        Require(sceFontGraphicsGnmDrawupFillTexturePattern(frame, &f.surface, 1, 2, 3, 4, 5, 6, reinterpret_cast<void**>(0x10)) == InvalidParameter);
        Require(errno == 71);
        f.surface.initialized = 1;
        Require(sceFontGraphicsGnmDrawupFillTexturePattern(frame, &f.surface, 1, 2, 3, 4, 5, 6, &out) == 0);
        Require(out != nullptr);
        const auto* record = static_cast<const TestDrawupRecord*>(out);
        Require(record->state == 1);
        Require(record->mode == 0x22);
    }
    {
        DrawupFixture f;
        auto* frame = reinterpret_cast<FontGraphicsFrame*>(&f.frame);
        alignas(void*) std::uint8_t buffer[16];
        std::memset(buffer, 0xaa, sizeof(buffer));
        auto** outPtr = reinterpret_cast<void**>(buffer);
        Require(sceFontGraphicsGnmDrawupFillTexturePattern(frame, &f.surface, 1, 2, 3, 4, 5, 6, outPtr) == 0);
        Require(*outPtr != nullptr);
        for (std::size_t i = sizeof(void*); i < sizeof(buffer); ++i) {
            Require(buffer[i] == 0xaa);
        }
        std::memset(buffer, 0x55, sizeof(buffer));
        Require(sceFontGraphicsGnmDrawupFillTexturePattern(nullptr, nullptr, 1, 2, 3, 4, 5, 6, outPtr) == InvalidParameter);
        Require(*outPtr == nullptr);
        for (std::size_t i = sizeof(void*); i < sizeof(buffer); ++i) {
            Require(buffer[i] == 0x55);
        }
    }
    {
        DrawupFixture f;
        auto* frame = reinterpret_cast<FontGraphicsFrame*>(&f.frame);
#ifdef _WIN32
        void* page = VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(page != nullptr);
#else
        void* page = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(page != MAP_FAILED);
#endif
        static void* targetPage = nullptr;
        static int writeCount = 0;
        targetPage = page;
        writeCount = 0;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch([](std::uintptr_t addr, std::size_t) {
            if (addr == reinterpret_cast<std::uintptr_t>(targetPage)) {
                ++writeCount;
                if (writeCount == 2) {
#ifdef _WIN32
                    DWORD oldProtect;
                    VirtualProtect(targetPage, 4096, PAGE_READONLY, &oldProtect);
#else
                    mprotect(targetPage, 4096, PROT_READ);
#endif
                }
            }
        });
        errno = 71;
        const int error = sceFontGraphicsGnmDrawupFillTexturePattern(frame, &f.surface, 1, 2, 3, 4, 5, 6, static_cast<void**>(page));
        Require(error == InvalidParameter);
        Require(errno == 71);
        Require(writeCount == 2);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
#ifdef _WIN32
        DWORD oldProtect;
        VirtualProtect(page, 4096, PAGE_READWRITE, &oldProtect);
        VirtualFree(page, 0, MEM_RELEASE);
#else
        mprotect(page, 4096, PROT_READ | PROT_WRITE);
        munmap(page, 4096);
#endif
    }
}

void GnmSequences() {
    std::uint32_t firstData[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    std::uint32_t secondData[3] = {9, 10, 11};
    TestGnmCommands commands{};
    commands.first = firstData;
    commands.firstSize = 0x20;
    commands.secondCount = 3;
    commands.second = secondData;
    TestGnmSequence sequence{};
    sequence.tag = 0xf80;
    sequence.commands = &commands;
    auto* seq = reinterpret_cast<FontGraphicsCanvasSequence*>(&sequence);
    {
        void* out = reinterpret_cast<void*>(0xdead);
        void* out2 = reinterpret_cast<void*>(0xbeef);
        std::uint32_t count = 0xcccc;
        std::uint32_t count2 = 0xdddd;
        const int before = g_errorCount;
        Require(sceFontGraphicsSequenceGetGnmCommandsForChain(nullptr, &out, &count, &out2, &count2) == InvalidSequence);
        Require(out == nullptr && count == 0 && out2 == nullptr && count2 == 0);
        Require(sceFontGraphicsSequenceGetGnmCommandsForChain(seq, &out, nullptr, &out2, &count2) == InvalidParameter);
        Require(out == nullptr && out2 == nullptr && count2 == 0);
        Require(g_errorCount == before + 2 && g_lastError == InvalidParameter);
        sequence.tag = 0xf81;
        Require(sceFontGraphicsSequenceGetGnmCommandsForChain(seq, &out, &count, &out2, &count2) == InvalidSequence);
        Require(sceFontGraphicsSequenceGetGnmCommandsForChain(seq, nullptr, nullptr, nullptr, nullptr) == InvalidSequence);
        sequence.tag = 0xf80;
        sequence.lock = 1;
        Require(sceFontGraphicsSequenceGetGnmCommandsForChain(seq, &out, &count, &out2, &count2) == SequenceLocked);
        sequence.lock = 0;
        auto* saved = sequence.commands;
        sequence.commands = nullptr;
        Require(sceFontGraphicsSequenceGetGnmCommandsForChain(seq, &out, &count, &out2, &count2) == Fatal);
        sequence.commands = saved;
        Require(sceFontGraphicsSequenceGetGnmCommandsForChain(seq, &out, &count, &out2, &count2) == 0);
        Require(out == firstData && count == 8 && out2 == secondData && count2 == 3);
        Require(g_errorCount == before + 6 && g_lastError == Fatal);
        count = 0xcccc;
        out2 = reinterpret_cast<void*>(0xbeef);
        count2 = 0xdddd;
        errno = 71;
        Require(sceFontGraphicsSequenceGetGnmCommandsForChain(seq, reinterpret_cast<void**>(0x10), &count, &out2, &count2) ==
                InvalidParameter);
        Require(errno == 71);
        Require(g_errorCount == before + 6);
        Require(count == 0 && out2 == nullptr && count2 == 0);
        errno = 0;
    }
    {
        void* out = reinterpret_cast<void*>(0xdead);
        std::uint32_t count = 0xcccc;
        const int before = g_errorCount;
        Require(sceFontGraphicsSequenceGetGnmCommandsForSubmit(nullptr, &out, &count) == InvalidSequence);
        Require(out == nullptr && count == 0);
        Require(sceFontGraphicsSequenceGetGnmCommandsForSubmit(seq, nullptr, &count) == InvalidParameter);
        Require(count == 0);
        sequence.tag = 0xf81;
        Require(sceFontGraphicsSequenceGetGnmCommandsForSubmit(seq, nullptr, nullptr) == InvalidSequence);
        sequence.tag = 0xf80;
        sequence.lock = 1;
        Require(sceFontGraphicsSequenceGetGnmCommandsForSubmit(seq, &out, &count) == SequenceLocked);
        sequence.lock = 0;
        Require(sceFontGraphicsSequenceGetGnmCommandsForSubmit(seq, &out, &count) == 0);
        Require(out == firstData && count == 0x20);
        Require(g_errorCount == before + 4 && g_lastError == SequenceLocked);
        out = reinterpret_cast<void*>(0xdead);
        errno = 71;
        Require(sceFontGraphicsSequenceGetGnmCommandsForSubmit(seq, &out, reinterpret_cast<std::uint32_t*>(0x10)) == InvalidParameter);
        Require(errno == 71);
        Require(g_errorCount == before + 4);
        Require(out == nullptr);
        errno = 0;
    }
}

constexpr int SurfaceConfigInvalid = static_cast<int>(0x8046005c);

struct SurfaceCase {
    const char* name;
    std::uint64_t base;
    std::uint32_t width;
    std::uint32_t height;
    std::uint32_t tileMode;
    std::uint32_t format[6];
    std::uint8_t configTag;
    std::uint8_t surfaceTag;
    int result;
    std::uint32_t texture[2][16];
};

const SurfaceCase SurfaceCases[] = {
    {"8-bit alpha, linear aligned", 0x100000, 64, 32, 8, {1, 0, 0, 0, 0, 4}, 0x44, 0x10, 0,
     {{0x00001000, 0x00700007, 0x0000001f, 0, 0x00009804, 0x00000108, 0, 0x01234567, 0, 0x09876543, 0, 0x55667788, 0x11223344, 0, 0, 0x00200040},
      {0x00001000, 0x00700007, 0x0000001f, 0, 0x80009804, 0x00000108, 8, 0x01234567, 0, 0x09876543, 0, 0x55667788, 0x11223344, 0, 0, 0x00200040}}},
    {"RGBA8, 1D thin", 0x2345600, 100, 50, 0xd, {10, 0, 4, 5, 6, 7}, 0x44, 0x40, 0,
     {{0x00023456, 0x00c0000c, 0x0000005a, 0, 0x00008028, 0x000001ad, 0, 0x01234567, 0, 0x09876543, 0, 0x55667788, 0x11223344, 0, 0, 0x00320064},
      {0x00023456, 0x00c0000c, 0x0000005a, 0, 0x80008028, 0x000001ad, 8, 0x01234567, 0, 0x09876543, 0, 0x55667788, 0x11223344, 0, 0, 0x00320064}}},
    {"RGBA32F, 2D thin", 0x7fffabcd00, 1920, 1080, 0xa, {14, 7, 4, 5, 6, 7}, 0x44, 0x4f, 0,
     {{0x7fffabc5, 0x0ef000ef, 0x00007f7f, 0, 0x00040738, 0x0000014a, 0, 0x01234567, 0, 0x09876543, 0, 0x55667788, 0x11223344, 0, 0, 0x04380780},
      {0x7fffab8d, 0x0ef000ef, 0x00007f7f, 0, 0x80040738, 0x0000014a, 8, 0x01234567, 0, 0x09876543, 0, 0x55667788, 0x11223344, 0, 0, 0x04380780}}},
    {"RG8 sRGB, 2D depth mode", 0x40000fff00, 300, 200, 2, {3, 9, 4, 1, 2, 5}, 0x44, 0x20, 0,
     {{0x40000f87, 0x02f0002f, 0x000005ff, 0, 0x0000980c, 0x00000042, 0, 0x01234567, 0, 0x09876543, 0, 0x55667788, 0x11223344, 0, 0, 0x00c8012c},
      {0x40000f8f, 0x03f0003f, 0x000007ff, 0, 0x8000980c, 0x00000042, 8, 0x01234567, 0, 0x09876543, 0, 0x55667788, 0x11223344, 0, 0, 0x00c8012c}}},
    {"RGBA16, PRT, config tag 0x40", 0x1234567800, 512, 512, 0x16, {12, 0, 6, 5, 4, 7}, 0x40, 0x4e, 0,
     {{0x12345600, 0x03f0003f, 0x00000fff, 0, 0x00008830, 0x00000210, 0, 0x01234567, 0, 0x09876543, 0, 0x55667788, 0x11223344, 0, 0, 0x02000200},
      {0x12345608, 0x03f0003f, 0x00000fff, 0, 0x80008830, 0x00000210, 8, 0x01234567, 0, 0x09876543, 0, 0x55667788, 0x11223344, 0, 0, 0x02000200}}},
    {"tile mode out of range", 0x100000, 64, 64, 0x20, {9, 0, 4, 5, 6, 7}, 0x44, 0, SurfaceConfigInvalid,
     {{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0, 8, 0, 0, 0, 0, 0, 0, 0, 0, 0}}},
};

std::uint32_t Get32(const std::uint8_t* bytes, std::size_t offset) {
    std::uint32_t value;
    std::memcpy(&value, bytes + offset, sizeof(value));
    return value;
}

void Put(std::uint8_t* bytes, std::size_t offset, const void* value, std::size_t size) { std::memcpy(bytes + offset, value, size); }

void Put32(std::uint8_t* bytes, std::size_t offset, std::uint32_t value) { Put(bytes, offset, &value, 4); }

void Put64(std::uint8_t* bytes, std::size_t offset, std::uint64_t value) { Put(bytes, offset, &value, 8); }

void SurfaceConfig(std::uint8_t* config, const SurfaceCase& test) {
    std::memset(config, 0, 0x100);
    Put64(config, 0x00, test.base);
    Put32(config, 0x08, 0x40);
    config[0x0c] = 3;
    config[0x0d] = test.configTag;
    Put32(config, 0x10, test.width);
    Put32(config, 0x14, test.height);
    Put32(config, 0x20, test.tileMode);
    Put32(config, 0x24, 1);
    Put32(config, 0x30, 0x1234);
    Put32(config, 0x34, 0x55667788);
    Put(config, 0x40, test.format, sizeof(test.format));
    Put64(config, 0x58, 0xabcdef0123456700ULL);
    Put64(config, 0x68, 0x1122334455667788ULL);
    Put64(config, 0x78, 0x0000000987654300ULL);
}

void GnmSurfaceValidation() {
    std::uint8_t config[0x100];
    std::uint8_t surface[0x100];
    SurfaceConfig(config, SurfaceCases[0]);
    Require(sceFontGraphicsGnmSurfaceInit(nullptr, config) == InvalidParameter);
    const auto expectFailure = [&](std::size_t offset, std::uint32_t value, int result, bool cleared) {
        std::uint8_t changed[0x100];
        std::memcpy(changed, config, sizeof(changed));
        Put32(changed, offset, value);
        std::memset(surface, 0xcc, sizeof(surface));
        Require(sceFontGraphicsGnmSurfaceInit(surface, changed) == result);
        for (std::size_t i = 0; i < sizeof(surface); ++i)
            Require(surface[i] == (cleared || i == 0x0e || i == 0x0f ? 0 : 0xcc));
    };
    expectFailure(0x0c, 0x4103, InvalidParameter, false);
    expectFailure(0x0c, 0x0003, InvalidParameter, false);
    expectFailure(0x24, 0, SurfaceConfigInvalid, true);
    expectFailure(0x18, 1, SurfaceConfigInvalid, true);
    expectFailure(0x1c, 1, SurfaceConfigInvalid, true);
    expectFailure(0x08, 0x80000000, SurfaceConfigInvalid, true);
    expectFailure(0x10, 0x80000000, SurfaceConfigInvalid, true);
    expectFailure(0x14, 0xffffffff, SurfaceConfigInvalid, true);
    expectFailure(0x40, 2, SurfaceConfigInvalid, true);
    expectFailure(0x40, 0, SurfaceConfigInvalid, true);
    expectFailure(0x44, 1, SurfaceConfigInvalid, true);
    expectFailure(0x54, 5, SurfaceConfigInvalid, true);
    std::uint8_t tagged[0x100];
    std::memcpy(tagged, config, sizeof(tagged));
    tagged[0x0d] = 0x40;
    Put32(tagged, 0x24, 2);
    std::memset(surface, 0xcc, sizeof(surface));
    Require(sceFontGraphicsGnmSurfaceInit(surface, tagged) == SurfaceConfigInvalid);
    for (std::size_t i = 0; i < sizeof(surface); ++i) Require(surface[i] == (i == 0x0e || i == 0x0f ? 0 : 0xcc));
}

void GnmSurfaceInitCases(bool neo) {
    for (const auto& test : SurfaceCases) {
        std::uint8_t config[0x100];
        std::uint8_t surface[0x100];
        SurfaceConfig(config, test);
        std::memset(surface, 0xcc, sizeof(surface));
        Require(sceFontGraphicsGnmSurfaceInit(surface, config) == test.result);
        for (std::size_t i = 0; i < 16; ++i) Require(Get32(surface, 0x40 + 4 * i) == test.texture[neo][i]);
        const std::uint8_t rest = test.configTag == 0x44 ? 0 : 0xcc;
        for (std::size_t i = 0x80; i < sizeof(surface); ++i) Require(surface[i] == rest);
        if (test.result != 0) {
            for (std::size_t i = 0; i < 0x40; ++i) Require(surface[i] == 0);
            continue;
        }
        const std::uint32_t header[16] = {static_cast<std::uint32_t>(test.base), static_cast<std::uint32_t>(test.base >> 32), 0x40,
                                          0x47e00003u | static_cast<std::uint32_t>(test.surfaceTag) << 8, test.width, test.height, 0, 0,
                                          test.width, test.height, 0x55667788, 0x00011234, 0, 0x00440100, 0, test.height << 16 | test.width};
        for (std::size_t i = 0; i < 16; ++i) Require(Get32(surface, 4 * i) == header[i]);
    }
}

struct StructureTextureCase {
    std::uint32_t resource[8];
    std::uint32_t base;
};

const StructureTextureCase StructureTextureCases[5][2] = {
    {{{0x00001000, 0x00100000, 0x7007c03f, 0x94800849, 0x0007e000, 0, 0, 0}, 0x00001000},
     {{0x00001000, 0x00100000, 0x7007c03f, 0x94800849, 0x0007e000, 0, 0x01000000, 0}, 0x00001000}},
    {{{0x00023456, 0x00a00000, 0x700c4063, 0x94d00fac, 0x000ce000, 0, 0, 0}, 0x00023456},
     {{0x00023456, 0x00a00000, 0x700c4063, 0x94d00fac, 0x000ce000, 0, 0x01000000, 0}, 0x00023456}},
    {{{0x7fffabc5, 0x1ce00000, 0x710dc77f, 0x94a00fac, 0x00efe000, 0, 0, 0}, 0x7fffabc5},
     {{0x7fffab8d, 0x1ce00000, 0x710dc77f, 0x94a00fac, 0x00efe000, 0, 0x01000000, 0}, 0x7fffab8d}},
    {{{0x40000f87, 0x00300000, 0x7031c12b, 0x94200b24, 0x002fe000, 0, 0, 0}, 0x40000f87},
     {{0x40000f8f, 0x00300000, 0x7031c12b, 0x94200b24, 0x003fe000, 0, 0x01000000, 0}, 0x40000f8f}},
    {{{0x12345600, 0x00c00000, 0x707fc1ff, 0x95000f2e, 0x003fe000, 0, 0, 0}, 0x12345600},
     {{0x12345608, 0x00c00000, 0x707fc1ff, 0x95000f2e, 0x003fe000, 0, 0x01000000, 0}, 0x12345608}}};

using GnmStructureTextureHandler = int(APS5_VABI*)(void*, void*, std::uint64_t);

GnmStructureTextureHandler GnmStructureTexture() {
    const auto* const list = reinterpret_cast<const FontGraphicsBackendList*>(reinterpret_cast<const std::uint8_t*>(GnmBackend()) + 0x170);
    for (std::int32_t i = 0; i < list->count; ++i)
        if (list->entries[i].opcode == 0x47000005) return reinterpret_cast<GnmStructureTextureHandler>(list->entries[i].value);
    return nullptr;
}

using GnmBeginHandler = int(APS5_VABI*)(void*, void*, void*, std::uint32_t);
using GnmEndHandler = int(APS5_VABI*)(void*, void*);

std::uint64_t GnmEntry(std::uint32_t opcode) {
    const auto* const list = reinterpret_cast<const FontGraphicsBackendList*>(reinterpret_cast<const std::uint8_t*>(GnmBackend()) + 0x170);
    for (std::int32_t i = 0; i < list->count; ++i)
        if (list->entries[i].opcode == opcode) return list->entries[i].value;
    return 0;
}

std::uint64_t Quad(const std::uint8_t* bytes, std::size_t offset) {
    std::uint64_t value = 0;
    std::memcpy(&value, bytes + offset, sizeof(value));
    return value;
}

std::uint64_t PacketDigest(const std::uint8_t* begin, const std::uint8_t* end, bool contextValues) {
    std::uint64_t hash = 0xcbf29ce484222325;
    for (const std::uint8_t* at = begin; at < end;) {
        const std::uint32_t header = Word(at, 0);
        const std::uint32_t dwords = (header >> 30) == 3 ? ((header >> 16) & 0x3fff) + 2 : 1;
        const bool context = (header >> 30) == 3 && ((header >> 8) & 0xff) == 0x69;
        for (std::uint32_t i = contextValues ? 1 : 0; i < (contextValues ? (context ? dwords : 1) : 1); ++i)
            for (std::uint32_t k = 0; k < 4; ++k) hash = (hash ^ ((Word(at, 4 * i) >> (8 * k)) & 0xff)) * 0x100000001b3;
        at += dwords * 4;
    }
    return hash;
}

void GnmRenderCases(std::uint8_t* instance) {
    const auto begin = reinterpret_cast<GnmBeginHandler>(GnmEntry(0x4700002d));
    const auto end = reinterpret_cast<GnmEndHandler>(GnmEntry(0x4700002e));
    const auto call = reinterpret_cast<GnmEndHandler>(GnmEntry(0x470000f0));
    constexpr std::uint32_t BufferedBlocks[11] = {0x004000e0, 0x00380050, 0x00380050, 0x00380050, 0, 0x00280000, 0x00280000, 0x00280000, 0x00280000, 0x00340000, 0x00340000};
    for (const std::uint32_t flags : {0x110u, 0x14au}) {
        const bool called = flags == 0x14a;
        for (std::uint32_t hasBuffer = 0; hasBuffer < 2; ++hasBuffer) {
            std::vector<std::uint8_t> buffer(0x4000), constants(0x1000), blocks(11 * 0x40), patch(0x100), param(0x40);
            alignas(16) std::uint8_t ctx[0x1400] = {};
            std::uint8_t record[0x80];
            std::memset(record, 0xcc, sizeof(record));
            Put32(ctx, 0, hasBuffer);
            Put32(ctx, 8, 0x10203060);
            Put32(ctx, 0x10, 0x4000);
            Put32(ctx, 0x14, 0x1000);
            Put64(ctx, 0x18, reinterpret_cast<std::uintptr_t>(buffer.data()));
            Put64(ctx, 0x20, reinterpret_cast<std::uintptr_t>(constants.data()));
            Put64(ctx, 0x28, 0x3f8000003f000000);
            Put64(ctx, 0x78, reinterpret_cast<std::uintptr_t>(patch.data()));
            for (std::size_t i = 0; i < 11; ++i) Put64(ctx, 0x90 + 8 * i, reinterpret_cast<std::uintptr_t>(blocks.data() + 0x40 * i));
            Put64(param.data(), 0x28, reinterpret_cast<std::uintptr_t>(buffer.data() + 0x3000));
            Put32(param.data(), 0x30, 0x40);
            Require(begin(ctx, instance, nullptr, flags) == 0);
            if (called) Require(call(ctx, param.data()) == 0);
            Require(end(ctx, record) == 0);
            const std::uint32_t used = called ? 0x40c : 0x388;
            Require(Word(ctx, 4) == 0x10000 && Word(ctx, 0xc) == 0 && Word(ctx, 0x10) == used && Word(ctx, 0x14) == 0x240 && Word(ctx, 0x54) == 0);
            for (std::size_t i = 0; i < 11; ++i) Require(Word(blocks.data(), 0x40 * i + 0x20) == (hasBuffer != 0 || i != 0 ? BufferedBlocks[i] : 0));
            if (hasBuffer == 0) {
                Require(Word(record, 0x30) == 0xcccccccc && Word(record, 0x34) == 0xcccccccc);
                continue;
            }
            const auto* const cursor = reinterpret_cast<const std::uint8_t*>(Quad(ctx, 0x118));
            Require(cursor == buffer.data() + used && Word(record, 0x30) == 0x10 && Word(record, 0x34) == 0);
            Require(PacketDigest(buffer.data(), cursor, false) == (called ? 0x39d4d6b1a4d3b01dull : 0xbceb16e5f0c7764cull));
            Require(PacketDigest(buffer.data(), cursor, true) == (called ? 0x651ae855e5d9e32bull : 0x51e66d23f13c8b84ull));
        }
    }
}

void GnmDrawStateCases() {
    const auto pop = reinterpret_cast<GnmEndHandler>(GnmEntry(0x470000ec));
    const auto copy = reinterpret_cast<GnmEndHandler>(GnmEntry(0x470000e2));
    alignas(16) std::uint8_t ctx[0x200] = {};
    std::vector<std::uint8_t> state(0xe90), frame(0x300), next(0x300), blocks(3 * 0x40), out(0x1b0), param(0x10);
    for (std::size_t i = 0; i < frame.size(); ++i) frame[i] = static_cast<std::uint8_t>(i * 7 + 1);
    const auto at = [&](std::size_t i) { return reinterpret_cast<std::uintptr_t>(blocks.data() + 0x40 * i); };
    Put64(blocks.data(), 0x18, at(1));
    Put64(blocks.data(), 0x58, at(2));
    Put64(blocks.data(), 0x98, at(2));
    for (const std::size_t offset : {0x170, 0x220, 0xd0, 0x110, 0x158, 0x160, 0x200, 0x1f8, 0x2a8}) Put64(frame.data(), offset, at(0));
    Put64(frame.data(), 0x110, at(1));
    Put64(frame.data(), 0, reinterpret_cast<std::uintptr_t>(next.data()));
    Put64(ctx, 0x158, reinterpret_cast<std::uintptr_t>(state.data()));
    Put64(state.data(), 0xd78, reinterpret_cast<std::uintptr_t>(frame.data()));
    Require(copy(ctx, out.data()) == 0);
    Require(std::memcmp(out.data() + 8, frame.data() + 0x28, 0x80) == 0 && std::memcmp(out.data() + 0x88, frame.data() + 0x118, 0x40) == 0);
    Require(std::memcmp(out.data() + 0xc8, frame.data() + 0x178, 0x40) == 0 && std::memcmp(out.data() + 0x110, frame.data() + 0x228, 0x40) == 0);
    Require(std::memcmp(out.data() + 0x158, frame.data() + 0xe8, 0x18) == 0 && Quad(out.data(), 0) == 0);
    for (const std::size_t offset : {0x108, 0x150, 0x170, 0x178, 0x180, 0x188, 0x190, 0x198, 0x1a0}) Require(Quad(out.data(), offset) == at(2));
    const std::uint8_t shader[4] = {0, 0, 0x4a, 0};
    Put64(param.data(), 8, reinterpret_cast<std::uintptr_t>(shader));
    Put32(ctx, 0x54, 2);
    Put32(state.data(), 0xd68, 7);
    Require(pop(ctx, param.data()) == 0 && Word(ctx, 0x54) == 1 && Quad(state.data(), 0xd78) == reinterpret_cast<std::uintptr_t>(next.data()));
    Require(Quad(state.data(), 0xd70) == reinterpret_cast<std::uintptr_t>(shader) && Word(state.data(), 0xd68) == 0x4a);
    Put64(param.data(), 8, 0);
    Require(pop(ctx, param.data()) == 0 && Word(ctx, 0x54) == 0 && Quad(state.data(), 0xd78) == 0 && Quad(state.data(), 0xd70) == 0);
    Require(Word(state.data(), 0xd68) == 0x4a && pop(ctx, param.data()) == Fatal && Word(ctx, 0x54) == 0);
}

void GnmSequenceCases(std::uint8_t* instance) {
    const auto begin = reinterpret_cast<GnmBeginHandler>(GnmEntry(0x4700002d));
    const auto end = reinterpret_cast<GnmEndHandler>(GnmEntry(0x4700002e));
    std::vector<std::uint8_t> buffer(0x1000), constants(0x400);
    for (std::uint32_t hasBuffer = 0; hasBuffer < 2; ++hasBuffer) {
        alignas(16) std::uint8_t ctx[0x1400] = {};
        std::uint8_t record[0x80];
        std::memset(record, 0xcc, sizeof(record));
        Put32(ctx, 0, hasBuffer);
        ctx[4] = 1;
        Put32(ctx, 8, 0x10203060);
        Put32(ctx, 0x10, 0x1000);
        Put32(ctx, 0x14, 0x400);
        Put64(ctx, 0x18, reinterpret_cast<std::uintptr_t>(buffer.data()));
        Put64(ctx, 0x20, reinterpret_cast<std::uintptr_t>(constants.data()));
        Require(begin(ctx, instance, nullptr, 0x200) == 0 && end(ctx, record) == 0);
        const auto base = reinterpret_cast<std::uintptr_t>(ctx);
        const std::uintptr_t cb = hasBuffer != 0 ? reinterpret_cast<std::uintptr_t>(buffer.data()) : 0;
        const std::uintptr_t table = hasBuffer != 0 ? reinterpret_cast<std::uintptr_t>(constants.data()) : 0;
        Require(Quad(ctx, 0x150) == Quad(instance, 8) && Quad(ctx, 0x158) == base + 0x1f0 && Quad(ctx, 0x148) == base + 0x150);
        Require(Quad(ctx, 0x108) == cb && Quad(ctx, 0x118) == cb && Quad(ctx, 0x110) == cb + (hasBuffer != 0 ? 0x1000 : 0x3ffffc));
        Require(Quad(ctx, 0xea8) == table && Quad(ctx, 0xeb8) == table && Quad(ctx, 0xeb0) == table + (hasBuffer != 0 ? 0x400 : 0x10000000));
        Require(Quad(ctx, 0xe98) == base + 0x8c8 && Quad(ctx, 0xec8) == 0x4487000044f00000 && Quad(ctx, 0x1078) == Quad(instance, 8) + 0x2c8);
        Require(Fnv(ctx, 0x1000, 0x1080) == 0xee4032166b435c6bull && Word(ctx, 0xc) == 0 && Word(ctx, 0x10) == 0 && Word(ctx, 0x14) == 0);
        if (hasBuffer != 0) Require(Quad(record, 0x28) == 0 && Word(record, 0x30) == 0 && Word(record, 0x34) == 0 && Quad(record, 0x38) == 0);
        else Require(Quad(record, 0x28) == 0xccccccccccccccccull);
    }
    GnmRenderCases(instance);
}

void GnmStructureTextureCases() {
    const GnmStructureTextureHandler structure = GnmStructureTexture();
    Require(structure != nullptr);
    std::uint32_t texture[16];
    std::memcpy(texture, SurfaceCases[0].texture[0], sizeof(texture));
    Require(structure(nullptr, texture, 0x100) == 0 && std::memcmp(texture, SurfaceCases[0].texture[0], sizeof(texture)) == 0);
    for (std::size_t i = 0; i < 5; ++i) {
        for (std::size_t neo = 0; neo < 2; ++neo) {
            const StructureTextureCase& expected = StructureTextureCases[i][neo];
            std::memcpy(texture, SurfaceCases[i].texture[neo], sizeof(texture));
            std::uint32_t object[24];
            std::memset(object, 0xcc, sizeof(object));
            Require(structure(object, texture, SurfaceCases[i].base) == 0x20);
            for (std::size_t w = 0; w < 16; ++w) Require(object[w] == 0xcccccccc);
            for (std::size_t w = 0; w < 8; ++w) Require(object[16 + w] == expected.resource[w]);
            for (std::size_t w = 0; w < 16; ++w) {
                const std::uint32_t value = w == 0 ? expected.base : w == 7 || w == 9 ? 0 : SurfaceCases[i].texture[neo][w];
                Require(texture[w] == value);
            }
        }
    }
}

void WriteParamSfo(const std::filesystem::path& directory, std::uint32_t attribute) {
    const auto metadata = directory / "app0" / "sce_sys";
    std::filesystem::create_directories(metadata);
    std::uint8_t sfo[112] = {};
    std::memcpy(sfo, "\0PSF", 4);
    Put32(sfo, 4, 0x0101);
    Put32(sfo, 8, 68);
    Put32(sfo, 12, 96);
    Put32(sfo, 16, 3);
    const std::uint32_t entries[3][4] = {{0x04040000, 4, 4, 0}, {0x0204000a, 2, 2, 4}, {0x02040010, 10, 10, 6}};
    Put(sfo, 20, entries, sizeof(entries));
    std::memcpy(sfo + 68, "ATTRIBUTE\0TITLE\0TITLE_ID", 25);
    Put32(sfo, 96, attribute);
    std::memcpy(sfo + 100, "T\0CUSA00000", 11);
    std::ofstream file(metadata / "param.sfo", std::ios::binary);
    file.write(reinterpret_cast<const char*>(sfo), sizeof(sfo));
    Require(static_cast<bool>(file));
}

int RunSelf(const std::filesystem::path& program, const char* mode, const std::filesystem::path& directory) {
#ifdef _WIN32
    const std::wstring arguments = L"\"" + program.native() + L"\" " + std::filesystem::path(mode).native() + L" \"" + directory.native() + L"\"";
    return _wsystem((L"\"" + arguments + L"\"").c_str());
#else
    return std::system(("\"" + program.string() + "\" " + mode + " \"" + directory.string() + "\"").c_str());
#endif
}

std::filesystem::path TestRoot(const char* name) {
    auto root = std::filesystem::temp_directory_path() / (name + std::to_string(getpid_nid_postfix()));
    root += u8"_\u00e9\u6e2c";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    return root;
}

void GnmSurfaceModes(const std::filesystem::path& program, const std::string& suffix) {
    const auto root = TestRoot("guest_font_gs_gnm_");
    WriteParamSfo(root / "base", 0);
    WriteParamSfo(root / "neo", 0x00800000);
    const int base = RunSelf(program, ("--surface-base" + suffix).c_str(), root / "base");
    const int neo = RunSelf(program, ("--surface-neo" + suffix).c_str(), root / "neo");
    std::filesystem::remove_all(root);
    Require(base == 0 && neo == 0);
}

std::filesystem::path ModuleDirectory(const std::filesystem::path& program) {
#ifdef _WIN32
    const wchar_t* configured = _wgetenv(L"ANYPS5_SYSTEM_MODULES");
#else
    const char* configured = std::getenv("ANYPS5_SYSTEM_MODULES");
#endif
    if (configured != nullptr && configured[0] != 0) return configured;
    return std::filesystem::absolute(program).parent_path() / "anyps5-modules";
}

void SetModuleDirectory(const std::filesystem::path& directory) {
#ifdef _WIN32
    Require(_wputenv_s(L"ANYPS5_SYSTEM_MODULES", directory.wstring().c_str()) == 0);
#else
    Require(::setenv("ANYPS5_SYSTEM_MODULES", directory.c_str(), 1) == 0);
#endif
}

void WriteModule(const std::filesystem::path& directory, const std::vector<std::uint8_t>& bytes) {
    std::filesystem::create_directories(directory);
    std::ofstream file(directory / "libSceFontGs.sprx", std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    Require(static_cast<bool>(file));
}

std::vector<std::uint8_t> UnsupportedElf() {
    std::vector<std::uint8_t> elf(0xc000);
    const std::uint8_t ident[6] = {0x7f, 'E', 'L', 'F', 2, 1};
    Put(elf.data(), 0, ident, sizeof(ident));
    Put64(elf.data(), 0x20, 0x40);
    const std::uint16_t entry = 0x38;
    const std::uint16_t count = 1;
    Put(elf.data(), 0x36, &entry, 2);
    Put(elf.data(), 0x38, &count, 2);
    Put32(elf.data(), 0x40, 1);
    Put64(elf.data(), 0x48, 0x1000);
    Put64(elf.data(), 0x50, 0x34000);
    Put64(elf.data(), 0x60, 0xb000);
    return elf;
}

const char* ModuleErrorText(const std::string& mode) {
    if (mode == "--module-missing") return " not found; ";
    if (mode == "--module-self") return " is an encrypted SELF; ";
    if (mode == "--module-elf") return " is not a decrypted 64-bit ELF of libSceFontGs.sprx";
    if (mode == "--module-build") return " is not a supported build of libSceFontGs.sprx";
    std::abort();
}

int GnmModuleError(const std::string& mode) {
    const char* const expected = ModuleErrorText(mode);
    GnmAllocations allocations;
    allocations.fail = false;
    const FontMemoryInterface iface{GnmAllocate, GnmDeallocate, nullptr, nullptr, nullptr, nullptr};
    FontMemory memory{};
    Require(sceFontMemoryInit(&memory, nullptr, 0, &iface, &allocations, nullptr, nullptr) == 0);
    FontGraphicsService* service = nullptr;
    try {
        sceFontCreateGraphicsService(&memory, GnmBackend(), &service);
    } catch (const std::runtime_error& error) {
        Require(std::string(error.what()).find(expected) != std::string::npos);
        return 0;
    }
    return 1;
}

void GnmModuleErrors(const std::filesystem::path& program) {
    const auto root = TestRoot("guest_font_gs_gnm_module_");
    const std::vector<std::uint8_t> self = {0x4f, 0x15, 0x3d, 0x1d, 0, 0, 0, 0};
    const std::vector<std::uint8_t> text = {'n', 'o', 't', ' ', 'a', 'n', ' ', 'E', 'L', 'F'};
    std::filesystem::create_directories(root / "missing");
    WriteModule(root / "self", self);
    WriteModule(root / "elf", text);
    WriteModule(root / "build", UnsupportedElf());
    for (const char* name : {"missing", "self", "elf", "build"}) {
        SetModuleDirectory(root / name);
        Require(RunSelf(program, (std::string("--module-") + name).c_str(), root) == 0);
    }
    std::filesystem::remove_all(root);
}

}

void ReportError() {
    sceFontSetGraphicsErrorCallback(nullptr);
    Require(sceFontGraphicsReportError(InvalidParameter) == static_cast<int>(0x80460020));
    sceFontSetGraphicsErrorCallback(RecordError);
    const int before = g_errorCount;
    Require(sceFontGraphicsReportError(SequenceLocked) == 0);
    Require(g_errorCount == before + 1 && g_lastError == SequenceLocked);
}

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]).starts_with("--module-")) return GnmModuleError(argv[1]);
    if (argc == 3) {
        const std::string mode = argv[1];
        const bool neo = mode.starts_with("--surface-neo");
        std::filesystem::current_path(ArgumentPath(argv, 2));
        GnmSurfaceInitCases(neo);
        if (mode.ends_with("-service")) GnmServiceCreate(neo);
        return 0;
    }
    if (argc == 2 && std::string(argv[1]) == "--module") {
        if (!std::filesystem::is_regular_file(ModuleDirectory(ArgumentPath(argv, 0)) / "libSceFontGs.sprx")) return 77;
        GnmSurfaceModes(ArgumentPath(argv, 0), "-service");
        return 0;
    }
    ReportError();
    GnmSelect();
    GnmDrawupImage();
    GnmDrawupPattern();
    GnmSequences();
    GnmDrawStateCases();
    GnmSurfaceValidation();
    GnmStructureTextureCases();
    GnmSurfaceModes(ArgumentPath(argv, 0), "");
    GnmService();
    GnmModuleErrors(ArgumentPath(argv, 0));
    sceFontSetGraphicsErrorCallback(nullptr);
}
