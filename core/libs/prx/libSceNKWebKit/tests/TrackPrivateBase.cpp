#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <stdexcept>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#endif

using NKWebKit::WtfAbi::AtomString;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "TrackPrivateBase check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

namespace {

using AtomGetter = AtomString (APS5_VABI *)(const void*);

StringImpl* EmptyImpl() {
    String empty = _ZN3WTF10StringImpl6createEPKhj(nullptr, 0);
    return empty.impl;
}

void TestEmptyAtom(AtomGetter getter) {
    StringImpl* empty = EmptyImpl();
    Require(empty != nullptr);
    Require(empty->length == 0);
    Require((empty->refCount & 1) == 1);
    Require((empty->hashAndFlags & 16) != 0);
    Require((empty->hashAndFlags & 4) != 0);
    const unsigned before = empty->refCount;

    std::array<std::uint8_t, 64> object;
    object.fill(0x3c);
    const auto objectBefore = object;

    alignas(AtomString) unsigned char raw[sizeof(AtomString)];
    std::memset(raw, 0xa5, sizeof(raw));
    auto* first = ::new (raw) AtomString(getter(object.data()));
    Require(first->string.impl == empty);
    Require(empty->refCount == before + 2);
    Require(object == objectBefore);

    alignas(AtomString) unsigned char rawNull[sizeof(AtomString)];
    std::memset(rawNull, 0x5a, sizeof(rawNull));
    auto* second = ::new (rawNull) AtomString(getter(nullptr));
    Require(second->string.impl == empty);
    Require(empty->refCount == before + 4);

    first->~AtomString();
    second->~AtomString();
    Require(empty->refCount == before);
}

void TestStartTimeVariance() {
    const WTF::MediaTime& zero = _ZN3WTF9MediaTime8zeroTimeEv();
    std::array<std::uint8_t, 64> object;
    object.fill(0x3c);
    const auto objectBefore = object;

    alignas(WTF::MediaTime) unsigned char raw[sizeof(WTF::MediaTime)];
    std::memset(raw, 0xa5, sizeof(raw));
    auto* time = ::new (raw) WTF::MediaTime(_ZNK7WebCore16TrackPrivateBase17startTimeVarianceEv(object.data()));
    Require(time != &zero);
    std::int64_t value;
    std::uint32_t scale;
    std::memcpy(&value, raw, sizeof(value));
    std::memcpy(&scale, raw + 8, sizeof(scale));
    Require(value == 0);
    Require(scale == 1);
    Require(raw[12] == WTF::MediaTime::Valid);
    Require(time->m_timeValue == zero.m_timeValue);
    Require(time->m_timeScale == zero.m_timeScale);
    Require(time->m_timeFlags == zero.m_timeFlags);
    Require(object == objectBefore);

    WTF::MediaTime fromNull = _ZNK7WebCore16TrackPrivateBase17startTimeVarianceEv(nullptr);
    Require(fromNull.m_timeValue == 0 && fromNull.m_timeScale == 1 && fromNull.m_timeFlags == WTF::MediaTime::Valid);
}

void TestConstructorNullSelf() {
    bool threw = false;
    try {
        _ZN7WebCore16TrackPrivateBaseC2Ev(nullptr);
    } catch (const std::invalid_argument& e) {
        threw = true;
        Require(std::strcmp(e.what(), "WebCore::TrackPrivateBase::TrackPrivateBase: null object") == 0);
    }
    Require(threw);
}

void TestConstructor() {
    alignas(8) std::array<std::uint8_t, 32> object;
    object.fill(0xa5);
    _ZN7WebCore16TrackPrivateBaseC2Ev(object.data());

    const void* const* vptr;
    std::memcpy(&vptr, object.data(), sizeof(vptr));
    Require(vptr != nullptr);
    Require(vptr[-2] == nullptr);
    Require(vptr[-1] == nullptr);
    for (std::size_t i = 0; i < 8; ++i)
        Require(vptr[i] != nullptr);
    Require(vptr[0] != vptr[1] && vptr[0] != vptr[2] && vptr[1] != vptr[2]);
    for (std::size_t i = 3; i < 6; ++i)
        TestEmptyAtom(reinterpret_cast<AtomGetter>(const_cast<void*>(vptr[i])));
    Require(reinterpret_cast<int (APS5_VABI *)()>(const_cast<void*>(vptr[6]))() == 0);
    const WTF::MediaTime variance = reinterpret_cast<WTF::MediaTime (APS5_VABI *)(const void*)>(const_cast<void*>(vptr[7]))(object.data());
    Require(variance.m_timeValue == 0 && variance.m_timeScale == 1 && variance.m_timeFlags == WTF::MediaTime::Valid);

    std::uint32_t refCount;
    std::memcpy(&refCount, object.data() + 8, sizeof(refCount));
    Require(refCount == 1);
    for (std::size_t i = 12; i < object.size(); ++i)
        Require(object[i] == 0xa5);

    StringImpl* empty = EmptyImpl();
    const unsigned before = empty->refCount;
    {
        AtomString label = reinterpret_cast<AtomGetter>(const_cast<void*>(vptr[4]))(object.data());
        Require(label.string.impl == empty);
        Require(empty->refCount == before + 2);
    }
    Require(empty->refCount == before);

    _ZN7WebCore16TrackPrivateBaseD2Ev();
    std::memcpy(&refCount, object.data() + 8, sizeof(refCount));
    Require(refCount == 1);

    object.fill(0x00);
    _ZN7WebCore16TrackPrivateBaseC2Ev(object.data());
    const void* const* again;
    std::memcpy(&again, object.data(), sizeof(again));
    Require(again == vptr);
    std::memcpy(&refCount, object.data() + 8, sizeof(refCount));
    Require(refCount == 1);
    for (std::size_t i = 12; i < object.size(); ++i)
        Require(object[i] == 0);
}

void TestConstructorUnwritableSelf() {
#ifdef _WIN32
    auto* page = static_cast<unsigned char*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(page != nullptr);
    std::memset(page, 0xa5, 4096);
    DWORD previous = 0;
    Require(VirtualProtect(page, 4096, PAGE_READONLY, &previous) != 0);
#else
    void* mapped = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    Require(mapped != MAP_FAILED);
    auto* page = static_cast<unsigned char*>(mapped);
    std::memset(page, 0xa5, 4096);
    Require(mprotect(page, 4096, PROT_READ) == 0);
#endif
    bool threw = false;
    try {
        _ZN7WebCore16TrackPrivateBaseC2Ev(page);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
#ifdef _WIN32
    Require(VirtualFree(page, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(page, 4096) == 0);
#endif
    Require(threw);
}

void TestDestructors() {
    alignas(8) std::array<std::uint8_t, 32> object;
    object.fill(0xa5);
    _ZN7WebCore16TrackPrivateBaseC2Ev(object.data());

    const void* const* vptr;
    std::memcpy(&vptr, object.data(), sizeof(vptr));
    Require(vptr != nullptr);
    const auto before = object;
    _ZN7WebCore16TrackPrivateBaseD1Ev(object.data());
    Require(object == before);
    reinterpret_cast<void (APS5_VABI *)(void*)>(const_cast<void*>(vptr[0]))(object.data());
    Require(object == before);
    _ZN7WebCore16TrackPrivateBaseD1Ev(nullptr);
    _ZN7WebCore16TrackPrivateBaseD0Ev(nullptr);

    void* direct = _ZN3WTF10fastMallocEm(32);
    Require(direct != nullptr);
    std::memset(direct, 0xa5, 32);
    _ZN7WebCore16TrackPrivateBaseC2Ev(direct);
    _ZN7WebCore16TrackPrivateBaseD0Ev(direct);

    void* throughVtable = _ZN3WTF10fastMallocEm(32);
    Require(throughVtable != nullptr);
    std::memset(throughVtable, 0xa5, 32);
    _ZN7WebCore16TrackPrivateBaseC2Ev(throughVtable);
    std::memcpy(&vptr, throughVtable, sizeof(vptr));
    reinterpret_cast<void (APS5_VABI *)(void*)>(const_cast<void*>(vptr[1]))(throughVtable);
}

}

int main() {
    TestConstructorNullSelf();
    TestConstructorUnwritableSelf();
    TestConstructor();
    TestDestructors();
    TestEmptyAtom(_ZNK7WebCore16TrackPrivateBase2idEv);
    TestEmptyAtom(_ZNK7WebCore16TrackPrivateBase5labelEv);
    TestEmptyAtom(_ZNK7WebCore16TrackPrivateBase8languageEv);
    TestStartTimeVariance();
    return 0;
}
