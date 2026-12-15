#include "prx/libSceUsbd/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <algorithm>
#include <chrono>
#include <climits>
#include <cstddef>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <stdexcept>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

}

namespace {

constexpr std::int32_t ioError = static_cast<std::int32_t>(0x80240001);
constexpr std::int32_t invalidArgument = static_cast<std::int32_t>(0x80240002);
constexpr std::int32_t noDevice = static_cast<std::int32_t>(0x80240004);
constexpr std::int32_t notFound = static_cast<std::int32_t>(0x80240005);
constexpr std::int32_t otherError = static_cast<std::int32_t>(0x802400FF);
constexpr std::uint8_t absentEndpoint = 0x70;
constexpr std::int32_t timedOut = static_cast<std::int32_t>(0x80240007);

struct InterruptEndpoint {
    std::uint8_t address;
    std::int32_t length;
};

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "USBD: %s\n", message);
        std::abort();
    }
}

std::size_t GuardedPageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    const long nativePageSize = sysconf(_SC_PAGESIZE);
    Require(nativePageSize > 0, "the page size is unknown");
    return static_cast<std::size_t>(nativePageSize);
#endif
}

std::uint8_t* PageBeforeGuard() {
    const std::size_t pageSize = GuardedPageSize();
#ifdef _WIN32
    auto* memory = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(memory != nullptr, "the guarded page was not allocated");
    DWORD previous;
    Require(VirtualProtect(memory + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0, "the guard page was not protected");
#else
    void* allocation = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(allocation != MAP_FAILED, "the guarded page was not mapped");
    auto* memory = static_cast<std::uint8_t*>(allocation);
    Require(mprotect(memory + pageSize, pageSize, PROT_NONE) == 0, "the guard page was not protected");
#endif
    return memory;
}

template<typename TCall>
bool Throws(TCall call) {
    try {
        call();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

void TimeoutGuestMemory() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t page = info.dwPageSize;
    auto* memory = static_cast<unsigned char*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(memory != nullptr, "timeout allocation failed");
    DWORD previous;
    Require(VirtualProtect(memory + page, page, PAGE_NOACCESS, &previous) != 0, "timeout protection failed");
#else
    const long pageSize = sysconf(_SC_PAGESIZE);
    Require(pageSize > 0, "page size unavailable");
    const auto page = static_cast<std::size_t>(pageSize);
    auto* memory = static_cast<unsigned char*>(mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(memory != MAP_FAILED, "timeout allocation failed");
    Require(mprotect(memory + page, page, PROT_NONE) == 0, "timeout protection failed");
#endif
    for (const auto invalid : {UsbdTimeval{-1, 0}, UsbdTimeval{0, -1}, UsbdTimeval{0, 1000000}}) {
        errno = EDOM;
        Require(sceUsbdHandleEventsTimeout(&invalid) == invalidArgument, "invalid timeout accepted");
        Require(errno == EDOM, "invalid timeout changed errno");
    }
    const UsbdTimeval oversized{static_cast<std::int64_t>(INT_MAX) + 1, 0};
    Require(Throws([&] { sceUsbdHandleEventsTimeout(&oversized); }), "oversized timeout accepted");
    const UsbdTimeval zero{};
    auto* exact = reinterpret_cast<UsbdTimeval*>(memory + page - sizeof(zero));
    std::memcpy(exact, &zero, sizeof(zero));
    for (const auto offset : {page, page - sizeof(zero) / 2}) {
        errno = EDOM;
        Require(sceUsbdHandleEventsTimeout(reinterpret_cast<const UsbdTimeval*>(memory + offset)) == invalidArgument, "unreadable timeout accepted");
        Require(errno == EDOM, "timeout copy changed errno");
    }
#ifdef _WIN32
    Require(VirtualProtect(memory, page, PAGE_READONLY, &previous) != 0, "timeout read-only protection failed");
#else
    Require(mprotect(memory, page, PROT_READ) == 0, "timeout read-only protection failed");
#endif
    Require(sceUsbdHandleEventsTimeout(exact) == 0, "exact read-only timeout failed after refused reads");
    Require(std::memcmp(exact, &zero, sizeof(zero)) == 0, "timeout was modified");
#ifdef _WIN32
    Require(VirtualFree(memory, 0, MEM_RELEASE) != 0, "timeout release failed");
#else
    Require(munmap(memory, page * 2) == 0, "timeout release failed");
#endif
}

void APS5_VABI MarkDone(UsbdTransfer* transfer) {
    *static_cast<int*>(transfer->userData) += 1;
}

void APS5_VABI MarkDoneThenSignal(UsbdTransfer* transfer) {
    auto* notified = static_cast<std::atomic<bool>*>(transfer->userData);
    notified->store(true, std::memory_order_release);
}

void FollowerWakesAfterPass() {
    UsbdTimeval brief{0, 20000};
    sceUsbdLockEvents();
    std::atomic<bool> finished{false};
    std::atomic<std::int32_t> waiterResult{-1};
    std::atomic<std::int64_t> waited{0};
    std::thread follower([&] {
        sceUsbdLockEventWaiters();
        UsbdTimeval patience{5, 0};
        const auto start = std::chrono::steady_clock::now();
        waiterResult.store(sceUsbdHandleEventsLocked(&patience));
        waited.store(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
        sceUsbdUnlockEventWaiters();
        finished.store(true);
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!finished.load() && std::chrono::steady_clock::now() < deadline) Require(sceUsbdHandleEventsLocked(&brief) == 0, "the handler failed while another thread waited");
    Require(finished.load(), "a thread that is not the handler did not return from sceUsbdHandleEventsLocked while the handler released the event lock");
    follower.join();
    Require(waiterResult.load() == 0 && waited.load() < 2000, "a thread that is not the handler was not woken when a pass of event handling ended");
    sceUsbdUnlockEvents();
    Require(sceUsbdEventHandlerActive() == 0, "the handler stayed active at the end");
}

void FollowerTimesOutDuringPass() {
    UsbdTimeval longPass{2, 0};
    sceUsbdLockEvents();
    std::atomic<bool> finished{false};
    std::atomic<std::int32_t> waiterResult{0};
    std::thread follower([&] {
        sceUsbdLockEventWaiters();
        UsbdTimeval shortWait{0, 30000};
        waiterResult.store(sceUsbdHandleEventsLocked(&shortWait));
        sceUsbdUnlockEventWaiters();
        finished.store(true);
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!finished.load() && std::chrono::steady_clock::now() < deadline) Require(sceUsbdHandleEventsLocked(&longPass) == 0, "the handler failed while another thread waited");
    Require(finished.load(), "a thread that is not the handler did not return from sceUsbdHandleEventsLocked during a pass of event handling");
    follower.join();
    Require(waiterResult.load() == timedOut, "a thread that is not the handler did not time out in sceUsbdHandleEventsLocked during a longer pass of event handling");
    sceUsbdUnlockEvents();
    Require(sceUsbdEventHandlerActive() == 0, "the handler stayed active at the end");
}

void FollowerReturnsAfterHeldLock() {
    UsbdTimeval brief{0, 20000};
    sceUsbdLockEvents();
    std::atomic<bool> entered{false};
    std::atomic<bool> finished{false};
    std::thread follower([&] {
        sceUsbdLockEventWaiters();
        entered.store(true);
        UsbdTimeval shortWait{0, 30000};
        sceUsbdHandleEventsLocked(&shortWait);
        sceUsbdUnlockEventWaiters();
        finished.store(true);
    });
    while (!entered.load()) Require(sceUsbdHandleEventsLocked(&brief) == 0, "the handler failed while another thread queued");
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!finished.load() && std::chrono::steady_clock::now() < deadline) Require(sceUsbdHandleEventsLocked(&brief) == 0, "the handler failed while another thread waited");
    Require(finished.load(), "a thread that is not the handler did not return from sceUsbdHandleEventsLocked after the handler held the event lock past its timeout");
    follower.join();
    sceUsbdUnlockEvents();
    Require(sceUsbdEventHandlerActive() == 0, "the handler stayed active at the end");
}

void EventLocks() {
    Require(sceUsbdEventHandlerActive() == 0 && sceUsbdEventHandlingOk() == 0, "an event handler was active before any lock");
    sceUsbdLockEvents();
    Require(sceUsbdEventHandlingOk() == 1 && sceUsbdEventHandlerActive() == 1, "the thread that locked events is not the handler");
    Require(sceUsbdTryLockEvents() == 1, "the holder of the event lock took it again");
    Require(Throws([] { sceUsbdLockEvents(); }), "one thread took the event lock twice");
    Require(Throws([] { sceUsbdLockEventWaiters(); }), "the holder of the event lock took it again as a waiter");
    std::thread([] {
        Require(sceUsbdTryLockEvents() == 1, "the event lock was taken while another thread held it");
        Require(sceUsbdEventHandlingOk() == 0 && sceUsbdEventHandlerActive() == 1, "a thread without the lock saw itself as the handler");
    }).join();
    sceUsbdUnlockEvents();
    Require(sceUsbdEventHandlerActive() == 0 && sceUsbdEventHandlingOk() == 0, "the handler stayed active after unlocking events");
    UsbdTimeval brief{0, 20000};
    Require(Throws([] { sceUsbdUnlockEvents(); }) && Throws([] { sceUsbdUnlockEventWaiters(); }), "an event lock that was not held was released");
    Require(Throws([&] { sceUsbdWaitForEvent(&brief); }) && Throws([&] { sceUsbdHandleEventsLocked(&brief); }), "waited or handled events without the event lock");
    Require(sceUsbdTryLockEvents() == 0 && sceUsbdEventHandlingOk() == 1, "a free event lock was not taken");
    UsbdTimeval negative{-1, 0};
    Require(Throws([&] { sceUsbdHandleEventsLocked(&negative); }) && Throws([&] { sceUsbdWaitForEvent(&negative); }), "a negative timeout was accepted");
    auto* unreadable = reinterpret_cast<UsbdTimeval*>(0x10);
    Require(Throws([&] { sceUsbdHandleEventsLocked(unreadable); }) && Throws([&] { sceUsbdWaitForEvent(unreadable); }), "an unreadable timeout was accepted");
    Require(sceUsbdEventHandlingOk() == 1, "an unreadable timeout released the event lock");
    const auto start = std::chrono::steady_clock::now();
    Require(sceUsbdHandleEventsLocked(&brief) == 0, "the handler failed to handle events");
    Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(15), "the handler returned before the timeout");
    sceUsbdUnlockEvents();

    sceUsbdLockEventWaiters();
    Require(sceUsbdEventHandlingOk() == 0, "locking the event waiters made this thread the handler");
    Require(sceUsbdWaitForEvent(&brief) == 1, "waiting without a handler did not time out");
    Require(sceUsbdEventHandlingOk() == 1, "a waiter did not take over handling after a timeout with no handler");
    sceUsbdUnlockEvents();
    Require(sceUsbdEventHandlerActive() == 0, "the waiter kept handling after unlocking events");

    sceUsbdLockEvents();
    std::atomic<bool> waiting{false};
    std::atomic<int> woken{-1};
    std::atomic<int> handling{-1};
    std::thread waiter([&] {
        sceUsbdLockEventWaiters();
        UsbdTimeval patience{5, 0};
        waiting.store(true);
        woken.store(sceUsbdWaitForEvent(&patience));
        handling.store(sceUsbdEventHandlingOk());
        sceUsbdUnlockEvents();
    });
    while (!waiting.load()) Require(sceUsbdHandleEventsLocked(&brief) == 0, "the handler failed while a waiter queued");
    sceUsbdUnlockEvents();
    waiter.join();
    Require(woken.load() == 0 && handling.load() == 1, "a waiter was not woken and handed the events when the handler unlocked");
    Require(sceUsbdEventHandlerActive() == 0, "the handler stayed active after the woken waiter unlocked");

    FollowerWakesAfterPass();
    FollowerTimesOutDuringPass();
    FollowerReturnsAfterHeldLock();
}

void Pump(const int& done) {
    const UsbdTimeval slice{0, 100000};
    for (int round = 0; round < 50 && done == 0; ++round) Require(sceUsbdHandleEventsTimeout(&slice) == 0, "event handling failed while a transfer was in flight");
}

void Device() {
    const char* wanted = std::getenv("APS5_USBD_DEVICE");
    Require(wanted != nullptr, "APS5_USBD_DEVICE is not set to vendor:product in hex");
    const unsigned long vendor = std::strtoul(wanted, nullptr, 16);
    const char* separator = std::strchr(wanted, ':');
    Require(separator != nullptr, "APS5_USBD_DEVICE has no ':'");
    const unsigned long product = std::strtoul(separator + 1, nullptr, 16);
    void** list = nullptr;
    const std::int64_t count = sceUsbdGetDeviceList(&list);
    void* device = nullptr;
    std::uint8_t descriptor[18] = {};
    for (std::int64_t index = 0; index < count && device == nullptr; ++index) {
        Require(sceUsbdGetDeviceDescriptor(list[index], descriptor) == 0, "device descriptor failed");
        if ((descriptor[8] | descriptor[9] << 8) == vendor && (descriptor[10] | descriptor[11] << 8) == product) device = sceUsbdRefDevice(list[index]);
    }
    sceUsbdFreeDeviceList(list, 1);

    Require(device != nullptr, "the APS5_USBD_DEVICE device was not listed");
    std::printf("device bus %u address %u\n", sceUsbdGetBusNumber(device), sceUsbdGetDeviceAddress(device));
    void* config = nullptr;
    Require(sceUsbdGetActiveConfigDescriptor(device, &config) == 0 && config != nullptr, "active config descriptor failed");
    const auto* raw = static_cast<const std::uint8_t*>(config);
    Require(raw[1] == 2 && raw[4] > 0, "active config descriptor is not a configuration with interfaces");
    const std::uint8_t interfaces = raw[4];
    const std::uint8_t activeValue = raw[5];
    sceUsbdFreeConfigDescriptor(config);

    Require(Throws([&] { sceUsbdFreeConfigDescriptor(config); }), "a config descriptor was freed twice");
    Require(sceUsbdGetConfigDescriptor(device, 0, &config) == 0, "config descriptor 0 failed");
    sceUsbdFreeConfigDescriptor(config);
    Require(sceUsbdGetConfigDescriptorByValue(device, activeValue, &config) == 0 && config != nullptr, "config descriptor by value failed");
    Require(static_cast<const std::uint8_t*>(config)[5] == activeValue, "config descriptor by value has another configuration value");
    sceUsbdFreeConfigDescriptor(config);
    Require(sceUsbdGetConfigDescriptorByValue(device, 0, &config) == static_cast<std::int32_t>(0x80240005) && config == nullptr, "configuration value 0 was found");
    void* handle = nullptr;
    Require(sceUsbdOpen(device, &handle) == 0 && handle != nullptr, "opening the device failed");
    Require(sceUsbdCheckConnected(handle) == 0, "an open device was reported disconnected");
    Require(sceUsbdGetDevice(handle) == device, "the device of an open handle is not the device it was opened from");
    const int speed = sceUsbdGetDeviceSpeed(device);
    Require(speed >= 1 && speed <= 4, "the device speed is not low, full, high or super speed");
    std::printf("device speed %d\n", speed);
    errno = 71;
    Require(sceUsbdGetConfiguration(handle, reinterpret_cast<std::int32_t*>(0x10)) == invalidArgument, "unwritable configuration rejected");
    Require(errno == 71, "errno preserved");
    std::int32_t configuration = -1;
    Require(sceUsbdGetConfiguration(handle, &configuration) == 0 && configuration == activeValue, "configuration differs from the active config descriptor");
    std::uint8_t text[256] = {};
    if (descriptor[15] != 0) {
        const std::int32_t length = sceUsbdGetStringDescriptor(handle, descriptor[15], 0x409, text, sizeof(text));
        Require(length >= 2 && text[1] == 3, "product string descriptor failed");
        std::string product_name;
        for (std::int32_t index = 2; index + 1 < length; index += 2) product_name += static_cast<char>(text[index]);
        std::printf("product \"%s\"\n", product_name.c_str());
        char ascii[256] = {};
        const std::int32_t asciiLength = sceUsbdGetStringDescriptorAscii(handle, descriptor[15], reinterpret_cast<std::uint8_t*>(ascii), sizeof(ascii));
        Require(asciiLength >= 0 && std::strlen(ascii) == static_cast<std::size_t>(asciiLength), "ASCII product string length differs from its terminated length");
        std::printf("ASCII product \"%s\"\n", ascii);
        std::uint8_t languages[4] = {};
        Require(sceUsbdGetStringDescriptor(handle, 0, 0, languages, sizeof(languages)) == 4, "language ID string descriptor failed");
        std::uint8_t first[256] = {};
        const std::int32_t firstLength = sceUsbdGetStringDescriptor(handle, descriptor[15], static_cast<std::uint16_t>(languages[2] | languages[3] << 8), first, sizeof(first));
        Require(firstLength >= 2 && first[1] == 3, "product string descriptor in the first language failed");
        const std::int32_t end = first[0] < firstLength ? first[0] : firstLength;
        std::string printable;
        for (std::int32_t index = 2; index + 1 < end; index += 2) {
            if (first[index + 1] == 0 && first[index] >= 0x20 && first[index] <= 0x7E && first[index] != '<' && first[index] != '>') printable += static_cast<char>(first[index]);
        }
        Require(printable == ascii, "ASCII product string differs from the printable characters of the product string");
        char shortAscii[4] = {'x', 'x', 'x', 'x'};
        const std::int32_t shortLength = sceUsbdGetStringDescriptorAscii(handle, descriptor[15], reinterpret_cast<std::uint8_t*>(shortAscii), sizeof(shortAscii));
        Require(shortLength >= 0 && shortLength <= 3 && shortAscii[shortLength] == 0 && std::strncmp(shortAscii, ascii, static_cast<std::size_t>(shortLength)) == 0, "a short ASCII buffer was not filled with a terminated prefix");
    }
    std::uint8_t again[18] = {};
    Require(sceUsbdControlTransfer(handle, 0x80, 6, 0x0100, 0, again, sizeof(again), 1000) == 18, "synchronous device descriptor request failed");
    Require(std::memcmp(again, descriptor, sizeof(again)) == 0, "device descriptor read over the wire differs from the cached one");
    std::uint8_t wire[18] = {};
    Require(sceUsbdGetDescriptor(handle, 1, 0, wire, sizeof(wire)) == 18, "device descriptor request through sceUsbdGetDescriptor failed");
    Require(std::memcmp(wire, descriptor, sizeof(wire)) == 0, "device descriptor read through sceUsbdGetDescriptor differs from the cached one");
    for (std::int32_t interfaceNumber = 0; interfaceNumber < interfaces; ++interfaceNumber) {
        Require(sceUsbdClaimInterface(handle, interfaceNumber) == 0, "claiming an interface failed");
        Require(sceUsbdReleaseInterface(handle, interfaceNumber) == 0, "releasing an interface failed");
    }
    Require(sceUsbdReleaseInterface(handle, 0) == static_cast<std::int32_t>(0x80240005), "releasing an unclaimed interface did not report not found");
    Require(sceUsbdGetConfigDescriptor(device, 0, &config) == 0, "config descriptor 0 for the endpoint scan failed");
    const std::uint8_t* config0 = static_cast<const std::uint8_t*>(config);
    const std::uint8_t* interfaceArray = *reinterpret_cast<const std::uint8_t* const*>(config0 + 16);
    std::uint8_t interruptAddress = 0;
    std::uint16_t interruptMax = 0;
    std::uint8_t interruptInterface = 0;
    std::vector<InterruptEndpoint> interruptEndpoints;
    if (interfaceArray == nullptr) {
        Require(false, "the active config descriptor has no interface array");
    }
    for (std::uint8_t index = 0; index < interfaces; ++index) {
        const std::uint8_t* alternate = *reinterpret_cast<const std::uint8_t* const*>(interfaceArray + index * 16);
        if (alternate == nullptr) continue;
        const std::uint8_t* endpoints = *reinterpret_cast<const std::uint8_t* const*>(alternate + 16);
        if (endpoints == nullptr) continue;
        for (std::uint8_t endpoint = 0; endpoint < alternate[4]; ++endpoint) {
            const std::uint8_t* item = endpoints + endpoint * 32;
            if ((item[2] & 0x80) != 0 && (item[3] & 3) == 3) {
                const auto maxPacket = static_cast<std::uint16_t>(item[4] | item[5] << 8);
                interruptEndpoints.push_back({item[2], (maxPacket & 0x7FF) * (1 + ((maxPacket >> 11) & 3))});
                if (interruptAddress != 0) continue;
                interruptAddress = item[2];
                interruptMax = maxPacket;
                interruptInterface = alternate[2];
            }
        }
    }
    Require(interruptAddress != 0 && interruptMax != 0, "the device has no interrupt IN endpoint");
    sceUsbdFreeConfigDescriptor(config);
    Require(sceUsbdGetMaxPacketSize(device, interruptAddress) == interruptMax, "the max packet size differs from the endpoint descriptor");
    const int expectedIso = speed <= 2 ? interruptMax : (interruptMax & 0x7FF) * std::min(1 + ((interruptMax >> 11) & 3), 3);
    Require(sceUsbdGetMaxIsoPacketSize(device, interruptAddress) == expectedIso, "the max iso packet size differs from the endpoint descriptor");
    Require(sceUsbdGetMaxPacketSize(device, absentEndpoint) == notFound && sceUsbdGetMaxIsoPacketSize(device, absentEndpoint) == notFound, "an absent endpoint has a max packet size");
    Require(sceUsbdSetInterfaceAltSetting(handle, interruptInterface, 0) == notFound, "an unclaimed interface took an alternate setting");
    Require(sceUsbdSetInterfaceAltSetting(handle, 32, 0) == invalidArgument && sceUsbdSetInterfaceAltSetting(handle, -1, 0) == invalidArgument, "an interface number outside 0 to 31 was accepted");
    Require(sceUsbdClaimInterface(handle, interruptInterface) == 0, "claiming the interrupt endpoint's interface failed");
    const std::int32_t alternate = sceUsbdSetInterfaceAltSetting(handle, interruptInterface, 0);
    Require(alternate == 0 || alternate == otherError, "alternate setting 0 returned neither success nor the other error");
    std::printf("alternate setting 0 of interface %u: %d\n", interruptInterface, alternate);
    Require(sceUsbdClearHalt(handle, interruptAddress) == 0, "clearing the interrupt endpoint's halt failed");
    Require(sceUsbdClearHalt(handle, absentEndpoint) == otherError, "clearing the halt of an absent endpoint did not return the other error");
    const std::int32_t detached = sceUsbdDetachKernelDriver(handle, interruptInterface);
    Require(detached == 0 || detached == otherError, "detaching the kernel driver returned neither success nor the other error");
    std::printf("kernel driver detach: %d\n", detached);
    Require(sceUsbdReleaseInterface(handle, interruptInterface) == 0, "releasing the interrupt endpoint's interface failed");
    Require(sceUsbdSetInterfaceAltSetting(handle, interruptInterface, 0) == notFound, "a released interface took an alternate setting");

    auto* transfer = reinterpret_cast<UsbdTransfer*>(sceUsbdAllocTransfer(0));
    std::uint8_t setup[8 + 18] = {0x80, 6, 0x00, 0x01, 0x00, 0x00, 18, 0};
    int done = 0;
    transfer->deviceHandle = handle;
    transfer->type = 0;
    transfer->timeout = 1000;
    transfer->buffer = setup;
    transfer->length = sizeof(setup);
    transfer->callback = MarkDone;
    transfer->userData = &done;
    Require(sceUsbdSubmitTransfer(reinterpret_cast<UsbdTransfer*>(transfer)) == 0, "submitting an asynchronous control transfer failed");
    Require(Throws([&] { sceUsbdFreeTransfer(reinterpret_cast<UsbdTransfer*>(transfer)); }), "an in-flight transfer was freed");
    Pump(done);
    Require(done == 1 && transfer->status == 0 && transfer->actualLength == 18, "asynchronous control transfer did not complete");
    done = 0;
    Require(sceUsbdSubmitTransfer(transfer) == 0, "resubmitting the control transfer failed");
    while (done == 0) Require(sceUsbdHandleEvents() == 0, "sceUsbdHandleEvents failed while a transfer was in flight");
    Require(transfer->status == 0 && transfer->actualLength == 18, "the control transfer did not complete through sceUsbdHandleEvents");
    done = 0;
    sceUsbdLockEvents();
    Require(sceUsbdEventHandlingOk() == 1, "the thread that locked events cannot handle them");
    Require(sceUsbdSubmitTransfer(transfer) == 0, "submitting the control transfer under the event lock failed");
    {
        UsbdTimeval slice{0, 100000};
        for (int round = 0; round < 50 && done == 0; ++round) Require(sceUsbdHandleEventsLocked(&slice) == 0, "sceUsbdHandleEventsLocked failed while a transfer was in flight");
    }
    sceUsbdUnlockEvents();
    Require(done == 1 && transfer->status == 0 && transfer->actualLength == 18, "the control transfer did not complete through sceUsbdHandleEventsLocked");
    Require(std::memcmp(setup + 8, descriptor, 18) == 0, "asynchronous device descriptor differs from the cached one");
    const UsbdTimeval slice{0, 200};
    std::vector<std::uint8_t> blink;
    const InterruptEndpoint* raced = nullptr;
    for (const auto& endpoint : interruptEndpoints) {
        std::atomic<bool> notified{false};
        blink.assign(static_cast<std::size_t>(endpoint.length), 0);
        sceUsbdFillInterruptTransfer(reinterpret_cast<UsbdTransfer*>(transfer), handle, endpoint.address, blink.data(), endpoint.length, &MarkDoneThenSignal, &notified, 0);
        const std::int32_t submitted = sceUsbdSubmitTransfer(reinterpret_cast<UsbdTransfer*>(transfer));
        if (submitted != 0) {
            std::printf("interrupt endpoint 0x%02x refused a transfer: %d\n", endpoint.address, submitted);
            Require(submitted == ioError, "a refused interrupt transfer did not report the host's I/O error");
            Require(sceUsbdCancelTransfer(reinterpret_cast<UsbdTransfer*>(transfer)) == notFound, "a refused interrupt transfer stayed in flight");
            continue;
        }
        const std::int32_t cancelled = sceUsbdCancelTransfer(reinterpret_cast<UsbdTransfer*>(transfer));
        Require(cancelled == 0 || cancelled == notFound, "cancelling an in-flight interrupt transfer failed");
        while (!notified.load(std::memory_order_acquire)) Require(sceUsbdHandleEventsTimeout(&slice) == 0, "event handling failed while an interrupt transfer was cancelled");
        Require(transfer->status == 0 || transfer->status == 3, "a cancelled interrupt transfer neither completed nor reported the cancellation");
        raced = &endpoint;
        break;
    }
    Require(raced != nullptr, "no interrupt IN endpoint accepted a transfer");
    std::printf("cancel race on interrupt endpoint 0x%02x\n", raced->address);
    bool broken = false;
    {
        for (int round = 0; round < 300 && !broken; ++round) {
            std::atomic<bool> notified{false};
            blink.assign(static_cast<std::size_t>(raced->length), 0);
            sceUsbdFillInterruptTransfer(reinterpret_cast<UsbdTransfer*>(transfer), handle, raced->address, blink.data(), raced->length, &MarkDoneThenSignal, &notified, 0);

            const int submitResult = sceUsbdSubmitTransfer(reinterpret_cast<UsbdTransfer*>(transfer));
            if (submitResult != 0) {
                broken = true;
                break;
            }
            std::thread canceller([&] {
                const int outcome = sceUsbdCancelTransfer(reinterpret_cast<UsbdTransfer*>(transfer));
                if (outcome != 0 && outcome != static_cast<std::int32_t>(0x80240005)) broken = true;
            });
            while (!notified.load(std::memory_order_acquire)) {
                if (sceUsbdHandleEventsTimeout(&slice) != 0) broken = true;
            }
            canceller.join();
            if (transfer->status != 0 && transfer->status != 2 && transfer->status != 3) broken = true;
        }
    }
    Require(!broken, "the cancel race failed");

    Require(sceUsbdCancelTransfer(reinterpret_cast<UsbdTransfer*>(transfer)) == static_cast<std::int32_t>(0x80240005), "cancelling a completed transfer did not report not found");
    sceUsbdFreeTransfer(reinterpret_cast<UsbdTransfer*>(transfer));
    sceUsbdClose(handle);

    Require(Throws([&] { sceUsbdClose(handle); }), "a handle was closed twice");
    Require(Throws([&] { sceUsbdGetDevice(handle); }), "the device of a closed handle was returned");
    sceUsbdUnrefDevice(device);
    void* byId = sceUsbdOpenDeviceWithVidPid(static_cast<std::uint16_t>(vendor), static_cast<std::uint16_t>(product));
    Require(byId != nullptr, "opening the device by vendor and product failed");
    void* byIdDevice = sceUsbdGetDevice(byId);
    std::uint8_t byIdDescriptor[18] = {};
    Require(sceUsbdGetDeviceDescriptor(byIdDevice, byIdDescriptor) == 0, "the device of a handle opened by vendor and product has no descriptor");
    Require((byIdDescriptor[8] | byIdDescriptor[9] << 8) == vendor && (byIdDescriptor[10] | byIdDescriptor[11] << 8) == product, "the device opened by vendor and product has another vendor or product");
    Require(sceUsbdGetMaxPacketSize(byIdDevice, interruptAddress) == interruptMax, "the max packet size through a handle's device differs");
    sceUsbdClose(byId);
    Require(Throws([&] { sceUsbdGetDeviceDescriptor(byIdDevice, byIdDescriptor); }), "the device of a closed handle stayed known");

    std::puts("USBD device tests passed");
}

}

void CheckTransferFillers() {
    auto* transfer = sceUsbdAllocTransfer(3);
    Require(transfer != nullptr, "transfer allocation failed");
    std::uint8_t data[64] = {};
    int device = 0;
    int user = 0;
    sceUsbdFillBulkTransfer(transfer, &device, 0x02, data, 64, &MarkDone, &user, 500);
    Require(transfer->deviceHandle == &device && transfer->endpoint == 0x02 && transfer->type == 2 && transfer->timeout == 500, "bulk transfer target not filled");
    Require(transfer->buffer == data && transfer->length == 64 && transfer->userData == &user && transfer->callback == &MarkDone, "bulk transfer buffer or callback not filled");
    sceUsbdFillIsoTransfer(transfer, &device, 0x83, data, 48, 3, &MarkDone, &user, 0);
    Require(transfer->endpoint == 0x83 && transfer->type == 1 && transfer->length == 48 && transfer->numIsoPackets == 3, "iso transfer not filled");
    sceUsbdSetIsoPacketLengths(transfer, 16);
    for (int packet = 0; packet < 3; ++packet) Require(transfer->isoPacketDescriptors[packet].length == 16, "iso packet length not set");
    Require(sceUsbdGetIsoPacketBuffer(transfer, 0) == data && sceUsbdGetIsoPacketBuffer(transfer, 1) == data + 16 && sceUsbdGetIsoPacketBuffer(transfer, 2) == data + 32, "iso packet buffers do not follow the packet lengths");
    Require(sceUsbdGetIsoPacketBuffer(transfer, 3) == nullptr, "a packet past the last one has a buffer");
    sceUsbdSetIsoPacketLengths(transfer, 17);
    Require(sceUsbdGetIsoPacketBuffer(transfer, 2) == nullptr, "a packet that runs past the transfer buffer has a buffer");
    sceUsbdSetIsoPacketLengths(transfer, 16);
    std::uint8_t control[12] = {};
    sceUsbdFillControlSetup(control, 0x80, 6, 0x0100, 0x0409, 4);
    Require(control[0] == 0x80 && control[1] == 6 && control[2] == 0x00 && control[3] == 0x01 && control[4] == 0x09 && control[5] == 0x04 && control[6] == 4 && control[7] == 0, "control setup not packed little-endian");
    sceUsbdFillControlTransfer(transfer, &device, control, &MarkDone, &user, 100);
    Require(transfer->type == 0 && transfer->endpoint == 0 && transfer->length == 12 && transfer->buffer == control && transfer->timeout == 100, "control transfer not filled from its setup");
    Require(sceUsbdControlTransferGetSetup(transfer) == control && sceUsbdControlTransferGetData(transfer) == control + 8, "control setup or data pointer wrong");
    sceUsbdFillControlTransfer(transfer, &device, nullptr, &MarkDone, &user, 100);
    Require(transfer->length == 0 && sceUsbdControlTransferGetData(transfer) == nullptr, "a control transfer without a buffer has data");
    Require(Throws([] { sceUsbdFillBulkTransfer(nullptr, nullptr, 0, nullptr, 0, nullptr, nullptr, 0); }), "filling a null bulk transfer did not throw");
    Require(Throws([] { sceUsbdFillControlSetup(nullptr, 0, 0, 0, 0, 0); }), "filling a null control setup did not throw");
    Require(Throws([] { sceUsbdFillControlSetup(reinterpret_cast<std::uint8_t*>(0x10), 0x80, 6, 0x0100, 0, 18); }), "filling an unwritable control setup did not throw");
    transfer->length = 77;
    Require(Throws([&] { sceUsbdFillControlTransfer(transfer, &device, reinterpret_cast<std::uint8_t*>(0x10), &MarkDone, &user, 100); }) && transfer->length == 77,
        "filling a control transfer from an unreadable setup did not throw before touching the transfer");
    Require(Throws([] { sceUsbdGetIsoPacketBuffer(nullptr, 0); }), "the packet buffer of a null transfer did not throw");
    auto* bulk = sceUsbdAllocTransfer(0);
    Require(bulk != nullptr, "transfer allocation failed");
    sceUsbdFillBulkTransfer(bulk, &device, 0x02, nullptr, 16, &MarkDone, &user, 0);
    Require(sceUsbdSubmitTransfer(bulk) == invalidArgument, "a submit with a null buffer and a length was accepted");
    sceUsbdFillBulkTransfer(bulk, &device, 0x02, data, -1, &MarkDone, &user, 0);
    Require(sceUsbdSubmitTransfer(bulk) == invalidArgument, "a submit with a negative length was accepted");
    sceUsbdFreeTransfer(bulk);
    Require(Throws([&] { sceUsbdFillIsoTransfer(transfer, &device, 0x83, data, 64, 4, &MarkDone, &user, 0); }), "an iso fill beyond the allocated packets did not throw");
    auto* small = sceUsbdAllocTransfer(1);
    Require(small != nullptr, "transfer allocation failed");
    Require(Throws([&] { sceUsbdFillIsoTransfer(small, &device, 0x83, data, 64, 2, &MarkDone, &user, 0); }), "an iso fill beyond a one packet transfer did not throw");
    sceUsbdFillIsoTransfer(small, &device, 0x83, data, 16, 1, &MarkDone, &user, 0);
    small->numIsoPackets = 2;
    Require(sceUsbdGetIsoPacketBuffer(small, 0) == nullptr, "the packet buffer of a count above the allocation was returned");
    Require(sceUsbdSubmitTransfer(small) == invalidArgument, "a submit above the allocated packet count was accepted");
    Require(Throws([&] { sceUsbdSetIsoPacketLengths(small, 8); }), "setting iso packet lengths above the allocated packet count did not throw");
    sceUsbdFreeTransfer(small);
    const auto refused = [&](UsbdTransfer* other) {
        return Throws([&] { sceUsbdFillInterruptTransfer(other, &device, 0x81, data, 8, &MarkDone, &user, 0); })
            && Throws([&] { sceUsbdFillBulkTransfer(other, &device, 0x02, data, 64, &MarkDone, &user, 500); })
            && Throws([&] { sceUsbdFillIsoTransfer(other, &device, 0x83, data, 16, 1, &MarkDone, &user, 0); })
            && Throws([&] { sceUsbdFillControlTransfer(other, &device, control, &MarkDone, &user, 100); })
            && Throws([&] { sceUsbdControlTransferGetData(other); })
            && Throws([&] { sceUsbdControlTransferGetSetup(other); })
            && Throws([&] { sceUsbdSetIsoPacketLengths(other, 8); })
            && Throws([&] { sceUsbdGetIsoPacketBuffer(other, 0); });
    };
    UsbdTransfer stray{};
    stray.numIsoPackets = 1;
    Require(refused(&stray), "a transfer sceUsbdAllocTransfer did not return was accepted");
    Require(stray.deviceHandle == nullptr && stray.buffer == nullptr && stray.length == 0 && stray.type == 0 && stray.isoPacketDescriptors[0].length == 0,
        "a transfer sceUsbdAllocTransfer did not return was written");
    auto* freed = sceUsbdAllocTransfer(1);
    Require(freed != nullptr, "transfer allocation failed");
    sceUsbdFreeTransfer(freed);
    Require(refused(freed), "a freed transfer was accepted");
    Require(refused(nullptr), "a null transfer was accepted");
    sceUsbdFillBulkTransfer(transfer, &device, 0x02, data, 64, &MarkDone, &user, 500);
    Require(transfer->type == 2 && transfer->buffer == data && transfer->length == 64, "an allocated transfer was not filled after the refusals");
    sceUsbdFreeTransfer(transfer);
}

void EventTimeoutsWithoutContext() {
    for (const std::int64_t micros : {0, 50, 1000}) {
        UsbdTimeval timeout{0, micros};
        const auto handlerStart = std::chrono::steady_clock::now();
        for (int round = 0; round < 20; ++round) Require(sceUsbdHandleEventsTimeout(&timeout) == 0, "event handling without a context failed");
        const auto handlerWait = std::chrono::steady_clock::now() - handlerStart;
        Require(handlerWait >= std::chrono::microseconds(20 * micros), "event handling without a context returned early");
        Require(handlerWait < std::chrono::milliseconds(200), "event handling without a context exceeded the timeout tolerance");

        const auto waiterStart = std::chrono::steady_clock::now();
        for (int round = 0; round < 20; ++round) {
            sceUsbdLockEventWaiters();
            Require(sceUsbdWaitForEvent(&timeout) == 1, "event waiter without a context did not time out");
            Require(sceUsbdEventHandlingOk() == 1, "timed-out waiter did not take over event handling");
            sceUsbdUnlockEvents();
        }
        const auto waiterWait = std::chrono::steady_clock::now() - waiterStart;
        Require(waiterWait >= std::chrono::microseconds(20 * micros), "event waiter without a context returned early");
        Require(waiterWait < std::chrono::milliseconds(200), "event waiter without a context exceeded the timeout tolerance");
        std::printf("USBD: 20 x %lld us: handler %.3f ms, waiter %.3f ms\n", static_cast<long long>(micros),
            std::chrono::duration<double, std::milli>(handlerWait).count(), std::chrono::duration<double, std::milli>(waiterWait).count());
    }
}

int main(int argc, char** argv) {
    EventTimeoutsWithoutContext();
    void** emptyList = nullptr;
    Require(sceUsbdGetDeviceList(&emptyList) == 0 && emptyList != nullptr && emptyList[0] == nullptr, "device list without a context is not empty");
    sceUsbdFreeDeviceList(emptyList, 1);
    errno = 71;
    Require(sceUsbdGetDeviceList(reinterpret_cast<void***>(0x10)) == invalidArgument && errno == 71, "unwritable device list output accepted without a context");
    Require(sceUsbdInit() == 0, "initialization failed");
    TimeoutGuestMemory();
    CheckTransferFillers();
    void** list = nullptr;
    const std::int64_t count = sceUsbdGetDeviceList(&list);
    Require(count >= 0 && list != nullptr && list[count] == nullptr, "device list is not a null-terminated array of the reported length");
    std::uint8_t* const guardedDescriptor = PageBeforeGuard();
    const std::size_t pageSize = GuardedPageSize();
    for (std::int64_t index = 0; index < count; ++index) {
        std::uint8_t deviceDescriptor[18] = {};
        Require(sceUsbdGetDeviceDescriptor(list[index], deviceDescriptor) == 0 && deviceDescriptor[0] == 18 && deviceDescriptor[1] == 1, "listed device has no device descriptor");
        errno = 71;
        Require(sceUsbdGetDeviceDescriptor(list[index], reinterpret_cast<void*>(0x10)) == invalidArgument && errno == 71, "unwritable device descriptor output accepted");
        std::uint8_t* const straddling = guardedDescriptor + pageSize - 10;
        std::memset(straddling, 0xa5, 10);
        Require(sceUsbdGetDeviceDescriptor(list[index], straddling) == invalidArgument && errno == 71, "device descriptor output running into a guard page accepted");
        Require(std::all_of(straddling, straddling + 10, [](std::uint8_t value) { return value == 0xa5; }), "device descriptor output was partly written before it failed");
        Require(sceUsbdRefDevice(list[index]) == list[index], "listed device was not referenced");
        sceUsbdUnrefDevice(list[index]);

    }
    sceUsbdFreeDeviceList(list, 1);

    Require(Throws([&] { sceUsbdFreeDeviceList(list, 1); }), "a device list was freed twice");
    EventLocks();
    Require(sceUsbdGetDeviceList(nullptr) == invalidArgument, "null list accepted");
    errno = 71;
    Require(sceUsbdGetDeviceList(reinterpret_cast<void***>(0x10)) == invalidArgument && errno == 71, "unwritable device list output accepted");
    Require(sceUsbdHandleEventsTimeout(nullptr) == invalidArgument, "null timeout accepted");
    const UsbdTimeval invalid{0, 1000000};
    Require(sceUsbdHandleEventsTimeout(&invalid) == invalidArgument, "out-of-range microseconds accepted");
    const UsbdTimeval timeout{0, 50000};
    const auto start = std::chrono::steady_clock::now();
    Require(sceUsbdHandleEventsTimeout(&timeout) == 0, "event handling failed");
    Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(45), "event handling returned before the timeout");
    int foreign = 0;
    void* handle = &foreign;
    Require(sceUsbdOpen(&foreign, nullptr) == invalidArgument, "null handle output accepted");
    errno = 71;
    Require(sceUsbdOpen(&foreign, reinterpret_cast<void**>(0x10)) == invalidArgument && errno == 71, "unwritable handle output accepted");
    Require(Throws([&] { sceUsbdOpen(nullptr, &handle); }), "opening a null device did not throw");
    Require(Throws([&] { sceUsbdOpen(&foreign, &handle); }), "opening a device that was never listed did not throw");
    sceUsbdClose(nullptr);

    Require(Throws([&] { sceUsbdClose(&foreign); }), "closing a handle that was never opened did not throw");
    Require(sceUsbdRefDevice(nullptr) == nullptr, "null device was referenced");
    errno = 71;
    Require(sceUsbdGetActiveConfigDescriptor(&foreign, reinterpret_cast<void**>(0x10)) == invalidArgument && errno == 71, "unwritable active config descriptor output accepted");
    Require(sceUsbdGetConfigDescriptor(&foreign, 0, reinterpret_cast<void**>(0x10)) == invalidArgument && errno == 71, "unwritable config descriptor output accepted");
    Require(sceUsbdGetConfigDescriptorByValue(&foreign, 1, reinterpret_cast<void**>(0x10)) == invalidArgument && errno == 71, "unwritable config descriptor by value output accepted");
    static const std::uint8_t readOnly[8] = {};
    auto* unwritable = const_cast<std::uint8_t*>(readOnly);
    Require(sceUsbdControlTransfer(&foreign, 0x00, 0x09, 1, 0, reinterpret_cast<std::uint8_t*>(0x10), 8, 0) == invalidArgument && errno == 71, "unreadable host-to-device control data accepted");
    Require(sceUsbdControlTransfer(&foreign, 0x80, 0x06, 0x0100, 0, unwritable, 8, 0) == invalidArgument && errno == 71, "unwritable device-to-host control data accepted");
    Require(sceUsbdGetDescriptor(&foreign, 1, 0, reinterpret_cast<std::uint8_t*>(0x10), 18) == invalidArgument && errno == 71, "unreadable descriptor buffer accepted");
    Require(sceUsbdGetDescriptor(&foreign, 1, 0, unwritable, sizeof(readOnly)) == invalidArgument && errno == 71, "read-only descriptor buffer accepted");
    std::uint8_t* const descriptorPage = PageBeforeGuard();
    Require(sceUsbdGetDescriptor(&foreign, 1, 0, descriptorPage, -1) == invalidArgument && errno == 71, "negative descriptor length accepted");
    Require(sceUsbdGetDescriptor(&foreign, 1, 0, descriptorPage, 0x7fffffff) == invalidArgument && errno == 71, "descriptor length running past a mapping accepted");
    sceUsbdUnrefDevice(nullptr);

    Require(Throws([&] { sceUsbdRefDevice(&foreign); }), "referencing a device that was never listed did not throw");
    Require(Throws([&] { sceUsbdUnrefDevice(&foreign); }), "unreferencing a device that was never listed did not throw");
    Require(sceUsbdGetBusNumber(nullptr) == 0 && sceUsbdGetDeviceAddress(nullptr) == 0, "null device reported a bus or address");
    Require(Throws([&] { sceUsbdGetBusNumber(&foreign); }), "bus number of a device that was never listed did not throw");
    std::uint8_t descriptor[18] = {};
    void* config = &foreign;
    Require(sceUsbdGetDeviceDescriptor(nullptr, descriptor) == invalidArgument, "null device descriptor accepted");
    Require(sceUsbdGetDeviceDescriptor(&foreign, nullptr) == invalidArgument, "null descriptor output accepted");
    Require(sceUsbdGetConfigDescriptor(nullptr, 0, &config) == invalidArgument, "null config device accepted");
    Require(sceUsbdGetConfigDescriptor(&foreign, 0, nullptr) == invalidArgument, "null config output accepted");
    Require(Throws([&] { sceUsbdGetConfigDescriptor(&foreign, 0, &config); }), "config of a device that was never listed did not throw");
    Require(Throws([&] { sceUsbdGetActiveConfigDescriptor(nullptr, &config); }), "active config of a null device did not throw");
    Require(sceUsbdClaimInterface(nullptr, 0) == invalidArgument && sceUsbdReleaseInterface(nullptr, 0) == invalidArgument, "null handle interface call accepted");
    Require(sceUsbdSetConfiguration(nullptr, 1) == invalidArgument && sceUsbdResetDevice(nullptr) == invalidArgument, "null handle configuration or reset accepted");
    Require(sceUsbdCheckConnected(nullptr) == invalidArgument, "null handle connection check accepted");
    Require(sceUsbdKernelDriverActive(nullptr, 0) == invalidArgument && sceUsbdAttachKernelDriver(nullptr, 0) == invalidArgument, "null handle kernel driver call accepted");
    Require(sceUsbdControlTransfer(nullptr, 0x80, 6, 0x100, 0, descriptor, 18, 1000) == invalidArgument, "null handle control transfer accepted");
    Require(sceUsbdControlTransfer(&foreign, 0x80, 6, 0x100, 0, nullptr, 18, 1000) == invalidArgument, "control transfer without data accepted");
    Require(Throws([&] { sceUsbdControlTransfer(&foreign, 0x80, 6, 0x100, 0, descriptor, 18, 1000); }), "control transfer on a handle that was never opened did not throw");
    std::int32_t transferred = 0x5A5A;
    Require(sceUsbdBulkTransfer(nullptr, 0x81, descriptor, 18, &transferred, 1000) == invalidArgument && transferred == 0x5A5A, "null handle bulk transfer accepted");
    Require(Throws([&] { sceUsbdBulkTransfer(&foreign, 0x81, descriptor, 18, &transferred, 1000); }) && transferred == 0, "bulk transfer on a handle that was never opened did not throw after clearing the count");
    transferred = 0x5A5A;
    Require(Throws([&] { sceUsbdInterruptTransfer(&foreign, 0x81, descriptor, 18, &transferred, 1000); }) && transferred == 0, "interrupt transfer on a handle that was never opened did not throw after clearing the count");
    errno = 71;
    Require(sceUsbdBulkTransfer(&foreign, 0x81, descriptor, 18, reinterpret_cast<std::int32_t*>(0x10), 1000) == invalidArgument && errno == 71, "unwritable bulk transfer count accepted");
    Require(sceUsbdInterruptTransfer(&foreign, 0x81, descriptor, 18, reinterpret_cast<std::int32_t*>(0x10), 1000) == invalidArgument && errno == 71, "unwritable interrupt transfer count accepted");
    static const std::uint8_t readOnlyData[18] = {};
    auto* readOnlyBuffer = const_cast<std::uint8_t*>(readOnlyData);
    Require(sceUsbdBulkTransfer(&foreign, 0x01, reinterpret_cast<std::uint8_t*>(0x10), 18, &transferred, 1000) == invalidArgument && errno == 71, "unreadable bulk OUT data accepted");
    Require(sceUsbdBulkTransfer(&foreign, 0x81, readOnlyBuffer, sizeof(readOnlyData), &transferred, 1000) == invalidArgument && errno == 71, "read-only bulk IN data accepted");
    Require(sceUsbdInterruptTransfer(&foreign, 0x01, reinterpret_cast<std::uint8_t*>(0x10), 18, &transferred, 1000) == invalidArgument && errno == 71, "unreadable interrupt OUT data accepted");
    Require(sceUsbdInterruptTransfer(&foreign, 0x81, readOnlyBuffer, sizeof(readOnlyData), &transferred, 1000) == invalidArgument && errno == 71, "read-only interrupt IN data accepted");
    std::uint8_t* const page = PageBeforeGuard();
    for (const std::uint8_t endpoint : {std::uint8_t{0x01}, std::uint8_t{0x81}}) {
        Require(sceUsbdBulkTransfer(&foreign, endpoint, page, 0x7fffffff, &transferred, 1000) == invalidArgument && errno == 71, "bulk data running past a mapping accepted");
        Require(sceUsbdInterruptTransfer(&foreign, endpoint, page, 0x7fffffff, &transferred, 1000) == invalidArgument && errno == 71, "interrupt data running past a mapping accepted");
    }
    Require(sceUsbdGetStringDescriptor(nullptr, 1, 0x409, descriptor, 18) == invalidArgument, "null handle string descriptor accepted");
    Require(sceUsbdGetStringDescriptor(&foreign, 1, 0x409, descriptor, 0) == invalidArgument, "empty string descriptor buffer accepted");
    descriptor[0] = 0x55;
    Require(sceUsbdGetStringDescriptorAscii(nullptr, 1, descriptor, 18) == invalidArgument, "null handle ASCII string descriptor accepted");
    Require(sceUsbdGetStringDescriptorAscii(&foreign, 1, nullptr, 18) == invalidArgument && sceUsbdGetStringDescriptorAscii(&foreign, 1, descriptor, 0) == invalidArgument, "missing ASCII string buffer accepted");
    errno = 71;
    Require(sceUsbdGetStringDescriptor(&foreign, 1, 0x409, reinterpret_cast<std::uint8_t*>(0x10), 18) == invalidArgument && errno == 71, "unwritable string descriptor buffer accepted");
    Require(sceUsbdGetStringDescriptorAscii(&foreign, 1, reinterpret_cast<std::uint8_t*>(0x10), 18) == invalidArgument && errno == 71, "unwritable ASCII string buffer accepted");
    Require(descriptor[0] == 0x55, "a rejected ASCII string request wrote the buffer");
    Require(Throws([&] { sceUsbdGetStringDescriptorAscii(&foreign, 1, descriptor, 18); }), "ASCII string request on a handle that was never opened did not throw");
    std::uint8_t* const stringTail = page + GuardedPageSize() - 10;
    std::memset(stringTail, 0xa5, 10);
    Require(sceUsbdGetStringDescriptor(&foreign, 1, 0x409, stringTail, 18) == invalidArgument && errno == 71, "string descriptor output running into a guard page accepted");
    Require(sceUsbdGetStringDescriptorAscii(&foreign, 1, stringTail, 18) == invalidArgument && errno == 71, "ASCII string output running into a guard page accepted");
    Require(std::all_of(stringTail, stringTail + 10, [](std::uint8_t value) { return value == 0xa5; }), "a string output running into a guard page was written");
    Require(sceUsbdGetDescriptor(nullptr, 1, 0, descriptor, 18) == invalidArgument, "null handle descriptor request accepted");
    Require(sceUsbdGetDescriptor(&foreign, 1, 0, nullptr, 18) == invalidArgument && sceUsbdGetDescriptor(&foreign, 1, 0, descriptor, 0) == invalidArgument, "missing descriptor buffer accepted");
    Require(Throws([&] { sceUsbdGetDescriptor(&foreign, 1, 0, descriptor, 18); }), "descriptor request on a handle that was never opened did not throw");
    std::int32_t configuration = -1;
    Require(sceUsbdGetConfiguration(nullptr, &configuration) == invalidArgument && sceUsbdGetConfiguration(&foreign, nullptr) == invalidArgument, "null configuration query accepted");
    Require(configuration == -1, "a rejected configuration query wrote the output");
    Require(Throws([&] { sceUsbdGetConfiguration(&foreign, &configuration); }) && configuration == -1, "configuration of a handle that was never opened did not throw or changed the output");
    errno = 71;
    Require(sceUsbdGetConfiguration(&foreign, reinterpret_cast<std::int32_t*>(0x10)) == invalidArgument && errno == 71, "unwritable configuration output reached the handle lookup");
    Require(sceUsbdGetConfigDescriptorByValue(nullptr, 1, &config) == invalidArgument && sceUsbdGetConfigDescriptorByValue(&foreign, 1, nullptr) == invalidArgument, "null config by value argument accepted");
    Require(Throws([&] { sceUsbdGetConfigDescriptorByValue(&foreign, 1, &config); }), "config by value of a device that was never listed did not throw");
    Require(Throws([&] { sceUsbdClaimInterface(&foreign, 0); }), "claiming on a handle that was never opened did not throw");
    auto* transfer = reinterpret_cast<std::uint8_t*>(sceUsbdAllocTransfer(2));
    Require(transfer != nullptr, "transfer allocation failed");
    Require(*reinterpret_cast<std::int32_t*>(transfer + 56) == 2, "iso packet count not stored");
    Require(sceUsbdAllocTransfer(-1) == nullptr, "negative iso packet count accepted");
    std::uint8_t buffer[8] = {};
    int user = 0;
    sceUsbdFillInterruptTransfer(reinterpret_cast<UsbdTransfer*>(transfer), nullptr, 0x81, buffer, 8, reinterpret_cast<UsbdTransferCallback>(&Require), &user, 250);

    Require(transfer[9] == 0x81 && transfer[10] == 3, "endpoint or interrupt type not filled");
    Require(*reinterpret_cast<std::uint32_t*>(transfer + 12) == 250 && *reinterpret_cast<std::int32_t*>(transfer + 20) == 8, "timeout or length not filled");
    Require(*reinterpret_cast<void**>(transfer + 40) == &user && *reinterpret_cast<std::uint8_t**>(transfer + 48) == buffer, "user data or buffer not filled");
    Require(sceUsbdCancelTransfer(reinterpret_cast<UsbdTransfer*>(transfer)) == static_cast<std::int32_t>(0x80240005), "cancelling an unsubmitted transfer did not report not found");
    Require(sceUsbdSubmitTransfer(nullptr) == invalidArgument, "null transfer submitted");
    Require(sceUsbdCancelTransfer(nullptr) == invalidArgument, "null transfer cancelled");
    Require(sceUsbdSubmitTransfer(reinterpret_cast<UsbdTransfer*>(transfer)) == invalidArgument, "transfer without a handle submitted");
    errno = 71;
    Require(sceUsbdSubmitTransfer(reinterpret_cast<UsbdTransfer*>(0x10)) == invalidArgument && errno == 71, "an unreadable transfer was submitted");
    std::uint8_t* const transferTail = page + GuardedPageSize() - offsetof(UsbdTransfer, numIsoPackets);
    void* const tailHandle = &foreign;
    std::memset(transferTail, 0, offsetof(UsbdTransfer, numIsoPackets));
    std::memcpy(transferTail + offsetof(UsbdTransfer, deviceHandle), &tailHandle, sizeof(tailHandle));
    Require(sceUsbdSubmitTransfer(reinterpret_cast<UsbdTransfer*>(transferTail)) == invalidArgument && errno == 71, "a transfer running into a guard page was submitted");
    sceUsbdFillInterruptTransfer(reinterpret_cast<UsbdTransfer*>(transfer), &foreign, 0x81, buffer, 8, reinterpret_cast<UsbdTransferCallback>(&Require), &user, 250);

    Require(Throws([&] { sceUsbdSubmitTransfer(reinterpret_cast<UsbdTransfer*>(transfer)); }), "submitting on a handle that was never opened did not throw");
    sceUsbdFreeTransfer(reinterpret_cast<UsbdTransfer*>(transfer));
    Require(Throws([&] { sceUsbdClearHalt(nullptr, 0x81); }), "clearing a halt on a null handle did not throw");
    Require(Throws([&] { sceUsbdClearHalt(&foreign, 0x81); }), "clearing a halt on a handle that was never opened did not throw");
    Require(sceUsbdDetachKernelDriver(nullptr, 0) == invalidArgument, "null handle kernel driver detach accepted");
    Require(Throws([&] { sceUsbdDetachKernelDriver(&foreign, 0); }), "kernel driver detach on a handle that was never opened did not throw");
    Require(sceUsbdGetDevice(nullptr) == nullptr, "a null handle has a device");
    Require(Throws([&] { sceUsbdGetDevice(&foreign); }), "the device of a handle that was never opened did not throw");
    Require(sceUsbdGetDeviceSpeed(nullptr) == 0, "a null device has a speed");
    Require(Throws([&] { sceUsbdGetDeviceSpeed(&foreign); }), "the speed of a device that was never listed did not throw");
    Require(sceUsbdGetMaxPacketSize(nullptr, 0x81) == noDevice, "a null device has a max packet size");
    Require(Throws([&] { sceUsbdGetMaxPacketSize(&foreign, 0x81); }), "the max packet size of a device that was never listed did not throw");
    Require(Throws([&] { sceUsbdGetMaxIsoPacketSize(nullptr, 0x81); }), "the max iso packet size of a null device did not throw");
    Require(Throws([&] { sceUsbdGetMaxIsoPacketSize(&foreign, 0x81); }), "the max iso packet size of a device that was never listed did not throw");
    Require(sceUsbdSetInterfaceAltSetting(nullptr, 0, 0) == invalidArgument, "null handle alternate setting accepted");
    Require(Throws([&] { sceUsbdSetInterfaceAltSetting(&foreign, 0, 0); }), "an alternate setting on a handle that was never opened did not throw");
    Require(sceUsbdOpenDeviceWithVidPid(0, 0) == nullptr, "a device with vendor and product 0 was opened");
    sceUsbdFreeTransfer(nullptr);

    Require(sceUsbdEventHandlingOk() == 0, "a thread without the event lock may handle events");
    sceUsbdFreeConfigDescriptor(nullptr);

    Require(Throws([] { sceUsbdFillControlSetup(nullptr, 0x80, 6, 0x0100, 0, 18); }), "null control setup buffer accepted");
    std::uint8_t setupBuffer[8] = {};
    sceUsbdFillControlSetup(setupBuffer, 0x80, 6, 0x0100, 0x0409, 18);

    Require(setupBuffer[0] == 0x80 && setupBuffer[1] == 6, "request type or request not filled");
    Require(setupBuffer[2] == 0x00 && setupBuffer[3] == 0x01, "value not filled little-endian");
    Require(setupBuffer[4] == 0x09 && setupBuffer[5] == 0x04, "index not filled little-endian");
    Require(setupBuffer[6] == 18 && setupBuffer[7] == 0, "length not filled little-endian");
    if (argc == 2 && std::strcmp(argv[1], "device") == 0) Device();
    sceUsbdExit();
    Require(sceUsbdOpenDeviceWithVidPid(0, 0) == nullptr, "a device was opened after the library exited");

    std::puts("USBD tests passed");
    return 0;
}
