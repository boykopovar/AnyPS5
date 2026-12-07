#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/LibcxxWeakCount.hpp"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cxxabi.h>
#include <typeinfo>

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "%s\n", message);
    std::abort();
}

void CheckTypeInfo() {
    const auto* type = reinterpret_cast<const __cxxabiv1::__vmi_class_type_info*>(&_ZTINSt3__119__shared_weak_countE_nid_postfix);
    const auto* addressPoint = *reinterpret_cast<const std::type_info* const* const*>(type);
    Require(std::strcmp(addressPoint[-1]->name(), "N10__cxxabiv121__vmi_class_type_infoE") == 0 &&
            std::strcmp(type->name(), "NSt3__119__shared_weak_countE") == 0,
            "weak control block has incorrect guest VMI RTTI");
    Require(type->__flags == 0 && type->__base_count == 1 &&
            type->__base_info[0].__offset_flags == 0 &&
            std::strcmp(type->__base_info[0].__base_type->name(), "NSt3__114__shared_countE") == 0,
            "weak control block RTTI must describe one private base at offset zero");
}

void APS5_VABI UnexpectedCallback(void*) {
    std::abort();
}

}

int main() {
    CheckTypeInfo();
    using VirtualCall = void (APS5_VABI*)(void*);
    constexpr std::array<VirtualCall, 5> Vtable{
        UnexpectedCallback, UnexpectedCallback, UnexpectedCallback, UnexpectedCallback, UnexpectedCallback,
    };
    LibcxxWeakCount block{Vtable.data(), 3, 2};
    Require(_ZNKSt3__119__shared_weak_count13__get_deleterERKSt9type_info_nid_postfix(&block, &typeid(int)) == nullptr,
            "base control block must report no custom deleter");
    _ZNSt3__119__shared_weak_countD2Ev_nid_postfix(&block);
    _ZNSt3__114__shared_countD2Ev_nid_postfix(&block);
    Require(block.sharedOwners == 3 && block.weakOwners == 2 && block.vtable == Vtable.data(),
            "base destructors must preserve the derived control block's state");
    std::puts("libc++ shared control-block ABI checks passed");
    return 0;
}
