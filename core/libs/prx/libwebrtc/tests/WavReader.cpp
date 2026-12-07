#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <source_location>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition)
        return;
    std::fprintf(stderr, "libwebrtc WavReader check failed at line %u\n", location.line());
    std::abort();
}

template<typename TException, typename TAction> void RequireThrows(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const TException&) {
        return;
    }
    Require(false, location);
}

class GuardedPage {
public:
    explicit GuardedPage(std::size_t minBytes = 1) {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        const std::size_t page = info.dwPageSize;
        pageSize = ((minBytes + page - 1) / page) * page;
        base = VirtualAlloc(nullptr, pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Require(base != nullptr);
#else
        const std::size_t page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        pageSize = ((minBytes + page - 1) / page) * page;
        base = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(base != MAP_FAILED);
#endif
    }

    ~GuardedPage() {
        if (!base)
            return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize);
#endif
    }

    void* Data() const {
        return base;
    }

    void MakeReadOnly() const {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &previous) != 0);
#else
        Require(mprotect(base, pageSize, PROT_READ) == 0);
#endif
    }

    void MakeInaccessible() const {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(base, pageSize, PAGE_NOACCESS, &previous) != 0);
#else
        Require(mprotect(base, pageSize, PROT_NONE) == 0);
#endif
    }

    void MakeReadWrite() const {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READWRITE, &previous) != 0);
#else
        Require(mprotect(base, pageSize, PROT_READ | PROT_WRITE) == 0);
#endif
    }

private:
    std::size_t pageSize = 0;
    void* base = nullptr;
};

class DataFile {
public:
    DataFile(const void* bytes, std::size_t size) : name("anyps5-wav-reader-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".bin") {
        std::ofstream file(name, std::ios::binary);
        file.write(static_cast<const char*>(bytes), static_cast<std::streamsize>(size));
    }
    ~DataFile() {
        std::error_code error;
        std::filesystem::remove(name, error);
    }
    const std::string& Name() const { return name; }

private:
    std::string name;
};

constexpr std::size_t HeaderSize = 44;

WebRtcWavReader Reader(const DataFile& file, std::int32_t format, std::size_t samples) {
    WebRtcWavReader reader{};
    reader.format = format;
    reader.numSamplesInFile = samples;
    reader.numUnreadSamples = samples;
    reader.dataStartPos = HeaderSize;
    reader.file.file = fopen_nid_postfix(file.Name().c_str(), "rb");
    Require(reader.file.file != nullptr);
    Require(fseek_nid_postfix(reader.file.file, HeaderSize, 0) == 0);
    return reader;
}

std::vector<unsigned char> WithHeader(const void* payload, std::size_t size) {
    std::vector<unsigned char> bytes(HeaderSize + size, 0xEE);
    if (size != 0)
        std::memcpy(bytes.data() + HeaderSize, payload, size);
    return bytes;
}

void TestPcm() {
    std::vector<std::int16_t> pcm(10000);
    for (std::size_t i = 0; i < pcm.size(); ++i)
        pcm[i] = static_cast<std::int16_t>(static_cast<int>(i) * 7 - 20000);
    const auto bytes = WithHeader(pcm.data(), pcm.size() * sizeof(std::int16_t));
    DataFile file(bytes.data(), bytes.size());
    GuardedPage readerPage;
    auto* reader = static_cast<WebRtcWavReader*>(readerPage.Data());
    *reader = Reader(file, 1, pcm.size());

    GuardedPage outPage((pcm.size() + 5) * sizeof(std::int16_t));
    auto* out = static_cast<std::int16_t*>(outPage.Data());
    for (std::size_t i = 0; i < pcm.size() + 5; ++i)
        out[i] = 0x1234;
    Require(_ZN6webrtc9WavReader11ReadSamplesEmPs_nid_postfix(reader, 4097, out) == 4097);
    Require(reader->numUnreadSamples == pcm.size() - 4097);
    Require(std::memcmp(out, pcm.data(), 4097 * sizeof(std::int16_t)) == 0);
    Require(_ZN6webrtc9WavReader11ReadSamplesEmPs_nid_postfix(reader, 0, nullptr) == 0);
    Require(_ZN6webrtc9WavReader11ReadSamplesEmPs_nid_postfix(reader, 100000, out + 4097) == pcm.size() - 4097);
    Require(reader->numUnreadSamples == 0);
    Require(std::memcmp(out, pcm.data(), pcm.size() * sizeof(std::int16_t)) == 0);
    Require(out[pcm.size()] == 0x1234);
    Require(_ZN6webrtc9WavReader11ReadSamplesEmPs_nid_postfix(reader, 10, out) == 0);

    _ZN6webrtc9WavReader5ResetEv_nid_postfix(reader);
    Require(reader->numUnreadSamples == pcm.size());
    GuardedPage againPage(100 * sizeof(std::int16_t));
    auto* again = static_cast<std::int16_t*>(againPage.Data());
    Require(_ZN6webrtc9WavReader11ReadSamplesEmPs_nid_postfix(reader, 100, again) == 100);
    Require(std::memcmp(again, pcm.data(), 100 * sizeof(std::int16_t)) == 0);
    Require(reader->numUnreadSamples == pcm.size() - 100);

    _ZN6webrtc9WavReader5CloseEv_nid_postfix(reader);
    Require(reader->file.file == nullptr);
}

void TestFloat() {
    const float values[] = {0.0f, 0.5f, -0.5f, 1.0f, -1.0f, 2.0f, -2.0f, 1.0f / 65536.0f, -1.0f / 65536.0f, 0.25f};
    const auto bytes = WithHeader(values, sizeof(values));
    DataFile file(bytes.data(), bytes.size());
    GuardedPage readerPage;
    auto* reader = static_cast<WebRtcWavReader*>(readerPage.Data());
    *reader = Reader(file, 3, 10);
    GuardedPage outPage;
    auto* out = static_cast<std::int16_t*>(outPage.Data());
    Require(_ZN6webrtc9WavReader11ReadSamplesEmPs_nid_postfix(reader, 10, out) == 10);
    const std::int16_t expected[] = {0, 16384, -16384, 32767, -32768, 32767, -32768, 1, -1, 8192};
    Require(std::memcmp(out, expected, sizeof(expected)) == 0);
    Require(reader->numUnreadSamples == 0);
    _ZN6webrtc9WavReader5CloseEv_nid_postfix(reader);
}

void TestTruncatedPayload() {
    const unsigned char partialSample = 0;
    const auto partialBytes = WithHeader(&partialSample, sizeof(partialSample));
    const DataFile partialFile(partialBytes.data(), partialBytes.size());
    GuardedPage readerPage;
    GuardedPage outPage;
    auto* reader = static_cast<WebRtcWavReader*>(readerPage.Data());
    auto* out = static_cast<std::int16_t*>(outPage.Data());
    for (const std::int32_t format : {1, 3}) {
        *reader = Reader(partialFile, format, 1);
        out[0] = 123;
        RequireThrows<std::runtime_error>([&] {
            _ZN6webrtc9WavReader11ReadSamplesEmPs_nid_postfix(reader, 1, out);
        });
        Require(out[0] == 123 && reader->numUnreadSamples == 1);
        _ZN6webrtc9WavReader5CloseEv_nid_postfix(reader);
    }

    const std::int16_t pcm[] = {10, 20};
    const auto bytes = WithHeader(pcm, sizeof(pcm));
    const DataFile file(bytes.data(), bytes.size());
    *reader = Reader(file, 1, 3);
    out[0] = 0;
    out[1] = 0;
    out[2] = 123;
    Require(_ZN6webrtc9WavReader11ReadSamplesEmPs_nid_postfix(reader, 3, out) == 2);
    Require(out[0] == 10 && out[1] == 20 && out[2] == 123);
    Require(_ZN6webrtc9WavReader11ReadSamplesEmPs_nid_postfix(reader, 1, out + 2) == 0);
    Require(out[2] == 123);
    _ZN6webrtc9WavReader5CloseEv_nid_postfix(reader);
}

void TestGuestPointerGuards() {
    const std::int16_t pcm[4] = {10, 20, 30, 40};
    const auto bytes = WithHeader(pcm, sizeof(pcm));
    DataFile readOnlyData(bytes.data(), bytes.size());

    GuardedPage page;
    auto* guardedReader = static_cast<WebRtcWavReader*>(page.Data());
    *guardedReader = Reader(readOnlyData, 1, 4);
    page.MakeReadOnly();

    GuardedPage validOutPage;
    auto* validOut = static_cast<std::int16_t*>(validOutPage.Data());
    std::memset(validOut, 0, 4 * sizeof(std::int16_t));

    errno = 321;
    RequireThrows<std::invalid_argument>([&] { _ZN6webrtc9WavReader5ResetEv_nid_postfix(guardedReader); });
    Require(errno == 321);
    RequireThrows<std::invalid_argument>([&] { _ZN6webrtc9WavReader11ReadSamplesEmPs_nid_postfix(guardedReader, 2, nullptr); });
    RequireThrows<std::invalid_argument>([&] { _ZN6webrtc9WavReader11ReadSamplesEmPs_nid_postfix(guardedReader, 2, validOut); });
    RequireThrows<std::invalid_argument>([&] { _ZN6webrtc9WavReader5CloseEv_nid_postfix(guardedReader); });
    Require(errno == 321);

    page.MakeInaccessible();
    RequireThrows<std::invalid_argument>([&] { _ZN6webrtc9WavReader5ResetEv_nid_postfix(guardedReader); });
    RequireThrows<std::invalid_argument>([&] { _ZN6webrtc9WavReader11ReadSamplesEmPs_nid_postfix(guardedReader, 2, validOut); });
    RequireThrows<std::invalid_argument>([&] { _ZN6webrtc9WavReader5CloseEv_nid_postfix(guardedReader); });

    page.MakeReadWrite();
    Require(guardedReader->file.file != nullptr);
    Require(guardedReader->numUnreadSamples == 4);

    GuardedPage samplePage;
    samplePage.MakeReadOnly();
    auto* roSamples = static_cast<std::int16_t*>(samplePage.Data());
    RequireThrows<std::invalid_argument>([&] { _ZN6webrtc9WavReader11ReadSamplesEmPs_nid_postfix(guardedReader, 2, roSamples); });
    Require(guardedReader->numUnreadSamples == 4);
    std::memset(validOut, 0, 4 * sizeof(std::int16_t));
    Require(_ZN6webrtc9WavReader11ReadSamplesEmPs_nid_postfix(guardedReader, 2, validOut) == 2);
    Require(validOut[0] == 10 && validOut[1] == 20);
    Require(guardedReader->numUnreadSamples == 2);

    _ZN6webrtc9WavReader5CloseEv_nid_postfix(guardedReader);
    Require(guardedReader->file.file == nullptr);

    const std::string outName = "anyps5-file-wrapper-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".bin";
    GuardedPage writerPage;
    auto* writer = static_cast<WebRtcFileWrapper*>(writerPage.Data());
    *writer = WebRtcFileWrapper{fopen_nid_postfix(outName.c_str(), "wb")};
    Require(writer->file != nullptr);

    GuardedPage dataPage;
    std::memcpy(dataPage.Data(), "abcd", 4);
    dataPage.MakeInaccessible();
    errno = 456;
    RequireThrows<std::invalid_argument>([&] { _ZN6webrtc11FileWrapper5WriteEPKvm_nid_postfix(writer, dataPage.Data(), 4); });
    Require(errno == 456);
    Require(_ZN6webrtc11FileWrapper5WriteEPKvm_nid_postfix(writer, "xy", 2));
    Require(_ZN6webrtc11FileWrapper5FlushEv_nid_postfix(writer));

    auto* guardedWrapper = static_cast<WebRtcFileWrapper*>(page.Data());
    *guardedWrapper = *writer;
    page.MakeReadOnly();
    GuardedPage movedPage;
    auto* moved = static_cast<WebRtcFileWrapper*>(movedPage.Data());
    *moved = WebRtcFileWrapper{};
    RequireThrows<std::invalid_argument>([&] { _ZN6webrtc11FileWrapperC1EOS0__nid_postfix(moved, guardedWrapper); });
    RequireThrows<std::invalid_argument>([&] { _ZN6webrtc11FileWrapper5CloseEv_nid_postfix(guardedWrapper); });

    page.MakeReadWrite();
    _ZN6webrtc11FileWrapperC1EOS0__nid_postfix(moved, guardedWrapper);
    Require(guardedWrapper->file == nullptr && moved->file != nullptr);
    Require(_ZN6webrtc11FileWrapper5CloseEv_nid_postfix(moved));
    Require(moved->file == nullptr);

    std::error_code ec;
    std::filesystem::remove(outName, ec);
}

std::uintptr_t g_expectedHostWriteAddress = 0;
std::size_t g_expectedHostWriteSize = 0;
std::size_t g_expectedHostWriteHits = 0;

void ClobberErrnoHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_expectedHostWriteAddress && bytes == g_expectedHostWriteSize)
        ++g_expectedHostWriteHits;
    errno = EIO;
}

struct ScopedHostWriteHook {
    ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ClobberErrnoHostWriteHook);
    }
    ~ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    }
};

void TestHostWriteGuards() {
    const std::int16_t pcm[4] = {10, 20, 30, 40};
    const auto bytes = WithHeader(pcm, sizeof(pcm));
    DataFile file(bytes.data(), bytes.size());

    GuardedPage readerPage;
    auto* reader = static_cast<WebRtcWavReader*>(readerPage.Data());
    *reader = Reader(file, 1, 4);
    readerPage.MakeReadOnly();

    GuardedPage outPage;
    auto* out = static_cast<std::int16_t*>(outPage.Data());
    std::memset(out, 0, 4 * sizeof(std::int16_t));

    {
        const ScopedHostWriteHook hook;
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(reader);
        g_expectedHostWriteSize = sizeof(WebRtcWavReader);
        g_expectedHostWriteHits = 0;
        errno = 71;
        RequireThrows<std::invalid_argument>([&] { _ZN6webrtc9WavReader5ResetEv_nid_postfix(reader); });
        Require(g_expectedHostWriteHits == 1 && errno == 71);

        g_expectedHostWriteHits = 0;
        errno = 72;
        RequireThrows<std::invalid_argument>([&] { _ZN6webrtc9WavReader11ReadSamplesEmPs_nid_postfix(reader, 2, out); });
        Require(g_expectedHostWriteHits == 1 && errno == 72);
    }

    readerPage.MakeReadWrite();
    GuardedPage samplePage;
    samplePage.MakeReadOnly();
    auto* roSamples = static_cast<std::int16_t*>(samplePage.Data());
    {
        const ScopedHostWriteHook hook;
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(roSamples);
        g_expectedHostWriteSize = 2 * sizeof(std::int16_t);
        g_expectedHostWriteHits = 0;
        errno = 73;
        RequireThrows<std::invalid_argument>([&] { _ZN6webrtc9WavReader11ReadSamplesEmPs_nid_postfix(reader, 2, roSamples); });
        Require(g_expectedHostWriteHits == 1 && errno == 73);
    }
    _ZN6webrtc9WavReader5CloseEv_nid_postfix(reader);

    const std::string outName = "anyps5-file-wrapper-hw-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".bin";
    GuardedPage wrapperPage;
    auto* wrapper = static_cast<WebRtcFileWrapper*>(wrapperPage.Data());
    *wrapper = WebRtcFileWrapper{fopen_nid_postfix(outName.c_str(), "wb")};
    Require(wrapper->file != nullptr);
    wrapperPage.MakeReadOnly();

    GuardedPage destPage;
    auto* dest = static_cast<WebRtcFileWrapper*>(destPage.Data());
    *dest = WebRtcFileWrapper{};
    {
        const ScopedHostWriteHook hook;
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(wrapper);
        g_expectedHostWriteSize = sizeof(WebRtcFileWrapper);
        g_expectedHostWriteHits = 0;
        errno = 74;
        RequireThrows<std::invalid_argument>([&] { _ZN6webrtc11FileWrapper5CloseEv_nid_postfix(wrapper); });
        Require(g_expectedHostWriteHits == 1 && errno == 74);

        g_expectedHostWriteHits = 0;
        errno = 75;
        RequireThrows<std::invalid_argument>([&] { _ZN6webrtc11FileWrapperC1EOS0__nid_postfix(dest, wrapper); });
        Require(g_expectedHostWriteHits == 1 && errno == 75);
    }
    wrapperPage.MakeReadWrite();
    Require(_ZN6webrtc11FileWrapper5CloseEv_nid_postfix(wrapper));
    std::error_code ec;
    std::filesystem::remove(outName, ec);
}

}

int main() {
    TestPcm();
    TestFloat();
    TestTruncatedPayload();
    TestGuestPointerGuards();
    TestHostWriteGuards();
    std::puts("libwebrtc WavReader tests passed");
    return 0;
}
