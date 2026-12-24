#include "prx/libSceFont/include/Api.hpp"
// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <limits>
#include <memory>

#include "prx/libSceFont/include/FontInternal.hpp"

namespace {

using namespace Font;

std::uint32_t EffectiveEdition(std::uint64_t edition) {
    return static_cast<std::uint32_t>(edition >> 32);
}

std::uint32_t* AcquireDeviceCache(FontLibNative* library) {
    auto* const busy = reinterpret_cast<std::uint32_t*>(std::numeric_limits<std::uintptr_t>::max());
    std::atomic_ref<std::uint32_t*> slot(library->device_cache_buf);
    for (;;) {
        std::uint32_t* current = slot.load(std::memory_order_acquire);
        if (current != busy && slot.compare_exchange_weak(current, busy, std::memory_order_acq_rel)) return current;
        Backoff();
    }
}

void ReleaseDeviceCache(FontLibNative* library, std::uint32_t* cache) {
    std::atomic_ref<std::uint32_t*>(library->device_cache_buf).store(cache, std::memory_order_release);
}

void* AcquireRendererSelection(RendererNative* renderer) {
    auto* const busy = reinterpret_cast<void*>(std::numeric_limits<std::uintptr_t>::max());
    std::atomic_ref<void*> slot(renderer->selection);
    for (;;) {
        void* current = slot.load(std::memory_order_acquire);
        if (current != busy && slot.compare_exchange_weak(current, busy, std::memory_order_acq_rel)) return current;
        Backoff();
    }
}

std::atomic<std::uint32_t> glyphSupportLock;
const FontGlyphSupport* glyphSupportSlots[2];
std::uint32_t glyphSupportCount;

void* CreateFontContext(FontLibNative* library, std::uint32_t entries, std::uint32_t size) {
    void* ctx = library->iface->alloc(library->alloc_ctx, size);
    if (!ctx) return nullptr;
    std::memset(ctx, 0, size);
    auto* header = static_cast<FontCtxHeader*>(ctx);
    header->lock_word = 0;
    header->max_entries = entries;
    header->base = entries != 0 ? static_cast<std::uint8_t*>(ctx) + sizeof(FontCtxHeader) : nullptr;
    return ctx;
}

int SupportFonts(FontLibrary library, void* FontLibNative::*slot, std::uint32_t entries, std::uint32_t size, std::uint32_t formats) {
    auto* lib = static_cast<FontLibNative*>(library);
    if (!lib || lib->magic != LIBRARY_MAGIC) return SCE_FONT_ERROR_INVALID_LIBRARY;
    std::uint32_t previous = 0;
    if (!AcquireLibraryLock(lib, previous)) return SCE_FONT_ERROR_INVALID_LIBRARY;
    const auto finish = [&](int rc) {
        ReleaseLibraryLock(lib, previous);
        return rc;
    };
    if (lib->*slot) return finish(SCE_FONT_ERROR_ALREADY_SPECIFIED);
    void* ctx = CreateFontContext(lib, entries, size);
    if (!ctx) return finish(SCE_FONT_ERROR_ALLOCATION_FAILED);
    if (!lib->sys_driver || !lib->sys_driver->support_formats) {
        lib->iface->dealloc(lib->alloc_ctx, ctx);
        return finish(SCE_FONT_ERROR_INVALID_LIBRARY);
    }
    const int rc = lib->sys_driver->support_formats(lib, formats);
    if (rc != SCE_FONT_OK) {
        lib->iface->dealloc(lib->alloc_ctx, ctx);
        return finish(rc);
    }
    lib->*slot = ctx;
    return finish(SCE_FONT_OK);
}

}

#pragma GCC visibility push(default)

extern "C" {

int APS5_VABI sceFontSupportSystemUpdation(FontLibrary library, std::uint32_t version) {
    auto* lib = static_cast<FontLibNative*>(library);
    std::uint32_t previous = 0;
    if (!AcquireLibraryLock(lib, previous)) return SCE_FONT_ERROR_INVALID_LIBRARY;
    constexpr std::uint32_t SupportedVersion = 0x20230801;
    constexpr std::uint16_t SystemUpdationFlag = 0x0200;
    const bool supported = version == SupportedVersion;
    if (supported) lib->reserved0 |= SystemUpdationFlag;
    ReleaseLibraryLock(lib, previous);
    return supported ? SCE_FONT_OK : SCE_FONT_ERROR_INVALID_PARAMETER;
}

int APS5_VABI sceFontMemoryInit(FontMemory* memory, void* regionAddress, std::uint32_t regionSize, const FontMemoryInterface* iface, void* mspaceObject, FontMemoryDestroyFunction destroyCallback, void* destroyObject) {
    if (!memory) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (!iface && (!regionAddress || regionSize == 0)) {
        CopyOutGuest(&memory->mem_kind, std::uint16_t{0});
        return SCE_FONT_ERROR_INVALID_PARAMETER;
    }
    FontMemory initialized{};
    initialized.mem_kind = MEMORY_MAGIC;
    initialized.region_size = regionSize;
    initialized.region_base = regionAddress;
    initialized.mspace_handle = mspaceObject;
    initialized.iface = iface;
    initialized.on_destroy = destroyCallback;
    initialized.destroy_ctx = destroyObject;
    initialized.some_ctx2 = mspaceObject;
    if (!CopyOutGuest(memory, initialized)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontMemoryTerm(FontMemory* memory) {
    if (!memory) return SCE_FONT_ERROR_INVALID_PARAMETER;
    FontMemory record;
    if (!CopyInGuest(record, memory) || !OutputWritable(memory)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (record.mem_kind != MEMORY_MAGIC) return SCE_FONT_ERROR_INVALID_MEMORY;
    if (static_cast<std::int8_t>(record.attr_bits & 0xFF) < 0) {
        if (record.iface) {
            FontMemoryInterface iface{};
            if (!CopyInGuest(iface, record.iface)) return SCE_FONT_ERROR_INVALID_MEMORY;
            if (iface.mspace_destroy) iface.mspace_destroy(record.some_ctx2, record.mspace_handle);
        }
        CopyOutGuest(memory, FontMemory{});
        return SCE_FONT_OK;
    }
    if (record.on_destroy) {
        CopyOutGuest(&memory->mem_kind, std::uint16_t{0});
        record.on_destroy(memory, record.mspace_handle, record.destroy_ctx);
        return SCE_FONT_OK;
    }
    CopyOutGuest(memory, FontMemory{});
    return SCE_FONT_OK;
}

int APS5_VABI sceFontCreateLibraryWithEdition(const FontMemory* memory, const void* createParams, std::uint64_t edition, FontLibrary* pLibrary) {
    if (pLibrary && !CopyOutGuest(pLibrary, FontLibrary{})) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (!memory) return SCE_FONT_ERROR_INVALID_PARAMETER;
    FontMemory record{};
    FontMemoryInterface iface{};
    if (!CopyInGuest(record, memory) || record.mem_kind != MEMORY_MAGIC || !record.iface || !CopyInGuest(iface, record.iface) || !iface.alloc || !iface.dealloc) return SCE_FONT_ERROR_INVALID_MEMORY;
    if (!createParams || !pLibrary) return SCE_FONT_ERROR_INVALID_PARAMETER;
    const auto* driver = static_cast<const SysDriver*>(createParams);
    decltype(driver->init) initFn = nullptr;
    decltype(driver->term) termFn = nullptr;
    if (!CopyInGuest(initFn, &driver->init) || !CopyInGuest(termFn, &driver->term)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    const auto allocFn = iface.alloc;
    const auto freeFn = iface.dealloc;
    auto* lib = static_cast<FontLibNative*>(allocFn(record.mspace_handle, sizeof(FontLibNative)));
    if (!lib) return SCE_FONT_ERROR_ALLOCATION_FAILED;
    void* workspace = allocFn(record.mspace_handle, 0x4000);
    if (!workspace) {
        freeFn(record.mspace_handle, lib);
        return SCE_FONT_ERROR_ALLOCATION_FAILED;
    }
    std::memset(lib, 0, sizeof(FontLibNative));
    lib->mem_kind = MEMORY_MAGIC;
    lib->region_size = record.region_size;
    lib->region_base = record.region_base;
    lib->alloc_ctx = record.mspace_handle;
    lib->iface = record.iface;
    lib->alloc_fn = iface.alloc;
    lib->dealloc_fn = iface.dealloc;
    lib->realloc_fn = iface.realloc_fn;
    lib->calloc_fn = iface.calloc_fn;
    lib->sys_driver = driver;
    lib->workspace_size = 0x4000;
    lib->workspace = workspace;
    lib->list_head_ptr = &lib->list_head;
    lib->list_head = nullptr;
    const int rc = initFn ? initFn(memory, lib) : SCE_FONT_ERROR_INVALID_PARAMETER;
    if (rc != SCE_FONT_OK) {
        freeFn(record.mspace_handle, workspace);
        freeFn(record.mspace_handle, lib);
        return rc;
    }
    const std::uint32_t version = EffectiveEdition(edition);
    if (version > 0x92FFFFu) {
        if (version < 0x1500000u) {
            lib->feature_word |= 1u | 2u | 4u;
        } else if (version < 0x2000000u) {
            lib->feature_word |= 2u | 4u;
        } else if (version <= 0x2000070u) {
            lib->feature_word |= 4u;
        }
    }
    lib->magic = LIBRARY_MAGIC;
    if (!CopyOutGuest(pLibrary, static_cast<FontLibrary>(lib))) {
        if (termFn) termFn(lib);
        freeFn(record.mspace_handle, workspace);
        freeFn(record.mspace_handle, lib);
        return SCE_FONT_ERROR_INVALID_PARAMETER;
    }
    return SCE_FONT_OK;
}

int APS5_VABI sceFontCreateLibrary(const FontMemory* memory, const void* createParams, FontLibrary* pLibrary) {
    return sceFontCreateLibraryWithEdition(memory, createParams, 0, pLibrary);
}

int APS5_VABI sceFontDestroyLibrary(FontLibrary* pLibrary) {
    if (!pLibrary) return SCE_FONT_ERROR_INVALID_PARAMETER;
    FontLibrary handle = nullptr;
    if (!CopyInGuest(handle, pLibrary) || !OutputWritable(pLibrary)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    auto* lib = static_cast<FontLibNative*>(handle);
    if (!lib || lib->magic != LIBRARY_MAGIC) return SCE_FONT_ERROR_INVALID_LIBRARY;
    decltype(lib->sys_driver->term) termFn = nullptr;
    if (lib->sys_driver && !CopyInGuest(termFn, &lib->sys_driver->term)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (termFn) {
        const int rc = termFn(lib);
        if (rc != SCE_FONT_OK) return rc;
    }
    const auto freeFn = lib->iface->dealloc;
    void* allocCtx = lib->alloc_ctx;
    if ((lib->flags & 1u) != 0 && lib->device_cache_buf) freeFn(allocCtx, lib->device_cache_buf);
    if (lib->external_fonts_ctx) freeFn(allocCtx, lib->external_fonts_ctx);
    if (lib->sysfonts_ctx) freeFn(allocCtx, lib->sysfonts_ctx);
    if (lib->workspace) freeFn(allocCtx, lib->workspace);
    lib->magic = 0;
    freeFn(allocCtx, lib);
    CopyOutGuest(pLibrary, FontLibrary{});
    return SCE_FONT_OK;
}

int APS5_VABI sceFontCreateRendererWithEdition(const FontMemory* memory, const void* createParams, std::uint64_t edition, FontRenderer* pRenderer) {
    if (pRenderer && !CopyOutGuest(pRenderer, FontRenderer{})) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (!memory) return SCE_FONT_ERROR_INVALID_PARAMETER;
    int rc = SCE_FONT_ERROR_INVALID_MEMORY;
    FontMemory record{};
    FontMemoryInterface iface{};
    if (CopyInGuest(record, memory) && record.mem_kind == MEMORY_MAGIC && record.iface && CopyInGuest(iface, record.iface) && iface.alloc && iface.dealloc) {
        rc = SCE_FONT_ERROR_INVALID_PARAMETER;
        RendererSelection selection{};
        if (createParams && pRenderer && CopyInGuest(selection, static_cast<const RendererSelection*>(createParams)) && selection.size >= sizeof(RendererNative)) {
            const auto allocFn = iface.alloc;
            const auto freeFn = iface.dealloc;
            void* rendererMemory = allocFn(record.mspace_handle, selection.size);
            void* workspace = allocFn(record.mspace_handle, 0x4000);
            rc = SCE_FONT_ERROR_ALLOCATION_FAILED;
            if (rendererMemory && workspace) {
                auto* renderer = static_cast<RendererNative*>(rendererMemory);
                std::memset(renderer, 0, offsetof(RendererNative, mem_kind));
                renderer->magic = RENDERER_MAGIC;
                renderer->mem_kind = MEMORY_MAGIC;
                renderer->region_size = record.region_size;
                renderer->region_base = record.region_base;
                renderer->alloc_ctx = record.mspace_handle;
                renderer->mem_iface = record.iface;
                renderer->alloc_fn = iface.alloc;
                renderer->free_fn = iface.dealloc;
                renderer->realloc_fn = iface.realloc_fn;
                renderer->calloc_fn = iface.calloc_fn;
                renderer->selection = const_cast<void*>(createParams);
                renderer->outline_magic_0x90 = 0x400000000000ull;
                renderer->workspace = workspace;
                renderer->workspace_size = 0x4000;
                renderer->reserved_a8 = 0;
                renderer->outline_policy_flag = 0;
                rc = selection.create_fn ? selection.create_fn(renderer) : SCE_FONT_ERROR_FATAL;
                if (rc == SCE_FONT_OK) {
                    if (EffectiveEdition(edition) - 0x930000u < 0x1BD0000u) {
                        renderer->feature_byte_0x0c |= 1u;
                        renderer->outline_policy_flag = 1;
                    }
                    if (CopyOutGuest(pRenderer, static_cast<FontRenderer>(renderer))) return SCE_FONT_OK;
                    if (selection.destroy_fn) selection.destroy_fn(renderer);
                    rc = SCE_FONT_ERROR_INVALID_PARAMETER;
                }
            }
            if (workspace) freeFn(record.mspace_handle, workspace);
            if (rendererMemory) freeFn(record.mspace_handle, rendererMemory);
        }
    }
    return rc;
}

int APS5_VABI sceFontCreateRenderer(const FontMemory* memory, const void* createParams, FontRenderer* pRenderer) {
    return sceFontCreateRendererWithEdition(memory, createParams, 0, pRenderer);
}

int APS5_VABI sceFontDestroyRenderer(FontRenderer* pRenderer) {
    if (!pRenderer) return SCE_FONT_ERROR_INVALID_PARAMETER;
    FontRenderer handle = nullptr;
    if (!CopyInGuest(handle, pRenderer) || !OutputWritable(pRenderer)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    auto* renderer = static_cast<RendererNative*>(handle);
    if (!renderer || renderer->magic != RENDERER_MAGIC) return SCE_FONT_ERROR_INVALID_RENDERER;
    const auto* selection = static_cast<const RendererSelection*>(AcquireRendererSelection(renderer));
    int rc = SCE_FONT_ERROR_FATAL;
    if (selection && selection->destroy_fn) rc = selection->destroy_fn(renderer);
    renderer->selection = nullptr;
    const auto freeFn = renderer->free_fn;
    void* allocCtx = renderer->alloc_ctx;
    if (renderer->workspace) freeFn(allocCtx, renderer->workspace);
    freeFn(allocCtx, renderer);
    CopyOutGuest(pRenderer, FontRenderer{});
    return rc;
}

int APS5_VABI sceFontRendererGetOutlineBufferSize(FontRenderer fontRenderer, std::uint32_t* size) {
    if (size && !CopyOutGuest(size, std::uint32_t{0})) GuestFault_nid_no_patch(__func__);
    auto* renderer = static_cast<RendererNative*>(fontRenderer);
    if (!renderer) return SCE_FONT_ERROR_INVALID_RENDERER;
    std::uint16_t magic = 0;
    if (!CopyInGuest(magic, static_cast<const std::uint16_t*>(fontRenderer))) GuestFault_nid_no_patch(__func__);
    if (magic != RENDERER_MAGIC) return SCE_FONT_ERROR_INVALID_RENDERER;
    const auto workspaceSize = static_cast<std::uint32_t>(renderer->workspace_size);
    if (!size) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (!CopyOutGuest(size, workspaceSize)) GuestFault_nid_no_patch(__func__);
    return SCE_FONT_OK;
}

int APS5_VABI sceFontRendererResetOutlineBuffer(FontRenderer fontRenderer) {
    auto* renderer = static_cast<RendererNative*>(fontRenderer);
    if (!renderer) return SCE_FONT_ERROR_INVALID_RENDERER;
    std::uint16_t magic = 0;
    if (!CopyInGuest(magic, static_cast<const std::uint16_t*>(fontRenderer))) GuestFault_nid_no_patch(__func__);
    if (magic != RENDERER_MAGIC) return SCE_FONT_ERROR_INVALID_RENDERER;
    if (renderer->workspace && renderer->workspace_size) std::memset(renderer->workspace, 0, static_cast<std::size_t>(renderer->workspace_size));
    return SCE_FONT_OK;
}

int APS5_VABI sceFontRendererSetOutlineBufferPolicy(FontRenderer fontRenderer, std::uint64_t bufferPolicy, std::uint32_t basalSize, std::uint32_t limitSize) {
    (void)bufferPolicy;
    auto* renderer = static_cast<RendererNative*>(fontRenderer);
    if (!renderer) return SCE_FONT_ERROR_INVALID_RENDERER;
    std::uint16_t magic = 0;
    if (!CopyInGuest(magic, static_cast<const std::uint16_t*>(fontRenderer)) || magic != RENDERER_MAGIC) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (limitSize != 0 && basalSize > limitSize) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (!renderer->alloc_fn || !renderer->free_fn || !renderer->alloc_ctx) return SCE_FONT_ERROR_INVALID_MEMORY;
    auto desiredSize = std::max(static_cast<std::uint64_t>(renderer->workspace_size), static_cast<std::uint64_t>(basalSize));
    if (limitSize != 0) desiredSize = std::min(desiredSize, static_cast<std::uint64_t>(limitSize));
    if (desiredSize == 0) desiredSize = 0x4000;
    if (!renderer->workspace || renderer->workspace_size != desiredSize) {
        void* workspace = renderer->alloc_fn(renderer->alloc_ctx, static_cast<std::uint32_t>(desiredSize));
        if (!workspace) return SCE_FONT_ERROR_ALLOCATION_FAILED;
        if (renderer->workspace) renderer->free_fn(renderer->alloc_ctx, renderer->workspace);
        renderer->workspace = workspace;
        renderer->workspace_size = desiredSize;
    }
    return SCE_FONT_OK;
}

int APS5_VABI sceFontGetPixelResolution(FontLibrary library, std::uint32_t* subPixelCount) {
    auto* lib = static_cast<FontLibNative*>(library);
    std::uint32_t previous = 0;
    if (!lib || !AcquireLibraryLock(lib, previous)) {
        if (subPixelCount && !CopyOutGuest(subPixelCount, std::uint32_t{0})) GuestFault_nid_no_patch(__func__);
        return SCE_FONT_ERROR_INVALID_LIBRARY;
    }
    const auto unlock = [previous](FontLibNative* locked) { ReleaseLibraryLock(locked, previous); };
    const std::unique_ptr<FontLibNative, decltype(unlock)> lock(lib, unlock);
    if (!lib->sys_driver || !lib->sys_driver->pixel_resolution) {
        if (subPixelCount && !CopyOutGuest(subPixelCount, std::uint32_t{0})) GuestFault_nid_no_patch(__func__);
        return SCE_FONT_ERROR_INVALID_LIBRARY;
    }
    if (!subPixelCount) return SCE_FONT_ERROR_INVALID_PARAMETER;
    const std::uint32_t resolution = lib->sys_driver->pixel_resolution();
    if (!CopyOutGuest(subPixelCount, resolution)) GuestFault_nid_no_patch(__func__);
    return SCE_FONT_OK;
}

int APS5_VABI sceFontAttachDeviceCacheBuffer(FontLibrary library, void* buffer, std::uint32_t size) {
    auto* lib = static_cast<FontLibNative*>(library);
    if (!lib || lib->magic != LIBRARY_MAGIC) return SCE_FONT_ERROR_INVALID_LIBRARY;
    std::uint32_t previous = 0;
    if (!AcquireLibraryLock(lib, previous)) return SCE_FONT_ERROR_INVALID_LIBRARY;
    std::uint32_t* current = AcquireDeviceCache(lib);
    std::uint32_t* stored = current;
    int rc;
    if (current) {
        rc = SCE_FONT_ERROR_ALREADY_ATTACHED;
    } else if (size < 0x1020) {
        rc = SCE_FONT_ERROR_INVALID_PARAMETER;
    } else {
        auto* header = static_cast<std::uint32_t*>(buffer);
        std::uint32_t owned = 0;
        if (!header) {
            header = static_cast<std::uint32_t*>(lib->iface->alloc(lib->alloc_ctx, size));
            owned = 1;
        }
        if (!header) {
            rc = SCE_FONT_ERROR_ALLOCATION_FAILED;
        } else {
            const std::uint32_t pageCount = (size - 0x1000) >> 12;
            std::array<std::uint32_t, 6> initial{size, pageCount, 0, pageCount};
            const std::uint64_t pageInfo = 0x0FF800001000ull;
            std::memcpy(initial.data() + 4, &pageInfo, sizeof(pageInfo));
            bool written = true;
            if (owned) std::memcpy(header, initial.data(), sizeof(initial));
            else written = CopyOutGuest(static_cast<std::array<std::uint32_t, 6>*>(buffer), initial);
            if (!written) {
                rc = SCE_FONT_ERROR_INVALID_PARAMETER;
            } else if (size - 0x1000 > 0x0FFF) {
                lib->flags |= owned;
                stored = header;
                rc = SCE_FONT_OK;
            } else {
                if (owned) lib->iface->dealloc(lib->alloc_ctx, header);
                rc = SCE_FONT_ERROR_INVALID_PARAMETER;
            }
        }
    }
    ReleaseDeviceCache(lib, stored);
    ReleaseLibraryLock(lib, previous);
    return rc;
}

int APS5_VABI sceFontClearDeviceCache(FontLibrary library) {
    auto* lib = static_cast<FontLibNative*>(library);
    if (!lib || lib->magic != LIBRARY_MAGIC) return SCE_FONT_ERROR_INVALID_LIBRARY;
    std::uint32_t previous = 0;
    if (!AcquireLibraryLock(lib, previous)) return SCE_FONT_ERROR_INVALID_LIBRARY;
    std::uint32_t* current = AcquireDeviceCache(lib);
    int rc = SCE_FONT_ERROR_NOT_ATTACHED_CACHE_BUFFER;
    if (current) {
        current[3] = current[1];
        current[2] = 0;
        rc = SCE_FONT_OK;
    }
    ReleaseDeviceCache(lib, current);
    ReleaseLibraryLock(lib, previous);
    return rc;
}

int APS5_VABI sceFontDettachDeviceCacheBuffer(FontLibrary library, void** buffer, std::uint32_t* size) {
    auto* lib = static_cast<FontLibNative*>(library);
    std::uint32_t previous = 0;
    if (!lib || lib->magic != LIBRARY_MAGIC || !AcquireLibraryLock(lib, previous)) {
        if (buffer) CopyOutGuest(buffer, static_cast<void*>(nullptr));
        if (size) CopyOutGuest(size, std::uint32_t{0});
        return SCE_FONT_ERROR_INVALID_LIBRARY;
    }
    if ((buffer && !OutputWritable(buffer)) ||
        (size && !OutputWritable(size))) {
        ReleaseLibraryLock(lib, previous);
        return SCE_FONT_ERROR_INVALID_PARAMETER;
    }
    std::uint32_t* current = AcquireDeviceCache(lib);
    if (!current) {
        ReleaseDeviceCache(lib, nullptr);
        if (buffer) CopyOutGuest(buffer, static_cast<void*>(nullptr));
        if (size) CopyOutGuest(size, std::uint32_t{0});
        ReleaseLibraryLock(lib, previous);
        return SCE_FONT_ERROR_NOT_ATTACHED_CACHE_BUFFER;
    }
    if ((lib->flags & 1u) == 0) {
        const std::uint32_t capacity = current[0];
        if ((buffer && !CopyOutGuest(buffer, static_cast<void*>(current))) ||
            (size && !CopyOutGuest(size, capacity))) {
            ReleaseDeviceCache(lib, current);
            ReleaseLibraryLock(lib, previous);
            return SCE_FONT_ERROR_INVALID_PARAMETER;
        }
        std::memset(current + 1, 0, 5 * sizeof(std::uint32_t));
        ReleaseDeviceCache(lib, nullptr);
        ReleaseLibraryLock(lib, previous);
        return SCE_FONT_OK;
    }
    if ((buffer && !CopyOutGuest(buffer, static_cast<void*>(nullptr))) ||
        (size && !CopyOutGuest(size, std::uint32_t{0}))) {
        ReleaseDeviceCache(lib, current);
        ReleaseLibraryLock(lib, previous);
        return SCE_FONT_ERROR_INVALID_PARAMETER;
    }
    int result = SCE_FONT_ERROR_FATAL;
    if (lib->iface && lib->iface->dealloc) {
        lib->iface->dealloc(lib->alloc_ctx, current);
        result = SCE_FONT_OK;
    }
    lib->flags &= ~1u;
    ReleaseDeviceCache(lib, nullptr);
    ReleaseLibraryLock(lib, previous);
    return result;
}

int APS5_VABI sceFontSupportExternalFonts(FontLibrary library, std::uint32_t fontMax, std::uint32_t formats) {
    if (fontMax > (UINT32_MAX >> 6u)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SupportFonts(library, &FontLibNative::external_fonts_ctx, fontMax, (fontMax << 6) | 0x20u, formats);
}

int APS5_VABI sceFontSupportSystemFonts(FontLibrary library) {
    return SupportFonts(library, &FontLibNative::sysfonts_ctx, 0x40, 0x1020, 0x52);
}

int APS5_VABI sceFontSetFontsOpenMode(FontLibrary library, std::uint32_t openMode) {
    if (!library) return SCE_FONT_ERROR_INVALID_LIBRARY;
    std::uint16_t magic = 0;
    if (!CopyInGuest(magic, static_cast<const std::uint16_t*>(library))) GuestFault_nid_no_patch(__func__);
    if (magic != LIBRARY_MAGIC) return SCE_FONT_ERROR_INVALID_LIBRARY;
    if (openMode > 2) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontSupportGlyphs(const FontGlyphSupport* support) {
    if (!support) return SCE_FONT_ERROR_INVALID_PARAMETER;
    std::array<std::uint16_t, 3> tags{};
    const int savedErrno = errno;
    const bool copied = CopyInGuest(tags, reinterpret_cast<const std::array<std::uint16_t, 3>*>(support));
    errno = savedErrno;
    if (!copied || tags[0] != 0x0F1F) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (tags[2] != 0x0F03) return SCE_FONT_ERROR_FATAL;
    for (;;) {
        std::uint32_t current = glyphSupportLock.load(std::memory_order_acquire);
        if (current != 0 || !glyphSupportLock.compare_exchange_weak(current, LOCK_BIT, std::memory_order_acq_rel)) {
            Backoff();
            continue;
        }
        break;
    }
    for (auto& slot : glyphSupportSlots) {
        if (slot == support) return SCE_FONT_OK;
        if (!slot) {
            slot = support;
            ++glyphSupportCount;
            glyphSupportLock.store(0, std::memory_order_release);
            return SCE_FONT_OK;
        }
    }
    glyphSupportLock.store(0, std::memory_order_release);
    return SCE_FONT_OK;
}

}

#pragma GCC visibility pop
