#include "prx/libSceNKWebKit/src/NetworkTransfer.hpp"
#include "prx/libSceNKWebKit/src/RunLoop.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdk.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libcurl/libcurl.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

using namespace std::chrono_literals;

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "libSceNKWebKit transfer check failed at line %d\n", line);
    std::abort();
}

#define Require(value) Check((value), __LINE__)

constexpr std::int32_t kLowSpeedLimit = 19, kLowSpeedTime = 20, kNoProgress = 43, kFollowLocation = 52, kVerifyPeer = 64, kConnectTimeout = 78, kHttpGet = 80, kVerifyHost = 81, kNoSignal = 99, kProtocols = 181;
constexpr std::int32_t kWriteData = 10001, kUrl = 10002, kProxy = 10004, kNameAndPassword = 10005, kReadData = 10009, kPostFields = 10015, kHttpHeader = 10023, kHeaderData = 10029, kProgressData = 10057, kCertificateFile = 10065;
constexpr std::int32_t kPost = 47, kPostFieldSize = 60, kPostFieldSizeLarge = 30120;
constexpr std::int32_t kWriteFunction = 20011, kReadFunction = 20012, kHeaderFunction = 20079, kProgressFunction = 20219;
constexpr std::int32_t kInfoResponseCode = 0x200002;
constexpr std::int32_t kErrorWrite = 23;
constexpr std::size_t kAbortReading = 0x10000000;

using Receive = std::size_t(APS5_VABI*)(char* data, std::size_t size, std::size_t count, void* context);
using SendBody = std::size_t(APS5_VABI*)(char* buffer, std::size_t size, std::size_t count, void* context);
using Progress = int(APS5_VABI*)(void* context, std::int64_t, std::int64_t, std::int64_t, std::int64_t);

struct Handle {
    std::map<std::int32_t, std::uint64_t> values;
    std::map<std::int32_t, std::string> texts;
    std::vector<std::string> headers;
    std::vector<std::uint64_t> lowSpeedTimes;

    bool Has(std::int32_t option) const { return values.contains(option); }
    std::uint64_t Of(std::int32_t option) const {
        Require(Has(option));
        return values.at(option);
    }
    bool Receives(std::int32_t function, std::int32_t context, std::string text) const {
        return reinterpret_cast<Receive>(Of(function))(text.data(), 1, text.size(), reinterpret_cast<void*>(Of(context))) == text.size();
    }
    bool ReceivesHeader(const std::string& line) const { return Receives(kHeaderFunction, kHeaderData, line); }
    bool ReceivesData(const std::string& text) const { return Receives(kWriteFunction, kWriteData, text); }
    std::pair<std::size_t, std::string> Send(std::size_t size) const {
        std::string text(size, '-');
        const auto length = reinterpret_cast<SendBody>(Of(kReadFunction))(text.data(), 1, size, reinterpret_cast<void*>(Of(kReadData)));
        return {length, text.substr(0, length > size ? 0 : length)};
    }
    bool IsAborted() const { return reinterpret_cast<Progress>(Of(kProgressFunction))(reinterpret_cast<void*>(Of(kProgressData)), 0, 0, 0, 0) != 0; }
};

std::function<std::int32_t(const Handle&)> transfer;
std::optional<Handle> last;
std::int32_t refusedOption = 0;
std::deque<std::optional<std::string>> pieces;
std::vector<std::size_t> askedSizes;
std::atomic<int> created{0}, performed{0}, freed{0};

std::mutex mutex;
std::condition_variable changed;
std::deque<std::function<void()>> tasks;

void RunNextTask() {
    std::function<void()> task;
    {
        std::unique_lock lock(mutex);
        Require(changed.wait_for(lock, 120s, [] { return !tasks.empty(); }));
        task = std::move(tasks.front());
        tasks.pop_front();
    }
    task();
}

}  // namespace

namespace NKWebKit {

void DispatchOnMainRunLoop(std::function<void()> task) {
    {
        const std::lock_guard lock(mutex);
        tasks.push_back(std::move(task));
    }
    changed.notify_one();
}

OpenFile::~OpenFile() = default;

std::optional<std::size_t> RequestBodyReader::Read(char* buffer, std::size_t size) {
    askedSizes.push_back(size);
    Require(!pieces.empty());
    const auto piece = std::move(pieces.front());
    pieces.pop_front();
    if (!piece) return std::nullopt;
    Require(piece->size() <= size);
    return piece->copy(buffer, size);
}

}  // namespace NKWebKit

extern "C" {

std::int32_t APS5_VABI curl_global_init_nid_postfix(long long) { return 0; }

CURL* APS5_VABI curl_easy_init_nid_postfix() {
    ++created;
    return new Handle;
}

std::int32_t APS5_VABI curl_easy_setopt_nid_postfix(CURL* handle, std::int32_t option, ...) {
#ifdef _WIN32
    __builtin_sysv_va_list arguments;
    __builtin_sysv_va_start(arguments, option);
    const auto value = __builtin_va_arg(arguments, std::uint64_t);
    __builtin_sysv_va_end(arguments);
#else
    std::va_list arguments;
    va_start(arguments, option);
    const auto value = va_arg(arguments, std::uint64_t);
    va_end(arguments);
#endif
    if (option == refusedOption) return 48;
    auto& target = *static_cast<Handle*>(handle);
    target.values[option] = value;
    if (option == kUrl || option == kProxy || option == kCertificateFile) target.texts[option] = reinterpret_cast<const char*>(value);
    if (option == kLowSpeedTime) target.lowSpeedTimes.push_back(value);
    if (option == kHttpHeader) {
        for (const auto* item = reinterpret_cast<const CurlSlist*>(value); item; item = item->next) target.headers.emplace_back(item->data);
    }
    return 0;
}

std::int32_t APS5_VABI curl_easy_getinfo_nid_postfix(CURL*, std::int32_t information, ...) {
#ifdef _WIN32
    __builtin_sysv_va_list arguments;
    __builtin_sysv_va_start(arguments, information);
    auto* const value = __builtin_va_arg(arguments, std::int64_t*);
    __builtin_sysv_va_end(arguments);
#else
    std::va_list arguments;
    va_start(arguments, information);
    auto* const value = va_arg(arguments, std::int64_t*);
    va_end(arguments);
#endif
    *value = information == kInfoResponseCode ? 200 : 4;
    return 0;
}

std::int32_t APS5_VABI curl_easy_perform_nid_postfix(CURL* handle) {
    ++performed;
    return transfer(*static_cast<const Handle*>(handle));
}

void APS5_VABI curl_easy_cleanup_nid_postfix(CURL* handle) {
    const std::unique_ptr<Handle> owner(static_cast<Handle*>(handle));
    last = *owner;
    ++freed;
}

const char* APS5_VABI curl_easy_strerror_nid_postfix(std::int32_t) { return "Reason"; }

}

namespace {

struct Told {
    std::vector<NKWebKit::HttpResponse> responses;
    std::string data;
    bool isFinished = false;
    std::optional<NKWebKit::LoadError> error;
};

Told Run(const std::string& address, std::chrono::seconds timeout = 60s, std::vector<std::string> headers = {}, std::shared_ptr<const NKWebKit::RequestBody> body = nullptr) {
    Told told;
    std::unique_ptr<NKWebKit::NetworkTransfer> running;
    NKWebKit::NetworkTransfer::Client client;
    client.didReceiveResponse = [&](NKWebKit::HttpResponse response) {
        told.responses.push_back(std::move(response));
        std::this_thread::sleep_for(1ms);
        running->Continue();
    };
    client.didReceiveData = [&](std::vector<std::uint8_t> bytes) { told.data.append(bytes.begin(), bytes.end()); };
    client.didFinish = [&](std::optional<NKWebKit::LoadError> error) {
        told.isFinished = true;
        told.error = std::move(error);
    };
    running = std::make_unique<NKWebKit::NetworkTransfer>(NKWebKit::NetworkRequest{address, std::move(headers), timeout, std::move(body)}, std::move(client));
    while (!told.isFinished) RunNextTask();
    return told;
}

std::int32_t GivePage(const Handle& handle) {
    if (!handle.ReceivesHeader("HTTP/1.1 200 OK\r\n") || !handle.ReceivesHeader("Content-Type: text/html\r\n") || !handle.ReceivesHeader("\r\n")) return kErrorWrite;
    return handle.ReceivesData("ab") && handle.ReceivesData("cd") ? 0 : kErrorWrite;
}

void TestOptions() {
    const std::vector<std::string> headers{"One: 1", "Two: 2"};
    transfer = &GivePage;
    for (const std::string address : {"http://127.0.0.1/a", "https://127.0.0.1/a"}) {
        const auto told = Run(address, 45s, headers);
        Require(!told.error && told.responses.size() == 1 && told.responses[0].statusCode == 200 && told.responses[0].expectedLength == 4 && told.data == "abcd");
        const auto& options = *last;
        Require(options.texts.at(kUrl) == address && options.headers == headers);
        Require(options.texts.at(kProxy).empty() && options.Of(kProtocols) == 3);
        Require(options.Of(kHttpGet) == 1 && options.Of(kNoSignal) == 1 && options.Of(kNoProgress) == 0 && options.Of(kConnectTimeout) == 30);
        Require(!options.Has(kFollowLocation) && !options.Has(kNameAndPassword));
        Require(options.Of(kLowSpeedLimit) == 1 && options.lowSpeedTimes.size() == 2 && options.lowSpeedTimes[0] == 45 && options.lowSpeedTimes[1] >= 46);
        const bool isSecure = address.starts_with("https:");
        Require(options.Has(kVerifyPeer) == isSecure && options.Has(kVerifyHost) == isSecure && options.Has(kCertificateFile) == isSecure);
        if (!isSecure) continue;
        Require(options.Of(kVerifyPeer) == 1 && options.Of(kVerifyHost) == 2);
        Require(options.texts.at(kCertificateFile) == std::string("/") + sceKernelGetFsSandboxRandomWord() + "/common/cert/CA_LIST.cer");
    }
}

void TestBody() {
    std::string given;
    transfer = [&](const Handle& handle) {
        Require(!handle.Has(kHttpGet) && handle.Of(kPost) == 1 && handle.Of(kPostFields) != 0 && !handle.Has(kReadFunction) && !handle.Has(kPostFieldSizeLarge));
        given.assign(reinterpret_cast<const char*>(handle.Of(kPostFields)), handle.Of(kPostFieldSize));
        return GivePage(handle);
    };
    NKWebKit::RequestBody body;
    Require(!Run("http://127.0.0.1/a", 60s, {}, std::make_shared<NKWebKit::RequestBody>(body)).error && given.empty());
    body.parts.push_back({{'a', 0, 'b'}, std::nullopt});
    body.length = 3;
    Require(!Run("http://127.0.0.1/a", 60s, {}, std::make_shared<NKWebKit::RequestBody>(body)).error && given == std::string("a\0b", 3));
}

void TestStreamedBody() {
    const NKWebKit::RequestBody body{{}, 5, true};
    using Sent = std::vector<std::pair<std::size_t, std::string>>;
    const auto require = [&](std::deque<std::optional<std::string>> given, const Sent& expected, const std::vector<std::size_t>& sizes, std::optional<std::int32_t> code) {
        pieces = std::move(given);
        askedSizes.clear();
        transfer = [&](const Handle& handle) {
            Require(!handle.Has(kHttpGet) && handle.Of(kPost) == 1 && handle.Of(kPostFieldSizeLarge) == 5 && !handle.Has(kPostFields));
            for (const auto& sent : expected) {
                Require(handle.Send(4) == sent);
                if (sent.first == kAbortReading) return 42;
            }
            return GivePage(handle);
        };
        const auto told = Run("http://127.0.0.1/a", 60s, {}, std::make_shared<NKWebKit::RequestBody>(body));
        Require(told.error.has_value() == code.has_value() && (!code || told.error->code == *code) && askedSizes == sizes && pieces.empty());
    };
    require({"abcd", "e"}, {{4, "abcd"}, {1, "e"}, {0, ""}}, {4, 1}, std::nullopt);
    require({"ab", "cde"}, {{2, "ab"}, {3, "cde"}, {0, ""}, {0, ""}}, {4, 3}, std::nullopt);
    require({"ab", ""}, {{2, "ab"}, {kAbortReading, ""}}, {4, 3}, 26);
    require({"ab", std::nullopt}, {{2, "ab"}, {kAbortReading, ""}}, {4, 3}, 42);
}

void TestRefusedOptions() {
    transfer = &GivePage;
    for (const auto option : {kProtocols, kProxy, kVerifyPeer, kVerifyHost, kCertificateFile, kLowSpeedTime}) {
        refusedOption = option;
        const int before = performed;
        std::string reason;
        try {
            Run("https://127.0.0.1/a");
        } catch (const std::runtime_error& error) {
            reason = error.what();
        }
        Require(reason == "NKWebKit page load: curl_easy_setopt " + std::to_string(option) + " failed with 48" && performed == before);
    }
    refusedOption = 0;
}

void TestErrors() {
    for (const auto& [code, expected] : {std::pair{60, 1024}, std::pair{35, 35}, std::pair{7, 7}, std::pair{18, 18}, std::pair{77, 77}}) {
        transfer = [code](const Handle&) { return code; };
        const auto told = Run("https://127.0.0.1/a");
        Require(told.responses.empty() && told.error && told.error->domain == u"CurlErrorDomain" && told.error->code == expected);
        Require(told.error->IsRefusedCertificate() == (code == 60) && told.error->description == (code == 60 ? u"Canceled From ServerTrustEvaluation" : u"Reason"));
    }
}

void TestResponses() {
    transfer = [](const Handle& handle) {
        for (const std::string line : {"HTTP/1.1 103 Early Hints\r\n", "Early: 1\r\n", "\r\n", "HTTP/1.1 200 OK\r\n", "Late: 1\r\n", "\r\n"}) Require(handle.ReceivesHeader(line));
        return 18;
    };
    for (const auto version : {std::uint32_t{0x05000000}, ProgramSdk::Sdk800, ProgramSdk::Sdk900}) {
        ProgramSdk::Use(version);
        const auto told = Run("http://127.0.0.1/a");
        Require(told.error && told.error->code == 18 && told.responses.size() == (version == ProgramSdk::Sdk900 ? 0u : 1u));
        for (const auto& response : told.responses) Require(response.Header("late") == "1" && response.Header("early").empty());
    }
}

void TestCancel() {
    std::atomic<bool> isCancelled{false}, isRefused{false};
    transfer = [&](const Handle& handle) {
        Require(!handle.IsAborted() && handle.ReceivesHeader("HTTP/1.1 200 OK\r\n") && handle.ReceivesHeader("\r\n"));
        const bool goesOn = handle.ReceivesData("ab");
        isRefused = !goesOn && isCancelled && handle.IsAborted() && !handle.ReceivesData("cd") && !handle.ReceivesHeader("x");
        return kErrorWrite;
    };
    const int before = freed;
    bool isTold = false;
    std::unique_ptr<NKWebKit::NetworkTransfer> running;
    NKWebKit::NetworkTransfer::Client client;
    client.didReceiveResponse = [&](NKWebKit::HttpResponse) {
        isCancelled = true;
        running.reset();
    };
    client.didReceiveData = [&](std::vector<std::uint8_t>) { isTold = true; };
    client.didFinish = [&](std::optional<NKWebKit::LoadError>) { isTold = true; };
    running = std::make_unique<NKWebKit::NetworkTransfer>(NKWebKit::NetworkRequest{"http://127.0.0.1/a", {}, 60s}, std::move(client));
    RunNextTask();
    RunNextTask();
    Require(freed == before + 1 && isRefused && !isTold);
}

void TestDisconnected() {
#ifdef _WIN32
    Require(_putenv_s("APS5_NET_DISCONNECTED", "1") == 0);
#else
    Require(setenv("APS5_NET_DISCONNECTED", "1", 1) == 0);
#endif
    const int before = created;
    const auto told = Run("http://127.0.0.1/a");
    Require(created == before && told.responses.empty() && told.error && told.error->code == 6);
}

}  // namespace

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    ProgramSdk::Install();
    TestOptions();
    TestBody();
    TestStreamedBody();
    TestRefusedOptions();
    TestErrors();
    TestResponses();
    TestCancel();
    TestDisconnected();
}
