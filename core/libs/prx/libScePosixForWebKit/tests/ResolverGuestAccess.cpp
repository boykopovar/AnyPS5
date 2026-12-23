#include "prx/libScePosixForWebKit/include/Api.hpp"
#include "prx/libScePosixForWebKit/GuestResolver.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "resolver guest access check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction>
void Reject(TAction action) {
    try { action(); }
    catch (const std::invalid_argument&) { return; }
    Require(false);
}

class Pages {
public:
    Pages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        data = static_cast<char*>(VirtualAlloc(nullptr, size * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(data != nullptr);
        DWORD previous;
        Require(VirtualProtect(data + size, size, PAGE_NOACCESS, &previous));
#else
        size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        data = static_cast<char*>(mmap(nullptr, size * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        Require(data != MAP_FAILED);
        Require(mprotect(data + size, size, PROT_NONE) == 0);
#endif
    }

    ~Pages() {
#ifdef _WIN32
        VirtualFree(data, 0, MEM_RELEASE);
#else
        munmap(data, size * 2);
#endif
    }

    char* End(std::size_t bytes = 0) { return data + size - bytes; }

    void ReadOnly() {
#ifdef _WIN32
        DWORD previous;
        Require(VirtualProtect(data, size, PAGE_READONLY, &previous));
#else
        Require(mprotect(data, size, PROT_READ) == 0);
#endif
    }

private:
    char* data = nullptr;
    std::size_t size = 0;
};

void AddressInfo() {
    Pages names;
    Pages services;
    Pages output;
    char* node = names.End(10);
    char* service = services.End(4);
    std::memcpy(node, "127.0.0.1", 10);
    std::memcpy(service, "443", 4);
    names.ReadOnly();
    services.ReadOnly();
    GuestResolver::AddressInfo hints{};
    hints.flags = 14;
    hints.family = 2;
    hints.socketType = 1;
    GuestResolver::AddressInfo* result = nullptr;
    Require(getaddrinfo_nid_postfix(node, service, &hints, &result) == 0 && result);
    Require(result->canonicalName && std::strcmp(result->canonicalName, node) == 0);
    const auto* address = static_cast<const unsigned char*>(result->address);
    const std::array<unsigned char, 8> expected{16, 2, 1, 187, 127, 0, 0, 1};
    Require(std::equal(expected.begin(), expected.end(), address));
    freeaddrinfo_nid_postfix(result);

    result = reinterpret_cast<GuestResolver::AddressInfo*>(1);
    Require(getaddrinfo_nid_postfix(names.End(), service, &hints, &result) == 4 && result == nullptr);
    Require(getaddrinfo_nid_postfix(node, services.End(), &hints, &result) == 4 && result == nullptr);
    hints.family = 1234;
    Require(getaddrinfo_nid_postfix(names.End(), services.End(), &hints, &result) == 5 && result == nullptr);
    hints.family = 2;
    hints.socketType = 3;
    Require(getaddrinfo_nid_postfix(names.End(), services.End(), &hints, &result) == 9 && result == nullptr);
    hints.socketType = 1;
    auto** readOnlyResult = reinterpret_cast<GuestResolver::AddressInfo**>(output.End(sizeof(result)));
    *readOnlyResult = reinterpret_cast<GuestResolver::AddressInfo*>(1);
    output.ReadOnly();
    Require(getaddrinfo_nid_postfix(node, service, &hints, readOnlyResult) == 4);
    Require(*readOnlyResult == reinterpret_cast<GuestResolver::AddressInfo*>(1));
}

void NumericCanonicalNames() {
    struct Case {
        const char* name;
        int family;
    };
    const Case cases[] = {
        {"127.0.0.1", 2},
        {"::1", 28},
        {"0:0:0:0:0:0:0:1", 28},
        {"2001:0DB8:0:0::1", 28},
        {"::FFFF:127.0.0.1", 28}
    };
    for (const auto& item : cases) {
        for (const int numeric : {0, 4}) {
            for (const int socketType : {1, 2}) {
                GuestResolver::AddressInfo hints{};
                hints.flags = 2 | 8 | numeric;
                hints.family = item.family;
                hints.socketType = socketType;
                GuestResolver::AddressInfo* result = nullptr;
                Require(getaddrinfo_nid_postfix(item.name, "443", &hints, &result) == 0 && result);
                for (auto* entry = result; entry; entry = entry->next) {
                    Require(entry->family == item.family && entry->socketType == socketType);
                    Require(entry->canonicalName && std::strcmp(entry->canonicalName, item.name) == 0);
                }
                freeaddrinfo_nid_postfix(result);
            }
        }
    }
}

void NumericIPv4() {
    GuestResolver::AddressInfo hints{};
    hints.socketType = 1;
    const std::array<unsigned char, 8> expected{16, 2, 1, 187, 127, 0, 0, 1};
    for (const auto* name : {"127.1", "0177.0.1", "0x7f.0.00.1", "0X7F000001", "6425673729", "18446744075840258049"}) {
        for (const int family : {0, 2}) {
            hints.family = family;
            for (const int flags : {12, 14, 10}) {
                hints.flags = flags;
                GuestResolver::AddressInfo* result = nullptr;
                const int error = getaddrinfo_nid_postfix(name, "443", &hints, &result);
                if (error || !result) std::fprintf(stderr, "getaddrinfo(%s) family=%d flags=%d returned %d\n", name, family, flags, error);
                Require(error == 0 && result);
                for (auto* entry = result; entry; entry = entry->next) {
                    Require(entry->family == 2 && entry->addressLength == 16);
                    Require(std::equal(expected.begin(), expected.end(), static_cast<const unsigned char*>(entry->address)));
                    if (flags & 2) Require(entry->canonicalName && std::strcmp(entry->canonicalName, name) == 0);
                    else Require(!entry->canonicalName);
                }
                freeaddrinfo_nid_postfix(result);
            }
        }
    }
    hints.flags = 14;
    for (const auto* name : {"127.1 ", "127.0.0.1\t", "127.1 extra", "127.08", "127.16777216", "1.2.3.256"}) {
        GuestResolver::AddressInfo* result = reinterpret_cast<GuestResolver::AddressInfo*>(1);
        Require(getaddrinfo_nid_postfix(name, "443", &hints, &result) == 8 && !result);
    }
    GuestResolver::AddressInfo* result = nullptr;
    Require(getaddrinfo_nid_postfix("127.1 ", "65536", &hints, &result) == 9 && !result);
    hints.family = 28;
    Require(getaddrinfo_nid_postfix("127.1", "443", &hints, &result) == 8 && !result);
    hints.flags |= 0x800;
    for (const auto* name : {"0177.1", "127.1 "}) {
        Require(getaddrinfo_nid_postfix(name, "443", &hints, &result) == 0 && result);
        Require(result->family == 28 && result->addressLength == 28);
        const std::array<unsigned char, 16> mapped{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 255, 255, 127, 0, 0, 1};
        Require(std::equal(mapped.begin(), mapped.end(), static_cast<const unsigned char*>(result->address) + 8));
        Require(result->canonicalName && std::strcmp(result->canonicalName, name) == 0);
        freeaddrinfo_nid_postfix(result);
    }
}

void HostEntry() {
    Pages names;
    Pages output;
    Pages header;
    auto* node = names.End(10);
    std::memcpy(node, "127.0.0.1", 10);
    names.ReadOnly();
    auto* legacy = gethostbyname_nid_postfix(node);
    Require(legacy && std::strcmp(legacy->name, node) == 0);
    Reject([&] { gethostbyname_nid_postfix(names.End()); });

    GuestResolver::HostEntry entry{};
    GuestResolver::HostEntry* result = nullptr;
    auto* buffer = output.End(48);
    std::fill_n(buffer, 48, static_cast<char>(0x5a));
    int hostError = 77;
    Require(scePosixForWebKit_gethostbyname_r(node, &entry, buffer, 38, &result, &hostError) == 0);
    Require(result == &entry && hostError == 77);
    Require(entry.addresses == reinterpret_cast<char**>(buffer));
    Require(entry.addresses[0] == buffer + 24 && entry.addresses[1] == nullptr);
    Require(entry.aliases == reinterpret_cast<char**>(buffer + 16) && entry.aliases[0] == nullptr);
    Require(entry.name == buffer + 28 && std::strcmp(entry.name, node) == 0);
    Require(std::all_of(buffer + 38, output.End(), [](char value) { return value == 0x5a; }));
    Require(scePosixForWebKit_gethostbyname_r(node, &entry, buffer + 1, 45, &result,
        reinterpret_cast<int*>(names.End())) == 0);
    Require(entry.addresses == reinterpret_cast<char**>(buffer + 8));

    const auto before = entry;
    std::array<char, sizeof(entry)> saved;
    std::memcpy(saved.data(), &before, sizeof(before));
    std::fill_n(output.End(16), 16, static_cast<char>(0x5a));
    Reject([&] { scePosixForWebKit_gethostbyname_r(node, &entry, output.End(16), 128, &result, &hostError); });
    Require(result == nullptr && std::memcmp(&entry, saved.data(), sizeof(entry)) == 0);
    Require(std::all_of(output.End(16), output.End(), [](char value) { return value == 0x5a; }));

    auto* readOnlyEntry = reinterpret_cast<GuestResolver::HostEntry*>(header.End(sizeof(entry)));
    std::memcpy(readOnlyEntry, &entry, sizeof(entry));
    header.ReadOnly();
    std::fill_n(buffer, 48, static_cast<char>(0x5a));
    Reject([&] { scePosixForWebKit_gethostbyname_r(node, readOnlyEntry, buffer, 48, &result, &hostError); });
    Require(std::all_of(buffer, output.End(), [](char value) { return value == 0x5a; }));
    Require(std::memcmp(readOnlyEntry, saved.data(), sizeof(entry)) == 0);
    Reject([&] { scePosixForWebKit_gethostbyname_r(node, &entry, buffer, 48,
        reinterpret_cast<GuestResolver::HostEntry**>(output.End()), &hostError); });
    Reject([&] { scePosixForWebKit_gethostbyname_r(node, &entry, buffer, 0, &result,
        reinterpret_cast<int*>(output.End())); });
    Require(result == nullptr && errno == 34);
}

void StringLimits() {
    Pages boundary;
    char* longest = boundary.End(1024);
    std::fill_n(longest, 1023, '0');
    longest[1023] = '\0';
    boundary.ReadOnly();
    const auto* accepted = gethostbyname_nid_postfix(longest);
    Require(accepted && std::strlen(accepted->name) == 1023);

    GuestResolver::AddressInfo hints{};
    hints.flags = 12;
    hints.family = 2;
    hints.socketType = 1;
    for (const std::size_t length : {1024, 8192}) {
        const std::string text(length, '0');
        GuestResolver::AddressInfo* address = reinterpret_cast<GuestResolver::AddressInfo*>(1);
        errno = 77;
        Require(getaddrinfo_nid_postfix(text.c_str(), "80", &hints, &address) == 4 && address == nullptr);
        Require(errno == 77);
        address = reinterpret_cast<GuestResolver::AddressInfo*>(1);
        Require(getaddrinfo_nid_postfix("127.0.0.1", text.c_str(), &hints, &address) == 4 && address == nullptr);
        Require(errno == 77);
        Reject([&] { gethostbyname_nid_postfix(text.c_str()); });
        Require(errno == 77);

        GuestResolver::HostEntry entry{};
        const auto before = entry;
        GuestResolver::HostEntry* result = reinterpret_cast<GuestResolver::HostEntry*>(1);
        std::array<char, 128> buffer;
        buffer.fill('X');
        int hostError = 99;
        Reject([&] { scePosixForWebKit_gethostbyname_r(text.c_str(), &entry, buffer.data(), buffer.size(), &result, &hostError); });
        Require(result == nullptr && hostError == 99 && errno == 77);
        Require(std::memcmp(&entry, &before, sizeof(entry)) == 0);
        Require(std::all_of(buffer.begin(), buffer.end(), [](char value) { return value == 'X'; }));
    }
}

void FreeAddressInfo() {
    Pages nodes;
    errno = 77;
    freeaddrinfo_nid_postfix(nullptr);
    Require(errno == 77);

    errno = 77;
    freeaddrinfo_nid_postfix(reinterpret_cast<GuestResolver::AddressInfo*>(0x10));
    Require(errno == 77);

    errno = 77;
    freeaddrinfo_nid_postfix(reinterpret_cast<GuestResolver::AddressInfo*>(nodes.End()));
    Require(errno == 77);

    errno = 77;
    freeaddrinfo_nid_postfix(
        reinterpret_cast<GuestResolver::AddressInfo*>(nodes.End(sizeof(GuestResolver::AddressInfo) - 1)));
    Require(errno == 77);

    auto* tail = static_cast<GuestResolver::AddressInfo*>(std::calloc(1, sizeof(GuestResolver::AddressInfo)));
    auto* head = static_cast<GuestResolver::AddressInfo*>(std::calloc(1, sizeof(GuestResolver::AddressInfo)));
    Require(tail != nullptr && head != nullptr);
    tail->address = std::calloc(1, 16);
    tail->canonicalName = static_cast<char*>(std::malloc(10));
    Require(tail->address != nullptr && tail->canonicalName != nullptr);
    std::memcpy(tail->canonicalName, "127.0.0.1", 10);
    head->address = std::calloc(1, 16);
    head->canonicalName = static_cast<char*>(std::malloc(10));
    Require(head->address != nullptr && head->canonicalName != nullptr);
    std::memcpy(head->canonicalName, "localhost", 10);
    head->next = tail;
    errno = 77;
    freeaddrinfo_nid_postfix(head);
    Require(errno == 77);

    auto* broken = static_cast<GuestResolver::AddressInfo*>(std::calloc(1, sizeof(GuestResolver::AddressInfo)));
    Require(broken != nullptr);
    broken->address = std::calloc(1, 16);
    broken->canonicalName = static_cast<char*>(std::malloc(10));
    Require(broken->address != nullptr && broken->canonicalName != nullptr);
    std::memcpy(broken->canonicalName, "127.0.0.1", 10);
    broken->next = reinterpret_cast<GuestResolver::AddressInfo*>(0x10);
    errno = 77;
    freeaddrinfo_nid_postfix(broken);
    Require(errno == 77);
}

}

int main() {
    AddressInfo();
    NumericCanonicalNames();
    NumericIPv4();
    HostEntry();
    StringLimits();
    FreeAddressInfo();
    std::puts("resolver checked guest access tests passed");
}
