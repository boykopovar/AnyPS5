#pragma once

#include "prx/libSceNKWebKit/src/InspectorBackendDispatcherAbi.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <utility>

namespace NKWebKit::InspectorAbi {

enum class FieldType : std::uint8_t {
    None,
    Boolean,
    Integer,
    Number,
    String,
    Object,
    Array,
    Value,
    Enum
};

struct EnumValue {
    std::string_view name;
    int number;
};

struct Field {
    const char* name{nullptr};
    std::span<const EnumValue> values{};
    FieldType type{FieldType::None};
    bool isOptional{false};
};

inline constexpr std::size_t MaximumParameterCount = 9;
inline constexpr std::size_t MaximumResultCount = 3;

struct Command {
    std::string_view name;
    Field parameters[MaximumParameterCount]{};
    Field results[MaximumResultCount]{};
    bool isAsync{false};
};

struct Domain {
    std::string_view name;
    std::span<const Command> commands;
    bool differsInWebKit616{false};
};

struct BackendDispatcherHandler {
    const void* const* vtable;
};

struct DomainBackendDispatcher : SupplementalBackendDispatcher {
    void* agent;
};

struct DomainBackendDispatcherRef {
    DomainBackendDispatcher* ptr;
    explicit DomainBackendDispatcherRef(DomainBackendDispatcher* value) : ptr(value) {}
    DomainBackendDispatcherRef(const DomainBackendDispatcherRef&) = delete;
    DomainBackendDispatcherRef& operator=(const DomainBackendDispatcherRef&) = delete;
    ~DomainBackendDispatcherRef();
    DomainBackendDispatcher* Leak() { return std::exchange(ptr, nullptr); }
};

static_assert(sizeof(BackendDispatcherHandler) == 8);
static_assert(sizeof(DomainBackendDispatcher) == 32);
static_assert(sizeof(DomainBackendDispatcherRef) == 8);
static_assert(!std::is_trivially_destructible_v<DomainBackendDispatcherRef>);

void DispatchCommand(const Domain& domain, DomainBackendDispatcher& dispatcher, std::int64_t requestId, const WtfAbi::String& method, JsonAbi::Ref<JsonAbi::Object>&& message);

}  // namespace NKWebKit::InspectorAbi
