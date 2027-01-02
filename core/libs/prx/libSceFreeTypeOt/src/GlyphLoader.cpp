// Derived from FreeType src/base/ftgloadr.c (FreeType 2.4.12, commit cecf93ef90c660a8b0b45e5adbbfb5ea443fb6b9).
// Copyright 2002-2006, 2010, 2013 by David Turner, Robert Wilhelm, and Werner Lemberg.
// This file is part of the FreeType project, and may only be used, modified, and distributed
// under the terms of the FreeType project license, LICENSE.TXT. By continuing to use, modify,
// or distribute this file you indicate that you have read the license and understand and accept it fully.

#include "prx/libSceFreeTypeOt/include/GlyphLoader.hpp"

#include "prx/libSceFreeTypeOt/include/Memory.hpp"
#include "prx/libc/include/General.hpp"

#include <cerrno>
#include <cstdint>
#include <cstring>
#include <vector>

using namespace FreeType;

namespace {

constexpr std::int32_t ArrayTooLarge = 0x0A;
constexpr std::uint32_t OutlinePointsMax = 0x7FFF;
constexpr std::uint32_t OutlineContoursMax = 0x7FFF;
constexpr std::int64_t SubGlyphsMax = 0x7FFFFFFF / static_cast<std::int64_t>(sizeof(GuestSubGlyphRec));

std::int64_t Count(std::uint16_t value) {
    return static_cast<std::int16_t>(value);
}

std::int64_t PadCeil(std::int64_t value, std::int64_t step) {
    return (value + step - 1) & ~(step - 1);
}

std::int64_t Required(std::int64_t used, std::uint32_t requested) {
    return used + static_cast<std::int64_t>(requested);
}

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() { errno = saved; }
};

GuestGlyphLoaderRec LoadLoader(const GuestGlyphLoaderRec* loader, const char* function) {
    if (!loader) GuestFault_nid_no_patch(function);
    GuestGlyphLoaderRec local{};
    bool copied = false;
    {
        ErrnoGuard errnoGuard{};
        copied = GuestCopyIn_nid_no_patch(&local, loader, sizeof(local));
    }
    if (!copied) GuestFault_nid_no_patch(function);
    return local;
}

void StoreLoader(GuestGlyphLoaderRec* loader, const GuestGlyphLoaderRec& local, const char* function) {
    bool copied = false;
    {
        ErrnoGuard errnoGuard{};
        copied = GuestCopyOut_nid_no_patch(loader, &local, sizeof(local));
    }
    if (!copied) GuestFault_nid_no_patch(function);
}

template <typename T>
void Free(GuestMemoryRec* memory, T*& block) {
    ft_mem_free_nid_postfix(memory, block);
    block = nullptr;
}

template <typename T>
T* Allocate(GuestMemoryRec* memory, std::int64_t count, std::int32_t& error) {
    if (error) return nullptr;
    return static_cast<T*>(ft_mem_alloc_nid_postfix(memory, count * static_cast<std::int64_t>(sizeof(T)), &error));
}

template <typename T>
void Copy(T* target, const T* source, std::int64_t count, const char* function) {
    if (count <= 0) return;
    std::vector<T> buffer(static_cast<std::size_t>(count));
    const std::size_t bytes = buffer.size() * sizeof(T);
    bool copied = false;
    {
        ErrnoGuard errnoGuard{};
        copied = GuestCopyIn_nid_no_patch(buffer.data(), source, bytes) && GuestCopyOut_nid_no_patch(target, buffer.data(), bytes);
    }
    if (!copied) GuestFault_nid_no_patch(function);
}

template <typename T>
void Move(T* target, const T* source, std::int64_t count, const char* function) {
    Copy(target, source, count, function);
}

template <typename T>
T* Offset(T* table, std::int64_t count) {
    return table ? table + count : nullptr;
}

template <typename T>
void Replace(GuestMemoryRec* memory, T*& block, T* replacement) {
    ft_mem_free_nid_postfix(memory, block);
    block = replacement;
}

void AdjustPoints(GuestGlyphLoaderRec* loader) {
    GuestOutline& base = loader->base.outline;
    GuestOutline& current = loader->current.outline;
    current.points = Offset(base.points, Count(base.n_points));
    current.tags = Offset(base.tags, Count(base.n_points));
    current.contours = Offset(base.contours, Count(base.n_contours));
    if (loader->use_extra) {
        loader->current.extra_points = Offset(loader->base.extra_points, Count(base.n_points));
        loader->current.extra_points2 = Offset(loader->base.extra_points2, Count(base.n_points));
    }
}

void AdjustSubglyphs(GuestGlyphLoaderRec* loader) {
    loader->current.subglyphs = Offset(static_cast<GuestSubGlyphRec*>(loader->base.subglyphs), loader->base.num_subglyphs);
}

void RewindLocal(GuestGlyphLoaderRec& loader) {
    loader.base.outline.n_points = 0;
    loader.base.outline.n_contours = 0;
    loader.base.num_subglyphs = 0;
    loader.current = loader.base;
}

void PrepareLocal(GuestGlyphLoaderRec& loader) {
    loader.current.outline.n_points = 0;
    loader.current.outline.n_contours = 0;
    loader.current.num_subglyphs = 0;
    AdjustPoints(&loader);
    AdjustSubglyphs(&loader);
}

void ResetLocal(GuestGlyphLoaderRec& loader) {
    GuestMemoryRec* memory = loader.memory;
    Free(memory, loader.base.outline.points);
    Free(memory, loader.base.outline.tags);
    Free(memory, loader.base.outline.contours);
    Free(memory, loader.base.extra_points);
    ft_mem_free_nid_postfix(memory, loader.base.subglyphs);
    loader.base.subglyphs = nullptr;
    loader.base.extra_points2 = nullptr;
    loader.max_points = 0;
    loader.max_contours = 0;
    loader.max_subglyphs = 0;
    RewindLocal(loader);
}

struct MemGuard {
    GuestMemoryRec* memory;
    void* block;
    ~MemGuard() {
        if (!block) return;
        try {
            ft_mem_free_nid_postfix(memory, block);
        } catch (...) {
        }
    }
};

std::int32_t CheckPointsLocal(GuestGlyphLoaderRec* guestLoader, GuestGlyphLoaderRec& loader, std::uint32_t n_points, std::uint32_t n_contours, const char* function) {
    GuestMemoryRec* memory = loader.memory;
    std::int32_t error = 0;
    GuestOutline& base = loader.base.outline;
    const GuestOutline& current = loader.current.outline;

    const std::int64_t points = Required(Count(base.n_points) + Count(current.n_points), n_points);
    const std::int64_t contours = Required(Count(base.n_contours) + Count(current.n_contours), n_contours);
    const std::int64_t pointsMax = points > loader.max_points ? PadCeil(points, 8) : 0;
    const std::int64_t contoursMax = contours > loader.max_contours ? PadCeil(contours, 4) : 0;
    if (pointsMax > OutlinePointsMax || contoursMax > OutlineContoursMax) return ArrayTooLarge;
    if (!pointsMax && !contoursMax) return 0;

    StoreLoader(guestLoader, loader, function);
    const std::int64_t oldPoints = loader.max_points;
    const bool extraTables = pointsMax && loader.use_extra;
    GuestVector* newPoints = pointsMax ? Allocate<GuestVector>(memory, pointsMax, error) : nullptr;
    MemGuard pointsGuard{memory, newPoints};
    unsigned char* newTags = pointsMax ? Allocate<unsigned char>(memory, pointsMax, error) : nullptr;
    MemGuard tagsGuard{memory, newTags};
    GuestVector* newExtra = extraTables ? Allocate<GuestVector>(memory, 2 * pointsMax, error) : nullptr;
    MemGuard extraGuard{memory, newExtra};
    std::uint16_t* newContours = contoursMax ? Allocate<std::uint16_t>(memory, contoursMax, error) : nullptr;
    MemGuard contoursGuard{memory, newContours};
    if (error) return error;

    if (pointsMax) {
        Copy(newPoints, base.points, oldPoints, function);
        Copy(newTags, base.tags, oldPoints, function);
        if (extraTables) {
            Copy(newExtra, loader.base.extra_points, oldPoints, function);
            Copy(newExtra + pointsMax, loader.base.extra_points2, oldPoints, function);
        }
    }
    if (contoursMax) {
        Copy(newContours, base.contours, loader.max_contours, function);
    }

    GuestVector* oldPointsPtr = nullptr;
    unsigned char* oldTagsPtr = nullptr;
    GuestVector* oldExtraPtr = nullptr;
    std::uint16_t* oldContoursPtr = nullptr;
    if (pointsMax) {
        oldPointsPtr = base.points;
        oldTagsPtr = base.tags;
        base.points = newPoints;
        base.tags = newTags;
        if (extraTables) {
            oldExtraPtr = loader.base.extra_points;
            loader.base.extra_points = newExtra;
            loader.base.extra_points2 = newExtra + pointsMax;
        }
        loader.max_points = static_cast<std::uint32_t>(pointsMax);
    }
    if (contoursMax) {
        oldContoursPtr = base.contours;
        base.contours = newContours;
        loader.max_contours = static_cast<std::uint32_t>(contoursMax);
    }
    AdjustPoints(&loader);
    StoreLoader(guestLoader, loader, function);
    pointsGuard.block = nullptr;
    tagsGuard.block = nullptr;
    extraGuard.block = nullptr;
    contoursGuard.block = nullptr;
    Free(memory, oldPointsPtr);
    Free(memory, oldTagsPtr);
    Free(memory, oldExtraPtr);
    Free(memory, oldContoursPtr);
    return 0;
}

struct LoaderGuard {
    GuestMemoryRec* memory;
    GuestGlyphLoaderRec* loader;
    ~LoaderGuard() {
        if (!loader) return;
        try {
            ft_mem_free_nid_postfix(memory, loader);
        } catch (...) {
        }
    }
};

}

extern "C" {

std::int32_t APS5_VABI FT_GlyphLoader_New_nid_postfix(GuestMemoryRec* memory, GuestGlyphLoaderRec** aloader) {
    if (!aloader) GuestFault_nid_no_patch(__func__);
    std::int32_t error = 0;
    auto* loader = static_cast<GuestGlyphLoaderRec*>(ft_mem_alloc_nid_postfix(memory, sizeof(GuestGlyphLoaderRec), &error));
    if (!error) {
        loader->memory = memory;
        bool copied = false;
        {
            ErrnoGuard errnoGuard{};
            LoaderGuard loaderGuard{memory, loader};
            copied = GuestCopyOut_nid_no_patch(aloader, &loader, sizeof(loader));
            if (copied) loaderGuard.loader = nullptr;
        }
        if (!copied) GuestFault_nid_no_patch(__func__);
    }
    return error;
}

void APS5_VABI FT_GlyphLoader_Rewind_nid_postfix(GuestGlyphLoaderRec* loader) {
    GuestGlyphLoaderRec local = LoadLoader(loader, __func__);
    RewindLocal(local);
    StoreLoader(loader, local, __func__);
}

void APS5_VABI FT_GlyphLoader_Reset_nid_postfix(GuestGlyphLoaderRec* loader) {
    GuestGlyphLoaderRec local = LoadLoader(loader, __func__);
    StoreLoader(loader, local, __func__);
    ResetLocal(local);
    StoreLoader(loader, local, __func__);
}

void APS5_VABI FT_GlyphLoader_Done_nid_postfix(GuestGlyphLoaderRec* loader) {
    if (!loader) return;
    GuestGlyphLoaderRec local = LoadLoader(loader, __func__);
    StoreLoader(loader, local, __func__);
    GuestMemoryRec* memory = local.memory;
    ResetLocal(local);
    StoreLoader(loader, local, __func__);
    ft_mem_free_nid_postfix(memory, loader);
}

std::int32_t APS5_VABI FT_GlyphLoader_CreateExtra_nid_postfix(GuestGlyphLoaderRec* loader) {
    GuestGlyphLoaderRec local = LoadLoader(loader, __func__);
    StoreLoader(loader, local, __func__);
    std::int32_t error = 0;
    GuestVector* extra = Allocate<GuestVector>(local.memory, 2 * static_cast<std::int64_t>(local.max_points), error);
    if (!error) {
        Replace(local.memory, local.base.extra_points, extra);
        local.use_extra = 1;
        local.base.extra_points2 = Offset(local.base.extra_points, local.max_points);
        AdjustPoints(&local);
        StoreLoader(loader, local, __func__);
    }
    return error;
}

std::int32_t APS5_VABI FT_GlyphLoader_CheckPoints_nid_postfix(GuestGlyphLoaderRec* loader, std::uint32_t n_points, std::uint32_t n_contours) {
    GuestGlyphLoaderRec local = LoadLoader(loader, __func__);
    return CheckPointsLocal(loader, local, n_points, n_contours, __func__);
}

std::int32_t APS5_VABI FT_GlyphLoader_CheckSubGlyphs_nid_postfix(GuestGlyphLoaderRec* loader, std::uint32_t n_subs) {
    GuestGlyphLoaderRec local = LoadLoader(loader, __func__);
    std::int32_t error = 0;
    const std::int64_t subs = Required(static_cast<std::int64_t>(local.base.num_subglyphs) + local.current.num_subglyphs, n_subs);
    const std::uint32_t oldMax = local.max_subglyphs;
    if (subs > oldMax) {
        const std::int64_t newMax = PadCeil(subs, 2);
        if (newMax > SubGlyphsMax) return ArrayTooLarge;
        StoreLoader(loader, local, __func__);
        local.base.subglyphs = ft_mem_realloc_nid_postfix(local.memory, sizeof(GuestSubGlyphRec), oldMax, newMax, local.base.subglyphs, &error);
        if (error) return error;
        local.max_subglyphs = static_cast<std::uint32_t>(newMax);
        AdjustSubglyphs(&local);
        StoreLoader(loader, local, __func__);
    }
    return error;
}

void APS5_VABI FT_GlyphLoader_Prepare_nid_postfix(GuestGlyphLoaderRec* loader) {
    GuestGlyphLoaderRec local = LoadLoader(loader, __func__);
    PrepareLocal(local);
    StoreLoader(loader, local, __func__);
}

void APS5_VABI FT_GlyphLoader_Add_nid_postfix(GuestGlyphLoaderRec* loader) {
    if (!loader) return;
    GuestGlyphLoaderRec local = LoadLoader(loader, __func__);
    StoreLoader(loader, local, __func__);
    GuestGlyphLoadRec& base = local.base;
    GuestGlyphLoadRec& current = local.current;
    const auto currentContours = static_cast<std::uint32_t>(Count(current.outline.n_contours));
    const auto basePoints = static_cast<std::uint32_t>(Count(base.outline.n_points));
    base.outline.n_points = static_cast<std::uint16_t>(base.outline.n_points + current.outline.n_points);
    base.outline.n_contours = static_cast<std::uint16_t>(base.outline.n_contours + current.outline.n_contours);
    base.num_subglyphs += current.num_subglyphs;
    if (currentContours > 0) {
        std::vector<std::uint16_t> contours(currentContours);
        const std::size_t bytes = contours.size() * sizeof(std::uint16_t);
        bool readOk = false;
        {
            ErrnoGuard errnoGuard{};
            readOk = GuestCopyIn_nid_no_patch(contours.data(), current.outline.contours, bytes);
        }
        if (!readOk) GuestFault_nid_no_patch(__func__);
        for (std::uint32_t n = 0; n < currentContours; ++n) {
            contours[n] = static_cast<std::uint16_t>(contours[n] + basePoints);
        }
        bool writeOk = false;
        {
            ErrnoGuard errnoGuard{};
            writeOk = GuestCopyOut_nid_no_patch(current.outline.contours, contours.data(), bytes);
        }
        if (!writeOk) GuestFault_nid_no_patch(__func__);
    }
    PrepareLocal(local);
    StoreLoader(loader, local, __func__);
}

std::int32_t APS5_VABI FT_GlyphLoader_CopyPoints_nid_postfix(GuestGlyphLoaderRec* target, GuestGlyphLoaderRec* source) {
    GuestGlyphLoaderRec localTarget = LoadLoader(target, __func__);
    if (target == source) {
        if (Count(localTarget.base.outline.n_points) >= 0 && Count(localTarget.base.outline.n_contours) >= 0) {
            AdjustPoints(&localTarget);
            StoreLoader(target, localTarget, __func__);
            return 0;
        }
    }
    const GuestGlyphLoaderRec localSource = target == source ? localTarget : LoadLoader(source, __func__);
    const auto numPoints = static_cast<std::uint32_t>(Count(localSource.base.outline.n_points));
    const auto numContours = static_cast<std::uint32_t>(Count(localSource.base.outline.n_contours));
    const std::int32_t error = CheckPointsLocal(target, localTarget, numPoints, numContours, __func__);
    if (!error) {
        StoreLoader(target, localTarget, __func__);
        GuestOutline& out = localTarget.base.outline;
        const GuestOutline& in = localSource.base.outline;
        Move(out.points, in.points, numPoints, __func__);
        Move(out.tags, in.tags, numPoints, __func__);
        Move(out.contours, in.contours, numContours, __func__);
        if (localTarget.use_extra && localSource.use_extra) {
            Move(localTarget.base.extra_points, localSource.base.extra_points, numPoints, __func__);
            Move(localTarget.base.extra_points2, localSource.base.extra_points2, numPoints, __func__);
        }
        out.n_points = static_cast<std::uint16_t>(numPoints);
        out.n_contours = static_cast<std::uint16_t>(numContours);
        AdjustPoints(&localTarget);
        StoreLoader(target, localTarget, __func__);
    }
    return error;
}

}
