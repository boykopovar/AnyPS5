#include "prx/libSceLibcInternal/include/StreamDestructors.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <exception>
#include <stdexcept>
#include <new>

extern "C" {
extern GuestLocale::Implementation* _ZSt21_sceLibcClassicLocale_nid_postfix;
}

namespace {

unsigned releases = 0;
void* lastReleased = nullptr;
const char* currentStream = "";

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "libc internal stream destructors: %s: %s\n", currentStream, message);
    std::abort();
}

void* APS5_VABI TestAllocate(std::size_t size) { return std::malloc(size); }
void APS5_VABI TestFree(void* pointer) {
    ++releases;
    lastReleased = pointer;
    std::free(pointer);
}
void* APS5_VABI TestCalloc(std::size_t count, std::size_t size) { return std::calloc(count, size); }
void* APS5_VABI TestReallocate(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
void* APS5_VABI TestAlign(std::size_t, std::size_t size) { return std::malloc(size); }
void* APS5_VABI TestRealign(void* pointer, std::size_t size, std::size_t) { return std::realloc(pointer, size); }
int APS5_VABI TestPosixAlign(void** pointer, std::size_t, std::size_t size) {
    *pointer = std::malloc(size);
    return *pointer ? 0 : 12;
}

template <typename Function>
bool Throws(Function function) {
    try {
        function();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

template <typename Function>
bool ThrowsGuestFault(Function function, const char* functionName) {
    constexpr const char* suffix = " called with an input the console module faults on";
    try {
        function();
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        const std::size_t length = std::strlen(functionName);
        return std::strncmp(message, functionName, length) == 0
            && std::strncmp(message + length, suffix, std::strlen(suffix)) == 0;
    }
    return false;
}

struct VirtualTable {
    std::ptrdiff_t virtualOffset;
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    std::array<const void*, 2> functions;

    const void* AddressPoint() const { return functions.data(); }
};

static_assert(offsetof(VirtualTable, functions) - offsetof(VirtualTable, virtualOffset) == 24);

template <typename TChar>
struct GuestBasicIos {
    GuestLocale::IosBase base;
    void* streambuf;
    void* tie;
    TChar fill;
};

template <typename TChar>
struct GuestIstream {
    const void* vtable;
    std::int64_t count;
    GuestBasicIos<TChar> ios;
};

template <typename TChar>
struct GuestOstream {
    const void* vtable;
    GuestBasicIos<TChar> ios;
};

template <typename TStream>
struct Guarded {
    std::uint64_t before = 0x12345678;
    TStream stream{};
    std::uint64_t after = 0x87654321;
};

void* NewStreamNode(std::size_t size) {
    void* const node = _Znwm_nid_postfix(size);
    std::memset(node, 0, size);
    return node;
}

void APS5_VABI IgnoreStreamEvent(int, void*, std::int32_t) {}

using Destructor = void (APS5_VABI*)(void*);

struct Exports {
    const char* name;
    Destructor complete;
    Destructor deleting;
    Destructor completeThunk;
    Destructor deletingThunk;
    const char* completeName;
    const char* deletingName;
    const char* completeThunkName;
    const char* deletingThunkName;
};

template <typename TStream>
void Prepare(TStream& stream, const VirtualTable& primary, const VirtualTable& secondary) {
    stream.vtable = primary.AddressPoint();
    stream.ios.base.vtable = secondary.AddressPoint();
    stream.ios.base.locale = &_ZSt21_sceLibcClassicLocale_nid_postfix;
    stream.ios.base.width = 7;
    stream.ios.base.flags = 0x201;
}

template <typename TStream>
TStream* NewStream(const VirtualTable& primary, const VirtualTable& secondary) {
    auto* stream = new (_Znwm_nid_postfix(sizeof(TStream))) TStream{};
    Prepare(*stream, primary, secondary);
    return stream;
}

template <typename TStream>
void CheckStream(const Exports& exports) {
    currentStream = exports.name;
    constexpr std::ptrdiff_t offset = offsetof(TStream, ios);
    const VirtualTable primary{offset, 0, nullptr, {}};
    const VirtualTable secondary{-offset, -offset, nullptr, {}};

    releases = 0;
    Guarded<TStream> object;
    Prepare(object.stream, primary, secondary);
    exports.complete(&object.stream);
    Require(object.stream.ios.base.locale == nullptr, "the complete destructor runs the ios_base destructor on the virtual base");
    Require(object.stream.vtable == primary.AddressPoint(), "the complete destructor leaves the stream's own vtable pointer");
    Require(object.before == 0x12345678 && object.after == 0x87654321, "the complete destructor writes only the stream");
    Require(releases == 0, "the complete destructor frees nothing");

    Guarded<TStream> expected;
    Guarded<TStream> actual;
    Prepare(expected.stream, primary, secondary);
    Prepare(actual.stream, primary, secondary);
    _ZNSt8ios_baseD2Ev_nid_postfix(&expected.stream.ios.base);
    exports.complete(&actual.stream);
    Require(actual.stream.ios.base.locale == expected.stream.ios.base.locale && actual.stream.ios.base.width == expected.stream.ios.base.width
            && actual.stream.ios.base.flags == expected.stream.ios.base.flags,
        "the complete destructor leaves the virtual base as the ios_base destructor does");

    Guarded<TStream> standard;
    Prepare(standard.stream, primary, secondary);
    _ZNSt8ios_base7_AddstdEPS__nid_postfix(&standard.stream.ios.base);
    _ZNSt8ios_base7_AddstdEPS__nid_postfix(&standard.stream.ios.base);
    exports.complete(&standard.stream);
    Require(standard.stream.ios.base.locale == &_ZSt21_sceLibcClassicLocale_nid_postfix, "a standard stream registered twice keeps its locale after one destruction");
    exports.complete(&standard.stream);
    Require(standard.stream.ios.base.locale == nullptr, "the last destruction of a standard stream releases its locale");

    Guarded<TStream> adjusted;
    Prepare(adjusted.stream, primary, secondary);
    exports.completeThunk(&adjusted.stream.ios);
    Require(adjusted.stream.ios.base.locale == nullptr, "the complete destructor thunk destroys the stream that holds the virtual base");
    Require(adjusted.before == 0x12345678 && adjusted.after == 0x87654321, "the complete destructor thunk writes only the stream");
    Require(releases == 0, "the complete destructor thunk frees nothing");

    auto* heapStream = NewStream<TStream>(primary, secondary);
    releases = 0;
    exports.deleting(heapStream);
    Require(releases == 1 && lastReleased == heapStream, "the deleting destructor frees the stream through operator delete");

    heapStream = NewStream<TStream>(primary, secondary);
    releases = 0;
    exports.deletingThunk(&heapStream->ios);
    Require(releases == 1 && lastReleased == heapStream, "the deleting destructor thunk frees the whole stream, not its virtual base");

    heapStream = NewStream<TStream>(primary, secondary);
    heapStream->ios.base.standardStream = 9;
    releases = 0;
    Require(Throws([&] { exports.deleting(heapStream); }), "an ios_base destructor failure reaches the caller of the deleting destructor");
    Require(Throws([&] { exports.deletingThunk(&heapStream->ios); }), "an ios_base destructor failure reaches the caller of the deleting destructor thunk");
    Require(releases == 0, "a stream whose destruction fails is not freed");
    heapStream->ios.base.standardStream = 0;
    exports.deleting(heapStream);
    Require(releases == 1 && lastReleased == heapStream, "the stream is freed once its destruction succeeds");

    Guarded<TStream> owning;
    Prepare(owning.stream, primary, secondary);
    owning.stream.ios.base.storage = NewStreamNode(32);
    owning.stream.ios.base.callbacks = NewStreamNode(24);
    static_cast<void**>(owning.stream.ios.base.callbacks)[2] = reinterpret_cast<void*>(&IgnoreStreamEvent);
    owning.stream.ios.base.locale = static_cast<GuestLocale::Implementation**>(NewStreamNode(sizeof(void*)));
    void* const slot = owning.stream.ios.base.locale;
    releases = 0;
    exports.complete(&owning.stream);
    Require(releases == 3 && lastReleased == slot, "the complete destructor frees the stored words, the callbacks and the locale slot");
    Require(owning.stream.ios.base.storage == nullptr && owning.stream.ios.base.callbacks == nullptr && owning.stream.ios.base.locale == nullptr,
        "a destroyed stream owns nothing");

    auto* const unmapped = reinterpret_cast<void*>(std::uintptr_t{0x10});
    Guarded<TStream> broken;
    Prepare(broken.stream, primary, secondary);
    broken.stream.vtable = nullptr;
    broken.stream.ios.base.vtable = nullptr;
    Guarded<TStream> unreadableVtable;
    Prepare(unreadableVtable.stream, primary, secondary);
    unreadableVtable.stream.vtable = reinterpret_cast<const void*>(std::uintptr_t{0x28});
    unreadableVtable.stream.ios.base.vtable = reinterpret_cast<const void*>(std::uintptr_t{0x28});
    releases = 0;
    struct Rejection { Destructor destructor; const char* function; };
    const Rejection destructors[] = {
        {exports.complete, exports.completeName},
        {exports.deleting, exports.deletingName},
    };
    for (const Rejection& item : destructors) {
        const Destructor destructor = item.destructor;
        Require(ThrowsGuestFault([&] { destructor(nullptr); }, item.function), "a null stream faults under the called export's own name");
        Require(ThrowsGuestFault([&] { destructor(unmapped); }, item.function), "an unmapped stream faults under the called export's own name");
        Require(ThrowsGuestFault([&] { destructor(&broken.stream); }, item.function), "a stream without a vtable faults under the called export's own name");
        Require(ThrowsGuestFault([&] { destructor(&unreadableVtable.stream); }, item.function), "a stream whose vtable cannot be read faults under the called export's own name");
    }
    const Rejection thunks[] = {
        {exports.completeThunk, exports.completeThunkName},
        {exports.deletingThunk, exports.deletingThunkName},
    };
    for (const Rejection& item : thunks) {
        const Destructor destructor = item.destructor;
        Require(ThrowsGuestFault([&] { destructor(nullptr); }, item.function), "a null virtual base faults under the thunk's own name");
        Require(ThrowsGuestFault([&] { destructor(unmapped); }, item.function), "an unmapped virtual base faults under the thunk's own name");
        Require(ThrowsGuestFault([&] { destructor(&broken.stream.ios); }, item.function), "a virtual base without a vtable faults under the thunk's own name");
        Require(ThrowsGuestFault([&] { destructor(&unreadableVtable.stream.ios); }, item.function), "a virtual base whose vtable cannot be read faults under the thunk's own name");
    }

    Guarded<TStream> innerNullVtable;
    Prepare(innerNullVtable.stream, primary, secondary);
    innerNullVtable.stream.vtable = nullptr;
    Guarded<TStream> innerUnreadableVtable;
    Prepare(innerUnreadableVtable.stream, primary, secondary);
    innerUnreadableVtable.stream.vtable = reinterpret_cast<const void*>(std::uintptr_t{0x28});
    Require(ThrowsGuestFault([&] { exports.completeThunk(&innerNullVtable.stream.ios); }, exports.completeName), "an inner complete destructor fault after a thunk adjustment reports the complete destructor's name");
    Require(ThrowsGuestFault([&] { exports.deletingThunk(&innerNullVtable.stream.ios); }, exports.deletingName), "an inner deleting destructor fault after a thunk adjustment reports the deleting destructor's name");
    Require(ThrowsGuestFault([&] { exports.completeThunk(&innerUnreadableVtable.stream.ios); }, exports.completeName), "an inner complete destructor unreadable-vtable fault reports the complete destructor's name");
    Require(ThrowsGuestFault([&] { exports.deletingThunk(&innerUnreadableVtable.stream.ios); }, exports.deletingName), "an inner deleting destructor unreadable-vtable fault reports the deleting destructor's name");
    Require(releases == 0, "a rejected stream is not freed");
    Require(broken.stream.ios.base.locale == &_ZSt21_sceLibcClassicLocale_nid_postfix && unreadableVtable.stream.ios.base.locale == &_ZSt21_sceLibcClassicLocale_nid_postfix,
        "a rejected stream is left alone");
}

}

int main() {
    const std::array<void*, 10> api{
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());

    CheckStream<GuestIstream<char>>({"basic_istream<char>", &sceLibcInternalIstreamCompleteDestructor_nid_no_patch,
        &sceLibcInternalIstreamDeletingDestructor_nid_no_patch, &sceLibcInternalIstreamCompleteDestructorThunk_nid_no_patch,
        &sceLibcInternalIstreamDeletingDestructorThunk_nid_no_patch,
        "sceLibcInternalIstreamCompleteDestructor_nid_no_patch", "sceLibcInternalIstreamDeletingDestructor_nid_no_patch",
        "sceLibcInternalIstreamCompleteDestructorThunk_nid_no_patch", "sceLibcInternalIstreamDeletingDestructorThunk_nid_no_patch"});
    CheckStream<GuestOstream<char>>({"basic_ostream<char>", &sceLibcInternalOstreamCompleteDestructor_nid_no_patch,
        &sceLibcInternalOstreamDeletingDestructor_nid_no_patch, &sceLibcInternalOstreamCompleteDestructorThunk_nid_no_patch,
        &sceLibcInternalOstreamDeletingDestructorThunk_nid_no_patch,
        "sceLibcInternalOstreamCompleteDestructor_nid_no_patch", "sceLibcInternalOstreamDeletingDestructor_nid_no_patch",
        "sceLibcInternalOstreamCompleteDestructorThunk_nid_no_patch", "sceLibcInternalOstreamDeletingDestructorThunk_nid_no_patch"});
    CheckStream<GuestIstream<std::uint16_t>>({"basic_istream<wchar_t>", &sceLibcInternalWideIstreamCompleteDestructor_nid_no_patch,
        &sceLibcInternalWideIstreamDeletingDestructor_nid_no_patch, &sceLibcInternalWideIstreamCompleteDestructorThunk_nid_no_patch,
        &sceLibcInternalWideIstreamDeletingDestructorThunk_nid_no_patch,
        "sceLibcInternalWideIstreamCompleteDestructor_nid_no_patch", "sceLibcInternalWideIstreamDeletingDestructor_nid_no_patch",
        "sceLibcInternalWideIstreamCompleteDestructorThunk_nid_no_patch", "sceLibcInternalWideIstreamDeletingDestructorThunk_nid_no_patch"});
    CheckStream<GuestOstream<std::uint16_t>>({"basic_ostream<wchar_t>", &sceLibcInternalWideOstreamCompleteDestructor_nid_no_patch,
        &sceLibcInternalWideOstreamDeletingDestructor_nid_no_patch, &sceLibcInternalWideOstreamCompleteDestructorThunk_nid_no_patch,
        &sceLibcInternalWideOstreamDeletingDestructorThunk_nid_no_patch,
        "sceLibcInternalWideOstreamCompleteDestructor_nid_no_patch", "sceLibcInternalWideOstreamDeletingDestructor_nid_no_patch",
        "sceLibcInternalWideOstreamCompleteDestructorThunk_nid_no_patch", "sceLibcInternalWideOstreamDeletingDestructorThunk_nid_no_patch"});

    std::puts("libc internal stream destructor checks passed");
    return 0;
}
