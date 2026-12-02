/*
 * Derived from src/fcmatch.c, src/fclang.c and src/fcstr.c (Fontconfig 72b9a48f57de6204d99ce1c217b5609ee92ece9b)
 *
 * Copyright © 2000 Keith Packard
 * Copyright © 2002 Keith Packard
 *
 * Permission to use, copy, modify, distribute, and sell this software and its
 * documentation for any purpose is hereby granted without fee, provided that
 * the above copyright notice appear in all copies and that both that
 * copyright notice and this permission notice appear in supporting
 * documentation, and that the name of the author(s) not be used in
 * advertising or publicity pertaining to distribution of the software without
 * specific, written prior permission.  The authors make no
 * representations about the suitability of this software for any purpose.  It
 * is provided "as is" without express or implied warranty.
 *
 * THE AUTHOR(S) DISCLAIMS ALL WARRANTIES WITH REGARD TO THIS SOFTWARE,
 * INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS, IN NO
 * EVENT SHALL THE AUTHOR(S) BE LIABLE FOR ANY SPECIAL, INDIRECT OR
 * CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE,
 * DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER
 * TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR
 * PERFORMANCE OF THIS SOFTWARE.
 */

#include "prx/libfontconfig/include/Config.hpp"
#include "prx/libfontconfig/include/FormatAccess.hpp"
#include "prx/libfontconfig/include/InventoryExports.hpp"
#include "prx/libfontconfig/include/Sets.hpp"
#include "prx/libc/include/General.hpp"
#include "FontconfigData.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <new>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

bool CopyGuestIn(void* dst, const void* src, std::size_t size) {
    const int saved = errno;
    const bool ok = GuestCopyIn_nid_no_patch(dst, src, size);
    errno = saved;
    return ok;
}

bool CopyGuestOut(void* dst, const void* src, std::size_t size) {
    const int saved = errno;
    const bool ok = GuestCopyOut_nid_no_patch(dst, src, size);
    errno = saved;
    return ok;
}

template <typename T>
T ReadGuestElement(const T* base, int index, const char* caller) {
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    const auto offset = static_cast<std::size_t>(index);
    if (offset > (std::numeric_limits<std::uintptr_t>::max() - address) / sizeof(T))
        NotImplemented_nid_no_patch(caller);
    T value{};
    if (!CopyGuestIn(&value, reinterpret_cast<const T*>(address + offset * sizeof(T)), sizeof(value)))
        NotImplemented_nid_no_patch(caller);
    return value;
}

unsigned char Lower(unsigned char value) {
    return value >= 'A' && value <= 'Z' ? static_cast<unsigned char>(value + ('a' - 'A')) : value;
}

class CaseWalker {
public:
    explicit CaseWalker(std::string_view value, std::string_view skip = {}) : source(value), skip(skip), size(value.size()) {}

    unsigned char Next() {
        if (read < end) return buffer[read++];
        while (!source.empty() && skip.find(source.front()) != std::string_view::npos) source.remove_prefix(1);
        if (source.empty()) {
            finished = true;
            return 0;
        }
        const auto first = static_cast<unsigned char>(source.front());
        source.remove_prefix(1);
        if (first < 0xc0) return Lower(first);
        unsigned length = 2;
        while (length < 7 && (first & (0x80 >> length))) ++length;
        if (length > 6 || source.size() < length - 1) return first;
        std::uint32_t codepoint = first & (0x7f >> length);
        for (unsigned i = 0; i < length - 1; ++i) {
            const auto next = static_cast<unsigned char>(source[i]);
            if ((next & 0xc0) != 0x80) return first;
            codepoint = (codepoint << 6) | (next & 0x3f);
        }
        const auto fold = std::lower_bound(std::begin(fontconfig_data::Folds), std::end(fontconfig_data::Folds), codepoint,
            [](const auto& entry, std::uint32_t point) { return entry.upper < point; });
        if (fold == std::end(fontconfig_data::Folds) || fold->upper != codepoint) return first;
        source.remove_prefix(length - 1);
        read = end = 0;
        for (unsigned i = 0; i < fold->count; ++i) Encode(fold->lower[i]);
        return end ? buffer[read++] : 0;
    }

    std::size_t Consumed() const { return size - source.size() + (finished ? 1 : 0); }

private:
    void Encode(std::uint32_t value) {
        if (value >= 0x80000000u) return;
        if (value < 0x80) {
            buffer[end++] = static_cast<unsigned char>(value);
        } else if (value < 0x800) {
            buffer[end++] = static_cast<unsigned char>(0xc0 | (value >> 6));
            buffer[end++] = static_cast<unsigned char>(0x80 | (value & 0x3f));
        } else if (value < 0x10000) {
            buffer[end++] = static_cast<unsigned char>(0xe0 | (value >> 12));
            buffer[end++] = static_cast<unsigned char>(0x80 | ((value >> 6) & 0x3f));
            buffer[end++] = static_cast<unsigned char>(0x80 | (value & 0x3f));
        } else {
            buffer[end++] = static_cast<unsigned char>(0xf0 | (value >> 18));
            buffer[end++] = static_cast<unsigned char>(0x80 | ((value >> 12) & 0x3f));
            buffer[end++] = static_cast<unsigned char>(0x80 | ((value >> 6) & 0x3f));
            buffer[end++] = static_cast<unsigned char>(0x80 | (value & 0x3f));
        }
    }

    std::string_view source;
    std::string_view skip;
    std::size_t size = 0;
    bool finished = false;
    std::array<unsigned char, 12> buffer{};
    unsigned read = 0;
    unsigned end = 0;
};

std::string_view StringView(const FcChar8* text) {
    return text ? std::string_view(reinterpret_cast<const char*>(text)) : std::string_view{};
}

int CompareIgnoringCase(std::string_view first, std::string_view second) {
    CaseWalker left(first), right(second);
    for (;;) {
        const auto a = left.Next();
        const auto b = right.Next();
        if (!a || a != b) return static_cast<int>(a) - b;
    }
}

std::string NormalizeIgnoringBlanksAndCase(std::string_view text) {
    CaseWalker walker(text, " ");
    std::string result;
    while (const auto c = walker.Next()) result.push_back(static_cast<char>(c));
    return result;
}

std::size_t MatchedPrefixWithDelims(std::string_view first, std::string_view second, std::string_view delimiters) {
    CaseWalker left(first, delimiters), right(second, delimiters);
    for (;;) {
        const auto a = left.Next();
        const auto b = right.Next();
        if (!a || a != b) return left.Consumed() - 1;
    }
}

bool GlobMatch(std::string_view glob, std::string_view text) {
    while (!glob.empty()) {
        const char c = glob.front();
        glob.remove_prefix(1);
        if (c == '*') {
            if (glob.empty()) return true;
            if (glob.find('*') == std::string_view::npos) {
                if (text.size() < glob.size()) return false;
                text.remove_prefix(text.size() - glob.size());
            }
            for (; !text.empty(); text.remove_prefix(1))
                if (GlobMatch(glob, text)) return true;
            return false;
        }
        if (text.empty() || (c != '?' && text.front() != c)) return false;
        text.remove_prefix(1);
    }
    return text.empty();
}

FcLangResult CompareLangTags(std::string_view first, std::string_view second) {
    const auto at = [](std::string_view value, std::size_t index) {
        return index < value.size() ? Lower(static_cast<unsigned char>(value[index])) : static_cast<unsigned char>(0);
    };
    const auto isEnd = [](unsigned char value) { return value == '-' || value == 0; };
    bool undefined = at(first, 0) == 'u' && at(first, 1) == 'n' && at(first, 2) == 'd' && isEnd(at(first, 3));
    auto result = FcLangDifferentLang;
    for (std::size_t i = 0;; ++i) {
        const auto a = at(first, i);
        const auto b = at(second, i);
        if (a != b) return !undefined && isEnd(a) && isEnd(b) ? FcLangDifferentTerritory : result;
        if (!a) return undefined ? result : FcLangEqual;
        if (a == '-' && !undefined) result = FcLangDifferentTerritory;
        if (undefined && i == 3) undefined = false;
    }
}

FcLangResult CompareLangSets(const FcLangSet* first, const FcLangSet* second) {
    auto best = FcLangDifferentLang;
    for (const auto& lang : FontconfigLanguages_nid_no_patch(first, true)) {
        best = std::min(best, FcLangSetHasLang(second, reinterpret_cast<const FcChar8*>(lang.c_str())));
        if (best == FcLangEqual) break;
    }
    return best;
}

double CompareLang(const FcValue& first, const FcValue& second) {
    FcLangResult result = FcLangDifferentLang;
    if (first.type == FcTypeLangSet && second.type == FcTypeLangSet) result = CompareLangSets(first.u.l, second.u.l);
    else if (first.type == FcTypeLangSet && second.type == FcTypeString) result = FcLangSetHasLang(first.u.l, second.u.s);
    else if (first.type == FcTypeString && second.type == FcTypeLangSet) result = FcLangSetHasLang(second.u.l, first.u.s);
    else if (first.type == FcTypeString && second.type == FcTypeString) result = CompareLangTags(StringView(first.u.s), StringView(second.u.s));
    else return -1.0;
    return result == FcLangEqual ? 0.0 : (result == FcLangDifferentTerritory ? 1.0 : 2.0);
}

bool ReadNumber(const FcValue& value, double& out) {
    if (value.type == FcTypeInteger) out = static_cast<double>(value.u.i);
    else if (value.type == FcTypeDouble) out = value.u.d;
    else return false;
    return true;
}

bool DifferentInitials(std::string_view first, std::string_view second) {
    const unsigned char a = first.empty() ? 0 : static_cast<unsigned char>(first.front());
    const unsigned char b = second.empty() ? 0 : static_cast<unsigned char>(second.front());
    return Lower(a) != Lower(b) && a != ' ' && b != ' ';
}

enum class MatcherKind { Family, String, Number, Bool, Filename, CharSet, Lang, PostScript };

enum PriorityIndex {
    PriFile = 0, PriFontWrapper, PriFontFormat, PriVariable, PriNamedInstance, PriScalable, PriColor, PriFoundry,
    PriCharSet, PriFamilyStrong, PriPostScriptNameStrong, PriLang, PriFamilyWeak, PriPostScriptNameWeak, PriSymbol,
    PriSpacing, PriSize, PriPixelSize, PriStyle, PriSlant, PriWeight, PriWidth, PriFontHasHint, PriDecorative,
    PriAntialias, PriRasterizer, PriOutline, PriOrder, PriFontVersion, PriEnd,
};

struct MatcherSpec {
    const char* object;
    MatcherKind kind;
    int strong;
    int weak;
};

constexpr MatcherSpec MatcherTable[] = {
    {"file", MatcherKind::Filename, PriFile, PriFile},
    {"fontwrapper", MatcherKind::String, PriFontWrapper, PriFontWrapper},
    {"fontformat", MatcherKind::String, PriFontFormat, PriFontFormat},
    {"variable", MatcherKind::Bool, PriVariable, PriVariable},
    {"namedinstance", MatcherKind::Bool, PriNamedInstance, PriNamedInstance},
    {"scalable", MatcherKind::Bool, PriScalable, PriScalable},
    {"color", MatcherKind::Bool, PriColor, PriColor},
    {"foundry", MatcherKind::String, PriFoundry, PriFoundry},
    {"charset", MatcherKind::CharSet, PriCharSet, PriCharSet},
    {"family", MatcherKind::Family, PriFamilyStrong, PriFamilyWeak},
    {"postscriptname", MatcherKind::PostScript, PriPostScriptNameStrong, PriPostScriptNameWeak},
    {"lang", MatcherKind::Lang, PriLang, PriLang},
    {"symbol", MatcherKind::Bool, PriSymbol, PriSymbol},
    {"spacing", MatcherKind::Number, PriSpacing, PriSpacing},
    {"size", MatcherKind::Number, PriSize, PriSize},
    {"pixelsize", MatcherKind::Number, PriPixelSize, PriPixelSize},
    {"style", MatcherKind::String, PriStyle, PriStyle},
    {"slant", MatcherKind::Number, PriSlant, PriSlant},
    {"weight", MatcherKind::Number, PriWeight, PriWeight},
    {"width", MatcherKind::Number, PriWidth, PriWidth},
    {"fonthashint", MatcherKind::Bool, PriFontHasHint, PriFontHasHint},
    {"decorative", MatcherKind::Bool, PriDecorative, PriDecorative},
    {"antialias", MatcherKind::Bool, PriAntialias, PriAntialias},
    {"rasterizer", MatcherKind::String, PriRasterizer, PriRasterizer},
    {"outline", MatcherKind::Bool, PriOutline, PriOutline},
    {"order", MatcherKind::Number, PriOrder, PriOrder},
    {"fontversion", MatcherKind::Number, PriFontVersion, PriFontVersion},
};

double CompareValues(MatcherKind kind, const FcValue& first, const FcValue& second) {
    switch (kind) {
    case MatcherKind::Number: {
        double a = 0.0, b = 0.0;
        return ReadNumber(first, a) && ReadNumber(second, b) ? std::fabs(b - a) : -1.0;
    }
    case MatcherKind::String:
        if (first.type != FcTypeString || second.type != FcTypeString) return -1.0;
        return CompareIgnoringCase(StringView(first.u.s), StringView(second.u.s)) != 0 ? 1.0 : 0.0;
    case MatcherKind::PostScript: {
        if (first.type != FcTypeString || second.type != FcTypeString) return -1.0;
        const auto s1 = StringView(first.u.s);
        const auto s2 = StringView(second.u.s);
        if (DifferentInitials(s1, s2)) return 1.0;
        const auto matched = MatchedPrefixWithDelims(s1, s2, " -");
        const auto longest = std::max(s1.size(), s2.size());
        return static_cast<double>(longest - matched) / static_cast<double>(longest);
    }
    case MatcherKind::Lang:
        return CompareLang(first, second);
    case MatcherKind::Bool:
        if (first.type != FcTypeBool || second.type != FcTypeBool) return -1.0;
        return ((second.u.b ^ first.u.b) == 1) ? 1.0 : 0.0;
    case MatcherKind::CharSet:
        if (first.type != FcTypeCharSet || second.type != FcTypeCharSet) return -1.0;
        return static_cast<double>(FcCharSetSubtractCount(first.u.c, second.u.c));
    case MatcherKind::Filename: {
        if (first.type != FcTypeString || second.type != FcTypeString) return -1.0;
        const auto s1 = StringView(first.u.s);
        const auto s2 = StringView(second.u.s);
        if (s1 == s2) return 0.0;
        if (CompareIgnoringCase(s1, s2) == 0) return 1.0;
        return GlobMatch(s1, s2) ? 2.0 : 3.0;
    }
    case MatcherKind::Family:
        return -1.0;
    }
    return -1.0;
}

std::vector<FcValue> ReadObjectValues(const FcPattern* pattern, const char* object) {
    std::vector<FcValue> values;
    for (int id = 0;; ++id) {
        FcValue value{};
        if (FcPatternGet_nid_postfix(pattern, object, id, &value) != FcResultMatch) break;
        values.push_back(value);
    }
    return values;
}

std::vector<FcPattern*> ReadFontSets(FcFontSet** sets, int nsets, const char* caller) {
    std::vector<FcPattern*> result;
    for (int i = 0; i < nsets; ++i) {
        FcFontSet* setPtr = ReadGuestElement(sets, i, caller);
        if (!setPtr) continue;
        FcFontSet fontSet{};
        if (!CopyGuestIn(&fontSet, setPtr, sizeof(fontSet))) NotImplemented_nid_no_patch(caller);
        if (fontSet.nfont < 0 || (fontSet.nfont > 0 && !fontSet.fonts)) NotImplemented_nid_no_patch(caller);
        for (int f = 0; f < fontSet.nfont; ++f) {
            FcPattern* fontPat = ReadGuestElement(fontSet.fonts, f, caller);
            if (!fontPat) NotImplemented_nid_no_patch(caller);
            result.push_back(fontPat);
        }
    }
    return result;
}

struct QueryProperty {
    const MatcherSpec* matcher = nullptr;
    std::vector<FcValue> values;
};

struct CompareContext {
    std::vector<QueryProperty> properties;
    std::unordered_map<std::string, double> familyRanks;
};

CompareContext BuildCompareContext(const FcPattern* pattern) {
    CompareContext ctx;
    for (const auto& entry : MatcherTable) {
        auto values = ReadObjectValues(pattern, entry.object);
        if (values.empty()) continue;
        if (entry.kind == MatcherKind::Family) {
            for (std::size_t i = 0; i < values.size(); ++i) {
                if (values[i].type != FcTypeString) continue;
                auto key = NormalizeIgnoringBlanksAndCase(StringView(values[i].u.s));
                ctx.familyRanks.try_emplace(std::move(key), static_cast<double>(i));
            }
        }
        ctx.properties.push_back(QueryProperty{&entry, std::move(values)});
    }
    return ctx;
}

bool ScoreFont(const CompareContext& ctx, const FcPattern* font, std::array<double, PriEnd>& score) {
    score.fill(0.0);
    for (const auto& prop : ctx.properties) {
        const auto fontValues = ReadObjectValues(font, prop.matcher->object);
        if (fontValues.empty()) continue;
        if (prop.matcher->kind == MatcherKind::Family) {
            double strongValue = 1e99;
            for (const auto& fv : fontValues) {
                if (fv.type != FcTypeString) return false;
                const auto it = ctx.familyRanks.find(NormalizeIgnoringBlanksAndCase(StringView(fv.u.s)));
                if (it != ctx.familyRanks.end() && it->second < strongValue) strongValue = it->second;
            }
            score[PriFamilyStrong] = strongValue;
            score[PriFamilyWeak] = 1e99;
            continue;
        }
        const int strong = prop.matcher->strong;
        const int weak = prop.matcher->weak;
        double best = 1e99;
        for (std::size_t j = 0; j < prop.values.size(); ++j) {
            for (std::size_t k = 0; k < fontValues.size(); ++k) {
                const double raw = CompareValues(prop.matcher->kind, prop.values[j], fontValues[k]);
                if (raw < 0.0) return false;
                const double v = raw * 1000.0 + static_cast<double>(j) * 100.0 +
                    (fontValues[k].type == FcTypeString ? static_cast<double>(k) : 0.0);
                if (v < best) best = v;
                if (weak == strong && best < 1000.0) break;
            }
            if (weak == strong && best < 1000.0) break;
        }
        score[strong] += best;
        if (weak != strong) score[weak] += 1e99;
    }
    return true;
}

}

extern "C" {

FcPattern* APS5_VABI FcFontSetMatch(FcConfig* config, FcFontSet** sets, int count, FcPattern* pattern, FcResult* result) {
    if (!sets || !pattern || !result) NotImplemented_nid_no_patch(__func__);
    const FcResult noMatch = FcResultNoMatch;
    if (!CopyGuestOut(result, &noMatch, sizeof(noMatch))) NotImplemented_nid_no_patch(__func__);
    if (FcConfigReference(config)) NotImplemented_nid_no_patch(__func__);
    if (count <= 0) return nullptr;
    const auto fonts = ReadFontSets(sets, count, __func__);
    if (fonts.empty()) return nullptr;
    try {
        const auto ctx = BuildCompareContext(pattern);
        FcPattern* best = nullptr;
        std::array<double, PriEnd> bestScore{};
        std::array<double, PriEnd> score{};
        for (FcPattern* font : fonts) {
            if (!ScoreFont(ctx, font, score)) {
                const FcResult mismatch = FcResultTypeMismatch;
                if (!CopyGuestOut(result, &mismatch, sizeof(mismatch))) NotImplemented_nid_no_patch(__func__);
                return nullptr;
            }
            for (int i = 0; i < PriEnd; ++i) {
                if (best && bestScore[i] < score[i]) break;
                if (!best || score[i] < bestScore[i]) {
                    bestScore = score;
                    best = font;
                    break;
                }
            }
        }
        if (!best) return nullptr;
        FcPattern* prepared = FcFontRenderPrepare(config, pattern, best);
        if (!prepared) {
            const FcResult oom = FcResultOutOfMemory;
            if (!CopyGuestOut(result, &oom, sizeof(oom))) NotImplemented_nid_no_patch(__func__);
            return nullptr;
        }
        const FcResult matched = FcResultMatch;
        if (!CopyGuestOut(result, &matched, sizeof(matched))) {
            FcPatternDestroy_nid_postfix(prepared);
            NotImplemented_nid_no_patch(__func__);
        }
        return prepared;
    } catch (const std::bad_alloc&) {
        const FcResult oom = FcResultOutOfMemory;
        CopyGuestOut(result, &oom, sizeof(oom));
        return nullptr;
    }
}

}
