#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libc/include/Api.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

using NKWebKit::WtfAbi::MetaAllocatorHandle;
using NKWebKit::WtfDumpAbi::PrintStream;

namespace {

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "WTF object dump check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

struct TestStream {
    void* const* vtable;
    std::string* log;
    char tag;
    TestStream* target;
};

void APS5_VABI Unexpected(TestStream*) {
    std::abort();
}

void APS5_VABI Vprintf(TestStream* self, const char* format, VaList* arguments) {
    char buffer[256];
    Require(vsnprintf_nid_postfix(buffer, sizeof(buffer), format, arguments) >= 0);
    *self->log += '[';
    *self->log += self->tag;
    *self->log += ':';
    *self->log += buffer;
    *self->log += ']';
}

TestStream* APS5_VABI Begin(TestStream* self) {
    *self->log += '<';
    *self->log += self->tag;
    return self->target;
}

void APS5_VABI End(TestStream* self) {
    *self->log += self->tag;
    *self->log += '>';
}

void* const testVtable[] = {
    reinterpret_cast<void*>(&Unexpected),
    reinterpret_cast<void*>(&Unexpected),
    reinterpret_cast<void*>(&Vprintf),
    reinterpret_cast<void*>(&Unexpected),
    reinterpret_cast<void*>(&Begin),
    reinterpret_cast<void*>(&End),
};

struct Streams {
    std::string log;
    TestStream inner{testVtable, &log, 'B', nullptr};
    TestStream outer{testVtable, &log, 'A', &inner};

    Streams() {
        inner.target = &inner;
    }

    PrintStream* Out() {
        return reinterpret_cast<PrintStream*>(&outer);
    }
};

template<typename TFunction>
bool Throws(TFunction function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

std::string Pointer(const void* value) {
    char buffer[64];
    Require(snprintf_nid_postfix(buffer, sizeof(buffer), "%p", value) > 0);
    return buffer;
}

std::string DumpBits(const WTF::BitVector& vector) {
    Streams streams;
    _ZNK3WTF9BitVector4dumpERNS_11PrintStreamE(&vector, streams.Out());
    return streams.log;
}

std::string Expected(const std::string& bits) {
    std::string result;
    for (char bit : bits) {
        result += "<A[B:";
        result += bit;
        result += "]A>";
    }
    return result;
}

}  // namespace

int main() {
    {
        WTF::BitVector vector{(std::uintptr_t{1} << 63) | 0b1011u};
        std::string bits(63, '-');
        bits[0] = '1';
        bits[1] = '1';
        bits[3] = '1';
        Require(DumpBits(vector) == Expected(bits));
    }
    {
        WTF::BitVector vector{(std::uintptr_t{1} << 63) | (std::uintptr_t{1} << 62)};
        std::string bits(63, '-');
        bits[62] = '1';
        Require(DumpBits(vector) == Expected(bits));
    }
    {
        WTF::BitVector vector{std::uintptr_t{1} << 63};
        _ZN3WTF9BitVector6resizeEm(&vector, 130);
        Require((vector.bitsOrPointer >> 63) == 0);
        auto* words = reinterpret_cast<std::uintptr_t*>(reinterpret_cast<WTF::BitVector::OutOfLineBits*>(vector.bitsOrPointer << 1) + 1);
        words[0] |= 1;
        words[1] |= std::uintptr_t{1} << 1;
        words[2] |= std::uintptr_t{1} << 1;
        std::string bits(192, '-');
        bits[0] = '1';
        bits[65] = '1';
        bits[129] = '1';
        Require(DumpBits(vector) == Expected(bits));
        _ZN3WTF9BitVector8clearAllEv(&vector);
        Require(DumpBits(vector) == Expected(std::string(192, '-')));
        _ZN3WTF9BitVector6resizeEm(&vector, 0);
    }
    {
        Streams streams;
        const WTF::BitVector marker{1};
        const WTF::BitVector empty{0};
        Require(Throws([&] { _ZNK3WTF9BitVector4dumpERNS_11PrintStreamE(&marker, streams.Out()); }));
        Require(Throws([&] { _ZNK3WTF9BitVector4dumpERNS_11PrintStreamE(&empty, streams.Out()); }));
        Require(Throws([&] { _ZNK3WTF9BitVector4dumpERNS_11PrintStreamE(nullptr, streams.Out()); }));
        const WTF::BitVector vector{std::uintptr_t{1} << 63};
        Require(Throws([&] { _ZNK3WTF9BitVector4dumpERNS_11PrintStreamE(&vector, nullptr); }));
        Require(streams.log.empty());
    }

    {
        alignas(16) unsigned char thread[64]{};
        Streams streams;
        _ZNK3WTF6Thread4dumpERNS_11PrintStreamE(thread, streams.Out());
        Require(streams.log == "<A[B:Thread:][B:" + Pointer(thread) + "]A>");
        Require(Throws([&] { _ZNK3WTF6Thread4dumpERNS_11PrintStreamE(nullptr, streams.Out()); }));
        Require(Throws([&] { _ZNK3WTF6Thread4dumpERNS_11PrintStreamE(thread, nullptr); }));
    }

    {
        alignas(MetaAllocatorHandle) unsigned char storage[sizeof(MetaAllocatorHandle)]{};
        auto* handle = reinterpret_cast<MetaAllocatorHandle*>(storage);
        handle->start = 0x10000;
        handle->end = 0x10400;
        Streams streams;
        _ZNK3WTF19MetaAllocatorHandle4dumpERNS_11PrintStreamE(handle, streams.Out());
        Require(streams.log == "<A[B:" + Pointer(reinterpret_cast<const void*>(0x10000)) + "][B:...][B:" + Pointer(reinterpret_cast<const void*>(0x10400)) + "]A>");
        Require(Throws([&] { _ZNK3WTF19MetaAllocatorHandle4dumpERNS_11PrintStreamE(nullptr, streams.Out()); }));
        Require(Throws([&] { _ZNK3WTF19MetaAllocatorHandle4dumpERNS_11PrintStreamE(handle, nullptr); }));
    }

    {
        WebCore::PlatformTimeRanges::Range ranges[2] = {
            {WTF::MediaTime(1, 2, WTF::MediaTime::Valid), WTF::MediaTime(3, 1, WTF::MediaTime::Valid)},
            {WTF::MediaTime(5, 1, WTF::MediaTime::Valid), WTF::MediaTime(0, 1, WTF::MediaTime::Valid | WTF::MediaTime::PositiveInfinite)},
        };
        WebCore::PlatformTimeRanges timeRanges{};
        timeRanges.m_ranges.m_buffer = ranges;
        timeRanges.m_ranges.m_capacity = 2;
        timeRanges.m_ranges.m_size = 1;
        Streams streams;
        _ZNK7WebCore18PlatformTimeRanges4dumpERN3WTF11PrintStreamE(&timeRanges, streams.Out());
        Require(streams.log == "<A[B:[]<B[B:{]B><B[B:1][B:/][B:2][B: = ]B><B[B:0.500000][B:}]B>[B:..]<B[B:{]B><B[B:3][B:/][B:1][B: = ]B><B[B:3.000000][B:}]B>[B:] ]A>");

        streams.log.clear();
        timeRanges.m_ranges.m_size = 2;
        _ZNK7WebCore18PlatformTimeRanges4dumpERN3WTF11PrintStreamE(&timeRanges, streams.Out());
        Require(streams.log.find("A><A[B:[]<B[B:{]B><B[B:5][B:/][B:1][B: = ]B><B[B:5.000000][B:}]B>[B:..]<B[B:{]B><B[B:0][B:/][B:1][B: = ]B><B[B:inf][B:}]B>[B:] ]A>") != std::string::npos);

        streams.log.clear();
        timeRanges.m_ranges.m_size = 0;
        _ZNK7WebCore18PlatformTimeRanges4dumpERN3WTF11PrintStreamE(&timeRanges, streams.Out());
        Require(streams.log.empty());

        timeRanges.m_ranges.m_buffer = nullptr;
        timeRanges.m_ranges.m_size = 1;
        Require(Throws([&] { _ZNK7WebCore18PlatformTimeRanges4dumpERN3WTF11PrintStreamE(&timeRanges, streams.Out()); }));
        Require(Throws([&] { _ZNK7WebCore18PlatformTimeRanges4dumpERN3WTF11PrintStreamE(nullptr, streams.Out()); }));
        Require(streams.log.empty());
    }

    std::puts("WTF object dump tests passed");
    return 0;
}
