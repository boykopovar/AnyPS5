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
#include "prx/libc/include/GuestArena.hpp"
#ifndef _WIN32
#include "prx/libc/include/GuestWriteWatch.hpp"
#endif
#include "prx/libSceHttp2/Transport.hpp"
#include "prx/libSceHttp2/include/Http2.hpp"
#include "prx/libSceNet/include/Net.hpp"
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <limits>
#include <string>
#include <thread>

namespace {

constexpr int nullPointer = static_cast<int>(0x817B1225);
constexpr int invalidValue = static_cast<int>(0x817B11FE);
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

void UnmappedSendRequest(int tmpl) {
    const std::string url = ServePlainHttpOnce("HTTP/1.1 200 OK\r\nContent-Length: 4\r\nConnection: close\r\n\r\ndone");
    const int request = sceHttp2CreateRequestWithURL(tmpl, "POST", url.c_str(), 8);
    Require(request > 0);
    auto* const unmapped = reinterpret_cast<const void*>(0x20);
    RequireErrno(sceHttp2SendRequest(request, unmapped, 8), invalidValue);
    std::array<char, 8> payload{'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h'};
    Require(sceHttp2SendRequest(request, payload.data(), payload.size()) == 0);
    Require(sceHttp2DeleteRequest(request) == 0);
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
    const int second = sceHttp2ReadData(request, buffer.data() + 16384, 16384);
    Require(second == 16384);
    for (int index = 0; index < second; ++index) Require(buffer[16384 + static_cast<std::size_t>(index)] == static_cast<std::uint8_t>('D'));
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

std::uintptr_t g_hostWriteExpectedA = 0;
std::uintptr_t g_hostWriteExpectedB = 0;
std::size_t g_hostWriteHits = 0;

void ClobberErrnoHostWriteHook(std::uintptr_t address, std::size_t) {
    if (address == g_hostWriteExpectedA || address == g_hostWriteExpectedB) {
        ++g_hostWriteHits;
    }
    errno = EIO;
}

struct ScopedHostWriteHook {
    ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ClobberErrnoHostWriteHook);
    }
    ~ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    }
};

struct GuardedPage {
    void* data = nullptr;
    std::size_t size = 0;

    GuardedPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        data = VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
        size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        void* mapped = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        data = mapped == MAP_FAILED ? nullptr : mapped;
#endif
    }

    ~GuardedPage() {
        if (!data) return;
#ifdef _WIN32
        VirtualFree(data, 0, MEM_RELEASE);
#else
        munmap(data, size);
#endif
    }

    bool SetReadOnly() const {
#ifdef _WIN32
        DWORD oldProtect = 0;
        return VirtualProtect(data, size, PAGE_READONLY, &oldProtect) != 0;
#else
        return mprotect(data, size, PROT_READ) == 0;
#endif
    }

    bool SetReadWrite() const {
#ifdef _WIN32
        DWORD oldProtect = 0;
        return VirtualProtect(data, size, PAGE_READWRITE, &oldProtect) != 0;
#else
        return mprotect(data, size, PROT_READ | PROT_WRITE) == 0;
#endif
    }
};

void ResponseMetadataUsesHostWrite(int tmpl) {
    const std::string response =
        "HTTP/1.1 200 OK\r\n"
        "Transfer-Encoding: chunked\r\n"
        "Trailer: X-Trailer\r\n"
        "Connection: close\r\n\r\n"
        "4\r\ntest\r\n"
        "0\r\n"
        "X-Trailer: ok\r\n\r\n";
    const std::string url = ServePlainHttpOnce(response);
    const int request = sceHttp2CreateRequestWithURL(tmpl, "GET", url.c_str(), 0);
    Require(request > 0);
    Require(sceHttp2SendRequest(request, nullptr, 0) == 0);
    std::array<char, 16> body{};
    int total = 0;
    while (true) {
        const int n = sceHttp2ReadData(request, body.data() + total, body.size() - static_cast<std::size_t>(total));
        Require(n >= 0);
        if (n == 0) break;
        total += n;
    }
    Require(total == 4);

    GuardedPage page;
    Require(page.data != nullptr);
    auto* base = static_cast<std::uint8_t*>(page.data);
    auto* kind = reinterpret_cast<int*>(base);
    auto* length = reinterpret_cast<std::uint64_t*>(base + 16);
    auto* headerPtr = reinterpret_cast<char**>(base + 32);
    auto* headerSize = reinterpret_cast<std::size_t*>(base + 48);

    {
        ScopedHostWriteHook hook;
        g_hostWriteExpectedA = reinterpret_cast<std::uintptr_t>(kind);
        g_hostWriteExpectedB = reinterpret_cast<std::uintptr_t>(length);
        g_hostWriteHits = 0;
        errno = EINVAL;
        Require(sceHttp2GetResponseContentLength(request, kind, length) == 0);
        Require(g_hostWriteHits >= 2);
        Require(errno == EINVAL);

        g_hostWriteExpectedA = reinterpret_cast<std::uintptr_t>(headerPtr);
        g_hostWriteExpectedB = reinterpret_cast<std::uintptr_t>(headerSize);
        g_hostWriteHits = 0;
        errno = EINVAL;
        Require(sceHttp2GetAllResponseHeaders(request, headerPtr, headerSize) == 0);
        Require(*headerPtr != nullptr && *headerSize > 0);
        Require(g_hostWriteHits >= 2);
        Require(errno == EINVAL);

        g_hostWriteHits = 0;
        errno = EINVAL;
        Require(sceHttp2GetAllTrailingHeaders(request, headerPtr, headerSize) == 0);
        Require(*headerPtr != nullptr && *headerSize > 0);
        Require(g_hostWriteHits >= 2);
        Require(errno == EINVAL);

        Require(page.SetReadOnly());
        g_hostWriteExpectedA = reinterpret_cast<std::uintptr_t>(kind);
        g_hostWriteExpectedB = reinterpret_cast<std::uintptr_t>(length);
        g_hostWriteHits = 0;
        errno = EINVAL;
        Require(sceHttp2GetResponseContentLength(request, kind, length) == nullPointer);
        Require(g_hostWriteHits >= 1);
        Require(errno == EINVAL);

        g_hostWriteExpectedA = reinterpret_cast<std::uintptr_t>(headerPtr);
        g_hostWriteExpectedB = reinterpret_cast<std::uintptr_t>(headerSize);
        g_hostWriteHits = 0;
        errno = EINVAL;
        Require(sceHttp2GetAllResponseHeaders(request, headerPtr, headerSize) == nullPointer);
        Require(g_hostWriteHits >= 1);
        Require(errno == EINVAL);

        g_hostWriteHits = 0;
        errno = EINVAL;
        Require(sceHttp2GetAllTrailingHeaders(request, headerPtr, headerSize) == nullPointer);
        Require(g_hostWriteHits >= 1);
        Require(errno == EINVAL);
    }

#ifndef _WIN32
    if (GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
        Require(page.SetReadWrite());
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(page.data, page.size);
        errno = EINVAL;
        Require(sceHttp2GetResponseContentLength(request, kind, length) == 0);
        Require(errno == EINVAL);
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(page.data, page.size);

        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(page.data, page.size);
        errno = EINVAL;
        Require(sceHttp2GetAllResponseHeaders(request, headerPtr, headerSize) == 0);
        Require(errno == EINVAL);
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(page.data, page.size);

        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(page.data, page.size);
        errno = EINVAL;
        Require(sceHttp2GetAllTrailingHeaders(request, headerPtr, headerSize) == 0);
        Require(errno == EINVAL);
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(page.data, page.size);
    }
#endif

    Require(sceHttp2DeleteRequest(request) == 0);
}

}

int main() {
    const int context = sceHttp2Init(1, 1, 0x10000, 4);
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
    UnmappedSendRequest(tmpl);
    OversizedSendRequest(tmpl);
    UnmappedGzipReadData(context);
    StalledReadReturnsCopiedPrefix(tmpl);
    ChunkedReadKeepsTimeoutAfterServerResumes(tmpl);
    CopyOutAcrossWritableBoundaryReturnsInvalidValue(tmpl);
    BoundaryReadReturnsPrefixAndStaysUsable(tmpl);
    PartialCopyOutToleratesShortReads(tmpl);
    ResponseMetadataUsesHostWrite(tmpl);

    std::puts("guest_http2_guest_pointers ok");
    return 0;
}
