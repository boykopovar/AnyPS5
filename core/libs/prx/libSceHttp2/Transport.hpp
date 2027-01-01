#pragma once

#include "Authentication.hpp"
#include "prx/libSceHttp2/include/Http2.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace Http2 {

using LookupHook = int (*)(const char* host);

inline std::atomic<LookupHook>& LookupHookSlot() {
    static std::atomic<LookupHook> hook{nullptr};
    return hook;
}

using ConnectHook = int (*)(int socket, const void* address, std::uint32_t size);
using PollHook = int (*)(std::uintptr_t native, bool write, bool both);
using CheckHook = void (*)(std::atomic<bool>& stopped, std::atomic<bool>& cancelled);
using WriteHook = std::int64_t (*)(int socket, const void* data, std::size_t size, int flags);
using ReadHook = std::int64_t (*)(int socket, void* data, std::size_t size, int flags);

inline std::atomic<ConnectHook>& ConnectHookSlot() {
    static std::atomic<ConnectHook> hook{nullptr};
    return hook;
}

inline std::atomic<PollHook>& PollHookSlot() {
    static std::atomic<PollHook> hook{nullptr};
    return hook;
}

inline std::atomic<CheckHook>& CheckHookSlot() {
    static std::atomic<CheckHook> hook{nullptr};
    return hook;
}

inline std::atomic<WriteHook>& WriteHookSlot() {
    static std::atomic<WriteHook> hook{nullptr};
    return hook;
}

inline std::atomic<ReadHook>& ReadHookSlot() {
    static std::atomic<ReadHook> hook{nullptr};
    return hook;
}

struct Settings {
    Http2RedirectCallback redirectCallback = nullptr;
    void* redirectArgument = nullptr;
    HttpsCallback sslCallback = nullptr;
    void* sslArgument = nullptr;
    std::string userAgent;
    std::vector<std::pair<std::string, std::string>> headers;
    std::uint64_t contentLength = 0;
    bool noContentLength = false;
    bool inflateGzip = true;
    bool stripGzipHeaders = false;
    bool auth = true;
    int redirect = 1;
    std::uint32_t verifyFlags = 0x3d;
    std::uint32_t timeout = 120000000;
    std::uint32_t connectTimeout = 30000000;
    std::uint32_t connectionWaitTimeout = 30000000;
    std::int32_t resolveRetry = 0;
    std::uint32_t sendTimeout = 120000000;
    std::uint32_t recvTimeout = 120000000;
    std::uint32_t resolveTimeout = 30000000;
    Http2AuthInfoCallback authInfoCallback = nullptr;
    void* authInfoArgument = nullptr;
    void* preSendCallback = nullptr;
    void* preSendArgument = nullptr;
    Http2CookieRecvCallback cookieRecvCallback = nullptr;
    void* cookieRecvArgument = nullptr;
    Http2CookieSendCallback cookieSendCallback = nullptr;
    void* cookieSendArgument = nullptr;
    int cookieBox = 0;
    std::shared_ptr<AuthCache> authCache;
};

class Capacity {
public:
    explicit Capacity(int maximum) : maximum(maximum) {}
    bool Acquire(std::chrono::steady_clock::time_point until) {
        std::unique_lock lock(mutex);
        if (active >= maximum && (!changed.wait_until(lock, until, [&] { return active < maximum; }) || std::chrono::steady_clock::now() >= until)) return false;
        ++active;
        return true;
    }
    void Release() {
        {
            std::lock_guard lock(mutex);
            --active;
        }
        changed.notify_one();
    }
    const int maximum;
private:
    std::mutex mutex;
    std::condition_variable changed;
    int active = 0;
};

class Request {
public:
    Request(int id, int version, int sslContext, std::shared_ptr<Capacity> capacity, Settings settings, std::string method, std::string url, bool ignoresTotalTimeout = false);
    ~Request();
    Request(const Request&) = delete;
    Request& operator=(const Request&) = delete;
    int Send(const void* data, std::size_t size);
    int SendOwned(std::vector<std::uint8_t> body);
    void ExpectWebSocket();
    void BeginWebSocket();
    int OpenWebSocket();
    int Read(void* data, std::size_t size);
    int Status(int* status);
    int ContentLength(int* kind, std::uint64_t* length);
    int Headers(char** header, std::size_t* size);
    int TrailingHeaders(char** header, std::size_t* size);
    void Cancel();
    void Stop(bool terminated);
private:
    int SendImpl(const void* data, std::size_t size, std::vector<std::uint8_t>& nativeBody);
    struct State;
    std::unique_ptr<State> state;
};

bool AcceptsUrl(const std::string& url);
int AddHeader(Settings& settings, const char* name, const char* value, std::uint32_t mode);
std::shared_ptr<Capacity> CreateCapacity_nid_no_patch(int maximum);
std::shared_ptr<Request> CreateRequest_nid_no_patch(int id, int version, int sslContext, std::shared_ptr<Capacity> capacity, Settings settings, std::string method, std::string url, bool ignoresTotalTimeout = false);

}

extern "C" void Http2SetLookupHook_nid_no_patch(Http2::LookupHook hook);

extern "C" void Http2SetConnectHook_nid_no_patch(Http2::ConnectHook hook);
extern "C" void Http2SetPollHook_nid_no_patch(Http2::PollHook hook);
extern "C" void Http2SetCheckHook_nid_no_patch(Http2::CheckHook hook);
extern "C" void Http2SetWriteHook_nid_no_patch(Http2::WriteHook hook);
extern "C" void Http2SetReadHook_nid_no_patch(Http2::ReadHook hook);
