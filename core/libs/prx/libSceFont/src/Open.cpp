#include "prx/libSceFont/include/Api.hpp"
// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <cerrno>
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "prx/libSceFont/include/FontInternal.hpp"
#include "prx/libc/include/AppArchive.hpp"
#include "prx/libc/include/FilesystemError.hpp"
#include "prx/libc/include/WindowsVerbatimPath.hpp"

namespace {

using namespace Font;

constexpr std::uint16_t HANDLE_OWNED = 0x10;

struct OpenRequest {
    FontLibNative* library;
    void* context;
    std::uint32_t modeLow;
    std::uint32_t driverMode;
    const void* source;
    std::uint32_t sourceSize;
    bool matchAddress;
    std::uint32_t subFontIndex;
    std::int32_t uniqueId;
};

bool RetainFontObject(FontObj* node) {
    std::uint32_t refcount = 0;
    if (!CopyInGuest(refcount, &node->refcount) || refcount == std::numeric_limits<std::uint32_t>::max()) return false;
    return CopyOutGuest(&node->refcount, refcount + 1);
}

FontHandle PrepareHandle(FontLibNative* library, FontHandle existing) {
    if (existing) {
        GetNativeFont(existing)->flags = 0;
        RemoveState(existing);
        return existing;
    }
    auto handle = static_cast<FontHandle>(library->iface->alloc(library->alloc_ctx, sizeof(FontHandleOpaque)));
    if (!handle) return nullptr;
    std::memset(handle, 0, sizeof(FontHandleOpaque));
    GetNativeFont(handle)->flags = HANDLE_OWNED;
    return handle;
}

void DiscardHandle(FontLibNative* library, FontHandle handle) {
    auto* font = GetNativeFont(handle);
    font->magic = 0;
    font->open_info = {};
    font->library = library;
    const std::uint16_t previousFlags = font->flags;
    font->flags = 0;
    RemoveState(handle);
    if ((previousFlags & HANDLE_OWNED) != 0) library->iface->dealloc(library->alloc_ctx, handle);
}

void InitializeOpenedHandle(FontHandleNative* font, FontLibNative* library, FontObj* obj, std::uint32_t modeLow, std::uint32_t packedId, std::uint32_t entryIndex, std::uint32_t subFontIndex) {
    const SysDriver* driver = library->sys_driver;
    font->magic = HANDLE_MAGIC;
    font->flags = static_cast<std::uint16_t>(font->flags | modeLow);
    font->open_info = {};
    font->open_info.unique_id_packed = packedId;
    font->open_info.ctx_entry_index = entryIndex;
    font->open_info.sub_font_index = subFontIndex;
    font->library = library;
    font->renderer = nullptr;
    std::memset(font->reserved_0x38, 0, sizeof(font->reserved_0x38));
    std::memset(&font->cached_style, 0, sizeof(font->cached_style));
    std::memset(font->reserved_0xcc, 0, sizeof(font->reserved_0xcc));
    std::memset(font->reserved_0xe8, 0, sizeof(font->reserved_0xe8));
    font->prevFont = nullptr;
    font->nextFont = nullptr;
    std::uint16_t metric[2] = {};
    driver->metric(obj, 0x0E00, metric);
    font->metricA = metric[0];
    driver->metric(obj, 0xEA00, metric);
    font->metricB = metric[0];
    float scale = 0.0f;
    std::uint32_t resolution = 0;
    driver->scale(obj, &resolution, &scale);
    font->style = {};
    font->style.dpi_x = 0x48;
    font->style.dpi_y = 0x48;
    font->style.scale_w = scale;
    font->style.scale_h = scale;
}

void SetOpenFlags(FontLibNative* library, std::uint32_t modeLow) {
    const std::uint32_t flags = library->flags;
    const std::uint32_t firstBit = modeLow == 2 ? 0x100000u : 0x200000u;
    const std::uint32_t secondBit = modeLow == 2 ? 0x10000u : 0x20000u;
    if ((flags & firstBit) != 0) library->sysfont_flags |= 1;
    if ((flags & secondBit) != 0) library->sysfont_flags |= 2;
}

std::uint32_t ClaimEntry(FontCtxHeader* header, const OpenRequest& request) {
    AcquireWordLock(header->lock_word);
    auto* entries = static_cast<FontCtxEntry*>(header->base);
    std::uint32_t entryIndex = 0xFFFFFFFFu;
    if (header->max_entries != 0 && entries) {
        const auto uniqueId = static_cast<std::uint32_t>(request.uniqueId);
        const auto address = request.matchAddress ? reinterpret_cast<std::uint64_t>(request.source) : 0;
        std::uint32_t firstFree = 0xFFFFFFFFu;
        for (std::uint32_t i = 0; i < header->max_entries; ++i) {
            const auto& entry = entries[i];
            if (entry.active != 0 && (entry.unique_id == uniqueId || (request.matchAddress && entry.font_address == address))) {
                entryIndex = i;
                break;
            }
            if (firstFree == 0xFFFFFFFFu && entry.active == 0) firstFree = i;
        }
        if (entryIndex == 0xFFFFFFFFu && firstFree != 0xFFFFFFFFu) {
            entryIndex = firstFree;
            auto& entry = entries[entryIndex];
            entry = {};
            entry.active = 1;
            entry.font_address = address;
            entry.unique_id = uniqueId != 0xFFFFFFFFu ? uniqueId : (entryIndex ^ 0x80000000u);
        }
    }
    std::atomic_ref<std::uint32_t>(header->lock_word).store(0, std::memory_order_release);
    return entryIndex;
}

int OpenFontInContext(const OpenRequest& request, std::uint32_t libraryLock, FontHandle* pFontHandle) {
    FontLibNative* library = request.library;
    FontHandle handle = PrepareHandle(library, *pFontHandle);
    if (!handle) {
        ReleaseLibraryLock(library, libraryLock);
        *pFontHandle = nullptr;
        return SCE_FONT_ERROR_ALLOCATION_FAILED;
    }
    const auto fail = [&](int rc) {
        DiscardHandle(library, handle);
        ReleaseLibraryLock(library, libraryLock);
        *pFontHandle = nullptr;
        return rc;
    };
    auto* header = static_cast<FontCtxHeader*>(request.context);
    const std::uint32_t entryIndex = ClaimEntry(header, request);
    if (entryIndex == 0xFFFFFFFFu) return fail(SCE_FONT_ERROR_FONT_OPEN_MAX);
    const std::uint32_t packedId = request.uniqueId == -1 ? entryIndex + 0x40000000u : (static_cast<std::uint32_t>(request.uniqueId) | 0x80000000u);
    FontObj* fontObj = nullptr;
    std::uint32_t lockWord = 0;
    auto* entry = AcquireFontCtxEntry(header, entryIndex, request.modeLow, &fontObj, &lockWord);
    if (!entry) return fail(SCE_FONT_ERROR_FONT_OPEN_MAX);
    const SysDriver* driver = library->sys_driver;
    if (!driver->open || !driver->metric || !driver->scale) {
        ReleaseFontCtxEntryLock(entry, request.modeLow, lockWord);
        return fail(SCE_FONT_ERROR_INVALID_LIBRARY);
    }
    int rc = SCE_FONT_OK;
    bool needOpen = (lockWord & OPEN_BIT) == 0;
    if (!needOpen) {
        rc = SCE_FONT_ERROR_FONT_OPEN_MAX;
        if ((lockWord & COUNT_MASK) != COUNT_MASK) {
            if (FontObj* node = FindSubFont(fontObj, request.subFontIndex)) {
                if (RetainFontObject(node)) {
                    fontObj = node;
                    rc = SCE_FONT_OK;
                } else {
                    rc = SCE_FONT_ERROR_FATAL;
                }
            } else {
                needOpen = true;
            }
        }
    }
    if (needOpen) {
        SetOpenFlags(library, request.modeLow);
        if (request.context == library->sysfonts_ctx) library->sysfont_flags |= SYSFONT_FLAG_SYSTEM_SET;
        rc = driver->open(library, request.driverMode, request.source, request.sourceSize, request.subFontIndex, packedId, &fontObj);
        library->sysfont_flags = 0;
        if (rc == SCE_FONT_OK) {
            *EntryObjectSlot(entry, request.modeLow) = fontObj;
            lockWord |= OPEN_BIT;
        }
    }
    if (rc == SCE_FONT_OK) {
        InitializeOpenedHandle(GetNativeFont(handle), library, fontObj, request.modeLow, packedId, entryIndex, request.subFontIndex);
        ++lockWord;
        *pFontHandle = handle;
    }
    ReleaseFontCtxEntryLock(entry, request.modeLow, lockWord);
    if (rc != SCE_FONT_OK) return fail(rc);
    if ((GetNativeFont(handle)->flags & HANDLE_OWNED) != 0) LinkFontToLibrary(library, handle);
    ReleaseLibraryLock(library, libraryLock);
    return SCE_FONT_OK;
}

int BeginOpen(FontLibrary library, FontHandle* pFontHandle, std::uint32_t& libraryLock) {
    auto* lib = static_cast<FontLibNative*>(library);
    if (!lib || lib->magic != LIBRARY_MAGIC || !AcquireLibraryLock(lib, libraryLock)) {
        if (pFontHandle) *pFontHandle = nullptr;
        return SCE_FONT_ERROR_INVALID_LIBRARY;
    }
    int rc = SCE_FONT_OK;
    if (!lib->fontset_registry || !lib->sys_driver || !lib->iface || !lib->iface->alloc || !lib->iface->dealloc) {
        rc = SCE_FONT_ERROR_INVALID_LIBRARY;
    } else if (!lib->external_fonts_ctx) {
        rc = SCE_FONT_ERROR_NO_SUPPORT_FUNCTION;
    }
    if (rc != SCE_FONT_OK) {
        ReleaseLibraryLock(lib, libraryLock);
        if (pFontHandle) *pFontHandle = nullptr;
    }
    return rc;
}

std::shared_ptr<const std::vector<unsigned char>> ReadFileBytes(const std::filesystem::path& path) {
    std::error_code error;
    const auto nativePath = NativeVerbatimPath_nid_no_patch(path, error);
    if (error) return nullptr;
    std::ifstream file(nativePath, std::ios::binary);
    if (!file) return nullptr;
    std::vector<unsigned char> bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    if (file.bad()) return nullptr;
    return std::make_shared<const std::vector<unsigned char>>(std::move(bytes));
}

std::shared_ptr<const std::vector<unsigned char>> SystemFontBytes(const std::filesystem::path& path) {
    static std::mutex mutex;
    static std::map<std::filesystem::path, std::weak_ptr<const std::vector<unsigned char>>> loaded;
    std::lock_guard lock(mutex);
    auto& slot = loaded[path];
    if (auto bytes = slot.lock()) return bytes;
    auto bytes = ReadFileBytes(path);
    slot = bytes;
    return bytes;
}

void WarnMissingSystemFont(std::uint32_t fontSetType) {
    static std::once_flag warned;
    std::call_once(warned, [&] {
        std::fprintf(stderr, "[libSceFont] no file for system font set 0x%08X in %s. Titles that lay out text in system fonts can fail far from here without them: put the console's fonts or the Noto substitutes from docs/user/USAGE.md there, or set ANYPS5_SYSTEM_FONTS to their directory.\n", fontSetType, SystemFontDirectory().string().c_str());
        LibcSetCrashHint_nid_no_patch("system fonts are missing (see the libSceFont warning above): a title that lays out text in them can fail far from the cause; put the console's fonts or the Noto substitutes from docs/user/USAGE.md in the font directory, or set ANYPS5_SYSTEM_FONTS");
    });
}

void CopyStyleToCache(FontHandleNative* font) {
    std::memcpy(&font->cached_style.state, &font->style, sizeof(StyleStateBlock));
    font->cached_style.cache_flags_and_direction &= 0xFFFF0000u;
}

template <typename TCall>
int CallOpenFontObject(FontHandle fontHandle, TCall call) {
    const auto* font = GetNativeFont(fontHandle);
    if (!font || font->magic != HANDLE_MAGIC) return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    auto* library = static_cast<FontLibNative*>(font->library);
    if (!library || library->magic != LIBRARY_MAGIC) return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    if (!library->sys_driver) return SCE_FONT_ERROR_FATAL;
    const std::uint32_t modeLow = font->flags & 0x0Fu;
    FontObj* head = nullptr;
    std::uint32_t lockWord = 0;
    auto* entry = AcquireFontCtxEntry(FontContext(library, font), font->open_info.ctx_entry_index, modeLow, &head, &lockWord);
    if (!entry) return SCE_FONT_ERROR_FATAL;
    FontObj* obj = FindSubFont(head, font->open_info.sub_font_index);
    const int rc = (lockWord & OPEN_BIT) != 0 && (lockWord & COUNT_MASK) != 0 && obj ? call(*library->sys_driver, obj) : SCE_FONT_ERROR_FATAL;
    ReleaseFontCtxEntryLock(entry, modeLow, lockWord);
    return rc;
}

template <typename TOpen>
int WithGuestHandle(FontHandle* guestHandle, TOpen open, bool closeOnCopyOutFailure = true) {
    if (!guestHandle) return open(nullptr);
    FontHandle handle = nullptr;
    if (!CopyInGuest(handle, guestHandle) || !OutputWritable(guestHandle)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    const int rc = open(&handle);
    if (CopyOutGuest(guestHandle, handle)) return rc;
    if (closeOnCopyOutFailure && rc == SCE_FONT_OK && handle) sceFontCloseFont(handle);
    return SCE_FONT_ERROR_INVALID_PARAMETER;
}

bool ReadOpenDetail(const FontOpenDetail* openDetail, std::uint32_t& subFontIndex, std::int32_t& uniqueId) {
    subFontIndex = 0;
    uniqueId = -1;
    if (!openDetail) return true;
    FontOpenDetail detail{};
    if (!CopyInGuest(detail, openDetail)) return false;
    subFontIndex = detail.subfont_index;
    uniqueId = detail.unique_id;
    return true;
}

}

#pragma GCC visibility push(default)

extern "C" {

static int OpenFontMemoryLocal(FontLibrary library, const void* fontAddress, std::uint32_t fontSize, const FontOpenDetail* openDetail, FontHandle* pFontHandle) {
    std::uint32_t libraryLock = 0;
    const int beginRc = BeginOpen(library, pFontHandle, libraryLock);
    if (beginRc != SCE_FONT_OK) return beginRc;
    auto* lib = static_cast<FontLibNative*>(library);
    std::uint32_t subFontIndex = 0;
    std::int32_t uniqueId = -1;
    if (!ReadOpenDetail(openDetail, subFontIndex, uniqueId) || !fontAddress || fontSize == 0 || uniqueId < -1 || !pFontHandle) {
        ReleaseLibraryLock(lib, libraryLock);
        if (pFontHandle) *pFontHandle = nullptr;
        return SCE_FONT_ERROR_INVALID_PARAMETER;
    }
    const OpenRequest request{lib, lib->external_fonts_ctx, 1, 1, fontAddress, fontSize, true, subFontIndex, uniqueId};
    const int rc = OpenFontInContext(request, libraryLock, pFontHandle);
    if (rc != SCE_FONT_OK) return rc;
    const auto* bytes = static_cast<const unsigned char*>(fontAddress);
    LoadStateFace(ResetState(*pFontHandle), std::make_shared<const std::vector<unsigned char>>(bytes, bytes + fontSize), subFontIndex);
    return SCE_FONT_OK;
}

static int OpenFontFileLocal(FontLibrary library, const char* path, std::uint32_t openMode, const FontOpenDetail* openDetail, FontHandle* pFontHandle) {
    if (!library) {
        if (pFontHandle) *pFontHandle = nullptr;
        return SCE_FONT_ERROR_INVALID_LIBRARY;
    }
    if (!pFontHandle) return SCE_FONT_ERROR_INVALID_PARAMETER;
    const auto fail = [&](int error) {
        *pFontHandle = nullptr;
        return error;
    };
    std::filesystem::path hostPath;
    if (path && ResolvePathError_nid_no_patch(path, hostPath, false, true) != 0) return fail(SCE_FONT_ERROR_FS_OPEN_FAILED);
    std::shared_ptr<std::vector<unsigned char>> archived;
    if (path && AppArchiveOnly_nid_no_patch(hostPath)) {
        AppArchiveNode node{};
        if (!AppArchiveLookup_nid_no_patch(hostPath, &node) || node.Directory || !node.Size ||
            node.Size > std::numeric_limits<std::uint32_t>::max()) return fail(SCE_FONT_ERROR_FS_OPEN_FAILED);
        try {
            archived = std::make_shared<std::vector<unsigned char>>(static_cast<std::size_t>(node.Size));
        } catch (const std::bad_alloc&) {
            return fail(SCE_FONT_ERROR_ALLOCATION_FAILED);
        }
        if (AppArchiveRead_nid_no_patch(node.Handle, 0, archived->data(), node.Size) != node.Size) return fail(SCE_FONT_ERROR_FS_OPEN_FAILED);
    }
    const std::string hostPathString = archived ? std::string{} : hostPath.string();
    std::uint32_t libraryLock = 0;
    const int beginRc = BeginOpen(library, pFontHandle, libraryLock);
    if (beginRc != SCE_FONT_OK) return beginRc;
    auto* lib = static_cast<FontLibNative*>(library);
    std::uint32_t subFontIndex = 0;
    std::int32_t uniqueId = -1;
    const std::uint32_t modeLow = openMode & 0x0Fu;
    if (!ReadOpenDetail(openDetail, subFontIndex, uniqueId) || !path || uniqueId < -1 || modeLow < 1 || modeLow > 3 || hostPath.empty()) {
        ReleaseLibraryLock(lib, libraryLock);
        *pFontHandle = nullptr;
        return SCE_FONT_ERROR_INVALID_PARAMETER;
    }
    OpenRequest request{lib, lib->external_fonts_ctx, modeLow, modeLow + 4, hostPathString.c_str(), 0, false, subFontIndex, uniqueId};
    if (archived) {
        request.driverMode = 1;
        request.source = archived->data();
        request.sourceSize = static_cast<std::uint32_t>(archived->size());
    }
    const int rc = OpenFontInContext(request, libraryLock, pFontHandle);
    if (rc != SCE_FONT_OK) return rc;
    FontState& state = ResetState(*pFontHandle);
    if (archived) LoadStateFace(state, std::move(archived), subFontIndex);
    else if (auto bytes = ReadFileBytes(hostPath)) LoadStateFace(state, std::move(bytes), subFontIndex);
    return SCE_FONT_OK;
}

static int OpenFontInstanceLocal(FontHandle fontHandle, FontHandle setupFont, FontHandle* pFontHandle) {
    if (!fontHandle) {
        if (pFontHandle) *pFontHandle = nullptr;
        return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    }
    if (!setupFont && !pFontHandle) return SCE_FONT_ERROR_INVALID_PARAMETER;
    auto* source = GetNativeFont(fontHandle);
    std::uint32_t sourceLock = 0;
    if (source->magic != HANDLE_MAGIC || !AcquireFontLock(source, sourceLock)) {
        if (pFontHandle) *pFontHandle = nullptr;
        return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    }
    const auto fail = [&](int rc) {
        ReleaseFontLock(source, sourceLock);
        if (pFontHandle) *pFontHandle = nullptr;
        return rc;
    };
    auto* library = static_cast<FontLibNative*>(source->library);
    if (!library || library->magic != LIBRARY_MAGIC) return fail(SCE_FONT_ERROR_INVALID_FONT_HANDLE);
    const std::uint32_t modeLow = source->flags & 0x0Fu;
    const std::uint32_t subFontIndex = source->open_info.sub_font_index;
    const std::uint32_t entryIndex = source->open_info.ctx_entry_index;
    auto* header = static_cast<FontCtxHeader*>(FontContext(library, source));
    if (!header) return fail(SCE_FONT_ERROR_INVALID_FONT_HANDLE);
    FontHandle target = setupFont;
    bool owned = false;
    if (!target) {
        if (!library->iface || !library->iface->alloc || !library->iface->dealloc) return fail(SCE_FONT_ERROR_INVALID_FONT_HANDLE);
        target = static_cast<FontHandle>(library->iface->alloc(library->alloc_ctx, sizeof(FontHandleOpaque)));
        if (!target) return fail(SCE_FONT_ERROR_ALLOCATION_FAILED);
        owned = true;
    }
    auto* entries = static_cast<FontCtxEntry*>(header->base);
    if (!entries || header->max_entries < 1) {
        if (owned) library->iface->dealloc(library->alloc_ctx, target);
        return fail(SCE_FONT_ERROR_INVALID_PARAMETER);
    }
    int rc = SCE_FONT_OK;
    if (static_cast<std::int32_t>(entryIndex) >= 0) {
        if (entryIndex >= header->max_entries || modeLow < 1 || modeLow > 3) {
            rc = SCE_FONT_ERROR_INVALID_PARAMETER;
        } else {
            FontCtxEntry* entry = entries + entryIndex;
            std::uint32_t* lockWord = EntryLockWord(entry, modeLow);
            const std::uint32_t previous = AcquireWordLock(*lockWord);
            FontObj* node = FindSubFont(static_cast<FontObj*>(*EntryObjectSlot(entry, modeLow)), subFontIndex);
            std::uint32_t updated = previous;
            if ((previous & OPEN_BIT) == 0) {
                rc = SCE_FONT_ERROR_INVALID_FONT_HANDLE;
            } else if ((previous & COUNT_MASK) == COUNT_MASK && target != fontHandle) {
                rc = SCE_FONT_ERROR_FONT_OPEN_MAX;
            } else if (!node) {
                rc = SCE_FONT_ERROR_FATAL;
            } else if (target != fontHandle) {
                if (RetainFontObject(node)) {
                    ++updated;
                } else {
                    rc = SCE_FONT_ERROR_FATAL;
                }
            }
            std::atomic_ref<std::uint32_t>(*lockWord).store(updated & ~LOCK_BIT, std::memory_order_release);
        }
    }
    if (rc != SCE_FONT_OK) {
        if (owned) library->iface->dealloc(library->alloc_ctx, target);
        return fail(rc);
    }
    if (target != fontHandle) {
        static_assert(sizeof(FontHandleNative) == sizeof(FontHandleOpaque));
        std::memcpy(target, fontHandle, offsetof(FontHandleNative, prevFont));
        auto* font = GetNativeFont(target);
        font->lock_word = 0;
        font->cached_style.cache_lock_word = 0;
        font->prevFont = nullptr;
        font->nextFont = nullptr;
        font->flags = static_cast<std::uint16_t>((font->flags & 0xFF0Fu) | (owned ? HANDLE_OWNED : 0u));
        if (owned) LinkFontToLibrary(library, target);
        FontState& targetState = ResetState(target);
        if (FontState* sourceState = TryGetState(fontHandle)) {
            if (sourceState->faceData && !sourceState->faceData->empty()) LoadStateFace(targetState, sourceState->faceData, subFontIndex);
            for (const FallbackFace& fallback : sourceState->fallbacks) AddStateFallbackFace(targetState, fallback.data, fallback.subFontIndex);
        }
    }
    ReleaseFontLock(source, sourceLock);
    if (pFontHandle) *pFontHandle = target;
    return SCE_FONT_OK;
}

static int OpenFontSetLocal(FontLibrary library, std::uint32_t fontSetType, std::uint32_t openMode, const FontOpenDetail* openDetail, FontHandle* pFontHandle) {
    (void)openDetail;
    auto* lib = static_cast<FontLibNative*>(library);
    if (!lib || lib->magic != LIBRARY_MAGIC) {
        if (pFontHandle) *pFontHandle = nullptr;
        return SCE_FONT_ERROR_INVALID_LIBRARY;
    }
    if (!pFontHandle) return SCE_FONT_ERROR_INVALID_PARAMETER;
    const std::optional<SystemFontFile> file = FindSystemFontFile(fontSetType);
    APS5_LOG_OUT("fontSetType=0x%08X file=%s", fontSetType, file ? file->path.string().c_str() : "(none)");
    if (!file && IsSystemFontSet(fontSetType)) WarnMissingSystemFont(fontSetType);
    std::uint32_t libraryLock = 0;
    if (!AcquireLibraryLock(lib, libraryLock)) {
        *pFontHandle = nullptr;
        return SCE_FONT_ERROR_INVALID_LIBRARY;
    }
    int rc;
    if (openMode != 1 && openMode != 2 && openMode != 3) {
        rc = SCE_FONT_ERROR_INVALID_PARAMETER;
    } else if (!lib->fontset_registry || !lib->sys_driver) {
        rc = SCE_FONT_ERROR_INVALID_LIBRARY;
    } else if (!lib->iface || !lib->iface->alloc || !lib->iface->dealloc) {
        rc = SCE_FONT_ERROR_INVALID_MEMORY;
    } else if (!lib->sysfonts_ctx) {
        rc = SCE_FONT_ERROR_NO_SUPPORT_FUNCTION;
    } else if (!IsSystemFontSet(fontSetType)) {
        rc = SCE_FONT_ERROR_NO_SUPPORT_FONTSET;
    } else if (!file) {
        rc = SCE_FONT_ERROR_FONT_OPEN_FAILED;
    } else {
        const std::string hostPathString = file->path.string();
        const OpenRequest request{lib, lib->sysfonts_ctx, openMode, openMode + 4, hostPathString.c_str(), 0, false, file->subFontIndex, static_cast<std::int32_t>(fontSetType)};
        const int openRc = OpenFontInContext(request, libraryLock, pFontHandle);
        if (openRc == SCE_FONT_ERROR_FS_OPEN_FAILED || openRc == SCE_FONT_ERROR_NO_SUPPORT_FORMAT) return SCE_FONT_ERROR_FONT_OPEN_FAILED;
        if (openRc != SCE_FONT_OK) return openRc;
        GetNativeFont(*pFontHandle)->open_info.fontset_flags = fontSetType;
        const std::vector<SystemFontFile> fallbackFiles = FindSystemFontFallbackFiles(fontSetType);
        for (const SystemFontFile& fallback : fallbackFiles) APS5_LOG_OUT("fontSetType=0x%08X fallback=%s", fontSetType, fallback.path.string().c_str());
        FontState& state = ResetState(*pFontHandle);
        if (auto bytes = SystemFontBytes(file->path)) LoadStateFace(state, std::move(bytes), file->subFontIndex);
        for (const SystemFontFile& fallback : fallbackFiles) {
            if (auto bytes = SystemFontBytes(fallback.path)) AddStateFallbackFace(state, std::move(bytes), fallback.subFontIndex);
        }
        return SCE_FONT_OK;
    }
    ReleaseLibraryLock(lib, libraryLock);
    *pFontHandle = nullptr;
    return rc;
}

int APS5_VABI sceFontOpenFontMemory(FontLibrary library, const void* fontAddress, std::uint32_t fontSize, const FontOpenDetail* openDetail, FontHandle* pFontHandle) {
    return WithGuestHandle(pFontHandle, [&](FontHandle* handle) { return OpenFontMemoryLocal(library, fontAddress, fontSize, openDetail, handle); });
}

int APS5_VABI sceFontOpenFontFile(FontLibrary library, const char* path, std::uint32_t openMode, const FontOpenDetail* openDetail, FontHandle* pFontHandle) {
    return WithGuestHandle(pFontHandle, [&](FontHandle* handle) { return OpenFontFileLocal(library, path, openMode, openDetail, handle); });
}

int APS5_VABI sceFontOpenFontInstance(FontHandle fontHandle, FontHandle setupFont, FontHandle* pFontHandle) {
    return WithGuestHandle(pFontHandle, [&](FontHandle* handle) { return OpenFontInstanceLocal(fontHandle, setupFont, handle); }, !setupFont || setupFont != fontHandle);
}

int APS5_VABI sceFontOpenFontSet(FontLibrary library, std::uint32_t fontSetType, std::uint32_t openMode, const FontOpenDetail* openDetail, FontHandle* pFontHandle) {
    return WithGuestHandle(pFontHandle, [&](FontHandle* handle) { return OpenFontSetLocal(library, fontSetType, openMode, openDetail, handle); });
}

int APS5_VABI sceFontCloseFont(FontHandle fontHandle) {
    auto* font = GetNativeFont(fontHandle);
    std::uint32_t fontLock = 0;
    if (!font || font->magic != HANDLE_MAGIC || !AcquireFontLock(font, fontLock)) return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    auto* library = static_cast<FontLibNative*>(font->library);
    std::uint32_t libraryLock = 0;
    if (!library || library->magic != LIBRARY_MAGIC || !AcquireLibraryLock(library, libraryLock)) {
        ReleaseFontLock(font, fontLock);
        return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    }
    const int closeRc = ReleaseFontObjectsForHandle(font);
    if (closeRc != SCE_FONT_OK) {
        ReleaseLibraryLock(library, libraryLock);
        ReleaseFontLock(font, fontLock);
        return closeRc;
    }
    const std::uint16_t flags = font->flags;
    if ((flags & HANDLE_OWNED) != 0) UnlinkFontFromLibrary(library, fontHandle);
    RemoveState(fontHandle);
    font->magic = 0;
    font->open_info = {};
    font->renderer = nullptr;
    font->flags = 0;
    font->lock_word = 0;
    if ((flags & HANDLE_OWNED) != 0) library->iface->dealloc(library->alloc_ctx, fontHandle);
    ReleaseLibraryLock(library, libraryLock);
    return SCE_FONT_OK;
}

int APS5_VABI sceFontGetLibrary(FontHandle fontHandle, FontLibrary* pLibrary) {
    const auto* font = GetNativeFont(fontHandle);
    if (!font || font->magic != HANDLE_MAGIC) {
        if (pLibrary && !CopyOutGuest(pLibrary, FontLibrary{})) GuestFault_nid_no_patch(__func__);
        return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    }
    if (!pLibrary) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (!CopyOutGuest(pLibrary, font->library)) GuestFault_nid_no_patch(__func__);
    return SCE_FONT_OK;
}

int APS5_VABI sceFontGetFontGlyphsCount(FontHandle fontHandle, std::uint32_t* glyphsCount) {
    const auto* font = GetNativeFont(fontHandle);
    if (!font || font->magic != HANDLE_MAGIC) {
        if (glyphsCount && !CopyOutGuest(glyphsCount, std::uint32_t{0})) GuestFault_nid_no_patch(__func__);
        return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    }
    if (!glyphsCount) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (!CopyOutGuest(glyphsCount, std::uint32_t{0})) GuestFault_nid_no_patch(__func__);
    std::uint32_t count = 0;
    const int rc = CallOpenFontObject(fontHandle, [&](const SysDriver& driver, FontObj* obj) {
        if (!driver.glyphs_count) return SCE_FONT_ERROR_FATAL;
        return driver.glyphs_count(obj, &count);
    });
    if (rc != SCE_FONT_OK) count = 0;
    if (!CopyOutGuest(glyphsCount, count)) GuestFault_nid_no_patch(__func__);
    return rc;
}

int APS5_VABI sceFontGetCharGlyphCode(FontHandle fontHandle, std::uint32_t code, std::uint32_t* glyphCode) {
    if (glyphCode) {
        const std::uint32_t zero = 0;
        const int savedErrno = errno;
        const bool zeroed = GuestCopyOut_nid_no_patch(glyphCode, &zero, sizeof(zero));
        errno = savedErrno;
        if (!zeroed) return SCE_FONT_ERROR_INVALID_PARAMETER;
    }
    const auto* font = GetNativeFont(fontHandle);
    if (!font || font->magic != HANDLE_MAGIC) return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    if (code == 0) return SCE_FONT_ERROR_NO_SUPPORT_CODE;
    if (!glyphCode) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if ((code & 0x80000000u) != 0 && (code & 0x3fff0000u) != 0) return SCE_FONT_ERROR_NO_SUPPORT_CODE;
    std::uint32_t index = 0;
    const int rc = CallOpenFontObject(fontHandle, [&](const SysDriver& driver, FontObj* obj) {
        if ((code & 0x80000000u) != 0) {
            if (!driver.glyphs_count) return SCE_FONT_ERROR_FATAL;
            std::uint32_t count = 0;
            const int result = driver.glyphs_count(obj, &count);
            if (result != SCE_FONT_OK) return result;
            index = code & 0x3fffffffu;
            return index < count ? SCE_FONT_OK : SCE_FONT_ERROR_NO_SUPPORT_GLYPH;
        }
        if (!driver.glyph_index) return SCE_FONT_ERROR_FATAL;
        return driver.glyph_index(obj, code, &index);
    });
    if (rc == SCE_FONT_OK) {
        const std::uint32_t outGlyph = index | 0x80000000u;
        const bool copied = GuestCopyOut_nid_no_patch(glyphCode, &outGlyph, sizeof(outGlyph));
        if (!copied) return SCE_FONT_ERROR_INVALID_PARAMETER;
    }
    return rc;
}

int APS5_VABI sceFontGetFontResolution(FontHandle fontHandle, std::uint32_t* pResolution, float* pScalePixel) {
    std::uint32_t unitsPerEm = 0;
    float scalePixel = 0.0f;
    const int rc = CallOpenFontObject(fontHandle, [&](const SysDriver& driver, FontObj* obj) {
        if (!pResolution && !pScalePixel) return SCE_FONT_ERROR_INVALID_PARAMETER;
        if (!driver.scale) return SCE_FONT_ERROR_FATAL;
        return driver.scale(obj, &unitsPerEm, &scalePixel);
    });
    if (rc != SCE_FONT_OK) {
        if (pResolution) CopyOutGuest(pResolution, std::uint32_t{0});
        if (pScalePixel) CopyOutGuest(pScalePixel, 0.0f);
        return rc;
    }
    if (pResolution && !CopyOutGuest(pResolution, unitsPerEm)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (pScalePixel && !CopyOutGuest(pScalePixel, scalePixel)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontBindRenderer(FontHandle fontHandle, FontRenderer renderer) {
    auto* font = GetNativeFont(fontHandle);
    std::uint32_t fontLock = 0;
    if (!font || !AcquireFontLock(font, fontLock)) return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    std::uint32_t cachedLock = 0;
    if (!AcquireCachedStyleLock(font, cachedLock)) {
        ReleaseFontLock(font, fontLock);
        return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    }
    int rc = SCE_FONT_ERROR_ALREADY_BOUND_RENDERER;
    if (!font->renderer) {
        rc = SCE_FONT_ERROR_INVALID_RENDERER;
        if (renderer && static_cast<const RendererNative*>(renderer)->magic == RENDERER_MAGIC) {
            CopyStyleToCache(font);
            font->renderer = renderer;
            rc = SCE_FONT_OK;
        }
    }
    ReleaseCachedStyleLock(font, cachedLock);
    ReleaseFontLock(font, fontLock);
    return rc;
}

int APS5_VABI sceFontRebindRenderer(FontHandle fontHandle) {
    auto* font = GetNativeFont(fontHandle);
    if (!font || font->magic != HANDLE_MAGIC) return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    std::uint32_t fontLock = 0;
    if (!AcquireFontLock(font, fontLock)) return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    std::uint32_t cachedLock = 0;
    if (!AcquireCachedStyleLock(font, cachedLock)) {
        ReleaseFontLock(font, fontLock);
        return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    }
    int rc;
    if (!font->renderer) {
        rc = SCE_FONT_ERROR_NOT_BOUND_RENDERER;
    } else if (static_cast<const RendererNative*>(font->renderer)->magic != RENDERER_MAGIC) {
        rc = SCE_FONT_ERROR_FATAL;
    } else {
        CopyStyleToCache(font);
        rc = SCE_FONT_OK;
    }
    ReleaseCachedStyleLock(font, cachedLock);
    ReleaseFontLock(font, fontLock);
    return rc;
}

int APS5_VABI sceFontUnbindRenderer(FontHandle fontHandle) {
    auto* font = GetNativeFont(fontHandle);
    std::uint32_t cachedLock = 0;
    if (!font || !AcquireCachedStyleLock(font, cachedLock)) return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    int rc = SCE_FONT_ERROR_NOT_BOUND_RENDERER;
    if (font->renderer) {
        font->renderer = nullptr;
        rc = SCE_FONT_OK;
    }
    ReleaseCachedStyleLock(font, cachedLock);
    return rc;
}

}

#pragma GCC visibility pop
