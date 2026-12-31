#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libc/include/Api.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "WTF time dump check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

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

struct TestStream {
    void* const* vtable;
    std::string* log;
    char tag;
    TestStream* target;
};

static void APS5_VABI Destroy(TestStream*) {
    std::abort();
}

static bool IsNanText(const char* text) {
    while (*text) {
        if ((*text == 'n' || *text == 'N') && (text[1] == 'a' || text[1] == 'A') && (text[2] == 'n' || text[2] == 'N')) {
            return true;
        }
        ++text;
    }
    return false;
}

static void APS5_VABI Vprintf(TestStream* self, const char* format, VaList* arguments) {
    char buffer[128];
    Require(vsnprintf_nid_postfix(buffer, sizeof(buffer), format, arguments) >= 0);
    *self->log += '[';
    *self->log += self->tag;
    *self->log += ':';
    if (!std::strcmp(format, "%lf") && IsNanText(buffer)) {
        *self->log += "<nan>";
    } else {
        *self->log += buffer;
    }
    *self->log += ']';
}

static void APS5_VABI Flush(TestStream*) {
    std::abort();
}

static void APS5_VABI ThrowingEnd(TestStream* self) {
    *self->log += self->tag;
    *self->log += '!';
    throw std::invalid_argument("end failed");
}

static TestStream* APS5_VABI Begin(TestStream* self) {
    *self->log += '<';
    *self->log += self->tag;
    return self->target;
}

static void APS5_VABI End(TestStream* self) {
    *self->log += self->tag;
    *self->log += '>';
}

static void* const testVtable[] = {
    reinterpret_cast<void*>(&Destroy),
    reinterpret_cast<void*>(&Destroy),
    reinterpret_cast<void*>(&Vprintf),
    reinterpret_cast<void*>(&Flush),
    reinterpret_cast<void*>(&Begin),
    reinterpret_cast<void*>(&End),
};

static void* const badBeginVtable[] = {
    reinterpret_cast<void*>(&Destroy),
    reinterpret_cast<void*>(&Destroy),
    reinterpret_cast<void*>(&Vprintf),
    reinterpret_cast<void*>(&Flush),
    reinterpret_cast<void*>(std::uintptr_t{0x10}),
    reinterpret_cast<void*>(&End),
};

static void* const badEndVtable[] = {
    reinterpret_cast<void*>(&Destroy),
    reinterpret_cast<void*>(&Destroy),
    reinterpret_cast<void*>(&Vprintf),
    reinterpret_cast<void*>(&Flush),
    reinterpret_cast<void*>(&Begin),
    reinterpret_cast<void*>(std::uintptr_t{0x10}),
};

static void* const badVprintfVtable[] = {
    reinterpret_cast<void*>(&Destroy),
    reinterpret_cast<void*>(&Destroy),
    reinterpret_cast<void*>(std::uintptr_t{0x10}),
    reinterpret_cast<void*>(&Flush),
    reinterpret_cast<void*>(&Begin),
    reinterpret_cast<void*>(&End),
};

static void* const throwingEndVtable[] = {
    reinterpret_cast<void*>(&Destroy),
    reinterpret_cast<void*>(&Destroy),
    reinterpret_cast<void*>(&Vprintf),
    reinterpret_cast<void*>(&Flush),
    reinterpret_cast<void*>(&Begin),
    reinterpret_cast<void*>(&ThrowingEnd),
};

struct Streams {
    std::string log;
    TestStream inner{testVtable, &log, 'B', nullptr};
    TestStream outer{testVtable, &log, 'A', &inner};

    Streams() {
        inner.target = &inner;
    }

    NKWebKit::WtfDumpAbi::PrintStream* Out() {
        return reinterpret_cast<NKWebKit::WtfDumpAbi::PrintStream*>(&outer);
    }
};

template<typename TFunction>
static bool Throws(TFunction function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

static std::string DumpTime(WTF::ClockType type, double value) {
    Streams streams;
    WTF::TimeWithDynamicClockType time{value, type};
    _ZNK3WTF24TimeWithDynamicClockType4dumpERNS_11PrintStreamE(&time, streams.Out());
    return streams.log;
}

static std::string DumpMedia(const WTF::MediaTime& time) {
    Streams streams;
    _ZNK3WTF9MediaTime4dumpERNS_11PrintStreamE(&time, streams.Out());
    return streams.log;
}

int main() {
    {
        Streams streams;
        WTF::Seconds seconds{1.5};
        _ZNK3WTF7Seconds4dumpERNS_11PrintStreamE(&seconds, streams.Out());
        Require(streams.log == "<A[B:1.500000][B: sec]A>");
    }
    {
        Streams streams;
        WTF::Seconds seconds{-0.25};
        _ZNK3WTF7Seconds4dumpERNS_11PrintStreamE(&seconds, streams.Out());
        Require(streams.log == "<A[B:-0.250000][B: sec]A>");
    }
    {
        Streams streams;
        WTF::WallTime time{1700000000.125};
        _ZNK3WTF8WallTime4dumpERNS_11PrintStreamE(&time, streams.Out());
        Require(streams.log == "<A[B:Wall(][B:1700000000.125000][B: sec)]A>");
    }
    {
        Streams streams;
        WTF::MonotonicTime time{42.0};
        _ZNK3WTF13MonotonicTime4dumpERNS_11PrintStreamE(&time, streams.Out());
        Require(streams.log == "<A[B:Monotonic(][B:42.000000][B: sec)]A>");
    }

    Require(DumpTime(WTF::ClockType::Wall, 2.5) == "<A<B[B:Wall]B>[B:(][B:2.500000][B: sec)]A>");
    Require(DumpTime(WTF::ClockType::Monotonic, 3.0) == "<A<B[B:Monotonic]B>[B:(][B:3.000000][B: sec)]A>");
    Require(DumpTime(WTF::ClockType::Approximate, 0.5) == "<A<B[B:Approximate]B>[B:(][B:0.500000][B: sec)]A>");
    {
        Streams streams;
        WTF::TimeWithDynamicClockType time{1.0, static_cast<WTF::ClockType>(3)};
        Require(Throws([&] { _ZNK3WTF24TimeWithDynamicClockType4dumpERNS_11PrintStreamE(&time, streams.Out()); }));
        Require(streams.log.empty());
    }

    Require(DumpMedia(WTF::MediaTime(3, 2, WTF::MediaTime::Valid)) == "<A[B:{]A><A[B:3][B:/][B:2][B: = ]A><A[B:1.500000][B:}]A>");
    Require(DumpMedia(WTF::MediaTime(-9000000000, 1000, WTF::MediaTime::Valid))
            == "<A[B:{]A><A[B:-9000000000][B:/][B:1000][B: = ]A><A[B:-9000000.000000][B:}]A>");
    {
        WTF::MediaTime time(0, 0, WTF::MediaTime::Valid | WTF::MediaTime::DoubleValue);
        time.m_timeValueAsDouble = 0.25;
        Require(DumpMedia(time) == "<A[B:{]A><A[B:0.250000][B:}]A>");
    }
    Require(DumpMedia(WTF::MediaTime(0, 1, WTF::MediaTime::Valid | WTF::MediaTime::PositiveInfinite))
            == "<A[B:{]A><A[B:0][B:/][B:1][B: = ]A><A[B:inf][B:}]A>");
    Require(DumpMedia(WTF::MediaTime(-1, 1, WTF::MediaTime::Valid | WTF::MediaTime::NegativeInfinite))
            == "<A[B:{]A><A[B:-1][B:/][B:1][B: = ]A><A[B:-inf][B:}]A>");
    {
        const WTF::MediaTime& time = _ZN3WTF9MediaTime14indefiniteTimeEv();
        Require(std::isnan(_ZNK3WTF9MediaTime8toDoubleEv(&time)));
        Require(DumpMedia(time) == "<A[B:{]A><A[B:0][B:/][B:1][B: = ]A><A[B:<nan>][B:}]A>");
    }
    {
        const WTF::MediaTime& time = _ZN3WTF9MediaTime11invalidTimeEv();
        Require(std::isnan(_ZNK3WTF9MediaTime8toDoubleEv(&time)));
        Require(DumpMedia(time) == "<A[B:{]A><A[B:-1][B:/][B:1][B: = ]A><A[B:<nan>][B:}]A>");
    }
    {
        WTF::MediaTime time(0, 0, WTF::MediaTime::Valid | WTF::MediaTime::Indefinite | WTF::MediaTime::DoubleValue);
        time.m_timeValueAsDouble = 12.5;
        Require(std::isnan(_ZNK3WTF9MediaTime8toDoubleEv(&time)));
        Require(DumpMedia(time) == "<A[B:{]A><A[B:<nan>][B:}]A>");
    }
    {
        WTF::MediaTime time(0, 0, WTF::MediaTime::DoubleValue);
        time.m_timeValueAsDouble = 12.5;
        Require(std::isnan(_ZNK3WTF9MediaTime8toDoubleEv(&time)));
        Require(DumpMedia(time) == "<A[B:{]A><A[B:<nan>][B:}]A>");
    }

    {
        Streams streams;
        NKWebKit::HttpAbi::ASCIILiteral literal{"Content-Type"};
        _ZNK3WTF12ASCIILiteral4dumpERNS_11PrintStreamE(&literal, streams.Out());
        Require(streams.log == "<A[B:Content-Type]A>");
    }

    {
        Streams streams;
        WTF::Seconds seconds{1.0};
        WTF::WallTime wall{1.0};
        WTF::MonotonicTime monotonic{1.0};
        WTF::TimeWithDynamicClockType time{1.0, WTF::ClockType::Wall};
        WTF::MediaTime media(1, 1, WTF::MediaTime::Valid);
        NKWebKit::HttpAbi::ASCIILiteral literal{"x"};
        Require(Throws([&] { _ZNK3WTF7Seconds4dumpERNS_11PrintStreamE(nullptr, streams.Out()); }));
        Require(Throws([&] { _ZNK3WTF7Seconds4dumpERNS_11PrintStreamE(&seconds, nullptr); }));
        Require(Throws([&] { _ZNK3WTF8WallTime4dumpERNS_11PrintStreamE(nullptr, streams.Out()); }));
        Require(Throws([&] { _ZNK3WTF8WallTime4dumpERNS_11PrintStreamE(&wall, nullptr); }));
        Require(Throws([&] { _ZNK3WTF13MonotonicTime4dumpERNS_11PrintStreamE(nullptr, streams.Out()); }));
        Require(Throws([&] { _ZNK3WTF13MonotonicTime4dumpERNS_11PrintStreamE(&monotonic, nullptr); }));
        Require(Throws([&] { _ZNK3WTF24TimeWithDynamicClockType4dumpERNS_11PrintStreamE(nullptr, streams.Out()); }));
        Require(Throws([&] { _ZNK3WTF24TimeWithDynamicClockType4dumpERNS_11PrintStreamE(&time, nullptr); }));
        Require(Throws([&] { _ZNK3WTF9MediaTime4dumpERNS_11PrintStreamE(nullptr, streams.Out()); }));
        Require(Throws([&] { _ZNK3WTF9MediaTime4dumpERNS_11PrintStreamE(&media, nullptr); }));
        Require(Throws([&] { _ZNK3WTF12ASCIILiteral4dumpERNS_11PrintStreamE(nullptr, streams.Out()); }));
        Require(Throws([&] { _ZNK3WTF12ASCIILiteral4dumpERNS_11PrintStreamE(&literal, nullptr); }));
        Require(streams.log.empty());
    }

    {
        Streams streams;
        auto* const unmappedStream = reinterpret_cast<NKWebKit::WtfDumpAbi::PrintStream*>(std::uintptr_t{0x10});
        auto* const unmappedSeconds = reinterpret_cast<const WTF::Seconds*>(std::uintptr_t{0x10});
        auto* const unmappedWall = reinterpret_cast<const WTF::WallTime*>(std::uintptr_t{0x10});
        auto* const unmappedMonotonic = reinterpret_cast<const WTF::MonotonicTime*>(std::uintptr_t{0x10});
        auto* const unmappedDynamic = reinterpret_cast<const WTF::TimeWithDynamicClockType*>(std::uintptr_t{0x10});
        auto* const unmappedMedia = reinterpret_cast<const WTF::MediaTime*>(std::uintptr_t{0x10});
        auto* const unmappedLiteral = reinterpret_cast<const NKWebKit::HttpAbi::ASCIILiteral*>(std::uintptr_t{0x10});
        WTF::Seconds seconds{1.0};
        WTF::WallTime wall{1.0};
        WTF::MonotonicTime monotonic{1.0};
        WTF::TimeWithDynamicClockType time{1.0, WTF::ClockType::Wall};
        WTF::MediaTime media(1, 1, WTF::MediaTime::Valid);
        NKWebKit::HttpAbi::ASCIILiteral literal{"x"};
        Require(Throws([&] { _ZNK3WTF7Seconds4dumpERNS_11PrintStreamE(unmappedSeconds, streams.Out()); }));
        Require(Throws([&] { _ZNK3WTF8WallTime4dumpERNS_11PrintStreamE(unmappedWall, streams.Out()); }));
        Require(Throws([&] { _ZNK3WTF13MonotonicTime4dumpERNS_11PrintStreamE(unmappedMonotonic, streams.Out()); }));
        Require(Throws([&] { _ZNK3WTF24TimeWithDynamicClockType4dumpERNS_11PrintStreamE(unmappedDynamic, streams.Out()); }));
        Require(Throws([&] { _ZNK3WTF9MediaTime4dumpERNS_11PrintStreamE(unmappedMedia, streams.Out()); }));
        Require(Throws([&] { _ZNK3WTF12ASCIILiteral4dumpERNS_11PrintStreamE(unmappedLiteral, streams.Out()); }));
        Require(Throws([&] { _ZNK3WTF7Seconds4dumpERNS_11PrintStreamE(&seconds, unmappedStream); }));
        Require(Throws([&] { _ZNK3WTF8WallTime4dumpERNS_11PrintStreamE(&wall, unmappedStream); }));
        Require(Throws([&] { _ZNK3WTF13MonotonicTime4dumpERNS_11PrintStreamE(&monotonic, unmappedStream); }));
        Require(Throws([&] { _ZNK3WTF24TimeWithDynamicClockType4dumpERNS_11PrintStreamE(&time, unmappedStream); }));
        Require(Throws([&] { _ZNK3WTF9MediaTime4dumpERNS_11PrintStreamE(&media, unmappedStream); }));
        Require(Throws([&] { _ZNK3WTF12ASCIILiteral4dumpERNS_11PrintStreamE(&literal, unmappedStream); }));
        Require(streams.log.empty());
    }

    {
        Streams streams;
        WTF::Seconds seconds{1.0};
        TestStream badBegin{badBeginVtable, &streams.log, 'C', &streams.inner};
        TestStream badEnd{badEndVtable, &streams.log, 'C', &streams.inner};
        auto* const beginStream = reinterpret_cast<NKWebKit::WtfDumpAbi::PrintStream*>(&badBegin);
        auto* const endStream = reinterpret_cast<NKWebKit::WtfDumpAbi::PrintStream*>(&badEnd);
        Require(Throws([&] { _ZNK3WTF7Seconds4dumpERNS_11PrintStreamE(&seconds, beginStream); }));
        Require(Throws([&] { _ZNK3WTF7Seconds4dumpERNS_11PrintStreamE(&seconds, endStream); }));
        Require(streams.log.empty());
    }

    {
        std::string log;
        TestStream badInner{badVprintfVtable, &log, 'B', nullptr};
        badInner.target = &badInner;
        TestStream outer{testVtable, &log, 'A', &badInner};
        WTF::Seconds seconds{1.0};
        auto* const stream = reinterpret_cast<NKWebKit::WtfDumpAbi::PrintStream*>(&outer);
        Require(Throws([&] { _ZNK3WTF7Seconds4dumpERNS_11PrintStreamE(&seconds, stream); }));
        Require(log == "<AA>");
    }

    {
        Streams streams;
        NKWebKit::HttpAbi::ASCIILiteral unmapped{reinterpret_cast<const char*>(std::uintptr_t{0x10})};
        Require(Throws([&] { _ZNK3WTF12ASCIILiteral4dumpERNS_11PrintStreamE(&unmapped, streams.Out()); }));
        Require(streams.log == "<AA>");
    }

    {
        Streams streams;
        NKWebKit::HttpAbi::ASCIILiteral nullString{nullptr};
        _ZNK3WTF12ASCIILiteral4dumpERNS_11PrintStreamE(&nullString, streams.Out());
        Require(streams.log == "<A[B:(null)]A>");
    }

    {
        const std::size_t pageSize = HostPageSize();
#ifdef _WIN32
        auto* pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        Require(pages != nullptr);
#else
        void* mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        auto* pages = static_cast<unsigned char*>(mapped);
#endif
        std::memcpy(pages + pageSize - 6, "abcde", 6);
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(pages + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0);
#else
        Require(mprotect(pages + pageSize, pageSize, PROT_NONE) == 0);
#endif
        Streams streams;
        NKWebKit::HttpAbi::ASCIILiteral literal{reinterpret_cast<const char*>(pages + pageSize - 6)};
        _ZNK3WTF12ASCIILiteral4dumpERNS_11PrintStreamE(&literal, streams.Out());
        Require(streams.log == "<A[B:abcde]A>");
#ifdef _WIN32
        Require(VirtualFree(pages, 0, MEM_RELEASE) != 0);
#else
        Require(munmap(pages, pageSize * 2) == 0);
#endif
    }

    {
        const std::size_t pageSize = HostPageSize();
#ifdef _WIN32
        auto* pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        Require(pages != nullptr);
#else
        void* mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        auto* pages = static_cast<unsigned char*>(mapped);
#endif
        std::memcpy(pages + pageSize - 4, "abcdefgh", 9);
        Streams streams;
        NKWebKit::HttpAbi::ASCIILiteral literal{reinterpret_cast<const char*>(pages + pageSize - 4)};
        _ZNK3WTF12ASCIILiteral4dumpERNS_11PrintStreamE(&literal, streams.Out());
        Require(streams.log == "<A[B:abcdefgh]A>");
#ifdef _WIN32
        Require(VirtualFree(pages, 0, MEM_RELEASE) != 0);
#else
        Require(munmap(pages, pageSize * 2) == 0);
#endif
    }

    {
        std::string log;
        TestStream inner{testVtable, &log, 'B', nullptr};
        inner.target = &inner;
        TestStream outer{throwingEndVtable, &log, 'A', &inner};
        WTF::Seconds seconds{1.0};
        auto* const stream = reinterpret_cast<NKWebKit::WtfDumpAbi::PrintStream*>(&outer);
        std::string message;
        try {
            _ZNK3WTF7Seconds4dumpERNS_11PrintStreamE(&seconds, stream);
        } catch (const std::invalid_argument& error) {
            message = error.what();
        }
        Require(message == "end failed");
        Require(log == "<A[B:1.000000][B: sec]A!");
    }

    {
        std::string log;
        TestStream badInner{badVprintfVtable, &log, 'B', nullptr};
        badInner.target = &badInner;
        TestStream outer{throwingEndVtable, &log, 'A', &badInner};
        WTF::Seconds seconds{1.0};
        auto* const stream = reinterpret_cast<NKWebKit::WtfDumpAbi::PrintStream*>(&outer);
        std::string message;
        try {
            _ZNK3WTF7Seconds4dumpERNS_11PrintStreamE(&seconds, stream);
        } catch (const std::invalid_argument& error) {
            message = error.what();
        }
        Require(message == "WTF::PrintStream::vprintf: WTF::PrintStream vtable slot is not executable");
        Require(log == "<AA!");
    }

    {
        WebCore::PlatformTimeRanges empty;
        _ZN7WebCore18PlatformTimeRangesC1Ev(&empty);
        std::string log;
        TestStream outer{testVtable, &log, 'A', nullptr};
        outer.target = &outer;
        auto* const stream = reinterpret_cast<NKWebKit::WtfDumpAbi::PrintStream*>(&outer);
        _ZNK7WebCore18PlatformTimeRanges4dumpERN3WTF11PrintStreamE(&empty, *stream);
        Require(log.empty());

        WebCore::PlatformTimeRanges ranges;
        _ZN7WebCore18PlatformTimeRangesC1Ev(&ranges);
        WTF::MediaTime t0{0, 1, WTF::MediaTime::Valid};
        WTF::MediaTime t2{2, 1, WTF::MediaTime::Valid};
        WTF::MediaTime t5{5, 1, WTF::MediaTime::Valid};
        WTF::MediaTime t7{7, 1, WTF::MediaTime::Valid};
        _ZN7WebCore18PlatformTimeRanges3addERKN3WTF9MediaTimeES4_(&ranges, t0, t2);
        _ZNK7WebCore18PlatformTimeRanges4dumpERN3WTF11PrintStreamE(&ranges, *stream);
        Require(log.find("[A:[]") != std::string::npos);
        Require(log.find("[A:..]") != std::string::npos);
        Require(log.find("[A:] ]") != std::string::npos);

        log.clear();
        _ZN7WebCore18PlatformTimeRanges3addERKN3WTF9MediaTimeES4_(&ranges, t5, t7);
        _ZNK7WebCore18PlatformTimeRanges4dumpERN3WTF11PrintStreamE(&ranges, *stream);
        std::size_t firstBracket = log.find("[A:[]");
        Require(firstBracket != std::string::npos);
        Require(log.find("[A:[]", firstBracket + 1) != std::string::npos);
        _ZN7WebCore18PlatformTimeRangesD1Ev(&ranges);
        _ZN7WebCore18PlatformTimeRangesD1Ev(&empty);

        bool threw = false;
        try {
            _ZNK7WebCore18PlatformTimeRanges4dumpERN3WTF11PrintStreamE(nullptr, *stream);
        } catch (const std::exception&) {
            threw = true;
        }
        Require(threw);
        threw = false;
        WebCore::PlatformTimeRanges badRange;
        badRange.m_ranges.m_buffer = reinterpret_cast<WebCore::PlatformTimeRanges::Range*>(std::uintptr_t{0x10});
        badRange.m_ranges.m_capacity = 1;
        badRange.m_ranges.m_size = 1;
        try {
            _ZNK7WebCore18PlatformTimeRanges4dumpERN3WTF11PrintStreamE(&badRange, *stream);
        } catch (const std::exception&) {
            threw = true;
        }
        Require(threw);
    }

    std::puts("libSceNKWebKit WTF time dumps passed");
    return 0;
}
