#include "prx/libc/include/General.hpp"

#if defined(ANYPS5_FREETYPEOL_SYSTEM_DEPS)
extern "C" {
#define FREETYPEOL_STUB(NID, NAME) \
    int APS5_VABI NAME##_nid_no_patch() { NotImplemented_nid_no_patch(__func__); } \
    APS5_EXPORT(NID, NAME##_nid_no_patch);
FREETYPEOL_STUB("r2C1PcTDYxk", sceFreeTypeOlFtaAddModuleAutofitter)
FREETYPEOL_STUB("1gAJb1uKyGo", sceFreeTypeOlFtaAddModuleBdf)
FREETYPEOL_STUB("IjquEAbfizc", sceFreeTypeOlFtaAddModuleCff)
FREETYPEOL_STUB("bAbUJvsiVdI", sceFreeTypeOlFtaAddModulePcf)
FREETYPEOL_STUB("1GYsjUC-HLM", sceFreeTypeOlFtaAddModulePfr)
FREETYPEOL_STUB("KLaWCpRxYWo", sceFreeTypeOlFtaAddModulePsaux)
FREETYPEOL_STUB("qodr9TJuFds", sceFreeTypeOlFtaAddModulePshinter)
FREETYPEOL_STUB("Ic8JMhUFe88", sceFreeTypeOlFtaAddModulePsnames)
FREETYPEOL_STUB("CIrV8Sq2Uic", sceFreeTypeOlFtaAddModuleRaster1)
FREETYPEOL_STUB("eS+4GhL28gs", sceFreeTypeOlFtaAddModuleSfnt)
FREETYPEOL_STUB("XpA3dnvjl8w", sceFreeTypeOlFtaAddModuleSmooth)
FREETYPEOL_STUB("oKG-LjaBzzs", sceFreeTypeOlFtaAddModuleT1cid)
FREETYPEOL_STUB("zxsyxyiLthM", sceFreeTypeOlFtaAddModuleTruetype)
FREETYPEOL_STUB("+v66TBg7tzA", sceFreeTypeOlFtaAddModuleType1)
FREETYPEOL_STUB("ZYpIYZg3Jf4", sceFreeTypeOlFtaAddModuleType42)
FREETYPEOL_STUB("JSi+hWkA9pI", sceFreeTypeOlFtaAddModuleWinfonts)
FREETYPEOL_STUB("q2ESpjCIk7w", sceFreeTypeOlFtaRemoveModuleAutofitter)
FREETYPEOL_STUB("C0nVvG6+x-s", sceFreeTypeOlFtaRemoveModuleBdf)
FREETYPEOL_STUB("DIIRFBxRfMQ", sceFreeTypeOlFtaRemoveModuleCff)
FREETYPEOL_STUB("E9y7-AmuziU", sceFreeTypeOlFtaRemoveModulePcf)
FREETYPEOL_STUB("-whG27+m+C0", sceFreeTypeOlFtaRemoveModulePfr)
FREETYPEOL_STUB("wGGhfabJAbs", sceFreeTypeOlFtaRemoveModulePsaux)
FREETYPEOL_STUB("KuJkc0qDvOQ", sceFreeTypeOlFtaRemoveModulePshinter)
FREETYPEOL_STUB("jqMurvieLBk", sceFreeTypeOlFtaRemoveModulePsnames)
FREETYPEOL_STUB("z9YQIyuTMV4", sceFreeTypeOlFtaRemoveModuleRaster1)
FREETYPEOL_STUB("50HTRXvbW-k", sceFreeTypeOlFtaRemoveModuleSfnt)
FREETYPEOL_STUB("M5dtVv0ln5Q", sceFreeTypeOlFtaRemoveModuleSmooth)
FREETYPEOL_STUB("MJVrwM6aTTk", sceFreeTypeOlFtaRemoveModuleT1cid)
FREETYPEOL_STUB("EveUtaCYQgk", sceFreeTypeOlFtaRemoveModuleTruetype)
FREETYPEOL_STUB("B7Sw-iUs7e4", sceFreeTypeOlFtaRemoveModuleType1)
FREETYPEOL_STUB("RM21Fgm0ZvQ", sceFreeTypeOlFtaRemoveModuleType42)
FREETYPEOL_STUB("OmxJF0FvwWc", sceFreeTypeOlFtaRemoveModuleWinfonts)
FREETYPEOL_STUB("Uw+BZJpflxk", sceFreeTypeOlAlloc)
FREETYPEOL_STUB("fHMsRluEMfI", sceFreeTypeOlFree)
FREETYPEOL_STUB("L-qInx9Dldk", sceFreeTypeOlFtaAddModuleGxvalid)
FREETYPEOL_STUB("mhK+E1i3VuE", sceFreeTypeOlFtaAddModuleOtvalid)
FREETYPEOL_STUB("s3qCnsS3ATE", sceFreeTypeOlFtaRemoveModuleGxvalid)
FREETYPEOL_STUB("OutzOzZp6-w", sceFreeTypeOlFtaRemoveModuleOtvalid)
FREETYPEOL_STUB("4to3tThESn0", sceFreeTypeOlFtaSupportFormatBdf)
FREETYPEOL_STUB("2D3H+1nhwqQ", sceFreeTypeOlFtaSupportFormatPcf)
FREETYPEOL_STUB("upeKra1FaQk", sceFreeTypeOlFtaSupportFormatPfr)
FREETYPEOL_STUB("Yu7mmGCjSYM", sceFreeTypeOlFtaSupportFormatWinFonts)
FREETYPEOL_STUB("JuzrPZClLew", sceFreeTypeOlFtaSupportFormatCid)
FREETYPEOL_STUB("sylevnx-fqk", sceFreeTypeOlFtaSupportFormatOpenType)
FREETYPEOL_STUB("0RSuGozMl9o", sceFreeTypeOlFtaSupportFormatOpenTypeOtf)
FREETYPEOL_STUB("J3HnvW8FJV8", sceFreeTypeOlFtaSupportFormatOpenTypeTtf)
FREETYPEOL_STUB("YpxR8CqGMIM", sceFreeTypeOlFtaSupportFormatTrueType)
FREETYPEOL_STUB("83qtpn8+XnA", sceFreeTypeOlFtaSupportFormatTrueTypeGx)
FREETYPEOL_STUB("g2p7fkJpuC0", sceFreeTypeOlFtaSupportFormatType1)
FREETYPEOL_STUB("xqjAbn8VNGo", sceFreeTypeOlFtaSupportFormatType42)
FREETYPEOL_STUB("oM0zMNCfXKM", sceFreeTypeOlFtaSupportModules)
FREETYPEOL_STUB("SDPzjFN7y4E", sceFreeTypeOlFtaSupportHinterAutoFitter)
FREETYPEOL_STUB("3dTNNBoujn0", sceFreeTypeOlFtaSupportRendererRaster1)
FREETYPEOL_STUB("b7S96aD8dkE", sceFreeTypeOlFtaSupportRendererSmooth)
FREETYPEOL_STUB("oJm1lThZ3iQ", sceFreeTypeOlDoneGlyphSlot)
FREETYPEOL_STUB("bZYqFlUVPCY", sceFreeTypeOlFtaExportModuleAutofitter)
FREETYPEOL_STUB("ZhVdSRyrpUI", sceFreeTypeOlFtaExportModuleBdf)
FREETYPEOL_STUB("phi4au-2t04", sceFreeTypeOlFtaExportModuleCff)
FREETYPEOL_STUB("qC+tiGwcW7E", sceFreeTypeOlFtaExportModuleGxvalid)
FREETYPEOL_STUB("rl7aW17qQb8", sceFreeTypeOlFtaExportModuleOtvalid)
FREETYPEOL_STUB("-qwk1RxUuDA", sceFreeTypeOlFtaExportModulePcf)
FREETYPEOL_STUB("mQYQAi8B0Yo", sceFreeTypeOlFtaExportModulePfr)
FREETYPEOL_STUB("4TJ1qJGXAV8", sceFreeTypeOlFtaExportModulePsaux)
FREETYPEOL_STUB("IewcaRR3F8I", sceFreeTypeOlFtaExportModulePshinter)
FREETYPEOL_STUB("vuuFugcw5ss", sceFreeTypeOlFtaExportModulePsnames)
FREETYPEOL_STUB("xaswa+ndZS0", sceFreeTypeOlFtaExportModuleRaster1)
FREETYPEOL_STUB("5-z1quqcDYo", sceFreeTypeOlFtaExportModuleSfnt)
FREETYPEOL_STUB("VVfxa65sWF0", sceFreeTypeOlFtaExportModuleSmooth)
FREETYPEOL_STUB("aX8PI-h3+dE", sceFreeTypeOlFtaExportModuleT1cid)
FREETYPEOL_STUB("KIKL0rz6o-A", sceFreeTypeOlFtaExportModuleTruetype)
FREETYPEOL_STUB("QPh+yb2Y8AQ", sceFreeTypeOlFtaExportModuleType1)
FREETYPEOL_STUB("u36SHyuWQCA", sceFreeTypeOlFtaExportModuleType42)
FREETYPEOL_STUB("ZHsmiChQLTk", sceFreeTypeOlFtaExportModuleWinfonts)
FREETYPEOL_STUB("mCIXittfvrw", sceFreeTypeOlFtaAddModule)
FREETYPEOL_STUB("LonHHN98tMI", sceFreeTypeOlAddModule)
#undef FREETYPEOL_STUB

void APS5_VABI sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch(void*) { NotImplemented_nid_no_patch(__func__); }
APS5_EXPORT("wbyY8kfNfaI", sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch);
void APS5_VABI sceFreeTypeOlFtaAddModuleSmoothLcd_nid_no_patch(void*) { NotImplemented_nid_no_patch(__func__); }
APS5_EXPORT("NLA7bmDS1jc", sceFreeTypeOlFtaAddModuleSmoothLcd_nid_no_patch);
void APS5_VABI sceFreeTypeOlFtaAddModuleSmoothLcdv_nid_no_patch(void*) { NotImplemented_nid_no_patch(__func__); }
APS5_EXPORT("xcJCXHqBrjE", sceFreeTypeOlFtaAddModuleSmoothLcdv_nid_no_patch);

int APS5_VABI sceFreeTypeOlFtaRemoveModuleRaster5_nid_no_patch(void*) { NotImplemented_nid_no_patch(__func__); }
APS5_EXPORT("SKUldaN3e2A", sceFreeTypeOlFtaRemoveModuleRaster5_nid_no_patch);
int APS5_VABI sceFreeTypeOlFtaRemoveModuleSmoothLcd_nid_no_patch(void*) { NotImplemented_nid_no_patch(__func__); }
APS5_EXPORT("xtb9fOR6ilA", sceFreeTypeOlFtaRemoveModuleSmoothLcd_nid_no_patch);
int APS5_VABI sceFreeTypeOlFtaRemoveModuleSmoothLcdv_nid_no_patch(void*) { NotImplemented_nid_no_patch(__func__); }
APS5_EXPORT("6z2P2V2XCiI", sceFreeTypeOlFtaRemoveModuleSmoothLcdv_nid_no_patch);

int APS5_VABI sceFreeTypeOlFtaSupportRendererRaster5_nid_no_patch(void*) { NotImplemented_nid_no_patch(__func__); }
APS5_EXPORT("Tzm-z36UYKg", sceFreeTypeOlFtaSupportRendererRaster5_nid_no_patch);
int APS5_VABI sceFreeTypeOlFtaSupportRendererSmoothLcd_nid_no_patch(void*) { NotImplemented_nid_no_patch(__func__); }
APS5_EXPORT("M94SjXo-UVA", sceFreeTypeOlFtaSupportRendererSmoothLcd_nid_no_patch);
int APS5_VABI sceFreeTypeOlFtaSupportRendererSmoothLcdv_nid_no_patch(void*) { NotImplemented_nid_no_patch(__func__); }
APS5_EXPORT("Ns9a-LjOcDw", sceFreeTypeOlFtaSupportRendererSmoothLcdv_nid_no_patch);

const void* APS5_VABI sceFreeTypeOlFtaExportModuleRaster5_nid_no_patch() { NotImplemented_nid_no_patch(__func__); }
APS5_EXPORT("6zDeyzjWz-8", sceFreeTypeOlFtaExportModuleRaster5_nid_no_patch);
const void* APS5_VABI sceFreeTypeOlFtaExportModuleSmoothLcd_nid_no_patch() { NotImplemented_nid_no_patch(__func__); }
APS5_EXPORT("+bRRhPeBqZI", sceFreeTypeOlFtaExportModuleSmoothLcd_nid_no_patch);
const void* APS5_VABI sceFreeTypeOlFtaExportModuleSmoothLcdv_nid_no_patch() { NotImplemented_nid_no_patch(__func__); }
APS5_EXPORT("q7kTOFaQrW4", sceFreeTypeOlFtaExportModuleSmoothLcdv_nid_no_patch);
}
#else
#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"

#include <ft2build.h>
#include FT_MODULE_H
#include FT_RENDER_H
#include <freetype/internal/ftdrv.h>
#include <freetype/internal/ftobjs.h>

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <stdexcept>
#include <vector>

using namespace FreeType;

extern "C" {
extern const FT_Module_Class gxv_module_class;
extern const FT_Module_Class otv_module_class;
extern const FT_Module_Class autofit_module_class;
extern const FT_Driver_ClassRec bdf_driver_class;
extern const FT_Driver_ClassRec cff_driver_class;
extern const FT_Driver_ClassRec pcf_driver_class;
extern const FT_Driver_ClassRec pfr_driver_class;
extern const FT_Module_Class psaux_module_class;
extern const FT_Module_Class pshinter_module_class;
extern const FT_Module_Class psnames_module_class;
extern const FT_Renderer_Class ft_raster1_renderer_class;
extern const FT_Module_Class sfnt_module_class;
extern const FT_Renderer_Class ft_smooth_renderer_class;
extern const FT_Renderer_Class ft_smooth_lcd_renderer_class;
extern const FT_Renderer_Class ft_smooth_lcdv_renderer_class;
extern const FT_Renderer_Class ft_raster5_renderer_class;
extern const FT_Driver_ClassRec t1cid_driver_class;
extern const FT_Driver_ClassRec tt_driver_class;
extern const FT_Driver_ClassRec t1_driver_class;
extern const FT_Driver_ClassRec t42_driver_class;
extern const FT_Driver_ClassRec winfnt_driver_class;
}

namespace {
template <typename T>
const FT_Module_Class* ModuleClass(const T& value) {
    return reinterpret_cast<const FT_Module_Class*>(&value);
}

FT_Library ReadGuestHost(void* library) {
    if (!library || reinterpret_cast<std::uintptr_t>(library) % alignof(GuestLibrary) != 0) return nullptr;
    FT_Library host = nullptr;
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&host, &static_cast<GuestLibrary*>(library)->host, sizeof(host));
    errno = savedErrno;
    return copied ? host : nullptr;
}

int AddModule(void* library, const FT_Module_Class* module) {
    const auto host = ReadGuestHost(library);
    if (!host) return 0x21;
    if (!module) return 6;
    const auto existing = FT_Get_Module(host, module->module_name);
    if (existing && module->module_version <= existing->clazz->module_version) return 5;
    return FT_Add_Module(host, module);
}

int SupportModule(void* library, const FT_Module_Class* module) {
    const int error = AddModule(library, module);
    return error == 5 ? 0 : error;
}

int SupportModules(void* library, const FT_Module_Class* first, const FT_Module_Class* second) {
    const int error = SupportModule(library, first);
    return error != 0 ? error : SupportModule(library, second);
}

int RemoveModule(void* library, const char* name) {
    const auto host = ReadGuestHost(library);
    if (!host) return 0x21;
    FT_Module module = FT_Get_Module(host, name);
    if (!module) return 0;
    auto* guest = static_cast<GuestLibrary*>(library);
    alignas(GuestLibrary) unsigned char libraryBytes[sizeof(GuestLibrary)];
    const int savedErrno = errno;
    const bool copiedLibrary = GuestCopyIn_nid_no_patch(libraryBytes, guest, sizeof(libraryBytes));
    errno = savedErrno;
    if (!copiedLibrary) return 0x21;
    for (const auto& face : guest->faces) {
        FT_Face faceHost = nullptr;
        if (face) {
            const int faceErrno = errno;
            const bool copiedFace = GuestCopyIn_nid_no_patch(&faceHost, &face->host, sizeof(faceHost));
            errno = faceErrno;
            if (!copiedFace) return 0x21;
        }
        if (faceHost && reinterpret_cast<FT_Module>(faceHost->driver) == module)
            return FT_Err_Invalid_Argument;
    }
    return FT_Remove_Module(host, module);
}

struct GuestModuleClass {
    std::uint64_t moduleFlags;
    std::int64_t moduleSize;
    const char* moduleName;
    std::int64_t moduleVersion;
    std::int64_t moduleRequires;
    const void* moduleInterface;
    const void* moduleInit;
    const void* moduleDone;
    const void* getInterface;
};
static_assert(sizeof(GuestModuleClass) == 72);
static_assert(offsetof(GuestModuleClass, moduleName) == 16 && offsetof(GuestModuleClass, moduleInit) == 48);

struct GuestDriverClass {
    GuestModuleClass root;
    std::int64_t faceObjectSize;
    std::int64_t sizeObjectSize;
    std::int64_t slotObjectSize;
    const void* methods[12];
};
static_assert(sizeof(GuestDriverClass) == 192 && offsetof(GuestDriverClass, methods) == 96);

struct GuestRendererClass {
    GuestModuleClass root;
    std::uint32_t glyphFormat;
    const void* methods[4];
    const void* rasterClass;
};
static_assert(sizeof(GuestRendererClass) == 120 && offsetof(GuestRendererClass, methods) == 80);

void APS5_VABI GuestModuleMethod_nid_no_patch() {
    NotImplemented_nid_no_patch("a method of a FreeTypeOl exported module class");
}

template <typename TFunction>
const void* GuestMethod(TFunction native) {
    return native ? reinterpret_cast<const void*>(&GuestModuleMethod_nid_no_patch) : nullptr;
}

GuestModuleClass GuestRoot(const FT_Module_Class& native) {
    GuestModuleClass root{};
    root.moduleFlags = native.module_flags;
    root.moduleSize = native.module_size;
    root.moduleName = native.module_name;
    root.moduleVersion = native.module_version;
    root.moduleRequires = native.module_requires;
    root.moduleInit = GuestMethod(native.module_init);
    root.moduleDone = GuestMethod(native.module_done);
    root.getInterface = GuestMethod(native.get_interface);
    return root;
}

GuestRendererClass GuestRenderer(const FT_Renderer_Class& native) {
    GuestRendererClass renderer{};
    renderer.root = GuestRoot(native.root);
    renderer.glyphFormat = static_cast<std::uint32_t>(native.glyph_format);
    renderer.methods[0] = GuestMethod(native.render_glyph);
    renderer.methods[1] = GuestMethod(native.transform_glyph);
    renderer.methods[2] = GuestMethod(native.get_glyph_cbox);
    renderer.methods[3] = GuestMethod(native.set_mode);
    return renderer;
}

GuestDriverClass GuestDriver(const FT_Driver_ClassRec& native) {
    GuestDriverClass driver{};
    driver.root = GuestRoot(native.root);
    driver.faceObjectSize = native.face_object_size;
    driver.sizeObjectSize = native.size_object_size;
    driver.slotObjectSize = native.slot_object_size;
    const void* const methods[] = {
        GuestMethod(native.init_face), GuestMethod(native.done_face),
        GuestMethod(native.init_size), GuestMethod(native.done_size),
        GuestMethod(native.init_slot), GuestMethod(native.done_slot),
        GuestMethod(native.load_glyph), GuestMethod(native.get_kerning),
        GuestMethod(native.attach_file), GuestMethod(native.get_advances),
        GuestMethod(native.request_size), GuestMethod(native.select_size)};
    static_assert(std::size(methods) == std::size(driver.methods));
    std::copy(std::begin(methods), std::end(methods), driver.methods);
    return driver;
}

struct ExportedModule {
    const FT_Module_Class* native = nullptr;
    GuestDriverClass driver{};
    GuestRendererClass renderer{};

    explicit ExportedModule(const FT_Module_Class* module) : native(module) {
        if (IsRenderer()) {
            renderer = GuestRenderer(*reinterpret_cast<const FT_Renderer_Class*>(native));
        } else if (native->module_flags & FT_MODULE_FONT_DRIVER) {
            driver = GuestDriver(*reinterpret_cast<const FT_Driver_ClassRec*>(native));
        } else {
            driver.root = GuestRoot(*native);
        }
    }

    bool IsRenderer() const { return native->module_flags & FT_MODULE_RENDERER; }

    const void* Guest() const {
        return IsRenderer() ? static_cast<const void*>(&renderer) : static_cast<const void*>(&driver);
    }
};

const std::vector<ExportedModule>& ExportedModules() {
    static const std::vector<ExportedModule> modules = [] {
        const FT_Module_Class* const natives[] = {
            ModuleClass(autofit_module_class), ModuleClass(bdf_driver_class), ModuleClass(cff_driver_class),
            ModuleClass(gxv_module_class), ModuleClass(otv_module_class), ModuleClass(pcf_driver_class),
            ModuleClass(pfr_driver_class), ModuleClass(psaux_module_class), ModuleClass(pshinter_module_class),
            ModuleClass(psnames_module_class), ModuleClass(ft_raster1_renderer_class), ModuleClass(sfnt_module_class),
            ModuleClass(ft_smooth_renderer_class), ModuleClass(ft_smooth_lcd_renderer_class),
            ModuleClass(ft_smooth_lcdv_renderer_class), ModuleClass(ft_raster5_renderer_class),
            ModuleClass(t1cid_driver_class), ModuleClass(tt_driver_class),
            ModuleClass(t1_driver_class), ModuleClass(t42_driver_class), ModuleClass(winfnt_driver_class)};
        std::vector<ExportedModule> result;
        result.reserve(std::size(natives));
        for (const auto* native : natives) result.emplace_back(native);
        return result;
    }();
    return modules;
}

const void* ExportModule(const FT_Module_Class* native) {
    for (const auto& entry : ExportedModules()) {
        if (entry.native == native) return entry.Guest();
    }
    throw std::logic_error("sceFreeTypeOlFtaExportModule: the module class is missing from the exported list");
}

int AddGuestModule(void* library, const void* module, const char* caller) {
    const auto host = ReadGuestHost(library);
    if (!host) return FT_Err_Invalid_Library_Handle;
    if (!module) return FT_Err_Invalid_Argument;
    for (const auto& entry : ExportedModules()) {
        if (entry.Guest() == module) return AddModule(library, entry.native);
    }
    NotImplemented_nid_no_patch(caller);
}
}

extern "C" {

void APS5_VABI sceFreeTypeOlFtaAddModuleAutofitter_nid_postfix(void* library) {
    (void)AddModule(library, ModuleClass(autofit_module_class));
}
APS5_EXPORT("r2C1PcTDYxk", sceFreeTypeOlFtaAddModuleAutofitter_nid_postfix);

void APS5_VABI sceFreeTypeOlFtaAddModuleBdf_nid_postfix(void* library) {
    (void)AddModule(library, ModuleClass(bdf_driver_class));
}
APS5_EXPORT("1gAJb1uKyGo", sceFreeTypeOlFtaAddModuleBdf_nid_postfix);

void APS5_VABI sceFreeTypeOlFtaAddModuleCff_nid_postfix(void* library) {
    (void)AddModule(library, ModuleClass(cff_driver_class));
}
APS5_EXPORT("IjquEAbfizc", sceFreeTypeOlFtaAddModuleCff_nid_postfix);

void APS5_VABI sceFreeTypeOlFtaAddModulePcf_nid_postfix(void* library) {
    (void)AddModule(library, ModuleClass(pcf_driver_class));
}
APS5_EXPORT("bAbUJvsiVdI", sceFreeTypeOlFtaAddModulePcf_nid_postfix);

void APS5_VABI sceFreeTypeOlFtaAddModulePfr_nid_postfix(void* library) {
    (void)AddModule(library, ModuleClass(pfr_driver_class));
}
APS5_EXPORT("1GYsjUC-HLM", sceFreeTypeOlFtaAddModulePfr_nid_postfix);

void APS5_VABI sceFreeTypeOlFtaAddModulePsaux_nid_postfix(void* library) {
    (void)AddModule(library, ModuleClass(psaux_module_class));
}
APS5_EXPORT("KLaWCpRxYWo", sceFreeTypeOlFtaAddModulePsaux_nid_postfix);

void APS5_VABI sceFreeTypeOlFtaAddModulePshinter_nid_postfix(void* library) {
    (void)AddModule(library, ModuleClass(pshinter_module_class));
}
APS5_EXPORT("qodr9TJuFds", sceFreeTypeOlFtaAddModulePshinter_nid_postfix);

void APS5_VABI sceFreeTypeOlFtaAddModulePsnames_nid_postfix(void* library) {
    (void)AddModule(library, ModuleClass(psnames_module_class));
}
APS5_EXPORT("Ic8JMhUFe88", sceFreeTypeOlFtaAddModulePsnames_nid_postfix);

void APS5_VABI sceFreeTypeOlFtaAddModuleRaster1_nid_postfix(void* library) {
    (void)AddModule(library, ModuleClass(ft_raster1_renderer_class));
}
APS5_EXPORT("CIrV8Sq2Uic", sceFreeTypeOlFtaAddModuleRaster1_nid_postfix);

void APS5_VABI sceFreeTypeOlFtaAddModuleSfnt_nid_postfix(void* library) {
    (void)AddModule(library, ModuleClass(sfnt_module_class));
}
APS5_EXPORT("eS+4GhL28gs", sceFreeTypeOlFtaAddModuleSfnt_nid_postfix);

void APS5_VABI sceFreeTypeOlFtaAddModuleSmooth_nid_postfix(void* library) {
    (void)AddModule(library, ModuleClass(ft_smooth_renderer_class));
}
APS5_EXPORT("XpA3dnvjl8w", sceFreeTypeOlFtaAddModuleSmooth_nid_postfix);

void APS5_VABI sceFreeTypeOlFtaAddModuleSmoothLcd_nid_no_patch(void* library) {
    (void)AddModule(library, ModuleClass(ft_smooth_lcd_renderer_class));
}
APS5_EXPORT("NLA7bmDS1jc", sceFreeTypeOlFtaAddModuleSmoothLcd_nid_no_patch);

void APS5_VABI sceFreeTypeOlFtaAddModuleSmoothLcdv_nid_no_patch(void* library) {
    (void)AddModule(library, ModuleClass(ft_smooth_lcdv_renderer_class));
}
APS5_EXPORT("xcJCXHqBrjE", sceFreeTypeOlFtaAddModuleSmoothLcdv_nid_no_patch);

void APS5_VABI sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch(void* library) {
    (void)AddModule(library, ModuleClass(ft_raster5_renderer_class));
}
APS5_EXPORT("wbyY8kfNfaI", sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch);

void APS5_VABI sceFreeTypeOlFtaAddModuleT1cid_nid_postfix(void* library) {
    (void)AddModule(library, ModuleClass(t1cid_driver_class));
}
APS5_EXPORT("oKG-LjaBzzs", sceFreeTypeOlFtaAddModuleT1cid_nid_postfix);

void APS5_VABI sceFreeTypeOlFtaAddModuleTruetype_nid_postfix(void* library) {
    (void)AddModule(library, ModuleClass(tt_driver_class));
}
APS5_EXPORT("zxsyxyiLthM", sceFreeTypeOlFtaAddModuleTruetype_nid_postfix);

void APS5_VABI sceFreeTypeOlFtaAddModuleType1_nid_postfix(void* library) {
    (void)AddModule(library, ModuleClass(t1_driver_class));
}
APS5_EXPORT("+v66TBg7tzA", sceFreeTypeOlFtaAddModuleType1_nid_postfix);

void APS5_VABI sceFreeTypeOlFtaAddModuleType42_nid_postfix(void* library) {
    (void)AddModule(library, ModuleClass(t42_driver_class));
}
APS5_EXPORT("ZYpIYZg3Jf4", sceFreeTypeOlFtaAddModuleType42_nid_postfix);

void APS5_VABI sceFreeTypeOlFtaAddModuleWinfonts_nid_postfix(void* library) {
    (void)AddModule(library, ModuleClass(winfnt_driver_class));
}
APS5_EXPORT("JSi+hWkA9pI", sceFreeTypeOlFtaAddModuleWinfonts_nid_postfix);

















int APS5_VABI sceFreeTypeOlFtaRemoveModuleAutofitter_nid_postfix(void* library) {
    return RemoveModule(library, "autofitter");
}
APS5_EXPORT("q2ESpjCIk7w", sceFreeTypeOlFtaRemoveModuleAutofitter_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaRemoveModuleBdf_nid_postfix(void* library) {
    return RemoveModule(library, "bdf");
}
APS5_EXPORT("C0nVvG6+x-s", sceFreeTypeOlFtaRemoveModuleBdf_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaRemoveModuleCff_nid_postfix(void* library) {
    return RemoveModule(library, "cff");
}
APS5_EXPORT("DIIRFBxRfMQ", sceFreeTypeOlFtaRemoveModuleCff_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaRemoveModulePcf_nid_postfix(void* library) {
    return RemoveModule(library, "pcf");
}
APS5_EXPORT("E9y7-AmuziU", sceFreeTypeOlFtaRemoveModulePcf_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaRemoveModulePfr_nid_postfix(void* library) {
    return RemoveModule(library, "pfr");
}
APS5_EXPORT("-whG27+m+C0", sceFreeTypeOlFtaRemoveModulePfr_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaRemoveModulePsaux_nid_postfix(void* library) {
    return RemoveModule(library, "psaux");
}
APS5_EXPORT("wGGhfabJAbs", sceFreeTypeOlFtaRemoveModulePsaux_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaRemoveModulePshinter_nid_postfix(void* library) {
    return RemoveModule(library, "pshinter");
}
APS5_EXPORT("KuJkc0qDvOQ", sceFreeTypeOlFtaRemoveModulePshinter_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaRemoveModulePsnames_nid_postfix(void* library) {
    return RemoveModule(library, "psnames");
}
APS5_EXPORT("jqMurvieLBk", sceFreeTypeOlFtaRemoveModulePsnames_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaRemoveModuleRaster1_nid_postfix(void* library) {
    return RemoveModule(library, "raster1");
}
APS5_EXPORT("z9YQIyuTMV4", sceFreeTypeOlFtaRemoveModuleRaster1_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaRemoveModuleSfnt_nid_postfix(void* library) {
    return RemoveModule(library, "sfnt");
}
APS5_EXPORT("50HTRXvbW-k", sceFreeTypeOlFtaRemoveModuleSfnt_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaRemoveModuleSmooth_nid_postfix(void* library) {
    return RemoveModule(library, "smooth");
}
APS5_EXPORT("M5dtVv0ln5Q", sceFreeTypeOlFtaRemoveModuleSmooth_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaRemoveModuleSmoothLcd_nid_no_patch(void* library) {
    return RemoveModule(library, "smooth-lcd");
}
APS5_EXPORT("xtb9fOR6ilA", sceFreeTypeOlFtaRemoveModuleSmoothLcd_nid_no_patch);

int APS5_VABI sceFreeTypeOlFtaRemoveModuleSmoothLcdv_nid_no_patch(void* library) {
    return RemoveModule(library, "smooth-lcdv");
}
APS5_EXPORT("6z2P2V2XCiI", sceFreeTypeOlFtaRemoveModuleSmoothLcdv_nid_no_patch);

int APS5_VABI sceFreeTypeOlFtaRemoveModuleRaster5_nid_no_patch(void* library) {
    return RemoveModule(library, "raster5");
}
APS5_EXPORT("SKUldaN3e2A", sceFreeTypeOlFtaRemoveModuleRaster5_nid_no_patch);

int APS5_VABI sceFreeTypeOlFtaRemoveModuleT1cid_nid_postfix(void* library) {
    return RemoveModule(library, "t1cid");
}
APS5_EXPORT("MJVrwM6aTTk", sceFreeTypeOlFtaRemoveModuleT1cid_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaRemoveModuleTruetype_nid_postfix(void* library) {
    return RemoveModule(library, "truetype");
}
APS5_EXPORT("EveUtaCYQgk", sceFreeTypeOlFtaRemoveModuleTruetype_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaRemoveModuleType1_nid_postfix(void* library) {
    return RemoveModule(library, "type1");
}
APS5_EXPORT("B7Sw-iUs7e4", sceFreeTypeOlFtaRemoveModuleType1_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaRemoveModuleType42_nid_postfix(void* library) {
    return RemoveModule(library, "type42");
}
APS5_EXPORT("RM21Fgm0ZvQ", sceFreeTypeOlFtaRemoveModuleType42_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaRemoveModuleWinfonts_nid_postfix(void* library) {
    return RemoveModule(library, "winfonts");
}
APS5_EXPORT("OmxJF0FvwWc", sceFreeTypeOlFtaRemoveModuleWinfonts_nid_postfix);


int APS5_VABI sceFreeTypeOlAlloc_nid_postfix(GuestMemoryRec* memory, std::int64_t size, void** output) {
    if (!output) return 6;
    const int savedErrno = errno;
    void* initial = nullptr;
    if (!GuestCopyOut_nid_no_patch(output, &initial, sizeof(initial))) {
        errno = savedErrno;
        return 6;
    }
    GuestMemoryRec guestMemory{};
    const bool copiedMemory = memory && GuestCopyIn_nid_no_patch(&guestMemory, memory, sizeof(guestMemory));
    errno = savedErrno;
    if (!copiedMemory || !guestMemory.alloc || size < 0) return 6;
    if (size == 0) return 0;
    void* allocated = guestMemory.alloc(memory, size);
    if (allocated) std::memset(allocated, 0, static_cast<std::size_t>(size));
    const bool copied = GuestCopyOut_nid_no_patch(output, &allocated, sizeof(allocated));
    if (!copied) {
        if (allocated && guestMemory.free) guestMemory.free(memory, allocated);
        errno = savedErrno;
        return 6;
    }
    errno = savedErrno;
    return allocated ? 0 : 64;
}
APS5_EXPORT("Uw+BZJpflxk", sceFreeTypeOlAlloc_nid_postfix);

void APS5_VABI sceFreeTypeOlFree_nid_postfix(GuestMemoryRec* memory, void** block) {
    if (!memory || !block) return;
    GuestMemoryRec guestMemory{};
    void* guestBlock = nullptr;
    const int savedErrno = errno;
    const bool copiedMemory = GuestCopyIn_nid_no_patch(&guestMemory, memory, sizeof(guestMemory));
    const bool copiedBlock = GuestCopyIn_nid_no_patch(&guestBlock, block, sizeof(guestBlock));
    errno = savedErrno;
    if (!copiedMemory || !guestMemory.free || !copiedBlock || !guestBlock) return;
    void* cleared = nullptr;
    const bool clearedBlock = GuestCopyOut_nid_no_patch(block, &cleared, sizeof(cleared));
    errno = savedErrno;
    if (!clearedBlock) return;
    guestMemory.free(memory, guestBlock);
}
APS5_EXPORT("fHMsRluEMfI", sceFreeTypeOlFree_nid_postfix);



void APS5_VABI sceFreeTypeOlFtaAddModuleGxvalid_nid_postfix(void* library) {
    (void)AddModule(library, ModuleClass(gxv_module_class));
}
APS5_EXPORT("L-qInx9Dldk", sceFreeTypeOlFtaAddModuleGxvalid_nid_postfix);

void APS5_VABI sceFreeTypeOlFtaAddModuleOtvalid_nid_postfix(void* library) {
    (void)AddModule(library, ModuleClass(otv_module_class));
}
APS5_EXPORT("mhK+E1i3VuE", sceFreeTypeOlFtaAddModuleOtvalid_nid_postfix);



int APS5_VABI sceFreeTypeOlFtaRemoveModuleGxvalid_nid_postfix(void* library) {
    return RemoveModule(library, "gxvalid");
}
APS5_EXPORT("s3qCnsS3ATE", sceFreeTypeOlFtaRemoveModuleGxvalid_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaRemoveModuleOtvalid_nid_postfix(void* library) {
    return RemoveModule(library, "otvalid");
}
APS5_EXPORT("OutzOzZp6-w", sceFreeTypeOlFtaRemoveModuleOtvalid_nid_postfix);


int APS5_VABI sceFreeTypeOlFtaSupportFormatBdf_nid_postfix(void* library) {
    return SupportModule(library, ModuleClass(bdf_driver_class));
}
APS5_EXPORT("4to3tThESn0", sceFreeTypeOlFtaSupportFormatBdf_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaSupportFormatPcf_nid_postfix(void* library) {
    return SupportModule(library, ModuleClass(pcf_driver_class));
}
APS5_EXPORT("2D3H+1nhwqQ", sceFreeTypeOlFtaSupportFormatPcf_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaSupportFormatPfr_nid_postfix(void* library) {
    return SupportModule(library, ModuleClass(pfr_driver_class));
}
APS5_EXPORT("upeKra1FaQk", sceFreeTypeOlFtaSupportFormatPfr_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaSupportFormatWinFonts_nid_postfix(void* library) {
    return SupportModule(library, ModuleClass(winfnt_driver_class));
}
APS5_EXPORT("Yu7mmGCjSYM", sceFreeTypeOlFtaSupportFormatWinFonts_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaSupportFormatCid_nid_postfix(void* library) {
    return SupportModule(library, ModuleClass(t1cid_driver_class));
}
APS5_EXPORT("JuzrPZClLew", sceFreeTypeOlFtaSupportFormatCid_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaSupportFormatOpenType_nid_postfix(void* library) {
    return SupportModules(library, ModuleClass(cff_driver_class), ModuleClass(tt_driver_class));
}
APS5_EXPORT("sylevnx-fqk", sceFreeTypeOlFtaSupportFormatOpenType_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaSupportFormatOpenTypeOtf_nid_postfix(void* library) {
    return SupportModule(library, ModuleClass(cff_driver_class));
}
APS5_EXPORT("0RSuGozMl9o", sceFreeTypeOlFtaSupportFormatOpenTypeOtf_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaSupportFormatOpenTypeTtf_nid_postfix(void* library) {
    return SupportModule(library, ModuleClass(tt_driver_class));
}
APS5_EXPORT("J3HnvW8FJV8", sceFreeTypeOlFtaSupportFormatOpenTypeTtf_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaSupportFormatTrueType_nid_postfix(void* library) {
    return SupportModule(library, ModuleClass(tt_driver_class));
}
APS5_EXPORT("YpxR8CqGMIM", sceFreeTypeOlFtaSupportFormatTrueType_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaSupportFormatTrueTypeGx_nid_postfix(void* library) {
    return SupportModules(library, ModuleClass(tt_driver_class), ModuleClass(gxv_module_class));
}
APS5_EXPORT("83qtpn8+XnA", sceFreeTypeOlFtaSupportFormatTrueTypeGx_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaSupportFormatType1_nid_postfix(void* library) {
    return SupportModule(library, ModuleClass(t1_driver_class));
}
APS5_EXPORT("g2p7fkJpuC0", sceFreeTypeOlFtaSupportFormatType1_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaSupportFormatType42_nid_postfix(void* library) {
    return SupportModule(library, ModuleClass(t42_driver_class));
}
APS5_EXPORT("xqjAbn8VNGo", sceFreeTypeOlFtaSupportFormatType42_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaSupportHinterAutoFitter_nid_postfix(void* library) {
    return SupportModule(library, ModuleClass(autofit_module_class));
}
APS5_EXPORT("SDPzjFN7y4E", sceFreeTypeOlFtaSupportHinterAutoFitter_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaSupportRendererRaster1_nid_postfix(void* library) {
    return SupportModule(library, ModuleClass(ft_raster1_renderer_class));
}
APS5_EXPORT("3dTNNBoujn0", sceFreeTypeOlFtaSupportRendererRaster1_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaSupportRendererSmooth_nid_postfix(void* library) {
    return SupportModule(library, ModuleClass(ft_smooth_renderer_class));
}
APS5_EXPORT("b7S96aD8dkE", sceFreeTypeOlFtaSupportRendererSmooth_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaSupportRendererSmoothLcd_nid_no_patch(void* library) {
    return SupportModule(library, ModuleClass(ft_smooth_lcd_renderer_class));
}
APS5_EXPORT("M94SjXo-UVA", sceFreeTypeOlFtaSupportRendererSmoothLcd_nid_no_patch);

int APS5_VABI sceFreeTypeOlFtaSupportRendererSmoothLcdv_nid_no_patch(void* library) {
    return SupportModule(library, ModuleClass(ft_smooth_lcdv_renderer_class));
}
APS5_EXPORT("Ns9a-LjOcDw", sceFreeTypeOlFtaSupportRendererSmoothLcdv_nid_no_patch);

int APS5_VABI sceFreeTypeOlFtaSupportRendererRaster5_nid_no_patch(void* library) {
    return SupportModule(library, ModuleClass(ft_raster5_renderer_class));
}
APS5_EXPORT("Tzm-z36UYKg", sceFreeTypeOlFtaSupportRendererRaster5_nid_no_patch);

int APS5_VABI sceFreeTypeOlFtaSupportModules_nid_postfix(void* library) {
    const auto host = ReadGuestHost(library);
    if (!host) return 0x21;
    FT_Add_Default_Modules(host);
    return 0;
}
APS5_EXPORT("oM0zMNCfXKM", sceFreeTypeOlFtaSupportModules_nid_postfix);


void APS5_VABI sceFreeTypeOlDoneGlyphSlot_nid_postfix(GuestGlyphSlotRec* slot) {
    if (!slot) return;
    void* internal = nullptr;
    const int savedErrno = errno;
    const bool copiedInternal = GuestCopyIn_nid_no_patch(&internal, &slot->internal, sizeof(internal));
    errno = savedErrno;
    if (!copiedInternal || !internal) return;
    auto* owner = static_cast<GuestFace*>(internal);
    FT_Face ownerHost = nullptr;
    const bool copiedHost = GuestCopyIn_nid_no_patch(&ownerHost, &owner->host, sizeof(ownerHost));
    errno = savedErrno;
    if (!copiedHost || slot != &owner->slot || !ownerHost) return;
    if (ownerHost->glyph) FT_Done_GlyphSlot(ownerHost->glyph);
}
APS5_EXPORT("oJm1lThZ3iQ", sceFreeTypeOlDoneGlyphSlot_nid_postfix);

const void* APS5_VABI sceFreeTypeOlFtaExportModuleAutofitter_nid_postfix() {
    return ExportModule(ModuleClass(autofit_module_class));
}
APS5_EXPORT("bZYqFlUVPCY", sceFreeTypeOlFtaExportModuleAutofitter_nid_postfix);

const void* APS5_VABI sceFreeTypeOlFtaExportModuleBdf_nid_postfix() {
    return ExportModule(ModuleClass(bdf_driver_class));
}
APS5_EXPORT("ZhVdSRyrpUI", sceFreeTypeOlFtaExportModuleBdf_nid_postfix);

const void* APS5_VABI sceFreeTypeOlFtaExportModuleCff_nid_postfix() {
    return ExportModule(ModuleClass(cff_driver_class));
}
APS5_EXPORT("phi4au-2t04", sceFreeTypeOlFtaExportModuleCff_nid_postfix);

const void* APS5_VABI sceFreeTypeOlFtaExportModuleGxvalid_nid_postfix() {
    return ExportModule(ModuleClass(gxv_module_class));
}
APS5_EXPORT("qC+tiGwcW7E", sceFreeTypeOlFtaExportModuleGxvalid_nid_postfix);

const void* APS5_VABI sceFreeTypeOlFtaExportModuleOtvalid_nid_postfix() {
    return ExportModule(ModuleClass(otv_module_class));
}
APS5_EXPORT("rl7aW17qQb8", sceFreeTypeOlFtaExportModuleOtvalid_nid_postfix);

const void* APS5_VABI sceFreeTypeOlFtaExportModulePcf_nid_postfix() {
    return ExportModule(ModuleClass(pcf_driver_class));
}
APS5_EXPORT("-qwk1RxUuDA", sceFreeTypeOlFtaExportModulePcf_nid_postfix);

const void* APS5_VABI sceFreeTypeOlFtaExportModulePfr_nid_postfix() {
    return ExportModule(ModuleClass(pfr_driver_class));
}
APS5_EXPORT("mQYQAi8B0Yo", sceFreeTypeOlFtaExportModulePfr_nid_postfix);

const void* APS5_VABI sceFreeTypeOlFtaExportModulePsaux_nid_postfix() {
    return ExportModule(ModuleClass(psaux_module_class));
}
APS5_EXPORT("4TJ1qJGXAV8", sceFreeTypeOlFtaExportModulePsaux_nid_postfix);

const void* APS5_VABI sceFreeTypeOlFtaExportModulePshinter_nid_postfix() {
    return ExportModule(ModuleClass(pshinter_module_class));
}
APS5_EXPORT("IewcaRR3F8I", sceFreeTypeOlFtaExportModulePshinter_nid_postfix);

const void* APS5_VABI sceFreeTypeOlFtaExportModulePsnames_nid_postfix() {
    return ExportModule(ModuleClass(psnames_module_class));
}
APS5_EXPORT("vuuFugcw5ss", sceFreeTypeOlFtaExportModulePsnames_nid_postfix);

const void* APS5_VABI sceFreeTypeOlFtaExportModuleRaster1_nid_postfix() {
    return ExportModule(ModuleClass(ft_raster1_renderer_class));
}
APS5_EXPORT("xaswa+ndZS0", sceFreeTypeOlFtaExportModuleRaster1_nid_postfix);

const void* APS5_VABI sceFreeTypeOlFtaExportModuleSfnt_nid_postfix() {
    return ExportModule(ModuleClass(sfnt_module_class));
}
APS5_EXPORT("5-z1quqcDYo", sceFreeTypeOlFtaExportModuleSfnt_nid_postfix);

const void* APS5_VABI sceFreeTypeOlFtaExportModuleSmooth_nid_postfix() {
    return ExportModule(ModuleClass(ft_smooth_renderer_class));
}
APS5_EXPORT("VVfxa65sWF0", sceFreeTypeOlFtaExportModuleSmooth_nid_postfix);

const void* APS5_VABI sceFreeTypeOlFtaExportModuleSmoothLcd_nid_no_patch() {
    return ExportModule(ModuleClass(ft_smooth_lcd_renderer_class));
}
APS5_EXPORT("+bRRhPeBqZI", sceFreeTypeOlFtaExportModuleSmoothLcd_nid_no_patch);

const void* APS5_VABI sceFreeTypeOlFtaExportModuleSmoothLcdv_nid_no_patch() {
    return ExportModule(ModuleClass(ft_smooth_lcdv_renderer_class));
}
APS5_EXPORT("q7kTOFaQrW4", sceFreeTypeOlFtaExportModuleSmoothLcdv_nid_no_patch);

const void* APS5_VABI sceFreeTypeOlFtaExportModuleRaster5_nid_no_patch() {
    return ExportModule(ModuleClass(ft_raster5_renderer_class));
}
APS5_EXPORT("6zDeyzjWz-8", sceFreeTypeOlFtaExportModuleRaster5_nid_no_patch);

const void* APS5_VABI sceFreeTypeOlFtaExportModuleT1cid_nid_postfix() {
    return ExportModule(ModuleClass(t1cid_driver_class));
}
APS5_EXPORT("aX8PI-h3+dE", sceFreeTypeOlFtaExportModuleT1cid_nid_postfix);

const void* APS5_VABI sceFreeTypeOlFtaExportModuleTruetype_nid_postfix() {
    return ExportModule(ModuleClass(tt_driver_class));
}
APS5_EXPORT("KIKL0rz6o-A", sceFreeTypeOlFtaExportModuleTruetype_nid_postfix);

const void* APS5_VABI sceFreeTypeOlFtaExportModuleType1_nid_postfix() {
    return ExportModule(ModuleClass(t1_driver_class));
}
APS5_EXPORT("QPh+yb2Y8AQ", sceFreeTypeOlFtaExportModuleType1_nid_postfix);

const void* APS5_VABI sceFreeTypeOlFtaExportModuleType42_nid_postfix() {
    return ExportModule(ModuleClass(t42_driver_class));
}
APS5_EXPORT("u36SHyuWQCA", sceFreeTypeOlFtaExportModuleType42_nid_postfix);

const void* APS5_VABI sceFreeTypeOlFtaExportModuleWinfonts_nid_postfix() {
    return ExportModule(ModuleClass(winfnt_driver_class));
}
APS5_EXPORT("ZHsmiChQLTk", sceFreeTypeOlFtaExportModuleWinfonts_nid_postfix);

int APS5_VABI sceFreeTypeOlFtaAddModule_nid_postfix(void* library, const void* module) {
    return AddGuestModule(library, module, __func__);
}
APS5_EXPORT("mCIXittfvrw", sceFreeTypeOlFtaAddModule_nid_postfix);

int APS5_VABI sceFreeTypeOlAddModule_nid_postfix(void* library, const void* module) {
    return AddGuestModule(library, module, __func__);
}
APS5_EXPORT("LonHHN98tMI", sceFreeTypeOlAddModule_nid_postfix);

}

#endif
