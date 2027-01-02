#pragma once

#include "prx/libSceNKWebKit/src/HttpResponse.hpp"
#include "prx/libSceNKWebKit/src/LoadError.hpp"
#include "prx/libSceNKWebKit/src/NetworkProxy.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace NKWebKit {

struct RequestLogin {
    std::string user;
    std::string password;
    std::int64_t methods = 0;
};

struct NetworkRequest {
    std::string address;
    std::vector<std::string> headers;
    std::chrono::seconds timeout;
    NetworkProxy proxy = {};
    std::string additionalRootCertificates = {};
    RequestLogin login = {};
};

class NetworkTransfer {
public:
    struct Client {
        std::function<void(const HttpResponse& response)> didArrive;
        std::function<void(HttpResponse response)> didReceiveResponse;
        std::function<void(std::vector<std::uint8_t> bytes)> didReceiveData;
        std::function<void(std::optional<LoadError> error)> didFinish;
    };

    NetworkTransfer(NetworkRequest request, Client client);
    NetworkTransfer(const NetworkTransfer&) = delete;
    NetworkTransfer& operator=(const NetworkTransfer&) = delete;
    ~NetworkTransfer();

    void Continue();
    void Stop();

private:
    struct State;

    std::shared_ptr<State> state;
};

}  // namespace NKWebKit
