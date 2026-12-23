#include "prx/libSceXml/include/InventoryExports.hpp"
#include "prx/libSceXml/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libSceXml/src/AttributeList.hpp"
#include "prx/libSceXml/src/Document.hpp"
#include "prx/libSceXml/src/DocumentBuilder.hpp"
#include "prx/libSceXml/src/NodeList.hpp"
#include "prx/libSceXml/src/SaxParser.hpp"
#include "prx/libSceXml/src/Node.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstddef>
#include "SceTypes.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <cstring>
#include <atomic>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr int XmlErrorNoMemory = static_cast<int>(0x80850001);
constexpr int XmlErrorNotInitialized = static_cast<int>(0x80850002);
constexpr int XmlErrorInvalidParameter = static_cast<int>(0x80850003);
constexpr int XmlAlreadyInitialized = 0x00850003;
constexpr int XmlErrorEngineNoMemory = static_cast<int>(0x80851000);
constexpr std::size_t XmlInitializerImplSize = 0x20;
constexpr std::size_t XmlAllocatorWrapperSize = 0x10;
constexpr std::size_t XmlEngineStateSize = 0xc8;

struct XmlAllocatorWrapper {
    void* reserved;
    XmlMemAllocator* allocator;
};

static_assert(sizeof(XmlAllocatorWrapper) == XmlAllocatorWrapperSize);

std::atomic<XmlHandle*> g_xmlInitializerClaim = nullptr;
XmlAllocatorWrapper* g_xmlAllocatorWrapper = nullptr;
std::atomic<int> g_xmlEngineUsers = 0;
void* g_xmlEngineState = nullptr;
XmlMemAllocator* g_xmlEngineAllocator = nullptr;
void* g_xmlEngineUserData = nullptr;

void* XmlAllocate(XmlMemAllocator* allocator, std::size_t size, void* userData) {
    return allocator->vtable->allocate(allocator, size, userData);
}

void XmlDeallocate(XmlMemAllocator* allocator, void* pointer, void* userData) {
    allocator->vtable->deallocate(allocator, pointer, userData);
}

struct ActiveInitializerGate {
    XmlHandle* claim = nullptr;

    explicit ActiveInitializerGate(XmlHandle* claimed) : claim(claimed) {}

    ~ActiveInitializerGate() {
        if (claim == nullptr) return;
        XmlHandle* expected = claim;
        g_xmlInitializerClaim.compare_exchange_strong(expected, nullptr);
    }

    ActiveInitializerGate(const ActiveInitializerGate&) = delete;
    ActiveInitializerGate& operator=(const ActiveInitializerGate&) = delete;

    void release() noexcept {
        claim = nullptr;
    }
};

int XmlEngineAcquire() {
    if (g_xmlEngineUsers.fetch_add(1) != 0) return 0;
    g_xmlEngineState = XmlAllocate(g_xmlEngineAllocator, XmlEngineStateSize, g_xmlEngineUserData);
    if (g_xmlEngineState == nullptr) return XmlErrorEngineNoMemory;
    std::memset(g_xmlEngineState, 0, XmlEngineStateSize);
    return 0;
}

void XmlEngineRelease() {
    if (g_xmlEngineUsers.fetch_sub(1) != 1) return;
    if (g_xmlEngineState != nullptr) XmlDeallocate(g_xmlEngineAllocator, g_xmlEngineState, g_xmlEngineUserData);
    g_xmlEngineState = nullptr;
}

struct XmlWrapperOwner {
    void* impl;
    XmlAllocatorWrapper* wrapper;
};

std::vector<XmlWrapperOwner> g_xmlWrapperOwners;

bool RegisterWrapperOwner(void* impl, XmlAllocatorWrapper* wrapper) {
    for (XmlWrapperOwner& owner : g_xmlWrapperOwners) {
        if (owner.impl == impl) {
            owner.wrapper = wrapper;
            return true;
        }
    }
    try {
        g_xmlWrapperOwners.push_back({impl, wrapper});
    } catch (const std::bad_alloc&) {
        return false;
    }
    return true;
}

XmlAllocatorWrapper* FindWrapperOwner(void* impl) {
    for (const XmlWrapperOwner& owner : g_xmlWrapperOwners) {
        if (owner.impl == impl) return owner.wrapper;
    }
    return nullptr;
}

void RemoveWrapperOwner(void* impl) {
    for (std::size_t index = 0; index < g_xmlWrapperOwners.size(); ++index) {
        if (g_xmlWrapperOwners[index].impl != impl) continue;
        g_xmlWrapperOwners.erase(g_xmlWrapperOwners.begin() + static_cast<std::ptrdiff_t>(index));
        return;
    }
}

constexpr std::size_t XmlNodeIdFieldsSize = offsetof(XmlNodeId, flag) + sizeof(std::uint8_t);
constexpr std::size_t XmlSerializeParameterFieldsSize = offsetof(XmlSerializeParameter, third) + sizeof(std::uint32_t);

template <typename T>
bool CopyInGuest(T& destination, const T* source, std::size_t bytes = sizeof(T)) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&destination, source, bytes);
    errno = savedErrno;
    return copied;
}

template <typename T>
bool CopyOutGuest(T* destination, const T& source, std::size_t bytes = sizeof(T)) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(destination, &source, bytes);
    errno = savedErrno;
    return copied;
}

void ClearHandle(XmlHandle* self) {
    if (self == nullptr) return;
    const XmlHandle value{nullptr};
    CopyOutGuest(self, value);
}

void SetSimpleData(XmlSimpleData* self, const char* data, std::size_t size) {
    if (self == nullptr) return;
    const XmlSimpleData value{data, size};
    CopyOutGuest(self, value);
}

void SetXmlString(XmlString* self, const char* buffer, std::size_t size) {
    if (self == nullptr) return;
    const XmlString value{buffer, size};
    CopyOutGuest(self, value);
}

void CopyXmlString(XmlString* self, const XmlString* other) {
    if (self == nullptr || other == nullptr) return;
    XmlString local{};
    if (!CopyInGuest(local, other)) return;
    CopyOutGuest(self, local);
}

std::size_t GuestStringLength(const char* buffer) {
    if (buffer == nullptr) return 0;
    constexpr std::size_t PageSize = 4096;
    constexpr std::size_t ChunkSize = 256;
    std::array<char, ChunkSize> chunk{};
    std::size_t length = 0;
    const int savedErrno = errno;
    while (true) {
        const auto address = reinterpret_cast<std::uintptr_t>(buffer) + length;
        const std::size_t pageRemaining = PageSize - (address % PageSize);
        const std::size_t bytes = std::min(pageRemaining, ChunkSize);
        if (!GuestCopyIn_nid_no_patch(chunk.data(), buffer + length, bytes)) {
            errno = savedErrno;
            return 0;
        }
        if (const void* terminator = std::memchr(chunk.data(), '\0', bytes)) {
            errno = savedErrno;
            return length + static_cast<std::size_t>(static_cast<const char*>(terminator) - chunk.data());
        }
        length += bytes;
    }
}

void XmlTerminate(XmlHandle* self) {
    XmlHandle localSelf{};
    if (!CopyInGuest(localSelf, self) || localSelf.impl == nullptr) return;
    ActiveInitializerGate gate(self);
    const auto* impl = static_cast<const XmlInitParameter*>(localSelf.impl);
    try {
        XmlEngineRelease();
        XmlAllocatorWrapper* wrapper = FindWrapperOwner(localSelf.impl);
        if (wrapper != nullptr) {
            RemoveWrapperOwner(localSelf.impl);
            if (g_xmlAllocatorWrapper == wrapper) g_xmlAllocatorWrapper = nullptr;
            XmlDeallocate(impl->allocator, wrapper, impl->userData);
        }
        XmlDeallocate(impl->allocator, localSelf.impl, impl->userData);
    } catch (...) {
        RemoveWrapperOwner(localSelf.impl);
        g_xmlAllocatorWrapper = nullptr;
        ClearHandle(self);
        throw;
    }
    localSelf.impl = nullptr;
    CopyOutGuest(self, localSelf);
}

void APS5_VABI XmlMemAllocatorDestroy_nid_no_patch(XmlMemAllocator*) {
}

void APS5_VABI XmlMemAllocatorDelete_nid_no_patch(XmlMemAllocator*) {
    throw std::logic_error("sce::Xml::MemAllocator: deleting destructor of the abstract base");
}

void* APS5_VABI XmlMemAllocatorPureAllocate_nid_no_patch(XmlMemAllocator*, std::size_t, void*) {
    __cxa_pure_virtual_nid_postfix();
}

void APS5_VABI XmlMemAllocatorPureDeallocate_nid_no_patch(XmlMemAllocator*, void*, void*) {
    __cxa_pure_virtual_nid_postfix();
}

const XmlMemAllocatorVtable g_xmlMemAllocatorVtable{XmlMemAllocatorDestroy_nid_no_patch, XmlMemAllocatorDelete_nid_no_patch, XmlMemAllocatorPureAllocate_nid_no_patch, XmlMemAllocatorPureDeallocate_nid_no_patch};

void SetNodeId(XmlNodeId* self, void* first, void* second, std::uint8_t flag) {
    if (self == nullptr) return;
    const XmlNodeId value{first, second, flag};
    CopyOutGuest(self, value, XmlNodeIdFieldsSize);
}

bool NodeIdIsNull(const XmlNodeId* self) {
    if (self == nullptr) return true;
    XmlNodeId local{};
    if (!CopyInGuest(local, self, XmlNodeIdFieldsSize)) return true;
    return local.first == nullptr && local.second == nullptr && local.flag == 0;
}

void CopyNode(XmlNode* self, const XmlNode* other) {
    if (self == nullptr || other == nullptr) return;
    XmlNode local{};
    if (!CopyInGuest(local, other)) return;
    CopyOutGuest(self, local, XmlNodeIdFieldsSize);
    const auto* srcTail = reinterpret_cast<const std::uint8_t*>(&local) + offsetof(XmlNode, document);
    auto* dstTail = reinterpret_cast<std::uint8_t*>(self) + offsetof(XmlNode, document);
    const int savedErrno = errno;
    GuestCopyOut_nid_no_patch(dstTail, srcTail, sizeof(XmlNode) - offsetof(XmlNode, document));
    errno = savedErrno;
}

}

extern "C" {

void APS5_VABI _ZN3sce3Xml10SimpleDataC1EPKcm(XmlSimpleData* self, const char* data, std::size_t size) {
    SetSimpleData(self, data, size);
}

void APS5_VABI _ZN3sce3Xml10SimpleDataC1Ev(XmlSimpleData* self) {
    SetSimpleData(self, nullptr, 0);
}

void APS5_VABI _ZN3sce3Xml10SimpleDataC2EPKcm(XmlSimpleData* self, const char* data, std::size_t size) {
    SetSimpleData(self, data, size);
}

void APS5_VABI _ZN3sce3Xml10SimpleDataC2Ev(XmlSimpleData* self) {
    SetSimpleData(self, nullptr, 0);
}

int APS5_VABI _ZN3sce3Xml11Initializer10initializeEPKNS0_13InitParameterE(XmlHandle* self, const XmlInitParameter* parameter) {
    if (self == nullptr) throw std::invalid_argument("sce::Xml::Initializer::initialize: null object");
    XmlHandle localSelf{};
    if (!CopyInGuest(localSelf, self)) return XmlErrorInvalidParameter;
    if (localSelf.impl != nullptr) return XmlAlreadyInitialized;
    if (parameter == nullptr) return XmlErrorInvalidParameter;
    XmlHandle* expected = nullptr;
    if (!g_xmlInitializerClaim.compare_exchange_strong(expected, self)) return XmlAlreadyInitialized;
    ActiveInitializerGate gate(self);
    XmlInitParameter localParam{};
    if (!CopyInGuest(localParam, parameter)) return XmlErrorInvalidParameter;
    if (localParam.allocator == nullptr) throw std::invalid_argument("sce::Xml::Initializer::initialize: null allocator");
    void* impl = XmlAllocate(localParam.allocator, XmlInitializerImplSize, localParam.userData);
    if (impl == nullptr) return XmlErrorNoMemory;
    RemoveWrapperOwner(impl);
    std::memcpy(impl, &localParam, XmlInitializerImplSize);
    localSelf.impl = impl;
    if (!CopyOutGuest(self, localSelf)) {
        XmlDeallocate(localParam.allocator, impl, localParam.userData);
        return XmlErrorInvalidParameter;
    }
    auto* wrapper = static_cast<XmlAllocatorWrapper*>(XmlAllocate(localParam.allocator, XmlAllocatorWrapperSize, localParam.userData));
    if (wrapper == nullptr) {
        gate.release();
        XmlTerminate(self);
        return XmlErrorNoMemory;
    }
    *wrapper = {impl, localParam.allocator};
    if (!RegisterWrapperOwner(impl, wrapper)) {
        XmlDeallocate(localParam.allocator, wrapper, localParam.userData);
        XmlTerminate(self);
        return XmlErrorNoMemory;
    }
    g_xmlAllocatorWrapper = wrapper;
    g_xmlEngineAllocator = localParam.allocator;
    g_xmlEngineUserData = localParam.userData;
    const int result = XmlEngineAcquire();
    if (result < 0) return result;
    gate.release();
    return result;
}

int APS5_VABI _ZN3sce3Xml11Initializer9terminateEv(XmlHandle* self) {
    if (self == nullptr) throw std::invalid_argument("sce::Xml::Initializer::terminate: null object");
    XmlHandle localSelf{};
    if (!CopyInGuest(localSelf, self) || localSelf.impl == nullptr) return XmlErrorNotInitialized;
    XmlTerminate(self);
    return 0;
}

void APS5_VABI _ZN3sce3Xml11InitializerC1Ev(XmlHandle* self) {
    ClearHandle(self);
}

void APS5_VABI _ZN3sce3Xml11InitializerC2Ev(XmlHandle* self) {
    ClearHandle(self);
}

void APS5_VABI _ZN3sce3Xml11InitializerD1Ev(XmlHandle* self) {
    if (self == nullptr) throw std::invalid_argument("sce::Xml::Initializer::~Initializer: null object");
    XmlHandle localSelf{};
    if (!CopyInGuest(localSelf, self) || localSelf.impl == nullptr) return;
    XmlTerminate(self);
}

void APS5_VABI _ZN3sce3Xml11InitializerD2Ev(XmlHandle* self) {
    _ZN3sce3Xml11InitializerD1Ev(self);
}

void APS5_VABI _ZN3sce3Xml12MemAllocatorC2Ev(XmlMemAllocator* self) {
    if (self == nullptr) throw std::invalid_argument("sce::Xml::MemAllocator::MemAllocator: null object");
    const XmlMemAllocator value{&g_xmlMemAllocatorVtable};
    CopyOutGuest(self, value);
}

void APS5_VABI _ZN3sce3Xml12MemAllocatorD0Ev(XmlMemAllocator*) {
    throw std::logic_error("sce::Xml::MemAllocator: deleting destructor of the abstract base");
}

void APS5_VABI _ZN3sce3Xml12MemAllocatorD1Ev(void*) {
}

void APS5_VABI _ZN3sce3Xml12MemAllocatorD2Ev(void*) {
}

int APS5_VABI _ZN3sce3Xml13AttributeList10initializeEPKNS0_11InitializerE(XmlHandle* self, const XmlHandle* initializer) {
    return XmlDom::ContainerInitialize(self, initializer);
}

int APS5_VABI _ZN3sce3Xml13AttributeList12addAttributeEPKNS0_6StringES4_(XmlHandle* self, const XmlString* name, const XmlString* value) {
    return XmlDom::ContainerAddAttribute(self, name, value);
}

int APS5_VABI _ZN3sce3Xml13AttributeList5clearEv(XmlHandle* self) {
    return XmlDom::ContainerClear(self);
}

int APS5_VABI _ZN3sce3Xml13AttributeList9terminateEv(XmlHandle* self) {
    return XmlDom::ContainerTerminate(self);
}

void APS5_VABI _ZN3sce3Xml13AttributeListC1ERKS1_(XmlHandle* self, const XmlHandle* other) {
    XmlDom::ContainerCopy(self, other);
}

void APS5_VABI _ZN3sce3Xml13AttributeListC1Ev(XmlHandle* self) {
    ClearHandle(self);
}

void APS5_VABI _ZN3sce3Xml13AttributeListC2ERKS1_(XmlHandle* self, const XmlHandle* other) {
    XmlDom::ContainerCopy(self, other);
}

void APS5_VABI _ZN3sce3Xml13AttributeListC2Ev(XmlHandle* self) {
    ClearHandle(self);
}

void APS5_VABI _ZN3sce3Xml13AttributeListD1Ev(XmlHandle* self) {
    XmlDom::ContainerDestroy(self);
}

void APS5_VABI _ZN3sce3Xml13AttributeListD2Ev(XmlHandle* self) {
    XmlDom::ContainerDestroy(self);
}

void APS5_VABI _ZN3sce3Xml18SerializeParameterC1Ev(XmlSerializeParameter* self) {
    if (self == nullptr) return;
    const XmlSerializeParameter value{};
    CopyOutGuest(self, value, XmlSerializeParameterFieldsSize);
}

void APS5_VABI _ZN3sce3Xml18SerializeParameterC2Ev(XmlSerializeParameter* self) {
    if (self == nullptr) return;
    const XmlSerializeParameter value{};
    CopyOutGuest(self, value, XmlSerializeParameterFieldsSize);
}

int APS5_VABI _ZN3sce3Xml3Dom15DocumentBuilder10initializeEPKNS0_11InitializerE(XmlHandle* self, const XmlHandle* initializer) {
    return XmlDom::BuilderInitialize(self, initializer, __func__);
}

XmlHandle* APS5_VABI _ZN3sce3Xml3Dom15DocumentBuilder11getDocumentEv(XmlHandle* result, XmlHandle* self) {
    return XmlDom::BuilderGetDocument(result, self);
}

void APS5_VABI _ZN3sce3Xml3Dom15DocumentBuilder16setResolveEntityEb(XmlHandle* self, bool value) {
    XmlDom::BuilderSetOption(self, XmlDom::BuilderOption::ResolveEntity, value);
}

void APS5_VABI _ZN3sce3Xml3Dom15DocumentBuilder20setSkipIgnorableTextEb(XmlHandle* self, bool value) {
    XmlDom::BuilderSetOption(self, XmlDom::BuilderOption::SkipIgnorableText, value);
}

void APS5_VABI _ZN3sce3Xml3Dom15DocumentBuilder26setSkipIgnorableWhiteSpaceEb(XmlHandle* self, bool value) {
    XmlDom::BuilderSetOption(self, XmlDom::BuilderOption::SkipIgnorableWhiteSpace, value);
}

int APS5_VABI _ZN3sce3Xml3Dom15DocumentBuilder5parseEPKNS0_6StringEb(XmlHandle* self, const XmlString* text, bool last) {
    return XmlDom::BuilderParse(self, text, last);
}

int APS5_VABI _ZN3sce3Xml3Dom15DocumentBuilder9terminateEv(XmlHandle* self) {
    return XmlDom::BuilderTerminate(self);
}

void APS5_VABI _ZN3sce3Xml3Dom15DocumentBuilderC1Ev(XmlHandle* self) {
    ClearHandle(self);
}

void APS5_VABI _ZN3sce3Xml3Dom15DocumentBuilderC2Ev(XmlHandle* self) {
    ClearHandle(self);
}

void APS5_VABI _ZN3sce3Xml3Dom15DocumentBuilderD1Ev(XmlHandle* self) {
    XmlDom::BuilderDestroy(self);
}

void APS5_VABI _ZN3sce3Xml3Dom15DocumentBuilderD2Ev(XmlHandle* self) {
    XmlDom::BuilderDestroy(self);
}

XmlNodeId* APS5_VABI _ZN3sce3Xml3Dom4Node11appendChildENS1_6NodeIdE(XmlNodeId* result, XmlNode* self, XmlNodeId child) {
    return XmlDom::NodeAppendChild(result, self, child);
}

XmlNodeId* APS5_VABI _ZN3sce3Xml3Dom4Node11removeChildENS1_6NodeIdE(XmlNodeId* result, XmlNode* self, XmlNodeId child) {
    return XmlDom::NodeRemoveChild(result, self, child);
}

XmlNodeId* APS5_VABI _ZN3sce3Xml3Dom4Node12insertBeforeENS1_6NodeIdES3_(XmlNodeId* result, XmlNode* self, XmlNodeId newChild, XmlNodeId refChild) {
    return XmlDom::NodeInsertBefore(result, self, newChild, refChild);
}

void APS5_VABI _ZN3sce3Xml3Dom4NodeC1ENS1_6NodeIdE(XmlNode* self, XmlNodeId id) {
    XmlDom::NodeCreate(self, id);
}

void APS5_VABI _ZN3sce3Xml3Dom4NodeC1ERKS2_(XmlNode* self, const XmlNode* other) {
    CopyNode(self, other);
}

void APS5_VABI _ZN3sce3Xml3Dom4NodeC2ENS1_6NodeIdE(XmlNode* self, XmlNodeId id) {
    XmlDom::NodeCreate(self, id);
}

void APS5_VABI _ZN3sce3Xml3Dom4NodeC2ERKS2_(XmlNode* self, const XmlNode* other) {
    CopyNode(self, other);
}

void APS5_VABI _ZN3sce3Xml3Dom4NodeD1Ev(XmlNode* self) {
    XmlDom::NodeDestroy(self);
}

void APS5_VABI _ZN3sce3Xml3Dom4NodeD2Ev(XmlNode* self) {
    XmlDom::NodeDestroy(self);
}

XmlNode* APS5_VABI _ZN3sce3Xml3Dom4NodeaSERKS2_(XmlNode* self, const XmlNode* other) {
    if (self != other) CopyNode(self, other);
    return self;
}

void APS5_VABI _ZN3sce3Xml3Dom6NodeIdC1EPvS3_b(XmlNodeId* self, void* first, void* second, std::uint8_t flag) {
    SetNodeId(self, first, second, flag);
}

void APS5_VABI _ZN3sce3Xml3Dom6NodeIdC1Ev(XmlNodeId* self) {
    SetNodeId(self, nullptr, nullptr, 0);
}

void APS5_VABI _ZN3sce3Xml3Dom6NodeIdC2EPvS3_b(XmlNodeId* self, void* first, void* second, std::uint8_t flag) {
    SetNodeId(self, first, second, flag);
}

void APS5_VABI _ZN3sce3Xml3Dom6NodeIdC2Ev(XmlNodeId* self) {
    SetNodeId(self, nullptr, nullptr, 0);
}

XmlNodeId APS5_VABI _ZN3sce3Xml3Dom6NodeIdaSES2_(XmlNodeId* self, XmlNodeId value) {
    SetNodeId(self, value.first, value.second, value.flag);
    XmlNodeId result{};
    if (self != nullptr) CopyInGuest(result, self);
    return result;
}

void* APS5_VABI _ZN3sce3Xml3Dom6NodeIdcvPvEv(XmlNodeId*) {
    return nullptr;
}

bool APS5_VABI _ZN3sce3Xml3Dom6NodeIdeqES2_(const XmlNodeId* self, XmlNodeId other) {
    if (self == nullptr) return false;
    XmlNodeId local{};
    if (!CopyInGuest(local, self, XmlNodeIdFieldsSize)) return false;
    return other.first == local.first && other.second == local.second && other.flag == local.flag;
}

bool APS5_VABI _ZN3sce3Xml3Dom6NodeIdeqEi(const XmlNodeId* self, int value) {
    return value == 0 && NodeIdIsNull(self);
}

bool APS5_VABI _ZN3sce3Xml3Dom6NodeIdneES2_(const XmlNodeId* self, XmlNodeId other) {
    return !_ZN3sce3Xml3Dom6NodeIdeqES2_(self, other);
}

bool APS5_VABI _ZN3sce3Xml3Dom6NodeIdneEi(const XmlNodeId* self, int value) {
    return value != 0 || !NodeIdIsNull(self);
}

bool APS5_VABI _ZN3sce3Xml3Dom6NodeIdntEv(const XmlNodeId* self) {
    return NodeIdIsNull(self);
}

int APS5_VABI _ZN3sce3Xml3Dom8Document10importNodeENS1_6NodeIdES3_PKS2_S3_() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI _ZN3sce3Xml3Dom8Document10initializeEPKNS0_11InitializerE(XmlHandle* self, const XmlHandle* initializer) {
    return XmlDom::DocumentInitialize(self, initializer);
}

XmlNodeId* APS5_VABI _ZN3sce3Xml3Dom8Document10insertNodeENS1_6NodeIdES3_S3_(XmlNodeId* result, XmlHandle* self, XmlNodeId parent, XmlNodeId refChild, XmlNodeId child) {
    return XmlDom::DocumentInsertNode(result, self, parent, refChild, child);
}

XmlNodeId* APS5_VABI _ZN3sce3Xml3Dom8Document11removeChildENS1_6NodeIdES3_(XmlNodeId* result, XmlHandle* self, XmlNodeId child, XmlNodeId parent) {
    return XmlDom::DocumentRemoveChild(result, self, child, parent);
}

void APS5_VABI _ZN3sce3Xml3Dom8Document11resetStatusEv(XmlHandle* self) {
    XmlDom::DocumentResetStatus(self);
}

XmlNodeId* APS5_VABI _ZN3sce3Xml3Dom8Document11setWritableEv(XmlNodeId* result, XmlHandle* self) {
    return XmlDom::DocumentSetWritable(result, self);
}

int APS5_VABI _ZN3sce3Xml3Dom8Document12importParentEPKS2_NS1_6NodeIdE() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI _ZN3sce3Xml3Dom8Document12setAttrValueENS1_6NodeIdEPKNS0_6StringES6_(XmlHandle* self, XmlNodeId node, const XmlString* name, const XmlString* value) {
    return XmlDom::DocumentSetAttrValue(self, node, name, value);
}

int APS5_VABI _ZN3sce3Xml3Dom8Document12setAttributeENS1_6NodeIdEPKNS0_6StringES6_(XmlHandle* self, XmlNodeId node, const XmlString* name, const XmlString* value) {
    return XmlDom::DocumentSetAttribute(self, node, name, value);
}

XmlNodeId* APS5_VABI _ZN3sce3Xml3Dom8Document13createElementEPKNS0_6StringEPKNS0_13AttributeListES5_(XmlNodeId* result, XmlHandle* self, const XmlString* name, const XmlHandle* attrs, const XmlString* text) {
    return XmlDom::DocumentCreateElement(result, self, name, attrs, text);
}

int APS5_VABI _ZN3sce3Xml3Dom8Document13recurseDeleteENS1_6NodeIdE(XmlHandle* self, XmlNodeId node) {
    return XmlDom::DocumentRecurseDelete(self, node);
}

XmlNodeId* APS5_VABI _ZN3sce3Xml3Dom8Document14createTextNodeEPKNS0_6StringE(XmlNodeId* result, XmlHandle* self, const XmlString* text) {
    return XmlDom::DocumentCreateTextNode(result, self, text);
}

XmlNodeId* APS5_VABI _ZN3sce3Xml3Dom8Document15addElementChildENS1_6NodeIdEPKNS0_6StringEPKNS0_13AttributeListES6_(XmlNodeId* result, XmlHandle* self, XmlNodeId parent, const XmlString* name, const XmlHandle* attrs, const XmlString* text) {
    return XmlDom::DocumentAddElementChild(result, self, parent, name, attrs, text);
}

int APS5_VABI _ZN3sce3Xml3Dom8Document15removeAttributeENS1_6NodeIdEPKNS0_6StringE(XmlHandle* self, XmlNodeId node, const XmlString* name) {
    return XmlDom::DocumentRemoveAttribute(self, node, name);
}

int APS5_VABI _ZN3sce3Xml3Dom8Document16removeAttributesENS1_6NodeIdE(XmlHandle* self, XmlNodeId node) {
    return XmlDom::DocumentRemoveAttributes(self, node);
}

int APS5_VABI _ZN3sce3Xml3Dom8Document16setAttributeListENS1_6NodeIdEPKNS0_13AttributeListE(XmlHandle* self, XmlNodeId node, const XmlHandle* attrs) {
    return XmlDom::DocumentSetAttributeList(self, node, attrs);
}

int APS5_VABI _ZN3sce3Xml3Dom8Document7setTextENS1_6NodeIdEPKNS0_6StringE(XmlHandle* self, XmlNodeId node, const XmlString* text) {
    return XmlDom::DocumentSetText(self, node, text);
}

int APS5_VABI _ZN3sce3Xml3Dom8Document9serializeEPKNS0_18SerializeParameterEPNS0_6StringE(XmlHandle* self, const XmlSerializeParameter* parameter, XmlString* result) {
    if (!XmlDom::DocumentIsAvailable(self)) return XmlErrorNotInitialized;
    if (result == nullptr) return XmlErrorInvalidParameter;
    std::uint8_t flags = 0;
    if (parameter != nullptr && !CopyInGuest(flags, reinterpret_cast<const std::uint8_t*>(parameter))) throw std::logic_error("sce::Xml::Dom::Document::serialize: reading a parameter that is not readable faults in 13.40");
    const std::string& text = XmlDom::DocumentSerialize(self, (flags & 1) != 0);
    const XmlString value{text.c_str(), text.size()};
    if (!CopyOutGuest(result, value)) throw std::logic_error("sce::Xml::Dom::Document::serialize: writing a result that is not writable faults in 13.40");
    return 0;
}

int APS5_VABI _ZN3sce3Xml3Dom8Document9terminateEv(XmlHandle* self) {
    return XmlDom::DocumentTerminate(self);
}

void APS5_VABI _ZN3sce3Xml3Dom8DocumentC1ERKS2_(XmlHandle* self, const XmlHandle* other) {
    XmlDom::DocumentCopy(self, other);
}

void APS5_VABI _ZN3sce3Xml3Dom8DocumentC1Ev(XmlHandle* self) {
    ClearHandle(self);
}

void APS5_VABI _ZN3sce3Xml3Dom8DocumentC2ERKS2_(XmlHandle* self, const XmlHandle* other) {
    XmlDom::DocumentCopy(self, other);
}

void APS5_VABI _ZN3sce3Xml3Dom8DocumentC2Ev(XmlHandle* self) {
    ClearHandle(self);
}

void APS5_VABI _ZN3sce3Xml3Dom8DocumentD1Ev(XmlHandle* self) {
    XmlDom::DocumentDestroy(self);
}

void APS5_VABI _ZN3sce3Xml3Dom8DocumentD2Ev(XmlHandle* self) {
    XmlDom::DocumentDestroy(self);
}

XmlHandle* APS5_VABI _ZN3sce3Xml3Dom8DocumentaSERKS2_(XmlHandle* self, const XmlHandle* other) {
    return XmlDom::DocumentAssign(self, other, __func__);
}

int APS5_VABI _ZN3sce3Xml3Dom8NodeList10initializeEPKNS0_11InitializerE(XmlHandle* self, const XmlHandle* initializer) {
    return XmlDom::NodeListInitialize(self, initializer);
}

int APS5_VABI _ZN3sce3Xml3Dom8NodeList10insertLastENS1_6NodeIdE(XmlHandle* self, XmlNodeId item) {
    return XmlDom::NodeListInsertLast(self, item);
}

int APS5_VABI _ZN3sce3Xml3Dom8NodeList10removeItemENS1_6NodeIdE(XmlHandle* self, XmlNodeId item) {
    return XmlDom::NodeListRemoveItem(self, item);
}

int APS5_VABI _ZN3sce3Xml3Dom8NodeList11insertFirstENS1_6NodeIdE(XmlHandle* self, XmlNodeId item) {
    return XmlDom::NodeListInsertFirst(self, item);
}

int APS5_VABI _ZN3sce3Xml3Dom8NodeList5clearEv(XmlHandle* self) {
    return XmlDom::NodeListClear(self);
}

int APS5_VABI _ZN3sce3Xml3Dom8NodeList9terminateEv(XmlHandle* self) {
    return XmlDom::NodeListTerminate(self);
}

void APS5_VABI _ZN3sce3Xml3Dom8NodeListC1ERKS2_(XmlHandle* self, const XmlHandle* other) {
    XmlDom::NodeListCopy(self, other);
}

void APS5_VABI _ZN3sce3Xml3Dom8NodeListC1Ev(XmlHandle* self) {
    ClearHandle(self);
}

void APS5_VABI _ZN3sce3Xml3Dom8NodeListC2ERKS2_(XmlHandle* self, const XmlHandle* other) {
    XmlDom::NodeListCopy(self, other);
}

void APS5_VABI _ZN3sce3Xml3Dom8NodeListC2Ev(XmlHandle* self) {
    ClearHandle(self);
}

void APS5_VABI _ZN3sce3Xml3Dom8NodeListD1Ev(XmlHandle* self) {
    XmlDom::NodeListDestroy(self);
}

void APS5_VABI _ZN3sce3Xml3Dom8NodeListD2Ev(XmlHandle* self) {
    XmlDom::NodeListDestroy(self);
}

int APS5_VABI _ZN3sce3Xml3Sax6Parser10initializeEPKNS0_11InitializerE(XmlHandle* self, const XmlHandle* initializer) {
    return XmlSax::ParserInitialize(self, initializer);
}

void APS5_VABI _ZN3sce3Xml3Sax6Parser11setUserDataEPv(XmlHandle* self, void* userData) {
    XmlSax::ParserSetUserData(self, userData);
}

void APS5_VABI _ZN3sce3Xml3Sax6Parser16setResolveEntityEb(XmlHandle* self, bool value) {
    XmlSax::ParserSetOption(self, XmlSax::ParserOption::ResolveEntity, value);
}

int APS5_VABI _ZN3sce3Xml3Sax6Parser18setDocumentHandlerEPNS1_15DocumentHandlerE(XmlHandle* self, void* handler) {
    return XmlSax::ParserSetDocumentHandler(self, handler);
}

void APS5_VABI _ZN3sce3Xml3Sax6Parser26setSkipIgnorableWhiteSpaceEb(XmlHandle* self, bool value) {
    XmlSax::ParserSetOption(self, XmlSax::ParserOption::SkipIgnorableWhiteSpace, value);
}

int APS5_VABI _ZN3sce3Xml3Sax6Parser5parseEPKNS0_6StringEb(XmlHandle* self, const XmlString* text, bool last) {
    return XmlSax::ParserParse(self, text, last);
}

int APS5_VABI _ZN3sce3Xml3Sax6Parser5resetEv(XmlHandle* self) {
    return XmlSax::ParserReset(self);
}

int APS5_VABI _ZN3sce3Xml3Sax6Parser9terminateEv(XmlHandle* self) {
    return XmlSax::ParserTerminate(self);
}

void APS5_VABI _ZN3sce3Xml3Sax6ParserC1Ev(XmlHandle* self) {
    ClearHandle(self);
}

void APS5_VABI _ZN3sce3Xml3Sax6ParserC2Ev(XmlHandle* self) {
    ClearHandle(self);
}

void APS5_VABI _ZN3sce3Xml3Sax6ParserD1Ev(XmlHandle* self) {
    XmlSax::ParserDestroy(self);
}

void APS5_VABI _ZN3sce3Xml3Sax6ParserD2Ev(XmlHandle* self) {
    XmlSax::ParserDestroy(self);
}

int APS5_VABI _ZN3sce3Xml4Attr10initializeEPKNS0_11InitializerE(XmlHandle* self, const XmlHandle* initializer) {
    return XmlDom::ContainerInitialize(self, initializer);
}

int APS5_VABI _ZN3sce3Xml4Attr7setNameEPKNS0_6StringE(XmlHandle* self, const XmlString* name) {
    return XmlDom::ContainerSetName(self, name);
}

int APS5_VABI _ZN3sce3Xml4Attr8setValueEPKNS0_6StringE(XmlHandle* self, const XmlString* value) {
    return XmlDom::ContainerSetValue(self, value);
}

int APS5_VABI _ZN3sce3Xml4Attr9terminateEv(XmlHandle* self) {
    return XmlDom::ContainerTerminate(self);
}

void APS5_VABI _ZN3sce3Xml4AttrC1ERKS1_(XmlHandle* self, const XmlHandle* other) {
    XmlDom::ContainerCopy(self, other);
}

void APS5_VABI _ZN3sce3Xml4AttrC1Ev(XmlHandle* self) {
    ClearHandle(self);
}

void APS5_VABI _ZN3sce3Xml4AttrC2ERKS1_(XmlHandle* self, const XmlHandle* other) {
    XmlDom::ContainerCopy(self, other);
}

void APS5_VABI _ZN3sce3Xml4AttrC2Ev(XmlHandle* self) {
    ClearHandle(self);
}

void APS5_VABI _ZN3sce3Xml4AttrD1Ev(XmlHandle* self) {
    XmlDom::ContainerDestroy(self);
}

void APS5_VABI _ZN3sce3Xml4AttrD2Ev(XmlHandle* self) {
    XmlDom::ContainerDestroy(self);
}

XmlHandle* APS5_VABI _ZN3sce3Xml4AttraSERKS1_(XmlHandle* self, const XmlHandle* other) {
    return XmlDom::ContainerAssign(self, other);
}

const char* APS5_VABI _ZN3sce3Xml4Util9strResultEi(int result) {
    switch (static_cast<std::uint32_t>(result)) {
    case 0x00000000u:
        return "Success";
    case 0x00850000u:
        return "GenericMessage";
    case 0x00850001u:
        return "XmlParseInProgress";
    case 0x00850002u:
        return "XmlParseAborted";
    case 0x00850003u:
        return "MultipleInitialized";
    case 0x80850000u:
        return "GenericError";
    case 0x80850001u:
        return "NoMemory";
    case 0x80850002u:
        return "NotInitialized";
    case 0x80850003u:
        return "InvalidArgument";
    case 0x80850004u:
        return "NotSupported";
    case 0x80850005u:
        return "InitializeFailed";
    case 0x80850006u:
        return "InvalidBinXml";
    case 0x80850007u:
        return "ParserBusy";
    case 0x80850008u:
        return "XmlUnexpextedEoF";
    case 0x80850009u:
        return "XmlSyntaxError";
    case 0x8085000au:
        return "XmlEndTagMismatch";
    case 0x8085000bu:
        return "XmlInvalidChar";
    case 0x8085000cu:
        return "XmlInvalidDecValue";
    case 0x8085000du:
        return "XmlInvalidHexValue";
    case 0x8085000eu:
        return "XmlClosingAngleBracketCharNotFound";
    case 0x8085000fu:
        return "XmlEqualityCharNotFound";
    case 0x80850010u:
        return "XmlSemiColonCharNotFound";
    case 0x80850011u:
        return "XmlQuoteCharNotFound";
    case 0x80850012u:
        return "XmlEndOfCommentNotFound";
    case 0x80850013u:
        return "XmlEndOfCDSectNotFound";
    case 0x80850014u:
        return "XmlEndOfDtdNotFound";
    case 0x80850015u:
        return "XmlUnknownEncoding";
    case 0x80850016u:
        return "XmlHandlerNotSet";
    case 0x80850017u:
        return "XmlInvalidPi";
    case 0x80850018u:
        return "XmlInvalidDocumentElement";
    case 0x80850019u:
        return "XmlDocumentElementNotFound";
    case 0x8085001au:
        return "XmlDuplicateAttrName";
    case 0x80850200u:
        return "DomError";
    case 0x80850201u:
        return "DomNodeNotFound";
    case 0x80850202u:
        return "DomReadOnlyError";
    case 0x80850203u:
        return "DomMaxUniqueElementError";
    case 0x80850204u:
        return "DomMaxUniqueAttrError";
    case 0x80850205u:
        return "DomMaxNumOfAttrError";
    case 0x80850206u:
        return "DomMaxSizeOfElementNameError";
    case 0x80850207u:
        return "DomMaxSizeOfAttrNameError";
    case 0x80850208u:
        return "DomMaxSizeOfAttrValueError";
    case 0x80850209u:
        return "DomInvalidEnitity";
    case 0x8085020au:
        return "DomInvalidNodeType";
    default:
        return "Unknown error.";
    }
}

void APS5_VABI _ZN3sce3Xml6StringC1EPKc(XmlString* self, const char* buffer) {
    SetXmlString(self, buffer, GuestStringLength(buffer));
}

void APS5_VABI _ZN3sce3Xml6StringC1EPKcm(XmlString* self, const char* buffer, std::size_t size) {
    SetXmlString(self, buffer, size);
}

void APS5_VABI _ZN3sce3Xml6StringC1ERKS1_(XmlString* self, const XmlString* other) {
    CopyXmlString(self, other);
}

void APS5_VABI _ZN3sce3Xml6StringC1Ev(XmlString* self) {
    SetXmlString(self, nullptr, 0);
}

void APS5_VABI _ZN3sce3Xml6StringC2EPKc(XmlString* self, const char* buffer) {
    SetXmlString(self, buffer, GuestStringLength(buffer));
}

void APS5_VABI _ZN3sce3Xml6StringC2EPKcm(XmlString* self, const char* buffer, std::size_t size) {
    SetXmlString(self, buffer, size);
}

void APS5_VABI _ZN3sce3Xml6StringC2ERKS1_(XmlString* self, const XmlString* other) {
    CopyXmlString(self, other);
}

void APS5_VABI _ZN3sce3Xml6StringC2Ev(XmlString* self) {
    SetXmlString(self, nullptr, 0);
}

XmlString* APS5_VABI _ZN3sce3Xml6StringaSERKS1_(XmlString* self, const XmlString* other) {
    CopyXmlString(self, other);
    return self;
}

bool APS5_VABI _ZNK3sce3Xml13AttributeList11isAvailableEv(const XmlHandle* self) {
    return XmlDom::ContainerIsAvailable(self);
}

XmlString* APS5_VABI _ZNK3sce3Xml13AttributeList12getAttributeEPKNS0_6StringE(XmlString* result, const XmlHandle* self, const XmlString* name) {
    return XmlDom::ContainerGetAttributeByName(result, self, name);
}

XmlString* APS5_VABI _ZNK3sce3Xml13AttributeList12getAttributeEj(XmlString* result, const XmlHandle* self, std::uint32_t index) {
    return XmlDom::ContainerGetAttributeByIndex(result, self, index);
}

int APS5_VABI _ZNK3sce3Xml13AttributeList9getLengthEv(const XmlHandle* self) {
    return XmlDom::ContainerGetLength(self);
}

XmlString* APS5_VABI _ZNK3sce3Xml3Dom4Node11getNodeNameEv(XmlString* result, const XmlNode* self) {
    return XmlDom::NodeName(result, self, __func__);
}

std::uint32_t APS5_VABI _ZNK3sce3Xml3Dom4Node11getNodeTypeEv(const XmlNode* self) {
    return XmlDom::NodeTypeOf(self);
}

bool APS5_VABI _ZNK3sce3Xml3Dom4Node11isAvailableEv(const XmlNode* self) {
    if (self == nullptr) return false;
    XmlNode local{};
    if (!CopyInGuest(local, self)) return false;
    return local.document != nullptr && local.node != nullptr;
}

XmlNodeId* APS5_VABI _ZNK3sce3Xml3Dom4Node12getLastChildEv(XmlNodeId* result, const XmlNode* self) {
    return XmlDom::NodeRelative(result, self, XmlDom::NodeQuery::LastChild, __func__);
}

XmlString* APS5_VABI _ZNK3sce3Xml3Dom4Node12getNodeValueEv(XmlString* result, const XmlNode* self) {
    return XmlDom::NodeValue(result, self, __func__);
}

int APS5_VABI _ZNK3sce3Xml3Dom4Node13getAttributesEPNS1_8NodeListE(const XmlNode* self, XmlHandle* list) {
    return XmlDom::NodeAttributes(self, list);
}

int APS5_VABI _ZNK3sce3Xml3Dom4Node13getAttributesEv() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI _ZNK3sce3Xml3Dom4Node13getChildNodesEPNS1_8NodeListE(const XmlNode* self, XmlHandle* list) {
    return XmlDom::NodeChildNodes(self, list);
}

int APS5_VABI _ZNK3sce3Xml3Dom4Node13getChildNodesEv() {
    NotImplemented_nid_no_patch(__func__);
}

XmlNodeId* APS5_VABI _ZNK3sce3Xml3Dom4Node13getFirstChildEv(XmlNodeId* result, const XmlNode* self) {
    return XmlDom::NodeRelative(result, self, XmlDom::NodeQuery::FirstChild, __func__);
}

XmlNodeId* APS5_VABI _ZNK3sce3Xml3Dom4Node13getParentNodeEv(XmlNodeId* result, const XmlNode* self) {
    return XmlDom::NodeRelative(result, self, XmlDom::NodeQuery::Parent, __func__);
}

bool APS5_VABI _ZNK3sce3Xml3Dom4Node13hasAttributesEv(const XmlNode* self) {
    return XmlDom::NodeHasAttributes(self);
}

bool APS5_VABI _ZNK3sce3Xml3Dom4Node13hasChildNodesEv(const XmlNode* self) {
    return XmlDom::NodeHasChildNodes(self);
}

XmlNodeId* APS5_VABI _ZNK3sce3Xml3Dom4Node14getNextSiblingEv(XmlNodeId* result, const XmlNode* self) {
    return XmlDom::NodeRelative(result, self, XmlDom::NodeQuery::Sibling, __func__);
}

XmlHandle* APS5_VABI _ZNK3sce3Xml3Dom4Node16getOwnerDocumentEv(XmlHandle* result, const XmlNode* self) {
    return XmlDom::NodeGetOwnerDocument(result, self);
}

XmlNodeId* APS5_VABI _ZNK3sce3Xml3Dom8Document10getDocRootEv(XmlNodeId* result, const XmlHandle* self) {
    return XmlDom::DocumentNode(result, self, XmlDom::NodeQuery::DocRoot, XmlNodeId{}, __func__);
}

XmlNodeId* APS5_VABI _ZNK3sce3Xml3Dom8Document10getSiblingENS1_6NodeIdE(XmlNodeId* result, const XmlHandle* self, XmlNodeId node) {
    return XmlDom::DocumentNode(result, self, XmlDom::NodeQuery::Sibling, node, __func__);
}


bool APS5_VABI _ZNK3sce3Xml3Dom8Document11isAvailableEv(const XmlHandle* self) {
    return XmlDom::DocumentIsAvailable(self);
}

int APS5_VABI _ZNK3sce3Xml3Dom8Document9getStatusEv(const XmlHandle* self) {
    return XmlDom::DocumentGetStatus(self);
}

bool APS5_VABI _ZNK3sce3Xml3Dom8Document10isReadOnlyEv(const XmlHandle* self) {
    return XmlDom::DocumentIsReadOnly(self);
}

XmlNodeId* APS5_VABI _ZNK3sce3Xml3Dom8Document7getRootEv(XmlNodeId* result, const XmlHandle* self) {
    return XmlDom::DocumentNode(result, self, XmlDom::NodeQuery::Root, XmlNodeId{}, __func__);
}

XmlNodeId* APS5_VABI _ZNK3sce3Xml3Dom8Document13getFirstChildENS1_6NodeIdE(XmlNodeId* result, const XmlHandle* self, XmlNodeId node) {
    return XmlDom::DocumentNode(result, self, XmlDom::NodeQuery::FirstChild, node, __func__);
}

XmlNodeId* APS5_VABI _ZNK3sce3Xml3Dom8Document9getParentENS1_6NodeIdE(XmlNodeId* result, const XmlHandle* self, XmlNodeId node) {
    return XmlDom::DocumentNode(result, self, XmlDom::NodeQuery::Parent, node, __func__);
}

XmlNodeId* APS5_VABI _ZNK3sce3Xml3Dom8Document12getLastChildENS1_6NodeIdE(XmlNodeId* result, const XmlHandle* self, XmlNodeId node) {
    return XmlDom::DocumentNode(result, self, XmlDom::NodeQuery::LastChild, node, __func__);
}

XmlNodeId* APS5_VABI _ZNK3sce3Xml3Dom8Document12getFirstAttrENS1_6NodeIdE(XmlNodeId* result, const XmlHandle* self, XmlNodeId node) {
    return XmlDom::DocumentNode(result, self, XmlDom::NodeQuery::FirstAttribute, node, __func__);
}

XmlNodeId* APS5_VABI _ZNK3sce3Xml3Dom8Document11getNextAttrENS1_6NodeIdE(XmlNodeId* result, const XmlHandle* self, XmlNodeId node) {
    return XmlDom::DocumentNode(result, self, XmlDom::NodeQuery::NextAttribute, node, __func__);
}

XmlString* APS5_VABI _ZNK3sce3Xml3Dom8Document11getNodeNameENS1_6NodeIdE(XmlString* result, const XmlHandle* self, XmlNodeId node) {
    return XmlDom::DocumentString(result, self, XmlDom::StringQuery::NodeName, node, __func__);
}

XmlString* APS5_VABI _ZNK3sce3Xml3Dom8Document7getTextENS1_6NodeIdE(XmlString* result, const XmlHandle* self, XmlNodeId node) {
    return XmlDom::DocumentString(result, self, XmlDom::StringQuery::Text, node, __func__);
}

XmlString* APS5_VABI _ZNK3sce3Xml3Dom8Document14getSkippedTextENS1_6NodeIdE(XmlString* result, const XmlHandle* self, XmlNodeId node) {
    return XmlDom::DocumentString(result, self, XmlDom::StringQuery::SkippedText, node, __func__);
}

XmlString* APS5_VABI _ZNK3sce3Xml3Dom8Document11getAttrNameENS1_6NodeIdE(XmlString* result, const XmlHandle* self, XmlNodeId node) {
    return XmlDom::DocumentString(result, self, XmlDom::StringQuery::AttributeName, node, __func__);
}

XmlString* APS5_VABI _ZNK3sce3Xml3Dom8Document12getAttrValueENS1_6NodeIdE(XmlString* result, const XmlHandle* self, XmlNodeId node) {
    return XmlDom::DocumentString(result, self, XmlDom::StringQuery::AttributeValue, node, __func__);
}

XmlString* APS5_VABI _ZNK3sce3Xml3Dom8Document9getEntityENS1_6NodeIdE(XmlString* result, const XmlHandle* self, XmlNodeId node) {
    return XmlDom::DocumentString(result, self, XmlDom::StringQuery::Entity, node, __func__);
}

XmlString* APS5_VABI _ZNK3sce3Xml3Dom8Document12getAttributeENS1_6NodeIdEPKNS0_6StringE(XmlString* result, const XmlHandle* self, XmlNodeId node, const XmlString* name) {
    return XmlDom::DocumentAttribute(result, self, node, name, __func__);
}

int APS5_VABI _ZNK3sce3Xml3Dom8Document11getNodeTypeENS1_6NodeIdE(const XmlHandle* self, XmlNodeId node) {
    return static_cast<int>(XmlDom::DocumentNumber(self, XmlDom::NumberQuery::NodeType, node));
}

int APS5_VABI _ZNK3sce3Xml3Dom8Document13getEntityTypeENS1_6NodeIdE(const XmlHandle* self, XmlNodeId node) {
    return static_cast<int>(XmlDom::DocumentNumber(self, XmlDom::NumberQuery::EntityType, node));
}

bool APS5_VABI _ZNK3sce3Xml3Dom8Document13hasChildNodesENS1_6NodeIdE(const XmlHandle* self, XmlNodeId node) {
    return XmlDom::DocumentNumber(self, XmlDom::NumberQuery::HasChildNodes, node) != 0;
}

bool APS5_VABI _ZNK3sce3Xml3Dom8Document13hasAttributesENS1_6NodeIdE(const XmlHandle* self, XmlNodeId node) {
    return XmlDom::DocumentNumber(self, XmlDom::NumberQuery::HasAttributes, node) != 0;
}

XmlNodeId _ZN3sce3Xml3Dom13invalidNodeIdE{};

}

extern "C" {

int APS5_VABI _ZNK3sce3Xml3Dom8Document13getChildNodesENS1_6NodeIdEPNS1_8NodeListE(const XmlHandle* self, XmlNodeId node, XmlHandle* list) {
    return XmlDom::DocumentChildNodes(self, node, list);
}

int APS5_VABI _ZNK3sce3Xml3Dom8Document20getElementsByTagNameENS1_6NodeIdEPKNS0_6StringEPNS1_8NodeListE(const XmlHandle* self, XmlNodeId node, const XmlString* name, XmlHandle* list) {
    return XmlDom::DocumentElementsByTagName(self, node, name, list);
}

XmlString* APS5_VABI _ZNK3sce3Xml4Attr7getNameEv(XmlString* result, const XmlHandle* self) {
    return XmlDom::ContainerGetName(result, self);
}

int APS5_VABI _ZNK3sce3Xml3Dom8NodeList8findItemENS1_6NodeIdE() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI _ZNK3sce3Xml3Dom8Document13getAttributesENS1_6NodeIdEPNS1_8NodeListE(const XmlHandle* self, XmlNodeId node, XmlHandle* list) {
    return XmlDom::DocumentAttributes(self, node, list);
}

XmlNodeId APS5_VABI _ZNK3sce3Xml3Dom8NodeList4itemEj(const XmlHandle* self, std::uint32_t index) {
    return XmlDom::NodeListItem(self, index);
}

XmlString* APS5_VABI _ZNK3sce3Xml4Attr8getValueEv(XmlString* result, const XmlHandle* self) {
    return XmlDom::ContainerGetValue(result, self);
}

XmlNodeId APS5_VABI _ZNK3sce3Xml3Dom8NodeListixEj(const XmlHandle* self, std::uint32_t index) {
    return XmlDom::NodeListItem(self, index);
}

XmlNodeId APS5_VABI _ZNK3sce3Xml3Dom8NodeList8findItemEPKNS0_6StringE(const XmlHandle* self, const XmlString* name) {
    XmlHandle list{};
    if (self == nullptr || !CopyInGuest(list, self)) throw std::invalid_argument("sce::Xml::Dom::NodeList::findItem: null or unreadable object");
    if (list.impl == nullptr) return XmlNodeId{nullptr, nullptr, 0};
    XmlString string{};
    if (name == nullptr || !CopyInGuest(string, name)) throw std::invalid_argument("sce::Xml::Dom::NodeList::findItem: null or unreadable name");
    char first = 0;
    if (string.buffer == nullptr || !CopyInGuest(first, string.buffer)) throw std::invalid_argument("sce::Xml::Dom::NodeList::findItem: comparing an unreadable name faults in the module");
    const std::size_t length = GuestStringLength(string.buffer);
    if (length == 0 && first != '\0') throw std::invalid_argument("sce::Xml::Dom::NodeList::findItem: comparing an unreadable name faults in the module");
    std::string wanted(length, '\0');
    if (!wanted.empty() && !GuestCopyIn_nid_no_patch(wanted.data(), string.buffer, wanted.size())) throw std::logic_error("sce::Xml::Dom::NodeList::findItem: the name changed while it was read");
    return XmlDom::NodeListFindByName(self, wanted);
}

bool APS5_VABI _ZNK3sce3Xml3Dom8NodeList11isAvailableEv(const XmlHandle* self) {
    return XmlDom::NodeListIsAvailable(self);
}

int APS5_VABI _ZNK3sce3Xml3Dom8Document10getXmlMetaEv() {
    NotImplemented_nid_no_patch(__func__);
}

std::uint32_t APS5_VABI _ZNK3sce3Xml3Dom8NodeList9getLengthEv(const XmlHandle* self) {
    return XmlDom::NodeListLength(self);
}

bool APS5_VABI _ZNK3sce3Xml4Attr11isAvailableEv(const XmlHandle* self) {
    return XmlDom::ContainerIsAvailable(self);
}

}
