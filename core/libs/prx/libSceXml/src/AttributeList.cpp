#include "prx/libSceXml/src/AttributeList.hpp"

#include "prx/libc/include/General.hpp"

#include <cerrno>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>

namespace XmlDom {

XmlString ReadGuestStringDescriptor(const XmlString* guest, const char* function);
bool AppendGuestBuffer(std::string& destination, XmlString source);

namespace {

constexpr std::size_t BlockSize = 72;
constexpr const char* AddAttributeFunction = "_ZN3sce3Xml13AttributeList12addAttributeEPKNS0_6StringES4_";
constexpr const char* GetAttributeFunction = "_ZNK3sce3Xml13AttributeList12getAttributeEPKNS0_6StringE";
constexpr const char* SetNameFunction = "_ZN3sce3Xml4Attr7setNameEPKNS0_6StringE";
constexpr const char* SetValueFunction = "_ZN3sce3Xml4Attr8setValueEPKNS0_6StringE";

void* LoadHandleImpl(const XmlHandle* self, const char* function) {
    XmlHandle local{};
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&local, self, sizeof(local));
    errno = savedErrno;
    if (!copied) throw std::logic_error(std::string(function) + ": reading an unreadable object");
    return local.impl;
}

void StoreHandleImpl(XmlHandle* self, void* impl, const char* function) {
    const XmlHandle local{impl};
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(self, &local, sizeof(local));
    errno = savedErrno;
    if (!copied) throw std::logic_error(std::string(function) + ": writing to an unwritable object");
}

AttributeContainer* StateOf(void* impl, const char* function) {
    AttributeContainer* state = nullptr;
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&state, impl, sizeof(state));
    errno = savedErrno;
    if (!copied) throw std::logic_error(std::string(function) + ": reading an unreadable container block");
    return state;
}

void RequireHandle(const XmlHandle* self, const char* function) {
    if (self == nullptr) throw std::invalid_argument(std::string(function) + ": null object");
}

void WriteGuestString(XmlString* result, const char* buffer, std::size_t size, const char* function) {
    const XmlString local{buffer, size};
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(result, &local, sizeof(local));
    errno = savedErrno;
    if (!copied) throw std::logic_error(std::string(function) + ": writing to an unwritable result");
}

void SetString(XmlString* result, const std::string& text, const char* function) {
    WriteGuestString(result, text.empty() ? nullptr : text.c_str(), text.size(), function);
}

void SetEmpty(XmlString* result, const char* function) {
    WriteGuestString(result, nullptr, 0, function);
}

std::string ReadGuest(const XmlString* string, const char* function) {
    const XmlString local = ReadGuestStringDescriptor(string, function);
    if (local.size == 0) return {};
    if (local.buffer == nullptr) throw std::invalid_argument(std::string(function) + ": a null string buffer with a non-zero size");
    std::string text;
    if (!AppendGuestBuffer(text, local)) GuestFault_nid_no_patch(function);
    return text;
}

void Attach(XmlHandle* self, XmlMemAllocator* allocator, void* userData, const char* function) {
    auto state = std::make_unique<AttributeContainer>();
    state->allocator = allocator;
    state->userData = userData;
    state->available = true;
    void* block = allocator->vtable->allocate(allocator, BlockSize, userData);
    if (block == nullptr) throw std::logic_error("sce::Xml: an allocation failure while initializing an attribute container was not measured");
    AttributeContainer* owned = state.release();
    const int savedErrno = errno;
    const bool wroteBlock = GuestCopyOut_nid_no_patch(block, &owned, sizeof(owned));
    errno = savedErrno;
    if (!wroteBlock) {
        delete owned;
        throw std::logic_error(std::string(function) + ": writing to an unwritable container block");
    }
    StoreHandleImpl(self, block, function);
}

}

int ContainerInitialize(XmlHandle* self, const XmlHandle* initializer) {
    RequireHandle(self, "sce::Xml: initialize");
    if (LoadHandleImpl(self, "sce::Xml: initialize") != nullptr) return AlreadyInitialized;
    if (initializer == nullptr) return NotInitialized;
    void* initImpl = LoadHandleImpl(initializer, "sce::Xml: initialize");
    if (initImpl == nullptr) return NotInitialized;
    XmlInitParameter parameter{};
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&parameter, initImpl, sizeof(parameter));
    errno = savedErrno;
    if (!copied) throw std::logic_error("sce::Xml: initialize reading an unreadable initializer");
    if (parameter.allocator == nullptr) throw std::invalid_argument("sce::Xml: initialize with a null allocator");
    Attach(self, parameter.allocator, parameter.userData, "sce::Xml: initialize");
    return 0;
}

void ContainerDestroy(XmlHandle* self) {
    RequireHandle(self, "sce::Xml: destructor");
    void* impl = LoadHandleImpl(self, "sce::Xml: destructor");
    if (impl == nullptr) return;
    AttributeContainer* state = StateOf(impl, "sce::Xml: destructor");
    state->allocator->vtable->deallocate(state->allocator, impl, state->userData);
    delete state;
    StoreHandleImpl(self, nullptr, "sce::Xml: destructor");
}

int ContainerTerminate(XmlHandle* self) {
    RequireHandle(self, "sce::Xml: terminate");
    if (LoadHandleImpl(self, "sce::Xml: terminate") == nullptr) return NotInitialized;
    ContainerDestroy(self);
    return 0;
}

void ContainerCopy(XmlHandle* self, const XmlHandle* other) {
    RequireHandle(self, "sce::Xml: copy constructor");
    RequireHandle(other, "sce::Xml: copy constructor");
    StoreHandleImpl(self, nullptr, "sce::Xml: copy constructor");
    void* otherImpl = LoadHandleImpl(other, "sce::Xml: copy constructor");
    if (otherImpl == nullptr) return;
    const AttributeContainer* source = StateOf(otherImpl, "sce::Xml: copy constructor");
    Attach(self, source->allocator, source->userData, "sce::Xml: copy constructor");
    AttributeContainer* copy = StateOf(LoadHandleImpl(self, "sce::Xml: copy constructor"), "sce::Xml: copy constructor");
    copy->attributes = source->attributes;
    copy->name = source->name;
    copy->value = source->value;
}

XmlHandle* ContainerAssign(XmlHandle* self, const XmlHandle* other) {
    RequireHandle(self, "sce::Xml: operator=");
    RequireHandle(other, "sce::Xml: operator=");
    if (self == other) return self;
    void* selfImpl = LoadHandleImpl(self, "sce::Xml: operator=");
    void* otherImpl = LoadHandleImpl(other, "sce::Xml: operator=");
    if (otherImpl == nullptr) {
        if (selfImpl != nullptr) throw std::logic_error("sce::Xml: assigning an empty attribute container over a live one was not measured");
        return self;
    }
    const AttributeContainer* source = StateOf(otherImpl, "sce::Xml: operator=");
    if (selfImpl == nullptr) {
        Attach(self, source->allocator, source->userData, "sce::Xml: operator=");
        selfImpl = LoadHandleImpl(self, "sce::Xml: operator=");
    }
    AttributeContainer* target = StateOf(selfImpl, "sce::Xml: operator=");
    target->attributes = source->attributes;
    target->name = source->name;
    target->value = source->value;
    return self;
}

bool ContainerIsAvailable(const XmlHandle* self) {
    RequireHandle(self, "sce::Xml: isAvailable");
    return LoadHandleImpl(self, "sce::Xml: isAvailable") != nullptr;
}

int ContainerAddAttribute(XmlHandle* self, const XmlString* name, const XmlString* value) {
    RequireHandle(self, "sce::Xml: addAttribute");
    void* impl = LoadHandleImpl(self, "sce::Xml: addAttribute");
    if (impl == nullptr) throw std::logic_error("sce::Xml: addAttribute on a container that was not initialized was not measured");
    if (name == nullptr || value == nullptr) throw std::invalid_argument("sce::Xml: addAttribute with a null string");
    AttributeContainer* state = StateOf(impl, "sce::Xml: addAttribute");
    state->attributes.push_back(Attribute{ReadGuest(name, AddAttributeFunction), ReadGuest(value, AddAttributeFunction)});
    return 0;
}

int ContainerClear(XmlHandle* self) {
    RequireHandle(self, "sce::Xml: clear");
    void* impl = LoadHandleImpl(self, "sce::Xml: clear");
    if (impl == nullptr) throw std::logic_error("sce::Xml: clear on a container that was not initialized was not measured");
    AttributeContainer* state = StateOf(impl, "sce::Xml: clear");
    state->attributes.clear();
    return 0;
}

int ContainerGetLength(const XmlHandle* self) {
    RequireHandle(self, "sce::Xml: getLength");
    void* impl = LoadHandleImpl(self, "sce::Xml: getLength");
    if (impl == nullptr) return 0;
    return static_cast<int>(StateOf(impl, "sce::Xml: getLength")->attributes.size());
}

XmlString* ContainerGetAttributeByName(XmlString* result, const XmlHandle* self, const XmlString* name) {
    RequireHandle(self, "sce::Xml: getAttribute");
    if (result == nullptr) throw std::invalid_argument("sce::Xml: getAttribute with a null result");
    void* impl = LoadHandleImpl(self, "sce::Xml: getAttribute");
    if (impl == nullptr || name == nullptr) {
        SetEmpty(result, "sce::Xml: getAttribute");
        return result;
    }
    const std::string wanted = ReadGuest(name, GetAttributeFunction);
    for (const Attribute& attribute : StateOf(impl, "sce::Xml: getAttribute")->attributes) {
        if (attribute.name == wanted) {
            SetString(result, attribute.value, "sce::Xml: getAttribute");
            return result;
        }
    }
    SetEmpty(result, "sce::Xml: getAttribute");
    return result;
}

XmlString* ContainerGetAttributeByIndex(XmlString* result, const XmlHandle* self, std::uint32_t index) {
    RequireHandle(self, "sce::Xml: getAttribute");
    if (result == nullptr) throw std::invalid_argument("sce::Xml: getAttribute with a null result");
    void* impl = LoadHandleImpl(self, "sce::Xml: getAttribute");
    if (impl == nullptr) {
        SetEmpty(result, "sce::Xml: getAttribute");
        return result;
    }
    const AttributeContainer* state = StateOf(impl, "sce::Xml: getAttribute");
    if (index >= state->attributes.size()) {
        SetEmpty(result, "sce::Xml: getAttribute");
        return result;
    }
    SetString(result, state->attributes[index].value, "sce::Xml: getAttribute");
    return result;
}

int ContainerSetName(XmlHandle* self, const XmlString* name) {
    RequireHandle(self, "sce::Xml: setName");
    void* impl = LoadHandleImpl(self, "sce::Xml: setName");
    if (impl == nullptr) throw std::logic_error("sce::Xml: setName on an object that was not initialized was not measured");
    if (name == nullptr) throw std::invalid_argument("sce::Xml: setName with a null string");
    StateOf(impl, "sce::Xml: setName")->name = ReadGuest(name, SetNameFunction);
    return 0;
}

int ContainerSetValue(XmlHandle* self, const XmlString* value) {
    RequireHandle(self, "sce::Xml: setValue");
    void* impl = LoadHandleImpl(self, "sce::Xml: setValue");
    if (impl == nullptr) throw std::logic_error("sce::Xml: setValue on an object that was not initialized was not measured");
    if (value == nullptr) throw std::invalid_argument("sce::Xml: setValue with a null string");
    StateOf(impl, "sce::Xml: setValue")->value = ReadGuest(value, SetValueFunction);
    return 0;
}

XmlString* ContainerGetName(XmlString* result, const XmlHandle* self) {
    RequireHandle(self, "sce::Xml: getName");
    if (result == nullptr) throw std::invalid_argument("sce::Xml: getName with a null result");
    void* impl = LoadHandleImpl(self, "sce::Xml: getName");
    if (impl == nullptr) {
        SetEmpty(result, "sce::Xml: getName");
        return result;
    }
    SetString(result, StateOf(impl, "sce::Xml: getName")->name, "sce::Xml: getName");
    return result;
}

XmlString* ContainerGetValue(XmlString* result, const XmlHandle* self) {
    RequireHandle(self, "sce::Xml: getValue");
    if (result == nullptr) throw std::invalid_argument("sce::Xml: getValue with a null result");
    void* impl = LoadHandleImpl(self, "sce::Xml: getValue");
    if (impl == nullptr) {
        SetEmpty(result, "sce::Xml: getValue");
        return result;
    }
    SetString(result, StateOf(impl, "sce::Xml: getValue")->value, "sce::Xml: getValue");
    return result;
}

const std::vector<Attribute>* ContainerAttributes(const XmlHandle* self) {
    if (self == nullptr) return nullptr;
    void* impl = LoadHandleImpl(self, "sce::Xml: attributes");
    if (impl == nullptr) return nullptr;
    return &StateOf(impl, "sce::Xml: attributes")->attributes;
}

}
