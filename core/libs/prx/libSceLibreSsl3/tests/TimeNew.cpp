#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <source_location>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 ASN1_TIME check failed at line %u\n", location.line());
    std::abort();
}

constexpr std::uint64_t MallocFailure = 0x0dfff041;
int liveBlocks = 0;
int callsBeforeFailure = -1;

bool Fail() {
    if (callsBeforeFailure == 0) {
        callsBeforeFailure = -1;
        return true;
    }
    if (callsBeforeFailure > 0) --callsBeforeFailure;
    return false;
}

void* APS5_VABI Allocate(std::size_t bytes) {
    if (Fail()) return nullptr;
    ++liveBlocks;
    return std::malloc(bytes ? bytes : 1);
}

void APS5_VABI Release(void* block) {
    if (block) --liveBlocks;
    std::free(block);
}

void* APS5_VABI AllocateZeroed(std::size_t count, std::size_t bytes) {
    if (Fail()) return nullptr;
    ++liveBlocks;
    return std::calloc(count ? count : 1, bytes ? bytes : 1);
}

void* APS5_VABI Reallocate(void*, std::size_t) { return nullptr; }
void* APS5_VABI Align(std::size_t, std::size_t) { return nullptr; }
void* APS5_VABI Realign(void*, std::size_t, std::size_t) { return nullptr; }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { return 12; }

void InitializeHeap() {
    void* const api[10] {
        reinterpret_cast<void*>(&Allocate), reinterpret_cast<void*>(&Release), reinterpret_cast<void*>(&AllocateZeroed),
        reinterpret_cast<void*>(&Reallocate), reinterpret_cast<void*>(&Align), reinterpret_cast<void*>(&Realign),
        reinterpret_cast<void*>(&PosixAlign),
    };
    ApplicationHeapRegister_nid_no_patch(api);
}

void FreeTime(Asn1String* time) {
    free_nid_postfix(time->data);
    free_nid_postfix(time);
}

std::string_view Text(const Asn1String* time) {
    return {reinterpret_cast<const char*>(time->data), static_cast<std::size_t>(time->length)};
}

void Adjusted(std::int64_t target, int type, std::string_view prefix) {
    auto* time = X509_gmtime_adj_nid_postfix(nullptr, target - std::time(nullptr));
    Require(time && time->type == type && time->length == (type == 23 ? 13 : 15) && liveBlocks == 2);
    Require(Text(time).starts_with(prefix) && time->data[time->length - 1] == 'Z' && time->data[time->length] == 0);
    Require(time->flags == 0x040);
    FreeTime(time);
    Require(liveBlocks == 0 && ERR_get_error_nid_postfix() == 0);
}

class ReadOnlyPage {
public:
    ReadOnlyPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        bytes = info.dwPageSize;
        data = VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(data != nullptr);
#else
        const long page = sysconf(_SC_PAGESIZE);
        Require(page > 0);
        bytes = static_cast<std::size_t>(page);
        data = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(data != nullptr && data != MAP_FAILED);
#endif
    }

    ~ReadOnlyPage() {
#ifdef _WIN32
        VirtualFree(data, 0, MEM_RELEASE);
#else
        munmap(data, bytes);
#endif
    }

    template <typename T>
    T* Set(const T& value) {
        Require(sizeof(value) <= bytes);
        std::memcpy(data, &value, sizeof(value));
        return static_cast<T*>(data);
    }

    void Protect() {
#ifdef _WIN32
        DWORD previous{};
        Require(VirtualProtect(data, bytes, PAGE_READONLY, &previous) != 0);
#else
        Require(mprotect(data, bytes, PROT_READ) == 0);
#endif
    }

    std::size_t Size() const { return bytes; }

private:
    void* data = nullptr;
    std::size_t bytes = 0;
};

template <typename TException, typename TCall>
void Rejects(TCall call) {
    errno = 71;
    bool rejected = false;
    try {
        call();
    } catch (const TException& error) {
        rejected = errno == 71 && (!std::is_same_v<TException, std::runtime_error> || std::string_view(error.what()).find("faults on") != std::string_view::npos);
    }
    Require(rejected);
}

void TestGuestPointers() {
    Asn1String epoch {15, 24, reinterpret_cast<unsigned char*>(const_cast<char*>("19700101000000Z")), 0};
    Asn1String badData {15, 24, reinterpret_cast<unsigned char*>(0x10), 0};
    const auto* badTime = reinterpret_cast<const Asn1String*>(0x10);
    auto* badOut = reinterpret_cast<int*>(0x10);
    ReadOnlyPage readOnlyDaysPage;
    int* readOnlyDays = readOnlyDaysPage.Set(123);
    readOnlyDaysPage.Protect();
    ReadOnlyPage readOnlySecondsPage;
    int* readOnlySeconds = readOnlySecondsPage.Set(456);
    readOnlySecondsPage.Protect();
    int days = 789;
    int seconds = 987;

    Rejects<std::invalid_argument>([&] { ASN1_TIME_diff_nid_postfix(nullptr, &seconds, &epoch, &epoch); });
    Rejects<std::invalid_argument>([&] { ASN1_TIME_diff_nid_postfix(&days, nullptr, &epoch, &epoch); });
    Rejects<std::runtime_error>([&] { ASN1_TIME_diff_nid_postfix(&days, &seconds, badTime, &epoch); });
    Rejects<std::runtime_error>([&] { ASN1_TIME_diff_nid_postfix(&days, &seconds, &epoch, badTime); });
    Rejects<std::runtime_error>([&] { ASN1_TIME_diff_nid_postfix(&days, &seconds, &badData, &epoch); });
    Rejects<std::runtime_error>([&] { ASN1_TIME_diff_nid_postfix(&days, &seconds, &epoch, &badData); });
    Rejects<std::runtime_error>([&] { ASN1_TIME_diff_nid_postfix(badOut, &seconds, &epoch, &epoch); });
    Rejects<std::runtime_error>([&] { ASN1_TIME_diff_nid_postfix(&days, badOut, &epoch, &epoch); });
    Rejects<std::runtime_error>([&] { ASN1_TIME_diff_nid_postfix(readOnlyDays, &seconds, &epoch, &epoch); });
    Rejects<std::runtime_error>([&] { ASN1_TIME_diff_nid_postfix(&days, readOnlySeconds, &epoch, &epoch); });
    Require(days == 789 && seconds == 987);
    Require(*readOnlyDays == 123 && *readOnlySeconds == 456);
    if (GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
        ReadOnlyPage watchedPage;
        int* watchedDays = watchedPage.Set(123);
        int watchedSeconds = 456;
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(watchedDays, watchedPage.Size());
        Require(GuestWriteWatch::GuestWriteWatchProtect_nid_postfix(watchedDays, watchedPage.Size(), 0x3) == 0);
        Asn1String later {15, 24, reinterpret_cast<unsigned char*>(const_cast<char*>("19700102000001Z")), 0};
        Require(ASN1_TIME_diff_nid_postfix(watchedDays, &watchedSeconds, &epoch, &later) == 1);
        Require(*watchedDays == 1 && watchedSeconds == 1);
        Require(GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(watchedDays, watchedPage.Size()));
    }
    Require(ERR_get_error_nid_postfix() == 0);
}

}

int main() {
    InitializeHeap();
    {
        auto* time = ASN1_TIME_new_nid_postfix();
        Require(time && time->type == -1 && time->length == 0 && !time->data && time->flags == 0x040);
        Require(liveBlocks == 1 && ERR_get_error_nid_postfix() == 0);
        FreeTime(time);
        callsBeforeFailure = 0;
        Require(ASN1_TIME_new_nid_postfix() == nullptr && liveBlocks == 0);
        Require(ERR_get_error_nid_postfix() == MallocFailure);
        Require(ERR_get_error_nid_postfix() == MallocFailure);
        Require(ERR_get_error_nid_postfix() == 0);
    }
    {
        const std::int64_t before = std::time(nullptr);
        auto* time = X509_gmtime_adj_nid_postfix(nullptr, 0);
        const std::int64_t after = std::time(nullptr);
        Require(time && liveBlocks == 2);
        Asn1String epoch {15, 24, reinterpret_cast<unsigned char*>(const_cast<char*>("19700101000000Z")), 0};
        int days;
        int seconds;
        Require(ASN1_TIME_diff_nid_postfix(&days, &seconds, &epoch, time) == 1);
        const std::int64_t now = static_cast<std::int64_t>(days) * 86400 + seconds;
        Require(now >= before && now <= after);
        auto* data = time->data;
        Require(X509_gmtime_adj_nid_postfix(time, -86400 * 365) == time && liveBlocks == 2 && time->data != data);
        callsBeforeFailure = 0;
        data = time->data;
        const int length = time->length;
        Require(X509_gmtime_adj_nid_postfix(time, 0) == nullptr && time->data == data && time->length == length);
        Require(liveBlocks == 2 && ERR_get_error_nid_postfix() == MallocFailure && ERR_get_error_nid_postfix() == 0);
        FreeTime(time);
        callsBeforeFailure = 1;
        Require(X509_gmtime_adj_nid_postfix(nullptr, 0) == nullptr && liveBlocks == 0);
        Require(ERR_get_error_nid_postfix() == MallocFailure && ERR_get_error_nid_postfix() == 0);
        callsBeforeFailure = 0;
        Require(X509_gmtime_adj_nid_postfix(nullptr, 0) == nullptr && liveBlocks == 0);
        Require(ERR_get_error_nid_postfix() == MallocFailure && ERR_get_error_nid_postfix() == MallocFailure);
        Require(ERR_get_error_nid_postfix() == 0);
        Adjusted(-2194689600, 24, "19000615");
        Adjusted(-616852800, 23, "500615");
        Adjusted(2507371200, 23, "490615");
        Adjusted(2538907200, 24, "20500615");
        Adjusted(-62152833600, 24, "00000615");
        Adjusted(253385064000, 24, "99990615");
        Asn1String kept {3, 4, nullptr, 5};
        Require(X509_gmtime_adj_nid_postfix(&kept, INT64_MAX) == nullptr);
        Require(X509_gmtime_adj_nid_postfix(&kept, INT64_MIN) == nullptr);
        Require(X509_gmtime_adj_nid_postfix(&kept, 253402300800 - std::time(nullptr) + 3600) == nullptr);
        Require(X509_gmtime_adj_nid_postfix(&kept, -62167219201 - std::time(nullptr) - 3600) == nullptr);
        Require(kept.length == 3 && kept.type == 4 && !kept.data && kept.flags == 5);
        Require(liveBlocks == 0 && ERR_get_error_nid_postfix() == 0);
    }
    TestGuestPointers();
}
