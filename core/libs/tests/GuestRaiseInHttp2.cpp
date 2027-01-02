#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include "ProcessParametersFixture.hpp"
#include "RaiseWhileBlocked.hpp"
#include "prx/libSceHttp2/Transport.hpp"
#include "prx/libSceHttp2/include/Http2.hpp"
#include "prx/libSceNet/include/Net.hpp"
#include "prx/libSceSsl/include/Ssl.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <functional>
#include <string>
#include <string_view>
#include <thread>

using RaiseWhileBlocked::Require;

#ifdef _WIN32
using NativeSocket = SOCKET;
using SocketLength = int;
static constexpr NativeSocket NativeInvalid = INVALID_SOCKET;
static void CloseNative(NativeSocket socket) { closesocket(socket); }
static void StartSockets() {
    WSADATA winsock{};
    Require(WSAStartup(MAKEWORD(2, 2), &winsock) == 0, "WSAStartup failed");
}
#else
using NativeSocket = int;
using SocketLength = socklen_t;
static constexpr NativeSocket NativeInvalid = -1;
static void CloseNative(NativeSocket socket) { close(socket); }
static void StartSockets() {}
#endif

static constexpr int BodySize = 4;
static constexpr std::uint32_t WaitBudget = 60000000;
static constexpr std::string_view Headers = "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\n";
static constexpr std::string_view Body = "done";

static std::array<std::byte, 64> process{};
static std::atomic<bool> answered{false};
static std::atomic<bool> asked{false};
static std::atomic<bool> abandoned{false};
static std::atomic<int> paused{0};
static std::atomic<bool> resumed{false};

static void WaitForAnswer() {
    answered.wait(false);
}

static void Answer() {
    answered.store(true);
    answered.notify_all();
}

static int SlowLookup(const char*) {
    WaitForAnswer();
    return 0;
}

class Server {
public:
    explicit Server(bool headersFirst, int clients = 1) : headersFirst(headersFirst), clients(clients) {
        listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        Require(listener != NativeInvalid, "server socket failed");
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        SocketLength size = sizeof(address);
        Require(bind(listener, reinterpret_cast<sockaddr*>(&address), size) == 0, "server bind failed");
        Require(listen(listener, 1) == 0, "server listen failed");
        Require(getsockname(listener, reinterpret_cast<sockaddr*>(&address), &size) == 0, "server port failed");
        port = ntohs(address.sin_port);
        worker = std::thread([this] { Serve(); });
    }

    ~Server() {
        if (abandoned.load() && !asked.load()) ConnectOnce();
        worker.join();
        CloseNative(listener);
    }

    std::string Url() const { return "http://127.0.0.1:" + std::to_string(port) + "/"; }

private:
    const bool headersFirst;
    const int clients;
    NativeSocket listener = NativeInvalid;
    std::uint16_t port = 0;
    std::thread worker;

    static void Send(NativeSocket client, std::string_view text) {
        Require(send(client, text.data(), static_cast<int>(text.size()), 0) == static_cast<int>(text.size()), "server send failed");
    }

    void ConnectOnce() const {
        const NativeSocket client = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        Require(client != NativeInvalid, "server wake socket failed");
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address.sin_port = htons(port);
        Require(connect(client, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0, "server wake failed");
        CloseNative(client);
    }

    void Serve() const {
        for (int served = 0; served < clients; ++served) ServeOne();
    }

    void ServeOne() const {
        const NativeSocket client = accept(listener, nullptr, nullptr);
        Require(client != NativeInvalid, "server accept failed");
        if (abandoned.load()) {
            CloseNative(client);
            return;
        }
        std::string request;
        std::array<char, 1024> chunk{};
        while (request.find("\r\n\r\n") == std::string::npos) {
            const auto count = recv(client, chunk.data(), static_cast<int>(chunk.size()), 0);
            Require(count > 0, "the request ended early");
            request.append(chunk.data(), static_cast<std::size_t>(count));
        }
        asked.store(true);
        if (headersFirst) Send(client, Headers);
        WaitForAnswer();
        if (!abandoned.load()) {
            if (!headersFirst) Send(client, Headers);
            Send(client, Body);
        }
        CloseNative(client);
    }
};

static std::string ReadBody(int request) {
    std::string body;
    std::array<char, BodySize> chunk{};
    while (body.size() < BodySize) {
        const int count = sceHttp2ReadData(request, chunk.data(), BodySize - body.size());
        Require(count > 0, "the read lost its answer");
        body.append(chunk.data(), static_cast<std::size_t>(count));
    }
    return body;
}

static void APS5_VABI Pause(int, void*) {
    paused.fetch_add(1);
    while (!resumed.load()) std::this_thread::yield();
}

static int ownRequest = 0;
static std::atomic<int> ownResult{-1};

static void APS5_VABI DeleteOwn(int, void*) {
    ownResult.store(sceHttp2DeleteRequest(ownRequest));
}

static void* APS5_VABI Execute(void* call) {
    (*static_cast<std::function<void()>*>(call))();
    return nullptr;
}

static void AwaitRequest() {
    const auto deadline = std::chrono::steady_clock::now() + RaiseWhileBlocked::DeliveryLimit;
    while (!asked.load()) {
        Require(std::chrono::steady_clock::now() < deadline, "the request did not reach the server");
        std::this_thread::yield();
    }
}

static void AwaitEntry() {
    std::this_thread::sleep_for(RaiseWhileBlocked::EnterTime);
}

static Pthread PauseInside(std::function<void()>& call, void (*entered)()) {
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, Execute, &call, "paused in a call") == 0, "scePthreadCreate failed");
    entered();
    const int before = paused.load();
    Require(sceKernelRaiseException(thread, RaiseWhileBlocked::SigUsr1) == 0, "sceKernelRaiseException failed");
    const auto deadline = std::chrono::steady_clock::now() + RaiseWhileBlocked::DeliveryLimit;
    while (paused.load() == before) {
        Require(std::chrono::steady_clock::now() < deadline, before == 0 ? "a raise did not reach the sending thread" : "a raise did not reach the thread that ends a paused request");
        std::this_thread::yield();
    }
    return thread;
}

static void DeleteInOwnHandler(std::string_view mode, int request) {
    Require(sceKernelInstallExceptionHandler(RaiseWhileBlocked::SigUsr1, reinterpret_cast<void*>(&DeleteOwn)) == 0, "sceKernelInstallExceptionHandler failed");
    ownRequest = request;
    const bool reads = mode == "own-body";
    if (reads) Require(sceHttp2SendRequest(request, nullptr, 0) == 0, "sceHttp2SendRequest failed");
    int result = 0;
    std::atomic<bool> returned{false};
    std::function<void()> call = [&] {
        std::array<char, BodySize> chunk{};
        result = reads ? sceHttp2ReadData(request, chunk.data(), chunk.size()) : sceHttp2SendRequest(request, nullptr, 0);
        returned.store(true);
    };
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, Execute, &call, "deletes its own request") == 0, "scePthreadCreate failed");
    if (mode == "own-reply") AwaitRequest();
    AwaitEntry();
    Require(!returned.load(), "the call returned before the raise");
    Require(sceKernelRaiseException(thread, RaiseWhileBlocked::SigUsr1) == 0, "sceKernelRaiseException failed");
    const auto deadline = std::chrono::steady_clock::now() + RaiseWhileBlocked::DeliveryLimit;
    while (!returned.load()) {
        Require(std::chrono::steady_clock::now() < deadline, "a handler that deletes the request of its own thread never returns");
        std::this_thread::yield();
    }
    Require(scePthreadJoin(thread, nullptr) == 0, "scePthreadJoin failed");
    Require(ownResult.load() == 0 && result == static_cast<int>(0x817B1080), "the call of a deleted request did not end as aborted");
    Require(sceHttp2DeleteRequest(request) != 0, "the request was deleted twice");
    abandoned.store(true);
    Answer();
    Require(sceKernelRemoveExceptionHandler(RaiseWhileBlocked::SigUsr1) == 0, "sceKernelRemoveExceptionHandler failed");
}

static void EndPausedRequest(bool term, int context, int request) {
    Require(sceKernelInstallExceptionHandler(RaiseWhileBlocked::SigUsr1, reinterpret_cast<void*>(&Pause)) == 0, "sceKernelInstallExceptionHandler failed");
    int sent = 0;
    int ended = -1;
    std::function<void()> send = [&] {
        try {
            sent = sceHttp2SendRequest(request, nullptr, 0);
        } catch (const std::exception&) {
            sent = -1;
        }
    };
    std::function<void()> end = [&] { ended = term ? sceHttp2Term(context) : sceHttp2DeleteRequest(request); };
    const Pthread sender = PauseInside(send, AwaitRequest);
    const Pthread ender = PauseInside(end, AwaitEntry);
    std::atomic<bool> finished{false};
    std::thread other([&] {
        Require(sceHttp2DeleteRequest(0) != 0, "an unknown request was deleted");
        finished.store(true);
    });
    const auto deadline = std::chrono::steady_clock::now() + RaiseWhileBlocked::DeliveryLimit;
    while (!finished.load()) {
        Require(std::chrono::steady_clock::now() < deadline, "a paused thread keeps other calls out of the library");
        std::this_thread::yield();
    }
    other.join();
    resumed.store(true);
    Require(scePthreadJoin(ender, nullptr) == 0 && scePthreadJoin(sender, nullptr) == 0, "scePthreadJoin failed");
    Require(ended == 0 && sent != 0, "the request did not end");
    abandoned.store(true);
    Answer();
    Require(sceKernelRemoveExceptionHandler(RaiseWhileBlocked::SigUsr1) == 0, "sceKernelRemoveExceptionHandler failed");
}

static void HoldSlot(std::string_view mode, int model, const std::string& url, int request) {
    Answer();
    const int holder = sceHttp2CreateRequestWithURL(model, "GET", url.c_str(), 0);
    Require(holder > 0 && sceHttp2SendRequest(holder, nullptr, 0) == 0, "the request that holds the connection failed");
    if (mode == "own-slot") DeleteInOwnHandler(mode, request);
    else {
        int result = -1;
        RaiseWhileBlocked::Run([&] { result = sceHttp2SendRequest(request, nullptr, 0); }, [&] { Require(ReadBody(holder) == Body, "the body of the request that holds the connection is wrong"); });
        Require(result == 0 && ReadBody(request) == Body, "the request that waited for a free connection lost its answer");
    }
    Require(sceHttp2DeleteRequest(holder) == 0, "sceHttp2DeleteRequest failed");
}

static void BlockCall(std::string_view mode, int request) {
    std::string received;
    if (mode == "body") {
        Require(sceHttp2SendRequest(request, nullptr, 0) == 0, "sceHttp2SendRequest failed");
        RaiseWhileBlocked::Run([&] { received = ReadBody(request); }, Answer);
    } else {
        int result = -1;
        const bool limited = mode == "async-timeout";
        std::uint32_t budget = WaitBudget;
        if (limited || mode == "async") {
            Require(sceHttp2SendRequestAsync(request, nullptr, 0, nullptr, nullptr) == 0, "sceHttp2SendRequestAsync failed");
            Http2AsyncResult completion{};
            RaiseWhileBlocked::Run([&] { result = sceHttp2WaitAsync(request, &completion, limited ? &budget : nullptr, nullptr); }, Answer);
            Require(completion.result == 0, "the request failed");
            if (limited) Require(budget > 0 && budget < WaitBudget, "the time left is wrong");
        } else {
            RaiseWhileBlocked::Run([&] { result = sceHttp2SendRequest(request, nullptr, 0); }, Answer);
        }
        Require(result == 0, "the call lost its answer");
        received = ReadBody(request);
    }
    Require(received == Body, "the body is wrong");
}

int main(int argc, char** argv) {
    Require(argc == 2, "usage: lookup | reply | body | async | async-timeout | slot | delete | term | own-lookup | own-reply | own-body | own-slot");
    const std::string_view mode = argv[1];
    const bool ends = mode == "delete" || mode == "term";
    const bool own = mode == "own-lookup" || mode == "own-reply" || mode == "own-body";
    const bool slot = mode == "slot" || mode == "own-slot";
    Require(ends || own || slot || mode == "lookup" || mode == "reply" || mode == "body" || mode == "async" || mode == "async-timeout", "unknown mode");
    const std::uint32_t sdk = 0x13590001;
    std::memcpy(process.data() + 16, &sdk, sizeof(sdk));
    Require(ProcessParametersFixture::Install(process.data(), process.size()), "process parameters failed");
    StartSockets();
    Require(sceNetInit_nid_postfix() == 0, "sceNetInit failed");
    const int ssl = sceSslInit_nid_postfix(1024 * 1024);
    Require(ssl > 0, "sceSslInit failed");
    const int context = sceHttp2Init(1, ssl, 1024 * 1024, 1);
    const int model = sceHttp2CreateTemplate(context, "raise", 3, 0);
    Require(context > 0 && model > 0, "HTTP2 client failed");
    if (mode == "lookup" || mode == "own-lookup") Http2SetLookupHook_nid_no_patch(SlowLookup);
    {
        const Server server(mode == "body" || mode == "own-body", mode == "slot" ? 2 : 1);
        const std::string url = server.Url();
        const int request = sceHttp2CreateRequestWithURL(model, "GET", url.c_str(), 0);
        Require(request > 0, "sceHttp2CreateRequestWithURL failed");
        if (ends) EndPausedRequest(mode == "term", context, request);
        else if (own) DeleteInOwnHandler(mode, request);
        else if (slot) HoldSlot(mode, model, url, request);
        else BlockCall(mode, request);
    }
    if (mode != "term") Require(sceHttp2Term(context) == 0, "sceHttp2Term failed");
    return 0;
}
