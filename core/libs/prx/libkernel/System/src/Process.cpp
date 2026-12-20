#include "prx/libc/include/GuestGs.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/System/include/ProcessWait.hpp"
#include "prx/libc/include/Api.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#include <shellapi.h>
#include <tlhelp32.h>
#else
#include <sched.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/uio.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <mach/mach_vm.h>
#endif
#endif
#if defined(__linux__) && defined(__x86_64__)
#include <asm/prctl.h>
#include <sys/syscall.h>
#endif

#ifdef _WIN32
#include "prx/libc/include/ChildProcesses.hpp"
#else
#include <sys/wait.h>
#endif
#include "SceTypes.hpp"
#include "prx/libc/include/FilesystemError.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/WindowsVerbatimPath.hpp"
#include "prx/libc/include/HostExecutable.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/HostEntropy.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "prx/libkernel/AppMetadata/include/AppMetadata.hpp"
#include "prx/libkernel/DirectMemory/DirectMemory.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include <algorithm>
#include <array>
#include <cstdarg>
#include <vector>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>
#ifndef _WIN32
#include <sys/resource.h>
#endif
#ifdef __APPLE__
#include <crt_externs.h>
#include <mach/mach.h>
#endif

extern char** environ;
namespace {

constexpr int sceInvalidArgument = static_cast<int>(0x80020016u);
constexpr int errnoOperationNotPermitted = 1;
constexpr int errnoNoSuchProcess = 3;
constexpr int errnoNoChild = 10;
constexpr int errnoBadAddress = 14;
constexpr int errnoInvalidArgument = 22;
constexpr int errnoTooBig = 7;
constexpr int errnoNoExec = 8;
constexpr int errnoNoEnt = 2;
constexpr int errnoAccess = 13;
constexpr int errnoBadFile = 9;
constexpr int errnoNotDir = 20;
constexpr int freebsdGroupsMax = 1023;
std::mutex supplementaryGroupsMutex;
std::vector<std::uint32_t> supplementaryGroups{0};
constexpr int cpumodeForGameMode0 = 1;
constexpr int cpumodeForGameMode1 = 5;
std::atomic<int> gameCpumode{1};
std::mutex processPropertiesMutex;
std::map<std::array<char, 32>, std::array<std::int64_t, 4>> processProperties;
constexpr unsigned freebsdWaitOptions = 0x8000003Fu;
constexpr std::size_t ExecArgumentBytesLimit = 262144;
constexpr std::string_view ExecDefaultSearchPath = "/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/sbin:/usr/local/bin";
constexpr std::string_view ExecApplicationRoot = "/app0/";
constexpr std::string_view ExecMainExecutable = "/app0/eboot.bin";

bool StoreGuestId(std::uint32_t* output) {
    if (output == nullptr) return true;
    const auto address = reinterpret_cast<std::uintptr_t>(output);
    if (address > std::numeric_limits<std::uintptr_t>::max() - sizeof(*output)) return false;
    const auto end = address + sizeof(*output);
    for (auto cursor = address; cursor < end;) {
        VirtualQueryInfo info{};
        if (sceKernelVirtualQuery(reinterpret_cast<const void*>(cursor), 0, &info, sizeof(info)) != 0 ||
            info.end <= cursor || (info.protection & 2) == 0)
            return false;
        cursor = std::min(end, info.end);
    }
    const GuestArena::HostWrite guard(output, sizeof(*output));
    if (!guard.Open()) return false;
    constexpr std::uint32_t zero = 0;
#ifdef _WIN32
    SIZE_T written = 0;
    return WriteProcessMemory(GetCurrentProcess(), output, &zero, sizeof(zero), &written) != 0 && written == sizeof(zero);
#elif defined(__linux__)
    iovec local{const_cast<std::uint32_t*>(&zero), sizeof(zero)};
    iovec remote{output, sizeof(zero)};
    const int saved = errno;
    const auto copied = ::process_vm_writev(::getpid(), &local, 1, &remote, 1, 0);
    if (copied < 0 && errno == EFAULT) errno = saved;
    return copied == static_cast<ssize_t>(sizeof(zero));
#elif defined(__APPLE__)
    return ::mach_vm_write(::mach_task_self(), reinterpret_cast<mach_vm_address_t>(output),
        reinterpret_cast<vm_offset_t>(const_cast<std::uint32_t*>(&zero)), sizeof(zero)) == KERN_SUCCESS;
#else
    *output = zero;
    return true;
#endif
}

bool GuestRange(const void* pointer, std::size_t bytes) {
    const auto start = reinterpret_cast<std::uintptr_t>(pointer);
    return start != 0 && bytes <= std::numeric_limits<std::uintptr_t>::max() - start;
}

bool ReadGuest(void* destination, const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!GuestRange(source, bytes)) return false;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
#ifdef _WIN32
    SIZE_T copied = 0;
    return ReadProcessMemory(GetCurrentProcess(), source, destination, bytes, &copied) != 0 && copied == bytes;
#elif defined(__linux__)
    iovec local{destination, bytes};
    iovec remote{const_cast<void*>(source), bytes};
    const int saved = errno;
    const auto copied = ::process_vm_readv(::getpid(), &local, 1, &remote, 1, 0);
    if (copied < 0 && errno != EFAULT) throw std::runtime_error("credentials: process_vm_readv failed with errno " + std::to_string(errno));
    errno = saved;
    return copied >= 0 && static_cast<std::size_t>(copied) == bytes;
#elif defined(__APPLE__)
    mach_vm_size_t copied = 0;
    return ::mach_vm_read_overwrite(::mach_task_self(), reinterpret_cast<mach_vm_address_t>(source), bytes,
        reinterpret_cast<mach_vm_address_t>(destination), &copied) == KERN_SUCCESS && copied == bytes;
#else
    throw std::runtime_error("credentials: checked guest reads are not implemented on this host");
#endif
}

bool WriteGuest(void* destination, const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!GuestRange(destination, bytes)) return false;
    const GuestArena::HostWrite guard(destination, bytes);
    if (!guard.Open()) return false;
#ifdef _WIN32
    SIZE_T copied = 0;
    return WriteProcessMemory(GetCurrentProcess(), destination, source, bytes, &copied) != 0 && copied == bytes;
#elif defined(__linux__)
    iovec local{const_cast<void*>(source), bytes};
    iovec remote{destination, bytes};
    const int saved = errno;
    const auto copied = ::process_vm_writev(::getpid(), &local, 1, &remote, 1, 0);
    if (copied < 0 && errno != EFAULT) throw std::runtime_error("credentials: process_vm_writev failed with errno " + std::to_string(errno));
    errno = saved;
    return copied >= 0 && static_cast<std::size_t>(copied) == bytes;
#elif defined(__APPLE__)
    return ::mach_vm_write(::mach_task_self(), reinterpret_cast<mach_vm_address_t>(destination),
        reinterpret_cast<vm_offset_t>(source), static_cast<mach_msg_type_number_t>(bytes)) == KERN_SUCCESS;
#else
    throw std::runtime_error("credentials: checked guest writes are not implemented on this host");
#endif
}

std::atomic<std::uint32_t> gpoBits{0};
constexpr std::array<std::uint8_t, 16> openPsId{'A', 'n', 'y', 'P', 'S', '5', 'O', 'p', 'e', 'n', 'P', 's', 'I', 'd', 0, 1};

#ifdef _WIN32
std::string toUtf8(const wchar_t* value) {
    const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 0)
        throw std::system_error(GetLastError(), std::system_category(), "Converting a process argument to UTF-8");
    std::string text(static_cast<std::size_t>(size), '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value, -1, text.data(), size, nullptr, nullptr) != size)
        throw std::system_error(GetLastError(), std::system_category(), "Converting a process argument to UTF-8");
    text.pop_back();
    return text;
}
#endif

class ProcessArguments {
public:
    ProcessArguments() {
#ifdef _WIN32
        int count = 0;
        const std::unique_ptr<LPWSTR, void (*)(LPWSTR*)> values(CommandLineToArgvW(GetCommandLineW(), &count),
            [](LPWSTR* parsed) { LocalFree(parsed); });
        if (!values)
            throw std::system_error(GetLastError(), std::system_category(), "Reading process arguments");
        for (int index = 0; index < count; ++index)
            arguments.push_back(toUtf8(values.get()[index]));
        wchar_t skip[2]{};
        if (GetEnvironmentVariableW(L"ANYPS5_LOADEXEC_ARGV_SKIP", skip, 2) == 1 && skip[0] == L'1') {
            if (arguments.size() < 2) throw std::runtime_error("LoadExec: missing guest process arguments");
            arguments.erase(arguments.begin());
            if (_wputenv_s(L"ANYPS5_LOADEXEC_ARGV_SKIP", L"") != 0 || !SetEnvironmentVariableW(L"ANYPS5_LOADEXEC_ARGV_SKIP", nullptr))
                throw std::runtime_error("LoadExec: cannot clear the argument marker");
        }
#elif defined(__APPLE__)
        const int count = *_NSGetArgc();
        char** values = *_NSGetArgv();
        for (int index = 0; index < count; ++index)
            arguments.push_back(values[index]);
#else
        std::ifstream stream("/proc/self/cmdline", std::ios::binary);
        if (!stream)
            throw std::runtime_error("Cannot read process arguments");
        std::string argument;
        while (std::getline(stream, argument, '\0')) {
            if (stream.eof())
                throw std::runtime_error("Unterminated process argument");
            arguments.push_back(argument);
        }
        if (stream.bad() || !stream.eof())
            throw std::runtime_error("Reading process arguments failed");
#endif
        if (arguments.empty() || arguments.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
            throw std::runtime_error("Invalid process argument count");
        for (const auto& argument : arguments)
            pointers.push_back(argument.c_str());
        pointers.push_back(nullptr);
    }

    int GetCount() const { return static_cast<int>(arguments.size()); }
    const char** GetValues() { return pointers.data(); }

private:
    std::vector<std::string> arguments;
    std::vector<const char*> pointers;
};

ProcessArguments& getProcessArguments() {
    static ProcessArguments arguments;
    return arguments;
}

bool hasPriorityRange(int policy) {
    return policy == 1 || policy == 3;
}

constexpr int guestNoProcess = 3;
constexpr int guestAccess = 13;
constexpr int guestFault = 14;
constexpr int guestInvalid = 22;
constexpr int guestRlimitCpu = 0;
constexpr int guestRlimitFsize = 1;
constexpr int guestPriorityProcess = 0;
constexpr int guestPriorityGroup = 1;
constexpr int guestPriorityUser = 2;
constexpr int guestRlimitData = 2;
constexpr int guestRlimitStack = 3;
constexpr int guestRlimitCore = 4;
constexpr int guestRlimitRss = 5;
constexpr int guestRlimitMemlock = 6;
constexpr int guestRlimitNproc = 7;
constexpr int guestRlimitNofile = 8;
constexpr int guestRlimitSbsize = 9;
constexpr int guestRlimitVmem = 10;
constexpr int guestRlimitNpts = 11;
constexpr int guestRlimitSwap = 12;
constexpr int guestRlimitKqueues = 13;
constexpr int guestRlimitUmtxp = 14;
constexpr int guestRlimitCount = 15;
constexpr std::int64_t guestRlimitInfinity = std::numeric_limits<std::int64_t>::max();
constexpr std::int64_t guestStackLimit = 0x200000;
constexpr std::int64_t guestProcessLimit = 1604;
constexpr std::int64_t guestProcessLimitPerUser = 1443;
constexpr std::int64_t guestOpenFileLimitPerProcess = 12555;

#ifdef _WIN32
std::int64_t hostMemoryLimit() {
    BOOL inJob = FALSE;
    if (!IsProcessInJob(GetCurrentProcess(), nullptr, &inJob))
        throw std::system_error(GetLastError(), std::system_category(), "getrlimit: IsProcessInJob failed");
    if (!inJob)
        return guestRlimitInfinity;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    if (!QueryInformationJobObject(nullptr, JobObjectExtendedLimitInformation, &limits, sizeof(limits), nullptr))
        throw std::system_error(GetLastError(), std::system_category(), "getrlimit: QueryInformationJobObject failed");
    if ((limits.BasicLimitInformation.LimitFlags & JOB_OBJECT_LIMIT_PROCESS_MEMORY) == 0 || limits.ProcessMemoryLimit > static_cast<SIZE_T>(guestRlimitInfinity))
        return guestRlimitInfinity;
    return static_cast<std::int64_t>(limits.ProcessMemoryLimit);
}
#else
std::int64_t toGuestLimit(rlim_t value) {
    if (value == RLIM_INFINITY || value > static_cast<rlim_t>(guestRlimitInfinity))
        return guestRlimitInfinity;
    return static_cast<std::int64_t>(value);
}
#endif

}

namespace {
std::mutex openFileLimitMutex;
std::optional<GuestResourceLimit> guestOpenFileLimit;
std::mutex processLimitMutex;
GuestResourceLimit guestProcessResourceLimit{guestProcessLimit, guestProcessLimit};
std::mutex coreLimitMutex;
GuestResourceLimit guestCoreLimit{guestRlimitInfinity, guestRlimitInfinity};
}

namespace {

bool ExecProgramFound(std::string_view name, bool search, int& error, std::string& found) {
    const auto executable = [&error, &found](const std::string& candidate) {
        found = candidate;
        std::filesystem::path native;
        std::error_code probe;
        const int resolved = ResolvePathError_nid_no_patch(candidate.c_str(), native);
        if (resolved != 0) {
            error = resolved;
            return false;
        }
        const bool trailingSlash = !native.has_filename() && native.has_relative_path();
        while (!native.has_filename() && native.has_relative_path()) native = native.parent_path();
        const auto verbatim = NativeVerbatimPath_nid_no_patch(native, probe);
        if (probe) {
            error = FilesystemError(probe);
            return false;
        }
        const auto status = std::filesystem::status(verbatim, probe);
        if (status.type() == std::filesystem::file_type::not_found) {
            error = NotFoundError_nid_no_patch(verbatim);
            return false;
        }
        if (probe) {
            error = FilesystemError(probe);
            return false;
        }
        if (trailingSlash && !std::filesystem::is_directory(status)) {
            error = errnoNotDir;
            return false;
        }
        if (!std::filesystem::is_regular_file(status) || !ExecutePermission_nid_no_patch(verbatim)) {
            error = errnoAccess;
            return false;
        }
        return true;
    };
    if (name.empty()) {
        error = errnoNoEnt;
        return false;
    }
    if (!search || name.find('/') != std::string_view::npos) return executable(std::string(name));
    bool inaccessible = false;
    const char* variable = getenv_nid_postfix("PATH");
    std::string_view directories = variable != nullptr ? std::string_view(variable) : ExecDefaultSearchPath;
    while (true) {
        const auto separator = directories.find(':');
        const auto directory = directories.substr(0, separator);
        const std::string candidate = (directory.empty() ? std::string(".") : std::string(directory)) + '/' + std::string(name);
        found = candidate;
        std::filesystem::path native;
        std::error_code probe;
        if (ResolvePathError_nid_no_patch(candidate.c_str(), native) == 0) {
            while (!native.has_filename() && native.has_relative_path()) native = native.parent_path();
            const auto verbatim = NativeVerbatimPath_nid_no_patch(native, probe);
            if (!probe && std::filesystem::exists(verbatim, probe)) {
                if (std::filesystem::is_regular_file(verbatim, probe) && ExecutePermission_nid_no_patch(verbatim)) return true;
                inaccessible = true;
            }
        }
        if (separator == std::string_view::npos) {
            error = inaccessible ? errnoAccess : errnoNoEnt;
            return false;
        }
        directories.remove_prefix(separator + 1);
    }
}

std::filesystem::path ExecConvertedTarget(const std::string& guest) {
    const auto own = HostExecutable::Own("exec");
    if (guest == ExecMainExecutable) return own;
    std::error_code error;
    const auto name = std::filesystem::path(reinterpret_cast<const char8_t*>((HostExecutable::ConvertedName(guest, [](const std::string& reason) { NotImplemented_nid_no_patch(("exec: " + reason).c_str()); }) + own.extension().string()).c_str()));
    const auto target = own.parent_path() / name;
    if (!std::filesystem::is_regular_file(target, error))
        NotImplemented_nid_no_patch((std::string("exec: ") + guest + " without its converted executable; relink with --executable " +
                                     std::string(guest.substr(ExecApplicationRoot.size())))
                                        .c_str());
    return target;
}

std::size_t ExecEntriesBytes(char* const* entries) {
    std::size_t bytes = 0;
    for (std::size_t index = 0; entries[index] != nullptr; ++index)
        bytes += std::strlen(entries[index]) + 1;
    return bytes;
}

std::vector<std::string> ExecArgumentVector(char* const* arguments) {
    std::vector<std::string> values;
    for (std::size_t index = 0; arguments[index] != nullptr; ++index) values.emplace_back(arguments[index]);
    return values;
}

#ifdef _WIN32
void ExecDuplicate(HANDLE source, DWORD access, HANDLE* target) {
    if (!DuplicateHandle(GetCurrentProcess(), source, GetCurrentProcess(), target, access, TRUE, access ? 0 : DUPLICATE_SAME_ACCESS))
        throw std::system_error(GetLastError(), std::system_category(), "exec: duplicating a handle");
}

void ExecCloseHandle(HANDLE value) { CloseHandle(value); }

bool ExecWindowsImage(const std::filesystem::path& target) {
    std::ifstream image(target, std::ios::binary);
    std::array<char, 64> dos{};
    if (!image.read(dos.data(), dos.size()) || dos[0] != 'M' || dos[1] != 'Z') return false;
    const auto header = static_cast<std::size_t>(static_cast<unsigned char>(dos[63])) << 24 |
                        static_cast<std::size_t>(static_cast<unsigned char>(dos[62])) << 16 |
                        static_cast<std::size_t>(static_cast<unsigned char>(dos[61])) << 8 |
                        static_cast<std::size_t>(static_cast<unsigned char>(dos[60]));
    if (header < dos.size()) return false;
    image.seekg(static_cast<std::streamoff>(header));
    std::array<char, 6> coff{};
    if (!image.read(coff.data(), coff.size())) return false;
    return coff[0] == 'P' && coff[1] == 'E' && coff[2] == '\0' && coff[3] == '\0' &&
           static_cast<unsigned char>(coff[4]) == 0x64 && static_cast<unsigned char>(coff[5]) == 0x86;
}

[[noreturn]] void ExecReplaceWindows(const std::filesystem::path& target, const std::vector<std::string>& arguments, bool implicitEnvironment,
                                     char* const* environment) {
    constexpr wchar_t ParentVariable[] = L"ANYPS5_LOADEXEC_PARENT=";
    constexpr wchar_t SkipVariable[] = L"ANYPS5_LOADEXEC_ARGV_SKIP=";
    const wchar_t* parentPrefix = ParentVariable;
    const wchar_t* skipPrefix = SkipVariable;
    const std::size_t parentPrefixLength = std::size(ParentVariable) - 1;
    const std::size_t skipPrefixLength = std::size(SkipVariable) - 1;
    std::wstring command = HostExecutable::QuotedArgument(target.wstring());
    for (const auto& argument : arguments) {
        if (!command.empty()) command += L' ';
        command += HostExecutable::QuotedArgument(HostExecutable::Wide(argument, "exec"));
    }
    if (command.size() >= 32767) throw std::runtime_error("exec: command line is too long");
    std::vector<std::wstring> entries;
    const std::unique_ptr<wchar_t, decltype(&FreeEnvironmentStringsW)> inherited(GetEnvironmentStringsW(), FreeEnvironmentStringsW);
    if (!inherited) throw std::runtime_error("exec: cannot read the process environment");
    for (const wchar_t* at = inherited.get(); *at;) {
        const std::wstring entry(at);
        at += entry.size() + 1;
        entries.push_back(std::move(entry));
    }
    if (!implicitEnvironment) {
        const auto name = [](const std::wstring& entry) {
            const std::size_t separator = entry.find(L'=');
            return separator == std::wstring::npos ? entry : entry.substr(0, separator);
        };
        for (std::size_t index = 0; environment[index] != nullptr; ++index) {
            std::wstring replaced = HostExecutable::Wide(environment[index], "exec");
            const std::wstring replacedName = name(replaced);
            for (std::size_t existing = 0; existing < entries.size();) {
                if (name(entries[existing]) == replacedName) {
                    entries.erase(entries.begin() + existing);
                    continue;
                }
                ++existing;
            }
            entries.push_back(std::move(replaced));
        }
    }
    entries.erase(std::remove_if(entries.begin(), entries.end(),
                                 [parentPrefix, parentPrefixLength, skipPrefix, skipPrefixLength](const std::wstring& entry) {
                                     return _wcsnicmp(entry.c_str(), parentPrefix, parentPrefixLength) == 0 ||
                                            _wcsnicmp(entry.c_str(), skipPrefix, skipPrefixLength) == 0;
                                 }),
                  entries.end());
    std::unique_ptr<void, void (*)(HANDLE)> parent(nullptr, ExecCloseHandle);
    {
        HANDLE shared = nullptr;
        ExecDuplicate(GetCurrentProcess(), SYNCHRONIZE, &shared);
        parent.reset(shared);
    }
    std::vector<HANDLE> inheritedHandles{parent.get()};
    std::vector<std::unique_ptr<void, void (*)(HANDLE)>> standard;
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    HANDLE* outputs[] = {&startup.StartupInfo.hStdInput, &startup.StartupInfo.hStdOutput, &startup.StartupInfo.hStdError};
    const DWORD identifiers[] = {STD_INPUT_HANDLE, STD_OUTPUT_HANDLE, STD_ERROR_HANDLE};
    for (std::size_t index = 0; index < 3; ++index) {
        const HANDLE source = GetStdHandle(identifiers[index]);
        if (source && source != INVALID_HANDLE_VALUE) {
            HANDLE handle = nullptr;
            ExecDuplicate(source, 0, &handle);
            standard.emplace_back(handle, ExecCloseHandle);
            inheritedHandles.push_back(handle);
            *outputs[index] = handle;
        }
    }
    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    std::vector<std::max_align_t> storage((bytes + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
    auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (!InitializeProcThreadAttributeList(attributes, 1, 0, &bytes))
        throw std::system_error(GetLastError(), std::system_category(), "exec: creating process attributes");
    const std::unique_ptr<_PROC_THREAD_ATTRIBUTE_LIST, void (*)(LPPROC_THREAD_ATTRIBUTE_LIST)> cleanup(attributes, DeleteProcThreadAttributeList);
    if (!UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inheritedHandles.data(),
                                   inheritedHandles.size() * sizeof(HANDLE), nullptr, nullptr))
        throw std::system_error(GetLastError(), std::system_category(), "exec: selecting inherited handles");
    startup.lpAttributeList = attributes;
    std::wostringstream value;
    value << ParentVariable << std::hex << reinterpret_cast<std::uintptr_t>(parent.get());
    entries.push_back(value.str());
    entries.push_back(std::wstring(SkipVariable) + L"1");
    std::sort(entries.begin(), entries.end(), [](const auto& left, const auto& right) { return _wcsicmp(left.c_str(), right.c_str()) < 0; });
    std::vector<wchar_t> block;
    for (const auto& entry : entries) {
        block.insert(block.end(), entry.begin(), entry.end());
        block.push_back(0);
    }
    block.push_back(0);
    const auto directory = HostExecutable::LaunchDirectory("exec");
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(target.c_str(), command.data(), nullptr, nullptr, TRUE,
                        CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT, block.data(), directory.c_str(),
                        &startup.StartupInfo, &process))
        throw std::system_error(GetLastError(), std::system_category(), "exec: creating the converted executable");
    const std::unique_ptr<void, void (*)(HANDLE)> child(process.hProcess, ExecCloseHandle);
    const std::unique_ptr<void, void (*)(HANDLE)> thread(process.hThread, ExecCloseHandle);
    try {
        if (ResumeThread(process.hThread) == static_cast<DWORD>(-1))
            throw std::system_error(GetLastError(), std::system_category(), "exec: starting the converted executable");
        TerminateProcess(GetCurrentProcess(), 0);
    } catch (...) {
        TerminateProcess(process.hProcess, 1);
        throw;
    }
    std::abort();
}
#endif
}

extern "C" {

const char* __progname_nid_postfix = "eboot.bin";
static char* emptyEnvironment[1];
char** environ_nid_postfix = emptyEnvironment;

namespace {
struct EnvironmentBinding {
    EnvironmentBinding() { BindGuestEnvironment_nid_no_patch(&environ_nid_postfix); }
    ~EnvironmentBinding() { BindGuestEnvironment_nid_no_patch(nullptr); }
};
EnvironmentBinding environmentBinding;
}

int APS5_VABI getargc_nid_no_patch(void) {
    return getProcessArguments().GetCount();
}
int APS5_VABI getargc_nid_postfix(void) {
    return getargc_nid_no_patch();
}


const char** APS5_VABI getargv_nid_no_patch(void) {
    return getProcessArguments().GetValues();
}
const char** APS5_VABI getargv_nid_postfix(void) {
    return getargv_nid_no_patch();
}


int APS5_VABI getpagesize_nid_no_patch(void) {
    return PS5_PAGE_SIZE;
}
int APS5_VABI getpagesize_nid_postfix(void) {
    return getpagesize_nid_no_patch();
}


int APS5_VABI getpid_nid_no_patch(void) {
#ifdef _WIN32
    const auto pid = GetCurrentProcessId();
#else
    const auto pid = ::getpid();
#endif
    if (pid == 0 || static_cast<std::uint64_t>(pid) > static_cast<std::uint64_t>(std::numeric_limits<int>::max()))
        throw std::runtime_error("Process identifier is outside the guest range");
    return static_cast<int>(pid);
}
int APS5_VABI getpid_nid_postfix(void) {
    return getpid_nid_no_patch();
}


int APS5_VABI sceKernelGetProcessAbiType(int pid) {
    if (pid == -1 || pid == getpid_nid_postfix()) return 1;
    if (pid == 0) return 0;
    throw std::runtime_error("sceKernelGetProcessAbiType: unsupported process id " + std::to_string(pid));
}

int APS5_VABI getsid_nid_no_patch(int pid) {
    const int self = getpid_nid_postfix();
    if (pid == 0 || pid == self) return self;
    *__error_nid_postfix() = errnoNoSuchProcess;
    return -1;
}
int APS5_VABI getsid_nid_postfix(int pid) {
    return getsid_nid_no_patch(pid);
}


int APS5_VABI setpgid_nid_no_patch(int pid, int pgid) {
    if (pgid < 0) {
        *__error_nid_postfix() = errnoInvalidArgument;
        return -1;
    }
    const int self = getpid_nid_postfix();
    if (pid != 0 && pid != self) {
        *__error_nid_postfix() = errnoNoSuchProcess;
        return -1;
    }
    *__error_nid_postfix() = errnoOperationNotPermitted;
    return -1;
}
int APS5_VABI setpgid_nid_postfix(int pid, int pgid) {
    return setpgid_nid_no_patch(pid, pgid);
}


int APS5_VABI setpgrp_nid_postfix(int pid, int pgrp) {
    return setpgid_nid_postfix(pid, pgrp);
}

int APS5_VABI getppid_nid_no_patch(void) {
#ifdef _WIN32
    const DWORD self = GetCurrentProcessId();
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "getppid: CreateToolhelp32Snapshot");
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    bool found = false;
    DWORD pid = 0;
    for (BOOL more = Process32FirstW(snapshot, &entry); more && !found; more = Process32NextW(snapshot, &entry)) {
        if (entry.th32ProcessID == self) {
            pid = entry.th32ParentProcessID;
            found = true;
        }
    }
    CloseHandle(snapshot);
    if (!found) throw std::runtime_error("getppid: the process is missing from the process snapshot");
#else
    const auto pid = ::getppid();
#endif
    if (static_cast<std::uint64_t>(pid) > static_cast<std::uint64_t>(std::numeric_limits<int>::max()))
        throw std::runtime_error("Parent process identifier is outside the guest range");
    return static_cast<int>(pid);
}
int APS5_VABI getppid_nid_postfix(void) {
    return getppid_nid_no_patch();
}


int APS5_VABI sceKernelGetAppInfo(int pid, void* info) {
    const bool own = pid == getpid_nid_postfix();
    if (!own && pid != 0) NotImplemented_nid_no_patch("sceKernelGetAppInfo: a pid other than the caller's and 0");
    if (info == nullptr) return 0;
    constexpr std::size_t StructureBytes = 0x58;
    constexpr std::size_t TitleIdOffset = 0x10;
    constexpr std::size_t TitleIdBytes = 10;
    constexpr std::size_t MarkerOffset = 0x50;
    std::uint8_t record[StructureBytes]{};
    if (own) {
        const auto titleId = GetAppTitleId_nid_postfix();
        char field[TitleIdBytes] = {};
        std::strncpy(field, titleId.value, sizeof(field) - 1);
        const std::uint32_t appId = 1;
        std::memcpy(record, &appId, sizeof(appId));
        std::memcpy(record + TitleIdOffset, field, TitleIdBytes);
    }
    const std::uint32_t marker = 0xffffffffu;
    std::memcpy(record + MarkerOffset, &marker, sizeof(marker));
    const int savedErrno = errno;
    const bool written = WriteGuest(info, record, sizeof(record));
    errno = savedErrno;
    if (!written) return SCE_KERNEL_ERROR_EFAULT;
    return 0;
}

int APS5_VABI getuid_nid_no_patch(void) {
    return 0;
}
int APS5_VABI getuid_nid_postfix(void) {
    return getuid_nid_no_patch();
}


int APS5_VABI geteuid_nid_no_patch(void) {
    return 0;
}
int APS5_VABI geteuid_nid_postfix(void) {
    return geteuid_nid_no_patch();
}


int APS5_VABI getgid_nid_no_patch(void) {
    return 0;
}
int APS5_VABI getgid_nid_postfix(void) {
    return getgid_nid_no_patch();
}


int APS5_VABI getegid_nid_no_patch(void) {
    return 0;
}
int APS5_VABI getegid_nid_postfix(void) {
    return getegid_nid_no_patch();
}


int APS5_VABI issetugid_nid_no_patch(void) {
    return 0;
}
int APS5_VABI issetugid_nid_postfix(void) {
    return issetugid_nid_no_patch();
}


int APS5_VABI getresuid_nid_postfix(std::uint32_t* ruid, std::uint32_t* euid, std::uint32_t* suid) {
    if (!StoreGuestId(ruid) || !StoreGuestId(euid) || !StoreGuestId(suid)) {
        *__error_nid_postfix() = errnoBadAddress;
        return -1;
    }
    return 0;
}

int APS5_VABI getresgid_nid_postfix(std::uint32_t* rgid, std::uint32_t* egid, std::uint32_t* sgid) {
    if (!StoreGuestId(rgid) || !StoreGuestId(egid) || !StoreGuestId(sgid)) {
        *__error_nid_postfix() = errnoBadAddress;
        return -1;
    }
    return 0;
}

#ifndef __EMSCRIPTEN__
void APS5_VABI exit_nid_postfix(int code) {
    LibcExit_nid_no_patch(code);
}
#endif

[[noreturn]] void APS5_VABI _exit_nid_no_patch(int status) {
    LibcTerminate_nid_no_patch(status);
}
[[noreturn]] void APS5_VABI _exit_nid_postfix(int status) {
    _exit_nid_no_patch(status);
}


int APS5_VABI system_nid_no_patch(const char* command) {
    constexpr int shellNotExecuted = 127 << 8;
    return command == nullptr ? 1 : shellNotExecuted;
}
int APS5_VABI system_nid_postfix(const char* command) {
    return system_nid_no_patch(command);
}


#ifdef _WIN32
static KernelTimeval TimevalFromHundredNanoseconds(std::uint64_t ticks) {
    const std::uint64_t micros = ticks / 10ULL;
    return KernelTimeval{static_cast<std::int64_t>(micros / 1000000ULL), static_cast<std::int64_t>(micros % 1000000ULL)};
}
#else
static GuestResourceUsage ResourceUsage(const struct rusage& native) {
    GuestResourceUsage result{};
    result.ru_utime.tv_sec = static_cast<std::int64_t>(native.ru_utime.tv_sec);
    result.ru_utime.tv_usec = static_cast<std::int64_t>(native.ru_utime.tv_usec);
    result.ru_stime.tv_sec = static_cast<std::int64_t>(native.ru_stime.tv_sec);
    result.ru_stime.tv_usec = static_cast<std::int64_t>(native.ru_stime.tv_usec);
#ifdef __APPLE__
    result.ru_maxrss = static_cast<std::int64_t>(native.ru_maxrss) / 1024;
#else
    result.ru_maxrss = static_cast<std::int64_t>(native.ru_maxrss);
#endif
    result.ru_ixrss = static_cast<std::int64_t>(native.ru_ixrss);
    result.ru_idrss = static_cast<std::int64_t>(native.ru_idrss);
    result.ru_isrss = static_cast<std::int64_t>(native.ru_isrss);
    result.ru_minflt = static_cast<std::int64_t>(native.ru_minflt);
    result.ru_majflt = static_cast<std::int64_t>(native.ru_majflt);
    result.ru_nswap = static_cast<std::int64_t>(native.ru_nswap);
    result.ru_inblock = static_cast<std::int64_t>(native.ru_inblock);
    result.ru_oublock = static_cast<std::int64_t>(native.ru_oublock);
    result.ru_msgsnd = static_cast<std::int64_t>(native.ru_msgsnd);
    result.ru_msgrcv = static_cast<std::int64_t>(native.ru_msgrcv);
    result.ru_nsignals = static_cast<std::int64_t>(native.ru_nsignals);
    result.ru_nvcsw = static_cast<std::int64_t>(native.ru_nvcsw);
    result.ru_nivcsw = static_cast<std::int64_t>(native.ru_nivcsw);
    return result;
}
#endif

int APS5_VABI waitpid_nid_no_patch(int pid, int* status, int options) {
    return WaitProcess_nid_no_patch(pid, status, options, nullptr);
}
int APS5_VABI waitpid_nid_postfix(int pid, int* status, int options) {
    return waitpid_nid_no_patch(pid, status, options);
}


int WaitProcess_nid_no_patch(int pid, int* status, int options, GuestResourceUsage* usage) {
    if ((static_cast<unsigned>(options) & ~freebsdWaitOptions) != 0) {
        *__error_nid_postfix() = errnoInvalidArgument;
        return -1;
    }
#ifdef _WIN32
    int encoded = 0;
    ChildProcessTimes times{};
    const std::int64_t reaped = WaitChildProcess_nid_no_patch(pid, static_cast<unsigned>(options), &encoded, usage != nullptr ? &times : nullptr);
    if (reaped == -2) {
        *__error_nid_postfix() = errnoNoChild;
        return -1;
    }
    if (reaped == -1) return -1;
    if (reaped == 0) return 0;
    if (status != nullptr && !WriteGuest(status, &encoded, sizeof(encoded))) {
        *__error_nid_postfix() = guestFault;
        return -1;
    }
    if (usage != nullptr) {
        GuestResourceUsage resources{};
        resources.ru_utime = TimevalFromHundredNanoseconds(times.user);
        resources.ru_stime = TimevalFromHundredNanoseconds(times.kernel);
        if (!WriteGuest(usage, &resources, sizeof(resources))) {
            *__error_nid_postfix() = guestFault;
            return -1;
        }
    }
    return static_cast<int>(reaped);
#else
    unsigned hostOptions = static_cast<unsigned>(options) & 3u;
    if ((static_cast<unsigned>(options) & 4u) != 0) hostOptions |= static_cast<unsigned>(WCONTINUED);
    int encoded = 0;
    struct rusage native{};
    const int result = ::wait4(pid, &encoded, static_cast<int>(hostOptions), usage == nullptr ? nullptr : &native);
    if (result < 0) {
        *__error_nid_postfix() = errno;
        return -1;
    }
    if (result == 0) return 0;
    if (WIFCONTINUED(encoded)) {
        encoded = 0x13;
    } else if (WIFSIGNALED(encoded) || WIFSTOPPED(encoded)) {
        const int hostSignal = WIFSIGNALED(encoded) ? WTERMSIG(encoded) : WSTOPSIG(encoded);
        int guestSignal = hostSignal;
#ifndef __APPLE__
        switch (hostSignal) {
        case 7: guestSignal = 10; break;
        case 10: guestSignal = 30; break;
        case 12: guestSignal = 31; break;
        case 16: guestSignal = 10; break;
        case 17: guestSignal = 20; break;
        case 18: guestSignal = 19; break;
        case 19: guestSignal = 17; break;
        case 20: guestSignal = 18; break;
        case 23: guestSignal = 16; break;
        case 29: guestSignal = 23; break;
        case 30: guestSignal = 65; break;
        case 31: guestSignal = 12; break;
        default: break;
        }
#endif
        encoded = WIFSTOPPED(encoded) ? ((encoded & ~0xff00) | (guestSignal << 8)) : ((encoded & ~0x7f) | guestSignal);
    }
    if (status != nullptr && !WriteGuest(status, &encoded, sizeof(encoded))) {
        *__error_nid_postfix() = guestFault;
        return -1;
    }
    if (usage != nullptr) {
        const auto resources = ResourceUsage(native);
        if (!WriteGuest(usage, &resources, sizeof(resources))) {
            *__error_nid_postfix() = guestFault;
            return -1;
        }
    }
    return result;
#endif
}

int APS5_VABI setrlimit_nid_no_patch(int resource, const GuestResourceLimit* limit) {
    GuestResourceLimit requested{};
    if (limit == nullptr || !GuestCopyIn_nid_no_patch(&requested, limit, sizeof(requested))) {
        *__error_nid_postfix() = guestFault;
        return -1;
    }
    if (resource < 0 || resource >= guestRlimitCount) {
        *__error_nid_postfix() = guestInvalid;
        return -1;
    }

    if (requested.rlim_cur < 0)
        requested.rlim_cur = guestRlimitInfinity;
    if (requested.rlim_max < 0)
        requested.rlim_max = guestRlimitInfinity;
    if (requested.rlim_cur > requested.rlim_max)
        requested.rlim_cur = requested.rlim_max;

    GuestResourceLimit current{};
    getrlimit_nid_postfix(resource, &current);

    if (resource == guestRlimitNofile) {
        requested.rlim_max = std::min(requested.rlim_max, guestOpenFileLimitPerProcess);
        requested.rlim_cur = std::min(requested.rlim_cur, requested.rlim_max);
        std::lock_guard lock(openFileLimitMutex);
        guestOpenFileLimit = requested;
        return 0;
    }
    if (resource == guestRlimitNproc) {
        requested.rlim_cur = std::clamp(requested.rlim_cur, std::int64_t{1}, guestProcessLimitPerUser);
        requested.rlim_max = std::clamp(requested.rlim_max, std::int64_t{1}, guestProcessLimitPerUser);
        std::lock_guard lock(processLimitMutex);
        guestProcessResourceLimit = requested;
        return 0;
    }
    if (resource == guestRlimitCore && requested.rlim_max == current.rlim_max) {
        std::lock_guard lock(coreLimitMutex);
        guestCoreLimit.rlim_cur = requested.rlim_cur;
        return 0;
    }
    if ((resource == guestRlimitData || resource == guestRlimitStack) && requested.rlim_cur == current.rlim_cur && requested.rlim_max > current.rlim_max)
        return 0;
    if (requested.rlim_cur != current.rlim_cur || requested.rlim_max != current.rlim_max)
        throw std::runtime_error("setrlimit: changing the limit of resource " + std::to_string(resource) + " is not supported");
    return 0;
}
int APS5_VABI setrlimit_nid_postfix(int resource, const GuestResourceLimit* limit) {
    return setrlimit_nid_no_patch(resource, limit);
}


int APS5_VABI wait_nid_no_patch(int* status) {
    return waitpid_nid_postfix(-1, status, 0);
}
int APS5_VABI wait_nid_postfix(int* status) {
    return wait_nid_no_patch(status);
}


int ExecProgram(const char* file, char* const* arguments, char* const* environment, bool search, bool implicitEnvironment) {
    const auto fail = [](int error) { *__error_nid_postfix() = error; return -1; };
    if (file == nullptr) return fail(errnoBadFile);
    if (arguments == nullptr) return fail(errnoBadAddress);
    if (file[0] == '\0') return fail(errnoNoEnt);
    static char* const noEnvironment[] = {nullptr};
    char* const* entries = implicitEnvironment ? static_cast<char* const*>(environ) : (environment != nullptr ? environment : noEnvironment);
    if (ExecEntriesBytes(arguments) + ExecEntriesBytes(entries) > ExecArgumentBytesLimit) return fail(errnoTooBig);
    int error = errnoNoEnt;
    std::string program;
    if (!ExecProgramFound(file, search, error, program)) return fail(error);
    const auto target = ExecConvertedTarget(program);
#ifdef _WIN32
    if (!ExecWindowsImage(target)) return fail(errnoNoExec);
    ExecReplaceWindows(target, ExecArgumentVector(arguments), implicitEnvironment, entries);
#elif defined(__linux__)
    const int descriptor = ::open(target.c_str(), O_RDONLY | O_CLOEXEC);
    if (descriptor < 0) throw std::system_error(errno, std::generic_category(), "exec: opening the converted executable");
    std::array<unsigned char, 20> header{};
    if (::pread(descriptor, header.data(), header.size(), 0) != static_cast<ssize_t>(header.size()) || header[0] != 0x7f ||
        header[1] != 'E' || header[2] != 'L' || header[3] != 'F' || header[4] != 2 || header[5] != 1 ||
        (header[7] != 0 && header[7] != 3) || header[17] != 0 || (header[16] != 2 && header[16] != 3) || header[18] != 62 ||
        header[19] != 0) {
        ::close(descriptor);
        return fail(errnoNoExec);
    }
    if (::access(target.c_str(), X_OK) != 0) {
        ::close(descriptor);
        return fail(errnoAccess);
    }
    std::vector<std::string> merged;
    if (!implicitEnvironment)
        for (std::size_t index = 0; entries[index] != nullptr; ++index) merged.emplace_back(entries[index]);
    for (std::size_t index = 0; environ[index] != nullptr; ++index) {
        const std::string_view entry = environ[index];
        const std::size_t separator = entry.find('=');
        const std::string_view name = separator == std::string_view::npos ? entry : entry.substr(0, separator);
        bool overridden = false;
        for (const auto& guest : merged) {
            const std::size_t guestSeparator = guest.find('=');
            if ((guestSeparator == std::string::npos ? std::string_view(guest) : std::string_view(guest).substr(0, guestSeparator)) == name) {
                overridden = true;
                break;
            }
        }
        if (!overridden) merged.emplace_back(environ[index]);
    }
    std::vector<char*> replacement;
    for (auto& entry : merged) replacement.push_back(entry.data());
    replacement.push_back(nullptr);
    fexecve(descriptor, arguments, replacement.data());
    const int replaced = errno;
    ::close(descriptor);
    throw std::system_error(replaced, std::generic_category(), "exec: replacing the executable");
#else
    static_cast<void>(target);
    NotImplemented_nid_no_patch("exec: process replacement on this host");
    return -1;
#endif
}

int APS5_VABI execvp_nid_no_patch(const char* file, char* const* arguments) {
    return ExecProgram(file, arguments, nullptr, true, true);
}
int APS5_VABI execvp_nid_postfix(const char* file, char* const* arguments) {
    return execvp_nid_no_patch(file, arguments);
}


int APS5_VABI execv_nid_no_patch(const char* path, char* const* arguments) {
    return ExecProgram(path, arguments, nullptr, false, true);
}
int APS5_VABI execv_nid_postfix(const char* path, char* const* arguments) {
    return execv_nid_no_patch(path, arguments);
}


int APS5_VABI execve_nid_no_patch(const char* path, char* const* arguments, char* const* environment) {
    return ExecProgram(path, arguments, environment, false, false);
}
int APS5_VABI execve_nid_postfix(const char* path, char* const* arguments, char* const* environment) {
    return execve_nid_no_patch(path, arguments, environment);
}


namespace {

std::vector<char*> CollectArguments(const char* first, const void* (*next)(void*), void* list) {
    std::vector<char*> arguments;
    for (const char* text = first; text != nullptr; text = static_cast<const char*>(next(list))) arguments.push_back(const_cast<char*>(text));
    return arguments;
}

#ifdef _WIN32
struct SysVVaList {
    unsigned int gpOffset;
    unsigned int fpOffset;
    void* overflowArea;
    void* registerSaveArea;
};

const void* NextVaPointer(void* list) {
    auto* state = static_cast<SysVVaList*>(list);
    const void* address;
    if (state->gpOffset < 48) {
        address = static_cast<const char*>(state->registerSaveArea) + state->gpOffset;
        state->gpOffset += 8;
    } else {
        address = state->overflowArea;
        state->overflowArea = static_cast<char*>(state->overflowArea) + 8;
    }
    const void* value;
    std::memcpy(&value, address, sizeof(value));
    return value;
}
#else
const void* NextVaPointer(void* list) {
    return va_arg(*static_cast<va_list*>(list), const void*);
}
#endif

}

int APS5_VABI execl_nid_postfix(const char* path, const char* arg, ...) {
#ifdef _WIN32
    __builtin_sysv_va_list list;
    __builtin_sysv_va_start(list, arg);
    auto arguments = CollectArguments(arg, NextVaPointer, &list);
    __builtin_sysv_va_end(list);
#else
    va_list list;
    va_start(list, arg);
    auto arguments = CollectArguments(arg, NextVaPointer, &list);
    va_end(list);
#endif
    arguments.push_back(nullptr);
    return execv_nid_postfix(path, arguments.data());
}

int APS5_VABI execle_nid_postfix(const char* path, const char* arg, ...) {
#ifdef _WIN32
    __builtin_sysv_va_list list;
    __builtin_sysv_va_start(list, arg);
    auto arguments = CollectArguments(arg, NextVaPointer, &list);
    char* const* environment = static_cast<char* const*>(const_cast<void*>(NextVaPointer(&list)));
    __builtin_sysv_va_end(list);
#else
    va_list list;
    va_start(list, arg);
    auto arguments = CollectArguments(arg, NextVaPointer, &list);
    char* const* environment = static_cast<char* const*>(const_cast<void*>(NextVaPointer(&list)));
    va_end(list);
#endif
    arguments.push_back(nullptr);
    return execve_nid_postfix(path, arguments.data(), environment);
}

int APS5_VABI execlp_nid_postfix(const char* file, const char* arg, ...) {
#ifdef _WIN32
    __builtin_sysv_va_list list;
    __builtin_sysv_va_start(list, arg);
    auto arguments = CollectArguments(arg, NextVaPointer, &list);
    __builtin_sysv_va_end(list);
#else
    va_list list;
    va_start(list, arg);
    auto arguments = CollectArguments(arg, NextVaPointer, &list);
    va_end(list);
#endif
    arguments.push_back(nullptr);
    return execvp_nid_postfix(file, arguments.data());
}

int APS5_VABI sceKernelGetCurrentCpu(void) {
#ifdef _WIN32
    PROCESSOR_NUMBER processor{};
    GetCurrentProcessorNumberEx(&processor);
    unsigned index = processor.Number;
    for (WORD group = 0; group < processor.Group; ++group) {
        const auto count = GetActiveProcessorCount(group);
        if (count == 0)
            throw std::system_error(GetLastError(), std::system_category(), "Reading processor group size");
        index += count;
    }
#elif defined(__APPLE__)
    std::size_t cpu = 0;
    if (const int error = ::pthread_cpu_number_np(&cpu); error != 0)
        throw std::system_error(error, std::generic_category(), "Reading current processor");
    const auto index = static_cast<unsigned>(cpu);
#else
    const int cpu = ::sched_getcpu();
    if (cpu < 0)
        throw std::system_error(errno, std::generic_category(), "Reading current processor");
    const auto index = static_cast<unsigned>(cpu);
#endif
    return GuestCpuFromHost(index, scePthreadSelf()->affinity.load(std::memory_order_relaxed));
}

int APS5_VABI sceKernelGetMainSocId(void) {
    return 0;
}

int APS5_VABI sceKernelGetCpumode(void) {
    return gameCpumode.load(std::memory_order_relaxed) == 0 ? cpumodeForGameMode0 : cpumodeForGameMode1;
}

int KernelGetCpumodeGame_nid_no_patch() {
    return gameCpumode.load(std::memory_order_relaxed);
}

void KernelSetCpumodeGame_nid_no_patch(int mode) {
    gameCpumode.store(mode, std::memory_order_relaxed);
}

std::uint64_t APS5_VABI sceKernelGetGPI(void) {
    return gpoBits.load(std::memory_order_relaxed);
}

void APS5_VABI sceKernelSetGPO(std::uint32_t bits) {
    gpoBits.store(bits, std::memory_order_relaxed);
}

int APS5_VABI sceKernelGetOpenPsId(void* openPsIdOutput) {
    if (!openPsIdOutput)
        throw std::invalid_argument("sceKernelGetOpenPsId: null output");
    if (!GuestCopyOut_nid_no_patch(openPsIdOutput, openPsId.data(), openPsId.size()))
        return SCE_KERNEL_ERROR_EFAULT;
    return 0;
}

void* APS5_VABI sceKernelGetProcParam(void) {
    return const_cast<void*>(ApplicationProcessParameters_nid_no_patch());
}

int KernelSetProcessProperty_nid_no_patch(const void* name, std::int64_t value1, std::int64_t value2, std::int64_t value3, std::int64_t value4) {
    if (name == nullptr) return SCE_KERNEL_ERROR_EINVAL;
    std::array<char, 32> key;
    if (!GuestCopyIn_nid_no_patch(key.data(), name, key.size())) return SCE_KERNEL_ERROR_EFAULT;
    const std::array<std::int64_t, 4> values{value1, value2, value3, value4};
    std::lock_guard guard(processPropertiesMutex);
    processProperties[key] = values;
    return 0;
}

int APS5_VABI sceKernelUuidCreate(std::uint32_t* uuid) {
    if (!uuid) return sceInvalidArgument;
    static std::mutex uuidMutex;
    static bool uuidSeeded = false;
    static std::array<std::uint8_t, 8> uuidClockAndNode;
    static std::uint64_t uuidLastTime = 0;
    std::uint64_t time;
    std::array<std::uint8_t, 8> clockAndNode;
    {
        std::lock_guard guard(uuidMutex);
        if (!uuidSeeded) {
            HostEntropy_nid_no_patch(uuidClockAndNode.data(), uuidClockAndNode.size());
            uuidClockAndNode[0] = static_cast<std::uint8_t>((uuidClockAndNode[0] & 0x3fu) | 0x80u);
            uuidClockAndNode[2] = static_cast<std::uint8_t>(uuidClockAndNode[2] | 0x01u);
            uuidSeeded = true;
        }
        constexpr std::uint64_t gregorianToUnix100ns = 12219292800ull * 10000000ull;
        const std::uint64_t now = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch()).count() / 100) + gregorianToUnix100ns;
        time = now > uuidLastTime ? now : uuidLastTime + 1;
        uuidLastTime = time;
        clockAndNode = uuidClockAndNode;
    }
    std::array<std::uint8_t, 16> value;
    for (int i = 0; i < 4; ++i) value[i] = static_cast<std::uint8_t>(time >> (8 * i));
    value[4] = static_cast<std::uint8_t>(time >> 32);
    value[5] = static_cast<std::uint8_t>(time >> 40);
    value[6] = static_cast<std::uint8_t>(time >> 48);
    value[7] = static_cast<std::uint8_t>(((time >> 56) & 0x0fu) | 0x10u);
    std::memcpy(value.data() + 8, clockAndNode.data(), clockAndNode.size());
    if (!GuestCopyOut_nid_no_patch(uuid, value.data(), value.size())) return SCE_KERNEL_ERROR_EFAULT;
    return 0;
}

int APS5_VABI sceKernelCreateUuidV4(std::uint8_t* uuid) {
    if (!uuid) return sceInvalidArgument;
    std::array<std::uint8_t, 16> value;
    HostEntropy_nid_no_patch(value.data(), value.size());
    value[6] = static_cast<std::uint8_t>((value[6] & 0x0fu) | 0x40u);
    value[8] = static_cast<std::uint8_t>((value[8] & 0x3fu) | 0x80u);
    if (!GuestCopyOut_nid_no_patch(uuid, value.data(), value.size())) GuestFault_nid_no_patch(__func__);
    return 0;
}

void APS5_VABI sceKernelSync(void) {
    SyncWrittenPaths_nid_no_patch();
}

void APS5_VABI sync_nid_no_patch(void) {
    sceKernelSync();

}
void APS5_VABI sync_nid_postfix(void) {
    sync_nid_no_patch();
}


int APS5_VABI sched_get_priority_max_nid_no_patch(int policy) {
    if (!hasPriorityRange(policy)) {
        *__error_nid_postfix() = guestInvalid;
        return -1;
    }
    return 767;
}
int APS5_VABI sched_get_priority_max_nid_postfix(int policy) {
    return sched_get_priority_max_nid_no_patch(policy);
}


int APS5_VABI sched_get_priority_min_nid_no_patch(int policy) {
    if (!hasPriorityRange(policy)) {
        *__error_nid_postfix() = guestInvalid;
        return -1;
    }
    return 256;
}
int APS5_VABI sched_get_priority_min_nid_postfix(int policy) {
    return sched_get_priority_min_nid_no_patch(policy);
}


static int SysarchFailure(int error) {
    *__error_nid_postfix() = error;
    return -1;
}

static int IoPermission(int operation, void* parameters) {
    constexpr int setIoperm = 4;
    constexpr int guestPermission = 1;
    constexpr std::uint32_t ioPorts = 65536;
    std::uint32_t arguments[3];
    if (!GuestCopyIn_nid_no_patch(arguments, parameters, sizeof(arguments))) return SysarchFailure(guestFault);
    if (operation == setIoperm) return SysarchFailure(guestPermission);
    if (arguments[0] >= ioPorts) return SysarchFailure(guestInvalid);
    arguments[1] = 0;
    if (!GuestCopyOut_nid_no_patch(parameters, arguments, sizeof(arguments))) return SysarchFailure(guestFault);
    return 0;
}

static int ExtendedFpuState(int operation, void* parameters) {
    constexpr int i386GetXfpustate = 11;
    constexpr std::uint32_t firstRejectedLength = 1024;
    constexpr std::uint32_t largestAcceptedLength = 512;
    std::uint64_t address = 0;
    std::uint32_t length = 0;
    if (operation == i386GetXfpustate) {
        std::uint32_t arguments[2];
        if (!GuestCopyIn_nid_no_patch(arguments, parameters, sizeof(arguments))) return SysarchFailure(guestFault);
        address = arguments[0];
        length = arguments[1];
    } else {
        unsigned char arguments[16];
        if (!GuestCopyIn_nid_no_patch(arguments, parameters, sizeof(arguments))) return SysarchFailure(guestFault);
        std::memcpy(&address, arguments, sizeof(address));
        std::memcpy(&length, arguments + 8, sizeof(length));
    }
    if (length >= firstRejectedLength) return SysarchFailure(guestInvalid);
    if (length == 0) return 0;
    if (length > largestAcceptedLength) NotImplemented_nid_no_patch("sysarch: XFPUSTATE length between the largest measured accepted and smallest rejected");
    if (address == 0) return SysarchFailure(guestFault);
    NotImplemented_nid_no_patch("sysarch: copying out the extended FPU state");
}

int APS5_VABI sysarch(int operation, void* parameters) {
    constexpr int i386GetLdt = 0;
    constexpr int i386SetLdt = 1;
    constexpr int i386GetIoperm = 3;
    constexpr int i386SetIoperm = 4;
    constexpr int i386GetFsBase = 7;
    constexpr int i386GetGsBase = 9;
    constexpr int i386SetGsBase = 10;
    constexpr int getFsBase = 128;
    constexpr int getGsBase = 130;
    constexpr int setGsBase = 131;
    constexpr std::array<int, 2> xfpuStateOperations{11, 132};
    constexpr std::uint64_t userAddressEnd = 0x0000800000000000ull;
    constexpr std::array<int, 14> definedOperations{0, 1, 3, 4, 7, 8, 9, 10, 11, 128, 129, 130, 131, 132};
    if (std::find(definedOperations.begin(), definedOperations.end(), operation) == definedOperations.end()) {
        *__error_nid_postfix() = guestInvalid;
        return -1;
    }
    if (parameters == nullptr && std::find(xfpuStateOperations.begin(), xfpuStateOperations.end(), operation) != xfpuStateOperations.end()) {
        *__error_nid_postfix() = guestFault;
        return -1;
    }
    if (operation == i386GetLdt || operation == i386SetLdt) return SysarchFailure(guestInvalid);
    if (operation == i386GetIoperm || operation == i386SetIoperm) return IoPermission(operation, parameters);
    if (std::find(xfpuStateOperations.begin(), xfpuStateOperations.end(), operation) != xfpuStateOperations.end()) return ExtendedFpuState(operation, parameters);
    const bool i386 = operation == i386GetFsBase || operation == i386GetGsBase;
    if (!i386 && operation != getFsBase && operation != getGsBase && operation != setGsBase && operation != i386SetGsBase)
        NotImplemented_nid_no_patch(("sysarch: operation " + std::to_string(operation)).c_str());
#if (defined(__linux__) || defined(_WIN32) || defined(__APPLE__)) && defined(__x86_64__)
    if (parameters == nullptr) {
        *__error_nid_postfix() = guestFault;
        return -1;
    }
    std::uint64_t base = 0;
    if (operation == setGsBase || operation == i386SetGsBase) {
        std::uint32_t low = 0;
        if (operation == i386SetGsBase ? !GuestCopyIn_nid_no_patch(&low, parameters, sizeof(low))
                                       : !GuestCopyIn_nid_no_patch(&base, parameters, sizeof(base))) {
            *__error_nid_postfix() = guestFault;
            return -1;
        }
        if (operation == i386SetGsBase) base = low;
        if (base >= userAddressEnd) {
            *__error_nid_postfix() = guestInvalid;
            return -1;
        }
#if defined(_WIN32) || defined(__APPLE__)
        GuestGsSet_nid_no_patch(base);
#else
        if (::syscall(SYS_arch_prctl, ARCH_SET_GS, base) != 0) throw std::system_error(errno, std::generic_category(), "sysarch: setting the GS base");
#endif
        return 0;
    }
    const bool fs = operation == getFsBase || operation == i386GetFsBase;
#if defined(_WIN32) || defined(__APPLE__)
    if (fs) NotImplemented_nid_no_patch(("sysarch: operation " + std::to_string(operation)).c_str());
    base = GuestGsGet_nid_no_patch();
#else
    if (::syscall(SYS_arch_prctl, fs ? ARCH_GET_FS : ARCH_GET_GS, &base) != 0)
        throw std::system_error(errno, std::generic_category(), "sysarch: reading a segment base");
#endif
    if (i386) {
        const auto low = static_cast<std::uint32_t>(base);
        if (!GuestCopyOut_nid_no_patch(parameters, &low, sizeof(low))) {
            *__error_nid_postfix() = guestFault;
            return -1;
        }
        return 0;
    }
    if (!GuestCopyOut_nid_no_patch(parameters, &base, sizeof(base))) {
        *__error_nid_postfix() = guestFault;
        return -1;
    }
    return 0;
#else
    static_cast<void>(parameters);
    NotImplemented_nid_no_patch(("sysarch: operation " + std::to_string(operation)).c_str());
    return 0;
#endif
}

int APS5_VABI getrusage_nid_no_patch(int who, GuestResourceUsage* usage) {
    if (who != -1 && who != 0 && who != 1) {
        *__error_nid_postfix() = guestInvalid;
        return -1;
    }
    if (usage == nullptr) {
        *__error_nid_postfix() = guestFault;
        return -1;
    }
    GuestResourceUsage result{};
    if (who == -1) {
#ifdef _WIN32
        const auto times = GetReapedChildProcessTimes_nid_no_patch();
        result.ru_utime = TimevalFromHundredNanoseconds(times.user);
        result.ru_stime = TimevalFromHundredNanoseconds(times.kernel);
#else
        struct rusage native{};
        if (::getrusage(RUSAGE_CHILDREN, &native) != 0)
            throw std::system_error(errno, std::generic_category(), "getrusage: getrusage failed");
        result = ResourceUsage(native);
#endif
        if (!WriteGuest(usage, &result, sizeof(result))) {
            *__error_nid_postfix() = guestFault;
            return -1;
        }
        return 0;
    }
#ifdef _WIN32
    FILETIME creation{};
    FILETIME exitTime{};
    FILETIME kernel{};
    FILETIME user{};
    if (who == 0) {
        if (!GetProcessTimes(GetCurrentProcess(), &creation, &exitTime, &kernel, &user))
            throw std::system_error(GetLastError(), std::system_category(), "getrusage: GetProcessTimes failed");
    } else {
        if (!GetThreadTimes(GetCurrentThread(), &creation, &exitTime, &kernel, &user))
            throw std::system_error(GetLastError(), std::system_category(), "getrusage: GetThreadTimes failed");
    }
    const auto toMicros = [](const FILETIME& time) {
        return ((static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime) / 10ULL;
    };
    const auto userMicros = toMicros(user);
    const auto kernelMicros = toMicros(kernel);
    result.ru_utime.tv_sec = static_cast<std::int64_t>(userMicros / 1000000ULL);
    result.ru_utime.tv_usec = static_cast<std::int64_t>(userMicros % 1000000ULL);
    result.ru_stime.tv_sec = static_cast<std::int64_t>(kernelMicros / 1000000ULL);
    result.ru_stime.tv_usec = static_cast<std::int64_t>(kernelMicros % 1000000ULL);
    PROCESS_MEMORY_COUNTERS memory{};
    if (!GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory)))
        throw std::system_error(GetLastError(), std::system_category(), "getrusage: GetProcessMemoryInfo failed");
    result.ru_maxrss = static_cast<std::int64_t>(memory.PeakWorkingSetSize / 1024);
#else
    struct rusage native{};
#ifdef __APPLE__
    if (who == 0) {
        if (::getrusage(RUSAGE_SELF, &native) != 0)
            throw std::system_error(errno, std::generic_category(), "getrusage: getrusage failed");
    } else {
        thread_basic_info_data_t info{};
        mach_msg_type_number_t count = THREAD_BASIC_INFO_COUNT;
        const mach_port_t thread = mach_thread_self();
        const kern_return_t status = thread_info(thread, THREAD_BASIC_INFO, reinterpret_cast<thread_info_t>(&info), &count);
        mach_port_deallocate(mach_task_self(), thread);
        if (status != KERN_SUCCESS)
            throw std::runtime_error("getrusage: thread_info failed");
        native.ru_utime.tv_sec = info.user_time.seconds;
        native.ru_utime.tv_usec = info.user_time.microseconds;
        native.ru_stime.tv_sec = info.system_time.seconds;
        native.ru_stime.tv_usec = info.system_time.microseconds;
    }
#else
    if (::getrusage(who == 0 ? RUSAGE_SELF : RUSAGE_THREAD, &native) != 0)
        throw std::system_error(errno, std::generic_category(), "getrusage: getrusage failed");
#endif
    result = ResourceUsage(native);
#endif
    if (!WriteGuest(usage, &result, sizeof(result))) {
        *__error_nid_postfix() = guestFault;
        return -1;
    }
    return 0;
}
int APS5_VABI getrusage_nid_postfix(int who, GuestResourceUsage* usage) {
    return getrusage_nid_no_patch(who, usage);
}


int APS5_VABI getrlimit_nid_no_patch(int resource, GuestResourceLimit* limit) {
    if (resource < 0 || resource >= guestRlimitCount) {
        *__error_nid_postfix() = guestInvalid;
        return -1;
    }
    if (limit == nullptr) {
        *__error_nid_postfix() = guestFault;
        return -1;
    }
    GuestResourceLimit result{};
    switch (resource) {
    case guestRlimitData: {
#ifdef _WIN32
        const std::int64_t memory = hostMemoryLimit();
        result.rlim_cur = memory;
        result.rlim_max = memory;
#else
        rlimit native{};
        if (::getrlimit(RLIMIT_DATA, &native) != 0)
            throw std::system_error(errno, std::generic_category(), "getrlimit: getrlimit failed");
        result.rlim_cur = toGuestLimit(native.rlim_cur);
        result.rlim_max = toGuestLimit(native.rlim_max);
#endif
        break;
    }
    case guestRlimitNofile: {
        std::lock_guard lock(openFileLimitMutex);
        if (!guestOpenFileLimit) {
#ifdef _WIN32
            constexpr std::int64_t crtDescriptors = 8192;
            guestOpenFileLimit = GuestResourceLimit{crtDescriptors, crtDescriptors};
#else
            rlimit native{};
            if (::getrlimit(RLIMIT_NOFILE, &native) != 0)
                throw std::system_error(errno, std::generic_category(), "getrlimit: getrlimit failed");
            guestOpenFileLimit = GuestResourceLimit{toGuestLimit(native.rlim_cur), toGuestLimit(native.rlim_max)};
#endif
        }
        result = *guestOpenFileLimit;
        break;
    }
    case guestRlimitStack:
        result.rlim_cur = guestStackLimit;
        result.rlim_max = guestStackLimit;
        break;
    case guestRlimitNproc: {
        std::lock_guard lock(processLimitMutex);
        result = guestProcessResourceLimit;
        break;
    }
    case guestRlimitCore: {
        std::lock_guard lock(coreLimitMutex);
        result = guestCoreLimit;
        break;
    }
    case guestRlimitCpu:
    case guestRlimitFsize:
    case guestRlimitRss:
    case guestRlimitMemlock:
    case guestRlimitSbsize:
    case guestRlimitVmem:
    case guestRlimitNpts:
    case guestRlimitSwap:
    case guestRlimitKqueues:
    case guestRlimitUmtxp:
        result.rlim_cur = guestRlimitInfinity;
        result.rlim_max = guestRlimitInfinity;
        break;
    default:
        throw std::runtime_error("getrlimit: unsupported resource " + std::to_string(resource));
    }
    if (!WriteGuest(limit, &result, sizeof(result))) {
        *__error_nid_postfix() = guestFault;
        return -1;
    }
    return 0;
}
int APS5_VABI getrlimit_nid_postfix(int resource, GuestResourceLimit* limit) {
    return getrlimit_nid_no_patch(resource, limit);
}


int APS5_VABI getpriority_nid_no_patch(int which, int who) {
    if (which != guestPriorityProcess && which != guestPriorityGroup && which != guestPriorityUser) {
        *__error_nid_postfix() = guestInvalid;
        return -1;
    }
    const bool found = which == guestPriorityUser ? (who == 0 ? getuid_nid_postfix() : who) == getuid_nid_postfix()
                                                  : who == 0 || who == getpid_nid_postfix();
    if (!found) {
        *__error_nid_postfix() = guestNoProcess;
        return -1;
    }
    return 0;
}
int APS5_VABI getpriority_nid_postfix(int which, int who) {
    return getpriority_nid_no_patch(which, who);
}


int APS5_VABI setpriority_nid_no_patch(int which, int who, int niceval) {
    if (which != guestPriorityProcess && which != guestPriorityGroup && which != guestPriorityUser) {
        *__error_nid_postfix() = guestInvalid;
        return -1;
    }
    const bool found = which == guestPriorityUser ? (who == 0 ? getuid_nid_postfix() : who) == getuid_nid_postfix()
                                                  : who == 0 || who == getpid_nid_postfix();
    if (!found) {
        *__error_nid_postfix() = guestNoProcess;
        return -1;
    }
    if (niceval < 0) {
        *__error_nid_postfix() = guestAccess;
        return -1;
    }
    if (which == guestPriorityUser) {
        throw std::runtime_error("setpriority: setting the nice value of PRIO_USER to " + std::to_string(niceval) + " is not verified on the console");
    }
    return 0;
}
int APS5_VABI setpriority_nid_postfix(int which, int who, int niceval) {
    return setpriority_nid_no_patch(which, who, niceval);
}


int APS5_VABI getdtablesize_nid_no_patch(void) {
    GuestResourceLimit limit{};
    getrlimit_nid_postfix(guestRlimitNofile, &limit);

    constexpr std::int64_t ConsoleMaxFilesPerProc = 12555;
    std::int64_t tableSize = std::min(limit.rlim_cur, ConsoleMaxFilesPerProc);
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
    tableSize = std::min(tableSize, static_cast<std::int64_t>(::getdtablesize()));
#endif
    if (tableSize > std::numeric_limits<int>::max())
        return std::numeric_limits<int>::max();
    return static_cast<int>(tableSize);
}
int APS5_VABI getdtablesize_nid_postfix(void) {
    return getdtablesize_nid_no_patch();
}


int APS5_VABI sceKernelIsTrinityMode(void) {
    return 0;
}

int APS5_VABI sceKernelHasTrinityMode(void) {
    return 0;
}

void APS5_VABI sceKernelGetOperationMode(int* mode, int* submode) {
    if (!mode || !submode)
        throw std::invalid_argument("sceKernelGetOperationMode: null output");
    constexpr int guestMode = 2;
    constexpr int guestSubmode = 0;
    if (!GuestCopyOut_nid_no_patch(mode, &guestMode, sizeof(guestMode)) ||
        !GuestCopyOut_nid_no_patch(submode, &guestSubmode, sizeof(guestSubmode)))
        throw std::invalid_argument("sceKernelGetOperationMode: output is not writable");
}

int APS5_VABI seteuid_nid_no_patch(std::uint32_t euid) {
    if (euid != 0)
        throw std::runtime_error("seteuid: unsupported user id " + std::to_string(euid));
    return 0;
}
int APS5_VABI seteuid_nid_postfix(std::uint32_t euid) {
    return seteuid_nid_no_patch(euid);
}


int APS5_VABI setegid_nid_no_patch(std::uint32_t egid) {
    if (egid != 0)
        throw std::runtime_error("setegid: unsupported group id " + std::to_string(egid));
    return 0;
}
int APS5_VABI setegid_nid_postfix(std::uint32_t egid) {
    return setegid_nid_no_patch(egid);
}


int APS5_VABI setuid_nid_no_patch(std::uint32_t uid) {
    if (uid != 0)
        throw std::runtime_error("setuid: unsupported user id " + std::to_string(uid));
    return 0;
}
int APS5_VABI setuid_nid_postfix(std::uint32_t uid) {
    return setuid_nid_no_patch(uid);
}


int APS5_VABI setgid_nid_postfix(std::uint32_t gid) {
    if (gid != 0)
        throw std::runtime_error("setgid: unsupported group id " + std::to_string(gid));
    return 0;
}

int APS5_VABI setreuid_nid_no_patch(std::uint32_t ruid, std::uint32_t euid) {
    constexpr std::uint32_t unchanged = 0xffffffffu;
    if (ruid != 0 && ruid != unchanged)
        throw std::runtime_error("setreuid: unsupported real user id " + std::to_string(ruid));
    if (euid != 0 && euid != unchanged)
        throw std::runtime_error("setreuid: unsupported effective user id " + std::to_string(euid));
    return 0;
}
int APS5_VABI setreuid_nid_postfix(std::uint32_t ruid, std::uint32_t euid) {
    return setreuid_nid_no_patch(ruid, euid);
}


int APS5_VABI setregid_nid_no_patch(std::uint32_t rgid, std::uint32_t egid) {
    constexpr std::uint32_t unchanged = 0xffffffffu;
    if (rgid != 0 && rgid != unchanged)
        throw std::runtime_error("setregid: unsupported real group id " + std::to_string(rgid));
    if (egid != 0 && egid != unchanged)
        throw std::runtime_error("setregid: unsupported effective group id " + std::to_string(egid));
    return 0;
}
int APS5_VABI setregid_nid_postfix(std::uint32_t rgid, std::uint32_t egid) {
    return setregid_nid_no_patch(rgid, egid);
}


int APS5_VABI setresuid_nid_postfix(std::uint32_t ruid, std::uint32_t euid, std::uint32_t suid) {
    constexpr std::uint32_t unchanged = 0xffffffffu;
    if (ruid != 0 && ruid != unchanged)
        throw std::runtime_error("setresuid: unsupported real user id " + std::to_string(ruid));
    if (euid != 0 && euid != unchanged)
        throw std::runtime_error("setresuid: unsupported effective user id " + std::to_string(euid));
    if (suid != 0 && suid != unchanged)
        throw std::runtime_error("setresuid: unsupported saved user id " + std::to_string(suid));
    return 0;
}

int APS5_VABI setresgid_nid_postfix(std::uint32_t rgid, std::uint32_t egid, std::uint32_t sgid) {
    constexpr std::uint32_t unchanged = 0xffffffffu;
    if (rgid != 0 && rgid != unchanged)
        throw std::runtime_error("setresgid: unsupported real group id " + std::to_string(rgid));
    if (egid != 0 && egid != unchanged)
        throw std::runtime_error("setresgid: unsupported effective group id " + std::to_string(egid));
    if (sgid != 0 && sgid != unchanged)
        throw std::runtime_error("setresgid: unsupported saved group id " + std::to_string(sgid));
    return 0;
}

int APS5_VABI setgroups_nid_no_patch(int count, const std::uint32_t* groups) {
    if (static_cast<std::uint32_t>(count) > static_cast<std::uint32_t>(freebsdGroupsMax) + 1) {
        *__error_nid_postfix() = errnoInvalidArgument;
        return -1;
    }
    if (count > 0 && groups == nullptr) {
        *__error_nid_postfix() = errnoBadAddress;
        return -1;
    }
    std::vector<std::uint32_t> requested;
    if (count > 0) {
        requested.resize(static_cast<std::size_t>(count));
        if (!ReadGuest(requested.data(), groups, requested.size() * sizeof(requested[0]))) {
            *__error_nid_postfix() = errnoBadAddress;
            return -1;
        }
    }
    if (count > 0 && requested[0] != 0)
        throw std::runtime_error("setgroups: unsupported effective group id " + std::to_string(requested[0]));
    std::lock_guard lock(supplementaryGroupsMutex);
    if (count == 0) {
        supplementaryGroups.resize(1);
        return 0;
    }
    supplementaryGroups.swap(requested);
    return 0;
}
int APS5_VABI setgroups_nid_postfix(int count, const std::uint32_t* groups) {
    return setgroups_nid_no_patch(count, groups);
}


int APS5_VABI getgroups_nid_no_patch(int capacity, std::uint32_t* groups) {
    std::lock_guard lock(supplementaryGroupsMutex);
    const int count = static_cast<int>(supplementaryGroups.size());
    const auto size = static_cast<std::uint32_t>(capacity);
    if (size == 0) return count;
    if (size < static_cast<std::uint32_t>(count)) {
        *__error_nid_postfix() = errnoInvalidArgument;
        return -1;
    }
    if (groups == nullptr) {
        *__error_nid_postfix() = errnoBadAddress;
        return -1;
    }
    if (!WriteGuest(groups, supplementaryGroups.data(), supplementaryGroups.size() * sizeof(supplementaryGroups[0]))) {
        *__error_nid_postfix() = errnoBadAddress;
        return -1;
    }
    return count;
}
int APS5_VABI getgroups_nid_postfix(int capacity, std::uint32_t* groups) {
    return getgroups_nid_no_patch(capacity, groups);
}


}

namespace {

struct ProgramNameRegistration {
    ProgramNameRegistration() { LibcRegisterProgramName_nid_no_patch(&__progname_nid_postfix); }
    ~ProgramNameRegistration() { LibcRegisterProgramName_nid_no_patch(nullptr); }
    ProgramNameRegistration(const ProgramNameRegistration&) = delete;
    ProgramNameRegistration& operator=(const ProgramNameRegistration&) = delete;
};

const ProgramNameRegistration programNameRegistration;

}
