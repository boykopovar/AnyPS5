#include "GuardedBuffer.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/LibcxxStreambufTransfer.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "Streambuf lifecycle check failed at line %u\n", location.line());
        std::abort();
    }
}

struct Fixture {
    std::uint64_t before = 0x0123456789abcdef;
    LibcxxStreambuf stream{};
    std::uint64_t after = 0xfedcba9876543210;
};

struct TestFacet {
    GuestLocale::LibcxxFacet base;
    const LibcxxStreambuf* stream;
    const LibcxxStreambufVtable* observedVtable = nullptr;
    unsigned releases = 0;
};

void APS5_VABI OnZeroShared(GuestLocale::LibcxxFacet* base) {
    auto& facet = *reinterpret_cast<TestFacet*>(base);
    ++facet.releases;
    facet.observedVtable = facet.stream->vtable;
}

const LibcxxStreambufVtable* TestDestruction(void (APS5_VABI* destroy)(LibcxxStreambuf*)) {
    Fixture fixture;
    auto& stream = fixture.stream;
    const LibcxxStreambufVtable derivedVtable{};
    stream.vtable = &derivedVtable;
    char buffer[] = "abcdef";
    stream.getStart = buffer;
    stream.getCurrent = buffer + 1;
    stream.getEnd = buffer + 2;
    stream.putStart = buffer + 3;
    stream.putCurrent = buffer + 4;
    stream.putEnd = buffer + 5;

    const GuestLocale::LibcxxFacetVtable methods{nullptr, nullptr, OnZeroShared};
    TestFacet facet{{&methods, -1}, &stream};
    GuestLocale::LibcxxLocaleId id{};
    _ZNSt3__16locale14__install_ctorERKS0_PNS0_5facetEl_nid_postfix(
        &stream.locale, _ZNSt3__16locale7classicEv_nid_postfix(), &facet.base,
        _ZNSt3__16locale2id5__getEv_nid_postfix(&id));
    Require(facet.base.sharedOwners == 0 && facet.releases == 0);

    destroy(&stream);

    Require(facet.base.sharedOwners == -1 && facet.releases == 1);
    Require(stream.vtable && stream.vtable != &derivedVtable);
    Require(facet.observedVtable == stream.vtable);
    Require(stream.vtable->destroy != nullptr);
    Require(stream.vtable->deleteObject != nullptr);
    struct {
        std::ptrdiff_t offsetToTop;
        const LibcException::ClassTypeRecord* type;
    } metadata{};
    const auto addressPoint = reinterpret_cast<std::uintptr_t>(stream.vtable);
    std::memcpy(&metadata, reinterpret_cast<const void*>(addressPoint - sizeof(metadata)), sizeof(metadata));
    Require(metadata.offsetToTop == 0);
    Require(metadata.type != nullptr);
    Require(std::strcmp(metadata.type->name, "NSt3__115basic_streambufIcNS_11char_traitsIcEEEE") == 0);
    Require(stream.getStart == buffer && stream.getCurrent == buffer + 1 && stream.getEnd == buffer + 2);
    Require(stream.putStart == buffer + 3 && stream.putCurrent == buffer + 4 && stream.putEnd == buffer + 5);
    Require(fixture.before == 0x0123456789abcdef && fixture.after == 0xfedcba9876543210);
    return stream.vtable;
}

void TestConstruction() {
    Fixture fixture;
    auto& stream = fixture.stream;
    const LibcxxStreambufVtable originalVtable{};
    stream.vtable = &originalVtable;
    char sentinel = 'x';
    stream.getStart = stream.getCurrent = stream.getEnd = &sentinel;
    stream.putStart = stream.putCurrent = stream.putEnd = &sentinel;

    _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEEC2Ev_nid_postfix(&stream);

    Require(stream.vtable && stream.vtable != &originalVtable);
    Require(stream.getStart == nullptr && stream.getCurrent == nullptr && stream.getEnd == nullptr);
    Require(stream.putStart == nullptr && stream.putCurrent == nullptr && stream.putEnd == nullptr);
    const auto* classic = _ZNSt3__16locale7classicEv_nid_postfix();
    Require(stream.locale.imp != nullptr && stream.locale.imp == classic->imp);
    Require(_ZNKSt3__16localeeqERKS0__nid_postfix(&stream.locale, classic));
    Require(stream.vtable->sync(&stream) == 0 && stream.vtable->showmanyc(&stream) == 0);
    Require(stream.vtable->uflow(&stream) == -1);
    Require(stream.vtable->xsgetn(&stream, &sentinel, 1) == 0);
    Require(stream.vtable->xsputn(&stream, &sentinel, 1) == 0);
    Require(sentinel == 'x');

    const auto* methods = stream.vtable;
    methods->destroy(&stream);
    Require(stream.vtable == methods);
    Require(fixture.before == 0x0123456789abcdef && fixture.after == 0xfedcba9876543210);
}

void TestRejectedStorage() {
    GuardedBuffer buffer;
    const LibcxxStreambufVtable originalVtable{};
    auto* const slot = buffer.At<const LibcxxStreambufVtable*>(1);
    *slot = &originalVtable;
    auto* const split = reinterpret_cast<LibcxxStreambuf*>(slot);
    auto* const unreadable = reinterpret_cast<LibcxxStreambuf*>(slot + 1);
    using Lifecycle = void (APS5_VABI*)(LibcxxStreambuf*);
    const Lifecycle methods[] = {
        _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEEC2Ev_nid_postfix,
        _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEED2Ev_nid_postfix,
    };
    for (auto method : methods) {
        for (auto* storage : {split, unreadable}) {
            bool rejected = false;
            try {
                method(storage);
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            Require(rejected);
            Require(*slot == &originalVtable);
        }
    }
}

}

int main() {
    const auto* methods = TestDestruction(_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEED2Ev_nid_postfix);
    TestDestruction(methods->destroy);
    TestConstruction();
    TestRejectedStorage();
}
