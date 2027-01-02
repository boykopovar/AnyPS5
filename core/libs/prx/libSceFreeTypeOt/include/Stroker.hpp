#pragma once

#include "prx/libSceFreeType/include/GuestFreeType.hpp"

#include <cstdint>

extern "C" {

int APS5_VABI sceFreeTypeOtStrokerNew_nid_no_patch(FreeType::GuestLibrary* library, void** stroker);
void APS5_VABI sceFreeTypeOtStrokerSet_nid_no_patch(void* stroker, std::int64_t radius, std::int32_t lineCap, std::int32_t lineJoin, std::int64_t miterLimit);
void APS5_VABI sceFreeTypeOtStrokerRewind_nid_no_patch(void* stroker);
void APS5_VABI sceFreeTypeOtStrokerDone_nid_no_patch(void* stroker);
int APS5_VABI sceFreeTypeOtStrokerParseOutline_nid_no_patch(void* stroker, const FreeType::GuestOutline* outline, std::uint8_t opened);
int APS5_VABI sceFreeTypeOtStrokerBeginSubPath_nid_no_patch(void* stroker, const FreeType::GuestVector* to, std::uint8_t open);
int APS5_VABI sceFreeTypeOtStrokerEndSubPath_nid_no_patch(void* stroker);
int APS5_VABI sceFreeTypeOtStrokerLineTo_nid_no_patch(void* stroker, const FreeType::GuestVector* to);
int APS5_VABI sceFreeTypeOtStrokerConicTo_nid_no_patch(void* stroker, const FreeType::GuestVector* control, const FreeType::GuestVector* to);
int APS5_VABI sceFreeTypeOtStrokerCubicTo_nid_no_patch(void* stroker, const FreeType::GuestVector* control1, const FreeType::GuestVector* control2, const FreeType::GuestVector* to);
int APS5_VABI sceFreeTypeOtStrokerGetBorderCounts_nid_no_patch(void* stroker, std::uint32_t border, std::uint32_t* points, std::uint32_t* contours);
int APS5_VABI sceFreeTypeOtStrokerGetCounts_nid_no_patch(void* stroker, std::uint32_t* points, std::uint32_t* contours);
void APS5_VABI sceFreeTypeOtStrokerExportBorder_nid_no_patch(void* stroker, std::uint32_t border, FreeType::GuestOutline* outline);
void APS5_VABI sceFreeTypeOtStrokerExport_nid_no_patch(void* stroker, FreeType::GuestOutline* outline);
int APS5_VABI FT_Glyph_Stroke_nid_postfix(FreeType::GuestGlyphRec** glyph, void* stroker, std::uint8_t destroy);
int APS5_VABI sceFreeTypeOtGlyphStrokeBorder_nid_no_patch(FreeType::GuestGlyphRec** glyph, void* stroker, std::uint8_t inside, std::uint8_t destroy);

}
