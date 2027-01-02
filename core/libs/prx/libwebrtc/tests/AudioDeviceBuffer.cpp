#include "prx/libwebrtc/libwebrtc.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc AudioDeviceBuffer check failed at line %u\n", location.line());
    std::abort();
}

constexpr std::size_t kStorageSize = 384;

struct alignas(8) Storage {
    unsigned char bytes[kStorageSize];
};

struct GuardedPage {
    void* base = nullptr;
    std::size_t size = 0;

    GuardedPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        base = VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
#else
        size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        base = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (base == MAP_FAILED) base = nullptr;
#endif
        Require(base != nullptr);
    }

    ~GuardedPage() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, size);
#endif
    }

    GuardedPage(const GuardedPage&) = delete;
    GuardedPage& operator=(const GuardedPage&) = delete;

    template<typename T> T* As() const { return static_cast<T*>(base); }

    void SetReadOnly() const {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(base, size, PAGE_READONLY, &previous) != 0);
#else
        Require(mprotect(base, size, PROT_READ) == 0);
#endif
    }

    void SetInaccessible() const {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(base, size, PAGE_NOACCESS, &previous) != 0);
#else
        Require(mprotect(base, size, PROT_NONE) == 0);
#endif
    }
};

WebRtcAudioDeviceBuffer* Fill(Storage& storage) {
    std::memset(storage.bytes, 0xA5, sizeof(storage.bytes));
    auto* buffer = reinterpret_cast<WebRtcAudioDeviceBuffer*>(storage.bytes);
    buffer->playing = false;
    buffer->recording = false;
    return buffer;
}

void RequireOnlyChanged(const Storage& before, const Storage& after, std::size_t offset, std::size_t size) {
    for (std::size_t index = 0; index < kStorageSize; ++index) {
        if (index >= offset && index < offset + size) continue;
        Require(after.bytes[index] == before.bytes[index]);
    }
}

void TestSampleRatesAndChannels() {
    Storage storage;
    WebRtcAudioDeviceBuffer* buffer = Fill(storage);
    Storage before = storage;
    Require(_ZN6webrtc17AudioDeviceBuffer22SetRecordingSampleRateEj_nid_postfix(buffer, 48000) == 0);
    std::uint32_t rate = 0;
    std::memcpy(&rate, storage.bytes + 40, sizeof(rate));
    Require(rate == 48000);
    RequireOnlyChanged(before, storage, 40, 4);

    buffer = Fill(storage);
    before = storage;
    Require(_ZN6webrtc17AudioDeviceBuffer20SetPlayoutSampleRateEj_nid_postfix(buffer, 0xFFFFFFFFu) == 0);
    std::memcpy(&rate, storage.bytes + 44, sizeof(rate));
    Require(rate == 0xFFFFFFFFu);
    RequireOnlyChanged(before, storage, 44, 4);

    buffer = Fill(storage);
    before = storage;
    Require(_ZN6webrtc17AudioDeviceBuffer20SetRecordingChannelsEm_nid_postfix(buffer, 0x100000002ull) == 0);
    std::uint64_t channels = 0;
    std::memcpy(&channels, storage.bytes + 48, sizeof(channels));
    Require(channels == 0x100000002ull);
    RequireOnlyChanged(before, storage, 48, 8);

    buffer = Fill(storage);
    before = storage;
    Require(_ZN6webrtc17AudioDeviceBuffer18SetPlayoutChannelsEm_nid_postfix(buffer, 0) == 0);
    std::memcpy(&channels, storage.bytes + 56, sizeof(channels));
    Require(channels == 0);
    RequireOnlyChanged(before, storage, 56, 8);
}

void TestRegisterAudioCallback() {
    Storage storage;
    WebRtcAudioDeviceBuffer* buffer = Fill(storage);
    auto* callback = reinterpret_cast<WebRtcAudioTransport*>(storage.bytes + 128);
    Storage before = storage;
    Require(_ZN6webrtc17AudioDeviceBuffer21RegisterAudioCallbackEPNS_14AudioTransportE_nid_postfix(buffer, callback) == 0);
    Require(buffer->audioTransportCallback == callback);
    RequireOnlyChanged(before, storage, 32, 8);
    Require(_ZN6webrtc17AudioDeviceBuffer21RegisterAudioCallbackEPNS_14AudioTransportE_nid_postfix(buffer, nullptr) == 0);
    Require(buffer->audioTransportCallback == nullptr);
    RequireOnlyChanged(before, storage, 32, 8);

    buffer = Fill(storage);
    buffer->playing = true;
    before = storage;
    Require(_ZN6webrtc17AudioDeviceBuffer21RegisterAudioCallbackEPNS_14AudioTransportE_nid_postfix(buffer, callback) == -1);
    RequireOnlyChanged(before, storage, 0, 0);

    buffer = Fill(storage);
    buffer->recording = true;
    before = storage;
    Require(_ZN6webrtc17AudioDeviceBuffer21RegisterAudioCallbackEPNS_14AudioTransportE_nid_postfix(buffer, callback) == -1);
    RequireOnlyChanged(before, storage, 0, 0);
}

void FillFlags(Storage& storage, bool playing, bool recording) {
    std::memset(storage.bytes, 0xA5, sizeof(storage.bytes));
    auto* buffer = reinterpret_cast<WebRtcAudioDeviceBuffer*>(storage.bytes);
    buffer->playing = playing;
    buffer->recording = recording;
}

void RequireOnlyOffsetChanged(const Storage& before, const Storage& after, std::size_t offset) {
    RequireOnlyChanged(before, after, offset, 1);
}

void TestStartStopPlayout() {
    Storage storage;
    FillFlags(storage, false, false);
    auto* buffer = reinterpret_cast<WebRtcAudioDeviceBuffer*>(storage.bytes);

    Storage before = storage;
    Require(_ZN6webrtc17AudioDeviceBuffer12StartPlayoutEv_nid_postfix(buffer) == 0);
    Require(buffer->playing);
    Require(!buffer->recording);
    RequireOnlyOffsetChanged(before, storage, 64);

    before = storage;
    Require(_ZN6webrtc17AudioDeviceBuffer12StartPlayoutEv_nid_postfix(buffer) == 0);
    Require(buffer->playing);
    RequireOnlyOffsetChanged(before, storage, 64);

    before = storage;
    Require(_ZN6webrtc17AudioDeviceBuffer11StopPlayoutEv_nid_postfix(buffer) == 0);
    Require(!buffer->playing);
    Require(!buffer->recording);
    RequireOnlyOffsetChanged(before, storage, 64);

    before = storage;
    Require(_ZN6webrtc17AudioDeviceBuffer11StopPlayoutEv_nid_postfix(buffer) == 0);
    Require(!buffer->playing);
    RequireOnlyOffsetChanged(before, storage, 64);

    FillFlags(storage, true, false);
    before = storage;
    Require(_ZN6webrtc17AudioDeviceBuffer12StartPlayoutEv_nid_postfix(buffer) == 0);
    Require(buffer->playing);
    RequireOnlyOffsetChanged(before, storage, 64);

    FillFlags(storage, false, true);
    before = storage;
    Require(_ZN6webrtc17AudioDeviceBuffer11StopPlayoutEv_nid_postfix(buffer) == 0);
    Require(!buffer->playing);
    Require(buffer->recording);
    RequireOnlyOffsetChanged(before, storage, 64);
}

void TestStartStopRecording() {
    Storage storage;
    FillFlags(storage, false, false);
    auto* buffer = reinterpret_cast<WebRtcAudioDeviceBuffer*>(storage.bytes);

    Storage before = storage;
    Require(_ZN6webrtc17AudioDeviceBuffer14StartRecordingEv_nid_postfix(buffer) == 0);
    Require(buffer->recording);
    Require(!buffer->playing);
    RequireOnlyOffsetChanged(before, storage, 65);

    before = storage;
    Require(_ZN6webrtc17AudioDeviceBuffer14StartRecordingEv_nid_postfix(buffer) == 0);
    Require(buffer->recording);
    RequireOnlyOffsetChanged(before, storage, 65);

    before = storage;
    Require(_ZN6webrtc17AudioDeviceBuffer13StopRecordingEv_nid_postfix(buffer) == 0);
    Require(!buffer->recording);
    Require(!buffer->playing);
    RequireOnlyOffsetChanged(before, storage, 65);

    before = storage;
    Require(_ZN6webrtc17AudioDeviceBuffer13StopRecordingEv_nid_postfix(buffer) == 0);
    Require(!buffer->recording);
    RequireOnlyOffsetChanged(before, storage, 65);

    FillFlags(storage, false, true);
    before = storage;
    Require(_ZN6webrtc17AudioDeviceBuffer14StartRecordingEv_nid_postfix(buffer) == 0);
    Require(buffer->recording);
    RequireOnlyOffsetChanged(before, storage, 65);

    FillFlags(storage, true, false);
    before = storage;
    Require(_ZN6webrtc17AudioDeviceBuffer13StopRecordingEv_nid_postfix(buffer) == 0);
    Require(!buffer->recording);
    Require(buffer->playing);
    RequireOnlyOffsetChanged(before, storage, 65);
}

void TestPlayoutAndRecordingAreIndependent() {
    Storage storage;
    FillFlags(storage, false, false);
    auto* buffer = reinterpret_cast<WebRtcAudioDeviceBuffer*>(storage.bytes);

    Require(_ZN6webrtc17AudioDeviceBuffer12StartPlayoutEv_nid_postfix(buffer) == 0);
    Require(_ZN6webrtc17AudioDeviceBuffer14StartRecordingEv_nid_postfix(buffer) == 0);
    Require(buffer->playing);
    Require(buffer->recording);

    Storage before = storage;
    Require(_ZN6webrtc17AudioDeviceBuffer12StartPlayoutEv_nid_postfix(buffer) == 0);
    RequireOnlyOffsetChanged(before, storage, 64);

    Require(_ZN6webrtc17AudioDeviceBuffer11StopPlayoutEv_nid_postfix(buffer) == 0);
    Require(!buffer->playing);
    Require(buffer->recording);

    Require(_ZN6webrtc17AudioDeviceBuffer13StopRecordingEv_nid_postfix(buffer) == 0);
    Require(!buffer->playing);
    Require(!buffer->recording);
}

template <typename Call>
void RequireInvalidArgument(Call call) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return;
    }
    Require(false);
}

template <typename Call>
void RequireInvalidArgumentKeepingErrno(Call call, std::source_location location = std::source_location::current()) {
    errno = 71;
    try {
        call();
    } catch (const std::invalid_argument&) {
        Require(errno == 71, location);
        return;
    }
    Require(false, location);
}

void TestNullBufferThrows() {
    RequireInvalidArgument([] { _ZN6webrtc17AudioDeviceBuffer22SetRecordingSampleRateEj_nid_postfix(nullptr, 16000); });
    RequireInvalidArgument([] { _ZN6webrtc17AudioDeviceBuffer20SetPlayoutSampleRateEj_nid_postfix(nullptr, 16000); });
    RequireInvalidArgument([] { _ZN6webrtc17AudioDeviceBuffer20SetRecordingChannelsEm_nid_postfix(nullptr, 1); });
    RequireInvalidArgument([] { _ZN6webrtc17AudioDeviceBuffer18SetPlayoutChannelsEm_nid_postfix(nullptr, 1); });
    RequireInvalidArgument([] { _ZN6webrtc17AudioDeviceBuffer21RegisterAudioCallbackEPNS_14AudioTransportE_nid_postfix(nullptr, nullptr); });
    RequireInvalidArgument([] { _ZN6webrtc17AudioDeviceBuffer12StartPlayoutEv_nid_postfix(nullptr); });
    RequireInvalidArgument([] { _ZN6webrtc17AudioDeviceBuffer11StopPlayoutEv_nid_postfix(nullptr); });
    RequireInvalidArgument([] { _ZN6webrtc17AudioDeviceBuffer14StartRecordingEv_nid_postfix(nullptr); });
    RequireInvalidArgument([] { _ZN6webrtc17AudioDeviceBuffer13StopRecordingEv_nid_postfix(nullptr); });
}

void RequireUnreadableBufferThrows(WebRtcAudioDeviceBuffer* buffer) {
    RequireInvalidArgumentKeepingErrno([&] { _ZN6webrtc17AudioDeviceBuffer22SetRecordingSampleRateEj_nid_postfix(buffer, 16000); });
    RequireInvalidArgumentKeepingErrno([&] { _ZN6webrtc17AudioDeviceBuffer20SetPlayoutSampleRateEj_nid_postfix(buffer, 16000); });
    RequireInvalidArgumentKeepingErrno([&] { _ZN6webrtc17AudioDeviceBuffer20SetRecordingChannelsEm_nid_postfix(buffer, 1); });
    RequireInvalidArgumentKeepingErrno([&] { _ZN6webrtc17AudioDeviceBuffer18SetPlayoutChannelsEm_nid_postfix(buffer, 1); });
    RequireInvalidArgumentKeepingErrno([&] { _ZN6webrtc17AudioDeviceBuffer21RegisterAudioCallbackEPNS_14AudioTransportE_nid_postfix(buffer, nullptr); });
    RequireInvalidArgumentKeepingErrno([&] { _ZN6webrtc17AudioDeviceBuffer12StartPlayoutEv_nid_postfix(buffer); });
    RequireInvalidArgumentKeepingErrno([&] { _ZN6webrtc17AudioDeviceBuffer11StopPlayoutEv_nid_postfix(buffer); });
    RequireInvalidArgumentKeepingErrno([&] { _ZN6webrtc17AudioDeviceBuffer14StartRecordingEv_nid_postfix(buffer); });
    RequireInvalidArgumentKeepingErrno([&] { _ZN6webrtc17AudioDeviceBuffer13StopRecordingEv_nid_postfix(buffer); });
}

void TestUnreadableBuffer() {
    RequireUnreadableBufferThrows(reinterpret_cast<WebRtcAudioDeviceBuffer*>(static_cast<std::uintptr_t>(0x10)));
    GuardedPage page;
    page.SetInaccessible();
    RequireUnreadableBufferThrows(page.As<WebRtcAudioDeviceBuffer>());
}

void TestReadOnlyBuffer() {
    {
        GuardedPage page;
        auto* buffer = page.As<WebRtcAudioDeviceBuffer>();
        std::memset(buffer, 0xA5, sizeof(*buffer));
        buffer->playing = false;
        buffer->recording = false;
        const WebRtcAudioDeviceBuffer saved = *buffer;
        page.SetReadOnly();
        RequireInvalidArgumentKeepingErrno([&] { _ZN6webrtc17AudioDeviceBuffer22SetRecordingSampleRateEj_nid_postfix(buffer, 48000); });
        RequireInvalidArgumentKeepingErrno([&] { _ZN6webrtc17AudioDeviceBuffer20SetPlayoutSampleRateEj_nid_postfix(buffer, 48000); });
        RequireInvalidArgumentKeepingErrno([&] { _ZN6webrtc17AudioDeviceBuffer20SetRecordingChannelsEm_nid_postfix(buffer, 2); });
        RequireInvalidArgumentKeepingErrno([&] { _ZN6webrtc17AudioDeviceBuffer18SetPlayoutChannelsEm_nid_postfix(buffer, 2); });
        RequireInvalidArgumentKeepingErrno([&] { _ZN6webrtc17AudioDeviceBuffer21RegisterAudioCallbackEPNS_14AudioTransportE_nid_postfix(buffer, nullptr); });
        Require(std::memcmp(buffer, &saved, sizeof(saved)) == 0);
    }
    for (const bool flags : {false, true}) {
        GuardedPage page;
        auto* buffer = page.As<WebRtcAudioDeviceBuffer>();
        std::memset(buffer, 0xA5, sizeof(*buffer));
        buffer->playing = flags;
        buffer->recording = flags;
        const WebRtcAudioDeviceBuffer saved = *buffer;
        page.SetReadOnly();
        if (flags) {
            errno = 71;
            Require(_ZN6webrtc17AudioDeviceBuffer12StartPlayoutEv_nid_postfix(buffer) == 0);
            Require(errno == 71);
            Require(_ZN6webrtc17AudioDeviceBuffer14StartRecordingEv_nid_postfix(buffer) == 0);
            Require(errno == 71);
            RequireInvalidArgumentKeepingErrno([&] { _ZN6webrtc17AudioDeviceBuffer11StopPlayoutEv_nid_postfix(buffer); });
            RequireInvalidArgumentKeepingErrno([&] { _ZN6webrtc17AudioDeviceBuffer13StopRecordingEv_nid_postfix(buffer); });
        } else {
            RequireInvalidArgumentKeepingErrno([&] { _ZN6webrtc17AudioDeviceBuffer12StartPlayoutEv_nid_postfix(buffer); });
            RequireInvalidArgumentKeepingErrno([&] { _ZN6webrtc17AudioDeviceBuffer14StartRecordingEv_nid_postfix(buffer); });
            errno = 71;
            Require(_ZN6webrtc17AudioDeviceBuffer11StopPlayoutEv_nid_postfix(buffer) == 0);
            Require(errno == 71);
            Require(_ZN6webrtc17AudioDeviceBuffer13StopRecordingEv_nid_postfix(buffer) == 0);
            Require(errno == 71);
        }
        Require(std::memcmp(buffer, &saved, sizeof(saved)) == 0);
    }
}

}

int main() {
    TestSampleRatesAndChannels();
    TestRegisterAudioCallback();
    TestStartStopPlayout();
    TestStartStopRecording();
    TestPlayoutAndRecordingAreIndependent();
    TestNullBufferThrows();
    TestUnreadableBuffer();
    TestReadOnlyBuffer();
    return 0;
}
