#pragma once

#include "prx/libSceNKWebKit/src/ResourceResponseAbi.hpp"

#include <optional>

namespace NKWebKit::WebCoreAbi {

std::optional<double> ResponseMaxAge(const ResourceResponseBase& response);
std::optional<double> ResponseStaleWhileRevalidate(const ResourceResponseBase& response);
std::optional<double> ResponseDate(const ResourceResponseBase& response);
std::optional<double> ResponseExpires(const ResourceResponseBase& response);
std::optional<double> ResponseLastModified(const ResourceResponseBase& response);
std::optional<double> ResponseAge(const ResourceResponseBase& response);

}  // namespace NKWebKit::WebCoreAbi
