#include "prx/libSceNKWebKit/include/FastAllocatedExports.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <stdexcept>

namespace {

using NKWebKit::MediaAbi::MediaTime;
using NKWebKit::MediaAbi::MediaTimeRange;
using NKWebKit::MediaAbi::NotNull;

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "Fast allocated operator check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

bool IsDefault(const MediaTime& time) {
    return time.m_timeValue == 0 && time.m_timeScale == MediaTime::DefaultTimeScale && time.m_timeFlags == MediaTime::Valid;
}

void Constructors() {
    for (auto construct : {_ZN3WTF14MediaTimeRangeC1Ev, _ZN3WTF14MediaTimeRangeC2Ev}) {
        MediaTimeRange range{MediaTime(-7, 3, 0x3e), MediaTime(9, 11, 0)};
        construct(&range);
        Require(IsDefault(range.start));
        Require(IsDefault(range.end));
        void* storage = _ZN3WTF14MediaTimeRangenwEm(sizeof(MediaTimeRange));
        Require(storage != nullptr);
        std::memset(storage, 0x5a, sizeof(MediaTimeRange));
        construct(static_cast<MediaTimeRange*>(storage));
        const auto* raw = std::launder(static_cast<MediaTimeRange*>(storage));
        Require(IsDefault(raw->start));
        Require(IsDefault(raw->end));
        _ZN3WTF14MediaTimeRangedlEPv(storage);
        bool threw = false;
        try {
            construct(nullptr);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        Require(threw);
    }
}

void HeapOperators() {
    void* single = _ZN3WTF14MediaTimeRangenwEm(sizeof(MediaTimeRange));
    Require(single != nullptr);
    std::memset(single, 0x5a, sizeof(MediaTimeRange));
    _ZN3WTF14MediaTimeRangedlEPv(single);
    void* array = _ZN3WTF14MediaTimeRangenaEm(3 * sizeof(MediaTimeRange));
    Require(array != nullptr);
    std::memset(array, 0xa5, 3 * sizeof(MediaTimeRange));
    _ZN3WTF14MediaTimeRangedaEPv(array);
    _ZN3WTF14MediaTimeRangedlEPv(nullptr);
    _ZN3WTF14MediaTimeRangedaEPv(nullptr);
}

void PlacementOperators() {
    alignas(16) unsigned char storage[64];
    Require(_ZN3WTF14MediaTimeRangenwEmPv(sizeof(MediaTimeRange), storage) == storage);
    Require(_ZN3WTF14MediaTimeRangenaEmPv(sizeof(storage), storage + 8) == storage + 8);
    Require(_ZN3WTF14MediaTimeRangenwEm10NotNullTagPv(sizeof(MediaTimeRange), NotNull, storage) == storage);
    Require(_ZN9Inspector20InspectorTargetAgentnwEm10NotNullTagPv(48, NotNull, storage) == storage);
    Require(_ZN7WebCore17NowPlayingManagernwEm10NotNullTagPv(1, NotNull, storage + 16) == storage + 16);
    Require(_ZN7WebCore18PrewarmInformationnwEm10NotNullTagPv(0, NotNull, storage) == storage);
    Require(_ZN7WebCore18PrewarmInformationnaEmPv(64, storage) == storage);
    Require(_ZN7WebCore21MediaRecorderProvidernwEm10NotNullTagPv(8, NotNull, storage + 32) == storage + 32);
    Require(_ZN3WTF14MediaTimeRangenwEmPv(16, nullptr) == nullptr);
    Require(_ZN7WebCore18PrewarmInformationnaEmPv(16, nullptr) == nullptr);
}

}

int main() {
    Constructors();
    PlacementOperators();
    HeapOperators();
    return 0;
}
