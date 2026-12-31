#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/FilesystemForwards.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/File/include/File.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

namespace {

constexpr auto Permissions = _ZNSt3__14__fs10filesystem13__permissionsERKNS1_4pathENS1_5permsENS1_12perm_optionsEPNS_10error_codeE_nid_postfix;

constexpr int NotPermitted = 1;
constexpr int NoSuchFile = 2;
constexpr int NotDirectory = 20;
constexpr int KernelNotPermitted = static_cast<int>(0x80020001u);

constexpr std::uint8_t Replace = 1;
constexpr std::uint8_t Add = 2;
constexpr std::uint8_t Remove = 4;
constexpr std::uint8_t NoFollow = 8;

std::filesystem::path host;
std::string changedPath;
int changedMode = -1;

void* APS5_VABI Allocate(std::size_t bytes) { return std::malloc(bytes ? bytes : 1); }
void APS5_VABI Free(void* pointer) { std::free(pointer); }
void* APS5_VABI Callocate(std::size_t count, std::size_t bytes) { return std::calloc(count ? count : 1, bytes ? bytes : 1); }
void* APS5_VABI Reallocate(void*, std::size_t) { throw std::runtime_error("unexpected reallocation"); }
void* APS5_VABI Align(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI Realign(void*, std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned reallocation"); }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }

void Require(bool condition, const std::string& failure) {
    if (condition) return;
    std::fprintf(stderr, "libc++ filesystem permissions: %s\n", failure.c_str());
    std::abort();
}

class GuestPath {
public:
    explicit GuestPath(const std::string& value) : text(value) {
        if (text.size() <= 22) {
            bytes[0] = static_cast<unsigned char>(text.size() << 1u);
            std::memcpy(bytes.data() + 1, text.c_str(), text.size());
            return;
        }
        const std::uint64_t capacity = ((text.size() + 16) & ~std::uint64_t{15}) | 1u;
        const std::uint64_t size = text.size();
        const char* const data = text.c_str();
        std::memcpy(bytes.data(), &capacity, sizeof(capacity));
        std::memcpy(bytes.data() + 8, &size, sizeof(size));
        std::memcpy(bytes.data() + 16, &data, sizeof(data));
    }
    GuestPath(const GuestPath&) = delete;
    GuestPath& operator=(const GuestPath&) = delete;

    operator const void*() const { return bytes.data(); }

private:
    std::string text;
    alignas(8) std::array<unsigned char, 24> bytes{};
};

struct ErrorCode {
    std::int32_t value = -7;
    std::uint32_t reserved = 0xa5a5a5a5u;
    const void* category = nullptr;
};

void RequirePermissions(const std::string& path, std::uint32_t permissions, std::uint8_t options, int expected) {
    ErrorCode error;
    Permissions(GuestPath(path), permissions, options, &error);
    const bool generic = error.category == _ZNSt3__116generic_categoryEv_nid_postfix();
    Require(error.value == expected && error.reserved == 0xa5a5a5a5u && error.category != nullptr && generic == (expected != 0),
        path + " " + std::to_string(options) + " gave the error " + std::to_string(error.value) + " instead of " + std::to_string(expected));
}

template <typename TOperation>
void WithForwards(int (APS5_VABI* chmod)(const char*, std::uint16_t), TOperation operation) {
    const auto* registered = RegisteredFilesystemForwards_nid_no_patch();
    auto forwards = *registered;
    forwards.posixStat = [](const char*, FileStat* status) APS5_VABI -> int {
        status->st_mode = 0100640;
        return 0;
    };
    forwards.posixLstat = [](const char*, FileStat* status) APS5_VABI -> int {
        status->st_mode = 0104604;
        return 0;
    };
    forwards.chmod = chmod;
    RegisterFilesystemForwards_nid_no_patch(&forwards);
    operation();
    RegisterFilesystemForwards_nid_no_patch(registered);
}

void CheckModes() {
    const auto record = [](const char* path, std::uint16_t mode) APS5_VABI -> int {
        changedPath = path;
        changedMode = mode;
        return 0;
    };
    const auto require = [](std::uint32_t permissions, std::uint8_t options, int expected) {
        changedMode = -1;
        RequirePermissions("some file", permissions, options, 0);
        Require(changedPath == "some file" && changedMode == expected,
            "options " + std::to_string(options) + " set the mode " + std::to_string(changedMode) + " instead of " + std::to_string(expected));
    };
    WithForwards(record, [&] {
        require(0751, Replace, 0751);
        require(0, Replace, 0);
        require(07777, Replace, 07777);
        require(0xffff0000u | 0170751, Replace, 0751);
        require(0013, Add, 0653);
        require(0xffff0000u | 0170013, Add, 0653);
        require(0600, Remove, 0040);
        require(0xffffu, Remove, 0);
        require(0751, Replace | NoFollow, 0751);
        require(0013, Add | NoFollow, 04617);
        require(0600, Remove | NoFollow, 04004);
    });
    WithForwards([](const char*, std::uint16_t) APS5_VABI -> int { throw std::runtime_error("a link was changed as a file"); }, [&] {
        auto forwards = *RegisteredFilesystemForwards_nid_no_patch();
        forwards.posixLstat = [](const char*, FileStat* status) APS5_VABI -> int {
            status->st_mode = 0120604;
            return 0;
        };
        forwards.lchmod = record;
        RegisterFilesystemForwards_nid_no_patch(&forwards);
        require(0751, Replace | NoFollow, 0751);
        require(0013, Add | NoFollow, 0617);
        require(0600, Remove | NoFollow, 0004);
        forwards.lchmod = [](const char*, std::uint16_t) APS5_VABI -> int { return KernelNotPermitted; };
        RequirePermissions("some file", 0600, Replace | NoFollow, NotPermitted);
        Require(*__error_nid_postfix() == NotPermitted, "a refused link change must leave its errno");
    });
    WithForwards([](const char*, std::uint16_t) APS5_VABI -> int { return KernelNotPermitted; }, [] {
        RequirePermissions("some file", 0600, Replace, NotPermitted);
        Require(*__error_nid_postfix() == NotPermitted, "a refused change must leave its errno");
    });
}

void CheckErrors() {
    for (const std::uint8_t options : {Replace, Add, Remove}) {
        for (const std::uint8_t follow : {std::uint8_t{0}, NoFollow}) {
            RequirePermissions("missing", 0600, options | follow, NoSuchFile);
            RequirePermissions("file/x", 0600, options | follow, NotDirectory);
        }
    }
}

#ifndef _WIN32
void CheckFiles() {
    const auto require = [](const std::string& path, unsigned expected) {
        const auto actual = static_cast<unsigned>(std::filesystem::status(host / path).permissions());
        Require(actual == expected, path + " has the mode " + std::to_string(actual) + " instead of " + std::to_string(expected));
    };
    RequirePermissions("file", 0640, Replace, 0);
    require("file", 0640);
    RequirePermissions("file", 0111, Add, 0);
    require("file", 0751);
    RequirePermissions("file", 0050, Remove | NoFollow, 0);
    require("file", 0701);
    RequirePermissions("directory", 0700, Replace, 0);
    require("directory", 0700);

    std::filesystem::create_symlink("file", host / "link");
    RequirePermissions("link", 0600, Replace, 0);
    require("file", 0600);
    RequirePermissions("link", 0040, Add, 0);
    require("file", 0640);
    const auto requireLink = [](const char* path, unsigned expected) {
        FileStat status{};
        Require(lstat_nid_postfix(path, &status) == 0 && status.st_mode == (0120000u | expected),
            std::string(path) + " has the link mode " + std::to_string(status.st_mode) + " instead of " + std::to_string(0120000u | expected));
    };
    RequirePermissions("link", 0640, Replace | NoFollow, 0);
    requireLink("link", 0640);
    RequirePermissions("link", 0111, Add | NoFollow, 0);
    requireLink("link", 0751);
    RequirePermissions("link", 0050, Remove | NoFollow, 0);
    requireLink("link", 0701);
    require("file", 0640);
    std::filesystem::create_symlink("nowhere", host / "dangling");
    RequirePermissions("dangling", 0604, Replace | NoFollow, 0);
    requireLink("dangling", 0604);
    requireLink("link", 0701);
    RequirePermissions("dangling", 0600, Replace, NoSuchFile);
    RequirePermissions("dangling", 0600, Add, NoSuchFile);
}
#endif

#ifndef __APPLE__
template <typename TOperation>
void RequireThrown(TOperation operation, const std::string& what) {
    struct ThrownError {
        const void* const* vtable;
    };
    bool thrown = false;
    try {
        operation();
    } catch (const std::runtime_error& error) {
        thrown = true;
        const auto& object = reinterpret_cast<const ThrownError&>(error);
        using What = const char* (APS5_VABI*)(const void*);
        const std::string text = reinterpret_cast<What>(const_cast<void*>(object.vtable[2]))(&object);
        Require(text == what, "unexpected what: " + text);
    }
    Require(thrown, "no exception for " + what);
}

void CheckExceptions() {
    RequireThrown([] { Permissions(GuestPath("missing"), 0600, Replace, nullptr); },
        "filesystem error: in permissions: No such file or directory [\"missing\"]");
    RequireThrown([] { Permissions(GuestPath("missing"), 0600, Add, nullptr); },
        "filesystem error: in permissions: No such file or directory [\"missing\"]");
    Permissions(GuestPath("file"), 0600, Replace, nullptr);
}
#endif

}

int main() {
    const std::array<void*, 10> heap{
        reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Free), reinterpret_cast<void*>(Callocate),
        reinterpret_cast<void*>(Reallocate), reinterpret_cast<void*>(Align), reinterpret_cast<void*>(Realign),
        reinterpret_cast<void*>(PosixAlign)};
    ApplicationHeapRegister_nid_no_patch(heap.data());
    host = std::filesystem::current_path() / "libcxx-filesystem-permissions";
    std::filesystem::remove_all(host);
    Require(std::filesystem::create_directory(host), "the test directory was not created");
    std::filesystem::create_directory(host / "directory");
    std::ofstream(host / "file") << "text";
    Require(chdir_nid_postfix("/libcxx-filesystem-permissions") == 0, "guest chdir failed");
    FileStat attributes{};
    Require(stat_nid_postfix("file", &attributes) == 0 && attributes.st_size == 4, "libkernel stat of the test file");
    CheckModes();
    CheckErrors();
#ifndef _WIN32
    CheckFiles();
#endif
#ifndef __APPLE__
    CheckExceptions();
#endif
    Require(chdir_nid_postfix("/") == 0, "guest chdir to the root failed");
    std::filesystem::remove_all(host);
    std::puts("libc++ filesystem permissions checks passed");
    return 0;
}
