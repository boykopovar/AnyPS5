#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "DirectMemory.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/AppArchive.hpp"
#include "prx/libc/include/HostErrno.hpp"
#include "prx/libkernel/File/include/ArchivedFile.hpp"
#include "prx/libkernel/File/include/DirectoryDescriptor.hpp"
#include "prx/libkernel/File/include/SharedMemory.hpp"
#include <algorithm>
#include <array>
#include <limits>
#include <cerrno>
#include <new>
#include <stdexcept>
#include <system_error>
#if defined(__linux__) || defined(__APPLE__)
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#elif defined(_WIN32)
#include "prx/libc/include/WindowsDescriptor.hpp"
#include "prx/libkernel/File/include/RandomDevice.hpp"
#endif

namespace {
// FreeBSD/PS5 ABI values, independent of the host's errno and mmap constants.
constexpr int GuestNotPermitted = 1;
constexpr int GuestInvalid = 22;
constexpr int GuestNoMemory = 12;
constexpr int GuestBadDescriptor = 9;
constexpr int GuestAccess = 13;
constexpr int GuestFault = 14;
constexpr int GuestBusy = 16;
constexpr int GuestIoError = 5;
constexpr int GuestNotSupported = 45;
constexpr int GuestShared = 0x1;
constexpr int GuestPrivate = 0x2;
constexpr int GuestAnonymous = 0x1000;
constexpr int GuestMapFixed = 0x10;
constexpr int GuestMapExclusive = 0x4000;
constexpr int GuestMapNoOverwrite = 0x80;
constexpr int GuestMapNoCoalesce = 0x400000;
constexpr int GuestMapHints = 0x200 | 0x800 | 0x20000 | 0x40000;
constexpr int GuestAlignmentShift = 24;
constexpr unsigned GuestAlignmentMask = 0xFFu << GuestAlignmentShift;
constexpr unsigned GuestAlignedSuper = 1u << GuestAlignmentShift;
constexpr int GuestSyncAsync = 0x1;
constexpr int GuestSyncInvalidate = 0x2;
constexpr int GuestAdviceCore = 9;
constexpr int GuestAdviceProtect = 10;
constexpr int GuestDefinedProtection = 0x3F7;
constexpr std::uintptr_t GuestUserAddressStart = PS5_PAGE_SIZE;
constexpr std::uintptr_t GuestUserAddressEnd = 0x800000000000;
constexpr std::size_t SuperpageSize = std::size_t{1} << 21;

class ArchiveMappingDescriptor {
public:
    ArchiveMappingDescriptor() = default;
    ArchiveMappingDescriptor(const ArchiveMappingDescriptor&) = delete;
    ArchiveMappingDescriptor& operator=(const ArchiveMappingDescriptor&) = delete;
    ~ArchiveMappingDescriptor() {
        if (descriptor < 0) return;
#ifdef _WIN32
        _close(descriptor);
#else
        close(descriptor);
#endif
    }
    int descriptor = -1;
};

#if defined(__linux__) || defined(__APPLE__)
class ScopedDescriptor {
public:
    explicit ScopedDescriptor(int value, bool duplicate) noexcept : descriptor(duplicate ? fcntl(value, F_DUPFD_CLOEXEC, 0) : value), error(descriptor < 0 ? errno : 0) {}
    ~ScopedDescriptor() {
        const int savedError = errno;
        if (descriptor >= 0) close(descriptor);
        errno = savedError;
    }
    ScopedDescriptor(const ScopedDescriptor&) = delete;
    ScopedDescriptor& operator=(const ScopedDescriptor&) = delete;
    int Get() const noexcept { return descriptor; }
    int Error() const noexcept { return error; }
private:
    int descriptor = -1;
    int error = 0;
};

bool RegularFile(int descriptor) {
    struct stat status{};
    return ::fstat(descriptor, &status) == 0 && S_ISREG(status.st_mode);
}
#endif

bool RoundLength(std::size_t length, std::size_t& rounded) {
    constexpr auto mask = PS5_PAGE_SIZE - 1;
    if (length == 0 || length > std::numeric_limits<std::size_t>::max() - mask)
        return false;
    rounded = (length + mask) & ~mask;
    return true;
}

void SetError(int error) {
    *__error_nid_postfix() = error;
}

int ForwardPosixLock(int result) {
    if (result == 0) return 0;
    constexpr int KernelInvalid = static_cast<int>(0x80020016);
    SetError(result == KernelInvalid ? GuestInvalid : GuestNoMemory);
    return -1;
}

bool Mapped(std::uintptr_t address) {
    VirtualQueryInfo info{};
    return sceKernelVirtualQuery(reinterpret_cast<const void*>(address), 0, &info, sizeof(info)) == 0;
}

#ifdef _WIN32
int DescriptorAccess(HANDLE handle, int descriptor) noexcept {
    try {
        return WindowsDescriptorAccess_nid_no_patch(handle, descriptor, "mmap");
    } catch (const std::exception&) {
        return -1;
    }
}

template <typename Failed>
void* MapPrivateFileCopy(void* address, std::size_t rounded, int protection, int placement, std::size_t alignment, HANDLE handle,
                         int descriptor, std::int64_t offset, int accessMode, Failed failed) noexcept {
    if (accessMode == 1) return failed(GuestNotSupported);
    LARGE_INTEGER fileBytes{};
    if (!GetFileSizeEx(handle, &fileBytes)) return failed(GuestBadDescriptor);
    const auto size = static_cast<std::uint64_t>(fileBytes.QuadPart);
    const auto start = static_cast<std::uint64_t>(offset);
    const auto filePages = start < size ? static_cast<std::size_t>(std::min<std::uint64_t>(rounded, (size - start + PS5_PAGE_SIZE - 1) & ~static_cast<std::uint64_t>(PS5_PAGE_SIZE - 1))) : std::size_t{0};
    void* mapped = address;
    try {
        if (DoMapAnon(&mapped, rounded, 3, placement, alignment, false) != 0) return failed(GuestNoMemory);
        if ((placement & GuestMapFixed) != 0) ReleaseFlexibleMappingRange(reinterpret_cast<std::uintptr_t>(mapped), rounded);
    } catch (const std::invalid_argument&) {
        return failed(GuestInvalid);
    } catch (const std::exception&) {
        return failed(GuestNoMemory);
    }
    const auto copied = start < size ? std::min<std::uint64_t>(rounded, size - start) : std::uint64_t{0};
    for (std::uint64_t done = 0; done < copied;) {
        const auto read = sceKernelPread(descriptor, static_cast<unsigned char*>(mapped) + done, static_cast<std::size_t>(copied - done), static_cast<std::int64_t>(start + done));
        if (read <= 0) {
            munmap_nid_postfix(mapped, rounded);

            return failed(read < 0 ? static_cast<int>(read & 0xffff) : GuestIoError);
        }
        done += static_cast<std::uint64_t>(read);
    }
    if (filePages != rounded) {
        try {
            MarkFileMappingPastEnd(static_cast<unsigned char*>(mapped) + filePages, rounded - filePages);
        } catch (const std::exception&) {
            munmap_nid_postfix(mapped, rounded);
            return failed(GuestNoMemory);
        }
    }
    if (protection != 3 && mprotect_nid_postfix(mapped, rounded, protection) != 0) {
        const int error = *__error_nid_postfix();
        munmap_nid_postfix(mapped, rounded);

        return failed(error);
    }
    return mapped;
}
#endif
void* Map(void* address, std::size_t length, int protection,
          int flags, int descriptor, std::int64_t offset, int& mappingError) {
    const auto failed = [&mappingError](int error) -> void* {
        mappingError = error;
        return reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1));
    };
    std::size_t rounded;
    if (!RoundLength(length, rounded) || (protection & ~7) != 0)
        return failed(GuestInvalid);
    if ((flags & (GuestMapExclusive | GuestMapFixed)) == GuestMapExclusive) return failed(GuestInvalid);
    if ((flags & (GuestShared | GuestPrivate)) == (GuestShared | GuestPrivate)) return failed(GuestInvalid);
    const unsigned alignmentFlags = static_cast<unsigned>(flags) & GuestAlignmentMask;
    const unsigned alignmentShift = alignmentFlags >> GuestAlignmentShift;
    if (alignmentFlags != 0 && alignmentFlags != GuestAlignedSuper &&
        (alignmentShift >= 64 || (std::uint64_t{1} << alignmentShift) < PS5_PAGE_SIZE))
        return failed(GuestInvalid);
    std::size_t alignment = PS5_PAGE_SIZE;
    bool alignmentFits = true;
    if ((flags & GuestMapFixed) == 0) {
        if (alignmentFlags == GuestAlignedSuper)
            alignment = rounded >= SuperpageSize ? SuperpageSize : PS5_PAGE_SIZE;
        else if (alignmentFlags != 0 && (std::uint64_t{1} << alignmentShift) >= GuestUserAddressEnd)
            alignmentFits = false;
        else if (alignmentFlags != 0)
            alignment = std::size_t{1} << alignmentShift;
    }
    int mappingFlags = static_cast<int>(static_cast<unsigned>(flags) & ~GuestAlignmentMask) & ~GuestMapHints;
    if ((mappingFlags & (GuestShared | GuestPrivate | GuestAnonymous)) == GuestAnonymous) mappingFlags |= GuestPrivate;
    const int kind = mappingFlags & (GuestShared | GuestPrivate);
    const int anonymousFlags = mappingFlags & ~kind;
    const bool fixedAnonymous = (anonymousFlags & ~(GuestMapFixed | GuestMapExclusive)) == GuestAnonymous
                                && (anonymousFlags & GuestMapFixed) != 0;
    if (anonymousFlags == GuestAnonymous || fixedAnonymous) {
        if (descriptor != -1 || offset != 0) return failed(GuestInvalid);
        const auto start = reinterpret_cast<std::uintptr_t>(address);
        if (fixedAnonymous && (start == 0 || (start & (PS5_PAGE_SIZE - 1)) != 0 ||
            rounded > std::numeric_limits<std::uintptr_t>::max() - start)) return failed(GuestInvalid);
        if (fixedAnonymous) GuestArena::GuestArenaRequireMapperAccess_nid_no_patch(address, rounded);
#ifndef _WIN32
        if (fixedAnonymous && !GuestArena::GuestArenaFixedTarget_nid_no_patch(address, rounded)) return failed(GuestInvalid);
#endif
        if (!alignmentFits) return failed(GuestNoMemory);
        const int placement = fixedAnonymous ? GuestMapFixed : 0;
        void* mapped = address;
        try {
            const auto result = DoMapAnon(&mapped, rounded, protection, placement, alignment, false, fixedAnonymous);
            if (result != 0) return failed(result == SCE_KERNEL_ERROR_EINVAL ? GuestInvalid : GuestNoMemory);
            if (fixedAnonymous) ReleaseFlexibleMappingRange(start, rounded);
            return mapped;
        } catch (const std::invalid_argument&) {
            return failed(fixedAnonymous ? GuestInvalid : GuestNoMemory);
        } catch (const std::bad_alloc&) {
            return failed(GuestNoMemory);
        } catch (const std::exception&) {
            return failed(GuestNoMemory);
        }
    }
    int placement = mappingFlags & (GuestMapFixed | GuestMapNoOverwrite | GuestMapNoCoalesce);
    if ((mappingFlags & GuestAnonymous) != 0 ||
        (kind != GuestShared && kind != GuestPrivate) ||
        (mappingFlags & ~(GuestShared | GuestPrivate | GuestMapFixed | GuestMapNoOverwrite | GuestMapNoCoalesce)) != 0)
        return failed(GuestNotSupported);
    if (descriptor < 0) return failed(GuestBadDescriptor);
    if (File::IsVirtualDirectoryDescriptor(descriptor)) return failed(GuestNotSupported);
    if (offset < 0 || (static_cast<std::uint64_t>(offset) & (PS5_PAGE_SIZE - 1)) != 0 ||
        rounded > static_cast<std::size_t>(std::numeric_limits<std::int64_t>::max()) ||
        static_cast<std::uint64_t>(offset) > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()) - rounded)
        return failed(GuestInvalid);
    const auto invalidFixedTarget = [&] {
        if ((placement & GuestMapFixed) == 0 || !GuestArena::GuestArenaMapperOnly_nid_no_patch(address, rounded)) return false;
        const auto start = reinterpret_cast<std::uintptr_t>(address);
        if (start == 0 || (start & (alignment - 1)) != 0 || rounded > std::numeric_limits<std::uintptr_t>::max() - start) return true;
        GuestArena::GuestArenaRequireMapperAccess_nid_no_patch(address, rounded);
        return false;
    };
    ArchiveMappingDescriptor archive;
    try {
        if (File::IsArchivedFile(descriptor) && kind == GuestShared && (protection & 2) != 0) return failed(GuestAccess);
        AppArchiveMappingDescriptor_nid_no_patch(descriptor, static_cast<std::uint64_t>(offset), rounded, &archive.descriptor);
    } catch (const std::system_error& error) {
        if (error.code() == std::errc::not_enough_memory) return failed(GuestNoMemory);
        if (error.code() == std::errc::permission_denied) return failed(GuestAccess);
        const auto condition = error.code().default_error_condition();
        if (condition.category() == std::generic_category()) {
            switch (condition.value()) {
            case EMFILE:
            case ENFILE:
            case ENOSPC:
            case EFBIG:
            case EINTR:
                return failed(GuestErrnoFromHost_nid_no_patch(condition.value()));
            default: break;
            }
        }
        return failed(GuestIoError);
    } catch (const std::bad_alloc&) {
        return failed(GuestNoMemory);
    } catch (const std::exception&) {
        return failed(GuestIoError);
    }
    const int sourceDescriptor = archive.descriptor >= 0 ? archive.descriptor : descriptor;
    const auto mappingOffset = archive.descriptor >= 0 ? std::int64_t{0} : offset;
#if defined(__linux__) || defined(__APPLE__)
    const bool archiveBacked = archive.descriptor >= 0;
    const ScopedDescriptor pinnedDescriptor(sourceDescriptor, !archiveBacked);
    if (archiveBacked) archive.descriptor = -1;
    if (pinnedDescriptor.Get() < 0) return failed(pinnedDescriptor.Error());
    const int mappingDescriptor = pinnedDescriptor.Get();
    const int descriptorFlags = fcntl(mappingDescriptor, F_GETFL);
    if (descriptorFlags < 0) return failed(errno);
    const int accessMode = descriptorFlags & O_ACCMODE;
    if ((protection & 1) != 0 && accessMode == O_WRONLY) return failed(GuestAccess);
    if (kind == GuestShared && (protection & 2) != 0 && accessMode == O_RDONLY) return failed(GuestAccess);
    if (!File::IsSharedMemoryDescriptor_nid_no_patch(mappingDescriptor) && !RegularFile(mappingDescriptor)) return failed(GuestNotSupported);
    if (invalidFixedTarget()) return failed(GuestInvalid);
#elif defined(_WIN32)
    const int mappingDescriptor = sourceDescriptor;
    {
        const HANDLE handle = WindowsDescriptorHandle_nid_no_patch(mappingDescriptor);
        if (handle == INVALID_HANDLE_VALUE) return failed(GuestBadDescriptor);
        if (!File::IsSharedMemoryDescriptor_nid_no_patch(mappingDescriptor) &&
            (File::DirectoryDescriptorPath(mappingDescriptor) || File::IsRandomDevice(mappingDescriptor) || GetFileType(handle) != FILE_TYPE_DISK))
            return failed(GuestNotSupported);
        const int accessMode = DescriptorAccess(handle, mappingDescriptor);
        if (accessMode < 0) return failed(GuestBadDescriptor);
        if ((protection & 1) != 0 && accessMode == 1) return failed(GuestAccess);
        if (kind == GuestShared && (protection & 2) != 0 && accessMode == 0) return failed(GuestAccess);
        if (invalidFixedTarget()) return failed(GuestInvalid);
        if (kind == GuestPrivate) {
            if (!alignmentFits) return failed(GuestNoMemory);
            return MapPrivateFileCopy(address, rounded, protection, placement, alignment, handle, mappingDescriptor, mappingOffset, accessMode, failed);
        }
    }
#else
    const int mappingDescriptor = sourceDescriptor;
    if (!File::IsSharedMemoryDescriptor_nid_no_patch(mappingDescriptor)) return failed(GuestNotSupported);
    if (invalidFixedTarget()) return failed(GuestInvalid);
#endif
    if (!alignmentFits) return failed(GuestNoMemory);
    void* mapped = nullptr;
    try {
        mapped = address;
        const auto result = DoMapFileBacked_nid_no_patch(&mapped, rounded, protection, kind | placement, mappingDescriptor, static_cast<std::uint64_t>(mappingOffset), alignment);
        if (result != 0) return failed(result == SCE_KERNEL_ERROR_EINVAL ? GuestInvalid : GuestNoMemory);
        if ((placement & GuestMapFixed) != 0) ReleaseFlexibleMappingRange(reinterpret_cast<std::uintptr_t>(mapped), rounded);
        return mapped;
    } catch (const std::invalid_argument&) {
        return failed(GuestInvalid);
    } catch (const std::system_error& error) {
        const int hostError = error.code().value();
        if (hostError == ENOTSUP || hostError == EOPNOTSUPP) return failed(GuestNotSupported);
        if (hostError == EACCES || hostError == EPERM) return failed(GuestAccess);
        if (hostError == EBADF) return failed(GuestBadDescriptor);
        return failed(hostError > 0 && hostError <= 34 ? hostError : GuestIoError);
    } catch (const std::bad_alloc&) {
        return failed(GuestNoMemory);
    } catch (const std::exception&) {
        return failed(GuestNoMemory);
    }
}
}

extern "C" {

void* APS5_VABI mmap_nid_no_patch(void* address, std::size_t length, int protection,
                                int flags, int descriptor, std::int64_t offset) {
    int error = 0;
    void* mapped = Map(address, length, protection, flags, descriptor, offset, error);
    if (error != 0) SetError(error);
    return mapped;
}
void* APS5_VABI mmap_nid_postfix(void* address, std::size_t length, int protection, int flags, int descriptor, std::int64_t offset) {
    return mmap_nid_no_patch(address, length, protection, flags, descriptor, offset);
}

int APS5_VABI munmap_nid_no_patch(void* address, std::size_t length) {
    const auto failed = [](int error) {
        SetError(error);
        return -1;
    };
    constexpr std::uintptr_t mask = PS5_PAGE_SIZE - 1;
    const auto first = reinterpret_cast<std::uintptr_t>(address);
    const auto start = first & ~mask;
    const std::size_t rounded = (length + (first - start) + mask) & ~mask;
    if (length != 0 && start >= GuestUserAddressStart && start + rounded >= start && start + rounded <= GuestUserAddressEnd)
        GuestArena::GuestArenaRequireMapperAccess_nid_no_patch(reinterpret_cast<void*>(start), rounded);
    try {
        if (sceKernelMunmap(reinterpret_cast<std::uintptr_t>(address), length) != 0) return failed(GuestInvalid);
        return 0;
    } catch (const std::bad_alloc&) {
        return failed(GuestNoMemory);
    } catch (const std::exception&) {
        // The allocation tracker rejects foreign, pinned, and noncontiguous ranges.
        return failed(GuestInvalid);
    }
}
int APS5_VABI munmap_nid_postfix(void* address, std::size_t length) {
    return munmap_nid_no_patch(address, length);
}


int APS5_VABI mprotect_nid_no_patch(void* address, std::size_t length, int protection) {
    const auto failed = [](int error) {
        SetError(error);
        return -1;
    };
    constexpr std::uintptr_t lastPage = std::numeric_limits<std::uintptr_t>::max() - (PS5_PAGE_SIZE - 1);
    const auto first = reinterpret_cast<std::uintptr_t>(address);
    if (length == 0) return 0;
    if (first > lastPage || length > lastPage - first) return failed(GuestInvalid);
    const auto start = std::max(first, GuestUserAddressStart);
    const auto end = std::min(first + length, GuestUserAddressEnd);
    if (start >= end) return 0;
    RequireProtectTarget(reinterpret_cast<void*>(start), end - start, protection & GuestDefinedProtection);
    try {
        if (DoMprotect(reinterpret_cast<void*>(start), end - start, protection & GuestDefinedProtection, false) != 0) return failed(GuestInvalid);
        return 0;
    } catch (const std::bad_alloc&) {
        return failed(GuestNoMemory);
    } catch (const std::system_error& error) {
        const int hostError = error.code().value();
        return failed(hostError == EACCES || hostError == EPERM ? GuestAccess : GuestInvalid);
    } catch (const std::exception&) {
        return failed(GuestInvalid);
    }
}
int APS5_VABI mprotect_nid_postfix(void* address, std::size_t length, int protection) {
    return mprotect_nid_no_patch(address, length, protection);
}


int APS5_VABI mlock_nid_no_patch(const void* address, std::size_t length) {
    return ForwardPosixLock(sceKernelMlock_nid_postfix(const_cast<void*>(address), length));
}
int APS5_VABI mlock_nid_postfix(const void* address, std::size_t length) {
    return mlock_nid_no_patch(address, length);
}


int APS5_VABI munlock_nid_no_patch(const void* address, std::size_t length) {
    return ForwardPosixLock(sceKernelMunlock_nid_postfix(const_cast<void*>(address), length));
}
int APS5_VABI munlock_nid_postfix(const void* address, std::size_t length) {
    return munlock_nid_no_patch(address, length);
}


int APS5_VABI mlockall_nid_no_patch(int flags) {
    (void)flags;
    SetError(GuestNotPermitted);
    return -1;
}
int APS5_VABI mlockall_nid_postfix(int flags) {
    return mlockall_nid_no_patch(flags);
}


int APS5_VABI munlockall_nid_no_patch() {
    SetError(GuestNotPermitted);
    return -1;
}
int APS5_VABI munlockall_nid_postfix(void) {
    return munlockall_nid_no_patch();
}


int APS5_VABI msync_nid_no_patch(void* address, std::size_t length, int flags) {
    const auto failed = [](int error) {
        SetError(error);
        return -1;
    };
    constexpr std::uintptr_t mask = PS5_PAGE_SIZE - 1;
    const auto first = reinterpret_cast<std::uintptr_t>(address);
    const auto start = first & ~mask;
    if (length > std::numeric_limits<std::uintptr_t>::max() - (first - start) - mask) return failed(GuestInvalid);
    const std::uintptr_t size = (length + (first - start) + mask) & ~mask;
    const auto end = start + size;
    if (end < start) return failed(GuestInvalid);
    if ((flags & (GuestSyncAsync | GuestSyncInvalidate)) == (GuestSyncAsync | GuestSyncInvalidate)) return failed(GuestInvalid);
    if (start == end ? !Mapped(start) : !GuestRangeMapped(start, end)) return failed(GuestNoMemory);
    if ((flags & GuestSyncInvalidate) != 0) return failed(GuestBusy);
    return 0;
}
int APS5_VABI msync_nid_postfix(void* address, std::size_t length, int flags) {
    return msync_nid_no_patch(address, length, flags);
}


int APS5_VABI madvise_nid_no_patch(void* address, std::size_t length, int advice) {
    if (advice == GuestAdviceProtect) return 0;
    const auto start = reinterpret_cast<std::uintptr_t>(address);
    if (advice < 0 || advice > GuestAdviceCore || start < GuestUserAddressStart || start > GuestUserAddressEnd || length > GuestUserAddressEnd - start) {
        SetError(GuestInvalid);
        return -1;
    }
    return 0;
}
int APS5_VABI madvise_nid_postfix(void* address, std::size_t length, int advice) {
    return madvise_nid_no_patch(address, length, advice);
}


int APS5_VABI posix_madvise_nid_postfix(void* address, std::size_t length, int advice) {
    if (advice == GuestAdviceProtect) return 0;
    const auto start = reinterpret_cast<std::uintptr_t>(address);
    if (advice < 0 || advice > GuestAdviceCore || start < GuestUserAddressStart || start > GuestUserAddressEnd || length > GuestUserAddressEnd - start) {
        return GuestInvalid;
    }
    return 0;
}

int APS5_VABI mincore_nid_no_patch(const void* address, std::size_t length, char* vec) {
    const auto failed = [](int error) {
        SetError(error);
        return -1;
    };
    constexpr std::uintptr_t mask = PS5_PAGE_SIZE - 1;
    const auto first = reinterpret_cast<std::uintptr_t>(address) & ~mask;
    if (length > std::numeric_limits<std::uintptr_t>::max() - mask) return failed(GuestNoMemory);
    const auto size = (length + mask) & ~mask;
    if (size > std::numeric_limits<std::uintptr_t>::max() - first) return failed(GuestNoMemory);
    const auto end = first + size;
    if (end > GuestUserAddressEnd || end < first) return failed(GuestNoMemory);
    if (size == 0 ? !Mapped(first) : !GuestRangeMapped(first, end)) return failed(GuestNoMemory);
    if (size == 0) return 0;
    std::array<char, 4096> chunk{};
    for (auto cursor = first; cursor < end;) {
        const auto chunkPages = std::min<std::size_t>(chunk.size(), (end - cursor) / PS5_PAGE_SIZE);
        const auto chunkEnd = cursor + chunkPages * PS5_PAGE_SIZE;
        for (auto pageCursor = cursor; pageCursor < chunkEnd;) {
            VirtualQueryInfo info{};
            sceKernelVirtualQuery(reinterpret_cast<const void*>(pageCursor), 0, &info, sizeof(info));
            const auto extentEnd = std::min<std::uintptr_t>(info.end, chunkEnd);
            std::uintptr_t reservedStart = 0;
            std::uintptr_t reservedEnd = 0;
            std::fill_n(chunk.data() + (pageCursor - cursor) / PS5_PAGE_SIZE,
                        (extentEnd - pageCursor) / PS5_PAGE_SIZE,
                        static_cast<char>(GuestReservation(pageCursor, &reservedStart, &reservedEnd) ? 0 : 1));
            pageCursor = extentEnd;
        }
        if (!GuestCopyOut_nid_no_patch(vec + (cursor - first) / PS5_PAGE_SIZE, chunk.data(), chunkPages)) {
            return failed(GuestFault);
        }
        cursor = chunkEnd;
    }
    return 0;
}
int APS5_VABI mincore_nid_postfix(const void* address, std::size_t length, char* vec) {
    return mincore_nid_no_patch(address, length, vec);
}


}
