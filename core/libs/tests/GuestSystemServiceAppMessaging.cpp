#include "prx/libSceSystemService/include/SystemService.hpp"
#include "prx/libSceSystemService/SystemService.hpp"
#include "SceTypes.hpp"
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

namespace {

constexpr int appMessagingNullPointer = static_cast<int>(0x80C50004u);
constexpr int appMessagingNoMessage = static_cast<int>(0x80C50005u);
constexpr std::uint32_t runningAppId = 1;
constexpr std::size_t payloadCapacity = 8192;
constexpr char concurrentPayload[] = "concurrent";

void Require(bool value) { if (!value) std::abort(); }

void RequireEmpty(AppMessagingMessage* message) {
    std::memset(message, 0x5a, sizeof(AppMessagingMessage));
    Require(sceAppMessagingTryReceiveMsg(message) == appMessagingNoMessage);
    const auto* bytes = reinterpret_cast<const unsigned char*>(message);
    for (std::size_t i = 0; i < sizeof(AppMessagingMessage); ++i) Require(bytes[i] == 0x5a);
}

void TestEmptyQueue() {
    Require(sceAppMessagingTryReceiveMsg(nullptr) == appMessagingNullPointer);
    alignas(8) AppMessagingMessage message;
    RequireEmpty(&message);
    RequireEmpty(&message);
    Require(sceAppMessagingReceiveMsg(nullptr) == appMessagingNullPointer);
    errno = 71;
    Require(sceAppMessagingTryReceiveMsg(reinterpret_cast<AppMessagingMessage*>(0x10)) == appMessagingNoMessage);
    Require(errno == 71);
}

void TestSendAndTryReceive() {
    constexpr char text[] = "hello";
    Require(sceAppMessagingSendMsg(runningAppId, 0x1234, text, sizeof(text), 0) == SYSTEM_SERVICE_OK);
    alignas(8) AppMessagingMessage message{};
    Require(sceAppMessagingTryReceiveMsg(&message) == SYSTEM_SERVICE_OK);
    Require(message.sender == 1);
    Require(message.messageType == 0x1234);
    Require(message.payloadSize == sizeof(text));
    Require(std::memcmp(message.payload, text, sizeof(text)) == 0);
    Require(message.timestamp != 0);
    RequireEmpty(&message);
}

void TestFifoOrder() {
    Require(sceAppMessagingSendMsg(runningAppId, 1, nullptr, 0, 0) == SYSTEM_SERVICE_OK);
    Require(sceAppMessagingSendMsg(runningAppId, 2, nullptr, 0, 0) == SYSTEM_SERVICE_OK);
    alignas(8) AppMessagingMessage message{};
    Require(sceAppMessagingTryReceiveMsg(&message) == SYSTEM_SERVICE_OK);
    Require(message.messageType == 1);
    Require(message.payloadSize == 0);
    Require(sceAppMessagingTryReceiveMsg(&message) == SYSTEM_SERVICE_OK);
    Require(message.messageType == 2);
    RequireEmpty(&message);
}

void TestFullPayload() {
    std::vector<unsigned char> payload(payloadCapacity);
    for (std::size_t i = 0; i < payload.size(); ++i) payload[i] = static_cast<unsigned char>(i * 7u + 3u);
    Require(sceAppMessagingSendMsg(runningAppId, 3, payload.data(), payload.size(), 0) == SYSTEM_SERVICE_OK);
    alignas(8) AppMessagingMessage message{};
    Require(sceAppMessagingTryReceiveMsg(&message) == SYSTEM_SERVICE_OK);
    Require(message.payloadSize == payloadCapacity);
    Require(std::memcmp(message.payload, payload.data(), payload.size()) == 0);
}

void TestRejectedArguments() {
    Require(sceAppMessagingSendMsg(runningAppId, 4, nullptr, 1, 0) == appMessagingNullPointer);
    Require(sceAppMessagingSendMsg(runningAppId, 4, reinterpret_cast<const void*>(0x10), 1, 0) == appMessagingNullPointer);
    alignas(8) AppMessagingMessage message{};
    RequireEmpty(&message);
}

void TestUnreadableOutputKeepsMessage() {
    Require(sceAppMessagingSendMsg(runningAppId, 5, nullptr, 0, 0) == SYSTEM_SERVICE_OK);
    errno = 72;
    Require(sceAppMessagingTryReceiveMsg(reinterpret_cast<AppMessagingMessage*>(0x10)) == appMessagingNullPointer);
    Require(errno == 72);
    alignas(8) AppMessagingMessage message{};
    Require(sceAppMessagingTryReceiveMsg(&message) == SYSTEM_SERVICE_OK);
    Require(message.messageType == 5);
}

void TestBlockingReceive() {
    std::thread sender([] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        Require(sceAppMessagingSendMsg(runningAppId, 0x42, nullptr, 0, 0) == SYSTEM_SERVICE_OK);
    });
    alignas(8) AppMessagingMessage message{};
    Require(sceAppMessagingReceiveMsg(&message) == SYSTEM_SERVICE_OK);
    Require(message.messageType == 0x42);
    sender.join();
}

void TestEventFlags() {
    std::uint64_t flags = 0xaaaaaaaaaaaaaaaaull;
    Require(sceAppMessagingTryGetEventFlag(1, &flags, 0) == appMessagingNoMessage);
    Require(flags == 0xaaaaaaaaaaaaaaaaull);
    Require(sceAppMessagingSetEventFlag(runningAppId, 0x3) == SYSTEM_SERVICE_OK);
    Require(sceAppMessagingTryGetEventFlag(0x1, &flags, 0) == SYSTEM_SERVICE_OK);
    Require(flags == 0x1);
    Require(sceAppMessagingTryGetEventFlag(0xf, &flags, 0) == SYSTEM_SERVICE_OK);
    Require(flags == 0x3);
    Require(sceAppMessagingTryGetEventFlag(0x2, &flags, 1) == SYSTEM_SERVICE_OK);
    Require(flags == 0x2);
    Require(sceAppMessagingTryGetEventFlag(0x2, &flags, 0) == appMessagingNoMessage);
    Require(sceAppMessagingSetEventFlag(runningAppId, 0x4) == SYSTEM_SERVICE_OK);
    Require(sceAppMessagingClearEventFlag(runningAppId, 0x1) == SYSTEM_SERVICE_OK);
    Require(sceAppMessagingTryGetEventFlag(0xf, &flags, 0) == SYSTEM_SERVICE_OK);
    Require(flags == 0x4);
    Require(sceAppMessagingClearEventFlag(runningAppId, 0xf) == SYSTEM_SERVICE_OK);
    Require(sceAppMessagingTryGetEventFlag(0xf, &flags, 0) == appMessagingNoMessage);
    Require(sceAppMessagingTryGetEventFlag(0xf, nullptr, 0) == appMessagingNullPointer);
    errno = 73;
    Require(sceAppMessagingTryGetEventFlag(0xf, reinterpret_cast<std::uint64_t*>(0x10), 0) == appMessagingNoMessage);
    Require(errno == 73);
    Require(sceAppMessagingSetEventFlag(runningAppId, 0x8) == SYSTEM_SERVICE_OK);
    errno = 74;
    Require(sceAppMessagingTryGetEventFlag(0xf, reinterpret_cast<std::uint64_t*>(0x10), 1) == appMessagingNullPointer);
    Require(errno == 74);
    Require(sceAppMessagingTryGetEventFlag(0xf, &flags, 0) == SYSTEM_SERVICE_OK);
    Require(flags == 0x8);
    Require(sceAppMessagingClearEventFlag(runningAppId, 0xf) == SYSTEM_SERVICE_OK);
}

void TestConcurrentSenders() {
    constexpr std::size_t senderCount = 4;
    constexpr std::size_t messagesPerSender = 25;
    std::vector<std::thread> senders;
    for (std::size_t sender = 0; sender < senderCount; ++sender) {
        senders.emplace_back([sender] {
            for (std::size_t i = 0; i < messagesPerSender; ++i) {
                Require(sceAppMessagingSendMsg(runningAppId, static_cast<std::uint32_t>(0x100 + sender), concurrentPayload, sizeof(concurrentPayload), 0) == SYSTEM_SERVICE_OK);
            }
        });
    }
    for (std::thread& sender : senders) sender.join();
    std::vector<std::size_t> received(senderCount, 0);
    alignas(8) AppMessagingMessage message{};
    for (std::size_t i = 0; i < senderCount * messagesPerSender; ++i) {
        Require(sceAppMessagingTryReceiveMsg(&message) == SYSTEM_SERVICE_OK);
        Require(message.messageType >= 0x100 && message.messageType < 0x100 + senderCount);
        Require(message.payloadSize == sizeof(concurrentPayload));
        Require(std::memcmp(message.payload, concurrentPayload, sizeof(concurrentPayload)) == 0);
        ++received[message.messageType - 0x100];
    }
    for (std::size_t sender = 0; sender < senderCount; ++sender) Require(received[sender] == messagesPerSender);
    RequireEmpty(&message);
}

}

int main() {
    TestEmptyQueue();
    TestSendAndTryReceive();
    TestFifoOrder();
    TestFullPayload();
    TestRejectedArguments();
    TestUnreadableOutputKeepsMessage();
    TestBlockingReceive();
    TestEventFlags();
    TestConcurrentSenders();
}
