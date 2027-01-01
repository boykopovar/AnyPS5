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
#include <ctime>
#include <dlfcn.h>
#include <pthread.h>
#include <thread>
#include <vector>

namespace {

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "font instance close check failed at line %d\n", line);
    std::abort();
}
#define Require(value) Check((value), __LINE__)

bool g_closeDuringNextInstance = false;
thread_local void* t_openingInstance = nullptr;
thread_local bool t_closingSource = false;
FontHandle g_source = nullptr;
std::thread g_closer;
std::atomic<bool> g_closed{false};
std::atomic<bool> g_closerWaiting{false};
int g_closeResult = -1;

void CloseSourceFromAnotherThread() {
    g_closer = std::thread([] {
        t_closingSource = true;
        g_closeResult = sceFontCloseFont(g_source);
        g_closed.store(true);
    });
    while (!g_closed.load() && !g_closerWaiting.load()) std::this_thread::yield();
}

void* APS5_VABI Allocate(void*, std::uint32_t size) {
    void* pointer = std::malloc(size);
    if (g_closeDuringNextInstance) {
        g_closeDuringNextInstance = false;
        t_openingInstance = pointer;
    }
    return pointer;
}

void APS5_VABI Release(void*, void* pointer) {
    std::free(pointer);
}

}

extern "C" int clock_gettime(clockid_t clock, timespec* time) noexcept {
    static const auto actual = reinterpret_cast<decltype(&clock_gettime)>(dlsym(RTLD_NEXT, "clock_gettime"));
    if (t_closingSource) g_closerWaiting.store(true);
    return actual(clock, time);
}

extern "C" int pthread_mutex_unlock(pthread_mutex_t* mutex) noexcept {
    static const auto actual = reinterpret_cast<decltype(&pthread_mutex_unlock)>(dlsym(RTLD_NEXT, "pthread_mutex_unlock"));
    const int result = actual(mutex);
    if (t_openingInstance && reinterpret_cast<const Font::FontHandleNative*>(g_source)->prevFont == t_openingInstance) {
        t_openingInstance = nullptr;
        CloseSourceFromAnotherThread();
    }
    return result;
}

int main() {
    const FontMemoryInterface iface{Allocate, Release, nullptr, nullptr, nullptr, nullptr};
    FontMemory memory{};
    Require(sceFontMemoryInit(&memory, nullptr, 0, &iface, nullptr, nullptr, nullptr) == SCE_FONT_OK);
    FontLibrary library = nullptr;
    Require(sceFontCreateLibrary(&memory, sceFontSelectLibraryFt(0), &library) == SCE_FONT_OK);
    Require(sceFontSupportExternalFonts(library, 1, 0x52) == SCE_FONT_OK);
    const std::vector<unsigned char> fontData = FontFixture::RoundedComponentFont(false);
    Require(sceFontOpenFontMemory(library, fontData.data(), static_cast<std::uint32_t>(fontData.size()), nullptr, &g_source) == SCE_FONT_OK);
    FontGlyphMetrics sourceMetrics{};
    Require(sceFontGetCharGlyphMetrics(g_source, 'A', &sourceMetrics) == SCE_FONT_OK);

    FontHandle instance = nullptr;
    g_closeDuringNextInstance = true;
    Require(sceFontOpenFontInstance(g_source, nullptr, &instance) == SCE_FONT_OK);
    Require(g_closer.joinable());
    g_closer.join();
    Require(g_closeResult == SCE_FONT_OK);

    FontGlyphMetrics instanceMetrics{};
    Require(sceFontGetCharGlyphMetrics(instance, 'A', &instanceMetrics) == SCE_FONT_OK);
    Require(std::memcmp(&instanceMetrics, &sourceMetrics, sizeof(sourceMetrics)) == 0);
    Require(sceFontCloseFont(instance) == SCE_FONT_OK);
    Require(sceFontDestroyLibrary(&library) == SCE_FONT_OK);
    Require(sceFontMemoryTerm(&memory) == SCE_FONT_OK);
}
