#include "prx/libSceRudp/include/Api.hpp"
#include "SceTypes.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <utility>

extern "C" {

}

static void Require(bool value) { if (!value) std::abort(); }

static void APS5_VABI Handler(int, int, int, void*) {}
static int APS5_VABI SocketHandler(int, int, const std::uint8_t*, std::uint32_t, const void*, std::uint32_t, void*) { return 0; }

static void CheckOptions(int context) {
    constexpr int invalidArgument = static_cast<int>(0x80770004u);
    constexpr int invalidOption = static_cast<int>(0x80770005u);
    constexpr int invalidContextId = static_cast<int>(0x80770003u);
    constexpr std::uint32_t notAcceptable = 0x80770011u;
    constexpr std::array<std::pair<int, std::uint32_t>, 17> defaults{{
        {1, 1346}, {2, 65536}, {3, 65536}, {4, 0}, {5, 1}, {6, 1}, {7, 1}, {8, 0},
        {9, 60000}, {10, 0}, {11, 30}, {13, 10}, {15, 0}, {16, 0}, {17, 0}, {18, 0}, {19, 20000},
    }};
    int other = -1;
    Require(sceRudpCreateContext(Handler, nullptr, &other) == 0);
    std::array<unsigned char, 6> buffer{};
    for (const auto& [option, initial] : defaults) {
        std::uint32_t result = 0;
        Require(sceRudpGetOption(context, option, &result, sizeof(result)) == 0);
        Require(result == initial);
        for (std::uint32_t value : {0u, 1u, 0x80000000u, 0xffffffffu}) {
            buffer.fill(0xa5);
            std::memcpy(buffer.data() + 1, &value, sizeof(value));
            Require(sceRudpSetOption(context, option, buffer.data() + 1, sizeof(value)) == 0);
            buffer.fill(0xa5);
            Require(sceRudpGetOption(context, option, buffer.data() + 1, sizeof(value)) == 0);
            std::memcpy(&result, buffer.data() + 1, sizeof(result));
            Require(result == value && buffer.front() == 0xa5 && buffer.back() == 0xa5);
            Require(sceRudpGetOption(other, option, &result, sizeof(result)) == 0);
            Require(result == initial);
        }
        for (std::uint32_t length : {0u, 1u, 3u, 5u, 8u, std::numeric_limits<std::uint32_t>::max()}) {
            Require(sceRudpSetOption(context, option, &initial, length) == invalidArgument);
            buffer.fill(0xa5);
            Require(sceRudpGetOption(context, option, buffer.data() + 1, length) == invalidArgument);
            for (auto byte : buffer) Require(byte == 0xa5);
        }
        Require(sceRudpSetOption(context, option, nullptr, sizeof(result)) == invalidArgument);
        Require(sceRudpSetOption(context, option, reinterpret_cast<const void*>(0x10), sizeof(result)) == invalidArgument);
        Require(sceRudpGetOption(context, option, nullptr, sizeof(result)) == invalidArgument);
        Require(sceRudpGetOption(context, option, reinterpret_cast<void*>(0x10), sizeof(result)) == invalidArgument);
        Require(sceRudpGetOption(context, option, &result, sizeof(result)) == 0);
        Require(result == 0xffffffffu);
    }
    for (int option : {std::numeric_limits<int>::min(), -1, 0, 21, std::numeric_limits<int>::max()}) {
        Require(sceRudpSetOption(context, option, nullptr, 0) == invalidOption);
        buffer.fill(0xa5);
        Require(sceRudpGetOption(context, option, buffer.data() + 1, 4) == invalidOption);
        for (auto byte : buffer) Require(byte == 0xa5);
    }
    std::uint32_t value = 0;
    Require(sceRudpSetOption(context, 20, nullptr, 0) == invalidOption);
    for (int current : {context, other}) {
        value = 0;
        Require(sceRudpGetOption(current, 20, &value, sizeof(value)) == 0 && value == notAcceptable);
        value = 0xa5a5a5a5u;
        Require(sceRudpGetOption(current, 20, &value, 8) == invalidArgument && value == 0xa5a5a5a5u);
    }
    value = 0xa5a5a5a5u;
    Require(sceRudpGetOption(-1, 1, &value, sizeof(value)) == invalidArgument);
    Require(sceRudpGetOption(12345, 1, nullptr, sizeof(value)) == invalidArgument);
    Require(sceRudpGetOption(12345, 1, &value, sizeof(value)) == invalidContextId);
    Require(sceRudpGetOption(context, 0, nullptr, sizeof(value)) == invalidArgument);
    Require(sceRudpGetOption(context, 1, &value, 0x100000004ull) == invalidArgument);
    Require(value == 0xa5a5a5a5u);
    Require(sceRudpGetOption(context, 12, &value, sizeof(value)) == 0 && value == 1);
    for (const std::uint32_t input : {0u, 1u, 2u, 0x100u, 0x10000u, 0x80000000u, 0xffffffffu}) {
        Require(sceRudpSetOption(context, 12, &input, sizeof(input)) == 0);
        Require(sceRudpGetOption(context, 12, &value, sizeof(value)) == 0 && value == (input != 0 ? 1u : 0u));
        Require(sceRudpGetOption(other, 12, &value, sizeof(value)) == 0 && value == 1);
    }
    for (const std::uint32_t length : {0u, 1u, 3u, 5u, 8u, std::numeric_limits<std::uint32_t>::max()}) {
        Require(sceRudpSetOption(context, 12, &value, length) == invalidArgument);
        Require(sceRudpGetOption(context, 12, &value, length) == invalidArgument);
        Require(sceRudpSetOption(context, 14, &value, length) == invalidOption);
        Require(sceRudpSetOption(context, 14, nullptr, length) == invalidArgument);
    }
    Require(sceRudpSetOption(context, 12, nullptr, 4) == invalidArgument);
    Require(sceRudpGetOption(context, 12, nullptr, 4) == invalidArgument);
    Require(sceRudpSetOption(context, 14, &value, 4) == invalidOption);
    Require(sceRudpSetOption(context, 14, nullptr, 4) == invalidArgument);
    for (int current : {context, other}) {
        for (int read = 0; read < 2; ++read) {
            value = 0xa5a5a5a5u;
            Require(sceRudpGetOption(current, 14, &value, sizeof(value)) == 0 && value == 0);
        }
        value = 0xa5a5a5a5u;
        Require(sceRudpGetOption(current, 14, &value, 3) == invalidArgument && value == 0xa5a5a5a5u);
    }
    Require(sceRudpTerminate(other) == 0);
}

int main() {
    constexpr int notInitialized = static_cast<int>(0x80770001u);
    constexpr int invalidContextId = static_cast<int>(0x80770003u);
    constexpr int invalidArgument = static_cast<int>(0x80770004u);
    constexpr int invalidOption = static_cast<int>(0x80770005u);
    constexpr int connRefused = static_cast<int>(0x8077000Au);
    constexpr int notAcceptable = static_cast<int>(0x80770011u);
    alignas(16) static unsigned char pool[0x10000];

    Require(sceRudpActivate(-1, nullptr, 0) == static_cast<int>(0x80770001));

    Require(sceRudpEnableInternalIOThread(0, 0) == notInitialized);

    Require(sceRudpSetEventHandler(SocketHandler, nullptr) == notInitialized);

    Require(sceRudpBind(0, 0, 0, 0) == notInitialized);
    Require(sceRudpBind(12345, 0, 0, 0) == notInitialized);

    Require(sceRudpSetOption(0, 0, nullptr, 0) == notInitialized);
    Require(sceRudpSetOption(12345, 0, nullptr, 0) == notInitialized);
    Require(sceRudpGetOption(12345, 0, nullptr, 0) == notInitialized);

    Require(sceRudpInitiate(0, nullptr, 0, 0) == notInitialized);
    Require(sceRudpInitiate(12345, nullptr, 0, 0) == notInitialized);

    {
        unsigned char status[64] = {};
        Require(sceRudpGetContextStatus(0, status, sizeof(status)) == notInitialized);
        Require(sceRudpGetContextStatus(12345, status, sizeof(status)) == notInitialized);
    }
    Require(sceRudpCreateContext(Handler, nullptr, nullptr) == notInitialized);

    Require(sceRudpWrite(0, nullptr, 0, 0) == notInitialized);
    Require(sceRudpWrite(12345, nullptr, 0, 0) == notInitialized);

    Require(sceRudpRead(0, nullptr, 0, 0, nullptr) == notInitialized);
    Require(sceRudpRead(12345, nullptr, 0, 0, nullptr) == notInitialized);

    Require(sceRudpInit_nid_postfix(pool, sizeof(pool)) == 0);

    Require(sceRudpActivate(-1, nullptr, 0) == static_cast<int>(0x80770004));

    constexpr int internalIoThreadEnabled = static_cast<int>(0x80770010);
    Require(sceRudpEnableInternalIOThread(0, 0) == 0);
    Require(sceRudpEnableInternalIOThread(1024, 1) == internalIoThreadEnabled);
    Require(sceRudpProcessEvents(0) == internalIoThreadEnabled);
    Require(sceRudpEnd() == 0);
    Require(sceRudpInit_nid_postfix(pool, sizeof(pool)) == 0);

    Require(sceRudpBind(12345, 0, 0, 2) == invalidContextId);

    Require(sceRudpSetOption(12345, 0, nullptr, 0) == invalidContextId);
    Require(sceRudpGetOption(12345, 0, nullptr, 0) == invalidArgument);
    Require(sceRudpGetOption(-1, 1, nullptr, 4) == invalidArgument);
    Require(sceRudpSetOption(-1, 1, nullptr, 4) == invalidContextId);

    Require(sceRudpInitiate(12345, nullptr, 0, 0) == invalidContextId);

    {
        unsigned char status[0x30] = {};
        Require(sceRudpGetContextStatus(12345, status, sizeof(status)) == invalidContextId);
        Require(sceRudpGetContextStatus(12345, status, 0x31) == invalidArgument);
        Require(sceRudpGetContextStatus(12345, nullptr, sizeof(status)) == invalidArgument);
        Require(sceRudpGetContextStatus(-1, status, sizeof(status)) == invalidArgument);
    }

    unsigned char ioBuffer[16]{};
    Require(sceRudpWrite(-1, ioBuffer, sizeof(ioBuffer), 0) == invalidArgument);
    Require(sceRudpWrite(12345, nullptr, 0, 0) == invalidArgument);
    Require(sceRudpWrite(12345, ioBuffer, sizeof(ioBuffer), 0) == invalidContextId);

    Require(sceRudpRead(-1, ioBuffer, 0, 0, nullptr) == invalidArgument);
    Require(sceRudpRead(12345, nullptr, 0, 0, nullptr) == invalidArgument);
    Require(sceRudpRead(12345, ioBuffer, 0, 0, nullptr) == invalidContextId);

    int ctx = -1;
    Require(sceRudpCreateContext(Handler, nullptr, &ctx) == 0);
    Require(ctx >= 0);

    Require(sceRudpActivate(ctx, nullptr, 0) == static_cast<int>(0x80770004));
    unsigned char address[34]{};
    Require(sceRudpActivate(-1, address, sizeof(address)) == static_cast<int>(0x80770004));
    Require(sceRudpBind(ctx, 5, 0, 2) == 0);
    Require(sceRudpActivate(ctx, address, sizeof(address)) == static_cast<int>(0x80770022u));
    Require(sceRudpActivate(12345, address, sizeof(address)) == static_cast<int>(0x80770022u));

    Require(sceRudpSetOption(ctx, 0, nullptr, 0) == invalidOption);
    CheckOptions(ctx);

    Require(sceRudpInitiate(ctx, nullptr, 0, 0) == connRefused);

    {
        unsigned char status[64];
        std::memset(status, 0x5a, sizeof(status));
        Require(sceRudpGetContextStatus(ctx, status, sizeof(status)) == invalidArgument);
        Require(sceRudpGetContextStatus(ctx, status, 0) == invalidArgument);
        Require(sceRudpGetContextStatus(ctx, status, 0x100000010ull) == invalidArgument);
        for (std::size_t i = 0; i < sizeof(status); ++i) Require(status[i] == 0x5a);
        Require(sceRudpGetContextStatus(ctx, status, 0x30) == 0);
        for (std::size_t i = 0; i < sizeof(status); ++i) Require(status[i] == (i >= 0x30 ? 0x5a : i >= 4 && i < 8 ? 0xFF : 0));
        std::memset(status, 0x5a, sizeof(status));
        Require(sceRudpGetContextStatus(ctx, status, 6) == 0);
        for (std::size_t i = 0; i < sizeof(status); ++i) Require(status[i] == (i >= 6 ? 0x5a : i >= 4 ? 0xFF : 0));
        errno = 71;
        Require(sceRudpGetContextStatus(ctx, reinterpret_cast<void*>(0x10), 0x30) == invalidArgument);
        Require(errno == 71);
    }
    Require(sceRudpGetContextStatus(ctx, nullptr, 0x30) == invalidArgument);

    Require(sceRudpWrite(ctx, nullptr, sizeof(ioBuffer), 0) == invalidArgument);
    Require(sceRudpWrite(ctx, ioBuffer, 0, 0) == invalidArgument);
    Require(sceRudpWrite(ctx, ioBuffer, sizeof(ioBuffer), 0) == notAcceptable);
    Require(sceRudpWrite(ctx, ioBuffer, sizeof(ioBuffer), -1) == notAcceptable);
    Require(sceRudpWrite(ctx, reinterpret_cast<const void*>(0x10), sizeof(ioBuffer), 0) == notAcceptable);

    Require(sceRudpRead(ctx, nullptr, 0, 0, nullptr) == invalidArgument);
    Require(sceRudpRead(ctx, ioBuffer, 0, 0, nullptr) == notAcceptable);
    Require(sceRudpRead(ctx, reinterpret_cast<void*>(0x10), sizeof(ioBuffer), 0, nullptr) == notAcceptable);
    unsigned char readStatus[16];
    std::memset(readStatus, 0xdd, sizeof(readStatus));
    readStatus[0] = 13;
    Require(sceRudpRead(ctx, ioBuffer, sizeof(ioBuffer), 0, readStatus) == invalidArgument);
    Require(readStatus[0] == 13);
    for (std::size_t i = 1; i < sizeof(readStatus); ++i) Require(readStatus[i] == 0xdd);
    std::memset(readStatus, 0xdd, sizeof(readStatus));
    readStatus[0] = 0;
    Require(sceRudpRead(ctx, ioBuffer, sizeof(ioBuffer), 0, readStatus) == notAcceptable);
    Require(readStatus[0] == 0);
    for (std::size_t i = 1; i < sizeof(readStatus); ++i) Require(readStatus[i] == 0xdd);
    std::memset(readStatus, 0xdd, sizeof(readStatus));
    readStatus[0] = 12;
    Require(sceRudpRead(ctx, ioBuffer, sizeof(ioBuffer), 0x1ff, readStatus) == notAcceptable);
    Require(readStatus[0] == 12);
    for (std::size_t i = 1; i < 12; ++i) Require(readStatus[i] == 0);
    for (std::size_t i = 12; i < sizeof(readStatus); ++i) Require(readStatus[i] == 0xdd);
    errno = 71;
    Require(sceRudpRead(ctx, ioBuffer, sizeof(ioBuffer), 0, reinterpret_cast<void*>(0x10)) == invalidArgument);
    Require(errno == 71);
    std::memset(readStatus, 0xdd, sizeof(readStatus));
    readStatus[0] = 4;
    Require(sceRudpRead(12345, ioBuffer, sizeof(ioBuffer), 0, readStatus) == invalidContextId);
    Require(readStatus[0] == 4);
    for (std::size_t i = 1; i < sizeof(readStatus); ++i) Require(readStatus[i] == 0xdd);

    Require(sceRudpSetEventHandler(SocketHandler, nullptr) == 0);
    {
        int listener = -1;
        Require(sceRudpCreateContext(Handler, nullptr, &listener) == 0);
        Require(sceRudpBind(listener, 6, 0, 2) == 0);
        Require(sceRudpListen(listener, 1) == 0);
        unsigned char status[0x30];
        std::memset(status, 0x5a, sizeof(status));
        Require(sceRudpGetContextStatus(listener, status, sizeof(status)) == 0);
        for (std::size_t i = 0; i < sizeof(status); ++i) Require(status[i] == (i == 0 ? 6 : i >= 4 && i < 8 ? 0xFF : 0));
        Require(sceRudpTerminate(listener) == 0);
        Require(sceRudpProcessEvents(0) == 0);
    }
    {
        constexpr int notBound = static_cast<int>(0x80770013u);
        constexpr int notAcceptable = static_cast<int>(0x80770011u);
        constexpr int inProgress = static_cast<int>(0x80770021u);
        Require(sceRudpActivate(12345, address, sizeof(address)) == invalidContextId);
        int created = -1;
        Require(sceRudpCreateContext(Handler, nullptr, &created) == 0);
        Require(sceRudpActivate(created, address, 0x10) == notBound);
        int listening = -1;
        Require(sceRudpCreateContext(Handler, nullptr, &listening) == 0);
        Require(sceRudpBind(listening, 7, 0, 2) == 0);
        Require(sceRudpListen(listening, 1) == 0);
        Require(sceRudpActivate(listening, address, 0x10) == notAcceptable);
        int p2p = -1;
        Require(sceRudpCreateContext(Handler, nullptr, &p2p) == 0);
        Require(sceRudpBind(p2p, 8, 0x3000, 1) == 0);
        Require(sceRudpActivate(p2p, address, 0) == 0);
        Require(sceRudpActivate(p2p, address, 0x10) == inProgress);
        unsigned char status[0x30];
        std::memset(status, 0x5a, sizeof(status));
        Require(sceRudpGetContextStatus(p2p, status, sizeof(status)) == 0);
        for (std::size_t i = 0; i < sizeof(status); ++i) Require(status[i] == (i == 0 ? 1 : i >= 4 && i < 8 ? 0xFF : 0));
        int server = -1;
        Require(sceRudpCreateContext(Handler, nullptr, &server) == 0);
        Require(sceRudpBind(server, 9, 0, 2) == 0);
        address[0] = 0xff;
        address[1] = 0x1e;
        Require(sceRudpActivate(server, address, 0xffffffffu) == 0);
        Require(sceRudpActivate(server, address, 2) == inProgress);
        Require(sceRudpListen(server, 1) == notAcceptable && sceRudpListen(p2p, 1) == notAcceptable);
        std::memset(status, 0x5a, sizeof(status));
        Require(sceRudpGetContextStatus(server, status, sizeof(status)) == 0 && status[0] == 1);
        Require(sceRudpTerminate(p2p) == 0);
        Require(sceRudpActivate(p2p, address, 0x10) == invalidContextId);
        Require(sceRudpGetContextStatus(p2p, status, sizeof(status)) == invalidContextId);
        Require(sceRudpTerminate(server) == 0 && sceRudpTerminate(listening) == 0 && sceRudpTerminate(created) == 0);
        int rebound = -1;
        Require(sceRudpCreateContext(Handler, nullptr, &rebound) == 0);
        Require(sceRudpBind(rebound, 9, 0x2711, 2) == 0);
        Require(sceRudpTerminate(rebound) == 0);
        Require(sceRudpProcessEvents(0) == 0);
    }

    Require(sceRudpTerminate(ctx) == 0);
    Require(sceRudpGetOption(ctx, 1, nullptr, 4) == invalidArgument);
    Require(sceRudpSetOption(ctx, 1, nullptr, 4) == invalidContextId);
    Require(sceRudpEnd() == 0);
    Require(sceRudpGetOption(ctx, 1, nullptr, 4) == notInitialized);
    Require(sceRudpSetOption(ctx, 1, nullptr, 4) == notInitialized);
    Require(sceRudpInit_nid_postfix(pool, sizeof(pool)) == 0);
    Require(sceRudpGetOption(ctx, 1, nullptr, 4) == invalidArgument);
    Require(sceRudpCreateContext(Handler, nullptr, &ctx) == 0);
    CheckOptions(ctx);
    Require(sceRudpEnd() == 0);
    return 0;
}
