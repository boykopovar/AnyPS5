#pragma once

#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/SecurityOriginAbi.hpp"

#include <limits>
#include <optional>
#include <stdexcept>
#include <type_traits>

namespace NKWebKit::WebCoreAbi {

struct SecurityOriginDataView {
    std::optional<OpaqueOriginIdentifier> opaque;
    const WtfAbi::String& protocol;
    const WtfAbi::String& host;
    OptionalPort port;
};

struct SecurityOriginView {
    SecurityOriginDataView data;
    const WtfAbi::String& domain;
    const WtfAbi::String& filePath;
    bool isUnique;
    bool universalAccess;
    bool domainWasSetInDOM;
    bool canLoadLocalResources;
    std::optional<StorageBlockingPolicy> storageBlockingPolicy;
    bool enforcesFilePathSeparation;
    bool needsStorageAccessFromFileURLsQuirk;
    OptionalBool isPotentiallyTrustworthy;
    bool isLocal;
};

template<typename TOperation>
decltype(auto) WithSecurityOriginLayout(TOperation operation) {
    return WithProgramLayout<SecurityOrigin610, SecurityOrigin613, SecurityOrigin>(operation);
}

template<typename TTuple>
SecurityOriginDataView ViewTuple(const TTuple& tuple) {
    const bool hasPort = tuple.port.hasValue;
    return {std::nullopt, tuple.protocol, tuple.host, {hasPort ? tuple.port.value : std::uint16_t{0}, hasPort}};
}

inline SecurityOriginDataView ViewTuple(const SecurityOriginData& data) {
    static const WtfAbi::String empty(WtfAbi::EmptyStringImpl());
    if (data.index == std::numeric_limits<std::uint32_t>::max()) throw std::logic_error("valueless WebCore::SecurityOriginData");
    if (data.index > kSecurityOriginOpaqueIndex) throw std::logic_error("invalid WebCore::SecurityOriginData index");
    if (data.index == kSecurityOriginTupleIndex) return ViewTuple(data.storage.tuple);
    return {data.storage.opaque, empty, empty, {0, false}};
}

inline SecurityOriginDataView ViewSecurityOriginData(const SecurityOriginData& data) {
    return WithSecurityOriginLayout([&]<typename TOrigin>(std::type_identity<TOrigin>) {
        return ViewTuple(reinterpret_cast<const decltype(TOrigin::data)&>(data));
    });
}

bool IsPotentiallyTrustworthy(const WtfAbi::URL& url);

inline SecurityOriginView ViewSecurityOrigin(const SecurityOrigin& object) {
    return WithSecurityOriginLayout([&]<typename TOrigin>(std::type_identity<TOrigin>) -> SecurityOriginView {
        const auto& origin = reinterpret_cast<const TOrigin&>(object);
        const auto data = ViewTuple(origin.data);
        bool isUnique = data.opaque.has_value();
        std::optional<StorageBlockingPolicy> storageBlockingPolicy;
        OptionalBool isPotentiallyTrustworthy;
        if constexpr (!std::is_same_v<TOrigin, SecurityOrigin>) {
            isUnique = origin.isUnique;
            storageBlockingPolicy = static_cast<StorageBlockingPolicy>(origin.storageBlockingPolicy);
        }
        if constexpr (std::is_same_v<TOrigin, SecurityOrigin610>) isPotentiallyTrustworthy = {origin.isPotentiallyTrustworthy, true};
        else isPotentiallyTrustworthy = origin.isPotentiallyTrustworthy;
        return {
            data, origin.domain, origin.filePath, isUnique, origin.universalAccess, origin.domainWasSetInDOM, origin.canLoadLocalResources,
            storageBlockingPolicy, origin.enforcesFilePathSeparation, origin.needsStorageAccessFromFileURLsQuirk, isPotentiallyTrustworthy, origin.isLocal,
        };
    });
}

}  // namespace NKWebKit::WebCoreAbi
