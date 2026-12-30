#pragma once

#include "prx/libSceNKWebKit/src/InspectorFrontendRouterAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfJsonTypes.hpp"
#include "prx/libc/include/General.hpp"

#include <array>
#include <cstddef>
#include <initializer_list>
#include <string_view>

namespace NKWebKit::InspectorAbi {

enum class CustomElementState : int {
    Builtin = 98,
    Custom,
    Waiting,
    Failed
};

enum class RecordingInitiator : int {
    Frontend = 193,
    Console,
    AutoCapture
};

struct FrontendDispatcher {
    FrontendRouter* router;
};

struct EventField {
    std::string_view name;
    JsonAbi::RefPtr<JsonAbi::Value> value;
    EventField(std::string_view fieldName, bool boolean);
    EventField(std::string_view fieldName, int integer);
    EventField(std::string_view fieldName, double number);
    EventField(std::string_view fieldName, std::string_view text);
    EventField(std::string_view fieldName, const WtfAbi::String& text);
    EventField(std::string_view fieldName, JsonAbi::RefPtr<JsonAbi::Value>&& optionalValue);
};

JsonAbi::RefPtr<JsonAbi::Object> MakeObject(std::initializer_list<EventField> fields);
void SendEvent(const FrontendDispatcher* dispatcher, std::string_view method, std::initializer_list<EventField> fields = {});

template<typename TEnum, std::size_t TCount>
std::string_view EnumName(const char* function, const std::array<std::string_view, TCount>& names, const std::array<int, 3>& starts, TEnum value) {
    for (const int first : starts) {
        const std::size_t index = static_cast<std::size_t>(value) - static_cast<std::size_t>(first);
        if (index < names.size()) return names[index];
    }
    NotImplemented_nid_no_patch(function);
}

static_assert(sizeof(FrontendDispatcher) == 8);
static_assert(offsetof(FrontendDispatcher, router) == 0);

}  // namespace NKWebKit::InspectorAbi
