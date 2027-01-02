// Derived from WebKit/WebKit/Source/WebCore/platform/network/curl/CurlRequest.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
/*
 * Copyright (C) 2018 Sony Interactive Entertainment Inc.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */

// Derived from WebKit/WebKit/Source/WebCore/platform/network/curl/CurlContext.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
/*
 * Copyright (C) 2013 Apple Inc.  All rights reserved.
 * Copyright (C) 2018 Sony Interactive Entertainment Inc.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE. 
 */

#include "prx/libSceNKWebKit/src/NetworkTransfer.hpp"

#include "common/DnsOverride.hpp"
#include "prx/libSceNKWebKit/src/FirstError.hpp"
#include "prx/libSceNKWebKit/src/ProgramBuiltBefore.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/RunLoop.hpp"
#include "prx/libcurl/libcurl.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <atomic>
#include <cctype>
#include <condition_variable>
#include <cstddef>
#include <cstdlib>
#include <iterator>
#include <mutex>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace NKWebKit {

namespace {

enum Option : std::int32_t {
    kLowSpeedLimit = 19,
    kLowSpeedTime = 20,
    kNoProgress = 43,
    kVerifyPeer = 64,
    kConnectTimeout = 78,
    kHttpGet = 80,
    kVerifyHost = 81,
    kDnsCacheTimeout = 92,
    kNoSignal = 99,
    kServerAuthentication = 107,
    kProxyAuthentication = 111,
    kProtocols = 181,
    kWriteData = 10001,
    kUrl = 10002,
    kProxy = 10004,
    kHttpHeader = 10023,
    kHeaderData = 10029,
    kProgressData = 10057,
    kCertificateFile = 10065,
    kUser = 10173,
    kPassword = 10174,
    kNoProxy = 10177,
    kResolve = 10203,
    kWriteFunction = 20011,
    kHeaderFunction = 20079,
    kProgressFunction = 20219,
    kCertificates = 40309,
};

constexpr std::int32_t kInfoResponseCode = 0x200002;
constexpr std::int32_t kInfoConnectCode = 0x200016;
constexpr std::int32_t kInfoServerAuthentication = 0x200017;
constexpr std::int32_t kInfoProxyAuthentication = 0x200018;
constexpr std::int32_t kInfoDownloadLength = 0x60000f;
constexpr long long kGlobalInitAll = 3;
constexpr std::int64_t kHttpAndHttps = 3;
constexpr std::int64_t kConnectTimeoutSeconds = 30;
constexpr std::int64_t kDnsCacheSeconds = 300;
constexpr std::int32_t kErrorHostNotFound = 6;
constexpr std::int32_t kErrorReceive = 56;
constexpr std::int32_t kErrorCertificate = 60;
constexpr std::int64_t kConnected = 200;
constexpr std::int64_t kProxyWantsSignIn = 407;
constexpr std::uint32_t kSdk400 = 0x04000000;
constexpr std::int64_t kBasicAndDigest = 3;
constexpr int kReadOnly = 0;
constexpr unsigned kCopiesBlob = 1;

using Handle = std::unique_ptr<CURL, decltype([](CURL* handle) { curl_easy_cleanup_nid_postfix(handle); })>;

template <typename TValue>
void SetOption(CURL* handle, Option option, TValue value) {
    const auto error = curl_easy_setopt_nid_postfix(handle, option, value);
    if (error != 0) throw std::runtime_error("NKWebKit page load: curl_easy_setopt " + std::to_string(option) + " failed with " + std::to_string(error));
}

template <typename TValue>
TValue Information(CURL* handle, std::int32_t information, TValue fallback) {
    TValue value = fallback;
    return curl_easy_getinfo_nid_postfix(handle, information, &value) == 0 ? value : fallback;
}

std::vector<CurlSlist> ListOf(std::vector<std::string>& lines) {
    std::vector<CurlSlist> list(lines.size());
    for (std::size_t i = 0; i < list.size(); ++i) list[i] = {lines[i].data(), i + 1 < list.size() ? &list[i + 1] : nullptr};
    return list;
}

std::vector<std::string> KnownHostsOf(const NetworkRequest& request) {
    std::vector<std::string> knownHosts;
    for (const auto* address : {&request.address, &request.proxy.address}) {
        const auto schemeEnd = address->find("://");
        if (schemeEnd == std::string::npos) continue;
        const auto start = schemeEnd + 3;
        auto host = address->substr(start, address->find_first_of("/?#", start) - start);
        host.erase(0, host.rfind('@') + 1);
        std::string port = address->starts_with("https:") ? "443" : "80";
        if (const auto colon = host.find(':'); colon != std::string::npos) {
            port = host.substr(colon + 1);
            host.resize(colon);
        }
        DnsOverride::Address overridden{};
        if (!DnsOverride::LookupOverride(host.c_str(), overridden)) continue;
        const auto node = DnsOverride::LookupNode(host);
        if (host.ends_with('.')) host.pop_back();
        knownHosts.push_back(host + ":" + port + ":" + node);
    }
    return knownHosts;
}

std::string CertificateFile() {
    const char* const sandbox = sceKernelGetFsSandboxRandomWord();
    if (!sandbox) throw std::runtime_error("NKWebKit page load: no sandbox with a certificate file");
    return std::string("/") + sandbox + "/common/cert/CA_LIST.cer";
}

std::string ContentsOf(const std::string& path) {
    std::string contents;
    const int file = open_nid_postfix(path.c_str(), kReadOnly, 0);
    if (file < 0) return contents;
    char part[4096];
    for (auto size = read_nid_postfix(file, part, std::size(part)); size > 0; size = read_nid_postfix(file, part, std::size(part))) contents.append(part, static_cast<std::size_t>(size));
    close_nid_postfix(file);
    return contents;
}

std::string WithRefusedControls(std::string address) {
    for (auto escape = address.find('%'); escape != std::string::npos; escape = address.find('%', escape + 1)) {
        const auto digits = address.substr(escape + 1, 2);
        if (digits.size() == 2 && (digits[0] == '0' || digits[0] == '1') && std::isxdigit(static_cast<unsigned char>(digits[1]))) address.replace(escape, 3, "\x01");
    }
    return address;
}

void SetProxy(CURL* handle, const NetworkProxy& proxy) {
    SetOption(handle, kProxy, WithRefusedControls(proxy.address).c_str());
    if (proxy.address.empty()) return;
    SetOption(handle, kNoProxy, proxy.ignoredHosts.c_str());
    SetOption(handle, kProxyAuthentication, proxy.authentication);
}

void SetLogin(CURL* handle, const RequestLogin& login) {
    if (login.user.empty() && login.password.empty()) return;
    SetOption(handle, kUser, login.user.c_str());
    SetOption(handle, kPassword, login.password.c_str());
    SetOption(handle, kServerAuthentication, login.methods);
}

void SetTrustedCertificates(CURL* handle, const std::string& additional) {
    if (additional.empty()) return SetOption(handle, kCertificateFile, CertificateFile().c_str());
    auto certificates = ContentsOf(CertificateFile()) + "\n" + additional;
    guest_curl_blob blob{certificates.data(), certificates.size(), kCopiesBlob};
    SetOption(handle, kCertificates, &blob);
}

std::int64_t KnownAuthentications() {
    return ProgramWebKitVersion() == WebKitVersion::V616 ? kBasicAndDigest : ~std::int64_t{0};
}

bool RefusesConnection(std::int64_t status, std::int64_t connectCode) {
    if (connectCode == 0 || connectCode == kConnected) return false;
    if (ProgramWebKitVersion() == WebKitVersion::V616) return false;
    return ProgramBuiltBefore(kSdk400) || (status == 0 && connectCode != kProxyWantsSignIn);
}

std::optional<LoadError> ErrorOf(std::int32_t code) {
    if (code == 0) return std::nullopt;
    if (code == kErrorCertificate) return RefusedCertificateError();
    return LoadError{u"CurlErrorDomain", code, Latin1Text(curl_easy_strerror_nid_postfix(code))};
}

struct Transfer {
    static std::size_t APS5_VABI ReceiveHeader(char* data, std::size_t size, std::size_t count, void* context) {
        return static_cast<Transfer*>(context)->Take([&](Transfer& state) { return state.receiveHeader({data, size * count}); }, size * count);
    }

    static std::size_t APS5_VABI ReceiveData(char* data, std::size_t size, std::size_t count, void* context) {
        return static_cast<Transfer*>(context)->Take([&](Transfer& state) { return state.receiveData({data, size * count}); }, size * count);
    }

    static int APS5_VABI ReceiveProgress(void* context, std::int64_t, std::int64_t, std::int64_t, std::int64_t) {
        return static_cast<const Transfer*>(context)->isCancelled;
    }

    static void* APS5_VABI Run(void* argument) {
        auto state = std::move(*std::unique_ptr<std::shared_ptr<Transfer>>(static_cast<std::shared_ptr<Transfer>*>(argument)));
        state->self = state;
        std::int32_t code = 0;
        state->error.Keep([&] { code = state->perform(); });
        DispatchOnMainRunLoop([state = std::move(state), code] {
            if (state->isCancelled) return;
            state->error.Throw();
            state->client.didFinish(ErrorOf(code));
        });
        return nullptr;
    }

    template <typename TStep>
    std::size_t Take(TStep&& step, std::size_t length) {
        bool goesOn = false;
        error.Keep([&] { goesOn = !isCancelled && step(*this); });
        return goesOn ? length : 0;
    }

    template <typename TCall>
    void Tell(TCall&& call) const {
        DispatchOnMainRunLoop([state = self.lock(), call = std::forward<TCall>(call)] {
            if (!state->isCancelled) call(state->client);
        });
    }

    std::int32_t perform();
    bool receiveHeader(std::string_view line);
    bool receiveData(std::string_view data);
    bool giveResponse();
    bool tellsResponseOfFailure(std::int32_t code) const;

    NetworkRequest request;
    NetworkTransfer::Client client;
    std::weak_ptr<Transfer> self;
    std::mutex mutex;
    std::condition_variable changed;
    bool mayContinue = false;
    std::atomic<bool> isCancelled{false};
    bool isStopped = false;

    CURL* handle = nullptr;
    HttpResponse response;
    std::int64_t status = 0;
    std::int64_t connectCode = 0;
    bool responseIsComplete = false;
    bool hasGivenResponse = false;
    FirstError error;
};

std::int32_t Transfer::perform() {
    if (std::getenv("APS5_NET_DISCONNECTED") != nullptr) return kErrorHostNotFound;
    static std::once_flag initialized;
    std::call_once(initialized, [] {
        if (const auto failure = curl_global_init_nid_postfix(kGlobalInitAll)) throw std::runtime_error("NKWebKit page load: curl_global_init failed with " + std::to_string(failure));
    });
    const Handle owner(curl_easy_init_nid_postfix());
    if (!owner) throw std::bad_alloc();
    handle = owner.get();
    auto headers = ListOf(request.headers);
    auto knownHosts = KnownHostsOf(request);
    auto resolve = ListOf(knownHosts);

    SetOption(handle, kUrl, request.address.c_str());
    SetOption(handle, kHttpHeader, headers.empty() ? nullptr : headers.data());
    if (!resolve.empty()) SetOption(handle, kResolve, resolve.data());
    SetOption(handle, kHttpGet, std::int64_t{1});
    SetOption(handle, kNoSignal, std::int64_t{1});
    SetOption(handle, kProtocols, kHttpAndHttps);
    SetLogin(handle, request.login);
    SetProxy(handle, request.proxy);
    SetOption(handle, kDnsCacheTimeout, kDnsCacheSeconds);
    SetOption(handle, kConnectTimeout, kConnectTimeoutSeconds);
    SetOption(handle, kLowSpeedLimit, std::int64_t{1});
    SetOption(handle, kLowSpeedTime, std::int64_t{request.timeout.count()});
    if (request.address.starts_with("https:")) {
        SetOption(handle, kVerifyPeer, std::int64_t{1});
        SetOption(handle, kVerifyHost, std::int64_t{2});
        SetTrustedCertificates(handle, request.additionalRootCertificates);
    }
    SetOption(handle, kHeaderFunction, reinterpret_cast<void*>(&ReceiveHeader));
    SetOption(handle, kHeaderData, static_cast<void*>(this));
    SetOption(handle, kWriteFunction, reinterpret_cast<void*>(&ReceiveData));
    SetOption(handle, kWriteData, static_cast<void*>(this));
    SetOption(handle, kProgressFunction, reinterpret_cast<void*>(&ReceiveProgress));
    SetOption(handle, kProgressData, static_cast<void*>(this));
    SetOption(handle, kNoProgress, std::int64_t{0});

    const auto code = curl_easy_perform_nid_postfix(handle);
    if (error || isCancelled || !responseIsComplete || hasGivenResponse) return code;
    if (code == 0 || tellsResponseOfFailure(code)) giveResponse();
    return code;
}

bool Transfer::tellsResponseOfFailure(std::int32_t code) const {
    const auto version = ProgramWebKitVersion();
    if (version == WebKitVersion::V616) return code == kErrorReceive && connectCode == kProxyWantsSignIn;
    if (version == WebKitVersion::V613 || ProgramBuiltBefore(kSdk400)) return true;
    return !request.address.starts_with("https:") || status != 0 || connectCode != kConnected;
}

bool Transfer::receiveHeader(std::string_view line) {
    if (hasGivenResponse) return true;
    if (std::exchange(responseIsComplete, false)) response = {};
    if (line != "\r\n" && line != "\n") {
        response.headers.emplace_back(line);
        return true;
    }
    status = Information(handle, kInfoResponseCode, std::int64_t{0});
    connectCode = Information(handle, kInfoConnectCode, std::int64_t{0});
    if (request.address.starts_with("https:") && RefusesConnection(status, connectCode)) return false;
    response.statusCode = static_cast<std::int32_t>(status ? status : connectCode);
    response.serverAuthentication = Information(handle, kInfoServerAuthentication, std::int64_t{0}) & KnownAuthentications();
    response.proxyAuthentication = Information(handle, kInfoProxyAuthentication, std::int64_t{0}) & KnownAuthentications();
    response.expectedLength = Information(handle, kInfoDownloadLength, std::int64_t{-1});
    responseIsComplete = true;
    return true;
}

bool Transfer::receiveData(std::string_view data) {
    if (!hasGivenResponse && !giveResponse()) return false;
    Tell([bytes = std::vector<std::uint8_t>(data.begin(), data.end())](const NetworkTransfer::Client& receiver) { receiver.didReceiveData(bytes); });
    return true;
}

bool Transfer::giveResponse() {
    hasGivenResponse = true;
    const auto start = std::chrono::steady_clock::now();
    DispatchOnMainRunLoop([state = self.lock(), given = std::move(response)] {
        if (!state->isStopped && state->client.didArrive) state->client.didArrive(given);
        if (!state->isCancelled) state->client.didReceiveResponse(given);
    });
    {
        std::unique_lock lock(mutex);
        changed.wait(lock, [this] { return mayContinue || isCancelled; });
    }
    const auto waited = std::chrono::ceil<std::chrono::seconds>(std::chrono::steady_clock::now() - start);
    SetOption(handle, kLowSpeedTime, std::int64_t{(request.timeout + waited).count()});
    return !isCancelled;
}

}  // namespace

struct NetworkTransfer::State : Transfer {};

NetworkTransfer::NetworkTransfer(NetworkRequest request, Client client) : state(std::make_shared<State>()) {
    state->request = std::move(request);
    state->client = std::move(client);
    auto shared = std::make_unique<std::shared_ptr<Transfer>>(state);
    Pthread thread = nullptr;
    if (const auto error = pthread_create_nid_postfix(&thread, nullptr, &Transfer::Run, shared.get()))
        throw std::runtime_error("NKWebKit page load: pthread_create failed with " + std::to_string(error));
    shared.release();
    pthread_detach_nid_postfix(thread);
}

NetworkTransfer::~NetworkTransfer() {
    {
        const std::lock_guard lock(state->mutex);
        state->isCancelled = true;
    }
    state->changed.notify_one();
}

void NetworkTransfer::Continue() {
    {
        const std::lock_guard lock(state->mutex);
        state->mayContinue = true;
    }
    state->changed.notify_one();
}

void NetworkTransfer::Stop() {
    state->isStopped = true;
}

}  // namespace NKWebKit
