#pragma once

#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace ResourceRequestPrograms {

using NKWebKit::WebCoreAbi::FormData;
using NKWebKit::WebCoreAbi::FormDataElement;
using NKWebKit::WebCoreAbi::LegacyResourceRequestBase;
using NKWebKit::WebCoreAbi::ResourceRequestBase;

template<typename Operation>
void ForEachRequestLayout(Operation operation) {
    ProgramSdkVersion::Set(0x09000000);
    operation.template operator()<ResourceRequestBase>();
    for (const std::uint32_t version : {0x03000000u, 0x05000000u, 0x08000000u, 0u}) {
        ProgramSdkVersion::Set(version);
        operation.template operator()<LegacyResourceRequestBase>();
    }
    ProgramSdkVersion::Set(0x09000000);
}

inline bool IsWebKit610() {
    return NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610;
}

void SetNodeIdentifier(auto& request, std::int32_t value) {
    auto* bytes = reinterpret_cast<std::byte*>(&request.inspectorInitiatorNodeIdentifier);
    std::memcpy(bytes + (IsWebKit610() ? 4 : 0), &value, sizeof(value));
    bytes[IsWebKit610() ? 0 : 4] = std::byte{1};
}

std::optional<std::int32_t> NodeIdentifier(const auto& request) {
    const auto* bytes = reinterpret_cast<const std::byte*>(&request.inspectorInitiatorNodeIdentifier);
    if (bytes[IsWebKit610() ? 0 : 4] == std::byte{0}) return std::nullopt;
    std::int32_t value;
    std::memcpy(&value, bytes + (IsWebKit610() ? 4 : 0), sizeof(value));
    return value;
}

inline void SetModificationTime(FormDataElement& element, bool hasTime, double time) {
    const auto set = [&](auto& file) {
        file.hasExpectedFileModificationTime = hasTime;
        file.expectedFileModificationTime = time;
    };
    if (IsWebKit610()) set(element.storage.legacyFile);
    else set(element.storage.file);
}

inline std::optional<double> ModificationTime(const FormDataElement& element) {
    const auto get = [](const auto& file) { return file.hasExpectedFileModificationTime ? std::optional(file.expectedFileModificationTime) : std::nullopt; };
    return IsWebKit610() ? get(element.storage.legacyFile) : get(element.storage.file);
}

template<typename Request>
Request IsolatedCopy(const Request* source) {
    alignas(Request) std::byte storage[sizeof(Request)];
    if (_ZNK7WebCore19ResourceRequestBase12isolatedCopyEv(storage, source) != storage) throw std::runtime_error("isolatedCopy returned another address");
    auto* copy = reinterpret_cast<Request*>(storage);
    Request result = std::move(*copy);
    std::destroy_at(copy);
    return result;
}

template<typename Request>
FormData* HTTPBody(const Request* request) {
    if constexpr (std::is_same_v<Request, LegacyResourceRequestBase>) return static_cast<FormData*>(_ZNK7WebCore19ResourceRequestBase8httpBodyEv(const_cast<Request*>(request), nullptr));
    FormData* body = nullptr;
    if (_ZNK7WebCore19ResourceRequestBase8httpBodyEv(&body, request) != &body) throw std::runtime_error("httpBody returned another address");
    return body;
}

template<typename Request, bool isBodyUpdated = true>
alignas(Request) inline constexpr std::array<unsigned char, sizeof(Request)> kMarkedRequest = [] {
    std::array<unsigned char, sizeof(Request)> bytes{};
    constexpr unsigned marks = isBodyUpdated ? 0b0101 : 0b0001;
    if constexpr (std::is_same_v<Request, ResourceRequestBase>) bytes[184] = marks;
    else bytes[180] = marks << 1;
    return bytes;
}();

template<typename Request, bool isBodyUpdated = true>
const Request* MarkedRequest() {
    return reinterpret_cast<const Request*>(kMarkedRequest<Request, isBodyUpdated>.data());
}

}  // namespace ResourceRequestPrograms
