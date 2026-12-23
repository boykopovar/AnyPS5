#include "prx/libSceNgs2.native/tests/Ngs2Test.hpp"
#include "Ngs2Test.hpp"
#include "prx/libc/include/General.hpp"

#include <cstdint>
#include <cstring>
#include <cmath>
#include <limits>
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

static constexpr float SoundSpeed = 343.0f;

static void TestLayouts() {
    Require(sizeof(Ngs2GeomVector) == 12);
    Require(sizeof(Ngs2GeomCone) == 16);
    Require(sizeof(Ngs2GeomRolloff) == 16);
    Require(sizeof(Ngs2GeomListenerParam) == 60);
    Require(sizeof(Ngs2GeomListenerWork) == 96);
    Require(sizeof(Ngs2GeomSourceParam) == 108);
    Require(sizeof(Ngs2GeomA3dAttribute) == 32);
    Require(sizeof(Ngs2GeomAttribute) == 308);
}

static void TestResetListenerParam() {
    Ngs2GeomListenerParam param;
    std::memset(&param, 0x5a, sizeof(param));
    Require(sceNgs2GeomResetListenerParam(&param) == SCE_NGS2_OK);
    Require(param.position.x == 0.0f && param.position.y == 0.0f && param.position.z == 0.0f);
    Require(param.velocity.x == 0.0f && param.velocity.y == 0.0f && param.velocity.z == 0.0f);
    Require(param.orient_front.x == 0.0f && param.orient_front.y == 0.0f && param.orient_front.z == -1.0f);
    Require(param.orient_up.x == 0.0f && param.orient_up.y == 1.0f && param.orient_up.z == 0.0f);
    Require(param.sound_speed == 340.29f);
    Require(param.reserved[0] == 0x5a5a5a5au && param.reserved[1] == 0x5a5a5a5au);
    Require(sceNgs2GeomResetListenerParam(nullptr) == SCE_NGS2_ERROR_INVALID_OUT_ADDRESS);
}

static std::uint8_t* MapGuestPages(std::size_t count) {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    auto* pages = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, count * info.dwPageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr);
#else
    const auto page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    void* mapping = mmap(nullptr, count * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapping != MAP_FAILED);
    auto* pages = static_cast<std::uint8_t*>(mapping);
#endif
    return pages;
}

static std::size_t GuestPageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    return static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#endif
}

static void ProtectGuestPage(std::uint8_t* page, bool readable) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(page, GuestPageSize(), readable ? PAGE_READONLY : PAGE_NOACCESS, &previous) != 0);
#else
    Require(mprotect(page, GuestPageSize(), readable ? PROT_READ : PROT_NONE) == 0);
#endif
}

static void UnmapGuestPages(std::uint8_t* pages, std::size_t count) {
#ifdef _WIN32
    (void)count;
    Require(VirtualFree(pages, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(pages, count * GuestPageSize()) == 0);
#endif
}

static void RequireGeomResetFault(void (*reset)(void*), void* pointer) {
    bool faulted = false;
    try {
        reset(pointer);
    } catch (const GuestFaultError&) {
        faulted = true;
    }
    Require(faulted);
}

static void ResetListenerParam(void* pointer) {
    sceNgs2GeomResetListenerParam(static_cast<Ngs2GeomListenerParam*>(pointer));
}

static void ResetSourceParam(void* pointer) {
    sceNgs2GeomResetSourceParam(static_cast<Ngs2GeomSourceParam*>(pointer));
}

template<typename TParam>
constexpr std::size_t AlignedHalf = sizeof(TParam) / 2 / alignof(TParam) * alignof(TParam);

static void TestResetGuestPointers() {
    const auto page = GuestPageSize();
    RequireGeomResetFault(ResetListenerParam, reinterpret_cast<void*>(static_cast<std::uintptr_t>(0x10)));
    RequireGeomResetFault(ResetSourceParam, reinterpret_cast<void*>(static_cast<std::uintptr_t>(0x10)));

    auto* readOnly = MapGuestPages(1);
    std::memset(readOnly, 0x5a, page);
    ProtectGuestPage(readOnly, true);
    RequireGeomResetFault(ResetListenerParam, readOnly);
    RequireGeomResetFault(ResetSourceParam, readOnly);
    for (std::size_t index = 0; index < sizeof(Ngs2GeomSourceParam); index++) Require(readOnly[index] == 0x5a);
    UnmapGuestPages(readOnly, 1);

    auto* listenerPages = MapGuestPages(2);
    ProtectGuestPage(listenerPages + page, false);
    auto* listener = listenerPages + page - sizeof(Ngs2GeomListenerParam) / 2;
    std::memset(listenerPages, 0x5a, page);
    RequireGeomResetFault(ResetListenerParam, listener);
    UnmapGuestPages(listenerPages, 2);

    auto* sourcePages = MapGuestPages(2);
    ProtectGuestPage(sourcePages + page, false);
    auto* source = sourcePages + page - sizeof(Ngs2GeomSourceParam) / 2;
    std::memset(sourcePages, 0x5a, page);
    RequireGeomResetFault(ResetSourceParam, source);
    UnmapGuestPages(sourcePages, 2);

    auto* writableListenerPages = MapGuestPages(2);
    auto* writableListener = reinterpret_cast<Ngs2GeomListenerParam*>(writableListenerPages + page - AlignedHalf<Ngs2GeomListenerParam>);
    std::memset(writableListener, 0x5a, sizeof(*writableListener));
    Require(sceNgs2GeomResetListenerParam(writableListener) == SCE_NGS2_OK);
    Require(writableListener->position.x == 0.0f && writableListener->orient_front.z == -1.0f && writableListener->sound_speed == 340.29f);
    Require(writableListener->reserved[0] == 0x5a5a5a5au && writableListener->reserved[1] == 0x5a5a5a5au);
    UnmapGuestPages(writableListenerPages, 2);

    auto* writableSourcePages = MapGuestPages(2);
    auto* writableSource = reinterpret_cast<Ngs2GeomSourceParam*>(writableSourcePages + page - AlignedHalf<Ngs2GeomSourceParam>);
    std::memset(writableSource, 0x5a, sizeof(*writableSource));
    Require(sceNgs2GeomResetSourceParam(writableSource) == SCE_NGS2_OK);
    Require(writableSource->position.x == 0.0f && writableSource->cone.inner_angle == 30.0f && writableSource->matrix_format == 8u);
    Require(writableSource->reserved[0] == 0x5a5a5a5au && writableSource->reserved[1] == 0x5a5a5a5au);
    UnmapGuestPages(writableSourcePages, 2);
}

static void TestResetSourceParam() {
    Ngs2GeomSourceParam param;
    std::memset(&param, 0x5a, sizeof(param));
    Require(sceNgs2GeomResetSourceParam(&param) == SCE_NGS2_OK);
    Require(param.position.x == 0.0f && param.position.y == 0.0f && param.position.z == 0.0f);
    Require(param.velocity.x == 0.0f && param.velocity.y == 0.0f && param.velocity.z == 0.0f);
    Require(param.direction.x == 0.0f && param.direction.y == 0.0f && param.direction.z == 0.0f);
    Require(param.cone.inner_level == 1.0f && param.cone.inner_angle == 30.0f);
    Require(param.cone.outer_level == 0.2f && param.cone.outer_angle == 60.0f);
    Require(param.rolloff.model == 5u);
    Require(param.rolloff.max_distance == 100.0f);
    Require(param.rolloff.rolloff_factor == 1.0f);
    Require(param.rolloff.reference_distance == 1.0f);
    Require(param.doppler_factor == 1.0f && param.fbw_level == 1.0f && param.lfe_level == 0.0f);
    Require(param.max_level == 1.0f && param.min_level == 0.0f && param.radius == 1.0f);
    Require(param.num_speakers == 7u && param.matrix_format == 8u);
    Require(param.reserved[0] == 0x5a5a5a5au && param.reserved[1] == 0x5a5a5a5au);
    Require(sceNgs2GeomResetSourceParam(nullptr) == SCE_NGS2_ERROR_INVALID_OUT_ADDRESS);
}

static Ngs2GeomListenerParam Listener() {
    Ngs2GeomListenerParam param{};
    Require(sceNgs2GeomResetListenerParam(&param) == SCE_NGS2_OK);
    param.orient_front.z = 1.0f;
    param.sound_speed = SoundSpeed;
    return param;
}

static void RequireMatrix(const Ngs2GeomListenerWork& work, const float (&expected)[4][4]) {
    for (std::size_t row = 0; row < 4; row++) {
        for (std::size_t column = 0; column < 4; column++) Require(std::abs(work.matrix[row][column] - expected[row][column]) < 0.00001f);
    }
}

static void TestListenerTransform() {
    auto param = Listener();
    param.velocity = {2.0f, -3.0f, 4.0f};
    param.sound_speed = 1500.0f;
    Ngs2GeomListenerWork work;
    std::memset(&work, 0x5a, sizeof(work));
    Require(sceNgs2GeomCalcListener(&param, &work, 0) == SCE_NGS2_OK);
    RequireMatrix(work, {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}});
    Require(work.velocity.x == 2.0f && work.velocity.y == -3.0f && work.velocity.z == 4.0f);
    Require(work.sound_speed == 1500.0f && work.coordinate == 0);
    Require(work.reserved[0] == 0 && work.reserved[1] == 0 && work.reserved[2] == 0);

    param.position = {3.0f, 4.0f, 5.0f};
    Require(sceNgs2GeomCalcListener(&param, &work, 0) == SCE_NGS2_OK);
    RequireMatrix(work, {{1, 0, 0, -3}, {0, 1, 0, -4}, {0, 0, 1, -5}, {0, 0, 0, 1}});

    param.orient_front = {2.0f, 0.0f, 0.0f};
    param.orient_up = {1.0f, 3.0f, 0.0f};
    Require(sceNgs2GeomCalcListener(&param, &work, 0) == SCE_NGS2_OK);
    RequireMatrix(work, {{0, 0, -1, 5}, {0, 1, 0, -4}, {1, 0, 0, -3}, {0, 0, 0, 1}});

    param.orient_front = {0.0f, 0.0f, -2.0f};
    param.orient_up = {0.0f, 3.0f, 0.0f};
    Require(sceNgs2GeomCalcListener(&param, &work, 1) == SCE_NGS2_OK);
    RequireMatrix(work, {{1, 0, 0, -3}, {0, 1, 0, -4}, {0, 0, -1, 5}, {0, 0, 0, 1}});
    Require(work.coordinate == 1);

    param.orient_front = {0.0f, 0.0f, std::numeric_limits<float>::max()};
    param.orient_up = {0.0f, std::numeric_limits<float>::min(), 0.0f};
    Require(sceNgs2GeomCalcListener(&param, &work, 0) == SCE_NGS2_OK);
    RequireMatrix(work, {{1, 0, 0, -3}, {0, 1, 0, -4}, {0, 0, 1, -5}, {0, 0, 0, 1}});
}

static void RejectListener(const Ngs2GeomListenerParam* param, std::uint32_t flags) {
    Ngs2GeomListenerWork work;
    std::memset(&work, 0x5a, sizeof(work));
    unsigned char before[sizeof(work)];
    std::memcpy(before, &work, sizeof(work));
    bool rejected = false;
    try {
        sceNgs2GeomCalcListener(param, &work, flags);

    } catch (const std::exception&) {
        rejected = true;
    }
    Require(rejected);
    Require(std::memcmp(before, &work, sizeof(work)) == 0);
}

static void TestInvalidListener() {
    auto param = Listener();
    Require(sceNgs2GeomCalcListener(&param, nullptr, 0) == SCE_NGS2_ERROR_INVALID_OUT_ADDRESS);
    Ngs2GeomListenerWork work;
    std::memset(&work, 0x5a, sizeof(work));
    unsigned char before[sizeof(work)];
    std::memcpy(before, &work, sizeof(work));
    Require(sceNgs2GeomCalcListener(nullptr, &work, 0) == static_cast<int>(0x804A8461));
    Require(sceNgs2GeomCalcListener(nullptr, &work, 2) == static_cast<int>(0x804A8461));
    Require(sceNgs2GeomCalcListener(nullptr, nullptr, 0) == static_cast<int>(0x804A8461));
    Require(sceNgs2GeomCalcListener(&param, &work, 2) == static_cast<int>(0x804A8463));
    Require(sceNgs2GeomCalcListener(&param, &work, 0x80000000u) == static_cast<int>(0x804A8463));
    Require(sceNgs2GeomCalcListener(&param, &work, 0xffffffffu) == static_cast<int>(0x804A8463));
    Require(sceNgs2GeomCalcListener(&param, nullptr, 2) == static_cast<int>(0x804A8010));
    Require(std::memcmp(before, &work, sizeof(work)) == 0);
    for (const float value : {0.0f, -1.0f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
        param.sound_speed = value;
        RejectListener(&param, 0);
    }
    param = Listener();
    param.orient_front = {};
    RejectListener(&param, 0);
    param = Listener();
    param.orient_up = {};
    RejectListener(&param, 0);
    param = Listener();
    param.orient_up = param.orient_front;
    Ngs2GeomListenerWork parallelWork{};
    Require(sceNgs2GeomCalcListener(&param, &parallelWork, 0) == SCE_NGS2_OK);
    RequireMatrix(parallelWork, {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}});
    param = Listener();
    param.position.x = std::numeric_limits<float>::infinity();
    RejectListener(&param, 0);
    param = Listener();
    param.velocity.z = std::numeric_limits<float>::quiet_NaN();
    RejectListener(&param, 0);
    param = Listener();
    param.orient_front.y = std::numeric_limits<float>::quiet_NaN();
    RejectListener(&param, 0);
}

static void TestGeomApply() {
    Ngs2GeomListenerWork listener{};
    for (std::size_t row = 0; row < 4; row++) {
        for (std::size_t column = 0; column < 4; column++) listener.matrix[row][column] = row == column ? 1.0f : 0.0f;
    }

    Ngs2GeomSourceParam source;
    Require(sceNgs2GeomResetSourceParam(&source) == SCE_NGS2_OK);
    source.position = {1.0f, 2.0f, 3.0f};
    source.min_level = -0.25f;
    source.max_level = 0.5f;
    source.matrix_format = 3;

    Ngs2GeomAttribute attribute;
    std::memset(&attribute, 0x5a, sizeof(attribute));
    Require(sceNgs2GeomApply(&listener, &source, &attribute, 0) == SCE_NGS2_OK);
    Require(attribute.pitch_ratio == 1.0f);
    Require(attribute.a3d_attrib.position.x == 1.0f && attribute.a3d_attrib.position.y == 2.0f && attribute.a3d_attrib.position.z == 3.0f);
    Require(attribute.a3d_attrib.volume == 0.5f);
    Require(attribute.level[0] == 0.5f);
    Require(attribute.level[1] == 0.0f);
    Require(attribute.level[9] == 0.5f);
    Require(attribute.level[18] == 0.5f);
    Require(attribute.level[24] == 0.0f);
    Require(attribute.level[63] == 0.0f);

    Require(sceNgs2GeomApply(&listener, &source, nullptr, 0) == SCE_NGS2_ERROR_INVALID_OUT_ADDRESS);

    source.matrix_format = 0;
    std::memset(&attribute, 0x5a, sizeof(attribute));
    Require(sceNgs2GeomApply(&listener, &source, &attribute, 0) == SCE_NGS2_OK);
    Require(attribute.level[0] == 0.5f);
    Require(attribute.level[9] == 0.5f);
    Require(attribute.level[16] == 0.0f);
}

int main() {
    TestLayouts();
    TestResetListenerParam();
    TestResetSourceParam();
    TestResetGuestPointers();
    TestListenerTransform();
    TestInvalidListener();
    TestGeomApply();
    return 0;
}
