#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <initializer_list>
#include <limits>
#include <stdexcept>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/resource.h>
#include <unistd.h>
#endif
#ifdef __APPLE__
#include <sys/sysctl.h>
#endif

static constexpr int GUEST_EFAULT = 14;
static constexpr int GUEST_EINVAL = 22;
static constexpr int GUEST_RLIMIT_CPU = 0;
static constexpr int GUEST_RLIMIT_FSIZE = 1;
static constexpr int GUEST_RLIMIT_DATA = 2;
static constexpr int GUEST_RLIMIT_STACK = 3;
static constexpr int GUEST_RLIMIT_CORE = 4;
static constexpr int GUEST_RLIMIT_RSS = 5;
static constexpr int GUEST_RLIMIT_MEMLOCK = 6;
static constexpr int GUEST_RLIMIT_NPROC = 7;
static constexpr int GUEST_RLIMIT_NOFILE = 8;
static constexpr int GUEST_RLIMIT_SBSIZE = 9;
static constexpr int GUEST_RLIMIT_AS = 10;
static constexpr int GUEST_RLIMIT_NPTS = 11;
static constexpr int GUEST_RLIMIT_SWAP = 12;
static constexpr int GUEST_RLIMIT_KQUEUES = 13;
static constexpr int GUEST_RLIMIT_UMTXP = 14;
static constexpr int GUEST_RLIM_NLIMITS = 15;
static constexpr std::int64_t GUEST_RLIM_INFINITY = std::numeric_limits<std::int64_t>::max();
static constexpr std::int64_t GUEST_OPEN_FILES_PER_PROCESS = 12555;

static void Require(bool value) { if (!value) std::abort(); }

static GuestResourceLimit GuestLimit(int resource) {
    GuestResourceLimit limit{-1, -1};
    Require(getrlimit_nid_postfix(resource, &limit) == 0);
    Require(limit.rlim_cur >= 0 && limit.rlim_cur <= limit.rlim_max);
    return limit;
}

#if defined(_WIN32) || defined(__APPLE__)
static void RequireDescriptorsEndAt(const GuestResourceLimit& limit) {
    constexpr int GUEST_EMFILE = 24;
    std::vector<int> descriptors;
    int pair[2]{-1, -1};
    *__error_nid_postfix() = 0;
    while (pipe_nid_postfix(pair) == 0) {
        Require(pair[0] >= 0 && pair[0] < limit.rlim_cur && pair[1] >= 0 && pair[1] < limit.rlim_cur);
        descriptors.push_back(pair[0]);
        descriptors.push_back(pair[1]);
        Require(descriptors.size() <= static_cast<std::size_t>(limit.rlim_cur));
    }
    Require(*__error_nid_postfix() == GUEST_EMFILE);
    Require(descriptors.size() + 64 >= static_cast<std::size_t>(limit.rlim_cur));
    for (const int descriptor : descriptors) Require(close_nid_postfix(descriptor) == 0);
}
#endif

#ifdef _WIN32
static void RequireStreamsOpen() {
    const auto path = (std::filesystem::temp_directory_path() / ("aps5-open-streams-" + std::to_string(GetCurrentProcessId()))).string();
    std::vector<FileStream*> streams;
    for (int index = 0; index < 1024; ++index) {
        FileStream* stream = fopen_nid_postfix(path.c_str(), "ab");
        Require(stream != nullptr);
        streams.push_back(stream);
    }
    for (FileStream* stream : streams) Require(fclose_nid_postfix(stream) == 0);
    std::filesystem::remove(path);
}
#endif

static void CheckOpenFileLimit() {
    const GuestResourceLimit limit = GuestLimit(GUEST_RLIMIT_NOFILE);
    Require(limit.rlim_cur == limit.rlim_max);
#ifdef _WIN32
    Require(_getmaxstdio() >= 8192);
    Require(limit.rlim_cur == 8192);
    RequireDescriptorsEndAt(limit);
    RequireStreamsOpen();
#else
    rlimit host{};
    Require(getrlimit(RLIMIT_NOFILE, &host) == 0);
    Require(host.rlim_cur == host.rlim_max);
    Require(host.rlim_cur == RLIM_INFINITY ? limit.rlim_cur == GUEST_RLIM_INFINITY : limit.rlim_cur == static_cast<std::int64_t>(host.rlim_cur));
#endif
#ifdef __linux__
    if (std::FILE* nrOpenFile = std::fopen("/proc/sys/fs/nr_open", "r")) {
        unsigned long long nrOpen = 0;
        if (std::fscanf(nrOpenFile, "%llu", &nrOpen) == 1 && nrOpen > 0) {
            Require(host.rlim_cur != RLIM_INFINITY);
            Require(host.rlim_max != RLIM_INFINITY);
            Require(host.rlim_cur <= static_cast<rlim_t>(nrOpen));
            Require(host.rlim_max <= static_cast<rlim_t>(nrOpen));
        }
        std::fclose(nrOpenFile);
    }
#endif
#ifdef __APPLE__
    int perProcess = 0;
    std::size_t size = sizeof(perProcess);
    Require(sysctlbyname("kern.maxfilesperproc", &perProcess, &size, nullptr, 0) == 0);
    Require(perProcess > 0 && host.rlim_cur != RLIM_INFINITY && host.rlim_max != RLIM_INFINITY);
    Require(host.rlim_cur <= static_cast<rlim_t>(perProcess) && host.rlim_max <= static_cast<rlim_t>(perProcess));
    Require(limit.rlim_cur <= perProcess);
    RequireDescriptorsEndAt(limit);
#endif
    const GuestResourceLimit initialNoFile = GuestLimit(GUEST_RLIMIT_NOFILE);
    std::int64_t expectedInitialTableSize = std::min(initialNoFile.rlim_cur, GUEST_OPEN_FILES_PER_PROCESS);
#ifndef _WIN32
    expectedInitialTableSize = std::min(expectedInitialTableSize, static_cast<std::int64_t>(::getdtablesize()));
#endif
    if (expectedInitialTableSize > std::numeric_limits<int>::max())
        expectedInitialTableSize = std::numeric_limits<int>::max();
    Require(getdtablesize_nid_postfix() == static_cast<int>(expectedInitialTableSize));
    Require(setrlimit_nid_postfix(GUEST_RLIMIT_NOFILE, &limit) == 0);
    const std::int64_t normalizedMax = std::min(limit.rlim_max, GUEST_OPEN_FILES_PER_PROCESS);
    const std::int64_t normalizedCur = std::min(limit.rlim_cur, normalizedMax);
    const GuestResourceLimit normalized = GuestLimit(GUEST_RLIMIT_NOFILE);
    Require(normalized.rlim_cur == normalizedCur && normalized.rlim_max == normalizedMax);
    const GuestResourceLimit lowered{normalizedMax > 1 ? normalizedMax - 1 : 1, normalizedMax};
    Require(setrlimit_nid_postfix(GUEST_RLIMIT_NOFILE, &lowered) == 0);
    const GuestResourceLimit updated = GuestLimit(GUEST_RLIMIT_NOFILE);
    Require(updated.rlim_cur == lowered.rlim_cur && updated.rlim_max == lowered.rlim_max);
    Require(setrlimit_nid_postfix(GUEST_RLIMIT_NOFILE, &normalized) == 0);
    const GuestResourceLimit restored = GuestLimit(GUEST_RLIMIT_NOFILE);
    Require(restored.rlim_cur == normalized.rlim_cur && restored.rlim_max == normalized.rlim_max);
    const GuestResourceLimit aboveCap{GUEST_OPEN_FILES_PER_PROCESS + 1, GUEST_OPEN_FILES_PER_PROCESS + 1};
    Require(setrlimit_nid_postfix(GUEST_RLIMIT_NOFILE, &aboveCap) == 0);
    const GuestResourceLimit capped = GuestLimit(GUEST_RLIMIT_NOFILE);
    Require(capped.rlim_cur == GUEST_OPEN_FILES_PER_PROCESS && capped.rlim_max == GUEST_OPEN_FILES_PER_PROCESS);
}

static void RequireError(int resource, GuestResourceLimit* limit, int error) {
    *__error_nid_postfix() = 0;
    Require(getrlimit_nid_postfix(resource, limit) == -1);
    Require(*__error_nid_postfix() == error);
}

static void RequireInvalidOutputPointer(int resource) {
    auto* const invalid = reinterpret_cast<GuestResourceLimit*>(static_cast<std::uintptr_t>(1));
    RequireError(resource, invalid, GUEST_EFAULT);
}

#ifndef _WIN32
static std::int64_t Guest(rlim_t value) {
    return value == RLIM_INFINITY ? GUEST_RLIM_INFINITY : static_cast<std::int64_t>(value);
}

static void RequireHostLimit(int resource, int hostResource) {
    rlimit host{};
    Require(getrlimit(hostResource, &host) == 0);
    const GuestResourceLimit guest = GuestLimit(resource);
    Require(guest.rlim_cur == Guest(host.rlim_cur));
    Require(guest.rlim_max == Guest(host.rlim_max));
}

static void LoweredHostLimitIsReported() {
#ifdef ANYPS5_ENABLE_ASAN
    std::fputs("skipped: AddressSanitizer keeps about 14 TiB of shadow mapped, so lowering RLIMIT_DATA to 1 TiB makes its next mapping fail\n", stderr);
    return;
#else
    rlimit host{};
    Require(getrlimit(RLIMIT_DATA, &host) == 0);
    const rlim_t lowered = rlim_t{1} << 40;
    if (host.rlim_max != RLIM_INFINITY && host.rlim_max < lowered) return;
    host.rlim_cur = lowered;
    while (setrlimit(RLIMIT_DATA, &host) != 0) {
        Require(errno == EINVAL && host.rlim_cur < rlim_t{1} << 47 && (host.rlim_max == RLIM_INFINITY || host.rlim_cur << 1 <= host.rlim_max));
        host.rlim_cur <<= 1;
    }
    Require(GuestLimit(GUEST_RLIMIT_DATA).rlim_cur == static_cast<std::int64_t>(host.rlim_cur));
#endif
}
#endif

int main() {
#ifdef _WIN32
    GuestLimit(GUEST_RLIMIT_DATA);
#else
    RequireHostLimit(GUEST_RLIMIT_DATA, RLIMIT_DATA);
    LoweredHostLimitIsReported();
#endif
    for (int resource : {
             GUEST_RLIMIT_CPU,
             GUEST_RLIMIT_FSIZE,
             GUEST_RLIMIT_CORE,
             GUEST_RLIMIT_RSS,
             GUEST_RLIMIT_MEMLOCK,
             GUEST_RLIMIT_SBSIZE,
             GUEST_RLIMIT_AS,
             GUEST_RLIMIT_NPTS,
             GUEST_RLIMIT_SWAP,
             GUEST_RLIMIT_KQUEUES,
             GUEST_RLIMIT_UMTXP,
         }) {
        const GuestResourceLimit guest = GuestLimit(resource);
        Require(guest.rlim_cur == GUEST_RLIM_INFINITY);
        Require(guest.rlim_max == GUEST_RLIM_INFINITY);
        RequireError(resource, nullptr, GUEST_EFAULT);
    }
    GuestResourceLimit limit{};
    RequireError(GUEST_RLIM_NLIMITS, &limit, GUEST_EINVAL);
    RequireError(-1, &limit, GUEST_EINVAL);
    RequireError(GUEST_RLIM_NLIMITS, nullptr, GUEST_EINVAL);
    RequireError(-1, nullptr, GUEST_EINVAL);
    RequireError(GUEST_RLIMIT_DATA, nullptr, GUEST_EFAULT);
    RequireInvalidOutputPointer(GUEST_RLIMIT_DATA);
    RequireInvalidOutputPointer(GUEST_RLIMIT_NOFILE);
    const GuestResourceLimit stack = GuestLimit(GUEST_RLIMIT_STACK);
    Require(stack.rlim_cur == 0x200000 && stack.rlim_max == 0x200000);
    RequireError(GUEST_RLIMIT_STACK, nullptr, GUEST_EFAULT);
    const GuestResourceLimit processes = GuestLimit(GUEST_RLIMIT_NPROC);
    Require(processes.rlim_cur == 1604 && processes.rlim_max == 1604);
    RequireError(GUEST_RLIMIT_NPROC, nullptr, GUEST_EFAULT);
    const GuestResourceLimit nofile = GuestLimit(GUEST_RLIMIT_NOFILE);
    const int tableSize = getdtablesize_nid_postfix();
    std::int64_t expectedTableSize = std::min(nofile.rlim_cur, GUEST_OPEN_FILES_PER_PROCESS);
#ifndef _WIN32
    expectedTableSize = std::min(expectedTableSize, static_cast<std::int64_t>(::getdtablesize()));
#endif
    if (expectedTableSize > std::numeric_limits<int>::max())
        expectedTableSize = std::numeric_limits<int>::max();
    Require(tableSize == static_cast<int>(expectedTableSize));
    CheckOpenFileLimit();
}
