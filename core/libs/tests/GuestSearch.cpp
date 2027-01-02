#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <cstring>
#include <cstdio>
#include <source_location>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif
using Comparator = int (APS5_VABI *)(const void*, const void*);

static void Require(bool value, std::source_location location = std::source_location::current()) {
    if (!value) { std::fprintf(stderr, "Guest search failed at line %u\n", location.line()); std::abort(); }
}
struct Record { int key; char payload[13]; };
static int calls = 0;
static int APS5_VABI Compare(const void* key, const void* record) {
    ++calls;
    const int left = *static_cast<const int*>(key);
    const int right = static_cast<const Record*>(record)->key;
    return (left > right) - (left < right);
}
static int answer = 0;
static const void* seenKey = nullptr;
static std::array<const void*, 64> probes{};
static int APS5_VABI Fixed(const void* key, const void* element) {
    seenKey = key;
    if (calls < static_cast<int>(probes.size())) probes[static_cast<std::size_t>(calls)] = element;
    ++calls;
    return answer;
}
static int APS5_VABI FixedWithContext(const void* key, const void* element, void*) {
    return Fixed(key, element);
}
static bool ProbedOnly(const void* address) {
    for (int index = 0; index < calls && index < static_cast<int>(probes.size()); ++index)
        if (probes[static_cast<std::size_t>(index)] != address) return false;
    return true;
}
int main() {
    const std::array<Record, 6> records{{{1, "one"}, {3, "three"}, {5, "five"},
        {5, "duplicate"}, {7, "seven"}, {9, "nine"}}};
    std::array<unsigned char, sizeof(records)> before{};
    std::memcpy(before.data(), records.data(), sizeof(records));
    for (int key = 0; key <= 10; ++key) {
        calls = 0;
        const auto* found = static_cast<Record*>(bsearch_nid_postfix(&key, records.data(), records.size(), sizeof(Record), Compare));
        Require(calls <= 3);
        if (key % 2) Require(found && found->key == key && found >= records.data() && found < records.data() + records.size());
        else Require(!found);
    }
    Require(std::memcmp(before.data(), records.data(), sizeof(records)) == 0);
    calls = 0;
    int key = 1;
    Require(bsearch_nid_postfix(&key, nullptr, 0, sizeof(Record), Compare) == nullptr && calls == 0);
    Require(bsearch_nid_postfix(&key, records.data(), 1, sizeof(Record), Compare) == records.data());
    key = 2;
    Require(!bsearch_nid_postfix(&key, records.data(), 1, sizeof(Record), Compare));
    bool rejected = false;
    try { bsearch_nid_postfix(&key, records.data(), std::numeric_limits<std::size_t>::max(), sizeof(Record), Compare); }
    catch (const std::overflow_error&) { rejected = true; }
    Require(rejected);
    rejected = false;
    try { bsearch_nid_postfix(&key, records.data(), 1, sizeof(Record), nullptr); }
    catch (const std::invalid_argument&) { rejected = true; }
    Require(rejected);
    {
        calls = 0;
        answer = -1;
        Require(bsearch_nid_postfix(&key, nullptr, 5, sizeof(Record), Fixed) == nullptr && calls == 3);
        Require(probes[0] == reinterpret_cast<const void*>(2 * sizeof(Record)));
        Require(probes[1] == reinterpret_cast<const void*>(sizeof(Record)) && probes[2] == nullptr);
        calls = 0;
        answer = 1;
        Require(bsearch_nid_postfix(&key, nullptr, 5, sizeof(Record), Fixed) == nullptr && calls == 2);
        Require(probes[0] == reinterpret_cast<const void*>(2 * sizeof(Record)));
        Require(probes[1] == reinterpret_cast<const void*>(4 * sizeof(Record)));
        calls = 0;
        answer = 0;
        Require(bsearch_nid_postfix(&key, nullptr, 5, sizeof(Record), Fixed) == reinterpret_cast<void*>(2 * sizeof(Record)) && calls == 1);
        calls = 0;
    }
    rejected = false;
    try { bsearch_nid_postfix(&key, records.data(), 5, 0, nullptr); }
    catch (const std::invalid_argument&) { rejected = true; }
    Require(rejected);

    {
        struct ZeroStride { int answer; void* result; int calls; };
        const std::array<ZeroStride, 3> cases{{{0, const_cast<Record*>(records.data()), 1}, {-1, nullptr, 3}, {1, nullptr, 2}}};
        for (const auto& entry : cases) {
            answer = entry.answer;
            calls = 0;
            seenKey = nullptr;
            Require(bsearch_nid_postfix(&key, records.data(), 5, 0, Fixed) == entry.result);
            Require(calls == entry.calls && seenKey == &key && ProbedOnly(records.data()));
            calls = 0;
            seenKey = nullptr;
            Require(bsearch_s_nid_postfix(&key, records.data(), 5, 0, FixedWithContext, nullptr) == entry.result);
            Require(calls == entry.calls && seenKey == &key && ProbedOnly(records.data()));
        }
        for (const int fixed : {-1, 1}) {
            answer = fixed;
            calls = 0;
            Require(bsearch_nid_postfix(&key, records.data(), std::numeric_limits<std::size_t>::max(), 0, Fixed) == nullptr);
            Require(calls == 64 && ProbedOnly(records.data()));
        }
        answer = 0;
        calls = 0;
        seenKey = &key;
        Require(bsearch_nid_postfix(nullptr, records.data(), records.size(), sizeof(Record), Fixed) == &records[3]);
        Require(calls == 1 && seenKey == nullptr);
        answer = -1;
        calls = 0;
        seenKey = &key;
        Require(bsearch_nid_postfix(nullptr, records.data(), records.size(), sizeof(Record), Fixed) == nullptr);
        Require(calls == 3 && seenKey == nullptr);
        Require(probes[0] == &records[3] && probes[1] == &records[1] && probes[2] == &records[0]);
        calls = 0;
        seenKey = &key;
        Require(bsearch_nid_postfix(nullptr, records.data(), 5, 0, Fixed) == nullptr);
        Require(calls == 3 && seenKey == nullptr && ProbedOnly(records.data()));
    }

    {
        std::array<Record, 6> table = records;
        std::size_t nel = table.size();
        calls = 0;
        int probe = 5;
        auto* hit = static_cast<Record*>(lfind_nid_postfix(&probe, table.data(), &nel, sizeof(Record), Compare));
        Require(hit && hit == table.data() + 2 && calls == 3);
        Require(nel == table.size());
        Require(std::strcmp(hit->payload, "five") == 0);
        probe = 4;
        calls = 0;
        Require(lfind_nid_postfix(&probe, table.data(), &nel, sizeof(Record), Compare) == nullptr);
        Require(calls == static_cast<int>(table.size()));
        std::size_t empty = 0;
        calls = 0;
        Require(lfind_nid_postfix(&probe, table.data(), &empty, sizeof(Record), Compare) == nullptr);
        Require(calls == 0);
        calls = 0;
        Require(lfind_nid_postfix(&probe, nullptr, &empty, sizeof(Record), Compare) == nullptr);
        Require(calls == 0);
    }

    {
        std::array<Record, 8> buffer{};
        for (std::size_t index = 0; index < records.size(); ++index) buffer[index] = records[index];
        const auto before_lsearch = buffer;
        std::size_t nel = records.size();
        Record present{5, "already"};
        calls = 0;
        auto* found = static_cast<Record*>(lsearch_nid_postfix(&present.key, buffer.data(), &nel, sizeof(Record), Compare));
        Require(found == buffer.data() + 2 && nel == records.size() && calls == 3);
        Require(std::memcmp(buffer.data(), before_lsearch.data(), sizeof(buffer)) == 0);
        Record fresh{4, "appended"};
        calls = 0;
        auto* appended = static_cast<Record*>(lsearch_nid_postfix(&fresh.key, buffer.data(), &nel, sizeof(Record), Compare));
        Require(appended == buffer.data() + records.size());
        Require(appended->key == 4 && nel == records.size() + 1);
        Require(calls == static_cast<int>(records.size()));
        Require(std::memcmp(appended, &fresh, sizeof(Record)) == 0);
        std::size_t zero = 0;
        Record first{42, "first"};
        calls = 0;
        auto* seeded = static_cast<Record*>(lsearch_nid_postfix(&first.key, buffer.data() + 7, &zero, sizeof(Record), Compare));
        Require(seeded == buffer.data() + 7 && zero == 1 && calls == 0);
        Require(std::memcmp(seeded, &first, sizeof(Record)) == 0);
    }

    {
        bool caught = false;
        std::size_t nel = 1;
        calls = 0;
        answer = 1;
        nel = 3;
        Require(lfind_nid_postfix(&key, nullptr, &nel, sizeof(Record), Fixed) == nullptr && calls == 3 && nel == 3);
        Require(probes[0] == nullptr && probes[1] == reinterpret_cast<const void*>(sizeof(Record)));
        Require(probes[2] == reinterpret_cast<const void*>(2 * sizeof(Record)));
        calls = 0;
        answer = 0;
        Require(lfind_nid_postfix(&key, nullptr, &nel, sizeof(Record), Fixed) == nullptr && calls == 1);
        calls = 0;
        nel = 1;
        try { lfind_nid_postfix(&key, records.data(), &nel, sizeof(Record), nullptr); }
        catch (const std::invalid_argument&) { caught = true; }
        Require(caught);
        nel = records.size();
        answer = -1;
        calls = 0;
        seenKey = &key;
        Require(lfind_nid_postfix(nullptr, records.data(), &nel, sizeof(Record), Fixed) == nullptr);
        Require(calls == static_cast<int>(records.size()) && seenKey == nullptr && probes[5] == &records[5]);
        answer = 0;
        calls = 0;
        seenKey = &key;
        Require(lfind_nid_postfix(nullptr, records.data(), &nel, sizeof(Record), Fixed) == records.data());
        Require(calls == 1 && seenKey == nullptr && nel == records.size());
        nel = 1;
        caught = false;
        try { lsearch_nid_postfix(&key, nullptr, &nel, sizeof(Record), Compare); }
        catch (const std::invalid_argument&) { caught = true; }
        Require(caught);
        caught = false;
        try { lsearch_nid_postfix(nullptr, const_cast<Record*>(records.data()), &nel, sizeof(Record), Compare); }
        catch (const std::invalid_argument&) { caught = true; }
        Require(caught && nel == 1);
        caught = false;
        try { lfind_nid_postfix(&key, records.data(), nullptr, sizeof(Record), Compare); }
        catch (const std::invalid_argument&) { caught = true; }
        Require(caught);
        std::size_t huge = std::numeric_limits<std::size_t>::max();
        calls = 0;
        caught = false;
        try { lfind_nid_postfix(&key, records.data(), &huge, sizeof(Record), Compare); }
        catch (const std::overflow_error&) { caught = true; }
        Require(caught && calls == 0 && huge == std::numeric_limits<std::size_t>::max());
        caught = false;
        Record scratch{};
        try { lsearch_nid_postfix(&key, &scratch, &huge, sizeof(Record), Compare); }
        catch (const std::overflow_error&) { caught = true; }
        Require(caught && calls == 0 && huge == std::numeric_limits<std::size_t>::max());
    }

    {
        std::array<Record, 6> table = records;
        const auto untouched = table;
        std::size_t nel = table.size();
        calls = 0;
        Require(lfind_nid_postfix(&key, table.data(), &nel, 0, Compare) == nullptr && nel == table.size());
        Require(lfind_nid_postfix(nullptr, nullptr, &nel, 0, nullptr) == nullptr && nel == table.size());
        Require(lsearch_nid_postfix(&key, table.data(), &nel, 0, Compare) == table.data() && nel == table.size() + 1);
        Require(lsearch_nid_postfix(nullptr, table.data(), &nel, 0, nullptr) == table.data() && nel == table.size() + 2);
        Require(lsearch_nid_postfix(nullptr, nullptr, &nel, 0, nullptr) == nullptr && nel == table.size() + 3);
        std::size_t empty = 0;
        Require(lsearch_nid_postfix(&key, table.data(), &empty, 0, Compare) == table.data() && empty == 1);
        std::size_t huge = std::numeric_limits<std::size_t>::max();
        Require(lfind_nid_postfix(&key, table.data(), &huge, 0, Compare) == nullptr && huge == std::numeric_limits<std::size_t>::max());
        Require(lsearch_nid_postfix(&key, table.data(), &huge, 0, Compare) == table.data() && huge == 0);
        Require(calls == 0 && std::memcmp(table.data(), untouched.data(), sizeof(table)) == 0);
    }

    {
#ifdef _WIN32
        const std::size_t pageSize = 4096;
        void* page = VirtualAlloc(nullptr, pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Require(page != nullptr);
#else
        const std::size_t pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE) > 0 ? sysconf(_SC_PAGESIZE) : 4096);
        void* page = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(page != MAP_FAILED);
#endif
        const std::size_t three = 3;
        std::memcpy(page, &three, sizeof(three));
#ifdef _WIN32
        DWORD oldProtect = 0;
        Require(VirtualProtect(page, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
        Require(mprotect(page, pageSize, PROT_READ) == 0);
#endif
        auto* readOnlyCount = static_cast<std::size_t*>(page);
        auto* unmappedCount = reinterpret_cast<std::size_t*>(std::uintptr_t{0x10});
        auto rejectsKeepingErrno = [](auto call) {
            errno = 71;
            bool caught = false;
            try { call(); }
            catch (const std::invalid_argument&) { caught = true; }
            return caught && errno == 71;
        };
        std::array<Record, 4> table{{{1, "one"}, {3, "three"}, {5, "five"}, {}}};
        const auto saved = table;
        int present = 3;
        int absent = 4;
        calls = 0;
        Require(rejectsKeepingErrno([&] { lfind_nid_postfix(&present, table.data(), unmappedCount, sizeof(Record), Compare); }) && calls == 0);
        Require(rejectsKeepingErrno([&] { lsearch_nid_postfix(&present, table.data(), unmappedCount, sizeof(Record), Compare); }) && calls == 0);
        Require(lfind_nid_postfix(&present, table.data(), readOnlyCount, sizeof(Record), Compare) == &table[1]);
        Require(lsearch_nid_postfix(&present, table.data(), readOnlyCount, sizeof(Record), Compare) == &table[1]);
        Require(rejectsKeepingErrno([&] { lsearch_nid_postfix(&absent, table.data(), readOnlyCount, sizeof(Record), Compare); }));
        Require(*readOnlyCount == 3 && std::memcmp(table.data(), saved.data(), sizeof(table)) == 0);
        answer = -1;
        calls = 0;
        std::size_t appendCount = table.size();
        const void* unmappedKey = reinterpret_cast<const void*>(std::uintptr_t{0x10});
        Require(rejectsKeepingErrno([&] { lsearch_nid_postfix(unmappedKey, table.data(), &appendCount, sizeof(Record), Fixed); }));
        Require(appendCount == table.size() && calls == static_cast<int>(table.size()));
        Require(std::memcmp(table.data(), saved.data(), sizeof(table)) == 0);
        answer = 0;
        Record staged{7, "staged"};
        std::size_t emptyCount = 0;
        calls = 0;
        Require(rejectsKeepingErrno([&] { lsearch_nid_postfix(&staged, static_cast<Record*>(page), &emptyCount, sizeof(Record), Fixed); }));
        Require(emptyCount == 1 && calls == 0 && *readOnlyCount == 3);
#ifdef _WIN32
        VirtualFree(page, 0, MEM_RELEASE);
#else
        munmap(page, pageSize);
#endif
    }
}
