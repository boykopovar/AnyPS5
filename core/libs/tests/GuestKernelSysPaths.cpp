#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include <nid/NidCompute.hpp>
#include "SceTypes.hpp"
#include "prx/libkernel/File/include/KernelStatfs.hpp"
#include "tests/CommandLineArgument.hpp"
#include <span>
#include <array>
#include <cstddef>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <random>
#include <source_location>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winioctl.h>
#ifndef SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE
#define SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE 0x2
#endif
#else
#include <dlfcn.h>
#include <sys/mman.h>
#include <unistd.h>
#endif
#ifdef __linux__
#include <csignal>
#include <sched.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#endif

static void Require(bool value, std::source_location location = std::source_location::current()) {
    if (!value) {
        std::fprintf(stderr, "Kernel sys API check failed at line %u\n", location.line());
        std::abort();
    }
}

#ifdef _WIN32
static void RemoveLinks(const std::filesystem::path& root) {
    std::vector<std::filesystem::path> links;
    for (auto entry = std::filesystem::recursive_directory_iterator(root); entry != std::filesystem::recursive_directory_iterator(); ++entry) {
        const DWORD attributes = GetFileAttributesW(entry->path().c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            links.push_back(entry->path());
            entry.disable_recursion_pending();
        }
    }
    for (const auto& path : links) {
        const DWORD attributes = GetFileAttributesW(path.c_str());
        Require((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0 ? RemoveDirectoryW(path.c_str()) != FALSE : DeleteFileW(path.c_str()) != FALSE);
    }
}
#endif

static std::error_code MakeLink(const std::filesystem::path& target, const std::filesystem::path& link, bool directory) {
    std::error_code error;
#ifdef _WIN32
    const DWORD flags = (directory ? SYMBOLIC_LINK_FLAG_DIRECTORY : 0) | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE;
    if (!CreateSymbolicLinkW(link.c_str(), target.c_str(), flags)) error.assign(static_cast<int>(GetLastError()), std::system_category());
#else
    if (directory) std::filesystem::create_directory_symlink(target, link, error);
    else std::filesystem::create_symlink(target, link, error);
#endif
    return error;
}

static void* LoadLibraryFile(const std::filesystem::path& path) {
#ifdef _WIN32
    auto* module = reinterpret_cast<void*>(LoadLibraryExW(path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH));
#else
    auto* module = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!module) std::fprintf(stderr, "%s\n", dlerror());
#endif
    Require(module != nullptr);
#ifdef _WIN32
    std::wstring loaded(32768, L'\0');
    const auto length = GetModuleFileNameW(static_cast<HMODULE>(module), loaded.data(), static_cast<DWORD>(loaded.size()));
    Require(length != 0 && length < loaded.size());
    loaded.resize(length);
    Require(std::filesystem::equivalent(path, std::filesystem::path(loaded)));
#endif
    return module;
}

template <typename Function>
static Function LoadFunction(void* module, const char* name, bool patched, const char* unpatched = nullptr) {
    const auto symbol = patched ? Nid::ComputeNid(name, "") : unpatched ? std::string(unpatched) : std::string(name) + "_nid_postfix";
#ifdef _WIN32
    const auto function = reinterpret_cast<Function>(reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(module), symbol.c_str())));
#else
    const auto function = reinterpret_cast<Function>(dlsym(module, symbol.c_str()));
#endif
    if (!function) std::fprintf(stderr, "Missing symbol %s\n", symbol.c_str());
    Require(function != nullptr);
    return function;
}


int main(int argc, char** argv) {
    Require(argc == 4);
    const auto directory = std::filesystem::absolute(ArgumentPath(argv, 1));
    const bool patched = std::strcmp(argv[2], "patched") == 0;
    const std::string test = argv[3];
    auto* sys = LoadLibraryFile(directory / "libkernel_sys.prx");
    auto* kernel = LoadLibraryFile(directory / "libkernel.prx");
    auto* libc = LoadLibraryFile(directory / "libc.prx");
    const auto error = LoadFunction<int* (APS5_VABI*)()>(libc, "__error", patched);
    const auto open = LoadFunction<int (APS5_VABI*)(const char*, int, int)>(kernel, "open", patched);
    const auto close = LoadFunction<int (APS5_VABI*)(int)>(kernel, "close", patched);
    const auto stat = LoadFunction<std::int64_t (APS5_VABI*)(const char*, FileStat*)>(kernel, "stat", patched);
    const auto root = std::filesystem::path("anyps5-kernel-sys-paths-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" + std::to_string(std::random_device{}()));
    Require(std::filesystem::create_directory(root));
    const auto path = (root / "data").string();
    { std::ofstream stream(path); stream << "data"; Require(stream.good()); }
    const int base = open(root.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    const int file = open(path.c_str(), SCE_KERNEL_O_RDWR, 0);
    Require(base >= 0 && file >= 0);
    bool skipped = false;
    if (test == "statfs") {
        const auto query = LoadFunction<int (APS5_VABI*)(const char*, KernelStatfs*)>(sys, "statfs", patched);
        const auto fquery = LoadFunction<int (APS5_VABI*)(int, KernelStatfs*)>(kernel, "_fstatfs", patched);
        struct Output { std::uint64_t before; KernelStatfs value; std::uint64_t after; } out{};
        out.before = 0xdeadbeef;
        out.after = 0xbeefdead;
        KernelStatfs byDescriptor{};
        *error() = 71;
        Require(query(path.c_str(), &out.value) == 0 && *error() == 71);
        Require(out.before == 0xdeadbeef && out.after == 0xbeefdead);
        Require(fquery(file, &byDescriptor) == 0);
        Require(out.value.f_version == 0x20030518 && out.value.f_bsize > 0 && out.value.f_namemax > 0);
        Require(out.value.f_bsize == byDescriptor.f_bsize && out.value.f_iosize == byDescriptor.f_iosize);
        Require(out.value.f_flags == byDescriptor.f_flags && out.value.f_blocks == byDescriptor.f_blocks);
        Require(query(root.string().c_str(), &out.value) == 0);
        std::memset(&out.value, 0xa5, sizeof(out.value));
        Require(query((root / "missing").string().c_str(), &out.value) == -1 && *error() == 2);
        for (const auto byte : std::as_bytes(std::span(&out.value, 1))) Require(byte == std::byte{0xa5});
        Require(query(nullptr, &out.value) == -1 && *error() == 14);
        Require(query(reinterpret_cast<const char*>(1), &out.value) == -1 && *error() == 14);
        Require(query("", &out.value) == -1 && *error() == 2);
        Require(query((root / "data" / "child").string().c_str(), &out.value) == -1 && *error() == 20);
        Require(query(path.c_str(), nullptr) == -1 && *error() == 14);
        Require(query(path.c_str(), reinterpret_cast<KernelStatfs*>(1)) == -1 && *error() == 14);
#ifdef _WIN32
        SYSTEM_INFO system{};
        GetSystemInfo(&system);
        const auto page = static_cast<std::size_t>(system.dwPageSize);
        auto* memory = static_cast<unsigned char*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(memory != nullptr);
        DWORD previous = 0;
        Require(VirtualProtect(memory, page, PAGE_READONLY, &previous) != FALSE);
#else
        const auto page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        auto* memory = static_cast<unsigned char*>(mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        Require(memory != MAP_FAILED);
        Require(mprotect(memory, page, PROT_READ) == 0);
#endif
        Require(query(path.c_str(), reinterpret_cast<KernelStatfs*>(memory)) == -1 && *error() == 14);
#ifdef _WIN32
        Require(VirtualProtect(memory, page, PAGE_READWRITE, &previous) != FALSE);
        Require(VirtualProtect(memory + page, page, PAGE_NOACCESS, &previous) != FALSE);
#else
        Require(mprotect(memory, page, PROT_READ | PROT_WRITE) == 0);
        Require(mprotect(memory + page, page, PROT_NONE) == 0);
#endif
        Require(query(path.c_str(), reinterpret_cast<KernelStatfs*>(memory + page - sizeof(KernelStatfs) / 2)) == -1 && *error() == 14);
#ifdef _WIN32
        Require(VirtualFree(memory, 0, MEM_RELEASE) != FALSE);
#else
        Require(munmap(memory, page * 2) == 0);
#endif

    } else if (test == "futimesat") {
        const auto update = LoadFunction<int (APS5_VABI*)(int, const char*, const KernelTimeval*)>(sys, "futimesat", patched);
        const KernelTimeval times[2]{{1000000000, 123456}, {1000000001, 654321}};
        *error() = 71;
        Require(update(base, "data", times) == 0 && *error() == 71);
        FileStat info{};
        Require(stat(path.c_str(), &info) == 0);
        Require(info.st_atim.tv_sec == times[0].tv_sec && info.st_mtim.tv_sec == times[1].tv_sec);
        Require(info.st_atim.tv_nsec == times[0].tv_usec * 1000 && info.st_mtim.tv_nsec == times[1].tv_usec * 1000);
        Require(update(-100, path.c_str(), times) == 0);
        Require(update(-1, ("/" + path).c_str(), times) == 0);
        Require(update(-1, "data", times) == -1 && *error() == 9);
        Require(update(file, "data", times) == -1 && *error() == 20);
        Require(update(base, nullptr, times) == -1 && *error() == 14);
        Require(update(base, reinterpret_cast<const char*>(1), times) == -1 && *error() == 14);
        Require(update(base, "", times) == -1 && *error() == 2);
        Require(update(base, "missing", times) == -1 && *error() == 2);
        KernelTimeval invalid[2]{{0, -1}, {0, 0}};
        Require(update(-1, nullptr, invalid) == -1 && *error() == 22);
        invalid[0].tv_usec = 1000000;
        Require(update(base, "data", invalid) == -1 && *error() == 22);
        const auto* unreadableTimes = reinterpret_cast<const KernelTimeval*>(1);
        Require(update(base, "data", unreadableTimes) == -1 && *error() == 14);
        Require(update(-100, path.c_str(), unreadableTimes) == -1 && *error() == 14);
        Require(update(base, "data", nullptr) == 0);
        Require(stat(path.c_str(), &info) == 0 && info.st_mtim.tv_sec > 1000000001);
    } else if (test == "readlink_limits" || test == "readlinkat_limits") {
        const auto read = LoadFunction<std::int64_t (APS5_VABI*)(const char*, char*, std::size_t)>(sys, "readlink", patched);
        const auto readAt = LoadFunction<std::int64_t (APS5_VABI*)(int, const char*, char*, std::size_t)>(sys, "readlinkat", patched);
        Require(std::filesystem::create_directory(root / "end"));
        const std::error_code setupError = MakeLink("end", root / "p33", true);
#ifdef _WIN32
        if (setupError.value() == ERROR_PRIVILEGE_NOT_HELD || setupError == std::errc::permission_denied) {
            std::fputs("SKIP: Windows symbolic-link privileges unavailable\n", stderr);
            skipped = true;
        } else
#endif
        {
            Require(!setupError);
            for (int index = 32; index > 0; --index)
                Require(!MakeLink("p" + std::to_string(index + 1), root / ("p" + std::to_string(index)), true));
            constexpr char target[] = "target-not-followed";
            Require(!MakeLink(target, root / "end" / "leaf", false));
            Require(!MakeLink("cycle", root / "end" / "cycle", false));
            const auto call = [&](int variant, const std::string& suffix, char* output, std::size_t size) {
                const auto relative = (root / suffix).generic_string();
                switch (variant) {
                case 0: return read(relative.c_str(), output, size);
                case 1: return readAt(base, suffix.c_str(), output, size);
                case 2: return readAt(-100, relative.c_str(), output, size);
                default: return readAt(-1, ("/" + relative).c_str(), output, size);
                }
            };
            std::array<char, 64> output{};
            for (int variant = test == "readlinkat_limits" ? 1 : 0; variant < (test == "readlinkat_limits" ? 4 : 1); ++variant) {
                for (const auto* prefix : {"p3/", "p2/"}) {
                    output.fill('z');
                    Require(call(variant, std::string(prefix) + "leaf", output.data(), output.size()) == sizeof(target) - 1);
                    Require(std::memcmp(output.data(), target, sizeof(target) - 1) == 0);
                    Require(output[sizeof(target) - 1] == 'z');
                    Require(call(variant, std::string(prefix) + "cycle", output.data(), output.size()) == 5);
                    Require(std::memcmp(output.data(), "cycle", 5) == 0);
                }
                output.fill('z');
                const auto result = call(variant, "p1/leaf", output.data(), output.size());
                if (result != -1 || *error() != 62)
                    std::fprintf(stderr, "Expected ELOOP after 33 prefix links; variant %d returned %lld, errno %d\n", variant, static_cast<long long>(result), *error());
                Require(result == -1 && *error() == 62);
                for (const auto value : output) Require(value == 'z');
                Require(call(variant, "p1/leaf", nullptr, 0) == -1 && *error() == 62);
                Require(call(variant, "p1/leaf", nullptr, 1) == -1 && *error() == 62);
                Require(call(variant, "p1/missing", output.data(), output.size()) == -1 && *error() == 62);
                Require(call(variant, "p2/missing", output.data(), output.size()) == -1 && *error() == 2);
            }
        }
    } else if (test == "readlink_remounts") {
#ifdef __linux__
        const auto read = LoadFunction<std::int64_t (APS5_VABI*)(const char*, char*, std::size_t)>(sys, "readlink", patched);
        const auto unshares = [] {
            const pid_t child = fork();
            if (child == 0) _exit(unshare(CLONE_NEWUSER | CLONE_NEWNS) == 0 ? 0 : 1);
            int status = 0;
            return child > 0 && waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0;
        };
        if (!unshares()) {
            std::fputs("SKIP: unprivileged user and mount namespaces unavailable\n", stderr);
            skipped = true;
        } else {
            Require(std::filesystem::create_directory(root / "end"));
            Require(!MakeLink("end", root / "p31", true));
            for (int index = 30; index > 0; --index)
                Require(!MakeLink("p" + std::to_string(index + 1), root / ("p" + std::to_string(index)), true));
            Require(!MakeLink("cycle", root / "end" / "cycle", false));
            const pid_t churn = fork();
            Require(churn >= 0);
            if (churn == 0) {
                prctl(PR_SET_PDEATHSIG, SIGKILL);
                while (unshares()) {}
                _exit(1);
            }
            const auto path = (root / "p1" / "cycle").generic_string();
            std::array<char, 16> output{};
            int failures = 0;
            for (int call = 0; call < 20000; ++call)
                if (read(path.c_str(), output.data(), output.size()) != 5) ++failures;
            int status = 0;
            const bool churning = waitpid(churn, &status, WNOHANG) == 0;
            kill(churn, SIGKILL);
            waitpid(churn, &status, 0);
            if (failures != 0) std::fprintf(stderr, "readlink through 31 links failed %d of 20000 times while mount namespaces were created\n", failures);
            Require(churning && failures == 0);
        }
#else
        std::fputs("SKIP: mount namespaces are Linux only\n", stderr);
        skipped = true;
#endif
    } else if (test == "symlinkat") {
        const auto link = LoadFunction<int (APS5_VABI*)(const char*, int, const char*)>(sys, "symlinkat", patched);
        *error() = 71;
        const int result = link("data", base, "link");
#ifdef _WIN32
        if (result == -1 && *error() == 1) {
            std::fputs("SKIP: Windows symbolic-link privileges unavailable\n", stderr);
            skipped = true;
        } else
#endif
        {
            Require(result == 0);
#ifdef _WIN32
            const auto handle = CreateFileW((root / "link").c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
            Require(handle != INVALID_HANDLE_VALUE);
            std::array<std::byte, MAXIMUM_REPARSE_DATA_BUFFER_SIZE> data{};
            DWORD size = 0;
            const BOOL read = DeviceIoControl(handle, FSCTL_GET_REPARSE_POINT, nullptr, 0, data.data(), static_cast<DWORD>(data.size()), &size, nullptr);
            Require(CloseHandle(handle) != FALSE);
            Require(read != FALSE);
            struct Header {
                ULONG tag;
                USHORT dataLength, reserved, substituteOffset, substituteLength, printOffset, printLength;
                ULONG flags;
            } header{};
            static_assert(sizeof(Header) == 20);
            Require(size >= sizeof(header));
            std::memcpy(&header, data.data(), sizeof(header));
            Require(header.tag == IO_REPARSE_TAG_SYMLINK && (header.flags & 1) != 0);
            Require(header.dataLength == size - 8);
            const auto begin = sizeof(header) + header.substituteOffset;
            Require(begin <= size && header.substituteLength <= size - begin);
            Require(header.substituteLength == 4 * sizeof(wchar_t));
            Require(std::memcmp(data.data() + begin, L"data", header.substituteLength) == 0);
#else
            Require(std::filesystem::read_symlink(root / "link") == "data");
#endif
            std::ifstream stream(root / "link");
            std::string contents;
            stream >> contents;
            Require(contents == "data");
            Require(link("data", base, "link") == -1 && *error() == 17);
            std::filesystem::create_directory(root / "child");
            Require(link("../data", -100, (root / "child" / "parent").string().c_str()) == 0);
            std::ifstream parentStream(root / "child" / "parent");
            std::string parentContents;
            parentStream >> parentContents;
            Require(parentContents == "data");
            Require(link("data", -100, (root / "cwd").string().c_str()) == 0);
            Require(link("data", -1, ("/" + (root / "absolute").string()).c_str()) == 0);
        }
    } else if (test == "symlinkat_errors") {
        const auto link = LoadFunction<int (APS5_VABI*)(const char*, int, const char*)>(sys, "symlinkat", patched);
        Require(link("data", -1, "missing") == -1 && *error() == 9);
        Require(link("data", file, "missing") == -1 && *error() == 20);
        Require(link(nullptr, base, "missing") == -1 && *error() == 14);
        Require(link(reinterpret_cast<const char*>(1), base, "missing") == -1 && *error() == 14);
        Require(link("data", base, reinterpret_cast<const char*>(1)) == -1 && *error() == 14);
        Require(link("data", base, nullptr) == -1 && *error() == 14);
        Require(link("", base, "missing") == -1 && *error() == 2);
        Require(link(std::string(1024, 'x').c_str(), -1, "missing") == -1 && *error() == 63);
        Require(link("data", base, std::string(256, 'x').c_str()) == -1 && *error() == 63);
    } else if (test == "dirfd_clamps") {
        const auto mkdirAt = LoadFunction<int (APS5_VABI*)(int, const char*, std::uint16_t)>(sys, "mkdirat", patched);
        const auto fchmodAt = LoadFunction<int (APS5_VABI*)(int, const char*, int, int)>(sys, "fchmodat", patched);
        const auto unlinkAt = LoadFunction<int (APS5_VABI*)(int, const char*, int)>(sys, "unlinkat", patched);
        const auto renameAt = LoadFunction<int (APS5_VABI*)(int, const char*, int, const char*)>(sys, "renameat", patched);
        const auto linkAt = LoadFunction<int (APS5_VABI*)(int, const char*, int, const char*, int)>(sys, "linkat", patched);
        const auto readAt = LoadFunction<std::int64_t (APS5_VABI*)(int, const char*, char*, std::size_t)>(sys, "readlinkat", patched);
        const auto cwd = std::filesystem::current_path();
        const auto parent = cwd.parent_path();
        const auto tag = root.filename().string();
        const auto sentinel = parent / (tag + "-outside-sentinel");
        {
            std::ofstream stream(sentinel);
            stream << "sentinel";
            Require(stream.good());
        }
        const auto escapePath = "../../" + sentinel.filename().string();
        const auto local = [&](const std::string& suffix) { return "../../" + tag + "-" + suffix; };
        const auto localPath = [&](const std::string& suffix) { return cwd / (tag + "-" + suffix); };

        *error() = 71;
        Require(mkdirAt(base, local("clamp-dir").c_str(), 0755) == 0 && *error() == 71);
        Require(std::filesystem::is_directory(localPath("clamp-dir")) &&
            !std::filesystem::exists(parent / (tag + "-clamp-dir")));
        Require(std::filesystem::remove(localPath("clamp-dir")));

        {
            std::ofstream stream(localPath("inside-file"));
            stream << "inside";
            Require(stream.good());
        }
        *error() = 0;
        Require(fchmodAt(base, escapePath.c_str(), 0600, 0) == -1 && *error() == 2);
        {
            std::ifstream stream(sentinel);
            std::string contents;
            stream >> contents;
            Require(contents == "sentinel");
        }
        Require(fchmodAt(base, local("inside-file").c_str(), 0600, 0) == 0);

        *error() = 0;
        Require(unlinkAt(base, escapePath.c_str(), 0) == -1 && *error() == 2);
        Require(std::filesystem::exists(sentinel));
        Require(unlinkAt(base, local("inside-file").c_str(), 0) == 0 && !std::filesystem::exists(localPath("inside-file")));

        *error() = 0;
        Require(renameAt(base, escapePath.c_str(), base, local("rename-dst").c_str()) == -1 && *error() == 2);
        Require(std::filesystem::exists(sentinel) && !std::filesystem::exists(localPath("rename-dst")));
        {
            std::ofstream stream(localPath("rename-src"));
            stream << "rename";
            Require(stream.good());
        }
        Require(renameAt(base, local("rename-src").c_str(), base, local("rename-dst").c_str()) == 0);
        Require(!std::filesystem::exists(localPath("rename-src")) && std::filesystem::exists(localPath("rename-dst")));
        Require(std::filesystem::remove(localPath("rename-dst")));

        *error() = 0;
        Require(linkAt(base, escapePath.c_str(), base, local("link-dst").c_str(), 0) == -1 && *error() == 2);
        Require(std::filesystem::exists(sentinel) && !std::filesystem::exists(localPath("link-dst")));
        {
            std::ofstream stream(localPath("link-src"));
            stream << "link";
            Require(stream.good());
        }
        Require(linkAt(base, local("link-src").c_str(), base, local("link-dst").c_str(), 0) == 0);
        Require(std::filesystem::exists(localPath("link-dst")));
        Require(std::filesystem::remove(localPath("link-dst")) && std::filesystem::remove(localPath("link-src")));

        std::array<char, 64> output{};
        *error() = 0;
        Require(readAt(base, escapePath.c_str(), output.data(), output.size()) == -1 && *error() == 2);

        Require(std::filesystem::remove(sentinel));
    } else if (test == "dirfd_symlink_clamps") {
        const auto readAt = LoadFunction<std::int64_t (APS5_VABI*)(int, const char*, char*, std::size_t)>(sys, "readlinkat", patched);
        const auto symlinkAt = LoadFunction<int (APS5_VABI*)(const char*, int, const char*)>(sys, "symlinkat", patched);
        const auto cwd = std::filesystem::current_path();
        const auto parent = cwd.parent_path();
        const auto tag = root.filename().string();
        const auto local = [&](const std::string& suffix) { return "../../" + tag + "-" + suffix; };
        const auto localPath = [&](const std::string& suffix) { return cwd / (tag + "-" + suffix); };
        const std::error_code setup = MakeLink("data", localPath("inside-link"), false);
#ifdef _WIN32
        if (setup.value() == ERROR_PRIVILEGE_NOT_HELD || setup == std::errc::permission_denied) {
            std::fputs("SKIP: Windows symbolic-link privileges unavailable\n", stderr);
            skipped = true;
        } else
#endif
        {
            Require(!setup);
            std::array<char, 64> output{};
            output.fill('z');
            Require(readAt(base, local("inside-link").c_str(), output.data(), output.size()) == 4);
            Require(std::memcmp(output.data(), "data", 4) == 0);
            Require(std::filesystem::remove(localPath("inside-link")));

            Require(symlinkAt("data", base, local("clamp-link").c_str()) == 0);
            Require(std::filesystem::exists(std::filesystem::symlink_status(localPath("clamp-link"))));
            Require(!std::filesystem::exists(std::filesystem::symlink_status(parent / (tag + "-clamp-link"))));
            Require(std::filesystem::remove(localPath("clamp-link")));
        }
    } else {
        Require(false);
    }
    Require(close(file) == 0 && close(base) == 0);
#ifdef _WIN32
    RemoveLinks(root);
#endif
    std::filesystem::remove_all(root);
    return skipped ? 77 : 0;
}
