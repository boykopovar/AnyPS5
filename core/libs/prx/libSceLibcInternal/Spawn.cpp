#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libSceLibcInternal/include/Spawn.hpp"
#include "prx/libc/include/ChildProcesses.hpp"
#include "prx/libc/include/FilesystemError.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/HostExecutable.hpp"
#include "prx/libc/include/HostErrno.hpp"
#ifdef _WIN32
#include "prx/libc/include/AppArchive.hpp"
#include "prx/libc/include/WindowsDescriptor.hpp"
#endif
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "prx/libkernel/File/include/RandomDevice.hpp"
#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <fcntl.h>
#include <filesystem>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sched.h>
#include <signal.h>
#include <spawn.h>
#endif
#if defined(__linux__)
#include <unistd.h>
#elif defined(__APPLE__)
#include <crt_externs.h>
#include <mach-o/dyld.h>
#include <unistd.h>
#endif

#if defined(__linux__)
extern char** environ;
#endif

namespace {

constexpr int NoSuchFile = 2;
constexpr int BadDescriptor = 9;
constexpr int OutOfMemory = 12;
constexpr int PermissionDenied = 13;
constexpr int Fault = 14;
constexpr int InvalidArgument = 22;
constexpr int TooManyLinks = 31;
constexpr std::string_view DefaultSearchPath = "/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/sbin:/usr/local/bin";
constexpr std::string_view ApplicationRoot = "/app0/";
constexpr std::string_view MainExecutable = "/app0/eboot.bin";
#ifdef _WIN32
constexpr wchar_t LoadExecParentVariable[] = L"ANYPS5_LOADEXEC_PARENT";
constexpr wchar_t LoadExecSkipVariable[] = L"ANYPS5_LOADEXEC_ARGV_SKIP=";
#else
#if defined(__linux__)
constexpr std::uint32_t SpawnFlagsImplemented = 0x3f;
#else
constexpr std::uint32_t SpawnFlagsImplemented = 0x33;
#endif
#endif
constexpr std::uint32_t SpawnFlagResetIds = 0x01;
constexpr std::uint32_t SpawnFlagSetGroup = 0x02;
constexpr std::uint32_t SpawnFlagSetSchedParam = 0x04;
constexpr std::uint32_t SpawnFlagSetScheduler = 0x08;
constexpr std::uint32_t SpawnFlagSetSigDef = 0x10;
constexpr std::uint32_t SpawnFlagSetSigMask = 0x20;

struct ErrorGuard {
    int* slot = __error_nid_postfix();
    int guest = *slot;
    int host = errno;
    ~ErrorGuard() {
        *slot = guest;
        errno = host;
    }
};

template <typename T>
T LoadSpawnValue(const T* source, const char* function, const char* what) {
    T value{};
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(T))) throw std::invalid_argument(std::string(function) + ": unreadable " + what);
    return value;
}

template <typename T>
void StoreSpawnValue(T* destination, const T& value, const char* function, const char* what) {
    if (!GuestCopyOut_nid_no_patch(destination, &value, sizeof(T))) throw std::invalid_argument(std::string(function) + ": unwritable " + what);
}

PosixSpawnAttributes& Attributes(PosixSpawnAttributes* const* attributes, const char* function) {
    if (attributes == nullptr) throw std::invalid_argument(std::string(function) + ": uninitialized attributes");
    auto* object = LoadSpawnValue(attributes, function, "attributes");
    if (object == nullptr) throw std::invalid_argument(std::string(function) + ": uninitialized attributes");
    return *object;
}

PosixSpawnAttributes& DereferencedAttributes(PosixSpawnAttributes* const* attributes, const char* function) {
    if (attributes == nullptr) GuestFault_nid_no_patch(function);
    return Attributes(attributes, function);
}

PosixSpawnFileActions& FileActions(PosixSpawnFileActions* const* actions, const char* function) {
    if (actions == nullptr) throw std::invalid_argument(std::string(function) + ": uninitialized file actions");
    auto* object = LoadSpawnValue(actions, function, "file actions");
    if (object == nullptr) throw std::invalid_argument(std::string(function) + ": uninitialized file actions");
    return *object;
}

int Append(PosixSpawnFileActions& actions, PosixSpawnFileAction action) {
    try {
        actions.actions.push_back(std::move(action));
    } catch (const std::bad_alloc&) {
        return OutOfMemory;
    }
    return 0;
}

std::string GuestAbsolutePath(std::string path) {
    for (char& character : path) if (character == '\\') character = '/';
    std::string base;
    if (path.empty() || path.front() != '/') {
        std::vector<char> buffer(256);
        while (getcwd_nid_postfix(buffer.data(), buffer.size()) == nullptr) {
            if (*__error_nid_postfix() != ERANGE || buffer.size() >= 65536) return {};
            buffer.resize(buffer.size() * 2);
        }
        base = buffer.data();
        for (char& character : base) if (character == '\\') character = '/';
    }
    std::vector<std::string> components;
    const auto append = [&components](const std::string& text) {
        std::size_t start = 0;
        while (start <= text.size()) {
            const std::size_t separator = text.find('/', start);
            const std::string component = text.substr(start, separator == std::string::npos ? std::string::npos : separator - start);
            if (component.empty() || component == ".") {}
            else if (component == "..") {
                if (!components.empty()) components.pop_back();
            } else components.push_back(component);
            if (separator == std::string::npos) break;
            start = separator + 1;
        }
    };
    append(base);
    append(path);
    std::string absolute = "/";
    for (std::size_t index = 0; index < components.size(); ++index) {
        if (index != 0) absolute.push_back('/');
        absolute += components[index];
    }
    return absolute;
}

int ProgramFound(std::string_view name, bool searchesPath, std::string& found) {
    if (name.empty()) return NoSuchFile;
    const auto inspect = [&found](const std::string& candidate, bool& inaccessible) -> int {
        std::filesystem::path native;
        const int resolved = ResolvePathError_nid_no_patch(candidate.c_str(), native);
        if (resolved != 0) return resolved;
        std::error_code error;
        const auto status = std::filesystem::status(native, error);
        if (error) {
            if (error == std::errc::no_such_file_or_directory || error == std::errc::not_a_directory)
                return NotFoundError_nid_no_patch(native);
            return FilesystemError(error);
        }
        if (status.type() == std::filesystem::file_type::not_found) return NotFoundError_nid_no_patch(native);
        if (!std::filesystem::is_regular_file(status)) {
            inaccessible = true;
            return PermissionDenied;
        }
        found = candidate;
        return 0;
    };
    if (!searchesPath || name.find('/') != std::string_view::npos) {
        bool inaccessible = false;
        return inspect(std::string(name), inaccessible);
    }
    const char* variable = getenv_nid_postfix("PATH");
    std::string_view directories = variable != nullptr ? std::string_view(variable) : DefaultSearchPath;
    bool inaccessible = false;
    while (true) {
        const auto separator = directories.find(':');
        const auto directory = directories.substr(0, separator);
        const std::string candidate = (directory.empty() ? std::string(".") : std::string(directory)) + '/' + std::string(name);
        if (inspect(candidate, inaccessible) == 0) return 0;
        if (separator == std::string_view::npos) return inaccessible ? PermissionDenied : NoSuchFile;
        directories.remove_prefix(separator + 1);
    }
}

std::filesystem::path ConvertedExecutableTarget(const char* function, const std::string& guest) {
    const auto own = HostExecutable::Own("posix_spawn");
    const std::string absolute = GuestAbsolutePath(guest);
    std::string resolved = absolute.empty() ? guest : absolute;
    if (resolved == "/app0") resolved = "/app0/";
    if (!resolved.starts_with(ApplicationRoot))
        NotImplemented_nid_no_patch((std::string(function) + ": executables outside /app0 (" + guest + ")").c_str());
    if (resolved == MainExecutable) return own;
    std::error_code error;
    const auto name = std::filesystem::path(reinterpret_cast<const char8_t*>((HostExecutable::ConvertedName(resolved, [function](const std::string& reason) { NotImplemented_nid_no_patch((std::string(function) + ": " + reason).c_str()); }) + own.extension().string()).c_str()));
    const auto target = own.parent_path() / name;
    if (!std::filesystem::is_regular_file(target, error))
        NotImplemented_nid_no_patch((std::string(function) + ": " + resolved + " without its converted executable; relink with --executable " + std::string(resolved.substr(ApplicationRoot.size()))).c_str());
    return target;
}

#ifndef _WIN32
int HostOpenFlags(std::int32_t sceFlags) {
    if (File::InvalidOpenFlags(sceFlags)) throw std::invalid_argument("posix_spawn_file_actions_addopen: invalid flags");
    int f = 0;
    const int acc = sceFlags & SCE_KERNEL_O_ACCMODE;
    if (acc == SCE_KERNEL_O_RDONLY) f |= O_RDONLY;
    else if (acc == SCE_KERNEL_O_WRONLY) f |= O_WRONLY;
    else if (acc == SCE_KERNEL_O_RDWR) f |= O_RDWR;
    if (sceFlags & SCE_KERNEL_O_APPEND) f |= O_APPEND;
    if (sceFlags & SCE_KERNEL_O_NONBLOCK) f |= O_NONBLOCK;
    if (sceFlags & SCE_KERNEL_O_CREAT) f |= O_CREAT;
    if (sceFlags & SCE_KERNEL_O_TRUNC) f |= O_TRUNC;
    if (sceFlags & SCE_KERNEL_O_EXCL) f |= O_EXCL;
    if (sceFlags & SCE_KERNEL_O_SYNC) f |= O_SYNC;
#ifdef O_DSYNC
    if (sceFlags & SCE_KERNEL_O_DSYNC) f |= O_DSYNC;
#endif
#ifdef O_DIRECTORY
    if (sceFlags & SCE_KERNEL_O_DIRECTORY) f |= O_DIRECTORY;
#endif
#ifdef O_NOFOLLOW
    if (sceFlags & SCE_KERNEL_O_NOFOLLOW) f |= O_NOFOLLOW;
#endif
#if defined(O_SHLOCK) && defined(O_EXLOCK)
    if (sceFlags & SCE_KERNEL_O_SHLOCK) f |= O_SHLOCK;
    if (sceFlags & SCE_KERNEL_O_EXLOCK) f |= O_EXLOCK;
#else
    if ((sceFlags & (SCE_KERNEL_O_SHLOCK | SCE_KERNEL_O_EXLOCK)) != 0)
        NotImplemented_nid_no_patch("posix_spawn: O_SHLOCK and O_EXLOCK file actions on this host");
#endif
    return f;
}
#endif

std::string HexFlag(std::uint32_t value) {
    constexpr char digits[] = "0123456789abcdef";
    std::string text;
    if (value == 0) text.push_back('0');
    while (value > 0) {
        text.insert(text.begin(), digits[value & 0xfu]);
        value >>= 4;
    }
    return "0x" + text;
}

std::uint32_t SpawnAttributeFlags(PosixSpawnAttributes* const* attributes) {
    return attributes != nullptr && *attributes != nullptr ? static_cast<std::uint32_t>(static_cast<std::uint16_t>((*attributes)->flags)) : 0;
}

#ifdef _WIN32
struct ChildStreams {
    HANDLE handles[3] = {INVALID_HANDLE_VALUE, INVALID_HANDLE_VALUE, INVALID_HANDLE_VALUE};
    bool modified[3] = {};

    ChildStreams() = default;
    ChildStreams(const ChildStreams&) = delete;
    ChildStreams& operator=(const ChildStreams&) = delete;
    ~ChildStreams() {
        for (HANDLE handle : handles)
            if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
    }
};

HANDLE DuplicateInheritable(HANDLE source) {
    HANDLE handle = nullptr;
    if (!DuplicateHandle(GetCurrentProcess(), source, GetCurrentProcess(), &handle, 0, TRUE, DUPLICATE_SAME_ACCESS))
        throw std::system_error(GetLastError(), std::system_category(), "posix_spawn: duplicating a descriptor");
    return handle;
}

void ReplaceChildStream(ChildStreams& streams, int descriptor, HANDLE source) {
    HANDLE previous = streams.handles[descriptor];
    streams.handles[descriptor] = source == INVALID_HANDLE_VALUE ? INVALID_HANDLE_VALUE : DuplicateInheritable(source);
    streams.modified[descriptor] = true;
    if (previous != INVALID_HANDLE_VALUE) CloseHandle(previous);
}

int ApplyChildRedirection(ChildStreams& streams, const PosixSpawnFileAction& action) {
    switch (action.kind) {
    case PosixSpawnFileActionKind::Close:
        if (action.descriptor >= 0 && action.descriptor < 3) ReplaceChildStream(streams, action.descriptor, INVALID_HANDLE_VALUE);
        return 0;
    case PosixSpawnFileActionKind::Duplicate:
        if (action.descriptor < 0 || action.newDescriptor < 0) return BadDescriptor;
        if (action.newDescriptor > 2)
            NotImplemented_nid_no_patch(("posix_spawn: a child descriptor " + std::to_string(action.newDescriptor) + " beyond the standard streams").c_str());
        {
            const HANDLE source = action.descriptor < 3 && streams.modified[action.descriptor]
                ? streams.handles[action.descriptor] : WindowsDescriptorHandle_nid_no_patch(action.descriptor);
            if (source == INVALID_HANDLE_VALUE) return BadDescriptor;
            ReplaceChildStream(streams, action.newDescriptor, source);
        }
        return 0;
    case PosixSpawnFileActionKind::Open: {
        if (action.descriptor < 0) return BadDescriptor;
        if (action.descriptor > 2)
            NotImplemented_nid_no_patch(("posix_spawn: a child descriptor " + std::to_string(action.descriptor) + " beyond the standard streams").c_str());
        ErrorGuard guard;
        const int fd = open_nid_postfix(action.path.c_str(), action.openFlags, action.mode);
        if (fd < 0) return *guard.slot;
        const auto closeOpened = [&] { close_nid_postfix(fd); };
        if (AppArchiveDescriptor_nid_no_patch(fd, nullptr, nullptr)) {
            closeOpened();
            NotImplemented_nid_no_patch(("posix_spawn: opening " + action.path + " from app0.zar").c_str());
        }
        const HANDLE source = WindowsDescriptorHandle_nid_no_patch(fd);
        if (source == INVALID_HANDLE_VALUE) {
            closeOpened();
            NotImplemented_nid_no_patch(("posix_spawn: redirecting virtual descriptor for " + action.path).c_str());
        }
        try {
            ReplaceChildStream(streams, action.descriptor, source);
        } catch (...) {
            closeOpened();
            throw;
        }
        closeOpened();
        return 0;
    }
    }
    return 0;
}

std::vector<wchar_t> ChildEnvironment(char* const* environment) {
    std::vector<std::wstring> entries;
    const auto missesMarkers = [](const std::wstring& entry) {
        return entry.compare(0, std::size(LoadExecParentVariable) - 1, LoadExecParentVariable) != 0 &&
            entry.compare(0, std::size(LoadExecSkipVariable) - 1, LoadExecSkipVariable) != 0;
    };
    if (environment != nullptr)
        for (std::size_t index = 0; environment[index] != nullptr; ++index) {
            const std::wstring entry = HostExecutable::Wide(environment[index], "posix_spawn");
            if (missesMarkers(entry))
                entries.push_back(entry);
        }
    else {
        const LPWCH block = GetEnvironmentStringsW();
        for (const wchar_t* text = block; *text != L'\0'; ) {
            std::size_t length = 0;
            while (text[length] != L'\0') ++length;
            if (length > 0) {
                const std::wstring entry(text, length);
                if (missesMarkers(entry))
                    entries.push_back(entry);
            }
            text += length + 1;
        }
        FreeEnvironmentStringsW(block);
    }
    entries.push_back(std::wstring(LoadExecSkipVariable) + L"1");
    std::sort(entries.begin(), entries.end(), [](const auto& left, const auto& right) { return _wcsicmp(left.c_str(), right.c_str()) < 0; });
    std::vector<wchar_t> block;
    for (const auto& entry : entries) {
        block.insert(block.end(), entry.begin(), entry.end());
        block.push_back(0);
    }
    block.push_back(0);
    return block;
}

int SpawnChild(const char* function, const std::string& guest, PosixSpawnFileActions* const* actions,
    PosixSpawnAttributes* const* attributes, std::int32_t* processId, char* const* arguments, char* const* environment) {
    const auto target = ConvertedExecutableTarget(function, guest);
    if (const std::uint32_t attributes_flags = SpawnAttributeFlags(attributes); attributes_flags != 0) {
        if ((attributes_flags & ~(SpawnFlagSetSigDef | SpawnFlagSetSigMask)) != 0)
            NotImplemented_nid_no_patch(("posix_spawn: the attribute flags " + HexFlag(attributes_flags) + " on this host").c_str());
        if ((attributes_flags & SpawnFlagSetSigMask) != 0) {
            const auto& mask = (*attributes)->signalMask;
            if ((mask.bits[0] | mask.bits[1] | mask.bits[2] | mask.bits[3]) != 0)
                NotImplemented_nid_no_patch("posix_spawn: a non-empty POSIX_SPAWN_SETSIGMASK signal mask on this host");
        }
    }
    ChildStreams streams;
    const DWORD identifiers[] = {STD_INPUT_HANDLE, STD_OUTPUT_HANDLE, STD_ERROR_HANDLE};
    for (std::size_t index = 0; index < 3; ++index) {
        const HANDLE source = GetStdHandle(identifiers[index]);
        if (source == nullptr || source == INVALID_HANDLE_VALUE) continue;
        streams.handles[index] = DuplicateInheritable(source);
    }
    if (actions != nullptr) {
        for (const auto& action : (*actions)->actions) {
            const int error = ApplyChildRedirection(streams, action);
            if (error != 0) return error;
        }
    }
    std::wstring command = L"\"" + target.wstring() + L"\"";
    for (std::size_t index = 0; arguments[index] != nullptr; ++index)
        command += L" " + HostExecutable::QuotedArgument(HostExecutable::Wide(arguments[index], "posix_spawn"));
    if (command.size() >= 32767) throw std::runtime_error("posix_spawn: command line is too long");
    auto environmentBlock = ChildEnvironment(environment);
    const auto directory = HostExecutable::LaunchDirectory("posix_spawn");
    PROCESS_INFORMATION process{};
    const BOOL created = [&] {
        if (streams.handles[0] == INVALID_HANDLE_VALUE && streams.handles[1] == INVALID_HANDLE_VALUE && streams.handles[2] == INVALID_HANDLE_VALUE) {
            STARTUPINFOW closed{};
            closed.cb = sizeof(closed);
            closed.dwFlags = STARTF_USESTDHANDLES;
            closed.hStdInput = INVALID_HANDLE_VALUE;
            closed.hStdOutput = INVALID_HANDLE_VALUE;
            closed.hStdError = INVALID_HANDLE_VALUE;
            return CreateProcessW(const_cast<wchar_t*>(target.c_str()), command.data(), nullptr, nullptr, FALSE,
                environmentBlock.empty() ? 0u : CREATE_UNICODE_ENVIRONMENT, environmentBlock.empty() ? nullptr : environmentBlock.data(),
                directory.c_str(), &closed, &process);
        }
        STARTUPINFOEXW startup{};
        startup.StartupInfo.cb = sizeof(startup);
        startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        startup.StartupInfo.hStdInput = streams.handles[0];
        startup.StartupInfo.hStdOutput = streams.handles[1];
        startup.StartupInfo.hStdError = streams.handles[2];
        std::vector<HANDLE> inherited;
        for (HANDLE handle : streams.handles)
            if (handle != INVALID_HANDLE_VALUE) inherited.push_back(handle);
        SIZE_T bytes = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
        std::vector<std::max_align_t> storage((bytes + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
        auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        if (!InitializeProcThreadAttributeList(list, 1, 0, &bytes) ||
            !UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited.data(), inherited.size() * sizeof(HANDLE), nullptr, nullptr))
            throw std::system_error(GetLastError(), std::system_category(), "posix_spawn: selecting inherited handles");
        const std::unique_ptr<_PROC_THREAD_ATTRIBUTE_LIST, void (*)(_PROC_THREAD_ATTRIBUTE_LIST*)> cleanup(list, DeleteProcThreadAttributeList);
        return CreateProcessW(const_cast<wchar_t*>(target.c_str()), command.data(), nullptr, nullptr, TRUE,
            EXTENDED_STARTUPINFO_PRESENT | (environmentBlock.empty() ? 0u : CREATE_UNICODE_ENVIRONMENT),
            environmentBlock.empty() ? nullptr : environmentBlock.data(), directory.c_str(), &startup.StartupInfo, &process);
    }();
    if (!created) {
        const DWORD error = GetLastError();
        throw std::system_error(error, std::system_category(), "posix_spawn: creating the converted executable");
    }
    CloseHandle(process.hThread);
    RegisterChildProcess_nid_no_patch(process.dwProcessId, static_cast<std::int64_t>(reinterpret_cast<std::uintptr_t>(process.hProcess)));
    if (processId != nullptr) *processId = static_cast<std::int32_t>(process.dwProcessId);
    return 0;
}
#else
int HostSpawnError(int error) {
    return error == 0 ? 0 : GuestErrnoFromHost_nid_no_patch(error);
}

sigset_t GuestSetToHost(const GuestSignalSet& guestSet) {
    sigset_t hostSet;
    sigemptyset(&hostSet);
    constexpr int standardSignals[] = {
        0,
        SIGHUP,
        SIGINT,
        SIGQUIT,
        SIGILL,
        SIGTRAP,
        SIGABRT,
#ifdef SIGEMT
        SIGEMT,
#else
        0,
#endif
        SIGFPE,
        SIGKILL,
        SIGBUS,
        SIGSEGV,
        SIGSYS,
        SIGPIPE,
        SIGALRM,
        SIGTERM,
        SIGURG,
        SIGSTOP,
        SIGTSTP,
        SIGCONT,
        SIGCHLD,
        SIGTTIN,
        SIGTTOU,
        SIGIO,
        SIGXCPU,
        SIGXFSZ,
        SIGVTALRM,
        SIGPROF,
        SIGWINCH,
#ifdef SIGINFO
        SIGINFO,
#else
        0,
#endif
        SIGUSR1,
        SIGUSR2
    };
    for (int guest = 1; guest <= 31; ++guest) {
        const int host = standardSignals[guest];
        if (host != 0 && (guestSet.bits[0] & (1u << (guest - 1))) != 0)
            sigaddset(&hostSet, host);
    }
#if defined(SIGRTMIN) && defined(SIGRTMAX)
    for (int guest = 65; guest <= 126; ++guest) {
        if ((guestSet.bits[static_cast<std::size_t>(guest - 1) / 32] & (1u << ((guest - 1) % 32))) == 0) continue;
        const int host = SIGRTMIN + (guest - 65);
        if (host <= SIGRTMAX) sigaddset(&hostSet, host);
    }
#endif
    return hostSet;
}

int SpawnChild(const char* function, const std::string& guest, PosixSpawnFileActions* const* actions,
    PosixSpawnAttributes* const* attributes, std::int32_t* processId, char* const* arguments, char* const* environment) {
    const auto target = ConvertedExecutableTarget(function, guest);
    posix_spawnattr_t hostAttributes;
    posix_spawnattr_t* usedAttributes = nullptr;
    const std::uint32_t flags = SpawnAttributeFlags(attributes);
    if ((flags & ~SpawnFlagsImplemented) != 0)
        NotImplemented_nid_no_patch(("posix_spawn: the attribute flags " + HexFlag(flags)).c_str());
    if (flags != 0) {
        if (const int error = HostSpawnError(posix_spawnattr_init(&hostAttributes))) return error;
        usedAttributes = &hostAttributes;
        short hostFlags = 0;
        if ((flags & SpawnFlagResetIds) != 0) hostFlags |= POSIX_SPAWN_RESETIDS;
        if ((flags & SpawnFlagSetGroup) != 0) {
            hostFlags |= POSIX_SPAWN_SETPGROUP;
            posix_spawnattr_setpgroup(usedAttributes, (*attributes)->processGroup);
        }
#if defined(__linux__)
        if ((flags & (SpawnFlagSetSchedParam | SpawnFlagSetScheduler)) != 0) {
            struct sched_param hostParameter{};
            hostParameter.sched_priority = (*attributes)->schedulingPriority;
            posix_spawnattr_setschedparam(usedAttributes, &hostParameter);
            if ((flags & SpawnFlagSetSchedParam) != 0) hostFlags |= POSIX_SPAWN_SETSCHEDPARAM;
            if ((flags & SpawnFlagSetScheduler) != 0) {
                const int policyError = HostSpawnError(posix_spawnattr_setschedpolicy(usedAttributes, (*attributes)->schedulingPolicy));
                if (policyError != 0) {
                    posix_spawnattr_destroy(usedAttributes);
                    return policyError;
                }
                hostFlags |= POSIX_SPAWN_SETSCHEDULER;
            }
        }
#endif
        if ((flags & SpawnFlagSetSigDef) != 0) {
            hostFlags |= POSIX_SPAWN_SETSIGDEF;
            const sigset_t hostDefault = GuestSetToHost((*attributes)->signalDefault);
            posix_spawnattr_setsigdefault(usedAttributes, &hostDefault);
        }
        if ((flags & SpawnFlagSetSigMask) != 0) {
            hostFlags |= POSIX_SPAWN_SETSIGMASK;
            const sigset_t hostMask = GuestSetToHost((*attributes)->signalMask);
            posix_spawnattr_setsigmask(usedAttributes, &hostMask);
        }
        posix_spawnattr_setflags(usedAttributes, hostFlags);
    }
    posix_spawn_file_actions_t hostActions;
    posix_spawn_file_actions_t* usedActions = nullptr;
    if (actions != nullptr && !(*actions)->actions.empty()) {
        if (const int error = HostSpawnError(posix_spawn_file_actions_init(&hostActions))) {
            if (usedAttributes != nullptr) posix_spawnattr_destroy(usedAttributes);
            return error;
        }
        usedActions = &hostActions;
    }
    int result = 0;
    if (actions != nullptr && usedActions != nullptr)
        for (const auto& action : (*actions)->actions) {
            switch (action.kind) {
            case PosixSpawnFileActionKind::Close:
                result = HostSpawnError(posix_spawn_file_actions_addclose(usedActions, action.descriptor));
                break;
            case PosixSpawnFileActionKind::Duplicate:
                result = HostSpawnError(posix_spawn_file_actions_adddup2(usedActions, action.descriptor, action.newDescriptor));
                break;
            case PosixSpawnFileActionKind::Open: {
                int hostFlags = 0;
                try {
                    hostFlags = HostOpenFlags(action.openFlags);
                } catch (const std::invalid_argument&) {
                    result = InvalidArgument;
                    break;
                }
                if (action.path.empty()) {
                    result = NoSuchFile;
                    break;
                }
                std::filesystem::path native;
                if (File::IsDevicePath(action.path)) {
                    native = File::IsRandomDevicePath(action.path) ? "/dev/urandom" : "/dev/null";
                } else if (const int error = ResolvePathError_nid_no_patch(action.path.c_str(), native)) {
                    result = error;
                    break;
                }
                if ((action.openFlags & SCE_KERNEL_O_NOFOLLOW) != 0 &&
                    (action.openFlags & (SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL)) != (SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL)) {
                    std::error_code linkError;
                    if (std::filesystem::is_symlink(native, linkError)) {
                        result = TooManyLinks;
                        break;
                    }
                }
                result = HostSpawnError(posix_spawn_file_actions_addopen(usedActions, action.descriptor, native.c_str(), hostFlags, action.mode));
                break;
            }
            }
            if (result != 0) break;
        }
    if (result == 0) {
        char* const* hostEnvironment = environment;
#if defined(__linux__)
        if (hostEnvironment == nullptr) hostEnvironment = environ;
#elif defined(__APPLE__)
        if (hostEnvironment == nullptr) hostEnvironment = *_NSGetEnviron();
#endif
        pid_t childPid = -1;
        result = HostSpawnError(posix_spawn(&childPid, target.c_str(), usedActions, usedAttributes, arguments, hostEnvironment));
        if (result == 0 && processId != nullptr) *processId = static_cast<std::int32_t>(childPid);
    }
    if (usedActions != nullptr) posix_spawn_file_actions_destroy(usedActions);
    if (usedAttributes != nullptr) posix_spawnattr_destroy(usedAttributes);
    return result;
}
#endif

}

extern "C" {

int APS5_VABI posix_spawnattr_init_nid_postfix(PosixSpawnAttributes** attributes) {
    if (attributes == nullptr) throw std::invalid_argument("posix_spawnattr_init: null attributes");
    auto* created = new (std::nothrow) PosixSpawnAttributes{};
    if (created == nullptr) return OutOfMemory;
    if (!GuestCopyOut_nid_no_patch(attributes, &created, sizeof(created))) {
        delete created;
        throw std::invalid_argument("posix_spawnattr_init: unwritable attributes");
    }
    return 0;
}

int APS5_VABI posix_spawnattr_destroy_nid_postfix(PosixSpawnAttributes** attributes) {
    if (attributes == nullptr) throw std::invalid_argument("posix_spawnattr_destroy: null attributes");
    delete LoadSpawnValue(attributes, "posix_spawnattr_destroy", "attributes");
    return 0;
}

int APS5_VABI posix_spawnattr_setflags_nid_postfix(PosixSpawnAttributes** attributes, std::int16_t flags) {
    Attributes(attributes, "posix_spawnattr_setflags").flags = flags;
    return 0;
}

int APS5_VABI posix_spawnattr_setsigdefault_nid_postfix(PosixSpawnAttributes** attributes, const GuestSignalSet* signalDefault) {
    auto& target = Attributes(attributes, "posix_spawnattr_setsigdefault");
    if (signalDefault == nullptr) throw std::invalid_argument("posix_spawnattr_setsigdefault: null signal set");
    target.signalDefault = LoadSpawnValue(signalDefault, "posix_spawnattr_setsigdefault", "signal set");
    return 0;
}

int APS5_VABI posix_spawnattr_getflags_nid_postfix(PosixSpawnAttributes* const* attributes, std::int16_t* flags) {
    const auto& source = DereferencedAttributes(attributes, "posix_spawnattr_getflags");
    if (flags == nullptr) GuestFault_nid_no_patch("posix_spawnattr_getflags");
    StoreSpawnValue(flags, source.flags, "posix_spawnattr_getflags", "flags");
    return 0;
}

int APS5_VABI posix_spawnattr_getpgroup_nid_postfix(PosixSpawnAttributes* const* attributes, std::int32_t* processGroup) {
    const auto& source = DereferencedAttributes(attributes, "posix_spawnattr_getpgroup");
    if (processGroup == nullptr) GuestFault_nid_no_patch("posix_spawnattr_getpgroup");
    StoreSpawnValue(processGroup, source.processGroup, "posix_spawnattr_getpgroup", "process group");
    return 0;
}

int APS5_VABI posix_spawnattr_getschedparam_nid_postfix(PosixSpawnAttributes* const* attributes, std::int32_t* schedulingParameter) {
    const auto& source = DereferencedAttributes(attributes, "posix_spawnattr_getschedparam");
    if (schedulingParameter == nullptr) GuestFault_nid_no_patch("posix_spawnattr_getschedparam");
    StoreSpawnValue(schedulingParameter, source.schedulingPriority, "posix_spawnattr_getschedparam", "scheduling parameter");
    return 0;
}

int APS5_VABI posix_spawnattr_getschedpolicy_nid_postfix(PosixSpawnAttributes* const* attributes, std::int32_t* schedulingPolicy) {
    const auto& source = DereferencedAttributes(attributes, "posix_spawnattr_getschedpolicy");
    if (schedulingPolicy == nullptr) GuestFault_nid_no_patch("posix_spawnattr_getschedpolicy");
    StoreSpawnValue(schedulingPolicy, source.schedulingPolicy, "posix_spawnattr_getschedpolicy", "scheduling policy");
    return 0;
}

int APS5_VABI posix_spawnattr_getsigdefault_nid_postfix(PosixSpawnAttributes* const* attributes, GuestSignalSet* signalDefault) {
    const auto& source = DereferencedAttributes(attributes, "posix_spawnattr_getsigdefault");
    if (signalDefault == nullptr) GuestFault_nid_no_patch("posix_spawnattr_getsigdefault");
    StoreSpawnValue(signalDefault, source.signalDefault, "posix_spawnattr_getsigdefault", "signal set");
    return 0;
}

int APS5_VABI posix_spawnattr_getsigmask_nid_postfix(PosixSpawnAttributes* const* attributes, GuestSignalSet* signalMask) {
    const auto& source = DereferencedAttributes(attributes, "posix_spawnattr_getsigmask");
    if (signalMask == nullptr) GuestFault_nid_no_patch("posix_spawnattr_getsigmask");
    StoreSpawnValue(signalMask, source.signalMask, "posix_spawnattr_getsigmask", "signal set");
    return 0;
}

int APS5_VABI posix_spawnattr_setpgroup_nid_postfix(PosixSpawnAttributes** attributes, std::int32_t processGroup) {
    DereferencedAttributes(attributes, "posix_spawnattr_setpgroup").processGroup = processGroup;
    return 0;
}

int APS5_VABI posix_spawnattr_setschedparam_nid_postfix(PosixSpawnAttributes** attributes, const std::int32_t* schedulingParameter) {
    auto& target = DereferencedAttributes(attributes, "posix_spawnattr_setschedparam");
    if (schedulingParameter == nullptr) GuestFault_nid_no_patch("posix_spawnattr_setschedparam");
    target.schedulingPriority = LoadSpawnValue(schedulingParameter, "posix_spawnattr_setschedparam", "scheduling parameter");
    return 0;
}

int APS5_VABI posix_spawnattr_setschedpolicy_nid_postfix(PosixSpawnAttributes** attributes, std::int32_t schedulingPolicy) {
    DereferencedAttributes(attributes, "posix_spawnattr_setschedpolicy").schedulingPolicy = schedulingPolicy;
    return 0;
}

int APS5_VABI posix_spawnattr_setsigmask_nid_postfix(PosixSpawnAttributes** attributes, const GuestSignalSet* signalMask) {
    auto& target = DereferencedAttributes(attributes, "posix_spawnattr_setsigmask");
    if (signalMask == nullptr) GuestFault_nid_no_patch("posix_spawnattr_setsigmask");
    target.signalMask = LoadSpawnValue(signalMask, "posix_spawnattr_setsigmask", "signal set");
    return 0;
}

int APS5_VABI posix_spawn_file_actions_init_nid_postfix(PosixSpawnFileActions** actions) {
    if (actions == nullptr) throw std::invalid_argument("posix_spawn_file_actions_init: null file actions");
    auto* created = new (std::nothrow) PosixSpawnFileActions{};
    if (created == nullptr) return -1;
    if (!GuestCopyOut_nid_no_patch(actions, &created, sizeof(created))) {
        delete created;
        throw std::invalid_argument("posix_spawn_file_actions_init: unwritable file actions");
    }
    return 0;
}

int APS5_VABI posix_spawn_file_actions_destroy_nid_postfix(PosixSpawnFileActions** actions) {
    delete &FileActions(actions, "posix_spawn_file_actions_destroy");
    return 0;
}

int APS5_VABI posix_spawn_file_actions_addopen_nid_postfix(PosixSpawnFileActions** actions, int descriptor, const char* path, int openFlags, std::uint16_t mode) {
    if (descriptor < 0) return BadDescriptor;
    if (path == nullptr) throw std::invalid_argument("posix_spawn_file_actions_addopen: null path");
    auto& target = FileActions(actions, "posix_spawn_file_actions_addopen");
    try {
        return Append(target, {PosixSpawnFileActionKind::Open, descriptor, path, openFlags, mode, 0});
    } catch (const std::bad_alloc&) {
        return OutOfMemory;
    }
}

int APS5_VABI posix_spawn_file_actions_adddup2_nid_postfix(PosixSpawnFileActions** actions, int descriptor, int newDescriptor) {
    if (descriptor < 0 || newDescriptor < 0) return BadDescriptor;
    return Append(FileActions(actions, "posix_spawn_file_actions_adddup2"), {PosixSpawnFileActionKind::Duplicate, descriptor, {}, 0, 0, newDescriptor});
}

int APS5_VABI posix_spawn_file_actions_addclose_nid_postfix(PosixSpawnFileActions** actions, int descriptor) {
    if (descriptor < 0) return BadDescriptor;
    return Append(FileActions(actions, "posix_spawn_file_actions_addclose"), {PosixSpawnFileActionKind::Close, descriptor, {}, 0, 0, 0});
}

int SpawnProgram(const char* function, const char* file, bool searchesPath, PosixSpawnFileActions* const* actions,
    PosixSpawnAttributes* const* attributes, std::int32_t* processId, char* const* arguments, char* const* environment) {
    ErrorGuard guard;
    if (file == nullptr) throw std::invalid_argument(std::string(function) + ": null path");
    if (actions != nullptr) FileActions(actions, function);
    if (attributes != nullptr) Attributes(attributes, function);
    std::string found;
    if (const int searchError = ProgramFound(file, searchesPath, found); searchError != 0) return searchError;
    if (arguments == nullptr) return Fault;
    std::int32_t ignoredProcessId = 0;
    return SpawnChild(function, found, actions, attributes, processId != nullptr ? processId : &ignoredProcessId, arguments, environment);
}

int APS5_VABI posix_spawn_nid_postfix(std::int32_t* processId, const char* path, PosixSpawnFileActions* const* actions, PosixSpawnAttributes* const* attributes, char* const* arguments, char* const* environment) {
    return SpawnProgram("posix_spawn", path, false, actions, attributes, processId, arguments, environment);
}

int APS5_VABI posix_spawnp_nid_postfix(std::int32_t* processId, const char* file, PosixSpawnFileActions* const* actions, PosixSpawnAttributes* const* attributes, char* const* arguments, char* const* environment) {
    return SpawnProgram("posix_spawnp", file, true, actions, attributes, processId, arguments, environment);
}

}
