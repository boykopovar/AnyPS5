#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <io.h>
#include <stdexcept>
#include <string>
#include <vector>
#include <windows.h>

namespace {

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

}

int main() {
    try {
        constexpr std::size_t Page = 4096;
        constexpr std::size_t Block = 65536;
        auto* base = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(Block, Block));
        Require(base != nullptr, "cannot reserve guest memory");
        GuestArena::GuestArenaCommit_nid_postfix(base, Block, PAGE_READWRITE, Block);
        std::memset(base, 0x11, Block);
        const auto path = std::filesystem::temp_directory_path() / ("aps5-kernel-read-armed-" + std::to_string(GetCurrentProcessId()) + ".bin");
        std::vector<char> pattern(Page);
        for (std::size_t at = 0; at < Page; ++at) pattern[at] = static_cast<char>(at * 7u + 3u);
        {
            std::ofstream file(path, std::ios::binary);
            file.write(pattern.data(), static_cast<std::streamsize>(pattern.size()));
        }
        const int descriptor = _wopen(path.c_str(), _O_RDONLY | _O_BINARY);
        Require(descriptor >= 0, "cannot open the test file");
        const auto address = reinterpret_cast<std::uintptr_t>(base);
        if (GuestWriteWatch::GuestWriteWatchArmWrites_nid_postfix(address, 2 * Page) == 0u) {
            _close(descriptor);
            std::filesystem::remove(path);
            std::puts("kernel reads into armed pages: skipped, write traps are unavailable");
            return 77;
        }
        const auto handle = reinterpret_cast<HANDLE>(_get_osfhandle(descriptor));
        OVERLAPPED overlapped{};
        DWORD moved = 0;
        const bool raw = ReadFile(handle, base + Page, static_cast<DWORD>(Page), &moved, &overlapped) != FALSE;
        Require(!raw && GetLastError() == ERROR_NOACCESS, "an unbracketed ReadFile into an armed guest page did not fail with ERROR_NOACCESS, so the hazard this test guards against is gone");
        Require(GuestWriteWatch::GuestWriteWatchWritesArmed_nid_postfix(address, Page), "the failed kernel read lifted the armed page");
        Require(NativePositioned_nid_no_patch(descriptor, base, Page, 0, false) == static_cast<std::int64_t>(Page), "a kernel read through the file leaf into an armed guest page failed");
        Require(std::memcmp(base, pattern.data(), Page) == 0, "a kernel read through the file leaf into an armed guest page did not land its bytes");
        _close(descriptor);
        std::filesystem::remove(path);
        GuestWriteWatch::GuestWriteWatchDisarmWrites_nid_postfix(address, Block);
        GuestArena::GuestArenaReset_nid_postfix(base, Block);
        GuestArena::GuestArenaRelease_nid_postfix(base, Block);
        std::puts("kernel reads into armed pages passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
