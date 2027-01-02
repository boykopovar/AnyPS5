// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/scripts/codegen/generate_cpp_backend_dispatcher_implementation.py
/*
 * Copyright (c) 2014-2018 Apple Inc. All rights reserved.
 * Copyright (c) 2014 University of Washington. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/src/InspectorProtocol.hpp"

#include "prx/libSceNKWebKit/include/InspectorBackendDispatcherExports.hpp"
#include "prx/libSceNKWebKit/include/JsonExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/WtfJsonAccess.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <utility>

namespace NKWebKit::InspectorAbi {

namespace {

using JsonAbi::MakeString;
using JsonAbi::Object;
using JsonAbi::Ref;
using JsonAbi::RefPtr;
using JsonAbi::Value;
using JsonAbi::ValueType;
using WtfAbi::String;
using WtfAbi::StringImpl;

struct OptionalBoolean {
    bool value;
    bool hasValue;
};

struct OptionalInteger {
    int value;
    bool hasValue;
};

struct OptionalNumber {
    double value;
    bool hasValue;
};

static_assert(sizeof(OptionalBoolean) == 2);
static_assert(sizeof(OptionalInteger) == 8);
static_assert(offsetof(OptionalInteger, hasValue) == 4);
static_assert(sizeof(OptionalNumber) == 16);
static_assert(offsetof(OptionalNumber, hasValue) == 8);

using ArgumentWords = std::array<std::uint64_t, MaximumParameterCount + 3>;

std::uint64_t WordOf(const void* pointer) {
    return reinterpret_cast<std::uintptr_t>(pointer);
}

void Invoke(void* agent, std::size_t slot, const ArgumentWords& w) {
    using Word = std::uint64_t;
    using Function = void (APS5_VABI*)(Word, Word, Word, Word, Word, Word, Word, Word, Word, Word, Word, Word);
    void* const* vtable = *static_cast<void* const* const*>(agent);
    reinterpret_cast<Function>(vtable[slot])(w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], w[8], w[9], w[10], w[11]);
}

void Report(BackendDispatcher& dispatcher, ProtocolErrorCode code, const String& message) {
    _ZN9Inspector17BackendDispatcher19reportProtocolErrorENS0_15CommonErrorCodeERKN3WTF6StringE(&dispatcher, code, message);
}

bool EqualsLiteral(const StringImpl* string, std::string_view literal) {
    const WtfAbi::StringView view = WtfAbi::ViewOf(string);
    if (view.length != literal.size()) return false;
    for (unsigned i = 0; i < view.length; ++i) {
        if (WtfAbi::CodeUnitAt(view, i) != static_cast<unsigned char>(literal[i])) return false;
    }
    return true;
}

const char* TypeName(FieldType type) {
    switch (type) {
    case FieldType::Boolean:
        return "Boolean";
    case FieldType::Integer:
        return "Integer";
    case FieldType::Number:
        return "Number";
    case FieldType::String:
    case FieldType::Enum:
        return "String";
    case FieldType::Object:
        return "Object";
    case FieldType::Array:
        return "Array";
    default:
        return "Value";
    }
}

class Argument {
public:
    Argument() = default;
    Argument(const Argument&) = delete;
    Argument& operator=(const Argument&) = delete;
    ~Argument() { JsonAbi::Deref(json); }

    void Read(BackendDispatcher& dispatcher, const Object* parameters, const Field& field) {
        const char* const type = TypeName(field.type);
        if (!parameters) {
            if (!field.isOptional) Report(dispatcher, ProtocolErrorCode::InvalidParams, MakeString({"'params' object must contain required parameter '", field.name, "' with type '", type, "'."}));
            return;
        }
        const RefPtr<Value> value = JsonAbi::GetValue(*parameters, MakeString({field.name}));
        if (!value) {
            if (!field.isOptional) Report(dispatcher, ProtocolErrorCode::InvalidParams, MakeString({"Parameter '", field.name, "' with type '", type, "' was not found."}));
            return;
        }
        if (!convert(*value, field.type)) Report(dispatcher, ProtocolErrorCode::InvalidParams, MakeString({"Parameter '", field.name, "' has wrong type. It must be '", type, "'."}));
    }

    bool ResolveEnum(BackendDispatcher& dispatcher, const Field& field) {
        const auto match = std::find_if(field.values.begin(), field.values.end(), [this](const EnumValue& value) { return string.impl && EqualsLiteral(string.impl, value.name); });
        if (match != field.values.end()) {
            integer = {match->number, true};
            return true;
        }
        if (field.isOptional) return true;
        Report(dispatcher, ProtocolErrorCode::ServerError, MakeString({"Unknown ", field.name, ": ", string}));
        return false;
    }

    std::uint64_t Word(const Field& field) const {
        switch (field.type) {
        case FieldType::Boolean:
            return field.isOptional ? WordOf(&boolean) : std::uint64_t{boolean.value};
        case FieldType::Integer:
        case FieldType::Enum:
            return field.isOptional ? WordOf(&integer) : static_cast<std::uint64_t>(std::int64_t{integer.value});
        case FieldType::String:
            return WordOf(&string);
        default:
            return WordOf(&json);
        }
    }

private:
    OptionalBoolean boolean{};
    OptionalInteger integer{};
    String string;
    Value* json{nullptr};

    bool convert(Value& value, FieldType type) {
        switch (type) {
        case FieldType::Boolean:
            boolean = {value.valueType == ValueType::Boolean && value.data.boolean, value.valueType == ValueType::Boolean};
            return boolean.hasValue;
        case FieldType::Integer:
            integer.hasValue = _ZNK3WTF8JSONImpl5Value9asIntegerERi(&value, integer.value);
            return integer.hasValue;
        case FieldType::String:
        case FieldType::Enum:
            if (value.valueType != ValueType::String || !value.data.string) return false;
            value.data.string->refCount += 2;
            string = String(value.data.string);
            return true;
        case FieldType::Object:
            json = value.vptr->asObject(&value).Leak();
            return json != nullptr;
        case FieldType::Array:
            json = value.vptr->asArray(&value).Leak();
            return json != nullptr;
        case FieldType::Value:
            json = RefPtr<Value>::Share(&value).Leak();
            return true;
        default:
            throw std::logic_error("Inspector protocol parameter type");
        }
    }
};

struct FieldLayout {
    std::size_t size;
    std::size_t alignment;
};

FieldLayout LayoutOf(const Field& field) {
    switch (field.type) {
    case FieldType::Boolean:
        return {field.isOptional ? sizeof(OptionalBoolean) : sizeof(bool), alignof(bool)};
    case FieldType::Integer:
    case FieldType::Enum:
        return {field.isOptional ? sizeof(OptionalInteger) : sizeof(int), alignof(int)};
    case FieldType::Number:
        return {field.isOptional ? sizeof(OptionalNumber) : sizeof(double), alignof(double)};
    default:
        return {sizeof(void*), alignof(void*)};
    }
}

std::size_t RoundUp(std::size_t value, std::size_t alignment) {
    return (value + alignment - 1) / alignment * alignment;
}

template<typename T>
T Load(const unsigned char* storage) {
    T value;
    std::memcpy(&value, storage, sizeof(value));
    return value;
}

template<typename TOptional, typename TValue>
std::optional<TValue> LoadScalar(const unsigned char* storage, bool isOptional) {
    if (!isOptional) return Load<TValue>(storage);
    const TOptional optional = Load<TOptional>(storage);
    if (!optional.hasValue) return std::nullopt;
    return optional.value;
}

RefPtr<Value> Adopt(Ref<Value>&& value) {
    return RefPtr<Value>::Adopt(value.Leak());
}

RefPtr<Value> TakeEnum(int number, const Field& field) {
    const auto match = std::find_if(field.values.begin(), field.values.end(), [number](const EnumValue& value) { return value.number == number; });
    if (match == field.values.end()) throw std::invalid_argument("Inspector protocol enum value");
    return Adopt(_ZN3WTF8JSONImpl5Value6createERKNS_6StringE(MakeString({match->name})));
}

RefPtr<Value> TakeResult(const unsigned char* storage, const Field& field) {
    switch (field.type) {
    case FieldType::Boolean: {
        const auto value = LoadScalar<OptionalBoolean, bool>(storage, field.isOptional);
        return value ? Adopt(_ZN3WTF8JSONImpl5Value6createEb(*value)) : RefPtr<Value>();
    }
    case FieldType::Integer: {
        const auto value = LoadScalar<OptionalInteger, int>(storage, field.isOptional);
        return value ? Adopt(_ZN3WTF8JSONImpl5Value6createEi(*value)) : RefPtr<Value>();
    }
    case FieldType::Number: {
        const auto value = LoadScalar<OptionalNumber, double>(storage, field.isOptional);
        return value ? Adopt(_ZN3WTF8JSONImpl5Value6createEd(*value)) : RefPtr<Value>();
    }
    case FieldType::Enum: {
        const auto value = LoadScalar<OptionalInteger, int>(storage, field.isOptional);
        return value ? TakeEnum(*value, field) : RefPtr<Value>();
    }
    case FieldType::String: {
        const String value(Load<StringImpl*>(storage));
        return value.impl || !field.isOptional ? Adopt(_ZN3WTF8JSONImpl5Value6createERKNS_6StringE(value)) : RefPtr<Value>();
    }
    default: {
        RefPtr<Value> value = RefPtr<Value>::Adopt(Load<Value*>(storage));
        if (!value && !field.isOptional) throw std::invalid_argument("null Inspector protocol result");
        return value;
    }
    }
}

struct ExpectedResult {
    alignas(OptionalNumber) unsigned char storage[(MaximumResultCount + 1) * sizeof(OptionalNumber)]{};
};

void SendResult(BackendDispatcher& dispatcher, std::int64_t requestId, const Command& command, const ExpectedResult& result) {
    std::array<std::size_t, MaximumResultCount> offsets{};
    std::size_t end = 0;
    std::size_t count = 0;
    for (; count < MaximumResultCount && command.results[count].name; ++count) {
        const FieldLayout layout = LayoutOf(command.results[count]);
        offsets[count] = RoundUp(end, layout.alignment);
        end = offsets[count] + layout.size;
    }
    const std::size_t hasValueOffset = std::max(RoundUp(end, alignof(void*)), sizeof(String));
    if (!result.storage[hasValueOffset]) {
        const String error(Load<StringImpl*>(result.storage));
        return Report(dispatcher, ProtocolErrorCode::ServerError, error);
    }
    Ref<Object> response = _ZN3WTF8JSONImpl6Object6createEv();
    for (std::size_t i = 0; i < count; ++i) {
        RefPtr<Value> value = TakeResult(result.storage + offsets[i], command.results[i]);
        if (value) JsonAbi::SetValue(*response, MakeString({command.results[i].name}), Ref<Value>::Adopt(value.Leak()));
    }
    SendResponse(dispatcher, requestId, std::move(response));
}

struct CallbackRef {
    CallbackBase* ptr;
    CallbackRef(BackendDispatcher& dispatcher, int requestId) : ptr(static_cast<CallbackBase*>(_ZN3WTF10fastMallocEm(sizeof(CallbackBase)))) {
        *ptr = {1, Retain(&dispatcher), requestId, false};
    }
    CallbackRef(const CallbackRef&) = delete;
    CallbackRef& operator=(const CallbackRef&) = delete;
    ~CallbackRef() {
        if (!ptr || --ptr->refCount) return;
        _ZN9Inspector17BackendDispatcher12CallbackBaseD1Ev(ptr);
        _ZN3WTF8fastFreeEPv(ptr);
    }
};

void Release(DomainBackendDispatcher* dispatcher) {
    if (dispatcher && !--dispatcher->refCount) dispatcher->vtable->deletingDestructor(dispatcher);
}

bool IsHandlerKnown(const Domain& domain) {
    const WebKitVersion version = ProgramWebKitVersion();
    return version == WebKitVersion::V613 || (version == WebKitVersion::V616 && !domain.differsInWebKit616);
}

}  // namespace

DomainBackendDispatcherRef::~DomainBackendDispatcherRef() {
    Release(ptr);
}

void DispatchCommand(const Domain& domain, DomainBackendDispatcher& self, std::int64_t requestId, const String& method, Ref<Object>&& message) {
    if (!IsHandlerKnown(domain)) NotImplemented_nid_no_patch("_ZN9Inspector17BackendDispatcher8dispatchERKN3WTF6StringE");
    ++self.refCount;
    const DomainBackendDispatcherRef protect(&self);
    BackendDispatcher& dispatcher = *self.backendDispatcher;
    const RefPtr<Value> params = JsonAbi::GetValue(*message, MakeString({"params"}));
    const RefPtr<Object> parameters = params ? params->vptr->asObject(params.Get()) : RefPtr<Object>();

    const auto command = std::find_if(domain.commands.begin(), domain.commands.end(), [&](const Command& candidate) { return EqualsLiteral(method.impl, candidate.name); });
    if (command == domain.commands.end()) return Report(dispatcher, ProtocolErrorCode::MethodNotFound, MakeString({"'", domain.name, ".", method, "' was not found"}));

    std::size_t count = 0;
    while (count < MaximumParameterCount && command->parameters[count].name) ++count;
    std::array<Argument, MaximumParameterCount> arguments;
    for (std::size_t i = 0; i < count; ++i) arguments[i].Read(dispatcher, parameters.Get(), command->parameters[i]);
    if (count && dispatcher.errorCount) return Report(dispatcher, ProtocolErrorCode::InvalidParams, MakeString({"Some arguments of method '", domain.name, ".", command->name, "' can't be processed"}));
    for (std::size_t i = 0; i < count; ++i) {
        if (command->parameters[i].type == FieldType::Enum && !arguments[i].ResolveEnum(dispatcher, command->parameters[i])) return;
    }

    if (!self.agent) throw std::invalid_argument("null Inspector backend dispatcher handler");
    ArgumentWords words{};
    std::size_t next = 0;
    ExpectedResult result;
    if (!command->isAsync) words[next++] = WordOf(&result);
    words[next++] = WordOf(self.agent);
    for (std::size_t i = 0; i < count; ++i) words[next++] = arguments[i].Word(command->parameters[i]);
    const auto slot = static_cast<std::size_t>(command - domain.commands.begin());
    if (command->isAsync) {
        CallbackRef callback(dispatcher, static_cast<int>(requestId));
        words[next] = WordOf(&callback);
        return Invoke(self.agent, slot, words);
    }
    Invoke(self.agent, slot, words);
    SendResult(dispatcher, requestId, *command, result);
}

}  // namespace NKWebKit::InspectorAbi
