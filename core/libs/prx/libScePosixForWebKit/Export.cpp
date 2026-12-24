#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestErrno.hpp"
#include "prx/libScePosixForWebKit/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/HostEntropy.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <new>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace {

constexpr int ThreadNameInvalid = 22;
constexpr std::size_t ThreadNameCapacity = 32;
constexpr int PosixEnomem = 12;
constexpr int PosixEfault = 14;
constexpr int PosixEinval = 22;
constexpr std::size_t EnvTableCapacity = 128;
constexpr std::size_t MaxEnvStringLength = 4096;
constexpr std::uint64_t DefaultTotalMemoryAssumption = 0x80000000ULL;

struct ModuleEnvEntry {
    bool used = false;
    std::string name;
    std::string value;
};

std::mutex& ModuleEnvMutex() {
    static std::mutex mutex;
    return mutex;
}

std::array<ModuleEnvEntry, EnvTableCapacity>& ModuleEnvTable() {
    static std::array<ModuleEnvEntry, EnvTableCapacity> table{};
    return table;
}

bool CopyGuestBytesPreservingErrno(void* destination, const void* source, std::size_t bytes);
std::size_t HostPageSize();

template<std::size_t StackCap>
bool ReadGuestStringBuffered(const char* source, std::size_t maxLen, bool includeOverflowNulCheck,
    std::array<char, StackCap>& stackBuf, std::size_t& outLen, std::string& heapOut, bool& usedHeap) {
    outLen = 0;
    usedHeap = false;
    heapOut.clear();
    if (source == nullptr) return false;
    const auto base = reinterpret_cast<std::uintptr_t>(source);
    const std::size_t pageSize = HostPageSize();
    std::array<char, 256> chunk;
    std::size_t offset = 0;
    for (;;) {
        if (offset >= maxLen && !includeOverflowNulCheck) return false;
        if (base > std::numeric_limits<std::uintptr_t>::max() - offset) return false;
        const std::uintptr_t current = base + offset;
        const std::size_t remaining = includeOverflowNulCheck
            ? (offset < maxLen ? maxLen - offset : std::size_t{0})
            : (maxLen - offset);
        if (remaining == 0) return false;
        const std::size_t toPageEnd = pageSize - static_cast<std::size_t>(current % pageSize);
        const std::uintptr_t distToMax = std::numeric_limits<std::uintptr_t>::max() - current;
        const std::size_t avail = distToMax < std::numeric_limits<std::size_t>::max()
            ? static_cast<std::size_t>(distToMax) + 1 : std::numeric_limits<std::size_t>::max();
        const std::size_t toRead = std::min({chunk.size(), toPageEnd, remaining, avail});
        if (!CopyGuestBytesPreservingErrno(chunk.data(), reinterpret_cast<const void*>(current), toRead)) {
            return false;
        }
        const auto* nul = static_cast<const char*>(std::memchr(chunk.data(), '\0', toRead));
        const std::size_t piece = nul != nullptr ? static_cast<std::size_t>(nul - chunk.data()) : toRead;
        if (!usedHeap) {
            if (outLen + piece < StackCap) {
                if (piece != 0) std::memcpy(stackBuf.data() + outLen, chunk.data(), piece);
                outLen += piece;
            } else {
                heapOut.reserve(outLen + piece + 1);
                heapOut.assign(stackBuf.data(), outLen);
                heapOut.append(chunk.data(), piece);
                usedHeap = true;
                outLen += piece;
            }
        } else {
            heapOut.append(chunk.data(), piece);
            outLen += piece;
        }
        if (nul != nullptr) {
            if (!usedHeap) stackBuf[outLen] = '\0';
            return true;
        }
        if (offset > std::numeric_limits<std::size_t>::max() - toRead) return false;
        offset += toRead;
    }
}

bool ReadGuestCString(const char* source, std::string& out) {
    std::array<char, 256> stackBuf;
    std::size_t len = 0;
    bool usedHeap = false;
    if (!ReadGuestStringBuffered(source, MaxEnvStringLength, false, stackBuf, len, out, usedHeap)) {
        out.clear();
        return false;
    }
    if (!usedHeap) out.assign(stackBuf.data(), len);
    return true;
}

bool LookupModuleEnv(std::string_view name, std::string& value) {
    std::lock_guard lock(ModuleEnvMutex());
    for (const auto& entry : ModuleEnvTable()) {
        if (entry.used && entry.name == name) {
            value = entry.value;
            return true;
        }
    }
    return false;
}

std::uint64_t TotalMemorySizeAssumption() {
    static const std::uint64_t cached = []() -> std::uint64_t {
        std::string text;
        if (!LookupModuleEnv("TOTAL_MEMORY_SIZE_ASSUMPTION", text) || text.empty()) {
            return DefaultTotalMemoryAssumption;
        }
        const unsigned long long parsed = std::strtoull(text.c_str(), nullptr, 10);
        return static_cast<std::int64_t>(parsed) > 0 ? static_cast<std::uint64_t>(parsed) : DefaultTotalMemoryAssumption;
    }();
    return cached;
}

void SetVirtualRangeNamePrefixed(void* address, std::size_t length, const std::string& raw) {
    if (raw.rfind("SceNK", 0) == 0) {
        sceKernelSetVirtualRangeName(address, length, raw.c_str());
        return;
    }
    std::string prefixed = "SceNK" + raw;
    if (prefixed.size() > 31) prefixed.resize(31);
    sceKernelSetVirtualRangeName(address, length, prefixed.c_str());
}

constexpr int FnmNomatch = 1;
constexpr int FnmNoescape = 0x01;
constexpr int FnmPathname = 0x02;
constexpr int FnmPeriod = 0x04;
constexpr int FnmLeadingDir = 0x08;
constexpr int FnmCasefold = 0x10;

enum class RangeResult { Match, NoMatch, Error };

unsigned char FoldCase(unsigned char c, int flags) {
    return (flags & FnmCasefold) && c >= 'A' && c <= 'Z' ? static_cast<unsigned char>(c - 'A' + 'a') : c;
}

RangeResult MatchRange(const char* pattern, unsigned char test, int flags, const char** next) {
    const bool negate = *pattern == '!' || *pattern == '^';
    if (negate) ++pattern;
    test = FoldCase(test, flags);
    bool ok = false;
    const char* const origin = pattern;
    for (;;) {
        if (*pattern == ']' && pattern > origin) {
            ++pattern;
            break;
        }
        if (*pattern == '\0') return RangeResult::Error;
        if (*pattern == '/' && (flags & FnmPathname)) return RangeResult::NoMatch;
        if (*pattern == '\\' && !(flags & FnmNoescape)) ++pattern;
        const unsigned char low = FoldCase(static_cast<unsigned char>(*pattern), flags);
        if (*pattern != '\0') ++pattern;
        if (*pattern == '-' && pattern[1] != '\0' && pattern[1] != ']') {
            if (*++pattern == '\\' && !(flags & FnmNoescape)) ++pattern;
            const unsigned char high = static_cast<unsigned char>(*pattern);
            if (high == '\0') return RangeResult::Error;
            ++pattern;
            if (low <= test && test <= FoldCase(high, flags)) ok = true;
        } else if (low == test) {
            ok = true;
        }
    }
    *next = pattern;
    return ok == negate ? RangeResult::NoMatch : RangeResult::Match;
}

int MatchPattern(const char* pattern, const char* string, int flags) {
    const char* const start = string;
    const char* backtrackPattern = nullptr;
    const char* backtrackString = nullptr;
    const auto leadingPeriod = [&](const char* at) {
        return *at == '.' && (flags & FnmPeriod) && (at == start || ((flags & FnmPathname) && at[-1] == '/'));
    };
    for (;;) {
        const unsigned char pc = static_cast<unsigned char>(*pattern);
        if (pc != '\0') ++pattern;
        const unsigned char sc = static_cast<unsigned char>(*string);
        bool mismatch = false;
        bool literal = false;
        unsigned char expected = pc;
        switch (pc) {
            case '\0':
                if ((flags & FnmLeadingDir) && sc == '/') return 0;
                if (sc == '\0') return 0;
                mismatch = true;
                break;
            case '?':
                if (sc == '\0') return FnmNomatch;
                if ((sc == '/' && (flags & FnmPathname)) || leadingPeriod(string)) {
                    mismatch = true;
                    break;
                }
                ++string;
                break;
            case '*': {
                char c = *pattern;
                while (c == '*') c = *++pattern;
                if (leadingPeriod(string)) {
                    mismatch = true;
                    break;
                }
                if (c == '\0') {
                    if (flags & FnmPathname) return (flags & FnmLeadingDir) || std::strchr(string, '/') == nullptr ? 0 : FnmNomatch;
                    return 0;
                }
                if (c == '/' && (flags & FnmPathname)) {
                    string = std::strchr(string, '/');
                    if (string == nullptr) return FnmNomatch;
                    break;
                }
                backtrackPattern = pattern;
                backtrackString = string;
                break;
            }
            case '[': {
                if (sc == '\0') return FnmNomatch;
                if ((sc == '/' && (flags & FnmPathname)) || leadingPeriod(string)) {
                    mismatch = true;
                    break;
                }
                const char* next = nullptr;
                const RangeResult result = MatchRange(pattern, sc, flags, &next);
                if (result == RangeResult::Error) {
                    literal = true;
                } else if (result == RangeResult::Match) {
                    pattern = next;
                    ++string;
                } else {
                    mismatch = true;
                }
                break;
            }
            case '\\':
                if (!(flags & FnmNoescape)) {
                    expected = static_cast<unsigned char>(*pattern);
                    if (expected == '\0') return FnmNomatch;
                    ++pattern;
                }
                literal = true;
                break;
            default:
                literal = true;
                break;
        }
        if (literal) {
            if (sc != '\0') ++string;
            if (FoldCase(expected, flags) != FoldCase(sc, flags)) mismatch = true;
        }
        if (mismatch) {
            if (backtrackPattern == nullptr) return FnmNomatch;
            const unsigned char bc = static_cast<unsigned char>(*backtrackString);
            if (bc == '\0') return FnmNomatch;
            if (bc == '/' && (flags & FnmPathname)) return FnmNomatch;
            ++backtrackString;
            pattern = backtrackPattern;
            string = backtrackString;
        }
    }
}

std::size_t HostPageSize() {
    static const std::size_t size = [] {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        return info.dwPageSize != 0 ? static_cast<std::size_t>(info.dwPageSize) : static_cast<std::size_t>(4096);
#else
        const long value = ::sysconf(_SC_PAGESIZE);
        return value > 0 ? static_cast<std::size_t>(value) : static_cast<std::size_t>(4096);
#endif
    }();
    return size;
}

bool CopyGuestBytesPreservingErrno(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return ok;
}

constexpr std::array<unsigned char, 256> kFoldLowerTable = [] {
    std::array<unsigned char, 256> table{};
    for (std::size_t i = 0; i < table.size(); ++i) {
        table[i] = (i >= 'A' && i <= 'Z') ? static_cast<unsigned char>(i - 'A' + 'a') : static_cast<unsigned char>(i);
    }
    return table;
}();

}

extern "C" {

int APS5_VABI fnmatch_nid_postfix(const char* pattern, const char* string, int flags) {
    if (pattern == nullptr || string == nullptr) throw std::invalid_argument("fnmatch: null pattern or string");
    std::array<char, 256> patStack;
    std::array<char, 256> strStack;
    std::string patHeap;
    std::string strHeap;
    std::size_t patLen = 0;
    std::size_t strLen = 0;
    bool patOnHeap = false;
    bool strOnHeap = false;
    constexpr std::size_t kMaxUnbounded = std::numeric_limits<std::size_t>::max();
    if (!ReadGuestStringBuffered(pattern, kMaxUnbounded, false, patStack, patLen, patHeap, patOnHeap) ||
        !ReadGuestStringBuffered(string, kMaxUnbounded, false, strStack, strLen, strHeap, strOnHeap)) {
        throw std::invalid_argument("fnmatch: unreadable pattern or string");
    }
    const char* patPtr = patOnHeap ? patHeap.c_str() : patStack.data();
    const char* strPtr = strOnHeap ? strHeap.c_str() : strStack.data();
    return MatchPattern(patPtr, strPtr, flags);
}

char* APS5_VABI strcasestr_nid_postfix(const char* text, const char* needle) {
    if (text == nullptr || needle == nullptr) return nullptr;
    try {
        std::array<char, 256> needleStack;
        std::string needleHeap;
        std::size_t needleSize = 0;
        bool needleOnHeap = false;
        if (!ReadGuestStringBuffered(needle, std::numeric_limits<std::size_t>::max(), false,
                needleStack, needleSize, needleHeap, needleOnHeap)) {
            return nullptr;
        }
        if (needleSize == 0) {
            char first = 0;
            return CopyGuestBytesPreservingErrno(&first, text, 1) ? const_cast<char*>(text) : nullptr;
        }
        char* needlePtr = needleOnHeap ? needleHeap.data() : needleStack.data();
        for (std::size_t i = 0; i < needleSize; ++i) {
            needlePtr[i] = static_cast<char>(kFoldLowerTable[static_cast<unsigned char>(needlePtr[i])]);
        }
        const std::size_t pageSize = HostPageSize();
        std::array<char, 256> chunk;
        const auto textBase = reinterpret_cast<std::uintptr_t>(text);
        std::size_t readOffset = 0;
        if (!needleOnHeap && needleSize <= 128) {
            std::array<char, 512> window;
            std::size_t windowSize = 0;
            std::size_t baseOffset = 0;
            std::size_t searchOffset = 0;
            const std::size_t overlap = needleSize - 1;
            const char firstLower = needlePtr[0];
            for (;;) {
                if (textBase > std::numeric_limits<std::uintptr_t>::max() - readOffset) return nullptr;
                const std::uintptr_t current = textBase + readOffset;
                const std::size_t toPageEnd = pageSize - static_cast<std::size_t>(current % pageSize);
                const std::uintptr_t distToMax = std::numeric_limits<std::uintptr_t>::max() - current;
                const std::size_t avail = distToMax < std::numeric_limits<std::size_t>::max()
                    ? static_cast<std::size_t>(distToMax) + 1 : std::numeric_limits<std::size_t>::max();
                const std::size_t toRead = std::min({chunk.size(), toPageEnd, avail});
                if (!CopyGuestBytesPreservingErrno(chunk.data(), reinterpret_cast<const void*>(current), toRead)) {
                    return nullptr;
                }
                const auto* nul = static_cast<const char*>(std::memchr(chunk.data(), '\0', toRead));
                const std::size_t pieceLength = nul != nullptr ? static_cast<std::size_t>(nul - chunk.data()) : toRead;
                if (windowSize + pieceLength > window.size()) {
                    const std::size_t keep = std::min(windowSize, overlap);
                    if (keep != 0 && windowSize > keep) {
                        std::memmove(window.data(), window.data() + (windowSize - keep), keep);
                    }
                    baseOffset += windowSize - keep;
                    windowSize = keep;
                    searchOffset = 0;
                }
                for (std::size_t index = 0; index < pieceLength; ++index) {
                    window[windowSize + index] = static_cast<char>(kFoldLowerTable[static_cast<unsigned char>(chunk[index])]);
                }
                windowSize += pieceLength;
                if (windowSize >= needleSize) {
                    const std::size_t limit = windowSize - overlap;
                    std::size_t pos = searchOffset;
                    while (pos < limit) {
                        const void* hit = std::memchr(window.data() + pos, static_cast<unsigned char>(firstLower), limit - pos);
                        if (hit == nullptr) break;
                        pos = static_cast<const char*>(hit) - window.data();
                        if (needleSize == 1 || std::memcmp(window.data() + pos + 1, needlePtr + 1, needleSize - 1) == 0) {
                            return const_cast<char*>(text) + baseOffset + pos;
                        }
                        ++pos;
                    }
                    searchOffset = limit;
                }
                if (nul != nullptr) return nullptr;
                if (readOffset > std::numeric_limits<std::size_t>::max() - toRead) return nullptr;
                readOffset += toRead;
            }
        }
        const std::string_view foldedNeedle(needlePtr, needleSize);
        const std::size_t overlap = needleSize - 1;
        const std::size_t compactThreshold = std::max(pageSize, overlap);
        std::string window;
        std::size_t baseOffset = 0;
        std::size_t searchOffset = 0;
        for (;;) {
            if (textBase > std::numeric_limits<std::uintptr_t>::max() - readOffset) return nullptr;
            const std::uintptr_t current = textBase + readOffset;
            const std::size_t toPageEnd = pageSize - static_cast<std::size_t>(current % pageSize);
            const std::uintptr_t distToMax = std::numeric_limits<std::uintptr_t>::max() - current;
            const std::size_t avail = distToMax < std::numeric_limits<std::size_t>::max()
                ? static_cast<std::size_t>(distToMax) + 1 : std::numeric_limits<std::size_t>::max();
            const std::size_t toRead = std::min({chunk.size(), toPageEnd, avail});
            if (!CopyGuestBytesPreservingErrno(chunk.data(), reinterpret_cast<const void*>(current), toRead)) {
                return nullptr;
            }
            const auto* nul = static_cast<const char*>(std::memchr(chunk.data(), '\0', toRead));
            const std::size_t pieceLength = nul != nullptr ? static_cast<std::size_t>(nul - chunk.data()) : toRead;
            const std::size_t previousSize = window.size();
            window.resize(previousSize + pieceLength);
            for (std::size_t index = 0; index < pieceLength; ++index) {
                window[previousSize + index] = static_cast<char>(kFoldLowerTable[static_cast<unsigned char>(chunk[index])]);
            }
            if (window.size() >= needleSize) {
                const std::size_t found = window.find(foldedNeedle, searchOffset);
                if (found != std::string::npos) {
                    return const_cast<char*>(text) + baseOffset + found;
                }
                searchOffset = window.size() - overlap;
                if (searchOffset >= compactThreshold) {
                    window.erase(0, searchOffset);
                    baseOffset += searchOffset;
                    searchOffset = 0;
                }
            }
            if (nul != nullptr) return nullptr;
            if (readOffset > std::numeric_limits<std::size_t>::max() - toRead) return nullptr;
            readOffset += toRead;
        }
    } catch (const std::bad_alloc&) {
        return nullptr;
    }
}

void APS5_VABI arc4random_buf_nid_postfix(void* buffer, std::size_t size) {
    if (!buffer || size == 0) return;
    std::array<std::uint8_t, 256> chunk;
    std::size_t offset = 0;
    const int savedErrno = errno;
    while (offset < size) {
        const std::size_t current = std::min(size - offset, chunk.size());
        HostEntropy_nid_no_patch(chunk.data(), current);
        if (!GuestCopyOut_nid_no_patch(static_cast<char*>(buffer) + offset, chunk.data(), current)) {
            errno = savedErrno;
            return;
        }
        offset += current;
    }
    errno = savedErrno;
}

std::uint32_t APS5_VABI arc4random_nid_postfix() {
    std::uint32_t value;
    arc4random_buf_nid_postfix(&value, sizeof(value));

    return value;
}

std::uint32_t APS5_VABI arc4random_uniform_nid_postfix(std::uint32_t upper_bound) {
    if (upper_bound < 2) return 0;
    const std::uint32_t min = -upper_bound % upper_bound;
    std::uint32_t value;
    do {
        value = arc4random_nid_postfix();
    } while (value < min);
    return value % upper_bound;
}

int APS5_VABI __wrap_access(const char* path, int mode) {
    return access_nid_postfix(path, mode);
}

int APS5_VABI __wrap_clock_gettime(int clockId, KernelTimespec* tp) {
    return clock_gettime_nid_postfix(clockId, tp);
}


char* APS5_VABI __wrap_getcwd(char* buffer, std::size_t size) {
    return getcwd_nid_postfix(buffer, size);
}

char* APS5_VABI __wrap_getenv(const char* name) {
    return getenv_nid_postfix(name);
}


int APS5_VABI __wrap_lstat(const char* path, FileStat* sb) {
    return lstat_nid_postfix(path, sb);
}

void* APS5_VABI __wrap_mmap(void* address, std::size_t length, int protection, int flags, int descriptor, std::int64_t offset) {
    return mmap_nid_postfix(address, length, protection, flags, descriptor, offset);
}




int APS5_VABI clock_gettime_np(int clockId, KernelTimespec* tp) {
    return clock_gettime_nid_postfix(clockId, tp);
}

int GetenvNp_nid_no_patch(const char* name, char* buffer, std::size_t size) {
    if (!name || !buffer)
        throw std::invalid_argument("getenv_np requires a name and a buffer");
    std::array<char, 256> nameStack;
    std::string nameHeap;
    std::size_t nameLen = 0;
    bool nameOnHeap = false;
    if (!ReadGuestStringBuffered(name, MaxEnvStringLength, false, nameStack, nameLen, nameHeap, nameOnHeap))
        throw std::invalid_argument("getenv_np requires a readable name");
    const char* namePtr = nameOnHeap ? nameHeap.c_str() : nameStack.data();
    std::string moduleValue;
    const char* value = LookupModuleEnv(std::string_view(namePtr, nameLen), moduleValue)
        ? moduleValue.c_str()
        : getenv_nid_postfix(namePtr);
    if (!value)
        return -1;
    const std::size_t length = std::strlen(value);
    if (length >= size)
        throw std::runtime_error("getenv_np: the console's handling of a value longer than the buffer is unknown");
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(buffer, value, length + 1);
    errno = savedErrno;
    if (!copied) throw std::invalid_argument("getenv_np requires a writable buffer");
    return 0;
}

int APS5_VABI getenv_np(const char* name, char* buffer, std::size_t size) {
    return GetenvNp_nid_no_patch(name, buffer, size);
}

APS5_EXPORT("dt8ermYp-Wc", scePosixForWebKit_gethostbyname_r);

void* APS5_VABI mmap_np(void* address, std::size_t length, int protection, int flags, int descriptor, std::int64_t offset, const char* name) {
    if ((flags & 0x1001) == 0x1000) {
        if ((flags & 0x10) != 0 && address == nullptr) {
            *__error_nid_postfix() = PosixEinval;
            return reinterpret_cast<void*>(-1);
        }
        const unsigned int align = static_cast<unsigned int>(flags) >> 24;
        if ((flags & 0x10) == 0 && align >= 2 && align <= 13) {
            *__error_nid_postfix() = PosixEinval;
            return reinterpret_cast<void*>(-1);
        }
        NotImplemented_nid_no_patch(__func__);
    }
    std::string resolvedName;
    if (name != nullptr) {
        if (!ReadGuestCString(name, resolvedName)) {
            throw std::invalid_argument("mmap_np: unreadable name");
        }
    } else if ((flags & 1) != 0) {
        resolvedName = "SharedMemory";
    } else if (descriptor >= -1) {
        resolvedName = "Unknown";
    } else {
        static constexpr const char* kVmTags[] = {
            "Unknown", "FastMalloc", "IsoHeap", "JITCode", "Gigacage", "GraphicsSurface", "OSAllocator", "InvalidVMTag",
        };
        const std::uint32_t tag = static_cast<std::uint32_t>(descriptor) ^ 0xdb609b7au;
        descriptor = -1;
        resolvedName = kVmTags[tag < 7 ? tag : 7];
    }
    void* mapped = mmap_nid_postfix(address ? address : reinterpret_cast<void*>(std::uintptr_t{0x1000000000ULL}),
                                    length, protection, flags, descriptor, offset);
    if (mapped == reinterpret_cast<void*>(-1)) {
        if (*__error_nid_postfix() == PosixEnomem) {
            sceKernelDebugRaiseException(static_cast<int>(0xa0020405u), 0);
            *__error_nid_postfix() = PosixEnomem;
        }
        return mapped;
    }
    SetVirtualRangeNamePrefixed(mapped, length, resolvedName);
    return mapped;
}

int APS5_VABI msetname(void* address, std::size_t length, const char* name) {
    if (name == nullptr) return 0;
    std::string raw;
    if (!ReadGuestCString(name, raw)) {
        throw std::invalid_argument("msetname: unreadable name");
    }
    SetVirtualRangeNamePrefixed(address, length, raw);
    return 0;
}

int APS5_VABI pthread_setschedparam_np(Pthread thread, int policy, const KernelSchedParam* param) {
    if (policy != 2) return pthread_setschedparam_nid_postfix(thread, policy, param);
    KernelSchedParam requested{};
    if (!GuestCopyIn_nid_no_patch(&requested, param, sizeof(requested))) GuestFault_nid_no_patch(__func__);
    return pthread_setprio_nid_postfix(thread, requested.sched_priority);
}

int APS5_VABI setenv_np(const char* name, const char* value, int overwrite) {
    if (name == nullptr || value == nullptr) {
        *__error_nid_postfix() = PosixEinval;
        return -1;
    }
    std::array<char, 256> nameStack;
    std::string nameHeap;
    std::size_t nameLen = 0;
    bool nameOnHeap = false;
    std::string valueCopy;
    if (!ReadGuestStringBuffered(name, MaxEnvStringLength, false, nameStack, nameLen, nameHeap, nameOnHeap) ||
        !ReadGuestCString(value, valueCopy)) {
        throw std::invalid_argument("setenv_np: unreadable name or value");
    }
    const std::string_view nameView(nameOnHeap ? nameHeap.c_str() : nameStack.data(), nameLen);
    std::lock_guard lock(ModuleEnvMutex());
    for (auto& entry : ModuleEnvTable()) {
        if (entry.used && entry.name == nameView) {
            if (overwrite != 0) entry.value = std::move(valueCopy);
            return 0;
        }
    }
    for (auto& entry : ModuleEnvTable()) {
        if (!entry.used) {
            if (nameOnHeap) entry.name = std::move(nameHeap);
            else entry.name.assign(nameView.data(), nameView.size());
            entry.value = std::move(valueCopy);
            entry.used = true;
            return 0;
        }
    }
    *__error_nid_postfix() = PosixEnomem;
    return -1;
}

APS5_EXPORT("9Vqxt-qBPB4", scePosixForWebKit_sysinfo);
int APS5_VABI scePosixForWebKit_sysinfo(PosixForWebKitSysinfo* info) {
    if (info == nullptr) {
        *__error_nid_postfix() = PosixEfault;
        return -1;
    }
    const std::uint64_t total = TotalMemorySizeAssumption();
    const std::uint32_t one = 1;
    const int savedErrno = errno;
    const bool wroteTotal = GuestCopyOut_nid_no_patch(info, &total, sizeof(total));
    const bool wroteOne = wroteTotal && GuestCopyOut_nid_no_patch(reinterpret_cast<char*>(info) + offsetof(PosixForWebKitSysinfo, one), &one, sizeof(one));
    errno = savedErrno;
    if (!wroteTotal || !wroteOne) {
        throw std::invalid_argument("scePosixForWebKit_sysinfo: unwritable output");
    }
    return 0;
}

int APS5_VABI pthread_setname_np_nid_postfix(Pthread thread, const char* name) {
    if (thread == nullptr || name == nullptr) return ThreadNameInvalid;
    std::string copy;
    if (const int error = CopyGuestString_nid_no_patch(name, ThreadNameCapacity, copy)) return error;
    std::lock_guard lock(thread->nameLock);
    thread->name = std::move(copy);
    return 0;
}

void* APS5_VABI opendir_nid_disambig1_nid_postfix(const char* path) {
    return OpenDirectory_nid_no_patch(path);
}

int APS5_VABI closedir_nid_disambig1_nid_postfix(void* handle) {
    return CloseDirectory_nid_no_patch(handle);
}

GuestDirectoryEntry* APS5_VABI readdir_nid_disambig1_nid_postfix(void* handle) {
    return ReadDirectory_nid_no_patch(handle);
}

int APS5_VABI readdir_r_nid_disambig1_nid_postfix(void* handle, GuestDirectoryEntry* entry, GuestDirectoryEntry** result) {
    return ReadDirectoryEntry_nid_no_patch(handle, entry, result);
}
}
