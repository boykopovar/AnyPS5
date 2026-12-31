#pragma once

#include "prx/libSceNKWebKit/src/RequestAddress.hpp"
#include "prx/libSceNKWebKit/src/RequestBody.hpp"
#include "prx/libSceNKWebKit/src/RequestReferrer.hpp"
#include "prx/libSceNKWebKit/src/SessionHistoryEncoding.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace NKWebKit {

struct RequestForm {
    std::shared_ptr<const SessionForm> data;
    std::optional<std::string> referrer;
    std::optional<std::string> origin;
    bool isOriginLast = false;

    bool IsPost() const { return data != nullptr; }
    std::shared_ptr<const RequestBody> Body() const;
    std::vector<std::string> FirstHeaders() const;
    std::vector<std::string> LastHeaders() const;
    void SaveIn(SessionFrame& frame) const;
};

RequestForm FormOfItem(const SessionFrame& frame);
enum class RequestSite : std::uint8_t { None, SameOrigin, SameSite, CrossSite };

struct FormRedirect {
    std::int32_t statusCode = 0;
    std::string address;
    std::string referrerPolicy;
};

RequestSite SiteOfRequest(bool hasReferrer, const std::string& before, const RequestURL& target, RequestSite siteBefore = RequestSite::SameOrigin);
RequestSite SiteAfterRedirect(const RequestForm& first, const std::string& before, const RequestURL& target, RequestSite siteBefore);
std::string_view NameOf(RequestSite site);
RequestForm FormAfterRedirect(const RequestForm& first, const RequestForm& previous, std::int32_t statusCode, RequestReferrerPolicy policy, const RequestURL& start, const RequestURL& target);

}  // namespace NKWebKit
