#include "prx/libSceFreeTypeOt/include/ModuleService.hpp"

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <limits>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

using namespace FreeType;

std::vector<GuestServiceModuleRec*> calls;
const char* expectedId = nullptr;
decltype(&ft_module_get_service_nid_postfix) lookupService = nullptr;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "FreeType module service: %s\n", message);
    std::exit(1);
}

struct Module {
    GuestServiceModuleRec record{};
    GuestModuleClass clazz{};
    const char* provided = nullptr;
    bool providesNull = false;
    GuestServiceLibraryRec* replacement = nullptr;
    GuestServiceModuleRec** replaceSlot = nullptr;
    GuestServiceModuleRec* replaceWith = nullptr;
    int service = 0;

    Module();
};

void* APS5_VABI Request_nid_no_patch(GuestServiceModuleRec* record, const char* id) {
    Require(id == expectedId, "service ID pointer was changed");
    calls.push_back(record);
    auto* module = reinterpret_cast<Module*>(record);
    if (module->replacement) record->library = module->replacement;
    if (module->replaceSlot) *module->replaceSlot = module->replaceWith;
    if (!id) return module->providesNull ? &module->service : nullptr;
    return module->provided && std::strcmp(id, module->provided) == 0 ? &module->service : nullptr;
}

Module::Module() {
    record.clazz = &clazz;
    clazz.get_interface = reinterpret_cast<void*>(Request_nid_no_patch);
}

void ExpectCalls(std::initializer_list<GuestServiceModuleRec*> expected) {
    Require(calls == std::vector<GuestServiceModuleRec*>(expected), "wrong callback order or duplicate lookup");
}

void* Lookup(GuestServiceModuleRec* module, const char* id) {
    expectedId = id;
    calls.clear();
    return lookupService(module, id);
}

template <typename TCall>
void RequireThrows(TCall call) {
    errno = 73;
    try {
        call();
    } catch (const std::exception&) {
        Require(errno == 73, "rejected lookup changed errno");
        return;
    }
    Require(false, "inaccessible or malformed record was accepted");
}

void Search() {
    Module own, first, absent, last;
    GuestServiceLibraryRec library{};
    own.record.library = &library;
    library.numModules = 4;
    library.modules[0] = &first.record;
    library.modules[1] = &own.record;
    library.modules[2] = &absent.record;
    library.modules[3] = &last.record;
    first.provided = last.provided = "shared";
    own.provided = "local";
    absent.clazz.get_interface = nullptr;

    Require(Lookup(nullptr, "local") == nullptr, "null module did not return null");
    ExpectCalls({});
    Require(Lookup(&own.record, "local") == &own.service, "own service was not preferred");
    ExpectCalls({&own.record});
    Require(Lookup(&own.record, "shared") == &first.service, "first available service was not selected");
    ExpectCalls({&own.record, &first.record});
    Require(Lookup(&own.record, "missing") == nullptr, "missing service did not return null");
    ExpectCalls({&own.record, &first.record, &last.record});

    own.clazz.get_interface = nullptr;
    Require(Lookup(&own.record, "shared") == &first.service, "missing own requester prevented fallback");
    ExpectCalls({&first.record});
    own.clazz.get_interface = reinterpret_cast<void*>(Request_nid_no_patch);
    last.providesNull = true;
    Require(Lookup(&own.record, nullptr) == &last.service, "null service ID was not delegated");
    ExpectCalls({&own.record, &first.record, &last.record});

    own.record.library = nullptr;
    Require(Lookup(&own.record, "local") == &own.service, "own hit unnecessarily accessed the library");
    library.numModules = 0;
    own.record.library = &library;
    Require(Lookup(&own.record, "missing") == nullptr, "empty module list did not return null");
    ExpectCalls({&own.record});
}

void CallbackChanges() {
    Module own, first, replacement;
    GuestServiceLibraryRec initial{}, updated{};
    own.record.library = &initial;
    own.replacement = &updated;
    updated.numModules = 2;
    updated.modules[0] = &first.record;
    updated.modules[1] = &own.record;
    replacement.provided = "replacement";
    first.replaceSlot = &updated.modules[1];
    first.replaceWith = &replacement.record;
    Require(Lookup(&own.record, "replacement") == &replacement.service, "callback changes were not observed");
    ExpectCalls({&own.record, &first.record, &replacement.record});
}

void FullLibrary() {
    Module own;
    std::array<Module, 32> modules;
    GuestServiceLibraryRec library{};
    own.record.library = &library;
    library.numModules = 32;
    for (std::size_t i = 0; i < modules.size(); ++i) library.modules[i] = &modules[i].record;
    modules.back().provided = "last";
    Require(Lookup(&own.record, "last") == &modules.back().service, "last module was not searched");
    Require(calls.size() == 33 && calls.front() == &own.record, "full library callback count is wrong");
    for (std::size_t i = 0; i < modules.size(); ++i) Require(calls[i + 1] == &modules[i].record, "full library order is wrong");
}

void InvalidRecords() {
    static_assert(alignof(GuestServiceModuleRec) == 8);
    static_assert(alignof(GuestModuleClass) == 8);
    static_assert(alignof(GuestServiceLibraryRec) == 8);
    Module own;
    GuestServiceLibraryRec library{};
    own.record.library = &library;
    own.clazz.get_interface = nullptr;
    RequireThrows([&] { Lookup(reinterpret_cast<GuestServiceModuleRec*>(1), nullptr); });
    own.record.clazz = nullptr;
    RequireThrows([&] { Lookup(&own.record, nullptr); });
    alignas(8) unsigned char shiftedClass[sizeof(GuestModuleClass) + 4];
    std::memcpy(shiftedClass + 4, &own.clazz, sizeof(own.clazz));
    own.record.clazz = reinterpret_cast<GuestModuleClass*>(shiftedClass + 4);
    RequireThrows([&] { Lookup(&own.record, nullptr); });
    own.record.clazz = reinterpret_cast<GuestModuleClass*>(1);
    RequireThrows([&] { Lookup(&own.record, nullptr); });
    own.record.clazz = &own.clazz;
    own.record.library = nullptr;
    RequireThrows([&] { Lookup(&own.record, nullptr); });
    own.record.library = reinterpret_cast<GuestServiceLibraryRec*>(1);
    RequireThrows([&] { Lookup(&own.record, nullptr); });
    own.record.library = &library;
    alignas(8) unsigned char shiftedLibrary[sizeof(GuestServiceLibraryRec) + 4];
    std::memcpy(shiftedLibrary + 4, &library, sizeof(library));
    own.record.library = reinterpret_cast<GuestServiceLibraryRec*>(shiftedLibrary + 4);
    RequireThrows([&] { Lookup(&own.record, nullptr); });
    own.record.library = &library;
    alignas(8) unsigned char shiftedModule[sizeof(GuestServiceModuleRec) + 4];
    std::memcpy(shiftedModule + 4, &own.record, sizeof(own.record));
    RequireThrows([&] { Lookup(reinterpret_cast<GuestServiceModuleRec*>(shiftedModule + 4), nullptr); });
    library.numModules = 1;
    RequireThrows([&] { Lookup(&own.record, nullptr); });
    library.modules[0] = reinterpret_cast<GuestServiceModuleRec*>(shiftedModule + 4);
    RequireThrows([&] { Lookup(&own.record, nullptr); });
    library.modules[0] = reinterpret_cast<GuestServiceModuleRec*>(1);
    RequireThrows([&] { Lookup(&own.record, nullptr); });
    library.numModules = 33;
    RequireThrows([&] { Lookup(&own.record, nullptr); });

    const auto nearMax = std::numeric_limits<std::uintptr_t>::max() - 7;
    RequireThrows([&] { Lookup(reinterpret_cast<GuestServiceModuleRec*>(nearMax), nullptr); });

#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t page = static_cast<std::size_t>(info.dwPageSize);
    auto* region = static_cast<unsigned char*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(region != nullptr, "cannot allocate test pages");
    DWORD previous = 0;
    Require(VirtualProtect(region, page, PAGE_READONLY, &previous) != 0, "cannot mark readonly page");
    Require(VirtualProtect(region + page, page, PAGE_NOACCESS, &previous) != 0, "cannot mark guard page");
#else
    const std::size_t page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    auto* region = static_cast<unsigned char*>(mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(region != MAP_FAILED, "cannot allocate test pages");
    Require(mprotect(region, page, PROT_READ) == 0, "cannot mark readonly page");
    Require(mprotect(region + page, page, PROT_NONE) == 0, "cannot mark guard page");
#endif
    auto* guard = region + page;
    RequireThrows([&] { Lookup(reinterpret_cast<GuestServiceModuleRec*>(guard), "local"); });
    RequireThrows([&] { Lookup(reinterpret_cast<GuestServiceModuleRec*>(guard - 8), "local"); });

    own.record.clazz = reinterpret_cast<GuestModuleClass*>(guard);
    RequireThrows([&] { Lookup(&own.record, "local"); });

    own.record.clazz = &own.clazz;
    own.clazz.get_interface = region;
    RequireThrows([&] { Lookup(&own.record, "local"); });

    own.clazz.get_interface = nullptr;
    own.record.library = reinterpret_cast<GuestServiceLibraryRec*>(guard);
    RequireThrows([&] { Lookup(&own.record, "local"); });

    Module badCandidate;
    badCandidate.clazz.get_interface = region;
    own.record.library = &library;
    library.numModules = 1;
    library.modules[0] = &badCandidate.record;
    RequireThrows([&] { Lookup(&own.record, "local"); });

    library.modules[0] = reinterpret_cast<GuestServiceModuleRec*>(guard);
    RequireThrows([&] { Lookup(&own.record, "local"); });

#ifdef _WIN32
    Require(VirtualFree(region, 0, MEM_RELEASE) != 0, "cannot release test pages");
#else
    Require(munmap(region, page * 2) == 0, "cannot release test pages");
#endif
}

}

int main(int argc, char** argv) {
    Require(argc == 3, "library path and raw/patched mode required");
    const bool patched = std::strcmp(argv[2], "patched") == 0;
    Require(patched || std::strcmp(argv[2], "raw") == 0, "unknown library mode");
    const char* symbol = patched ? "uSNqxrARpEQ" : "ft_module_get_service_nid_postfix";
#ifdef _WIN32
    const auto library = LoadLibraryA(argv[1]);
    Require(library != nullptr, "cannot load library");
    lookupService = reinterpret_cast<decltype(lookupService)>(GetProcAddress(library, symbol));
#else
    void* library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    Require(library != nullptr, "cannot load library");
    lookupService = reinterpret_cast<decltype(lookupService)>(dlsym(library, symbol));
#endif
    Require(lookupService != nullptr, "module service export not found");
    try {
        Search();
        CallbackChanges();
        FullLibrary();
        InvalidRecords();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "FreeType module service: unexpected exception: %s\n", error.what());
        return 1;
    }
    std::puts("FreeType module service checks passed");
}
