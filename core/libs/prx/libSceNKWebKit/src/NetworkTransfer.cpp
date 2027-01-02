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
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/RunLoop.hpp"
#include "prx/libcurl/libcurl.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdlib>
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
    kPost = 47,
    kPostFieldSize = 60,
    kVerifyPeer = 64,
    kConnectTimeout = 78,
    kHttpGet = 80,
    kVerifyHost = 81,
    kDnsCacheTimeout = 92,
    kNoSignal = 99,
    kProtocols = 181,
    kWriteData = 10001,
    kUrl = 10002,
    kProxy = 10004,
    kReadData = 10009,
    kPostFields = 10015,
    kHttpHeader = 10023,
    kHeaderData = 10029,
    kProgressData = 10057,
    kCertificateFile = 10065,
    kConnectTo = 10243,
    kWriteFunction = 20011,
    kReadFunction = 20012,
    kHeaderFunction = 20079,
    kProgressFunction = 20219,
    kPostFieldSizeLarge = 30120,
};

constexpr std::int32_t kInfoResponseCode = 0x200002;
constexpr std::int32_t kInfoDownloadLength = 0x60000f;
constexpr long long kGlobalInitAll = 3;
constexpr std::int64_t kHttpAndHttps = 3;
constexpr std::int64_t kConnectTimeoutSeconds = 30;
constexpr std::int64_t kDnsCacheSeconds = 300;
constexpr std::size_t kAbortReading = 0x10000000;
constexpr std::int32_t kErrorHostNotFound = 6;
constexpr std::int32_t kErrorReadBody = 26;
constexpr std::int32_t kErrorCertificate = 60;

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

std::vector<std::string> UpToLineBreaks(std::vector<std::string> headers) {
    for (auto& header : headers) header.resize(std::min(header.find_first_of("\r\n"), header.size()));
    return headers;
}

std::vector<CurlSlist> ListOf(std::vector<std::string>& lines) {
    std::vector<CurlSlist> list(lines.size());
    for (std::size_t i = 0; i < list.size(); ++i) list[i] = {lines[i].data(), i + 1 < list.size() ? &list[i + 1] : nullptr};
    return list;
}

std::vector<std::string> RoutesOf(const std::string& address) {
    const auto start = address.find("://") + 3;
    const auto host = address.substr(start, address.find_first_of(":/?#", start) - start);
    DnsOverride::Address overridden{};
    if (!DnsOverride::LookupOverride(host.c_str(), overridden)) return {};
    return {"::" + DnsOverride::LookupNode(host) + ":"};
}

std::string CertificateFile() {
    const char* const sandbox = sceKernelGetFsSandboxRandomWord();
    if (!sandbox) throw std::runtime_error("NKWebKit page load: no sandbox with a certificate file");
    return std::string("/") + sandbox + "/common/cert/CA_LIST.cer";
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

    static std::size_t APS5_VABI SendData(char* buffer, std::size_t size, std::size_t count, void* context) {
        auto& state = *static_cast<Transfer*>(context);
        std::optional<std::size_t> length;
        state.error.Keep([&] {
            if (!state.isCancelled) length = state.readBody(buffer, size * count);
        });
        return length.value_or(kAbortReading);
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
    void setBody(const RequestBody& body);
    std::optional<std::size_t> readBody(char* buffer, std::size_t size);
    bool receiveHeader(std::string_view line);
    bool receiveData(std::string_view data);
    bool giveResponse();

    NetworkRequest request;
    NetworkTransfer::Client client;
    std::weak_ptr<Transfer> self;
    std::mutex mutex;
    std::condition_variable changed;
    bool mayContinue = false;
    std::atomic<bool> isCancelled{false};

    CURL* handle = nullptr;
    std::optional<RequestBodyReader> reader;
    std::uint64_t unsentLength = 0;
    bool isBodyTooShort = false;
    HttpResponse response;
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
    auto lines = UpToLineBreaks(request.headers);
    auto headers = ListOf(lines);
    auto routes = RoutesOf(request.address);
    auto connectTo = ListOf(routes);

    SetOption(handle, kUrl, request.address.c_str());
    SetOption(handle, kHttpHeader, headers.empty() ? nullptr : headers.data());
    if (!connectTo.empty()) SetOption(handle, kConnectTo, connectTo.data());
    if (request.body) {
        SetOption(handle, kPost, std::int64_t{1});
        setBody(*request.body);
    } else {
        SetOption(handle, kHttpGet, std::int64_t{1});
    }
    SetOption(handle, kNoSignal, std::int64_t{1});
    SetOption(handle, kProtocols, kHttpAndHttps);
    SetOption(handle, kProxy, "");
    SetOption(handle, kDnsCacheTimeout, kDnsCacheSeconds);
    SetOption(handle, kConnectTimeout, kConnectTimeoutSeconds);
    SetOption(handle, kLowSpeedLimit, std::int64_t{1});
    SetOption(handle, kLowSpeedTime, std::int64_t{request.timeout.count()});
    if (request.address.starts_with("https:")) {
        SetOption(handle, kVerifyPeer, std::int64_t{1});
        SetOption(handle, kVerifyHost, std::int64_t{2});
        SetOption(handle, kCertificateFile, CertificateFile().c_str());
    }
    SetOption(handle, kHeaderFunction, reinterpret_cast<void*>(&ReceiveHeader));
    SetOption(handle, kHeaderData, static_cast<void*>(this));
    SetOption(handle, kWriteFunction, reinterpret_cast<void*>(&ReceiveData));
    SetOption(handle, kWriteData, static_cast<void*>(this));
    SetOption(handle, kProgressFunction, reinterpret_cast<void*>(&ReceiveProgress));
    SetOption(handle, kProgressData, static_cast<void*>(this));
    SetOption(handle, kNoProgress, std::int64_t{0});

    const auto result = curl_easy_perform_nid_postfix(handle);
    const auto code = isBodyTooShort ? kErrorReadBody : result;
    if (error || isCancelled || !responseIsComplete || hasGivenResponse) return code;
    if (code == 0 || ProgramWebKitVersion() != WebKitVersion::V616) giveResponse();
    return code;
}

void Transfer::setBody(const RequestBody& body) {
    if (body.isStream) {
        reader.emplace(body);
        unsentLength = std::in_range<std::int64_t>(body.length) ? body.length : 0;
        SetOption(handle, kPostFieldSizeLarge, static_cast<std::int64_t>(unsentLength));
        SetOption(handle, kReadFunction, reinterpret_cast<void*>(&SendData));
        SetOption(handle, kReadData, static_cast<void*>(this));
        return;
    }
    const bool isEmpty = body.parts.empty() || body.parts[0].bytes.empty();
    SetOption(handle, kPostFieldSize, static_cast<std::int64_t>(isEmpty ? 0 : body.parts[0].bytes.size()));
    SetOption(handle, kPostFields, isEmpty ? "" : reinterpret_cast<const char*>(body.parts[0].bytes.data()));
}

std::optional<std::size_t> Transfer::readBody(char* buffer, std::size_t size) {
    if (unsentLength == 0) return 0;
    const auto count = reader->Read(buffer, static_cast<std::size_t>(std::min<std::uint64_t>(size, unsentLength)));
    isBodyTooShort = count == 0;
    if (!count || isBodyTooShort) return std::nullopt;
    unsentLength -= *count;
    return count;
}

bool Transfer::receiveHeader(std::string_view line) {
    if (hasGivenResponse) return true;
    if (std::exchange(responseIsComplete, false)) response = {};
    if (line != "\r\n" && line != "\n") {
        response.headers.emplace_back(line);
        return true;
    }
    response.statusCode = static_cast<std::int32_t>(Information(handle, kInfoResponseCode, std::int64_t{0}));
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
    Tell([given = std::move(response)](const NetworkTransfer::Client& receiver) { receiver.didReceiveResponse(given); });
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

}  // namespace NKWebKit
