#include "prx/libcurl/libcurl.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>

static void Require(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "curl escape check failed at line %d\n", line);
        std::abort();
    }
}
#define Check(value) Require((value), __LINE__)

template <typename TFunction>
static bool Faults(TFunction function) {
    try {
        function();
    } catch (const std::runtime_error& error) {
        return std::string(error.what()).find("faults on") != std::string::npos;
    }
    return false;
}

template <typename TFunction>
static bool Throws(TFunction function) {
    try {
        function();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

struct GuardedPages {
    char* base = nullptr;
    std::size_t page = 0;
};

static GuardedPages MapGuardedPages() {
    GuardedPages pages;
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    pages.page = info.dwPageSize;
    pages.base = static_cast<char*>(VirtualAlloc(nullptr, pages.page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    DWORD previous = 0;
    if (pages.base == nullptr || VirtualProtect(pages.base + pages.page, pages.page, PAGE_NOACCESS, &previous) == 0) {
        std::fputs("the guard page is not mapped\n", stderr);
        std::abort();
    }
#else
    const long pageSize = sysconf(_SC_PAGESIZE);
    pages.page = pageSize > 0 ? static_cast<std::size_t>(pageSize) : 0;
    void* mapping = pages.page != 0 ? mmap(nullptr, pages.page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) : MAP_FAILED;
    pages.base = static_cast<char*>(mapping);
    if (mapping == MAP_FAILED || mprotect(pages.base + pages.page, pages.page, PROT_NONE) != 0) {
        std::fputs("the guard page is not mapped\n", stderr);
        std::abort();
    }
#endif
    return pages;
}

static void UnmapGuardedPages(const GuardedPages& pages) {
#ifdef _WIN32
    Check(VirtualFree(pages.base, 0, MEM_RELEASE) != 0);
#else
    Check(munmap(pages.base, pages.page * 2) == 0);
#endif
}

static void MakeReadOnly(void* address, std::size_t bytes) {
#ifdef _WIN32
    DWORD previous = 0;
    Check(VirtualProtect(address, bytes, PAGE_READONLY, &previous) != 0);
#else
    Check(mprotect(address, bytes, PROT_READ) == 0);
#endif
}

static void CheckValid() {
    char* encoded = curl_easy_escape(nullptr, "a b", 0);
    Check(encoded != nullptr && std::strcmp(encoded, "a%20b") == 0);
    curl_free(encoded);

    char* legacy = curl_escape("a b", 0);
    Check(legacy != nullptr && std::strcmp(legacy, "a%20b") == 0);
    curl_free(legacy);

    int outputLength = -1;
    char* decoded = curl_easy_unescape(nullptr, "a%20b", 0, &outputLength);
    Check(decoded != nullptr && outputLength == 3 && std::strcmp(decoded, "a b") == 0);
    curl_free(decoded);

    char* legacyDecoded = curl_unescape("a%20b", 0);
    Check(legacyDecoded != nullptr && std::strcmp(legacyDecoded, "a b") == 0);
    curl_free(legacyDecoded);

    constexpr char binary[] = {'A', '\0', 'B'};
    encoded = curl_easy_escape(nullptr, binary, 3);
    Check(encoded != nullptr && std::strcmp(encoded, "A%00B") == 0);
    curl_free(encoded);

    const std::string longInput(300, 'a');
    encoded = curl_easy_escape(nullptr, longInput.c_str(), 300);
    Check(encoded != nullptr && std::strcmp(encoded, longInput.c_str()) == 0);
    curl_free(encoded);

    Check(curl_easy_escape(nullptr, "input", -1) == nullptr);
    Check(curl_easy_unescape(nullptr, "input", -1, &outputLength) == nullptr);
    Check(Throws([&] { curl_easy_escape(nullptr, nullptr, 0); }));
    Check(Throws([&] { curl_easy_unescape(nullptr, nullptr, 0, &outputLength); }));
}

static void CheckUnmapped() {
    const auto* unmapped = reinterpret_cast<const char*>(0x10);
    auto* unmappedLength = reinterpret_cast<int*>(0x10);
    Check(Faults([&] { curl_easy_escape(nullptr, unmapped, 0); }));
    Check(Faults([&] { curl_easy_escape(nullptr, unmapped, 1); }));
    Check(Faults([&] { curl_easy_escape(nullptr, unmapped, 2147483647); }));
    Check(Faults([&] { curl_escape(unmapped, 0); }));
    Check(Faults([&] { curl_easy_unescape(nullptr, unmapped, 0, nullptr); }));
    Check(Faults([&] { curl_easy_unescape(nullptr, unmapped, 1, nullptr); }));
    Check(Faults([&] { curl_easy_unescape(nullptr, unmapped, 2147483647, nullptr); }));
    Check(Faults([&] { curl_unescape(unmapped, 0); }));
    Check(Faults([&] { curl_easy_unescape(nullptr, "a%20b", 0, unmappedLength); }));
    Check(curl_easy_escape(nullptr, unmapped, -1) == nullptr);
    Check(curl_easy_unescape(nullptr, unmapped, -1, unmappedLength) == nullptr);
}

static void CheckGuardPage() {
    const GuardedPages pages = MapGuardedPages();
    char* const terminated = pages.base + pages.page - 4;
    std::memcpy(terminated, "a b", 4);
    char* encoded = curl_easy_escape(nullptr, terminated, 0);
    Check(encoded != nullptr && std::strcmp(encoded, "a%20b") == 0);
    curl_free(encoded);
    encoded = curl_easy_escape(nullptr, terminated, 3);
    Check(encoded != nullptr && std::strcmp(encoded, "a%20b") == 0);
    curl_free(encoded);

    char* const unterminated = pages.base + pages.page - 3;
    std::memcpy(unterminated, "a b", 3);
    encoded = curl_easy_escape(nullptr, unterminated, 3);
    Check(encoded != nullptr && std::strcmp(encoded, "a%20b") == 0);
    curl_free(encoded);
    Check(Faults([&] { curl_easy_escape(nullptr, unterminated, 0); }));
    Check(Faults([&] { curl_easy_unescape(nullptr, unterminated, 0, nullptr); }));

    char decodedBytes[] = {'%', '2', '0'};
    char* const encodedTail = pages.base + pages.page - 3;
    std::memcpy(encodedTail, decodedBytes, 3);
    int outputLength = -1;
    char* decoded = curl_easy_unescape(nullptr, encodedTail, 3, &outputLength);
    Check(decoded != nullptr && outputLength == 1 && decoded[0] == ' ');
    curl_free(decoded);

    int* const lengthAtEnd = reinterpret_cast<int*>(pages.base + pages.page - sizeof(int));
    *lengthAtEnd = -1;
    decoded = curl_easy_unescape(nullptr, "%20", 0, lengthAtEnd);
    Check(decoded != nullptr && *lengthAtEnd == 1 && decoded[0] == ' ');
    curl_free(decoded);

    MakeReadOnly(pages.base, pages.page);
    Check(Faults([&] { curl_easy_unescape(nullptr, "%20", 0, lengthAtEnd); }));
    UnmapGuardedPages(pages);
}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    CheckValid();
    CheckUnmapped();
    CheckGuardPage();
    curl_global_cleanup_nid_postfix();
    return 0;
}
