#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#else
#include <netinet/in.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#include "SceTypes.hpp"
#include "prx/libSceHttp2/Transport.hpp"
#include "prx/libSceSsl/include/Ssl.hpp"
#include "prx/libSceHttp2/include/Http2.hpp"
#include "prx/libSceNet/include/Net.hpp"
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <future>
#include <limits>
#include <string>
#include <thread>

namespace {

constexpr int nullPointer = static_cast<int>(0x817B1225);
constexpr int invalidValue = static_cast<int>(0x817B11FE);
constexpr int notConnected = static_cast<int>(0x817B1065);
constexpr int receiveTimedOut = static_cast<int>(0x817B1222);
constexpr int savedErrno = 71;

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "HTTP2 guest pointer check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

#define RequireErrno(call, expected)  \
    do {                              \
        errno = savedErrno;           \
        Require((call) == (expected)); \
        Require(errno == savedErrno); \
    } while (0)

void APS5_VABI TextCallback(std::int32_t, const char*, std::uint32_t, void*) {}
void APS5_VABI DataCallback(std::int32_t, const void*, std::size_t, std::uint32_t, void*) {}
void APS5_VABI CloseCallback(std::int32_t, const std::uint16_t*, const char*, std::uint32_t, void*) {}
void APS5_VABI ErrorCallback(std::int32_t, std::int32_t, void*) {}

#ifdef _WIN32
void CloseSocket(SOCKET socket) {
    closesocket(socket);
}
#else
void CloseSocket(int socket) {
    close(socket);
}
#endif

std::atomic<int> stagedTransportFills{0};

std::int64_t FillStagedTransportRead(int socket, void* data, std::size_t size, int flags) {
    const int armed = stagedTransportFills.load(std::memory_order_relaxed);
    if (armed <= 0) return sceNetRecv(socket, data, size, flags);
    stagedTransportFills.store(armed - 1, std::memory_order_relaxed);
    auto* const bytes = static_cast<std::uint8_t*>(data);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    std::size_t received = 0;
    while (received < size) {
        const auto count = sceNetRecv(socket, bytes + received, size - received, flags);
        if (count > 0) {
            received += static_cast<std::size_t>(count);
            continue;
        }
        if (count == 0) break;
        if (*sceNetErrnoLoc() != 35) return count;
        if (std::chrono::steady_clock::now() >= deadline) {
            if (received) return static_cast<std::int64_t>(received);
            *sceNetErrnoLoc() = 35;
            return -1;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return static_cast<std::int64_t>(received);
}

std::string ServePlainHttpOnce(const std::string& response) {
#ifdef _WIN32
    const SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    Require(listener != INVALID_SOCKET);
#else
    const int listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    Require(listener >= 0);
#endif
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    Require(bind(listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0);
    Require(listen(listener, 8) == 0);
#ifdef _WIN32
    int size = sizeof(address);
#else
    socklen_t size = sizeof(address);
#endif
    Require(getsockname(listener, reinterpret_cast<sockaddr*>(&address), &size) == 0);
    const std::string url = "http://127.0.0.1:" + std::to_string(ntohs(address.sin_port)) + "/path";
    std::thread([listener, response] {
#ifdef _WIN32
        const SOCKET client = accept(listener, nullptr, nullptr);
        if (client == INVALID_SOCKET) {
            CloseSocket(listener);
            return;
        }
#else
        const int client = accept(listener, nullptr, nullptr);
        if (client < 0) {
            CloseSocket(listener);
            return;
        }
#endif
        std::array<char, 4096> input;
        std::string seen;
        while (seen.find("\r\n\r\n") == std::string::npos) {
            const auto got = recv(client, input.data(), static_cast<int>(input.size()), 0);
            if (got <= 0) break;
            seen.append(input.data(), static_cast<std::size_t>(got));
        }
        std::size_t sent = 0;
        while (sent < response.size()) {
            const auto wrote = send(client, response.data() + sent, static_cast<int>(response.size() - sent), 0);
            if (wrote <= 0) break;
            sent += static_cast<std::size_t>(wrote);
        }
        for (;;) {
            const auto drained = recv(client, input.data(), static_cast<int>(input.size()), 0);
            if (drained <= 0) break;
        }
        CloseSocket(client);
        CloseSocket(listener);
    }).detach();
    return url;
}

struct ResumedChunkedServer {
    std::string url;
    std::shared_future<void> tailSent;
};

ResumedChunkedServer ServeResumedChunkedBodyOnce() {
#ifdef _WIN32
    const SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    Require(listener != INVALID_SOCKET);
#else
    const int listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    Require(listener >= 0);
#endif
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    Require(bind(listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0);
    Require(listen(listener, 8) == 0);
#ifdef _WIN32
    int size = sizeof(address);
#else
    socklen_t size = sizeof(address);
#endif
    Require(getsockname(listener, reinterpret_cast<sockaddr*>(&address), &size) == 0);
    const std::string url = "http://127.0.0.1:" + std::to_string(ntohs(address.sin_port)) + "/path";
    const std::string headers = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n";
    const std::string chunkHeader = "4000\r\n";
    const std::string bodyAndTrailer = std::string(16384, 'C') + "\r\n0\r\nX-Trailer: value\r\n";
    const std::string tail = "\r\n";
    std::promise<void> tailPromise;
    auto tailSent = tailPromise.get_future().share();
    std::thread([listener, headers, chunkHeader, bodyAndTrailer, tail, tailPromise = std::move(tailPromise)]() mutable {
#ifdef _WIN32
        const SOCKET client = accept(listener, nullptr, nullptr);
        if (client == INVALID_SOCKET) {
            CloseSocket(listener);
            tailPromise.set_value();
            return;
        }
#else
        const int client = accept(listener, nullptr, nullptr);
        if (client < 0) {
            CloseSocket(listener);
            tailPromise.set_value();
            return;
        }
#endif
        std::array<char, 4096> input;
        std::string seen;
        while (seen.find("\r\n\r\n") == std::string::npos) {
            const auto got = recv(client, input.data(), static_cast<int>(input.size()), 0);
            if (got <= 0) break;
            seen.append(input.data(), static_cast<std::size_t>(got));
        }
        const auto sendAll = [&](const std::string& bytes) {
            std::size_t sent = 0;
            while (sent < bytes.size()) {
                const auto wrote = send(client, bytes.data() + sent, static_cast<int>(bytes.size() - sent), 0);
                if (wrote <= 0) return false;
                sent += static_cast<std::size_t>(wrote);
            }
            return true;
        };
        sendAll(headers);
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        sendAll(chunkHeader);
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        sendAll(bodyAndTrailer);
        std::this_thread::sleep_for(std::chrono::milliseconds(800));
        sendAll(tail);
        tailPromise.set_value();
        for (;;) {
            const auto drained = recv(client, input.data(), static_cast<int>(input.size()), 0);
            if (drained <= 0) break;
        }
        CloseSocket(client);
        CloseSocket(listener);
    }).detach();
    return {url, std::move(tailSent)};
}

std::string ServeStalledBodyOnce(const std::string& headers, const std::string& prefix) {
#ifdef _WIN32
    const SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    Require(listener != INVALID_SOCKET);
#else
    const int listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    Require(listener >= 0);
#endif
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    Require(bind(listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0);
    Require(listen(listener, 8) == 0);
#ifdef _WIN32
    int size = sizeof(address);
#else
    socklen_t size = sizeof(address);
#endif
    Require(getsockname(listener, reinterpret_cast<sockaddr*>(&address), &size) == 0);
    const std::string url = "http://127.0.0.1:" + std::to_string(ntohs(address.sin_port)) + "/path";
    std::thread([listener, headers, prefix] {
#ifdef _WIN32
        const SOCKET client = accept(listener, nullptr, nullptr);
        if (client == INVALID_SOCKET) {
            CloseSocket(listener);
            return;
        }
#else
        const int client = accept(listener, nullptr, nullptr);
        if (client < 0) {
            CloseSocket(listener);
            return;
        }
#endif
        std::array<char, 4096> input;
        std::string seen;
        while (seen.find("\r\n\r\n") == std::string::npos) {
            const auto got = recv(client, input.data(), static_cast<int>(input.size()), 0);
            if (got <= 0) break;
            seen.append(input.data(), static_cast<std::size_t>(got));
        }
        std::size_t sent = 0;
        while (sent < headers.size()) {
            const auto wrote = send(client, headers.data() + sent, static_cast<int>(headers.size() - sent), 0);
            if (wrote <= 0) break;
            sent += static_cast<std::size_t>(wrote);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        sent = 0;
        while (sent < prefix.size()) {
            const auto wrote = send(client, prefix.data() + sent, static_cast<int>(prefix.size() - sent), 0);
            if (wrote <= 0) break;
            sent += static_cast<std::size_t>(wrote);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(3000));
        CloseSocket(client);
        CloseSocket(listener);
    }).detach();
    return url;
}

void StalledReadReturnsCopiedPrefix(int tmpl) {
    const std::string headers = "HTTP/1.1 200 OK\r\nContent-Length: 32768\r\nConnection: close\r\n\r\n";
    const std::string prefix(16384, 'C');
    const std::string url = ServeStalledBodyOnce(headers, prefix);
    const int request = sceHttp2CreateRequestWithURL(tmpl, "GET", url.c_str(), 0);
    Require(request > 0);
    Require(sceHttp2SetRecvTimeOut(request, 200000) == 0);
    Require(sceHttp2SendRequest(request, nullptr, 0) == 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    std::array<std::uint8_t, 32768> buffer{};
    std::size_t seen = 0;
    int result = 0;
    while (seen < buffer.size() && (result = sceHttp2ReadData(request, buffer.data() + seen, buffer.size() - seen)) > 0)
        seen += static_cast<std::size_t>(result);
    Require(result == receiveTimedOut);
    Require(seen == prefix.size());
    for (std::size_t index = 0; index < seen; ++index) Require(buffer[index] == static_cast<std::uint8_t>('C'));
    Require(sceHttp2ReadData(request, buffer.data(), buffer.size()) == receiveTimedOut);
    Require(sceHttp2DeleteRequest(request) == 0);
}

void ChunkedReadKeepsTimeoutAfterServerResumes(int tmpl) {
    auto server = ServeResumedChunkedBodyOnce();
    const int request = sceHttp2CreateRequestWithURL(tmpl, "GET", server.url.c_str(), 0);
    Require(request > 0);
    Require(sceHttp2SetRecvTimeOut(request, 400000) == 0);
    Require(sceHttp2SendRequest(request, nullptr, 0) == 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    std::array<std::uint8_t, 32768> buffer{};
    std::size_t seen = 0;
    int result = 0;
    while (seen < buffer.size() && (result = sceHttp2ReadData(request, buffer.data() + seen, buffer.size() - seen)) > 0)
        seen += static_cast<std::size_t>(result);
    Require(result == receiveTimedOut);
    Require(seen == 16384);
    for (std::size_t index = 0; index < seen; ++index) Require(buffer[index] == static_cast<std::uint8_t>('C'));
    Require(server.tailSent.wait_for(std::chrono::seconds(2)) == std::future_status::ready);
    Require(sceHttp2ReadData(request, buffer.data(), buffer.size()) == receiveTimedOut);
    Require(sceHttp2DeleteRequest(request) == 0);
}

void UnmappedReadData(int tmpl) {
    const std::string url = ServePlainHttpOnce("HTTP/1.1 200 OK\r\nContent-Length: 32\r\nConnection: close\r\n\r\n" + std::string(32, 'B'));
    const int request = sceHttp2CreateRequestWithURL(tmpl, "GET", url.c_str(), 0);
    Require(request > 0);
    Require(sceHttp2SendRequest(request, nullptr, 0) == 0);
    auto* const unmapped = reinterpret_cast<void*>(0x10);
    RequireErrno(sceHttp2ReadData(request, unmapped, 16), invalidValue);
    Require(sceHttp2ReadData(request, unmapped, 16) == invalidValue);
    Require(sceHttp2DeleteRequest(request) == 0);
}

void UnmappedReadDataAsync(int tmpl) {
    const std::string url = ServePlainHttpOnce("HTTP/1.1 200 OK\r\nContent-Length: 32\r\nConnection: close\r\n\r\n" + std::string(32, 'B'));
    const int request = sceHttp2CreateRequestWithURL(tmpl, "GET", url.c_str(), 0);
    Require(request > 0);
    Require(sceHttp2SendRequest(request, nullptr, 0) == 0);
    auto* const unmapped = reinterpret_cast<void*>(0x10);
    Require(sceHttp2ReadDataAsync(request, unmapped, 16, nullptr, nullptr) == 0);
    Http2AsyncResult result{};
    Require(sceHttp2WaitAsync(request, &result, nullptr, nullptr) == 0);
    Require(result.req_id == request && result.event_type == 1 && result.result == invalidValue);
    Require(sceHttp2DeleteRequest(request) == 0);
}

void UnmappedAsyncOption(int tmpl) {
    const std::string url = ServePlainHttpOnce("HTTP/1.1 200 OK\r\nContent-Length: 4\r\nConnection: close\r\n\r\ndone");
    const int request = sceHttp2CreateRequestWithURL(tmpl, "GET", url.c_str(), 0);
    Require(request > 0);
    auto* const unmapped = reinterpret_cast<Http2AsyncOption*>(0x10);
    RequireErrno(sceHttp2SendRequestAsync(request, nullptr, 0, unmapped, nullptr), invalidValue);
    Http2AsyncResult result{};
    Require(sceHttp2WaitAsync(request, &result, nullptr, nullptr) == notConnected);
    Require(sceHttp2SendRequest(request, nullptr, 0) == 0);
    std::array<char, 4> body{};
    RequireErrno(sceHttp2ReadDataAsync(request, body.data(), body.size(), unmapped, nullptr), invalidValue);
    Require(sceHttp2WaitAsync(request, &result, nullptr, nullptr) == notConnected);
    Require(sceHttp2ReadData(request, body.data(), body.size()) == 4);
    Require(std::string(body.data(), body.size()) == "done");
    Require(sceHttp2DeleteRequest(request) == 0);
}

void UnmappedSendRequest(int tmpl) {
    const std::string url = ServePlainHttpOnce("HTTP/1.1 200 OK\r\nContent-Length: 4\r\nConnection: close\r\n\r\ndone");
    const int request = sceHttp2CreateRequestWithURL(tmpl, "POST", url.c_str(), 8);
    Require(request > 0);
    auto* const unmapped = reinterpret_cast<const void*>(0x20);
    Http2AsyncResult result{};
    RequireErrno(sceHttp2SendRequest(request, unmapped, 8), invalidValue);
    RequireErrno(sceHttp2SendRequestAsync(request, unmapped, 8, nullptr, nullptr), invalidValue);
    Require(sceHttp2WaitAsync(request, &result, nullptr, nullptr) == notConnected);
    std::array<char, 8> payload{'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h'};
    Require(sceHttp2SendRequest(request, payload.data(), payload.size()) == 0);
    Require(sceHttp2DeleteRequest(request) == 0);
    const int rejected = sceHttp2CreateRequestWithURL(tmpl, "POST", "https://example.invalid/rejected-body", 8);
    Require(rejected > 0);
    RequireErrno(sceHttp2SendRequestAsync(rejected, unmapped, 8, nullptr, nullptr), invalidValue);
    Require(sceHttp2SetTimeOut(rejected, 500000) == 0);
    Require(sceHttp2WaitAsync(rejected, &result, nullptr, nullptr) == notConnected);
    Require(sceHttp2DeleteRequest(rejected) == 0);
#ifdef _WIN32
    _putenv("APS5_NET_DISCONNECTED=1");
#else
    setenv("APS5_NET_DISCONNECTED", "1", 1);
#endif
    const int offline = sceHttp2CreateRequestWithURL(tmpl, "POST", "https://example.invalid/offline-body", 8);
    Require(offline > 0);
    RequireErrno(sceHttp2SendRequestAsync(offline, unmapped, 8, nullptr, nullptr), invalidValue);
    Require(sceHttp2SetTimeOut(offline, 500000) == 0);
    Require(sceHttp2WaitAsync(offline, &result, nullptr, nullptr) == notConnected);
    Require(sceHttp2SendRequestAsync(offline, payload.data(), payload.size(), nullptr, nullptr) == 0);
    Require(sceHttp2WaitAsync(offline, &result, nullptr, nullptr) == 0);
    Require(result.req_id == offline && result.event_type == 0 && result.result == static_cast<int>(0x80431063));
    Require(sceHttp2DeleteRequest(offline) == 0);
#ifdef _WIN32
    _putenv("APS5_NET_DISCONNECTED=");
#else
    unsetenv("APS5_NET_DISCONNECTED");
#endif
}

struct SynchronizedBodyServer {
    std::string url;
    std::shared_future<void> bodySent;
    std::promise<void> sendBody;
};

SynchronizedBodyServer ServeSynchronizedBodyOnce(const std::string& headers, const std::string& body) {
#ifdef _WIN32
    const SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    Require(listener != INVALID_SOCKET);
#else
    const int listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    Require(listener >= 0);
#endif
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    Require(bind(listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0);
    Require(listen(listener, 8) == 0);
#ifdef _WIN32
    int size = sizeof(address);
#else
    socklen_t size = sizeof(address);
#endif
    Require(getsockname(listener, reinterpret_cast<sockaddr*>(&address), &size) == 0);
    const std::string url = "http://127.0.0.1:" + std::to_string(ntohs(address.sin_port)) + "/path";
    std::promise<void> bodyPromise;
    auto bodySent = bodyPromise.get_future().share();
    std::promise<void> sendBodyPromise;
    auto sendBody = sendBodyPromise.get_future().share();
    std::thread([listener, headers, body, sendBody, bodyPromise = std::move(bodyPromise)]() mutable {
#ifdef _WIN32
        const SOCKET client = accept(listener, nullptr, nullptr);
        if (client == INVALID_SOCKET) {
            CloseSocket(listener);
            bodyPromise.set_value();
            return;
        }
#else
        const int client = accept(listener, nullptr, nullptr);
        if (client < 0) {
            CloseSocket(listener);
            bodyPromise.set_value();
            return;
        }
#endif
        std::array<char, 4096> input;
        std::string seen;
        while (seen.find("\r\n\r\n") == std::string::npos) {
            const auto got = recv(client, input.data(), static_cast<int>(input.size()), 0);
            if (got <= 0) break;
            seen.append(input.data(), static_cast<std::size_t>(got));
        }
        const auto sendAll = [&](const std::string& bytes) {
            std::size_t sent = 0;
            while (sent < bytes.size()) {
                const auto wrote = send(client, bytes.data() + sent, static_cast<int>(bytes.size() - sent), 0);
                if (wrote <= 0) return false;
                sent += static_cast<std::size_t>(wrote);
            }
            return true;
        };
        sendAll(headers);
        if (sendBody.wait_for(std::chrono::seconds(2)) != std::future_status::ready) {
            CloseSocket(client);
            CloseSocket(listener);
            bodyPromise.set_value();
            return;
        }
        sendAll(body);
        bodyPromise.set_value();
        std::this_thread::sleep_for(std::chrono::milliseconds(3000));
        for (;;) {
            const auto drained = recv(client, input.data(), static_cast<int>(input.size()), 0);
            if (drained <= 0) break;
        }
        CloseSocket(client);
        CloseSocket(listener);
    }).detach();
    return {url, std::move(bodySent), std::move(sendBodyPromise)};
}

void UnmappedWaitTimeout(int tmpl) {
    auto server = ServeSynchronizedBodyOnce("HTTP/1.1 200 OK\r\nContent-Length: 4\r\nConnection: close\r\n\r\n", "done");
    const int request = sceHttp2CreateRequestWithURL(tmpl, "GET", server.url.c_str(), 0);
    Require(request > 0);
    Require(sceHttp2SendRequest(request, nullptr, 0) == 0);
    std::array<char, 4> body{};
    Require(sceHttp2ReadDataAsync(request, body.data(), body.size(), nullptr, nullptr) == 0);
    Http2AsyncResult result{};
    RequireErrno(sceHttp2WaitAsync(request, &result, reinterpret_cast<std::uint32_t*>(0x10), nullptr), invalidValue);
    static const std::uint32_t readOnlyTimeout = 1000000;
    RequireErrno(sceHttp2WaitAsync(request, &result, const_cast<std::uint32_t*>(&readOnlyTimeout), nullptr), invalidValue);
    server.sendBody.set_value();
    std::uint32_t timeout = 2000000;
    Require(sceHttp2WaitAsync(request, &result, &timeout, nullptr) == 0);
    Require(timeout > 0 && timeout <= 2000000);
    Require(result.req_id == request && result.event_type == 1 && result.result == 4);
    Require(std::string(body.data(), body.size()) == "done");
    Require(sceHttp2DeleteRequest(request) == 0);
}

struct BoundaryBodyServer {
    std::string url;
    std::shared_future<void> prefixSent;
    std::shared_future<void> remainderSent;
    std::promise<void> sendBody;
};

BoundaryBodyServer ServeBoundaryBodyOnce(const std::string& headers, const std::string& prefix, const std::string& remainder) {
#ifdef _WIN32
    const SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    Require(listener != INVALID_SOCKET);
#else
    const int listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    Require(listener >= 0);
#endif
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    Require(bind(listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0);
    Require(listen(listener, 8) == 0);
#ifdef _WIN32
    int size = sizeof(address);
#else
    socklen_t size = sizeof(address);
#endif
    Require(getsockname(listener, reinterpret_cast<sockaddr*>(&address), &size) == 0);
    const std::string url = "http://127.0.0.1:" + std::to_string(ntohs(address.sin_port)) + "/path";
    std::promise<void> bodyPromise;
    auto prefixSent = bodyPromise.get_future().share();
    std::promise<void> remainderPromise;
    auto remainderSent = remainderPromise.get_future().share();
    std::promise<void> sendBodyPromise;
    auto sendBody = sendBodyPromise.get_future().share();
    std::thread([listener, headers, prefix, remainder, sendBody, bodyPromise = std::move(bodyPromise), remainderPromise = std::move(remainderPromise)]() mutable {
#ifdef _WIN32
        const SOCKET client = accept(listener, nullptr, nullptr);
        if (client == INVALID_SOCKET) {
            CloseSocket(listener);
            bodyPromise.set_value();
            remainderPromise.set_value();
            return;
        }
#else
        const int client = accept(listener, nullptr, nullptr);
        if (client < 0) {
            CloseSocket(listener);
            bodyPromise.set_value();
            remainderPromise.set_value();
            return;
        }
#endif
        std::array<char, 4096> input;
        std::string seen;
        while (seen.find("\r\n\r\n") == std::string::npos) {
            const auto got = recv(client, input.data(), static_cast<int>(input.size()), 0);
            if (got <= 0) break;
            seen.append(input.data(), static_cast<std::size_t>(got));
        }
        const auto sendAll = [&](const std::string& bytes) {
            std::size_t sent = 0;
            while (sent < bytes.size()) {
                const auto wrote = send(client, bytes.data() + sent, static_cast<int>(bytes.size() - sent), 0);
                if (wrote <= 0) return false;
                sent += static_cast<std::size_t>(wrote);
            }
            return true;
        };
        sendAll(headers);
        if (sendBody.wait_for(std::chrono::seconds(2)) != std::future_status::ready) {
            CloseSocket(client);
            CloseSocket(listener);
            bodyPromise.set_value();
            remainderPromise.set_value();
            return;
        }
        sendAll(prefix);
        bodyPromise.set_value();
        std::this_thread::sleep_for(std::chrono::milliseconds(600));
        sendAll(remainder);
        remainderPromise.set_value();
        std::this_thread::sleep_for(std::chrono::milliseconds(3000));
        for (;;) {
            const auto drained = recv(client, input.data(), static_cast<int>(input.size()), 0);
            if (drained <= 0) break;
        }
        CloseSocket(client);
        CloseSocket(listener);
    }).detach();
    return {url, std::move(prefixSent), std::move(remainderSent), std::move(sendBodyPromise)};
}

struct GuestBuffer {
    std::uint8_t* base = nullptr;
    std::size_t size = 0;
};

GuestBuffer ReadOnlyTailBuffer(std::size_t writable, std::size_t total) {
#ifdef _WIN32
    auto* const base = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, total, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    Require(base != nullptr);
    DWORD previous = 0;
    Require(VirtualProtect(base + writable, total - writable, PAGE_READONLY, &previous) != 0);
#else
    auto* const base = static_cast<std::uint8_t*>(mmap(nullptr, total, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(base != MAP_FAILED);
    Require(mprotect(base + writable, total - writable, PROT_READ) == 0);
#endif
    return {base, total};
}

void ReleaseGuestBuffer(const GuestBuffer& buffer) {
#ifdef _WIN32
    Require(VirtualFree(buffer.base, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(buffer.base, buffer.size) == 0);
#endif
}

void OversizedSendRequest(int tmpl) {
    constexpr std::size_t oversized = std::numeric_limits<std::size_t>::max();
    const int request = sceHttp2CreateRequestWithURL(tmpl, "POST", "http://127.0.0.1:1/oversized", oversized);
    Require(request > 0);
    auto* const unmapped = reinterpret_cast<const void*>(0x20);
    RequireErrno(sceHttp2SendRequest(request, unmapped, oversized), invalidValue);
    Require(sceHttp2DeleteRequest(request) == 0);
}

void CopyOutAcrossWritableBoundaryReturnsInvalidValue(int tmpl) {
    const std::string headers = "HTTP/1.1 200 OK\r\nContent-Length: 32768\r\nConnection: close\r\n\r\n";
    const std::string body(32768, 'C');
    auto server = ServeSynchronizedBodyOnce(headers, body);
    const int request = sceHttp2CreateRequestWithURL(tmpl, "GET", server.url.c_str(), 0);
    Require(request > 0);
    Require(sceHttp2SetRecvTimeOut(request, 400000) == 0);
    Require(sceHttp2SendRequest(request, nullptr, 0) == 0);
    server.sendBody.set_value();
    Require(server.bodySent.wait_for(std::chrono::seconds(2)) == std::future_status::ready);
    const auto buffer = ReadOnlyTailBuffer(16384, 32768);
    RequireErrno(sceHttp2ReadData(request, buffer.base + 8192, 16384), invalidValue);
    for (std::size_t index = 8192; index < 16384; ++index) Require(buffer.base[index] == static_cast<std::uint8_t>('C'));
    for (std::size_t index = 16384; index < 24576; ++index) Require(buffer.base[index] == 0);
    Require(sceHttp2ReadData(request, buffer.base, buffer.size) == invalidValue);
    ReleaseGuestBuffer(buffer);
    Require(sceHttp2DeleteRequest(request) == 0);
}

void PartialCopyOutToleratesShortReads(int tmpl) {
    const std::string headers = "HTTP/1.1 200 OK\r\nContent-Length: 32768\r\nConnection: close\r\n\r\n";
    const std::string body(32768, 'C');
    auto server = ServeSynchronizedBodyOnce(headers, body);
    const int request = sceHttp2CreateRequestWithURL(tmpl, "GET", server.url.c_str(), 0);
    Require(request > 0);
    Require(sceHttp2SetRecvTimeOut(request, 400000) == 0);
    Require(sceHttp2SendRequest(request, nullptr, 0) == 0);
    server.sendBody.set_value();
    Require(server.bodySent.wait_for(std::chrono::seconds(2)) == std::future_status::ready);
    const auto buffer = ReadOnlyTailBuffer(16384, 32768);
    std::size_t seen = 0;
    while (seen < 16384) {
        const int count = sceHttp2ReadData(request, buffer.base + seen, 16384 - seen);
        Require(count > 0);
        for (int index = 0; index < count; ++index) Require(buffer.base[seen + static_cast<std::size_t>(index)] == static_cast<std::uint8_t>('C'));
        seen += static_cast<std::size_t>(count);
    }
    Require(sceHttp2ReadData(request, buffer.base + 16384, 16384) == invalidValue);
    Require(sceHttp2ReadData(request, buffer.base, buffer.size) == invalidValue);
    ReleaseGuestBuffer(buffer);
    Require(sceHttp2DeleteRequest(request) == 0);
}

void BoundaryReadReturnsPrefixAndStaysUsable(int tmpl) {
    const std::string headers = "HTTP/1.1 200 OK\r\nContent-Length: 32768\r\nConnection: close\r\n\r\n";
    const std::string prefix(16384, 'C');
    const std::string remainder(16384, 'D');
    auto server = ServeBoundaryBodyOnce(headers, prefix, remainder);
    const int request = sceHttp2CreateRequestWithURL(tmpl, "GET", server.url.c_str(), 0);
    Require(request > 0);
    Require(sceHttp2SetRecvTimeOut(request, 300000) == 0);
    Require(sceHttp2SendRequest(request, nullptr, 0) == 0);
    std::array<std::uint8_t, 32768> buffer{};
    stagedTransportFills.store(1);
    Http2SetReadHook_nid_no_patch(FillStagedTransportRead);
    server.sendBody.set_value();
    Require(server.prefixSent.wait_for(std::chrono::seconds(2)) == std::future_status::ready);
    const int first = sceHttp2ReadData(request, buffer.data(), buffer.size());
    Http2SetReadHook_nid_no_patch(nullptr);
    stagedTransportFills.store(0);
    Require(first == 16384);
    for (int index = 0; index < first; ++index) Require(buffer[static_cast<std::size_t>(index)] == static_cast<std::uint8_t>('C'));
    Require(server.remainderSent.wait_for(std::chrono::seconds(2)) == std::future_status::ready);
    std::size_t second = 0;
    while (second < 16384) {
        const int count = sceHttp2ReadData(request, buffer.data() + 16384 + second, 16384 - second);
        Require(count > 0);
        second += static_cast<std::size_t>(count);
    }
    for (std::size_t index = 0; index < second; ++index) Require(buffer[16384 + index] == static_cast<std::uint8_t>('D'));
    Require(sceHttp2ReadData(request, buffer.data(), buffer.size()) == 0);
    Require(sceHttp2DeleteRequest(request) == 0);
}

void UnmappedGzipReadData(int context) {
    const int tmpl = sceHttp2CreateTemplate(context, "gzip-agent", 3, 0);
    Require(tmpl > 0);
    Require(sceHttp2SetInflateGZIPEnabled(tmpl, 1) == 0);
    const std::array<unsigned char, 55> gzip{{
        0x1f, 0x8b, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03,
        0x01, 0x20, 0x00, 0xdf, 0xff,
        'B', 'B', 'B', 'B', 'B', 'B', 'B', 'B', 'B', 'B', 'B', 'B', 'B', 'B', 'B', 'B',
        'B', 'B', 'B', 'B', 'B', 'B', 'B', 'B', 'B', 'B', 'B', 'B', 'B', 'B', 'B', 'B',
        0xbd, 0x31, 0x7d, 0x20, 0x20, 0x00, 0x00, 0x00}};
    const std::string body(gzip.begin(), gzip.end());
    const std::string url = ServePlainHttpOnce("HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\nContent-Length: 55\r\nConnection: close\r\n\r\n" + body);
    const int request = sceHttp2CreateRequestWithURL(tmpl, "GET", url.c_str(), 0);
    Require(request > 0);
    Require(sceHttp2SendRequest(request, nullptr, 0) == 0);
    auto* const unmapped = reinterpret_cast<void*>(0x30);
    RequireErrno(sceHttp2ReadData(request, unmapped, 16), invalidValue);
    Require(sceHttp2ReadData(request, unmapped, 16) == invalidValue);
    Require(sceHttp2DeleteRequest(request) == 0);
}

void PreservedHeaderValueAfterFailedCopy(int tmpl) {
#ifdef _WIN32
    const SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    Require(listener != INVALID_SOCKET);
#else
    const int listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    Require(listener >= 0);
#endif
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    Require(bind(listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0);
    Require(listen(listener, 8) == 0);
#ifdef _WIN32
    int size = sizeof(address);
#else
    socklen_t size = sizeof(address);
#endif
    Require(getsockname(listener, reinterpret_cast<sockaddr*>(&address), &size) == 0);
    const std::string url = "http://127.0.0.1:" + std::to_string(ntohs(address.sin_port)) + "/header-keep";
    std::string received;
    std::thread server([listener, &received] {
#ifdef _WIN32
        const SOCKET client = accept(listener, nullptr, nullptr);
        if (client == INVALID_SOCKET) {
            CloseSocket(listener);
            return;
        }
#else
        const int client = accept(listener, nullptr, nullptr);
        if (client < 0) {
            CloseSocket(listener);
            return;
        }
#endif
        std::array<char, 4096> input{};
        while (received.find("\r\n\r\n") == std::string::npos) {
            const auto got = recv(client, input.data(), static_cast<int>(input.size()), 0);
            if (got <= 0) break;
            received.append(input.data(), static_cast<std::size_t>(got));
        }
        const std::string response = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok";
        std::size_t sent = 0;
        while (sent < response.size()) {
            const auto wrote = send(client, response.data() + sent, static_cast<int>(response.size() - sent), 0);
            if (wrote <= 0) break;
            sent += static_cast<std::size_t>(wrote);
        }
        CloseSocket(client);
        CloseSocket(listener);
    });
    const int request = sceHttp2CreateRequestWithURL(tmpl, "GET", url.c_str(), 0);
    Require(request > 0);
    Require(sceHttp2AddRequestHeader(request, "X-Keep", "one", 0) == 0);
    auto* const unmapped = reinterpret_cast<const char*>(0x10);
    RequireErrno(sceHttp2AddRequestHeader(request, "X-Keep", unmapped, 0), invalidValue);
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t pageSize = info.dwPageSize ? info.dwPageSize : 4096;
    auto* const base = static_cast<char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(base != nullptr);
    DWORD previous = 0;
    Require(VirtualProtect(base + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0);
#else
    const long sysPage = sysconf(_SC_PAGESIZE);
    const std::size_t pageSize = sysPage > 0 ? static_cast<std::size_t>(sysPage) : 4096;
    auto* const base = static_cast<char*>(mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(base != MAP_FAILED);
    Require(mprotect(base + pageSize, pageSize, PROT_NONE) == 0);
#endif
    char* const valueSplit = base + pageSize - 3;
    valueSplit[0] = 'v';
    valueSplit[1] = 'a';
    valueSplit[2] = 'l';
    RequireErrno(sceHttp2AddRequestHeader(request, "X-Keep", valueSplit, 0), invalidValue);
#ifdef _WIN32
    Require(VirtualFree(base, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(base, pageSize * 2) == 0);
#endif
    Require(sceHttp2SendRequest(request, nullptr, 0) == 0);
    std::array<char, 4> body{};
    Require(sceHttp2ReadData(request, body.data(), body.size()) == 2);
    Require(sceHttp2DeleteRequest(request) == 0);
    server.join();

    int keepCount = 0;
    std::string keepValue;
    const std::size_t headerEnd = received.find("\r\n\r\n");
    Require(headerEnd != std::string::npos);
    std::size_t start = received.find("\r\n");
    while (start != std::string::npos && start < headerEnd) {
        start += 2;
        const std::size_t lineEnd = received.find("\r\n", start);
        if (lineEnd == std::string::npos || lineEnd > headerEnd) break;
        const std::string line = received.substr(start, lineEnd - start);
        const std::size_t colon = line.find(':');
        if (colon != std::string::npos) {
            std::string key = line.substr(0, colon);
            for (char& ch : key) {
                if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
            }
            if (key == "x-keep") {
                ++keepCount;
                std::size_t valueStart = colon + 1;
                while (valueStart < line.size() && (line[valueStart] == ' ' || line[valueStart] == '\t')) ++valueStart;
                keepValue = line.substr(valueStart);
            }
        }
        start = lineEnd;
    }
    Require(keepCount == 1 && keepValue == "one");
}

void CopiedStringsReachServer(int context) {
#ifdef _WIN32
    const SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    Require(listener != INVALID_SOCKET);
#else
    const int listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    Require(listener >= 0);
#endif
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    Require(bind(listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0);
    Require(listen(listener, 8) == 0);
#ifdef _WIN32
    int size = sizeof(address);
#else
    socklen_t size = sizeof(address);
#endif
    Require(getsockname(listener, reinterpret_cast<sockaddr*>(&address), &size) == 0);
    const std::string url = "http://127.0.0.1:" + std::to_string(ntohs(address.sin_port)) + "/edge-copy";
    std::string received;
    std::thread server([listener, &received] {
#ifdef _WIN32
        const SOCKET client = accept(listener, nullptr, nullptr);
        if (client == INVALID_SOCKET) {
            CloseSocket(listener);
            return;
        }
#else
        const int client = accept(listener, nullptr, nullptr);
        if (client < 0) {
            CloseSocket(listener);
            return;
        }
#endif
        std::array<char, 4096> input{};
        while (received.find("\r\n\r\n") == std::string::npos) {
            const auto got = recv(client, input.data(), static_cast<int>(input.size()), 0);
            if (got <= 0) break;
            received.append(input.data(), static_cast<std::size_t>(got));
        }
        const std::string response = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok";
        std::size_t sent = 0;
        while (sent < response.size()) {
            const auto wrote = send(client, response.data() + sent, static_cast<int>(response.size() - sent), 0);
            if (wrote <= 0) break;
            sent += static_cast<std::size_t>(wrote);
        }
        CloseSocket(client);
        CloseSocket(listener);
    });
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t pageSize = info.dwPageSize ? info.dwPageSize : 4096;
    auto* const base = static_cast<char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(base != nullptr);
    DWORD previous = 0;
    Require(VirtualProtect(base + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0);
#else
    const long sysPage = sysconf(_SC_PAGESIZE);
    const std::size_t pageSize = sysPage > 0 ? static_cast<std::size_t>(sysPage) : 4096;
    auto* const base = static_cast<char*>(mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(base != MAP_FAILED);
    Require(mprotect(base + pageSize, pageSize, PROT_NONE) == 0);
#endif
    char* const pageEnd = base + pageSize;
    constexpr char kAgent[] = "ua-edge";
    char* const agentAtEnd = pageEnd - sizeof(kAgent);
    std::memcpy(agentAtEnd, kAgent, sizeof(kAgent));
    const int edgeTmpl = sceHttp2CreateTemplate(context, agentAtEnd, 2, 0);
    Require(edgeTmpl > 0);
    std::memset(agentAtEnd, 'X', sizeof(kAgent) - 1);

    constexpr char kMethod[] = "POST";
    char* const methodAtEnd = pageEnd - sizeof(kMethod);
    std::memcpy(methodAtEnd, kMethod, sizeof(kMethod));
    const std::size_t urlBytes = url.size() + 1;
    char* const urlAtEnd = methodAtEnd - urlBytes;
    std::memcpy(urlAtEnd, url.c_str(), urlBytes);
    const int request = sceHttp2CreateRequestWithURL(edgeTmpl, methodAtEnd, urlAtEnd, 0);
    Require(request > 0);
    std::memset(methodAtEnd, 'X', sizeof(kMethod) - 1);
    std::memset(urlAtEnd, 'X', url.size());

    Require(sceHttp2AddRequestHeader(request, "X-Stay", "one", 0) == 0);
    auto* const unmapped = reinterpret_cast<const char*>(0x10);
    RequireErrno(sceHttp2RemoveRequestHeader(request, unmapped), invalidValue);
    char* const splitName = pageEnd - 6;
    std::memcpy(splitName, "X-Stay", 6);
    RequireErrno(sceHttp2RemoveRequestHeader(request, splitName), invalidValue);
#ifdef _WIN32
    Require(VirtualFree(base, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(base, pageSize * 2) == 0);
#endif
    Require(sceHttp2SendRequest(request, nullptr, 0) == 0);
    std::array<char, 4> body{};
    std::string responseBody;
    for (;;) {
        const int got = sceHttp2ReadData(request, body.data(), body.size());
        Require(got >= 0);
        if (got == 0) break;
        responseBody.append(body.data(), static_cast<std::size_t>(got));
    }
    Require(responseBody == "ok");
    Require(sceHttp2DeleteRequest(request) == 0);
    Require(sceHttp2DeleteTemplate(edgeTmpl) == 0);
    server.join();

    Require(received.rfind("POST /edge-copy HTTP/1.1\r\n", 0) == 0);
    int agentCount = 0;
    std::string agentValue;
    int stayCount = 0;
    std::string stayValue;
    const std::size_t headerEnd = received.find("\r\n\r\n");
    Require(headerEnd != std::string::npos);
    std::size_t start = received.find("\r\n");
    while (start != std::string::npos && start < headerEnd) {
        start += 2;
        const std::size_t lineEnd = received.find("\r\n", start);
        if (lineEnd == std::string::npos || lineEnd > headerEnd) break;
        const std::string line = received.substr(start, lineEnd - start);
        const std::size_t colon = line.find(':');
        if (colon != std::string::npos) {
            std::string key = line.substr(0, colon);
            for (char& ch : key) {
                if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
            }
            std::size_t valueStart = colon + 1;
            while (valueStart < line.size() && (line[valueStart] == ' ' || line[valueStart] == '\t')) ++valueStart;
            if (key == "user-agent") {
                ++agentCount;
                agentValue = line.substr(valueStart);
            } else if (key == "x-stay") {
                ++stayCount;
                stayValue = line.substr(valueStart);
            }
        }
        start = lineEnd;
    }
    Require(agentCount == 1 && agentValue == "ua-edge");
    Require(stayCount == 1 && stayValue == "one");
}

}

int main() {
    const int ssl = sceSslInit_nid_postfix(0x80000);
    Require(ssl > 0);
    const int context = sceHttp2Init(1, ssl, 0x80000, 4);
    Require(context > 0);
    const int tmpl = sceHttp2CreateTemplate(context, "agent", 3, 0);
    Require(tmpl > 0);
    const int box = sceHttp2CreateCookieBox(0x10000);
    Require(box > 0);

    auto* const unmapped = reinterpret_cast<void*>(0x10);
    int value = 0;

    RequireErrno(sceHttp2GetAuthEnabled(tmpl, static_cast<int*>(unmapped)), nullPointer);
    RequireErrno(sceHttp2GetAutoRedirect(tmpl, static_cast<int*>(unmapped)), nullPointer);
    RequireErrno(sceHttp2GetCookieBox(tmpl, static_cast<int*>(unmapped)), nullPointer);
    RequireErrno(sceHttp2GetCookieStats(box, static_cast<Http2CookieStats*>(unmapped)), invalidValue);
    RequireErrno(sceHttp2WebSocketCreateRequest(tmpl, "ws://127.0.0.1:8080/", TextCallback, DataCallback, CloseCallback, ErrorCallback, unmapped, 16, nullptr, nullptr), invalidValue);

    Require(sceHttp2GetAuthEnabled(tmpl, &value) == 0);
    Require(sceHttp2GetAutoRedirect(tmpl, &value) == 0);
    Http2CookieStats stats{};
    Require(sceHttp2GetCookieStats(box, &stats) == 0);

    const int request = sceHttp2CreateRequestWithURL(tmpl, "GET", "https://example.invalid/wait-async", 0);
    Require(request > 0);
#ifdef _WIN32
    _putenv("APS5_NET_DISCONNECTED=1");
#else
    setenv("APS5_NET_DISCONNECTED", "1", 1);
#endif
    Require(sceHttp2SendRequestAsync(request, nullptr, 0, nullptr, nullptr) == 0);
    RequireErrno(sceHttp2GetStatusCode(request, static_cast<int*>(unmapped)), nullPointer);
    RequireErrno(sceHttp2WaitAsync(request, static_cast<Http2AsyncResult*>(unmapped), nullptr, nullptr), nullPointer);
    static const Http2AsyncResult readOnlyResult{99, 99, 99};
    RequireErrno(sceHttp2WaitAsync(request, const_cast<Http2AsyncResult*>(&readOnlyResult), nullptr, nullptr), nullPointer);
    Require(readOnlyResult.req_id == 99 && readOnlyResult.event_type == 99 && readOnlyResult.result == 99);
    Http2AsyncResult completed{};
    Require(sceHttp2WaitAsync(request, &completed, nullptr, nullptr) == 0);
    Require(completed.req_id == request);
#ifdef _WIN32
    _putenv("APS5_NET_DISCONNECTED=");
#else
    unsetenv("APS5_NET_DISCONNECTED");
#endif
    Require(sceHttp2DeleteRequest(request) == 0);

    Require(sceNetInit_nid_postfix() == 0);
#ifdef _WIN32
    WSADATA startupData{};
    Require(WSAStartup(MAKEWORD(2, 2), &startupData) == 0);
#endif
    UnmappedReadData(tmpl);
    UnmappedReadDataAsync(tmpl);
    UnmappedAsyncOption(tmpl);
    UnmappedWaitTimeout(tmpl);
    UnmappedSendRequest(tmpl);
    OversizedSendRequest(tmpl);
    UnmappedGzipReadData(context);
    StalledReadReturnsCopiedPrefix(tmpl);
    ChunkedReadKeepsTimeoutAfterServerResumes(tmpl);
    CopyOutAcrossWritableBoundaryReturnsInvalidValue(tmpl);
    BoundaryReadReturnsPrefixAndStaysUsable(tmpl);
    PartialCopyOutToleratesShortReads(tmpl);
    PreservedHeaderValueAfterFailedCopy(tmpl);
    CopiedStringsReachServer(context);

    Require(sceHttp2DeleteCookieBox(box) == 0);
    Require(sceHttp2Term(context) == 0);
    Require(sceSslTerm_nid_postfix(ssl) == 0);
    std::puts("guest_http2_guest_pointers ok");
    return 0;
}
