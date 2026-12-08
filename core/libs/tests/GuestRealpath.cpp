#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool value) { if (!value) std::abort(); }

static std::uintptr_t g_hostReadBegin = 0;
static std::size_t g_hostReadBytes = 0;
static bool g_hostReadUnexpected = false;
static std::uintptr_t g_hostWriteOutput = 0;

static void HostReadHook(std::uintptr_t address, std::size_t bytes) {
    if (bytes > 2 - g_hostReadBytes || address != g_hostReadBegin + g_hostReadBytes) {
        g_hostReadUnexpected = true;
        return;
    }
    g_hostReadBytes += bytes;
}

static void ThrowingHostReadHook(std::uintptr_t, std::size_t) {
    throw std::runtime_error("host read hook failure");
}

static void ThrowingHostWriteHook(std::uintptr_t, std::size_t) {
    throw std::runtime_error("host write hook failure");
}

static const char* UnreadablePage() {
#ifdef _WIN32
    void* page = VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_NOACCESS);
    Require(page != nullptr);
#else
    void* page = mmap(nullptr, static_cast<std::size_t>(sysconf(_SC_PAGESIZE)), PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(page != MAP_FAILED);
#endif
    return static_cast<const char*>(page);
}

static bool Resolves(const std::string& path, const std::string& expected) {
    char out[1024];
    std::memset(out, 'x', sizeof(out));
    return realpath_nid_postfix(path.c_str(), out) == out && expected == out;
}

static bool Fails(const char* path, int error, const std::string& trouble = {}) {
    char out[1024];
    std::memset(out, 'x', sizeof(out));
    *__error_nid_postfix() = 0;
    if (realpath_nid_postfix(path, out) != nullptr || *__error_nid_postfix() != error) return false;
    return trouble.empty() || trouble == out;
}

int main() {
    std::array<void*, 10> api{};
    ApplicationHeapRegister_nid_no_patch(api.data());
    const auto host = std::filesystem::canonical(std::filesystem::current_path());
    const auto name = "anyps5-realpath-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto directory = host / name;
    Require(std::filesystem::create_directories(directory / "sub"));
    { std::ofstream file(directory / "file.txt"); file << "file"; }
    { std::ofstream file(directory / "sub" / "inner.txt"); file << "inner"; }
    const std::string guest = "/" + name;

    Require(Resolves("/", "/"));
    Require(Resolves(guest, guest));
    Require(Resolves(guest + "/", guest));
    Require(Resolves(guest + "/sub/../file.txt", guest + "/file.txt"));
    Require(Resolves(guest + "/./sub//inner.txt", guest + "/sub/inner.txt"));
    Require(Resolves("/../.." + guest + "/sub/", guest + "/sub"));
    Require(Resolves(guest + "/sub/..", guest));
    Require(Resolves("/..", "/"));
    Require(Resolves(guest + "\\sub\\..\\file.txt", guest + "/file.txt"));
    Require(Resolves("\\" + name + "\\sub\\", guest + "/sub"));

    std::string upper = guest;
    for (auto& character : upper) character = static_cast<char>(std::toupper(static_cast<unsigned char>(character)));
    Require(Resolves(upper + "/file.txt", upper + "/file.txt"));

    Require(chdir_nid_postfix(guest.c_str()) == 0);
    Require(Resolves("sub/inner.txt", guest + "/sub/inner.txt"));
    Require(Resolves("../" + name + "/file.txt", guest + "/file.txt"));
    Require(Resolves(".", guest));
    Require(Resolves("sub/./../sub", guest + "/sub"));
    Require(Resolves("..", "/"));
    Require(chdir_nid_postfix("/") == 0);

    AddPathAlias_nid_no_patch("realpath-alias", directory.string().c_str());
    Require(Resolves("/realpath-alias/sub/../file.txt", "/realpath-alias/file.txt"));
    Require(Fails("/realpath-alias/missing", 2, "/realpath-alias/missing"));
    RemovePathAlias_nid_no_patch("realpath-alias");
    BlockPathAlias_nid_no_patch("realpath-blocked");
    Require(Fails("/realpath-blocked/x", 2, "/realpath-blocked"));

    char* allocated = realpath_nid_postfix((guest + "/file.txt").c_str(), nullptr);
    Require(allocated != nullptr && guest + "/file.txt" == allocated);
    free_nid_postfix(allocated);

    Require(Fails(nullptr, 22));
    char guardedOutput[1024];
    std::memset(guardedOutput, 'x', sizeof(guardedOutput));
    const char rootPath[16] = "/";
    g_hostReadBegin = reinterpret_cast<std::uintptr_t>(rootPath);
    g_hostReadBytes = 0;
    g_hostReadUnexpected = false;
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(&HostReadHook);
    char* rootResult = realpath_nid_postfix(rootPath, guardedOutput);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    Require(rootResult == guardedOutput && std::strcmp(guardedOutput, "/") == 0);
    Require(g_hostReadBytes == 2 && !g_hostReadUnexpected);
    std::memset(guardedOutput, 'x', sizeof(guardedOutput));
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(&ThrowingHostReadHook);
    *__error_nid_postfix() = 0;
    Require(realpath_nid_postfix((guest + "/file.txt").c_str(), guardedOutput) == nullptr &&
        *__error_nid_postfix() == 14 && guardedOutput[0] == 'x');
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);

    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ThrowingHostWriteHook);
    *__error_nid_postfix() = 0;
    Require(realpath_nid_postfix((guest + "/file.txt").c_str(), guardedOutput) == nullptr &&
        *__error_nid_postfix() == 14 && guardedOutput[0] == 'x');
    *__error_nid_postfix() = 0;
    Require(realpath_nid_postfix((guest + "/missing").c_str(), guardedOutput) == nullptr &&
        *__error_nid_postfix() == 2 && guardedOutput[0] == 'x');

    g_hostWriteOutput = reinterpret_cast<std::uintptr_t>(guardedOutput);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch([](std::uintptr_t address, std::size_t bytes) {
        if (address != g_hostWriteOutput) ThrowingHostWriteHook(address, bytes);
    });
    *__error_nid_postfix() = 0;
    Require(realpath_nid_postfix(".", guardedOutput) == nullptr &&
        *__error_nid_postfix() == 14 && std::strcmp(guardedOutput, ".") == 0);

    std::memset(guardedOutput, 'x', sizeof(guardedOutput));
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch([](std::uintptr_t address, std::size_t bytes) {
        if (address == g_hostWriteOutput) ThrowingHostWriteHook(address, bytes);
    });
    *__error_nid_postfix() = 0;
    Require(realpath_nid_postfix((name + "/missing").c_str(), guardedOutput) == nullptr &&
        *__error_nid_postfix() == 2 && guardedOutput[0] == 'x');

    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch([](std::uintptr_t address, std::size_t) {
        if (address == g_hostWriteOutput) throw std::bad_alloc();
    });
    const std::string file = name + "/file.txt";
    for (const std::string& input : {file, "/" + file}) {
        *__error_nid_postfix() = 0;
        Require(realpath_nid_postfix(input.c_str(), guardedOutput) == nullptr &&
            *__error_nid_postfix() == 12 && guardedOutput[0] == 'x');
    }
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);

    for (const char* unusable : {reinterpret_cast<const char*>(0x10), UnreadablePage()}) {
        *__error_nid_postfix() = 0;
        Require(realpath_nid_postfix(unusable, nullptr) == nullptr && *__error_nid_postfix() == 14);
        char out[1024];
        *__error_nid_postfix() = 0;
        Require(realpath_nid_postfix(unusable, out) == nullptr && *__error_nid_postfix() == 14);
        *__error_nid_postfix() = 0;
        Require(realpath_nid_postfix((guest + "/file.txt").c_str(), const_cast<char*>(unusable)) == nullptr && *__error_nid_postfix() == 14);
        *__error_nid_postfix() = 0;
        Require(realpath_nid_postfix((guest + "/missing").c_str(), const_cast<char*>(unusable)) == nullptr && *__error_nid_postfix() == 2);
    }
    const std::string unbounded(4096, 'a');
    *__error_nid_postfix() = 0;
    Require(realpath_nid_postfix(unbounded.c_str(), nullptr) == nullptr && *__error_nid_postfix() == 63);
    Require(Fails("", 2));
    Require(Fails((guest + "/missing").c_str(), 2, guest + "/missing"));
    Require(Fails((guest + "/missing/../file.txt").c_str(), 2, guest + "/missing"));
    Require(Fails((guest + "/file.txt/").c_str(), 20, guest + "/file.txt"));
    Require(Fails((guest + "/file.txt/x").c_str(), 20, guest + "/file.txt"));
    Require(Fails((guest + "/file.txt/.").c_str(), 20));
    Require(Fails((guest + "/file.txt/..").c_str(), 20));

    const std::string overflowing = "/" + std::string(1023, 'a');
    Require(Fails(overflowing.c_str(), 63, overflowing.substr(0, 1023)));
    const std::string longInput = guest + "/sub/" + std::string(1024, '.') + "/inner.txt";
    Require(Fails(longInput.c_str(), 63));
    std::string boundary = guest;
    while (boundary.size() + 8 <= 1023) boundary += "/missing";
    boundary += "/" + std::string(1023 - boundary.size() - 1, 'm');
    Require(boundary.size() == 1023);
    Require(Fails(boundary.c_str(), 2, guest + "/missing"));

    *__error_nid_postfix() = 0;
    Require(realpath_nid_postfix((guest + "/missing").c_str(), nullptr) == nullptr && *__error_nid_postfix() == 2);
    Require(Fails((guest + "/\xff").c_str(), 2, guest + "/\xff"));
    Require(Fails("/\xff", 2, "/\xff"));

    const auto createLink = [&](const std::filesystem::path& link, const std::string& target, bool toDirectory) {
#ifdef _WIN32
        return CreateSymbolicLinkW(link.c_str(), std::filesystem::path(target).make_preferred().c_str(),
            (toDirectory ? SYMBOLIC_LINK_FLAG_DIRECTORY : 0) | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) != 0;
#else
        std::error_code linkError;
        if (toDirectory) std::filesystem::create_directory_symlink(target, link, linkError);
        else std::filesystem::create_symlink(target, link, linkError);
        return !linkError;
#endif
    };
    std::vector<std::filesystem::path> files, directories;
    const auto fileLink = [&](const std::filesystem::path& link, const std::string& target) {
        files.push_back(link);
        return createLink(link, target, false);
    };
    if (fileLink(directory / "file-link", "file.txt")) {
        directories.push_back(directory / "directory-link");
        Require(createLink(directory / "directory-link", "sub", true));
        Require(fileLink(directory / "dangling-link", "missing"));
        Require(fileLink(directory / "loop-a", "loop-b") && fileLink(directory / "loop-b", "loop-a"));
        Require(fileLink(directory / "chain-link", "file-link"));
        Require(fileLink(directory / "sub" / "up-link", "../file.txt"));
        Require(Resolves(guest + "/file-link", guest + "/file.txt"));
        Require(Resolves(guest + "/directory-link", guest + "/sub"));
        Require(Resolves(guest + "/directory-link/inner.txt", guest + "/sub/inner.txt"));
        Require(Resolves(guest + "/directory-link/../file.txt", guest + "/file.txt"));
        Require(Resolves(guest + "/chain-link", guest + "/file.txt"));
        Require(Resolves(guest + "/sub/up-link", guest + "/file.txt"));
        Require(Resolves(guest + "/directory-link/up-link", guest + "/file.txt"));
        Require(Resolves(guest + "/directory-link/", guest + "/sub"));
        directories.push_back(directory / "absolute-link");
        Require(createLink(directory / "absolute-link", (directory / "sub").string(), true));
        Require(Resolves(guest + "/absolute-link/inner.txt", guest + "/absolute-link/inner.txt"));
        Require(Resolves(guest + "/absolute-link/up-link", guest + "/absolute-link/up-link"));
        Require(std::filesystem::create_directories(directory / "sub" / "nested"));
        Require(Resolves(guest + "/absolute-link/nested/../up-link", guest + "/absolute-link/up-link"));
        Require(Resolves(guest + "/absolute-link/../file-link", guest + "/file.txt"));
        Require(Resolves(guest + "/absolute-link/../directory-link/inner.txt", guest + "/sub/inner.txt"));
        Require(Fails((guest + "/absolute-link/../dangling-link").c_str(), 2, guest + "/missing"));
        Require(Fails((guest + "/dangling-link").c_str(), 2, guest + "/missing"));
        Require(Fails((guest + "/dangling-link/x").c_str(), 2, guest + "/missing"));
        Require(Fails((guest + "/loop-a").c_str(), 62));
        Require(Fails((guest + "/file-link/x").c_str(), 20));
        Require(Fails((guest + "/file-link/").c_str(), 20));
        const std::string seg(200, 'a');
        const std::string p1 = "rp-" + std::string(197, 'a');
        const std::string p2 = p1 + "/" + seg;
        const std::string p3 = p2 + "/" + seg;
        const std::string p4 = p3 + "/" + seg;
        const std::string p5 = p4 + "/" + std::string(214, 'a');
        const std::string deepParent = "/" + p5;
        const std::string deepGuest = deepParent + "/sub";
        for (const auto* a : {&p5, &p4, &p3, &p2, &p1}) AddPathAlias_nid_no_patch(a->c_str(), directory.string().c_str());
        directories.push_back(directory / "hop1");
        directories.push_back(directory / "hop2");
        Require(createLink(directory / "hop1", "../" + p2 + "/hop2", true));
        Require(createLink(directory / "hop2", seg + "/" + seg + "/" + std::string(214, 'a') + "/sub", true));
        Require(deepParent.size() == 1019 && deepGuest.size() == 1023);
        Require(Resolves(guest + "/hop1", deepGuest));
        Require(Resolves(guest + "/hop1/", deepGuest));
        for (const char* rest : {"//", "/.", "/./", "/..", "/../sub", "/x"}) {
            Require(Fails((guest + "/hop1" + rest).c_str(), 63, deepGuest));
        }
        for (const auto* a : {&p5, &p4, &p3, &p2, &p1}) RemovePathAlias_nid_no_patch(a->c_str());
        for (int index = 0; index < 34; ++index) {
            Require(fileLink(directory / ("long-" + std::to_string(index)), index == 33 ? "file.txt" : "long-" + std::to_string(index + 1)));
        }
        Require(Resolves(guest + "/long-1", guest + "/file.txt"));
        Require(Fails((guest + "/long-0").c_str(), 62));
    }
#ifdef _WIN32
    for (const auto& link : files) DeleteFileW(link.c_str());
    for (const auto& link : directories) RemoveDirectoryW(link.c_str());
#endif

    std::filesystem::remove_all(directory);
    return 0;
}
