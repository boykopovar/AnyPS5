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
long allocationAttempts = 0;

void* APS5_VABI Allocate(std::size_t size) { ++allocationAttempts; void* p = std::malloc(size ? size : 1); if (p) ++allocations; return p; }
void APS5_VABI Release(void* pointer) { if (pointer) --allocations; std::free(pointer); }
void* APS5_VABI Callocate(std::size_t count, std::size_t size) { ++allocationAttempts; void* p = std::calloc(count ? count : 1, size ? size : 1); if (p) ++allocations; return p; }
void* APS5_VABI Reallocate(void* pointer, std::size_t size) { if (!pointer) return Allocate(size); ++allocationAttempts; return std::realloc(pointer, size); }
void* APS5_VABI Align(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI Realign(void*, std::size_t) { throw std::runtime_error("unexpected aligned reallocation"); }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }

void RegisterHeap() {
    std::array<void*, 10> api{reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Release),
        reinterpret_cast<void*>(Callocate), reinterpret_cast<void*>(Reallocate), reinterpret_cast<void*>(Align),
        reinterpret_cast<void*>(Realign), reinterpret_cast<void*>(PosixAlign)};
    ApplicationHeapRegister_nid_no_patch(api.data());
}

Asn1String Time(const char* text) {
    Asn1String value{};
    value.type = 23;
    value.data = reinterpret_cast<unsigned char*>(const_cast<char*>(text));
    value.length = static_cast<std::int32_t>(std::strlen(text));
    return value;
}

struct DiffCase {
    const char* from;
    const char* to;
    int days;
    int seconds;
};

const DiffCase Cases[] = {
    {"240101000000Z", "240101000000Z", 0, 0},
    {"240228000000Z", "240229000000Z", 1, 0},
    {"240229000000Z", "240301000000Z", 1, 0},
    {"230301000000Z", "240301000000Z", 366, 0},
    {"240101000000Z", "250101000000Z", 366, 0},
    {"250101000000Z", "240101000000Z", -366, 0},
    {"240101000000Z", "240101000010Z", 0, 10},
    {"240101000010Z", "240101000000Z", 0, -10},
    {"240101235959Z", "240102000001Z", 0, 2},
    {"240102000000Z", "240101000000Z", -1, 0},
    {"20240101000000Z", "20250201000000Z", 397, 0},
    {"991231235959Z", "000101000000Z", 0, 1},
    {"19000228000000Z", "19000301000000Z", 1, 0},
    {"21000228000000Z", "21000301000000Z", 1, 0},
    {"19691231235959Z", "19700101000000Z", 0, 1},
};

void CheckDiff(const DiffCase& test) {
    const Asn1String from = Time(test.from);
    const Asn1String to = Time(test.to);
    int days = 0;
    int seconds = 0;
    Require(ASN1_TIME_diff_nid_postfix(&days, &seconds, &from, &to) == 1, "the difference is computed");
    Require(days == test.days, "the day difference matches");
    Require(seconds == test.seconds, "the second difference matches");
}

void Run() {
    const long baseline = allocations;
    const long attemptsBaseline = allocationAttempts;
    for (const auto& test : Cases) CheckDiff(test);

    int days = 0;
    int seconds = 0;
    {
        const Asn1String invalidDay = Time("240230000000Z");
        const Asn1String valid = Time("240301000000Z");
        Require(ASN1_TIME_diff_nid_postfix(&days, &seconds, &invalidDay, &valid) == 0, "an invalid day is refused");
    }
    {
        const Asn1String missingZulu = Time("240101000000");
        const Asn1String valid = Time("240101000000Z");
        Require(ASN1_TIME_diff_nid_postfix(&days, &seconds, &missingZulu, &valid) == 0, "a missing Z is refused");
    }
    {
        const Asn1String letters = Time("2401010000ABZ");
        const Asn1String valid = Time("240101000000Z");
        Require(ASN1_TIME_diff_nid_postfix(&days, &seconds, &letters, &valid) == 0, "a non-digit is refused");
    }
    {
        const Asn1String shortTime = Time("240101000Z");
        const Asn1String valid = Time("240101000000Z");
        Require(ASN1_TIME_diff_nid_postfix(&days, &seconds, &shortTime, &valid) == 0, "a short time is refused");
    }
    {
        const Asn1String valid = Time("240101000000Z");
        bool threw = false;
        try {
            ASN1_TIME_diff_nid_postfix(nullptr, &seconds, &valid, &valid);
        } catch (const std::exception&) {
            threw = true;
        }
        Require(threw, "a null output throws");
    }
    {
        const Asn1String past = Time("20000101000000Z");
        const Asn1String future = Time("20991231235959Z");
        int nullDays = 0;
        int nullSeconds = 0;
        Require(ASN1_TIME_diff_nid_postfix(&nullDays, &nullSeconds, nullptr, &past) == 1, "a null start means now");
        Require(nullDays <= 0, "a past end is behind now");
        Require(ASN1_TIME_diff_nid_postfix(&nullDays, &nullSeconds, nullptr, &future) == 1, "a null start means now");
        Require(nullDays > 0, "a future end is ahead of now");
    }

    Require(allocations == baseline, "the time checks allocate nothing");
    Require(allocationAttempts == attemptsBaseline, "the time checks make no allocation calls");
}

}

int main() {
    RegisterHeap();
    try {
        Run();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ASN1_TIME_diff tests threw: %s\n", error.what());
        return 1;
    }
    std::puts("libSceLibreSsl3 ASN1_TIME_diff tests passed");
    return 0;
}
