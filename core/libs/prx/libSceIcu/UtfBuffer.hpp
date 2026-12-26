#pragma once
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>

namespace Icu {

template <typename T, std::size_t StackBytes = 4096>
class SmallBuffer {
public:
    static constexpr std::size_t StackCapacity = StackBytes / sizeof(T);
    static_assert(StackCapacity > 0);

    SmallBuffer() noexcept = default;
    SmallBuffer(const SmallBuffer&) = delete;
    SmallBuffer& operator=(const SmallBuffer&) = delete;

    T* Data() noexcept { return data_; }
    const T* Data() const noexcept { return data_; }
    std::size_t Size() const noexcept { return size_; }
    std::size_t Capacity() const noexcept { return capacity_; }
    bool Empty() const noexcept { return size_ == 0; }
    void SetSize(std::size_t size) noexcept { size_ = size; }

    void ReserveForWrite(std::size_t needed) {
        if (needed <= capacity_) return;
        heap_ = std::make_unique_for_overwrite<T[]>(needed);
        data_ = heap_.get();
        capacity_ = needed;
    }

    void EnsureCapacityBytes(std::size_t neededUnits, std::size_t preserveBytes, std::size_t capLimit = 0) {
        if (neededUnits <= capacity_) return;
        std::size_t next = capacity_;
        while (next < neededUnits) {
            next = next > std::numeric_limits<std::size_t>::max() / 2 ? neededUnits : next * 2;
        }
        if (capLimit != 0 && capLimit >= neededUnits && next > capLimit) {
            next = capLimit;
        }
        auto nextHeap = std::make_unique_for_overwrite<T[]>(next);
        if (preserveBytes != 0) {
            std::memcpy(nextHeap.get(), data_, preserveBytes);
        }
        heap_ = std::move(nextHeap);
        data_ = heap_.get();
        capacity_ = next;
    }

private:
    alignas(T) T stack_[StackCapacity];
    std::unique_ptr<T[]> heap_;
    T* data_ = stack_;
    std::size_t size_ = 0;
    std::size_t capacity_ = StackCapacity;
};

template <typename T, std::size_t StackBytes = 4096>
bool ReadGuestSource(const T* source, std::int32_t length, SmallBuffer<T, StackBytes>& out) {
    if (length == 0) {
        out.SetSize(0);
        return true;
    }
    constexpr std::uintptr_t Page = 0x1000;
    const auto baseAddr = reinterpret_cast<std::uintptr_t>(source);
    if (length > 0) {
        const std::size_t totalUnits = static_cast<std::size_t>(length);
        if (totalUnits > std::numeric_limits<std::size_t>::max() / sizeof(T)) return false;
        const std::size_t totalBytes = totalUnits * sizeof(T);
        if (totalUnits <= out.Capacity()) {
            const int saved = errno;
            const bool ok = GuestCopyIn_nid_no_patch(out.Data(), source, totalBytes);
            errno = saved;
            if (!ok) return false;
            out.SetSize(totalUnits);
            return true;
        }
        std::size_t copiedBytes = (std::min)(totalBytes, (std::min)(Page - baseAddr % Page, out.Capacity() * sizeof(T)));
        if (copiedBytes > 0) {
            const int saved = errno;
            const bool ok = GuestCopyIn_nid_no_patch(out.Data(), source, copiedBytes);
            errno = saved;
            if (!ok) return false;
        }
        std::size_t stepBytes = 16384;
        while (copiedBytes < totalBytes) {
            const std::size_t chunk = (std::min)(stepBytes, totalBytes - copiedBytes);
            const std::size_t neededUnits = (copiedBytes + chunk + sizeof(T) - 1) / sizeof(T);
            out.EnsureCapacityBytes(neededUnits, copiedBytes, totalUnits);
            auto* dstBytes = reinterpret_cast<unsigned char*>(out.Data());
            const int saved = errno;
            const bool ok = GuestCopyIn_nid_no_patch(
                dstBytes + copiedBytes, reinterpret_cast<const void*>(baseAddr + copiedBytes), chunk);
            errno = saved;
            if (!ok) return false;
            copiedBytes += chunk;
            if (stepBytes < (std::size_t{1} << 20)) stepBytes *= 2;
        }
        out.SetSize(totalUnits);
        return true;
    }

    std::size_t copiedBytes = 0;
    std::size_t scannedBytes = 0;
    for (;;) {
        const std::size_t pageRemain = Page - (baseAddr + copiedBytes) % Page;
        const std::size_t chunkBytes = copiedBytes == 0 ? (std::min)(pageRemain, std::size_t{512}) : pageRemain;
        const std::size_t neededUnits = (copiedBytes + chunkBytes + sizeof(T) - 1) / sizeof(T);
        out.EnsureCapacityBytes(neededUnits, copiedBytes);
        auto* dstBytes = reinterpret_cast<unsigned char*>(out.Data());
        const int saved = errno;
        const bool ok = GuestCopyIn_nid_no_patch(
            dstBytes + copiedBytes, reinterpret_cast<const void*>(baseAddr + copiedBytes), chunkBytes);
        errno = saved;
        if (!ok) return false;
        copiedBytes += chunkBytes;
        if constexpr (sizeof(T) == 1) {
            const void* found = std::memchr(dstBytes + scannedBytes, 0, copiedBytes - scannedBytes);
            if (found) {
                const auto pos = static_cast<std::size_t>(static_cast<const unsigned char*>(found) - dstBytes);
                out.SetSize(pos);
                return true;
            }
            scannedBytes = copiedBytes;
        } else {
            if (scannedBytes % sizeof(T) == 0 && copiedBytes % sizeof(T) == 0) {
                const T* units = out.Data();
                const std::size_t endUnit = copiedBytes / sizeof(T);
                for (std::size_t u = scannedBytes / sizeof(T); u < endUnit; ++u) {
                    if (units[u] == 0) {
                        out.SetSize(u);
                        return true;
                    }
                }
                scannedBytes = copiedBytes;
            } else {
                for (; scannedBytes + sizeof(T) <= copiedBytes; scannedBytes += sizeof(T)) {
                    T unit{};
                    std::memcpy(&unit, dstBytes + scannedBytes, sizeof(T));
                    if (unit == 0) {
                        out.SetSize(scannedBytes / sizeof(T));
                        return true;
                    }
                }
            }
        }
    }
}

}
