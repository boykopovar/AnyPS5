#include "prx/libc/include/Api.hpp"
#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>
#include <filesystem>
#include <limits>
#include <mutex>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <cerrno>
#include <cstring>
#include <sys/stat.h>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#include "prx/libc/include/WindowsDescriptor.hpp"
#include "prx/libc/include/WindowsHeldFile.hpp"
#include "prx/libc/include/WindowsVerbatimPath.hpp"
#else
#include <fcntl.h>
#include <unistd.h>
#endif

#include "prx/libc/include/SonyCrt.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libc/include/FilesystemError.hpp"
#include "prx/libc/include/HostErrno.hpp"
#include "prx/libc/include/AppArchive.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/HostEntropy.hpp"

#ifdef __linux__
#include <stdio_ext.h>
#endif

struct GuestFileMode {
    std::string native;
    bool writes = false;
    bool exclusive = false;
    bool append = false;
};

static int CopyGuestMode_nid_no_patch(const char* mode, std::string& destination) {
    return CopyGuestString_nid_no_patch(mode, 64, destination);
}

static std::optional<GuestFileMode> ParseFileMode(std::string_view mode) {
    if (mode.empty()) return std::nullopt;
    const char access = mode[0];
    if (access != 'r' && access != 'w' && access != 'a') return std::nullopt;
    bool update = false;
    bool exclusive = false;
    for (std::size_t index = 1; index < mode.size() && std::strchr("b+xev", mode[index]) != nullptr; ++index) {
        if (mode[index] == '+') update = true;
        if (mode[index] == 'x') exclusive = true;
    }
    if (exclusive && access == 'r' && !update) return std::nullopt;
    GuestFileMode result{std::string(1, access), access != 'r' || update, exclusive, access == 'a'};
    if (update) result.native += '+';
#ifdef _WIN32
    result.native += 'b';
#endif
    if (exclusive) result.native += 'x';
    return result;
}

#ifdef _WIN32
static const std::filesystem::path NullDevicePath = "NUL";
#else
static const std::filesystem::path NullDevicePath = "/dev/null";
#endif

static bool IsNullDevicePath(std::string_view path) {
    return path == "/dev/null";
}

#ifdef _WIN32
static constexpr DWORD AppendOnlyAccess = FILE_GENERIC_WRITE & ~FILE_WRITE_DATA;

static std::optional<std::wstring> HostOpenName(const std::filesystem::path& path) {
    if (path == NullDevicePath) return path.native();
    std::error_code pathError;
    const auto resolved = NativeVerbatimPath_nid_no_patch(path, pathError);
    if (pathError) { errno = pathError.default_error_condition().value(); return std::nullopt; }
    return resolved.native();
}
#endif

#ifdef _WIN32
static int OpenNativeDescriptor(const std::filesystem::path& path, const std::string& nativeMode) {
    const char access = nativeMode[0];
    const bool update = nativeMode.find('+') != std::string::npos;
    const DWORD writes = access == 'a' ? AppendOnlyAccess : GENERIC_WRITE;
    const DWORD desired = update ? GENERIC_READ | writes : access == 'r' ? GENERIC_READ : writes;
    const DWORD disposition = access == 'r' ? OPEN_EXISTING
        : nativeMode.find('x') != std::string::npos ? CREATE_NEW : access == 'w' ? CREATE_ALWAYS : OPEN_ALWAYS;
    if (disposition == CREATE_NEW && path == NullDevicePath) { errno = EEXIST; return -1; }
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    const auto filename = HostOpenName(path);
    if (!filename) return -1;
    const auto handle = File::RetryWhileHeld([&] {
        return CreateFileW(filename->c_str(), desired, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &security,
            disposition, FILE_ATTRIBUTE_NORMAL, nullptr);
    }, [](HANDLE opened) { return opened == INVALID_HANDLE_VALUE && GetLastError() == ERROR_SHARING_VIOLATION; });
    if (handle == INVALID_HANDLE_VALUE) {
        errno = WindowsOpenError_nid_no_patch(GetLastError());
        return -1;
    }
    const int descriptor = ::_open_osfhandle(reinterpret_cast<std::intptr_t>(handle), access == 'a' ? _O_APPEND : 0);
    if (descriptor < 0) CloseHandle(handle);
    return descriptor;
}
#endif

static std::FILE* OpenNative(const std::filesystem::path& path, const std::string& nativeMode) {
#ifdef _WIN32
    return FileStream::StreamFromDescriptor(OpenNativeDescriptor(path, nativeMode), nativeMode.c_str(), false);
#else
    return std::fopen(path.c_str(), nativeMode.c_str());
#endif
}

#ifdef _WIN32
static bool MoveAppendingHandle(int descriptor, HANDLE handle, DWORD access, DWORD options) {
    const int translation = ::_setmode(descriptor, _O_BINARY);
    if (translation == -1 || ::_setmode(descriptor, translation) == -1) return false;
    HANDLE copy = nullptr;
    if (!DuplicateHandle(GetCurrentProcess(), handle, GetCurrentProcess(), &copy, access, TRUE, options)) {
        errno = EBADF;
        return false;
    }
    const int appending = ::_open_osfhandle(reinterpret_cast<std::intptr_t>(copy), _O_APPEND | translation);
    if (appending < 0) {
        CloseHandle(copy);
        return false;
    }
    auto* const standard = HostStandardHandle_nid_no_patch(descriptor);
    const int moved = ::_dup2(appending, descriptor);
    const int error = errno;
    ::_close(appending);
    KeepStandardHandle_nid_no_patch(descriptor, standard);
    errno = error;
    return moved == 0;
}

static bool AppendThroughDescriptor(int descriptor) {
    const auto handle = reinterpret_cast<HANDLE>(::_get_osfhandle(descriptor));
    if (handle == INVALID_HANDLE_VALUE) return false;
    if (descriptor <= 2 || GetFileType(handle) != FILE_TYPE_DISK) return true;
    return MoveAppendingHandle(descriptor, handle, 0, DUPLICATE_SAME_ACCESS);
}

static bool AppendOnlyDescriptor(int descriptor) {
    const auto handle = reinterpret_cast<HANDLE>(::_get_osfhandle(descriptor));
    if (handle == INVALID_HANDLE_VALUE) return false;
    if (GetFileType(handle) != FILE_TYPE_DISK) return true;
    const ACCESS_MASK access = WindowsHandleAccess_nid_no_patch(handle, descriptor, "freopen");
    if (WindowsHandleOnlyAppends_nid_no_patch(access)) return true;
    return MoveAppendingHandle(descriptor, handle, ((access & FILE_READ_DATA) != 0 ? FILE_GENERIC_READ : 0) | AppendOnlyAccess, 0);
}

static bool IsPipeStream(std::FILE* native) {
    return GetFileType(reinterpret_cast<HANDLE>(::_get_osfhandle(_fileno(native)))) == FILE_TYPE_PIPE;
}
#endif

static void ReentrantSwapElements(unsigned char* left, unsigned char* right, size_t size) {
    for (size_t index = 0; index < size; ++index) std::swap(left[index], right[index]);
}

static void ReentrantSwapRanges(unsigned char* left, unsigned char* right, size_t bytes) {
    if (bytes > 0) ReentrantSwapElements(left, right, bytes);
}

template <typename Compare>
static unsigned char* ReentrantMedianOfThree(unsigned char* a, unsigned char* b, unsigned char* c, Compare compare) {
    return compare(a, b) < 0
        ? (compare(b, c) < 0 ? b : (compare(a, c) < 0 ? c : a))
        : (compare(b, c) > 0 ? b : (compare(a, c) < 0 ? a : c));
}

template <typename Compare>
static void ReentrantInsertionSort(unsigned char* base, size_t count, size_t size, Compare compare) {
    for (unsigned char* next = base + size; next < base + count * size; next += size)
        for (unsigned char* element = next; element > base && compare(element - size, element) > 0; element -= size)
            ReentrantSwapElements(element, element - size, size);
}

template <typename Compare>
static void ReentrantSortElements(unsigned char* base, size_t count, size_t size, Compare compare) {
    for (;;) {
        if (count < 7) {
            ReentrantInsertionSort(base, count, size, compare);
            return;
        }
        unsigned char* middle = base + (count / 2) * size;
        if (count > 7) {
            unsigned char* low = base;
            unsigned char* high = base + (count - 1) * size;
            if (count > 40) {
                const size_t step = (count / 8) * size;
                low = ReentrantMedianOfThree(low, low + step, low + 2 * step, compare);
                middle = ReentrantMedianOfThree(middle - step, middle, middle + step, compare);
                high = ReentrantMedianOfThree(high - 2 * step, high - step, high, compare);
            }
            middle = ReentrantMedianOfThree(low, middle, high, compare);
        }
        ReentrantSwapElements(base, middle, size);
        unsigned char* equalLow = base + size;
        unsigned char* scanLow = equalLow;
        unsigned char* scanHigh = base + (count - 1) * size;
        unsigned char* equalHigh = scanHigh;
        bool swapped = false;
        for (;;) {
            int result = 0;
            while (scanLow <= scanHigh && (result = compare(scanLow, base)) <= 0) {
                if (result == 0) {
                    swapped = true;
                    ReentrantSwapElements(equalLow, scanLow, size);
                    equalLow += size;
                }
                scanLow += size;
            }
            while (scanLow <= scanHigh && (result = compare(scanHigh, base)) >= 0) {
                if (result == 0) {
                    swapped = true;
                    ReentrantSwapElements(scanHigh, equalHigh, size);
                    equalHigh -= size;
                }
                scanHigh -= size;
            }
            if (scanLow > scanHigh) break;
            ReentrantSwapElements(scanLow, scanHigh, size);
            swapped = true;
            scanLow += size;
            scanHigh -= size;
        }
        if (!swapped) {
            ReentrantInsertionSort(base, count, size, compare);
            return;
        }
        unsigned char* const end = base + count * size;
        size_t moved = std::min<size_t>(equalLow - base, scanLow - equalLow);
        ReentrantSwapRanges(base, scanLow - moved, moved);
        moved = std::min<size_t>(equalHigh - scanHigh, end - equalHigh - size);
        ReentrantSwapRanges(scanLow, end - moved, moved);
        const size_t lowBytes = scanLow - equalLow;
        const size_t highBytes = equalHigh - scanHigh;
        if (lowBytes <= highBytes) {
            if (lowBytes > size) ReentrantSortElements(base, lowBytes / size, size, compare);
            if (highBytes <= size) return;
            base = end - highBytes;
            count = highBytes / size;
        } else {
            if (highBytes > size) ReentrantSortElements(end - highBytes, highBytes / size, size, compare);
            if (lowBytes <= size) return;
            count = lowBytes / size;
        }
    }
}

static void SwapElements(unsigned char* left, unsigned char* right, size_t size) {
    if (left == right) return;
    std::swap_ranges(left, left + size, right);
}

static void RotateRight(unsigned char* first, unsigned char* last, size_t size) {
    unsigned char buffer[256];
    for (size_t offset = 0; offset < size; offset += sizeof(buffer)) {
        const size_t chunk = std::min(sizeof(buffer), size - offset);
        std::memcpy(buffer, last + offset, chunk);
        for (unsigned char* element = last; element != first; element -= size) std::memcpy(element + offset, element - size + offset, chunk);
        std::memcpy(first + offset, buffer, chunk);
    }
}

template <typename Compare>
static void MedianOfThree(unsigned char* first, unsigned char* middle, unsigned char* last, size_t size, Compare& compare) {
    if (compare(middle, first) < 0) SwapElements(middle, first, size);
    if (compare(last, middle) < 0) SwapElements(last, middle, size);
    if (compare(middle, first) < 0) SwapElements(middle, first, size);
}

template <typename Compare>
static void Median(unsigned char* first, unsigned char* middle, unsigned char* last, size_t size, Compare& compare) {
    const size_t distance = static_cast<size_t>(last - first) / size;
    if (distance <= 40) {
        MedianOfThree(first, middle, last, size, compare);
        return;
    }
    const size_t step = (distance / 8 + 1) * size;
    MedianOfThree(first, first + step, first + 2 * step, size, compare);
    MedianOfThree(middle - step, middle, middle + step, size, compare);
    MedianOfThree(last - 2 * step, last - step, last, size, compare);
    MedianOfThree(first + step, middle, last - step, size, compare);
}

template <typename Compare>
static void AdjustHeap(unsigned char* base, size_t hole, size_t count, size_t size, Compare& compare) {
    const auto at = [base, size](size_t index) { return base + index * size; };
    size_t index = hole;
    while (2 * index + 2 <= count) {
        size_t child = 2 * index + 2;
        if (child == count || compare(at(child), at(child - 1)) < 0) --child;
        SwapElements(at(index), at(child), size);
        index = child;
    }
    while (index > hole) {
        const size_t parent = (index - 1) / 2;
        if (compare(at(index), at(parent)) <= 0) break;
        SwapElements(at(parent), at(index), size);
        index = parent;
    }
}

template <typename Compare>
static void HeapSort(unsigned char* base, size_t count, size_t size, Compare& compare) {
    for (size_t hole = count / 2; hole-- > 0;) AdjustHeap(base, hole, count, size, compare);
    for (size_t remaining = count; remaining >= 2;) {
        SwapElements(base, base + (remaining - 1) * size, size);
        if (--remaining < 2) break;
        AdjustHeap(base, 0, remaining, size, compare);
    }
}

template <typename Compare>
static void InsertionSort(unsigned char* base, size_t count, size_t size, Compare& compare) {
    for (size_t index = 1; index < count; ++index) {
        unsigned char* const next = base + index * size;
        if (compare(next, base) < 0) {
            RotateRight(base, next, size);
            continue;
        }
        unsigned char* stop = next - size;
        while (compare(next, stop) < 0) stop -= size;
        if (stop + size != next) RotateRight(stop + size, next, size);
    }
}

template <typename Compare>
static void SortElements(unsigned char* first, size_t count, size_t ideal, size_t size, Compare& compare) {
    while (ideal != 0 && count >= 33) {
        unsigned char* const last = first + count * size;
        unsigned char* const middle = first + count / 2 * size;
        Median(first, middle, last - size, size, compare);
        unsigned char* pivotFirst = middle;
        while (first < pivotFirst && compare(pivotFirst - size, pivotFirst) == 0) pivotFirst -= size;
        unsigned char* pivotLast = middle + size;
        while (pivotLast < last && compare(pivotLast, pivotFirst) == 0) pivotLast += size;
        unsigned char* greaterFirst = pivotLast;
        unsigned char* greaterLast = pivotFirst;
        for (;;) {
            for (; greaterFirst < last; greaterFirst += size) {
                const int result = compare(pivotFirst, greaterFirst);
                if (result < 0) continue;
                if (result > 0) break;
                SwapElements(pivotLast, greaterFirst, size);
                pivotLast += size;
            }
            for (; first < greaterLast; greaterLast -= size) {
                const int result = compare(greaterLast - size, pivotFirst);
                if (result < 0) continue;
                if (result > 0) break;
                pivotFirst -= size;
                SwapElements(pivotFirst, greaterLast - size, size);
            }
            if (greaterLast == first && greaterFirst == last) break;
            if (greaterLast == first) {
                if (pivotLast != greaterFirst) SwapElements(pivotFirst, pivotLast, size);
                SwapElements(pivotFirst, greaterFirst, size);
                greaterFirst += size;
                pivotFirst += size;
                pivotLast += size;
            } else if (greaterFirst == last) {
                greaterLast -= size;
                pivotFirst -= size;
                pivotLast -= size;
                if (greaterLast != pivotFirst) SwapElements(greaterLast, pivotFirst, size);
                SwapElements(pivotFirst, pivotLast, size);
            } else {
                greaterLast -= size;
                SwapElements(greaterFirst, greaterLast, size);
                greaterFirst += size;
            }
        }
        ideal = (ideal >> 1) + (ideal >> 2);
        const size_t lowCount = static_cast<size_t>(pivotFirst - first) / size;
        const size_t highCount = static_cast<size_t>(last - pivotLast) / size;
        if (lowCount > highCount) {
            SortElements(pivotLast, highCount, ideal, size, compare);
            count = lowCount;
        } else {
            SortElements(first, lowCount, ideal, size, compare);
            first = pivotLast;
            count = highCount;
        }
    }
    if (count >= 33) HeapSort(first, count, size, compare);
    else if (count >= 2) InsertionSort(first, count, size, compare);
}

namespace {

template<typename TAllocate>
void* allocationOrNull(TAllocate allocate, int error = 12) {
    try {
        return allocate();
    } catch (const std::bad_alloc&) {
    } catch (const std::length_error&) {
    }
    errno = error;
    return nullptr;
}

bool validAlignment(std::size_t alignment) {
    return alignment != 0 && (alignment & (alignment - 1)) == 0;
}

constexpr std::size_t DefaultHeapAlignment = 32;
constexpr std::size_t DefaultHeapAlignmentLimit = std::size_t{1} << 63;
constexpr std::size_t DefaultHeapOverhead = 0x1008f;
constexpr std::size_t DefaultHeapAlignedOverhead = 0x100af;

std::size_t defaultHeapAlignment(std::size_t alignment) {
    return std::bit_ceil(std::max(alignment, DefaultHeapAlignment));
}

bool defaultHeapRequestOverflows(std::size_t bytes, std::size_t alignment) {
    const std::size_t overhead = alignment <= DefaultHeapAlignment ? DefaultHeapOverhead : defaultHeapAlignment(alignment) + DefaultHeapAlignedOverhead;
    return bytes > std::numeric_limits<std::size_t>::max() - overhead;
}

template<typename TAllocate>
void* defaultHeapAllocation(std::size_t bytes, std::size_t alignment, TAllocate allocate) {
    if (defaultHeapRequestOverflows(bytes, alignment)) return nullptr;
    return allocationOrNull(allocate, 22);
}

template<typename TAllocate>
void* heapAllocation(std::size_t bytes, TAllocate allocate) {
    if (!ApplicationHeapDefault_nid_no_patch()) return allocationOrNull(allocate);
    return defaultHeapAllocation(bytes, 0, allocate);
}

}

extern "C" {

FileStream* APS5_VABI fdopen_nid_postfix(int descriptor, const char* mode) {
    if (!mode) { errno = 22; return nullptr; }
    std::string modeText;
    if (const int error = CopyGuestMode_nid_no_patch(mode, modeText)) { errno = error; return nullptr; }
    const auto parsed = ParseFileMode(modeText);
    if (!parsed) { errno = 22; return nullptr; }
    if (descriptor < 0) return nullptr;
    AppArchiveRefuseDescriptor_nid_no_patch(descriptor, "fdopen");
    try {
        auto nativeMode = parsed->native;
        std::erase(nativeMode, 'x');
        const auto release = [](void* pointer) { ::operator delete(pointer); };
        std::unique_ptr<void, decltype(release)> storage(::operator new(sizeof(FileStream)), release);
        auto preallocatedGate = std::make_shared<FileStreamGate>();
#ifdef _WIN32
        const auto handle = WindowsDescriptorHandle_nid_no_patch(descriptor);
        if (handle == INVALID_HANDLE_VALUE) { errno = 9; return nullptr; }
        if (parsed->append && !AppendThroughDescriptor(descriptor)) return nullptr;
        auto* native = ::_fdopen(descriptor, nativeMode.c_str());
#else
        auto* native = ::fdopen(descriptor, nativeMode.c_str());
#endif
        if (!native) return nullptr;
        auto* stream = new (storage.get()) FileStream(native, true, FileStream::Registration::Deferred);
        stream->Register_nid_no_patch(std::move(preallocatedGate));
        storage.release();
        return stream;
    } catch (const std::bad_alloc&) { errno = 12; return nullptr; }
}

static bool IsRandomDevicePath(std::string_view path) {
    return path == "/dev/random" || path == "/dev/urandom";
}

static std::FILE* OpenNullDevice() {
    return std::fopen(NullDevicePath.string().c_str(), "rb");
}

#ifdef _WIN32
static int OpenNullDeviceForReopen(const std::filesystem::path&, const std::string&) {
    return ::_wopen(NullDevicePath.c_str(), _O_RDONLY | _O_BINARY);
}
#else
static std::FILE* OpenNullDeviceForReopen(const std::filesystem::path&, const std::string&) {
    return OpenNullDevice();
}
#endif

static int OpenFailure(const std::filesystem::path& path, bool writes, int hostError) {
    const int error = GuestErrnoFromHost_nid_no_patch(hostError);
    std::error_code status;
    return writes && error == 13 && std::filesystem::is_directory(path, status) ? 21 : error;
}

static void* (*g_beginClosingDescriptor)(int) = nullptr;
static void (*g_endClosingDescriptor)(void*) = nullptr;

static void (*g_readOnlyStream)(int) = nullptr;

static void RememberStreamMount(std::FILE* file, const std::filesystem::path& path) {
    if (!g_readOnlyStream || !ReadOnlyMountPath_nid_no_patch(path)) return;
#ifdef _WIN32
    const int fd = ::_fileno(file);
#else
    const int fd = ::fileno(file);
#endif
    if (fd >= 0) g_readOnlyStream(fd);
}

static int StreamMountError(const std::filesystem::path& path, const GuestFileMode& mode) {
    if (!mode.writes) return 0;
    return ReadOnlyMountError_nid_no_patch(path, mode.native.front() == 'r' ? 2 : 30, mode.exclusive ? 17 : 30);
}

void LibcRegisterClosedDescriptors_nid_no_patch(void* (*begin)(int), void (*end)(void*), void (*readOnly)(int)) {
    g_readOnlyStream = readOnly;
    g_beginClosingDescriptor = begin;
    g_endClosingDescriptor = end;
}

void* BeginClosingDescriptor_nid_no_patch(int descriptor) {
    AppArchiveDetach_nid_no_patch(descriptor);
    return g_beginClosingDescriptor ? g_beginClosingDescriptor(descriptor) : nullptr;
}

void EndClosingDescriptor_nid_no_patch(void* closing) {
    if (g_endClosingDescriptor) g_endClosingDescriptor(closing);
}

#ifdef _WIN32
static int (*g_openDirectoryDescriptor)(const wchar_t*) = nullptr;
static void (*g_forgetDirectoryDescriptor)(int) = nullptr;
static void (*g_duplicateDirectoryDescriptor)(int, int) = nullptr;

void LibcRegisterDirectoryStreams_nid_no_patch(int (*open)(const wchar_t*), void (*forget)(int), void (*duplicate)(int, int)) {
    g_openDirectoryDescriptor = open;
    g_forgetDirectoryDescriptor = forget;
    g_duplicateDirectoryDescriptor = duplicate;
}

void ForgetDirectoryStream_nid_no_patch(int descriptor) {
    if (!g_forgetDirectoryDescriptor) throw std::runtime_error("ForgetDirectoryStream: libkernel has not registered its directory descriptors");
    g_forgetDirectoryDescriptor(descriptor);
}

void DuplicateDirectoryStream_nid_no_patch(int from, int to) {
    if (!g_duplicateDirectoryDescriptor) throw std::runtime_error("DuplicateDirectoryStream: libkernel has not registered its directory descriptors");
    g_duplicateDirectoryDescriptor(from, to);
}

static bool (*g_isPipe)(int) = nullptr;

void LibcRegisterPipes_nid_no_patch(bool (*isPipe)(int)) {
    g_isPipe = isPipe;
}

bool IsGuestPipe_nid_no_patch(int descriptor) {
    return g_isPipe && g_isPipe(descriptor);
}

static int OpenDirectoryDescriptor(const std::filesystem::path& path, const std::string& = {}) {
    if (!g_openDirectoryDescriptor) throw std::runtime_error("OpenDirectoryDescriptor: libkernel has not registered its directory descriptors");
    const auto filename = HostOpenName(path);
    if (!filename) return -1;
    return g_openDirectoryDescriptor(filename->c_str());
}

static std::FILE* OpenDirectoryHandle(const std::filesystem::path& path) {
    const int descriptor = OpenDirectoryDescriptor(path);
    if (descriptor < 0) {
        const int error = GuestErrnoFromHost_nid_no_patch(errno);
        errno = error == 2 ? NotFoundError_nid_no_patch(path) : error;
        return nullptr;
    }
    auto* native = ::_fdopen(descriptor, "rb");
    if (!native) {
        const int error = GuestErrnoFromHost_nid_no_patch(errno);
        ForgetDirectoryStream_nid_no_patch(descriptor);
        ::_close(descriptor);
        errno = error;
    }
    return native;
}

static FileStream* OpenDirectoryStream(const std::filesystem::path& path, bool archived = false) {
    const auto release = [](void* pointer) { ::operator delete(pointer); };
    std::unique_ptr<void, decltype(release)> storage(::operator new(sizeof(FileStream)), release);
    auto preallocatedGate = std::make_shared<FileStreamGate>();
    auto* native = OpenDirectoryHandle(path);
    if (!native) return nullptr;
    auto* stream = new (storage.get()) FileStream(native, true, FileStream::Registration::Deferred);
    if (archived)
        stream->MarkArchivedDirectory();
    else
        stream->MarkDirectory();
    stream->Register_nid_no_patch(std::move(preallocatedGate));
    storage.release();
    return stream;
}
#endif

namespace {

struct ReopenCleanup {
    FileStream* stream;
    std::uint64_t reservation;
    bool armed = true;
    bool committed = false;
    ReopenCleanup(FileStream* reopened, std::uint64_t reserved) : stream(reopened), reservation(reserved) {}
    ReopenCleanup(const ReopenCleanup&) = delete;
    ReopenCleanup& operator=(const ReopenCleanup&) = delete;
    ~ReopenCleanup() {
        if (committed) return;
        const int error = errno;
        if (armed) {
            try {
                if (stream->IsOpen()) static_cast<void>(stream->CloseNativeUnderGate_nid_no_patch());
            } catch (...) {
            }
            if (!stream->IsOpen()) RetireFileStream_nid_no_patch(stream);
        }
        CancelFileStreamReopenReservation_nid_no_patch(reservation);
        errno = error;
    }
};

}

static int ArchivedOpenError(const std::filesystem::path& path, const GuestFileMode& parsed) {
    if (AppArchiveOnly_nid_no_patch(path)) return parsed.exclusive ? 17 : parsed.writes ? 30 : 0;
    return parsed.native.front() == 'r' ? 0 : AppArchiveCreateError_nid_no_patch(path);
}

#ifdef _WIN32
static int OpenArchivedDescriptor(const std::filesystem::path& path, const std::string&) {
    AppArchiveNode node{};
    if (!AppArchiveLookup_nid_no_patch(path, &node)) throw std::logic_error("freopen: " + path.string() + " left app0.zar while opening");
    return AppArchiveMaterialize_nid_no_patch(node, 0, node.Size);
}
#endif

static bool ReopenArchived(FileStream* stream, const std::filesystem::path& path) {
    AppArchiveNode node{};
    if (!AppArchiveLookup_nid_no_patch(path, &node)) throw std::logic_error("freopen: " + path.string() + " left app0.zar while opening");
#ifdef _WIN32
    if (!stream->Reopen(path, "rb", node.Directory ? OpenDirectoryDescriptor : OpenArchivedDescriptor, node.Directory)) return false;
    const int attached = ::_fileno(stream->GetHandle());
#else
    if (!stream->Reopen(NullDevicePath, "r", OpenNullDeviceForReopen)) return false;
    const int attached = ::fileno(stream->GetHandle());
    if (!node.Directory) {
        const int source = AppArchiveMaterialize_nid_no_patch(node, 0, node.Size);
        const int moved = source < 0 ? -1 : ::dup2(source, attached);
        const int error = errno;
        if (source >= 0) ::close(source);
        if (moved < 0) {
            static_cast<void>(stream->CloseNativeUnderGate_nid_no_patch());
            errno = error;
            return false;
        }
    }
#endif
    if (node.Directory) stream->MarkArchivedDirectory();
    else AppArchiveAttachMaterialized_nid_no_patch(attached, node);
    SynchronizeFileStreamAliases_nid_no_patch(stream, stream->RawHandle_nid_no_patch());
    return true;
}

FileStream* APS5_VABI freopen_nid_postfix(const char* filename, const char* mode, FileStream* stream) {
    if (!stream || !mode) { errno = 22; return nullptr; }
    auto lease = AcquireFileStreamLease_nid_no_patch(stream, true);
    if (!lease.Valid()) { errno = 9; return nullptr; }
    try {
        std::lock_guard<std::recursive_mutex> gateLock(*lease.Gate());
        if (!filename) { errno = stream->IsOpen() ? 45 : 9; return nullptr; }
        std::string modeText;
        if (const int error = CopyGuestMode_nid_no_patch(mode, modeText)) { errno = error; return nullptr; }
        const auto parsed = ParseFileMode(modeText);
        if (!parsed) { errno = 22; return nullptr; }
        std::string guestName;
        if (const int error = CopyGuestPath_nid_no_patch(filename, guestName)) {
            if (stream->IsHostStandard()) stream->Detach();
            else if (stream->IsOpen()) static_cast<void>(stream->CloseNativeUnderGate_nid_no_patch());
            RetireFileStream_nid_no_patch(stream);
            errno = error;
            return nullptr;
        }
        filename = guestName.c_str();
        if (IsRandomDevicePath(filename)) {
            if (parsed->writes) throw std::runtime_error(std::string(__func__) + ": writing to " + filename + " is not implemented");
            const auto reservation = ReserveFileStreamReopen_nid_no_patch(stream);
            if (!reservation) { errno = 9; return nullptr; }
            ReopenCleanup cleanup(stream, *reservation);
            if (!stream->Reopen(NullDevicePath, "rb", OpenNullDeviceForReopen)) return nullptr;
            stream->MarkRandomDevice();
            SynchronizeFileStreamAliases_nid_no_patch(stream, stream->RawHandle_nid_no_patch());
            PublishFileStreamReopen_nid_no_patch(stream, *reservation);
            cleanup.committed = true;
            return stream;
        }
        std::filesystem::path path;
        const bool nullDevice = IsNullDevicePath(filename);
        int openError = 0;
        if (nullDevice) path = NullDevicePath;
        else {
            openError = *filename ? ResolvePathError_nid_no_patch(filename, path, false, true) : 2;
            if (!openError) openError = ArchivedOpenError(path, *parsed);
        }
        if (openError) {
            if (stream->IsHostStandard()) stream->Detach();
            else if (stream->IsOpen()) static_cast<void>(stream->CloseNativeUnderGate_nid_no_patch());
            RetireFileStream_nid_no_patch(stream);
            errno = openError;
            return nullptr;
        }
        const bool archived = !nullDevice && AppArchiveOnly_nid_no_patch(path);
        const auto reservation = ReserveFileStreamReopen_nid_no_patch(stream);
        if (!reservation) { errno = 9; return nullptr; }
        ReopenCleanup cleanup(stream, *reservation);
        if (const int failure = nullDevice ? 0 : StreamMountError(path, *parsed)) { errno = failure; return nullptr; }
#ifdef _WIN32
        const bool directory = !parsed->writes && [&] {
            std::error_code status;
            return std::filesystem::is_directory(path, status);
        }();
        bool reopened = archived ? ReopenArchived(stream, path)
            : stream->Reopen(path, parsed->native.c_str(), directory ? OpenDirectoryDescriptor : OpenNativeDescriptor, directory);
        if (reopened && directory) {
            stream->MarkDirectory();
            SynchronizeFileStreamAliases_nid_no_patch(stream, stream->RawHandle_nid_no_patch());
        }
#else
        bool reopened = archived ? ReopenArchived(stream, path) : stream->Reopen(path, parsed->native.c_str(), OpenNative);
#endif
        cleanup.armed = reopened;
        int captured = 0;
#ifdef _WIN32
        if (reopened && parsed->append && !AppendOnlyDescriptor(_fileno(stream->GetHandle()))) {
            captured = errno;
            static_cast<void>(stream->CloseNativeUnderGate_nid_no_patch());
            reopened = false;
        }
#endif
        if (reopened) {
            if (parsed->append) static_cast<void>(std::fseek(stream->GetHandle(), 0, SEEK_END));
            if (!nullDevice && !parsed->writes) RememberStreamMount(stream->GetHandle(), path);
            if (!path.empty() && parsed->writes && !nullDevice) RecordWrittenPath_nid_no_patch(path);
            PublishFileStreamReopen_nid_no_patch(stream, *reservation);
            cleanup.committed = true;
            return stream;
        }
        if (captured == 0) captured = errno;
        RetireFileStream_nid_no_patch(stream);
        int error = OpenFailure(path, parsed->writes, captured);
        if (error == 2) error = NotFoundError_nid_no_patch(path);
        errno = error;
        return nullptr;
    } catch (const std::bad_alloc&) { errno = 12; return nullptr; }
      catch (const std::filesystem::filesystem_error&) { errno = 5; return nullptr; }
}

static std::optional<FileStream*> OpenArchivedStream(const std::filesystem::path& path, const GuestFileMode& parsed) {
    if (!AppArchiveOnly_nid_no_patch(path)) return std::nullopt;
    AppArchiveNode node{};
    if (!AppArchiveLookup_nid_no_patch(path, &node)) throw std::logic_error("fopen: " + path.string() + " left app0.zar while opening");
    if (parsed.exclusive) { errno = 17; return nullptr; }
    if (parsed.writes) { errno = 30; return nullptr; }
    if (node.Directory) {
#ifdef _WIN32
        return OpenDirectoryStream(path, true);
#else
        const int placeholder = ::open("/dev/null", O_RDONLY | O_CLOEXEC);
        if (placeholder < 0) {
            errno = GuestErrnoFromHost_nid_no_patch(errno);
            return nullptr;
        }
        std::FILE* directory = ::fdopen(placeholder, "r");
        if (!directory) {
            const int error = GuestErrnoFromHost_nid_no_patch(errno);
            ::close(placeholder);
            errno = error;
            return nullptr;
        }
        std::unique_ptr<std::FILE, int (*)(std::FILE*)> handle(directory, std::fclose);
        auto preallocatedGate = std::make_shared<FileStreamGate>();
        auto stream = std::make_unique<FileStream>(handle.get(), true, FileStream::Registration::Deferred);
        stream->MarkArchivedDirectory();
        stream->Register_nid_no_patch(std::move(preallocatedGate));
        handle.release();
        return stream.release();
#endif
    }
    const int descriptor = AppArchiveMaterialize_nid_no_patch(node, 0, node.Size);
#ifdef _WIN32
    std::FILE* native = ::_fdopen(descriptor, "rb");
#else
    std::FILE* native = ::fdopen(descriptor, "r");
#endif
    if (!native) {
        const int error = errno;
#ifdef _WIN32
        ::_close(descriptor);
#else
        ::close(descriptor);
#endif
        errno = error;
        return nullptr;
    }
    std::unique_ptr<std::FILE, int (*)(std::FILE*)> handle(native, std::fclose);
#ifdef _WIN32
    const int attached = ::_fileno(native);
#else
    const int attached = ::fileno(native);
#endif
    AppArchiveAttachMaterialized_nid_no_patch(attached, node);
    auto stream = std::make_unique<FileStream>(handle.get(), true);
    handle.release();
    return stream.release();
}

FileStream* APS5_VABI fopen_nid_no_patch(const char* filename, const char* mode) {
    if (!mode) GuestFault_nid_no_patch("fopen_nid_postfix");
    [[maybe_unused]] const int callerErrno = errno;
    char first = 0;
    const bool readable = GuestCopyIn_nid_no_patch(&first, mode, sizeof(first));
    errno = callerErrno;
    if (!readable) GuestFault_nid_no_patch("fopen_nid_postfix");
    std::string modeText;
    if (const int error = CopyGuestMode_nid_no_patch(mode, modeText)) { errno = error; return nullptr; }
    const auto parsed = ParseFileMode(modeText);
    if (!parsed) {
        errno = EINVAL;
        return nullptr;
    }
    if (!filename) return nullptr;
    std::string guestName;
    if (const int error = CopyGuestPath_nid_no_patch(filename, guestName)) {
        errno = error;
        return nullptr;
    }
    filename = guestName.c_str();
    if (IsRandomDevicePath(filename)) {
        if (parsed->writes) throw std::runtime_error(std::string("fopen_nid_postfix") + ": writing to " + filename + " is not implemented");
        std::unique_ptr<std::FILE, int (*)(std::FILE*)> device(OpenNullDevice(), std::fclose);
        if (!device) return nullptr;
        auto preallocatedGate = std::make_shared<FileStreamGate>();
        auto stream = std::make_unique<FileStream>(device.get(), true, FileStream::Registration::Deferred);
        stream->MarkRandomDevice();
        stream->Register_nid_no_patch(std::move(preallocatedGate));
        device.release();
        return stream.release();
    }
    std::filesystem::path fpath;
    const bool nullDevice = IsNullDevicePath(filename);
    if (nullDevice) fpath = NullDevicePath;
    else if (const int error = *filename ? ResolvePathError_nid_no_patch(filename, fpath, false, true) : 2) { errno = error; return nullptr; }
    if (const int failure = nullDevice ? 0 : StreamMountError(fpath, *parsed)) { errno = failure; return nullptr; }
    if (const auto archived = OpenArchivedStream(fpath, *parsed)) return *archived;
    if (parsed->native.front() != 'r' && !nullDevice)
        if (const int error = AppArchiveCreateError_nid_no_patch(fpath)) { errno = error; return nullptr; }
    std::unique_ptr<std::FILE, int (*)(std::FILE*)> handle(OpenNative(fpath, parsed->native), std::fclose);
    if (!handle) {
        const int hostError = errno;
#ifdef _WIN32
        std::error_code status;
        if (!parsed->writes && GuestErrnoFromHost_nid_no_patch(hostError) == 13 && std::filesystem::is_directory(fpath, status)) {
            FileStream* directory = OpenDirectoryStream(fpath);
            if (directory) errno = callerErrno;
            return directory;
        }
#endif
        errno = OpenFailure(fpath, parsed->writes, hostError);
        if (errno == 2) errno = NotFoundError_nid_no_patch(fpath);
        return nullptr;
    }
    // APS5_LOG_OUT("success: \"%s\"", abs_path.c_str());
    if (parsed->append) static_cast<void>(std::fseek(handle.get(), 0, SEEK_END));
    if (!nullDevice && !parsed->writes) RememberStreamMount(handle.get(), fpath);
    if (parsed->writes && !nullDevice) RecordWrittenPath_nid_no_patch(fpath);
    auto preallocatedGate = std::make_shared<FileStreamGate>();
    auto stream = std::make_unique<FileStream>(handle.get(), true, FileStream::Registration::Deferred);
    stream->Register_nid_no_patch(std::move(preallocatedGate));
    handle.release();
    return stream.release();
}


FileStream* APS5_VABI fopen_nid_postfix(const char* filename, const char* mode) {
    return fopen_nid_no_patch(filename, mode);
}

int APS5_VABI fopen_s_nid_no_patch(FileStream** result, const char* filename, const char* mode) {
    constexpr int GuestEinval = 22;
    FileStream* nullStream = nullptr;
    const int savedErrno = errno;
    const bool probed = result && GuestCopyOut_nid_no_patch(result, &nullStream, sizeof(nullStream));
    errno = savedErrno;
    if (!probed) {
        SonyInvokeConstraintHandler("fopen_s: bad FILE ** argument", nullptr, GuestEinval);
        return GuestEinval;
    }
    if (!filename || !mode) {
        SonyInvokeConstraintHandler("fopen_s: bad argument", nullptr, GuestEinval);
        return GuestEinval;
    }
    FileStream* stream = fopen_nid_postfix(filename, mode);
    if (!stream) {
        return errno;
    }
    const int openErrno = errno;
    if (!GuestCopyOut_nid_no_patch(result, &stream, sizeof(stream))) {
        fclose_nid_postfix(stream);
        errno = openErrno;
        SonyInvokeConstraintHandler("fopen_s: bad FILE ** argument", nullptr, GuestEinval);
        return GuestEinval;
    }
    errno = openErrno;
    return 0;
}


int APS5_VABI fopen_s_nid_postfix(FileStream** result, const char* filename, const char* mode) {
    return fopen_s_nid_no_patch(result, filename, mode);
}

int APS5_VABI freopen_s_nid_postfix(FileStream** result, const char* filename, const char* mode, FileStream* stream) {
    constexpr int GuestEinval = 22;
    FileStream* nullStream = nullptr;
    const int savedErrno = errno;
    const bool probed = result && GuestCopyOut_nid_no_patch(result, &nullStream, sizeof(nullStream));
    errno = savedErrno;
    if (!probed) {
        SonyInvokeConstraintHandler("fopen_s: bad FILE ** argument", nullptr, GuestEinval);
        return GuestEinval;
    }
    if (!mode || !stream) {
        SonyInvokeConstraintHandler("fopen_s: bad argument", nullptr, GuestEinval);
        return GuestEinval;
    }
    FileStream* reopened = freopen_nid_postfix(filename, mode, stream);
    if (!reopened) {
        return errno;
    }
    const int reopenErrno = errno;
    if (!GuestCopyOut_nid_no_patch(result, &reopened, sizeof(reopened))) {
        errno = reopenErrno;
        SonyInvokeConstraintHandler("fopen_s: bad FILE ** argument", nullptr, GuestEinval);
        return GuestEinval;
    }
    errno = reopenErrno;
    return 0;
}

}

extern "C" std::recursive_mutex& FileStreamRegistryMutex_nid_no_patch() {
    static std::recursive_mutex mutex;
    return mutex;
}

extern "C" FileStream*& FileStreamRegistryHead_nid_no_patch() {
    static FileStream* head = nullptr;
    return head;
}

namespace {

std::uint64_t& NextRegistryIdRef_nid_no_patch() {
    static std::uint64_t next = 1;
    return next;
}

std::uint64_t& ReservedRegistryIdsRef_nid_no_patch() {
    static std::uint64_t reserved = 0;
    return reserved;
}

}

void RegisterFileStream_nid_no_patch(FileStream* stream, std::shared_ptr<FileStreamGate> preallocatedGate) {
    std::lock_guard<std::recursive_mutex> lock(FileStreamRegistryMutex_nid_no_patch());
    if (stream->_registered_nid_no_patch) return;
    std::shared_ptr<FileStreamGate> gate;
    std::FILE* const native = stream->RawHandle_nid_no_patch();
    for (FileStream* cur = FileStreamRegistryHead_nid_no_patch(); cur != nullptr && !gate; cur = cur->_nextStream_nid_no_patch) {
        if (cur == stream) continue;
        if (cur->_gate_nid_no_patch && cur->RawHandle_nid_no_patch() == native) gate = cur->_gate_nid_no_patch;
    }
    if (!gate) gate = preallocatedGate ? std::move(preallocatedGate) : std::make_shared<FileStreamGate>();
    auto& nextId = NextRegistryIdRef_nid_no_patch();
    if (nextId == 0 || ReservedRegistryIdsRef_nid_no_patch() > std::numeric_limits<std::uint64_t>::max() - nextId)
        throw std::runtime_error("FileStream: registry id overflow");
    stream->_gate_nid_no_patch = std::move(gate);
    stream->_registryId_nid_no_patch = nextId++;
    stream->_nextStream_nid_no_patch = FileStreamRegistryHead_nid_no_patch();
    FileStreamRegistryHead_nid_no_patch() = stream;
    stream->_registered_nid_no_patch = true;
    stream->_retired_nid_no_patch = false;
}

void UnlinkFileStream_nid_no_patch(FileStream* stream) {
    std::lock_guard<std::recursive_mutex> lock(FileStreamRegistryMutex_nid_no_patch());
    for (FileStream** link = &FileStreamRegistryHead_nid_no_patch(); *link != nullptr; link = &(*link)->_nextStream_nid_no_patch) {
        if (*link == stream) {
            *link = stream->_nextStream_nid_no_patch;
            stream->_nextStream_nid_no_patch = nullptr;
            stream->_registered_nid_no_patch = false;
            return;
        }
    }
}

std::shared_ptr<std::recursive_mutex> PinFileStreamIfValid_nid_no_patch(FileStream* stream, bool allowRetiredStatic) {
    if (!stream) return nullptr;
    std::lock_guard<std::recursive_mutex> lock(FileStreamRegistryMutex_nid_no_patch());
    for (FileStream* cur = FileStreamRegistryHead_nid_no_patch(); cur != nullptr; cur = cur->_nextStream_nid_no_patch) {
        if (cur == stream) {
            if (stream->_retired_nid_no_patch && (!allowRetiredStatic || stream->IsDynamic())) return nullptr;
            if (stream->_pinCount_nid_no_patch == std::numeric_limits<std::uint32_t>::max())
                throw std::runtime_error("FileStream: pin count overflow");
            ++stream->_pinCount_nid_no_patch;
            return stream->GatePtr_nid_no_patch();
        }
    }
    return nullptr;
}

void UnpinFileStream_nid_no_patch(FileStream* stream) {
    if (!stream) return;
    bool destroy = false;
    {
        std::lock_guard<std::recursive_mutex> lock(FileStreamRegistryMutex_nid_no_patch());
        if (stream->_pinCount_nid_no_patch > 0) --stream->_pinCount_nid_no_patch;
        if (stream->_pinCount_nid_no_patch == 0 && stream->_retired_nid_no_patch
            && !stream->_registered_nid_no_patch && stream->IsDynamic()) destroy = true;
    }
    if (destroy) delete stream;
}

extern "C" bool FileStreamIsClosed_nid_no_patch(FileStream* stream) {
    const FileStreamOperation_nid_no_patch operation(stream);
    return operation.Valid() && !operation.Open();
}

void RetireFileStream_nid_no_patch(FileStream* stream) {
    if (!stream) return;
    std::lock_guard<std::recursive_mutex> lock(FileStreamRegistryMutex_nid_no_patch());
    stream->_retired_nid_no_patch = true;
    if (stream->IsDynamic() && stream->_registered_nid_no_patch) UnlinkFileStream_nid_no_patch(stream);
}

std::optional<std::uint64_t> ReserveFileStreamReopen_nid_no_patch(FileStream* stream) {
    std::lock_guard<std::recursive_mutex> lock(FileStreamRegistryMutex_nid_no_patch());
    if (!stream->_registered_nid_no_patch || (stream->_retired_nid_no_patch && stream->IsDynamic())) return std::nullopt;
    if (!stream->_retired_nid_no_patch) return 0;
    const auto nextId = NextRegistryIdRef_nid_no_patch();
    auto& reserved = ReservedRegistryIdsRef_nid_no_patch();
    if (nextId == 0 || reserved >= std::numeric_limits<std::uint64_t>::max() - nextId + 1)
        throw std::runtime_error("FileStream: registry id overflow");
    ++reserved;
    return 1;
}

void PublishFileStreamReopen_nid_no_patch(FileStream* stream, std::uint64_t reservation) {
    if (reservation == 0) return;
    std::lock_guard<std::recursive_mutex> lock(FileStreamRegistryMutex_nid_no_patch());
    --ReservedRegistryIdsRef_nid_no_patch();
    stream->_registryId_nid_no_patch = NextRegistryIdRef_nid_no_patch()++;
    stream->_retired_nid_no_patch = false;
}

void CancelFileStreamReopenReservation_nid_no_patch(std::uint64_t reservation) {
    if (reservation == 0) return;
    std::lock_guard<std::recursive_mutex> lock(FileStreamRegistryMutex_nid_no_patch());
    --ReservedRegistryIdsRef_nid_no_patch();
}

bool IsFileStreamInSnapshot_nid_no_patch(FileStream* stream, std::uint64_t snapshot) {
    std::lock_guard<std::recursive_mutex> lock(FileStreamRegistryMutex_nid_no_patch());
    return stream->_registered_nid_no_patch && !stream->_retired_nid_no_patch
        && stream->_registryId_nid_no_patch <= snapshot;
}

std::pair<FileStream*, std::shared_ptr<std::recursive_mutex>>
PinNextFileStream_nid_no_patch(std::uint64_t& cursor) {
    std::lock_guard<std::recursive_mutex> lock(FileStreamRegistryMutex_nid_no_patch());
    FileStream* best = nullptr;
    for (FileStream* cur = FileStreamRegistryHead_nid_no_patch(); cur != nullptr; cur = cur->_nextStream_nid_no_patch) {
        if (cur->_retired_nid_no_patch) continue;
        if (cur->_registryId_nid_no_patch > cursor) continue;
        if (!best || cur->_registryId_nid_no_patch > best->_registryId_nid_no_patch) best = cur;
    }
    if (!best) return {nullptr, nullptr};
    if (best->_pinCount_nid_no_patch == std::numeric_limits<std::uint32_t>::max())
        throw std::runtime_error("FileStream: pin count overflow");
    ++best->_pinCount_nid_no_patch;
    cursor = best->_registryId_nid_no_patch > 0 ? best->_registryId_nid_no_patch - 1 : 0;
    return {best, best->GatePtr_nid_no_patch()};
}

void DetachFileStreamAliasesForNative_nid_no_patch(FileStream* source, std::FILE* native) {
    std::lock_guard<std::recursive_mutex> lock(FileStreamRegistryMutex_nid_no_patch());
    for (FileStream* cur = FileStreamRegistryHead_nid_no_patch(); cur != nullptr; cur = cur->_nextStream_nid_no_patch) {
        if (cur == source) continue;
        if (cur->RawHandle_nid_no_patch() == native) cur->Detach();
    }
}

#ifdef _WIN32
void ReleaseFileStreamAliasPushbackBuffers_nid_no_patch(FileStream* source, std::FILE* native) {
    std::lock_guard<std::recursive_mutex> lock(FileStreamRegistryMutex_nid_no_patch());
    for (FileStream* cur = FileStreamRegistryHead_nid_no_patch(); cur != nullptr; cur = cur->_nextStream_nid_no_patch) {
        if (cur == source || cur->RawHandle_nid_no_patch() != native) continue;
        ::_lock_file(native);
        cur->ReleasePushbackBuffer(native);
        ::_unlock_file(native);
    }
}
#endif

std::uint64_t FileStreamRegistrySnapshot_nid_no_patch() {
    std::lock_guard<std::recursive_mutex> lock(FileStreamRegistryMutex_nid_no_patch());
    const auto nextId = NextRegistryIdRef_nid_no_patch();
    return nextId > 0 ? nextId - 1 : std::numeric_limits<std::uint64_t>::max();
}

void SynchronizeFileStreamAliases_nid_no_patch(FileStream* source, std::FILE* members, std::uint64_t snapshot) {
    std::lock_guard<std::recursive_mutex> lock(FileStreamRegistryMutex_nid_no_patch());
    source->ClearPushbackFor(members);
    if (!members) return;
    for (FileStream* cur = FileStreamRegistryHead_nid_no_patch(); cur != nullptr; cur = cur->_nextStream_nid_no_patch) {
        if (cur == source || cur->_retired_nid_no_patch || cur->_registryId_nid_no_patch > snapshot
            || cur->_gate_nid_no_patch != source->_gate_nid_no_patch || cur->RawHandle_nid_no_patch() != members) continue;
        cur->StoreHandleAtomic_nid_no_patch(source->RawHandle_nid_no_patch());
        cur->_guest = source->_guest;
        cur->guestError = source->guestError;
        cur->randomDevice = source->randomDevice;
        cur->_orientation.store(source->_orientation.load(std::memory_order_relaxed), std::memory_order_relaxed);
        cur->directory = source->directory;
        cur->archivedDirectory = source->archivedDirectory;
        cur->lowSurrogate = source->lowSurrogate;
        cur->pushedBack = source->pushedBack;
        cur->seekableCache = source->seekableCache;
    }
}

extern "C" {

int APS5_VABI fclose_nid_no_patch(FileStream* stream) {
    if (!stream) { errno = 9; return -1; }
    auto lease = AcquireFileStreamLease_nid_no_patch(stream);
    if (!lease.Valid()) { errno = 9; return -1; }
    int result;
    {
        std::lock_guard<std::recursive_mutex> gateLock(*lease.Gate());
        const FileStreamOperation_nid_no_patch operation(stream);
        if (!operation.Open()) {
            errno = 9;
            result = -1;
        } else {
            const int previousError = errno;
            errno = 0;
            result = stream->CloseNativeUnderGate_nid_no_patch();
            const int nativeError = errno;
            errno = result != 0 && nativeError != 0 ? GuestErrnoFromHost_nid_no_patch(nativeError) : previousError;
        }
        RetireFileStream_nid_no_patch(stream);
    }
    return result;
}


int APS5_VABI fclose_nid_postfix(FileStream* stream) {
    return fclose_nid_no_patch(stream);
}

void APS5_VABI fcloseall_nid_postfix() {
    const std::uint64_t snapshot = FileStreamRegistrySnapshot_nid_no_patch();
    std::FILE* const originalStdout = stdout;
    std::FILE* const originalStderr = stderr;
    std::uint64_t preservationCursor = snapshot;
    for (;;) {
        auto [selected, gate] = PinNextFileStream_nid_no_patch(preservationCursor);
        if (!selected) break;
        FileStreamLease_nid_no_patch lease(selected, gate);
        std::lock_guard<std::recursive_mutex> gateLock(*gate);
        if (IsFileStreamInSnapshot_nid_no_patch(selected, snapshot)) {
            std::FILE* const native = selected->RawHandle_nid_no_patch();
            const int error = errno;
            if (native == originalStdout && KeepHostStandardOutput_nid_no_patch() < 0) errno = error;
            if (native == originalStderr && KeepHostStandardError_nid_no_patch() < 0) errno = error;
        }
        if (preservationCursor == 0) break;
    }
    std::uint64_t cursor = snapshot;
    for (;;) {
        auto [selected, gate] = PinNextFileStream_nid_no_patch(cursor);
        if (!selected) break;
        FileStreamLease_nid_no_patch lease(selected, gate);
        {
            std::lock_guard<std::recursive_mutex> gateLock(*gate);
            if (IsFileStreamInSnapshot_nid_no_patch(selected, snapshot)) {
                if (selected->IsOpen()) static_cast<void>(selected->CloseNativeUnderGate_nid_no_patch());
                RetireFileStream_nid_no_patch(selected);
            }
        }
        if (cursor == 0) break;
    }
}

void* APS5_VABI _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE5closeEv_nid_postfix(void* self) {
    struct Virtuals {
        const void* beforeSetBuffer[3];
        void* (APS5_VABI *setBuffer)(void*, char*, std::int64_t);
        const void* beforeSync[2];
        int (APS5_VABI *sync)(void*);
    };
    struct FileBuffer {
        const Virtuals* vtable;
        std::byte bufferState[0x70];
        FileStream* file;
    };
    static_assert(offsetof(Virtuals, setBuffer) == 0x18 && offsetof(Virtuals, sync) == 0x30);
    static_assert(offsetof(FileBuffer, file) == 0x78);

    auto* const buffer = static_cast<FileBuffer*>(self);
    FileBuffer state{};
    if (!GuestCopyIn_nid_no_patch(&state, buffer, sizeof(state)))
        throw std::invalid_argument("libc++ filebuf: unreadable buffer");
    if (state.file == nullptr)
        return nullptr;

    {
        const GuestArena::HostWrite access(&buffer->file, sizeof(buffer->file));
        if (!access.Open() || !GuestWritable_nid_no_patch(&buffer->file, sizeof(buffer->file)))
            throw std::invalid_argument("libc++ filebuf: unwritable file field");
    }

    const auto readVirtuals = [](const Virtuals* vtable) {
        Virtuals methods{};
        if (!GuestCopyIn_nid_no_patch(&methods, vtable, sizeof(methods)))
            throw std::invalid_argument("libc++ filebuf: unreadable virtual table");
        return methods;
    };
    const auto methods = readVirtuals(state.vtable);
    if (!GuestExecutableAddress_nid_no_patch(reinterpret_cast<std::uintptr_t>(methods.sync)))
        throw std::invalid_argument("libc++ filebuf: invalid sync method");
    if (!GuestExecutableAddress_nid_no_patch(reinterpret_cast<std::uintptr_t>(methods.setBuffer)))
        throw std::invalid_argument("libc++ filebuf: invalid setbuf method");

    const auto closeFile = [&] {
        {
            const GuestArena::HostWrite access(&buffer->file, sizeof(buffer->file));
            if (!access.Open() || !GuestWritable_nid_no_patch(&buffer->file, sizeof(buffer->file)))
                throw std::invalid_argument("libc++ filebuf: unwritable file field");
            FileStream* current = nullptr;
            if (!GuestCopyIn_nid_no_patch(&current, &buffer->file, sizeof(current)) || current != state.file)
                throw std::invalid_argument("libc++ filebuf: file changed during synchronization");
            FileStream* const empty = nullptr;
            std::memcpy(&buffer->file, &empty, sizeof(empty));
        }
        try {
            return fclose_nid_postfix(state.file);
        } catch (...) {
            const FileStreamOperation_nid_no_patch operation(state.file);
            if (operation.Open()) {
                const GuestArena::HostWrite access(&buffer->file, sizeof(buffer->file));
                FileStream* current = nullptr;
                if (access.Open() && GuestCopyIn_nid_no_patch(&current, &buffer->file, sizeof(current)) && current == nullptr)
                    std::memcpy(&buffer->file, &state.file, sizeof(state.file));
            }
            throw;
        }
    };

    int syncResult;
    try {
        syncResult = methods.sync(self);
    } catch (...) {
        try {
            closeFile();
        } catch (...) {
        }
        throw;
    }
    const int closeResult = closeFile();

    const Virtuals* vtable = nullptr;
    if (!GuestCopyIn_nid_no_patch(&vtable, &buffer->vtable, sizeof(vtable)))
        throw std::invalid_argument("libc++ filebuf: unreadable virtual table pointer");
    const auto setBuffer = readVirtuals(vtable).setBuffer;
    if (!GuestExecutableAddress_nid_no_patch(reinterpret_cast<std::uintptr_t>(setBuffer)))
        throw std::invalid_argument("libc++ filebuf: invalid setbuf method");
    setBuffer(self, nullptr, 0);
    return syncResult == 0 && closeResult == 0 ? self : nullptr;
}

FileStream* APS5_VABI _ZSt7_FiopenPKcNSt5_IosbIiE9_OpenmodeEi_nid_postfix(const char* filename, int mode, int protection) {
    static_cast<void>(protection);
    constexpr int In = 0x01, Out = 0x02, Ate = 0x04, App = 0x08, Trunc = 0x10, Nocreate = 0x20, Noreplace = 0x40,
        Binary = 0x80;
    constexpr std::pair<int, const char*> modes[] = {
        {In, "r"}, {Out, "w"}, {Out | Trunc, "w"}, {Out | App, "a"},
        {In | Binary, "rb"}, {Out | Binary, "wb"}, {Out | Trunc | Binary, "wb"}, {Out | App | Binary, "ab"},
        {In | Out, "r+"}, {In | Out | Trunc, "w+"}, {In | Out | App, "a+"},
        {In | Out | Binary, "r+b"}, {In | Out | Trunc | Binary, "w+b"}, {In | Out | App | Binary, "a+b"},
        {Out | Noreplace, "wx"}, {Out | Trunc | Noreplace, "wx"}, {In | Out | Trunc | Noreplace, "w+x"},
        {Out | Binary | Noreplace, "wbx"}, {Out | Trunc | Binary | Noreplace, "wbx"},
        {In | Out | Trunc | Binary | Noreplace, "w+bx"}};
    const int open = (mode & (In | Out | App | Trunc | Binary)) | ((mode & Nocreate) ? In : 0) | ((mode & App) ? Out : 0) |
        (((mode & Noreplace) && (mode & (Out | App))) ? Noreplace : 0);
    const char* openMode = nullptr;
    for (const auto& [flags, text] : modes) if (flags == open) openMode = text;
    if (!openMode) return nullptr;
    auto* stream = fopen_nid_postfix(filename, openMode);
    if (!stream || !(mode & Ate) || fseek_nid_postfix(stream, 0, SEEK_END) == 0) return stream;
    fclose_nid_postfix(stream);

    return nullptr;
}

void* APS5_VABI _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE4openEPKcj_nid_postfix(
    void* self, const char* filename, std::uint32_t mode) {
    struct FileBuffer {
        std::byte prefix[0x78];
        FileStream* file;
        std::byte bufferState[0x108];
        std::uint32_t mode;
    };
    static_assert(offsetof(FileBuffer, file) == 0x78 && offsetof(FileBuffer, mode) == 0x188);

    auto* const state = static_cast<FileBuffer*>(self);
    FileStream* current = nullptr;
    if (state == nullptr || !GuestCopyIn_nid_no_patch(&current, &state->file, sizeof(current)))
        throw std::invalid_argument("libc++ filebuf: unreadable file field");
    if (current != nullptr)
        return nullptr;

    constexpr std::uint32_t App = 0x01, Ate = 0x02, Binary = 0x04, In = 0x08, Out = 0x10,
        Trunc = 0x20, Noreplace = 0x40;
    constexpr std::pair<std::uint32_t, const char*> modes[]{
        {App, "a"}, {App | Binary, "ab"}, {In, "r"}, {In | App, "a+"},
        {In | Binary, "rb"}, {In | App | Binary, "a+b"},
        {Out, "w"}, {Out | App, "a"}, {Out | Binary, "wb"}, {Out | App | Binary, "ab"},
        {In | Out, "r+"}, {In | Out | App, "a+"},
        {In | Out | Binary, "r+b"}, {In | Out | App | Binary, "a+b"},
        {Out | Trunc, "w"}, {Out | Trunc | Binary, "wb"},
        {In | Out | Trunc, "w+"}, {In | Out | Trunc | Binary, "w+b"},
        {Out | Noreplace, "wx"}, {Out | Noreplace | Binary, "wbx"},
        {Out | Trunc | Noreplace, "wx"}, {Out | Trunc | Noreplace | Binary, "wbx"},
        {In | Out | Trunc | Noreplace, "w+x"}, {In | Out | Trunc | Noreplace | Binary, "w+bx"},
    };
    const char* openMode = nullptr;
    for (const auto& [flags, name] : modes) {
        if (flags == (mode & ~Ate)) {
            openMode = name;
            break;
        }
    }
    if (openMode == nullptr)
        return nullptr;

    const GuestArena::HostWrite fileAccess(&state->file, sizeof(state->file));
    const GuestArena::HostWrite modeAccess(&state->mode, sizeof(state->mode));
    if (!fileAccess.Open() || !modeAccess.Open() ||
        !GuestWritable_nid_no_patch(&state->file, sizeof(state->file)) ||
        !GuestWritable_nid_no_patch(&state->mode, sizeof(state->mode)))
        throw std::invalid_argument("libc++ filebuf: unwritable open state");

    std::unique_ptr<FileStream, decltype(&fclose_nid_postfix)> file{
        fopen_nid_postfix(filename, openMode), &fclose_nid_postfix,
    };
    if (!file)
        return nullptr;

    std::memcpy(&state->mode, &mode, sizeof(mode));
    if ((mode & Ate) != 0 && fseek_nid_postfix(file.get(), 0, SEEK_END) != 0)
        return nullptr;

    auto* const opened = file.get();
    std::memcpy(&state->file, &opened, sizeof(opened));
    file.release();
    return self;
}

FileStream* APS5_VABI _ZNSt8__sce_v27_FiopenEPKcii_nid_postfix(const char* filename, int mode, int protection) {
    constexpr int Out = 0x02, App = 0x08, Binary = 0x20, Nocreate = 0x40, Noreplace = 0x80;
    constexpr int Common = Binary - 1;
    if ((mode & ~(Common | Binary | Nocreate | Noreplace)) != 0 ||
        ((mode & Noreplace) != 0 && (mode & (Out | App)) == 0)) return nullptr;
    const int legacyMode = (mode & Common) | ((mode & Binary) != 0 ? 0x80 : 0) |
        ((mode & Nocreate) != 0 ? 0x20 : 0) | ((mode & Noreplace) != 0 ? 0x40 : 0);
    return _ZSt7_FiopenPKcNSt5_IosbIiE9_OpenmodeEi_nid_postfix(filename, legacyMode, protection);
}

#ifdef _WIN32
extern "C++" {
template <typename TTransfer>
static std::size_t TransferStream(FileStream* stream, std::FILE* native, std::size_t bytes, TTransfer transfer) {
    constexpr long UcrtError = 0x0010;
    const NativeStreamLock lock(native);
    const bool hadError = std::ferror(native) != 0;
    std::size_t done = 0;
    bool refused = false;
    GuestArena::RetryWhileReplaced([&] {
        if (refused && !hadError) std::atomic_ref<long>(reinterpret_cast<UcrtStreamState*>(native)->flags).fetch_and(~UcrtError);
        _doserrno = 0;
        done += transfer(done);
        refused = done < bytes && GuestArena::HostRefusedBuffer(_doserrno) && stream->IsRegularFile();
        return refused;
    });
    return done;
}
}

static std::size_t ReadInParts(char* buffer, std::size_t bytes, std::size_t largest, std::FILE* native) {
    std::size_t done = 0;
    while (done < bytes) {
        const auto part = std::min(bytes - done, largest);
        const auto taken = std::fread(buffer + done, 1, part, native);
        done += taken;
        if (taken < part) break;
    }
    return done;
}
#endif

static std::size_t ReadThroughHostBuffer(char* buffer, std::size_t bytes, FileStream* stream, std::FILE* native, int previousError, char* scratch, std::size_t scratchBytes) {
    std::size_t total = 0;
    while (total < bytes) {
        std::size_t chunk = std::min(scratchBytes, bytes - total);
#ifdef _WIN32
        chunk = std::min(chunk, stream->LargestRead(bytes));
#endif
        if (chunk == 0) break;
        const auto got = std::fread(scratch, 1, chunk, native);
        if (got != 0) {
            bool copied = false;
#ifdef _WIN32
            GuestArena::RetryWhileReplaced([&] {
                copied = GuestCopyOut_nid_no_patch(buffer + total, scratch, got);
                return !copied;
            });
#else
            copied = GuestCopyOut_nid_no_patch(buffer + total, scratch, got);
#endif
            if (!copied) {
                errno = previousError;
                GuestFault_nid_no_patch("fread_nid_postfix");
            }
            total += got;
        }
        if (got < chunk) break;
    }
    return total;
}

#ifdef _WIN32
static std::optional<std::int64_t> RegularFileSize(std::FILE* native);

static bool ResolveReadTrapsForHostTransfer(const void* pointer, std::size_t bytes) {
    constexpr std::uintptr_t PageBytes = 0x1000;
    const auto start = reinterpret_cast<std::uintptr_t>(pointer);
    const auto last = start + bytes;
    bool resolved = false;
    for (auto page = start & ~(PageBytes - 1); page < last; page += PageBytes) {
        if (GuestReadable_nid_no_patch(reinterpret_cast<const void*>(page), 1)) continue;
        if (!GuestWriteWatch::GuestWriteWatchHandleFault_nid_postfix(page, false) &&
            !GuestArena::GuestArenaHandleRead_nid_postfix(page)) return false;
        if (!GuestReadable_nid_no_patch(reinterpret_cast<const void*>(page), 1)) return false;
        resolved = true;
    }
    return resolved;
}

extern "C" bool ReadableForHostTransfer_nid_no_patch(const void* pointer, std::size_t bytes) {
    const int savedErrno = errno;
    auto replacements = GuestArena::GuestArenaReplacements_nid_no_patch();
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(pointer, bytes);
    for (;;) {
        if (GuestReadable_nid_no_patch(pointer, bytes)) { errno = savedErrno; return true; }
        if (ResolveReadTrapsForHostTransfer(pointer, bytes) && GuestReadable_nid_no_patch(pointer, bytes)) {
            errno = savedErrno;
            return true;
        }
        if (!GuestArena::GuestArenaReplacedSince_nid_no_patch(replacements)) { errno = savedErrno; return false; }
        replacements = GuestArena::GuestArenaReplacements_nid_no_patch();
        GuestArena::GuestArenaPrepareHostRead_nid_no_patch(pointer, bytes);
    }
}

static bool WritableForHostTransfer(void* pointer, std::size_t bytes) {
    const int savedErrno = errno;
    for (;;) {
        const auto replacements = GuestArena::GuestArenaReplacements_nid_no_patch();
        if (GuestWritable_nid_no_patch(pointer, bytes)) { errno = savedErrno; return true; }
        if (!GuestArena::GuestArenaReplacedSince_nid_no_patch(replacements)) { errno = savedErrno; return false; }
    }
}

static std::optional<bool> TextModeStream(std::FILE* native) {
    const int savedErrno = errno;
    const int descriptor = ::_fileno(native);
    if (descriptor < 0) { errno = EBADF; return std::nullopt; }
    errno = 0;
    const int duplicate = ::_dup(descriptor);
    const int duplicateError = errno;
    if (duplicate < 0) { errno = duplicateError != 0 ? GuestErrnoFromHost_nid_no_patch(duplicateError) : EIO; return std::nullopt; }
    errno = 0;
    const int previous = ::_setmode(duplicate, _O_BINARY);
    const int modeError = errno;
    ::_close(duplicate);
    if (previous == -1) { errno = modeError != 0 ? GuestErrnoFromHost_nid_no_patch(modeError) : EIO; return std::nullopt; }
    errno = savedErrno;
    return previous == _O_TEXT;
}

static std::optional<std::size_t> TextModeDeliverable(std::FILE* native, std::size_t request) {
    const int savedErrno = errno;
    NativeStreamLock lock(native);
    auto* const state = reinterpret_cast<UcrtStreamState*>(native);
    const long flags = std::atomic_ref<long>(state->flags).load();
    if ((flags & 0x0002) != 0) { errno = EIO; return std::nullopt; }
    std::size_t produced = 0;
    if (state->count > 0) produced = std::min(request, static_cast<std::size_t>(state->count));
    if (produced >= request || (flags & 0x0008) != 0) { errno = savedErrno; return produced; }
    const int descriptor = ::_fileno(native);
    if (descriptor < 0) { errno = EBADF; return std::nullopt; }
    const auto handle = reinterpret_cast<HANDLE>(::_get_osfhandle(descriptor));
    if (handle == INVALID_HANDLE_VALUE) { errno = EBADF; return std::nullopt; }
    LARGE_INTEGER zero{};
    LARGE_INTEGER position{};
    if (!::SetFilePointerEx(handle, zero, &position, FILE_CURRENT)) { errno = EIO; return std::nullopt; }
    const auto scan = ::ReOpenFile(handle, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, FILE_FLAG_SEQUENTIAL_SCAN);
    if (scan == INVALID_HANDLE_VALUE) { errno = WindowsOpenError_nid_no_patch(::GetLastError()); return std::nullopt; }
    if (!::SetFilePointerEx(scan, position, nullptr, FILE_BEGIN)) {
        ::CloseHandle(scan);
        errno = EIO;
        return std::nullopt;
    }
    unsigned char raw[4096];
    bool ok = true;
    bool stopped = false;
    bool pendingCR = false;
    while (produced < request && !stopped) {
        DWORD got = 0;
        if (!::ReadFile(scan, raw, sizeof(raw), &got, nullptr)) { ok = false; break; }
        if (got == 0) break;
        for (DWORD index = 0; index < got && produced < request; ++index) {
            const unsigned char byte = raw[index];
            if (pendingCR) {
                pendingCR = false;
                if (byte == '\n') { ++produced; continue; }
                ++produced;
                if (produced >= request) break;
            }
            if (byte == '\r') pendingCR = true;
            else if (byte == 0x1A) { stopped = true; break; }
            else ++produced;
        }
    }
    ::CloseHandle(scan);
    if (!ok) { errno = EIO; return std::nullopt; }
    if (pendingCR && produced < request) ++produced;
    errno = savedErrno;
    return produced;
}

static std::size_t BufferedInputBytes(std::FILE* native) {
    const int savedErrno = errno;
    NativeStreamLock lock(native);
    auto* const state = reinterpret_cast<UcrtStreamState*>(native);
    const long flags = std::atomic_ref<long>(state->flags).load();
    const auto count = (flags & 0x0002) == 0 && state->count > 0 ? static_cast<std::size_t>(state->count) : std::size_t{0};
    errno = savedErrno;
    return count;
}

enum class StreamEndState { More, End, Unknown };

static StreamEndState EndOfStreamState(FileStream* stream, std::FILE* native, bool textMode) {
    const int savedErrno = errno;
    StreamEndState result = StreamEndState::Unknown;
    if (textMode) {
        const auto available = TextModeDeliverable(native, 1);
        if (available) {
            result = *available == 0 ? StreamEndState::End : StreamEndState::More;
        } else if (errno == 0) {
            errno = EIO;
        }
    } else {
        const auto fileSize = RegularFileSize(native);
        const auto position = stream->TellSeekable();
        if (fileSize && position >= 0) {
            const auto buffered = BufferedInputBytes(native);
            const auto bufferedEnd = position + static_cast<std::int64_t>(buffered);
            const auto fromDisk = *fileSize > bufferedEnd ? *fileSize - bufferedEnd : std::int64_t{0};
            result = buffered + static_cast<std::size_t>(fromDisk) == 0 ? StreamEndState::End : StreamEndState::More;
        } else {
            errno = EIO;
        }
    }
    if (result != StreamEndState::Unknown) errno = savedErrno;
    return result;
}

static void MarkEndOfFile(std::FILE* native) {
    const int savedErrno = errno;
    NativeStreamLock lock(native);
    auto* const state = reinterpret_cast<UcrtStreamState*>(native);
    std::atomic_ref<long>(state->flags).fetch_or(0x0008);
    errno = savedErrno;
}
#endif

size_t APS5_VABI fread_nid_no_patch(void* buffer, size_t size, size_t count, FileStream* stream) {
    if (size == 0 || count == 0) return 0;
    if (count > std::numeric_limits<std::size_t>::max() / size) { errno = EINVAL; return 0; }
    if (!stream) GuestFault_nid_no_patch("fread_nid_postfix");
    const FileStreamOperation_nid_no_patch operation(stream);
    if (!operation.Open()) { errno = 9; return 0; }
    auto* handle = GetStreamHandle(stream);
    stream->Orientation(-1);
    if (!buffer) GuestFault_nid_no_patch("fread_nid_postfix");
    const auto bytes = size * count;
    if (bytes > std::numeric_limits<std::uintptr_t>::max() - reinterpret_cast<std::uintptr_t>(buffer)) throw std::overflow_error("fread: buffer address overflow");
#ifdef _WIN32
    const bool wholeWritable = WritableForHostTransfer(buffer, bytes);
#else
    const bool wholeWritable = true;
#endif
    if (stream->IsRandomDevice()) {
        const GuestArena::HostWrite destination(buffer, bytes);
#ifdef _WIN32
        if (!destination.Open() || !WritableForHostTransfer(buffer, bytes)) GuestFault_nid_no_patch("fread_nid_postfix");
#else
        if (!destination.Open()) GuestFault_nid_no_patch("fread_nid_postfix");
#endif
        HostEntropy_nid_no_patch(buffer, bytes);
        stream->SyncStatus();
        return count;
    }
    const int previousError = errno;
    std::size_t deliverable = bytes;
#ifdef _WIN32
    bool textModeStream = false;
    int postReadError = 0;
    if (!wholeWritable && !WritableForHostTransfer(buffer, 1)) {
        errno = previousError;
        GuestFault_nid_no_patch("fread_nid_postfix");
    }
    if (!wholeWritable) {
        const auto fileSize = RegularFileSize(handle);
        if (!fileSize) {
            errno = previousError;
            GuestFault_nid_no_patch("fread_nid_postfix");
        }
        const auto textMode = TextModeStream(handle);
        if (!textMode) {
            return 0;
        }
        textModeStream = *textMode;
        if (textModeStream) {
            const auto available = TextModeDeliverable(handle, bytes);
            if (!available) {
                return 0;
            }
            deliverable = *available;
        } else {
            const auto position = stream->TellSeekable();
            if (position < 0) {
                errno = previousError;
                GuestFault_nid_no_patch("fread_nid_postfix");
            }
            const auto buffered = BufferedInputBytes(handle);
            const auto bufferedEnd = position + static_cast<std::int64_t>(buffered);
            const auto fromDisk = *fileSize > bufferedEnd ? *fileSize - bufferedEnd : std::int64_t{0};
            const auto remaining = buffered + static_cast<std::size_t>(fromDisk);
            deliverable = std::min(bytes, remaining);
        }
        if (deliverable != 0 && !WritableForHostTransfer(buffer, deliverable)) {
            errno = previousError;
            GuestFault_nid_no_patch("fread_nid_postfix");
        }
    }
#endif
    std::vector<char> scratch;
    const std::size_t fallbackLimit = deliverable == 0 ? 1 : deliverable;
    if (!wholeWritable) {
        try {
            scratch.resize(std::min<std::size_t>(fallbackLimit, 0x10000));
        } catch (const std::bad_alloc&) {
            errno = ENOMEM;
            return 0;
        }
    }
    std::optional<GuestArena::HostWrite> destination;
    if (wholeWritable) {
        destination.emplace(buffer, bytes);
        if (!destination->Open()) {
            errno = previousError;
            GuestFault_nid_no_patch("fread_nid_postfix");
        }
    }
    errno = 0;
    if (!stream->ReadyToRead()) { errno = errno != 0 ? GuestErrnoFromHost_nid_no_patch(errno) : previousError; return 0; }
    std::size_t result;
    if (wholeWritable) {
#ifdef _WIN32
        const auto largest = stream->LargestRead(bytes);
        result = TransferStream(stream, handle, bytes, [&](std::size_t done) {
            return ReadInParts(static_cast<char*>(buffer) + done, bytes - done, largest, handle);
        }) / size;
#else
        result = std::fread(buffer, size, count, handle);
#endif
    } else {
        const auto readBytes = ReadThroughHostBuffer(static_cast<char*>(buffer), fallbackLimit, stream, handle, previousError, scratch.data(), scratch.size());
        result = readBytes / size;
#ifdef _WIN32
        if (fallbackLimit < bytes && readBytes == fallbackLimit) {
            const int afterReadError = errno;
            const auto endState = EndOfStreamState(stream, handle, textModeStream);
            if (endState == StreamEndState::End) MarkEndOfFile(handle);
            else if (endState == StreamEndState::Unknown) postReadError = errno != 0 ? errno : EIO;
            errno = afterReadError;
        }
#endif
    }
#ifdef _WIN32
    if (postReadError != 0) {
        stream->SetError();
        stream->SyncStatus();
        errno = postReadError;
        stream->KeepDirectoryReadError(result < count);
        return result;
    }
#endif
    const int nativeError = errno;
    stream->SyncStatus();
    if (nativeError != 0) errno = GuestErrnoFromHost_nid_no_patch(nativeError);
    else errno = previousError;
    stream->KeepDirectoryReadError(result < count);
    return result;
}


size_t APS5_VABI fread_nid_postfix(void* buffer, size_t size, size_t count, FileStream* stream) {
    return fread_nid_no_patch(buffer, size, count, stream);
}

size_t APS5_VABI fwrite_nid_no_patch(const void* buffer, size_t size, size_t count, FileStream* stream) {
    if (size * count == 0) return 0;
    if (!stream) GuestFault_nid_no_patch("fwrite_nid_postfix");
    const FileStreamOperation_nid_no_patch operation(stream);
    if (!operation.Open()) { errno = 9; return 0; }
    auto* handle = GetStreamHandle(stream);
    stream->Orientation(-1);
    if (!buffer) GuestFault_nid_no_patch("fwrite_nid_postfix");
    if (count > std::numeric_limits<std::size_t>::max() / size) return 0;
    const auto bytes = size * count;
    if (bytes > std::numeric_limits<std::uintptr_t>::max() - reinterpret_cast<std::uintptr_t>(buffer)) throw std::overflow_error("fwrite: buffer address overflow");
#ifdef _WIN32
    if (!ReadableForHostTransfer_nid_no_patch(buffer, bytes)) GuestFault_nid_no_patch("fwrite_nid_postfix");
#else
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(buffer, bytes);
#endif
    if (!stream->SwitchToWriting()) return 0;
    const int previousError = errno;
    errno = 0;
#ifdef _WIN32
    const auto result = TransferStream(stream, handle, bytes, [&](std::size_t done) {
        return std::fwrite(static_cast<const char*>(buffer) + done, 1, bytes - done, handle);
    }) / size;
#else
    const auto result = std::fwrite(buffer, size, count, handle);
#endif
    const int nativeError = errno;
    if (result < count) stream->DropFailedUnbufferedWrite();
    stream->SyncStatus();
    errno = nativeError != 0 ? GuestErrnoFromHost_nid_no_patch(nativeError) : previousError;
    return result;
}


size_t APS5_VABI fwrite_nid_postfix(const void* buffer, size_t size, size_t count, FileStream* stream) {
    return fwrite_nid_no_patch(buffer, size, count, stream);
}

static bool WritingStream(std::FILE* native) {
#ifdef _WIN32
    constexpr long UcrtWriting = 0x0002;
    std::atomic_ref<long> state(reinterpret_cast<UcrtStreamState*>(native)->flags);
    return (state.load() & UcrtWriting) != 0;
#elif defined(__GLIBC__)
    return ::__fwriting(native) != 0;
#elif defined(__APPLE__)
    return (native->_flags & __SWR) != 0;
#else
    return true;
#endif
}

static std::optional<std::int64_t> RegularFileSize(std::FILE* native) {
#ifdef _WIN32
    struct _stat64 status;
    if (_fstat64(_fileno(native), &status) != 0 || (status.st_mode & _S_IFMT) != _S_IFREG) return std::nullopt;
#else
    struct stat status;
    if (::fstat(::fileno(native), &status) != 0 || !S_ISREG(status.st_mode)) return std::nullopt;
#endif
    if (status.st_size < 0) return std::nullopt;
    return status.st_size;
}

namespace {

class SeekLock {
    FileStream* stream;

public:
    explicit SeekLock(FileStream* value) : stream(value) { if (stream) flockfile_nid_postfix(stream); }
    ~SeekLock() { if (stream) funlockfile_nid_postfix(stream); }
    SeekLock(const SeekLock&) = delete;
    SeekLock& operator=(const SeekLock&) = delete;
};

}

static bool ResolveSeekTarget(FileStream* stream, std::int64_t& offset, int& origin) {
    std::int64_t base = 0;
    if (origin == SEEK_CUR) {
        base = ftello_nid_postfix(stream);
        if (base == -1) return false;
        if (base < 0) { errno = 29; return false; }
    } else if (origin == SEEK_END) {
        auto* native = GetNativeStream(stream);
        if (WritingStream(native)) return true;
        const auto size = RegularFileSize(native);
        if (!size) return true;
        base = *size;
    }
    if (offset > 0 && base > std::numeric_limits<std::int64_t>::max() - offset) { errno = 84; return false; }
    offset += base;
    if (offset < 0) { errno = 22; return false; }
    origin = SEEK_SET;
    return true;
}

#ifdef _WIN32
static int SeekPipe(FileStream* stream, std::FILE* native, std::int64_t offset, int origin) {
    if (WritingStream(native)) {
        _doserrno = 0;
        if (fflush_nid_postfix(stream) != 0) {
            if (_doserrno == ERROR_NO_DATA || _doserrno == ERROR_BROKEN_PIPE) errno = 32;
            return -1;
        }
    }
    if (origin != SEEK_CUR || offset != 0 || stream->HasUnreadInput()) { errno = 29; return -1; }
    stream->ClearEndOfFile();
    stream->SetLowSurrogate(0);
    return 0;
}
#endif

int APS5_VABI fseeko_nid_postfix(FileStream* stream, std::int64_t offset, int origin) {
    const FileStreamOperation_nid_no_patch operation(stream);
    if (stream && !operation.Open()) { errno = 9; return -1; }
    if (origin != SEEK_SET && origin != SEEK_CUR && origin != SEEK_END) { errno = 22; return -1; }
    if (origin == SEEK_SET && offset == -1) return -1;
    const SeekLock lock(stream);
#ifdef _WIN32
    auto* native = GetNativeStream(stream);
    if (IsPipeStream(native)) return SeekPipe(stream, native, offset, origin);
#endif
    if (!ResolveSeekTarget(stream, offset, origin)) return -1;
#ifdef _WIN32
    if (!WritingStream(native)) stream->DropPushbackBuffer();
    const int result = _fseeki64(native, offset, origin);
#else
    static_assert(sizeof(off_t) == 8);
    const int result = ::fseeko(GetNativeStream(stream), offset, origin);
#endif
    const int nativeError = errno;
    stream->SyncStatus();
#ifdef __GLIBC__
    if (result == 0) stream->NotePositioned();
#endif
    if (result) errno = GuestErrnoFromHost_nid_no_patch(nativeError);
    else stream->SetLowSurrogate(0);
    return result;
}

std::int64_t APS5_VABI ftello_nid_postfix(FileStream* stream) {
    const FileStreamOperation_nid_no_patch operation(stream);
    if (stream && !operation.Open()) { errno = 9; return -1; }
#ifdef _WIN32
    auto* native = GetNativeStream(stream);
    if (IsPipeStream(native)) { errno = 29; return -1; }
    const auto result = _ftelli64(native);
#else
    static_assert(sizeof(off_t) == 8);
    const auto result = ::ftello(GetNativeStream(stream));
#endif
    if (result == -1 && errno == EOVERFLOW) errno = 84;
    return result;
}

int APS5_VABI fseek_nid_no_patch(FileStream* stream, std::int64_t offset, int origin) {
    return fseeko_nid_postfix(stream, offset, origin);
}


int APS5_VABI fseek_nid_postfix(FileStream* stream, std::int64_t offset, int origin) {
    return fseek_nid_no_patch(stream, offset, origin);
}

std::int64_t APS5_VABI ftell_nid_no_patch(FileStream* stream) { return ftello_nid_postfix(stream); }


std::int64_t APS5_VABI ftell_nid_postfix(FileStream* stream) {
    return ftell_nid_no_patch(stream);
}

int APS5_VABI fgetpos_nid_no_patch(FileStream* stream, std::int64_t* position) {
    if (!position) throw std::invalid_argument("fgetpos: null position");
    const int savedErrno = errno;
    std::int64_t current = 0;
    if (!GuestCopyIn_nid_no_patch(&current, position, sizeof(current)) ||
        !GuestCopyOut_nid_no_patch(position, &current, sizeof(current))) {
        errno = savedErrno;
        throw std::invalid_argument("fgetpos: unwritable position");
    }
    errno = savedErrno;
    const auto result = ftello_nid_postfix(stream);
    if (result == -1) return -1;
    const int ftellErrno = errno;
    if (!GuestCopyOut_nid_no_patch(position, &result, sizeof(result))) {
        errno = ftellErrno;
        throw std::invalid_argument("fgetpos: unwritable position");
    }
    errno = ftellErrno;
    return 0;
}


int APS5_VABI fgetpos_nid_postfix(FileStream* stream, std::int64_t* position) {
    return fgetpos_nid_no_patch(stream, position);
}

int APS5_VABI fsetpos_nid_no_patch(FileStream* stream, const std::int64_t* position) {
    if (!position) throw std::invalid_argument("fsetpos: null position");
    const int savedErrno = errno;
    std::int64_t target = 0;
    if (!GuestCopyIn_nid_no_patch(&target, position, sizeof(target))) {
        errno = savedErrno;
        throw std::invalid_argument("fsetpos: unreadable position");
    }
    errno = savedErrno;
    return fseeko_nid_postfix(stream, target, SEEK_SET);
}


int APS5_VABI fsetpos_nid_postfix(FileStream* stream, const std::int64_t* position) {
    return fsetpos_nid_no_patch(stream, position);
}

extern "C" std::int64_t LibcFilePosition_nid_no_patch(FileStream* stream, std::int64_t* position) {
    if (stream == nullptr) GuestFault_nid_no_patch("_Fgpos");
    const FileStreamOperation_nid_no_patch operation(stream);
    if (!operation.Open()) return -1;
    if (position != nullptr && stream->HasLowSurrogate()) NotImplemented_nid_no_patch("_Fgpos with a pending low surrogate");
    const std::int64_t result = ftello_nid_postfix(stream);
    if (position == nullptr || result == -1) return result;
    if (!GuestCopyOut_nid_no_patch(position, &result, sizeof(result))) GuestFault_nid_no_patch("_Fgpos");
    return 0;
}

extern "C" int LibcSetFilePosition_nid_no_patch(FileStream* stream, const std::int64_t* position, std::int64_t offset, int way) {
    if (stream == nullptr) GuestFault_nid_no_patch("_Fspos");
    const FileStreamOperation_nid_no_patch operation(stream);
    if (!operation.Open() || fflush_nid_postfix(stream) != 0) return -1;
    if (way < SEEK_SET || way > SEEK_END) {
        errno = EINVAL;
        return -1;
    }
    std::int64_t base = 0;
    if (position != nullptr && !GuestCopyIn_nid_no_patch(&base, position, sizeof(base))) GuestFault_nid_no_patch("_Fspos");
    const auto target = static_cast<std::int64_t>(static_cast<std::uint64_t>(base) + static_cast<std::uint64_t>(offset));
    if (way == SEEK_SET && target == -1) return -1;
    return fseeko_nid_postfix(stream, target, way);
}

void APS5_VABI rewind_nid_postfix(FileStream* stream) {
    const FileStreamOperation_nid_no_patch operation(stream);
    if (stream && !operation.Valid()) { errno = 9; return; }
    const int saved = errno;
    if (fseeko_nid_postfix(stream, 0, SEEK_SET) == 0) errno = saved;
    stream->ClearError();
}

static std::size_t FputsHostPageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    const long queried = sysconf(_SC_PAGESIZE);
    return queried > 0 ? static_cast<std::size_t>(queried) : 4096;
#endif
}

static void CopyFputsGuestChunk(void* destination, const char* source, std::size_t bytes) {
    if (!GuestCopyIn_nid_no_patch(destination, source, bytes)) GuestFault_nid_no_patch("fputs_nid_postfix");
}

static std::size_t NextFputsGuestChunk(const char* str, std::size_t offset, char* chunk, std::size_t capacity, std::size_t page) {
    const auto start = reinterpret_cast<std::uintptr_t>(str);
    if (start > std::numeric_limits<std::uintptr_t>::max() - offset) GuestFault_nid_no_patch("fputs_nid_postfix");
    const auto current = start + offset;
    const auto remaining = page - current % page;
    const auto count = remaining < capacity ? remaining : capacity;
    CopyFputsGuestChunk(chunk, reinterpret_cast<const char*>(current), count);
    return count;
}

static std::string CopyFputsGuestText(const char* str, char first) {
    std::string text;
    if (first == '\0') return text;
    text.push_back(first);
    const std::size_t page = FputsHostPageSize();
    char chunk[256];
    for (std::size_t offset = 1;;) {
        const auto count = NextFputsGuestChunk(str, offset, chunk, sizeof(chunk), page);
        if (const auto* end = static_cast<const char*>(std::memchr(chunk, 0, count))) {
            text.append(chunk, static_cast<std::size_t>(end - chunk));
            return text;
        }
        text.append(chunk, count);
        offset += count;
    }
}

int APS5_VABI fputs_nid_postfix(const char* str, FileStream* stream) {
    if (!str) GuestFault_nid_no_patch(__func__);
    const FileStreamOperation_nid_no_patch operation(stream);
    if (stream && !operation.Open()) return -1;
    auto* native = GetStreamHandle(stream);
    stream->Orientation(-1);
    char first = 0;
    CopyFputsGuestChunk(&first, str, 1);
    if (first != '\0' && !stream->SwitchToWriting()) return -1;
    std::string text;
    try {
        text = CopyFputsGuestText(str, first);
    } catch (const std::bad_alloc&) {
        stream->SyncStatus();
        errno = 12;
        return EOF;
    } catch (const std::length_error&) {
        stream->SyncStatus();
        errno = 12;
        return EOF;
    }
    const int previousError = errno;
    errno = 0;
    const int result = std::fputs(text.c_str(), native);
    const int nativeError = errno;
    if (result == EOF) stream->DropFailedUnbufferedWrite();
    stream->SyncStatus();
    errno = nativeError != 0 ? GuestErrnoFromHost_nid_no_patch(nativeError) : previousError;
    return result;
}

int APS5_VABI fflush_nid_postfix(FileStream* stream) {
    const FileStreamOperation_nid_no_patch operation(stream);
    if (stream && !operation.Open()) { errno = 9; return -1; }
    std::FILE* native = stream ? GetStreamHandle(stream) : nullptr;
    if (stream && (stream->IsRandomDevice() || stream->IsDirectory())) return 0;
#ifdef __linux__
    if (native && !__fwriting(native)) return 0;
#elif defined(__APPLE__)
    if (native && !(native->_flags & __SWR)) return 0;
#endif
    const int previousError = errno;
    errno = 0;
    const int result = std::fflush(native);
    const int nativeError = errno;
    if (stream) stream->SyncStatus();
    errno = nativeError != 0 ? GuestErrnoFromHost_nid_no_patch(nativeError) : previousError;
    return result;
}

int APS5_VABI malloc_stats_nid_postfix(void* stats) {
    return ApplicationHeapStats_nid_no_patch(stats);
}

void* APS5_VABI _sceLibcGetMallocParam_nid_postfix() { return nullptr; }

int APS5_VABI malloc_stats_fast_nid_postfix(void* stats) {
    return ApplicationHeapStatsFast_nid_no_patch(stats);
}

void APS5_VABI malloc_initialize_nid_postfix() {
    ApplicationHeapEnsureInitialized_nid_no_patch();
}

void APS5_VABI malloc_finalize_nid_postfix() {
    ApplicationHeapFinalize_nid_no_patch();
}

int APS5_VABI _malloc_fini_nid_postfix() {
    malloc_finalize_nid_postfix();
    return 0;
}

size_t APS5_VABI malloc_usable_size_nid_no_patch(void* pointer) {
    return ApplicationHeapUsableSize_nid_no_patch(pointer);
}


size_t APS5_VABI malloc_usable_size_nid_postfix(void* pointer) {
    return malloc_usable_size_nid_no_patch(pointer);
}

void* APS5_VABI malloc_nid_no_patch(size_t size) {
    return heapAllocation(size, [size] { return ApplicationHeapAllocate_nid_no_patch(size); });
}


void* APS5_VABI malloc_nid_postfix(size_t size) {
    return malloc_nid_no_patch(size);
}

void APS5_VABI __std_free_crt_nid_postfix(void* ptr) {
    free_nid_postfix(ptr);
}

void APS5_VABI free_nid_no_patch(void* ptr) {
    ApplicationHeapFree_nid_no_patch(ptr);
}


void APS5_VABI free_nid_postfix(void* ptr) {
    free_nid_no_patch(ptr);
}

void APS5_VABI freezero_nid_postfix(void* ptr, size_t size) {
    if (ptr == nullptr) return;
    auto* bytes = static_cast<volatile unsigned char*>(ptr);
    for (size_t index = 0; index < size; ++index) bytes[index] = 0;
    free_nid_postfix(ptr);
}

void* APS5_VABI realloc_nid_no_patch(void* ptr, size_t newSize) {
    return heapAllocation(newSize, [ptr, newSize] { return ApplicationHeapReallocate_nid_no_patch(ptr, newSize); });
}


void* APS5_VABI realloc_nid_postfix(void* ptr, size_t newSize) {
    return realloc_nid_no_patch(ptr, newSize);
}

void* APS5_VABI reallocf_nid_postfix(void* ptr, size_t newSize) {
    void* result = realloc_nid_postfix(ptr, newSize);
    if (result == nullptr && ptr != nullptr && newSize != 0) ApplicationHeapFree_nid_no_patch(ptr);
    return result;
}

void* APS5_VABI reallocarray_nid_postfix(void* ptr, size_t nmemb, size_t size) {
    if (size != 0 && nmemb > std::numeric_limits<size_t>::max() / size) {
        errno = 12;
        return nullptr;
    }
    return realloc_nid_postfix(ptr, nmemb * size);
}

static bool CopyGuestRange(void* destination, const void* source, std::size_t bytes) {
    try {
        return GuestCopyIn_nid_no_patch(destination, source, bytes);
    } catch (...) {
        return false;
    }
}

static bool ZeroGuestBuffer(void* pointer, std::size_t bytes) {
    if (bytes == 0) return true;
    const auto start = reinterpret_cast<std::uintptr_t>(pointer);
    if (bytes > UINTPTR_MAX - start) return false;
    unsigned char zeros[4096] = {};
    for (std::size_t offset = 0; offset < bytes;) {
        const std::size_t step = std::min<std::size_t>(sizeof(zeros), bytes - offset);
        try {
            if (!GuestCopyOut_nid_no_patch(reinterpret_cast<void*>(start + offset), zeros, step)) return false;
        } catch (...) {
            return false;
        }
        offset += step;
    }
    return true;
}

/*
 * Copyright (c) 2008, 2017 Otto Moerbeek <otto@drijf.net>
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */
void* APS5_VABI recallocarray_nid_postfix(void* ptr, size_t oldnmemb, size_t nmemb, size_t size) {
    const int savedErrno = errno;
    if (size != 0 && nmemb > std::numeric_limits<size_t>::max() / size) {
        errno = 12;
        return nullptr;
    }
    if (ptr == nullptr) {
        void* result = calloc_nid_postfix(nmemb, size);
        if (result == nullptr && nmemb != 0 && size != 0) errno = 12;
        return result;
    }
    if (size != 0 && oldnmemb > std::numeric_limits<size_t>::max() / size) {
        errno = 22;
        return nullptr;
    }
    const size_t newsize = nmemb * size;
    const size_t oldsize = oldnmemb * size;
    if (newsize <= oldsize) {
        const size_t d = oldsize - newsize;
        if (d < oldsize / 2 && d < 16384) {
            const auto address = reinterpret_cast<std::uintptr_t>(ptr);
            if (d != 0 && newsize > UINTPTR_MAX - address) {
                errno = savedErrno;
                GuestFault_nid_no_patch(__func__);
            }
            if (!ZeroGuestBuffer(reinterpret_cast<void*>(address + newsize), d)) {
                errno = savedErrno;
                GuestFault_nid_no_patch(__func__);
            }
            return ptr;
        }
    }
    void* newptr = malloc_nid_postfix(newsize);
    if (newptr == nullptr) {
        errno = 12;
        return nullptr;
    }
    struct NewAllocation {
        void* pointer;
        ~NewAllocation() noexcept {
            if (!pointer) return;
            const int savedErrno = errno;
            try {
                free_nid_postfix(pointer);
            } catch (...) {
            }
            errno = savedErrno;
        }
    } allocation{newptr};
    if (newsize > oldsize) {
        if (oldsize != 0 && !CopyGuestRange(newptr, ptr, oldsize)) {
            errno = savedErrno;
            GuestFault_nid_no_patch(__func__);
        }
        std::memset(static_cast<char*>(newptr) + oldsize, 0, newsize - oldsize);
    } else {
        if (newsize != 0 && !CopyGuestRange(newptr, ptr, newsize)) {
            errno = savedErrno;
            GuestFault_nid_no_patch(__func__);
        }
    }
    if (!ZeroGuestBuffer(ptr, oldsize)) {
        errno = savedErrno;
        GuestFault_nid_no_patch(__func__);
    }
    allocation.pointer = nullptr;
    free_nid_postfix(ptr);
    return newptr;
}

void* APS5_VABI memalign_nid_no_patch(size_t alignment, size_t size) {
    if (!ApplicationHeapDefault_nid_no_patch()) {
        if (!validAlignment(alignment)) {
            errno = 22;
            return nullptr;
        }
        return allocationOrNull([alignment, size] { return ApplicationHeapAlign_nid_no_patch(alignment, size); });
    }
    if (alignment >= DefaultHeapAlignmentLimit) return nullptr;
    const std::size_t rounded = defaultHeapAlignment(alignment);
    return defaultHeapAllocation(size, alignment, [rounded, size] { return ApplicationHeapAlign_nid_no_patch(rounded, size); });
}


void* APS5_VABI memalign_nid_postfix(size_t alignment, size_t size) {
    return memalign_nid_no_patch(alignment, size);
}

void* APS5_VABI aligned_alloc_nid_no_patch(size_t alignment, size_t size) {
    if (ApplicationHeapDefault_nid_no_patch() && !validAlignment(alignment)) return nullptr;
    return memalign_nid_postfix(alignment, size);
}


void* APS5_VABI aligned_alloc_nid_postfix(size_t alignment, size_t size) {
    return aligned_alloc_nid_no_patch(alignment, size);
}

void* APS5_VABI reallocalign_nid_no_patch(void* ptr, size_t size, size_t alignment) {
    if (!ApplicationHeapDefault_nid_no_patch()) {
        if (size != 0 && !validAlignment(alignment)) {
            errno = 22;
            return nullptr;
        }
        return allocationOrNull([ptr, size, alignment] { return ApplicationHeapRealign_nid_no_patch(ptr, size, alignment); });
    }
    if (alignment >= DefaultHeapAlignmentLimit) return nullptr;
    const std::size_t rounded = defaultHeapAlignment(alignment);
    return defaultHeapAllocation(size, alignment, [ptr, size, rounded] { return ApplicationHeapRealign_nid_no_patch(ptr, size, rounded); });
}


void* APS5_VABI reallocalign_nid_postfix(void* ptr, size_t size, size_t alignment) {
    return reallocalign_nid_no_patch(ptr, size, alignment);
}

void* APS5_VABI calloc_nid_no_patch(size_t count, size_t size) {
    const auto allocate = [count, size] { return ApplicationHeapCalloc_nid_no_patch(count, size); };
    if (!ApplicationHeapDefault_nid_no_patch()) return allocationOrNull(allocate);
    if (size != 0 && count > std::numeric_limits<size_t>::max() / size) return nullptr;
    return defaultHeapAllocation(count * size, 0, allocate);
}


void* APS5_VABI calloc_nid_postfix(size_t count, size_t size) {
    return calloc_nid_no_patch(count, size);
}

void* APS5_VABI __std_calloc_crt_nid_postfix(size_t count, size_t size) {
    return calloc_nid_postfix(count, size);
}

int APS5_VABI posix_memalign_nid_no_patch(void** pointer, size_t alignment, size_t size) {
    if (!pointer || alignment < sizeof(void*) || (alignment & (alignment - 1)) != 0) return 22;
    const int savedError = errno;
    const int result = ApplicationHeapPosixAlign_nid_no_patch(pointer, alignment, size);
    const bool failureSetsError = result != 0 && ApplicationHeapDefault_nid_no_patch() && alignment < DefaultHeapAlignmentLimit &&
        !defaultHeapRequestOverflows(size, alignment);
    errno = failureSetsError ? 22 : savedError;
    return result;
}


int APS5_VABI posix_memalign_nid_postfix(void** pointer, size_t alignment, size_t size) {
    return posix_memalign_nid_no_patch(pointer, alignment, size);
}

void* APS5_VABI bsearch_nid_no_patch(const void* key, const void* base, size_t count,
    size_t size, int (APS5_VABI *compare)(const void*, const void*)) {
    if (count == 0) return nullptr;
    if (!compare)
        throw std::invalid_argument("bsearch: invalid arguments");
    if (size != 0 && count > std::numeric_limits<size_t>::max() / size)
        throw std::overflow_error("bsearch: array size overflow");
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    size_t first = 0;
    while (count != 0) {
        const size_t half = count / 2;
        const size_t middle = first + half;
        const auto* element = reinterpret_cast<const unsigned char*>(address + middle * size);
        const int result = compare(key, element);
        if (result == 0) return const_cast<unsigned char*>(element);
        if (result < 0) count = half;
        else { first = middle + 1; count -= half + 1; }
    }
    return nullptr;
}


void* APS5_VABI bsearch_nid_postfix(const void* key, const void* base, size_t count, size_t size, int (APS5_VABI *compare)(const void*, const void*)) {
    return bsearch_nid_no_patch(key, base, count, size, compare);
}

void* APS5_VABI lfind_nid_postfix(const void* key, const void* base, size_t* count,
    size_t size, int (APS5_VABI *compare)(const void*, const void*)) {
    if (!count) throw std::invalid_argument("lfind: null element count");
    size_t elements = 0;
    const int savedErrno = errno;
    const bool readable = GuestCopyIn_nid_no_patch(&elements, count, sizeof(elements));
    errno = savedErrno;
    if (!readable) throw std::invalid_argument("lfind: unreadable element count");
    if (elements == 0 || size == 0) return nullptr;
    if (!compare)
        throw std::invalid_argument("lfind: invalid arguments");
    if (elements > std::numeric_limits<size_t>::max() / size)
        throw std::overflow_error("lfind: array size overflow");
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    for (size_t index = 0; index < elements; ++index) {
        const auto* element = reinterpret_cast<const unsigned char*>(address + index * size);
        if (compare(key, element) == 0) return const_cast<unsigned char*>(element);
    }
    return nullptr;
}

void* APS5_VABI lsearch_nid_postfix(const void* key, void* base, size_t* count,
    size_t size, int (APS5_VABI *compare)(const void*, const void*)) {
    if (!count) throw std::invalid_argument("lsearch: null element count");
    if (size != 0 && (!key || !base || !compare))
        throw std::invalid_argument("lsearch: invalid arguments");
    size_t elements = 0;
    const int savedErrno = errno;
    const bool readable = GuestCopyIn_nid_no_patch(&elements, count, sizeof(elements));
    errno = savedErrno;
    if (!readable) throw std::invalid_argument("lsearch: unreadable element count");
    auto* bytes = static_cast<unsigned char*>(base);
    std::vector<unsigned char> element;
    if (size != 0) {
        if (elements > std::numeric_limits<size_t>::max() / size)
            throw std::overflow_error("lsearch: array size overflow");
        for (size_t index = 0; index < elements; ++index) {
            auto* candidate = bytes + index * size;
            if (compare(key, candidate) == 0) return candidate;
        }
        if (elements >= std::numeric_limits<size_t>::max() / size)
            throw std::overflow_error("lsearch: append capacity overflow");
        element.resize(size);
        const int keyErrno = errno;
        const bool readable = CopyGuestRange(element.data(), key, size);
        errno = keyErrno;
        if (!readable) throw std::invalid_argument("lsearch: unreadable key");
    }
    const size_t appended = elements + 1;
    const int appendErrno = errno;
    const bool writable = GuestCopyOut_nid_no_patch(count, &appended, sizeof(appended));
    errno = appendErrno;
    if (!writable) throw std::invalid_argument("lsearch: unwritable element count");
    if (size == 0) return base;
    auto* tail = bytes + elements * size;
    for (size_t offset = 0; offset < size;) {
        const size_t step = std::min<size_t>(4096, size - offset);
        const int copyErrno = errno;
        bool written = false;
        try {
            written = GuestCopyOut_nid_no_patch(tail + offset, element.data() + offset, step);
        } catch (...) {
            written = false;
        }
        errno = copyErrno;
        if (!written) throw std::invalid_argument("lsearch: unwritable element");
        offset += step;
    }
    return tail;
}

void APS5_VABI qsort_nid_no_patch(void* base, size_t count, size_t size, int (APS5_VABI *compare)(const void*, const void*)) {
    if (!base || !compare) return;
    if (size == 0 && count >= 33) GuestFault_nid_no_patch("qsort_nid_postfix");
    if (size != 0 && count > std::numeric_limits<size_t>::max() / size) throw std::overflow_error("qsort: array size overflow");
    SortElements(static_cast<unsigned char*>(base), count, count, size, compare);
}


void APS5_VABI qsort_nid_postfix(void* base, size_t count, size_t size, int (APS5_VABI *compare)(const void*, const void*)) {
    qsort_nid_no_patch(base, count, size, compare);
}

int APS5_VABI qsort_s_nid_postfix(void* base, size_t count, size_t size, GuestContextCompare compare, void* context) {
    constexpr size_t RsizeMax = std::numeric_limits<size_t>::max() >> 3;
    if (count > RsizeMax || size > RsizeMax || (count != 0 && (!base || !compare))) {
        SonyInvokeConstraintHandler("qsort_s: bad argument", nullptr, 22);
        return 22;
    }
    if (count == 0) return 0;
    if (size == 0 && count >= 33) GuestFault_nid_no_patch(__func__);
    auto withContext = [compare, context](const void* left, const void* right) { return compare(left, right, context); };
    SortElements(static_cast<unsigned char*>(base), count, count, size, withContext);
    return 0;
}

void APS5_VABI qsort_r_nid_postfix(void* base, size_t count, size_t size, void* thunk, int (APS5_VABI *compare)(void*, const void*, const void*)) {
    if (count <= 1 || (size == 0 && count < 7)) return;
    if (!compare) GuestFault_nid_no_patch(__func__);
    if (size == 0) throw std::invalid_argument("qsort_r: zero element size");
    if (!base) throw std::invalid_argument("qsort_r: null base");
    if (count > std::numeric_limits<size_t>::max() / size) throw std::overflow_error("qsort_r: array size overflow");

    ReentrantSortElements(static_cast<unsigned char*>(base), count, size, [compare, thunk](const void* left, const void* right) { return compare(thunk, left, right); });
}

}
