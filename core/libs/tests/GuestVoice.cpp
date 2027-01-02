#include "prx/libSceVoice/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int NotInitialized = static_cast<int>(0x804E0801u);
constexpr int AlreadyInitialized = static_cast<int>(0x804E0802u);

void Require(bool value) { if (!value) std::abort(); }

template <typename TFunction>
void RequireThrows(TFunction function) {
    try { function(); } catch (const std::logic_error&) { return; }
    std::abort();
}

void TestNotInitialized() {
    Require(sceVoiceStart(nullptr) == NotInitialized);
    VoiceStartParam start{};
    Require(sceVoiceStart(&start) == NotInitialized);
    Require(sceVoiceCreatePort(nullptr, nullptr) == NotInitialized);
    VoicePortParam badType{};
    badType.port_type = 99;
    std::uint32_t id = 0xA5A5A5A5u;
    Require(sceVoiceCreatePort(&id, &badType) == NotInitialized);
    VoicePortParam param{};
    param.port_type = 3;
    Require(sceVoiceCreatePort(&id, &param) == NotInitialized);
    Require(id == 0xA5A5A5A5u);
    Require(sceVoiceGetPortInfo(0, nullptr) == NotInitialized);
    Require(sceVoiceGetPortInfo(128, nullptr) == NotInitialized);
    Require(sceVoiceReadFromOPort(0, nullptr, nullptr) == NotInitialized);
    Require(sceVoiceReadFromOPort(128, nullptr, nullptr) == NotInitialized);
    Require(sceVoiceWriteToIPort(0, nullptr, nullptr, 0) == NotInitialized);
    Require(sceVoiceWriteToIPort(128, nullptr, nullptr, 0) == NotInitialized);
    VoicePortInfo info{};
    std::memset(&info, 0xA5, sizeof(info));
    VoicePortInfo sentinel = info;
    Require(sceVoiceGetPortInfo(0, &info) == NotInitialized);
    Require(std::memcmp(&info, &sentinel, sizeof(info)) == 0);
    Require(sceVoicePausePortAll() == NotInitialized);
    Require(sceVoiceResumePortAll() == NotInitialized);
    Require(sceVoiceSetMuteFlagAll(true) == NotInitialized);
    Require(sceVoiceSetBitRate(0, 16000) == NotInitialized);
    Require(sceVoiceUpdatePort(0, nullptr) == NotInitialized);
}

std::uint32_t CreatePort(std::int32_t type, float volume) {
    VoicePortParam param{};
    param.port_type = type;
    param.volume = volume;
    if (type == 2 || type == 4) param.voice.bitrate = 16000;
    if (type == 1 || type == 3) {
        param.pcmaudio.buffer_size = 1024;
        param.pcmaudio.sample_rate = 16000;
    }
    if (type == 5) param.device.type = 2;
    std::uint32_t id = 0;
    Require(sceVoiceCreatePort(&id, &param) == 0);
    return id;
}

void TestGetPortInfoOutputBounds() {
    constexpr std::int32_t InvalidArgument = static_cast<std::int32_t>(0x804e0805u);
    constexpr std::int32_t NeverStarted = static_cast<std::int32_t>(0x804e080au);
    constexpr std::uint8_t Sentinel = 0xa5u;
    constexpr std::size_t MetricsOffset = offsetof(VoicePortInfo, byte_count);
    constexpr std::size_t MetricsEnd = MetricsOffset + sizeof(std::uint32_t) * 2;
    static_assert(sizeof(VoicePortInfo) == 32);
    static_assert(MetricsOffset == 16);

    struct MappedPages {
        std::byte* base = nullptr;
        std::size_t pageBytes = 0;

        explicit MappedPages(bool readOnly) {
#ifdef _WIN32
            SYSTEM_INFO info{};
            GetSystemInfo(&info);
            pageBytes = info.dwPageSize;
            base = static_cast<std::byte*>(VirtualAlloc(nullptr, 2 * pageBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
            Require(base != nullptr);
            DWORD oldProtect = 0;
            Require(VirtualProtect(base + pageBytes, pageBytes, PAGE_NOACCESS, &oldProtect) != 0);
            if (readOnly) {
                std::memset(base, Sentinel, pageBytes);
                Require(VirtualProtect(base, pageBytes, PAGE_READONLY, &oldProtect) != 0);
            }
#else
            const long pageSize = sysconf(_SC_PAGESIZE);
            Require(pageSize > 0);
            pageBytes = static_cast<std::size_t>(pageSize);
            void* mapping = mmap(nullptr, 2 * pageBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            Require(mapping != MAP_FAILED);
            base = static_cast<std::byte*>(mapping);
            Require(mprotect(base + pageBytes, pageBytes, PROT_NONE) == 0);
            if (readOnly) {
                std::memset(base, Sentinel, pageBytes);
                Require(mprotect(base, pageBytes, PROT_READ) == 0);
            }
#endif
        }

        ~MappedPages() {
#ifdef _WIN32
            Require(VirtualFree(base, 0, MEM_RELEASE) != 0);
#else
            Require(munmap(base, 2 * pageBytes) == 0);
#endif
        }

        bool IsFilled(std::size_t offset, std::size_t length, std::uint8_t value) const {
            for (std::size_t i = 0; i < length; ++i) {
                if (static_cast<std::uint8_t>(base[offset + i]) != value) return false;
            }
            return true;
        }
    };

    MappedPages guarded(false);
    MappedPages readOnly(true);

    VoiceInitParam init{};
    init.app_type = 0x10000000;
    Require(sceVoiceInit(&init, 100) == 0);
    const auto port = CreatePort(2, 0.5f);

    for (const std::size_t visible : {std::size_t{1}, std::size_t{16}, sizeof(VoicePortInfo) - 1}) {
        const std::size_t offset = guarded.pageBytes - visible;
        std::memset(guarded.base + offset, Sentinel, visible);
        errno = 71;
        Require(sceVoiceGetPortInfo(port, reinterpret_cast<VoicePortInfo*>(guarded.base + offset)) == InvalidArgument);
        Require(errno == 71);
        Require(guarded.IsFilled(offset, visible, Sentinel));
    }

    errno = 71;
    Require(sceVoiceGetPortInfo(port, reinterpret_cast<VoicePortInfo*>(readOnly.base)) == InvalidArgument);
    Require(errno == 71);
    Require(readOnly.IsFilled(0, sizeof(VoicePortInfo), Sentinel));

    const std::size_t exactOffset = guarded.pageBytes - sizeof(VoicePortInfo);
    std::memset(guarded.base + exactOffset, Sentinel, sizeof(VoicePortInfo));
    errno = 71;
    Require(sceVoiceGetPortInfo(port, reinterpret_cast<VoicePortInfo*>(guarded.base + exactOffset)) == NeverStarted);
    Require(errno == 71);
    Require(guarded.IsFilled(exactOffset, sizeof(VoicePortInfo), 0));

    std::vector<std::byte> memory(0x40000);
    VoiceStartParam start{};
    start.container = memory.data();
    start.mem_size = static_cast<std::uint32_t>(memory.size());
    Require(sceVoiceStart(&start) == 0);

    for (const std::size_t visible : {std::size_t{4}, std::size_t{12}, std::size_t{16}, std::size_t{20}}) {
        const std::size_t offset = guarded.pageBytes - visible;
        std::memset(guarded.base + offset, Sentinel, visible);
        errno = 71;
        Require(sceVoiceGetPortInfo(port, reinterpret_cast<VoicePortInfo*>(guarded.base + offset)) == InvalidArgument);
        Require(errno == 71);
        Require(guarded.IsFilled(offset, visible, Sentinel));
    }

    errno = 71;
    Require(sceVoiceGetPortInfo(port, reinterpret_cast<VoicePortInfo*>(readOnly.base)) == InvalidArgument);
    Require(errno == 71);
    Require(readOnly.IsFilled(0, sizeof(VoicePortInfo), Sentinel));

    errno = 71;
    Require(sceVoiceGetPortInfo(port, reinterpret_cast<VoicePortInfo*>(std::numeric_limits<std::uintptr_t>::max() - 8)) == InvalidArgument);
    Require(errno == 71);

    const std::size_t partialFitOffset = guarded.pageBytes - MetricsEnd;
    std::memset(guarded.base + partialFitOffset, Sentinel, MetricsEnd);
    errno = 71;
    Require(sceVoiceGetPortInfo(port, reinterpret_cast<VoicePortInfo*>(guarded.base + partialFitOffset)) == 0);
    Require(errno == 71);
    std::int32_t portType = 0;
    std::int32_t state = 0;
    std::uint32_t byteCount = 1;
    std::uint32_t frameSize = 0;
    std::memcpy(&portType, guarded.base + partialFitOffset, sizeof(portType));
    std::memcpy(&state, guarded.base + partialFitOffset + sizeof(portType), sizeof(state));
    std::memcpy(&byteCount, guarded.base + partialFitOffset + MetricsOffset, sizeof(byteCount));
    std::memcpy(&frameSize, guarded.base + partialFitOffset + MetricsOffset + sizeof(byteCount), sizeof(frameSize));
    Require(portType == 2 && state == 1 && byteCount == 0 && frameSize == 20);
    Require(guarded.IsFilled(partialFitOffset + offsetof(VoicePortInfo, edge), sizeof(std::uint32_t*), Sentinel));

    std::memset(guarded.base + exactOffset, Sentinel, sizeof(VoicePortInfo));
    errno = 71;
    Require(sceVoiceGetPortInfo(port, reinterpret_cast<VoicePortInfo*>(guarded.base + exactOffset)) == 0);
    Require(errno == 71);
    VoicePortInfo exactInfo{};
    std::memcpy(&exactInfo, guarded.base + exactOffset, sizeof(exactInfo));
    Require(exactInfo.port_type == 2 && exactInfo.state == 1 && exactInfo.byte_count == 0 && exactInfo.frame_size == 20);
    Require(guarded.IsFilled(exactOffset + offsetof(VoicePortInfo, edge), sizeof(exactInfo.edge), Sentinel));
    Require(guarded.IsFilled(exactOffset + offsetof(VoicePortInfo, edge_count), sizeof(exactInfo.edge_count) + sizeof(exactInfo.reserved), Sentinel));

    Require(sceVoiceEnd_nid_postfix() == 0);
}

} // namespace

int main() {
    TestNotInitialized();
    constexpr auto notInitialized = static_cast<std::int32_t>(0x804e0801u);
    constexpr auto invalidPort = static_cast<std::int32_t>(0x804e0804u);
    constexpr auto invalidArgument = static_cast<std::int32_t>(0x804e0805u);
    constexpr auto portNotFound = static_cast<std::int32_t>(0x804e0807u);
    Require(sceVoiceGetVolume(128, nullptr) == notInitialized);
    Require(sceVoiceGetBitRate(128, nullptr) == notInitialized);
    Require(sceVoiceGetMemorySize(0, 0, 0, 0, 0, 0, 0, 0, 0, nullptr) == notInitialized);
    Require(sceVoiceGetMuteFlag(128, nullptr) == notInitialized);
    Require(sceVoiceSetVolume(128, 1.0f) == notInitialized);
    Require(sceVoiceSetMuteFlag(128, 1) == notInitialized);
    Require(sceVoiceDeletePort(128) == notInitialized);
    Require(sceVoiceDeletePort(0) == notInitialized);
    Require(sceVoiceConnectIPortToOPort(0, 1) == notInitialized);
    Require(sceVoiceDisconnectIPortFromOPort(0, 0) == notInitialized);
    Require(sceVoiceDisconnectIPortFromOPort(1, 2) == notInitialized);
    Require(sceVoiceDisconnectIPortFromOPort(127, 127) == notInitialized);
    Require(sceVoiceDisconnectIPortFromOPort(128, 0) == notInitialized);
    Require(sceVoiceDisconnectIPortFromOPort(0xFFFFFFFFu, 0xFFFFFFFFu) == notInitialized);
    Require(sceVoiceResetPort(0) == notInitialized);
    Require(sceVoicePausePort(0) == notInitialized);
    Require(sceVoiceResumePort(0) == notInitialized);
    Require(sceVoiceGetResourceInfo(nullptr) == notInitialized);
    Require(sceVoiceEnableChat() == notInitialized);
    Require(sceVoiceDisableChat() == notInitialized);
    Require(sceVoiceSetThreadsParams(nullptr) == notInitialized);
    VoiceThreadsParams threads{};
    Require(sceVoiceSetThreadsParams(&threads) == notInitialized);
    VoiceInitParam init{};
    Require(sceVoiceInit(nullptr, 100) == invalidArgument);
    errno = 71;
    Require(sceVoiceInit(reinterpret_cast<const VoiceInitParam*>(0x10), 100) == invalidArgument);
    Require(errno == 71);
#ifdef _WIN32
    SYSTEM_INFO pageInfo{};
    GetSystemInfo(&pageInfo);
    const std::size_t pageBytes = pageInfo.dwPageSize;
    auto* const pages = static_cast<char*>(VirtualAlloc(nullptr, 2 * pageBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr);
    DWORD oldProtect = 0;
    Require(VirtualProtect(pages + pageBytes, pageBytes, PAGE_NOACCESS, &oldProtect) != 0);
#else
    const long pageSize = sysconf(_SC_PAGESIZE);
    Require(pageSize > 0);
    const auto pageBytes = static_cast<std::size_t>(pageSize);
    auto* const pages = static_cast<char*>(mmap(nullptr, 2 * pageBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(pages != MAP_FAILED);
    Require(mprotect(pages + pageBytes, pageBytes, PROT_NONE) == 0);
#endif
    char* const tail = pages + pageBytes - sizeof(std::int32_t);
    const auto* const tailParam = reinterpret_cast<const VoiceInitParam*>(tail);
    const std::int32_t invalidType = 1;
    std::memcpy(tail, &invalidType, sizeof(invalidType));
    errno = 71;
    Require(sceVoiceInit(tailParam, 100) == invalidArgument);
    Require(errno == 71);
    const std::int32_t validType = 0x10000000;
    std::memcpy(tail, &validType, sizeof(validType));
    errno = 71;
    Require(sceVoiceInit(tailParam, 100) == 0);
    Require(errno == 71);
    Require(sceVoiceEnd_nid_postfix() == 0);
#ifdef _WIN32
    Require(VirtualFree(pages, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(pages, 2 * pageBytes) == 0);
#endif
    for (const auto mode : {-1, 0, 1, 3, 5, 0x07ffffff, 0x08000001, 0x10000001, 0x20000001, INT32_MAX}) {
        init.app_type = mode;
        Require(sceVoiceInit(&init, 100) == invalidArgument);
        Require(sceVoiceGetResourceInfo(nullptr) == notInitialized);
    }
    init.app_type = 0x10000000;
    for (const auto version : {-1, 0, 99, 101, INT32_MAX}) {
        Require(sceVoiceInit(&init, version) == invalidArgument);
        Require(sceVoiceGetResourceInfo(nullptr) == notInitialized);
    }
    VoiceStartParam start{};
    Require(sceVoiceStart(nullptr) == notInitialized);
    Require(sceVoiceStart(&start) == notInitialized);
    Require(sceVoiceStop() == notInitialized);
    Require(sceVoiceEnd_nid_postfix() == notInitialized);
    std::vector<std::byte> voiceMemory(0xc0000);
    Require(sceVoiceInit(&init, 100) == 0);
    Require(sceVoiceInit(nullptr, 0) == static_cast<std::int32_t>(0x804e0802u));
    Require(sceVoiceInit(&init, 100) == static_cast<std::int32_t>(0x804e0802u));
    Require(sceVoiceSetThreadsParams(nullptr) == invalidArgument);
    Require(sceVoiceSetThreadsParams(&threads) == 0);
    threads.mode = 2;
    Require(sceVoiceSetThreadsParams(&threads) == invalidArgument);
    threads.mode = UINT32_MAX;
    Require(sceVoiceSetThreadsParams(&threads) == invalidArgument);
    threads.mode = 1;
    RequireThrows([&] { sceVoiceSetThreadsParams(&threads); });
    VoiceThreadsParams scheduled{1, 700, 0x7f, 700, 0, 0x7f, 700, 0, 0x7f};
    Require(sceVoiceSetThreadsParams(&scheduled) == 0);
    scheduled = {1, 256, 0x1fff, 767, 0, 1, 512, 0, 0x1000};
    Require(sceVoiceSetThreadsParams(&scheduled) == 0);
    for (const auto priority : {255, 768, 0, -1}) {
        for (int slot = 0; slot < 3; ++slot) {
            VoiceThreadsParams outside{1, 700, 0x7f, 700, 0, 0x7f, 700, 0, 0x7f};
            (slot == 0 ? outside.firstPriority : slot == 1 ? outside.secondPriority : outside.thirdPriority) = priority;
            RequireThrows([&] { sceVoiceSetThreadsParams(&outside); });
        }
    }
    for (const std::uint64_t affinity : {std::uint64_t{0}, std::uint64_t{0x2000}, std::uint64_t{0x3fff}, UINT64_MAX}) {
        for (int slot = 0; slot < 3; ++slot) {
            VoiceThreadsParams outside{1, 700, 0x7f, 700, 0, 0x7f, 700, 0, 0x7f};
            (slot == 0 ? outside.firstAffinity : slot == 1 ? outside.secondAffinity : outside.thirdAffinity) = affinity;
            RequireThrows([&] { sceVoiceSetThreadsParams(&outside); });
        }
    }
    threads.mode = 0;
    Require(sceVoiceStart(nullptr) == invalidArgument);
    Require(sceVoiceStart(&start) == invalidArgument);
    start.container = voiceMemory.data();
    Require(sceVoiceStart(&start) == static_cast<std::int32_t>(0x804e0806u));
    start.mem_size = 0x40000;
    Require(sceVoiceStart(&start) == 0);
    start.mem_size = 0;
    Require(sceVoiceStart(&start) == 0);
    Require(sceVoiceStart(nullptr) == invalidArgument);
    start.container = nullptr;
    Require(sceVoiceStart(&start) == invalidArgument);
    start.container = voiceMemory.data();
    start.mem_size = 0x40000;
    Require(sceVoiceSetThreadsParams(nullptr) == invalidArgument);
    Require(sceVoiceSetThreadsParams(&threads) == static_cast<std::int32_t>(0x804e080bu));
    scheduled = {1, 700, 0x7f, 700, 0, 0x7f, 700, 0, 0x7f};
    Require(sceVoiceSetThreadsParams(&scheduled) == static_cast<std::int32_t>(0x804e080bu));
    Require(sceVoiceGetResourceInfo(nullptr) == invalidArgument);
    Require(sceVoiceGetMemorySize(0, 0, 0, 0, 0, 0, 0, 0, 0, nullptr) == invalidArgument);
    errno = 71;
    Require(sceVoiceGetMemorySize(0, 0, 0, 0, 0, 0, 0, 0, 0, reinterpret_cast<std::uint32_t*>(0x10)) == invalidArgument);
    Require(errno == 71);
    std::uint32_t memSize = 0x5a5a5a5au;
    Require(sceVoiceGetMemorySize(0, 0, 0, 0, 0, 0, 0, 0, 0, &memSize) == static_cast<std::int32_t>(0x804e080fu) && memSize == 0);
    struct ResourceOutput {
        VoiceResourceInfo info;
        std::uint32_t guard;
    } resourceOutput{{}, 0xa5a5a5a5u};
    Require(sceVoiceGetResourceInfo(&resourceOutput.info) == 0);
    errno = 71;
    Require(sceVoiceGetResourceInfo(reinterpret_cast<VoiceResourceInfo*>(0x10)) == invalidArgument);
    Require(errno == 71);
    Require(resourceOutput.info.maxVoiceInputPorts == 15);
    Require(resourceOutput.info.maxVoiceOutputPorts == 4);
    Require(resourceOutput.info.maxDeviceInputPorts == 4);
    Require(resourceOutput.info.maxDeviceOutputPorts == 4);
    Require(resourceOutput.guard == 0xa5a5a5a5u);
    RequireThrows([] { sceVoiceEnableChat(); });
    RequireThrows([] { sceVoiceDisableChat(); });
    const auto input = CreatePort(2, 0.5f);
    const auto output = CreatePort(3, 0.25f);
    Require(sceVoiceConnectIPortToOPort(input, output) == 0);
    Require(sceVoiceSetMuteFlag(output, true) == 0);
    std::uint32_t portIdForInfo = 0;
    VoicePortInfo before{};
    before.edge = &portIdForInfo;
    before.edge_count = 0x1234;
    before.reserved = 0x5678;
    Require(sceVoiceGetPortInfo(input, &before) == 0);
    Require(before.frame_size == 20 && before.byte_count == 0);
    Require(before.edge == &portIdForInfo && before.edge_count == 0x1234 && before.reserved == 0x5678);
    VoicePortInfo pcmInfo{};
    Require(sceVoiceGetPortInfo(output, &pcmInfo) == 0 && pcmInfo.frame_size == 2);

    Require(sceVoiceResetPort(input) == 0);
    Require(sceVoiceResetPort(output) == 0);
    Require(sceVoiceResetPort(output + 1) == portNotFound);
    Require(sceVoiceResetPort(128) == invalidPort);

    Require(sceVoicePausePort(input) == 0);
    Require(sceVoicePausePort(input) == 0);
    Require(sceVoicePausePort(output) == 0);
    VoicePortInfo paused{};
    Require(sceVoiceGetPortInfo(input, &paused) == 0);
    Require(paused.port_type == before.port_type && paused.state == before.state && paused.frame_size == before.frame_size);
    Require(sceVoiceResumePort(input) == 0);
    Require(sceVoiceResumePort(input) == 0);
    Require(sceVoiceResumePort(output) == 0);
    Require(sceVoicePausePortAll() == 0);
    Require(sceVoicePausePortAll() == 0);
    Require(sceVoiceGetPortInfo(input, &paused) == 0);
    Require(paused.port_type == before.port_type && paused.state == before.state && paused.frame_size == before.frame_size);
    Require(sceVoiceResumePortAll() == 0);
    Require(sceVoiceResumePortAll() == 0);
    Require(sceVoicePausePort(output + 1) == portNotFound);
    Require(sceVoicePausePort(128) == invalidPort);
    Require(sceVoiceResumePort(output + 1) == portNotFound);
    Require(sceVoiceResumePort(128) == invalidPort);

    VoicePortInfo after{};
    Require(sceVoiceGetPortInfo(input, &after) == 0);
    Require(sceVoiceGetPortInfo(input, nullptr) == invalidArgument);
    Require(sceVoiceGetPortInfo(output, nullptr) == invalidArgument);
    Require(after.port_type == before.port_type && after.state == before.state && after.frame_size == before.frame_size);
    float volume = 0;
    bool muted = false;
    Require(sceVoiceGetVolume(output, &volume) == 0 && volume == 0.25f);
    Require(sceVoiceGetMuteFlag(output, &muted) == 0 && muted);
    std::uint8_t data[64]{};
    std::uint32_t size = sizeof(data);
    Require(sceVoiceReadFromOPort(output, nullptr, &size) == invalidArgument);
    Require(sceVoiceReadFromOPort(output, data, nullptr) == invalidArgument);
    Require(sceVoiceReadFromOPort(output, nullptr, nullptr) == invalidArgument);
    Require(sceVoiceReadFromOPort(output, data, &size) == 0 && size == 0);
    size = sizeof(data);
    Require(sceVoiceWriteToIPort(input, nullptr, &size, 0) == invalidArgument);
    Require(sceVoiceWriteToIPort(input, data, nullptr, 0) == invalidArgument);
    Require(sceVoiceWriteToIPort(input, nullptr, nullptr, 0) == invalidArgument);
    Require(sceVoiceWriteToIPort(input, data, &size, 0) == 0 && size == 0);
    Require(sceVoiceDisconnectIPortFromOPort(input, output) == 0);
    Require(sceVoiceDisconnectIPortFromOPort(input, output) == portNotFound);
    Require(sceVoiceDisconnectIPortFromOPort(output, input) == portNotFound);

    Require(sceVoiceGetMuteFlag(input, &muted) == 0 && !muted);
    Require(sceVoiceSetMuteFlagAll(true) == 0);
    Require(sceVoiceGetMuteFlag(input, &muted) == 0 && muted);
    errno = 71;
    Require(sceVoiceGetMuteFlag(input, reinterpret_cast<bool*>(0x10)) == invalidArgument);
    Require(errno == 71);
    Require(sceVoiceSetMuteFlagAll(false) == 0);
    Require(sceVoiceGetMuteFlag(input, &muted) == 0 && !muted);
    Require(sceVoiceGetMuteFlag(output, &muted) == 0 && muted);

    std::uint32_t portBitrate = 0;
    Require(sceVoiceSetBitRate(input, 7300) == 0);
    Require(sceVoiceGetBitRate(input, &portBitrate) == 0 && portBitrate == 7300);
    errno = 71;
    Require(sceVoiceGetBitRate(input, reinterpret_cast<std::uint32_t*>(0x10)) == invalidArgument);
    Require(errno == 71);
    VoicePortInfo rateInfo{};
    Require(sceVoiceGetPortInfo(input, &rateInfo) == 0 && rateInfo.frame_size == 19);
    Require(sceVoiceSetBitRate(output + 1, 7300) == portNotFound);
    Require(sceVoiceSetBitRate(128, 7300) == invalidPort);
    RequireThrows([&] { sceVoiceSetBitRate(output, 7300); });
    RequireThrows([&] { sceVoiceSetBitRate(input, 7301); });
    RequireThrows([&] { sceVoiceSetBitRate(input, 0x80000000u); });
    Require(sceVoiceGetBitRate(input, &portBitrate) == 0 && portBitrate == 7300);

    VoicePortParam update{};
    update.port_type = 2;
    update.mute = 1;
    update.volume = 0.75f;
    update.voice.bitrate = 14400;
    Require(sceVoiceUpdatePort(input, &update) == 0);
    Require(sceVoiceGetMuteFlag(input, &muted) == 0 && muted);
    Require(sceVoiceGetVolume(input, &volume) == 0 && volume == 0.75f);
    errno = 71;
    Require(sceVoiceGetVolume(input, reinterpret_cast<float*>(0x10)) == invalidArgument);
    Require(errno == 71);
    Require(sceVoiceGetBitRate(input, &portBitrate) == 0 && portBitrate == 14400);
    rateInfo.edge = reinterpret_cast<std::uint32_t*>(0x1234);
    rateInfo.edge_count = 0x5a;
    rateInfo.reserved = 0x7b;
    Require(sceVoiceGetPortInfo(input, &rateInfo) == 0 && rateInfo.frame_size == 27);
    Require(rateInfo.edge == reinterpret_cast<std::uint32_t*>(0x1234) && rateInfo.edge_count == 0x5a && rateInfo.reserved == 0x7b);
    errno = 71;
    Require(sceVoiceGetPortInfo(input, reinterpret_cast<VoicePortInfo*>(0x10)) == invalidArgument);
    Require(errno == 71);
    update.voice.bitrate = 1;
    RequireThrows([&] { sceVoiceUpdatePort(input, &update); });
    Require(sceVoiceGetBitRate(input, &portBitrate) == 0 && portBitrate == 14400);
    update.voice.bitrate = 14400;
    update.port_type = 3;
    RequireThrows([&] { sceVoiceUpdatePort(input, &update); });
    RequireThrows([&] { sceVoiceUpdatePort(input, nullptr); });
    Require(sceVoiceUpdatePort(output + 1, &update) == portNotFound);
    Require(sceVoiceUpdatePort(128, &update) == invalidPort);
    VoicePortParam pcm{};
    pcm.port_type = 3;
    pcm.volume = std::numeric_limits<float>::quiet_NaN();
    Require(sceVoiceUpdatePort(output, &pcm) == 0);
    Require(sceVoiceGetMuteFlag(output, &muted) == 0 && !muted);
    Require(sceVoiceGetVolume(output, &volume) == 0 && volume == 0.0f);
    pcm.volume = 0.25f;
    pcm.mute = 1;
    Require(sceVoiceUpdatePort(output, &pcm) == 0);

    Require(sceVoiceSetMuteFlagAll(true) == 0);

    const auto spare = CreatePort(3, 0.25f);
    Require(sceVoiceConnectIPortToOPort(input, spare) == 0);
    Require(sceVoiceDeletePort(spare) == 0);
    Require(sceVoiceDisconnectIPortFromOPort(input, spare) == portNotFound);
    Require(sceVoiceDeletePort(input) == 0);
    Require(sceVoiceResetPort(input) == portNotFound);
    Require(sceVoicePausePort(input) == portNotFound);
    Require(sceVoiceResetPort(output) == 0);
    Require(sceVoiceEnd_nid_postfix() == 0);
    TestNotInitialized();
    Require(sceVoiceResetPort(output) == notInitialized);
    Require(sceVoiceResumePort(output) == notInitialized);
    Require(sceVoiceGetResourceInfo(nullptr) == notInitialized);
    Require(sceVoiceEnableChat() == notInitialized);
    Require(sceVoiceDisableChat() == notInitialized);
    for (const auto mode : {4, 0x08000000, 0x10000000, 0x20000000}) {
        init.app_type = mode;
        Require(sceVoiceInit(&init, 100) == 0);
        const std::uint32_t memorySize = mode == 4 || mode == 0x08000000 ? 0xc0000 : 0x40000;
        start.mem_size = memorySize - 1;
        Require(sceVoiceStart(&start) == static_cast<std::int32_t>(0x804e0806u));
        start.mem_size = memorySize + 1;
        Require(sceVoiceStart(&start) == static_cast<std::int32_t>(0x804e0806u));
        start.mem_size = memorySize;
        Require(sceVoiceStart(&start) == 0);
        Require(sceVoiceStop() == 0);
        Require(sceVoiceStop() == 0);
        Require(sceVoiceSetThreadsParams(&threads) == 0);
        VoicePortParam portParam{};
        portParam.port_type = 0;
        std::uint32_t port = UINT32_MAX;
        Require(sceVoiceCreatePort(&port, &portParam) == 0 && port == 0);
        Require(sceVoiceGetResourceInfo(&resourceOutput.info) == 0);
        Require(resourceOutput.info.maxVoiceInputPorts == (mode == 4 ? 0 : mode == 0x20000000 ? 7 : 15));
        Require(resourceOutput.info.maxVoiceOutputPorts == (mode == 4 ? 0 : 4));
        Require(resourceOutput.info.maxDeviceInputPorts == 4);
        Require(resourceOutput.info.maxDeviceOutputPorts == (mode == 4 ? 5 : 4));
        Require(resourceOutput.guard == 0xa5a5a5a5u);
        Require(sceVoiceEnd_nid_postfix() == 0);
    }

    constexpr auto resourceFull = static_cast<std::int32_t>(0x804e0808u);
    std::uint32_t portId = 123;
    VoicePortParam param{};
    Require(sceVoiceCreatePort(nullptr, nullptr) == notInitialized);
    Require(sceVoiceCreatePort(&portId, &param) == notInitialized && portId == 123);
    for (const auto mode : {4, 0x08000000, 0x10000000, 0x20000000}) {
        init.app_type = mode;
        Require(sceVoiceInit(&init, 100) == 0);
        Require(sceVoiceCreatePort(&portId, nullptr) == invalidArgument && portId == 123);
        Require(sceVoiceCreatePort(nullptr, &param) == invalidArgument);
        for (const auto type : {-1, 6, INT32_MAX}) {
            param = {};
            param.port_type = type;
            Require(sceVoiceCreatePort(&portId, &param) == invalidArgument && portId == 255);
        }
        for (const auto type : {0, 2, 4, 5}) {
            param = {};
            param.port_type = type;
            if (type == 2 || type == 4) param.voice.bitrate = 16000;
            if (type == 5) param.device.type = 14;
            const auto limit = type == 0 ? 4 : type == 5 ? (mode == 4 ? 5 : 4) : mode == 4 ? 0 : type == 4 ? 4 : mode == 0x20000000 ? 7 : 15;
            std::vector<std::uint32_t> ports;
            for (int i = 0; i < limit; ++i) {
                Require(sceVoiceCreatePort(&portId, &param) == 0 && portId < 128);
                ports.push_back(portId);
            }
            Require(sceVoiceCreatePort(&portId, &param) == resourceFull && portId == 255);
            if (type == 0 || type == 5) {
                param.device.type = 1;
                Require(sceVoiceCreatePort(&portId, &param) == resourceFull);
                param.device.type = type == 0 ? 0 : 2;
            }
            for (auto id : ports) Require(sceVoiceDeletePort(id) == 0);
            if (limit != 0) {
                Require(sceVoiceCreatePort(&portId, &param) == 0);
                Require(sceVoiceDeletePort(portId) == 0);
            }
        }
        param = {};
        param.port_type = 3;
        param.pcmaudio.sample_rate = 16000;
        param.pcmaudio.buffer_size = 1024;
        const auto limit = mode == 4 ? 128 : mode == 0x08000000 ? 30 : mode == 0x10000000 ? 10 : 14;
        std::vector<std::uint32_t> ports;
        for (int i = 0; i < limit; ++i) {
            Require(sceVoiceCreatePort(&portId, &param) == 0 && portId < 128);
            for (auto id : ports) Require(id != portId);
            ports.push_back(portId);
        }
        Require(sceVoiceCreatePort(&portId, &param) == resourceFull && portId == 255);
        const auto released = ports.front();
        Require(sceVoiceDeletePort(released) == 0);
        Require(sceVoiceCreatePort(&portId, &param) == 0);
        if (mode == 4) Require(portId == released);
        Require(sceVoiceEnd_nid_postfix() == 0);
        portId = 123;
    }
    init.app_type = 0x08000000;
    Require(sceVoiceInit(&init, 100) == 0);
    for (const auto type : {0, 5}) {
        param = {};
        param.port_type = type;
        for (const auto deviceType : {-1, 0, 1, 2, 3, 13, 14, 15, INT32_MAX}) {
            param.device.type = deviceType;
            const bool valid = type == 0 ? deviceType == 0 : deviceType == 2 || deviceType == 14;
            Require(sceVoiceCreatePort(&portId, &param) == (valid ? 0 : invalidArgument));
            if (valid) Require(sceVoiceDeletePort(portId) == 0);
            else Require(portId == 255);
        }
    }
    for (const auto type : {1, 3}) {
        param = {};
        param.port_type = type;
        param.pcmaudio.buffer_size = 1024;
        Require(sceVoiceCreatePort(&portId, &param) == invalidArgument);
        param.pcmaudio.sample_rate = 16000;
        param.pcmaudio.data_type = 1;
        Require(sceVoiceCreatePort(&portId, &param) == invalidArgument);
        param.pcmaudio.data_type = 0;
        for (const std::uint32_t bytes : {0u, 511u, 512u, 1023u, 1024u, 1535u, 64512u, 65023u, 65024u, 65535u, 65536u, 66560u, UINT32_MAX}) {
            param.pcmaudio.buffer_size = bytes;
            const auto rounded = static_cast<std::uint16_t>(bytes - bytes % 512);
            const bool valid = rounded >= 1024 && rounded <= 64512;
            Require(sceVoiceCreatePort(&portId, &param) == (valid ? 0 : invalidArgument));
            if (valid) Require(sceVoiceDeletePort(portId) == 0);
        }
        param.pcmaudio.buffer_size = 1024;
        param.threshold = 33;
        Require(sceVoiceCreatePort(&portId, &param) == (type == 1 ? resourceFull : 0));
        if (type == 3) Require(sceVoiceDeletePort(portId) == 0);
        param.threshold = 32;
        Require(sceVoiceCreatePort(&portId, &param) == 0);
        Require(sceVoiceDeletePort(portId) == 0);
    }
    for (const auto type : {2, 4}) {
        param = {};
        param.port_type = type;
        for (const auto bitrate : {-1, 0, 3849, 3850, 4650, 5700, 7300, 11800, 12200, 14400, 16000, 16001, 22533, 22534}) {
            param.voice.bitrate = bitrate;
            const bool valid = bitrate == 3850 || bitrate == 4650 || bitrate == 5700 || bitrate == 7300 || bitrate == 11800 || bitrate == 12200 || bitrate == 14400 || bitrate == 16000 || bitrate == 22533;
            Require(sceVoiceCreatePort(&portId, &param) == (valid ? 0 : invalidArgument));
            if (valid) Require(sceVoiceDeletePort(portId) == 0);
        }
        param.voice.bitrate = 16000;
        param.threshold = 1021;
        Require(sceVoiceCreatePort(&portId, &param) == (type == 2 ? resourceFull : 0));
        if (type == 4) Require(sceVoiceDeletePort(portId) == 0);
        param.threshold = 1020;
        param.mute = 1;
        Require(sceVoiceCreatePort(&portId, &param) == 0);
        Require(sceVoiceGetMuteFlag(portId, &muted) == 0 && muted);
        Require(sceVoiceDeletePort(portId) == 0);
    }
    Require(sceVoiceGetVolume(128, nullptr) == invalidPort);
    Require(sceVoiceGetBitRate(128, nullptr) == invalidPort);
    Require(sceVoiceGetMuteFlag(128, nullptr) == invalidPort);
    Require(sceVoiceSetVolume(128, 1.0f) == invalidPort);
    Require(sceVoiceSetMuteFlag(128, 1) == invalidPort);
    Require(sceVoiceDeletePort(128) == invalidPort);
    Require(sceVoiceGetPortInfo(128, nullptr) == invalidPort);
    Require(sceVoiceReadFromOPort(128, nullptr, nullptr) == invalidPort);
    Require(sceVoiceReadFromOPort(128, data, nullptr) == invalidPort);
    Require(sceVoiceReadFromOPort(128, nullptr, &size) == invalidPort);
    Require(sceVoiceWriteToIPort(128, nullptr, nullptr, 0) == invalidPort);
    Require(sceVoiceWriteToIPort(128, data, nullptr, 0) == invalidPort);
    Require(sceVoiceWriteToIPort(128, nullptr, &size, 0) == invalidPort);
    Require(sceVoiceGetPortInfo(127, nullptr) == invalidArgument);
    Require(sceVoiceReadFromOPort(127, nullptr, nullptr) == invalidArgument);
    Require(sceVoiceReadFromOPort(127, data, nullptr) == invalidArgument);
    Require(sceVoiceReadFromOPort(127, nullptr, &size) == invalidArgument);
    Require(sceVoiceWriteToIPort(127, nullptr, nullptr, 0) == invalidArgument);
    Require(sceVoiceWriteToIPort(127, data, nullptr, 0) == invalidArgument);
    Require(sceVoiceWriteToIPort(127, nullptr, &size, 0) == invalidArgument);
    Require(sceVoiceGetVolume(127, nullptr) == invalidArgument);
    Require(sceVoiceGetBitRate(127, nullptr) == invalidArgument);
    Require(sceVoiceGetMuteFlag(127, nullptr) == invalidArgument);
    volume = 123.0f;
    std::uint32_t bitrate = 123;
    muted = true;
    Require(sceVoiceGetVolume(127, &volume) == portNotFound && volume == 123.0f);
    Require(sceVoiceGetBitRate(127, &bitrate) == portNotFound && bitrate == 123);
    Require(sceVoiceGetMuteFlag(127, &muted) == portNotFound && muted);
    Require(sceVoiceSetVolume(127, 1.0f) == portNotFound);
    Require(sceVoiceSetMuteFlag(127, 1) == portNotFound);
    Require(sceVoiceDeletePort(127) == portNotFound);
    for (const auto type : {0, 1, 2, 3, 4, 5}) {
        const auto id = CreatePort(type, -2.0f);
        Require(sceVoiceGetBitRate(id, &bitrate) == (type == 2 || type == 4 ? 0 : portNotFound));
        if (type == 2 || type == 4) Require(bitrate == 16000);
        for (const float value : {-2.0f, -0.0f, 0.25f, 2.0f, std::numeric_limits<float>::max(), std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
            Require(sceVoiceSetVolume(id, value) == 0);
            Require(sceVoiceGetVolume(id, &volume) == 0);
            Require(volume == (std::isfinite(value) ? value : 0.0f));
            if (value == 0.0f) Require(std::signbit(volume) == std::signbit(value));
        }
        for (const std::uint8_t value : {0, 1, 2, 128, 255}) {
            Require(sceVoiceSetMuteFlag(id, value) == 0);
            Require(sceVoiceGetMuteFlag(id, &muted) == 0 && muted == (value != 0));
        }
        Require(sceVoiceDeletePort(id) == 0);
    }
    Require(sceVoiceEnd_nid_postfix() == 0);

    Require(sceVoiceVADSetVersion(0) == 0 && sceVoiceVADSetVersion(1) == 0);
    Require(sceVoiceVADSetVersion(2) == invalidArgument && sceVoiceVADSetVersion(-1) == invalidArgument);
    init.app_type = 0x10000000;
    start.mem_size = 0x40000;
    Require(sceVoiceInitHQ(nullptr, 100) == invalidArgument && sceVoiceInitHQ(&init, 0) == invalidArgument);
    Require(sceVoiceInitHQ(&init, 100) == 0);
    Require(sceVoiceInitHQ(&init, 100) == AlreadyInitialized);
    Require(sceVoiceInit(&init, 100) == AlreadyInitialized);
    Require(sceVoiceStart(&start) == 0);
    Require(sceVoiceEnd_nid_postfix() == 0);
    Require(sceVoiceInit(&init, 100) == 0);
    Require(sceVoiceInitHQ(&init, 100) == AlreadyInitialized);

    auto* const unreadableThreads = reinterpret_cast<const VoiceThreadsParams*>(std::uintptr_t{0x10});
    errno = 71;
    Require(sceVoiceSetThreadsParams(unreadableThreads) == invalidArgument);
    Require(errno == 71);

    auto* const unreadableStart = reinterpret_cast<const VoiceStartParam*>(std::uintptr_t{0x10});
    errno = 71;
    Require(sceVoiceStart(unreadableStart) == invalidArgument);
    Require(errno == 71);

    VoicePortParam validPortParam{};
    validPortParam.port_type = 2;
    validPortParam.voice.bitrate = 16000;
    auto* const unwritablePortId = reinterpret_cast<std::uint32_t*>(std::uintptr_t{0x10});
    errno = 71;
    Require(sceVoiceCreatePort(unwritablePortId, &validPortParam) == invalidArgument);
    Require(errno == 71);

    auto* const unreadablePortParam = reinterpret_cast<const VoicePortParam*>(std::uintptr_t{0x10});
    std::uint32_t createdPortId = 123;
    errno = 71;
    Require(sceVoiceCreatePort(&createdPortId, unreadablePortParam) == invalidArgument);
    Require(createdPortId == 255);
    Require(errno == 71);

    const auto guestInput = CreatePort(2, 0.5f);
    const auto guestOutput = CreatePort(3, 0.5f);

    errno = 71;
    Require(sceVoiceUpdatePort(guestInput, unreadablePortParam) == invalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceVoiceUpdatePort(99, unreadablePortParam) == portNotFound);
    Require(errno == 71);

    std::uint8_t guestData[16]{};
    auto* const unwritableSize = reinterpret_cast<std::uint32_t*>(std::uintptr_t{0x10});
    errno = 71;
    Require(sceVoiceReadFromOPort(guestOutput, guestData, unwritableSize) == invalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceVoiceWriteToIPort(guestInput, guestData, unwritableSize, 0) == invalidArgument);
    Require(errno == 71);

    auto* const unreadableGain = reinterpret_cast<float*>(std::uintptr_t{0x10});
    errno = 71;
    Require(sceVoiceDeviceInCustomerData(guestInput, guestData, 0, unreadableGain) == invalidArgument);
    Require(errno == 71);

    Require(sceVoiceEnd_nid_postfix() == 0);

    VoiceInitParam reuseInit{};
    reuseInit.app_type = 4;
    Require(sceVoiceInit(&reuseInit, 100) == 0);
    std::vector<std::byte> reuseMemory(0xc0000);
    VoiceStartParam reuseStart{};
    reuseStart.container = reuseMemory.data();
    reuseStart.mem_size = static_cast<std::uint32_t>(reuseMemory.size());
    Require(sceVoiceStart(&reuseStart) == 0);

    std::vector<std::uint32_t> reusePorts;
    reusePorts.reserve(128);
    for (std::uint32_t index = 0; index < 128; ++index) {
        VoicePortParam reuseParam{};
        reuseParam.port_type = index < 2 ? 1 : 3;
        reuseParam.pcmaudio.buffer_size = 1024;
        reuseParam.pcmaudio.sample_rate = 16000;
        std::uint32_t reusePort = 255;
        Require(sceVoiceCreatePort(&reusePort, &reuseParam) == 0 && reusePort == index);
        reusePorts.push_back(reusePort);
    }
    for (std::uint32_t input = 0; input < 2; ++input) {
        for (const std::uint32_t output : {63u, 64u, 127u}) {
            Require(sceVoiceConnectIPortToOPort(reusePorts[input], reusePorts[output]) == 0);
        }
    }

    Require(sceVoiceDeletePort(reusePorts[64]) == 0);
    VoicePortParam replacementParam{};
    replacementParam.port_type = 3;
    replacementParam.pcmaudio.buffer_size = 1024;
    replacementParam.pcmaudio.sample_rate = 16000;
    std::uint32_t replacement = 255;
    Require(sceVoiceCreatePort(&replacement, &replacementParam) == 0 && replacement == 64);
    for (std::uint32_t input = 0; input < 2; ++input) {
        Require(sceVoiceDisconnectIPortFromOPort(reusePorts[input], replacement) == portNotFound);
        Require(sceVoiceDisconnectIPortFromOPort(reusePorts[input], reusePorts[63]) == 0);
        Require(sceVoiceDisconnectIPortFromOPort(reusePorts[input], reusePorts[127]) == 0);
    }
    Require(sceVoiceConnectIPortToOPort(reusePorts[0], replacement) == 0);
    Require(sceVoiceDisconnectIPortFromOPort(reusePorts[0], replacement) == 0);
    Require(sceVoiceEnd_nid_postfix() == 0);
    TestGetPortInfoOutputBounds();
}
