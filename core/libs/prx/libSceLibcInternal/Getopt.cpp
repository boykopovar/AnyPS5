#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceLibcInternal/include/Api.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

static_assert(sizeof(GuestOption) == 32);
static_assert(offsetof(GuestOption, hasArgument) == 8);
static_assert(offsetof(GuestOption, flag) == 16);
static_assert(offsetof(GuestOption, value) == 24);

extern "C" {
extern const char* __progname_nid_postfix;
extern FileStream* __stderrp_nid_postfix;

int opterr_nid_postfix = 1;
int optind_nid_postfix = 1;
int optopt_nid_postfix = 0;
int optreset_nid_postfix = 0;
char* optarg_nid_postfix = nullptr;
}

namespace {

constexpr int NoArgument = 0;
constexpr int RequiredArgument = 1;
constexpr int OptionalArgument = 2;

constexpr int FlagPermute = 1;
constexpr int FlagAllArguments = 2;
constexpr int FlagLongOnly = 4;

constexpr int BadCharacter = '?';
constexpr int InOrder = 1;

char g_emptyMessage[1] {};
char* g_shortPlace = g_emptyMessage;
char* g_longPlace = g_emptyMessage;
int g_nonOptionStart = -1;
int g_nonOptionEnd = -1;
int g_posixlyCorrect = -1;

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

bool ValidSpan(const void* pointer, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!pointer) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return bytes - 1 <= std::numeric_limits<std::uintptr_t>::max() - address;
}

void CopyIn(void* destination, const void* source, std::size_t bytes, const std::string& message) {
    if (bytes == 0) return;
    if (!ValidSpan(source, bytes)) throw std::invalid_argument(message);
    const ErrnoGuard savedErrno;
    if (!GuestCopyIn_nid_no_patch(destination, source, bytes)) throw std::invalid_argument(message);
}

class CheckedWrite {
public:
    bool Open(void* target, std::size_t size) {
        if (!ValidSpan(target, size)) return false;
        const ErrnoGuard savedErrno;
        writeGuard.emplace(target, size);
        if (!writeGuard->Open() || !GuestWritable_nid_no_patch(target, size)) {
            writeGuard.reset();
            return false;
        }
        destination = target;
        bytes = size;
        return true;
    }

    void OpenOrThrow(void* target, std::size_t size, const std::string& message) {
        if (!Open(target, size)) throw std::invalid_argument(message);
    }

    void WriteOrThrow(const void* source, const std::string& message) const {
        if (!destination) throw std::invalid_argument(message);
        const ErrnoGuard savedErrno;
        if (!GuestCopyOut_nid_no_patch(destination, source, bytes)) throw std::invalid_argument(message);
    }

private:
    std::optional<GuestArena::HostWrite> writeGuard;
    void* destination = nullptr;
    std::size_t bytes = 0;
};

std::string CopyGuestCString(const char* source, const std::string& message) {
    if (!source) throw std::invalid_argument(message);
    if (source == g_emptyMessage) return {};
    constexpr std::size_t PageGranule = 4096;
    constexpr std::size_t MaxChunk = 256;
    std::string result;
    const char* cursor = source;
    for (;;) {
        const auto address = reinterpret_cast<std::uintptr_t>(cursor);
        const std::size_t toPageEnd = PageGranule - (address & (PageGranule - 1));
        const std::size_t chunkSize = std::min(MaxChunk, toPageEnd);
        char buffer[MaxChunk];
        CopyIn(buffer, cursor, chunkSize, message);
        const void* const nul = std::memchr(buffer, '\0', chunkSize);
        if (nul) {
            const auto length = static_cast<std::size_t>(static_cast<const char*>(nul) - buffer);
            result.append(buffer, length);
            return result;
        }
        result.append(buffer, chunkSize);
        if (chunkSize > std::numeric_limits<std::uintptr_t>::max() - address)
            throw std::invalid_argument(message);
        cursor += chunkSize;
    }
}

char ReadGuestChar(const char* source, const std::string& message) {
    if (source == g_emptyMessage) return '\0';
    char value = '\0';
    CopyIn(&value, source, sizeof(value), message);
    return value;
}

void Warn(std::string_view message) {
    const std::string name = __progname_nid_postfix
        ? CopyGuestCString(__progname_nid_postfix, "getopt: unreadable __progname")
        : std::string("(null)");
    std::string line(name);
    line.append(": ").append(message).append("\n");
    FileStream* const stream = __stderrp_nid_postfix;
    std::fwrite(line.data(), 1, line.size(), GetNativeStream(stream));
    stream->SyncStatus();
}

std::string Character(int character) {
    return std::string(1, static_cast<char>(character));
}

char ReadCharacter(const char* place, const char* function) {
    char character = '\0';
    CopyIn(&character, place, sizeof(character), std::string(function) + ": unreadable string");
    return character;
}

const char* FindCharacter(const char* string, int character, const char* function) {
    const char target = static_cast<char>(character);
    std::array<char, 256> buffer;
    for (const char* cursor = string;;) {
        const auto address = reinterpret_cast<std::uintptr_t>(cursor);
        const std::size_t length = std::min<std::size_t>(buffer.size(), 4096 - address % 4096);
        CopyIn(buffer.data(), cursor, length, std::string(function) + ": unreadable string");
        for (std::size_t index = 0; index < length; ++index) {
            if (buffer[index] == target) return cursor + index;
            if (buffer[index] == '\0') return nullptr;
        }
        cursor += length;
    }
}

char* ReadArgumentPointer(char* const* arguments, int index, const char* function) {
    if (!arguments) throw std::invalid_argument(std::string(function) + ": null argument vector");
    if (index < 0) throw std::invalid_argument(std::string(function) + ": negative optind " + std::to_string(index));
    const auto offset = static_cast<std::size_t>(index) * sizeof(char*);
    const auto base = reinterpret_cast<std::uintptr_t>(arguments);
    if (offset > std::numeric_limits<std::uintptr_t>::max() - base)
        throw std::invalid_argument(std::string(function) + ": argument vector overflow");
    char* argument = nullptr;
    CopyIn(&argument, arguments + index, sizeof(argument), std::string(function) + ": unreadable argument vector");
    return argument;
}

char* Argument(char* const* arguments, int index, const char* function) {
    char* const argument = ReadArgumentPointer(arguments, index, function);
    if (!argument) throw std::invalid_argument(std::string(function) + ": null argument " + std::to_string(index));
    return argument;
}

bool PrintError(std::string_view options) {
    return opterr_nid_postfix && (options.empty() || options[0] != ':');
}

int BadArgument(std::string_view options) {
    return (!options.empty() && options[0] == ':') ? ':' : '?';
}

void PermuteArguments(int nonOptionStart, int nonOptionEnd, int optionEnd, char* const* arguments) {
    if (!arguments) throw std::invalid_argument("getopt_long: null argument vector");
    const int nonOptions = nonOptionEnd - nonOptionStart;
    const int options = optionEnd - nonOptionEnd;
    if (nonOptionStart < 0 || nonOptions <= 0 || options <= 0)
        throw std::logic_error("getopt_long: optind moved inside a permutation");
    const auto count = static_cast<std::size_t>(optionEnd - nonOptionStart);
    if (count > std::numeric_limits<std::size_t>::max() / sizeof(char*))
        throw std::invalid_argument("getopt_long: argument permutation overflow");
    const auto base = reinterpret_cast<std::uintptr_t>(arguments);
    const auto startOffset = static_cast<std::size_t>(nonOptionStart) * sizeof(char*);
    if (startOffset > std::numeric_limits<std::uintptr_t>::max() - base)
        throw std::invalid_argument("getopt_long: argument permutation overflow");
    const std::size_t bytes = count * sizeof(char*);
    char** const slice = const_cast<char**>(arguments) + nonOptionStart;
    std::vector<char*> buffer(count);
    CopyIn(buffer.data(), slice, bytes, "getopt_long: unreadable argument vector");
    CheckedWrite sliceWrite;
    sliceWrite.OpenOrThrow(slice, bytes, "getopt_long: unwritable argument vector");
    std::rotate(buffer.begin(), buffer.begin() + nonOptions, buffer.end());
    sliceWrite.WriteOrThrow(buffer.data(), "getopt_long: unwritable argument vector");
}

int ParseLongOptions(
    int count, char* const* arguments, std::string_view options, const GuestOption* longOptions,
    int* index, const char* dash, bool shortToo, int flags
) {
    char* const current = g_longPlace;
    const std::string currentText = CopyGuestCString(current, "getopt_long: unreadable argument");

    const std::size_t equalPos = currentText.find('=');
    const std::size_t length = equalPos == std::string::npos ? currentText.size() : equalPos;
    char* const hasEqual = equalPos == std::string::npos ? nullptr : (current + equalPos + 1);
    const std::string_view name(currentText.data(), length);

    int match = -1;
    GuestOption matchedOption {};
    bool exactMatch = false;
    bool secondPartialMatch = false;

    const auto longOptionsBase = reinterpret_cast<std::uintptr_t>(longOptions);
    for (int i = 0;; ++i) {
        const auto entryOffset = static_cast<std::size_t>(i) * sizeof(GuestOption);
        if (entryOffset > std::numeric_limits<std::uintptr_t>::max() - longOptionsBase)
            throw std::invalid_argument("getopt_long: long options address overflow");
        GuestOption entry {};
        CopyIn(&entry, longOptions + i, sizeof(entry), "getopt_long: unreadable long options");
        if (!entry.name) break;
        const std::string optionName = CopyGuestCString(entry.name, "getopt_long: unreadable long option name");
        if (optionName.size() < length || std::memcmp(currentText.data(), optionName.data(), length) != 0) continue;
        if (optionName.size() == length) {
            match = i;
            matchedOption = entry;
            exactMatch = true;
            break;
        }
        if (shortToo && length == 1) continue;
        if (match == -1) {
            match = i;
            matchedOption = entry;
        } else if ((flags & FlagLongOnly) || entry.hasArgument != matchedOption.hasArgument ||
                   entry.flag != matchedOption.flag || entry.value != matchedOption.value) {
            secondPartialMatch = true;
        }
    }

    if (!exactMatch && secondPartialMatch) {
        ++optind_nid_postfix;
        if (PrintError(options)) Warn(std::string("option `") + dash + std::string(name) + "' is ambiguous");
        optopt_nid_postfix = 0;
        return BadCharacter;
    }
    if (match == -1) {
        if (shortToo) return -1;
        ++optind_nid_postfix;
        if (PrintError(options)) Warn(std::string("unrecognized option `") + dash + currentText + "'");
        optopt_nid_postfix = 0;
        return BadCharacter;
    }
    if (matchedOption.hasArgument == NoArgument && hasEqual) {
        ++optind_nid_postfix;
        if (PrintError(options)) Warn(std::string("option `") + dash + std::string(name) + "' doesn't allow an argument");
        optopt_nid_postfix = matchedOption.flag ? 0 : matchedOption.value;
        return BadCharacter;
    }

    int nextOptind = optind_nid_postfix + 1;
    char* nextOptarg = optarg_nid_postfix;
    if (matchedOption.hasArgument == RequiredArgument || matchedOption.hasArgument == OptionalArgument) {
        if (hasEqual) {
            nextOptarg = hasEqual;
        } else if (matchedOption.hasArgument == RequiredArgument && nextOptind < count) {
            nextOptarg = ReadArgumentPointer(arguments, nextOptind++, "getopt_long");
        }
    }
    if (matchedOption.hasArgument == RequiredArgument && !nextOptarg) {
        optind_nid_postfix = nextOptind;
        optarg_nid_postfix = nextOptarg;
        if (PrintError(options)) Warn(std::string("option `") + dash + currentText + "' requires an argument");
        optopt_nid_postfix = matchedOption.flag ? 0 : matchedOption.value;
        return BadArgument(options);
    }

    CheckedWrite indexWrite;
    CheckedWrite flagWrite;
    if (index) indexWrite.OpenOrThrow(index, sizeof(*index), "getopt_long: unwritable index output");
    if (matchedOption.flag) {
        flagWrite.OpenOrThrow(matchedOption.flag, sizeof(*matchedOption.flag), "getopt_long: unwritable flag output");
    }

    if (index) indexWrite.WriteOrThrow(&match, "getopt_long: unwritable index output");
    if (matchedOption.flag) {
        const int value = matchedOption.value;
        flagWrite.WriteOrThrow(&value, "getopt_long: unwritable flag output");
        optind_nid_postfix = nextOptind;
        optarg_nid_postfix = nextOptarg;
        return 0;
    }
    optind_nid_postfix = nextOptind;
    optarg_nid_postfix = nextOptarg;
    return matchedOption.value;
}

int ParseNext(
    int count, char* const* arguments, const char* options, const GuestOption* longOptions, int* index, int flags
) {
    if (!options) return -1;
    const std::string optionStorage = CopyGuestCString(options, "getopt_long: unreadable option string");
    std::string_view optionSpec(optionStorage);

    if (optind_nid_postfix == 0) optind_nid_postfix = optreset_nid_postfix = 1;

    if (g_posixlyCorrect == -1 || optreset_nid_postfix)
        g_posixlyCorrect = getenv_nid_postfix("POSIXLY_CORRECT") != nullptr;
    if (!optionSpec.empty() && optionSpec[0] == '-') flags |= FlagAllArguments;
    else if (g_posixlyCorrect || (!optionSpec.empty() && optionSpec[0] == '+')) flags &= ~FlagPermute;
    if (!optionSpec.empty() && (optionSpec[0] == '+' || optionSpec[0] == '-')) optionSpec.remove_prefix(1);

    optarg_nid_postfix = nullptr;
    if (optreset_nid_postfix) g_nonOptionStart = g_nonOptionEnd = -1;

    std::string placeText;
    while (optreset_nid_postfix || ReadGuestChar(g_longPlace, "getopt_long: unreadable argument") == '\0') {
        optreset_nid_postfix = 0;
        if (optind_nid_postfix >= count) {
            g_longPlace = g_emptyMessage;
            if (g_nonOptionEnd != -1) {
                PermuteArguments(g_nonOptionStart, g_nonOptionEnd, optind_nid_postfix, arguments);
                optind_nid_postfix -= g_nonOptionEnd - g_nonOptionStart;
            } else if (g_nonOptionStart != -1) {
                optind_nid_postfix = g_nonOptionStart;
            }
            g_nonOptionStart = g_nonOptionEnd = -1;
            return -1;
        }
        char* const arg = Argument(arguments, optind_nid_postfix, "getopt_long");
        placeText = CopyGuestCString(arg, "getopt_long: unreadable argument");
        g_longPlace = arg;
        if (placeText.empty() || placeText[0] != '-' || placeText.size() == 1) {
            g_longPlace = g_emptyMessage;
            if (flags & FlagAllArguments) {
                optarg_nid_postfix = ReadArgumentPointer(arguments, optind_nid_postfix++, "getopt_long");
                return InOrder;
            }
            if (!(flags & FlagPermute)) return -1;
            if (g_nonOptionStart == -1) {
                g_nonOptionStart = optind_nid_postfix;
            } else if (g_nonOptionEnd != -1) {
                PermuteArguments(g_nonOptionStart, g_nonOptionEnd, optind_nid_postfix, arguments);
                g_nonOptionStart = optind_nid_postfix - (g_nonOptionEnd - g_nonOptionStart);
                g_nonOptionEnd = -1;
            }
            ++optind_nid_postfix;
            continue;
        }
        if (g_nonOptionStart != -1 && g_nonOptionEnd == -1) g_nonOptionEnd = optind_nid_postfix;

        ++g_longPlace;
        placeText.erase(0, 1);
        if (placeText.size() == 1 && placeText[0] == '-') {
            ++optind_nid_postfix;
            g_longPlace = g_emptyMessage;
            if (g_nonOptionEnd != -1) {
                PermuteArguments(g_nonOptionStart, g_nonOptionEnd, optind_nid_postfix, arguments);
                optind_nid_postfix -= g_nonOptionEnd - g_nonOptionStart;
            }
            g_nonOptionStart = g_nonOptionEnd = -1;
            return -1;
        }
        break;
    }

    if (placeText.empty()) placeText = CopyGuestCString(g_longPlace, "getopt_long: unreadable argument");

    if (longOptions && g_longPlace != ReadArgumentPointer(arguments, optind_nid_postfix, "getopt_long") &&
        (placeText[0] == '-' || (flags & FlagLongOnly))) {
        bool shortToo = false;
        const char* dash = "-";
        if (placeText[0] == '-') {
            ++g_longPlace;
            placeText.erase(0, 1);
            dash = "--";
        } else if (placeText[0] != ':' && optionSpec.find(placeText[0]) != std::string_view::npos) {
            shortToo = true;
        }
        const int result = ParseLongOptions(count, arguments, optionSpec, longOptions, index, dash, shortToo, flags);
        if (result != -1) {
            g_longPlace = g_emptyMessage;
            return result;
        }
    }

    const int character = static_cast<signed char>(placeText[0]);
    ++g_longPlace;
    const std::string_view tail(placeText.data() + 1, placeText.size() - 1);
    const std::size_t found = character == ':' ? std::string_view::npos : optionSpec.find(static_cast<char>(character));
    if (character == ':' || (character == '-' && !tail.empty()) || found == std::string_view::npos) {
        if (character == '-' && tail.empty()) return -1;
        if (tail.empty()) ++optind_nid_postfix;
        if (PrintError(optionSpec))
            Warn((g_posixlyCorrect ? "illegal option -- " : "invalid option -- ") + Character(character));
        optopt_nid_postfix = character;
        return BadCharacter;
    }
    if (longOptions && character == 'W' && found + 1 < optionSpec.size() && optionSpec[found + 1] == ';') {
        if (tail.empty()) {
            if (++optind_nid_postfix >= count) {
                g_longPlace = g_emptyMessage;
                if (PrintError(optionSpec)) Warn("option requires an argument -- " + Character(character));
                optopt_nid_postfix = character;
                return BadArgument(optionSpec);
            }
            g_longPlace = Argument(arguments, optind_nid_postfix, "getopt_long");
        }
        const int result = ParseLongOptions(count, arguments, optionSpec, longOptions, index, "-W ", false, flags);
        g_longPlace = g_emptyMessage;
        return result;
    }
    if (found + 1 >= optionSpec.size() || optionSpec[found + 1] != ':') {
        if (tail.empty()) ++optind_nid_postfix;
    } else {
        optarg_nid_postfix = nullptr;
        if (!tail.empty()) {
            optarg_nid_postfix = g_longPlace;
        } else if (found + 2 >= optionSpec.size() || optionSpec[found + 2] != ':') {
            if (++optind_nid_postfix >= count) {
                g_longPlace = g_emptyMessage;
                if (PrintError(optionSpec)) Warn("option requires an argument -- " + Character(character));
                optopt_nid_postfix = character;
                return BadArgument(optionSpec);
            }
            optarg_nid_postfix = ReadArgumentPointer(arguments, optind_nid_postfix, "getopt_long");
        }
        g_longPlace = g_emptyMessage;
        ++optind_nid_postfix;
    }
    return character;
}

int GetoptInternal(
    int count, char* const* arguments, const char* options, const GuestOption* longOptions, int* index, int flags
) {
    const auto savedOptind = optind_nid_postfix;
    const auto savedOptopt = optopt_nid_postfix;
    const auto savedOptreset = optreset_nid_postfix;
    auto* const savedOptarg = optarg_nid_postfix;
    auto* const savedPlace = g_longPlace;
    const auto savedNonOptionStart = g_nonOptionStart;
    const auto savedNonOptionEnd = g_nonOptionEnd;
    const auto savedPosixlyCorrect = g_posixlyCorrect;
    try {
        return ParseNext(count, arguments, options, longOptions, index, flags);
    } catch (...) {
        optind_nid_postfix = savedOptind;
        optopt_nid_postfix = savedOptopt;
        optreset_nid_postfix = savedOptreset;
        optarg_nid_postfix = savedOptarg;
        g_longPlace = savedPlace;
        g_nonOptionStart = savedNonOptionStart;
        g_nonOptionEnd = savedNonOptionEnd;
        g_posixlyCorrect = savedPosixlyCorrect;
        throw;
    }
}

} // namespace

extern "C" {

int APS5_VABI getopt_nid_postfix(int count, char* const* arguments, const char* options) {
    constexpr const char* Function = "getopt";
    if (!options) throw std::invalid_argument("getopt: null option string");
    if (optreset_nid_postfix || optind_nid_postfix >= count || ReadCharacter(g_shortPlace, Function) == '\0') {
        optreset_nid_postfix = 0;
        if (optind_nid_postfix >= count) {
            g_shortPlace = g_emptyMessage;
            return -1;
        }
        g_shortPlace = Argument(arguments, optind_nid_postfix, Function);
        if (ReadCharacter(g_shortPlace++, Function) != '-') {
            g_shortPlace = g_emptyMessage;
            return -1;
        }
        optopt_nid_postfix = static_cast<signed char>(ReadCharacter(g_shortPlace++, Function));
        if (optopt_nid_postfix == '-' && ReadCharacter(g_shortPlace, Function) == '\0') {
            ++optind_nid_postfix;
            g_shortPlace = g_emptyMessage;
            return -1;
        }
        if (optopt_nid_postfix == 0) {
            g_shortPlace = g_emptyMessage;
            if (!FindCharacter(options, '-', Function)) return -1;
            optopt_nid_postfix = '-';
        }
    } else {
        optopt_nid_postfix = static_cast<signed char>(ReadCharacter(g_shortPlace++, Function));
    }

    const char* found = nullptr;
    if (optopt_nid_postfix == ':' || (found = FindCharacter(options, optopt_nid_postfix, Function)) == nullptr) {
        if (ReadCharacter(g_shortPlace, Function) == '\0') ++optind_nid_postfix;
        if (opterr_nid_postfix && ReadCharacter(options, Function) != ':') Warn("illegal option -- " + Character(optopt_nid_postfix));
        return BadCharacter;
    }

    if (ReadCharacter(found + 1, Function) != ':') {
        optarg_nid_postfix = nullptr;
        if (ReadCharacter(g_shortPlace, Function) == '\0') ++optind_nid_postfix;
    } else {
        if (ReadCharacter(g_shortPlace, Function)) {
            optarg_nid_postfix = g_shortPlace;
        } else if (ReadCharacter(found + 2, Function) == ':') {
            optarg_nid_postfix = nullptr;
        } else if (count > ++optind_nid_postfix) {
            optarg_nid_postfix = ReadArgumentPointer(arguments, optind_nid_postfix, Function);
        } else {
            g_shortPlace = g_emptyMessage;
            if (ReadCharacter(options, Function) == ':') return ':';
            if (opterr_nid_postfix) Warn("option requires an argument -- " + Character(optopt_nid_postfix));
            return BadCharacter;
        }
        g_shortPlace = g_emptyMessage;
        ++optind_nid_postfix;
    }
    return optopt_nid_postfix;
}

int APS5_VABI getopt_long_nid_postfix(
    int count, char* const* arguments, const char* options, const GuestOption* longOptions, int* index
) {
    return GetoptInternal(count, arguments, options, longOptions, index, FlagPermute);
}

int APS5_VABI getopt_long_only_nid_postfix(
    int count, char* const* arguments, const char* options, const GuestOption* longOptions, int* index
) {
    return GetoptInternal(count, arguments, options, longOptions, index, FlagPermute | FlagLongOnly);
}

}
