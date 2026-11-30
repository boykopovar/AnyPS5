#include "prx/libfontconfig/include/Configuration.hpp"
#include "prx/libfontconfig/include/InventoryExports.hpp"
#include "prx/libfontconfig/include/Sets.hpp"
#include "prx/libfontconfig/include/Config.hpp"
#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libSceFreeType/include/GuestFreeType.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/ExportMacros.hpp"
#include <ft2build.h>
#include FT_FREETYPE_H
#include <array>
#include <bit>
#include <map>
#include <mutex>
#include <new>
#include <unordered_set>

static bool CopyGuestIn(void* dst, const void* src, std::size_t size) {
    const auto preserved = errno;
    const bool ok = GuestCopyIn_nid_no_patch(dst, src, size);
    errno = preserved;
    return ok;
}

static bool CopyGuestOut(void* dst, const void* src, std::size_t size) {
    const auto preserved = errno;
    const bool ok = GuestCopyOut_nid_no_patch(dst, src, size);
    errno = preserved;
    return ok;
}

static std::mutex& CharSetMutex() {
    static std::mutex mutex;
    return mutex;
}

static std::unordered_set<const FcCharSet*>& LiveCharSets() {
    static std::unordered_set<const FcCharSet*> sets;
    return sets;
}

static bool IsLiveCharSet(const FcCharSet* set) {
    if (!set) return false;
    std::lock_guard lock(CharSetMutex());
    return LiveCharSets().contains(set);
}

static bool IsSubset(const FcCharSet& subset, const FcCharSet& superset) {
    for (const auto& [number, leaf] : subset.leaves) {
        const auto found = superset.leaves.find(number);
        for (size_t word = 0; word < leaf.size(); ++word) {
            const uint32_t covered = found == superset.leaves.end() ? 0 : found->second[word];
            if (leaf[word] & ~covered) return false;
        }
    }
    return true;
}

static bool ReadCharmapEncoding(FreeType::GuestFaceRec* face, std::int32_t& encoding, bool& hasCharmap) {
    FreeType::GuestCharMapRec* charmap = nullptr;
    if (!CopyGuestIn(&charmap, &face->charmap, sizeof(charmap))) return false;
    hasCharmap = (charmap != nullptr);
    if (!hasCharmap) {
        encoding = 0;
        return true;
    }
    return CopyGuestIn(&encoding, &charmap->encoding, sizeof(encoding));
}

extern "C" {

FcConfig* APS5_VABI FcConfigGetCurrent() {
    return nullptr;
}

FcFontSet* APS5_VABI FcFontList(FcConfig* config, FcPattern*, FcObjectSet*) {
    if (!config && !FcInitBringUptoDate()) return nullptr;
    if (FcConfigReference(config)) NotImplemented_nid_no_patch(__func__);
    return nullptr;
}

FcPattern* APS5_VABI FcFontSetMatch(FcConfig* config, FcFontSet** sets, int, FcPattern* pattern, FcResult* result) {
    if (!sets || !pattern || !result) NotImplemented_nid_no_patch(__func__);
    const FcResult noMatch = FcResultNoMatch;
    if (!CopyGuestOut(result, &noMatch, sizeof(noMatch))) NotImplemented_nid_no_patch(__func__);
    if (FcConfigReference(config)) NotImplemented_nid_no_patch(__func__);
    return nullptr;
}

FcBool APS5_VABI FcConfigSubstitute(FcConfig* config, FcPattern*, int kind) {
    if (kind < FcMatchKindBegin || kind >= FcMatchKindEnd) return 0;
    if (FcConfigReference(config)) NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI FcInit() {
    return FcInitBringUptoDate();
}

int APS5_VABI FcInitBringUptoDate() {
    return 1;
}

FcPattern* APS5_VABI FcFontMatch(FcConfig* config, FcPattern* pattern, FcResult* result) {
    if (!pattern || !result) NotImplemented_nid_no_patch(__func__);
    const FcResult noMatch = FcResultNoMatch;
    if (!CopyGuestOut(result, &noMatch, sizeof(noMatch))) NotImplemented_nid_no_patch(__func__);
    if (FcConfigReference(config)) NotImplemented_nid_no_patch(__func__);
    return nullptr;
}

uint32_t APS5_VABI FcCharSetSubtractCount(const FcCharSet* first, const FcCharSet* second) {
    if (!IsLiveCharSet(first) || !IsLiveCharSet(second)) return 0;
    uint32_t count = 0;
    for (const auto& [number, leaf] : first->leaves) {
        const auto found = second->leaves.find(number);
        for (size_t word = 0; word < leaf.size(); ++word) {
            const uint32_t removed = found == second->leaves.end() ? 0 : found->second[word];
            count += static_cast<uint32_t>(std::popcount(leaf[word] & ~removed));
        }
    }
    return count;
}

FcFontSet* APS5_VABI FcFontSort(FcConfig* config, FcPattern* pattern, FcBool, FcCharSet**, FcResult* result) {
    if (!pattern || !result) NotImplemented_nid_no_patch(__func__);
    const FcResult noMatch = FcResultNoMatch;
    if (!CopyGuestOut(result, &noMatch, sizeof(noMatch))) NotImplemented_nid_no_patch(__func__);
    if (FcConfigReference(config)) NotImplemented_nid_no_patch(__func__);
    return nullptr;
}

int APS5_VABI FcCharSetMerge(FcCharSet* target, const FcCharSet* source, int* changed) {
    if (!IsLiveCharSet(target) || !IsLiveCharSet(source)) return 0;
    if (changed) {
        const int didChange = !IsSubset(*source, *target);
        if (!CopyGuestOut(changed, &didChange, sizeof(didChange))) return 0;
        if (!didChange) return 1;
    }
    try {
        for (const auto& [number, leaf] : source->leaves) {
            CharSetLeaf& merged = target->leaves[number];
            for (size_t word = 0; word < leaf.size(); ++word) merged[word] |= leaf[word];
        }
    } catch (const std::bad_alloc&) {
        return 0;
    }
    return 1;
}

void APS5_VABI FcCharSetDestroy(FcCharSet* set) {
    if (!set) return;
    bool destroy = false;
    {
        std::lock_guard lock(CharSetMutex());
        auto& live = LiveCharSets();
        if (!live.contains(set)) return;
        if (set->references.fetch_sub(1, std::memory_order_acq_rel) == 1) {
            live.erase(set);
            destroy = true;
        }
    }
    if (destroy) delete set;
}

FcCharSet* APS5_VABI FcCharSetCreate() {
    auto* set = new (std::nothrow) FcCharSet;
    if (!set) return nullptr;
    std::lock_guard lock(CharSetMutex());
    try {
        LiveCharSets().insert(set);
    } catch (const std::bad_alloc&) {
        delete set;
        return nullptr;
    }
    return set;
}

std::uint32_t APS5_VABI FcFreeTypeCharIndex(FreeType::GuestFaceRec* face, std::uint32_t character) {
    if (!face) return 0;
    std::int32_t current = 0;
    bool hasCharmap = false;
    if (!ReadCharmapEncoding(face, current, hasCharmap)) return 0;
    constexpr std::array encodings{FT_ENCODING_UNICODE, FT_ENCODING_MS_SYMBOL};
    const std::size_t initial = (hasCharmap && current == encodings[1]) ? 1 : 0;
    for (std::size_t offset = 0; offset < encodings.size(); ++offset) {
        const auto encoding = encodings[(initial + offset) % encodings.size()];
        if (!ReadCharmapEncoding(face, current, hasCharmap)) return 0;
        if ((!hasCharmap || current != encoding) &&
            FT_Select_Charmap_nid_postfix(face, encoding) != 0) continue;
        if (const auto glyph = FT_Get_Char_Index_nid_postfix(face, character)) return glyph;
        if (character < 0x100 && encoding == FT_ENCODING_MS_SYMBOL) {
            if (const auto glyph = FT_Get_Char_Index_nid_postfix(face, character + 0xf000)) return glyph;
        }
    }
    return 0;
}

int APS5_VABI FcCharSetAddChar(FcCharSet* set, uint32_t character) {
    if (!IsLiveCharSet(set)) return 0;
    const uint16_t number = static_cast<uint16_t>(character >> 8);
    if (character > 0x00ffffff && !set->leaves.contains(number)) return 0;
    try {
        CharSetLeaf& leaf = set->leaves[number];
        leaf[(character & 0xff) >> 5] |= uint32_t{1} << (character & 0x1f);
    } catch (const std::bad_alloc&) {
        return 0;
    }
    return 1;
}

void APS5_VABI FcMatrixMultiply(FcMatrix* result, const FcMatrix* first, const FcMatrix* second) {
    if (!result || !first || !second) return;
    FcMatrix a{};
    FcMatrix b{};
    if (!CopyGuestIn(&a, first, sizeof(a)) || !CopyGuestIn(&b, second, sizeof(b))) return;
    const FcMatrix product = {
        a.xx * b.xx + a.xy * b.yx,
        a.xx * b.xy + a.xy * b.yy,
        a.yx * b.xx + a.yy * b.yx,
        a.yx * b.xy + a.yy * b.yy,
    };
    CopyGuestOut(result, &product, sizeof(product));
}

int APS5_VABI FcDefaultSubstitute() {
    NotImplemented_nid_no_patch(__func__);
}


}
