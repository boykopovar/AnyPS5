#pragma once

#include "prx/libSceNKWebKit/src/FastAllocated.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstdint>
#include <memory>

namespace NKWebKit::ContentPolicy {

enum class HeaderType : std::uint8_t { Report, Enforce };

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

struct Policy : WtfAbi::FastAllocated {
    WtfAbi::String header;
    HeaderType type{};
    std::uint32_t directives{};

    bool Has(Directive directive) const { return directives & BitOf(directive); }
    void Add(Directive directive) { directives |= BitOf(directive); }

private:
    static std::uint32_t BitOf(Directive directive) { return std::uint32_t{1} << static_cast<unsigned>(directive); }
};

std::unique_ptr<Policy> ReadPolicy(const WtfAbi::StringView& header, HeaderType type, IPolicyHost& host);
void ReadSources(const WtfAbi::String& directiveName, const WtfAbi::StringView& value, IPolicyHost& host);
bool IsReportedAsSource(const WtfAbi::StringView& name);

}  // namespace NKWebKit::ContentPolicy
