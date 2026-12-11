#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/LibcxxIosInit.hpp"
#include "prx/libc/include/LibcxxStreamVtables.hpp"
#include "prx/libc/include/LibcxxStreambufTransfer.hpp"
#include "prx/libc/include/exceptions/Runtime.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

struct BasicIos {
    GuestLocale::LibcxxIosBase base;
    void* tie;
    int fill;
};

struct OfstreamObject {
    const GuestLocale::StreamDestructors* primaryVptr;
    alignas(8) std::byte filebuf[0x198];
    BasicIos ios;
};

static_assert(offsetof(OfstreamObject, filebuf) == 0x08);
static_assert(offsetof(OfstreamObject, ios) == 0x1a0);
static_assert(sizeof(OfstreamObject) == 0x238);

constexpr std::uint32_t Out = 0x10;
constexpr std::uint32_t Trunc = 0x20;

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::abort();
    }
}

std::string ReadAll(const char* path) {
    std::FILE* file = std::fopen(path, "rb");
    Require(file != nullptr, "open temporary file for verification");
    std::string content;
    char chunk[64];
    for (;;) {
        const std::size_t got = std::fread(chunk, 1, sizeof(chunk), file);
        if (got == 0) break;
        content.append(chunk, got);
    }
    std::fclose(file);
    return content;
}

int EraseCallbackCount = 0;
const void* EraseCallbackVptr = nullptr;

void APS5_VABI OnErase(int event, void* stream, int index) {
    if (event == 0 && index == 7) {
        ++EraseCallbackCount;
        EraseCallbackVptr = *reinterpret_cast<const void* const*>(stream);
    }
}

void CheckLayoutAndVtt() {
    const auto& vtable = _ZTVNSt3__114basic_ofstreamIcNS_11char_traitsIcEEEE_nid_postfix;
    const auto& vtt = _ZTTNSt3__114basic_ofstreamIcNS_11char_traitsIcEEEE_nid_postfix;

    static_assert(sizeof(vtable) == 80);
    static_assert(sizeof(vtt) == 32);

    const auto* const base = reinterpret_cast<const std::byte*>(&vtable);
    Require(reinterpret_cast<const std::byte*>(&vtable.primary.destructors) - base == 0x18,
            "primary address point is at +0x18");
    Require(reinterpret_cast<const std::byte*>(&vtable.secondary.destructors) - base == 0x40,
            "secondary address point is at +0x40");
    Require(vtable.iosOffset == 0x1a0, "primary virtual-base offset is +0x1a0");
    Require(vtable.primary.offsetToTop == 0, "primary offset-to-top is 0");
    Require(vtable.iosVcallOffset == -0x1a0, "secondary vcall offset is -0x1a0");
    Require(vtable.secondary.offsetToTop == -0x1a0, "secondary offset-to-top is -0x1a0");
    Require(vtable.primary.type != nullptr && vtable.primary.type == vtable.secondary.type,
            "primary and secondary RTTI match");

    const auto* const type = static_cast<const LibcException::TypeRecord*>(vtable.primary.type);
    Require(std::strcmp(type->name, "NSt3__114basic_ofstreamIcNS_11char_traitsIcEEEE") == 0,
            "ofstream RTTI name matches");
    Require(type->base == reinterpret_cast<const LibcException::TypeRecord*>(
                              &_ZTINSt3__113basic_ostreamIcNS_11char_traitsIcEEEE_nid_postfix),
            "ofstream RTTI base is basic_ostream<char>");

    Require(vtt[0] == &vtable.primary.destructors, "VTT[0] points to complete vtable +0x18");
    Require(vtt[3] == &vtable.secondary.destructors, "VTT[3] points to complete vtable +0x40");
    Require(vtt[1] != nullptr && vtt[2] != nullptr, "VTT[1] and VTT[2] point to construction vtable");

    const auto* const constructionBase =
        reinterpret_cast<const std::byte*>(vtt[1]) - offsetof(GuestLocale::VirtualIosStreamVtable, primary) -
        offsetof(GuestLocale::SimpleStreamVtable, destructors);
    const auto* const construction = reinterpret_cast<const GuestLocale::VirtualIosStreamVtable*>(constructionBase);
    Require(vtt[2] == &construction->secondary.destructors, "VTT[2] points to construction vtable +0x40");
    Require(construction->iosOffset == 0x1a0 && construction->iosVcallOffset == -0x1a0 &&
                construction->secondary.offsetToTop == -0x1a0,
            "construction vtable offsets match 0x1a0");
    Require(construction->primary.type == &_ZTINSt3__113basic_ostreamIcNS_11char_traitsIcEEEE_nid_postfix &&
                construction->secondary.type == &_ZTINSt3__113basic_ostreamIcNS_11char_traitsIcEEEE_nid_postfix,
            "construction vtable references basic_ostream<char> RTTI");
    const auto& ostreamVtable = _ZTVNSt3__113basic_ostreamIcNS_11char_traitsIcEEEE_nid_postfix;
    Require(construction->primary.destructors.complete == ostreamVtable.primary.destructors.complete &&
                construction->primary.destructors.deleting == ostreamVtable.primary.destructors.deleting &&
                construction->secondary.destructors.complete == ostreamVtable.secondary.destructors.complete &&
                construction->secondary.destructors.deleting == ostreamVtable.secondary.destructors.deleting,
            "construction vtable destructors match basic_ostream<char>");
}

void CheckDynamicCast() {
    OfstreamObject stream{};
    stream.primaryVptr = &_ZTVNSt3__114basic_ofstreamIcNS_11char_traitsIcEEEE_nid_postfix.primary.destructors;
    stream.ios.base.vtable = &_ZTVNSt3__114basic_ofstreamIcNS_11char_traitsIcEEEE_nid_postfix.secondary.destructors;

    using ClassType = __cxxabiv1::__class_type_info;
    const auto* const iosType =
        reinterpret_cast<const ClassType*>(&_ZTINSt3__19basic_iosIcNS_11char_traitsIcEEEE_nid_postfix);
    const auto* const iosBaseType =
        reinterpret_cast<const ClassType*>(_ZTINSt3__19basic_iosIcNS_11char_traitsIcEEEE_nid_postfix.base);
    const auto* const ostreamType =
        reinterpret_cast<const ClassType*>(&_ZTINSt3__113basic_ostreamIcNS_11char_traitsIcEEEE_nid_postfix);
    const auto* const ofstreamType =
        reinterpret_cast<const ClassType*>(_ZTVNSt3__114basic_ofstreamIcNS_11char_traitsIcEEEE_nid_postfix.primary.type);

    Require(__dynamic_cast_nid_postfix(&stream.ios, iosType, ostreamType, -1) == &stream,
            "dynamic_cast basic_ios* to basic_ostream* adjusts by -0x1a0");
    Require(__dynamic_cast_nid_postfix(&stream.ios.base, iosBaseType, ostreamType, -1) == &stream,
            "dynamic_cast ios_base* to basic_ostream* adjusts by -0x1a0");
    Require(__dynamic_cast_nid_postfix(&stream.ios, iosType, ofstreamType, -1) == &stream,
            "dynamic_cast basic_ios* to basic_ofstream* succeeds");
    Require(__dynamic_cast_nid_postfix(&stream, ostreamType, ofstreamType, 0) == &stream,
            "dynamic_cast basic_ostream* to basic_ofstream* succeeds");
}

void InitOfstream(OfstreamObject* stream, const char* path, const char* payload,
                  GuestLocale::LibcxxIosCallback* callbacks, int* indexes) {
    std::memset(stream, 0, sizeof(*stream));
    stream->primaryVptr = &_ZTVNSt3__114basic_ofstreamIcNS_11char_traitsIcEEEE_nid_postfix.primary.destructors;
    stream->ios.base.vtable = &_ZTVNSt3__114basic_ofstreamIcNS_11char_traitsIcEEEE_nid_postfix.secondary.destructors;
    _ZNSt3__113basic_filebufIcNS_11char_traitsIcEEEC1Ev_nid_postfix(stream->filebuf);
    _ZNSt3__18ios_base4initEPv_nid_postfix(&stream->ios.base, stream->filebuf);
    if (callbacks != nullptr && indexes != nullptr) {
        callbacks[0] = OnErase;
        indexes[0] = 7;
        stream->ios.base.callbacks = callbacks;
        stream->ios.base.callbackIndexes = indexes;
        stream->ios.base.callbackCount = 1;
        stream->ios.base.callbackCapacity = 1;
    }
    Require(_ZNSt3__113basic_filebufIcNS_11char_traitsIcEEE4openEPKcj_nid_postfix(stream->filebuf, path, Out | Trunc) ==
                stream->filebuf,
            "open embedded filebuf for destructor dispatch");
    auto* const streambuf = reinterpret_cast<LibcxxStreambuf*>(stream->filebuf);
    Require(streambuf->vtable->xsputn(streambuf, payload, static_cast<std::int64_t>(std::strlen(payload))) ==
                static_cast<std::int64_t>(std::strlen(payload)),
            "write payload into embedded filebuf");
}

void CheckDestructorDispatch(const char* path) {
    {
        OfstreamObject stream{};
        auto* const callbacks = static_cast<GuestLocale::LibcxxIosCallback*>(malloc_nid_postfix(sizeof(GuestLocale::LibcxxIosCallback)));
        auto* const indexes = static_cast<int*>(malloc_nid_postfix(sizeof(int)));
        InitOfstream(&stream, path, "primary-complete", callbacks, indexes);
        EraseCallbackCount = 0;
        EraseCallbackVptr = nullptr;
        stream.primaryVptr->complete(&stream);
        Require(EraseCallbackCount == 1, "primary complete dtor notifies ios_base erase callback");
        Require(EraseCallbackVptr == &_ZTVNSt3__18ios_baseE_nid_postfix.destructors,
                "erase callback sees ios_base vtable");
        Require(ReadAll(path) == "primary-complete", "primary complete dtor flushes embedded filebuf");
        Require(std::remove(path) == 0, "remove primary-complete temp file");
    }
    {
        OfstreamObject stream{};
        auto* const callbacks = static_cast<GuestLocale::LibcxxIosCallback*>(malloc_nid_postfix(sizeof(GuestLocale::LibcxxIosCallback)));
        auto* const indexes = static_cast<int*>(malloc_nid_postfix(sizeof(int)));
        InitOfstream(&stream, path, "secondary-complete", callbacks, indexes);
        EraseCallbackCount = 0;
        EraseCallbackVptr = nullptr;
        const auto* const secondaryVptr =
            static_cast<const GuestLocale::StreamDestructors*>(stream.ios.base.vtable);
        secondaryVptr->complete(&stream.ios);
        Require(EraseCallbackCount == 1, "secondary complete dtor thunk adjusts this and notifies erase callback");
        Require(ReadAll(path) == "secondary-complete", "secondary complete dtor thunk flushes embedded filebuf");
        Require(std::remove(path) == 0, "remove secondary-complete temp file");
    }
    {
        auto* const heapStream = static_cast<OfstreamObject*>(_Znwm_nid_postfix(sizeof(OfstreamObject)));
        InitOfstream(heapStream, path, "primary-delete", nullptr, nullptr);
        heapStream->primaryVptr->deleting(heapStream);
        Require(ReadAll(path) == "primary-delete", "primary deleting dtor flushes and frees object");
        Require(std::remove(path) == 0, "remove primary-delete temp file");
    }
    {
        auto* const heapStream = static_cast<OfstreamObject*>(_Znwm_nid_postfix(sizeof(OfstreamObject)));
        InitOfstream(heapStream, path, "secondary-delete", nullptr, nullptr);
        const auto* const secondaryVptr =
            static_cast<const GuestLocale::StreamDestructors*>(heapStream->ios.base.vtable);
        secondaryVptr->deleting(&heapStream->ios);
        Require(ReadAll(path) == "secondary-delete", "secondary deleting dtor thunk flushes and frees object");
        Require(std::remove(path) == 0, "remove secondary-delete temp file");
    }
}

} // namespace

int main(int argc, char** argv) {
    Require(argc == 2, "supply a temporary file path");
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    CheckLayoutAndVtt();
    CheckDynamicCast();
    CheckDestructorDispatch(argv[1]);
    std::puts("PASS: libc++ basic_ofstream vtable and VTT");
    return 0;
}
