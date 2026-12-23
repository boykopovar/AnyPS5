#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/LibcxxWeakCount.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <new>
#include <stdexcept>
#include <string>
#include <system_error>
#include <typeinfo>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#ifdef __APPLE__
#include <sys/wait.h>
#include <unistd.h>
#endif

extern "C" {
extern const void* const _ZTVSt9bad_alloc_nid_postfix[5];
}

namespace {

constexpr auto Absolute = _ZNSt3__14__fs10filesystem10__absoluteERKNS1_4pathEPNS_10error_codeE_nid_postfix;
constexpr char SystemErrorWhat[] = "in current_path: call to getcwd failed: No such file or directory";
constexpr char FilesystemErrorWhat[] = "filesystem error: in current_path: call to getcwd failed: No such file or directory";
constexpr char FaultMessage[] =
    "_ZNSt3__14__fs10filesystem10__absoluteERKNS1_4pathEPNS_10error_codeE_nid_postfix called with an input the console module faults on";

using Descriptor = std::array<unsigned char, 24>;

struct ErrorCode {
    std::int32_t value;
    std::uint32_t reserved;
    const void* category;
};

struct Control {
    const void* vtable;
    std::uint64_t sharedOwners;
    std::int64_t weakOwners;
    Descriptor path1;
    Descriptor path2;
    Descriptor what;
};

struct ThrownError {
    const void* vtable;
    const char* message;
    ErrorCode code;
    Descriptor* storage;
    Control* control;
};

static_assert(sizeof(Control) == 96);
static_assert(sizeof(ThrownError) == 48);

std::size_t liveAllocations = 0;
std::size_t failingAllocation = 0;

void* APS5_VABI CountedAllocate(std::size_t bytes) {
    if (failingAllocation != 0 && --failingAllocation == 0) return nullptr;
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

void Require(bool condition, const char* failure) {
    if (condition) return;
    std::fputs(failure, stderr);
    std::fputc('\n', stderr);
    std::abort();
}

Descriptor Short(const std::string& text) {
    Descriptor descriptor{};
    descriptor[0] = static_cast<unsigned char>(text.size() << 1u);
    std::memcpy(descriptor.data() + 1, text.data(), text.size());
    return descriptor;
}

Descriptor Long(std::vector<char>& storage, const std::string& text) {
    storage.assign(((text.size() + 16) & ~std::size_t{15}), '\0');
    std::memcpy(storage.data(), text.data(), text.size());
    const std::uint64_t flags = storage.size() | 1u;
    const std::uint64_t size = text.size();
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(storage.data()));
    Descriptor descriptor{};
    std::memcpy(descriptor.data(), &flags, sizeof(flags));
    std::memcpy(descriptor.data() + 8, &size, sizeof(size));
    std::memcpy(descriptor.data() + 16, &address, sizeof(address));
    return descriptor;
}

Descriptor Call(const Descriptor& path) {
    Descriptor result{};
    result.fill(0xcc);
    Require(Absolute(&result, &path, nullptr) == &result, "__absolute did not return the result object");
    return result;
}

void RequireShort(const Descriptor& result, const std::string& expected, const char* failure) {
    Require(result[0] == expected.size() << 1u && std::memcmp(result.data() + 1, expected.data(), expected.size()) == 0 &&
                result[1 + expected.size()] == '\0',
            failure);
}

void RequireLong(const Descriptor& result, const std::string& expected, std::uint64_t flags, const char* failure) {
    std::uint64_t storedFlags = 0;
    std::uint64_t size = 0;
    char* data = nullptr;
    std::memcpy(&storedFlags, result.data(), sizeof(storedFlags));
    std::memcpy(&size, result.data() + 8, sizeof(size));
    std::memcpy(&data, result.data() + 16, sizeof(data));
    Require(storedFlags == flags && size == expected.size() && data != nullptr &&
                std::memcmp(data, expected.data(), expected.size()) == 0 && data[size] == '\0',
            failure);
    _ZdlPv_nid_postfix(data);
}

const LibcException::TypeRecord* TypeOf(const void* vtable) {
    return static_cast<const LibcException::TypeRecord*>(static_cast<const void* const*>(vtable)[-1]);
}

const char* KindOf(const LibcException::TypeRecord* type) {
    return static_cast<const LibcException::TypeRecord*>(type->vtable[-1])->name;
}

Control* CheckThrown(const ThrownError& error, std::size_t before) {
    const auto* type = reinterpret_cast<const LibcException::TypeRecord*>(__cxa_current_exception_type_nid_postfix());
    Require(type == TypeOf(error.vtable) && std::strcmp(type->name, "NSt3__14__fs10filesystem16filesystem_errorE") == 0 &&
                std::strcmp(KindOf(type), "N10__cxxabiv120__si_class_type_infoE") == 0 &&
                type->base == &_ZTINSt3__112system_errorE_nid_postfix,
            "a failing getcwd did not throw libc++ filesystem_error");
    const auto* slots = static_cast<const void* const*>(error.vtable);
    Require(reinterpret_cast<const std::ptrdiff_t*>(slots)[-2] == 0, "filesystem_error vtable has an offset");
    using What = const char* (APS5_VABI*)(const void*);
    Require(std::strcmp(reinterpret_cast<What>(const_cast<void*>(slots[2]))(&error), FilesystemErrorWhat) == 0,
            "filesystem_error::what did not prefix the system_error message");
    Require(std::strcmp(error.message, SystemErrorWhat) == 0, "system_error message is not the libc++ current_path message");
    Require(error.code.value == 2 && error.code.category == _ZNSt3__116generic_categoryEv_nid_postfix(),
            "filesystem_error did not carry ENOENT in generic_category");
    Control* const control = error.control;
    Require(control != nullptr && error.storage == &control->path1, "filesystem_error storage is not the emplaced control block payload");
    Require(control->sharedOwners == 0 && control->weakOwners == 0, "filesystem_error control block counts are not one owner");
    const auto zero = [](const Descriptor& path) { return std::all_of(path.begin(), path.end(), [](unsigned char byte) { return byte == 0; }); };
    Require(zero(control->path1) && zero(control->path2), "filesystem_error paths are not empty");
    std::uint64_t flags = 0;
    std::uint64_t size = 0;
    const char* data = nullptr;
    std::memcpy(&flags, control->what.data(), sizeof(flags));
    std::memcpy(&size, control->what.data() + 8, sizeof(size));
    std::memcpy(&data, control->what.data() + 16, sizeof(data));
    Require(flags == 97 && size == sizeof(FilesystemErrorWhat) - 1 && std::strcmp(data, FilesystemErrorWhat) == 0,
            "filesystem_error what string does not have the libc++ format_string capacity");
    const auto* controlSlots = static_cast<const void* const*>(control->vtable);
    const auto* controlType = TypeOf(control->vtable);
    Require(reinterpret_cast<const std::ptrdiff_t*>(controlSlots)[-2] == 0 &&
                std::strcmp(controlType->name,
                            "NSt3__120__shared_ptr_emplaceINS_4__fs10filesystem16filesystem_error8_StorageENS_9allocatorIS4_EEEE") == 0 &&
                std::strcmp(KindOf(controlType), "N10__cxxabiv120__si_class_type_infoE") == 0 &&
                controlType->base == reinterpret_cast<const LibcException::TypeRecord*>(&_ZTINSt3__119__shared_weak_countE_nid_postfix),
            "filesystem_error control block is not a libc++ __shared_ptr_emplace");
#ifndef _WIN32
    Require(controlSlots[3] == reinterpret_cast<const void*>(&_ZNKSt3__119__shared_weak_count13__get_deleterERKSt9type_info_nid_postfix),
            "filesystem_error control block does not use the __shared_weak_count deleter lookup");
#endif
    Require(liveAllocations == before + 2, "filesystem_error did not allocate its control block and what string");
    return control;
}

void ReleaseShared(Control* kept, std::size_t before) {
    Require(liveAllocations == before + 2 && kept->sharedOwners == 0, "a shared filesystem_error storage was released early");
    std::uint64_t size = 0;
    const char* data = nullptr;
    std::memcpy(&size, kept->what.data() + 8, sizeof(size));
    std::memcpy(&data, kept->what.data() + 16, sizeof(data));
    Require(size == sizeof(FilesystemErrorWhat) - 1 && std::strcmp(data, FilesystemErrorWhat) == 0,
            "a shared filesystem_error storage was destroyed early");
    const auto* slots = static_cast<const void* const*>(kept->vtable);
    using Cleanup = void (APS5_VABI*)(void*);
    Require(std::atomic_ref<std::uint64_t>(kept->sharedOwners).fetch_sub(1, std::memory_order_acq_rel) == 0,
            "the last filesystem_error owner was not the copy");
    reinterpret_cast<Cleanup>(const_cast<void*>(slots[2]))(kept);
    Require(liveAllocations == before + 1, "__on_zero_shared did not release the what string");
    _ZNSt3__119__shared_weak_count14__release_weakEv_nid_postfix(reinterpret_cast<LibcxxWeakCount*>(kept));
    Require(liveAllocations == before, "__on_zero_shared_weak did not free the control block");
}

Descriptor Untouched() {
    Descriptor result{};
    result.fill(0xcc);
    return result;
}

bool IsGuestBadAlloc(const std::type_info* type) {
    return type == static_cast<const std::type_info*>(_ZTVSt9bad_alloc_nid_postfix[1]);
}

#ifdef __APPLE__
std::size_t baseline = 0;
bool sharing = false;
const Descriptor* thrownResult = nullptr;

void InspectTerminate() {
    auto* const error = static_cast<ThrownError*>(__cxa_current_primary_exception_nid_postfix());
    Require(error != nullptr, "a failing getcwd did not leave a guest exception");
    Control* const kept = CheckThrown(*error, baseline);
    if (sharing) std::atomic_ref<std::uint64_t>(kept->sharedOwners).fetch_add(1, std::memory_order_relaxed);
    using Destroy = void (APS5_VABI*)(void*);
    reinterpret_cast<Destroy>(const_cast<void*>(static_cast<const void* const*>(error->vtable)[0]))(error);
    if (sharing) ReleaseShared(kept, baseline);
    Require(liveAllocations == baseline, "filesystem_error left its control block or what string allocated");
    Require(*thrownResult == Untouched(), "the result was written before the throw");
    _exit(0);
}

void InspectBadAlloc() {
    failingAllocation = 0;
    Require(IsGuestBadAlloc(__cxa_current_exception_type_nid_postfix()), "a failed filesystem_error allocation did not throw the guest bad_alloc");
    Require(liveAllocations == baseline, "a failed filesystem_error allocation leaked");
    Require(*thrownResult == Untouched(), "a failed filesystem_error allocation wrote the result");
    _exit(0);
}

void RunInChild(const Descriptor& path, void (*inspect)(), std::size_t failing, bool share, const char* failure) {
    std::fflush(nullptr);
    const pid_t child = fork();
    Require(child >= 0, "fork failed");
    if (child == 0) {
        _ZSt13set_terminatePFvvE_nid_postfix(inspect);
        Descriptor result = Untouched();
        baseline = liveAllocations;
        sharing = share;
        thrownResult = &result;
        failingAllocation = failing;
        Absolute(&result, &path, nullptr);
        _exit(2);
    }
    int status = 0;
    Require(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0, failure);
}

void RequireFilesystemError(const Descriptor& path, bool share) {
    RunInChild(path, InspectTerminate, 0, share, "a failing getcwd did not throw a well-formed libc++ filesystem_error");
}

void RequireAllocationFailure(const Descriptor& path, std::size_t failing) {
    RunInChild(path, InspectBadAlloc, failing, false, "a failed filesystem_error allocation did not throw a clean guest bad_alloc");
}
#else
void RequireFilesystemError(const Descriptor& path, bool share) {
    Descriptor result = Untouched();
    const auto before = liveAllocations;
    Control* kept = nullptr;
    try {
        Absolute(&result, &path, nullptr);
    } catch (const std::runtime_error& thrown) {
        kept = CheckThrown(reinterpret_cast<const ThrownError&>(thrown), before);
        if (share) std::atomic_ref<std::uint64_t>(kept->sharedOwners).fetch_add(1, std::memory_order_relaxed);
    }
    Require(kept != nullptr, "a failing getcwd must throw");
    Require(result == Untouched(), "the result was written before the throw");
    if (share) ReleaseShared(kept, before);
    Require(liveAllocations == before, "filesystem_error left its control block or what string allocated");
}

void RequireAllocationFailure(const Descriptor& path, std::size_t failing) {
    Descriptor result = Untouched();
    const auto before = liveAllocations;
    failingAllocation = failing;
    bool failed = false;
    try {
        Absolute(&result, &path, nullptr);
    } catch (const std::bad_alloc&) {
        failed = IsGuestBadAlloc(__cxa_current_exception_type_nid_postfix());
    }
    failingAllocation = 0;
    Require(failed, "a failed filesystem_error allocation did not throw the guest bad_alloc");
    Require(liveAllocations == before, "a failed filesystem_error allocation leaked");
    Require(result == Untouched(), "a failed filesystem_error allocation wrote the result");
}
#endif

Descriptor CallWithError(const Descriptor& path, ErrorCode& error) {
    Descriptor result{};
    result.fill(0xcc);
    error = {7, 0xa5a5a5a5u, &error};
    Require(Absolute(&result, &path, &error) == &result, "__absolute did not return the result object");
    Require(error.reserved == 0xa5a5a5a5u, "__absolute wrote the error_code padding");
    return result;
}

const char* CategoryName(const void* category) {
    using Name = const char* (APS5_VABI*)(const void*);
    const auto* vtable = *static_cast<const void* const* const*>(category);
    return reinterpret_cast<Name>(const_cast<void*>(vtable[2]))(category);
}

void RequireCleared(const ErrorCode& error, const char* failure) {
    Require(error.value == 0 && error.category != _ZNSt3__116generic_categoryEv_nid_postfix() &&
                std::strcmp(CategoryName(error.category), "system") == 0,
            failure);
}

void RequireUnwritableErrorFaults(const Descriptor& path) {
#ifdef _WIN32
    void* page = VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READONLY);
    Require(page != nullptr, "read-only page was not allocated");
#else
    void* page = mmap(nullptr, 4096, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(page != MAP_FAILED, "read-only page was not allocated");
#endif
    Descriptor result{};
    result.fill(0xcc);
    bool faulted = false;
    try {
        Absolute(&result, &path, page);
    } catch (const std::runtime_error& thrown) {
        faulted = std::strncmp(thrown.what(), FaultMessage, sizeof(FaultMessage) - 1) == 0;
    }
    Require(faulted, "an unwritable error_code must fault");
    Require(result[0] == 0xcc, "the result was written before the error_code faulted");
#ifdef _WIN32
    VirtualFree(page, 0, MEM_RELEASE);
#else
    munmap(page, 4096);
#endif
}

void ChangeDirectory(const std::string& guest) {
    Require(chdir_nid_postfix(guest.c_str()) == 0, "guest chdir failed");
    std::array<char, 1024> current{};
    Require(getcwd_nid_postfix(current.data(), current.size()) != nullptr && guest == current.data(),
            "guest getcwd did not report the test directory");
}

}

int main() {
    const std::array<void*, 10> heap{
        reinterpret_cast<void*>(CountedAllocate), reinterpret_cast<void*>(CountedFree), reinterpret_cast<void*>(CountedCalloc),
        reinterpret_cast<void*>(CountedReallocate), reinterpret_cast<void*>(CountedAlign), reinterpret_cast<void*>(CountedRealign),
        reinterpret_cast<void*>(CountedPosixAlign)};
    ApplicationHeapRegister_nid_no_patch(heap.data());
    const auto host = std::filesystem::canonical(std::filesystem::current_path());
    std::string name;
    for (int index = 0; index < 100 && name.empty(); ++index) {
        const std::string candidate = std::string("f") + static_cast<char>('0' + index / 10) + static_cast<char>('0' + index % 10);
        std::error_code error;
        if (std::filesystem::create_directory(host / candidate, error)) name = candidate;
    }
    Require(!name.empty(), "no free test directory name");
    const auto root = "/" + name;
    const std::string exact(17, 'e');
    const std::string wide(30, 'w');
    Require(std::filesystem::create_directory(host / name / exact) && std::filesystem::create_directory(host / name / wide),
            "test subdirectories were not created");

    ChangeDirectory("/");
    RequireShort(Call(Short("/x/y")), "/x/y", "short absolute path was not copied unchanged");
    std::vector<char> storage;
    const std::string longAbsolute = "/" + std::string(39, 'L');
    RequireLong(Call(Long(storage, longAbsolute)), longAbsolute, 49, "long absolute path was not copied with libc++ capacity");
    const std::string minimalLong = "/" + std::string(22, 'M');
    RequireLong(Call(Long(storage, minimalLong)), minimalLong, 33, "23-byte absolute path did not get a 32-byte allocation");
    RequireShort(Call(Long(storage, "/q")), "/q", "short absolute path held in long form was not copied in short form");
    RequireShort(Call(Short("a")), "/a", "relative path from the root did not become /a");
    RequireShort(Call(Short("a/b")), "/a/b", "relative path from the root did not become /a/b");
    RequireShort(Call(Short("")), "/", "empty path from the root did not become /");

    ChangeDirectory(root);
    RequireShort(Call(Short("a/b")), root + "/a/b", "relative path was not appended to the current directory");
    RequireShort(Call(Short("")), root + "/", "empty path did not become the current directory with a separator");
    RequireShort(Call(Short("../c")), root + "/../c", "dot-dot components must be kept as given");
    const std::string twenty(20, 't');
    RequireLong(Call(Short(twenty)), root + "/" + twenty, 49, "append from a short directory did not grow to twice the short capacity");
    const std::string hundred(100, 'h');
    RequireLong(Call(Long(storage, hundred)), root + "/" + hundred, 113, "long relative path did not get the required capacity");

    const auto exactRoot = root + "/" + exact;
    Require(exactRoot.size() == 22, "test directory is not 22 characters long");
    ChangeDirectory(exactRoot);
    RequireLong(Call(Short("a")), exactRoot + "/a", 49, "separator after a full short directory did not grow the capacity");
    RequireLong(Call(Short("")), exactRoot + "/", 49, "empty path after a full short directory did not grow the capacity");

    const auto wideRoot = root + "/" + wide;
    ChangeDirectory(wideRoot);
    RequireLong(Call(Short("x")), wideRoot + "/x", 49, "append within a long directory's capacity changed it");
    RequireLong(Call(Short(twenty)), wideRoot + "/" + twenty, 97, "append past a long directory's capacity did not double it");

    ErrorCode code{};
    RequireShort(CallWithError(Short("/x"), code), "/x", "absolute path with an error_code was not copied unchanged");
    RequireCleared(code, "absolute path did not clear the error_code to system_category");
    RequireLong(CallWithError(Short(twenty), code), wideRoot + "/" + twenty, 97, "relative path with an error_code was not appended");
    RequireCleared(code, "relative path did not clear the error_code to system_category");
    RequireUnwritableErrorFaults(Short("/x"));
    RequireUnwritableErrorFaults(Short("x"));

    ChangeDirectory(root);
    const std::string gone = "gone";
    Require(std::filesystem::create_directory(host / name / gone), "vanishing directory was not created");
    ChangeDirectory(root + "/" + gone);
    Require(std::filesystem::remove(host / name / gone), "vanishing directory was not removed");
    const auto failed = CallWithError(Short("x"), code);
    Require(std::all_of(failed.begin(), failed.end(), [](unsigned char byte) { return byte == 0; }),
            "a failing getcwd with an error_code did not return an empty path");
    Require(code.value == 2 && code.category == _ZNSt3__116generic_categoryEv_nid_postfix(),
            "a failing getcwd did not report ENOENT in generic_category");
    RequireShort(CallWithError(Short("/y"), code), "/y", "absolute path must not need the current directory with an error_code");
    RequireCleared(code, "absolute path after a failing getcwd did not clear the error_code");
    RequireFilesystemError(Short("x"), false);
    RequireFilesystemError(Short(""), true);
    RequireAllocationFailure(Short("x"), 1);
    RequireAllocationFailure(Short("x"), 2);
    RequireAllocationFailure(Short("x"), 3);
    RequireShort(Call(Short("/x")), "/x", "absolute path must not need the current directory");

    ChangeDirectory("/");
    std::filesystem::remove_all(host / name);
    std::puts("libc++ filesystem absolute checks passed");
    return 0;
}
