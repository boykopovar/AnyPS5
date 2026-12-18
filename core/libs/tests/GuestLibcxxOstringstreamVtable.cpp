#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/LibcxxIosInit.hpp"
#include "prx/libc/include/LibcxxStreamVtables.hpp"
#include "prx/libc/include/LibcxxOstringstreamVtable.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <source_location>

extern "C" {
extern const void* const _ZTVN10__cxxabiv117__class_type_infoE_nid_postfix[];
}

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "check failed at line %u\n", location.line());
    std::abort();
}

struct GuestStringbuf {
    const void* vtable = nullptr;
    GuestLocale::LibcxxLocale locale{};
    char* getStart = nullptr;
    char* getCurrent = nullptr;
    char* getEnd = nullptr;
    char* putStart = nullptr;
    char* putCurrent = nullptr;
    char* putEnd = nullptr;
    std::array<unsigned char, 24> storage{};
    char* highWater = nullptr;
    std::uint32_t mode = 0x10;
    std::uint32_t padding = 0;
};

using Callback = void (APS5_VABI*)(int event, void* stream, int index);

struct GuestBasicIos {
    const void* vtable = nullptr;
    std::uint32_t flags = 0;
    std::int64_t precision = 0;
    std::int64_t width = 0;
    std::uint32_t state = 0;
    std::uint32_t exceptions = 0;
    void* buffer = nullptr;
    GuestLocale::LibcxxLocale locale{};
    const Callback* callbacks = nullptr;
    const int* callbackIndexes = nullptr;
    std::uint64_t callbackCount = 0;
    std::uint64_t callbackCapacity = 0;
    void* integers = nullptr;
    std::uint64_t integerCount = 0;
    std::uint64_t integerCapacity = 0;
    void* pointers = nullptr;
    std::uint64_t pointerCount = 0;
    std::uint64_t pointerCapacity = 0;
    void* tie = nullptr;
    std::int32_t fill = -1;
    std::uint32_t fillPadding = 0;
};

struct GuestOstringstream {
    const void* vtable = nullptr;
    GuestStringbuf stringbuf{};
    GuestBasicIos ios{};
};

static_assert(offsetof(GuestOstringstream, stringbuf) == 0x08);
static_assert(offsetof(GuestOstringstream, ios) == 0x70);
static_assert(sizeof(GuestOstringstream) == 0x108);

struct LocalClassTypeInfo {
    const void* const* vtable;
    const char* name;
};

int eraseCallbackHits = 0;
const void* observedIosVtable = nullptr;

void APS5_VABI EraseCallback(int event, void* stream, int index) {
    Require(event == 0 && index == 9);
    ++eraseCallbackHits;
    observedIosVtable = *static_cast<const void* const*>(stream);
}

void InstallLongString(GuestStringbuf& sb) {
    constexpr std::uint64_t Allocation = 32;
    auto* data = static_cast<char*>(_Znwm_nid_postfix(Allocation));
    std::memcpy(data, "long-output-payload-for-teardown", 32);
    const std::uint64_t flagged = Allocation | 1;
    const std::uint64_t size = 31;
    std::memcpy(sb.storage.data(), &flagged, sizeof(flagged));
    std::memcpy(sb.storage.data() + 8, &size, sizeof(size));
    std::memcpy(sb.storage.data() + 16, &data, sizeof(data));
}

void ConstructStream(GuestOstringstream& stream) {
    const auto& vtt = _ZTTNSt3__119basic_ostringstreamIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix;
    stream.vtable = vtt[1];
    stream.ios.vtable = vtt[2];
    _ZNSt3__18ios_base4initEPv_nid_postfix(&stream.ios, &stream.stringbuf);
    _ZNSt3__16localeC1Ev_nid_postfix(&stream.stringbuf.locale);
    stream.vtable = vtt[0];
    stream.ios.vtable = vtt[3];
}

void TestVtableVttAndDynamicCast() {
    const auto& table = _ZTVNSt3__119basic_ostringstreamIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix;
    const auto& vtt = _ZTTNSt3__119basic_ostringstreamIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix;
    Require(table.iosOffset == 0x70);
    Require(table.primary.offsetToTop == 0);
    Require(table.iosVcallOffset == -0x70);
    Require(table.secondary.offsetToTop == -0x70);
    Require(table.primary.type == table.secondary.type);
    Require(vtt[0] == &table.primary.destructors);
    Require(vtt[3] == &table.secondary.destructors);
    Require(vtt[1] != nullptr && vtt[2] != nullptr);
    Require(vtt[1] != vtt[0] && vtt[2] != vtt[3]);

    const auto* typeRecord = static_cast<const LibcException::TypeRecord*>(table.primary.type);
    Require(std::strcmp(typeRecord->name, "NSt3__119basic_ostringstreamIcNS_11char_traitsIcEENS_9allocatorIcEEEE") == 0);
    Require(typeRecord->base != nullptr);
    Require(std::strcmp(typeRecord->base->name, "NSt3__113basic_ostreamIcNS_11char_traitsIcEEEE") == 0);

    GuestOstringstream stream{};
    ConstructStream(stream);

    const LocalClassTypeInfo iosBaseQuery {
        _ZTVN10__cxxabiv117__class_type_infoE_nid_postfix + 2,
        "NSt3__18ios_baseE",
    };
    const auto* ostreamType = reinterpret_cast<const __cxxabiv1::__class_type_info*>(typeRecord->base);
    const auto* ostringstreamType = reinterpret_cast<const __cxxabiv1::__class_type_info*>(typeRecord);
    const auto* iosBaseType = reinterpret_cast<const __cxxabiv1::__class_type_info*>(&iosBaseQuery);

    Require(__dynamic_cast_nid_postfix(&stream, ostreamType, ostringstreamType, 0) == &stream);
    Require(__dynamic_cast_nid_postfix(&stream.ios, iosBaseType, ostringstreamType, -1) == &stream);
    Require(__dynamic_cast_nid_postfix(&stream.ios, iosBaseType, ostreamType, -1) == &stream);

    const auto* destructors = static_cast<const GuestLocale::OstringstreamDestructors*>(stream.vtable);
    destructors->complete(&stream);
}

void TestCompleteAndVirtualDestruction() {
    GuestOstringstream stream{};
    ConstructStream(stream);
    InstallLongString(stream.stringbuf);

    auto* callbacks = static_cast<Callback*>(malloc_nid_postfix(sizeof(Callback)));
    auto* indexes = static_cast<int*>(malloc_nid_postfix(sizeof(int)));
    callbacks[0] = EraseCallback;
    indexes[0] = 9;
    stream.ios.callbacks = callbacks;
    stream.ios.callbackIndexes = indexes;
    stream.ios.callbackCount = 1;
    stream.ios.callbackCapacity = 1;

    eraseCallbackHits = 0;
    observedIosVtable = nullptr;
    const auto* iosDestructors = static_cast<const GuestLocale::OstringstreamDestructors*>(stream.ios.vtable);
    iosDestructors->complete(&stream.ios);
    Require(eraseCallbackHits == 1);
    Require(observedIosVtable == &_ZTVNSt3__18ios_baseE_nid_postfix.destructors);
}

void TestDeletingDestructors() {
    auto* primaryStream = static_cast<GuestOstringstream*>(_Znwm_nid_postfix(sizeof(GuestOstringstream)));
    new (primaryStream) GuestOstringstream{};
    ConstructStream(*primaryStream);
    InstallLongString(primaryStream->stringbuf);
    const auto* primaryDestructors = static_cast<const GuestLocale::OstringstreamDestructors*>(primaryStream->vtable);
    primaryDestructors->deleting(primaryStream);

    auto* virtualStream = static_cast<GuestOstringstream*>(_Znwm_nid_postfix(sizeof(GuestOstringstream)));
    new (virtualStream) GuestOstringstream{};
    ConstructStream(*virtualStream);
    InstallLongString(virtualStream->stringbuf);
    const auto* secondaryDestructors = static_cast<const GuestLocale::OstringstreamDestructors*>(virtualStream->ios.vtable);
    secondaryDestructors->deleting(&virtualStream->ios);
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    TestVtableVttAndDynamicCast();
    TestCompleteAndVirtualDestruction();
    TestDeletingDestructors();
    return 0;
}
