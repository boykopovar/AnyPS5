#include "prx/libc/include/Api.hpp"
#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "tests/TemporaryFile.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

extern "C" {

extern const char* __progname_nid_postfix;
extern int opterr_nid_postfix;
extern int optind_nid_postfix;
extern int optopt_nid_postfix;
extern int optreset_nid_postfix;
extern char* optarg_nid_postfix;
extern FileStream* __stderrp_nid_postfix;
}

namespace {

void Expect(bool value, const std::string& what) {
    if (value) return;
    std::fprintf(stderr, "failed: %s\n", what.c_str());
    std::abort();
}

void ExpectText(const std::string& actual, const std::string& expected, const std::string& what) {
    Expect(actual == expected, what + ": `" + actual + "' != `" + expected + "'");
}

class ArgumentVector {
    std::vector<std::string> storage;
    std::vector<char*> pointers;

public:
    explicit ArgumentVector(const std::string& line) {
        std::istringstream words(line);
        for (std::string word; words >> word;) storage.push_back(word);
        for (auto& word : storage) pointers.push_back(word.data());
        pointers.push_back(nullptr);
    }
    int Count() const { return static_cast<int>(storage.size()); }
    char* const* Values() { return pointers.data(); }
    std::string Joined() const {
        std::string result;
        for (std::size_t i = 0; i + 1 < pointers.size(); ++i) result += (i ? " " : "") + std::string(pointers[i]);
        return result;
    }
};

class StderrCapture {
    FileStream* previous;
    FileStream stream;

public:
    StderrCapture() : previous(__stderrp_nid_postfix), stream(TemporaryFile::Open()) { __stderrp_nid_postfix = &stream; }
    ~StderrCapture() {
        __stderrp_nid_postfix = previous;
        stream.Close();
    }
    std::string Text() {
        std::FILE* handle = stream.GetHandle();
        std::fflush(handle);
        std::rewind(handle);
        std::string text;
        for (int character; (character = std::fgetc(handle)) != EOF;) text.push_back(static_cast<char>(character));
        return text;
    }
};

void Reset() {
    optind_nid_postfix = optreset_nid_postfix = 1;
    opterr_nid_postfix = 1;
}

std::string Finish(std::string result, int count) {
    if (result.empty()) result = "|";
    else result.back() = '|';
    return result + std::to_string(count - optind_nid_postfix);
}

std::string RunGetopt(const char* options, ArgumentVector& arguments) {
    Reset();
    std::string result;
    for (int character; (character = getopt_nid_postfix(arguments.Count(), arguments.Values(), options)) != -1;) {
        Expect(character != ':', "getopt returned `:'");
        const char* found = std::strchr(options, character);
        if (!found) result += "!" + std::string(1, static_cast<char>(character)) + ",";
        else if (found[1] != ':') result += std::string(1, static_cast<char>(character)) + ",";
        else result += std::string(1, static_cast<char>(character)) + "=" + optarg_nid_postfix + ",";
    }
    return Finish(result, arguments.Count());
}

std::string RunGetoptLong(const char* options, const GuestOption* longOptions, ArgumentVector& arguments) {
    Reset();
    std::string result;
    int index = -2;
    for (int character; (character = getopt_long_nid_postfix(arguments.Count(), arguments.Values(), options, longOptions, &index)) != -1;) {
        Expect(character != ':', "getopt_long returned `:'");
        if (index == -2) {
            const char* found = std::strchr(options, character);
            if (!found) result += "!" + std::string(1, static_cast<char>(character)) + ",";
            else if (found[1] != ':') result += std::string(1, static_cast<char>(character)) + ",";
            else result += std::string(1, static_cast<char>(character)) + "=" + optarg_nid_postfix + ",";
        } else {
            const GuestOption& option = longOptions[index];
            result += "-" + std::string(option.name);
            if (option.hasArgument == 1) result += "=" + std::string(optarg_nid_postfix);
            if (option.hasArgument == 2 && optarg_nid_postfix) result += "=" + std::string(optarg_nid_postfix);
            result += ",";
        }
        index = -2;
    }
    return Finish(result, arguments.Count());
}

struct GetoptCase {
    const char* options;
    const char* arguments;
    const char* result;
};

void FreeBsdGetoptCases() {
    const GetoptCase cases[] = {
        {"c:d", "foo -c 1 -d foo", "c=1,d|1"},
        {"c:d", "foo -d foo bar", "d|2"},
        {"c:d", "foo -c 2 foo bar", "c=2|2"},
        {"c:d", "foo -e 1 foo bar", "!?|3"},
        {"c:d", "foo -d -- -c 1", "d|2"},
        {"c:d", "foo -c- 1", "c=-|1"},
        {"c:d", "foo -d - 1", "d|2"},
    };
    for (const auto& test : cases) {
        ArgumentVector arguments(test.arguments);
        StderrCapture capture;
        ExpectText(RunGetopt(test.options, arguments), test.result, std::string("getopt ") + test.arguments);
        const std::string expectedError = std::strcmp(test.result, "!?|3") == 0 ? "eboot.bin: illegal option -- e\n" : "";
        ExpectText(capture.Text(), expectedError, std::string("getopt stderr ") + test.arguments);
    }
}

void FreeBsdGetoptLongCases() {
    const GuestOption gnu[] = {
        {"required", 1, nullptr, 'r'},
        {"optional", 2, nullptr, 'o'},
        {"none", 0, nullptr, 'n'},
        {"color", 0, nullptr, 'C'},
        {"colour", 0, nullptr, 'C'},
        {nullptr, 0, nullptr, 0},
    };
    const GetoptCase cases[] = {
        {"abc:", "foo --req foobar", "-required=foobar|0"},
        {"abc:", "foo --opt=bazbug", "-optional=bazbug|0"},
        {"abc:", "foo --col", "-color|0"},
        {"abc:", "foo --colour", "-colour|0"},
        {"abc:", "foo -a -b -cfoobar --required foobar --optional=bazbug --none random --col --color --colour",
         "a,b,c=foobar,-required=foobar,-optional=bazbug,-none,-color,-color,-colour|1"},
    };
    for (const auto& test : cases) {
        ArgumentVector arguments(test.arguments);
        StderrCapture capture;
        ExpectText(RunGetoptLong(test.options, gnu, arguments), test.result, std::string("getopt_long ") + test.arguments);
        ExpectText(capture.Text(), "", std::string("getopt_long stderr ") + test.arguments);
    }

    int flags[3] {};
    const GuestOption lists[] = {
        {"list-foobar", 0, &flags[0], 'f'},
        {"list-goobar", 0, &flags[1], 'g'},
        {"list", 0, &flags[2], 'l'},
        {nullptr, 0, nullptr, 0},
    };
    ArgumentVector arguments("foo --list");
    ExpectText(RunGetoptLong("fgl", lists, arguments), "-list|0", "exact match among prefixes");
    Expect(flags[0] == 0 && flags[1] == 0 && flags[2] == 'l', "flag set by an exact match");
}

class GuardedPages {
public:
    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        memory = static_cast<std::byte*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Expect(memory != nullptr, "guarded allocation succeeds");
        DWORD previous = 0;
        Expect(VirtualProtect(memory + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0, "guard page protection succeeds");
#else
        const long size = sysconf(_SC_PAGESIZE);
        Expect(size > 0, "host page size is available");
        pageSize = static_cast<std::size_t>(size);
        void* allocation = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Expect(allocation != MAP_FAILED, "guarded allocation succeeds");
        memory = static_cast<std::byte*>(allocation);
        Expect(mprotect(memory + pageSize, pageSize, PROT_NONE) == 0, "guard page protection succeeds");
#endif
    }

    ~GuardedPages() {
#ifdef _WIN32
        VirtualFree(memory, 0, MEM_RELEASE);
#else
        munmap(memory, pageSize * 2);
#endif
    }

    GuardedPages(const GuardedPages&) = delete;
    GuardedPages& operator=(const GuardedPages&) = delete;

    template<typename TElement>
    TElement* Last(std::size_t count) { return reinterpret_cast<TElement*>(memory + pageSize) - count; }

    void Revoke() {
#ifdef _WIN32
        DWORD previous = 0;
        Expect(VirtualProtect(memory, pageSize, PAGE_NOACCESS, &previous) != 0, "page revocation succeeds");
#else
        Expect(mprotect(memory, pageSize, PROT_NONE) == 0, "page revocation succeeds");
#endif
    }

private:
    std::byte* memory = nullptr;
    std::size_t pageSize = 0;
};

template<typename TCall>
void ExpectInvalid(TCall call, const char* text, const std::string& what) {
    bool threw = false;
    errno = 71;
    try {
        call();
    } catch (const std::invalid_argument& error) {
        threw = std::strstr(error.what(), text) != nullptr;
    }
    Expect(threw && errno == 71, what);
}

void NullOptionString() {
    ArgumentVector none("prog");
    Reset();
    Expect(getopt_nid_postfix(none.Count(), none.Values(), nullptr) == -1 && optind_nid_postfix == 1, "null option string with no arguments");
    ArgumentVector operand("prog file -a");
    Reset();
    Expect(getopt_nid_postfix(operand.Count(), operand.Values(), nullptr) == -1 && optind_nid_postfix == 1, "null option string before an operand");
    ArgumentVector end("prog -- -a");
    Reset();
    Expect(getopt_nid_postfix(end.Count(), end.Values(), nullptr) == -1 && optind_nid_postfix == 2 && optopt_nid_postfix == '-', "null option string at --");
    ArgumentVector letter("prog -a");
    Reset();
    ExpectInvalid([&] { getopt_nid_postfix(letter.Count(), letter.Values(), nullptr); }, "getopt", "null option string looked up for a letter");
    ArgumentVector dash("prog -");
    Reset();
    ExpectInvalid([&] { getopt_nid_postfix(dash.Count(), dash.Values(), nullptr); }, "getopt", "null option string looked up for a lone dash");
    Reset();
}

char* Place(GuardedPages& pages, const char* text, std::size_t length) {
    char* place = pages.Last<char>(length);
    std::memcpy(place, text, length);
    return place;
}

void GuardedMemory() {
    GuardedPages optionPages;
    ArgumentVector arguments("foo -b -x");
    const char* options = Place(optionPages, "ab", 3);
    Reset();
    opterr_nid_postfix = 0;
    Expect(getopt_nid_postfix(arguments.Count(), arguments.Values(), options) == 'b', "an option string ending at a guard page is read");
    Expect(getopt_nid_postfix(arguments.Count(), arguments.Values(), options) == '?' && optopt_nid_postfix == 'x', "an unknown option scans to the terminator before a guard page");
    const char* unterminated = Place(optionPages, "ab", 2);
    Reset();
    ExpectInvalid([&] { getopt_nid_postfix(arguments.Count(), arguments.Values(), unterminated); }, "getopt: unreadable string", "an option string running into a guard page throws");

    GuardedPages argumentPages;
    char* argument = Place(argumentPages, "-ab", 3);
    char* vector[] = {arguments.Values()[0], argument, nullptr};
    Reset();
    Expect(getopt_nid_postfix(2, vector, "ab") == 'a', "an argument running into a guard page yields the options before it");
    ExpectInvalid([&] { getopt_nid_postfix(2, vector, "ab"); }, "getopt: unreadable string", "an argument running into a guard page throws");
    Place(argumentPages, "-a", 3);
    Reset();
    Expect(getopt_nid_postfix(2, vector, "ab") == 'a' && getopt_nid_postfix(2, vector, "ab") == -1 && optind_nid_postfix == 2, "a terminated argument before a guard page ends the parse");

    GuardedPages stalePages;
    char* stale[] = {arguments.Values()[0], Place(stalePages, "-ab", 4), nullptr};
    Reset();
    Expect(getopt_nid_postfix(2, stale, "ab") == 'a' && getopt_nid_postfix(2, stale, "ab") == 'b' && optind_nid_postfix == 2, "grouped options before an exhausted argument list");
    stalePages.Revoke();
    Expect(getopt_nid_postfix(2, stale, "ab") == -1 && optind_nid_postfix == 2, "an exhausted argument list returns -1 without reading the stale option position");

    GuardedPages vectorPages;
    char** guardedVector = vectorPages.Last<char*>(2);
    guardedVector[0] = arguments.Values()[0];
    guardedVector[1] = Place(argumentPages, "-c", 3);
    Reset();
    ExpectInvalid([&] { getopt_nid_postfix(3, guardedVector, "c:"); }, "getopt: unreadable argument vector", "an option argument past the end of the vector throws");
    Reset();
    ExpectInvalid([&] { getopt_nid_postfix(2, reinterpret_cast<char* const*>(std::uintptr_t{0x10}), "c"); }, "getopt: unreadable argument vector", "an unreadable argument vector throws");
    Reset();
}

void ShortOptions() {
    ArgumentVector grouped("foo -dcvalue -dd rest");
    ExpectText(RunGetopt("c:d", grouped), "d,c=value,d,d|1", "grouped options");

    ArgumentVector optional("foo -afoo -a bar");
    Reset();
    Expect(getopt_nid_postfix(optional.Count(), optional.Values(), "a::") == 'a' && std::strcmp(optarg_nid_postfix, "foo") == 0, "optional attached");
    Expect(getopt_nid_postfix(optional.Count(), optional.Values(), "a::") == 'a' && optarg_nid_postfix == nullptr && optind_nid_postfix == 3, "optional absent");
    Expect(getopt_nid_postfix(optional.Count(), optional.Values(), "a::") == -1 && optind_nid_postfix == 3, "optional stops at operand");

    ArgumentVector dash("foo - -x");
    Reset();
    Expect(getopt_nid_postfix(dash.Count(), dash.Values(), "-x") == '-' && optind_nid_postfix == 2, "lone dash as option");
    Expect(getopt_nid_postfix(dash.Count(), dash.Values(), "-x") == 'x' && optind_nid_postfix == 3, "after lone dash");

    ArgumentVector unknown("foo -x");
    {
        StderrCapture capture;
        Reset();
        opterr_nid_postfix = 0;
        Expect(getopt_nid_postfix(unknown.Count(), unknown.Values(), "ab") == '?', "unknown option returns ?");
        Expect(optopt_nid_postfix == 'x' && optind_nid_postfix == 2, "optopt of unknown option");
        ExpectText(capture.Text(), "", "opterr 0 is silent");
    }
    {
        StderrCapture capture;
        Reset();
        Expect(getopt_nid_postfix(unknown.Count(), unknown.Values(), ":ab") == '?' && optopt_nid_postfix == 'x', "leading colon unknown");
        ExpectText(capture.Text(), "", "leading colon is silent");
    }

    ArgumentVector missing("foo -c");
    {
        StderrCapture capture;
        Reset();
        Expect(getopt_nid_postfix(missing.Count(), missing.Values(), "c:") == '?' && optopt_nid_postfix == 'c' && optind_nid_postfix == 2, "missing argument");
        ExpectText(capture.Text(), "eboot.bin: option requires an argument -- c\n", "missing argument message");
    }
    {
        StderrCapture capture;
        Reset();
        Expect(getopt_nid_postfix(missing.Count(), missing.Values(), ":c:") == ':' && optopt_nid_postfix == 'c', "missing argument with leading colon");
        ExpectText(capture.Text(), "", "leading colon missing argument is silent");
    }

    ArgumentVector first("foo -ab");
    ArgumentVector second("bar -c");
    Reset();
    Expect(getopt_nid_postfix(first.Count(), first.Values(), "abc") == 'a', "first parse");
    optind_nid_postfix = optreset_nid_postfix = 1;
    Expect(getopt_nid_postfix(second.Count(), second.Values(), "abc") == 'c', "optreset restarts getopt");
    Expect(getopt_nid_postfix(second.Count(), second.Values(), "abc") == -1 && optind_nid_postfix == 2, "restarted parse ends");

    ArgumentVector permuted("foo a -b c");
    ExpectText(RunGetopt("bc", permuted), "|3", "getopt does not permute");
}

void LongOnlyOptions() {
    int flag = 0;
    const GuestOption options[] = {
        {"alpha", 0, nullptr, 100},
        {"alpine", 0, nullptr, 100},
        {"b", 0, nullptr, 101},
        {"required", 1, nullptr, 102},
        {"optional", 2, nullptr, 103},
        {"flag", 0, &flag, 7},
        {nullptr, 0, nullptr, 0},
    };
    struct Case {
        const char* arguments;
        const char* shortOptions;
        std::vector<int> results;
        std::vector<std::string> values;
        int finalIndex;
    };
    const Case cases[] = {
        {"foo -alpha --alpha -b", "ab", {100, 100, 101}, {"", "", ""}, 4},
        {"foo -a -acvalue", "ac:", {'a', 'a', 'c'}, {"", "", "value"}, 3},
        {"foo -required=one -req two -optional=three -optional four", "", {102, 102, 103, 103}, {"one", "two", "three", ""}, 6},
        {"foo operand -alpha tail -b", "ab", {100, 101}, {"", ""}, 3},
        {"foo -al --al", "a", {'?', '?'}, {"", ""}, 3},
        {"foo -unknown", "", {'?'}, {""}, 2},
        {"foo -required", ":", {':'}, {""}, 2},
        {"foo -alpha=yes", "", {'?'}, {""}, 2},
        {"foo -flag", "", {0}, {""}, 2},
        {"foo -- -alpha", "", {}, {}, 2},
        {"foo operand -alpha", "+", {}, {}, 1},
        {"foo operand -alpha", "-", {1, 100}, {"operand", ""}, 3},
        {"foo -W alpha", "W;", {100}, {""}, 3},
    };
    for (const auto& test : cases) {
        ArgumentVector arguments(test.arguments);
        Reset();
        opterr_nid_postfix = 0;
        for (std::size_t i = 0; i < test.results.size(); ++i) {
            const int result = getopt_long_only_nid_postfix(arguments.Count(), arguments.Values(), test.shortOptions, options, nullptr);
            Expect(result == test.results[i], std::string("getopt_long_only result: ") + test.arguments);
            ExpectText(optarg_nid_postfix ? optarg_nid_postfix : "", test.values[i], "getopt_long_only argument");
        }
        Expect(getopt_long_only_nid_postfix(arguments.Count(), arguments.Values(), test.shortOptions, options, nullptr) == -1,
               std::string("getopt_long_only termination: ") + test.arguments);
        Expect(optind_nid_postfix == test.finalIndex, std::string("getopt_long_only optind: ") + test.arguments);
    }
    Expect(flag == 7, "getopt_long_only flag pointer");
    {
        ArgumentVector arguments("foo -al");
        StderrCapture capture;
        Reset();
        int index = -1;
        Expect(getopt_long_only_nid_postfix(arguments.Count(), arguments.Values(), "a", options, &index) == '?' &&
               optopt_nid_postfix == 0 && index == -1, "ambiguous aliases keep index unchanged");
        ExpectText(capture.Text(), "eboot.bin: option `-al' is ambiguous\n", "single dash diagnostic");
    }
    ArgumentVector arguments("foo -alpha");
    Reset();
    int index = -1;
    Expect(getopt_long_only_nid_postfix(arguments.Count(), arguments.Values(), "a", options, &index) == 100 && index == 0,
           "long-only index");
    optind_nid_postfix = 0;
    Expect(getopt_long_only_nid_postfix(arguments.Count(), arguments.Values(), "a", options, nullptr) == 100, "long-only restart");
}

void LongOptions() {
    int flag = 0;
    const GuestOption options[] = {
        {"required", 1, nullptr, 'r'},
        {"optional", 2, nullptr, 'o'},
        {"none", 0, nullptr, 'n'},
        {"verbose", 0, nullptr, 'v'},
        {"version", 0, nullptr, 'V'},
        {"flag", 0, &flag, 7},
        {nullptr, 0, nullptr, 0},
    };

    ArgumentVector kinds("foo --required=1 --required 2 --optional=3 --optional 4 --none --flag");
    ExpectText(RunGetoptLong("", options, kinds), "-required=1,-required=2,-optional=3,-optional,-none,-flag|1", "three argument kinds");
    Expect(flag == 7, "flag pointer set");
    ExpectText(kinds.Joined(), "foo --required=1 --required 2 --optional=3 --optional --none --flag 4", "operand permuted to the end");

    ArgumentVector abbreviations("foo --verb --vers --req=x --opt");
    ExpectText(RunGetoptLong("", options, abbreviations), "-verbose,-version,-required=x,-optional|0", "unique abbreviations");

    struct ErrorCase {
        const char* options;
        const char* arguments;
        int result;
        int optopt;
        const char* message;
    };
    const ErrorCase errors[] = {
        {"", "foo --ver", '?', 0, "eboot.bin: option `--ver' is ambiguous\n"},
        {"", "foo --none=1", '?', 'n', "eboot.bin: option `--none' doesn't allow an argument\n"},
        {"", "foo --flag=1", '?', 0, "eboot.bin: option `--flag' doesn't allow an argument\n"},
        {"", "foo --required", '?', 'r', "eboot.bin: option `--required' requires an argument\n"},
        {":", "foo --required", ':', 'r', ""},
        {"", "foo --nope=1", '?', 0, "eboot.bin: unrecognized option `--nope=1'\n"},
        {"", "foo -x", '?', 'x', "eboot.bin: invalid option -- x\n"},
        {"c:", "foo -c", '?', 'c', "eboot.bin: option requires an argument -- c\n"},
        {":c:", "foo -c", ':', 'c', ""},
        {"W;", "foo -W ver", '?', 0, "eboot.bin: option `-W ver' is ambiguous\n"},
        {"W;", "foo -W", '?', 'W', "eboot.bin: option requires an argument -- W\n"},
    };
    for (const auto& test : errors) {
        ArgumentVector arguments(test.arguments);
        StderrCapture capture;
        Reset();
        optopt_nid_postfix = -1;
        const int result = getopt_long_nid_postfix(arguments.Count(), arguments.Values(), test.options, options, nullptr);
        Expect(result == test.result, std::string("getopt_long result ") + test.arguments);
        Expect(optopt_nid_postfix == test.optopt, std::string("getopt_long optopt ") + test.arguments);
        ExpectText(capture.Text(), test.message, std::string("getopt_long message ") + test.arguments);
    }
    {
        ArgumentVector beyond("foo --required bar");
        StderrCapture capture;
        Reset();
        optopt_nid_postfix = -1;
        Expect(getopt_long_nid_postfix(2, beyond.Values(), "", options, nullptr) == '?' && optind_nid_postfix == 2, "required argument beyond argc");
        Expect(optopt_nid_postfix == 'r' && optarg_nid_postfix == nullptr, "required argument beyond argc optopt");
        ExpectText(capture.Text(), "eboot.bin: option `--required' requires an argument\n", "required argument beyond argc message");
    }
    {
        ArgumentVector arguments("foo --ver -x");
        StderrCapture capture;
        Reset();
        opterr_nid_postfix = 0;
        Expect(getopt_long_nid_postfix(arguments.Count(), arguments.Values(), "", options, nullptr) == '?' && optopt_nid_postfix == 0, "silent ambiguity");
        Expect(getopt_long_nid_postfix(arguments.Count(), arguments.Values(), "", options, nullptr) == '?' && optopt_nid_postfix == 'x', "silent unknown");
        ExpectText(capture.Text(), "", "opterr 0 silences getopt_long");
    }

    ArgumentVector wOption("foo -W verbose -Wversion");
    ExpectText(RunGetoptLong("W;", options, wOption), "-verbose,-version|0", "W; long options");

    ArgumentVector terminated("foo a -b -- -d c");
    ExpectText(RunGetoptLong("bd", options, terminated), "b|3", "-- ends getopt_long");
    ExpectText(terminated.Joined(), "foo -b -- a -d c", "-- permutes skipped operands");

    ArgumentVector interleaved("foo a -b c -d");
    ExpectText(RunGetoptLong("bd", options, interleaved), "b,d|2", "permutation");
    ExpectText(interleaved.Joined(), "foo -b -d a c", "permuted order");

    ArgumentVector plus("foo a -b");
    ExpectText(RunGetoptLong("+b", options, plus), "|2", "+ stops at the first operand");

    ArgumentVector inOrder("foo a -b c");
    Reset();
    std::string sequence;
    for (int character; (character = getopt_long_nid_postfix(inOrder.Count(), inOrder.Values(), "-b", options, nullptr)) != -1;)
        sequence += character == 1 ? std::string("1:") + optarg_nid_postfix + "," : std::string(1, static_cast<char>(character)) + ",";
    ExpectText(sequence, "1:a,b,1:c,", "- returns operands in order");

    ArgumentVector restartFirst("foo -bd");
    ArgumentVector restartSecond("bar -b");
    Reset();
    Expect(getopt_long_nid_postfix(restartFirst.Count(), restartFirst.Values(), "bd", options, nullptr) == 'b', "getopt_long first parse");
    optind_nid_postfix = 0;
    Expect(getopt_long_nid_postfix(restartSecond.Count(), restartSecond.Values(), "bd", options, nullptr) == 'b', "optind 0 restarts getopt_long");
    Expect(getopt_long_nid_postfix(restartSecond.Count(), restartSecond.Values(), "bd", options, nullptr) == -1 && optind_nid_postfix == 2, "restarted getopt_long ends");
    Reset();
    Expect(getopt_long_nid_postfix(restartFirst.Count(), restartFirst.Values(), "bd", options, nullptr) == 'b', "getopt_long parse before optreset");
    optind_nid_postfix = optreset_nid_postfix = 1;
    Expect(getopt_long_nid_postfix(restartSecond.Count(), restartSecond.Values(), "bd", options, nullptr) == 'b', "optreset restarts getopt_long");

    Expect(setenv_nid_postfix("POSIXLY_CORRECT", "1", 1) == 0, "setenv POSIXLY_CORRECT");
    {
        ArgumentVector posix("foo a -b");
        ExpectText(RunGetoptLong("b", options, posix), "|2", "POSIXLY_CORRECT stops at the first operand");
        ArgumentVector illegal("foo -x");
        StderrCapture capture;
        Reset();
        Expect(getopt_long_nid_postfix(illegal.Count(), illegal.Values(), "b", options, nullptr) == '?', "POSIXLY_CORRECT unknown option");
        ExpectText(capture.Text(), "eboot.bin: illegal option -- x\n", "POSIXLY_CORRECT message");
    }
    Expect(unsetenv_nid_postfix("POSIXLY_CORRECT") == 0, "unsetenv POSIXLY_CORRECT");
    ArgumentVector gnu("foo a -b");
    ExpectText(RunGetoptLong("b", options, gnu), "b|1", "permutation after POSIXLY_CORRECT is unset");

    Reset();
    Expect(getopt_long_nid_postfix(gnu.Count(), gnu.Values(), nullptr, options, nullptr) == -1, "null option string");
}

std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return static_cast<std::size_t>(info.dwPageSize);
#else
    return static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#endif
}

struct ProtectedPages {
    unsigned char* base = nullptr;
    std::size_t pageSize = 0;
    std::size_t pageCount = 0;

    explicit ProtectedPages(std::size_t pages) : pageSize(PageSize()), pageCount(pages) {
        const std::size_t total = pageSize * pageCount;
#ifdef _WIN32
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, total, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Expect(base != nullptr, "VirtualAlloc guarded pages");
#else
        void* mapped = mmap(nullptr, total, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Expect(mapped != MAP_FAILED, "mmap guarded pages");
        base = static_cast<unsigned char*>(mapped);
#endif
    }

    ~ProtectedPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * pageCount);
#endif
    }

    unsigned char* Page(std::size_t index) const { return base + index * pageSize; }

    void ProtectNoAccess(std::size_t index) const {
#ifdef _WIN32
        DWORD oldProtect = 0;
        Expect(VirtualProtect(Page(index), pageSize, PAGE_NOACCESS, &oldProtect) != 0, "VirtualProtect no access");
#else
        Expect(mprotect(Page(index), pageSize, PROT_NONE) == 0, "mprotect no access");
#endif
    }

    void ProtectReadOnly(std::size_t index) const {
#ifdef _WIN32
        DWORD oldProtect = 0;
        Expect(VirtualProtect(Page(index), pageSize, PAGE_READONLY, &oldProtect) != 0, "VirtualProtect read only");
#else
        Expect(mprotect(Page(index), pageSize, PROT_READ) == 0, "mprotect read only");
#endif
    }

    void ProtectReadWrite(std::size_t index) const {
#ifdef _WIN32
        DWORD oldProtect = 0;
        Expect(VirtualProtect(Page(index), pageSize, PAGE_READWRITE, &oldProtect) != 0, "VirtualProtect read write");
#else
        Expect(mprotect(Page(index), pageSize, PROT_READ | PROT_WRITE) == 0, "mprotect read write");
#endif
    }
};

struct AccessHookState {
    std::uintptr_t start = 0;
    std::uintptr_t end = 0;
    void* page = nullptr;
    std::size_t pageSize = 0;
    int hits = 0;
};

std::span<AccessHookState> activeWriteHooks;

void TestWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (bytes == 0) return;
    const std::uintptr_t spanEnd = address + bytes;
    for (auto& hook : activeWriteHooks) {
        if (address >= hook.end || spanEnd <= hook.start) continue;
        ++hook.hits;
#ifdef _WIN32
        DWORD oldProtect = 0;
        Expect(VirtualProtect(hook.page, hook.pageSize, PAGE_READWRITE, &oldProtect) != 0, "write hook VirtualProtect");
#else
        Expect(mprotect(hook.page, hook.pageSize, PROT_READ | PROT_WRITE) == 0, "write hook mprotect");
#endif
    }
}

void GuestPointerHardening() {
    ProtectedPages pages(9);
    pages.ProtectNoAccess(1);
    pages.ProtectReadOnly(2);

    auto rejectsKeepingErrno = [](auto&& fn) {
        errno = ENOENT;
        try {
            fn();
        } catch (const std::invalid_argument&) {
            return errno == ENOENT;
        }
        return false;
    };

    const char* const guardString = reinterpret_cast<const char*>(pages.Page(1));
    char* const* const guardArgv = reinterpret_cast<char* const*>(pages.Page(1));
    const GuestOption* const guardOptions = reinterpret_cast<const GuestOption*>(pages.Page(1));
    int* const guardInt = reinterpret_cast<int*>(pages.Page(1));
    int* const readOnlyInt = reinterpret_cast<int*>(pages.Page(2));

    {
        ArgumentVector args("foo -a");
        Reset();
        Expect(rejectsKeepingErrno([&] { getopt_nid_postfix(args.Count(), args.Values(), guardString); }),
               "getopt rejects guard options");
        Reset();
        Expect(rejectsKeepingErrno([&] { getopt_long_nid_postfix(args.Count(), args.Values(), guardString, nullptr, nullptr); }),
               "getopt_long rejects guard options");
        Reset();
        Expect(rejectsKeepingErrno([&] { getopt_long_only_nid_postfix(args.Count(), args.Values(), guardString, nullptr, nullptr); }),
               "getopt_long_only rejects guard options");

        char* const straddlingOptions = reinterpret_cast<char*>(pages.Page(1) - 2);
        straddlingOptions[0] = 'a';
        straddlingOptions[1] = 'b';
        Reset();
        Expect(rejectsKeepingErrno([&] { getopt_long_nid_postfix(args.Count(), args.Values(), straddlingOptions, nullptr, nullptr); }),
               "getopt_long rejects straddling options");
    }

    {
        Reset();
        Expect(rejectsKeepingErrno([&] { getopt_nid_postfix(2, guardArgv, "a"); }),
               "getopt rejects guard argv");
        Reset();
        Expect(rejectsKeepingErrno([&] { getopt_long_nid_postfix(2, guardArgv, "a", nullptr, nullptr); }),
               "getopt_long rejects guard argv");

        char* badArgs[] = {const_cast<char*>("foo"), const_cast<char*>(guardString), nullptr};
        Reset();
        Expect(rejectsKeepingErrno([&] { getopt_nid_postfix(2, badArgs, "a"); }),
               "getopt rejects guard argv[1]");
        Reset();
        Expect(rejectsKeepingErrno([&] { getopt_long_nid_postfix(2, badArgs, "a", nullptr, nullptr); }),
               "getopt_long rejects guard argv[1]");

        char* const straddlingArg = reinterpret_cast<char*>(pages.Page(1) - 2);
        straddlingArg[0] = '-';
        straddlingArg[1] = 'a';
        char* straddlingArgs[] = {const_cast<char*>("foo"), straddlingArg, nullptr};
        Reset();
        Expect(rejectsKeepingErrno([&] { getopt_nid_postfix(2, straddlingArgs, "a"); }),
               "getopt rejects straddling argv[1]");
        Reset();
        Expect(rejectsKeepingErrno([&] { getopt_long_nid_postfix(2, straddlingArgs, "a", nullptr, nullptr); }),
               "getopt_long rejects straddling argv[1]");
    }

    {
        ArgumentVector args("foo --alpha");
        Reset();
        Expect(rejectsKeepingErrno([&] { getopt_long_nid_postfix(args.Count(), args.Values(), "", guardOptions, nullptr); }),
               "getopt_long rejects guard longOptions");

        const GuestOption badNameOptions[] = {
            {guardString, 0, nullptr, 'a'},
            {nullptr, 0, nullptr, 0},
        };
        Reset();
        Expect(rejectsKeepingErrno([&] { getopt_long_nid_postfix(args.Count(), args.Values(), "", badNameOptions, nullptr); }),
               "getopt_long rejects guard longOptions[0].name");

        int flag = 11;
        const GuestOption flagOptions[] = {
            {"alpha", 0, &flag, 42},
            {nullptr, 0, nullptr, 0},
        };
        Reset();
        Expect(rejectsKeepingErrno([&] { getopt_long_nid_postfix(args.Count(), args.Values(), "", flagOptions, guardInt); }),
               "getopt_long rejects guard index");
        Expect(flag == 11, "guard index leaves flag untouched");
        Reset();
        Expect(rejectsKeepingErrno([&] { getopt_long_nid_postfix(args.Count(), args.Values(), "", flagOptions, readOnlyInt); }),
               "getopt_long rejects read-only index");
        Expect(flag == 11, "read-only index leaves flag untouched");

        const GuestOption guardFlagOptions[] = {
            {"alpha", 0, guardInt, 42},
            {nullptr, 0, nullptr, 0},
        };
        int outIndex = -5;
        Reset();
        Expect(rejectsKeepingErrno([&] { getopt_long_nid_postfix(args.Count(), args.Values(), "", guardFlagOptions, &outIndex); }),
               "getopt_long rejects guard option.flag");
        Expect(outIndex == -5, "guard option.flag leaves index untouched");

        const GuestOption roFlagOptions[] = {
            {"alpha", 0, readOnlyInt, 42},
            {nullptr, 0, nullptr, 0},
        };
        Reset();
        Expect(rejectsKeepingErrno([&] { getopt_long_nid_postfix(args.Count(), args.Values(), "", roFlagOptions, &outIndex); }),
               "getopt_long rejects read-only option.flag");
        Expect(outIndex == -5, "read-only option.flag leaves index untouched");
    }

    {
        char arg0[] = "foo";
        char arg1[] = "operand";
        char arg2[] = "-b";
        auto** roArgv = reinterpret_cast<char**>(pages.Page(3));
        roArgv[0] = arg0;
        roArgv[1] = arg1;
        roArgv[2] = arg2;
        roArgv[3] = nullptr;
        pages.ProtectReadOnly(3);
        Reset();
        Expect(getopt_long_nid_postfix(3, roArgv, "b", nullptr, nullptr) == 'b',
               "getopt_long parses -b before permuting");
        Expect(rejectsKeepingErrno([&] { getopt_long_nid_postfix(3, roArgv, "b", nullptr, nullptr); }),
               "getopt_long rejects read-only argv permutation");
        pages.ProtectReadWrite(3);
    }

    {
        const char* savedProgname = __progname_nid_postfix;
        __progname_nid_postfix = guardString;
        ArgumentVector args("foo -z");
        StderrCapture capture;
        Reset();
        const bool rejected = rejectsKeepingErrno([&] { getopt_nid_postfix(args.Count(), args.Values(), "a"); });
        __progname_nid_postfix = savedProgname;
        Expect(rejected, "getopt rejects guard __progname in Warn");
    }

    {
        int* watchedFlag = reinterpret_cast<int*>(pages.Page(4));
        int* watchedIndex = reinterpret_cast<int*>(pages.Page(5));
        *watchedFlag = 0;
        *watchedIndex = -1;
        pages.ProtectReadOnly(4);
        pages.ProtectReadOnly(5);
        std::array<AccessHookState, 2> writeStates{{
            {reinterpret_cast<std::uintptr_t>(watchedFlag), reinterpret_cast<std::uintptr_t>(watchedFlag + 1),
             pages.Page(4), pages.pageSize, 0},
            {reinterpret_cast<std::uintptr_t>(watchedIndex), reinterpret_cast<std::uintptr_t>(watchedIndex + 1),
             pages.Page(5), pages.pageSize, 0},
        }};
        activeWriteHooks = writeStates;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&TestWriteHook);
        const GuestOption watchedOptions[] = {
            {"alpha", 0, watchedFlag, 77},
            {nullptr, 0, nullptr, 0},
        };
        ArgumentVector args("foo --alpha");
        Reset();
        const int result = getopt_long_nid_postfix(args.Count(), args.Values(), "", watchedOptions, watchedIndex);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        activeWriteHooks = {};
        Expect(result == 0 && writeStates[0].hits >= 1 && writeStates[1].hits >= 1 && *watchedFlag == 77 &&
               *watchedIndex == 0, "write-watched index and flag each notify the hook and succeed");
    }

    {
        int* lockedFlag = reinterpret_cast<int*>(pages.Page(6));
        *lockedFlag = 0;
        pages.ProtectReadOnly(6);
        const GuestOption retryOptions[] = {
            {"required", 1, nullptr, 'r'},
            {"alpha", 0, lockedFlag, 77},
            {nullptr, 0, nullptr, 0},
        };
        ArgumentVector args("foo --required=one --alpha");
        Reset();
        Expect(getopt_long_nid_postfix(args.Count(), args.Values(), "", retryOptions, nullptr) == 'r',
               "getopt_long parses the option before the locked flag");
        Expect(rejectsKeepingErrno([&] { getopt_long_nid_postfix(args.Count(), args.Values(), "", retryOptions, nullptr); }),
               "getopt_long rejects an unwritable flag output");
        Expect(optind_nid_postfix == 2 && optarg_nid_postfix != nullptr && std::string(optarg_nid_postfix) == "one",
               "a rejected flag output leaves the parser before the option");
        pages.ProtectReadWrite(6);
        Expect(getopt_long_nid_postfix(args.Count(), args.Values(), "", retryOptions, nullptr) == 0 &&
                   *lockedFlag == 77 && optind_nid_postfix == 3,
               "getopt_long retries the long option after the flag becomes writable");
    }

    {
        char arg0[] = "foo";
        char arg1[] = "operand";
        char arg2[] = "-b";
        char arg3[] = "--";
        char arg4[] = "-c";
        auto** roArgv = reinterpret_cast<char**>(pages.Page(7));
        roArgv[0] = arg0;
        roArgv[1] = arg1;
        roArgv[2] = arg2;
        roArgv[3] = arg3;
        roArgv[4] = arg4;
        roArgv[5] = nullptr;
        pages.ProtectReadOnly(7);
        Reset();
        Expect(getopt_long_nid_postfix(5, roArgv, "bc", nullptr, nullptr) == 'b',
               "getopt_long parses -b before the terminator");
        Expect(rejectsKeepingErrno([&] { getopt_long_nid_postfix(5, roArgv, "bc", nullptr, nullptr); }),
               "getopt_long rejects a read-only permutation at the terminator");
        pages.ProtectReadWrite(7);
        Expect(getopt_long_nid_postfix(5, roArgv, "bc", nullptr, nullptr) == -1 && optind_nid_postfix == 3 &&
                   roArgv[3] == arg1 && roArgv[4] == arg4,
               "getopt_long stops at the terminator after the retry permutes argv");
    }
}

}

int main() {
    Expect(opterr_nid_postfix == 1 && optind_nid_postfix == 1 && optopt_nid_postfix == 0 &&
           optreset_nid_postfix == 0 && optarg_nid_postfix == nullptr, "initial values");
    FreeBsdGetoptCases();
    FreeBsdGetoptLongCases();
    ShortOptions();
    LongOptions();
    LongOnlyOptions();
    GuestPointerHardening();
    GuardedMemory();
    NullOptionString();
}
