#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/LibcxxIosInit.hpp"
#include "prx/libc/include/LibcxxIstreamDestructors.hpp"
#include "prx/libc/include/LibcxxStreamVtables.hpp"
#include "prx/libc/include/LibcxxStringstream.hpp"
#include "prx/libc/include/MallocManagedSize.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <utility>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "check failed at line %u\n", location.line());
    std::abort();
}

struct Ios;
using Callback = void (APS5_VABI*)(int, Ios*, int);

struct Ios {
    const std::int64_t* vtable{};
    std::uint32_t flags{};
    std::int64_t precision{};
    std::int64_t width{};
    std::uint32_t state{};
    std::uint32_t exceptions{};
    void* buffer{};
    void* locale{};
    Callback* callbacks{};
    int* callbackIndexes{};
    std::uint64_t callbackCount{};
    std::uint64_t callbackCapacity{};
    void* integers{};
    std::uint64_t integerCount{};
    std::uint64_t integerCapacity{};
    void* pointers{};
    std::uint64_t pointerCount{};
    std::uint64_t pointerCapacity{};
    void* tie{};
    int fill{};
};

struct Istream {
    const std::int64_t* vtable{};
    std::int64_t lastCount{};
    Ios ios{};
};

static_assert(offsetof(Istream, ios) == 0x10 && sizeof(Istream) == 0xa8);

struct Iostream {
    const void* vtable{};
    std::int64_t lastCount{};
    const void* ostreamVtable{};
    Ios ios{};
};

static_assert(offsetof(Iostream, ostreamVtable) == 0x10 && offsetof(Iostream, ios) == 0x18 && sizeof(Iostream) == 0xb0);

const auto& iostreamType = _ZTINSt3__114basic_iostreamIcNS_11char_traitsIcEEEE_nid_postfix;

constinit const GuestLocale::StringstreamVtable iostreamTable{
    0x18,
    {0, &iostreamType,
     {_ZNSt3__114basic_iostreamIcNS_11char_traitsIcEEED1Ev_nid_postfix,
      _ZNSt3__114basic_iostreamIcNS_11char_traitsIcEEED0Ev_nid_postfix}},
    0x08,
    {-0x10, &iostreamType,
     {_ZThn16_NSt3__114basic_iostreamIcNS_11char_traitsIcEEED1Ev_nid_postfix,
      _ZThn16_NSt3__114basic_iostreamIcNS_11char_traitsIcEEED0Ev_nid_postfix}},
    -0x18,
    {-0x18, &iostreamType,
     {_ZTv0_n24_NSt3__114basic_iostreamIcNS_11char_traitsIcEEED1Ev_nid_postfix,
      _ZTv0_n24_NSt3__114basic_iostreamIcNS_11char_traitsIcEEED0Ev_nid_postfix}},
};

constexpr std::array<std::int64_t, 4> istreamVtable{0x10, 0, 0, 0};
constexpr std::array<std::int64_t, 4> iosVtable{-0x10, -0x10, 0, 0};

Ios* erased = nullptr;
int erasures = 0;

void APS5_VABI CountErasures(int event, Ios* ios, int index) {
    Require(event == 0 && index == 7);
    erased = ios;
    ++erasures;
}

void InitIos(Ios& ios) {
    _ZNSt3__18ios_base4initEPv_nid_postfix(&ios, nullptr);
    ios.callbacks = static_cast<Callback*>(malloc_nid_postfix(sizeof(Callback)));
    ios.callbackIndexes = static_cast<int*>(malloc_nid_postfix(sizeof(int)));
    *ios.callbacks = CountErasures;
    *ios.callbackIndexes = 7;
    ios.callbackCount = ios.callbackCapacity = 1;
    erased = nullptr;
    erasures = 0;
}

void Build(Istream& stream) {
    std::memset(static_cast<void*>(&stream), 0xa5, sizeof(stream));
    stream.vtable = istreamVtable.data() + 3;
    InitIos(stream.ios);
    stream.ios.vtable = iosVtable.data() + 3;
}

void Build(Iostream& stream) {
    std::memset(static_cast<void*>(&stream), 0xa5, sizeof(stream));
    stream.vtable = &iostreamTable.primary.destructors;
    stream.ostreamVtable = &iostreamTable.ostream.destructors;
    InitIos(stream.ios);
    stream.ios.vtable = reinterpret_cast<const std::int64_t*>(&iostreamTable.ios.destructors);
}

void RequireErased(const Ios* ios) {
    Require(erased == ios && erasures == 1);
}

void TestBaseDestructors() {
    Istream stream;
    Build(stream);
    std::array<std::byte, sizeof(Istream)> before;
    std::memcpy(before.data(), &stream, sizeof(stream));
    const std::array<const void*, 4> vtables{};
    _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEED2Ev_nid_postfix(&stream, vtables.data());
    _ZNSt3__114basic_iostreamIcNS_11char_traitsIcEEED2Ev_nid_postfix(&stream, vtables.data());
    Require(erasures == 0 && std::memcmp(before.data(), &stream, sizeof(stream)) == 0);
    _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEED1Ev_nid_postfix(&stream);
    RequireErased(&stream.ios);
}

void TestCompleteDestructors() {
    Istream stream;
    Build(stream);
    _ZTv0_n24_NSt3__113basic_istreamIcNS_11char_traitsIcEEED1Ev_nid_postfix(&stream.ios);
    RequireErased(&stream.ios);
}

std::uint64_t BytesInUse() {
    MallocManagedSize stats{};
    stats.size = sizeof(stats);
    stats.version = 1;
    Require(malloc_stats_fast_nid_postfix(&stats) == 0);
    return stats.currentInuseSize;
}

void TestDeletingDestructors() {
    for (const bool thunk : {false, true}) {
        const auto before = BytesInUse();
        auto* const stream = static_cast<Istream*>(_Znwm_nid_postfix(sizeof(Istream)));
        Build(*stream);
        auto* const ios = &stream->ios;
        Require(BytesInUse() > before);
        if (thunk) _ZTv0_n24_NSt3__113basic_istreamIcNS_11char_traitsIcEEED0Ev_nid_postfix(ios);
        else _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEED0Ev_nid_postfix(stream);
        RequireErased(ios);
        Require(BytesInUse() == before);
    }
}

void TestExportedVtable() {
    const auto& table = _ZTVNSt3__113basic_istreamIcNS_11char_traitsIcEEEE_nid_postfix;
    const auto& streamType = _ZTINSt3__113basic_istreamIcNS_11char_traitsIcEEEE_nid_postfix;
    const auto& iosType = _ZTINSt3__19basic_iosIcNS_11char_traitsIcEEEE_nid_postfix;
    const auto* bytes = reinterpret_cast<const std::byte*>(&table);
    Require(sizeof(table) == 0x50 && table.iosOffset == 0x10);
    Require(reinterpret_cast<const std::byte*>(&table.primary.destructors) - bytes == 0x18);
    Require(reinterpret_cast<const std::byte*>(&table.secondary.destructors) - bytes == 0x40);
    Require(table.primary.offsetToTop == 0 && table.primary.type == &streamType);
    Require(table.iosVcallOffset == -0x10 && table.secondary.offsetToTop == -0x10);
    Require(table.secondary.type == &streamType);

    const auto install = [&](Istream& stream) {
        Build(stream);
        stream.vtable = reinterpret_cast<const std::int64_t*>(&table.primary.destructors);
        stream.ios.vtable = reinterpret_cast<const std::int64_t*>(&table.secondary.destructors);
    };

    for (const bool throughIos : {false, true}) {
        Istream stackStream;
        install(stackStream);
        using ClassType = __cxxabiv1::__class_type_info;
        Require(__dynamic_cast_nid_postfix(
            &stackStream.ios, reinterpret_cast<const ClassType*>(&iosType),
            reinterpret_cast<const ClassType*>(&streamType), -1) == &stackStream);

        const auto& addressPoint = throughIos ? table.secondary.destructors : table.primary.destructors;
        addressPoint.complete(throughIos ? static_cast<void*>(&stackStream.ios) : &stackStream);
        RequireErased(&stackStream.ios);

        const auto before = BytesInUse();
        auto* stream = static_cast<Istream*>(_Znwm_nid_postfix(sizeof(Istream)));
        install(*stream);
        auto* ios = &stream->ios;
        addressPoint.deleting(throughIos ? static_cast<void*>(ios) : stream);
        RequireErased(ios);
        Require(BytesInUse() == before);
    }
}

void TestIostreamDestructors() {
    Iostream local;
    const auto entries = [](Iostream& stream) {
        return std::array<std::pair<void*, const GuestLocale::StreamDestructors*>, 3>{{
            {&stream, &iostreamTable.primary.destructors},
            {&stream.ostreamVtable, &iostreamTable.ostream.destructors},
            {&stream.ios, &iostreamTable.ios.destructors},
        }};
    };
    for (std::size_t entry = 0; entry < 3; ++entry) {
        const auto before = BytesInUse();
        Build(local);
        const auto [address, destructors] = entries(local)[entry];
        destructors->complete(address);
        RequireErased(&local.ios);
        Require(BytesInUse() == before);

        auto* const stream = static_cast<Iostream*>(_Znwm_nid_postfix(sizeof(Iostream)));
        Build(*stream);
        auto* const ios = &stream->ios;
        const auto [heapAddress, heapDestructors] = entries(*stream)[entry];
        heapDestructors->deleting(heapAddress);
        RequireErased(ios);
        Require(BytesInUse() == before);
    }
}

void TestIostreamType() {
    const auto& istreamType = _ZTINSt3__113basic_istreamIcNS_11char_traitsIcEEEE_nid_postfix;
    const auto& ostreamType = _ZTINSt3__113basic_ostreamIcNS_11char_traitsIcEEEE_nid_postfix;
    const auto& iosType = _ZTINSt3__19basic_iosIcNS_11char_traitsIcEEEE_nid_postfix;
    Require(std::strcmp(iostreamType.name, "NSt3__114basic_iostreamIcNS_11char_traitsIcEEEE") == 0);
    using ClassType = __cxxabiv1::__class_type_info;
    const auto type = [](const auto& record) { return reinterpret_cast<const ClassType*>(&record); };
    Iostream stream;
    Build(stream);
    Require(__dynamic_cast_nid_postfix(&stream.ios, type(iosType), type(iostreamType), -1) == &stream);
    Require(__dynamic_cast_nid_postfix(&stream.ostreamVtable, type(ostreamType), type(iostreamType), -1) == &stream);
    Require(__dynamic_cast_nid_postfix(&stream.ostreamVtable, type(ostreamType), type(istreamType), -1) == &stream);
    Require(__dynamic_cast_nid_postfix(&stream, type(istreamType), type(ostreamType), -1) == &stream.ostreamVtable);
    iostreamTable.primary.destructors.complete(&stream);
    RequireErased(&stream.ios);
}

void TestInvalid() {
    for (const auto destroy : {_ZTv0_n24_NSt3__113basic_istreamIcNS_11char_traitsIcEEED0Ev_nid_postfix, _ZTv0_n24_NSt3__113basic_istreamIcNS_11char_traitsIcEEED1Ev_nid_postfix,
                               _ZTv0_n24_NSt3__114basic_iostreamIcNS_11char_traitsIcEEED0Ev_nid_postfix, _ZTv0_n24_NSt3__114basic_iostreamIcNS_11char_traitsIcEEED1Ev_nid_postfix}) {
        const std::int64_t* vtable = nullptr;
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
    TestBaseDestructors();
    TestCompleteDestructors();
    TestDeletingDestructors();
    TestExportedVtable();
    TestIostreamDestructors();
    TestIostreamType();
    TestInvalid();
    std::puts("libc++ istream and iostream destructor tests passed");
    return 0;
}
