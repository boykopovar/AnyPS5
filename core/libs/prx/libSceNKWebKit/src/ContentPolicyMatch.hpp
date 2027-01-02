#pragma once

#include "prx/libSceNKWebKit/src/ContentPolicyReader.hpp"

#include <initializer_list>
#include <span>
#include <string_view>

namespace NKWebKit::ContentPolicy {

struct Address {
    bool isEmpty{};
    std::string scheme;
    std::string host;
    std::optional<std::uint16_t> port;
    std::u16string path;
    bool isRedirected{};
};

enum class Answer : std::uint8_t { Blocked, Allowed, Unknown };

std::u16string DecodePath(const WtfAbi::StringView& path);
Address AddressOf(const WtfAbi::URL& url);
void UpgradeScheme(WtfAbi::URL& url);
bool MatchesIntegrity(const WtfAbi::StringView& metadata, std::string_view content);

class PolicySet {
public:
    std::vector<std::string> bypassingSchemes;
    std::optional<Address> ownAddress;

    void Add(std::unique_ptr<const Policy> policy) { m_policies.push_back(std::move(policy)); }
    bool IsEmpty() const { return m_policies.empty(); }

    bool ChecksScriptsEarly() const;
    Answer AllowsEarlyScript(const Address& address, std::u16string_view nonce, std::string_view content) const;
    bool AllowsInlineScript(std::u16string_view nonce, std::string_view content) const;
    bool AllowsHandler(std::string_view content) const;
    bool AllowsStyleElement(std::u16string_view nonce, std::string_view content) const;
    bool AllowsStyleAttribute(std::u16string_view nonce, std::string_view content) const;
    Answer AllowsScript(const Address& address, std::u16string_view nonce, std::span<const Digest> integrity) const;
    Answer AllowsStyleSheet(const Address& address, std::u16string_view nonce) const;
    Answer AllowsImage(const Address& address) const;
    Answer AllowsFont(const Address& address) const;
    Answer AllowsMedia(const Address& address) const;
    Answer AllowsConnection(const Address& address) const;
    Answer AllowsBase(const Address& address) const;
    bool BlocksMixedContent() const;

private:
    using Directives = std::initializer_list<Directive>;

    template<typename TCheck>
    Answer askEnforced(Directives directives, TCheck check) const;
    bool allowsInlineBefore613(Directives directives, std::u16string_view nonce, std::string_view content) const;
    bool allowsNonce(Directives directives, std::u16string_view nonce) const;
    bool bypasses(const Address& address) const;
    Answer allowsFile(const Address& address, Directive directive, std::initializer_list<std::string_view> schemesOfStar) const;
    Answer match(const SourceList& list, const Address& address) const;
    bool matchesSource(const Source& source, const Address& address, bool isOwn) const;
    bool matchesScheme(const Source& source, const Address& address, bool isOwn) const;

    std::vector<std::unique_ptr<const Policy>> m_policies;
};

}  // namespace NKWebKit::ContentPolicy
