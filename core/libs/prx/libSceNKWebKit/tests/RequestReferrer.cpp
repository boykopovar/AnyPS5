#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/HttpResponse.hpp"
#include "prx/libSceNKWebKit/src/RequestAddress.hpp"
#include "prx/libSceNKWebKit/src/RequestReferrer.hpp"

#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>

namespace {

using NKWebKit::RequestReferrerPolicy;

void RequireText(const std::string& actual, std::string_view expected, const std::string& what) {
    if (actual == expected) return;
    std::fprintf(stderr, "%s: expected '%s', got '%s'\n", what.c_str(), std::string(expected).c_str(), actual.c_str());
    std::abort();
}

std::string Referrer(RequestReferrerPolicy policy, const std::string& target, std::string_view referrer) {
    const auto address = NKWebKit::ParseURL(target);
    const NKWebKit::WtfAbi::String text = _ZN3WTF6String8fromUTF8EPKhm(reinterpret_cast<const unsigned char*>(referrer.data()), referrer.size());
    const auto result = NKWebKit::ReferrerOfRequest(policy, address.url, text);
    return result.impl ? NKWebKit::Latin1Bytes(NKWebKit::WtfAbi::ViewOf(result.impl)) : "none";
}

void TestPolicies() {
    using enum RequestReferrerPolicy;
    constexpr std::string_view full = "https://source.test/a?b", origin = "https://source.test/", open = "http://source.test/a", openOrigin = "http://source.test/", none = "none";
    struct Case {
        RequestReferrerPolicy policy;
        std::string_view sameOrigin, otherOrigin, insecure, fromInsecure;
    };
    for (const auto& entry : {
             Case{NoReferrer, none, none, none, none},
             Case{NoReferrerWhenDowngrade, full, full, none, open},
             Case{SameOrigin, full, none, none, none},
             Case{Origin, origin, origin, origin, openOrigin},
             Case{StrictOrigin, origin, origin, none, openOrigin},
             Case{OriginWhenCrossOrigin, full, origin, origin, openOrigin},
             Case{StrictOriginWhenCrossOrigin, full, origin, none, openOrigin},
             Case{UnsafeUrl, full, full, full, open},
         }) {
        const auto name = "policy " + std::to_string(static_cast<int>(entry.policy));
        RequireText(Referrer(entry.policy, "https://source.test/x", full), entry.sameOrigin, name + ", same origin");
        RequireText(Referrer(entry.policy, "https://target.test/x", full), entry.otherOrigin, name + ", other origin");
        RequireText(Referrer(entry.policy, "http://target.test/x", full), entry.insecure, name + ", insecure target");
        RequireText(Referrer(entry.policy, "https://target.test/x", open), entry.fromInsecure, name + ", insecure referrer");
        for (const std::string_view other : {"file:///a", "", "http", "nonsense"}) RequireText(Referrer(entry.policy, "https://source.test/x", other), none, name + ", not of the web");
    }
}

void TestHeaders() {
    using enum RequestReferrerPolicy;
    const auto require = [](std::string_view header, std::optional<RequestReferrerPolicy> expected) {
        const auto textOf = [](const std::optional<RequestReferrerPolicy>& policy) { return policy ? std::to_string(static_cast<int>(*policy)) : "none"; };
        RequireText(textOf(NKWebKit::RequestReferrerPolicyOf(header)), textOf(expected), "header " + std::string(header));
    };
    require("no-referrer", NoReferrer);
    require("no-referrer-when-downgrade", NoReferrerWhenDowngrade);
    require("same-origin", SameOrigin);
    require("origin", Origin);
    require("strict-origin", StrictOrigin);
    require("origin-when-cross-origin", OriginWhenCrossOrigin);
    require("strict-origin-when-cross-origin", StrictOriginWhenCrossOrigin);
    require("unsafe-url", UnsafeUrl);
    require(" Origin ,\tNO-REFERRER ", NoReferrer);
    require("no-referrer,, origin, other,", Origin);
    for (const std::string_view header : {"", ",", "other", "never", "default", "always", "no referrer"}) require(header, std::nullopt);
}

}  // namespace

int main() {
    TestHeaders();
    TestPolicies();
}
