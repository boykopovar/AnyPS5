#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <limits>
#include <memory>
#include <stdexcept>

namespace {

using WideCharacter = std::uint16_t;

struct StringStorage {
    std::size_t allocationAndFlag;
    std::size_t size;
    std::uintptr_t dataAddress;
};

static_assert(sizeof(StringStorage) == 24);
static_assert(offsetof(StringStorage, size) == 8 && offsetof(StringStorage, dataAddress) == 16);

constexpr std::size_t ShortCapacity = 10;
constexpr std::size_t LongFlag = 1;
constexpr std::size_t MaximumCapacity = std::numeric_limits<std::size_t>::max() / sizeof(WideCharacter) - 8;
constexpr std::size_t GrowthCutoff = MaximumCapacity / 2 - 9;
constexpr std::size_t AllocationMask = 3;

}

extern "C" void APS5_VABI _ZNSt3__112basic_stringIwNS_11char_traitsIwEENS_9allocatorIwEEE9__grow_byEmmmmmm_nid_postfix(
    void* self, std::size_t oldCapacity, std::size_t growth, std::size_t oldSize,
    std::size_t prefix, std::size_t erased, std::size_t inserted) {
    if (oldCapacity > MaximumCapacity || growth > MaximumCapacity - oldCapacity)
        _ZSt14_Xlength_errorPKc_nid_postfix("basic_string");

    if (reinterpret_cast<std::uintptr_t>(self) % alignof(StringStorage) != 0)
        throw std::invalid_argument("libc++ wide string growth: misaligned string");

    StringStorage storage{};
    if (!GuestCopyIn_nid_no_patch(&storage, self, sizeof(storage)))
        throw std::invalid_argument("libc++ wide string growth: unreadable string");
    const StringStorage previous = storage;

    const bool heapBacked = (storage.allocationAndFlag & LongFlag) != 0;
    const auto oldAllocation = storage.allocationAndFlag & ~LongFlag;
    const bool invalidCapacity = heapBacked
        ? oldAllocation <= ShortCapacity || oldCapacity != oldAllocation - 1 || storage.dataAddress == 0
        : oldCapacity != ShortCapacity;
    if (invalidCapacity || oldSize > oldCapacity || prefix > oldSize || erased > oldSize - prefix)
        throw std::invalid_argument("libc++ wide string growth: invalid source range");

    auto allocation = MaximumCapacity;
    if (oldCapacity <= GrowthCutoff) {
        const auto requested = std::max(oldCapacity + growth, 2 * oldCapacity);
        allocation = (requested | AllocationMask) + 1;
    }
    const auto preserved = oldSize - erased;
    if (preserved >= allocation || inserted >= allocation - preserved)
        throw std::invalid_argument("libc++ wide string growth: invalid destination range");

    auto* const oldData = reinterpret_cast<std::byte*>(storage.dataAddress);
    const auto* const source = heapBacked
        ? oldData
        : reinterpret_cast<const std::byte*>(&storage) + sizeof(WideCharacter);
    if (heapBacked && !GuestReadable_nid_no_patch(source, oldSize * sizeof(WideCharacter)))
        throw std::invalid_argument("libc++ wide string growth: unreadable source range");

    if (!GuestWritable_nid_no_patch(self, sizeof(storage)))
        throw std::invalid_argument("libc++ wide string growth: unwritable string");

    const auto bytes = allocation * sizeof(WideCharacter);
    std::unique_ptr<WideCharacter, decltype(&_ZdlPv_nid_postfix)> data{
        static_cast<WideCharacter*>(_Znwm_nid_postfix(bytes)), &_ZdlPv_nid_postfix,
    };
    const GuestArena::HostWrite dataAccess(data.get(), bytes);
    if (!dataAccess.Open() || !GuestWritable_nid_no_patch(data.get(), bytes))
        throw std::invalid_argument("libc++ wide string growth: unwritable replacement");
    StringStorage current{};
    if (!GuestCopyIn_nid_no_patch(&current, self, sizeof(current)) ||
        std::memcmp(&current, &storage, sizeof(current)) != 0)
        throw std::invalid_argument("libc++ wide string growth: string changed during allocation");

    const auto suffix = oldSize - prefix - erased;
    if (!GuestCopyIn_nid_no_patch(data.get(), source, prefix * sizeof(WideCharacter)) ||
        !GuestCopyIn_nid_no_patch(data.get() + prefix + inserted, source + (prefix + erased) * sizeof(WideCharacter),
                                 suffix * sizeof(WideCharacter)))
        throw std::invalid_argument("libc++ wide string growth: unreadable characters");

    if (!GuestWritable_nid_no_patch(self, sizeof(storage)))
        throw std::invalid_argument("libc++ wide string growth: unwritable string");

    const std::size_t newAllocationAndFlag = allocation | LongFlag;
    const std::uintptr_t newDataAddress = reinterpret_cast<std::uintptr_t>(data.get());
    const auto storeField = [&](std::size_t offset, std::size_t value) {
        auto* const field = reinterpret_cast<unsigned char*>(self) + offset;
        const GuestArena::HostWrite access(field, sizeof(value));
        if (!access.Open() || !GuestWritable_nid_no_patch(field, sizeof(value))) return false;
        std::atomic_ref<std::size_t> slot(*reinterpret_cast<std::size_t*>(field));
        slot.store(value, std::memory_order_release);
        return true;
    };
    const auto flagIsPrevious = [&] {
        std::size_t currentFlag = 0;
        try {
            if (!GuestCopyIn_nid_no_patch(&currentFlag,
                    reinterpret_cast<unsigned char*>(self) + offsetof(StringStorage, allocationAndFlag), sizeof(currentFlag)))
                return false;
        } catch (const std::exception&) {
            return false;
        }
        return currentFlag == previous.allocationAndFlag;
    };
    bool flagPublished = false;
    const auto restorePrevious = [&] {
        bool restored = false;
        try {
            restored = storeField(offsetof(StringStorage, allocationAndFlag), previous.allocationAndFlag);
        } catch (const std::exception&) {
            restored = false;
        }
        if (!restored && flagPublished && !flagIsPrevious()) return;
        bool pointerRestored = false;
        try {
            pointerRestored = storeField(offsetof(StringStorage, dataAddress), previous.dataAddress);
        } catch (const std::exception&) {
            pointerRestored = false;
        }
        if (restored && !pointerRestored) {
            std::uintptr_t current = 0;
            bool readable = false;
            try {
                readable = GuestCopyIn_nid_no_patch(&current,
                    reinterpret_cast<unsigned char*>(self) + offsetof(StringStorage, dataAddress), sizeof(current));
            } catch (const std::exception&) {
                readable = false;
            }
            if (readable && current == newDataAddress) {
                bool sizeWritten = true;
                if ((previous.allocationAndFlag & LongFlag) == 0) {
                    try {
                        sizeWritten = storeField(offsetof(StringStorage, size), oldSize);
                    } catch (const std::exception&) {
                        sizeWritten = false;
                    }
                }
                if (sizeWritten) {
                    try {
                        flagPublished = storeField(offsetof(StringStorage, allocationAndFlag), newAllocationAndFlag);
                    } catch (const std::exception&) {
                        flagPublished = false;
                    }
                }
            }
        }
    };
    const auto replacementReferenced = [&] {
        std::uintptr_t current = 0;
        try {
            if (!GuestCopyIn_nid_no_patch(&current, reinterpret_cast<unsigned char*>(self) + offsetof(StringStorage, dataAddress),
                                          sizeof(current)))
                return true;
        } catch (const std::exception&) {
            return true;
        }
        if (current == newDataAddress)
            return !((previous.allocationAndFlag & LongFlag) == 0 && (!flagPublished || flagIsPrevious()));
        return current != previous.dataAddress;
    };
    try {
        if (!storeField(offsetof(StringStorage, dataAddress), newDataAddress))
            throw std::invalid_argument("libc++ wide string growth: unwritable string");
        flagPublished = storeField(offsetof(StringStorage, allocationAndFlag), newAllocationAndFlag);
        if (!flagPublished)
            throw std::invalid_argument("libc++ wide string growth: unwritable string");
    } catch (...) {
        restorePrevious();
        if (replacementReferenced()) data.release();
        throw;
    }
    if (heapBacked) {
        try {
            _ZdlPv_nid_postfix(oldData);
        } catch (...) {
            restorePrevious();
            if (replacementReferenced()) data.release();
            throw;
        }
    }
    data.release();
}
