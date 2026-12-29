#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/LibcxxIfstream.hpp"
#include "prx/libc/include/LibcxxIosInit.hpp"
#include "prx/libc/include/LibcxxIstream.hpp"
#include "prx/libc/include/LibcxxStreamVtables.hpp"
#include "prx/libc/include/MallocManagedSize.hpp"
#include "prx/libc/include/exceptions/Runtime.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "check failed at line %u\n", location.line());
    std::abort();
}

constexpr std::uint32_t EofBit = 0x2;
constexpr std::uint32_t FailBit = 0x4;
constexpr std::uint32_t Binary = 0x04;
constexpr std::uint32_t In = 0x08;
constexpr std::uint32_t Trunc = 0x20;

struct Ifstream {
    const GuestLocale::StreamDestructors* vtable;
    std::int64_t lastCount;
    alignas(8) std::byte filebuf[0x198];
    GuestLocale::LibcxxIosBase ios;
    void* tie;
    int fill;
};

static_assert(offsetof(Ifstream, filebuf) == 0x10 && offsetof(Ifstream, ios) == 0x1a8 && sizeof(Ifstream) == 0x240);

const auto& table = _ZTVNSt3__114basic_ifstreamIcNS_11char_traitsIcEEEE_nid_postfix;
const auto& vtt = _ZTTNSt3__114basic_ifstreamIcNS_11char_traitsIcEEEE_nid_postfix;
const auto& type = _ZTINSt3__114basic_ifstreamIcNS_11char_traitsIcEEEE_nid_postfix;
const auto& istreamType = _ZTINSt3__113basic_istreamIcNS_11char_traitsIcEEEE_nid_postfix;
const auto openPath = _ZNSt3__114basic_ifstreamIcNS_11char_traitsIcEEE4openEPKcj_nid_postfix;
const auto openString = _ZNSt3__114basic_ifstreamIcNS_11char_traitsIcEEE4openERKNS_12basic_stringIcS2_NS_9allocatorIcEEEEj_nid_postfix;

int erasures = 0;
const void* erased = nullptr;

void APS5_VABI CountErasures(int event, void* ios, int index) {
    Require(event == 0 && index == 7);
    ++erasures;
    erased = ios;
}

void Build(Ifstream& stream) {
    std::memset(static_cast<void*>(&stream), 0, sizeof(stream));
    stream.vtable = static_cast<const GuestLocale::StreamDestructors*>(vtt[0]);
    _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEEC1Ev_nid_postfix(stream.filebuf);
    _ZNSt3__18ios_base4initEPv_nid_postfix(&stream.ios, stream.filebuf);
    stream.ios.vtable = vtt[3];
    stream.fill = -1;
    auto* const callback = static_cast<GuestLocale::LibcxxIosCallback*>(malloc_nid_postfix(sizeof(GuestLocale::LibcxxIosCallback)));
    auto* const index = static_cast<int*>(malloc_nid_postfix(sizeof(int)));
    *callback = CountErasures;
    *index = 7;
    stream.ios.callbacks = callback;
    stream.ios.callbackIndexes = index;
    stream.ios.callbackCount = stream.ios.callbackCapacity = 1;
    erasures = 0;
    erased = nullptr;
}

std::string ReadAll(Ifstream& stream) {
    std::string text;
    for (int value; (value = _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE3getEv_nid_postfix(&stream)) != -1;)
        text.push_back(static_cast<char>(value));
    return text;
}

std::uint64_t BytesInUse() {
    MallocManagedSize stats{};
    stats.size = sizeof(stats);
    stats.version = 1;
    Require(malloc_stats_fast_nid_postfix(&stats) == 0);
    return stats.currentInuseSize;
}

void CheckTables() {
    const auto* const base = reinterpret_cast<const std::byte*>(&table);
    Require(sizeof(table) == 0x50 && sizeof(vtt) == 0x20);
    Require(vtt[0] == base + 0x18 && vtt[3] == base + 0x40);
    Require(table.iosOffset == 0x1a8 && table.iosVcallOffset == -0x1a8);
    Require(table.primary.offsetToTop == 0 && table.secondary.offsetToTop == -0x1a8);
    Require(table.primary.type == &type && table.secondary.type == &type);
    Require(std::strcmp(type.name, "NSt3__114basic_ifstreamIcNS_11char_traitsIcEEEE") == 0);
    Require(type.base == static_cast<const void*>(&istreamType));

    const auto& construction = *reinterpret_cast<const GuestLocale::VirtualIosStreamVtable*>(static_cast<const std::byte*>(vtt[1]) - 0x18);
    Require(vtt[2] == &construction.secondary.destructors);
    Require(construction.iosOffset == 0x1a8 && construction.iosVcallOffset == -0x1a8);
    Require(construction.primary.offsetToTop == 0 && construction.secondary.offsetToTop == -0x1a8);
    Require(construction.primary.type == &istreamType && construction.secondary.type == &istreamType);
    const auto& istream = _ZTVNSt3__113basic_istreamIcNS_11char_traitsIcEEEE_nid_postfix;
    Require(construction.primary.destructors.complete == istream.primary.destructors.complete);
    Require(construction.primary.destructors.deleting == istream.primary.destructors.deleting);
    Require(construction.secondary.destructors.complete == istream.secondary.destructors.complete);
    Require(construction.secondary.destructors.deleting == istream.secondary.destructors.deleting);

    const auto& ofstream = _ZTINSt3__114basic_ofstreamIcNS_11char_traitsIcEEEE_nid_postfix;
    Require(_ZTVNSt3__114basic_ofstreamIcNS_11char_traitsIcEEEE_nid_postfix.primary.type == &ofstream);
    Require(std::strcmp(ofstream.name, "NSt3__114basic_ofstreamIcNS_11char_traitsIcEEEE") == 0);
}

void CheckCasts() {
    using ClassType = __cxxabiv1::__class_type_info;
    const auto record = [](const auto& value) { return reinterpret_cast<const ClassType*>(&value); };
    const auto& iosType = _ZTINSt3__19basic_iosIcNS_11char_traitsIcEEEE_nid_postfix;
    Ifstream stream;
    Build(stream);
    Require(__dynamic_cast_nid_postfix(&stream.ios, record(iosType), record(istreamType), -1) == &stream);
    Require(__dynamic_cast_nid_postfix(&stream.ios, record(iosType), record(type), -1) == &stream);
    Require(__dynamic_cast_nid_postfix(&stream, record(istreamType), record(type), 0) == &stream);
    stream.vtable->complete(&stream);
}

void CheckOpen(const char* path) {
    Ifstream stream;
    Build(stream);
    stream.ios.state = EofBit;
    openPath(&stream, "libcxx-ifstream-missing.tmp", 0);
    Require(stream.ios.state == (EofBit | FailBit));

    openPath(&stream, path, In | Trunc);
    Require(stream.ios.state == (EofBit | FailBit));

    openPath(&stream, path, Binary);
    Require(stream.ios.state == 0 && ReadAll(stream) == "first\nsecond");
    Require(stream.ios.state == (EofBit | FailBit));

    stream.ios.state = 0;
    openPath(&stream, path, 0);
    Require(stream.ios.state == FailBit);

    stream.ios.exceptions = FailBit;
    stream.ios.state = 0;
    bool thrown = false;
    try {
        openPath(&stream, path, 0);
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    Require(thrown && stream.ios.state == FailBit);
    stream.vtable->complete(&stream);
}

void CheckOpenString(const char* path) {
    const std::string_view text(path);
    Require(text.size() < 23);
    std::array<char, 24> shortString{};
    shortString[0] = static_cast<char>(2 * text.size());
    text.copy(shortString.data() + 1, text.size());

    std::string longPath;
    while (longPath.size() < 24) longPath += "./";
    longPath += path;
    const std::array<std::uint64_t, 3> longString{(longPath.size() + 1) | 1, longPath.size(), reinterpret_cast<std::uint64_t>(longPath.c_str())};

    for (const void* const argument : {static_cast<const void*>(shortString.data()), static_cast<const void*>(longString.data())}) {
        Ifstream stream;
        Build(stream);
        stream.ios.state = EofBit;
        openString(&stream, argument, Binary);
        Require(stream.ios.state == 0 && ReadAll(stream) == "first\nsecond");
        stream.vtable->complete(&stream);
    }
    const std::array<char, 24> empty{};
    Ifstream stream;
    Build(stream);
    openString(&stream, empty.data(), 0);
    Require(stream.ios.state == FailBit);
    stream.vtable->complete(&stream);
}

void CheckDestructors(const char* path) {
    for (const bool throughIos : {false, true}) {
        for (const bool deleting : {false, true}) {
            const auto before = BytesInUse();
            Ifstream local;
            auto* const stream = deleting ? static_cast<Ifstream*>(_Znwm_nid_postfix(sizeof(Ifstream))) : &local;
            Build(*stream);
            openPath(stream, path, Binary);
            Require(stream->ios.state == 0);
            Require(_ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE3getEv_nid_postfix(stream) == 'f');
            const void* const ios = &stream->ios;
            const auto* const destructors = throughIos ? static_cast<const GuestLocale::StreamDestructors*>(stream->ios.vtable) : stream->vtable;
            void* const address = throughIos ? static_cast<void*>(&stream->ios) : stream;
            (deleting ? destructors->deleting : destructors->complete)(address);
            Require(erasures == 1 && erased == ios && BytesInUse() == before);
        }
    }
}

void CheckInvalid(const char* path) {
    const std::ptrdiff_t* vtable = nullptr;
    bool thrown = false;
    try {
        openPath(&vtable, path, 0);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    Require(thrown);
}

}

int main(int argc, char** argv) {
    Require(argc == 2);
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    std::FILE* const file = std::fopen(argv[1], "wb");
    Require(file != nullptr && std::fputs("first\nsecond", file) >= 0 && std::fclose(file) == 0);
    CheckTables();
    CheckCasts();
    CheckOpen(argv[1]);
    CheckOpenString(argv[1]);
    CheckDestructors(argv[1]);
    CheckInvalid(argv[1]);
    Require(std::remove(argv[1]) == 0);
    std::puts("libc++ ifstream tests passed");
    return 0;
}
