#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/LibcxxWeakCount.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "GuardedBuffer.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr auto Open = _ZNSt3__14__fs10filesystem18directory_iteratorC2ERKNS1_4pathEPNS_10error_codeENS1_17directory_optionsE_nid_postfix;
constexpr auto Increment = _ZNSt3__14__fs10filesystem18directory_iterator11__incrementEPNS_10error_codeE_nid_postfix;
constexpr auto Dereference = _ZNKSt3__14__fs10filesystem18directory_iterator13__dereferenceEv_nid_postfix;
constexpr auto OpenRecursive = _ZNSt3__14__fs10filesystem28recursive_directory_iteratorC2ERKNS1_4pathENS1_17directory_optionsEPNS_10error_codeE_nid_postfix;
constexpr auto IncrementRecursive = _ZNSt3__14__fs10filesystem28recursive_directory_iterator11__incrementEPNS_10error_codeE_nid_postfix;
constexpr auto DereferenceRecursive = _ZNKSt3__14__fs10filesystem28recursive_directory_iterator13__dereferenceEv_nid_postfix;
constexpr auto Depth = _ZNKSt3__14__fs10filesystem28recursive_directory_iterator5depthEv_nid_postfix;
constexpr auto Status = _ZNSt3__14__fs10filesystem8__statusERKNS1_4pathEPNS_10error_codeE_nid_postfix;

constexpr int NoSuchFile = 2;
constexpr int NotDirectory = 20;
constexpr std::uint32_t Reserved = 0xa5a5a5a5u;
#ifndef _WIN32
constexpr std::uint8_t FollowSymlinks = 1;
#endif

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
    std::fprintf(stderr, "libc++ directory iterators: %s %s\n", failure, detail.c_str());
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

struct alignas(16) Entry {
    std::array<unsigned char, 24> path;
    std::uint64_t padding;
    std::uint64_t size;
    std::uint64_t links;
    std::uint64_t writeTime[2];
    std::uint32_t symlinkPermissions;
    std::uint32_t permissions;
    signed char type;
    std::uint8_t cache;
};

static_assert(sizeof(Entry) == 80);

struct ControlMethods {
    void* destructors[2];
    void (APS5_VABI* onZeroShared)(LibcxxWeakCount*);
};

struct Iterator {
    void* implementation = this;
    LibcxxWeakCount* control = nullptr;
    std::uint8_t recursion = 9;

    Iterator() = default;
    Iterator(const Iterator& other) : implementation(other.implementation), control(other.control), recursion(other.recursion) {
        if (control != nullptr) ++control->sharedOwners;
    }
    Iterator& operator=(const Iterator&) = delete;
    ~Iterator() {
        if (control == nullptr || control->sharedOwners-- != 0) return;
        static_cast<const ControlMethods*>(control->vtable)->onZeroShared(control);
        _ZNSt3__119__shared_weak_count14__release_weakEv_nid_postfix(control);
    }

    bool AtEnd() const {
        Require((implementation == nullptr) == (control == nullptr), "half-reset iterator");
        return implementation == nullptr;
    }
};

std::string ReadString(const std::array<unsigned char, 24>& bytes) {
    if ((bytes[0] & 1u) == 0) return {reinterpret_cast<const char*>(bytes.data() + 1), static_cast<std::size_t>(bytes[0] >> 1u)};
    std::uint64_t size = 0;
    const char* data = nullptr;
    std::memcpy(&size, bytes.data() + 8, sizeof(size));
    std::memcpy(&data, bytes.data() + 16, sizeof(data));
    Require(data[size] == '\0', "an entry path is not terminated");
    return {data, size};
}

std::string Describe(const void* object) {
    Require(object != nullptr && reinterpret_cast<std::uintptr_t>(object) % alignof(Entry) == 0, "misaligned directory_entry");
    Entry entry;
    std::memcpy(&entry, object, sizeof(entry));
    const auto path = ReadString(entry.path);
    Require(entry.size == UINT64_MAX && entry.links == UINT64_MAX && entry.writeTime[0] == 0 && entry.writeTime[1] == std::uint64_t{1} << 63u &&
                entry.symlinkPermissions == 0xffff && entry.permissions == 0xffff, "cached attributes of", path);
    Require(entry.cache == (entry.type == 3 ? 1 : 2), "cache kind of", path);
    std::array<unsigned char, 8> status{};
    ErrorCode code;
    Status(&status, object, &code);
    RequireError(code, 0, "__status of an entry path");
    return path + "=" + std::to_string(entry.type);
}

using Names = std::vector<std::string>;

void RequireNames(Names names, Names expected) {
    std::sort(names.begin(), names.end());
    std::sort(expected.begin(), expected.end());
    std::string text;
    for (const auto& name : names) text += name + " ";
    Require(names == expected, "unexpected entries", text);
}

Names List(const std::string& path) {
    Names names;
    ErrorCode code;
    Iterator iterator;
    Open(&iterator, GuestPath(path), &code, 0);
    RequireError(code, 0, path);
    while (!iterator.AtEnd()) {
        names.push_back(Describe(Dereference(&iterator)));
        Require(Increment(&iterator, &code) == &iterator, "__increment did not return its iterator");
        RequireError(code, 0, path);
    }
    return names;
}

Names ListRecursive(const std::string& path, std::uint8_t options, const std::string& skipped = {}) {
    Names names;
    ErrorCode code;
    Iterator iterator;
    OpenRecursive(&iterator, GuestPath(path), options, &code);
    RequireError(code, 0, path);
    Require(iterator.recursion == 1, "a new recursive iterator must have recursion pending");
    while (!iterator.AtEnd()) {
        const auto name = Describe(DereferenceRecursive(&iterator));
        names.push_back(std::to_string(Depth(&iterator)) + ":" + name);
        if (name == skipped) iterator.recursion = 0;
        Require(IncrementRecursive(&iterator, &code) == &iterator && iterator.recursion == 1, "recursive __increment result");
        RequireError(code, 0, path);
    }
    return names;
}

void CheckIteration() {
    const std::string longName(40, 'l');
    const std::string otherName(41, 'o');
    Names top{"r/f=1", "r/empty=2", "r/s=2", "r/" + longName + "=1", "r/" + otherName + "=1"};
    Names tree{"0:r/f=1", "0:r/empty=2", "0:r/s=2", "0:r/" + longName + "=1", "0:r/" + otherName + "=1", "1:r/s/x=1", "1:r/s/y=2", "2:r/s/y/z=1"};
    Names skipping{tree.begin(), tree.begin() + 5};
#ifndef _WIN32
    top.push_back("r/link=3");
    skipping.push_back("0:r/link=3");
    auto following = tree;
    tree.push_back("0:r/link=3");
    following.insert(following.end(), {"0:r/link=3", "1:r/link/x=1", "1:r/link/y=2", "2:r/link/y/z=1"});
    RequireNames(ListRecursive("r", FollowSymlinks), following);
#endif
    RequireNames(List("r"), top);
    RequireNames(List("r/s/"), {"r/s/x=1", "r/s/y=2"});
    RequireNames(List("r/empty"), {});
    RequireNames(ListRecursive("r", 0), tree);
    RequireNames(ListRecursive("r", 0, "r/s=2"), skipping);
    RequireNames(ListRecursive("r/empty", 0), {});
}

void CheckSharing() {
    ErrorCode code;
    Iterator first;
    OpenRecursive(&first, GuestPath("r/s/y"), 0, &code);
    {
        const Iterator second(first);
        Require(second.control == first.control && first.control->sharedOwners == 1, "copies must share their stream");
        IncrementRecursive(&first, &code);
        Require(first.AtEnd() && second.control->sharedOwners == 0, "the end must release one owner");
    }
    Iterator open;
    Open(&open, GuestPath("r"), &code, 0);
    Require(!open.AtEnd(), "an open iterator to destroy");
}

void CheckErrors() {
    const auto fails = [](const std::string& path, int expected) {
        ErrorCode code;
        Iterator iterator;
        Open(&iterator, GuestPath(path), &code, 0);
        RequireError(code, expected, path);
        Require(iterator.AtEnd() && iterator.recursion == 9, "a failed iterator must be the end");
        Iterator recursive;
        ErrorCode second;
        OpenRecursive(&recursive, GuestPath(path), 2, &second);
        RequireError(second, expected, path);
        Require(recursive.AtEnd() && recursive.recursion == 1, "a failed recursive iterator must be the end");
    };
    fails("missing", NoSuchFile);
    fails("", NoSuchFile);
    fails("r/f", NotDirectory);

    Iterator end;
    end.implementation = nullptr;
    bool rejected = false;
    try {
        Increment(&end, nullptr);
    } catch (const std::exception&) {
        rejected = true;
    }
    Require(rejected, "incrementing an end iterator must be rejected");

    std::filesystem::create_directories("libcxx-directory-iterators/gone/d");
    ErrorCode code;
    Iterator iterator;
    OpenRecursive(&iterator, GuestPath("gone"), 0, &code);
    std::filesystem::remove("libcxx-directory-iterators/gone/d");
    IncrementRecursive(&iterator, &code);
    RequireError(code, NoSuchFile, "recursion into a removed directory");
    Require(iterator.AtEnd(), "a failed recursion must end the iterator");
}

#ifndef __APPLE__
struct ThrownError {
    const void* const* vtable;
    const char* message;
    ErrorCode code;
};

template <typename TOperation>
void RequireThrown(TOperation operation, const std::string& expected) {
    bool thrown = false;
    try {
        operation();
    } catch (const std::runtime_error& error) {
        thrown = true;
        const auto& object = reinterpret_cast<const ThrownError&>(error);
        using What = const char* (APS5_VABI*)(const void*);
        const std::string text = reinterpret_cast<What>(const_cast<void*>(object.vtable[2]))(&object);
        Require(text == expected && object.code.value == NoSuchFile, "unexpected what:", text);
    }
    Require(thrown, "no exception for", expected);
}

void CheckExceptions() {
    RequireThrown([] {
        Iterator iterator;
        iterator.control = nullptr;
        Open(&iterator, GuestPath("missing"), nullptr, 0);
    }, "filesystem error: in directory_iterator::directory_iterator(...): No such file or directory [\"missing\"]");
    RequireThrown([] {
        Iterator iterator;
        OpenRecursive(&iterator, GuestPath("missing"), 0, nullptr);
    }, "filesystem error: in recursive_directory_iterator: No such file or directory [\"missing\"]");
    std::filesystem::create_directories("libcxx-directory-iterators/gone/d");
    RequireThrown([] {
        Iterator iterator;
        OpenRecursive(&iterator, GuestPath("gone"), 0, nullptr);
        std::filesystem::remove("libcxx-directory-iterators/gone/d");
        IncrementRecursive(&iterator, nullptr);
    }, "filesystem error: in recursive_directory_iterator::operator++(): attempting recursion into \"gone/d\": No such file or directory");
}
#endif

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
    GuardedBuffer readOnly;
    auto* const fixed = new (readOnly.At<Iterator>(1)) Iterator;
    readOnly.ReadOnly();
    RequireFault([&] { Open(fixed, GuestPath("r"), &code, 0); }, "opening into a read-only iterator");
    RequireFault([&] { OpenRecursive(fixed, GuestPath("r"), 0, &code); }, "opening into a read-only recursive iterator");
    Require(fixed->implementation == fixed && fixed->control == nullptr && fixed->recursion == 9, "a read-only iterator changed");

    GuardedBuffer inaccessible;
    auto* const unreadable = inaccessible.At<Iterator>(1);
    inaccessible.NoAccess();
    RequireFault([&] { Dereference(unreadable); }, "__dereference of an unreadable iterator");
    RequireFault([&] { Increment(unreadable, &code); }, "__increment of an unreadable iterator");
    RequireFault([&] { DereferenceRecursive(unreadable); }, "recursive __dereference of an unreadable iterator");
    RequireFault([&] { IncrementRecursive(unreadable, &code); }, "recursive __increment of an unreadable iterator");
    RequireFault([&] { Depth(unreadable); }, "depth of an unreadable iterator");
}

void WriteFile(const std::filesystem::path& path) {
    std::ofstream(path, std::ios::binary) << "hello";
}

}

int main() {
    const std::array<void*, 10> heap{
        reinterpret_cast<void*>(CountedAllocate), reinterpret_cast<void*>(CountedFree), reinterpret_cast<void*>(CountedCalloc),
        reinterpret_cast<void*>(CountedReallocate), reinterpret_cast<void*>(CountedAlign), reinterpret_cast<void*>(CountedRealign),
        reinterpret_cast<void*>(CountedPosixAlign)};
    ApplicationHeapRegister_nid_no_patch(heap.data());

    const auto host = std::filesystem::current_path() / "libcxx-directory-iterators";
    std::filesystem::remove_all(host);
    std::filesystem::create_directories(host / "r/s/y");
    std::filesystem::create_directories(host / "r/empty");
    for (const auto& name : {std::string("r/f"), std::string("r/s/x"), std::string("r/s/y/z"), "r/" + std::string(40, 'l'), "r/" + std::string(41, 'o')}) WriteFile(host / name);
#ifndef _WIN32
    std::filesystem::create_directory_symlink("s", host / "r/link");
#endif
    Require(chdir_nid_postfix("/libcxx-directory-iterators") == 0, "guest chdir failed");
    FileStat attributes{};
    Require(stat_nid_postfix("r/f", &attributes) == 0 && attributes.st_size == 5, "libkernel stat of a test file");
    const auto before = liveAllocations;
    CheckIteration();
    CheckSharing();
    CheckErrors();
    CheckFaults();
#ifndef __APPLE__
    CheckExceptions();
#endif
    Require(liveAllocations == before, "directory iterators leaked guest allocations");
    Require(chdir_nid_postfix("/") == 0, "guest chdir to the root failed");
    std::filesystem::remove_all(host);
    std::puts("libc++ directory iterator checks passed");
    return 0;
}
