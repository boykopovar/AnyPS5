#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libkernel/Pthread/include/Mutex.hpp"
#include "prx/libSceFont/libSceFont.hpp"
#include "prx/libSceFontGs.native/libSceFontGs.native.hpp"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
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

template<typename TCall>
bool Faults(TCall call, const char* function) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        const char* const message = error.what();
        return std::strstr(message, function) != nullptr && std::strstr(message, "faults on") != nullptr;
    }
    return false;
}

std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    return static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#endif
}

void* MapPages(std::size_t bytes) {
#ifdef _WIN32
    return VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
    void* const page = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return page == MAP_FAILED ? nullptr : page;
#endif
}

void UnmapPages(void* page, std::size_t bytes) {
#ifdef _WIN32
    static_cast<void>(bytes);
    VirtualFree(page, 0, MEM_RELEASE);
#else
    munmap(page, bytes);
#endif
}

bool ProtectPages(void* page, std::size_t bytes, bool writable) {
#ifdef _WIN32
    DWORD oldProtect = 0;
    return VirtualProtect(page, bytes, writable ? PAGE_READWRITE : PAGE_READONLY, &oldProtect) != 0;
#else
    return mprotect(page, bytes, writable ? PROT_READ | PROT_WRITE : PROT_READ) == 0;
#endif
}

void* g_readOnlyRecordPage = nullptr;
std::size_t g_readOnlyRecordBytes = 0;

void ProtectRecordOnStateWrite(std::uintptr_t address, std::size_t) {
    if (g_readOnlyRecordPage == nullptr) {
        return;
    }
    const auto start = reinterpret_cast<std::uintptr_t>(g_readOnlyRecordPage);
    if (address >= start && address < start + g_readOnlyRecordBytes) {
        ProtectPages(g_readOnlyRecordPage, g_readOnlyRecordBytes, false);
        g_readOnlyRecordPage = nullptr;
    }
}

bool GuardSecondPage(void* pages, std::size_t page) {
#ifdef _WIN32
    DWORD oldProtect = 0;
    return VirtualProtect(static_cast<std::uint8_t*>(pages) + page, page, PAGE_NOACCESS, &oldProtect) != 0;
#else
    return mprotect(static_cast<std::uint8_t*>(pages) + page, page, PROT_NONE) == 0;
#endif
}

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

struct TestAgcSurface {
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

static_assert(offsetof(TestAgcSurface, tag) == 0x0d);
static_assert(offsetof(TestAgcSurface, mode) == 0x0f);
static_assert(offsetof(TestAgcSurface, busy) == 0x1c);
static_assert(offsetof(TestAgcSurface, fillObject) == 0x28);
static_assert(offsetof(TestAgcSurface, initialized) == 0x38);

struct TestAgcCommands {
    std::uint8_t reserved[0x28];
    const void* first;
    std::uint32_t firstSize;
    std::uint32_t secondCount;
    const void* second;
};

static_assert(offsetof(TestAgcCommands, first) == 0x28);
static_assert(offsetof(TestAgcCommands, firstSize) == 0x30);
static_assert(offsetof(TestAgcCommands, secondCount) == 0x34);
static_assert(offsetof(TestAgcCommands, second) == 0x38);

struct TestAgcSequence {
    std::uint16_t tag;
    std::uint8_t reserved2[0x19];
    std::uint8_t lock;
    std::uint8_t reserved1c[0xc];
    TestAgcCommands* commands;
};

static_assert(offsetof(TestAgcSequence, lock) == 0x1b);
static_assert(offsetof(TestAgcSequence, commands) == 0x28);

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
    TestAgcSurface surface{};

    DrawupFixture() {
        scePthreadMutexInit(&mutex, nullptr, "agc-drawup");
        nodes[0] = TotalSlots << 1;
        pool.mutex = &mutex;
        pool.entryCount = 1;
        pool.entries[0] = {memory, 0, 0x80, TotalSlots, 0, nodes, nodes, 0};
        owner.pool = &pool;
        object.owner = &owner;
        frame.tag = 0xf53;
        frame.object = &object;
        surface.head = &object;
        surface.tag = 0x58;
        surface.mode = 0x22;
        surface.fillObject = descriptor;
        surface.initialized = 1;
        for (std::size_t i = 0; i < sizeof(descriptor); ++i) descriptor[i] = static_cast<std::uint8_t>(i);
    }

    ~DrawupFixture() { scePthreadMutexDestroy(&mutex); }
};

void AgcSurfaceInit() {
    std::array<std::uint8_t, 0x70> config{};
    std::array<std::uint8_t, 0x102> surface;
    auto set = [&](std::size_t offset, auto value) {
        std::memcpy(config.data() + offset, &value, sizeof(value));
    };
    const auto initialize = [&] { return sceFontGraphicsAgcSurfaceInit(surface.data() + 1, config.data()); };
    set(0, UINT64_C(0x1234501234));
    set(0x0c, std::uint8_t{4});
    set(0x0d, std::uint8_t{0x54});
    set(0x10, 1920u);
    set(0x14, 1080u);
    set(0x20, 0x44000u);
    set(0x24, 0x1000000u);
    set(0x30, std::uint16_t{0xb65a});
    set(0x34, 0x69124237u);
    set(0x40, 0x28u);
    set(0x58, UINT64_C(0x35856abcde));
    set(0x60, 0x4686ccffu);
    set(0x64, 0x78912345u);
    set(0x68, UINT64_C(0x13020987cd));

    constexpr std::array<std::uint32_t, 64> expected = {
        0x34501234u, 0x00000012u, 0x00001e00u, 0x47e04004u, 0x00000780u, 0x00000438u, 0x00000000u, 0x00000000u,
        0x00000780u, 0x00000438u, 0x69124237u, 0x0001b65au, 0x00000000u, 0x00440100u, 0x00000000u, 0x04380780u,
        0x10000000u, 0x12345012u, 0x10000000u, 0x00000000u, 0x10000000u, 0x00008028u, 0x10000000u, 0x00000000u,
        0x10000000u, 0x00000048u, 0x10000000u, 0x35856abcu, 0x10000000u, 0x13020987u, 0x10000000u, 0x4686ccffu,
        0x10000000u, 0x78912345u, 0x10000000u, 0x00000000u, 0x10000000u, 0x00000000u, 0x10000000u, 0x00000000u,
        0x10000000u, 0x00000000u, 0x10000000u, 0x00000000u, 0x10000000u, 0x01dfc437u, 0x10000000u, 0x45044000u,
        0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
        0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u
    };
    surface.fill(0xb5);
    Require(initialize() == 0);
    Require(std::memcmp(surface.data() + 1, expected.data(), sizeof(expected)) == 0);
    Require(surface.front() == 0xb5 && surface.back() == 0xb5);

    struct FormatCase {
        unsigned format, numberType, swap, tile;
        int result;
        std::uint8_t surfaceFormat = 0;
        std::uint32_t colorInfo = 0;
    };
    constexpr int unsupported = static_cast<int>(0x8046005c);
    constexpr FormatCase cases[] = {
        {0x4, 0, 0x800, 0, 0, 0x10, 0x8804},
        {0xc, 0x600, 0x1000, 0x6c000, 0, 0x20, 0x980c},
        {0x20, 0x100, 0x1800, 0x4000, 0, 0x4a, 0x9920},
        {0x24, 0x400, 0, 0x44000, 0, 0x4a, 0x50424},
        {0x28, 0x600, 0, 0x60000, 0, 0x40, 0x8628},
        {0x30, 0x700, 0, 0x8000, 0, 0x4e, 0x40730},
        {0x38, 0x500, 0, 0x14000, 0, 0x4f, 0x50538},
        {0x7c, 0x700, 0, 0x24000, 0, 0x4a, 0x4077c},
        {0x7c, 0x700, 0x2000, 0x24000, 0, 0x4a, 0x4077c},
        {0x28, 0, 0x801, 0, 0, 0x40, 0x8028},
        {0x28, 1, 0, 0, InvalidParameter},
        {0x7c, 0x700, 0x800, 0, InvalidParameter}, {0x38, 0x700, 0, 0x60000, unsupported},
        {8, 0, 0, 0, unsupported}, {12, 0x100, 0, 0, unsupported},
        {4, 0x700, 0, 0, InvalidParameter}, {40, 0, 0, 1, unsupported}
    };
    for (const auto& c : cases) {
        set(0x40, c.format);
        set(0x44, c.numberType);
        set(0x48, c.swap);
        set(0x20, c.tile);
        surface.fill(0xb5);
        Require(initialize() == c.result);
        if (c.result == 0) {
            std::uint32_t colorInfo;
            std::memcpy(&colorInfo, surface.data() + 1 + 0x54, sizeof(colorInfo));
            Require(surface[1 + 0x0d] == c.surfaceFormat && colorInfo == c.colorInfo);
        } else {
            for (std::size_t i = 1; i <= 256; ++i) Require(surface[i] == 0);
        }
        Require(surface.front() == 0xb5 && surface.back() == 0xb5);
    }
    set(0x40, 0x28u);
    set(0x44, 0u);
    set(0x48, 0u);
    set(0x20, 0u);
    for (auto offset : {0x10u, 0x14u}) {
        for (auto invalid : {0u, 16385u, 0xffffffffu}) {
            set(offset, invalid);
            Require(initialize() == unsupported);
        }
        set(offset, 16384u);
        Require(initialize() == 0);
    }
    set(0x0c, std::uint8_t{0});
    Require(initialize() == 0);
    set(0x0c, std::uint8_t{0xff});
    Require(initialize() == unsupported);
    set(0x0c, std::uint8_t{4});
    for (auto offset : {0x18u, 0x1cu}) {
        set(offset, 1u);
        Require(initialize() == unsupported);
        set(offset, 0u);
    }
    std::memcpy(surface.data() + 1, config.data(), config.size());
    Require(sceFontGraphicsAgcSurfaceInit(surface.data() + 1, surface.data() + 1) == InvalidParameter);
    for (std::size_t i = 1; i <= 256; ++i) Require(surface[i] == 0);
    Require(surface.front() == 0xb5 && surface.back() == 0xb5);
    set(0x0d, std::uint8_t{0xff});
    Require(initialize() == InvalidParameter);
    Require(sceFontGraphicsAgcSurfaceInit(nullptr, config.data()) == InvalidParameter);
    surface.fill(0xa7);
    Require(sceFontGraphicsAgcSurfaceInit(surface.data() + 1, nullptr) == InvalidParameter);
    for (std::size_t i = 1; i <= 256; ++i) Require(surface[i] == 0);
    Require(surface.front() == 0xa7 && surface.back() == 0xa7);
}

void AgcSelect() {
    Require(sceFontSelectGraphicsAgc(1) == nullptr);
    Require(sceFontSelectGraphicsAgc(0xffffffff) == nullptr);
}

void AgcDrawupImage() {
    {
        void* out = reinterpret_cast<void*>(0xdead);
        const int before = g_errorCount;
        Require(sceFontGraphicsAgcDrawupFillTextureImage(nullptr, nullptr, &out, 0.0f, 0.0f, 8.0f, 8.0f) == InvalidParameter);
        Require(out == nullptr);
        Require(g_errorCount == before);
    }
    {
        DrawupFixture f;
        auto* frame = reinterpret_cast<FontGraphicsFrame*>(&f.frame);
        void* out = reinterpret_cast<void*>(0xdead);
        const int before = g_errorCount;
        Require(sceFontGraphicsAgcDrawupFillTextureImage(nullptr, &f.surface, &out, 0.0f, 0.0f, 8.0f, 8.0f) == InvalidParameter);
        Require(out == nullptr);
        out = reinterpret_cast<void*>(0xdead);
        Require(sceFontGraphicsAgcDrawupFillTextureImage(frame, nullptr, &out, 0.0f, 0.0f, 8.0f, 8.0f) == InvalidParameter);
        Require(out == nullptr);
        Require(g_errorCount == before);
    }
    {
        DrawupFixture f;
        auto* frame = reinterpret_cast<FontGraphicsFrame*>(&f.frame);
        const int before = g_errorCount;
        Require(sceFontGraphicsAgcDrawupFillTextureImage(frame, &f.surface, nullptr, 0.0f, 0.0f, 8.0f, 8.0f) == InvalidParameter);
        Require(g_errorCount == before);
    }
    {
        DrawupFixture f;
        auto* frame = reinterpret_cast<FontGraphicsFrame*>(&f.frame);
        void* out = reinterpret_cast<void*>(0xdead);
        const int before = g_errorCount;
        f.surface.tag = 0x57;
        Require(sceFontGraphicsAgcDrawupFillTextureImage(frame, &f.surface, &out, 0.0f, 0.0f, 8.0f, 8.0f) == InvalidParameter);
        Require(out == nullptr);
        f.surface.tag = 0x58;
        f.surface.head = nullptr;
        Require(sceFontGraphicsAgcDrawupFillTextureImage(frame, &f.surface, &out, 0.0f, 0.0f, 8.0f, 8.0f) == InvalidParameter);
        f.surface.head = &f.object;
        f.surface.initialized = 0;
        Require(sceFontGraphicsAgcDrawupFillTextureImage(frame, &f.surface, &out, 0.0f, 0.0f, 8.0f, 8.0f) == InvalidParameter);
        f.surface.initialized = 1;
        f.surface.busy = 1;
        Require(sceFontGraphicsAgcDrawupFillTextureImage(frame, &f.surface, &out, 0.0f, 0.0f, 8.0f, 8.0f) == InvalidParameter);
        f.surface.busy = 0;
        Require(sceFontGraphicsAgcDrawupFillTextureImage(frame, &f.surface, &out, -1.0f, 0.0f, 8.0f, 8.0f) == InvalidParameter);
        Require(sceFontGraphicsAgcDrawupFillTextureImage(frame, &f.surface, &out, 0.0f, -1.0f, 8.0f, 8.0f) == InvalidParameter);
        const float nan = std::strtof("nan", nullptr);
        Require(!(nan >= 0.0f));
        Require(sceFontGraphicsAgcDrawupFillTextureImage(frame, &f.surface, &out, nan, 0.0f, 8.0f, 8.0f) == InvalidParameter);
        Require(sceFontGraphicsAgcDrawupFillTextureImage(frame, &f.surface, &out, 0.0f, nan, 8.0f, 8.0f) == InvalidParameter);
        Require(sceFontGraphicsAgcDrawupFillTextureImage(frame, &f.surface, &out, 0.0f, 0.0f, nan, 8.0f) == InvalidParameter);
        Require(sceFontGraphicsAgcDrawupFillTextureImage(frame, &f.surface, &out, 0.0f, 0.0f, 8.0f, nan) == InvalidParameter);
        Require(sceFontGraphicsAgcDrawupFillTextureImage(frame, &f.surface, &out, 16830.0f, 0.0f, 8.0f, 8.0f) == InvalidParameter);
        Require(sceFontGraphicsAgcDrawupFillTextureImage(frame, &f.surface, &out, 0.0f, 0.0f, -4.0f, 8.0f) == InvalidParameter);
        Require(sceFontGraphicsAgcDrawupFillTextureImage(frame, &f.surface, &out, 0.0f, 0.0f, 8.0f, -4.0f) == InvalidParameter);
        errno = 71;
        Require(sceFontGraphicsAgcDrawupFillTextureImage(frame, &f.surface, reinterpret_cast<void**>(0x10), 0.0f, 0.0f, 8.0f, 8.0f) == InvalidParameter);
        Require(errno == 71 && f.object.head == nullptr);
        Require(sceFontGraphicsAgcDrawupFillTextureImage(frame, &f.surface, &out, 0.0f, 0.0f, 16834.0f, 16834.0f) == 0);
        Require(out != nullptr);
        const auto* firstRecord = static_cast<const TestDrawupRecord*>(out);
        Require(f.object.head == firstRecord && f.object.tail == firstRecord);
        out = reinterpret_cast<void*>(0xdead);
        Require(sceFontGraphicsAgcDrawupFillTextureImage(frame, &f.surface, &out, 0.0f, 0.0f, 8.0f, 8.0f) == 0);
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
        Require(sceFontGraphicsAgcDrawupFillTextureImage(frame, &f.surface, &out, 0.0f, 0.0f, 8.0f, 8.0f) == InvalidObject);
        Require(out == nullptr);
        Require(f.frame.error == InvalidObject);
        Require(g_lastError == InvalidObject);
        g_lastError = 0;
    }
}

void AgcDrawupPattern() {
    {
        DrawupFixture f;
        auto* frame = reinterpret_cast<FontGraphicsFrame*>(&f.frame);
        const int before = g_errorCount;
        Require(sceFontGraphicsAgcDrawupFillTexturePattern(frame, &f.surface, 1, 2, 3, 4, 5, 6, nullptr) == InvalidParameter);
        f.surface.initialized = 0;
        void* out = reinterpret_cast<void*>(0xdead);
        Require(sceFontGraphicsAgcDrawupFillTexturePattern(frame, &f.surface, 1, 2, 3, 4, 5, 6, &out) == InvalidParameter);
        Require(out == nullptr);
        Require(g_errorCount == before);
        f.surface.initialized = 1;
        errno = 71;
        Require(sceFontGraphicsAgcDrawupFillTexturePattern(frame, &f.surface, 1, 2, 3, 4, 5, 6, reinterpret_cast<void**>(0x10)) == InvalidParameter);
        Require(errno == 71 && f.object.head == nullptr);
        Require(sceFontGraphicsAgcDrawupFillTexturePattern(frame, &f.surface, 1, 2, 3, 4, 5, 6, &out) == 0);
        Require(out != nullptr);
        const auto* record = static_cast<const TestDrawupRecord*>(out);
        Require(record->state == 1);
        Require(record->mode == 0x22);
    }
    {
        DrawupFixture f;
        auto* frame = reinterpret_cast<FontGraphicsFrame*>(&f.frame);
        void* out = reinterpret_cast<void*>(0xdead);
        const int before = g_errorCount;
        Require(sceFontGraphicsAgcDrawupFillTexturePattern(nullptr, &f.surface, 1, 2, 3, 4, 5, 6, &out) == InvalidParameter);
        Require(out == nullptr);
        Require(sceFontGraphicsAgcDrawupFillTexturePattern(frame, nullptr, 1, 2, 3, 4, 5, 6, &out) == InvalidParameter);
        f.surface.tag = 0x57;
        Require(sceFontGraphicsAgcDrawupFillTexturePattern(frame, &f.surface, 1, 2, 3, 4, 5, 6, &out) == InvalidParameter);
        f.surface.tag = 0x58;
        f.surface.head = nullptr;
        Require(sceFontGraphicsAgcDrawupFillTexturePattern(frame, &f.surface, 1, 2, 3, 4, 5, 6, &out) == InvalidParameter);
        f.surface.head = &f.object;
        f.surface.busy = 1;
        Require(sceFontGraphicsAgcDrawupFillTexturePattern(frame, &f.surface, 1, 2, 3, 4, 5, 6, &out) == InvalidParameter);
        Require(out == nullptr);
        Require(g_errorCount == before);
    }
}

void AgcDrawupGuestPointers() {
    const std::size_t page = PageSize();
    {
        DrawupFixture f;
        auto* frame = reinterpret_cast<FontGraphicsFrame*>(&f.frame);
        void* out = reinterpret_cast<void*>(0xdead);
        Require(sceFontGraphicsAgcDrawupFillTextureImage(frame, nullptr, &out, 0.0f, 0.0f, 8.0f, 8.0f) == InvalidParameter);
        Require(out == nullptr);
        Require(sceFontGraphicsAgcDrawupFillTexturePattern(frame, nullptr, 1, 2, 3, 4, 5, 6, &out) == InvalidParameter);
        Require(out == nullptr);
        Require(sceFontGraphicsAgcDrawupFillTextureImage(frame, &f.surface, &out, 0.0f, 0.0f, 8.0f, 8.0f) == 0);
        Require(out != nullptr);
        Require(static_cast<const TestDrawupRecord*>(out)->state == 1);
        out = reinterpret_cast<void*>(0xdead);
        Require(sceFontGraphicsAgcDrawupFillTexturePattern(frame, &f.surface, 1, 2, 3, 4, 5, 6, &out) == 0);
        Require(out != nullptr);
        Require(static_cast<const TestDrawupRecord*>(out)->state == 1);
    }
    {
        DrawupFixture f;
        auto* frame = reinterpret_cast<FontGraphicsFrame*>(&f.frame);
        void* out = reinterpret_cast<void*>(0xdead);
        const auto* const unmapped = reinterpret_cast<const void*>(0x10);
        errno = 71;
        Require(Faults([&] { sceFontGraphicsAgcDrawupFillTextureImage(frame, unmapped, &out, 0.0f, 0.0f, 8.0f, 8.0f); },
                       "sceFontGraphicsAgcDrawupFillTextureImage"));
        Require(out == nullptr && errno == 71 && f.object.head == nullptr);
        out = reinterpret_cast<void*>(0xdead);
        Require(Faults([&] { sceFontGraphicsAgcDrawupFillTexturePattern(frame, unmapped, 1, 2, 3, 4, 5, 6, &out); },
                       "sceFontGraphicsAgcDrawupFillTexturePattern"));
        Require(out == nullptr && errno == 71 && f.object.head == nullptr);
    }
    void* const readOnly = MapPages(page);
    Require(readOnly != nullptr);
    {
        DrawupFixture f;
        auto* frame = reinterpret_cast<FontGraphicsFrame*>(&f.frame);
        auto* const mapped = static_cast<TestAgcSurface*>(readOnly);
        *mapped = f.surface;
        Require(ProtectPages(readOnly, page, false));
        void* out = nullptr;
        Require(sceFontGraphicsAgcDrawupFillTextureImage(frame, mapped, &out, 0.0f, 0.0f, 8.0f, 8.0f) == 0);
        Require(out != nullptr && static_cast<const TestDrawupRecord*>(out)->state == 1);
        out = nullptr;
        Require(sceFontGraphicsAgcDrawupFillTexturePattern(frame, mapped, 1, 2, 3, 4, 5, 6, &out) == 0);
        Require(out != nullptr && static_cast<const TestDrawupRecord*>(out)->state == 1);
    }
    UnmapPages(readOnly, page);
    void* const straddling = MapPages(page * 2);
    Require(straddling != nullptr && GuardSecondPage(straddling, page));
    {
        DrawupFixture f;
        auto* frame = reinterpret_cast<FontGraphicsFrame*>(&f.frame);
        auto* const surface = reinterpret_cast<TestAgcSurface*>(static_cast<std::uint8_t*>(straddling) + page - 0x20);
        std::memcpy(surface, &f.surface, 0x20);
        void* out = reinterpret_cast<void*>(0xdead);
        errno = 71;
        Require(Faults([&] { sceFontGraphicsAgcDrawupFillTextureImage(frame, surface, &out, 0.0f, 0.0f, 8.0f, 8.0f); },
                       "sceFontGraphicsAgcDrawupFillTextureImage"));
        Require(out == nullptr && errno == 71 && f.object.head == nullptr);
        out = reinterpret_cast<void*>(0xdead);
        Require(Faults([&] { sceFontGraphicsAgcDrawupFillTexturePattern(frame, surface, 1, 2, 3, 4, 5, 6, &out); },
                       "sceFontGraphicsAgcDrawupFillTexturePattern"));
        Require(out == nullptr && errno == 71 && f.object.head == nullptr);
        auto* const partial = reinterpret_cast<TestAgcSurface*>(static_cast<std::uint8_t*>(straddling) + page - 0x10);
        std::memcpy(partial, &f.surface, 0x10);
        partial->tag = 0x57;
        out = reinterpret_cast<void*>(0xdead);
        Require(sceFontGraphicsAgcDrawupFillTextureImage(frame, partial, &out, 0.0f, 0.0f, 8.0f, 8.0f) == InvalidParameter);
        Require(out == nullptr && f.object.head == nullptr);
        out = reinterpret_cast<void*>(0xdead);
        Require(sceFontGraphicsAgcDrawupFillTexturePattern(frame, partial, 1, 2, 3, 4, 5, 6, &out) == InvalidParameter);
        Require(out == nullptr && f.object.head == nullptr);
    }
    UnmapPages(straddling, page * 2);
    void* const poolPage = MapPages(page);
    Require(poolPage != nullptr);
    {
        DrawupFixture f;
        auto* frame = reinterpret_cast<FontGraphicsFrame*>(&f.frame);
        f.pool.entries[0].memory = static_cast<std::uint8_t*>(poolPage);
        void* out = nullptr;
        Require(sceFontGraphicsAgcDrawupFillTextureImage(frame, &f.surface, &out, 0.0f, 0.0f, 8.0f, 8.0f) == 0);
        Require(out == poolPage);
        Require(static_cast<const TestDrawupRecord*>(out)->state == 1);
        out = nullptr;
        Require(sceFontGraphicsAgcDrawupFillTexturePattern(frame, &f.surface, 1, 2, 3, 4, 5, 6, &out) == 0);
        Require(out != nullptr && static_cast<const TestDrawupRecord*>(out)->state == 1);
    }
    UnmapPages(poolPage, page);
    void* const lockedRecord = MapPages(page);
    Require(lockedRecord != nullptr);
    {
        DrawupFixture f;
        auto* frame = reinterpret_cast<FontGraphicsFrame*>(&f.frame);
        f.pool.entries[0].memory = static_cast<std::uint8_t*>(lockedRecord);
        g_readOnlyRecordPage = lockedRecord;
        g_readOnlyRecordBytes = page;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ProtectRecordOnStateWrite);
        void* out = reinterpret_cast<void*>(0xdead);
        errno = 71;
        Require(Faults([&] { sceFontGraphicsAgcDrawupFillTextureImage(frame, &f.surface, &out, 0.0f, 0.0f, 8.0f, 8.0f); },
                       "sceFontGraphicsAgcDrawupFillTextureImage"));
        Require(errno == 71);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        g_readOnlyRecordPage = nullptr;
    }
    Require(ProtectPages(lockedRecord, page, true));
    {
        DrawupFixture f;
        auto* frame = reinterpret_cast<FontGraphicsFrame*>(&f.frame);
        f.pool.entries[0].memory = static_cast<std::uint8_t*>(lockedRecord);
        g_readOnlyRecordPage = lockedRecord;
        g_readOnlyRecordBytes = page;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ProtectRecordOnStateWrite);
        void* out = reinterpret_cast<void*>(0xdead);
        errno = 71;
        Require(Faults([&] { sceFontGraphicsAgcDrawupFillTexturePattern(frame, &f.surface, 1, 2, 3, 4, 5, 6, &out); },
                       "sceFontGraphicsAgcDrawupFillTexturePattern"));
        Require(errno == 71);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        g_readOnlyRecordPage = nullptr;
    }
    UnmapPages(lockedRecord, page);
}

void AgcSequences() {
    std::uint32_t firstData[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    std::uint32_t secondData[3] = {9, 10, 11};
    TestAgcCommands commands{};
    commands.first = firstData;
    commands.firstSize = 0x20;
    commands.secondCount = 3;
    commands.second = secondData;
    TestAgcSequence sequence{};
    sequence.tag = 0xf80;
    sequence.commands = &commands;
    auto* seq = reinterpret_cast<FontGraphicsCanvasSequence*>(&sequence);
    {
        void* out = reinterpret_cast<void*>(0xdead);
        void* out2 = reinterpret_cast<void*>(0xbeef);
        std::uint32_t count = 0xcccc;
        std::uint32_t count2 = 0xdddd;
        const int before = g_errorCount;
        Require(sceFontGraphicsSequenceGetAgcCommandsForJump(nullptr, &out, &count, &out2, &count2) == InvalidSequence);
        Require(out == nullptr && count == 0 && out2 == nullptr && count2 == 0);
        Require(sceFontGraphicsSequenceGetAgcCommandsForJump(seq, &out, nullptr, &out2, &count2) == InvalidParameter);
        Require(out == nullptr && out2 == nullptr && count2 == 0);
        Require(sceFontGraphicsSequenceGetAgcCommandsForJump(seq, &out, &count, nullptr, &count2) == InvalidParameter);
        Require(sceFontGraphicsSequenceGetAgcCommandsForJump(seq, &out, &count, &out2, nullptr) == InvalidParameter);
        Require(out == nullptr && count == 0 && out2 == nullptr);
        Require(g_errorCount == before);
        sequence.tag = 0xf81;
        Require(sceFontGraphicsSequenceGetAgcCommandsForJump(seq, &out, &count, &out2, &count2) == InvalidSequence);
        Require(sceFontGraphicsSequenceGetAgcCommandsForJump(seq, nullptr, nullptr, nullptr, nullptr) == InvalidSequence);
        sequence.tag = 0xf80;
        sequence.lock = 1;
        Require(sceFontGraphicsSequenceGetAgcCommandsForJump(seq, &out, &count, &out2, &count2) == SequenceLocked);
        sequence.lock = 0;
        auto* saved = sequence.commands;
        sequence.commands = nullptr;
        Require(sceFontGraphicsSequenceGetAgcCommandsForJump(seq, &out, &count, &out2, &count2) == Fatal);
        sequence.commands = saved;
        auto* const badPointer = reinterpret_cast<void**>(0x10);
        auto* const badCount = reinterpret_cast<std::uint32_t*>(0x10);
        errno = 71;
        Require(sceFontGraphicsSequenceGetAgcCommandsForJump(seq, badPointer, &count, &out2, &count2) == InvalidParameter);
        Require(sceFontGraphicsSequenceGetAgcCommandsForJump(seq, &out, badCount, &out2, &count2) == InvalidParameter);
        Require(sceFontGraphicsSequenceGetAgcCommandsForJump(seq, &out, &count, badPointer, &count2) == InvalidParameter);
        Require(sceFontGraphicsSequenceGetAgcCommandsForJump(seq, &out, &count, &out2, badCount) == InvalidParameter);
        Require(sceFontGraphicsSequenceGetAgcCommandsForJump(nullptr, badPointer, nullptr, nullptr, nullptr) == InvalidParameter);
        Require(errno == 71);
        Require(sceFontGraphicsSequenceGetAgcCommandsForJump(seq, &out, &count, &out2, &count2) == 0);
        Require(out == firstData && count == 8 && out2 == secondData && count2 == 3);
        Require(g_errorCount == before);
    }
    {
        void* out = reinterpret_cast<void*>(0xdead);
        std::uint32_t count = 0xcccc;
        const int before = g_errorCount;
        Require(sceFontGraphicsSequenceGetAgcCommandsForSubmit(nullptr, &out, &count) == InvalidSequence);
        Require(out == nullptr && count == 0);
        Require(sceFontGraphicsSequenceGetAgcCommandsForSubmit(seq, nullptr, &count) == InvalidParameter);
        Require(count == 0);
        sequence.tag = 0xf81;
        Require(sceFontGraphicsSequenceGetAgcCommandsForSubmit(seq, nullptr, nullptr) == InvalidSequence);
        sequence.tag = 0xf80;
        sequence.lock = 1;
        Require(sceFontGraphicsSequenceGetAgcCommandsForSubmit(seq, &out, &count) == SequenceLocked);
        sequence.lock = 0;
        errno = 71;
        Require(sceFontGraphicsSequenceGetAgcCommandsForSubmit(seq, reinterpret_cast<void**>(0x10), &count) == InvalidParameter);
        Require(sceFontGraphicsSequenceGetAgcCommandsForSubmit(seq, &out, reinterpret_cast<std::uint32_t*>(0x10)) == InvalidParameter);
        Require(sceFontGraphicsSequenceGetAgcCommandsForSubmit(nullptr, reinterpret_cast<void**>(0x10), nullptr) == InvalidParameter);
        Require(errno == 71);
        Require(sceFontGraphicsSequenceGetAgcCommandsForSubmit(seq, &out, &count) == 0);
        Require(out == firstData && count == 0x20);
        Require(g_errorCount == before);
    }
}

}

int main() {
    sceFontSetGraphicsErrorCallback(RecordError);
    AgcSelect();
    AgcSurfaceInit();
    AgcDrawupImage();
    AgcDrawupPattern();
    AgcDrawupGuestPointers();
    AgcSequences();
    sceFontSetGraphicsErrorCallback(nullptr);
}
