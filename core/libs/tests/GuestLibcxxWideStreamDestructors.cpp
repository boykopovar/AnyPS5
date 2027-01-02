#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/LibcxxIosInit.hpp"
#include "prx/libc/include/LibcxxStreamVtables.hpp"
#include "prx/libc/include/LibcxxWideStreams.hpp"
#include "prx/libc/include/MallocManagedSize.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>

namespace {

using Destructor = void (APS5_VABI*)(void*);

struct Destructors {
    const LibcException::MultipleTypeRecord<1>* type;
    const char* name;
    std::size_t iosOffset;
    Destructor complete;
    Destructor deleting;
    Destructor completeThunk;
    Destructor deletingThunk;
    void (APS5_VABI* base)(void*, const void*);
};

const std::array<Destructors, 2> streams{{
    {&_ZTINSt3__113basic_istreamIwNS_11char_traitsIwEEEE_nid_postfix, "NSt3__113basic_istreamIwNS_11char_traitsIwEEEE", 0x10,
     _ZNSt3__113basic_istreamIwNS_11char_traitsIwEEED1Ev_nid_postfix, _ZNSt3__113basic_istreamIwNS_11char_traitsIwEEED0Ev_nid_postfix,
     _ZTv0_n24_NSt3__113basic_istreamIwNS_11char_traitsIwEEED1Ev_nid_postfix, _ZTv0_n24_NSt3__113basic_istreamIwNS_11char_traitsIwEEED0Ev_nid_postfix,
     _ZNSt3__113basic_istreamIwNS_11char_traitsIwEEED2Ev_nid_postfix},
    {&_ZTINSt3__113basic_ostreamIwNS_11char_traitsIwEEEE_nid_postfix, "NSt3__113basic_ostreamIwNS_11char_traitsIwEEEE", 0x8,
     _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEED1Ev_nid_postfix, _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEED0Ev_nid_postfix,
     _ZTv0_n24_NSt3__113basic_ostreamIwNS_11char_traitsIwEEED1Ev_nid_postfix, _ZTv0_n24_NSt3__113basic_ostreamIwNS_11char_traitsIwEEED0Ev_nid_postfix,
     _ZNSt3__113basic_ostreamIwNS_11char_traitsIwEEED2Ev_nid_postfix},
}};

constexpr std::size_t IosSize = 0x98;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "check failed at line %u\n", location.line());
    std::abort();
}

std::uint64_t BytesInUse() {
    MallocManagedSize stats{};
    stats.size = sizeof(stats);
    stats.version = 1;
    Require(malloc_stats_fast_nid_postfix(&stats) == 0);
    return stats.currentInuseSize;
}

void* erased = nullptr;
int erasures = 0;

void APS5_VABI CountErasures(int event, void* ios, int index) {
    Require(event == 0 && index == 7);
    erased = ios;
    ++erasures;
}

struct Vtables {
    std::array<std::int64_t, 4> primary;
    std::array<std::int64_t, 4> secondary;
};

void* Build(std::byte* stream, const Destructors& methods, Vtables& tables) {
    std::memset(stream, 0xa5, methods.iosOffset + IosSize);
    const auto offset = static_cast<std::int64_t>(methods.iosOffset);
    const auto type = reinterpret_cast<std::int64_t>(methods.type);
    tables = {{offset, 0, type, 0}, {-offset, -offset, type, 0}};
    auto* const ios = stream + methods.iosOffset;
    _ZNSt3__18ios_base4initEPv_nid_postfix(ios, nullptr);
    auto& base = *reinterpret_cast<GuestLocale::LibcxxIosBase*>(ios);
    *reinterpret_cast<const void**>(stream) = tables.primary.data() + 3;
    base.vtable = tables.secondary.data() + 3;
    auto* const callbacks = static_cast<GuestLocale::LibcxxIosCallback*>(malloc_nid_postfix(sizeof(GuestLocale::LibcxxIosCallback)));
    auto* const indexes = static_cast<int*>(malloc_nid_postfix(sizeof(int)));
    *callbacks = CountErasures;
    *indexes = 7;
    base.callbacks = callbacks;
    base.callbackIndexes = indexes;
    base.callbackCount = base.callbackCapacity = 1;
    erased = nullptr;
    erasures = 0;
    return ios;
}

void TestDestructors(const Destructors& methods) {
    const auto before = BytesInUse();
    alignas(16) std::array<std::byte, 0x10 + IosSize> storage{};
    Vtables tables{};
    for (const bool thunk : {false, true}) {
        auto* const ios = Build(storage.data(), methods, tables);
        const auto unchanged = storage;
        methods.base(storage.data(), nullptr);
        Require(erasures == 0 && storage == unchanged);
        if (thunk) methods.completeThunk(ios);
        else methods.complete(storage.data());
        Require(erasures == 1 && erased == ios && BytesInUse() == before);

        auto* const allocated = static_cast<std::byte*>(_Znwm_nid_postfix(methods.iosOffset + IosSize));
        auto* const allocatedIos = Build(allocated, methods, tables);
        if (thunk) methods.deletingThunk(allocatedIos);
        else methods.deleting(allocated);
        Require(erasures == 1 && erased == allocatedIos && BytesInUse() == before);
    }
    auto* const ios = Build(storage.data(), methods, tables);
    _ZNSt3__19basic_iosIwNS_11char_traitsIwEEED2Ev_nid_postfix(ios);
    Require(erasures == 1 && erased == ios && BytesInUse() == before);
}

void TestTypeInfo(const Destructors& methods) {
    const auto& type = *methods.type;
    const auto& narrow = _ZTINSt3__113basic_istreamIcNS_11char_traitsIcEEEE_nid_postfix;
    Require(std::strcmp(type.name, methods.name) == 0);
    Require(type.vtable == narrow.vtable && type.flags == 0 && type.baseCount == 1 && type.bases[0].offsetFlags == narrow.bases[0].offsetFlags);
    const auto* const ios = type.bases[0].type;
    Require(ios == streams[0].type->bases[0].type && std::strcmp(ios->name, "NSt3__19basic_iosIwNS_11char_traitsIwEEEE") == 0);
    Require(ios->vtable == narrow.bases[0].type->vtable && ios->base == narrow.bases[0].type->base);

    alignas(16) std::array<std::byte, 0x10 + IosSize> storage{};
    Vtables tables{};
    auto* const object = Build(storage.data(), methods, tables);
    using ClassType = __cxxabiv1::__class_type_info;
    const auto cast = [&](const void* to) {
        return __dynamic_cast_nid_postfix(object, reinterpret_cast<const ClassType*>(ios), static_cast<const ClassType*>(to), -1);
    };
    Require(cast(&type) == storage.data() && cast(&narrow) == nullptr);
    methods.complete(storage.data());
}

void TestInvalid(const Destructors& methods) {
    for (const auto destroy : {methods.completeThunk, methods.deletingThunk}) {
        const void* vtable = nullptr;
        bool thrown = false;
        try {
            destroy(&vtable);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        Require(thrown);
    }
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    for (const auto& methods : streams) {
        TestDestructors(methods);
        TestTypeInfo(methods);
        TestInvalid(methods);
    }
    std::puts("libc++ wide stream destructor tests passed");
    return 0;
}
