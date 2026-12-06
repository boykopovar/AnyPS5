#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/LibcxxIosInit.hpp"
#include "prx/libc/include/LibcxxIstreamDestructors.hpp"
#include "prx/libc/include/LibcxxStreambufTransfer.hpp"
#include "prx/libc/include/LibcxxStringstream.hpp"
#include "prx/libc/include/MallocManagedSize.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <source_location>

namespace {

using GuestLocale::LibcxxIosBase;
using GuestLocale::StreamDestructors;
using ClassType = __cxxabiv1::__class_type_info;

const auto& table = _ZTVNSt3__118basic_stringstreamIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix;
const auto& vtt = _ZTTNSt3__118basic_stringstreamIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "check failed at line %u\n", location.line());
    std::abort();
}

struct Stringstream {
    const void* istream;
    std::int64_t lastCount;
    const void* ostream;
    LibcxxStreambuf buffer;
    std::size_t allocation;
    std::size_t size;
    char* data;
    char* highWater;
    std::uint32_t mode;
    LibcxxIosBase ios;
    void* tie;
    int fill;
};

static_assert(offsetof(Stringstream, ostream) == 0x10);
static_assert(offsetof(Stringstream, buffer) == 0x18);
static_assert(offsetof(Stringstream, allocation) == 0x58);
static_assert(offsetof(Stringstream, ios) == 0x80);
static_assert(sizeof(Stringstream) == 0x118);

void CheckLayout() {
    const auto* base = reinterpret_cast<const std::byte*>(&table);
    Require(sizeof(table) == 0x78 && sizeof(vtt) == 0x50);
    Require(vtt[0] == base + 0x18 && vtt[8] == base + 0x68 && vtt[9] == base + 0x40);
    Require(static_cast<const std::byte*>(vtt[3]) - static_cast<const std::byte*>(vtt[2]) == 0x28);
    Require(static_cast<const std::byte*>(vtt[5]) - static_cast<const std::byte*>(vtt[4]) == 0x28);
    Require(static_cast<const std::byte*>(vtt[6]) - static_cast<const std::byte*>(vtt[1]) == 0x50);
    Require(static_cast<const std::byte*>(vtt[7]) - static_cast<const std::byte*>(vtt[1]) == 0x28);
    const std::array<std::ptrdiff_t, 10> offsets{0x80, 0x80, 0x80, -0x80, 0x70, -0x70, -0x80, 0x70, -0x80, 0x70};
    const std::array<std::ptrdiff_t, 10> tops{0, 0, 0, -0x80, 0, -0x70, -0x80, -0x10, -0x80, -0x10};
    const auto* input = &_ZTINSt3__113basic_istreamIcNS_11char_traitsIcEEEE_nid_postfix;
    const auto* output = &_ZTINSt3__113basic_ostreamIcNS_11char_traitsIcEEEE_nid_postfix;
    const void* iostream = reinterpret_cast<const void* const*>(vtt[1])[-1];
    const auto* stringstream = static_cast<const LibcException::TypeRecord*>(table.primary.type);
    const std::array<const void*, 10> types{stringstream, iostream, input, input, output, output,
                                             iostream, iostream, stringstream, stringstream};
    for (std::size_t i = 0; i < vtt.size(); ++i) {
        const auto* point = static_cast<const StreamDestructors*>(vtt[i]);
        const auto* bytes = reinterpret_cast<const std::byte*>(point);
        std::ptrdiff_t offset{};
        std::ptrdiff_t top{};
        const void* type{};
        std::memcpy(&offset, bytes - 0x18, sizeof(offset));
        std::memcpy(&top, bytes - 0x10, sizeof(top));
        std::memcpy(&type, bytes - 0x08, sizeof(type));
        Require(offset == offsets[i] && top == tops[i] && type == types[i]);
        Require(point->complete && point->deleting);
    }
    Require(std::strcmp(stringstream->name, "NSt3__118basic_stringstreamIcNS_11char_traitsIcEENS_9allocatorIcEEEE") == 0);
    Require(stringstream->base == iostream);
    const auto& diamond = *static_cast<const LibcException::MultipleTypeRecord<2>*>(iostream);
    Require(diamond.flags == 2 && diamond.baseCount == 2);
    Require(diamond.bases[0].type == static_cast<const void*>(input) && diamond.bases[0].offsetFlags == 2);
    Require(diamond.bases[1].type == static_cast<const void*>(output) && diamond.bases[1].offsetFlags == 0x1002);
    Require(static_cast<const StreamDestructors*>(vtt[2])->complete == _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEED1Ev_nid_postfix);
    Require(static_cast<const StreamDestructors*>(vtt[5])->deleting == _ZTv0_n24_NSt3__113basic_ostreamIcNS_11char_traitsIcEEED0Ev_nid_postfix);
}

const ClassType* Class(const void* record) { return static_cast<const ClassType*>(record); }

void CheckCasts(Stringstream& stream) {
    const auto* input = Class(&_ZTINSt3__113basic_istreamIcNS_11char_traitsIcEEEE_nid_postfix);
    const auto* output = Class(&_ZTINSt3__113basic_ostreamIcNS_11char_traitsIcEEEE_nid_postfix);
    const auto* ios = Class(&_ZTINSt3__19basic_iosIcNS_11char_traitsIcEEEE_nid_postfix);
    const auto* iostream = Class(reinterpret_cast<const void* const*>(vtt[1])[-1]);
    const auto* stringstream = Class(table.primary.type);
    Require(__dynamic_cast_nid_postfix(&stream.ios, ios, input, -1) == &stream);
    Require(__dynamic_cast_nid_postfix(&stream.ios, ios, output, -1) == &stream.ostream);
    Require(__dynamic_cast_nid_postfix(&stream.ios, ios, iostream, -1) == &stream);
    Require(__dynamic_cast_nid_postfix(&stream.ios, ios, stringstream, -1) == &stream);
    Require(__dynamic_cast_nid_postfix(&stream.ostream, output, input, -1) == &stream);
    Require(__dynamic_cast_nid_postfix(&stream, input, output, -1) == &stream.ostream);
    const auto* ostream = reinterpret_cast<const std::byte*>(&stream.ostream);
    std::ptrdiff_t offset{};
    std::memcpy(&offset, static_cast<const std::byte*>(stream.ostream) - 0x18, sizeof(offset));
    Require(ostream + offset == reinterpret_cast<const std::byte*>(&stream.ios));
}

LibcxxIosBase* erasedIos;
int eraseCalls;
const void* vptrOnErase;

void APS5_VABI OnErase(int event, void* self, int index) {
    Require(event == 0 && index == 7);
    erasedIos = static_cast<LibcxxIosBase*>(self);
    Require(static_cast<const LibcxxStreambuf*>(erasedIos->buffer)->vtable != nullptr);
    vptrOnErase = erasedIos->vtable;
    ++eraseCalls;
}

std::uint64_t BytesInUse() {
    MallocManagedSize stats{};
    stats.size = sizeof(stats);
    stats.version = 1;
    Require(malloc_stats_fast_nid_postfix(&stats) == 0);
    return stats.currentInuseSize;
}

void Build(Stringstream& stream, bool longStorage) {
    stream.istream = vtt[0];
    stream.ostream = vtt[9];
    stream.ios.vtable = vtt[8];
    _ZNSt3__18ios_base4initEPv_nid_postfix(&stream.ios, &stream.buffer);
    _ZNSt3__16localeC1Ev_nid_postfix(&stream.buffer.locale);
    if (longStorage) {
        stream.allocation = 65;
        stream.data = static_cast<char*>(_Znwm_nid_postfix(64));
    }
    auto* callback = static_cast<GuestLocale::LibcxxIosCallback*>(malloc_nid_postfix(sizeof(GuestLocale::LibcxxIosCallback)));
    auto* index = static_cast<int*>(malloc_nid_postfix(sizeof(int)));
    *callback = OnErase;
    *index = 7;
    stream.ios.callbacks = callback;
    stream.ios.callbackIndexes = index;
    stream.ios.callbackCount = stream.ios.callbackCapacity = 1;
    eraseCalls = 0;
}

void CheckTeardown() {
    for (const auto index : {0u, 8u, 9u}) {
        for (const bool deleting : {false, true}) {
            const auto before = BytesInUse();
            Stringstream local{};
            auto* stream = deleting ? std::construct_at(static_cast<Stringstream*>(_Znwm_nid_postfix(sizeof(Stringstream)))) : &local;
            Build(*stream, deleting || index != 0);
            CheckCasts(*stream);
            auto* const ios = &stream->ios;
            const auto* addressPoint = static_cast<const StreamDestructors*>(vtt[index]);
            void* subobject = index == 0 ? static_cast<void*>(stream)
                                        : index == 8 ? static_cast<void*>(ios) : &stream->ostream;
            (deleting ? addressPoint->deleting : addressPoint->complete)(subobject);
            Require(eraseCalls == 1 && erasedIos == ios);
            Require(vptrOnErase == &_ZTVNSt3__18ios_baseE_nid_postfix.destructors);
            Require(BytesInUse() == before);
        }
    }
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    CheckLayout();
    CheckTeardown();
    return 0;
}
