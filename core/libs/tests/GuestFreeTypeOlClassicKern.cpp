#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libSceFreeTypeOl/libSceFreeTypeOl.hpp"
#include "tests/FontFixture.hpp"

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_GX_VALIDATE_H
#include FT_MODULE_H

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#elif defined(__linux__)
#include <dlfcn.h>
#include <link.h>
#else
#include <dlfcn.h>
#endif

#if ANYPS5_FREETYPE_BUNDLED
extern "C" const FT_Module_Class gxv_module_class;
#endif

namespace {

struct SharedModule {
#if defined(_WIN32)
    HMODULE handle = nullptr;
#else
    void* handle = nullptr;
#endif

    SharedModule() = default;
    SharedModule(const SharedModule&) = delete;
    SharedModule& operator=(const SharedModule&) = delete;

    ~SharedModule() {
#if defined(_WIN32)
        if (handle) FreeLibrary(handle);
#else
        if (handle) dlclose(handle);
#endif
    }
};

bool OpenModule(const char* path, SharedModule& out) {
#if defined(_WIN32)
    const int len = MultiByteToWideChar(CP_UTF8, 0, path, -1, nullptr, 0);
    if (len <= 0) {
        std::fprintf(stderr, "MultiByteToWideChar failed for %s\n", path);
        return false;
    }
    std::wstring wide(static_cast<std::size_t>(len), L'\0');
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, wide.data(), len) <= 0) {
        std::fprintf(stderr, "MultiByteToWideChar conversion failed for %s\n", path);
        return false;
    }
    out.handle = LoadLibraryW(wide.c_str());
    if (!out.handle) {
        std::fprintf(stderr, "LoadLibraryW failed for %s (%lu)\n", path, GetLastError());
        return false;
    }
    return true;
#else
    out.handle = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!out.handle) {
        const char* err = dlerror();
        std::fprintf(stderr, "dlopen failed for %s: %s\n", path, err ? err : "unknown error");
        return false;
    }
    return true;
#endif
}

template <typename Fn>
std::uintptr_t AddressOfFn(Fn fn) {
    static_assert(sizeof(Fn) == sizeof(std::uintptr_t));
    std::uintptr_t addr = 0;
    std::memcpy(&addr, &fn, sizeof(addr));
    return addr;
}

template <typename Fn>
bool LookupOwnedSymbol(const SharedModule& mod, const char* name, Fn& out) {
    static_assert(sizeof(Fn) == sizeof(void*));
#if defined(_WIN32)
    FARPROC proc = GetProcAddress(mod.handle, name);
    if (!proc) {
        std::fprintf(stderr, "GetProcAddress missing %s\n", name);
        return false;
    }
    HMODULE owner = nullptr;
    if (!GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(AddressOfFn(proc)),
            &owner) ||
        owner != mod.handle) {
        std::fprintf(stderr, "Symbol %s not owned by target module\n", name);
        return false;
    }
    std::memcpy(&out, &proc, sizeof(out));
    return true;
#elif defined(__linux__)
    dlerror();
    void* sym = dlsym(mod.handle, name);
    if (!sym || dlerror() != nullptr) {
        std::fprintf(stderr, "dlsym missing %s\n", name);
        return false;
    }
    link_map* image = nullptr;
    if (dlinfo(mod.handle, RTLD_DI_LINKMAP, &image) != 0 || !image) {
        std::fprintf(stderr, "dlinfo failed for %s\n", name);
        return false;
    }
    Dl_info info{};
    if (dladdr(sym, &info) == 0 || !info.dli_fbase || info.dli_fbase != reinterpret_cast<void*>(image->l_addr)) {
        std::fprintf(stderr, "Symbol %s not owned by target module\n", name);
        return false;
    }
    std::memcpy(&out, &sym, sizeof(out));
    return true;
#else
    dlerror();
    void* sym = dlsym(mod.handle, name);
    if (!sym || dlerror() != nullptr) {
        std::fprintf(stderr, "dlsym missing %s\n", name);
        return false;
    }
    Dl_info info{};
    if (dladdr(sym, &info) == 0 || !info.dli_fname) {
        std::fprintf(stderr, "dladdr failed for %s\n", name);
        return false;
    }
    void* owner = dlopen(info.dli_fname, RTLD_NOW | RTLD_LOCAL | RTLD_NOLOAD);
    if (!owner) {
        std::fprintf(stderr, "dlopen RTLD_NOLOAD failed for %s\n", name);
        return false;
    }
    dlclose(owner);
    if (owner != mod.handle) {
        std::fprintf(stderr, "Symbol %s not owned by target module\n", name);
        return false;
    }
    std::memcpy(&out, &sym, sizeof(out));
    return true;
#endif
}

}

int main(int argc, char** argv) {
    if (argc != 4) return 1;
    const std::string_view mode = argv[3];
    if (mode != "raw" && mode != "patched") return 1;
    const bool patched = mode == "patched";

    SharedModule ftMod;
    if (!OpenModule(argv[2], ftMod)) return 1;
    SharedModule olMod;
    if (!OpenModule(argv[1], olMod)) return 1;

    decltype(&sceFreeTypeOlClassicKernValidate_nid_no_patch) olValidate = nullptr;
    decltype(&sceFreeTypeOlClassicKernFree_nid_no_patch) olFree = nullptr;
    if (!LookupOwnedSymbol(olMod, patched ? "pO0sA7m+UKY" : "sceFreeTypeOlClassicKernValidate_nid_no_patch", olValidate)) return 1;
    if (!LookupOwnedSymbol(olMod, patched ? "exDiYq9Q1GM" : "sceFreeTypeOlClassicKernFree_nid_no_patch", olFree)) return 1;

    decltype(&FT_Init_FreeType_nid_postfix) ftInit = nullptr;
    decltype(&FT_Done_FreeType_nid_postfix) ftDone = nullptr;
    decltype(&FT_New_Memory_Face_nid_postfix) ftNewMemoryFace = nullptr;
    decltype(&FT_Done_Face_nid_postfix) ftDoneFace = nullptr;
    if (!LookupOwnedSymbol(ftMod, patched ? "GNsiLzm4SH8" : "FT_Init_FreeType_nid_postfix", ftInit)) return 1;
    if (!LookupOwnedSymbol(ftMod, patched ? "dH02CpEEcYk" : "FT_Done_FreeType_nid_postfix", ftDone)) return 1;
    if (!LookupOwnedSymbol(ftMod, patched ? "40Wa2neSLM0" : "FT_New_Memory_Face_nid_postfix", ftNewMemoryFace)) return 1;
    if (!LookupOwnedSymbol(ftMod, patched ? "OgFczHko0w8" : "FT_Done_Face_nid_postfix", ftDoneFace)) return 1;

    if (olValidate(nullptr, 0, nullptr) != FT_ClassicKern_Validate(nullptr, 0, nullptr)) return 1;
    olFree(nullptr, nullptr);

    FT_Library hostLib = nullptr;
    if (FT_Init_FreeType(&hostLib) != 0 || !hostLib) return 1;
    FreeType::GuestLibrary* guestLib = nullptr;
    if (ftInit(&guestLib) != 0 || !guestLib) {
        FT_Done_FreeType(hostLib);
        return 1;
    }

    int status = 0;
    bool hasGx = FT_Get_Module(hostLib, "gxvalid") != nullptr;
#if ANYPS5_FREETYPE_BUNDLED
    if (!hasGx && FT_Add_Module(hostLib, &gxv_module_class) == 0) hasGx = true;
    if (!hasGx) status = 1;
#endif

    const std::vector<unsigned char> missingBytes = FontFixture::BuildFont(3, {});
    const std::vector<unsigned char> kernData = FontFixture::Words({0, 1, 0, 20, 1, 1, 6, 0, 0, 1, 2, -25});
    const std::vector<unsigned char> kernBytes = FontFixture::BuildFont(3, {{"kern", kernData}});

    struct Case {
        const std::vector<unsigned char>& font;
        std::size_t expectedKernSize;
    };
    const Case cases[] = {
        {missingBytes, 0},
        {kernBytes, kernData.size()},
    };

    for (const Case& entry : cases) {
        if (status != 0) break;
        FT_Face hostFace = nullptr;
        FreeType::GuestFaceRec* guestFace = nullptr;
        if (FT_New_Memory_Face(hostLib, entry.font.data(), static_cast<FT_Long>(entry.font.size()), 0, &hostFace) != 0 || !hostFace) {
            status = 1;
            break;
        }
        if (ftNewMemoryFace(guestLib, entry.font.data(), static_cast<std::int64_t>(entry.font.size()), 0, &guestFace) != 0 || !guestFace) {
            FT_Done_Face(hostFace);
            status = 1;
            break;
        }

        if (entry.expectedKernSize > 0 &&
            olValidate(guestFace, static_cast<std::uint32_t>(FT_VALIDATE_CKERN), nullptr) !=
                FT_ClassicKern_Validate(hostFace, FT_VALIDATE_CKERN, nullptr)) {
            status = 1;
        }

        const unsigned int flags[] = {0u, FT_VALIDATE_MS, FT_VALIDATE_CKERN};
        for (const unsigned int flag : flags) {
            if (status != 0) break;
            FT_Bytes hostTable = nullptr;
            const FT_Error hostError = FT_ClassicKern_Validate(hostFace, flag, &hostTable);
            const std::uint8_t* guestTable = nullptr;
            const int guestError = olValidate(guestFace, static_cast<std::uint32_t>(flag), &guestTable);
            if (entry.expectedKernSize > 0 && hasGx && flag != 0u && (hostError != 0 || !hostTable)) {
                status = 1;
            }
            if (guestError != hostError || (guestTable != nullptr) != (hostTable != nullptr)) {
                std::fprintf(stderr, "Classic kern result differs from FreeType for flags %#x\n", flag);
                status = 1;
            }
            if (guestError == 0 && entry.expectedKernSize > 0 && guestTable != nullptr && hostTable != nullptr) {
                if (std::memcmp(guestTable, hostTable, entry.expectedKernSize) != 0 ||
                    std::memcmp(guestTable, kernData.data(), entry.expectedKernSize) != 0) {
                    std::fprintf(stderr, "Classic kern table bytes differ for flags %#x\n", flag);
                    status = 1;
                }
            }
            olFree(guestFace, guestTable);
            FT_ClassicKern_Free(hostFace, hostTable);
        }

        ftDoneFace(guestFace);
        FT_Done_Face(hostFace);
    }

    ftDone(guestLib);
    FT_Done_FreeType(hostLib);
    return status;
}
