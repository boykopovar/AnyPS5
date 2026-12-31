#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/FontRangesAbi.hpp"

#include <array>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace {

using NKWebKit::WebCoreAbi::ExternalResourceDownloadPolicy;
using NKWebKit::WebCoreAbi::FontAccessor;
using NKWebKit::WebCoreAbi::FontRange;
using NKWebKit::WebCoreAbi::FontRanges;

struct FakeFontAccessor {
    FontAccessor base;
    const WebCore::Font* result;
    ExternalResourceDownloadPolicy lastPolicy;
    int callCount;
};

void Require(bool condition) {
    if (!condition) std::abort();
}

template<typename Exception, typename Function>
bool Throws(Function function) {
    try {
        function();
    } catch (const Exception&) {
        return true;
    }
    return false;
}

const WebCore::Font* APS5_VABI FakeFont(const FontAccessor* accessor, ExternalResourceDownloadPolicy policy) {
    auto* fake = reinterpret_cast<FakeFontAccessor*>(const_cast<FontAccessor*>(accessor));
    fake->lastPolicy = policy;
    ++fake->callCount;
    return fake->result;
}

}

int main() {
    const void* const fakeVtable[] = {nullptr, nullptr, reinterpret_cast<const void*>(&FakeFont), nullptr};
    const auto* firstFont = reinterpret_cast<const WebCore::Font*>(0x12340);
    const auto* secondFont = reinterpret_cast<const WebCore::Font*>(0x56780);

    FakeFontAccessor inlineAccessor{{fakeVtable}, firstFont, ExternalResourceDownloadPolicy::Allow, 0};
    FontRanges inlineRanges{};
    FontRange inlineRange{0, 0x7fffffff, &inlineAccessor.base};
    std::memcpy(inlineRanges.inlineStorage, &inlineRange, sizeof(inlineRange));
    inlineRanges.buffer = reinterpret_cast<FontRange*>(inlineRanges.inlineStorage);
    inlineRanges.capacity = 1;
    inlineRanges.size = 1;
    Require(_ZNK7WebCore10FontRanges17fontForFirstRangeEv(&inlineRanges) == firstFont);
    Require(inlineAccessor.callCount == 1);
    Require(inlineAccessor.lastPolicy == ExternalResourceDownloadPolicy::Forbid);

    FakeFontAccessor firstHeapAccessor{{fakeVtable}, firstFont, ExternalResourceDownloadPolicy::Allow, 0};
    FakeFontAccessor secondHeapAccessor{{fakeVtable}, secondFont, ExternalResourceDownloadPolicy::Allow, 0};
    std::array<FontRange, 2> heapBuffer{
        FontRange{0x0000, 0x00ff, &firstHeapAccessor.base},
        FontRange{0x0100, 0x01ff, &secondHeapAccessor.base},
    };
    FontRanges heapRanges{};
    heapRanges.buffer = heapBuffer.data();
    heapRanges.capacity = static_cast<std::uint32_t>(heapBuffer.size());
    heapRanges.size = static_cast<std::uint32_t>(heapBuffer.size());
    Require(_ZNK7WebCore10FontRanges17fontForFirstRangeEv(&heapRanges) == firstFont);
    Require(firstHeapAccessor.callCount == 1);
    Require(firstHeapAccessor.lastPolicy == ExternalResourceDownloadPolicy::Forbid);
    Require(secondHeapAccessor.callCount == 0);

    Require(Throws<std::invalid_argument>([&] { (void)_ZNK7WebCore10FontRanges17fontForFirstRangeEv(nullptr); }));

    FontRanges emptyRanges{};
    emptyRanges.buffer = heapBuffer.data();
    emptyRanges.capacity = 2;
    emptyRanges.size = 0;
    Require(Throws<std::out_of_range>([&] { (void)_ZNK7WebCore10FontRanges17fontForFirstRangeEv(&emptyRanges); }));

    FontRanges nullBufferRanges{};
    nullBufferRanges.buffer = nullptr;
    nullBufferRanges.capacity = 0;
    nullBufferRanges.size = 1;
    Require(Throws<std::out_of_range>([&] { (void)_ZNK7WebCore10FontRanges17fontForFirstRangeEv(&nullBufferRanges); }));

    FontRange nullAccessorRange{0, 0x7fffffff, nullptr};
    FontRanges nullAccessorRanges{&nullAccessorRange, 1, 1, {}};
    Require(Throws<std::invalid_argument>([&] { (void)_ZNK7WebCore10FontRanges17fontForFirstRangeEv(&nullAccessorRanges); }));

    FontAccessor nullVtableAccessor{nullptr};
    FontRange nullVtableRange{0, 0x7fffffff, &nullVtableAccessor};
    FontRanges nullVtableRanges{&nullVtableRange, 1, 1, {}};
    Require(Throws<std::invalid_argument>([&] { (void)_ZNK7WebCore10FontRanges17fontForFirstRangeEv(&nullVtableRanges); }));

    const void* const nullSlotVtable[] = {nullptr, nullptr, nullptr, nullptr};
    FontAccessor nullSlotAccessor{nullSlotVtable};
    FontRange nullSlotRange{0, 0x7fffffff, &nullSlotAccessor};
    FontRanges nullSlotRanges{&nullSlotRange, 1, 1, {}};
    Require(Throws<std::invalid_argument>([&] { (void)_ZNK7WebCore10FontRanges17fontForFirstRangeEv(&nullSlotRanges); }));

    FakeFontAccessor nullFontAccessor{{fakeVtable}, nullptr, ExternalResourceDownloadPolicy::Allow, 0};
    FontRange nullFontRange{0, 0x7fffffff, &nullFontAccessor.base};
    FontRanges nullFontRanges{&nullFontRange, 1, 1, {}};
    Require(Throws<std::runtime_error>([&] { (void)_ZNK7WebCore10FontRanges17fontForFirstRangeEv(&nullFontRanges); }));
    Require(nullFontAccessor.callCount == 1);
    Require(nullFontAccessor.lastPolicy == ExternalResourceDownloadPolicy::Forbid);

    return 0;
}
