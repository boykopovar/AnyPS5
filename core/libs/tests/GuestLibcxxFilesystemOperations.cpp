#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/FilesystemForwards.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "GuardedBuffer.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

namespace {

constexpr auto RootDirectory = _ZNKSt3__14__fs10filesystem4path16__root_directoryEv_nid_postfix;
constexpr auto Filename = _ZNKSt3__14__fs10filesystem4path10__filenameEv_nid_postfix;
constexpr auto Extension = _ZNKSt3__14__fs10filesystem4path11__extensionEv_nid_postfix;
constexpr auto ParentPath = _ZNKSt3__14__fs10filesystem4path13__parent_pathEv_nid_postfix;
constexpr auto Status = _ZNSt3__14__fs10filesystem8__statusERKNS1_4pathEPNS_10error_codeE_nid_postfix;
constexpr auto SymlinkStatus = _ZNSt3__14__fs10filesystem16__symlink_statusERKNS1_4pathEPNS_10error_codeE_nid_postfix;
constexpr auto LastWriteTime = _ZNSt3__14__fs10filesystem17__last_write_timeERKNS1_4pathEPNS_10error_codeE_nid_postfix;
constexpr auto RemoveAll = _ZNSt3__14__fs10filesystem12__remove_allERKNS1_4pathEPNS_10error_codeE_nid_postfix;
constexpr auto FileSize = _ZNSt3__14__fs10filesystem11__file_sizeERKNS1_4pathEPNS_10error_codeE_nid_postfix;
constexpr auto GetCurrent = _ZNSt3__14__fs10filesystem14__current_pathEPNS_10error_codeE_nid_postfix;
constexpr auto SetCurrent = _ZNSt3__14__fs10filesystem14__current_pathERKNS1_4pathEPNS_10error_codeE_nid_postfix;
constexpr auto CreateDirectory_ = _ZNSt3__14__fs10filesystem18__create_directoryERKNS1_4pathEPNS_10error_codeE_nid_postfix;
constexpr auto CreateDirectories = _ZNSt3__14__fs10filesystem20__create_directoriesERKNS1_4pathEPNS_10error_codeE_nid_postfix;
constexpr auto Remove = _ZNSt3__14__fs10filesystem8__removeERKNS1_4pathEPNS_10error_codeE_nid_postfix;
constexpr auto Rename = _ZNSt3__14__fs10filesystem8__renameERKNS1_4pathES4_PNS_10error_codeE_nid_postfix;
constexpr auto Equivalent = _ZNSt3__14__fs10filesystem12__equivalentERKNS1_4pathES4_PNS_10error_codeE_nid_postfix;

constexpr int NoSuchFile = 2;
constexpr int Exists = 17;
constexpr int NotDirectory = 20;
constexpr int IsDirectory = 21;
constexpr int ReadOnly = 30;
constexpr int NotSupported = 45;
#ifndef _WIN32
constexpr int NameTooLong = 63;
#endif
constexpr int NotEmpty = 66;
constexpr std::uint64_t UnknownSize = UINT64_MAX;
constexpr std::uint32_t UnknownPermissions = 0xffff;
constexpr std::uint32_t Reserved = 0xa5a5a5a5u;

std::size_t liveAllocations = 0;

void* APS5_VABI CountedAllocate(std::size_t bytes) {
    void* const pointer = std::malloc(bytes ? bytes : 1);
    if (pointer != nullptr) ++liveAllocations;
    return pointer;
}

void APS5_VABI CountedFree(void* pointer) {
    if (pointer == nullptr) return;
    --liveAllocations;
    std::free(pointer);
}

void* APS5_VABI CountedCalloc(std::size_t count, std::size_t bytes) {
    void* const pointer = std::calloc(count ? count : 1, bytes ? bytes : 1);
    if (pointer != nullptr) ++liveAllocations;
    return pointer;
}

void* APS5_VABI CountedReallocate(void*, std::size_t) { throw std::runtime_error("unexpected reallocation"); }
void* APS5_VABI CountedAlign(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI CountedRealign(void*, std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned reallocation"); }
int APS5_VABI CountedPosixAlign(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }

void Require(bool condition, const char* failure, const std::string& detail = {}) {
    if (condition) return;
    std::fprintf(stderr, "libc++ filesystem operations: %s %s\n", failure, detail.c_str());
    std::abort();
}

class GuestPath {
public:
    explicit GuestPath(const std::string& value, bool forceLong = false) : text(value) {
        if (text.size() <= 22 && !forceLong) {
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
    const char* Data() const { return (bytes[0] & 1u) ? text.c_str() : reinterpret_cast<const char*>(bytes.data() + 1); }

private:
    std::string text;
    alignas(8) std::array<unsigned char, 24> bytes{};
};

struct ErrorCode {
    std::int32_t value = -7;
    std::uint32_t reserved = Reserved;
    const void* category = nullptr;
};

void RequireError(const ErrorCode& error, int expected, const std::string& operation) {
    const bool generic = error.category == _ZNSt3__116generic_categoryEv_nid_postfix();
    Require(error.value == expected && error.reserved == Reserved && error.category != nullptr && generic == (expected != 0),
            "unexpected error_code from", operation + ": " + std::to_string(error.value));
}

std::string TakeString(const std::array<unsigned char, 24>& bytes) {
    if ((bytes[0] & 1u) == 0) return {reinterpret_cast<const char*>(bytes.data() + 1), static_cast<std::size_t>(bytes[0] >> 1u)};
    std::uint64_t size = 0;
    char* data = nullptr;
    std::memcpy(&size, bytes.data() + 8, sizeof(size));
    std::memcpy(&data, bytes.data() + 16, sizeof(data));
    std::string text(data, size);
    _ZdlPv_nid_postfix(data);
    return text;
}

void CheckPaths() {
    constexpr std::ptrdiff_t Null = -2;
    constexpr std::ptrdiff_t Static = -1;
    struct Expected {
        std::ptrdiff_t offset;
        const char* text;
    };
    struct Case {
        const char* path;
        Expected root;
        Expected parent;
        Expected filename;
        Expected extension;
    };
    const Case cases[] = {
        {"", {Null, ""}, {Null, ""}, {Null, ""}, {Static, ""}},
        {"/", {Static, "/"}, {0, "/"}, {Null, ""}, {Static, ""}},
        {"//", {Static, "/"}, {0, "//"}, {Null, ""}, {Static, ""}},
        {"a", {Null, ""}, {Null, ""}, {0, "a"}, {Null, ""}},
        {"/a", {Static, "/"}, {0, "/"}, {1, "a"}, {Null, ""}},
        {"//a.b", {Static, "/"}, {0, "//"}, {2, "a.b"}, {3, ".b"}},
        {"a/", {Null, ""}, {0, "a"}, {Static, ""}, {Static, ""}},
        {"a//", {Null, ""}, {0, "a"}, {Static, ""}, {Static, ""}},
        {"a//b.tar.gz", {Null, ""}, {0, "a"}, {3, "b.tar.gz"}, {8, ".gz"}},
        {"/a/b/c.d", {Static, "/"}, {0, "/a/b"}, {5, "c.d"}, {6, ".d"}},
        {".", {Null, ""}, {Null, ""}, {0, "."}, {Static, ""}},
        {"x/..", {Null, ""}, {0, "x"}, {2, ".."}, {Static, ""}},
        {".hidden", {Null, ""}, {Null, ""}, {0, ".hidden"}, {Null, ""}},
        {"..a", {Null, ""}, {Null, ""}, {0, "..a"}, {1, ".a"}},
        {"a.", {Null, ""}, {Null, ""}, {0, "a."}, {1, "."}},
        {"a.b/c", {Null, ""}, {0, "a.b"}, {4, "c"}, {Null, ""}},
        {"/a/long/directory/name/file.extension", {Static, "/"}, {0, "/a/long/directory/name"}, {23, "file.extension"}, {27, ".extension"}},
    };
    for (const auto& item : cases) {
        for (const bool forceLong : {false, true}) {
            const GuestPath path(item.path, forceLong);
            const auto check = [&path, &item](LibcxxStringView view, const Expected& expected, const char* name) {
                const std::size_t size = std::strlen(expected.text);
                const char* const data = path.Data();
                const bool inside = view.data >= data && view.data <= data + std::strlen(item.path);
                const bool placed = expected.offset == Null ? view.data == nullptr
                    : expected.offset == Static ? view.data != nullptr && !inside
                    : view.data == data + expected.offset;
                Require(placed && view.size == size && (size == 0 || std::memcmp(view.data, expected.text, size) == 0), name, item.path);
            };
            check(RootDirectory(path), item.root, "__root_directory of");
            check(ParentPath(path), item.parent, "__parent_path of");
            check(Filename(path), item.filename, "__filename of");
            check(Extension(path), item.extension, "__extension of");
        }
    }
}

void RequireStatus(const std::string& path, int type, int error, int permissions = -1, decltype(Status) query = Status) {
    struct {
        unsigned char type = 0xcc;
        std::array<unsigned char, 3> padding{0xcc, 0xcc, 0xcc};
        std::uint32_t permissions = 0;
    } status;
    static_assert(sizeof(status) == 8);
    ErrorCode code;
    Require(query(&status, GuestPath(path), &code) == &status, "__status did not return its result object for", path);
    RequireError(code, error, "__status " + path);
    Require(status.type == static_cast<unsigned char>(type) && status.padding[0] == 0xcc, "__status type of", path);
    if (error != 0) Require(status.permissions == UnknownPermissions, "__status permissions of a missing", path);
    else Require(status.permissions <= 07777 && (permissions < 0 || status.permissions == static_cast<std::uint32_t>(permissions)), "__status permissions of", path);
}

template <typename TOperation, typename TResult>
void RequireResult(TOperation operation, TResult expected, int error, const std::string& name) {
    ErrorCode code;
    Require(operation(&code) == expected, "unexpected result from", name);
    RequireError(code, error, name);
}

void CheckEquivalentIdentity() {
    const auto* registered = RegisteredFilesystemForwards_nid_no_patch();
    auto forwards = *registered;
    const auto run = [&](bool expected, int error, const char* name) {
        RegisterFilesystemForwards_nid_no_patch(&forwards);
        ErrorCode code;
        const bool result = Equivalent(GuestPath("f"), GuestPath("d"), &code);
        RegisterFilesystemForwards_nid_no_patch(registered);
        Require(result == expected, "unexpected result from", name);
        RequireError(code, error, name);
    };
    forwards.pathIdentity = [](const char* path, File::FileIdentity* identity) {
        *identity = {1, std::string_view(path) == "f" ? 1ull : 1ull << 32 | 1, false};
        return true;
    };
    run(false, 0, "__equivalent of file numbers that differ above 32 bits");
    forwards.pathIdentity = [](const char*, File::FileIdentity* identity) {
        *identity = {1, 1, false};
        return true;
    };
    run(true, 0, "__equivalent of equal identities");
    forwards.pathIdentity = [](const char*, File::FileIdentity*) { return false; };
    run(false, NotSupported, "__equivalent without a file identity");
}

void CheckOperations() {
    const auto createDirectory = [](const std::string& path, bool expected, int error) {
        RequireResult([&](void* code) { return CreateDirectory_(GuestPath(path), code); }, expected, error, "__create_directory " + path);
    };
    const auto createDirectories = [](const std::string& path, bool expected, int error) {
        RequireResult([&](void* code) { return CreateDirectories(GuestPath(path), code); }, expected, error, "__create_directories " + path);
    };
    const auto remove = [](const std::string& path, bool expected, int error) {
        RequireResult([&](void* code) { return Remove(GuestPath(path), code); }, expected, error, "__remove " + path);
    };
    const auto fileSize = [](const std::string& path, std::uint64_t expected, int error) {
        RequireResult([&](void* code) { return FileSize(GuestPath(path), code); }, expected, error, "__file_size " + path);
    };
    const auto equivalent = [](const std::string& first, const std::string& second, bool expected, int error) {
        RequireResult([&](void* code) { return Equivalent(GuestPath(first), GuestPath(second), code); }, expected, error, "__equivalent " + first + " " + second);
    };
    const auto rename = [](const std::string& from, const std::string& to, int error) {
        ErrorCode code;
        Rename(GuestPath(from), GuestPath(to), &code);
        RequireError(code, error, "__rename " + from + " " + to);
    };
    const auto enter = [](const std::string& path, int error) {
        ErrorCode code;
        SetCurrent(GuestPath(path), &code);
        RequireError(code, error, "__current_path " + path);
    };
    const auto requireCurrent = [](const std::string& expected) {
        std::array<unsigned char, 24> result{};
        ErrorCode code;
        Require(GetCurrent(&result, &code) == &result, "__current_path did not return its result object");
        RequireError(code, 0, "__current_path");
        Require(TakeString(result) == expected, "__current_path is not", expected);
    };

    createDirectory("d", true, 0);
    createDirectory("d", false, 0);
    createDirectory("missing/d", false, NoSuchFile);
    createDirectory("f", false, Exists);
    createDirectory("f/d", false, NotDirectory);

    createDirectories("d", false, 0);
    createDirectories("f", false, Exists);
    createDirectories("f/x", false, NotDirectory);
    createDirectories("f/x/y", false, NotDirectory);
    createDirectories("n/o/p", true, 0);
    createDirectories("n/o/q/", false, 0);
    createDirectories("", false, NoSuchFile);
    RequireStatus("n/o/p", 2, 0);
    RequireStatus("n/o/q", 2, 0);

    RequireStatus("f", 1, 0);
#ifndef _WIN32
    Require(chmod_nid_postfix("f", 0640) == 0, "chmod of the test file");
    RequireStatus("f", 1, 0, 0640);
    createDirectories(std::string(2000, 'x'), false, NameTooLong);
    RequireStatus(std::string(2000, 'x'), 0, NameTooLong);
#endif
    RequireStatus("d", 2, 0);
    RequireStatus("missing", -1, NoSuchFile);
    RequireStatus("", -1, NoSuchFile);
    RequireStatus("f/x", -1, NotDirectory);

    fileSize("f", 5, 0);
    fileSize("d", UnknownSize, IsDirectory);
    fileSize("missing", UnknownSize, NoSuchFile);

    equivalent("f", "d/../f", true, 0);
    equivalent("f", "d", false, 0);
    equivalent("f", "missing", false, NotSupported);
    equivalent("missing", "f", false, NotSupported);
    CheckEquivalentIdentity();

    rename("f", "d/g", 0);
    fileSize("d/g", 5, 0);
    RequireStatus("f", -1, NoSuchFile);
    rename("missing", "z", NoSuchFile);

    remove("missing", false, 0);
    remove("d", false, NotEmpty);
    remove("d/g/x", false, NotDirectory);
    remove("d/g", true, 0);
    remove("d", true, 0);

    std::array<char, 1024> start{};
    Require(getcwd_nid_postfix(start.data(), start.size()) != nullptr, "getcwd of the test directory");
    const std::string base = start.data();
    requireCurrent(base);
    enter("n/o", 0);
    requireCurrent(base + "/n/o");
    enter("missing", NoSuchFile);
    requireCurrent(base + "/n/o");
    const std::string longName(40, 'l');
    createDirectory(longName, true, 0);
    enter(longName, 0);
    requireCurrent(base + "/n/o/" + longName);
    enter(base, 0);
}

template <typename TOperation>
void RequireFault(TOperation operation, const char* name) {
    bool faulted = false;
    try {
        operation();
    } catch (const GuestFaultError&) {
        faulted = true;
    }
    Require(faulted, "no guest fault from", name);
}

void CheckFaults() {
    ErrorCode code;
    GuardedBuffer inaccessible;
    auto* const text = inaccessible.At(24);
    inaccessible.NoAccess();
    RequireFault([&] { FileSize(text, &code); }, "__file_size of an unreadable path");
    alignas(8) std::array<unsigned char, 24> path{};
    const std::array<std::uint64_t, 3> header{33, 24, reinterpret_cast<std::uint64_t>(text)};
    std::memcpy(path.data(), header.data(), sizeof(header));
    RequireFault([&] { FileSize(path.data(), &code); }, "__file_size of an unreadable long path");

    GuardedBuffer readOnly;
    auto* const result = readOnly.At(24);
    readOnly.ReadOnly();
    RequireFault([&] { GetCurrent(result, &code); }, "__current_path with a read-only result");
    RequireFault([&] { Status(result, GuestPath("t"), &code); }, "__status with a read-only result");
    GuardedBuffer cut;
    RequireFault([&] { Status(cut.At(4), GuestPath("t"), &code); }, "__status with unwritable permissions");
}

void WriteFile(const std::filesystem::path& path) {
    std::ofstream(path, std::ios::binary) << "hello";
}

void CheckSymlinkStatus([[maybe_unused]] const std::filesystem::path& host) {
    const auto require = [](const std::string& path, int type, int error) { RequireStatus(path, type, error, -1, SymlinkStatus); };
    require("t", 1, 0);
    require("n", 2, 0);
    require("missing", -1, NoSuchFile);
    require("t/x", -1, NotDirectory);
#ifndef _WIN32
    std::filesystem::create_symlink("t", host / "link");
    std::filesystem::create_symlink("missing", host / "dangling");
    require("link", 3, 0);
    RequireStatus("link", 1, 0);
    require("dangling", 3, 0);
    RequireStatus("dangling", -1, NoSuchFile);
    require(std::string(2000, 'x'), 0, NameTooLong);
    std::filesystem::remove(host / "link");
    std::filesystem::remove(host / "dangling");
#endif
}

int APS5_VABI DistantStat(const char*, FileStat* status) {
    *status = {};
    status->st_mtim = {INT64_MIN, 999999999};
    return 0;
}

void CheckLastWriteTime() {
    constexpr __int128 Earliest = static_cast<__int128>(static_cast<unsigned __int128>(1) << 127);
    const auto lastWriteTime = [](const std::string& path, __int128 expected, int error) {
        RequireResult([&](void* code) { return LastWriteTime(GuestPath(path), code); }, expected, error, "__last_write_time " + path);
    };
    const KernelTimeval times[2]{{1000000000, 0}, {1234567890, 250000}};
    Require(utimes_nid_postfix("t", times) == 0, "utimes of the test file");
    lastWriteTime("t", static_cast<__int128>(1234567890) * 1000000000 + 250000000, 0);
    FileStat attributes{};
    Require(stat_nid_postfix("n", &attributes) == 0, "stat of the test directory");
    lastWriteTime("n", static_cast<__int128>(attributes.st_mtim.tv_sec) * 1000000000 + attributes.st_mtim.tv_nsec, 0);
    lastWriteTime("missing", Earliest, NoSuchFile);
    lastWriteTime("t/x", Earliest, NotDirectory);
    const auto* const registered = RegisteredFilesystemForwards_nid_no_patch();
    auto forwards = *registered;
    forwards.posixStat = DistantStat;
    RegisterFilesystemForwards_nid_no_patch(&forwards);
    ErrorCode code;
    const auto distant = LastWriteTime(GuestPath("t"), &code);
    RegisterFilesystemForwards_nid_no_patch(registered);
    RequireError(code, 0, "__last_write_time of a distant time");
    Require(distant == static_cast<__int128>(INT64_MIN) * 1000000000 + 999999999, "__last_write_time lost the high bits");
}

int APS5_VABI DeniedLstat(const char* path, FileStat* status) {
    if (std::string_view(path) == "tree/denied") {
        *__error_nid_postfix() = 13;
        return -1;
    }
    return lstat_nid_postfix(path, status);
}

void CheckRemoveAll(const std::filesystem::path& host) {
    const auto removeAll = [](const std::string& path, std::uint64_t expected, int error) {
        RequireResult([&](void* code) { return RemoveAll(GuestPath(path), code); }, expected, error, "__remove_all " + path);
    };
    const auto build = [&host] {
        std::filesystem::create_directories(host / "tree/a/b");
        std::filesystem::create_directories(host / "tree/empty");
        WriteFile(host / "tree/one");
        WriteFile(host / "tree/a/two");
        WriteFile(host / "tree/a/b" / std::string(60, 'n'));
    };
    removeAll("missing", 0, 0);
    removeAll("missing/x", 0, 0);
    removeAll("t/x", UnknownSize, NotDirectory);
    WriteFile(host / "single");
    removeAll("single", 1, 0);
    build();
    removeAll("tree", 7, 0);
    Require(!std::filesystem::exists(host / "tree"), "__remove_all left the tree");
    build();
    removeAll("tree/a/", 4, 0);
    Require(!std::filesystem::exists(host / "tree/a") && std::filesystem::exists(host / "tree/one"), "__remove_all removed the wrong directory");
    removeAll("tree", 3, 0);
#ifndef _WIN32
    build();
    std::filesystem::create_directory_symlink("../n", host / "tree/link");
    removeAll("tree/link", 1, 0);
    std::filesystem::create_directory_symlink("../n", host / "tree/link");
    removeAll("tree", 8, 0);
    Require(std::filesystem::exists(host / "n/o"), "__remove_all followed a symbolic link");
#endif

    std::filesystem::create_directory(host / "tree");
    WriteFile(host / "tree/denied");
    const auto* const registered = RegisteredFilesystemForwards_nid_no_patch();
    auto forwards = *registered;
    forwards.posixLstat = DeniedLstat;
    RegisterFilesystemForwards_nid_no_patch(&forwards);
    ErrorCode code;
    const auto child = RemoveAll(GuestPath("tree/denied"), &code);
    ErrorCode parentCode;
    const auto parent = RemoveAll(GuestPath("tree"), &parentCode);
    RegisterFilesystemForwards_nid_no_patch(registered);
    RequireError(code, 13, "__remove_all of a denied entry");
    RequireError(parentCode, NotEmpty, "__remove_all of a directory with a denied entry");
    Require(child == UnknownSize && parent == UnknownSize && std::filesystem::exists(host / "tree/denied"), "__remove_all ignored a denied entry");
    removeAll("tree", 2, 0);
}

void CheckRemoveAllApp0(const std::filesystem::path& host) {
    const auto removeAll = [](const std::string& path, std::uint64_t expected, int error) {
        RequireResult([&](void* code) { return RemoveAll(GuestPath(path), code); }, expected, error, "__remove_all " + path);
    };
    const auto app0 = host / "title/app0";
    std::filesystem::create_directories(app0 / "data/inner");
    std::filesystem::create_directories(host / "title/beside");
    for (const char* const file : {"title/before", "title/zlast", "title/app0/eboot.bin", "title/app0/data/one", "title/app0/data/inner/two"}) WriteFile(host / file);
    const auto entries = [&host] {
        std::size_t count = 0;
        for (const auto& entry : std::filesystem::recursive_directory_iterator(host / "title")) count += entry.exists() ? 1 : 0;
        return count;
    };
    const auto complete = entries();
    const auto refuse = [&](const std::string& path) {
        removeAll(path, UnknownSize, ReadOnly);
        Require(entries() == complete, "__remove_all deleted part of the title through", path);
    };
    const char* const sandbox = "/mnt/sandbox/TEST00000_000/app0";
    const char* const nested = "/libcxx-filesystem-operations/outer/app0";
    AddPathAlias_nid_no_patch("/app0", app0.string().c_str());
    AddPathAlias_nid_no_patch(sandbox, app0.string().c_str());
    for (const char* const path : {"/app0", "/app0/", "/app0/.", "/app0/data/..", "/mnt/sandbox/TEST00000_000/app0", "/mnt/sandbox/TEST00000_000/app0/data/..",
                                   "title/app0", "title", "title/", "title/beside/..", "."})
        refuse(path);
#ifndef _WIN32
    std::filesystem::create_directory_symlink("title", host / "way");
    std::filesystem::create_directory_symlink("title/app0", host / "link");
    for (const char* const path : {"way/", "way/app0", "way/app0/data/..", "link/"}) refuse(path);
    removeAll("link", 1, 0);
    removeAll("way", 1, 0);
    Require(entries() == complete, "__remove_all followed a link to the title");
#endif
    std::filesystem::create_directories(host / "outer/app0");
    AddPathAlias_nid_no_patch(nested, app0.string().c_str());
    removeAll("outer", UnknownSize, NotEmpty);
    Require(entries() == complete, "__remove_all deleted the title through a mounted folder");
    RemovePathAlias_nid_no_patch(nested);
    removeAll("outer", 2, 0);

    removeAll("title/beside", 1, 0);
    removeAll("/app0/data", 4, 0);
    removeAll("/mnt/sandbox/TEST00000_000/app0/eboot.bin", 1, 0);
    Require(std::filesystem::is_empty(app0), "__remove_all must remove entries inside the title");
    removeAll("/app0", UnknownSize, ReadOnly);
    Require(std::filesystem::exists(app0), "__remove_all deleted an empty title folder");
    std::filesystem::remove(app0);
    removeAll("title", UnknownSize, ReadOnly);
    Require(std::filesystem::exists(host / "title/before"), "__remove_all deleted the folder of a missing title folder");
    RemovePathAlias_nid_no_patch(sandbox);
    RemovePathAlias_nid_no_patch("/app0");
    removeAll("title", 3, 0);
}

#ifndef __APPLE__
struct ThrownError {
    const void* const* vtable;
    const char* message;
    ErrorCode code;
    std::array<std::array<unsigned char, 24>, 3>* storage;
    void* control;
};

template <typename TOperation>
void RequireThrown(TOperation operation, int value, const std::string& what, const std::string& path1, const std::string& path2) {
    const auto before = liveAllocations;
    bool thrown = false;
    try {
        operation();
    } catch (const std::runtime_error& error) {
        thrown = true;
        const auto& object = reinterpret_cast<const ThrownError&>(error);
        const auto* type = reinterpret_cast<const LibcException::TypeRecord*>(__cxa_current_exception_type_nid_postfix());
        Require(std::strcmp(type->name, "NSt3__14__fs10filesystem16filesystem_errorE") == 0, "wrong exception type for", what);
        using What = const char* (APS5_VABI*)(const void*);
        const std::string text = reinterpret_cast<What>(const_cast<void*>(object.vtable[2]))(&object);
        Require(text == what, "unexpected what:", text);
        Require(object.code.value == value && object.code.category == _ZNSt3__116generic_categoryEv_nid_postfix(), "wrong code for", what);
        const auto read = [](const std::array<unsigned char, 24>& bytes) {
            if ((bytes[0] & 1u) == 0) return std::string(reinterpret_cast<const char*>(bytes.data() + 1), bytes[0] >> 1u);
            std::uint64_t size = 0;
            const char* data = nullptr;
            std::memcpy(&size, bytes.data() + 8, sizeof(size));
            std::memcpy(&data, bytes.data() + 16, sizeof(data));
            return std::string(data, size);
        };
        Require(read((*object.storage)[0]) == path1 && read((*object.storage)[1]) == path2, "wrong stored paths for", what);
    }
    Require(thrown, "no exception for", what);
    Require(liveAllocations == before, "leaked allocations after", what);
}

void CheckExceptions() {
    const std::string longPath = "missing/" + std::string(40, 'm');
    RequireThrown([&] { CreateDirectory_(GuestPath(longPath), nullptr); }, NoSuchFile,
        "filesystem error: in create_directory: No such file or directory [\"" + longPath + "\"]", longPath, "");
    RequireThrown([] { CreateDirectories(GuestPath("t/x/y"), nullptr); }, NotDirectory,
        "filesystem error: in create_directories: Not a directory [\"t/x\"]", "t/x", "");
    RequireThrown([&] { Rename(GuestPath(longPath), GuestPath("z"), nullptr); }, NoSuchFile,
        "filesystem error: in rename: No such file or directory [\"" + longPath + "\"] [\"z\"]", longPath, "z");
    RequireThrown([] { Equivalent(GuestPath("t"), GuestPath("missing"), nullptr); }, NotSupported,
        "filesystem error: in equivalent: Operation not supported [\"t\"] [\"missing\"]", "t", "missing");
    RequireThrown([] { FileSize(GuestPath("n"), nullptr); }, IsDirectory,
        "filesystem error: in file_size: Is a directory [\"n\"]", "n", "");
    RequireThrown([] { SetCurrent(GuestPath("missing"), nullptr); }, NoSuchFile,
        "filesystem error: in current_path: No such file or directory [\"missing\"]", "missing", "");
    RequireThrown([] { Remove(GuestPath("n"), nullptr); }, NotEmpty,
        "filesystem error: in remove: Directory not empty [\"n\"]", "n", "");
#ifndef _WIN32
    const std::string tooLong(2000, 'x');
    RequireThrown([&] { std::array<unsigned char, 8> status{}; Status(&status, GuestPath(tooLong), nullptr); }, NameTooLong,
        "filesystem error: in posix_stat: failed to determine attributes for the specified path: File name too long [\"" + tooLong + "\"]", tooLong, "");
#endif
    RequireThrown([] { LastWriteTime(GuestPath("missing"), nullptr); }, NoSuchFile,
        "filesystem error: in last_write_time: No such file or directory [\"missing\"]", "missing", "");
    RequireThrown([] { RemoveAll(GuestPath("t/x"), nullptr); }, NotDirectory,
        "filesystem error: in remove_all: Not a directory [\"t/x\"]", "t/x", "");
    std::array<unsigned char, 8> status{};
    SymlinkStatus(&status, GuestPath("missing"), nullptr);
    Require(status[0] == 0xff, "__symlink_status without an error_code must return not_found for a missing path");
    status = {};
    Status(&status, GuestPath("missing"), nullptr);
    Require(status[0] == 0xff, "__status without an error_code must return not_found for a missing path");
    Require(!Remove(GuestPath("missing"), nullptr), "__remove without an error_code must return false for a missing path");
}
#endif

}

int main() {
    const std::array<void*, 10> heap{
        reinterpret_cast<void*>(CountedAllocate), reinterpret_cast<void*>(CountedFree), reinterpret_cast<void*>(CountedCalloc),
        reinterpret_cast<void*>(CountedReallocate), reinterpret_cast<void*>(CountedAlign), reinterpret_cast<void*>(CountedRealign),
        reinterpret_cast<void*>(CountedPosixAlign)};
    ApplicationHeapRegister_nid_no_patch(heap.data());
    CheckPaths();

    const auto host = std::filesystem::current_path() / "libcxx-filesystem-operations";
    std::filesystem::remove_all(host);
    Require(std::filesystem::create_directory(host), "the test directory was not created");
    WriteFile(host / "f");
    WriteFile(host / "t");
    Require(chdir_nid_postfix("/libcxx-filesystem-operations") == 0, "guest chdir failed");
    FileStat attributes{};
    Require(stat_nid_postfix("f", &attributes) == 0 && attributes.st_size == 5, "libkernel stat of the test file");
    const auto before = liveAllocations;
    CheckOperations();
    CheckFaults();
    CheckSymlinkStatus(host);
    CheckLastWriteTime();
    CheckRemoveAll(host);
    CheckRemoveAllApp0(host);
    Require(liveAllocations == before, "operations leaked guest allocations");
#ifndef __APPLE__
    CheckExceptions();
#endif
    Require(chdir_nid_postfix("/") == 0, "guest chdir to the root failed");
    std::filesystem::remove_all(host);
    std::puts("libc++ filesystem operation checks passed");
    return 0;
}
