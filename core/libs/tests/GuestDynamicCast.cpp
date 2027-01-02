#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/exceptions/Runtime.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <typeinfo>
#include <tuple>
#include <utility>

struct TypeRecord { const void* vtable; const char* name; const TypeRecord* base; };
struct Vtable { std::intptr_t offsetToTop; const TypeRecord* type; const void* first; };
struct Object { const void* vtable; };
struct Source { virtual ~Source() = default; };
struct Side { virtual ~Side() = default; };
struct Native : Side, Source {};
struct PrivateNative : private Source { virtual ~PrivateNative() = default; };
struct VirtualNative : virtual Source { virtual ~VirtualNative() = default; };
struct BaseRecord { const void* type; std::ptrdiff_t flags; };
struct MultipleRecord { const void* vtable; const char* name; unsigned flags; unsigned count; BaseRecord bases[3]; };
struct UpcastResult { const void* destination; int path; int sourceDetails; const TypeRecord* baseType; };
struct DynamicCastResult { const void* destination; int wholeToDestination; int wholeToSource; int destinationToSource; int wholeDetails; };

extern "C" {
extern const unsigned char _ZTVN10__cxxabiv117__class_type_infoE_nid_postfix[];
extern const unsigned char _ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix[];
extern const unsigned char _ZTVN10__cxxabiv121__vmi_class_type_infoE_nid_postfix[];
extern const LibcException::TypeRecord _ZTINSt3__19basic_iosIcNS_11char_traitsIcEEEE_nid_postfix;
extern const LibcException::MultipleTypeRecord<1> _ZTINSt3__113basic_istreamIcNS_11char_traitsIcEEEE_nid_postfix;
}

namespace {

void Require(bool value) { if (!value) std::abort(); }

void Destroy(void*) {}

const TypeRecord BaseType{_ZTVN10__cxxabiv117__class_type_infoE_nid_postfix + 16, "4Base", nullptr};
const TypeRecord DerivedType{_ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix + 16, "7Derived", &BaseType};
const TypeRecord OtherType{_ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix + 16, "5Other", &BaseType};
const MultipleRecord AmbiguousType{_ZTVN10__cxxabiv121__vmi_class_type_infoE_nid_postfix + 16, "10Ambiguous", 1, 2,
                                   {{&BaseType, (8 << 8) | 2}, {&BaseType, (16 << 8) | 2}}};
const MultipleRecord CrossType{_ZTVN10__cxxabiv121__vmi_class_type_infoE_nid_postfix + 16, "5Cross", 1, 2,
                               {{&BaseType, (8 << 8) | 2}, {&OtherType, (16 << 8) | 2}}};
constexpr std::ptrdiff_t VirtualBaseSlot = -3 * static_cast<std::ptrdiff_t>(sizeof(void*)) * 256;
const MultipleRecord PublicVirtualParent{_ZTVN10__cxxabiv121__vmi_class_type_infoE_nid_postfix + 16, "1L", 2, 1, {{&BaseType, VirtualBaseSlot | 3}}};
const MultipleRecord PrivateVirtualParent{_ZTVN10__cxxabiv121__vmi_class_type_infoE_nid_postfix + 16, "1R", 2, 1, {{&BaseType, VirtualBaseSlot | 1}}};
const MultipleRecord PublicFirstChild{_ZTVN10__cxxabiv121__vmi_class_type_infoE_nid_postfix + 16, "1D", 2, 2, {{&PublicVirtualParent, 2}, {&PrivateVirtualParent, (8 << 8) | 2}}};
const MultipleRecord PrivateFirstChild{_ZTVN10__cxxabiv121__vmi_class_type_infoE_nid_postfix + 16, "1E", 2, 2, {{&PrivateVirtualParent, 2}, {&PublicVirtualParent, (8 << 8) | 2}}};
const MultipleRecord PrivateOnlyChild{_ZTVN10__cxxabiv121__vmi_class_type_infoE_nid_postfix + 16, "1F", 2, 1, {{&PrivateVirtualParent, 2}}};
const MultipleRecord PublicFirstRoot{_ZTVN10__cxxabiv121__vmi_class_type_infoE_nid_postfix + 16, "4RootD", 0, 1, {{&PublicFirstChild, 0}}};
const MultipleRecord PrivateFirstRoot{_ZTVN10__cxxabiv121__vmi_class_type_infoE_nid_postfix + 16, "4RootE", 0, 1, {{&PrivateFirstChild, 0}}};
const MultipleRecord PrivateOnlyRoot{_ZTVN10__cxxabiv121__vmi_class_type_infoE_nid_postfix + 16, "4RootF", 0, 1, {{&PrivateOnlyChild, 0}}};
const TypeRecord SourceOnlyType{_ZTVN10__cxxabiv117__class_type_infoE_nid_postfix + 16, "6Source", nullptr};
const MultipleRecord PublicTargetFirstWhole{_ZTVN10__cxxabiv121__vmi_class_type_infoE_nid_postfix + 16, "1W", 0, 3, {{&DerivedType, 2}, {&DerivedType, 8 << 8}, {&SourceOnlyType, (16 << 8) | 2}}};
const MultipleRecord PrivateTargetFirstWhole{_ZTVN10__cxxabiv121__vmi_class_type_infoE_nid_postfix + 16, "1V", 0, 3, {{&DerivedType, 0}, {&DerivedType, (8 << 8) | 2}, {&SourceOnlyType, (16 << 8) | 2}}};
const MultipleRecord PublicTargetOnlyWhole{_ZTVN10__cxxabiv121__vmi_class_type_infoE_nid_postfix + 16, "1U", 0, 2, {{&DerivedType, 2}, {&SourceOnlyType, (16 << 8) | 2}}};
const Vtable BaseVtable{0, &BaseType, nullptr};
const Vtable DerivedVtable{0, &DerivedType, nullptr};
const MultipleRecord MultipleType{_ZTVN10__cxxabiv121__vmi_class_type_infoE_nid_postfix + 16, "8Multiple", 0, 1,
                                  {{&BaseType, (16 << 8) | 2}}};
const MultipleRecord PrivateType{_ZTVN10__cxxabiv121__vmi_class_type_infoE_nid_postfix + 16, "7Private", 0, 1,
                                 {{&BaseType, 16 << 8}}};
const MultipleRecord VirtualType{_ZTVN10__cxxabiv121__vmi_class_type_infoE_nid_postfix + 16, "7Virtual", 0, 1,
                                 {{&BaseType, (-3 * static_cast<std::ptrdiff_t>(sizeof(void*)) * 256) | 3}}};
const TypeRecord MidType{_ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix + 16, "3Mid", &BaseType};
const TypeRecord MidLeftType{_ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix + 16, "4MidA", &MidType};
const TypeRecord MidRightType{_ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix + 16, "4MidB", &MidType};
const MultipleRecord SharedMidRoot{_ZTVN10__cxxabiv121__vmi_class_type_infoE_nid_postfix + 16, "9SharedMid", 0, 2,
                                   {{&MidLeftType, 2}, {&MidRightType, (8 << 8) | 2}}};

int FindPublic(const TypeRecord* type, std::ptrdiff_t hint, const void* object, const TypeRecord* sourceType,
               const void* source) {
    using Function = int (APS5_VABI *)(const void*, std::ptrdiff_t, const void*, const void*, const void*);
    const auto* table = static_cast<const unsigned char*>(type->vtable);
    Function function;
    std::memcpy(&function, table + 8 * sizeof(void*), sizeof(function));
    return function(type, hint, object, sourceType, source);
}

template<class Result>
bool CallUpcast(const TypeRecord* type, const TypeRecord* destination, const void* object, Result& result) {
    using Function = bool (APS5_VABI *)(const TypeRecord*, const TypeRecord*, const void*, Result&);
    Function function;
    std::memcpy(&function, static_cast<const unsigned char*>(type->vtable) + 6 * sizeof(void*), sizeof(function));
    return function(type, destination, object, result);
}

template<class Result>
bool CallDynamicCast(const TypeRecord* type, const TypeRecord* destination, const void* object,
                     const TypeRecord* source, const void* sourceObject, Result& result, std::ptrdiff_t hint = 0) {
    using Function = bool (APS5_VABI *)(const TypeRecord*, std::ptrdiff_t, int, const TypeRecord*, const void*,
                                        const TypeRecord*, const void*, Result&);
    Function function;
    std::memcpy(&function, static_cast<const unsigned char*>(type->vtable) + 7 * sizeof(void*), sizeof(function));
    return function(type, hint, 6, destination, object, source, sourceObject, result);
}

void CheckLibcxxInputStreamTypes() {
    const auto& ios = _ZTINSt3__19basic_iosIcNS_11char_traitsIcEEEE_nid_postfix;
    const auto& input = _ZTINSt3__113basic_istreamIcNS_11char_traitsIcEEEE_nid_postfix;
    const auto* const base = ios.base;
    Require(base != nullptr && std::strcmp(base->name, "NSt3__18ios_baseE") == 0);
    Require(std::strcmp(ios.name, "NSt3__19basic_iosIcNS_11char_traitsIcEEEE") == 0);
    Require(std::strcmp(input.name, "NSt3__113basic_istreamIcNS_11char_traitsIcEEEE") == 0);
    Require(static_cast<const void*>(base->vtable) == BaseType.vtable);
    Require(static_cast<const void*>(ios.vtable) == DerivedType.vtable);
    Require(static_cast<const void*>(input.vtable) == VirtualType.vtable);
    Require(input.flags == 0 && input.baseCount == 1 && input.bases[0].type == &ios);
    Require(input.bases[0].offsetFlags == (VirtualBaseSlot | 3));

    constexpr auto baseOffset = 2 * static_cast<std::intptr_t>(sizeof(void*));
    const auto dynamicType = reinterpret_cast<std::uintptr_t>(&input);
    const std::array<std::uintptr_t, 4> primary{static_cast<std::uintptr_t>(baseOffset), 0, dynamicType, 0};
    const std::array<std::uintptr_t, 3> secondary{static_cast<std::uintptr_t>(-baseOffset), dynamicType, 0};
    const std::array<const std::uintptr_t*, 3> stream{primary.data() + 3, nullptr, secondary.data() + 2};
    using ClassType = __cxxabiv1::__class_type_info;
    const auto* inputType = reinterpret_cast<const ClassType*>(&input);
    Require(__dynamic_cast_nid_postfix(&stream[2], reinterpret_cast<const ClassType*>(&ios), inputType, -1) == stream.data());
    Require(__dynamic_cast_nid_postfix(&stream[2], reinterpret_cast<const ClassType*>(base), inputType, -1) == stream.data());
}

void CheckMemberPointerCatch() {
    struct Outer { int value; };
    struct Inner : Outer {};
    const auto* table = _ZTVN10__cxxabiv117__class_type_infoE_nid_postfix;
    using Catch = bool (APS5_VABI *)(const std::type_info*, const std::type_info*, void**, unsigned);
    Catch catches;
    std::memcpy(&catches, table + 6 * sizeof(void*), sizeof(catches));
    int Outer::* data = &Outer::value;
    void* object = &data;
    Require(!catches(&typeid(int Outer::*), &typeid(int Inner::*), &object, 0));
    Require(!catches(&typeid(Outer Outer::*), &typeid(Inner Outer::*), &object, 0));
    Require(catches(&typeid(const int Outer::*), &typeid(int Outer::*), &object, 0) && object == &data);
    Require(!catches(&typeid(int Outer::*), &typeid(const int Outer::*), &object, 0));
    Require(catches(&typeid(int Outer::*), &typeid(std::nullptr_t), &object, 0) && object != &data);
    Require(*static_cast<const std::ptrdiff_t*>(object) == -1);
    Require(catches(&typeid(void (Outer::*)()), &typeid(std::nullptr_t), &object, 0));
    Require(static_cast<const std::ptrdiff_t*>(object)[0] == 0 && static_cast<const std::ptrdiff_t*>(object)[1] == 0);
    const auto& plain = static_cast<const __cxxabiv1::__pointer_to_member_type_info&>(typeid(void (Outer::*)()));
    const struct {
        const void* vtable;
        const char* name;
        unsigned flags;
        const std::type_info* pointee;
        const std::type_info* context;
    } record{*reinterpret_cast<const void* const*>(&plain), "M5OuterDoFvvE", 0x40, plain.__pointee, plain.__context};
    const auto* nothrowing = reinterpret_cast<const std::type_info*>(&record);
    Require(catches(&typeid(void (Outer::*)()), nothrowing, &object, 0));
    Require(!catches(nothrowing, &typeid(void (Outer::*)()), &object, 0));
}

} // namespace

int main() {
    CheckLibcxxInputStreamTypes();
    CheckMemberPointerCatch();
    const Object derived{&DerivedVtable.first};
    const Object base{&BaseVtable.first};
    Require(__dynamic_cast_nid_postfix(&derived, reinterpret_cast<const __cxxabiv1::__class_type_info*>(&BaseType), reinterpret_cast<const __cxxabiv1::__class_type_info*>(&DerivedType), 0) == &derived);
    Require(__dynamic_cast_nid_postfix(&derived, reinterpret_cast<const __cxxabiv1::__class_type_info*>(&BaseType), reinterpret_cast<const __cxxabiv1::__class_type_info*>(&OtherType), 0) == nullptr);
    Require(__dynamic_cast_nid_postfix(&base, reinterpret_cast<const __cxxabiv1::__class_type_info*>(&BaseType), reinterpret_cast<const __cxxabiv1::__class_type_info*>(&DerivedType), 0) == nullptr);
    Require(__dynamic_cast_nid_postfix(nullptr, reinterpret_cast<const __cxxabiv1::__class_type_info*>(&BaseType), reinterpret_cast<const __cxxabiv1::__class_type_info*>(&DerivedType), 0) == nullptr);
    std::array<unsigned char, 32> multipleObject{};
    Require(FindPublic(reinterpret_cast<const TypeRecord*>(&MultipleType), -1, multipleObject.data(), &BaseType,
                       multipleObject.data() + 16) == 6);
    Require(FindPublic(reinterpret_cast<const TypeRecord*>(&MultipleType), -1, multipleObject.data(), &BaseType,
                       multipleObject.data()) == 1);
    Require(FindPublic(reinterpret_cast<const TypeRecord*>(&PrivateType), -1, multipleObject.data(), &BaseType,
                       multipleObject.data() + 16) == 1);
    std::array<std::intptr_t, 4> virtualTable{};
    virtualTable[0] = 16;
    const auto* virtualAddressPoint = virtualTable.data() + 3;
    alignas(std::intptr_t) std::array<unsigned char, 32> virtualObject{};
    *reinterpret_cast<const std::intptr_t**>(virtualObject.data()) = virtualAddressPoint;
    Require(FindPublic(reinterpret_cast<const TypeRecord*>(&VirtualType), -1, virtualObject.data(), &BaseType,
                       virtualObject.data() + 16) == 7);
    Require(FindPublic(reinterpret_cast<const TypeRecord*>(&MultipleType), -3, multipleObject.data(), &BaseType,
                       multipleObject.data() + 16) == 6);
    Require(FindPublic(reinterpret_cast<const TypeRecord*>(&VirtualType), -3, virtualObject.data(), &BaseType,
                       virtualObject.data() + 16) == 1);
    alignas(std::intptr_t) unsigned char instance[32]{};
    UpcastResult upcast{};
    Require(CallUpcast(reinterpret_cast<const TypeRecord*>(&MultipleType), &BaseType, instance, upcast));
    Require(upcast.destination == instance + 16 && upcast.path == 6 &&
            reinterpret_cast<std::uintptr_t>(upcast.baseType) == 1);
    Require(CallUpcast(reinterpret_cast<const TypeRecord*>(&PrivateType), &BaseType, instance, upcast));
    Require(upcast.destination == instance + 16 && upcast.path == 4 &&
            reinterpret_cast<std::uintptr_t>(upcast.baseType) == 1);
    Require(CallUpcast(reinterpret_cast<const TypeRecord*>(&AmbiguousType), &BaseType, instance, upcast));
    Require(upcast.destination == nullptr && upcast.path == 2 && upcast.baseType == nullptr);
    std::intptr_t instanceTable[4]{};
    instanceTable[0] = 16;
    *reinterpret_cast<const std::intptr_t**>(instance) = instanceTable + 3;
    Require(CallUpcast(reinterpret_cast<const TypeRecord*>(&VirtualType), &BaseType, instance, upcast));
    Require(upcast.destination == instance + 16 && upcast.path == 7 && upcast.baseType == &BaseType);
    DynamicCastResult dynamic{};
    dynamic.wholeDetails = 0x10;
    Require(!CallDynamicCast(reinterpret_cast<const TypeRecord*>(&DerivedType), &DerivedType, instance, &BaseType,
                             instance, dynamic));
    Require(dynamic.destination == instance && dynamic.destinationToSource == 6);
    dynamic = {nullptr, 0, 0, 0, 0x10};
    Require(!CallDynamicCast(reinterpret_cast<const TypeRecord*>(&CrossType), &OtherType, instance, &BaseType,
                             instance + 8, dynamic));
    Require(dynamic.destination == instance + 16 && dynamic.destinationToSource == 1);
    dynamic = {nullptr, 0, 0, 0, 0x10};
    Require(!CallDynamicCast(reinterpret_cast<const TypeRecord*>(&PrivateType),
                             reinterpret_cast<const TypeRecord*>(&PrivateType), instance, &BaseType,
                             instance + 16, dynamic));
    Require(dynamic.destination == nullptr);

    const auto asType = [](const MultipleRecord& record) { return reinterpret_cast<const TypeRecord*>(&record); };
    const auto publicToSource = [&](const MultipleRecord& root, const MultipleRecord& child, std::intptr_t leftOffset,
                                    std::intptr_t rightOffset, std::ptrdiff_t leftSlot, std::ptrdiff_t rightSlot) {
        alignas(std::intptr_t) unsigned char whole[32]{};
        std::intptr_t leftTable[4]{leftOffset};
        std::intptr_t rightTable[4]{rightOffset};
        *reinterpret_cast<const std::intptr_t**>(whole + leftSlot) = leftTable + 3;
        *reinterpret_cast<const std::intptr_t**>(whole + rightSlot) = rightTable + 3;
        DynamicCastResult result{nullptr, 0, 0, 0, 0x10};
        Require(!CallDynamicCast(asType(root), asType(child), whole, &BaseType, whole + 16, result, -1));
        return std::pair<bool, bool>{result.destination == whole, (result.destinationToSource & 2) != 0};
    };
    const auto publicFirst = publicToSource(PublicFirstRoot, PublicFirstChild, 16, 8, 0, 8);
    Require(publicFirst.first && publicFirst.second);
    const auto privateFirst = publicToSource(PrivateFirstRoot, PrivateFirstChild, 8, 16, 8, 0);
    Require(privateFirst.first && privateFirst.second);
    const auto privateOnly = publicToSource(PrivateOnlyRoot, PrivateOnlyChild, 0, 16, 8, 0);
    Require(!privateOnly.first && !privateOnly.second);

    const auto ambiguousDestination = [&](const MultipleRecord& whole) {
        alignas(std::intptr_t) unsigned char complete[32]{};
        DynamicCastResult result{nullptr, 0, 0, 0, 0x10};
        const bool ambiguous = CallDynamicCast(asType(whole), &DerivedType, complete, &SourceOnlyType, complete + 16, result, -1);
        return std::tuple<bool, bool, int>{ambiguous, result.destination == nullptr, result.wholeToDestination};
    };
    const auto publicFirstTargets = ambiguousDestination(PublicTargetFirstWhole);
    Require(std::get<0>(publicFirstTargets) && std::get<1>(publicFirstTargets) && std::get<2>(publicFirstTargets) == 2);
    const auto privateFirstTargets = ambiguousDestination(PrivateTargetFirstWhole);
    Require(std::get<0>(privateFirstTargets) && std::get<1>(privateFirstTargets) && std::get<2>(privateFirstTargets) == 2);
    const auto onlyPublicTarget = ambiguousDestination(PublicTargetOnlyWhole);
    Require(!std::get<0>(onlyPublicTarget) && !std::get<1>(onlyPublicTarget));

    alignas(std::intptr_t) unsigned char sharedMid[32]{};
    DynamicCastResult leftMid{nullptr, 0, 0, 0, 0x10};
    Require(!CallDynamicCast(asType(SharedMidRoot), &MidType, sharedMid, &BaseType, sharedMid, leftMid, -1));
    Require(leftMid.destination == sharedMid);
    DynamicCastResult rightMid{nullptr, 0, 0, 0, 0x10};
    Require(!CallDynamicCast(asType(SharedMidRoot), &MidType, sharedMid, &BaseType, sharedMid + 8, rightMid, -1));
    Require(rightMid.destination == sharedMid + 8);

    void* object = __cxa_allocate_exception_nid_postfix(16);
    auto* type = reinterpret_cast<std::type_info*>(const_cast<TypeRecord*>(&DerivedType));
    LibcException::Header* header = __cxa_init_primary_exception_nid_postfix(object, type, Destroy);
    Require(header == LibcException::FromObject(object));
    Require(header->type == type && header->destructor == Destroy && header->adjusted == object);
    __cxa_free_exception_nid_postfix(object);
}
