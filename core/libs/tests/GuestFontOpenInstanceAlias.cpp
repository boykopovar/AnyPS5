#include "FontFixture.hpp"
#include "prx/libSceFont/include/Api.hpp"
#include "prx/libSceFont/include/FontDriver.hpp"
#include "prx/libSceFont/include/FontTypes.hpp"
#include "prx/libSceFontFt/include/Api.hpp"
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <thread>
#include <vector>

namespace {

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "font open instance alias check failed at line %d\n", line);
    std::abort();
}
#define Require(value) Check((value), __LINE__)

std::atomic<int> g_allocations{0};

void* APS5_VABI Allocate(void*, std::uint32_t size) {
    g_allocations.fetch_add(1, std::memory_order_relaxed);
    return std::malloc(size);
}

void APS5_VABI Release(void*, void* pointer) {
    if (pointer) g_allocations.fetch_sub(1, std::memory_order_relaxed);
    std::free(pointer);
}

Font::FontCtxHeader* ExternalHeader(FontLibrary library) {
    return static_cast<Font::FontCtxHeader*>(static_cast<Font::FontLibNative*>(library)->external_fonts_ctx);
}

Font::FontCtxEntry* EntryFor(FontLibrary library, FontHandle handle) {
    auto* header = ExternalHeader(library);
    const auto* native = reinterpret_cast<const Font::FontHandleNative*>(handle);
    return static_cast<Font::FontCtxEntry*>(header->base) + native->open_info.ctx_entry_index;
}

Font::FontObj* PrimaryFontObj(FontLibrary library, FontHandle handle) {
    return static_cast<Font::FontObj*>(EntryFor(library, handle)->obj_mode1);
}

struct Session {
    FontMemoryInterface iface{Allocate, Release, nullptr, nullptr, nullptr, nullptr};
    FontMemory memory{};
    FontLibrary library = nullptr;

    Session() {
        Require(sceFontMemoryInit(&memory, nullptr, 0, &iface, nullptr, nullptr, nullptr) == SCE_FONT_OK);
        Require(sceFontCreateLibrary(&memory, sceFontSelectLibraryFt(0), &library) == SCE_FONT_OK);
        Require(sceFontSupportExternalFonts(library, 4, 0x52) == SCE_FONT_OK);
    }

    ~Session() {
        Require(sceFontDestroyLibrary(&library) == SCE_FONT_OK && library == nullptr);
        Require(sceFontMemoryTerm(&memory) == SCE_FONT_OK);
    }
};

void CheckFailedOpenPreservesHandles() {
    g_allocations.store(0);
    {
        Session session;
        const std::vector<unsigned char> fontData = FontFixture::RoundedComponentFont(false);
        FontHandle source = nullptr;
        FontHandle other = nullptr;
        Require(sceFontOpenFontMemory(session.library, fontData.data(), static_cast<std::uint32_t>(fontData.size()), nullptr, &source) == SCE_FONT_OK);
        Require(sceFontOpenFontMemory(session.library, fontData.data(), static_cast<std::uint32_t>(fontData.size()), nullptr, &other) == SCE_FONT_OK);

        FontGlyphMetrics baseline{};
        Require(sceFontGetCharGlyphMetrics(source, 'A', &baseline) == SCE_FONT_OK);

        const auto* otherNative = reinterpret_cast<const Font::FontHandleNative*>(other);
        const Font::FontHandleOpenInfo savedOtherOpenInfo = otherNative->open_info;
        const std::uint16_t savedOtherFlags = otherNative->flags;
        auto* sourceEntry = EntryFor(session.library, source);
        const std::uint32_t savedLockCount = sourceEntry->lock_mode1 & Font::COUNT_MASK;

        auto* header = ExternalHeader(session.library);
        const std::uint32_t savedMax = header->max_entries;
        header->max_entries = 0;
        FontHandle out = source;
        Require(sceFontOpenFontInstance(source, source, &out) == SCE_FONT_ERROR_INVALID_PARAMETER);
        Require(out == nullptr);
        out = other;
        Require(sceFontOpenFontInstance(source, other, &out) == SCE_FONT_ERROR_INVALID_PARAMETER);
        Require(out == nullptr);
        header->max_entries = savedMax;

        Require(reinterpret_cast<const Font::FontHandleNative*>(source)->magic == Font::HANDLE_MAGIC);
        Require(otherNative->magic == Font::HANDLE_MAGIC);
        Require(std::memcmp(&otherNative->open_info, &savedOtherOpenInfo, sizeof(savedOtherOpenInfo)) == 0);
        Require(otherNative->flags == savedOtherFlags);
        Require((sourceEntry->lock_mode1 & Font::COUNT_MASK) == savedLockCount);
        FontGlyphMetrics after{};
        Require(sceFontGetCharGlyphMetrics(source, 'A', &after) == SCE_FONT_OK);
        Require(std::memcmp(&after, &baseline, sizeof(baseline)) == 0);

        auto* obj = PrimaryFontObj(session.library, source);
        const std::uint32_t savedRefcount = obj->refcount;
        obj->refcount = std::numeric_limits<std::uint32_t>::max();
        out = other;
        Require(sceFontOpenFontInstance(source, other, &out) == SCE_FONT_ERROR_FATAL);
        Require(out == nullptr);
        Require(otherNative->magic == Font::HANDLE_MAGIC);
        Require(std::memcmp(&otherNative->open_info, &savedOtherOpenInfo, sizeof(savedOtherOpenInfo)) == 0);
        Require(otherNative->flags == savedOtherFlags);
        Require((sourceEntry->lock_mode1 & Font::COUNT_MASK) == savedLockCount);

        out = source;
        Require(sceFontOpenFontInstance(source, nullptr, &out) == SCE_FONT_ERROR_FATAL);
        Require(out == nullptr);

        out = nullptr;
        Require(sceFontOpenFontInstance(source, source, &out) == SCE_FONT_OK);
        Require(out == source);
        Require(obj->refcount == std::numeric_limits<std::uint32_t>::max());
        Require((sourceEntry->lock_mode1 & Font::COUNT_MASK) == savedLockCount);
        obj->refcount = savedRefcount;

        const std::uint32_t savedLockWord = sourceEntry->lock_mode1;
        sourceEntry->lock_mode1 = (savedLockWord & ~Font::COUNT_MASK) | Font::COUNT_MASK;
        out = nullptr;
        Require(sceFontOpenFontInstance(source, source, &out) == SCE_FONT_OK);
        Require(out == source);
        Require((sourceEntry->lock_mode1 & Font::COUNT_MASK) == Font::COUNT_MASK);
        sourceEntry->lock_mode1 = savedLockWord;

        after = {};
        Require(sceFontGetCharGlyphMetrics(source, 'A', &after) == SCE_FONT_OK);
        Require(std::memcmp(&after, &baseline, sizeof(baseline)) == 0);
        after = {};
        Require(sceFontGetCharGlyphMetrics(other, 'A', &after) == SCE_FONT_OK);
        Require(std::memcmp(&after, &baseline, sizeof(baseline)) == 0);

        Require(sceFontCloseFont(other) == SCE_FONT_OK);
        Require(sceFontCloseFont(source) == SCE_FONT_OK);
    }
    Require(g_allocations.load() == 0);
}

void CheckSelfAliasAndCallerStorage() {
    g_allocations.store(0);
    {
        Session session;
        const std::vector<unsigned char> fontData = FontFixture::RoundedComponentFont(false);
        FontHandle source = nullptr;
        Require(sceFontOpenFontMemory(session.library, fontData.data(), static_cast<std::uint32_t>(fontData.size()), nullptr, &source) == SCE_FONT_OK);
        Require(sceFontSetScalePixel(source, 40.0f, 40.0f) == SCE_FONT_OK);

        auto* obj = PrimaryFontObj(session.library, source);
        const std::uint32_t refBefore = obj->refcount;
        FontGlyphMetrics baseline{};
        Require(sceFontGetCharGlyphMetrics(source, 'A', &baseline) == SCE_FONT_OK);

        FontHandle out = nullptr;
        Require(sceFontOpenFontInstance(source, source, &out) == SCE_FONT_OK);
        Require(out == source);
        Require(obj->refcount == refBefore);
        const auto* sourceEntry = EntryFor(session.library, source);
        Require((sourceEntry->lock_mode1 & Font::COUNT_MASK) == 1u);
        const auto* sourceNative = reinterpret_cast<const Font::FontHandleNative*>(source);
        Require((sourceNative->flags & 0x10u) != 0);
        Require(sourceNative->lock_word == 0u);
        Require(static_cast<const Font::FontLibNative*>(session.library)->list_head == source);
        Require(sceFontOpenFontInstance(source, source, nullptr) == SCE_FONT_OK);
        Require(obj->refcount == refBefore);
        Require((sourceEntry->lock_mode1 & Font::COUNT_MASK) == 1u);

        FontGlyphMetrics after{};
        Require(sceFontGetCharGlyphMetrics(out, 'A', &after) == SCE_FONT_OK);
        Require(std::memcmp(&after, &baseline, sizeof(baseline)) == 0);

        FontHandle second = nullptr;
        Require(sceFontOpenFontMemory(session.library, fontData.data(), static_cast<std::uint32_t>(fontData.size()), nullptr, &second) == SCE_FONT_OK);
        Require(sourceNative->prevFont == second);

        alignas(16) FontHandleOpaque callerStorage{};
        FontHandle callerOut = nullptr;
        Require(sceFontOpenFontInstance(source, &callerStorage, &callerOut) == SCE_FONT_OK);
        Require(callerOut == &callerStorage);
        const auto* callerNative = reinterpret_cast<const Font::FontHandleNative*>(callerOut);
        Require(callerNative->prevFont == nullptr && callerNative->nextFont == nullptr);
        Require((callerNative->flags & 0x10u) == 0);
        after = {};
        Require(sceFontGetCharGlyphMetrics(callerOut, 'A', &after) == SCE_FONT_OK);
        Require(std::memcmp(&after, &baseline, sizeof(baseline)) == 0);

        Require(sceFontCloseFont(callerOut) == SCE_FONT_OK);
        Require(sceFontCloseFont(second) == SCE_FONT_OK);
        Require(sceFontCloseFont(out) == SCE_FONT_OK);
    }
    Require(g_allocations.load() == 0);
}

void CheckSelfAliasConcurrentMetrics() {
    g_allocations.store(0);
    {
        Session session;
        const std::vector<unsigned char> fontData = FontFixture::RoundedComponentFont(false);
        FontHandle source = nullptr;
        Require(sceFontOpenFontMemory(session.library, fontData.data(), static_cast<std::uint32_t>(fontData.size()), nullptr, &source) == SCE_FONT_OK);

        FontGlyphMetrics baseline{};
        Require(sceFontGetCharGlyphMetrics(source, 'A', &baseline) == SCE_FONT_OK);

        std::atomic<bool> done{false};
        std::atomic<int> reads{0};
        std::thread reader([&] {
            while (!done.load(std::memory_order_acquire) || reads.load(std::memory_order_relaxed) < 4) {
                FontGlyphMetrics metrics{};
                Require(sceFontGetCharGlyphMetrics(source, 'A', &metrics) == SCE_FONT_OK);
                Require(std::memcmp(&metrics, &baseline, sizeof(baseline)) == 0);
                reads.fetch_add(1, std::memory_order_release);
            }
        });

        while (reads.load(std::memory_order_acquire) < 1) std::this_thread::yield();
        for (int i = 0; i < 32; ++i) {
            FontHandle out = nullptr;
            Require(sceFontOpenFontInstance(source, source, &out) == SCE_FONT_OK);
            Require(out == source);
        }
        done.store(true, std::memory_order_release);
        reader.join();

        Require(reads.load() >= 4);
        Require(PrimaryFontObj(session.library, source)->refcount == 1u);
        Require(reinterpret_cast<const Font::FontHandleNative*>(source)->lock_word == 0u);
        Require(sceFontCloseFont(source) == SCE_FONT_OK);
    }
    Require(g_allocations.load() == 0);
}

}

int main() {
    CheckFailedOpenPreservesHandles();
    CheckSelfAliasAndCallerStorage();
    CheckSelfAliasConcurrentMetrics();
    std::puts("Font open instance alias tests passed");
    return 0;
}
