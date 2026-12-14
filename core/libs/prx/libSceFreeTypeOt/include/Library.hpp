#pragma once

#include "prx/libSceFreeType/include/GuestFreeType.hpp"
#include "prx/libSceFreeType/include/GuestList.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <cstdint>

extern "C" {

int APS5_VABI FT_Reference_Library_nid_postfix(FreeType::GuestLibrary* library);
int APS5_VABI FT_New_Library_nid_postfix(FreeType::GuestMemoryRec* memory, FreeType::GuestLibrary** alibrary);
int APS5_VABI FT_ClassicKern_Validate_nid_no_patch(FreeType::GuestFaceRec* face, std::uint32_t validationFlags, const std::uint8_t** ckernTable);
void APS5_VABI FT_ClassicKern_Free_nid_no_patch(FreeType::GuestFaceRec* face, const std::uint8_t* table);
void* APS5_VABI FT_Lookup_Renderer_nid_postfix(FreeType::GuestLibrary* library, std::uint32_t format, void** node);

}
