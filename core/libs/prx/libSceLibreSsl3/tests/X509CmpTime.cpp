#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", message);
    std::abort();
}

long allocations = 0;

void* APS5_VABI Allocate(std::size_t size) { void* p = std::malloc(size ? size : 1); if (p) ++allocations; return p; }
void APS5_VABI Release(void* pointer) { if (pointer) --allocations; std::free(pointer); }
void* APS5_VABI Callocate(std::size_t count, std::size_t size) { void* p = std::calloc(count ? count : 1, size ? size : 1); if (p) ++allocations; return p; }
void* APS5_VABI Reallocate(void* pointer, std::size_t size) { if (!pointer) return Allocate(size); return std::realloc(pointer, size); }
void* APS5_VABI Align(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI Realign(void*, std::size_t) { throw std::runtime_error("unexpected aligned reallocation"); }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }

void RegisterHeap() {
    std::array<void*, 10> api{reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Release),
        reinterpret_cast<void*>(Callocate), reinterpret_cast<void*>(Reallocate), reinterpret_cast<void*>(Align),
        reinterpret_cast<void*>(Realign), reinterpret_cast<void*>(PosixAlign)};
    ApplicationHeapRegister_nid_no_patch(api.data());
}

Asn1String Time(const char* text, std::int32_t type) {
    Asn1String value{};
    value.type = type;
    value.data = reinterpret_cast<unsigned char*>(const_cast<char*>(text));
    value.length = static_cast<std::int32_t>(std::strlen(text));
    return value;
}

void Run() {
    const long baseline = allocations;

    {
        const Asn1String past = Time("200101000000Z", 0);
        Require(X509_cmp_current_time_nid_postfix(&past) == -1, "a past UTCTime compares less");
    }
    {
        const Asn1String future = Time("20991231235959Z", 0);
        Require(X509_cmp_current_time_nid_postfix(&future) == 1, "a future GeneralizedTime compares greater");
    }
    {
        const Asn1String futureUtc = Time("491231235959Z", 0);
        Require(X509_cmp_current_time_nid_postfix(&futureUtc) == 1, "a future UTCTime compares greater");
    }
    {
        const Asn1String earlyGeneralized = Time("20200101000000Z", 0);
        Require(X509_cmp_current_time_nid_postfix(&earlyGeneralized) == 0, "a GeneralizedTime before 2050 is refused");
    }
    {
        const Asn1String missingZulu = Time("200101000000", 0);
        Require(X509_cmp_current_time_nid_postfix(&missingZulu) == 0, "a missing Z is refused");
    }
    {
        const Asn1String invalidDay = Time("240230000000Z", 0);
        Require(X509_cmp_current_time_nid_postfix(&invalidDay) == 0, "an invalid day is refused");
    }
    {
        const Asn1String letters = Time("2401010000ABZ", 0);
        Require(X509_cmp_current_time_nid_postfix(&letters) == 0, "a non-digit is refused");
    }
    {
        const Asn1String shortTime = Time("240101000Z", 0);
        Require(X509_cmp_current_time_nid_postfix(&shortTime) == 0, "a short time is refused");
    }
    {
        const Asn1String wrongType = Time("240101000000Z", 24);
        Require(X509_cmp_current_time_nid_postfix(&wrongType) == 0, "a mismatched type is refused");
    }
    Require(X509_cmp_current_time_nid_postfix(nullptr) == 0, "a null time is refused");
    Require(allocations == baseline, "the time checks allocate nothing");
}

}

int main() {
    RegisterHeap();
    try {
        Run();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "X509_cmp_current_time tests threw: %s\n", error.what());
        return 1;
    }
    std::puts("libSceLibreSsl3 X509_cmp_current_time tests passed");
    return 0;
}
