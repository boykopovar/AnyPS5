#pragma once

#include "prx/libSceNKWebKit/src/FastAllocated.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace NKWebKit::ContentPolicy {

enum class HeaderType : std::uint8_t { Report, Enforce };

enum SandboxFlag : std::uint32_t {
    SandboxOrigin = 1 << 2,
    SandboxForms = 1 << 3,
    SandboxScripts = 1 << 4,
    SandboxTopNavigation = 1 << 5,
    SandboxPopups = 1 << 6,
    SandboxAutomaticFeatures = 1 << 7,
    SandboxPointerLock = 1 << 8,
    SandboxPropagatesToAuxiliaryBrowsingContexts = 1 << 9,
    SandboxTopNavigationByUserActivation = 1 << 10,
    SandboxModals = 1 << 12,
    SandboxStorageAccessByUserActivation = 1 << 13,
    SandboxAll = ~std::uint32_t{0},
};

class IPolicyHost {
public:
    virtual void AddConsoleMessage(const WtfAbi::String& message) = 0;
    virtual void EnforceSandboxFlags(std::uint32_t flags) = 0;
    virtual void UpgradeInsecureRequests() = 0;

protected:
    ~IPolicyHost() = default;
};

enum class Directive {
    BaseURI,
    BlockAllMixedContent,
    ChildSource,
    ConnectSource,
    DefaultSource,
    FontSource,
    FormAction,
    FrameAncestors,
    FrameSource,
    ImageSource,
    MediaSource,
    ObjectSource,
    PluginTypes,
    ReportURI,
    Sandbox,
    ScriptSource,
    ScriptSourceAttribute,
    ScriptSourceElement,
    StyleSource,
    StyleSourceAttribute,
    StyleSourceElement,
    UpgradeInsecureRequests,
};

enum class DigestAlgorithm : std::uint8_t { Sha256, Sha384, Sha512 };

struct Digest {
    DigestAlgorithm algorithm{};
    std::vector<std::uint8_t> bytes;

    bool operator==(const Digest&) const = default;
};

struct Source {
    std::string scheme;
    std::string host;
    std::u16string path;
    std::optional<std::uint16_t> port;
    bool matchesSubdomains{};
    bool matchesAnyPort{};
};

struct SourceList {
    std::vector<Source> sources;
    std::vector<std::u16string> nonces;
    std::vector<Digest> digests;
    bool allowsStar{};
    bool allowsSelf{};
    bool hasUnsafeInline{};
    bool allowsUnsafeHashes{};
    bool isStrictDynamic{};

    bool AllowsInline() const { return hasUnsafeInline && nonces.empty() && digests.empty(); }
};

struct Policy : WtfAbi::FastAllocated {
    WtfAbi::String header;
    HeaderType type{};
    std::uint32_t directives{};
    std::map<Directive, SourceList> sourceLists;

    bool Has(Directive directive) const { return directives & BitOf(directive); }
    void Add(Directive directive) { directives |= BitOf(directive); }

private:
    static std::uint32_t BitOf(Directive directive) { return std::uint32_t{1} << static_cast<unsigned>(directive); }
};

std::unique_ptr<Policy> ReadPolicy(const WtfAbi::StringView& header, HeaderType type, IPolicyHost& host);
void ReadPolicies(const WtfAbi::StringView& headers, HeaderType type, IPolicyHost& host, const std::function<void(std::unique_ptr<Policy>)>& add);
SourceList ReadSources(const WtfAbi::String& directiveName, const WtfAbi::StringView& value, IPolicyHost& host);
std::vector<Digest> ReadIntegrity(const WtfAbi::StringView& metadata);
std::vector<Digest> ReadWholeIntegrity(const WtfAbi::StringView& metadata);
bool IsReportedAsSource(const WtfAbi::StringView& name);

}  // namespace NKWebKit::ContentPolicy
