#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "tests/GuardedBuffer.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "WebCore::TextureMapperFPSCounter check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

using NKWebKit::TextureMapperAbi::TextureMapperFPSCounter;

static TextureMapperFPSCounter Filled() {
    return {true, 99.0, 98.0, 7, 8};
}

static double Parse(const char* text, bool& ok) {
    const NKWebKit::WtfAbi::String string = _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text), static_cast<unsigned>(std::strlen(text)));
    ok = false;
    return _ZNK3WTF6String8toDoubleEPb(&string, &ok);
}

static void RequireHidden(const TextureMapperFPSCounter& counter, double interval) {
    Require(!counter.isShowingFPS);
    Require(counter.fpsInterval == interval || (std::isnan(counter.fpsInterval) && std::isnan(interval)));
    Require(counter.fpsTimestamp == 0);
    Require(counter.lastFPS == 0 && counter.frameCount == 0);
}

static void RequireShown(const TextureMapperFPSCounter& counter, double interval, double before) {
    const double after = _ZN3WTF13MonotonicTime3nowEv().m_value;
    Require(counter.isShowingFPS);
    Require(counter.fpsInterval == interval);
    Require(counter.fpsTimestamp >= before && counter.fpsTimestamp <= after);
    Require(counter.lastFPS == 0 && counter.frameCount == 0);
}

static void Construct(bool complete, TextureMapperFPSCounter& counter) {
    if (complete) _ZN7WebCore23TextureMapperFPSCounterC1Ev(&counter);
    else _ZN7WebCore23TextureMapperFPSCounterC2Ev(&counter);
}

int main() {
    for (bool complete : {true, false}) {
        Require(unsetenv_nid_postfix("WEBKIT_SHOW_FPS") == 0);
        TextureMapperFPSCounter counter = Filled();
        Construct(complete, counter);
        RequireHidden(counter, 0);

        for (const char* text : {"0.5", "2", "-1", "1e-3"}) {
            Require(setenv_nid_postfix("WEBKIT_SHOW_FPS", text, 1) == 0);
            bool ok = false;
            const double expected = Parse(text, ok);
            Require(ok);
            const double before = _ZN3WTF13MonotonicTime3nowEv().m_value;
            counter = Filled();
            Construct(complete, counter);
            RequireShown(counter, expected, before);
        }

        for (const char* text : {"0", "-0", "", "abc", "1.5x"}) {
            Require(setenv_nid_postfix("WEBKIT_SHOW_FPS", text, 1) == 0);
            bool ok = false;
            const double expected = Parse(text, ok);
            counter = Filled();
            Construct(complete, counter);
            if (ok) Require(expected == 0);
            RequireHidden(counter, expected);
        }
    }
    Require(unsetenv_nid_postfix("WEBKIT_SHOW_FPS") == 0);

    bool threw = false;
    try {
        _ZN7WebCore23TextureMapperFPSCounterC1Ev(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    static const char* names[] = {
        "_ZN7WebCore23TextureMapperFPSCounterC1Ev",
        "_ZN7WebCore23TextureMapperFPSCounterC2Ev"};
    using Construct = void (APS5_VABI *)(TextureMapperFPSCounter*);
    const Construct constructFns[] = {&_ZN7WebCore23TextureMapperFPSCounterC1Ev, &_ZN7WebCore23TextureMapperFPSCounterC2Ev};
    auto* unmapped = reinterpret_cast<TextureMapperFPSCounter*>(std::uintptr_t{0x10});
    for (std::size_t index = 0; index < 2; ++index) {
        const auto construct = constructFns[index];
        bool faulted = false;
        try {
            construct(unmapped);
        } catch (const GuestFaultError& error) {
            faulted = std::string(error.what()).find(names[index]) != std::string::npos;
        }
        Require(faulted);

        GuardedBuffer readOnly;
        auto* readOnlyCounter = readOnly.Front<TextureMapperFPSCounter>();
        unsigned char before[sizeof(TextureMapperFPSCounter)];
        std::memcpy(before, readOnlyCounter, sizeof(before));
        readOnly.ReadOnly();
        faulted = false;
        try {
            construct(readOnlyCounter);
        } catch (const GuestFaultError& error) {
            faulted = std::string(error.what()).find(names[index]) != std::string::npos;
        }
        Require(faulted);
        Require(std::memcmp(before, readOnlyCounter, sizeof(before)) == 0);

        GuardedBuffer straddling;
        auto* straddlingCounter = reinterpret_cast<TextureMapperFPSCounter*>(straddling.Front<unsigned char>() + 4096 - 4);
        alignas(TextureMapperFPSCounter) unsigned char seed[sizeof(TextureMapperFPSCounter)];
        std::memset(seed, 0x5a, sizeof(seed));
        std::memcpy(straddlingCounter, seed, 4);
        faulted = false;
        try {
            construct(straddlingCounter);
        } catch (const GuestFaultError& error) {
            faulted = std::string(error.what()).find(names[index]) != std::string::npos;
        }
        Require(faulted);
        Require(std::memcmp(straddlingCounter, seed, 4) == 0);

        GuardedBuffer valid;
        auto* validCounter = valid.Front<TextureMapperFPSCounter>();
        construct(validCounter);
        Require(!validCounter->isShowingFPS);
    }

    std::puts("libSceNKWebKit WebCore::TextureMapperFPSCounter passed");
    return 0;
}
