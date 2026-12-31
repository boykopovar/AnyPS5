#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

using NKWebKit::WebCoreAbi::LegacyDeviceMotionData;
using NKWebKit::WebCoreAbi::LegacyDeviceMotionVector;
using NKWebKit::WebCoreAbi::LegacyDeviceOrientationData;
using NKWebKit::WebCoreAbi::LegacyDeviceRef;
using NKWebKit::WebCoreAbi::LegacyOptionalBool;
using NKWebKit::WebCoreAbi::LegacyOptionalDouble;

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "device motion data check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

template<typename TFunction>
static bool Throws(TFunction&& function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

static LegacyOptionalDouble Some(double value) {
    return {true, value};
}

static LegacyOptionalDouble None(double leftover = 0) {
    return {false, leftover};
}

static bool Is(const LegacyOptionalDouble& optional, double value) {
    return optional.engaged && std::memcmp(&optional.value, &value, sizeof(value)) == 0;
}

static LegacyDeviceMotionVector* Vector(double x) {
    auto* vector = static_cast<LegacyDeviceMotionVector*>(_ZN3WTF10fastMallocEm(sizeof(LegacyDeviceMotionVector)));
    *vector = LegacyDeviceMotionVector{1, Some(x), None(), None()};
    return vector;
}

struct StraddlingSlot {
    unsigned char* pages = nullptr;
    unsigned char* address = nullptr;
};

static std::size_t HostPageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    const long size = sysconf(_SC_PAGESIZE);
    return size > 0 ? static_cast<std::size_t>(size) : 4096;
#endif
}

static StraddlingSlot MapStraddlingSlot(LegacyDeviceMotionVector* value) {
    const std::size_t pageSize = HostPageSize();
    unsigned char* pages = nullptr;
#ifdef _WIN32
    pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    if (pages == nullptr) return {};
    std::memcpy(pages + pageSize - sizeof(value) / 2, &value, sizeof(value));
    DWORD previous = 0;
    if (VirtualProtect(pages + pageSize, pageSize, PAGE_READONLY, &previous) == 0) {
        VirtualFree(pages, 0, MEM_RELEASE);
        return {};
    }
#else
    void* mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mapped == MAP_FAILED) return {};
    pages = static_cast<unsigned char*>(mapped);
    std::memcpy(pages + pageSize - sizeof(value) / 2, &value, sizeof(value));
    if (mprotect(pages + pageSize, pageSize, PROT_READ) != 0) {
        munmap(pages, pageSize * 2);
        return {};
    }
#endif
    return {pages, pages + pageSize - sizeof(value) / 2};
}

static void UnmapStraddlingSlot(StraddlingSlot slot) {
#ifdef _WIN32
    VirtualFree(slot.pages, 0, MEM_RELEASE);
#else
    munmap(slot.pages, HostPageSize() * 2);
#endif
}

static void TestOrientation() {
    constexpr auto create = &_ZN7WebCore21DeviceOrientationData6createEN3WTF8OptionalIdEES3_S3_NS2_IbEE;
    {
        const LegacyOptionalDouble alpha = Some(1.5);
        const LegacyOptionalDouble beta = Some(-0.0);
        const LegacyOptionalDouble gamma = Some(360.25);
        const LegacyOptionalBool absolute{true, true};
        const LegacyDeviceRef<LegacyDeviceOrientationData> data = create(&alpha, &beta, &gamma, &absolute);
        Require(data.ptr != nullptr && data.ptr->refCount == 1);
        Require(Is(data.ptr->alpha, 1.5) && Is(data.ptr->beta, -0.0) && Is(data.ptr->gamma, 360.25));
        Require(data.ptr->absolute.engaged && data.ptr->absolute.value);
        const LegacyDeviceRef<LegacyDeviceOrientationData> other = create(&alpha, &beta, &gamma, &absolute);
        Require(other.ptr != data.ptr);
    }
    {
        const LegacyOptionalDouble alpha = None(7);
        const LegacyOptionalDouble beta = Some(2);
        const LegacyOptionalDouble gamma = None(9);
        const LegacyOptionalBool absolute{false, true};
        const LegacyDeviceRef<LegacyDeviceOrientationData> data = create(&alpha, &beta, &gamma, &absolute);
        Require(!data.ptr->alpha.engaged && data.ptr->alpha.value == 0 && Is(data.ptr->beta, 2) && !data.ptr->gamma.engaged && data.ptr->gamma.value == 0);
        Require(!data.ptr->absolute.engaged && !data.ptr->absolute.value);
    }
    {
        const LegacyOptionalDouble alpha = Some(1);
        const LegacyOptionalDouble beta = None();
        const LegacyOptionalDouble gamma = Some(3);
        const LegacyOptionalBool absolute{true, false};
        const LegacyDeviceRef<LegacyDeviceOrientationData> data = create(&alpha, &beta, &gamma, &absolute);
        Require(Is(data.ptr->alpha, 1) && !data.ptr->beta.engaged && Is(data.ptr->gamma, 3));
        Require(data.ptr->absolute.engaged && !data.ptr->absolute.value);
        ++data.ptr->refCount;
        data.ptr->deref();
        Require(data.ptr->refCount == 1);
    }
    const LegacyOptionalDouble value = Some(1);
    const LegacyOptionalBool flag{true, true};
    Require(Throws([&] { create(nullptr, &value, &value, &flag); }));
    Require(Throws([&] { create(&value, nullptr, &value, &flag); }));
    Require(Throws([&] { create(&value, &value, nullptr, &flag); }));
    Require(Throws([&] { create(&value, &value, &value, nullptr); }));
}

static void TestMotion() {
    constexpr auto create = &_ZN7WebCore16DeviceMotionData6createEON3WTF6RefPtrINS0_12AccelerationENS1_13DumbPtrTraitsIS3_EEEES7_ONS2_INS0_12RotationRateENS4_IS8_EEEENS1_8OptionalIdEE;
    {
        LegacyDeviceMotionVector* acceleration = Vector(1);
        LegacyDeviceMotionVector* gravity = Vector(2);
        LegacyDeviceMotionVector* rotation = Vector(3);
        LegacyDeviceMotionVector* const first = acceleration;
        LegacyDeviceMotionVector* const second = gravity;
        LegacyDeviceMotionVector* const third = rotation;
        ++first->refCount;
        const LegacyOptionalDouble interval = Some(16.5);
        {
            const LegacyDeviceRef<LegacyDeviceMotionData> data = create(&acceleration, &gravity, &rotation, &interval);
            Require(acceleration == nullptr && gravity == nullptr && rotation == nullptr);
            Require(data.ptr->refCount == 1 && data.ptr->acceleration == first && data.ptr->accelerationIncludingGravity == second && data.ptr->rotationRate == third);
            Require(first->refCount == 2 && second->refCount == 1 && third->refCount == 1 && Is(data.ptr->interval, 16.5));
        }
        Require(first->refCount == 1 && Is(first->x, 1));
        first->deref();
    }
    {
        LegacyDeviceMotionVector* none = nullptr;
        LegacyDeviceMotionVector* rotation = Vector(3);
        const LegacyOptionalDouble interval = None(5);
        const LegacyDeviceRef<LegacyDeviceMotionData> data = create(&none, &none, &rotation, &interval);
        Require(data.ptr->acceleration == nullptr && data.ptr->accelerationIncludingGravity == nullptr && data.ptr->rotationRate != nullptr);
        Require(!data.ptr->interval.engaged && data.ptr->interval.value == 0 && rotation == nullptr);
    }
    {
        LegacyDeviceMotionVector* shared = Vector(4);
        LegacyDeviceMotionVector* const kept = shared;
        LegacyDeviceMotionVector* rotation = nullptr;
        const LegacyOptionalDouble interval = Some(1);
        const LegacyDeviceRef<LegacyDeviceMotionData> data = create(&shared, &shared, &rotation, &interval);
        Require(data.ptr->acceleration == kept && data.ptr->accelerationIncludingGravity == nullptr && shared == nullptr);
    }
    LegacyDeviceMotionVector* vector = nullptr;
    const LegacyOptionalDouble interval = Some(1);
    Require(Throws([&] { create(nullptr, &vector, &vector, &interval); }));
    Require(Throws([&] { create(&vector, nullptr, &vector, &interval); }));
    Require(Throws([&] { create(&vector, &vector, nullptr, &interval); }));
    Require(Throws([&] { create(reinterpret_cast<LegacyDeviceMotionVector**>(std::uintptr_t{0x10}), &vector, &vector, &interval); }));
    Require(Throws([&] { create(&vector, reinterpret_cast<LegacyDeviceMotionVector**>(std::uintptr_t{0x10}), &vector, &interval); }));
    Require(Throws([&] { create(&vector, &vector, reinterpret_cast<LegacyDeviceMotionVector**>(std::uintptr_t{0x10}), &interval); }));
    {
        LegacyDeviceMotionVector* vector = Vector(6);
        LegacyDeviceMotionVector* const kept = vector;
        ++kept->refCount;
        LegacyDeviceMotionVector* acceleration = kept;
        LegacyDeviceMotionVector* rotation = nullptr;
        Require(Throws([&] { create(&acceleration, reinterpret_cast<LegacyDeviceMotionVector**>(std::uintptr_t{0x10}), &rotation, &interval); }));
        Require(acceleration == nullptr && kept->refCount == 1);
        kept->deref();
    }
    {
        LegacyDeviceMotionVector* acceleration = reinterpret_cast<LegacyDeviceMotionVector*>(std::uintptr_t{0x10});
        LegacyDeviceMotionVector* rotation = nullptr;
        Require(Throws([&] { create(&acceleration, reinterpret_cast<LegacyDeviceMotionVector**>(std::uintptr_t{0x10}), &rotation, &interval); }));
        Require(acceleration == nullptr);
    }
    {
        LegacyDeviceMotionVector* vector = Vector(7);
        LegacyDeviceMotionVector* const kept = vector;
        ++kept->refCount;
        const StraddlingSlot mapping = MapStraddlingSlot(kept);
        Require(mapping.pages != nullptr);
        auto* slot = reinterpret_cast<LegacyDeviceMotionVector**>(mapping.address);
        LegacyDeviceMotionVector* rotation = nullptr;
        Require(Throws([&] { create(slot, &rotation, &rotation, &interval); }));
        LegacyDeviceMotionVector* after = nullptr;
        std::memcpy(&after, mapping.address, sizeof(after));
        Require(after == kept && kept->refCount == 2);
        UnmapStraddlingSlot(mapping);
        kept->deref();
        kept->deref();
    }
    LegacyDeviceMotionVector* kept = Vector(5);
    LegacyDeviceMotionVector* const original = kept;
    Require(Throws([&] { create(&kept, &vector, &vector, nullptr); }));
    Require(kept == original && kept->refCount == 1);
    kept->deref();
}

void TestMotionDefault() {
    const LegacyDeviceRef<LegacyDeviceMotionData> first = _ZN7WebCore16DeviceMotionData6createEv();
    const LegacyDeviceRef<LegacyDeviceMotionData> second = _ZN7WebCore16DeviceMotionData6createEv();
    Require(first.ptr != nullptr && second.ptr != nullptr && first.ptr != second.ptr);
    Require(first.ptr->refCount == 1);
    Require(first.ptr->acceleration == nullptr);
    Require(first.ptr->accelerationIncludingGravity == nullptr);
    Require(first.ptr->rotationRate == nullptr);
    Require(!first.ptr->interval.engaged && first.ptr->interval.value == 0);
}

int main() {
    TestOrientation();
    TestMotion();
    TestMotionDefault();
    std::puts("libSceNKWebKit device motion data tests passed");
    return 0;
}
