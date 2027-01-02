#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace NKWebKit {

struct LoadError {
    std::u16string domain;
    std::int32_t code;
    std::u16string description;
    bool isCancellation = false;
    std::optional<std::string> address = std::nullopt;

    bool ShowsPage() const;
    bool IsRefusedCertificate() const;
};

LoadError CancelledError();
LoadError InterruptedForPolicyChangeError();
LoadError CannotShowURLError();
LoadError BlockedError();
LoadError RefusedCertificateError();
LoadError RefusedSignInError(bool isOfProxy);

}  // namespace NKWebKit
