#pragma once

#include "prx/libSceFreeType/include/Api.hpp"

extern "C" {
int APS5_VABI sceFreeTypeOlStubSetCharSizes_nid_no_patch(FreeType::GuestSizeRec* size, std::int64_t width, std::int64_t height, std::uint32_t horiResolution, std::uint32_t vertResolution);
int APS5_VABI sceFreeTypeOlStubSetPixelSizes_nid_no_patch(FreeType::GuestSizeRec* size, std::uint32_t width, std::uint32_t height);
int APS5_VABI FT_Attach_Stream_nid_postfix(FreeType::GuestFaceRec* face, const FreeType::GuestOpenArgs* parameters);
int APS5_VABI sceFreeTypeOlClassicKernValidate_nid_no_patch(FreeType::GuestFaceRec* face, std::uint32_t validationFlags, const std::uint8_t** ckernTable);
void APS5_VABI sceFreeTypeOlClassicKernFree_nid_no_patch(FreeType::GuestFaceRec* face, const std::uint8_t* table);
void APS5_VABI sceFreeTypeOlDoneGlyphSlot_nid_postfix(FreeType::GuestGlyphSlotRec* slot);
int APS5_VABI sceFreeTypeOlFtaSupportFormatBdf_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaSupportFormatPcf_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaSupportFormatPfr_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaSupportFormatWinFonts_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaSupportFormatCid_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaSupportFormatOpenType_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaSupportFormatOpenTypeOtf_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaSupportFormatOpenTypeTtf_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaSupportFormatTrueType_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaSupportFormatTrueTypeGx_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaSupportFormatType1_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaSupportFormatType42_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaSupportHinterAutoFitter_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaSupportRendererRaster1_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaSupportRendererSmooth_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaSupportRendererRaster5_nid_no_patch(void* library);
int APS5_VABI sceFreeTypeOlFtaSupportRendererSmoothLcd_nid_no_patch(void* library);
int APS5_VABI sceFreeTypeOlFtaSupportRendererSmoothLcdv_nid_no_patch(void* library);
int APS5_VABI sceFreeTypeOlFtaSupportModules_nid_postfix(void* library);

void APS5_VABI sceFreeTypeOlFtaAddModuleGxvalid_nid_postfix(void* library);
void APS5_VABI sceFreeTypeOlFtaAddModuleOtvalid_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaRemoveModuleGxvalid_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaRemoveModuleOtvalid_nid_postfix(void* library);

int APS5_VABI sceFreeTypeOlCMapNew_nid_no_patch(const FreeType::GuestCMapClass* clazz, void* initData,
                                               const FreeType::GuestCharMapRec* charmap, FreeType::GuestCMap** output);
void APS5_VABI sceFreeTypeOlCMapDone_nid_no_patch(FreeType::GuestCMap* cmap);

int APS5_VABI sceFreeTypeOlAlloc_nid_postfix(FreeType::GuestMemoryRec* memory, std::int64_t size, void** output);
void APS5_VABI sceFreeTypeOlFree_nid_postfix(FreeType::GuestMemoryRec* memory, void** block);
void APS5_VABI sceFreeTypeOlFtaAddModuleAutofitter_nid_postfix(void* library);
void APS5_VABI sceFreeTypeOlFtaAddModuleBdf_nid_postfix(void* library);
void APS5_VABI sceFreeTypeOlFtaAddModuleCff_nid_postfix(void* library);
void APS5_VABI sceFreeTypeOlFtaAddModulePcf_nid_postfix(void* library);
void APS5_VABI sceFreeTypeOlFtaAddModulePfr_nid_postfix(void* library);
void APS5_VABI sceFreeTypeOlFtaAddModulePsaux_nid_postfix(void* library);
void APS5_VABI sceFreeTypeOlFtaAddModulePshinter_nid_postfix(void* library);
void APS5_VABI sceFreeTypeOlFtaAddModulePsnames_nid_postfix(void* library);
void APS5_VABI sceFreeTypeOlFtaAddModuleRaster1_nid_postfix(void* library);
void APS5_VABI sceFreeTypeOlFtaAddModuleSfnt_nid_postfix(void* library);
void APS5_VABI sceFreeTypeOlFtaAddModuleSmooth_nid_postfix(void* library);
void APS5_VABI sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch(void* library);
void APS5_VABI sceFreeTypeOlFtaAddModuleSmoothLcd_nid_no_patch(void* library);
void APS5_VABI sceFreeTypeOlFtaAddModuleSmoothLcdv_nid_no_patch(void* library);
void APS5_VABI sceFreeTypeOlFtaAddModuleT1cid_nid_postfix(void* library);
void APS5_VABI sceFreeTypeOlFtaAddModuleTruetype_nid_postfix(void* library);
void APS5_VABI sceFreeTypeOlFtaAddModuleType1_nid_postfix(void* library);
void APS5_VABI sceFreeTypeOlFtaAddModuleType42_nid_postfix(void* library);
void APS5_VABI sceFreeTypeOlFtaAddModuleWinfonts_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaRemoveModuleAutofitter_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaRemoveModuleBdf_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaRemoveModuleCff_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaRemoveModulePcf_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaRemoveModulePfr_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaRemoveModulePsaux_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaRemoveModulePshinter_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaRemoveModulePsnames_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaRemoveModuleRaster1_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaRemoveModuleSfnt_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaRemoveModuleSmooth_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaRemoveModuleRaster5_nid_no_patch(void* library);
int APS5_VABI sceFreeTypeOlFtaRemoveModuleSmoothLcd_nid_no_patch(void* library);
int APS5_VABI sceFreeTypeOlFtaRemoveModuleSmoothLcdv_nid_no_patch(void* library);
int APS5_VABI sceFreeTypeOlFtaRemoveModuleT1cid_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaRemoveModuleTruetype_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaRemoveModuleType1_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaRemoveModuleType42_nid_postfix(void* library);
int APS5_VABI sceFreeTypeOlFtaRemoveModuleWinfonts_nid_postfix(void* library);

const void* APS5_VABI sceFreeTypeOlFtaExportModuleAutofitter_nid_postfix();
const void* APS5_VABI sceFreeTypeOlFtaExportModuleBdf_nid_postfix();
const void* APS5_VABI sceFreeTypeOlFtaExportModuleCff_nid_postfix();
const void* APS5_VABI sceFreeTypeOlFtaExportModuleGxvalid_nid_postfix();
const void* APS5_VABI sceFreeTypeOlFtaExportModuleOtvalid_nid_postfix();
const void* APS5_VABI sceFreeTypeOlFtaExportModulePcf_nid_postfix();
const void* APS5_VABI sceFreeTypeOlFtaExportModulePfr_nid_postfix();
const void* APS5_VABI sceFreeTypeOlFtaExportModulePsaux_nid_postfix();
const void* APS5_VABI sceFreeTypeOlFtaExportModulePshinter_nid_postfix();
const void* APS5_VABI sceFreeTypeOlFtaExportModulePsnames_nid_postfix();
const void* APS5_VABI sceFreeTypeOlFtaExportModuleRaster1_nid_postfix();
const void* APS5_VABI sceFreeTypeOlFtaExportModuleSfnt_nid_postfix();
const void* APS5_VABI sceFreeTypeOlFtaExportModuleSmooth_nid_postfix();
const void* APS5_VABI sceFreeTypeOlFtaExportModuleRaster5_nid_no_patch();
const void* APS5_VABI sceFreeTypeOlFtaExportModuleSmoothLcd_nid_no_patch();
const void* APS5_VABI sceFreeTypeOlFtaExportModuleSmoothLcdv_nid_no_patch();
const void* APS5_VABI sceFreeTypeOlFtaExportModuleT1cid_nid_postfix();
const void* APS5_VABI sceFreeTypeOlFtaExportModuleTruetype_nid_postfix();
const void* APS5_VABI sceFreeTypeOlFtaExportModuleType1_nid_postfix();
const void* APS5_VABI sceFreeTypeOlFtaExportModuleType42_nid_postfix();
const void* APS5_VABI sceFreeTypeOlFtaExportModuleWinfonts_nid_postfix();
int APS5_VABI sceFreeTypeOlFtaAddModule_nid_postfix(void* library, const void* module);
int APS5_VABI sceFreeTypeOlAddModule_nid_postfix(void* library, const void* module);
}
