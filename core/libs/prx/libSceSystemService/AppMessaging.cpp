#include "prx/libc/include/General.hpp"
#include "prx/libSceSystemService/SystemService.hpp"
#include "prx/libSceSystemService/include/SystemService.hpp"
#include "SceTypes.hpp"

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>

namespace {

std::mutex AppMessagingMutex;
std::condition_variable AppMessagingCondition;
std::deque<AppMessagingMessage> AppMessagingInbox;
std::uint64_t AppMessagingEventFlags = 0;

std::uint64_t AppMessagingTimestamp() {
    const std::chrono::steady_clock::duration elapsed = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count());
}

}

static_assert(sizeof(AppMessagingMessage) == 8216);
static_assert(offsetof(AppMessagingMessage, sender) == 0);
static_assert(offsetof(AppMessagingMessage, messageType) == 4);
static_assert(offsetof(AppMessagingMessage, payload) == 8);
static_assert(offsetof(AppMessagingMessage, payloadSize) == 8200);
static_assert(offsetof(AppMessagingMessage, timestamp) == 8208);

extern "C" {

int APS5_VABI sceAppMessagingClearEventFlag(std::int32_t appId, std::uint64_t flags) {
    if (appId != SYSTEM_SERVICE_RUNNING_APP_ID) NotImplemented_nid_no_patch((std::string("sceAppMessagingClearEventFlag") + ": application other than the running title").c_str());
    const std::lock_guard lock(AppMessagingMutex);
    AppMessagingEventFlags &= ~flags;
    return SYSTEM_SERVICE_OK;
}

int APS5_VABI sceAppMessagingReceiveMsg(AppMessagingMessage* message) {
    if (message == nullptr) return APP_MESSAGING_ERROR_NULL_POINTER;
    std::unique_lock lock(AppMessagingMutex);
    AppMessagingCondition.wait(lock, [] { return !AppMessagingInbox.empty(); });
    if (!GuestCopyOut_nid_no_patch(message, &AppMessagingInbox.front(), sizeof(AppMessagingMessage))) {
        return APP_MESSAGING_ERROR_NULL_POINTER;
    }
    AppMessagingInbox.pop_front();
    return SYSTEM_SERVICE_OK;
}

int APS5_VABI sceAppMessagingSendMsg(std::uint32_t appId, std::uint32_t messageId, const void* data, std::size_t size, std::uint32_t flags) {
    if (appId != static_cast<std::uint32_t>(SYSTEM_SERVICE_RUNNING_APP_ID)) NotImplemented_nid_no_patch((std::string("sceAppMessagingSendMsg") + ": application other than the running title").c_str());
    if (flags != 0) NotImplemented_nid_no_patch((std::string("sceAppMessagingSendMsg") + ": a flag value other than 0").c_str());
    if (data == nullptr && size != 0) return APP_MESSAGING_ERROR_NULL_POINTER;
    if (size > sizeof(AppMessagingMessage::payload)) NotImplemented_nid_no_patch((std::string("sceAppMessagingSendMsg") + ": a message larger than 8192 bytes").c_str());
    AppMessagingMessage message{};
    message.sender = SYSTEM_SERVICE_RUNNING_APP_ID;
    message.messageType = messageId;
    message.payloadSize = static_cast<std::uint32_t>(size);
    message.timestamp = AppMessagingTimestamp();
    if (size != 0 && !GuestCopyIn_nid_no_patch(message.payload, data, size)) return APP_MESSAGING_ERROR_NULL_POINTER;
    {
        const std::lock_guard lock(AppMessagingMutex);
        AppMessagingInbox.push_back(message);
    }
    AppMessagingCondition.notify_one();
    return SYSTEM_SERVICE_OK;
}

int APS5_VABI sceAppMessagingSendMsgToShellCore(std::uint32_t messageId, const void* data, std::size_t size, std::uint32_t flags) {
    static_cast<void>(messageId);
    static_cast<void>(data);
    static_cast<void>(size);
    static_cast<void>(flags);
    NotImplemented_nid_no_patch((std::string("sceAppMessagingSendMsgToShellCore") + ": no shell core process").c_str());
}

int APS5_VABI sceAppMessagingSendMsgToShellUI(std::uint32_t messageId, const void* data, std::size_t size, std::uint32_t flags) {
    static_cast<void>(messageId);
    static_cast<void>(data);
    static_cast<void>(size);
    static_cast<void>(flags);
    NotImplemented_nid_no_patch((std::string("sceAppMessagingSendMsgToShellUI") + ": no shell UI process").c_str());
}

int APS5_VABI sceAppMessagingSetEventFlag(std::int32_t appId, std::uint64_t flags) {
    if (appId != SYSTEM_SERVICE_RUNNING_APP_ID) NotImplemented_nid_no_patch((std::string("sceAppMessagingSetEventFlag") + ": application other than the running title").c_str());
    const std::lock_guard lock(AppMessagingMutex);
    AppMessagingEventFlags |= flags;
    return SYSTEM_SERVICE_OK;
}

int APS5_VABI sceAppMessagingTryGetEventFlag(std::uint64_t mask, std::uint64_t* flags, std::uint8_t clear) {
    if (flags == nullptr) return APP_MESSAGING_ERROR_NULL_POINTER;
    const std::lock_guard lock(AppMessagingMutex);
    const std::uint64_t matched = AppMessagingEventFlags & mask;
    if (matched == 0) return APP_MESSAGING_ERROR_NO_MESSAGE;
    if (!GuestCopyOut_nid_no_patch(flags, &matched, sizeof(matched))) return APP_MESSAGING_ERROR_NULL_POINTER;
    if (clear != 0) AppMessagingEventFlags &= ~matched;
    return SYSTEM_SERVICE_OK;
}

int APS5_VABI sceAppMessagingTryReceiveMsg(AppMessagingMessage* message) {
    if (message == nullptr) return APP_MESSAGING_ERROR_NULL_POINTER;
    const std::lock_guard lock(AppMessagingMutex);
    if (AppMessagingInbox.empty()) return APP_MESSAGING_ERROR_NO_MESSAGE;
    if (!GuestCopyOut_nid_no_patch(message, &AppMessagingInbox.front(), sizeof(AppMessagingMessage))) {
        return APP_MESSAGING_ERROR_NULL_POINTER;
    }
    AppMessagingInbox.pop_front();
    return SYSTEM_SERVICE_OK;
}

}
