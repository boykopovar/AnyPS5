#include "prx/libwebrtc/libwebrtc.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

void* APS5_VABI TestAllocate(std::size_t size) { return std::malloc(size); }
void APS5_VABI TestFree(void* pointer) { std::free(pointer); }
void* APS5_VABI TestCalloc(std::size_t count, std::size_t size) { return std::calloc(count, size); }
void* APS5_VABI TestReallocate(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
void* APS5_VABI TestAlign(std::size_t, std::size_t size) { return std::malloc(size); }
void* APS5_VABI TestRealign(void* pointer, std::size_t size, std::size_t) { return std::realloc(pointer, size); }
int APS5_VABI TestPosixAlign(void** pointer, std::size_t, std::size_t size) {
    *pointer = std::malloc(size);
    return *pointer ? 0 : 12;
}

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc WavReader open check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction> void RequireFault(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        Require(std::string_view(error.what()).find("faults on") != std::string_view::npos, location);
        return;
    }
    Require(false, location);
}

template<typename TAction> void RequireCheckFailure(TAction action, std::string_view message, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        Require(std::string_view(error.what()).find(message) != std::string_view::npos, location);
        return;
    }
    Require(false, location);
}

struct GuardedPages {
    unsigned char* base = nullptr;
    std::size_t pageSize = 4096;

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 3, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
        DWORD oldProtect = 0;
        Require(VirtualProtect(base + pageSize, pageSize, PAGE_READONLY, &oldProtect) != 0);
        Require(VirtualProtect(base + pageSize * 2, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
#else
        const long size = sysconf(_SC_PAGESIZE);
        pageSize = size > 0 ? static_cast<std::size_t>(size) : 4096;
        void* mapped = mmap(nullptr, pageSize * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<unsigned char*>(mapped);
        Require(mprotect(base + pageSize, pageSize, PROT_READ) == 0);
        Require(mprotect(base + pageSize * 2, pageSize, PROT_NONE) == 0);
#endif
    }

    ~GuardedPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 3);
#endif
    }

    unsigned char* ReadOnly() const { return base + pageSize; }
    unsigned char* Guard() const { return base + pageSize * 2; }
};

std::string UniqueName(std::string_view tag) {
    return "anyps5-wav-open-" + std::string(tag) + "-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".wav";
}

class DataFile {
public:
    DataFile(std::string_view tag, const std::vector<unsigned char>& bytes) : name(UniqueName(tag)) {
        std::ofstream file(name, std::ios::binary);
        file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    ~DataFile() {
        std::error_code error;
        std::filesystem::remove(name, error);
    }
    const std::string& Name() const { return name; }

private:
    std::string name;
};

class Bytes {
public:
    Bytes& Tag(const char* tag) {
        data.insert(data.end(), tag, tag + 4);
        return *this;
    }
    Bytes& U16(std::uint16_t value) {
        data.push_back(static_cast<unsigned char>(value));
        data.push_back(static_cast<unsigned char>(value >> 8));
        return *this;
    }
    Bytes& U32(std::uint32_t value) {
        for (int shift = 0; shift < 32; shift += 8)
            data.push_back(static_cast<unsigned char>(value >> shift));
        return *this;
    }
    Bytes& Raw(const void* bytes, std::size_t size) {
        const auto* first = static_cast<const unsigned char*>(bytes);
        data.insert(data.end(), first, first + size);
        return *this;
    }
    std::vector<unsigned char> data;
};

struct Format {
    std::uint32_t riffSize = 0;
    bool autoRiffSize = true;
    const char* riff = "RIFF";
    const char* wave = "WAVE";
    std::uint32_t fmtSize = 16;
    std::uint16_t audioFormat = 1;
    std::uint16_t channels = 2;
    std::uint32_t sampleRate = 16000;
    std::uint32_t byteRate = 0;
    bool autoByteRate = true;
    std::uint16_t blockAlign = 0;
    bool autoBlockAlign = true;
    std::uint16_t bitsPerSample = 16;
    bool extension = false;
    std::uint16_t extensionSize = 0;
    std::vector<unsigned char> beforeFmt;
    std::vector<unsigned char> beforeData;
    const char* fmtTag = "fmt ";
    const char* dataTag = "data";
};

std::vector<unsigned char> Wav(const Format& format, const void* payload, std::size_t size) {
    Bytes body;
    body.Tag(format.wave);
    body.Raw(format.beforeFmt.data(), format.beforeFmt.size());
    body.Tag(format.fmtTag).U32(format.fmtSize).U16(format.audioFormat).U16(format.channels).U32(format.sampleRate);
    const std::uint32_t bytesPerSample = format.bitsPerSample / 8;
    body.U32(format.autoByteRate ? format.channels * format.sampleRate * bytesPerSample : format.byteRate);
    body.U16(format.autoBlockAlign ? static_cast<std::uint16_t>(format.channels * bytesPerSample) : format.blockAlign).U16(format.bitsPerSample);
    if (format.extension)
        body.U16(format.extensionSize);
    body.Raw(format.beforeData.data(), format.beforeData.size());
    body.Tag(format.dataTag).U32(static_cast<std::uint32_t>(size)).Raw(payload, size);
    Bytes file;
    file.Tag(format.riff).U32(format.autoRiffSize ? static_cast<std::uint32_t>(body.data.size()) : format.riffSize).Raw(body.data.data(), body.data.size());
    return file.data;
}

using SampleRateFunction = std::int32_t(APS5_VABI*)(const WebRtcWavReader*);
using SizeFunction = std::size_t(APS5_VABI*)(const WebRtcWavReader*);
using DestroyFunction = void(APS5_VABI*)(WebRtcWavReader*);

const void* Slot(const WebRtcWavReader& reader, std::size_t slot) {
    return static_cast<const void* const*>(reader.vtable)[slot];
}

void Open(WebRtcWavReader* reader, const std::string& name) {
    _ZN6webrtc9WavReaderC1ENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEE_nid_postfix(reader, name.data(), name.size());
}

void TestPcm() {
    std::vector<std::int16_t> pcm(6000);
    for (std::size_t i = 0; i < pcm.size(); ++i)
        pcm[i] = static_cast<std::int16_t>(static_cast<int>(i) * 5 - 15000);
    Format format;
    format.beforeFmt = Bytes().Tag("JUNK").U32(3).Raw("abc", 3).data;
    format.beforeData = Bytes().Tag("LIST").U32(4).U32(0x01020304).data;
    const DataFile file("pcm", Wav(format, pcm.data(), pcm.size() * sizeof(std::int16_t)));
    WebRtcWavReader reader;
    std::memset(&reader, 0xA5, sizeof(reader));
    const std::string name = file.Name() + "-trailing";
    _ZN6webrtc9WavReaderC1ENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEE_nid_postfix(&reader, name.data(), file.Name().size());
    Require(reader.vtable != nullptr && reader.file.file != nullptr);
    Require(reader.sampleRate == 16000 && reader.numChannels == 2 && reader.format == 1);
    Require(reader.numSamplesInFile == pcm.size() && reader.numUnreadSamples == pcm.size());
    Require(reader.dataStartPos == 12 + 11 + 24 + 12 + 8);
    Require(reinterpret_cast<SampleRateFunction>(const_cast<void*>(Slot(reader, 2)))(&reader) == 16000);
    Require(reinterpret_cast<SizeFunction>(const_cast<void*>(Slot(reader, 3)))(&reader) == 2);
    Require(reinterpret_cast<SizeFunction>(const_cast<void*>(Slot(reader, 4)))(&reader) == pcm.size());

    std::vector<std::int16_t> out(pcm.size());
    Require(_ZN6webrtc9WavReader11ReadSamplesEmPs_nid_postfix(&reader, out.size(), out.data()) == pcm.size());
    Require(out == pcm);
    _ZN6webrtc9WavReader5ResetEv_nid_postfix(&reader);
    std::array<std::int16_t, 3> again{};
    Require(_ZN6webrtc9WavReader11ReadSamplesEmPs_nid_postfix(&reader, again.size(), again.data()) == again.size());
    Require(again[0] == pcm[0] && again[2] == pcm[2]);

    reinterpret_cast<DestroyFunction>(const_cast<void*>(Slot(reader, 0)))(&reader);
    Require(reader.file.file == nullptr);
}

void TestFloat() {
    const std::array<float, 4> samples{0.5f, -0.25f, 1.5f, -1.0f};
    Format format;
    format.fmtSize = 18;
    format.extension = true;
    format.audioFormat = 3;
    format.channels = 1;
    format.sampleRate = 48000;
    format.bitsPerSample = 32;
    format.beforeData = Bytes().Tag("fact").U32(4).U32(4).data;
    const DataFile file("float", Wav(format, samples.data(), sizeof(samples)));
    auto* reader = static_cast<WebRtcWavReader*>(_Znwm_nid_postfix(sizeof(WebRtcWavReader)));
    Open(reader, file.Name());
    Require(reader->format == 3 && reader->sampleRate == 48000 && reader->numChannels == 1 && reader->numSamplesInFile == 4);
    Require(reader->dataStartPos == 58);
    std::array<std::int16_t, 4> out{};
    Require(_ZN6webrtc9WavReader11ReadSamplesEmPs_nid_postfix(reader, out.size(), out.data()) == 4);
    Require(out[0] == 16384 && out[1] == -8192 && out[2] == 32767 && out[3] == -32768);
    reinterpret_cast<DestroyFunction>(const_cast<void*>(Slot(*reader, 1)))(reader);
}

void TestEightBit() {
    const std::array<unsigned char, 6> samples{1, 2, 3, 4, 5, 6};
    Format format;
    format.bitsPerSample = 8;
    format.channels = 3;
    const DataFile file("u8", Wav(format, samples.data(), samples.size()));
    WebRtcWavReader reader{};
    Open(&reader, file.Name());
    Require(reader.format == 1 && reader.numChannels == 3 && reader.numSamplesInFile == 6 && reader.dataStartPos == 44);
    _ZN6webrtc9WavReader5CloseEv_nid_postfix(&reader);
}

void RequireRejected(const Format& format, std::size_t payloadSize, std::string_view message, std::source_location location = std::source_location::current()) {
    const std::vector<unsigned char> payload(payloadSize, 0);
    const DataFile file("bad", Wav(format, payload.data(), payload.size()));
    WebRtcWavReader reader{};
    RequireCheckFailure([&] { Open(&reader, file.Name()); }, message, location);
    Require(reader.vtable == nullptr && reader.file.file == nullptr, location);
}

void TestRejected() {
    Format format;
    RequireRejected(format, 3, "ReadWavHeader");
    format = {};
    format.riff = "RIFX";
    RequireRejected(format, 4, "ReadWavHeader");
    format = {};
    format.wave = "WAVF";
    RequireRejected(format, 4, "ReadWavHeader");
    format = {};
    format.fmtTag = "fmx ";
    RequireRejected(format, 4, "ReadWavHeader");
    format = {};
    format.dataTag = "datx";
    RequireRejected(format, 4, "ReadWavHeader");
    format = {};
    format.fmtSize = 40;
    RequireRejected(format, 4, "ReadWavHeader");
    format = {};
    format.fmtSize = 18;
    format.extension = true;
    format.extensionSize = 22;
    RequireRejected(format, 4, "ReadWavHeader");
    format = {};
    format.audioFormat = 6;
    format.bitsPerSample = 8;
    RequireRejected(format, 4, "Unsupported WAV format");
    format = {};
    format.audioFormat = 0xFFFE;
    RequireRejected(format, 4, "Unsupported WAV format");
    format = {};
    format.bitsPerSample = 7;
    RequireRejected(format, 4, "ReadWavHeader");
    format = {};
    format.autoRiffSize = false;
    format.riffSize = 4 + 36;
    RequireRejected(format, 8, "ReadWavHeader");
    format.riffSize = 4 + 36 + 8;
    const std::vector<unsigned char> payload(8, 0);
    const DataFile exact("exact", Wav(format, payload.data(), payload.size()));
    WebRtcWavReader reader{};
    Open(&reader, exact.Name());
    Require(reader.numSamplesInFile == 4);
    _ZN6webrtc9WavReader5CloseEv_nid_postfix(&reader);
    format = {};
    format.autoByteRate = false;
    format.byteRate = 1;
    RequireRejected(format, 4, "ReadWavHeader");
    format = {};
    format.autoBlockAlign = false;
    format.blockAlign = 2;
    RequireRejected(format, 4, "ReadWavHeader");
    format = {};
    format.bitsPerSample = 24;
    RequireRejected(format, 6, "ReadWavHeader");
    format = {};
    format.audioFormat = 3;
    RequireRejected(format, 4, "ReadWavHeader");
    format = {};
    RequireRejected(format, 6, "ReadWavHeader");
    format = {};
    format.channels = 0;
    RequireRejected(format, 4, "ReadWavHeader");
    format = {};
    format.sampleRate = 0x80000000u;
    format.channels = 1;
    format.bitsPerSample = 8;
    RequireRejected(format, 4, "ReadWavHeader");

    const std::vector<unsigned char> whole = Wav(Format{}, payload.data(), payload.size());
    const std::vector<unsigned char> truncated(whole.begin(), whole.begin() + 30);
    const DataFile shortFile("short", truncated);
    RequireCheckFailure([&] { Open(&reader, shortFile.Name()); }, "ReadWavHeader");

    const std::string missing = UniqueName("missing");
    RequireCheckFailure([&] { Open(&reader, missing); }, "Could not create file handle");
    const std::string withNul = std::string("a\0b", 3);
    RequireCheckFailure([&] { Open(&reader, withNul); }, "NUL character");
}

void TestReaderFaults() {
    const std::vector<std::int16_t> pcm(4, 7);
    const DataFile file("faults", Wav(Format{}, pcm.data(), pcm.size() * sizeof(std::int16_t)));
    GuardedPages pages;
    RequireFault([&] { Open(reinterpret_cast<WebRtcWavReader*>(pages.ReadOnly()), file.Name()); });
    RequireFault([&] { Open(nullptr, file.Name()); });
    WebRtcWavReader reader{};
    RequireFault([&] { _ZN6webrtc9WavReaderC1ENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEE_nid_postfix(&reader, reinterpret_cast<const char*>(pages.Guard()) - 2, 4); });
    RequireFault([&] { _ZN6webrtc9WavReaderC1ENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEE_nid_postfix(&reader, nullptr, 4); });
    Require(reader.vtable == nullptr);
    Open(&reader, file.Name());
    RequireFault([&] { reinterpret_cast<SampleRateFunction>(const_cast<void*>(Slot(reader, 2)))(reinterpret_cast<WebRtcWavReader*>(pages.Guard())); });
    _ZN6webrtc9WavReader5CloseEv_nid_postfix(&reader);
}

std::string ReadWhole(const std::string& name) {
    std::ifstream file(name, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

WebRtcFileWrapper* OpenWrite(WebRtcFileWrapper* result, std::string_view name, std::int32_t* error) {
    return _ZN6webrtc11FileWrapper13OpenWriteOnlyENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEEPi_nid_postfix(result, name.data(), name.size(), error);
}

void TestOpenWriteOnly() {
    const std::string name = UniqueName("write");
    {
        std::ofstream existing(name, std::ios::binary);
        existing << "previous contents";
    }
    WebRtcFileWrapper wrapper{reinterpret_cast<FileStream*>(0x1)};
    std::int32_t error = -5;
    Require(OpenWrite(&wrapper, name, &error) == &wrapper);
    Require(wrapper.file != nullptr && error == -5);
    Require(ReadWhole(name).empty());
    Require(_ZN6webrtc11FileWrapper5WriteEPKvm_nid_postfix(&wrapper, "wav", 3));
    Require(_ZN6webrtc11FileWrapper5CloseEv_nid_postfix(&wrapper));
    Require(ReadWhole(name) == "wav");

    WebRtcFileWrapper noError{};
    Require(OpenWrite(&noError, name + "-plain", nullptr) == &noError && noError.file != nullptr);
    Require(_ZN6webrtc11FileWrapper5CloseEv_nid_postfix(&noError));

    const std::string missingDirectory = UniqueName("dir") + "/file.wav";
    WebRtcFileWrapper failed{reinterpret_cast<FileStream*>(0x1)};
    Require(OpenWrite(&failed, missingDirectory, &error) == &failed);
    Require(failed.file == nullptr && error == 2);
    error = -5;
    Require(OpenWrite(&failed, missingDirectory, nullptr) == &failed && failed.file == nullptr && error == -5);

    GuardedPages pages;
    RequireFault([&] { OpenWrite(&failed, missingDirectory, reinterpret_cast<std::int32_t*>(pages.ReadOnly())); });
    const std::string unwritable = name + "-unwritable";
    RequireFault([&] { OpenWrite(reinterpret_cast<WebRtcFileWrapper*>(pages.ReadOnly()), unwritable, &error); });
    Require(std::filesystem::exists(unwritable));
    RequireFault([&] { OpenWrite(nullptr, unwritable, &error); });
    RequireFault([&] { _ZN6webrtc11FileWrapper13OpenWriteOnlyENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEEPi_nid_postfix(&failed, reinterpret_cast<const char*>(pages.Guard()) - 1, 2, &error); });
    RequireCheckFailure([&] { OpenWrite(&failed, std::string_view("x\0y", 3), &error); }, "NUL character");
    std::error_code removeError;
    std::filesystem::remove(name, removeError);
    std::filesystem::remove(name + "-plain", removeError);
    std::filesystem::remove(unwritable, removeError);
}

}

int main() {
    const std::array<void*, 10> api {
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());
    TestPcm();
    TestFloat();
    TestEightBit();
    TestRejected();
    TestReaderFaults();
    TestOpenWriteOnly();
    return 0;
}
