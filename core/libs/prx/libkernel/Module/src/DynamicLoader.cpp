#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libkernel/Module/ModuleArgs.hpp"
#include "prx/libkernel/Pthread/include/Cancel.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"
#include <nid/NidCompute.hpp>
#include <algorithm>
#include <filesystem>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <limits>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <stdexcept>
#include <system_error>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <mach-o/loader.h>
#else
#include <link.h>
#ifdef __linux__
#include <climits>
#include <unistd.h>
#endif
#endif
#endif
#include "prx/libc/include/HostThreadLocal.hpp"

#ifdef _WIN32
extern "C" void ForgetUnloadedUnwindImages_nid_no_patch();
extern "C" void RefreshRaiseImages_nid_no_patch();
#endif

namespace {
#if defined(__linux__) || defined(_WIN32)
struct WaitStateLock {
    std::mutex& mutex;
#ifndef _WIN32
    std::optional<TimedWait::DeliveryDeferral> deferral{};
#endif

    void lock() {
#ifndef _WIN32
        deferral.emplace();
#endif
        mutex.lock();
    }

    void unlock() {
        mutex.unlock();
#ifndef _WIN32
        deferral.reset();
        TimedWait::DeliverDeferred();
#endif
    }
};
#endif

struct LoaderErrorTag;
std::string& LoaderError() {
    return HostThreadLocal<std::string, LoaderErrorTag>();
}
thread_local bool pendingError = false;
void Error(const char* message) {
    LoaderError() = message;
    pendingError = true;
}
struct ModulePaths {
    std::filesystem::path source;
    std::filesystem::path resolved;
};

ModulePaths ResolveModulePaths(const char* path) {
    ModulePaths paths{ResolveModuleSourcePath_nid_no_patch(path)};
    paths.resolved = ResolvePreferredModulePath_nid_no_patch(path);
    if (paths.resolved == paths.source) paths.resolved = RelinkedModulePath_nid_no_patch(paths.source);
    std::error_code error;
    if (std::filesystem::is_regular_file(paths.resolved, error) || std::string_view(path).find_first_of("/\\") != std::string_view::npos) return paths;
    try {
        const auto appGuest = "/app0/" + std::string(path);
        ModulePaths app{ResolveModuleSourcePath_nid_no_patch(appGuest.c_str())};
        app.resolved = ResolvePreferredModulePath_nid_no_patch(appGuest.c_str());
        if (app.resolved == app.source) app.resolved = RelinkedModulePath_nid_no_patch(app.source);
        return std::filesystem::is_regular_file(app.resolved, error) ? app : paths;
    } catch (const std::filesystem::filesystem_error&) {
        return paths;
    }
}

void LoadFailure(const std::filesystem::path& source, const std::filesystem::path& resolved, const std::string& reason) {
    std::error_code status;
    const auto message = resolved == source && std::filesystem::is_regular_file(source, status)
        ? "dlopen: " + source.string() + " was not relinked: no " + source.filename().string() + ".guest.prx was found (" + reason +
            "); relink its directory with the relinker's --module-dir <dir> option"
        : "dlopen: cannot load " + resolved.string() + " (" + reason + ")";
    Error(message.c_str());
    static std::mutex reportedLock;
    static std::set<std::filesystem::path> reported;
    std::lock_guard lock(reportedLock);
    if (reported.insert(resolved).second) std::fprintf(stderr, "[module] %s\n", message.c_str());
}

void NotLoaded(const std::filesystem::path& resolved) {
    std::error_code status;
    if (!std::filesystem::is_regular_file(resolved, status)) Error(("dlopen: " + resolved.string() + " was not found").c_str());
}
#ifdef _WIN32
HMODULE LoadWithoutErrorDialog(const std::filesystem::path& path) {
    const auto mode = GetThreadErrorMode();
    SetThreadErrorMode(mode | SEM_FAILCRITICALERRORS, nullptr);
    const auto loaded = LoadLibraryExW(path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    const auto error = GetLastError();
    SetThreadErrorMode(mode, nullptr);
    if (loaded != nullptr) RefreshRaiseImages_nid_no_patch();
    SetLastError(error);
    return loaded;
}

HMODULE LoadedModule(const std::filesystem::path& path) {
    HMODULE loaded = nullptr;
    const auto name = path.has_parent_path() ? std::filesystem::absolute(path) : path;
    return GetModuleHandleExW(0, name.c_str(), &loaded) ? loaded : nullptr;
}
#endif
struct Module {
    void* native = nullptr;
    bool owned = true;
    bool global = false;
#ifdef _WIN32
    std::uintptr_t globalOrder = 0;
#endif
#ifdef __APPLE__
    const void* image = nullptr;
    const void* loadBias = nullptr;
#endif
    ~Module() {
        if (owned && native) {
#ifdef _WIN32
            FreeLibrary(static_cast<HMODULE>(native));
            ForgetUnloadedUnwindImages_nid_no_patch();
            RefreshRaiseImages_nid_no_patch();
#else
            ::dlclose(native);
#endif
        }
    }
};
std::mutex modulesMutex;
std::map<std::uintptr_t, std::shared_ptr<Module>> modules;
std::uintptr_t nextHandle = 0x20000000;
std::map<const void*, std::uintptr_t> imageIds;
std::set<const void*> residentImages;
void* Symbol(Module& module, const char* name) {
#ifdef _WIN32
    return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(module.native), name));
#else
    return ::dlsym(module.native, name);
#endif
}
#ifdef __APPLE__
bool FromGuestModule(void* address) {
    Dl_info info{};
    if (address == nullptr || !::dladdr(address, &info) || info.dli_fname == nullptr || info.dli_fbase == nullptr) return false;
    if (static_cast<const mach_header_64*>(info.dli_fbase)->filetype == MH_EXECUTE) return true;
    const std::string path(info.dli_fname);
    return path.ends_with(".prx");
}

void FindImage(Module& module, bool mainProgram) {
    for (std::uint32_t index = 0; index < _dyld_image_count() && module.image == nullptr; ++index) {
        const auto* header = reinterpret_cast<const mach_header_64*>(_dyld_get_image_header(index));
        if (header == nullptr) continue;
        if (mainProgram) {
            if (header->filetype == MH_EXECUTE) module.image = header;
            continue;
        }
        void* loaded = ::dlopen(_dyld_get_image_name(index), RTLD_LAZY | RTLD_NOLOAD);
        if (loaded == nullptr) continue;
        if (loaded == module.native) module.image = header;
        ::dlclose(loaded);
    }
    module.loadBias = module.image;
    unsigned long size = 0;
    const auto* meta = module.image ? getsectiondata(static_cast<const mach_header_64*>(module.image), "__APS5DATA", "__meta", &size) : nullptr;
    std::uint64_t version = 0;
    if (meta != nullptr && size >= 0x60 && (std::memcpy(&version, meta, sizeof(version)), version == 2)) {
        std::uint64_t loadBias = 0;
        std::memcpy(&loadBias, meta + 0x08, sizeof(loadBias));
        module.loadBias = reinterpret_cast<const void*>(static_cast<std::uintptr_t>(loadBias));
    }
}

bool HiddenImage(const void* image) {
    if (image == nullptr || static_cast<const mach_header_64*>(image)->filetype == MH_EXECUTE) return false;
    bool local = false;
    for (const auto& [key, module] : modules) {
        if (module->image != image) continue;
        if (module->global) return false;
        local = true;
    }
    return local;
}

void* DefaultScopeSymbol(const char* symbolName) {
    auto* result = ::dlsym(RTLD_DEFAULT, symbolName);
    if (!FromGuestModule(result)) return nullptr;
    Dl_info info{};
    if (!::dladdr(result, &info) || info.dli_fbase == nullptr) return result;
    std::lock_guard lock(modulesMutex);
    return HiddenImage(info.dli_fbase) ? nullptr : result;
}
#elif !defined(_WIN32)
const link_map* MainProgramMap() {
    static const link_map* const map = [] {
        void* handle = ::dlopen(nullptr, RTLD_LAZY);
        link_map* found = nullptr;
        const bool resolved = handle != nullptr && ::dlinfo(handle, RTLD_DI_LINKMAP, &found) == 0 && found != nullptr;
        if (handle != nullptr) ::dlclose(handle);
        if (!resolved) throw std::runtime_error("dlsym: cannot find the link map of the main program");
        return found;
    }();
    return map;
}

bool FromGuestModule(void* address) {
    Dl_info info{};
    link_map* image = nullptr;
    if (address == nullptr || !::dladdr1(address, &info, reinterpret_cast<void**>(&image), RTLD_DL_LINKMAP) || info.dli_fname == nullptr || image == nullptr) return false;
    if (image == MainProgramMap()) return true;
    const std::string path(info.dli_fname);
    return path.ends_with(".prx");
}

void* DefaultScopeSymbol(const char* symbolName) {
    auto* result = ::dlsym(RTLD_DEFAULT, symbolName);
    return FromGuestModule(result) ? result : nullptr;
}
#endif

void* FindSymbol(Module& module, const char* name) {
    if (auto* symbol = Symbol(module, name)) return symbol;
    const auto nid = Nid::ComputeNid(name, "");
#ifdef _WIN32
    return Symbol(module, nid.c_str());
#else
    if (auto* symbol = Symbol(module, nid.c_str())) return symbol;
    constexpr char guestSuffix[] = "#guest";
    if (auto* symbol = Symbol(module, (std::string(name) + guestSuffix).c_str())) return symbol;
    return Symbol(module, (nid + guestSuffix).c_str());
#endif
}
}

extern "C" {
char* APS5_VABI dlerror_nid_postfix() {
    if (!pendingError) return nullptr;
    pendingError = false;
    return LoaderError().data();
}
#ifdef __linux__
struct LinuxInitContext {
    std::uint64_t* table;
    std::mutex* lock;
    TimedWait::Condition* changed;
};

static void APS5_VABI ResetLinuxInit(void* raw) {
    auto* context = static_cast<LinuxInitContext*>(raw);
    TimedWait::DeliveryDeferral deferral;
    {
        std::lock_guard guard(*context->lock);
        context->table[6] = 3;
        context->table[7] = 0;
    }
    context->changed->NotifyAll();
}

static std::vector<std::string> LinuxDeferredDependencies(const std::uint64_t* table) {
    constexpr std::uint32_t dependenciesMagic = 0x44504541;
    constexpr std::uint32_t maximumDependencies = 4096;
    std::vector<std::string> names;
    const auto* cursor = reinterpret_cast<const char*>(table + 8 + table[4] + table[5]);
    std::uint32_t header[2];
    std::memcpy(header, cursor, sizeof(header));
    if (header[0] != dependenciesMagic || header[1] == 0 || header[1] > maximumDependencies) return names;
    cursor += sizeof(header);
    for (std::uint32_t index = 0; index < header[1]; ++index) {
        names.emplace_back(cursor);
        cursor += names.back().size() + 1;
    }
    return names;
}

static void InitializeLinuxGuestModule(void* native) {
    auto* table = static_cast<std::uint64_t*>(::dlsym(native, "__aps5_guest_lifecycle_nid_no_patch"));
    if (!table) return;
    link_map* requested = nullptr;
    link_map* owner = nullptr;
    Dl_info info{};
    if (::dlinfo(native, RTLD_DI_LINKMAP, &requested) != 0 || requested == nullptr ||
        !::dladdr1(table, &info, reinterpret_cast<void**>(&owner), RTLD_DL_LINKMAP) || owner == nullptr)
        throw std::runtime_error("dlopen: cannot identify guest lifecycle metadata owner");
    if (owner != requested) return;
    if (table[0] != 0x415053354c494658ull) throw std::runtime_error("dlopen: unsupported guest lifecycle metadata");
    using Entry = int (APS5_VABI *)(std::size_t, const void*, void*);
    using Initializer = void (APS5_VABI *)(int, char**, char**);
    struct ResolvingStorage {};
    auto& resolving = HostThreadLocal<std::vector<const std::uint64_t*>, ResolvingStorage>();
    if (std::find(resolving.begin(), resolving.end(), table) != resolving.end()) return;
    static std::mutex initializedLock;
    static TimedWait::Condition initializedChanged;
    {
        WaitStateLock stateLock{initializedLock};
        std::lock_guard started(stateLock);
        if (table[6] == 2) return;
    }
    if (const auto names = LinuxDeferredDependencies(table); !names.empty()) {
        char origin[PATH_MAX] = {};
        if (::dlinfo(native, RTLD_DI_ORIGIN, origin) != 0) throw std::runtime_error("dlopen: cannot find the directory of a deferred guest module");
        auto* pendingArgs = const_cast<PendingModuleArgs*>(static_cast<const PendingModuleArgs*>(__aps5_get_pending_module_args_nid_no_patch()));
        const auto initiating = *pendingArgs;
        resolving.push_back(table);
        try {
            for (const auto& name : names) {
                const auto path = std::string(origin) + "/" + name;
                void* dependency = ::dlopen(path.c_str(), RTLD_LAZY | RTLD_NOLOAD);
                if (!dependency) throw std::runtime_error("dlopen: deferred dependency " + path + " of " + requested->l_name + " is not mapped");
                try {
                    InitializeLinuxGuestModule(dependency);
                } catch (...) {
                    ::dlclose(dependency);
                    throw;
                }
                ::dlclose(dependency);
                *pendingArgs = initiating;
            }
        } catch (...) {
            *pendingArgs = initiating;
            resolving.pop_back();
            throw;
        }
        resolving.pop_back();
        __aps5_set_module_init_result_nid_no_patch(0);
    }
    const auto thread = static_cast<std::uint64_t>(::gettid());
    WaitStateLock stateLock{initializedLock};
    std::unique_lock lock(stateLock);
    while (table[6] == 1) {
        if (table[7] == thread) return;
        initializedChanged.Wait(lock);
    }
    if (table[6] == 2) return;
    if (table[6] != 0) throw std::runtime_error("dlopen: deferred guest initialization failed or finalized");
    table[6] = 1;
    table[7] = thread;
    LinuxInitContext initContext{table, &initializedLock, &initializedChanged};
    CleanupHandler cleanup{};
    void* const mark = ThreadCancel::CleanupMark();
    __pthread_cleanup_push_imp_nid_postfix(ResetLinuxInit, &initContext, &cleanup);
    lock.unlock();
    const auto finish = [&](std::uint64_t state) {
        {
            TimedWait::DeliveryDeferral deferral;
            ThreadCancel::CleanupRestore(mark);
            {
                std::lock_guard guard(initializedLock);
                table[6] = state;
                table[7] = 0;
            }
            initializedChanged.NotifyAll();
        }
        TimedWait::DeliverDeferred();
    };
    try {
        const auto pending = *static_cast<const PendingModuleArgs*>(__aps5_get_pending_module_args_nid_no_patch());
        const int result = table[2] == 0 ? 0 : reinterpret_cast<Entry>(table[2])(pending.args, pending.argp, nullptr);
        for (std::uint64_t index = 0; index < table[4]; ++index) {
            const auto initializer = *reinterpret_cast<Initializer*>(table[8 + index]);
            if (initializer) initializer(0, nullptr, nullptr);
        }
        __aps5_set_module_init_result_nid_no_patch(result);
    } catch (...) {
        finish(3);
        throw;
    }
    finish(2);
}
#endif
#ifdef _WIN32
static std::mutex initializedLock;
static TimedWait::Condition initializedChanged;

struct WindowsSweepContext {
    int* state;
    DWORD* owner;
};

static void APS5_VABI ResetWindowsSweep(void* raw) {
    auto* context = static_cast<WindowsSweepContext*>(raw);
    {
        std::lock_guard lock(initializedLock);
        *context->state = 0;
        *context->owner = 0;
    }
    initializedChanged.NotifyAll();
}

struct WindowsInitContext {
    std::uint32_t* table;
    DWORD protection;
    std::uint32_t initializing;
};

static void APS5_VABI ResetWindowsInit(void* raw) {
    auto* context = static_cast<WindowsInitContext*>(raw);
    {
        std::lock_guard lock(initializedLock);
        context->table[0] = 0;
        context->table[1] = context->initializing;
        DWORD previous = 0;
        VirtualProtect(context->table, 2 * sizeof(*context->table), context->protection, &previous);
    }
    initializedChanged.NotifyAll();
}

static void InitializeDeferredModule(HMODULE native, const std::string& reason = {});

struct DeferredLists {
    std::vector<std::string> dependencies;
    std::vector<std::string> sweep;
};

static DeferredLists DeferredListNames(const std::uint32_t* table) {
    constexpr auto initializing = std::numeric_limits<std::uint32_t>::max();
    constexpr std::uint32_t dependenciesMagic = 0x44504541;
    constexpr std::uint32_t sweepMagic = 0x57534550;
    constexpr std::uint32_t maximumDependencies = 4096;
    DeferredLists lists;
    const auto count = table[1];
    if (count == initializing) return lists;
    const auto* cursor = reinterpret_cast<const char*>(table + 2 + count);
    for (int block = 0; block < 2; ++block) {
        std::uint32_t header[2];
        std::memcpy(header, cursor, sizeof(header));
        if ((header[0] != dependenciesMagic && header[0] != sweepMagic) || header[1] == 0 || header[1] > maximumDependencies) break;
        auto& names = header[0] == dependenciesMagic ? lists.dependencies : lists.sweep;
        cursor += sizeof(header);
        for (std::uint32_t index = 0; index < header[1]; ++index) {
            names.emplace_back(cursor);
            cursor += names.back().size() + 1;
        }
    }
    return lists;
}

static std::string ModuleFileName(HMODULE module) {
    char buffer[MAX_PATH] = {};
    const auto length = GetModuleFileNameA(module, buffer, MAX_PATH);
    return std::string(buffer, length < MAX_PATH ? length : 0);
}

static void InitializeDeferredModule(HMODULE native, const std::string& reason) {
    using Entry = int (APS5_VABI *)(std::size_t, const void*, void*);
    using Initializer = void (APS5_VABI *)(int, char**, char**);
    constexpr auto initializing = std::numeric_limits<std::uint32_t>::max();
    static int sweepState = 0;
    static DWORD sweepOwner = 0;
    struct ResolvingStorage {};
    struct StartedResultsStorage {};
    auto& resolving = HostThreadLocal<std::vector<HMODULE>, ResolvingStorage>();
    auto& startedResults = HostThreadLocal<std::map<HMODULE, int>, StartedResultsStorage>();
    thread_local int depth = 0;
    struct Depth {
        int& value;
        std::map<HMODULE, int>& results;
        Depth(int& counter, std::map<HMODULE, int>& stored) : value(counter), results(stored) { ++value; }
        ~Depth() { if (--value == 0) results.clear(); }
    } scope(depth, startedResults);
    if (std::find(resolving.begin(), resolving.end(), native) != resolving.end()) return;
    auto* table = reinterpret_cast<std::uint32_t*>(GetProcAddress(native, "__aps5_guest_initialize"));
    if (!table) return;
    DeferredLists lists;
    {
        std::lock_guard lock(initializedLock);
        lists = DeferredListNames(table);
    }
    auto* pendingArgs = const_cast<PendingModuleArgs*>(static_cast<const PendingModuleArgs*>(__aps5_get_pending_module_args_nid_no_patch()));
    const auto initiating = *pendingArgs;
    const auto startAll = [&](const std::vector<std::string>& names, const std::string& why, const char* kind, const bool sweeping) {
        if (!sweeping) resolving.push_back(native);
        try {
            for (const auto& name : names) {
                if (const auto dependency = GetModuleHandleA(name.c_str()); dependency && sweeping) {
                    try {
                        InitializeDeferredModule(dependency, why);
                    } catch (const std::exception& error) {
                        std::fprintf(stderr, "[module] deferred sweep: %s failed: %s\n", name.c_str(), error.what());
                    } catch (...) {
                        std::fprintf(stderr, "[module] deferred sweep: %s failed: unknown exception\n", name.c_str());
                    }
                } else if (dependency && dependency != native) InitializeDeferredModule(dependency, why);
                else if (!dependency) std::fprintf(stderr, "[module] deferred %s %s of %s is not mapped and is not started\n", kind, name.c_str(), ModuleFileName(native).c_str());
                *pendingArgs = initiating;
            }
        } catch (...) {
            *pendingArgs = initiating;
            if (!sweeping) resolving.pop_back();
            throw;
        }
        if (!sweeping) resolving.pop_back();
        __aps5_set_module_init_result_nid_no_patch(0);
    };
    static std::vector<std::string> skippedSweep;
    if (reason.empty() && initiating.argp == nullptr && !lists.sweep.empty()) {
        std::lock_guard lock(initializedLock);
        if (sweepState == 0 && skippedSweep.empty()) skippedSweep = lists.sweep;
    } else if (reason.empty() && initiating.argp != nullptr && lists.sweep.empty()) {
        std::lock_guard lock(initializedLock);
        if (sweepState == 0) lists.sweep = skippedSweep;
    }
    WindowsSweepContext sweepContext{&sweepState, &sweepOwner};
    CleanupHandler sweepCleanup{};
    void* sweepMark = nullptr;
    bool sweeping = false;
    if (reason.empty() && !lists.sweep.empty() && initiating.argp != nullptr) {
        const auto thread = GetCurrentThreadId();
        std::unique_lock lock(initializedLock);
        while (sweepState == 1 && sweepOwner != thread) initializedChanged.Wait(lock);
        if (sweepState == 0) {
            sweepState = 1;
            sweepOwner = thread;
            sweeping = true;
            sweepMark = ThreadCancel::CleanupMark();
            __pthread_cleanup_push_imp_nid_postfix(ResetWindowsSweep, &sweepContext, &sweepCleanup);
        }
    }
    if (sweeping) {
        const auto finishSweep = [&](const int state) {
            ThreadCancel::CleanupRestore(sweepMark);
            {
                std::lock_guard lock(initializedLock);
                sweepState = state;
                sweepOwner = 0;
            }
            initializedChanged.NotifyAll();
        };
        try {
            std::string listed;
            for (const auto& name : lists.sweep) listed += " " + name;
            const auto trigger = ModuleFileName(native);
            std::fprintf(stderr, "[module] deferred sweep at the first load of %s, starting what other modules depend on:%s\n", trigger.c_str(), listed.c_str());
            startAll(lists.sweep, "swept at the first load of " + trigger, "sweep module", true);
        } catch (...) {
            finishSweep(0);
            throw;
        }
        finishSweep(2);
    }
    if (!lists.dependencies.empty()) startAll(lists.dependencies, "needed by " + ModuleFileName(native), "dependency", false);
    const auto owner = GetCurrentThreadId();
    std::unique_lock lock(initializedLock);
    while (table[1] == initializing) {
        if (table[0] == 0) throw std::runtime_error("dlopen: deferred module initialization failed");
        if (table[0] == owner) return;
        initializedChanged.Wait(lock);
    }
    const auto entry = table[0];
    const auto count = table[1];
    if (entry == 0 && count == 0) {
        if (reason.empty()) {
            if (const auto started = startedResults.find(native); started != startedResults.end()) {
                __aps5_set_module_init_result_nid_no_patch(started->second);
                startedResults.erase(started);
            }
        }
        return;
    }
    DWORD protection = 0;
    if (!VirtualProtect(table, 2 * sizeof(*table), PAGE_READWRITE, &protection))
        throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "open deferred module initialization metadata");
    table[0] = owner;
    table[1] = initializing;
    WindowsInitContext initContext{table, protection, initializing};
    CleanupHandler initCleanup{};
    void* const initMark = ThreadCancel::CleanupMark();
    __pthread_cleanup_push_imp_nid_postfix(ResetWindowsInit, &initContext, &initCleanup);
    lock.unlock();
    const auto finish = [&](bool succeeded) {
        ThreadCancel::CleanupRestore(initMark);
        DWORD error = ERROR_SUCCESS;
        bool restored = false;
        {
            std::lock_guard guard(initializedLock);
            table[0] = 0;
            table[1] = succeeded ? 0 : initializing;
            DWORD previous = 0;
            restored = VirtualProtect(table, 2 * sizeof(*table), protection, &previous) != 0;
            error = restored ? ERROR_SUCCESS : GetLastError();
            if (!restored) table[1] = initializing;
        }
        initializedChanged.NotifyAll();
        if (!restored) throw std::system_error(static_cast<int>(error), std::system_category(), "restore deferred module initialization metadata");
    };
    try {
        std::fprintf(stderr, "[module] deferred start %s (%s)\n", ModuleFileName(native).c_str(), reason.empty() ? "loaded by the title" : reason.c_str());
        auto* base = reinterpret_cast<std::uint8_t*>(native);
        const auto* pending = static_cast<const PendingModuleArgs*>(__aps5_get_pending_module_args_nid_no_patch());
        if (entry != 0) {
            const int result = reinterpret_cast<Entry>(base + entry)(pending->args, pending->argp, nullptr);
            __aps5_set_module_init_result_nid_no_patch(result);
            if (!reason.empty()) startedResults[native] = result;
        }
        for (std::uint32_t index = 0; index < count; ++index) {
            const auto initializer = *reinterpret_cast<Initializer*>(base + table[2 + index]);
            if (initializer) initializer(0, nullptr, nullptr);
        }
    } catch (...) {
        finish(false);
        throw;
    }
    finish(true);
}
#endif

void* APS5_VABI dlopen_nid_postfix(const char* path, int flags) {
    if ((flags & ~0x3103) || (flags & 3) == 0 || (flags & 3) == 3) {
        Error("dlopen: unsupported flags"); return nullptr;
    }
    const bool noDelete = (flags & 0x1000) != 0;
    const bool noLoad = (flags & 0x2000) != 0;
    try {
        auto module = std::make_shared<Module>();
        module->global = (flags & 0x100) != 0 || !path;
        std::string guestPath;
        if (path != nullptr) {
            if (CopyGuestPath_nid_no_patch(path, guestPath) != 0) {
                Error("dlopen: invalid module path");
                return nullptr;
            }
            path = guestPath.c_str();
        }
#ifdef _WIN32
        if (!path) {
            module->native = GetModuleHandleW(nullptr);
            module->owned = false;
        } else {
            if (!*path) { Error("dlopen: empty module path"); return nullptr; }
            const auto [source, resolved] = ResolveModulePaths(path);
            module->native = noLoad ? LoadedModule(resolved) : LoadWithoutErrorDialog(resolved);
            if (!module->native) {
                if (noLoad) { NotLoaded(resolved); return nullptr; }
                const auto error = GetLastError();
                LoadFailure(source, resolved, "Windows loader error " + std::to_string(error));
                return nullptr;
            }
            if (noDelete) {
                HMODULE pinned = nullptr;
                const DWORD pin = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN;
                if (!GetModuleHandleExW(pin, static_cast<LPCWSTR>(module->native), &pinned)) {
                    const auto error = GetLastError();
                    Error(("dlopen: cannot pin " + resolved.string() + " (Windows loader error " + std::to_string(error) + ")").c_str());
                    return nullptr;
                }
            }
            InitializeDeferredModule(static_cast<HMODULE>(module->native));
        }
        if (!module->native) {
            char message[128];
            std::snprintf(message, sizeof(message), "dlopen: Windows loader error %lu (module must be host-compatible)", GetLastError());
            Error(message); return nullptr;
        }
#else
        const auto [source, resolved] = path ? ResolveModulePaths(path) : ModulePaths{};
        const int nativeFlags = ((flags & 3) == 1 ? RTLD_LAZY : RTLD_NOW) | (noDelete ? RTLD_NODELETE : 0) | (noLoad ? RTLD_NOLOAD : 0) |
#ifdef __APPLE__
            RTLD_GLOBAL;
#else
            ((flags & 0x100) ? RTLD_GLOBAL : RTLD_LOCAL);
#endif
        module->native = ::dlopen(path ? resolved.c_str() : nullptr, nativeFlags);
        if (!module->native) {
            if (path && noLoad) NotLoaded(resolved);
            else if (path) LoadFailure(source, resolved, ::dlerror()); else Error(::dlerror());
            return nullptr;
        }
        module->owned = path != nullptr;
#ifdef __linux__
        if (path) InitializeLinuxGuestModule(module->native);
#endif
#ifdef __APPLE__
        if (path && noDelete) static_cast<void>(::dlopen(resolved.c_str(), RTLD_NOLOAD | RTLD_NOW | RTLD_GLOBAL));
        FindImage(*module, path == nullptr);
#endif
#endif
        std::lock_guard lock(modulesMutex);
        const auto handle = nextHandle++;
#ifdef _WIN32
        module->globalOrder = module->global ? handle : 0;
        for (const auto& [key, entry] : modules) {
            if (entry->native == module->native && entry->globalOrder != 0 &&
                (module->globalOrder == 0 || entry->globalOrder < module->globalOrder)) module->globalOrder = entry->globalOrder;
        }
#endif
        modules.emplace(handle, module);
        if (noDelete && module->owned) residentImages.insert(module->native);
#ifdef _WIN32
        for (const auto& [key, entry] : modules) {
            if (entry->native != module->native) continue;
            entry->global = module->globalOrder != 0;
            entry->globalOrder = module->globalOrder;
        }
#endif
        return reinterpret_cast<void*>(handle);
    } catch (const std::exception& error) { Error(error.what()); return nullptr; }
}
void* APS5_VABI dlsym_nid_postfix(void* handle, const char* guestName) {
    std::string copied;
    if (guestName && CopyGuestString_nid_no_patch(guestName, 65536, copied) != 0) { Error("dlsym: unreadable symbol name"); return nullptr; }
    const char* const name = guestName ? copied.c_str() : nullptr;
    if (!name || !*name) { Error("dlsym: empty symbol name"); return nullptr; }
    try {
        std::vector<std::shared_ptr<Module>> search;
        bool defaultScope = handle == nullptr || handle == reinterpret_cast<void*>(static_cast<std::intptr_t>(-2));
        {
            std::lock_guard lock(modulesMutex);
#ifdef __APPLE__
            if (!defaultScope) {
                auto found = modules.find(reinterpret_cast<std::uintptr_t>(handle));
                defaultScope = found != modules.end() && found->second->image != nullptr &&
                    static_cast<const mach_header_64*>(found->second->image)->filetype == MH_EXECUTE;
            }
#endif
            if (defaultScope) {
                for (const auto& [key, module] : modules) if (module->global) search.push_back(module);
#ifdef _WIN32
                std::sort(search.begin(), search.end(), [](const auto& left, const auto& right) { return left->globalOrder < right->globalOrder; });
                search.erase(std::unique(search.begin(), search.end(), [](const auto& left, const auto& right) { return left->native == right->native; }), search.end());
#endif
            } else {
                auto found = modules.find(reinterpret_cast<std::uintptr_t>(handle));
                if (found == modules.end()) { Error("dlsym: invalid or unsupported module handle"); return nullptr; }
                search.push_back(found->second);
            }
        }
        for (const auto& module : search) if (auto* result = FindSymbol(*module, name)) return result;
#ifndef _WIN32
        if (defaultScope) {
            if (auto* result = DefaultScopeSymbol(name)) return result;
            const auto nid = Nid::ComputeNid(name, "");
            if (auto* result = DefaultScopeSymbol(nid.c_str())) return result;
            if (auto* result = DefaultScopeSymbol((std::string(name) + "#guest").c_str())) return result;
            if (auto* result = DefaultScopeSymbol((nid + "#guest").c_str())) return result;
        }
#endif
        Error("dlsym: symbol not found in supported module scope");
        return nullptr;
    } catch (const std::exception& error) { Error(error.what()); return nullptr; }
}
int APS5_VABI dlclose_nid_postfix(void* handle) {
    const auto key = reinterpret_cast<std::uintptr_t>(handle);
    std::shared_ptr<Module> module;
    bool lastReference = true;
    {
        std::lock_guard lock(modulesMutex);
        auto found = modules.find(key);
        if (found == modules.end()) { Error("dlclose: invalid module handle"); return -1; }
        module = found->second;
        lastReference = !residentImages.contains(module->native);
        for (const auto& [other, entry] : modules) {
            if (other != key && entry->native == module->native) lastReference = false;
        }
    }
    if (module->owned && module->native && lastReference) {
        GuestAllocations::Mutation mutation;
#ifdef _WIN32
        mutation.UnregisterImage(module->native);
#elif defined(__APPLE__)
        mutation.UnregisterImage(module->loadBias);
#else
        link_map* map = nullptr;
        if (::dlinfo(module->native, RTLD_DI_LINKMAP, &map) != 0 || map == nullptr) { Error("dlclose: cannot identify the module image"); return -1; }
        mutation.UnregisterImage(reinterpret_cast<const void*>(map->l_addr));
#endif
    }
    {
        std::lock_guard lock(modulesMutex);
        auto found = modules.find(key);
        if (found == modules.end()) { Error("dlclose: invalid module handle"); return -1; }
        modules.erase(found);
    }
    // Unload outside the registry lock: module destructors may call loader APIs.
    module.reset();
    return 0;
}
bool ModuleHandleNamesImage_nid_no_patch(std::int32_t handle, const void* native) {
    if (handle <= 0) return false;
    std::lock_guard lock(modulesMutex);
    if (const auto found = modules.find(static_cast<std::uintptr_t>(handle)); found != modules.end()) return found->second->native == native;
    if (std::any_of(modules.begin(), modules.end(), [&](const auto& entry) { return entry.second->native == native; })) return false;
    const auto found = imageIds.find(native);
    return found != imageIds.end() && found->second == static_cast<std::uintptr_t>(handle);
}
std::int32_t ModuleIdForImage_nid_no_patch(const void* native) {
    std::lock_guard lock(modulesMutex);
    for (const auto& [handle, module] : modules) {
        if (module->native == native) return static_cast<std::int32_t>(handle);
    }
    const auto [found, inserted] = imageIds.emplace(native, nextHandle);
    if (inserted) ++nextHandle;
    return static_cast<std::int32_t>(found->second);
}
}
