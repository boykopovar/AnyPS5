#include "prx/libSceFont/include/Api.hpp"
// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <memory>
#include <new>
#include <stdexcept>
#include <vector>

#include <unicode/ubidi.h>
#include <unicode/uchar.h>
#include <unicode/ushape.h>
#include <unicode/utf16.h>

#include "prx/libSceFont/include/FontInternal.hpp"

namespace {

using namespace Font;

constexpr std::uint16_t TEXT_SOURCE_MAGIC = 0x0F04;
constexpr std::uint16_t FONT_STRING_MAGIC = 0x0F05;
constexpr std::uint16_t FONT_WRITING_MAGIC = 0x0F06;
constexpr std::uint16_t CREATE_STRING_DETAIL_ID = 0x0FD4;
constexpr std::uint32_t WRITING_FORM_HORIZONTAL = 0x10;
constexpr std::uint32_t WRITING_FORM_HORIZONTAL_RTL = 0x11;
constexpr std::uint32_t WRITING_FORM_HORIZONTAL_LTR = 0x12;
constexpr std::int32_t PARSER_RESULT_ERROR = -1;
constexpr std::int32_t PARSER_RESULT_TERMINATE = 0;
constexpr std::int32_t PARSER_RESULT_FONT_CODE = 1;
constexpr std::size_t MAX_PARSED_CHARACTERS = 4096;
constexpr std::int32_t WRITING_MASK_NONE = 0;
constexpr std::int32_t WRITING_MASK_FORMAT_CHARACTERS = 1;
constexpr std::uint64_t CHARACTER_FLAG_FORMAT = 1ull << 42;

struct alignas(FontTextCharacter) RenderRange {
    FontTextCharacter* first;
    const FontTextCharacter* last;
    RenderRange* next;

    std::size_t Count() const { return last - first + 1; }
    FontTextCharacter* Glyphs() { return reinterpret_cast<FontTextCharacter*>(this + 1); }
};

struct FontStringData {
    std::uint16_t magic = FONT_STRING_MAGIC;
    std::uint8_t flags = 0;
    std::uint8_t reserved0 = 0;
    std::uint32_t writingForm = WRITING_FORM_HORIZONTAL;
    const FontMemory* memory = nullptr;
    FontTextSource* source = nullptr;
    FontHandle defaultFont = nullptr;
    std::uint32_t terminateCode = 0;
    void* terminateOrder = nullptr;
    std::uint32_t textCount = 0;
    std::uint32_t renderCount = 0;
    FontTextCharacter* characters = nullptr;
    FontTextCharacter* visual = nullptr;
    RenderRange* ranges = nullptr;
};

struct FontWritingData {
    std::uint16_t magic = FONT_WRITING_MAGIC;
    std::uint16_t glyphCount = 0;
    std::uint32_t writingForm = WRITING_FORM_HORIZONTAL;
    FontString string = nullptr;
    FontHandle defaultFont = nullptr;
    std::uint32_t nextIndex = 0;
    std::uint32_t currentIndex = 0;
    const FontTextCharacter* glyphs = nullptr;
    float penX = 0.0f;
    float penY = 0.0f;
    bool hasAggregateMetrics = false;
    bool hasCurrentStep = false;
    bool hasCurrentCharacter = false;
    bool maskFormatCharacters = true;
    bool hasRawGlyphMetrics = false;
    FontWritingStep step{};
    FontWritingMetrics metrics{};
    FontGlyphMetrics rawGlyphMetrics{};
    FontWritingLetterStep letterStep{};
};

static_assert(sizeof(FontWritingData) <= sizeof(FontWriting));

FontStringData* GetStringData(FontString fontString) {
    auto* data = reinterpret_cast<FontStringData*>(fontString);
    return data && data->magic == FONT_STRING_MAGIC ? data : nullptr;
}

FontWritingData* GetWritingData(FontWriting* fontWriting) {
    if (!fontWriting) return nullptr;
    auto* data = reinterpret_cast<FontWritingData*>(fontWriting->systemUse);
    std::uint16_t magic = 0;
    if (!GuestCopyIn_nid_no_patch(&magic, &data->magic, sizeof(magic))) return nullptr;
    return magic == FONT_WRITING_MAGIC ? data : nullptr;
}

std::uint16_t TextSourceMagic(const FontTextSource* source) {
    return static_cast<std::uint16_t>(source->systemUse0 & 0xFFFFu);
}

bool IsWhitespaceCode(std::uint32_t code) {
    switch (code) {
    case 0x0009: case 0x000A: case 0x000B: case 0x000C: case 0x000D: case 0x0020: case 0x0085:
    case 0x00A0: case 0x1680: case 0x2028: case 0x2029: case 0x202F: case 0x205F: case 0x3000:
        return true;
    default:
        return code >= 0x2000 && code <= 0x200A;
    }
}

bool IsFormatCode(std::uint32_t code) {
    switch (code) {
    case 0x00AD: case 0x061C: case 0x200B: case 0x200C: case 0x200D: case 0x200E: case 0x200F:
    case 0x2060: case 0x2061: case 0x2062: case 0x2063: case 0x2064: case 0x2066: case 0x2067:
    case 0x2068: case 0x2069: case 0xFE0E: case 0xFE0F: case 0xFEFF:
        return true;
    default:
        return false;
    }
}

FontTextCharacter MakeCharacter(FontHandle font, std::uint32_t code, void* textOrder) {
    FontTextCharacter character{};
    character.textOrder = textOrder;
    character.font = font;
    character.characterCode = code;
    character.clusterSpan = 1;
    character.flags = static_cast<std::uint64_t>(IsWhitespaceCode(code) ? 0x0E : 0) << 8;
    if (IsFormatCode(code)) character.flags |= CHARACTER_FLAG_FORMAT;
    return character;
}

void LinkCharacters(FontTextCharacter* characters, std::size_t count) {
    for (std::size_t i = 0; i < count; ++i) {
        characters[i].prev = i == 0 ? nullptr : &characters[i - 1];
        characters[i].next = i + 1 < count ? &characters[i + 1] : nullptr;
    }
}

FontTextCharacter* TextCharacters(FontStringData* data) {
    return data && data->textCount != 0 ? data->characters : nullptr;
}

FontTextCharacter* AllocateView(FontStringData& data, FontTextCharacter* first, const FontTextCharacter* last) {
    const auto size = sizeof(RenderRange) + (last - first + 1) * sizeof(FontTextCharacter);
    const auto& memory = *data.memory;
    auto* storage = memory.iface->alloc(memory.mspace_handle, static_cast<std::uint32_t>(size));
    if (!storage) return nullptr;
    data.ranges = new (storage) RenderRange{first, last, data.ranges};
    return data.ranges->Glyphs();
}

void ReleaseViews(FontStringData& data) {
    const auto& memory = *data.memory;
    while (data.ranges) {
        auto* range = data.ranges;
        data.ranges = range->next;
        memory.iface->dealloc(memory.mspace_handle, range);
    }
}

bool ResolveLineBreaks(UBiDi* bidi, const UChar* text, int length, const UBiDiLevel* levels, std::vector<UBiDiLevel>& lineLevels) {
    UErrorCode status = U_ZERO_ERROR;
    std::unique_ptr<UBiDi, decltype(&ubidi_close)> line(nullptr, ubidi_close);
    int start = 0;
    for (int i = 0; i < length; ++i) {
        if (text[i] != 0x2028 && text[i] != u'\v' && text[i] != u'\f') continue;
        if (!line) {
            line.reset(ubidi_open());
            if (!line) return false;
            lineLevels.assign(levels, levels + length);
        }
        std::int32_t paragraphStart = 0;
        ubidi_getParagraph(bidi, i, &paragraphStart, nullptr, nullptr, &status);
        if (U_FAILURE(status)) return false;
        start = std::max(start, paragraphStart);
        if (start < i) {
            ubidi_setLine(bidi, start, i, line.get(), &status);
            const auto* resolved = ubidi_getLevels(line.get(), &status);
            if (U_FAILURE(status) || !resolved) return false;
            std::copy_n(resolved, i - start, lineLevels.begin() + start);
        }
        lineLevels[i] = 0;
        start = i + 1;
    }
    return true;
}

bool LayoutVisual(FontStringData& data, bool arabic) {
    const int n = static_cast<int>(data.textCount);
    std::vector<UChar> text(arabic ? n + 1 : 2 * n), shaped;
    std::vector<std::int32_t> order(n);
    int length = 0;
    for (int i = 0; i < n; ++i) {
        auto code = data.characters[i].characterCode;
        if (code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF) || (arabic && code > 0xFFFF)) code = 0xFFFC;
        else if (arabic && ((code >= 0xFB50 && code <= 0xFDFF) || (code >= 0xFE70 && code <= 0xFEFC))) code = 0x200F;
        U16_APPEND_UNSAFE(text, length, code);
    }
    UErrorCode status = U_ZERO_ERROR;
    if (arabic) {
        text[n] = 0x200C;
        shaped.resize(n + 1);
        constexpr auto options = U_SHAPE_LETTERS_SHAPE | U_SHAPE_LENGTH_FIXED_SPACES_NEAR;
        if (u_shapeArabic(text.data(), n + 1, shaped.data(), n + 1, options, &status) != n + 1 || U_FAILURE(status)) return false;
        status = U_ZERO_ERROR;
    }
    std::unique_ptr<UBiDi, decltype(&ubidi_close)> bidi(ubidi_open(), ubidi_close);
    if (!bidi) return false;
    ubidi_orderParagraphsLTR(bidi.get(), true);
    ubidi_setPara(bidi.get(), text.data(), length, data.writingForm == WRITING_FORM_HORIZONTAL_RTL, nullptr, &status);
    const auto* levels = ubidi_getLevels(bidi.get(), &status);
    if (U_FAILURE(status) || !levels) return false;
    std::vector<UBiDiLevel> lineLevels;
    if (!ResolveLineBreaks(bidi.get(), text.data(), length, levels, lineLevels)) return false;
    if (!lineLevels.empty()) levels = lineLevels.data();
    std::vector<UBiDiLevel> characterLevels;
    if (length == n && lineLevels.empty()) {
        ubidi_getVisualMap(bidi.get(), order.data(), &status);
        if (U_FAILURE(status)) return false;
    } else {
        if (length != n) {
            characterLevels.reserve(n);
            for (int unit = 0; unit < length;) {
                characterLevels.push_back(levels[unit]);
                U16_FWD_1(text, unit, length);
            }
            levels = characterLevels.data();
        }
        ubidi_reorderVisual(levels, n, order.data());
    }
    const auto isMark = [&](int j) {
        return (U_GET_GC_MASK(data.characters[j].characterCode) & U_GC_M_MASK) != 0;
    };
    for (int i = 0; i < n; ++i) {
        const auto level = levels[order[i]];
        if (!(level & 1)) continue;
        const int first = i;
        while (i + 1 < n && order[i + 1] == order[i] - 1 && levels[order[i + 1]] == level && isMark(order[i])) ++i;
        if (i == first) continue;
        if (arabic) {
            const int base = order[i];
            if (u_charDirection(static_cast<UChar32>(data.characters[base].characterCode)) != U_RIGHT_TO_LEFT ||
                !std::equal(text.begin() + base, text.begin() + order[first] + 1, shaped.begin() + base)) continue;
        }
        std::reverse(order.begin() + first, order.begin() + i + 1);
    }
    data.visual = AllocateView(data, data.characters, data.characters + n - 1);
    if (!data.visual) return false;
    for (int i = 0; i < n; ++i) {
        const int j = order[i];
        auto& source = data.characters[j];
        source.flags |= static_cast<std::uint64_t>(levels[j]) << 24;
        auto& glyph = data.visual[i];
        glyph = source;
        glyph.shapeEntry = &source;
        source.shapeEntry = &glyph;
        if (!arabic) {
            if ((levels[j] & 1) && source.characterCode <= 0x10FFFF) glyph.characterCode = u_charMirror(source.characterCode);
            continue;
        }
        const bool isolated = shaped[j] >= 0xFE80 && shaped[j] < 0xFEF5 &&
                              u_getIntPropertyValue(shaped[j], UCHAR_DECOMPOSITION_TYPE) == U_DT_ISOLATED;
        if (!isolated && text[j] == source.characterCode) glyph.characterCode = shaped[j];
        if ((levels[j] & 1) && glyph.characterCode == text[j])
            glyph.characterCode = u_charMirror(text[j]);
        if (shaped[j] == u' ' && text[j] != u' ') {
            glyph.characterCode = 0;
            glyph.flags |= CHARACTER_FLAG_FORMAT;
        }
    }
    LinkCharacters(data.visual, n);
    return true;
}

std::uint32_t DefaultStringForm(const std::vector<FontTextCharacter>& characters) {
    std::uint32_t isolateDepth = 0;
    for (const FontTextCharacter& character : characters) {
        const std::uint32_t code = character.characterCode;
        if (code >= 0x2066u && code <= 0x2068u) {
            ++isolateDepth;
            continue;
        }
        if (code == 0x2069u) {
            if (isolateDepth != 0) --isolateDepth;
            continue;
        }
        if (isolateDepth != 0) continue;
        const auto direction = u_charDirection(static_cast<UChar32>(code));
        if (direction == U_LEFT_TO_RIGHT) return WRITING_FORM_HORIZONTAL_LTR;
        if (direction == U_RIGHT_TO_LEFT || direction == U_RIGHT_TO_LEFT_ARABIC) return WRITING_FORM_HORIZONTAL_RTL;
    }
    return WRITING_FORM_HORIZONTAL_LTR;
}

std::uint32_t LevelOf(const FontTextCharacter* character) {
    std::uint32_t flags = 0;
    if (!character || !GuestCopyIn_nid_no_patch(&flags, &character->flags, sizeof(flags))) return 0;
    return static_cast<std::uint32_t>((flags >> 24) & 0xFFu);
}

void FillWritingMetricsFromGlyph(FontWritingData& writing, const FontGlyphMetrics& glyphMetrics) {
    writing.rawGlyphMetrics = glyphMetrics;
    writing.hasRawGlyphMetrics = true;
    writing.step.advanceX = glyphMetrics.Horizontal.advance;
    writing.step.advanceY = 0.0f;
    writing.step.GlyphMetrics = glyphMetrics;
    writing.step.Positioning.x = writing.step.x;
    writing.step.Positioning.y = writing.step.y;
}

const FontTextCharacter* PopulateWritingStep(FontWritingData& writing, std::size_t index) {
    const FontStringData* data = GetStringData(writing.string);
    if (!data || index >= writing.glyphCount) return nullptr;
    const auto& entry = writing.glyphs[index];
    const FontTextCharacter& character = data->visual && writing.glyphs == data->characters
        ? *static_cast<const FontTextCharacter*>(entry.shapeEntry) : entry;
    const FontHandle font = character.font ? character.font : writing.defaultFont;
    writing.step.x = writing.penX;
    writing.step.y = writing.penY;
    writing.step.advanceX = 0.0f;
    writing.step.advanceY = 0.0f;
    writing.step.font = font;
    writing.step.Profile = {};
    writing.step.Profile.characterCount = 1;
    writing.step.glyphCode = character.characterCode;
    writing.step.Positioning.x = 0.0f;
    writing.step.Positioning.y = 0.0f;
    writing.step.GlyphMetrics = {};
    writing.rawGlyphMetrics = {};
    writing.hasRawGlyphMetrics = false;
    if ((character.flags & CHARACTER_FLAG_FORMAT) != 0 && writing.maskFormatCharacters) writing.step.Profile.invisibleGlyph = 1;
    if (font && character.characterCode != 0) {
        FontGlyphMetrics glyphMetrics{};
        int rc = GetCharGlyphMetrics(font, character.characterCode, &glyphMetrics, true);
        if (rc != SCE_FONT_OK) rc = GetCharGlyphMetrics(font, character.characterCode, &glyphMetrics, false);
        if (rc == SCE_FONT_OK) FillWritingMetricsFromGlyph(writing, glyphMetrics);
    }
    writing.penX += writing.step.advanceX;
    writing.penY += writing.step.advanceY;
    return &character;
}

void AccumulateWritingMetrics(FontWritingData& writing) {
    const FontWritingMetrics previous = writing.metrics;
    const FontGlyphMetrics& glyphMetrics = writing.hasRawGlyphMetrics ? writing.rawGlyphMetrics : writing.step.GlyphMetrics;
    const float left = writing.step.x + glyphMetrics.Horizontal.bearingX;
    const float right = left + glyphMetrics.width;
    const float top = writing.step.y - glyphMetrics.Horizontal.bearingY;
    const float bottom = top + glyphMetrics.height;
    writing.metrics.advanceX = writing.step.x + writing.step.advanceX;
    writing.metrics.advanceY = writing.step.y + writing.step.advanceY;
    if (!writing.hasAggregateMetrics) {
        writing.metrics.Extent = {top, bottom, left, right};
        writing.hasAggregateMetrics = true;
        return;
    }
    writing.metrics.Extent.left = std::min(previous.Extent.left, left);
    writing.metrics.Extent.right = std::max(previous.Extent.right, right);
    writing.metrics.Extent.top = std::min(previous.Extent.top, top);
    writing.metrics.Extent.bottom = std::max(previous.Extent.bottom, bottom);
}

constexpr std::size_t TEXT_CODES_CURRENT = 5;
constexpr std::size_t TEXT_CODES_START = 6;
constexpr std::size_t TEXT_CODES_TERM = 7;

bool StepTextCodes(FontTextCodes* textCodes, const FontTextCharacter* character) {
    FontTextCharacter localChar{};
    if (!textCodes || !character || !GuestCopyIn_nid_no_patch(&localChar, character, sizeof(localChar))) return false;
    FontTextCodes localCodes{};
    if (!GuestCopyIn_nid_no_patch(&localCodes, textCodes, sizeof(localCodes))) return false;
    localCodes.text.order = localChar.textOrder;
    localCodes.text.code = localChar.characterCode;
    localCodes.systemUse[TEXT_CODES_CURRENT] = const_cast<FontTextCharacter*>(character);
    return GuestCopyOut_nid_no_patch(textCodes, &localCodes, sizeof(localCodes));
}

const FontTextCharacter* TextCodesCharacter(const FontTextCodes* textCodes, std::size_t slot) {
    void* ptr = nullptr;
    if (!textCodes || !GuestCopyIn_nid_no_patch(&ptr, &textCodes->systemUse[slot], sizeof(ptr))) return nullptr;
    return static_cast<const FontTextCharacter*>(ptr);
}

bool ReadCharacter(FontTextCharacter& character, const FontTextCharacter* textCharacter) {
    return textCharacter && CopyInGuest(character, textCharacter);
}

FontTextCharacter* ClusterStart(FontTextCharacter* current, bool forward) {
    FontTextCharacter character{};
    for (; current; current = forward ? character.next : character.prev) {
        if (!CopyInGuest(character, current)) return nullptr;
        if (character.synthetic == 0 && character.clusterIndex == 0) return current;
    }
    return nullptr;
}

}

#pragma GCC visibility push(default)

extern "C" {

int APS5_VABI sceFontTextSourceInit(FontTextSource* textSource, const void* textAddress, std::uint32_t textSizeByte, FontTextParseFunction textParser, void* textObject) {
    if (!textSource) return SCE_FONT_ERROR_INVALID_PARAMETER;
    FontTextSource local{};
    if (!Font::CopyOutGuest(textSource, local)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (!textParser) return SCE_FONT_ERROR_INVALID_PARAMETER;
    const void* end = textSizeByte != 0 ? static_cast<const std::uint8_t*>(textAddress) + textSizeByte : nullptr;
    local.systemUse0 = (static_cast<std::uint64_t>(WRITING_FORM_HORIZONTAL) << 32) | TEXT_SOURCE_MAGIC;
    local.start = textAddress;
    local.end = end;
    local.current = textAddress;
    local.textParser = textParser;
    local.textObject = textObject;
    local.defaultFont = nullptr;
    local.systemUse[0] = const_cast<void*>(textAddress);
    local.systemUse[1] = const_cast<void*>(end);
    local.systemUse[2] = reinterpret_cast<void*>(textParser);
    local.systemUse[3] = textObject;
    local.systemUse[4] = nullptr;
    if (!Font::CopyOutGuest(textSource, local)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontTextSourceRewind(FontTextSource* textSource) {
    if (!textSource) return SCE_FONT_ERROR_INVALID_PARAMETER;
    FontTextSource local{};
    if (!Font::CopyInGuest(local, textSource)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (TextSourceMagic(&local) != TEXT_SOURCE_MAGIC) return SCE_FONT_ERROR_INVALID_TEXT_SOURCE;
    local.start = local.systemUse[0];
    local.end = local.systemUse[1];
    local.current = local.systemUse[0];
    local.textParser = reinterpret_cast<FontTextParseFunction>(local.systemUse[2]);
    local.textObject = local.systemUse[3];
    local.defaultFont = static_cast<FontHandle>(local.systemUse[4]);
    if (!Font::CopyOutGuest(textSource, local)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontTextSourceSetDefaultFont(FontTextSource* textSource, FontHandle defaultFont) {
    if (!textSource) return SCE_FONT_ERROR_INVALID_PARAMETER;
    FontTextSource local{};
    if (!Font::CopyInGuest(local, textSource)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (TextSourceMagic(&local) != TEXT_SOURCE_MAGIC) return SCE_FONT_ERROR_INVALID_TEXT_SOURCE;
    local.defaultFont = defaultFont;
    local.systemUse[4] = defaultFont;
    if (!Font::CopyOutGuest(textSource, local)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontTextSourceSetWritingForm(FontTextSource* textSource, std::int32_t writingForm) {
    if (!textSource) return SCE_FONT_ERROR_INVALID_PARAMETER;
    FontTextSource local{};
    if (!Font::CopyInGuest(local, textSource)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (TextSourceMagic(&local) != TEXT_SOURCE_MAGIC) return SCE_FONT_ERROR_INVALID_TEXT_SOURCE;
    if (writingForm < static_cast<std::int32_t>(WRITING_FORM_HORIZONTAL) || writingForm > static_cast<std::int32_t>(WRITING_FORM_HORIZONTAL_LTR)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    local.systemUse0 = (local.systemUse0 & 0xFFFFFFFFull) | (static_cast<std::uint64_t>(writingForm) << 32);
    if (!Font::CopyOutGuest(textSource, local)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontCreateString(const FontMemory* fontMemory, FontTextSource* textSource, const FontCreateStringDetail* detail, FontString* pFontString) {
    FontTextSource source{};
    if (!fontMemory || !textSource || !pFontString || !CopyInGuest(source, textSource) || !source.textParser) {
        if (pFontString) CopyOutGuest(pFontString, static_cast<FontString>(nullptr));
        return SCE_FONT_ERROR_INVALID_PARAMETER;
    }
    if (!CopyOutGuest(pFontString, static_cast<FontString>(nullptr))) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (TextSourceMagic(&source) != TEXT_SOURCE_MAGIC) return SCE_FONT_ERROR_INVALID_TEXT_SOURCE;
    FontMemory memory{};
    FontMemoryInterface iface{};
    if (!CopyInGuest(memory, fontMemory) || memory.mem_kind != MEMORY_MAGIC || !memory.iface || !CopyInGuest(iface, memory.iface) || !iface.alloc || !iface.dealloc) return SCE_FONT_ERROR_INVALID_MEMORY;
    FontCreateStringDetail options{};
    if (detail) {
        constexpr std::uint32_t validOrders = (1u << 0) | (1u << 1) | (1u << 2) | (1u << 31);
        if (!CopyInGuest(options, detail) || options.detailId != CREATE_STRING_DETAIL_ID || options.detailType > 1 || (options.detections & ~0x07u) != 0 || (options.ordersOption & ~validOrders) != 0) return SCE_FONT_ERROR_INVALID_PARAMETER;
    }
    void* raw = iface.alloc(memory.mspace_handle, sizeof(FontStringData));
    if (!raw) return SCE_FONT_ERROR_ALLOCATION_FAILED;
    auto* data = new (raw) FontStringData{};
    data->memory = fontMemory;
    data->source = textSource;
    data->defaultFont = source.defaultFont;
    if (!data->defaultFont && detail) data->defaultFont = options.defaultFont;
    data->writingForm = static_cast<std::uint32_t>(source.systemUse0 >> 32);
    std::vector<FontTextCharacter> characters;
    std::int32_t state = SCE_FONT_ERROR_INVALID_TEXT_SOURCE;
    void* textOrder = nullptr;
    for (std::size_t parsed = 0; parsed < MAX_PARSED_CHARACTERS; ++parsed) {
        FontTextParseResult result{};
        state = source.textParser(textSource, &textOrder, &result);
        if (state == PARSER_RESULT_FONT_CODE) {
            const FontHandle font = result.FontCode.font ? result.FontCode.font : data->defaultFont;
            if (!font) {
                state = SCE_FONT_ERROR_INVALID_TEXT_SOURCE;
                break;
            }
            characters.push_back(MakeCharacter(font, result.FontCode.code, textOrder));
            continue;
        }
        if (state == PARSER_RESULT_TERMINATE) {
            data->terminateOrder = textOrder;
            data->terminateCode = result.Terminate.terminateCode;
            state = SCE_FONT_OK;
        } else if (state == PARSER_RESULT_ERROR) {
            state = result.Error.errorCode < 0 ? result.Error.errorCode : SCE_FONT_ERROR_INVALID_TEXT_SOURCE;
        } else {
            state = SCE_FONT_ERROR_INVALID_TEXT_SOURCE;
        }
        break;
    }
    if (state == PARSER_RESULT_FONT_CODE) state = SCE_FONT_ERROR_INVALID_TEXT_SOURCE;
    const bool arabic = std::any_of(characters.begin(), characters.end(), [](const auto& c) {
        const auto code = c.characterCode;
        return (code >= 0x621 && code <= 0x63A) || (code >= 0x641 && code <= 0x64A);
    });
    if (state == SCE_FONT_OK && !characters.empty()) {
        data->characters = static_cast<FontTextCharacter*>(iface.alloc(memory.mspace_handle, static_cast<std::uint32_t>(characters.size() * sizeof(FontTextCharacter))));
        if (!data->characters) state = SCE_FONT_ERROR_ALLOCATION_FAILED;
    }
    if (state != SCE_FONT_OK) {
        data->magic = 0;
        iface.dealloc(memory.mspace_handle, raw);
        return state;
    }
    if (data->writingForm == WRITING_FORM_HORIZONTAL) data->writingForm = DefaultStringForm(characters);
    std::copy(characters.begin(), characters.end(), data->characters);
    LinkCharacters(data->characters, characters.size());
    data->textCount = static_cast<std::uint32_t>(characters.size());
    data->renderCount = data->textCount;
    const bool visual = arabic || data->writingForm == WRITING_FORM_HORIZONTAL_RTL || std::any_of(characters.begin(), characters.end(), [](const auto& c) {
        const auto direction = u_charDirection(static_cast<UChar32>(c.characterCode));
        return direction == U_RIGHT_TO_LEFT || direction == U_RIGHT_TO_LEFT_ARABIC || direction == U_RIGHT_TO_LEFT_EMBEDDING ||
               direction == U_RIGHT_TO_LEFT_OVERRIDE || direction == U_RIGHT_TO_LEFT_ISOLATE;
    });
    if (visual && data->textCount && !LayoutVisual(*data, arabic)) state = SCE_FONT_ERROR_ALLOCATION_FAILED;
    if (state == SCE_FONT_OK && !CopyOutGuest(pFontString, reinterpret_cast<FontString>(data))) state = SCE_FONT_ERROR_INVALID_PARAMETER;
    if (state != SCE_FONT_OK) {
        ReleaseViews(*data);
        data->magic = 0;
        if (data->characters) iface.dealloc(memory.mspace_handle, data->characters);
        iface.dealloc(memory.mspace_handle, raw);
        return state;
    }
    return SCE_FONT_OK;
}

int APS5_VABI sceFontDestroyString(FontString* pFontString) {
    if (!pFontString) return SCE_FONT_ERROR_INVALID_PARAMETER;
    FontString string = nullptr;
    if (!Font::CopyInGuest(string, pFontString)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    auto* data = GetStringData(string);
    if (!data) {
        Font::CopyOutGuest(pFontString, FontString{});
        return SCE_FONT_ERROR_INVALID_STRING;
    }
    if (!Font::CopyOutGuest(pFontString, FontString{})) return SCE_FONT_ERROR_INVALID_PARAMETER;
    const FontMemory* memory = data->memory;
    data->magic = 0;
    ReleaseViews(*data);
    if (data->characters) memory->iface->dealloc(memory->mspace_handle, data->characters);
    memory->iface->dealloc(memory->mspace_handle, data);
    return SCE_FONT_OK;
}

std::uint32_t APS5_VABI sceFontStringGetTerminateCode(FontString fontString) {
    const auto* data = GetStringData(fontString);
    return data ? data->terminateCode : 0;
}

void* APS5_VABI sceFontStringGetTerminateOrder(FontString fontString) {
    const auto* data = GetStringData(fontString);
    return data ? data->terminateOrder : nullptr;
}

int APS5_VABI sceFontStringGetWritingForm(FontString fontString) {
    const auto* data = GetStringData(fontString);
    return data ? static_cast<int>(data->writingForm) : 0;
}

FontTextCharacter* APS5_VABI sceFontStringRefersTextCharacters(FontString fontString, std::uint32_t* characterCount) {
    auto* data = GetStringData(fontString);
    if (!data || data->textCount == 0) {
        if (characterCount) CopyOutGuest(characterCount, std::uint32_t{0});
        return nullptr;
    }
    if (characterCount && !CopyOutGuest(characterCount, data->textCount)) return nullptr;
    return TextCharacters(data);
}

const FontTextCharacter* APS5_VABI sceFontStringRefersRenderCharacters(FontString fontString, FontTextCharacter* startCharacter, FontTextCharacter* lastCharacter, std::uint32_t* characterCount) {
    const auto none = [characterCount]() -> const FontTextCharacter* {
        const std::uint32_t zero = 0;
        GuestCopyOut_nid_no_patch(characterCount, &zero, sizeof(zero));
        return nullptr;
    };
    auto* data = GetStringData(fontString);
    if (!data || !characterCount || data->renderCount == 0) {
        return characterCount ? none() : nullptr;
    }
    FontTextCharacter* characters = TextCharacters(data);
    if (!characters) {
        return none();
    }
    const FontTextCharacter* begin = characters;
    const FontTextCharacter* end = characters + data->renderCount;
    const auto address = [](const FontTextCharacter* ptr) {
        return reinterpret_cast<std::uintptr_t>(ptr);
    };
    const std::uintptr_t beginAddr = address(begin);
    const std::uintptr_t endAddr = address(end);
    const std::uintptr_t startAddr = startCharacter ? address(startCharacter) : beginAddr;
    const std::uintptr_t lastAddr = address(lastCharacter);
    if (startAddr < beginAddr || startAddr >= endAddr || ((startAddr - beginAddr) % sizeof(FontTextCharacter)) != 0) {
        return none();
    }
    if (lastCharacter && (lastAddr < beginAddr || lastAddr >= endAddr || ((lastAddr - beginAddr) % sizeof(FontTextCharacter)) != 0)) {
        return none();
    }
    FontTextCharacter* start = characters + (startAddr - beginAddr) / sizeof(FontTextCharacter);
    FontTextCharacter* last = lastCharacter ? characters + (lastAddr - beginAddr) / sizeof(FontTextCharacter) : nullptr;
    if (data->visual) {
        if (!last) last = characters + data->renderCount - 1;
        if (last < start) return none();
        const auto selected = [&](const FontTextCharacter& glyph) {
            const auto* source = static_cast<const FontTextCharacter*>(glyph.shapeEntry);
            return source >= start && source <= last;
        };
        const auto* limit = data->visual + data->renderCount;
        const auto* first = std::find_if(static_cast<const FontTextCharacter*>(data->visual), limit, selected);
        if (first == limit) return none();
        const auto count = static_cast<std::uint32_t>(last - start + 1);
        if (!CopyOutGuest(characterCount, count)) return nullptr;
        if (limit - first == count) return first;

        for (auto* range = data->ranges; range; range = range->next)
            if (range->first == start && range->last == last) return range->Glyphs();
        auto* glyphs = AllocateView(*data, start, last);
        if (!glyphs) return none();
        std::copy_if(first, limit, glyphs, selected);
        LinkCharacters(glyphs, count);
        return glyphs;
    }
    FontTextCharacter* probe = start;
    if (start->clusterKind > 1) {
        do {
            start = probe;
            probe = start->prev;
            if (!probe) break;
        } while (probe->synthetic < 0);
    }
    auto startFlags = static_cast<std::uint32_t>(start->flags);
    const std::uint32_t paragraphLevel = (data->writingForm >> 8) & 1u;
    if ((startFlags & 0xFF00u) == 0x100u && start->prev) {
        if (start->prev->clusterKind == 1) start = start->prev;
        startFlags = static_cast<std::uint32_t>(start->flags);
    }
    std::uint32_t startLevel = startFlags >> 24;
    std::uint32_t lastLevel = startLevel;
    std::uint32_t minLevel = startLevel;
    std::uint32_t count = start->clusterIndex == 0 ? 1u : 0u;
    probe = start;
    while (probe != last) {
        probe = probe->next;
        if (!probe) {
            if (last) {
                return none();
            }
            break;
        }
        if (probe->clusterIndex == 0) {
            lastLevel = LevelOf(probe);
            if (lastLevel < minLevel && ((lastLevel ^ paragraphLevel) & 1u) == 0) minLevel = lastLevel;
            ++count;
        }
    }
    if (startLevel != lastLevel || startLevel != minLevel) {
        probe = start->prev;
        while (probe) {
            if (probe->clusterIndex == 0) {
                if (LevelOf(probe) <= minLevel) break;
                ++count;
            }
            start = probe;
            probe = probe->prev;
        }
        if (last) {
            probe = last->next;
            while (probe) {
                if (probe->clusterIndex == 0) {
                    if (LevelOf(probe) <= minLevel) break;
                    ++count;
                    last = probe;
                }
                probe = probe->next;
            }
        }
    }
    if (last) {
        probe = last->next;
        std::uint32_t clusterTrim = 0;
        while (probe) {
            std::uint32_t nextTrim = clusterTrim;
            if (probe->clusterIndex == 0) {
                if (probe->synthetic == 0) break;
                nextTrim = 0;
                FontTextCharacter* nextLast = probe;
                if (probe->synthetic < 1) {
                    if (probe->clusterKind == 1) break;
                    nextTrim = clusterTrim + 1;
                    nextLast = last;
                }
                last = nextLast;
                ++count;
            }
            probe = probe->next;
            count -= nextTrim;
            clusterTrim = nextTrim;
        }
    }
    startLevel = LevelOf(start);
    if (startLevel != paragraphLevel) {
        probe = start;
        if (!last || LevelOf(last) != startLevel) {
            do {
                probe = probe->next;
                if (!probe) {
                    if (last) start = nullptr;
                    break;
                }
                FontTextCharacter* best = start;
                std::uint32_t bestLevel = startLevel;
                if (probe->clusterIndex == 0) {
                    const std::uint32_t probeLevel = LevelOf(probe);
                    if (probeLevel <= paragraphLevel) break;
                    if ((startLevel & 1u) == paragraphLevel && probeLevel < startLevel && (probeLevel & 1u) != paragraphLevel) {
                        best = probe;
                        bestLevel = probeLevel;
                    }
                }
                startLevel = bestLevel;
                start = best;
            } while (probe != last);
        } else if ((LevelOf(start) & 1u) != paragraphLevel) {
            start = last;
        }
    }
    if (!start) count = 0;
    if (!GuestCopyOut_nid_no_patch(characterCount, &count, sizeof(count))) return nullptr;
    return start;
}

int APS5_VABI sceFontCharacterGetBidiLevel(const FontTextCharacter* textCharacter, int* bidiLevel) {
    FontTextCharacter character{};
    if (!bidiLevel || !ReadCharacter(character, textCharacter)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (!Font::CopyOutGuest(bidiLevel, static_cast<int>(LevelOf(&character)))) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontCharacterGetSyllableStringState(const FontTextCharacter* textCharacter, int* syllableStringState) {
    FontTextCharacter character{};
    if (!syllableStringState || !ReadCharacter(character, textCharacter)) {
        if (syllableStringState) CopyOutGuest(syllableStringState, 0);
        return SCE_FONT_ERROR_INVALID_PARAMETER;
    }
    if (character.characterCode >= 0x0E00 && character.characterCode <= 0x0E7F) throw std::runtime_error("libSceFont: sceFontCharacterGetSyllableStringState for Thai syllable clusters is not implemented");
    if (!CopyOutGuest(syllableStringState, 0)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontCharacterGetTextFontCode(const FontTextCharacter* textCharacter, FontHandle* pFontHandle, std::uint32_t* textCode) {
    FontTextCharacter character{};
    if (!textCharacter || !Font::CopyInGuest(character, textCharacter)) {
        if (pFontHandle) Font::CopyOutGuest(pFontHandle, FontHandle{});
        if (textCode) Font::CopyOutGuest(textCode, std::uint32_t{0});
        return SCE_FONT_ERROR_INVALID_PARAMETER;
    }
    if (!pFontHandle || !textCode) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (!Font::CopyOutGuest(pFontHandle, character.font) || !Font::CopyOutGuest(textCode, character.characterCode)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontCharacterGetTextOrder(const FontTextCharacter* textCharacter, void** pTextOrder) {
    if (!pTextOrder) return SCE_FONT_ERROR_INVALID_PARAMETER;
    FontTextCharacter character{};
    if (!textCharacter || !Font::CopyInGuest(character, textCharacter)) {
        Font::CopyOutGuest(pTextOrder, static_cast<void*>(nullptr));
        return SCE_FONT_ERROR_INVALID_PARAMETER;
    }
    if (!Font::CopyOutGuest(pTextOrder, character.textOrder)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

std::uint32_t APS5_VABI sceFontCharacterLooksFormatCharacters(const FontTextCharacter* textCharacter) {
    FontTextCharacter character{};
    if (!ReadCharacter(character, textCharacter)) return 0;
    return (character.flags & CHARACTER_FLAG_FORMAT) != 0 ? character.characterCode : 0;
}

std::uint32_t APS5_VABI sceFontCharacterLooksWhiteSpace(const FontTextCharacter* textCharacter) {
    FontTextCharacter character{};
    if (!ReadCharacter(character, textCharacter)) return 0;
    return ((character.flags >> 8) & 0xFFu) == 0x0E ? character.characterCode : 0;
}

FontTextCharacter* APS5_VABI sceFontCharacterRefersTextBack(const FontTextCharacter* textCharacter) {
    FontTextCharacter character{};
    if (!ReadCharacter(character, textCharacter)) return nullptr;
    return ClusterStart(character.prev, false);
}

FontTextCharacter* APS5_VABI sceFontCharacterRefersTextNext(const FontTextCharacter* textCharacter) {
    FontTextCharacter character{};
    if (!ReadCharacter(character, textCharacter)) return nullptr;
    return ClusterStart(character.next, true);
}

FontTextCodes* APS5_VABI sceFontCharactersRefersTextCodes(const FontTextCharacter* textCharacter, const FontTextCharacter* termCharacter, FontTextCodes* textCodes) {
    if (!textCodes) return nullptr;
    if (!textCharacter) throw std::runtime_error("libSceFont: sceFontCharactersRefersTextCodes without a text character");
    FontTextCharacter character{};
    if (!CopyInGuest(character, textCharacter)) return nullptr;
    if (character.clusterIndex != 0 || character.synthetic != 0) return nullptr;
    FontTextCodes localCodes{};
    if (!StepTextCodes(&localCodes, &character)) return nullptr;
    localCodes.systemUse[TEXT_CODES_CURRENT] = const_cast<FontTextCharacter*>(textCharacter);
    localCodes.systemUse[TEXT_CODES_START] = const_cast<FontTextCharacter*>(textCharacter);
    localCodes.systemUse[TEXT_CODES_TERM] = const_cast<FontTextCharacter*>(termCharacter);
    if (!CopyOutGuest(textCodes, localCodes)) return nullptr;
    return textCodes;
}

FontTextCodes* APS5_VABI sceFontTextCodesStepNext(FontTextCodes* textCodesStep) {
    if (!textCodesStep) return nullptr;
    const FontTextCharacter* current = TextCodesCharacter(textCodesStep, TEXT_CODES_CURRENT);
    if (!current || current == TextCodesCharacter(textCodesStep, TEXT_CODES_TERM)) return nullptr;
    FontTextCharacter localCurrent{};
    if (!GuestCopyIn_nid_no_patch(&localCurrent, current, sizeof(localCurrent))) return nullptr;
    const FontTextCharacter* next = localCurrent.next;
    while (next) {
        FontTextCharacter localNext{};
        if (!GuestCopyIn_nid_no_patch(&localNext, next, sizeof(localNext))) return nullptr;
        if (localNext.synthetic == 0) break;
        next = localNext.next;
    }
    if (!next) return nullptr;
    return StepTextCodes(textCodesStep, next) ? textCodesStep : nullptr;
}

FontTextCodes* APS5_VABI sceFontTextCodesStepBack(FontTextCodes* textCodesStep) {
    if (!textCodesStep) return nullptr;
    const FontTextCharacter* current = TextCodesCharacter(textCodesStep, TEXT_CODES_CURRENT);
    if (!current || current == TextCodesCharacter(textCodesStep, TEXT_CODES_START)) return nullptr;
    FontTextCharacter localCurrent{};
    if (!GuestCopyIn_nid_no_patch(&localCurrent, current, sizeof(localCurrent))) return nullptr;
    const FontTextCharacter* previous = localCurrent.prev;
    while (previous) {
        FontTextCharacter localPrev{};
        if (!GuestCopyIn_nid_no_patch(&localPrev, previous, sizeof(localPrev))) return nullptr;
        if (localPrev.synthetic == 0) break;
        previous = localPrev.prev;
    }
    if (!previous) return nullptr;
    return StepTextCodes(textCodesStep, previous) ? textCodesStep : nullptr;
}

int APS5_VABI sceFontWritingInit(FontWriting* fontWriting, FontString fontString, const FontTextCharacter* fontCharacter) {
    if (!fontWriting || !fontString || !fontCharacter) return SCE_FONT_ERROR_INVALID_PARAMETER;
    auto* data = GetStringData(fontString);
    if (!data) return SCE_FONT_ERROR_INVALID_STRING;
    if (!Font::OutputWritable(fontWriting)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    FontWritingData writing{};
    const auto publish = [&](int result) {
        FontWriting record{};
        std::memcpy(record.systemUse, &writing, sizeof(writing));
        return Font::CopyOutGuest(fontWriting, record) ? result : SCE_FONT_ERROR_INVALID_PARAMETER;
    };
    writing.string = fontString;
    writing.defaultFont = data->defaultFont;
    writing.writingForm = data->writingForm;
    const auto address = reinterpret_cast<std::uintptr_t>(fontCharacter);
    const auto contains = [address](const FontTextCharacter* first, std::size_t count) {
        const auto offset = address - reinterpret_cast<std::uintptr_t>(first);
        return first && offset < count * sizeof(FontTextCharacter) && offset % sizeof(FontTextCharacter) == 0;
    };
    if (contains(data->characters, data->textCount)) {
        writing.glyphs = data->characters;
        writing.glyphCount = static_cast<std::uint16_t>(data->textCount);
    } else if (data->ranges) {
        for (auto* range = data->ranges; range; range = range->next) {
            if (!contains(range->Glyphs(), range->Count())) continue;
            writing.glyphs = range->Glyphs();
            writing.glyphCount = static_cast<std::uint16_t>(range->Count());
            break;
        }
    }
    if (!writing.glyphs) {
        writing.string = nullptr;
        return publish(SCE_FONT_ERROR_INVALID_PARAMETER);
    }
    writing.nextIndex = static_cast<std::size_t>(fontCharacter - writing.glyphs);
    writing.currentIndex = writing.nextIndex;
    writing.hasCurrentStep = false;
    if (!PopulateWritingStep(writing, writing.nextIndex)) {
        writing.string = nullptr;
        return publish(SCE_FONT_ERROR_INVALID_PARAMETER);
    }
    writing.penX = 0.0f;
    writing.penY = 0.0f;
    writing.hasAggregateMetrics = false;
    writing.metrics = {};
    return publish(SCE_FONT_OK);
}

int APS5_VABI sceFontWritingGetRenderMetrics(FontWriting* fontWriting, FontWritingMetrics* writingMetrics) {
    if (!fontWriting || !writingMetrics) {
        if (writingMetrics) CopyOutGuest(writingMetrics, FontWritingMetrics{});
        return SCE_FONT_ERROR_INVALID_PARAMETER;
    }
    const auto* writing = GetWritingData(fontWriting);
    if (!writing) {
        CopyOutGuest(writingMetrics, FontWritingMetrics{});
        return SCE_FONT_ERROR_INVALID_WRITING;
    }
    if (!CopyOutGuest(writingMetrics, writing->metrics)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

const FontWritingStep* APS5_VABI sceFontWritingRefersRenderStep(FontWriting* fontWriting) {
    auto* writing = GetWritingData(fontWriting);
    if (!writing) return nullptr;
    const auto* character = PopulateWritingStep(*writing, writing->nextIndex);
    if (!character) return nullptr;
    writing->currentIndex = writing->nextIndex;
    writing->hasCurrentStep = true;
    writing->hasCurrentCharacter = true;
    const bool placeholder = character->characterCode == 0 && (character->flags & CHARACTER_FLAG_FORMAT) != 0;
    if (!placeholder) AccumulateWritingMetrics(*writing);
    ++writing->nextIndex;
    return &writing->step;
}

FontTextCharacter* APS5_VABI sceFontWritingRefersRenderStepCharacter(FontWriting* fontWriting, const FontWritingLetterStep** pLetterStep) {
    if (pLetterStep && !CopyOutGuest(pLetterStep, static_cast<const FontWritingLetterStep*>(nullptr))) return nullptr;
    auto* writing = GetWritingData(fontWriting);
    if (!writing || !writing->hasCurrentStep || !writing->hasCurrentCharacter) return nullptr;
    auto* data = GetStringData(writing->string);
    if (!data || writing->currentIndex >= data->textCount) return nullptr;
    auto& letterStep = writing->letterStep;
    letterStep = {};
    letterStep.x = writing->step.x;
    letterStep.y = writing->step.y;
    letterStep.advanceX = writing->step.advanceX;
    letterStep.advanceY = writing->step.advanceY;
    letterStep.Components.textsCount = 1;
    auto* source = data->visual && writing->glyphs != data->characters ? static_cast<FontTextCharacter*>(writing->glyphs[writing->currentIndex].shapeEntry)
                                : data->characters + writing->currentIndex;
    letterStep.Components.textsIndex = static_cast<std::uint32_t>(source - data->characters);
    letterStep.Components.glyphsCount = 1;
    letterStep.Components.glyphsIndex = static_cast<std::uint32_t>(writing->currentIndex);
    letterStep.Components.characterTextCount = static_cast<std::uint8_t>(std::max<std::uint32_t>(writing->step.Profile.characterCount, 1));
    if (pLetterStep && !CopyOutGuest(pLetterStep, static_cast<const FontWritingLetterStep*>(&letterStep))) return nullptr;
    writing->hasCurrentCharacter = false;
    return source;
}

int APS5_VABI sceFontWritingSetMaskInvisible(FontWriting* fontWriting, std::int32_t mask) {
    auto* writing = GetWritingData(fontWriting);
    if (!writing) return SCE_FONT_ERROR_INVALID_WRITING;
    if (mask == WRITING_MASK_FORMAT_CHARACTERS) {
        writing->maskFormatCharacters = false;
        return SCE_FONT_OK;
    }
    if (mask == WRITING_MASK_NONE) {
        writing->maskFormatCharacters = true;
        return SCE_FONT_OK;
    }
    return SCE_FONT_ERROR_INVALID_PARAMETER;
}

}

#pragma GCC visibility pop
