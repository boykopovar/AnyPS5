#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstddef>

struct CairoContext;
struct CairoSurface;

extern "C" {

void APS5_VABI _ZN3WTF11setDataFileEPKc(const char* path);
void APS5_VABI _ZN3WTF12refIfNotNullI14_cairo_surfaceEEvPT_(CairoSurface* surface);
void APS5_VABI _ZN3WTF12refIfNotNullI6_cairoEEvPT_(CairoContext* context);
bool APS5_VABI _ZN3WTF14FileSystemImpl30appendFileContentsToFileHandleERKNS_6StringERi(const NKWebKit::WtfAbi::String& path, int& target);
bool APS5_VABI _ZN3WTF14FileSystemImpl8hardLinkERKNS_6StringES3_(const NKWebKit::WtfAbi::String& targetPath, const NKWebKit::WtfAbi::String& linkPath);
void APS5_VABI _ZN3WTF14derefIfNotNullI14_cairo_surfaceEEvPT_(CairoSurface* surface);
void APS5_VABI _ZN3WTF14derefIfNotNullI6_cairoEEvPT_(CairoContext* context);
std::size_t APS5_VABI _ZN3WTF15memoryFootprintEv();

}
