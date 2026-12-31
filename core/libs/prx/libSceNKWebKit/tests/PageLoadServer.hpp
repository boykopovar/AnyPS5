#pragma once

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#endif

#include "prx/libSceNKWebKit/tests/PageLoadScene.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <deque>
#include <functional>
#include <initializer_list>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace PageLoadServer {

using namespace PageLoadScene;
using namespace std::chrono_literals;

#ifdef _WIN32
using Socket = SOCKET;
inline void CloseSocket(Socket socket) { closesocket(socket); }
#else
using Socket = int;
inline void CloseSocket(Socket socket) { close(socket); }
#endif

constexpr auto kNoSocket = static_cast<Socket>(-1);
constexpr char kTlsHandshake = 0x16;
constexpr auto kLongestWait = 60s;

struct Listener {
    Listener() {
        Require(socket != kNoSocket);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t length = sizeof(address);
        Require(bind(socket, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0);
        Require(getsockname(socket, reinterpret_cast<sockaddr*>(&address), &length) == 0);
        port = ntohs(address.sin_port);
    }
    Listener(const Listener&) = delete;
    Listener& operator=(const Listener&) = delete;
    ~Listener() { CloseSocket(socket); }

    Socket socket = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    unsigned port = 0;
};

struct Reply {
    std::string text;
    bool staysOpen = false;
    std::string rest = {};
    bool skipsBody = false;
};

class Server {
public:
    Server() {
        Require(listen(listener.socket, 16) == 0);
        root = "http://127.0.0.1:" + std::to_string(listener.port) + "/";
        thread = std::thread([this] { Accept(); });
    }
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;
    ~Server() {
        isClosing = true;
        const Socket waker = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address.sin_port = htons(static_cast<std::uint16_t>(listener.port));
        connect(waker, reinterpret_cast<sockaddr*>(&address), sizeof(address));
        thread.join();
        CloseSocket(waker);
        for (auto& connection : connections) connection.join();
    }

    void Serve(const std::string& path, std::deque<Reply> list) {
        const std::lock_guard lock(mutex);
        replies["/" + path] = std::move(list);
    }

    void SendRest() {
        ++releases;
        std::this_thread::sleep_for(200ms);
    }

    std::vector<std::string> TakeRequests() {
        const std::lock_guard lock(mutex);
        return std::exchange(requests, {});
    }

    std::string root;
    std::atomic<std::size_t> waitingAnswers{0};

private:
    void Accept() {
        while (true) {
            const Socket client = accept(listener.socket, nullptr, nullptr);
            if (isClosing) return CloseSocket(client);
            if (client != kNoSocket) connections.emplace_back([this, client] { Answer(client); });
        }
    }

    void Answer(Socket client) {
        const auto release = releases.load();
        std::string request;
        char buffer[4096];
        while (request.find("\r\n\r\n") == std::string::npos) {
            const auto received = recv(client, buffer, sizeof(buffer), 0);
            if (received <= 0 || (request.empty() && buffer[0] == kTlsHandshake)) return CloseSocket(client);
            request.append(buffer, static_cast<std::size_t>(received));
        }
        if (!SkipsBodyOf(request) && !ReceiveBody(client, request)) return CloseSocket(client);
        const auto reply = Next(std::move(request));
#ifdef MSG_NOSIGNAL
        constexpr int flags = MSG_NOSIGNAL;
#else
        constexpr int flags = 0;
#endif
        if (reply.staysOpen || reply.skipsBody) ++waitingAnswers;
        if (!reply.text.empty()) send(client, reply.text.data(), static_cast<int>(reply.text.size()), flags);
        if (!reply.rest.empty()) {
            while (releases == release && !isClosing) std::this_thread::sleep_for(1ms);
            send(client, reply.rest.data(), static_cast<int>(reply.rest.size()), flags);
        }
        if (reply.staysOpen) {
            recv(client, buffer, sizeof(buffer), 0);
            --waitingAnswers;
        }
        CloseSocket(client);
    }

    static std::string PathOf(const std::string& request) {
        const auto start = request.find(' ') + 1;
        return request.substr(start, request.find(' ', start) - start);
    }

    bool SkipsBodyOf(const std::string& request) {
        const std::lock_guard lock(mutex);
        const auto list = replies.find(PathOf(request));
        return list != replies.end() && !list->second.empty() && list->second.front().skipsBody;
    }

    static bool ReceiveBody(Socket client, std::string& request) {
        constexpr std::string_view kLength = "\r\nContent-Length: ", kContinue = "HTTP/1.1 100 Continue\r\n\r\n";
        const auto length = request.find(kLength);
        if (length == std::string::npos) return true;
        const auto end = request.find("\r\n\r\n") + 4 + std::stoul(request.substr(length + kLength.size()));
        if (request.find("\r\nExpect: 100-continue\r\n") != std::string::npos) send(client, kContinue.data(), static_cast<int>(kContinue.size()), 0);
        char buffer[4096];
        while (request.size() < end) {
            const auto received = recv(client, buffer, sizeof(buffer), 0);
            if (received <= 0) return false;
            request.append(buffer, static_cast<std::size_t>(received));
        }
        return true;
    }

    Reply Next(std::string request) {
        const std::lock_guard lock(mutex);
        auto& list = replies[PathOf(request)];
        requests.push_back(std::move(request));
        if (list.empty()) return {"HTTP/1.1 404 Not Found\r\nContent-Type: text/html\r\nContent-Length: 20\r\n\r\n<title>None</title>\n"};
        auto reply = list.front();
        if (list.size() > 1) list.pop_front();
        return reply;
    }

    Listener listener;
    std::atomic<bool> isClosing{false};
    std::atomic<std::size_t> releases{0};
    std::mutex mutex;
    std::map<std::string, std::deque<Reply>> replies;
    std::vector<std::string> requests;
    std::vector<std::thread> connections;
    std::thread thread;
};

inline Server* server;

inline Reply PageOf(std::string_view body, std::string_view headers = "Content-Type: text/html\r\n", std::string_view status = "200 OK") {
    return {"HTTP/1.1 " + std::string(status) + "\r\n" + std::string(headers) + "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + std::string(body)};
}

inline Reply RedirectTo(std::string_view location, std::string_view headers = "") {
    return PageOf("", "Location: " + std::string(location) + "\r\n" + std::string(headers), "302 Found");
}

inline Reply PartOf(std::string_view body, bool staysOpen) {
    return {"HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: 100\r\n\r\n" + std::string(body), staysOpen};
}

struct NetworkScene : Scene {
    using Scene::Scene;

    void LoadURL(const std::string& address) {
        const Owned addressRef(WKURLCreateWithUTF8CString(FullAddress(address).c_str()));
        WKPageLoadURL(page, addressRef.Get());
    }

    void RunUntil(std::initializer_list<const char*> parts) {
        const auto end = std::chrono::steady_clock::now() + kLongestWait;
        const auto isReached = [&] {
            for (const auto* part : parts) {
                if (events.find(part) != std::string::npos) return true;
            }
            return false;
        };
        while (!isReached()) {
            if (std::chrono::steady_clock::now() > end) ExpectText(events, *parts.begin(), __LINE__);
            RunUntilIdle();
            std::this_thread::sleep_for(1ms);
        }
        RunUntilIdle();
    }

    std::string RunURL(const std::string& address) {
        LoadURL(address);
        return Wait();
    }

    std::string StopReason(const std::string& address) {
        LoadURL(address);
        return NextStop();
    }

    static std::string NextStop() {
        const auto end = std::chrono::steady_clock::now() + kLongestWait;
        while (std::chrono::steady_clock::now() < end) {
            if (auto reason = Stopped(&RunUntilIdle); reason != "no error") return reason;
            std::this_thread::sleep_for(1ms);
        }
        return "no stop";
    }

    void ListenToActions() {
        WKPagePolicyClientV2 client{};
        client.base = {2, this};
        client.decidePolicyForNavigationAction = [](const void*, const void*, std::uint32_t, std::uint32_t, std::int32_t, const void*, const void* originalRequest, const void* request, const void* listener, const void*, const void* clientInfo) APS5_VABI {
            auto& scene = SceneOf(clientInfo);
            scene.Ask("action " + AddressOf(Owned(WKURLRequestCopyURL(request))) + " from " + AddressOf(Owned(WKURLRequestCopyURL(originalRequest))), listener, scene.onAction);
        };
        WKPageSetPagePolicyClient(page, &client.base);
    }

    void ListenToState() {
        WKPageStateClientV0 client{};
        client.base = {0, this};
        client.didChangeIsLoading = [](const void* clientInfo) APS5_VABI { SceneOf(clientInfo).events += "\nloading"; };
        client.didChangeNetworkRequestsInProgress = [](const void* clientInfo) APS5_VABI { SceneOf(clientInfo).events += "\nnetwork"; };
        WKPageSetPageStateClient(page, &client.base);
    }

    void LoadText(const char* text, const std::string& address) {
        const Owned textRef(WKStringCreateWithUTF8CString(text)), addressRef(WKURLCreateWithUTF8CString(FullAddress(address).c_str()));
        WKPageLoadHTMLString(page, textRef.Get(), addressRef.Get());
    }

    void LoadAlternate(const char* text, const std::string& address, const std::string& unreachable) {
        const Owned textRef(WKStringCreateWithUTF8CString(text)), addressRef(WKURLCreateWithUTF8CString(FullAddress(address).c_str()));
        const Owned unreachableRef(WKURLCreateWithUTF8CString(FullAddress(unreachable).c_str()));
        WKPageLoadAlternateHTMLString(page, textRef.Get(), addressRef.Get(), unreachableRef.Get());
    }

    void ListenToRequests() {
        WKPagePolicyClientV2 client{};
        client.base = {2, this};
        client.decidePolicyForNavigationAction = [](const void*, const void*, std::uint32_t type, std::uint32_t, std::int32_t, const void*, const void* originalRequest, const void* request, const void* listener, const void*, const void* clientInfo) APS5_VABI {
            auto& scene = SceneOf(clientInfo);
            const auto textOf = [](const void* ref) { return AddressOf(Owned(WKURLRequestCopyURL(ref))) + " of " + AddressOf(Owned(WKURLRequestCopyFirstPartyForCookies(ref))); };
            scene.Ask("action " + std::to_string(type) + " " + textOf(request) + " from " + textOf(originalRequest), listener, scene.onAction);
        };
        WKPageSetPagePolicyClient(page, &client.base);
    }

    std::string Wait() {
        RunUntil({"\nfinish", "\nfail", "\nbroken"});
        return Take();
    }

    std::string Reload() {
        WKPageReload(page);
        return Wait();
    }

    static std::string FullAddress(const std::string& address) { return address.find(':') == std::string::npos ? server->root + address : address; }
};

inline void SwapOnNavigation(const Scene& scene) {
    const Owned configuration(WKPageConfigurationCreate()), preferences(WKPreferencesCreate());
    WKPreferencesSetProcessSwapOnNavigationEnabled(preferences.Get(), true);
    WKPageConfigurationSetContext(configuration.Get(), scene.context.Get());
    WKPageConfigurationSetPreferences(configuration.Get(), preferences.Get());
    const Owned view(WKViewCreate(configuration.Get()));
}

inline std::string AddressOnLocalhost(const std::string& path) { return "http://localhost" + server->root.substr(16) + path; }

inline std::string AskedFor(const std::string& address) {
    return "\naction | " + address + " - - " + address + " 0.10\nstart | " + address + " " + address + " - - 0.10";
}

inline std::string ShownAs(const std::string& address, const std::string& progress) {
    const auto state = " | " + address + " - " + address + " - ";
    return "\ncommit" + state + progress + "\nparsed" + state + progress + "\nfinish" + state + "1.00";
}

inline std::string FailedWith(const std::string& error, const std::string& address) {
    return "\nfail " + error + " " + address + " | - - - - 0.10\nstart | " + address + " " + address + " - - 0.10" + ShownAs(address, "0.10");
}

inline std::string AddressWithName(const std::string& path) { return "http://name:word@" + server->root.substr(7) + path; }

inline std::string UnusedAddress() {
    const Listener listener;
    return "http://127.0.0.1:" + std::to_string(listener.port) + "/";
}

inline std::string AskedAgainFor(const std::string& address) {
    return "\naction | " + address + " - " + address + " " + address + " 0.10\nstart | " + address + " " + address + " " + address + " - 0.10";
}

inline void ServeTwo(const std::string& path) { server->Serve(path, {PageOf("<title>One</title>"), PageOf("<title>Two</title>")}); }

struct Environment {
    Environment(const char* name, const std::string& value) : name(name) { Set(value.c_str()); }
    Environment(const Environment&) = delete;
    Environment& operator=(const Environment&) = delete;
    ~Environment() { Set(nullptr); }

    void Set(const char* value) const {
#ifdef _WIN32
        Require(_putenv_s(name, value ? value : "") == 0);
#else
        Require((value ? setenv(name, value, 1) : unsetenv(name)) == 0);
#endif
    }

    const char* name;
};

inline void ServePages() {
    server->Serve("a.html", {PageOf("<title>A</title><p>a")});
    server->Serve("b.html", {PageOf("<title>B</title>")});
    server->Serve("chunked.html", {{"HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nTransfer-Encoding: chunked\r\n\r\n8\r\n<title>C\r\nd\r\nhunks</title>\r\n0\r\n\r\n"}});
    server->Serve("moved", {RedirectTo("/a.html")});
}

inline void RunNetworkTests(std::initializer_list<void (*)()> tests) {
#ifdef _WIN32
    WSADATA data;
    Require(WSAStartup(MAKEWORD(2, 2), &data) == 0);
#endif
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    ProgramSdk::Install();
    WKRunLoopInitializeMain();
    const Folder folder;
    {
        Server local;
        server = &local;
        start = local.root;
        for (const auto version : {std::uint32_t{0x05000000}, ProgramSdk::Sdk800, ProgramSdk::Sdk900}) {
            RunUntilIdle();
            ProgramSdk::Use(version);
            ServePages();
            for (const auto test : tests) test();
        }
        RunUntilIdle();
        ProgramSdk::Use(0);
    }
#ifdef _WIN32
    WSACleanup();
#endif
}

}  // namespace PageLoadServer
