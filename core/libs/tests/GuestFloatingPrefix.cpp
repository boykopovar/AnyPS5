#include "prx/libc/include/general/VabiMacros.hpp"
#include "tests/CommandLineArgument.hpp"
#include <nid/NidCompute.hpp>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool value, const char* message) {
    if (value) return;
    std::fprintf(stderr, "%s\n", message);
    std::exit(1);
}

template<typename TAction>
static void RequireInvalidArgument(TAction action, const char* message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    Require(false, message);
}

template<typename TChar>
using Prefix = int (APS5_VABI*)(const TChar**, TChar**);

using HostWriteHook = void (*)(std::uintptr_t, std::size_t);
using SetHostWriteHook = void (*)(HostWriteHook);

namespace {

std::uintptr_t g_expectedCursorAddress = 0;
std::size_t g_expectedCursorBytes = 0;
std::size_t g_cursorHostWriteHits = 0;
std::uintptr_t g_expectedEndAddress = 0;
std::size_t g_expectedEndBytes = 0;
std::size_t g_endHostWriteHits = 0;

void ClobberErrnoHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_expectedCursorAddress && bytes == g_expectedCursorBytes) ++g_cursorHostWriteHits;
    if (address == g_expectedEndAddress && bytes == g_expectedEndBytes) ++g_endHostWriteHits;
    errno = EIO;
}

struct ScopedHostWriteHook {
    SetHostWriteHook setHook;
    explicit ScopedHostWriteHook(SetHostWriteHook fn) : setHook(fn) {
        setHook(&ClobberErrnoHostWriteHook);
    }
    ~ScopedHostWriteHook() {
        setHook(nullptr);
    }
};

}

struct Case {
    const char* text;
    int code;
    std::size_t cursor;
    bool writesEnd;
};

constexpr std::array Cases{
    Case{"", 1, 0, false}, Case{"12.5e4", 1, 0, false}, Case{".", 1, 0, false},
    Case{"-", 9, 1, false}, Case{"+", 1, 1, false}, Case{"  -12", 9, 3, false},
    Case{"\t\r\n\v\f +0x1p2", 2, 9, false}, Case{"0x1", 2, 2, false},
    Case{"-0X.8p2", 10, 3, false}, Case{"0x", 1, 0, false}, Case{"0x.", 1, 0, false},
    Case{"0xg", 1, 0, false}, Case{"0x.1", 2, 2, false}, Case{"0x..1", 1, 0, false},
    Case{"0x 1", 1, 0, false}, Case{"  -0xg", 9, 3, false},
    Case{"n", 0, 0, true}, Case{"na", 0, 0, true}, Case{"nax", 0, 0, true},
    Case{"  -Na", 0, 0, true}, Case{"nan", 4, 3, true}, Case{"-NaN", 4, 4, true},
    Case{"nan()", 4, 5, true}, Case{"nan(a_Z09)", 4, 10, true},
    Case{"nan(payload", 4, 3, true}, Case{"nan(a-b)", 4, 3, true},
    Case{"nan(a(b))", 4, 3, true}, Case{"nan()tail", 4, 5, true},
    Case{"i", 0, 0, true}, Case{"in", 0, 0, true}, Case{"inx", 0, 0, true},
    Case{" -iN", 0, 0, true}, Case{"inf", 3, 3, true}, Case{"-INF", 11, 4, true},
    Case{"infinity", 3, 8, true}, Case{"+InFiNiTy!", 3, 9, true},
    Case{"infi", 3, 3, true}, Case{"infin", 3, 3, true}, Case{"infinit", 3, 3, true},
    Case{"infinite", 3, 3, true}, Case{"  -infinity", 11, 11, true},
    Case{"not-a-number", 0, 0, true}, Case{"garbage", 1, 0, false},
};

template<typename TChar>
static std::vector<TChar> Text(const char* source) {
    std::vector<TChar> result;
    do result.push_back(static_cast<unsigned char>(*source)); while (*source++);
    return result;
}

template<typename TChar>
static void CheckOne(Prefix<TChar> function, const TChar* text, const Case& test) {
    constexpr std::uint64_t guard = 0xd3c4b5a69788796a;
    TChar sentinel{};
    struct Outputs {
        std::uint64_t before;
        const TChar* cursor;
        std::uint64_t middle;
        TChar* end;
        std::uint64_t after;
    };
    static_assert(offsetof(Outputs, cursor) == 8 && offsetof(Outputs, middle) == 16);
    static_assert(offsetof(Outputs, end) == 24 && offsetof(Outputs, after) == 32);
    Outputs outputs{guard, text, guard, &sentinel, guard};
    const int code = function(&outputs.cursor, &outputs.end);
    if (code != test.code || outputs.cursor != text + test.cursor ||
        outputs.end != (test.writesEnd ? text + test.cursor : &sentinel)) {
        std::fprintf(stderr, "prefix '%s': code %d expected %d, cursor %td expected %zu\n",
            test.text, code, test.code, outputs.cursor - text, test.cursor);
        std::exit(1);
    }
    Require(outputs.before == guard && outputs.middle == guard && outputs.after == guard, "output bounds");
    const TChar* cursor = text;
    Require(function(&cursor, nullptr) == test.code && cursor == text + test.cursor, "optional end pointer");
}

template<typename TChar>
static void Check(Prefix<TChar> function, unsigned payloadLimit = 256) {
    for (const auto& test : Cases) {
        auto text = Text<TChar>(test.text);
        const auto saved = text;
        CheckOne(function, text.data(), test);
        Require(text == saved, "input modified");
    }
    for (const char* word : {"nan", "inf", "infinity"}) {
        const std::size_t length = std::strlen(word);
        for (unsigned mask = 0; mask < (1u << length); ++mask) {
            std::string text = word;
            for (std::size_t index = 0; index < length; ++index)
                if (mask & (1u << index)) text[index] -= 'a' - 'A';
            for (const char* sign : {"", "+", "-"}) {
                const std::string input = " \t" + std::string(sign) + text;
                const int code = word[0] == 'n' ? 4 : 3 + (sign[0] == '-' ? 8 : 0);
                const Case test{input.c_str(), code, input.size(), true};
                const auto data = Text<TChar>(input.c_str());
                CheckOne(function, data.data(), test);
            }
        }
    }
    for (unsigned value = 0; value < payloadLimit; ++value) {
        const std::array<TChar, 7> payload{TChar{'n'}, TChar{'a'}, TChar{'n'}, TChar{'('}, static_cast<TChar>(value), TChar{')'}, TChar{}};
        const bool accepted = (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
            (value >= '0' && value <= '9') || value == '_';
        const std::size_t stop = accepted ? 6 : value == ')' ? 5 : 3;
        const std::string label = "payload byte " + std::to_string(value) + ", unit width " + std::to_string(sizeof(TChar));
        CheckOne(function, payload.data(), Case{label.c_str(), 4, stop, true});
    }
    if constexpr (sizeof(TChar) == 2) {
        const std::array<TChar, 4> high{static_cast<TChar>(0x100), TChar{'i'}, TChar{'n'}, TChar{}};
        CheckOne(function, high.data(), Case{"wide code unit", 1, 0, false});
    }
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t page = info.dwPageSize;
    auto* allocation = static_cast<unsigned char*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(allocation != nullptr, "guard allocation");
    DWORD previous = 0;
    Require(VirtualProtect(allocation + page, page, PAGE_NOACCESS, &previous) != 0, "guard protection");
#else
    const std::size_t page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    auto* allocation = static_cast<unsigned char*>(mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(allocation != MAP_FAILED, "guard allocation");
    Require(mprotect(allocation + page, page, PROT_NONE) == 0, "guard protection");
#endif
    for (const auto& test : Cases) {
        const auto source = Text<TChar>(test.text);
        const std::size_t bytes = source.size() * sizeof(TChar);
        auto* text = reinterpret_cast<TChar*>(allocation + page - bytes);
        std::memcpy(text, source.data(), bytes);
        CheckOne(function, text, test);
    }
#ifdef _WIN32
    Require(VirtualFree(allocation, 0, MEM_RELEASE) != 0, "guard release");
#else
    Require(munmap(allocation, page * 2) == 0, "guard release");
#endif
}

template<typename TChar>
static void CheckNull(Prefix<TChar> function) {
    TChar sentinel{};
    TChar* end = &sentinel;
    RequireInvalidArgument([&] { function(nullptr, &end); }, "null cursor");
    RequireInvalidArgument([&] { function(nullptr, nullptr); }, "null cursor without end pointer");
    const TChar* input = nullptr;
    RequireInvalidArgument([&] { function(&input, &end); }, "null input");
    RequireInvalidArgument([&] { function(&input, nullptr); }, "null input without end pointer");
    Require(input == nullptr && end == &sentinel, "null arguments leave the outputs unchanged");
}

template<typename TChar>
static void CheckGuestPointers(Prefix<TChar> function) {
    struct OutputBuffer {
        TChar* end;
        std::uint64_t guard;
    };
    OutputBuffer untouched{};
    std::memset(&untouched, 0xA5, sizeof(untouched));
    OutputBuffer expected{};
    std::memset(&expected, 0xA5, sizeof(expected));

    auto* badCursorPtr = reinterpret_cast<const TChar**>(static_cast<std::uintptr_t>(1));
    errno = 42;
    RequireInvalidArgument([&] { function(badCursorPtr, &untouched.end); }, "unmapped cursor");
    Require(errno == 42, "unmapped cursor preserves errno");
    Require(std::memcmp(&untouched, &expected, sizeof(untouched)) == 0, "unmapped cursor leaves output untouched");

    const TChar* badText = reinterpret_cast<const TChar*>(static_cast<std::uintptr_t>(1));
    errno = 43;
    RequireInvalidArgument([&] { function(&badText, &untouched.end); }, "unmapped text");
    Require(errno == 43, "unmapped text preserves errno");
    Require(badText == reinterpret_cast<const TChar*>(static_cast<std::uintptr_t>(1)), "unmapped text leaves cursor untouched");
    Require(std::memcmp(&untouched, &expected, sizeof(untouched)) == 0, "unmapped text leaves output untouched");

    const auto nanText = Text<TChar>("nan");
    const auto numText = Text<TChar>("12.5e4");
    auto* badEndPtr = reinterpret_cast<TChar**>(static_cast<std::uintptr_t>(1));
    const TChar* cursorNan = nanText.data();
    errno = 44;
    RequireInvalidArgument([&] { function(&cursorNan, badEndPtr); }, "unmapped end on nan");
    Require(errno == 44, "unmapped end on nan preserves errno");
    Require(cursorNan == nanText.data(), "unmapped end on nan leaves cursor untouched");

    const TChar* cursorNum = numText.data();
    errno = 45;
    RequireInvalidArgument([&] { function(&cursorNum, badEndPtr); }, "unmapped end on numeric");
    Require(errno == 45, "unmapped end on numeric preserves errno");
    Require(cursorNum == numText.data(), "unmapped end on numeric leaves cursor untouched");

#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t page = info.dwPageSize;
    auto* roPage = static_cast<unsigned char*>(VirtualAlloc(nullptr, page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(roPage != nullptr, "readonly allocation");
    auto* guardPage = static_cast<unsigned char*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(guardPage != nullptr, "unterminated guard allocation");
    DWORD previous = 0;
#else
    const std::size_t page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    auto* roPage = static_cast<unsigned char*>(mmap(nullptr, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(roPage != MAP_FAILED, "readonly allocation");
    auto* guardPage = static_cast<unsigned char*>(mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(guardPage != MAP_FAILED, "unterminated guard allocation");
#endif

    const TChar* textPtr = nanText.data();
    std::memcpy(roPage, &textPtr, sizeof(textPtr));
    TChar* endPlaceholder = nullptr;
    std::memcpy(roPage + sizeof(textPtr), &endPlaceholder, sizeof(endPlaceholder));

#ifdef _WIN32
    Require(VirtualProtect(roPage, page, PAGE_READONLY, &previous) != 0, "readonly protection");
    Require(VirtualProtect(guardPage + page, page, PAGE_NOACCESS, &previous) != 0, "unterminated guard protection");
#else
    Require(mprotect(roPage, page, PROT_READ) == 0, "readonly protection");
    Require(mprotect(guardPage + page, page, PROT_NONE) == 0, "unterminated guard protection");
#endif

    const auto* roCursor = reinterpret_cast<const TChar* const*>(roPage);
    errno = 46;
    RequireInvalidArgument([&] { function(const_cast<const TChar**>(roCursor), &untouched.end); }, "readonly cursor");
    Require(errno == 46, "readonly cursor preserves errno");
    Require(std::memcmp(&untouched, &expected, sizeof(untouched)) == 0, "readonly cursor leaves output untouched");

    auto* roEnd = reinterpret_cast<TChar**>(roPage + sizeof(textPtr));
    cursorNan = nanText.data();
    errno = 47;
    RequireInvalidArgument([&] { function(&cursorNan, roEnd); }, "readonly end on nan");
    Require(errno == 47, "readonly end on nan preserves errno");
    Require(cursorNan == nanText.data(), "readonly end on nan leaves cursor untouched");

    cursorNum = numText.data();
    errno = 48;
    RequireInvalidArgument([&] { function(&cursorNum, roEnd); }, "readonly end on numeric");
    Require(errno == 48, "readonly end on numeric preserves errno");
    Require(cursorNum == numText.data(), "readonly end on numeric leaves cursor untouched");

    auto* unterminated = reinterpret_cast<TChar*>(guardPage + page - 2 * sizeof(TChar));
    unterminated[0] = static_cast<TChar>('n');
    unterminated[1] = static_cast<TChar>('a');
    const TChar* guardCursor = unterminated;
    errno = 49;
    RequireInvalidArgument([&] { function(&guardCursor, &untouched.end); }, "unterminated string");
    Require(errno == 49, "unterminated string preserves errno");
    Require(guardCursor == unterminated, "unterminated string leaves cursor untouched");
    Require(std::memcmp(&untouched, &expected, sizeof(untouched)) == 0, "unterminated string leaves output untouched");

#ifdef _WIN32
    Require(VirtualFree(roPage, 0, MEM_RELEASE) != 0, "readonly release");
    Require(VirtualFree(guardPage, 0, MEM_RELEASE) != 0, "unterminated guard release");
#else
    Require(munmap(roPage, page) == 0, "readonly release");
    Require(munmap(guardPage, page * 2) == 0, "unterminated guard release");
#endif
}

template<typename TChar>
static void CheckHostWriteGuard(Prefix<TChar> function, SetHostWriteHook setHook) {
    const ScopedHostWriteHook scopedHook(setHook);
    const auto nanText = Text<TChar>("nan");
    const auto numText = Text<TChar>("12.5e4");

#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t page = info.dwPageSize;
    auto* roPage = static_cast<unsigned char*>(VirtualAlloc(nullptr, page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(roPage != nullptr, "hostwrite readonly allocation");
    DWORD previous = 0;
#else
    const std::size_t page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    auto* roPage = static_cast<unsigned char*>(mmap(nullptr, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(roPage != MAP_FAILED, "hostwrite readonly allocation");
#endif

    const TChar* textPtr = nanText.data();
    std::memcpy(roPage, &textPtr, sizeof(textPtr));
    TChar* endPlaceholder = nullptr;
    std::memcpy(roPage + sizeof(textPtr), &endPlaceholder, sizeof(endPlaceholder));

#ifdef _WIN32
    Require(VirtualProtect(roPage, page, PAGE_READONLY, &previous) != 0, "hostwrite readonly protection");
#else
    Require(mprotect(roPage, page, PROT_READ) == 0, "hostwrite readonly protection");
#endif

    TChar sentinel{};
    TChar* endValue = &sentinel;
    auto* roCursor = reinterpret_cast<const TChar**>(roPage);
    auto* roEnd = reinterpret_cast<TChar**>(roPage + sizeof(textPtr));

    g_expectedCursorAddress = reinterpret_cast<std::uintptr_t>(roCursor);
    g_expectedCursorBytes = sizeof(const TChar*);
    g_expectedEndAddress = reinterpret_cast<std::uintptr_t>(&endValue);
    g_expectedEndBytes = sizeof(TChar*);
    g_cursorHostWriteHits = 0;
    g_endHostWriteHits = 0;
    errno = 71;
    RequireInvalidArgument([&] { function(roCursor, &endValue); }, "hostwrite readonly cursor");
    Require(errno == 71, "hostwrite readonly cursor preserves errno");
    Require(g_cursorHostWriteHits == 1 && g_endHostWriteHits == 0, "hostwrite readonly cursor hits");
    Require(endValue == &sentinel, "hostwrite readonly cursor leaves end untouched");

    const TChar* cursorNan = nanText.data();
    g_expectedCursorAddress = reinterpret_cast<std::uintptr_t>(&cursorNan);
    g_expectedEndAddress = reinterpret_cast<std::uintptr_t>(roEnd);
    g_cursorHostWriteHits = 0;
    g_endHostWriteHits = 0;
    errno = 72;
    RequireInvalidArgument([&] { function(&cursorNan, roEnd); }, "hostwrite readonly end on nan");
    Require(errno == 72, "hostwrite readonly end on nan preserves errno");
    Require(g_cursorHostWriteHits == 1 && g_endHostWriteHits == 1, "hostwrite readonly end on nan hits");
    Require(cursorNan == nanText.data(), "hostwrite readonly end on nan leaves cursor untouched");

    const TChar* cursorNum = numText.data();
    g_expectedCursorAddress = reinterpret_cast<std::uintptr_t>(&cursorNum);
    g_expectedEndAddress = reinterpret_cast<std::uintptr_t>(roEnd);
    g_cursorHostWriteHits = 0;
    g_endHostWriteHits = 0;
    errno = 73;
    RequireInvalidArgument([&] { function(&cursorNum, roEnd); }, "hostwrite readonly end on numeric");
    Require(errno == 73, "hostwrite readonly end on numeric preserves errno");
    Require(g_cursorHostWriteHits == 1 && g_endHostWriteHits == 1, "hostwrite readonly end on numeric hits");
    Require(cursorNum == numText.data(), "hostwrite readonly end on numeric leaves cursor untouched");

    cursorNan = nanText.data();
    endValue = &sentinel;
    g_expectedCursorAddress = reinterpret_cast<std::uintptr_t>(&cursorNan);
    g_expectedEndAddress = reinterpret_cast<std::uintptr_t>(&endValue);
    g_cursorHostWriteHits = 0;
    g_endHostWriteHits = 0;
    errno = EBUSY;
    Require(function(&cursorNan, &endValue) == 4, "hostwrite valid nan code");
    Require(errno == EBUSY, "hostwrite valid nan preserves errno");
    Require(g_cursorHostWriteHits == 2 && g_endHostWriteHits == 2, "hostwrite valid nan hits");
    Require(cursorNan == nanText.data() + 3 && endValue == nanText.data() + 3, "hostwrite valid nan outputs");

    cursorNum = numText.data();
    endValue = &sentinel;
    g_expectedCursorAddress = reinterpret_cast<std::uintptr_t>(&cursorNum);
    g_expectedEndAddress = reinterpret_cast<std::uintptr_t>(&endValue);
    g_cursorHostWriteHits = 0;
    g_endHostWriteHits = 0;
    errno = EBUSY;
    Require(function(&cursorNum, &endValue) == 1, "hostwrite valid numeric code");
    Require(errno == EBUSY, "hostwrite valid numeric preserves errno");
    Require(g_cursorHostWriteHits == 2 && g_endHostWriteHits == 1, "hostwrite valid numeric hits");
    Require(cursorNum == numText.data() && endValue == &sentinel, "hostwrite valid numeric outputs");

#ifdef _WIN32
    Require(VirtualFree(roPage, 0, MEM_RELEASE) != 0, "hostwrite readonly release");
#else
    Require(munmap(roPage, page) == 0, "hostwrite readonly release");
#endif
}

template<typename TChar>
static void CheckConcurrent(Prefix<TChar> function) {
    std::array<std::thread, 4> workers;
    for (auto& worker : workers) {
        worker = std::thread([function] {
            for (unsigned repeat = 0; repeat < 8; ++repeat) {
                for (const auto& test : Cases) {
                    const auto text = Text<TChar>(test.text);
                    CheckOne(function, text.data(), test);
                }
            }
        });
    }
    for (auto& worker : workers) worker.join();
}

int main(int argc, char** argv) {
    Require(argc == 4, "library directory, patched/unpatched, narrow/wide");
    const bool wide = std::string(argv[3]) == "wide";
    Require(wide || std::string(argv[3]) == "narrow", "width selection");
    const std::string name = wide ? "_WStopfx" : "_Stopfx";
    const std::string symbol = std::string(argv[2]) == "patched" ? Nid::ComputeNid(name, "") : name + "_nid_postfix";
    const auto path = std::filesystem::absolute(ArgumentPath(argv, 1)) / "libc.prx";
#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    const auto startup = GetModuleHandleW(L"libc.prx");
    const auto library = LoadLibraryExW(path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    Require(library != nullptr, "load libc");
    std::array<wchar_t, 32768> loaded{};
    const auto length = GetModuleFileNameW(library, loaded.data(), static_cast<DWORD>(loaded.size()));
    Require(length != 0 && length < loaded.size() && std::filesystem::equivalent(path, std::filesystem::path(loaded.data())), "wrong libc loaded");
    if (startup) Require(startup == library, "startup libc differs");
    const auto function = reinterpret_cast<void*>(GetProcAddress(library, symbol.c_str()));
    const auto setHostWriteHook = reinterpret_cast<SetHostWriteHook>(GetProcAddress(library, "GuestArenaSetHostWriteHook_nid_no_patch"));
#else
    const auto library = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!library) std::fprintf(stderr, "%s\n", dlerror());
    Require(library != nullptr, "load libc");
    const auto function = dlsym(library, symbol.c_str());
    const auto setHostWriteHook = reinterpret_cast<SetHostWriteHook>(dlsym(library, "GuestArenaSetHostWriteHook_nid_no_patch"));
#endif
    if (!function) std::fprintf(stderr, "Missing %s (%s)\n", name.c_str(), symbol.c_str());
    Require(function != nullptr, "cannot exercise missing prefix parser");
    Require(setHostWriteHook != nullptr, "missing GuestArenaSetHostWriteHook_nid_no_patch");
    if (wide) {
        const auto prefix = reinterpret_cast<Prefix<char16_t>>(function);
        Check(prefix);
        CheckNull(prefix);
        CheckGuestPointers(prefix);
        CheckHostWriteGuard(prefix, setHostWriteHook);
        CheckConcurrent(prefix);
    } else {
        const auto prefix = reinterpret_cast<Prefix<char>>(function);
        Check(prefix);
        CheckNull(prefix);
        CheckGuestPointers(prefix);
        CheckHostWriteGuard(prefix, setHostWriteHook);
        CheckConcurrent(prefix);
    }
    std::printf("%s: prefix codes, pointer updates, input/output bounds, null arguments and guarded reads passed\n", name.c_str());
    return 0;
}
