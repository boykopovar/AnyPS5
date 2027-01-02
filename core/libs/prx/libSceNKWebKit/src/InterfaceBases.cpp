#include "prx/libSceNKWebKit/include/InterfaceBaseExports.hpp"
#include "prx/libSceNKWebKit/include/InventoryExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cerrno>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace {

using NKWebKit::InterfaceAbi::InterfaceBase;
using NKWebKit::InterfaceAbi::RefCountedInterfaceBase;

template<std::size_t SlotCount> struct Vtable {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    const void* slots[SlotCount];
};

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

template<typename T>
void WriteGuest(T* destination, const T& value, const char* caller) {
    const ErrnoGuard saved;
    if (!GuestCopyOut_nid_no_patch(destination, &value, sizeof(value)))
        GuestFault_nid_no_patch(caller);
}

void RequireReadable(const void* source, std::size_t size, const char* caller) {
    if (!size) return;
    const ErrnoGuard saved;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, size);
    if (!GuestReadable_nid_no_patch(source, size))
        GuestFault_nid_no_patch(caller);
}

void RequireWritable(void* destination, std::size_t size, const char* caller) {
    const ErrnoGuard saved;
    const GuestArena::HostWrite guard(destination, size);
    if (!guard.Open() || !GuestWritable_nid_no_patch(destination, size))
        GuestFault_nid_no_patch(caller);
}

template<typename T> T& Checked(T* object, const char* function, const char* caller) {
    if (!object) throw std::invalid_argument(std::string(function) + " requires an object");
    if constexpr (std::is_const_v<T>)
        RequireReadable(object, sizeof(*object), caller);
    else
        RequireWritable(object, sizeof(*object), caller);
    return *object;
}

template<typename Function> const void* Slot(Function function) {
    return reinterpret_cast<const void*>(function);
}

void APS5_VABI EmptyDestructor(InterfaceBase* self) {
    Checked(self, "interface destructor", __func__);
}

void APS5_VABI GlobalDeletingDestructor(InterfaceBase* self) {
    EmptyDestructor(self);
    _ZdlPv_nid_postfix(self);
}

void APS5_VABI FastDeletingDestructor(InterfaceBase* self) {
    EmptyDestructor(self);
    _ZN3WTF8fastFreeEPv(self);
}

const void* PureVirtual() {
    return Slot(&__cxa_pure_virtual_nid_postfix);
}

const Vtable<13> BlobRegistryTable = {0, nullptr, {
    PureVirtual(), PureVirtual(), PureVirtual(), PureVirtual(), PureVirtual(),
    PureVirtual(), PureVirtual(), PureVirtual(), PureVirtual(), PureVirtual(),
    Slot(&_ZN7WebCore12BlobRegistry16blobRegistryImplEv), Slot(&EmptyDestructor), Slot(&GlobalDeletingDestructor)}};

const Vtable<3> DatabaseProviderTable = {0, nullptr, {Slot(&EmptyDestructor), Slot(&FastDeletingDestructor), PureVirtual()}};

const Vtable<3> RefCountedFunctionDispatcherTable = {0, nullptr, {Slot(&EmptyDestructor), Slot(&FastDeletingDestructor), PureVirtual()}};

const Vtable<3> FunctionDispatcherTable = {0, nullptr, {Slot(&EmptyDestructor), Slot(&GlobalDeletingDestructor), PureVirtual()}};

const Vtable<10> HeapAnalyzerTable = {0, nullptr, {
    Slot(&EmptyDestructor), Slot(&GlobalDeletingDestructor),
    PureVirtual(), PureVirtual(), PureVirtual(), PureVirtual(), PureVirtual(), PureVirtual(), PureVirtual(), PureVirtual()}};

const Vtable<2> MediaRecorderProviderTable = {0, nullptr, {Slot(&EmptyDestructor), Slot(&FastDeletingDestructor)}};

const Vtable<3> SceneIntegrationClientTable = {0, nullptr, {Slot(&EmptyDestructor), Slot(&GlobalDeletingDestructor), PureVirtual()}};

void Install(InterfaceBase* self, const void* const* vtable, const char* function, const char* caller) {
    WriteGuest(&Checked(self, function, caller).vptr, vtable, caller);
}

void CopyInstall(InterfaceBase* self, const InterfaceBase* other, const void* const* vtable, const char* function, const char* caller) {
    Checked(other, function, caller);
    Install(self, vtable, function, caller);
}

void ConstructRefCounted(RefCountedInterfaceBase* self, const void* const* vtable, const char* function, const char* caller) {
    auto& object = Checked(self, function, caller);
    WriteGuest(&object.vptr, vtable, caller);
    WriteGuest(&object.refCount, decltype(object.refCount){1}, caller);
}

bool IsFunctionDispatcherRefCounted() {
    return NKWebKit::ProgramWebKitVersion() != NKWebKit::WebKitVersion::V616;
}

void ConstructDatabaseProvider(RefCountedInterfaceBase* self, const char* caller) {
    ConstructRefCounted(self, DatabaseProviderTable.slots, "WebCore::DatabaseProvider::DatabaseProvider", caller);
}

}  // namespace

namespace NKWebKit::InterfaceAbi {

const void* const* BlobRegistryVtable() {
    return BlobRegistryTable.slots;
}

const void* const* DatabaseProviderVtable() {
    return DatabaseProviderTable.slots;
}

const void* const* FunctionDispatcherVtable() {
    return IsFunctionDispatcherRefCounted() ? RefCountedFunctionDispatcherTable.slots : FunctionDispatcherTable.slots;
}

const void* const* HeapAnalyzerVtable() {
    return HeapAnalyzerTable.slots;
}

const void* const* MediaRecorderProviderVtable() {
    return MediaRecorderProviderTable.slots;
}

const void* const* SceneIntegrationClientVtable() {
    return SceneIntegrationClientTable.slots;
}

}  // namespace NKWebKit::InterfaceAbi

extern "C" {

void APS5_VABI _ZN7WebCore12BlobRegistryC2Ev(InterfaceBase* self) {
    Install(self, BlobRegistryTable.slots, "WebCore::BlobRegistry::BlobRegistry", __func__);
}

void APS5_VABI _ZN7WebCore12BlobRegistryC2ERKS0_(InterfaceBase* self, const InterfaceBase* other) {
    CopyInstall(self, other, BlobRegistryTable.slots, "WebCore::BlobRegistry::BlobRegistry", __func__);
}

void APS5_VABI _ZN7WebCore12BlobRegistryD0Ev(InterfaceBase* self) {
    GlobalDeletingDestructor(self);
}

void APS5_VABI _ZN7WebCore16DatabaseProviderC1Ev(RefCountedInterfaceBase* self) {
    ConstructDatabaseProvider(self, __func__);
}

void APS5_VABI _ZN7WebCore16DatabaseProviderC2Ev(RefCountedInterfaceBase* self) {
    ConstructDatabaseProvider(self, __func__);
}

void APS5_VABI _ZN7WebCore16DatabaseProviderD0Ev(RefCountedInterfaceBase* self) {
    FastDeletingDestructor(reinterpret_cast<InterfaceBase*>(self));
}

void APS5_VABI _ZN3WTF18FunctionDispatcherC2Ev(InterfaceBase* self) {
    if (IsFunctionDispatcherRefCounted()) ConstructRefCounted(reinterpret_cast<RefCountedInterfaceBase*>(self), RefCountedFunctionDispatcherTable.slots, __func__, __func__);
    else Install(self, FunctionDispatcherTable.slots, __func__, __func__);
}

void APS5_VABI _ZN3WTF18FunctionDispatcherD0Ev(InterfaceBase* self) {
    if (IsFunctionDispatcherRefCounted()) FastDeletingDestructor(self);
    else GlobalDeletingDestructor(self);
}

void APS5_VABI _ZN3JSC12HeapAnalyzerC2Ev(InterfaceBase* self) {
    Install(self, HeapAnalyzerTable.slots, "JSC::HeapAnalyzer::HeapAnalyzer", __func__);
}

void APS5_VABI _ZN3JSC12HeapAnalyzerC2ERKS0_(InterfaceBase* self, const InterfaceBase* other) {
    CopyInstall(self, other, HeapAnalyzerTable.slots, "JSC::HeapAnalyzer::HeapAnalyzer", __func__);
}

void APS5_VABI _ZN3JSC12HeapAnalyzerD0Ev(InterfaceBase* self) {
    GlobalDeletingDestructor(self);
}

void APS5_VABI _ZN3JSC12HeapAnalyzerD1Ev(InterfaceBase* self) {
    EmptyDestructor(self);
}

void APS5_VABI _ZN7WebCore21MediaRecorderProviderC1Ev(InterfaceBase* self) {
    Install(self, MediaRecorderProviderTable.slots, "WebCore::MediaRecorderProvider::MediaRecorderProvider", __func__);
}

void APS5_VABI _ZN7WebCore21MediaRecorderProviderC2Ev(InterfaceBase* self) {
    Install(self, MediaRecorderProviderTable.slots, "WebCore::MediaRecorderProvider::MediaRecorderProvider", __func__);
}

void APS5_VABI _ZN7WebCore21MediaRecorderProviderC1ERKS0_(InterfaceBase* self, const InterfaceBase* other) {
    CopyInstall(self, other, MediaRecorderProviderTable.slots, "WebCore::MediaRecorderProvider::MediaRecorderProvider", __func__);
}

void APS5_VABI _ZN7WebCore21MediaRecorderProviderC2ERKS0_(InterfaceBase* self, const InterfaceBase* other) {
    CopyInstall(self, other, MediaRecorderProviderTable.slots, "WebCore::MediaRecorderProvider::MediaRecorderProvider", __func__);
}

void APS5_VABI _ZN7Nicosia16SceneIntegration6ClientC2Ev(InterfaceBase* self) {
    Install(self, SceneIntegrationClientTable.slots, "Nicosia::SceneIntegration::Client::Client", __func__);
}

void APS5_VABI _ZN7Nicosia16SceneIntegration6ClientC2ERKS1_(InterfaceBase* self, const InterfaceBase* other) {
    CopyInstall(self, other, SceneIntegrationClientTable.slots, "Nicosia::SceneIntegration::Client::Client", __func__);
}

void APS5_VABI _ZN7Nicosia16SceneIntegration6ClientD0Ev(InterfaceBase* self) {
    GlobalDeletingDestructor(self);
}

void APS5_VABI _ZN7Nicosia16SceneIntegration6ClientD1Ev(InterfaceBase* self) {
    EmptyDestructor(self);
}

void APS5_VABI _ZN7Nicosia16SceneIntegration6ClientD2Ev(InterfaceBase* self) {
    EmptyDestructor(self);
}

}
