#include "prx/libSceNKWebKit/src/NetworkTransfer.hpp"
#include "prx/libSceNKWebKit/src/RunLoop.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdk.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libcurl/libcurl.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

using namespace std::chrono_literals;

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "libSceNKWebKit transfer check failed at line %d\n", line);
    std::abort();
}

#define Require(value) Check((value), __LINE__)

constexpr std::int32_t kLowSpeedLimit = 19, kLowSpeedTime = 20, kNoProgress = 43, kFollowLocation = 52, kVerifyPeer = 64, kConnectTimeout = 78, kHttpGet = 80, kVerifyHost = 81, kNoSignal = 99, kProxyAuthentication = 111, kProtocols = 181;
constexpr std::int32_t kWriteData = 10001, kUrl = 10002, kProxy = 10004, kNameAndPassword = 10005, kHttpHeader = 10023, kHeaderData = 10029, kProgressData = 10057, kCertificateFile = 10065, kNoProxy = 10177, kResolve = 10203, kCertificates = 40309;
constexpr std::int32_t kWriteFunction = 20011, kHeaderFunction = 20079, kProgressFunction = 20219;
constexpr std::int32_t kInfoResponseCode = 0x200002, kInfoConnectCode = 0x200016, kInfoProxyAuthentication = 0x200018;
constexpr std::int32_t kErrorWrite = 23;

using Receive = std::size_t(APS5_VABI*)(char* data, std::size_t size, std::size_t count, void* context);
using Progress = int(APS5_VABI*)(void* context, std::int64_t, std::int64_t, std::int64_t, std::int64_t);

struct Handle {
    std::map<std::int32_t, std::uint64_t> values;
    std::map<std::int32_t, std::string> texts;
    std::vector<std::string> headers;
    std::vector<std::string> knownHosts;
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
    bool IsAborted() const { return reinterpret_cast<Progress>(Of(kProgressFunction))(reinterpret_cast<void*>(Of(kProgressData)), 0, 0, 0, 0) != 0; }
};

std::function<std::int32_t(const Handle&)> transfer;
std::optional<Handle> last;
std::int32_t refusedOption = 0;
std::map<std::int32_t, std::int64_t> information{{kInfoResponseCode, 200}, {kInfoConnectCode, 0}, {kInfoProxyAuthentication, 0}};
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
    if (option == kUrl || option == kProxy || option == kNoProxy || option == kCertificateFile) target.texts[option] = reinterpret_cast<const char*>(value);
    if (option == kCertificates) {
        const auto& blob = *reinterpret_cast<const guest_curl_blob*>(value);
        Require(blob.flags == 1);
        target.texts[option] = {static_cast<const char*>(blob.data), blob.len};
    }
    if (option == kLowSpeedTime) target.lowSpeedTimes.push_back(value);
    if (option == kHttpHeader || option == kResolve) {
        for (const auto* item = reinterpret_cast<const CurlSlist*>(value); item; item = item->next) (option == kResolve ? target.knownHosts : target.headers).emplace_back(item->data);
    }
    return 0;
}

std::int32_t APS5_VABI curl_easy_getinfo_nid_postfix(CURL*, std::int32_t kind, ...) {
#ifdef _WIN32
    __builtin_sysv_va_list arguments;
    __builtin_sysv_va_start(arguments, kind);
    auto* const value = __builtin_va_arg(arguments, std::int64_t*);
    __builtin_sysv_va_end(arguments);
#else
    std::va_list arguments;
    va_start(arguments, kind);
    auto* const value = va_arg(arguments, std::int64_t*);
    va_end(arguments);
#endif
    *value = information.contains(kind) ? information.at(kind) : 4;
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

Told Run(NKWebKit::NetworkRequest request) {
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
    running = std::make_unique<NKWebKit::NetworkTransfer>(std::move(request), std::move(client));
    while (!told.isFinished) RunNextTask();
    return told;
}

Told Run(const std::string& address, std::chrono::seconds timeout = 60s, std::vector<std::string> headers = {}) {
    return Run(NKWebKit::NetworkRequest{address, std::move(headers), timeout});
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
        Require(!options.Has(kFollowLocation) && !options.Has(kNameAndPassword) && !options.Has(kNoProxy) && !options.Has(kResolve) && !options.Has(kProxyAuthentication) && !options.Has(kCertificates));
        Require(options.Of(kLowSpeedLimit) == 1 && options.lowSpeedTimes.size() == 2 && options.lowSpeedTimes[0] == 45 && options.lowSpeedTimes[1] >= 46);
        const bool isSecure = address.starts_with("https:");
        Require(options.Has(kVerifyPeer) == isSecure && options.Has(kVerifyHost) == isSecure && options.Has(kCertificateFile) == isSecure);
        if (!isSecure) continue;
        Require(options.Of(kVerifyPeer) == 1 && options.Of(kVerifyHost) == 2);
        Require(options.texts.at(kCertificateFile) == std::string("/") + sceKernelGetFsSandboxRandomWord() + "/common/cert/CA_LIST.cer");
    }
}

void TestProxy() {
    transfer = &GivePage;
    NKWebKit::NetworkRequest request{"http://127.0.0.1/a", {}, 60s};
    request.proxy = {"http://name:word@127.0.0.1:8080", "a.example,b.example", 2};
    Run(request);
    Require(last->texts.at(kProxy) == request.proxy.address && last->texts.at(kNoProxy) == request.proxy.ignoredHosts && last->Of(kProxyAuthentication) == 2);
    request.proxy = {"http://127.0.0.1:80", {}};
    Run(request);
    Require(last->texts.at(kNoProxy).empty() && last->Of(kProxyAuthentication) == ~std::uint64_t{16});
}

void TestKnownHosts() {
    struct Row {
        std::string address;
        std::string proxy;
        std::vector<std::string> knownHosts;
    };
    transfer = &GivePage;
    for (const auto& [address, proxy, knownHosts] : {Row{"http://one.invalid/a@two.invalid:1", "", {"one.invalid:80:192.0.2.1"}}, Row{"https://one.invalid?a", "", {"one.invalid:443:192.0.2.1"}}, Row{"http://one.invalid:81#a", "", {"one.invalid:81:192.0.2.1"}},
             Row{"http://two.invalid./", "", {"two.invalid:80:192.0.2.2"}}, Row{"http://two.invalid/", "", {}}, Row{"http://[::1]/", "", {}}, Row{"http://none.invalid/", "http://name:word@one.invalid:8080", {"one.invalid:8080:192.0.2.1"}},
             Row{"https://one.invalid/", "https://two.invalid.:8443", {"one.invalid:443:192.0.2.1", "two.invalid:8443:192.0.2.2"}}}) {
        NKWebKit::NetworkRequest request{address, {}, 60s};
        request.proxy.address = proxy;
        Run(request);
        Require(last->knownHosts == knownHosts);
    }
}

void TestAdditionalCertificates() {
    const auto folder = std::filesystem::temp_directory_path() / ("nkwebkit-transfer-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(folder);
    const auto guestFolder = std::string("/") + sceKernelGetFsSandboxRandomWord() + "/common/cert";
    transfer = &GivePage;
    NKWebKit::NetworkRequest request{"https://127.0.0.1/a", {}, 60s};
    request.additionalRootCertificates = "more";
    AddPathAlias_nid_no_patch(guestFolder.c_str(), folder.string().c_str());
    Run(request);
    Require(last->texts.at(kCertificates) == "\nmore" && !last->Has(kCertificateFile) && last->Of(kVerifyPeer) == 1 && last->Of(kVerifyHost) == 2);
    const std::string list(10'000, 'l');
    std::ofstream(folder / "CA_LIST.cer", std::ios::binary) << list;
    Run(request);
    Require(last->texts.at(kCertificates) == list + "\nmore");
    RemovePathAlias_nid_no_patch(guestFolder.c_str());
    std::filesystem::remove_all(folder);
    request.address = "http://127.0.0.1/a";
    Run(request);
    Require(!last->Has(kCertificates));
}

void TestTunnels() {
    struct Row {
        std::int64_t status;
        std::int64_t connectCode;
        std::int32_t code;
        std::int32_t given[4];
    };
    const auto before = information;
    for (const auto& [status, connectCode, code, given] : {Row{0, 403, 56, {0, 0, 0, 0}}, Row{0, 407, 56, {0, 407, 407, 407}}, Row{0, 407, 7, {0, 407, 407, 0}}, Row{0, 200, 56, {200, 0, 200, 0}}, Row{200, 200, 18, {200, 200, 200, 0}}, Row{200, 200, 0, {200, 200, 200, 200}}, Row{404, 403, 0, {0, 404, 404, 404}},
             Row{404, 0, 0, {404, 404, 404, 404}}}) {
        information = {{kInfoResponseCode, status}, {kInfoConnectCode, connectCode}, {kInfoProxyAuthentication, 9}};
        transfer = [code](const Handle& handle) {
            const bool isTaken = handle.ReceivesHeader("HTTP/1.1 200 OK\r\n") && handle.ReceivesHeader("\r\n");
            return isTaken ? code : kErrorWrite;
        };
        for (std::size_t program = 0; program < std::size(given); ++program) {
            ProgramSdk::Use(std::array{ProgramSdk::Sdk300, std::uint32_t{0x04000000}, ProgramSdk::Sdk800, ProgramSdk::Sdk900}[program]);
            const auto told = Run("https://127.0.0.1/a");
            Require(told.responses.size() == (given[program] ? 1u : 0u));
            for (const auto& response : told.responses) Require(response.statusCode == given[program] && response.proxyAuthentication == (program == 3 ? 1 : 9));
            const bool isRefused = !given[program] && program != 3 && connectCode != 200;
            Require((told.error ? told.error->code : 0) == (isRefused ? kErrorWrite : code));
            Require(Run("http://127.0.0.1/a").responses.size() == (program != 3 || code == 0 || connectCode == 407 && code == 56 ? 1u : 0u));
        }
    }
    information = before;
    ProgramSdk::Use(ProgramSdk::Sdk800);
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

void TestCancelBetweenParts() {
    transfer = &GivePage;
    std::string data;
    bool isFinished = false;
    std::unique_ptr<NKWebKit::NetworkTransfer> running;
    NKWebKit::NetworkTransfer::Client client;
    client.didReceiveResponse = [&](NKWebKit::HttpResponse) { running->Continue(); };
    client.didReceiveData = [&](std::vector<std::uint8_t> bytes) {
        data.append(bytes.begin(), bytes.end());
        running.reset();
    };
    client.didFinish = [&](std::optional<NKWebKit::LoadError>) { isFinished = true; };
    running = std::make_unique<NKWebKit::NetworkTransfer>(NKWebKit::NetworkRequest{"http://127.0.0.1/a", {}, 60s}, std::move(client));
    RunNextTask();
    {
        std::unique_lock lock(mutex);
        Require(changed.wait_for(lock, 120s, [] { return tasks.size() == 3; }));
    }
    for (int left = 3; left > 0; --left) RunNextTask();
    Require(data == "ab" && !isFinished);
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
#ifdef _WIN32
    Require(_putenv_s("ANYPS5_DNS_OVERRIDE", "one.invalid=192.0.2.1,two.invalid.=192.0.2.2") == 0);
#else
    Require(setenv("ANYPS5_DNS_OVERRIDE", "one.invalid=192.0.2.1,two.invalid.=192.0.2.2", 1) == 0);
#endif
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    ProgramSdk::Install();
    TestOptions();
    TestProxy();
    TestKnownHosts();
    TestAdditionalCertificates();
    TestTunnels();
    TestRefusedOptions();
    TestErrors();
    TestResponses();
    TestCancel();
    TestCancelBetweenParts();
    TestDisconnected();
}
