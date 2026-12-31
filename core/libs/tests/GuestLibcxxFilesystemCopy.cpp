#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/FilesystemForwards.hpp"
#include "prx/libc/include/GuestErrno.hpp"
#include "prx/libkernel_sys/include/Api.hpp"
#include "prx/libkernel/File/include/File.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>

#ifndef _WIN32
#include <unistd.h>
#endif

namespace {

constexpr auto Copy = _ZNSt3__14__fs10filesystem6__copyERKNS1_4pathES4_NS1_12copy_optionsEPNS_10error_codeE_nid_postfix;
constexpr auto CopyFile_ = _ZNSt3__14__fs10filesystem11__copy_fileERKNS1_4pathES4_NS1_12copy_optionsEPNS_10error_codeE_nid_postfix;

constexpr int Overflow = 84;
constexpr int NameTooLong = 63;
constexpr int NoSuchFile = 2;
constexpr int IoError = 5;
constexpr int BadDescriptor = 9;
constexpr int Exists = 17;
constexpr int NotDirectory = 20;
constexpr int IsDirectory = 21;
constexpr int NotSupported = 45;
constexpr int FunctionNotSupported = 78;
constexpr int KernelIoError = static_cast<int>(0x80020005u);

constexpr std::uint16_t None = 0;
constexpr std::uint16_t SkipExisting = 1;
constexpr std::uint16_t OverwriteExisting = 2;
constexpr std::uint16_t UpdateExisting = 4;
constexpr std::uint16_t Recursive = 8;
constexpr std::uint16_t DirectoriesOnly = 64;
constexpr std::uint16_t CreateSymlinks = 128;
constexpr std::uint16_t CreateHardLinks = 256;
constexpr std::uint16_t CopySymlinks = 16;
constexpr std::uint16_t SkipSymlinks = 32;

std::filesystem::path host;

void* APS5_VABI Allocate(std::size_t bytes) { return std::malloc(bytes ? bytes : 1); }
void APS5_VABI Free(void* pointer) { std::free(pointer); }
void* APS5_VABI Callocate(std::size_t count, std::size_t bytes) { return std::calloc(count ? count : 1, bytes ? bytes : 1); }
void* APS5_VABI Reallocate(void*, std::size_t) { throw std::runtime_error("unexpected reallocation"); }
void* APS5_VABI Align(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI Realign(void*, std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned reallocation"); }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }

void Require(bool condition, const std::string& failure) {
    if (condition) return;
    std::fprintf(stderr, "libc++ filesystem copy: %s\n", failure.c_str());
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

void RequireError(const ErrorCode& error, int expected, const std::string& operation) {
    const bool generic = error.category == _ZNSt3__116generic_categoryEv_nid_postfix();
    Require(error.value == expected && error.reserved == 0xa5a5a5a5u && error.category != nullptr && generic == (expected != 0),
        operation + " gave the error " + std::to_string(error.value) + " instead of " + std::to_string(expected));
}

void RequireCopy(const std::string& from, const std::string& to, std::uint16_t options, int error) {
    ErrorCode code;
    Copy(GuestPath(from), GuestPath(to), options, &code);
    RequireError(code, error, "__copy " + from + " " + to + " " + std::to_string(options));
}

void RequireCopyFile(const std::string& from, const std::string& to, std::uint16_t options, bool copied, int error) {
    const auto name = "__copy_file " + from + " " + to + " " + std::to_string(options);
    ErrorCode code;
    Require(CopyFile_(GuestPath(from), GuestPath(to), options, &code) == copied, "unexpected result from " + name);
    RequireError(code, error, name);
}

void Write(const std::string& path, const std::string& contents) {
    std::ofstream(host / path, std::ios::binary) << contents;
}

void RequireContents(const std::string& path, const std::string& expected) {
    std::ifstream stream(host / path, std::ios::binary);
    const std::string contents{std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
    Require(stream.is_open() && contents == expected, "unexpected contents of " + path);
}

void RequireMissing(const std::string& path) {
    Require(!std::filesystem::exists(std::filesystem::symlink_status(host / path)), path + " must not exist");
}

std::string Pattern(std::size_t size) {
    std::string text(size, '\0');
    for (std::size_t i = 0; i < size; ++i) text[i] = static_cast<char>((i * 31 + i / 251) & 0xff);
    return text;
}

void CheckContents() {
    for (const std::size_t size : {0u, 1u, 65535u, 65536u, 65537u, 300000u}) {
        const auto text = Pattern(size);
        Write("source", text);
        RequireCopyFile("source", "target", None, true, 0);
        RequireContents("target", text);
        RequireContents("source", text);
        std::filesystem::remove(host / "target");
    }
}

void CheckExisting() {
    Write("source", "new");
    Write("target", "previous contents");
    RequireCopyFile("source", "target", None, false, Exists);
    RequireCopyFile("source", "target", SkipExisting, false, 0);
    RequireContents("target", "previous contents");
    RequireCopyFile("source", "target", OverwriteExisting, true, 0);
    RequireContents("target", "new");

    const auto time = std::filesystem::last_write_time(host / "source");
    std::filesystem::last_write_time(host / "source", time);
    Write("target", "previous contents");
    std::filesystem::last_write_time(host / "target", time);
    RequireCopyFile("source", "target", UpdateExisting, false, 0);
    std::filesystem::last_write_time(host / "target", time + std::chrono::seconds(10));
    RequireCopyFile("source", "target", UpdateExisting, false, 0);
    RequireContents("target", "previous contents");
    std::filesystem::last_write_time(host / "target", time - std::chrono::milliseconds(20));
    RequireCopyFile("source", "target", UpdateExisting, true, 0);
    RequireContents("target", "new");

    RequireCopyFile("source", "source", OverwriteExisting, false, Exists);
    RequireCopyFile("source", "../libcxx-filesystem-copy/source", OverwriteExisting, false, Exists);
    RequireContents("source", "new");
}

void CheckFileErrors() {
    std::filesystem::create_directory(host / "directory");
    RequireCopyFile("missing", "copy", None, false, NoSuchFile);
    RequireCopyFile("source/x", "copy", None, false, NotDirectory);
    RequireCopyFile("source", "missing/copy", None, false, NoSuchFile);
    RequireCopyFile("directory", "copy", None, false, NotSupported);
    RequireCopyFile("source", "directory", OverwriteExisting, false, NotSupported);
    RequireMissing("copy");
}

template <typename TChange>
void WithForwards(TChange change, int error, const std::string& target) {
    const auto* registered = RegisteredFilesystemForwards_nid_no_patch();
    auto forwards = *registered;
    change(forwards);
    RegisterFilesystemForwards_nid_no_patch(&forwards);
    ErrorCode code;
    const bool copied = CopyFile_(GuestPath("source"), GuestPath(target), OverwriteExisting, &code);
    RegisterFilesystemForwards_nid_no_patch(registered);
    Require(copied == (error == 0), "unexpected result from __copy_file with replaced kernel calls");
    RequireError(code, error, "__copy_file with replaced kernel calls");
}

void CheckTransfers() {
    const std::string text = Pattern(100);
    Write("source", text);
    WithForwards([](auto& forwards) {
        forwards.write = [](int descriptor, const void* buffer, std::size_t size) APS5_VABI -> std::int64_t {
            return sceKernelWrite(descriptor, buffer, size > 7 ? 7 : size);
        };
    }, 0, "target");
    RequireContents("target", text);
    WithForwards([](auto& forwards) {
        forwards.write = [](int, const void*, std::size_t) APS5_VABI -> std::int64_t { return 0; };
    }, IoError, "target");
    WithForwards([](auto& forwards) {
        forwards.read = [](int, void*, std::size_t) APS5_VABI -> std::int64_t { return KernelIoError; };
    }, IoError, "target");
    Write("target", "kept");
    WithForwards([](auto& forwards) {
        forwards.posixStat = [](const char* path, FileStat* status) APS5_VABI -> int {
            const int result = stat_nid_postfix(path, status);
            ++status->st_ino;
            return result;
        };
    }, BadDescriptor, "target");
    RequireContents("target", "kept");
    WithForwards([](auto& forwards) {
        forwards.close = [](int descriptor) APS5_VABI -> int {
            sceKernelClose(descriptor);
            throw std::runtime_error("close failed");
        };
    }, 0, "target");
    RequireContents("target", text);
    std::filesystem::create_hard_link(host / "source", host / "alias");
    WithForwards([](auto& forwards) {
        forwards.pathIdentity = [](const char* path, File::FileIdentity* identity) {
            *identity = {1, std::strlen(path), false};
            return true;
        };
    }, Exists, "alias");
    RequireContents("source", text);
    std::filesystem::remove(host / "alias");
}

void CheckTree() {
    std::filesystem::create_directories(host / "tree/inner/empty");
    Write("tree/one", "1");
    Write("tree/inner/two", "22");

    RequireCopy("tree", "flat", None, 0);
    RequireContents("flat/one", "1");
    RequireMissing("flat/inner");

    RequireCopy("tree", "deep", Recursive, 0);
    RequireContents("deep/one", "1");
    RequireContents("deep/inner/two", "22");
    Require(std::filesystem::is_directory(host / "deep/inner/empty"), "an empty directory was not copied");

    RequireCopy("tree", "deep", Recursive, Exists);
    Write("tree/inner/two", "changed");
    Write("deep/extra", "kept");
    RequireCopy("tree", "deep", Recursive | SkipExisting, 0);
    RequireContents("deep/inner/two", "22");
    RequireCopy("tree/", "deep/", Recursive | OverwriteExisting, 0);
    RequireContents("deep/inner/two", "changed");
    RequireContents("deep/extra", "kept");

    RequireCopy("tree", "directories", Recursive | DirectoriesOnly, 0);
    Require(std::filesystem::is_directory(host / "directories/inner/empty"), "directories_only did not copy the directories");
    RequireMissing("directories/one");
    RequireMissing("directories/inner/two");

    RequireCopy("tree", "ignored", OverwriteExisting, 0);
    RequireMissing("ignored");
}

void CheckDispatch() {
    Write("source", "new");
    RequireCopy("source", "single", None, 0);
    RequireContents("single", "new");
    RequireCopy("source", "single", None, Exists);
    RequireCopy("tree/inner/two", "directory", None, 0);
    RequireContents("directory/two", "changed");
    RequireCopy("source", "directory/", None, 0);
    RequireContents("directory/source", "new");
    RequireCopy("source", "unwritten", DirectoriesOnly, 0);
    RequireMissing("unwritten");

    RequireCopy("missing", "copy", None, NoSuchFile);
    RequireCopy("source/x", "copy", None, NotDirectory);
    RequireCopy("tree", "source", Recursive, FunctionNotSupported);
    RequireCopy("source", "source", OverwriteExisting, FunctionNotSupported);
    RequireCopy("tree", "tree/inner/..", Recursive, FunctionNotSupported);
    RequireCopy("tree", "missing/copy", Recursive, NoSuchFile);
    RequireCopy("tree", "copy", Recursive | CreateSymlinks, IsDirectory);
    RequireMissing("copy");
}

#ifndef _WIN32
void CheckPermissions() {
    using std::filesystem::perms;
    const auto permissions = [](const std::string& path) { return std::filesystem::status(host / path).permissions(); };
    std::filesystem::permissions(host / "source", perms::owner_all);
    RequireCopyFile("source", "private", None, true, 0);
    Require(permissions("private") == perms::owner_all, "a new copy must take the permissions of its source");
    std::filesystem::permissions(host / "source", perms::owner_read | perms::owner_write);
    RequireCopyFile("source", "private", OverwriteExisting, true, 0);
    Require(permissions("private") == (perms::owner_read | perms::owner_write), "an overwritten copy must take the permissions of its source");
    std::filesystem::create_directory(host / "closed");
    std::filesystem::permissions(host / "closed", perms::owner_all);
    RequireCopy("closed", "closed copy", None, 0);
    Require(permissions("closed copy") == perms::owner_all, "a copied directory must take the permissions of its source");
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
    RequireThrown([] { Copy(GuestPath("missing"), GuestPath("z"), None, nullptr); },
        "filesystem error: in copy: No such file or directory [\"missing\"] [\"z\"]");
    RequireThrown([] { CopyFile_(GuestPath("source"), GuestPath("single"), None, nullptr); },
        "filesystem error: in copy_file: File exists [\"single\"] [\"source\"]");
    RequireThrown([] { Copy(GuestPath("tree"), GuestPath("deep"), Recursive | CreateSymlinks, nullptr); },
        "filesystem error: in copy: Is a directory [\"tree\"] [\"deep\"]");
    RequireThrown([] { Copy(GuestPath("tree"), GuestPath("missing/copy"), Recursive, nullptr); },
        "filesystem error: in create_directory: No such file or directory [\"missing/copy\"] [\"tree\"]");
    Copy(GuestPath("source"), GuestPath("without error"), None, nullptr);
    RequireContents("without error", "new");
}
#endif

void CheckLinkProvider() {
    const auto* links = RegisteredFilesystemLinkForwards_nid_no_patch();
    Require(links && links->link && links->symlink && links->readlink, "missing link calls");
    RegisterFilesystemLinkForwards_nid_no_patch(nullptr);
    RequireCopy("source", "ordinary", None, 0);
    RequireContents("ordinary", "new");
    RequireCopy("source", "copy", DirectoriesOnly | CreateHardLinks, 0);
    RequireCopy("missing", "copy", CreateSymlinks, NoSuchFile);
    bool rejected = false;
    try {
        RequireCopy("source", "copy", CreateHardLinks, 0);
    } catch (const std::runtime_error& error) {
        rejected = std::string(error.what()) == "libc++ filesystem: libkernel_sys link calls are not registered";
    }
    RegisterFilesystemLinkForwards_nid_no_patch(links);
    Require(rejected, "creating a link without libkernel_sys must fail");
    RequireMissing("copy");
}

void CheckHardLinks() {
    Write("original", "before");
    RequireCopy("original", "hard", CreateHardLinks, 0);
    Require(std::filesystem::equivalent(host / "original", host / "hard"), "hard link has a different identity");
    Write("hard", "after");
    RequireContents("original", "after");
    RequireCopy("original", "hard", CreateHardLinks, FunctionNotSupported);
    RequireCopy("original", "single", CreateHardLinks, Exists);
    RequireContents("single", "new");
    RequireCopy("original", "missing/hard", CreateHardLinks, NoSuchFile);
    RequireCopy("original", "directory", CreateHardLinks, Exists);
    RequireMissing("directory/original");
    RequireCopy("tree", "hard-tree", Recursive | CreateHardLinks, 0);
    Require(std::filesystem::equivalent(host / "tree/inner/two", host / "hard-tree/inner/two"), "nested file is not a hard link");
#ifndef __APPLE__
    RequireThrown([] { Copy(GuestPath("original"), GuestPath("single"), CreateHardLinks, nullptr); },
        "filesystem error: in create_hard_link: File exists [\"original\"] [\"single\"]");
#endif
}

void RequireLink(const char* path, const std::string& expected) {
    char buffer[128];
    const auto length = readlink_nid_postfix(path, buffer, sizeof(buffer));
    Require(length == static_cast<std::int64_t>(expected.size()) && std::memcmp(buffer, expected.data(), expected.size()) == 0,
        std::string("unexpected link target for ") + path);
}

void CheckReadFailures() {
    const auto* links = RegisteredFilesystemLinkForwards_nid_no_patch();
    auto forwards = *links;
    forwards.readlink = [](const char*, char*, std::size_t) APS5_VABI -> std::int64_t {
        *__error_nid_postfix() = IoError;
        return -1;
    };
    RegisterFilesystemLinkForwards_nid_no_patch(&forwards);
    RequireCopy("link", "copy", CopySymlinks, IoError);
    RequireCopy("link", "copy", SkipSymlinks, 0);
    RequireCopy("link", "single", CopySymlinks, Exists);
#ifndef __APPLE__
    RequireThrown([] { Copy(GuestPath("link"), GuestPath("copy"), CopySymlinks, nullptr); },
        "filesystem error: in read_symlink: Input/output error [\"link\"]");
#endif
    forwards.readlink = [](const char*, char* buffer, std::size_t size) APS5_VABI -> std::int64_t {
        Require(size == 1025, "unexpected readlink capacity");
        std::memset(buffer, 'x', size);
        return 1024;
    };
    RequireCopy("link", "copy", CopySymlinks, NameTooLong);
    RequireMissing("copy");
    forwards.readlink = [](const char*, char* buffer, std::size_t size) APS5_VABI -> std::int64_t {
        std::memset(buffer, 'x', size);
        return static_cast<std::int64_t>(size);
    };
    forwards.symlink = [](const char*, const char*) APS5_VABI -> int {
        throw std::runtime_error("attempt to create a truncated symbolic link");
    };
    RequireCopy("link", "copy", CopySymlinks, Overflow);
    RegisterFilesystemLinkForwards_nid_no_patch(links);
    RequireMissing("copy");
}

void CheckLinks() {
    CheckLinkProvider();
    CheckHardLinks();
    RequireCopy("original", "directory", CreateSymlinks, Exists);
    RequireMissing("directory/original");
    RequireCopy("source", "missing/link", CreateSymlinks, NoSuchFile);
    if (symlink_nid_postfix("source", "link") != 0) {
#ifdef _WIN32
        Require(*__error_nid_postfix() == 1, "unexpected symlink setup failure");
        RequireCopy("source", "copy", CreateSymlinks, 1);
        RequireMissing("copy");
        std::puts("SKIP remaining symlink checks because Windows denied symlink creation (guest EPERM)");
        return;
#else
        Require(false, "symlink setup failed");
#endif
    }
    RequireCopy("source", "created", CreateSymlinks, 0);
    RequireLink("created", "source");
    RequireCopy("link", "followed", None, 0);
    Require(std::filesystem::is_regular_file(std::filesystem::symlink_status(host / "followed")), "a followed link was not copied as a file");
    RequireContents("followed", "new");
    RequireCopy("link", "copy", SkipSymlinks, 0);
    RequireMissing("copy");
    RequireCopy("link", "followed", CopySymlinks, Exists);
    RequireCopy("link", "source", None, FunctionNotSupported);
    RequireCopy("link", "link", SkipSymlinks, FunctionNotSupported);
    RequireCopy("link", "created", SkipSymlinks, 0);
    CheckReadFailures();
    RequireCopy("link", "copy", CopySymlinks, 0);
    RequireLink("copy", "source");
    RequireCopy("link", "missing/copy", CopySymlinks, NoSuchFile);
#ifndef __APPLE__
    RequireThrown([] { Copy(GuestPath("link"), GuestPath("missing/copy"), CopySymlinks, nullptr); },
        "filesystem error: in create_symlink: No such file or directory [\"source\"] [\"missing/copy\"]");
#endif
#ifndef _WIN32
    constexpr char target[] = "missing//child";
    Require(symlink_nid_postfix(target, "repeated") == 0, "repeated separator link setup failed");
    RequireCopy("repeated", "repeated-copy", CopySymlinks, 0);
    char bytes[sizeof(target)];
    const auto length = ::readlink((host / "repeated-copy").c_str(), bytes, sizeof(bytes));
    Require(length == static_cast<ssize_t>(sizeof(target) - 1) && std::memcmp(bytes, target, sizeof(target) - 1) == 0,
        "copy changed the stored symlink target");
    Require(unlink_nid_postfix("repeated-copy") == 0 && unlink_nid_postfix("repeated") == 0, "repeated separator link cleanup failed");
#endif
    std::filesystem::create_directory(host / "links");
    Require(symlink_nid_postfix("nowhere", "links/dangling") == 0, "dangling link setup failed");
    RequireCopy("links/dangling", "missing-target", None, NoSuchFile);
    RequireCopy("links", "links-copy", Recursive | CopySymlinks, 0);
    RequireLink("links-copy/dangling", "nowhere");
    std::filesystem::create_directory(host / "links-existing");
    Write("links-existing/dangling", "kept");
    RequireCopy("links", "links-existing", Recursive | CopySymlinks, Exists);
    RequireContents("links-existing/dangling", "kept");
    for (const auto* path : {"links-copy/dangling", "links/dangling", "copy", "created", "link"})
        Require(unlink_nid_postfix(path) == 0, std::string("failed to remove ") + path);
}

}

int main() {
    const std::array<void*, 10> heap{
        reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Free), reinterpret_cast<void*>(Callocate),
        reinterpret_cast<void*>(Reallocate), reinterpret_cast<void*>(Align), reinterpret_cast<void*>(Realign),
        reinterpret_cast<void*>(PosixAlign)};
    ApplicationHeapRegister_nid_no_patch(heap.data());
    host = std::filesystem::current_path() / "libcxx-filesystem-copy";
    std::filesystem::remove_all(host);
    Require(std::filesystem::create_directory(host), "the test directory was not created");
    Require(chdir_nid_postfix("/libcxx-filesystem-copy") == 0, "guest chdir failed");
    CheckContents();
    CheckExisting();
    CheckFileErrors();
    CheckTransfers();
    CheckTree();
    CheckDispatch();
    CheckLinks();
#ifndef _WIN32
    CheckPermissions();
#endif
#ifndef __APPLE__
    CheckExceptions();
#endif
    Require(chdir_nid_postfix("/") == 0, "guest chdir to the root failed");
    std::filesystem::remove_all(host);
    std::puts("libc++ filesystem copy checks passed");
    return 0;
}
