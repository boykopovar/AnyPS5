#include "prx/libSceUsbd/include/Api.hpp"
#include <cstdint>
#include <cstddef>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/PreciseWait.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"

#include <libusb.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <climits>
#include <cerrno>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

constexpr std::int32_t SCE_USBD_ERROR_INVALID_ARG = static_cast<std::int32_t>(0x80240002);
constexpr std::int32_t SCE_USBD_ERROR_NOT_FOUND = static_cast<std::int32_t>(0x80240005);
constexpr std::int32_t SCE_USBD_ERROR_OTHER = static_cast<std::int32_t>(0x802400FF);
constexpr std::uint8_t TRANSFER_TYPE_CONTROL = 0;
constexpr std::uint8_t TRANSFER_TYPE_ISOCHRONOUS = 1;
constexpr std::uint8_t TRANSFER_TYPE_BULK = 2;
constexpr std::uint8_t TRANSFER_TYPE_INTERRUPT = 3;
constexpr std::int32_t CONTROL_SETUP_SIZE = 8;
constexpr std::uint8_t SUPPORTED_TRANSFER_FLAGS = LIBUSB_TRANSFER_SHORT_NOT_OK | LIBUSB_TRANSFER_ADD_ZERO_PACKET;
constexpr std::uint16_t STRING_DESCRIPTOR_SIZE = 255;
constexpr std::size_t HID_REPORT_ID_SLACK = 1;
constexpr std::uint32_t STRING_DESCRIPTOR_TIMEOUT = 1000;

static_assert(offsetof(UsbdTransfer, timeout) == 12 && offsetof(UsbdTransfer, callback) == 32 && offsetof(UsbdTransfer, numIsoPackets) == 56 && offsetof(UsbdTransfer, isoPacketDescriptors) == 60);
static_assert(sizeof(libusb_device_descriptor) == 18);
static_assert(sizeof(libusb_config_descriptor) == 40 && offsetof(libusb_config_descriptor, interface) == 16 && offsetof(libusb_config_descriptor, extra) == 24 && offsetof(libusb_config_descriptor, extra_length) == 32);
static_assert(sizeof(libusb_interface) == 16 && offsetof(libusb_interface, num_altsetting) == 8);
static_assert(sizeof(libusb_interface_descriptor) == 40 && offsetof(libusb_interface_descriptor, endpoint) == 16 && offsetof(libusb_interface_descriptor, extra) == 24 && offsetof(libusb_interface_descriptor, extra_length) == 32);
static_assert(sizeof(libusb_endpoint_descriptor) == 32 && offsetof(libusb_endpoint_descriptor, wMaxPacketSize) == 4 && offsetof(libusb_endpoint_descriptor, extra) == 16 && offsetof(libusb_endpoint_descriptor, extra_length) == 24);
static_assert(sizeof(libusb_iso_packet_descriptor) == sizeof(UsbdIsoPacketDescriptor));

inline std::size_t MixPtr(std::uintptr_t x) noexcept {
    x ^= x >> 33;
    x *= 0xff51afd7ed558ccduLL;
    x ^= x >> 33;
    return static_cast<std::size_t>(x);
}

template <typename K, typename V>
class FlatPtrMap {
public:
    struct Slot {
        K key = nullptr;
        V value{};
    };

    V* Find(std::type_identity_t<K> key) noexcept {
        if (slots.empty() || key == nullptr) return nullptr;
        const std::size_t mask = slots.size() - 1;
        std::size_t index = Hash(key) & mask;
        for (;;) {
            auto& slot = slots[index];
            if (slot.key == key) return &slot.value;
            if (slot.key == nullptr) return nullptr;
            index = (index + 1) & mask;
        }
    }

    const V* Find(std::type_identity_t<K> key) const noexcept {
        if (slots.empty() || key == nullptr) return nullptr;
        const std::size_t mask = slots.size() - 1;
        std::size_t index = Hash(key) & mask;
        for (;;) {
            const auto& slot = slots[index];
            if (slot.key == key) return &slot.value;
            if (slot.key == nullptr) return nullptr;
            index = (index + 1) & mask;
        }
    }

    V& EmplaceOrGet(std::type_identity_t<K> key, const V& initial) {
        if ((count + 1) * 10 >= slots.size() * 7) Reserve(slots.empty() ? 64 : slots.size() * 2);
        const std::size_t mask = slots.size() - 1;
        std::size_t index = Hash(key) & mask;
        for (;;) {
            auto& slot = slots[index];
            if (slot.key == key) return slot.value;
            if (slot.key == nullptr) {
                slot.key = key;
                slot.value = initial;
                ++count;
                return slot.value;
            }
            index = (index + 1) & mask;
        }
    }

    bool Erase(std::type_identity_t<K> key) noexcept {
        if (slots.empty() || key == nullptr) return false;
        const std::size_t mask = slots.size() - 1;
        std::size_t index = Hash(key) & mask;
        for (;;) {
            if (slots[index].key == nullptr) return false;
            if (slots[index].key == key) break;
            index = (index + 1) & mask;
        }
        --count;
        std::size_t hole = index;
        for (;;) {
            index = (index + 1) & mask;
            const K nextKey = slots[index].key;
            if (nextKey == nullptr) {
                slots[hole] = Slot{};
                return true;
            }
            const std::size_t ideal = Hash(nextKey) & mask;
            if (((hole - ideal) & mask) < ((index - ideal) & mask)) {
                slots[hole] = slots[index];
                hole = index;
            }
        }
    }

    template <typename TFunc>
    bool AnyOf(TFunc&& func) const {
        for (const auto& slot : slots) {
            if (slot.key != nullptr && func(slot.key, slot.value)) return true;
        }
        return false;
    }

private:
    static std::size_t Hash(K key) noexcept {
        return MixPtr(reinterpret_cast<std::uintptr_t>(key));
    }

    void Reserve(std::size_t capacity) {
        std::vector<Slot> grown(capacity);
        const std::size_t mask = capacity - 1;
        for (const auto& slot : slots) {
            if (slot.key == nullptr) continue;
            std::size_t index = Hash(slot.key) & mask;
            while (grown[index].key != nullptr) index = (index + 1) & mask;
            grown[index] = slot;
        }
        slots = std::move(grown);
    }

    std::vector<Slot> slots;
    std::size_t count = 0;
};

struct HandleEntry {
    libusb_device_handle* handle = nullptr;
    std::uint32_t claimed = 0;
};

struct TransferEntry {
    std::int32_t isoCapacity = 0;
    bool allocated = false;
    libusb_transfer* host = nullptr;
};

template <typename T>
bool SwapEraseValue(std::vector<T>& items, const std::type_identity_t<T>& value) {
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (items[i] == value) {
            items[i] = std::move(items.back());
            items.pop_back();
            return true;
        }
    }
    return false;
}

template <typename K, typename V>
std::pair<K, V>* FindPair(std::vector<std::pair<K, V>>& items, const std::type_identity_t<K>& key) {
    for (auto& item : items) {
        if (item.first == key) return &item;
    }
    return nullptr;
}

template <typename K, typename V>
const std::pair<K, V>* FindPair(const std::vector<std::pair<K, V>>& items, const std::type_identity_t<K>& key) {
    for (const auto& item : items) {
        if (item.first == key) return &item;
    }
    return nullptr;
}

HandleEntry* FindHandle(std::vector<HandleEntry>& handles, libusb_device_handle* handle) {
    for (auto& entry : handles) {
        if (entry.handle == handle) return &entry;
    }
    return nullptr;
}

struct UsbdState {
    std::mutex mutex;
    libusb_context* context = nullptr;
    std::uint32_t initCount = 0;
    std::vector<std::pair<libusb_device*, std::uint32_t>> devices;
    std::vector<libusb_device**> lists;
    std::vector<HandleEntry> handles;
    std::vector<libusb_config_descriptor*> configs;
    FlatPtrMap<const UsbdTransfer*, TransferEntry> transfers;
    std::size_t inFlightCount = 0;
};

UsbdState& State() {
    static auto* state = new UsbdState();
    return *state;
}

void* g_emptyDeviceList[1] = {nullptr};

std::string AbsentDevice(const char* function) {
    return std::string(function) + ": the device was not returned by sceUsbdGetDeviceList or was already released";
}

std::string UnopenedHandle(const char* function) {
    return std::string(function) + ": the handle was not returned by sceUsbdOpen or was already closed";
}

std::string UnallocatedTransfer(const char* function) {
    return std::string(function) + ": the transfer was not returned by sceUsbdAllocTransfer or was already freed";
}

std::int32_t ToGuestError(int result) {
    if (result >= 0) return result;
    if (result == LIBUSB_ERROR_OTHER) return SCE_USBD_ERROR_OTHER;
    return static_cast<std::int32_t>(0x80240000u - static_cast<std::uint32_t>(result));
}

std::int32_t IsoCapacity(const UsbdState& state, const UsbdTransfer* transfer) {
    const auto* found = state.transfers.Find(transfer);
    return found != nullptr && found->allocated ? found->isoCapacity : 0;
}

bool IsKnownDevice(const UsbdState& state, libusb_device* device) {
    return FindPair(state.devices, device) != nullptr ||
           std::any_of(state.handles.begin(), state.handles.end(), [device](const HandleEntry& entry) { return libusb_get_device(entry.handle) == device; });
}

libusb_device* KnownDevice(void* device, const char* function) {
    auto& state = State();
    std::lock_guard lock(state.mutex);
    auto* host = static_cast<libusb_device*>(device);
    if (!IsKnownDevice(state, host)) throw std::runtime_error(AbsentDevice(function));
    return host;
}

void RequireAllocatedTransfer(const UsbdState& state, const UsbdTransfer* transfer, const char* function) {
    if (transfer == nullptr) throw std::runtime_error(std::string(function) + ": null transfer");
    const auto* found = state.transfers.Find(transfer);
    if (found == nullptr || !found->allocated) throw std::runtime_error(UnallocatedTransfer(function));
}

void RequireAllocatedTransfer(const UsbdTransfer* transfer, const char* function) {
    auto& state = State();
    std::lock_guard lock(state.mutex);
    RequireAllocatedTransfer(state, transfer, function);
}

libusb_device_handle* KnownHandle(void* deviceHandle, const char* function) {
    auto& state = State();
    std::lock_guard lock(state.mutex);
    auto* host = static_cast<libusb_device_handle*>(deviceHandle);
    if (FindHandle(state.handles, host) == nullptr) throw std::runtime_error(UnopenedHandle(function));
    return host;
}

void AddDeviceReference(UsbdState& state, libusb_device* device) {
    if (auto* entry = FindPair(state.devices, device)) {
        ++entry->second;
    } else {
        state.devices.emplace_back(device, 1u);
    }
}

void DropDeviceReference(UsbdState& state, libusb_device* device) {
    for (std::size_t i = 0; i < state.devices.size(); ++i) {
        if (state.devices[i].first == device) {
            if (--state.devices[i].second == 0) {
                state.devices[i] = std::move(state.devices.back());
                state.devices.pop_back();
            }
            return;
        }
    }
    throw std::runtime_error(AbsentDevice("sceUsbdUnrefDevice"));
}

struct UsbdEvents {
    std::mutex lock;
    TimedWait::Condition changed;
    std::atomic<std::thread::id> owner{};
    std::atomic<std::thread::id> handler{};
    std::atomic<std::uint64_t> completions{0};
};

UsbdEvents& Events() {
    static auto* events = new UsbdEvents();
    return *events;
}

bool ValidTimeout(const UsbdTimeval* timeout) {
    return timeout == nullptr || (timeout->seconds >= 0 && timeout->seconds <= INT_MAX && timeout->microseconds >= 0 && timeout->microseconds < 1000000);
}

constexpr std::size_t TransferHeaderBytes = offsetof(UsbdTransfer, isoPacketDescriptors);

UsbdTransfer LoadTransferHeader(const UsbdTransfer* transfer, const char* function) {
    UsbdTransfer copy{};
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&copy, transfer, TransferHeaderBytes);
    errno = savedErrno;
    if (!copied) throw std::runtime_error(std::string(function) + ": unreadable transfer");
    return copy;
}

void StoreTransferHeader(UsbdTransfer* transfer, const UsbdTransfer& copy, const char* function) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(transfer, &copy, TransferHeaderBytes);
    errno = savedErrno;
    if (!copied) throw std::runtime_error(std::string(function) + ": unwritable transfer");
}

std::uint8_t* IsoPacketDescriptorsAt(UsbdTransfer* transfer) {
    return reinterpret_cast<std::uint8_t*>(transfer) + TransferHeaderBytes;
}

const UsbdTimeval* CopyGuestTimeout(const UsbdTimeval* timeout, UsbdTimeval& copy, const char* function) {
    if (timeout == nullptr) return nullptr;
    if (!GuestCopyIn_nid_no_patch(&copy, timeout, sizeof(copy))) throw std::runtime_error(std::string(function) + ": an unreadable timeout has no known result");
    return &copy;
}

void AcquireEvents(UsbdEvents& events, const char* function) {
    const auto self = std::this_thread::get_id();
    if (events.owner.load() == self) throw std::runtime_error(std::string(function) + ": this thread already holds the event lock");
    events.lock.lock();
    events.owner.store(self);
}

void RequireEventLock(UsbdEvents& events, const char* function) {
    if (events.owner.load() != std::this_thread::get_id()) throw std::runtime_error(std::string(function) + ": this thread does not hold the event lock");
}

void ReleaseEvents(UsbdEvents& events, const char* function) {
    RequireEventLock(events, function);
    events.owner.store(std::thread::id{});
    events.lock.unlock();
}

void LockEventsAndClaim(UsbdEvents& events, const char* function) {
    AcquireEvents(events, function);
    if (events.handler.load() == std::thread::id{}) events.handler.store(std::this_thread::get_id());
}

void UnlockEventsAndRelease(UsbdEvents& events, const char* function) {
    RequireEventLock(events, function);
    if (events.handler.load() == std::this_thread::get_id()) {
        events.handler.store(std::thread::id{});
        events.changed.NotifyAll();
    }
    ReleaseEvents(events, function);
}

struct UsbdWaitExit {
    UsbdEvents* events;
    std::thread::id self;
    std::unique_lock<std::mutex>* lock;
};

void ReleaseHandlerOnThreadExit(void* raw) {
    auto* context = static_cast<UsbdWaitExit*>(raw);
    if (context->lock->owns_lock()) context->lock->unlock();
    auto& events = *context->events;
    const std::lock_guard lock(events.lock);
    if (events.handler.load() != context->self) return;
    events.handler.store(std::thread::id{});
    events.changed.NotifyAll();
}

int WaitForChange(UsbdEvents& events, const UsbdTimeval* timeout) {
    const auto self = std::this_thread::get_id();
    std::unique_lock guard(events.lock, std::adopt_lock);
    events.owner.store(std::thread::id{});
    UsbdWaitExit exitContext{&events, self, &guard};
    TimedWait::ThreadExitCleanup exitCleanup;
    exitCleanup.Register(ReleaseHandlerOnThreadExit, &exitContext);
    bool timedOut = false;
    if (timeout == nullptr) {
        events.changed.Wait(guard);
    } else {
        const auto micros = static_cast<std::uint64_t>(timeout->seconds) * 1000000ULL + static_cast<std::uint64_t>(timeout->microseconds);
        timedOut = !events.changed.WaitUntil(guard, TimedWait::DeadlineNanos(micros));
    }
    exitCleanup.Unregister();
    guard.release();
    events.owner.store(self);
    if (events.handler.load() == std::thread::id{}) events.handler.store(self);
    return timedOut ? 1 : 0;
}

libusb_context* CurrentContext();

int HandleAsHandler(UsbdEvents& events, const UsbdTimeval* timeout) {
    const auto self = std::this_thread::get_id();
    const auto before = events.completions.load();
    events.owner.store(std::thread::id{});
    events.lock.unlock();
    libusb_context* context = CurrentContext();
    int result = 0;
    if (timeout != nullptr && context == nullptr) {
        const auto micros = static_cast<unsigned long long>(timeout->seconds) * 1000000ULL + static_cast<unsigned long long>(timeout->microseconds);
        PreciseSleepUs(micros);
    } else if (timeout != nullptr) {
        timeval host{};
        host.tv_sec = static_cast<decltype(host.tv_sec)>(timeout->seconds);
        host.tv_usec = static_cast<decltype(host.tv_usec)>(timeout->microseconds);
        result = libusb_handle_events_timeout_completed(context, &host, nullptr);
    } else {
        while (result == 0 && events.completions.load() == before) {
            if (context == nullptr) {
#ifdef _WIN32
                PreciseSleepUs(100000);
#else
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
#endif
            } else {
                timeval slice{};
                slice.tv_sec = 1;
                result = libusb_handle_events_timeout_completed(context, &slice, nullptr);
            }
        }
    }
    events.lock.lock();
    events.owner.store(self);
    events.changed.NotifyAll();
    return result;
}

std::int32_t HandleEventsLocked(UsbdEvents& events, const UsbdTimeval* timeout) {
    if (events.handler.load() == std::this_thread::get_id()) return ToGuestError(HandleAsHandler(events, timeout));
    return WaitForChange(events, timeout) != 0 ? ToGuestError(LIBUSB_ERROR_TIMEOUT) : 0;
}

void LIBUSB_CALL CompleteTransfer(libusb_transfer* host) {
    auto* guest = static_cast<UsbdTransfer*>(host->user_data);
    guest->status = host->status;
    guest->actualLength = host->actual_length;
    for (int packet = 0; packet < host->num_iso_packets; ++packet) {
        guest->isoPacketDescriptors[packet].actualLength = host->iso_packet_desc[packet].actual_length;
        guest->isoPacketDescriptors[packet].status = host->iso_packet_desc[packet].status;
    }
    {
        auto& state = State();
        std::lock_guard lock(state.mutex);
        if (auto* entry = state.transfers.Find(guest); entry != nullptr && entry->host != nullptr) {
            entry->host = nullptr;
            --state.inFlightCount;
            if (!entry->allocated) state.transfers.Erase(guest);
        }
    }
    libusb_free_transfer(host);
    Events().completions.fetch_add(1);
    if (guest->callback != nullptr) guest->callback(guest);
}

libusb_context* CurrentContext() {
    auto& state = State();
    std::lock_guard lock(state.mutex);
    return state.context;
}

int MaxPacketSize(libusb_device* device, std::uint8_t endpoint) {
    libusb_config_descriptor* config = nullptr;
    const int result = libusb_get_active_config_descriptor(device, &config);
    if (result < 0) return result;
    int size = LIBUSB_ERROR_NOT_FOUND;
    for (int index = 0; index < config->bNumInterfaces && size == LIBUSB_ERROR_NOT_FOUND; ++index) {
        const auto& entry = config->interface[index];
        for (int alternate = 0; alternate < entry.num_altsetting && size == LIBUSB_ERROR_NOT_FOUND; ++alternate) {
            const auto& setting = entry.altsetting[alternate];
            for (int item = 0; item < setting.bNumEndpoints; ++item) {
                if (setting.endpoint[item].bEndpointAddress == endpoint) {
                    size = setting.endpoint[item].wMaxPacketSize;
                    break;
                }
            }
        }
    }
    libusb_free_config_descriptor(config);
    return size;
}

bool RequestStringDescriptor(libusb_device_handle* handle, std::uint8_t descriptorIndex, std::uint16_t languageId, std::uint8_t* descriptor) {
    std::memset(descriptor, 0, STRING_DESCRIPTOR_SIZE);
    const auto value = static_cast<std::uint16_t>(LIBUSB_DT_STRING << 8 | descriptorIndex);
    const int result = libusb_control_transfer(handle, LIBUSB_ENDPOINT_IN, LIBUSB_REQUEST_GET_DESCRIPTOR, value, languageId, descriptor, STRING_DESCRIPTOR_SIZE, STRING_DESCRIPTOR_TIMEOUT);
    return result >= 0 && descriptor[1] == LIBUSB_DT_STRING;
}

bool GuestOutputWritable(void* destination, std::size_t bytes) {
    const GuestArena::HostWrite write(destination, bytes);
    return write.Open() && GuestWritable_nid_no_patch(destination, bytes);
}

bool GuestTransferDataUsable(std::uint8_t endpoint, std::uint8_t* data, std::int32_t length) {
    if (length <= 0) return true;
    const auto bytes = static_cast<std::size_t>(length);
    if ((endpoint & LIBUSB_ENDPOINT_IN) != 0) return GuestOutputWritable(data, bytes);
    std::array<std::uint8_t, 4096> chunk{};
    for (std::size_t offset = 0; offset < bytes; offset += chunk.size()) {
        if (!GuestCopyIn_nid_no_patch(chunk.data(), data + offset, std::min(chunk.size(), bytes - offset))) return false;
    }
    return true;
}

using SyncTransferFunction = int (LIBUSB_CALL*)(libusb_device_handle*, unsigned char, unsigned char*, int, int*, unsigned int);

std::int32_t TransferThroughHostCopy(SyncTransferFunction transfer, libusb_device_handle* handle, std::uint8_t endpoint, std::uint8_t* data, std::int32_t length, std::int32_t& moved, std::uint32_t timeout) {
    const std::int32_t requested = std::max(length, 0);
    const std::unique_ptr<std::uint8_t[]> host(new (std::nothrow) std::uint8_t[static_cast<std::size_t>(requested) + HID_REPORT_ID_SLACK]);
    if (host == nullptr) return ToGuestError(LIBUSB_ERROR_NO_MEM);
    const bool deviceToHost = (endpoint & LIBUSB_ENDPOINT_IN) != 0;
    if (!deviceToHost && requested > 0 && !GuestCopyIn_nid_no_patch(host.get(), data, static_cast<std::size_t>(requested))) return SCE_USBD_ERROR_INVALID_ARG;
    int hostMoved = 0;
    const int result = transfer(handle, endpoint, host.get(), length, &hostMoved, timeout);
    const std::int32_t received = std::clamp(hostMoved, 0, requested);
    moved = received;
    if (deviceToHost && received > 0 && !GuestCopyOut_nid_no_patch(data, host.get(), static_cast<std::size_t>(received))) return SCE_USBD_ERROR_INVALID_ARG;
    return ToGuestError(result);
}

}

extern "C" {

std::int32_t APS5_VABI sceUsbdInit() {
    auto& state = State();
    std::lock_guard lock(state.mutex);
    if (state.initCount == 0) {
        libusb_context* context = nullptr;
        if (libusb_init_context(&context, nullptr, 0) == 0) state.context = context;
    }
    ++state.initCount;
    return 0;
}

void APS5_VABI sceUsbdExit() {
    auto& state = State();
    std::lock_guard lock(state.mutex);
    if (state.initCount == 0 || --state.initCount != 0) return;
    if (state.inFlightCount != 0) throw std::runtime_error(std::string(__func__) + ": transfers are still in flight");
    for (const auto& entry : state.handles) libusb_close(entry.handle);
    for (auto* config : state.configs) libusb_free_config_descriptor(config);
    for (auto* list : state.lists) libusb_free_device_list(list, 0);
    for (const auto& [device, references] : state.devices) {
        for (std::uint32_t reference = 0; reference < references; ++reference) libusb_unref_device(device);
    }
    state.handles.clear();
    state.configs.clear();
    state.lists.clear();
    state.devices.clear();
    if (state.context != nullptr) libusb_exit(state.context);
    state.context = nullptr;
}

std::int64_t APS5_VABI sceUsbdGetDeviceList(void*** list) {
    if (list == nullptr) return SCE_USBD_ERROR_INVALID_ARG;
    if (!GuestOutputWritable(list, sizeof(*list))) return SCE_USBD_ERROR_INVALID_ARG;
    auto& state = State();
    std::lock_guard lock(state.mutex);
    if (state.context == nullptr) {
        void** const empty = g_emptyDeviceList;
        if (!GuestCopyOut_nid_no_patch(list, &empty, sizeof(empty))) return SCE_USBD_ERROR_INVALID_ARG;
        return 0;
    }
    libusb_device** devices = nullptr;
    const ssize_t count = libusb_get_device_list(state.context, &devices);
    if (count < 0) return ToGuestError(static_cast<int>(count));
    void** const stored = reinterpret_cast<void**>(devices);
    if (!GuestCopyOut_nid_no_patch(list, &stored, sizeof(stored))) {
        libusb_free_device_list(devices, 1);
        return SCE_USBD_ERROR_INVALID_ARG;
    }
    for (ssize_t index = 0; index < count; ++index) AddDeviceReference(state, devices[index]);
    state.lists.push_back(devices);
    return count;
}

void APS5_VABI sceUsbdFreeDeviceList(void** list, std::int32_t unrefDevices) {
    if (list == nullptr || list == g_emptyDeviceList) return;
    auto& state = State();
    std::lock_guard lock(state.mutex);
    auto* devices = reinterpret_cast<libusb_device**>(list);
    if (!SwapEraseValue(state.lists, devices)) throw std::runtime_error(std::string(__func__) + ": list was not returned by sceUsbdGetDeviceList");
    if (unrefDevices != 0) {
        for (auto** device = devices; *device != nullptr; ++device) DropDeviceReference(state, *device);
    }
    libusb_free_device_list(devices, unrefDevices);
}

std::int32_t APS5_VABI sceUsbdHandleEventsTimeout(const UsbdTimeval* timeout) {
    if (timeout == nullptr) return SCE_USBD_ERROR_INVALID_ARG;
    UsbdTimeval copy{};
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&copy, timeout, sizeof(copy));
    errno = savedErrno;
    if (!copied || copy.seconds < 0 || copy.microseconds < 0 || copy.microseconds >= 1000000) return SCE_USBD_ERROR_INVALID_ARG;
    if (!ValidTimeout(&copy)) throw std::runtime_error(std::string(__func__) + ": a timeout of more than INT_MAX seconds is not supported");
    auto& events = Events();
    LockEventsAndClaim(events, __func__);
    const std::int32_t result = HandleEventsLocked(events, &copy);
    UnlockEventsAndRelease(events, __func__);
    return result;
}

UsbdTransfer* APS5_VABI sceUsbdAllocTransfer(std::int32_t isoPackets) {
    if (isoPackets < 0) return nullptr;
    const std::size_t size = offsetof(UsbdTransfer, isoPacketDescriptors) + sizeof(UsbdIsoPacketDescriptor) * static_cast<std::size_t>(isoPackets);
    auto* transfer = static_cast<UsbdTransfer*>(std::calloc(1, size));
    if (transfer == nullptr) return nullptr;
    transfer->numIsoPackets = isoPackets;
    auto& state = State();
    std::lock_guard lock(state.mutex);
    auto& entry = state.transfers.EmplaceOrGet(transfer, TransferEntry{});
    entry.isoCapacity = isoPackets;
    entry.allocated = true;
    return transfer;
}

void APS5_VABI sceUsbdFreeTransfer(UsbdTransfer* transfer) {
    if (transfer == nullptr) return;
    {
        auto& state = State();
        std::lock_guard lock(state.mutex);
        if (const auto* entry = state.transfers.Find(transfer); entry != nullptr && entry->host != nullptr) {
            throw std::runtime_error(std::string(__func__) + ": transfer is still in flight");
        }
        state.transfers.Erase(transfer);
    }
    std::free(transfer);
}

void APS5_VABI sceUsbdFillInterruptTransfer(UsbdTransfer* transfer, void* deviceHandle, std::uint8_t endpoint, std::uint8_t* buffer, std::int32_t length, UsbdTransferCallback callback, void* userData, std::uint32_t timeout) {
    RequireAllocatedTransfer(transfer, __func__);
    auto local = LoadTransferHeader(transfer, __func__);
    local.deviceHandle = deviceHandle;
    local.endpoint = endpoint;
    local.type = TRANSFER_TYPE_INTERRUPT;
    local.timeout = timeout;
    local.buffer = buffer;
    local.length = length;
    local.userData = userData;
    local.callback = callback;
    StoreTransferHeader(transfer, local, __func__);
}

void APS5_VABI sceUsbdFillBulkTransfer(UsbdTransfer* transfer, void* deviceHandle, std::uint8_t endpoint, std::uint8_t* buffer, std::int32_t length, UsbdTransferCallback callback, void* userData, std::uint32_t timeout) {
    RequireAllocatedTransfer(transfer, __func__);
    auto local = LoadTransferHeader(transfer, __func__);
    local.deviceHandle = deviceHandle;
    local.endpoint = endpoint;
    local.type = TRANSFER_TYPE_BULK;
    local.timeout = timeout;
    local.buffer = buffer;
    local.length = length;
    local.userData = userData;
    local.callback = callback;
    StoreTransferHeader(transfer, local, __func__);
}

void APS5_VABI sceUsbdFillIsoTransfer(UsbdTransfer* transfer, void* deviceHandle, std::uint8_t endpoint, std::uint8_t* buffer, std::int32_t length, std::int32_t numIsoPackets, UsbdTransferCallback callback, void* userData, std::uint32_t timeout) {
    {
        auto& state = State();
        std::lock_guard lock(state.mutex);
        RequireAllocatedTransfer(state, transfer, __func__);
        if (numIsoPackets > IsoCapacity(state, transfer)) throw std::runtime_error(std::string(__func__) + ": the iso packet count is larger than the transfer was allocated for");
    }
    auto local = LoadTransferHeader(transfer, __func__);
    local.deviceHandle = deviceHandle;
    local.endpoint = endpoint;
    local.type = TRANSFER_TYPE_ISOCHRONOUS;
    local.timeout = timeout;
    local.buffer = buffer;
    local.length = length;
    local.numIsoPackets = numIsoPackets;
    local.userData = userData;
    local.callback = callback;
    StoreTransferHeader(transfer, local, __func__);
}

void APS5_VABI sceUsbdFillControlSetup(std::uint8_t* buffer, std::uint8_t requestType, std::uint8_t request, std::uint16_t value, std::uint16_t index, std::uint16_t length) {
    if (buffer == nullptr) throw std::runtime_error(std::string(__func__) + ": null buffer");
    const std::uint8_t setup[CONTROL_SETUP_SIZE] = {requestType, request, static_cast<std::uint8_t>(value), static_cast<std::uint8_t>(value >> 8),
        static_cast<std::uint8_t>(index), static_cast<std::uint8_t>(index >> 8), static_cast<std::uint8_t>(length), static_cast<std::uint8_t>(length >> 8)};
    if (!GuestCopyOut_nid_no_patch(buffer, setup, sizeof(setup))) throw std::runtime_error(std::string(__func__) + ": unwritable buffer");
}

void APS5_VABI sceUsbdFillControlTransfer(UsbdTransfer* transfer, void* deviceHandle, std::uint8_t* buffer, UsbdTransferCallback callback, void* userData, std::uint32_t timeout) {
    RequireAllocatedTransfer(transfer, __func__);
    std::uint8_t dataLength[2] = {};
    if (buffer != nullptr) {
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(dataLength, buffer + 6, sizeof(dataLength));
        errno = savedErrno;
        if (!copied) throw std::runtime_error(std::string(__func__) + ": unreadable setup");
    }
    auto local = LoadTransferHeader(transfer, __func__);
    local.deviceHandle = deviceHandle;
    local.endpoint = 0;
    local.type = TRANSFER_TYPE_CONTROL;
    local.timeout = timeout;
    local.buffer = buffer;
    local.length = buffer != nullptr ? CONTROL_SETUP_SIZE + (dataLength[0] | dataLength[1] << 8) : 0;
    local.userData = userData;
    local.callback = callback;
    StoreTransferHeader(transfer, local, __func__);
}

std::uint8_t* APS5_VABI sceUsbdControlTransferGetData(UsbdTransfer* transfer) {
    RequireAllocatedTransfer(transfer, __func__);
    const auto local = LoadTransferHeader(transfer, __func__);
    return local.buffer != nullptr ? local.buffer + CONTROL_SETUP_SIZE : nullptr;
}

std::uint8_t* APS5_VABI sceUsbdControlTransferGetSetup(UsbdTransfer* transfer) {
    RequireAllocatedTransfer(transfer, __func__);
    const auto local = LoadTransferHeader(transfer, __func__);
    return local.buffer;
}

void APS5_VABI sceUsbdSetIsoPacketLengths(UsbdTransfer* transfer, std::uint32_t length) {
    std::int32_t capacity = 0;
    {
        auto& state = State();
        std::lock_guard lock(state.mutex);
        RequireAllocatedTransfer(state, transfer, __func__);
        capacity = IsoCapacity(state, transfer);
    }
    const auto local = LoadTransferHeader(transfer, __func__);
    if (local.numIsoPackets > capacity) throw std::runtime_error(std::string(__func__) + ": the iso packet count is larger than the transfer was allocated for");
    if (local.numIsoPackets <= 0) return;
    std::vector<UsbdIsoPacketDescriptor> packets(static_cast<std::size_t>(local.numIsoPackets));
    const std::size_t bytes = packets.size() * sizeof(UsbdIsoPacketDescriptor);
    auto* descriptors = IsoPacketDescriptorsAt(transfer);
    {
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(packets.data(), descriptors, bytes);
        errno = savedErrno;
        if (!copied) throw std::runtime_error(std::string(__func__) + ": unreadable iso packet descriptors");
    }
    for (auto& packet : packets) packet.length = length;
    {
        const int savedErrno = errno;
        const bool copied = GuestCopyOut_nid_no_patch(descriptors, packets.data(), bytes);
        errno = savedErrno;
        if (!copied) throw std::runtime_error(std::string(__func__) + ": unwritable iso packet descriptors");
    }
}

std::uint8_t* APS5_VABI sceUsbdGetIsoPacketBuffer(UsbdTransfer* transfer, std::uint32_t packet) {
    std::int32_t capacity = 0;
    {
        auto& state = State();
        std::lock_guard lock(state.mutex);
        RequireAllocatedTransfer(state, transfer, __func__);
        capacity = IsoCapacity(state, transfer);
    }
    const auto local = LoadTransferHeader(transfer, __func__);
    if (local.numIsoPackets < 0 || local.numIsoPackets > capacity || packet >= static_cast<std::uint32_t>(local.numIsoPackets) || local.buffer == nullptr || local.length < 0) return nullptr;
    const std::size_t needed = static_cast<std::size_t>(packet) + 1;
    std::vector<UsbdIsoPacketDescriptor> packets(needed);
    {
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(packets.data(), IsoPacketDescriptorsAt(transfer), needed * sizeof(UsbdIsoPacketDescriptor));
        errno = savedErrno;
        if (!copied) throw std::runtime_error(std::string(__func__) + ": unreadable iso packet descriptors");
    }
    std::uint64_t offset = 0;
    for (std::uint32_t index = 0; index < packet; ++index) offset += packets[index].length;
    if (offset + packets[packet].length > static_cast<std::uint64_t>(local.length)) return nullptr;
    return local.buffer + offset;
}

std::int32_t APS5_VABI sceUsbdBulkTransfer(void* deviceHandle, std::uint8_t endpoint, std::uint8_t* data, std::int32_t length, std::int32_t* transferred, std::uint32_t timeout) {
    if (deviceHandle == nullptr || (length != 0 && data == nullptr)) return SCE_USBD_ERROR_INVALID_ARG;
    if (transferred == nullptr) throw std::runtime_error(std::string(__func__) + ": null transferred output");
    std::int32_t moved = 0;
    if (!GuestCopyOut_nid_no_patch(transferred, &moved, sizeof(moved))) return SCE_USBD_ERROR_INVALID_ARG;
    if (!GuestTransferDataUsable(endpoint, data, length)) return SCE_USBD_ERROR_INVALID_ARG;
    const std::int32_t result = TransferThroughHostCopy(libusb_bulk_transfer, KnownHandle(deviceHandle, __func__), endpoint, data, length, moved, timeout);
    if (!GuestCopyOut_nid_no_patch(transferred, &moved, sizeof(moved))) return SCE_USBD_ERROR_INVALID_ARG;
    return result;
}

std::int32_t APS5_VABI sceUsbdInterruptTransfer(void* deviceHandle, std::uint8_t endpoint, std::uint8_t* data, std::int32_t length, std::int32_t* transferred, std::uint32_t timeout) {
    if (deviceHandle == nullptr || (length != 0 && data == nullptr)) return SCE_USBD_ERROR_INVALID_ARG;
    if (transferred == nullptr) throw std::runtime_error(std::string(__func__) + ": null transferred output");
    std::int32_t moved = 0;
    if (!GuestCopyOut_nid_no_patch(transferred, &moved, sizeof(moved))) return SCE_USBD_ERROR_INVALID_ARG;
    if (!GuestTransferDataUsable(endpoint, data, length)) return SCE_USBD_ERROR_INVALID_ARG;
    const std::int32_t result = TransferThroughHostCopy(libusb_interrupt_transfer, KnownHandle(deviceHandle, __func__), endpoint, data, length, moved, timeout);
    if (!GuestCopyOut_nid_no_patch(transferred, &moved, sizeof(moved))) return SCE_USBD_ERROR_INVALID_ARG;
    return result;
}

std::int32_t APS5_VABI sceUsbdCancelTransfer(UsbdTransfer* transfer) {
    if (transfer == nullptr) return SCE_USBD_ERROR_INVALID_ARG;
    auto& state = State();
    std::lock_guard lock(state.mutex);
    const auto* found = state.transfers.Find(transfer);
    if (found == nullptr || found->host == nullptr) return SCE_USBD_ERROR_NOT_FOUND;
    return ToGuestError(libusb_cancel_transfer(found->host));
}

std::int32_t APS5_VABI sceUsbdEventHandlingOk() {
    return Events().handler.load() == std::this_thread::get_id() ? 1 : 0;
}

void APS5_VABI sceUsbdFreeConfigDescriptor(void* config) {
    if (config == nullptr) return;
    auto& state = State();
    std::lock_guard lock(state.mutex);
    auto* host = static_cast<libusb_config_descriptor*>(config);
    if (!SwapEraseValue(state.configs, host)) throw std::runtime_error(std::string(__func__) + ": descriptor was not returned by this library");
    libusb_free_config_descriptor(host);
}

std::int32_t APS5_VABI sceUsbdAttachKernelDriver(void* deviceHandle, std::int32_t interfaceNumber) {
    (void)interfaceNumber;
    if (deviceHandle == nullptr) return SCE_USBD_ERROR_INVALID_ARG;
    KnownHandle(deviceHandle, __func__);
    return 0;
}

std::int32_t APS5_VABI sceUsbdCheckConnected(void* deviceHandle) {
    if (deviceHandle == nullptr) return SCE_USBD_ERROR_INVALID_ARG;
    int configuration = 0;
    const int result = libusb_get_configuration(KnownHandle(deviceHandle, __func__), &configuration);
    return result == LIBUSB_ERROR_NO_DEVICE ? ToGuestError(LIBUSB_ERROR_NO_DEVICE) : 0;
}

std::int32_t APS5_VABI sceUsbdClaimInterface(void* deviceHandle, std::int32_t interfaceNumber) {
    if (deviceHandle == nullptr) return SCE_USBD_ERROR_INVALID_ARG;
    auto* handle = KnownHandle(deviceHandle, __func__);
    const int result = libusb_claim_interface(handle, interfaceNumber);
    if (result == 0) {
        auto& state = State();
        std::lock_guard lock(state.mutex);
        if (auto* entry = FindHandle(state.handles, handle)) entry->claimed |= 1u << interfaceNumber;
    }
    return ToGuestError(result);
}

void APS5_VABI sceUsbdClose(void* deviceHandle) {
    if (deviceHandle == nullptr) return;
    auto& state = State();
    std::lock_guard lock(state.mutex);
    auto* host = static_cast<libusb_device_handle*>(deviceHandle);
    bool removed = false;
    for (std::size_t i = 0; i < state.handles.size(); ++i) {
        if (state.handles[i].handle == host) {
            state.handles[i] = state.handles.back();
            state.handles.pop_back();
            removed = true;
            break;
        }
    }
    if (!removed) throw std::runtime_error(UnopenedHandle(__func__));
    libusb_close(host);
}

std::int32_t APS5_VABI sceUsbdControlTransfer(void* deviceHandle, std::uint8_t requestType, std::uint8_t request, std::uint16_t value, std::uint16_t index, std::uint8_t* data, std::uint16_t length, std::uint32_t timeout) {
    if (deviceHandle == nullptr || (length != 0 && data == nullptr)) return SCE_USBD_ERROR_INVALID_ARG;
    std::vector<std::uint8_t> host(length);
    if (length != 0 && !GuestCopyIn_nid_no_patch(host.data(), data, length)) return SCE_USBD_ERROR_INVALID_ARG;
    const bool deviceToHost = (requestType & LIBUSB_ENDPOINT_IN) != 0;
    if (deviceToHost && length != 0 && !GuestCopyOut_nid_no_patch(data, host.data(), length)) return SCE_USBD_ERROR_INVALID_ARG;
    const int result = libusb_control_transfer(KnownHandle(deviceHandle, __func__), requestType, request, value, index, host.data(), length, timeout);
    if (deviceToHost && result > 0 && !GuestCopyOut_nid_no_patch(data, host.data(), static_cast<std::size_t>(result))) return SCE_USBD_ERROR_INVALID_ARG;
    return ToGuestError(result);
}

std::int32_t APS5_VABI sceUsbdGetActiveConfigDescriptor(void* device, void** config) {
    if (device == nullptr) throw std::runtime_error(std::string(__func__) + ": null device");
    if (config == nullptr) return SCE_USBD_ERROR_INVALID_ARG;
    void* const cleared = nullptr;
    if (!GuestCopyOut_nid_no_patch(config, &cleared, sizeof(cleared))) return SCE_USBD_ERROR_INVALID_ARG;
    libusb_config_descriptor* host = nullptr;
    const int result = libusb_get_active_config_descriptor(KnownDevice(device, __func__), &host);
    if (result != 0) return ToGuestError(result);
    auto& state = State();
    std::lock_guard lock(state.mutex);
    void* const stored = host;
    if (!GuestCopyOut_nid_no_patch(config, &stored, sizeof(stored))) {
        libusb_free_config_descriptor(host);
        return SCE_USBD_ERROR_INVALID_ARG;
    }
    state.configs.push_back(host);
    return 0;
}

std::uint8_t APS5_VABI sceUsbdGetBusNumber(void* device) {
    if (device == nullptr) return 0;
    return libusb_get_bus_number(KnownDevice(device, __func__));
}

std::int32_t APS5_VABI sceUsbdGetConfigDescriptor(void* device, std::uint8_t configIndex, void** config) {
    if (device == nullptr || config == nullptr) return SCE_USBD_ERROR_INVALID_ARG;
    void* const cleared = nullptr;
    if (!GuestCopyOut_nid_no_patch(config, &cleared, sizeof(cleared))) return SCE_USBD_ERROR_INVALID_ARG;
    libusb_config_descriptor* host = nullptr;
    const int result = libusb_get_config_descriptor(KnownDevice(device, __func__), configIndex, &host);
    if (result != 0) return ToGuestError(result);
    auto& state = State();
    std::lock_guard lock(state.mutex);
    void* const stored = host;
    if (!GuestCopyOut_nid_no_patch(config, &stored, sizeof(stored))) {
        libusb_free_config_descriptor(host);
        return SCE_USBD_ERROR_INVALID_ARG;
    }
    state.configs.push_back(host);
    return 0;
}

std::uint8_t APS5_VABI sceUsbdGetDeviceAddress(void* device) {
    if (device == nullptr) return 0;
    return libusb_get_device_address(KnownDevice(device, __func__));
}

std::int32_t APS5_VABI sceUsbdGetDeviceDescriptor(void* device, void* descriptor) {
    if (device == nullptr || descriptor == nullptr) return SCE_USBD_ERROR_INVALID_ARG;
    libusb_device_descriptor host{};
    const int result = libusb_get_device_descriptor(KnownDevice(device, __func__), &host);
    if (result != 0) return ToGuestError(result);
    if (!GuestOutputWritable(descriptor, sizeof(host)) || !GuestCopyOut_nid_no_patch(descriptor, &host, sizeof(host))) return SCE_USBD_ERROR_INVALID_ARG;
    return 0;
}

std::int32_t APS5_VABI sceUsbdGetStringDescriptor(void* deviceHandle, std::uint8_t descriptorIndex, std::uint16_t languageId, std::uint8_t* data, std::int32_t length) {
    if (deviceHandle == nullptr || data == nullptr || length < 1) return SCE_USBD_ERROR_INVALID_ARG;
    if (length > 65535) length = 65535;
    const std::uint8_t empty = 0;
    if (!GuestOutputWritable(data, static_cast<std::size_t>(length)) || !GuestCopyOut_nid_no_patch(data, &empty, sizeof(empty))) return SCE_USBD_ERROR_INVALID_ARG;
    auto* handle = KnownHandle(deviceHandle, __func__);
    std::vector<std::uint8_t> local(static_cast<std::size_t>(length));
    const int result = libusb_get_string_descriptor(handle, descriptorIndex, languageId, local.data(), length);
    if (result > 0 && !GuestCopyOut_nid_no_patch(data, local.data(), static_cast<std::size_t>(result))) return SCE_USBD_ERROR_INVALID_ARG;
    return ToGuestError(result);
}

std::int32_t APS5_VABI sceUsbdKernelDriverActive(void* deviceHandle, std::int32_t interfaceNumber) {
    if (deviceHandle == nullptr) return SCE_USBD_ERROR_INVALID_ARG;
    return ToGuestError(libusb_kernel_driver_active(KnownHandle(deviceHandle, __func__), interfaceNumber));
}

std::int32_t APS5_VABI sceUsbdOpen(void* device, void** deviceHandle) {
    if (device == nullptr) throw std::runtime_error(std::string(__func__) + ": null device");
    if (deviceHandle == nullptr) return SCE_USBD_ERROR_INVALID_ARG;
    void* const cleared = nullptr;
    if (!GuestCopyOut_nid_no_patch(deviceHandle, &cleared, sizeof(cleared))) return SCE_USBD_ERROR_INVALID_ARG;
    libusb_device_handle* host = nullptr;
    const int result = libusb_open(KnownDevice(device, __func__), &host);
    if (result != 0) return ToGuestError(result);
    auto& state = State();
    std::lock_guard lock(state.mutex);
    void* const stored = host;
    if (!GuestCopyOut_nid_no_patch(deviceHandle, &stored, sizeof(stored))) {
        libusb_close(host);
        return SCE_USBD_ERROR_INVALID_ARG;
    }
    state.handles.push_back(HandleEntry{host, 0});
    return 0;
}

void* APS5_VABI sceUsbdRefDevice(void* device) {
    if (device == nullptr) return nullptr;
    auto& state = State();
    std::lock_guard lock(state.mutex);
    auto* host = static_cast<libusb_device*>(device);
    if (!IsKnownDevice(state, host)) throw std::runtime_error(AbsentDevice(__func__));
    AddDeviceReference(state, host);
    return libusb_ref_device(host);
}

std::int32_t APS5_VABI sceUsbdReleaseInterface(void* deviceHandle, std::int32_t interfaceNumber) {
    if (deviceHandle == nullptr) return SCE_USBD_ERROR_INVALID_ARG;
    auto* handle = KnownHandle(deviceHandle, __func__);
    const int result = libusb_release_interface(handle, interfaceNumber);
    if (result == 0) {
        auto& state = State();
        std::lock_guard lock(state.mutex);
        if (auto* entry = FindHandle(state.handles, handle)) entry->claimed &= ~(1u << interfaceNumber);
    }
    return ToGuestError(result);
}

std::int32_t APS5_VABI sceUsbdResetDevice(void* deviceHandle) {
    if (deviceHandle == nullptr) return SCE_USBD_ERROR_INVALID_ARG;
    return ToGuestError(libusb_reset_device(KnownHandle(deviceHandle, __func__)));
}

std::int32_t APS5_VABI sceUsbdSetConfiguration(void* deviceHandle, std::int32_t configuration) {
    if (deviceHandle == nullptr) return SCE_USBD_ERROR_INVALID_ARG;
    return ToGuestError(libusb_set_configuration(KnownHandle(deviceHandle, __func__), configuration));
}

std::int32_t APS5_VABI sceUsbdSubmitTransfer(UsbdTransfer* transfer) {
    if (transfer == nullptr) return SCE_USBD_ERROR_INVALID_ARG;
    UsbdTransfer submitted{};
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&submitted, transfer, offsetof(UsbdTransfer, isoPacketDescriptors));
    errno = savedErrno;
    if (!copied || submitted.deviceHandle == nullptr) return SCE_USBD_ERROR_INVALID_ARG;
    auto& state = State();
    {
        std::lock_guard lock(state.mutex);
        if (submitted.numIsoPackets > IsoCapacity(state, transfer)) return SCE_USBD_ERROR_INVALID_ARG;
    }
    if (submitted.length < 0 || (submitted.length > 0 && submitted.buffer == nullptr)) return SCE_USBD_ERROR_INVALID_ARG;
    auto* handle = KnownHandle(submitted.deviceHandle, __func__);
    if ((submitted.flags & ~SUPPORTED_TRANSFER_FLAGS) != 0) throw std::runtime_error(std::string(__func__) + ": transfer flags " + std::to_string(submitted.flags) + " are not supported");
    if (submitted.numIsoPackets < 0) return SCE_USBD_ERROR_INVALID_ARG;
    std::vector<UsbdIsoPacketDescriptor> packets;
    try {
        packets.resize(static_cast<std::size_t>(submitted.numIsoPackets));
    } catch (const std::bad_alloc&) {
        return ToGuestError(LIBUSB_ERROR_NO_MEM);
    }
    if (!packets.empty()) {
        const int packetErrno = errno;
        const bool read = GuestCopyIn_nid_no_patch(packets.data(), reinterpret_cast<const std::uint8_t*>(transfer) + offsetof(UsbdTransfer, isoPacketDescriptors), packets.size() * sizeof(UsbdIsoPacketDescriptor));
        errno = packetErrno;
        if (!read) return SCE_USBD_ERROR_INVALID_ARG;
    }
    auto* host = libusb_alloc_transfer(submitted.numIsoPackets);
    if (host == nullptr) return ToGuestError(LIBUSB_ERROR_NO_MEM);
    host->dev_handle = handle;
    host->flags = submitted.flags;
    host->endpoint = submitted.endpoint;
    host->type = submitted.type;
    host->timeout = submitted.timeout;
    host->length = submitted.length;
    host->buffer = submitted.buffer;
    host->user_data = transfer;
    host->callback = CompleteTransfer;
    host->num_iso_packets = submitted.numIsoPackets;
    for (std::size_t packet = 0; packet < packets.size(); ++packet) host->iso_packet_desc[packet].length = packets[packet].length;
    {
        std::lock_guard lock(state.mutex);
        auto& entry = state.transfers.EmplaceOrGet(transfer, TransferEntry{});
        if (entry.host != nullptr) {
            libusb_free_transfer(host);
            return ToGuestError(LIBUSB_ERROR_BUSY);
        }
        entry.host = host;
        ++state.inFlightCount;
    }
    const int result = libusb_submit_transfer(host);
    if (result != 0) {
        {
            std::lock_guard lock(state.mutex);
            if (auto* entry = state.transfers.Find(transfer); entry != nullptr && entry->host == host) {
                entry->host = nullptr;
                --state.inFlightCount;
                if (!entry->allocated) state.transfers.Erase(transfer);
            }
        }
        libusb_free_transfer(host);
    }
    return ToGuestError(result);
}

void APS5_VABI sceUsbdUnrefDevice(void* device) {
    if (device == nullptr) return;
    auto& state = State();
    std::lock_guard lock(state.mutex);
    auto* host = static_cast<libusb_device*>(device);
    DropDeviceReference(state, host);
    libusb_unref_device(host);
}

std::int32_t APS5_VABI sceUsbdClearHalt(void* deviceHandle, std::uint8_t endpoint) {
    if (deviceHandle == nullptr) throw std::runtime_error(std::string(__func__) + ": null handle");
    const int result = libusb_clear_halt(KnownHandle(deviceHandle, __func__), endpoint);
    if (result == 0) return 0;
    if (result == LIBUSB_ERROR_NOT_FOUND) return SCE_USBD_ERROR_OTHER;
    throw std::runtime_error(std::string(__func__) + ": libusb error " + std::to_string(result) + " has no known console result");
}

std::int32_t APS5_VABI sceUsbdDetachKernelDriver(void* deviceHandle, int interfaceNumber) {
    if (deviceHandle == nullptr) return SCE_USBD_ERROR_INVALID_ARG;
    return libusb_detach_kernel_driver(KnownHandle(deviceHandle, __func__), static_cast<std::uint8_t>(interfaceNumber)) == 0 ? 0 : SCE_USBD_ERROR_OTHER;
}

std::int32_t APS5_VABI sceUsbdEventHandlerActive() {
    return Events().handler.load() != std::thread::id{} ? 1 : 0;
}

std::int32_t APS5_VABI sceUsbdGetConfigDescriptorByValue(void* device, std::uint8_t configurationValue, void** config) {
    if (device == nullptr || config == nullptr) return SCE_USBD_ERROR_INVALID_ARG;
    void* const cleared = nullptr;
    if (!GuestCopyOut_nid_no_patch(config, &cleared, sizeof(cleared))) return SCE_USBD_ERROR_INVALID_ARG;
    libusb_config_descriptor* host = nullptr;
    const int result = libusb_get_config_descriptor_by_value(KnownDevice(device, __func__), configurationValue, &host);
    if (result != 0) return ToGuestError(result);
    auto& state = State();
    std::lock_guard lock(state.mutex);
    void* const stored = host;
    if (!GuestCopyOut_nid_no_patch(config, &stored, sizeof(stored))) {
        libusb_free_config_descriptor(host);
        return SCE_USBD_ERROR_INVALID_ARG;
    }
    state.configs.push_back(host);
    return 0;
}

std::int32_t APS5_VABI sceUsbdGetConfiguration(void* deviceHandle, std::int32_t* configuration) {
    if (deviceHandle == nullptr || configuration == nullptr) return SCE_USBD_ERROR_INVALID_ARG;
    if (!GuestOutputWritable(configuration, sizeof(*configuration))) return SCE_USBD_ERROR_INVALID_ARG;
    int host = 0;
    const int result = libusb_get_configuration(KnownHandle(deviceHandle, __func__), &host);
    if (result == 0) {
        const std::int32_t localConfig = host;
        if (!GuestCopyOut_nid_no_patch(configuration, &localConfig, sizeof(localConfig))) return SCE_USBD_ERROR_INVALID_ARG;
    }
    return ToGuestError(result);
}

std::int32_t APS5_VABI sceUsbdGetDescriptor(void* deviceHandle, std::uint8_t descriptorType, std::uint8_t descriptorIndex, std::uint8_t* data, std::int32_t length) {
    if (deviceHandle == nullptr || data == nullptr || length < 1) return SCE_USBD_ERROR_INVALID_ARG;
    if (length > 65535) length = 65535;
    std::vector<std::uint8_t> host(static_cast<std::size_t>(length));
    if (!GuestCopyIn_nid_no_patch(host.data(), data, host.size()) || !GuestCopyOut_nid_no_patch(data, host.data(), host.size())) return SCE_USBD_ERROR_INVALID_ARG;
    const int result = libusb_get_descriptor(KnownHandle(deviceHandle, __func__), descriptorType, descriptorIndex, host.data(), length);
    if (result > 0 && !GuestCopyOut_nid_no_patch(data, host.data(), static_cast<std::size_t>(result))) return SCE_USBD_ERROR_INVALID_ARG;
    return ToGuestError(result);
}

void* APS5_VABI sceUsbdGetDevice(void* deviceHandle) {
    if (deviceHandle == nullptr) return nullptr;
    return libusb_get_device(KnownHandle(deviceHandle, __func__));
}

int APS5_VABI sceUsbdGetDeviceSpeed(void* device) {
    if (device == nullptr) return LIBUSB_SPEED_UNKNOWN;
    return std::min(libusb_get_device_speed(KnownDevice(device, __func__)), static_cast<int>(LIBUSB_SPEED_SUPER));
}

std::int32_t APS5_VABI sceUsbdGetMaxIsoPacketSize(void* device, std::uint8_t endpoint) {
    if (device == nullptr) throw std::runtime_error(std::string(__func__) + ": null device");
    auto* host = KnownDevice(device, __func__);
    int size = MaxPacketSize(host, endpoint);
    const int speed = libusb_get_device_speed(host);
    if (speed != LIBUSB_SPEED_LOW && speed != LIBUSB_SPEED_FULL && size >= 0) size = (size & 0x7FF) * std::min(1 + ((size >> 11) & 3), 3);
    return ToGuestError(size);
}

std::int32_t APS5_VABI sceUsbdGetMaxPacketSize(void* device, std::uint8_t endpoint) {
    if (device == nullptr) return ToGuestError(LIBUSB_ERROR_NO_DEVICE);
    return ToGuestError(MaxPacketSize(KnownDevice(device, __func__), endpoint));
}

std::int32_t APS5_VABI sceUsbdGetStringDescriptorAscii(void* deviceHandle, std::uint8_t descriptorIndex, std::uint8_t* data, std::int32_t length) {
    if (deviceHandle == nullptr || data == nullptr || length < 1) return SCE_USBD_ERROR_INVALID_ARG;
    if (length > 65535) length = 65535;
    const std::uint8_t empty = 0;
    if (!GuestOutputWritable(data, static_cast<std::size_t>(length)) || !GuestCopyOut_nid_no_patch(data, &empty, sizeof(empty))) return SCE_USBD_ERROR_INVALID_ARG;
    auto* handle = KnownHandle(deviceHandle, __func__);
    std::uint8_t descriptor[STRING_DESCRIPTOR_SIZE];
    if (!RequestStringDescriptor(handle, 0, 0, descriptor)) return SCE_USBD_ERROR_OTHER;
    const auto languageId = static_cast<std::uint16_t>(descriptor[2] | descriptor[3] << 8);
    if (!RequestStringDescriptor(handle, descriptorIndex, languageId, descriptor) || descriptor[0] < 2) return SCE_USBD_ERROR_OTHER;
    std::int32_t units = descriptor[0] / 2 - 1;
    if (units > length - 1) units = length - 1;
    std::uint8_t text[STRING_DESCRIPTOR_SIZE] = {};
    std::uint8_t byteOrder = 3;
    std::int32_t written = 0;
    for (std::int32_t unit = 0; unit < units; ++unit) {
        const auto code = static_cast<std::uint16_t>(descriptor[2 * unit + 2] | descriptor[2 * unit + 3] << 8);
        std::uint8_t character;
        if ((code & 0xFF00) == 0 && (byteOrder & 1) != 0) {
            character = static_cast<std::uint8_t>(code);
            byteOrder = 1;
        } else if ((code & 0x00FF) == 0 && (byteOrder & 2) != 0) {
            character = static_cast<std::uint8_t>(code >> 8);
            byteOrder = 2;
        } else {
            continue;
        }
        if (character < 0x20 || character > 0x7E || character == '<' || character == '>') continue;
        text[written++] = character;
    }
    text[written] = 0;
    if (!GuestCopyOut_nid_no_patch(data, text, static_cast<std::size_t>(written) + 1)) return SCE_USBD_ERROR_INVALID_ARG;
    return written;
}

std::int32_t APS5_VABI sceUsbdHandleEvents() {
    auto& events = Events();
    LockEventsAndClaim(events, __func__);
    const std::int32_t result = HandleEventsLocked(events, nullptr);
    UnlockEventsAndRelease(events, __func__);
    return result;
}

std::int32_t APS5_VABI sceUsbdHandleEventsLocked(UsbdTimeval* timeout) {
    UsbdTimeval copy{};
    const UsbdTimeval* local = CopyGuestTimeout(timeout, copy, __func__);
    if (!ValidTimeout(local)) throw std::runtime_error(std::string(__func__) + ": a negative or oversized timeout has no known result");
    auto& events = Events();
    RequireEventLock(events, __func__);
    return HandleEventsLocked(events, local);
}

void APS5_VABI sceUsbdLockEventWaiters() {
    AcquireEvents(Events(), __func__);
}

void APS5_VABI sceUsbdLockEvents() {
    LockEventsAndClaim(Events(), __func__);
}

void* APS5_VABI sceUsbdOpenDeviceWithVidPid(std::uint16_t vendorId, std::uint16_t productId) {
    auto& state = State();
    std::lock_guard lock(state.mutex);
    if (state.context == nullptr) return nullptr;
    libusb_device** devices = nullptr;
    const ssize_t count = libusb_get_device_list(state.context, &devices);
    if (count < 0) return nullptr;
    libusb_device_handle* handle = nullptr;
    for (ssize_t index = 0; index < count; ++index) {
        libusb_device_descriptor descriptor{};
        if (libusb_get_device_descriptor(devices[index], &descriptor) == 0 && descriptor.idVendor == vendorId && descriptor.idProduct == productId) {
            if (libusb_open(devices[index], &handle) != 0) handle = nullptr;
            break;
        }
    }
    libusb_free_device_list(devices, 1);
    if (handle != nullptr) state.handles.push_back(HandleEntry{handle, 0});
    return handle;
}

std::int32_t APS5_VABI sceUsbdSetInterfaceAltSetting(void* deviceHandle, int interfaceNumber, int alternateSetting) {
    if (deviceHandle == nullptr) return SCE_USBD_ERROR_INVALID_ARG;
    auto* handle = KnownHandle(deviceHandle, __func__);
    if (interfaceNumber < 0 || interfaceNumber > 31) return SCE_USBD_ERROR_INVALID_ARG;
    {
        auto& state = State();
        std::lock_guard lock(state.mutex);
        const auto* entry = FindHandle(state.handles, handle);
        if (entry == nullptr || (entry->claimed & (1u << interfaceNumber)) == 0) return ToGuestError(LIBUSB_ERROR_NOT_FOUND);
        if (state.inFlightCount != 0 &&
            state.transfers.AnyOf([handle](const UsbdTransfer*, const TransferEntry& transfer) {
                return transfer.host != nullptr && transfer.host->dev_handle == handle;
            })) {
            throw std::runtime_error(std::string(__func__) + ": the device has transfers in flight, which FreeBSD libusb cancels first");
        }
    }
    return libusb_set_interface_alt_setting(handle, interfaceNumber, static_cast<std::uint8_t>(alternateSetting)) == 0 ? 0 : SCE_USBD_ERROR_OTHER;
}

std::int32_t APS5_VABI sceUsbdTryLockEvents() {
    auto& events = Events();
    const auto self = std::this_thread::get_id();
    if (events.owner.load() == self || !events.lock.try_lock()) return 1;
    if (events.handler.load() != std::thread::id{}) {
        events.lock.unlock();
        return 1;
    }
    events.owner.store(self);
    events.handler.store(self);
    return 0;
}

void APS5_VABI sceUsbdUnlockEventWaiters() {
    ReleaseEvents(Events(), __func__);
}

void APS5_VABI sceUsbdUnlockEvents() {
    UnlockEventsAndRelease(Events(), __func__);
}

std::int32_t APS5_VABI sceUsbdWaitForEvent(UsbdTimeval* timeout) {
    UsbdTimeval copy{};
    const UsbdTimeval* local = CopyGuestTimeout(timeout, copy, __func__);
    if (!ValidTimeout(local)) throw std::runtime_error(std::string(__func__) + ": a negative or oversized timeout has no known result");
    auto& events = Events();
    RequireEventLock(events, __func__);
    return WaitForChange(events, local);
}

}
