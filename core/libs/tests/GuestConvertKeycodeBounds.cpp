#include "ProcessParametersFixture.hpp"
#include "SceTypes.hpp"
#include "prx/libSceConvertKeycode/include/Api.hpp"
#include "prx/libSceUserService/UserService.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <string_view>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int kErrInvalidKeyboardType = static_cast<int>(0x80BC001Du);
constexpr int kErrInvalidUserId = static_cast<int>(0x80BC0010u);
constexpr int kErrInvalidParameter = static_cast<int>(0x80BC0030u);
constexpr int kErrInvalidAddress = static_cast<int>(0x80BC0031u);
constexpr std::uint8_t kSentinel = 0xA5;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "ConvertKeycode bounds check failed at line %u\n", location.line());
        std::abort();
    }
}

template<typename TCall>
bool Faults(TCall call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::string_view(error.what()).find("faults on") != std::string_view::npos;
    }
    return false;
}

std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return static_cast<std::size_t>(info.dwPageSize);
#else
    const long size = sysconf(_SC_PAGESIZE);
    return size > 0 ? static_cast<std::size_t>(size) : 4096;
#endif
}

struct GuardSpan {
    std::byte* base = nullptr;
    std::size_t pageSize = PageSize();

    GuardSpan() {
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        DWORD oldProtect = 0;
        Require(VirtualProtect(static_cast<std::byte*>(region) + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
        base = static_cast<std::byte*>(region);
#else
        void* region = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        Require(mprotect(static_cast<std::byte*>(region) + pageSize, pageSize, PROT_NONE) == 0);
        base = static_cast<std::byte*>(region);
#endif
        std::memset(base, kSentinel, pageSize);
    }

    ~GuardSpan() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 2);
#endif
    }

    GuardSpan(const GuardSpan&) = delete;
    GuardSpan& operator=(const GuardSpan&) = delete;

    std::byte* Guard() const {
        return base + pageSize;
    }
};

struct ReadOnlyPage {
    std::byte* base = nullptr;
    std::size_t pageSize = PageSize();

    explicit ReadOnlyPage(const void* initialData, std::size_t initialSize) {
        Require(initialSize <= pageSize);
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        base = static_cast<std::byte*>(region);
        std::memset(base, kSentinel, pageSize);
        if (initialData && initialSize > 0) std::memcpy(base, initialData, initialSize);
        DWORD oldProtect = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
        void* region = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        base = static_cast<std::byte*>(region);
        std::memset(base, kSentinel, pageSize);
        if (initialData && initialSize > 0) std::memcpy(base, initialData, initialSize);
        Require(mprotect(base, pageSize, PROT_READ) == 0);
#endif
    }

    ~ReadOnlyPage() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize);
#endif
    }

    ReadOnlyPage(const ReadOnlyPage&) = delete;
    ReadOnlyPage& operator=(const ReadOnlyPage&) = delete;
};

KeyboardData MakeValidKeyboardData() {
    KeyboardData data{};
    data.connected = true;
    data.length = 1;
    data.key_code[0] = 4;
    return data;
}

}

int main() {
    static std::array<std::byte, 64> process{};
    Require(ProcessParametersFixture::Install(process.data(), process.size()));
    constexpr std::uint32_t sdkVersion = 0x09000000u;
    std::memcpy(process.data() + 16, &sdkVersion, sizeof(sdkVersion));
    Require(sceUserServiceInitialize(nullptr) == USER_SERVICE_OK);

    GuardSpan span;
    const KeyboardData validKey = MakeValidKeyboardData();
    ReadOnlyPage roPage(&validKey, sizeof(validKey));
    const auto* roKey = reinterpret_cast<const KeyboardData*>(roPage.base);
    auto* roType = reinterpret_cast<std::uint32_t*>(roPage.base);
    auto* roVirtualKey = reinterpret_cast<std::uint16_t*>(roPage.base);
    auto* roChar = reinterpret_cast<char16_t*>(roPage.base);

    errno = 71;
    Require(sceConvertKeycodeGetImeKeyboardType(0x10000000, nullptr) == kErrInvalidAddress && errno == 71);
    for (std::size_t avail = 0; avail < sizeof(std::uint32_t); ++avail) {
        errno = 71;
        Require(sceConvertKeycodeGetImeKeyboardType(0x10000000, reinterpret_cast<std::uint32_t*>(span.Guard() - avail)) == kErrInvalidAddress);
        Require(errno == 71);
    }
    errno = 71;
    Require(sceConvertKeycodeGetImeKeyboardType(0x10000000, roType) == kErrInvalidAddress && errno == 71);
    errno = 71;
    Require(sceConvertKeycodeGetImeKeyboardType(-1, roType) == kErrInvalidUserId && errno == 71);
    auto* exactType = reinterpret_cast<std::uint32_t*>(span.Guard() - sizeof(std::uint32_t));
    *exactType = 0xFFFFFFFFu;
    errno = 71;
    Require(sceConvertKeycodeGetImeKeyboardType(0x10000000, exactType) == 0 && errno == 71 && *exactType != 0xFFFFFFFFu);

    errno = 71;
    Require(sceConvertKeycodeGetVirtualKeycode(4, 4, nullptr) == kErrInvalidAddress && errno == 71);
    for (std::size_t avail = 0; avail < sizeof(std::uint16_t); ++avail) {
        Require(Faults([&] { sceConvertKeycodeGetVirtualKeycode(4, 4, reinterpret_cast<std::uint16_t*>(span.Guard() - avail)); }));
    }
    Require(Faults([&] { sceConvertKeycodeGetVirtualKeycode(4, 4, roVirtualKey); }));
    errno = 71;
    Require(sceConvertKeycodeGetVirtualKeycode(4, 0, roVirtualKey) == kErrInvalidKeyboardType && errno == 71);
    auto* exactVirtualKey = reinterpret_cast<std::uint16_t*>(span.Guard() - sizeof(std::uint16_t));
    *exactVirtualKey = 0;
    errno = 71;
    Require(sceConvertKeycodeGetVirtualKeycode(4, 4, exactVirtualKey) == 0 && errno == 71 && *exactVirtualKey == 65);

    char16_t ch = u'?';
    errno = 71;
    Require(sceConvertKeycodeGetCharacter(4, 0, 4, nullptr) == kErrInvalidAddress && errno == 71);
    for (std::size_t avail = 0; avail < sizeof(char16_t); ++avail) {
        Require(Faults([&] { sceConvertKeycodeGetCharacter(4, 0, 4, reinterpret_cast<char16_t*>(span.Guard() - avail)); }));
    }
    Require(Faults([&] { sceConvertKeycodeGetCharacter(4, 0, 4, roChar); }));
    errno = 71;
    Require(sceConvertKeycodeGetCharacter(4, 0, 0, roChar) == kErrInvalidKeyboardType && errno == 71);
    auto* exactChar = reinterpret_cast<char16_t*>(span.Guard() - sizeof(char16_t));
    *exactChar = u'?';
    errno = 71;
    Require(sceConvertKeycodeGetCharacter(4, 0, 4, exactChar) == 0 && errno == 71 && *exactChar == u'a');

    errno = 71;
    Require(sceConvertKeycodeGetCharacterFromKeyboardData(nullptr, 0, 0, 4, &ch) == kErrInvalidAddress && errno == 71 && ch == u'?');
    errno = 71;
    Require(sceConvertKeycodeGetCharacterFromKeyboardData(roKey, 0, 0, 4, nullptr) == kErrInvalidAddress && errno == 71);
    for (const std::size_t avail : {std::size_t{0}, std::size_t{1}, sizeof(KeyboardData) / 2, sizeof(KeyboardData) - 1}) {
        std::memcpy(span.Guard() - sizeof(KeyboardData), &validKey, sizeof(KeyboardData));
        if (avail > 0) std::memcpy(span.Guard() - avail, &validKey, avail);
        ch = u'?';
        errno = 71;
        Require(sceConvertKeycodeGetCharacterFromKeyboardData(reinterpret_cast<const KeyboardData*>(span.Guard() - avail), 0, 0, 4, &ch) == kErrInvalidAddress);
        Require(errno == 71 && ch == u'?');
    }
    for (std::size_t avail = 0; avail < sizeof(char16_t); ++avail) {
        Require(Faults([&] { sceConvertKeycodeGetCharacterFromKeyboardData(roKey, 0, 0, 4, reinterpret_cast<char16_t*>(span.Guard() - avail)); }));
    }
    Require(Faults([&] { sceConvertKeycodeGetCharacterFromKeyboardData(roKey, 0, 0, 4, roChar); }));
    errno = 71;
    Require(sceConvertKeycodeGetCharacterFromKeyboardData(roKey, -1, 0, 4, reinterpret_cast<char16_t*>(span.Guard() - 1)) == kErrInvalidParameter && errno == 71);
    errno = 71;
    Require(sceConvertKeycodeGetCharacterFromKeyboardData(roKey, 0, 0, 0, roChar) == kErrInvalidKeyboardType && errno == 71);

    ch = u'?';
    errno = 71;
    Require(sceConvertKeycodeGetCharacterFromKeyboardData(roKey, 0, 0, 4, &ch) == 0 && errno == 71 && ch == u'a');

    auto* exactKeyData = reinterpret_cast<KeyboardData*>(span.Guard() - sizeof(KeyboardData));
    *exactKeyData = validKey;
    ch = u'?';
    errno = 71;
    Require(sceConvertKeycodeGetCharacterFromKeyboardData(exactKeyData, 0, 0, 4, &ch) == 0 && errno == 71 && ch == u'a');

    return 0;
}
