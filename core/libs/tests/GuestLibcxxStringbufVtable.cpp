#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/LibcxxStringbufSet.hpp"
#include "prx/libc/include/LibcxxStringbufVtable.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <source_location>
#include <string_view>

extern "C" {
extern const void* const _ZTVN10__cxxabiv117__class_type_infoE_nid_postfix[];
}

namespace {

constexpr std::uint32_t Input = 0x08;
constexpr std::uint32_t Output = 0x10;
constexpr int GuestEof = -1;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "check failed at line %u\n", location.line());
    std::abort();
}

struct GuestString {
    std::array<unsigned char, 24> bytes{};

    explicit GuestString(std::string_view text = {}) {
        Require(text.size() <= 22);
        bytes[0] = static_cast<unsigned char>(text.size() << 1);
        std::ranges::copy(text, bytes.begin() + 1);
    }

    bool IsLong() const { return (bytes[0] & 1) != 0; }

    std::uint64_t Size() const {
        if (!IsLong()) return bytes[0] >> 1;
        std::uint64_t value = 0;
        std::memcpy(&value, bytes.data() + 8, sizeof(value));
        return value;
    }

    char* Data() {
        if (!IsLong()) return reinterpret_cast<char*>(bytes.data() + 1);
        char* ptr = nullptr;
        std::memcpy(&ptr, bytes.data() + 16, sizeof(ptr));
        return ptr;
    }

    std::string_view View() {
        return {Data(), static_cast<std::size_t>(Size())};
    }
};

struct GuestStringbuf {
    const GuestLocale::StringbufMethods* vtable = &_ZTVNSt3__115basic_stringbufIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix.methods;
    GuestLocale::LibcxxLocale locale{};
    char* getStart = nullptr;
    char* getCurrent = nullptr;
    char* getEnd = nullptr;
    char* putStart = nullptr;
    char* putCurrent = nullptr;
    char* putEnd = nullptr;
    GuestString storage{};
    char* highWater = nullptr;
    std::uint32_t mode = Input | Output;
    std::uint32_t padding = 0;
};

static_assert(sizeof(GuestStringbuf) == 0x68);

struct LocalClassTypeInfo {
    const void* const* vtable;
    const char* name;
};

void TestVtableMetadataAndDynamicCast() {
    const auto& table = _ZTVNSt3__115basic_stringbufIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix;
    Require(table.offsetToTop == 0);
    Require(table.type != nullptr);
    const auto* typeRecord = static_cast<const LibcException::TypeRecord*>(table.type);
    Require(std::strcmp(typeRecord->name, "NSt3__115basic_stringbufIcNS_11char_traitsIcEENS_9allocatorIcEEEE") == 0);
    Require(typeRecord->base != nullptr);
    Require(std::strcmp(typeRecord->base->name, "NSt3__115basic_streambufIcNS_11char_traitsIcEEEE") == 0);

    GuestStringbuf buf{};
    const LocalClassTypeInfo streambufQuery {
        _ZTVN10__cxxabiv117__class_type_infoE_nid_postfix + 2,
        "NSt3__115basic_streambufIcNS_11char_traitsIcEEEE",
    };
    const auto* streambufType = reinterpret_cast<const __cxxabiv1::__class_type_info*>(&streambufQuery);
    const auto* stringbufType = reinterpret_cast<const __cxxabiv1::__class_type_info*>(typeRecord);
    Require(__dynamic_cast_nid_postfix(&buf, streambufType, stringbufType, 0) == &buf);
}

void TestVirtualDispatch() {
    GuestStringbuf buf{};
    _ZNSt3__16localeC1Ev_nid_postfix(&buf.locale);
    const auto* methods = buf.vtable;

    Require(methods->sync(&buf) == 0);
    Require(methods->showmanyc(&buf) == 0);
    Require(methods->setbuf(&buf, nullptr, 0) == &buf);
    methods->imbue(&buf, &buf.locale);

    const std::string_view payload = "0123456789abcdefghijklmnopqrstuvwxyz";
    Require(methods->xsputn(&buf, payload.data(), static_cast<std::int64_t>(payload.size())) == static_cast<std::int64_t>(payload.size()));
    Require(buf.storage.IsLong());

    Require(methods->underflow(&buf) == '0');
    Require(methods->uflow(&buf) == '0');
    Require(methods->pbackfail(&buf, 'Z') == 'Z');
    Require(methods->uflow(&buf) == 'Z');

    const auto pos = methods->seekoff(&buf, 10, 0, Input);
    Require(pos.offset == 10);
    std::array<char, 6> readBack{};
    Require(methods->xsgetn(&buf, readBack.data(), 6) == 6);
    Require(std::string_view(readBack.data(), 6) == "abcdef");

    const auto rewound = methods->seekpos(&buf, LibcxxStreamPosition{{}, 0}, Input);
    Require(rewound.offset == 0);
    Require(methods->underflow(&buf) == 'Z');

    const auto badSeek = methods->seekoff(&buf, -1, 0, Input);
    Require(badSeek.offset == -1);
    Require(methods->overflow(&buf, GuestEof) == 0);

    GuestString extracted{};
    _ZNKSt3__115basic_stringbufIcNS_11char_traitsIcEENS_9allocatorIcEEE3strEv_nid_postfix(&extracted, &buf);
    Require(extracted.View() == "Z123456789abcdefghijklmnopqrstuvwxyz");
    if (extracted.IsLong()) _ZdlPv_nid_postfix(extracted.Data());

    methods->destroy(&buf);
}

void TestOverflowUpdatesGetEnd() {
    GuestStringbuf buf{};
    _ZNSt3__16localeC1Ev_nid_postfix(&buf.locale);
    const auto* methods = buf.vtable;

    Require(methods->overflow(&buf, 'A') == 'A');
    Require(buf.getStart != nullptr && buf.getStart == buf.putStart);
    Require(buf.getCurrent == buf.getStart);
    Require(buf.getEnd == buf.highWater && buf.getEnd - buf.getCurrent == 1);

    Require(methods->overflow(&buf, 'B') == 'B');
    Require(buf.getCurrent == buf.getStart);
    Require(buf.getEnd == buf.highWater && buf.getEnd - buf.getCurrent == 2);

    ++buf.getCurrent;
    Require(methods->overflow(&buf, 'C') == 'C');
    Require(buf.getCurrent == buf.getStart + 1);
    Require(buf.getEnd == buf.highWater && buf.getEnd - buf.getCurrent == 2);
    Require(buf.getCurrent[0] == 'B' && buf.getCurrent[1] == 'C');
    methods->destroy(&buf);

    GuestStringbuf outputOnly{};
    outputOnly.mode = Output;
    _ZNSt3__16localeC1Ev_nid_postfix(&outputOnly.locale);
    Require(outputOnly.vtable->overflow(&outputOnly, 'X') == 'X');
    Require(outputOnly.getStart == nullptr && outputOnly.getCurrent == nullptr && outputOnly.getEnd == nullptr);
    outputOnly.vtable->destroy(&outputOnly);
}

void TestSeekToStartNeedsNoArea() {
    for (const std::uint32_t mode : {Input, Output}) {
        GuestStringbuf buf{};
        buf.mode = mode;
        _ZNSt3__16localeC1Ev_nid_postfix(&buf.locale);
        const GuestString initial("hello");
        _ZNSt3__115basic_stringbufIcNS_11char_traitsIcEENS_9allocatorIcEEE3strERKNS_12basic_stringIcS2_S4_EE_nid_postfix(&buf, &initial);
        const auto* methods = buf.vtable;
        const auto move = [&] {
            Require(mode == Input ? methods->uflow(&buf) == 'h' : methods->overflow(&buf, 'h') == 'h');
        };
        move();
        Require(methods->seekoff(&buf, 0, 0, Input | Output).offset == 0);
        Require(buf.getCurrent == buf.getStart && buf.putCurrent == buf.putStart);
        move();
        char* const get = buf.getCurrent;
        char* const getEnd = buf.getEnd;
        char* const put = buf.putCurrent;
        Require(methods->seekoff(&buf, 1, 0, Input | Output).offset == -1);
        Require(buf.getCurrent == get && buf.getEnd == getEnd && buf.putCurrent == put);
        Require(methods->seekoff(&buf, 0, 0, mode == Input ? Output : Input).offset == 0);
        if (mode == Output) {
            char read = 0;
            Require(buf.getCurrent == nullptr && buf.getEnd == nullptr);
            Require(methods->xsgetn(&buf, &read, 1) == 0 && methods->underflow(&buf) == GuestEof);
        }
        methods->destroy(&buf);
    }
}

void TestDeletingDestructor() {
    auto* buf = static_cast<GuestStringbuf*>(_Znwm_nid_postfix(sizeof(GuestStringbuf)));
    new (buf) GuestStringbuf{};
    _ZNSt3__16localeC1Ev_nid_postfix(&buf->locale);
    const GuestString initial("hello");
    _ZNSt3__115basic_stringbufIcNS_11char_traitsIcEENS_9allocatorIcEEE3strERKNS_12basic_stringIcS2_S4_EE_nid_postfix(buf, &initial);
    const std::string_view extra = "012345678901234567890123456789";
    Require(buf->vtable->xsputn(buf, extra.data(), static_cast<std::int64_t>(extra.size())) == static_cast<std::int64_t>(extra.size()));
    Require(buf->storage.IsLong());
    buf->vtable->deleteObject(buf);
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    TestVtableMetadataAndDynamicCast();
    TestVirtualDispatch();
    TestOverflowUpdatesGetEnd();
    TestSeekToStartNeedsNoArea();
    TestDeletingDestructor();
    return 0;
}
