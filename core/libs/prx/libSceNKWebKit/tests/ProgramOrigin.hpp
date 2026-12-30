#pragma once

#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/SecurityOriginView.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <optional>
#include <type_traits>

struct ProgramOrigin {
    using OpaqueOriginIdentifier = NKWebKit::WebCoreAbi::OpaqueOriginIdentifier;
    using SecurityOrigin = NKWebKit::WebCoreAbi::SecurityOrigin;
    using SecurityOriginTuple = NKWebKit::WebCoreAbi::SecurityOriginTuple;
    using String = NKWebKit::WtfAbi::String;

    alignas(SecurityOrigin) std::array<std::byte, sizeof(SecurityOrigin)> bytes;

    ProgramOrigin(const String& protocol, const String& host, std::optional<std::uint16_t> port = std::nullopt) {
        constexpr std::uint16_t unsetPort = 0xabab;
        const auto fill = [&](auto& tuple) {
            tuple.protocol = protocol;
            tuple.host = host;
            tuple.port.value = port.value_or(unsetPort);
            tuple.port.hasValue = port.has_value();
        };
        NKWebKit::WebCoreAbi::WithSecurityOriginLayout([&]<typename TOrigin>(std::type_identity<TOrigin>) {
            auto& origin = *new (bytes.data()) TOrigin{};
            if constexpr (std::is_same_v<TOrigin, SecurityOrigin>) {
                origin.data.index = NKWebKit::WebCoreAbi::kSecurityOriginTupleIndex;
                fill(*new (&origin.data.storage.tuple) SecurityOriginTuple{});
            } else {
                fill(origin.data);
            }
            origin.domain = host;
        });
    }
    explicit ProgramOrigin(OpaqueOriginIdentifier identifier) {
        const String empty(NKWebKit::WtfAbi::EmptyStringImpl());
        NKWebKit::WebCoreAbi::WithSecurityOriginLayout([&]<typename TOrigin>(std::type_identity<TOrigin>) {
            auto& origin = *new (bytes.data()) TOrigin{};
            if constexpr (std::is_same_v<TOrigin, SecurityOrigin>) {
                origin.data.storage.opaque = identifier;
                origin.data.index = NKWebKit::WebCoreAbi::kSecurityOriginOpaqueIndex;
            } else {
                origin.data.protocol = empty;
                origin.data.host = empty;
                origin.isUnique = true;
            }
            origin.domain = empty;
        });
    }
    ProgramOrigin(const ProgramOrigin&) = delete;
    ProgramOrigin& operator=(const ProgramOrigin&) = delete;
    ~ProgramOrigin() {
        Edit([]<typename TOrigin>(TOrigin& origin) {
            if constexpr (std::is_same_v<TOrigin, SecurityOrigin>) {
                if (origin.data.index == NKWebKit::WebCoreAbi::kSecurityOriginTupleIndex) std::destroy_at(&origin.data.storage.tuple);
            }
            std::destroy_at(&origin);
        });
    }

    SecurityOrigin* Get() {
        return reinterpret_cast<SecurityOrigin*>(bytes.data());
    }
    const SecurityOrigin* Get() const {
        return reinterpret_cast<const SecurityOrigin*>(bytes.data());
    }
    template<typename TOperation>
    void Edit(TOperation operation) {
        NKWebKit::WebCoreAbi::WithSecurityOriginLayout([&]<typename TOrigin>(std::type_identity<TOrigin>) {
            operation(*reinterpret_cast<TOrigin*>(bytes.data()));
        });
    }
};
